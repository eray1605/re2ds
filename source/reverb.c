// re2ds - the PS1 sound chip's reverb.
//
// The game sets libspu's preset 3 (Studio B) once, at depth 64 of 127 for both
// sides, and leaves it on (0x80055028). Nearly every tone of the music feeds it
// (VAB tone mode bit 2), so the music has it in every room: 5 dB below the dry
// sound, half a second long. The DS has none. Here the ARM9 mixes what feeds
// it a second time, small, runs the SPU's calculation (psx-spx, "SPU Reverb
// Formula") and plays the result on two DS channels; the dry sound stays with
// the DS's own channels.
//
// The SPU works at 22050 Hz a side, this at half of it, with the same delays
// in time and the wall filter fitted. The output is drawn out to 22 kHz.
//
// Time: a block is worked out ahead of the place the DS plays at. The first
// echo comes 40 ms after the sound on the PS1; the combs read AHEAD samples
// nearer instead, so the echoes come when they do there.
#include <nds.h>
#include <string.h>

#include "reverb.h"

#define BLOCK 184               // samples a 60th of a second takes, about
#define AHEAD 360               // how much later than its sound a block's start plays
#define LEAD (BLOCK + AHEAD)    // ... and how far ahead of the DS its end is
#define MAX_BLOCK 240           // below the shortest delay (APF 2: 254)
#define TAIL (REVERB_RATE * 3 / 2) // the reverb has died away after this many

// The preset's registers (32 values at 0x800a37e8 in the program), delays in
// samples here: address units of 8 bytes, 4 samples at 22050 Hz, 2 at half
#define D(from, to) (((from) - (to)) * 2)
                                // The depth, 0x4080 (0.504), is the headroom: the input is halved
                                // and nothing in between has to be cut off
#define V_IIR_REST (0x8000 - 0x7790) // the IIR's 0x70F0 at 22050 Hz: the same loss at 5.5 kHz
#define V_WALL (0xB4C0 - 0x10000)
#define V_COMB1 0x4FA8
#define V_COMB2 (0xBCE0 - 0x10000)
#define V_COMB3 0x4510
#define V_COMB4 (0xBEF0 - 0x10000)
#define V_APF1 0x5280
#define V_APF2 0x4EC0

#define LINE 1024               // samples of a delay line, a power of two
#define WALL_RUN 104            // the walls in pieces: each side reads up to 914 back in the other's
                                // line, which must not have written round to there yet
enum { SAME_L, SAME_R, DIFF_L, DIFF_R, WALLS };
static const uint16_t wall_delay[WALLS] = { // the line each reads, back by
    D(0x904, 0x76C), D(0x76B, 0x5ED), D(0x42E, 0x265), D(0x5EC, 0x42F) };
static const uint8_t wall_from[WALLS] = { SAME_L, SAME_R, DIFF_R, DIFF_L };
static const uint16_t comb_delay[2][4] = {
    { D(0x904, 0x824), D(0x904, 0x7A2), D(0x5EC, 0x50F), D(0x5EC, 0x462) },
    { D(0x76B, 0x65F), D(0x76B, 0x616), D(0x42E, 0x305), D(0x42E, 0x2B7) },
};
#define APF1_DELAY D(0xB1, 0)
#define APF2_DELAY D(0x7F, 0)

#ifdef ARM9
#define FAST_BSS DTCM_BSS
#define FAST_CODE ITCM_CODE __attribute__((noinline)) // inlined they would leave the ITCM
#define FAST_LINES __attribute__((section(".itcm.reverb,\"aw\",%progbits @"), aligned(32)))
#else
#define FAST_LINES
#define FAST_BSS
#define FAST_CODE
#endif
// 12 KB in the ITCM's free half: from the main RAM every sample waited for it,
// and pushed the game's own data out of the 4 KB cache
#define APF_LINE 512
static FAST_LINES int16_t walls[WALLS][LINE], apf1[2][APF_LINE], apf2[2][APF_LINE];
static int wall_last[WALLS];
static uint32_t now_at;         // samples worked out so far: the lines' place

#define OUT (4096)              // samples of an output ring at 22 kHz (186 ms)
static int16_t out[2][OUT] __attribute__((aligned(32)));
static int out_last[2];
static uint32_t written;        // 11 kHz samples written, counted as played
static uint32_t played;         // 22 kHz samples the DS has played
static uint32_t clock_acc;
static u64 clock_last;
static int running, idle, quiet = TAIL, out_mono = -1;
static uint32_t late;

typedef uint32_t __attribute__((may_alias)) word_t;
static FAST_BSS int32_t mix[MAX_BLOCK];
static FAST_BSS int32_t dry[MAX_BLOCK]; // the part of it that is heard itself, too
static FAST_BSS word_t block[2][MAX_BLOCK / 2]; // a side each

// Two samples in a word, for the ARM9's 16-bit multiplier: every place and
// length here is even. GCC makes smulbb / smlatb of these.
#define LOW(w) ((int16_t)(w))
#define HIGH(w) ((int32_t)(w) >> 16)
#ifdef ARM9
#define PAIR(l, h) (((uint32_t)(l) & 0xFFFF) | (uint32_t)(h) << 16)
#else // the host tests count what does not fit
static int reverb_over;
static inline uint32_t PAIR(int l, int h)
{
    reverb_over += l != (int16_t)l || h != (int16_t)h;
    return ((uint32_t)l & 0xFFFF) | (uint32_t)h << 16;
}
#endif
#ifdef __ARM_FEATURE_DSP
#include <arm_acle.h>
#define MUL_ADD16(a, b, add) __smlawb(a, b, add) // add + (a x b >> 16)
#else
#define MUL_ADD16(a, b, add) ((int)(((int64_t)(a) * (b)) >> 16) + (add))
#endif

static inline int sat16(int v)
{
    return v > 32767 ? 32767 : v < -32768 ? -32768 : v;
}

// Adds one sound to the block. Both sides in one word: sample x (left |
// right << 16); the volumes of all sounds stay below 256 a side, so the lower
// half never runs over.
FAST_CODE static void mix_one(ReverbSend *s, uint32_t vol, int n)
{
    int32_t *b = mix;
    while (n > 0) {
        uint32_t left = s->size - s->pos;
        int run = n;
        // the block ends well inside most samples: no division
        if (left < ((s->step >> 16) + 1) * (uint32_t)n + 1) {
            uint32_t r = (uint32_t)((((uint64_t)left << 16) - s->frac + s->step - 1) / s->step);
            if (r < (uint32_t)run)
                run = (int)r;
        }
        uint32_t at = s->frac, step = s->step;
        const int8_t *d = s->data + (s->pos << s->wide) + s->wide; // wide: the upper byte
        n -= run;
        if (s->wide) {
            do {
                *b++ += d[at >> 16 << 1] * (int32_t)vol;
                at += step;
            } while (--run);
        } else {
            for (; run >= 4; run -= 4, b += 4) {
                int s0 = d[at >> 16];
                at += step;
                int s1 = d[at >> 16];
                at += step;
                int s2 = d[at >> 16];
                at += step;
                int s3 = d[at >> 16];
                at += step;
                b[0] += s0 * (int32_t)vol;
                b[1] += s1 * (int32_t)vol;
                b[2] += s2 * (int32_t)vol;
                b[3] += s3 * (int32_t)vol;
            }
            for (; run > 0; run--, at += step)
                *b++ += d[at >> 16] * (int32_t)vol;
        }
        s->pos += at >> 16;
        s->frac = at & 0xFFFF;
        if (s->pos >= s->size) {
            if (s->loop >= s->size) { // REVERB_ONCE
                s->pos = REVERB_DONE;
                return;
            }
            uint32_t len = s->size - s->loop;
            do
                s->pos -= len;
            while (s->pos >= s->size);
        }
    }
}

// How many samples until one of the line's places wraps
static inline int until_wrap(int n, uint32_t a, uint32_t line)
{
    int r = (int)(line - (a & (line - 1)));
    return r < n ? r : n;
}

// A wall: the input and what the wall threw back before, through a low pass
FAST_CODE static void wall(int w, uint32_t to, const word_t *in, int n)
{
    uint32_t from = to - wall_delay[w];
    int o = wall_last[w];
    while (n > 0) {
        int run = until_wrap(until_wrap(n, to, LINE), from, LINE);
        word_t *d = (word_t *)&walls[w][to & (LINE - 1)];
        const word_t *s = (const word_t *)&walls[wall_from[w]][from & (LINE - 1)];
        to += run;
        from += run;
        n -= run;
        do {
            uint32_t back = *s++, x = *in++;
            int t = (LOW(back) * V_WALL + LOW(x) * -0x8000) >> 15; // vLIN, vRIN: -1
            int first = MUL_ADD16(o - t, V_IIR_REST * 2, t);
            t = (HIGH(back) * V_WALL + HIGH(x) * -0x8000) >> 15;
            o = MUL_ADD16(first - t, V_IIR_REST * 2, t);
            *d++ = PAIR(first, o);
        } while (run -= 2);
    }
    wall_last[w] = o;
}

// A side's output into buf: four echoes of its walls
FAST_CODE static void combs(int side, word_t *buf, int n)
{
    uint32_t at[4];
    for (int i = 0; i < 4; i++)
        at[i] = now_at + AHEAD - comb_delay[side][i];
    while (n > 0) {
        int run = n;
        for (int i = 0; i < 4; i++)
            run = until_wrap(run, at[i], LINE);
        const word_t *a = (const word_t *)&walls[SAME_L + side][at[0] & (LINE - 1)];
        const word_t *b = (const word_t *)&walls[SAME_L + side][at[1] & (LINE - 1)];
        const word_t *c = (const word_t *)&walls[DIFF_L + side][at[2] & (LINE - 1)];
        const word_t *d = (const word_t *)&walls[DIFF_L + side][at[3] & (LINE - 1)];
        for (int i = 0; i < 4; i++)
            at[i] += run;
        n -= run;
        do {
            uint32_t e = *a++, f = *b++, g = *c++, h = *d++;
            int first = LOW(e) * V_COMB1 + LOW(f) * V_COMB2 + LOW(g) * V_COMB3 + LOW(h) * V_COMB4;
            int second = HIGH(e) * V_COMB1 + HIGH(f) * V_COMB2 + HIGH(g) * V_COMB3 + HIGH(h) * V_COMB4;
            *buf++ = PAIR(first >> 15, second >> 15);
        } while (run -= 2);
    }
}

// ... then two of these
FAST_CODE static void all_pass(int16_t *line, int delay, int gain, word_t *buf, int n)
{
    uint32_t to = now_at, from = now_at - delay;
    while (n > 0) {
        int run = until_wrap(until_wrap(n, to, APF_LINE), from, APF_LINE);
        word_t *d = (word_t *)&line[to & (APF_LINE - 1)];
        const word_t *s = (const word_t *)&line[from & (APF_LINE - 1)];
        to += run;
        from += run;
        n -= run;
        do {
            uint32_t old = *s++, x = *buf;
            int v = LOW(x) - ((LOW(old) * gain) >> 15), w = HIGH(x) - ((HIGH(old) * gain) >> 15);
            *d++ = PAIR(v, w);
            v = LOW(old) + ((LOW(v) * gain) >> 15);
            w = HIGH(old) + ((LOW(w) * gain) >> 15);
            *buf++ = PAIR(v, w);
        } while (run -= 2);
    }
}

// A side into its ring, at twice the rate, from sample `to` on. dry_gain: how
// far the dry part is shifted up, -1 for none.
FAST_CODE static void put(int side, const word_t *buf, uint32_t to, int n, int dry_gain)
{
    const int32_t *d = dry;
    int last = out_last[side];
    while (n > 0) {
        int run = until_wrap(n, to, OUT / 2);
        word_t *o = &((word_t *)out[side])[to & (OUT / 2 - 1)];
        to += run;
        n -= run;
        do {
            uint32_t x = *buf++;
            int v = LOW(x), w = HIGH(x);
            if (dry_gain >= 0) {
                int l = LOW(d[0]), m = LOW(d[1]);
                v = sat16(v + ((side ? (d[0] - l) >> 16 : l) >> dry_gain));
                w = sat16(w + ((side ? (d[1] - m) >> 16 : m) >> dry_gain));
                d += 2;
            }
            *o++ = PAIR((last + v) >> 1, v); // in words: single ones wait for the RAM twice
            *o++ = PAIR((v + w) >> 1, w);
            last = w;
        } while (run -= 2);
    }
    out_last[side] = last;
}

// The mix's two sides apart, halved
FAST_CODE static void split(int n, int shift)
{
    const int32_t *m = mix;
    word_t *l = block[0], *r = block[1];
    do {
        int32_t a = *m++, b = *m++;
        int la = LOW(a), lb = LOW(b);
        *l++ = PAIR(la >> shift, lb >> shift);
        *r++ = PAIR((a - la) >> 16 >> shift, (b - lb) >> 16 >> shift);
    } while (n -= 2);
}

// The ARM7 reads the rings from the RAM (places at 11 kHz)
static void rings_flush(uint32_t from, uint32_t to)
{
    while (from != to) {
        uint32_t i = from * 2 & (OUT - 1), n = OUT - i;
        if (n > (to - from) * 2)
            n = (to - from) * 2;
        for (int s = 0; s < 2; s++)
            DC_FlushRange(&out[s][i], n * 2);
        from += n / 2;
    }
}

// Where the DS plays now, in 22 kHz samples. The channels' timer and the ticks
// come from the same clock (a tick is 64 of its cycles, a sample 2 x TIMER):
// they never drift apart.
#define TIMER 760               // SOUND_CLOCK / 760 = 22049 Hz
static void clock_update(void)
{
    u64 now = tickGetCount();
    clock_acc += (uint32_t)(now - clock_last) * 32;
    clock_last = now;
    uint32_t n = clock_acc / TIMER;
    clock_acc -= n * TIMER;
    played += n;
}

static void start(int mono)
{
    memset(out, 0, sizeof(out));
    DC_FlushRange(out, sizeof(out));
    for (int s = 0; s < 2; s++)
        soundPreparePcm(REVERB_CH_LEFT + (unsigned)s, 2047, mono ? 64 : s ? 127 : 0, TIMER, SoundMode_Repeat, SoundFmt_Pcm16,
                        out[s], 0, OUT / 2);
    soundStart(1u << REVERB_CH_LEFT | 1u << REVERB_CH_RIGHT);
    soundSynchronize(); // they play from here on
    clock_last = tickGetCount();
    clock_acc = played = 0;
    written = LEAD - BLOCK;
    out_mono = mono;
    running = 1;
}

uint32_t reverb_late(void) { return late; }

void reverb_frame(ReverbSend *const *sends, int count, int heard, int mono)
{
    // the volumes: as fine as the sum allows (below 256 a side)
    uint32_t sum[2] = { 0, 0 };
    for (int i = 0; i < count; i++) {
        sum[0] += sends[i]->left;
        sum[1] += sends[i]->right;
    }
    uint32_t loud = sum[0] > sum[1] ? sum[0] : sum[1];
    if (loud)
        quiet = 0;
    else if (quiet >= TAIL && (!running || out_mono == mono)) {
        idle = 1; // nothing to hear: silence goes round in the rings
        return;
    }
    if (!running) {
        start(mono);
    } else if (out_mono != mono) {
        for (int s = 0; s < 2; s++)
            soundChSetPan(REVERB_CH_LEFT + (unsigned)s, mono ? 64 : s ? 127 : 0);
        out_mono = mono;
    }
    clock_update();
    uint32_t here = played / 2, want = (here + LEAD) & ~1u; // blocks of whole pairs
    if ((int32_t)(written - here) < 0 || (int32_t)(want - written) > 4 * MAX_BLOCK) {
        // silent until now, or held up for long: go on from here
        late += !idle;
        written = want - BLOCK;
    }
    idle = 0;
    int up = 3; // 1/8 of the 11-bit volumes, or finer: x 1/4, 1/2 ...
    while (up > 0 && (loud >> (up - 1)) < 240)
        up--;
    int gain = 3 - up; // the block is this many bits too loud
    uint32_t scale = 256; // several loud ones all on one side
    if ((loud >> up) > 240)
        scale = 240 * 256 / (loud >> up);
    uint32_t from = written;
    while ((int32_t)(want - written) > 0) {
        int n = (int)(want - written);
        if (n > MAX_BLOCK)
            n = MAX_BLOCK;
        memset(mix, 0, (size_t)n * sizeof(mix[0]));
        for (int i = 0; i < count; i++) {
            ReverbSend *s = sends[i];
            uint32_t l = ((uint32_t)s->left * scale + (128u << up)) >> (8 + up);
            uint32_t r = ((uint32_t)s->right * scale + (128u << up)) >> (8 + up);
            if (s->pos < s->size)
                mix_one(s, l | r << 16, n);
            if (i + 1 == heard)
                memcpy(dry, mix, (size_t)n * sizeof(mix[0]));
        }
        split(n, gain + 1);
        for (int i = 0; i < n; i += WALL_RUN)
            for (int w = 0; w < WALLS; w++)
                wall(w, now_at + (uint32_t)i, block[w & 1] + i / 2, n - i < WALL_RUN ? n - i : WALL_RUN);
        for (int side = 0; side < 2; side++) { // the input is used up: its place takes the output
            combs(side, block[side], n);
            all_pass(apf1[side], APF1_DELAY, V_APF1, block[side], n);
            all_pass(apf2[side], APF2_DELAY, V_APF2, block[side], n);
            put(side, block[side], written, n, heard ? gain : -1);
        }
        now_at += (uint32_t)n;
        written += (uint32_t)n;
        if (!loud)
            quiet += n;
    }
    rings_flush(from, written);
}
