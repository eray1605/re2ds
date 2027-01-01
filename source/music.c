// re2ds - background music (see music.h).
//
// PS1 SEQ (libsnd): "pQES", version, u16 ticks per quarter (big endian),
// 24-bit tempo in microseconds per quarter, 2 bytes time signature, then MIDI
// events with delta times and running status. Loops are NRPN controller 99:
// value 20 marks the loop start, 30 jumps back to it.
//
// Three sequences play at once, as on the PS1 (FUN_80055ed8, FUN_8005702c):
// the room's MAINxx and the two of its SUB_xx (sce_bgm_control id 0, 1, 2).
// A SUB file brings its own tones; a program it lacks is taken from the
// MAIN's bank: SUB_00, the fight at Kendo's, plays programs 5-10, which only
// MAIN01 (that room's music) has.
#include <nds.h>
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "assets.h"
#include "music.h"
#include "reverb.h"

#define MUSIC_MAGIC 0x33554D52  // "RMU3": MAINxx, one sequence
#define MUSIC_MAGIC2 0x34554D52 // "RMU4": SUB_xx, two sequences
#ifndef MAX_VOICES
#define MAX_VOICES 11           // DS channels 0-10 are the music's own (voice i plays on channel
                                // i), 11-12 the reverb's (reverb.c), 13-15 the effects' and the
                                // voice clips' (sound.c): an
                                // effect took a sounding note before (music_yield) - a gap in
                                // the music at every step or shot when all were busy - and the
                                // two threads could start notes on the same channel.
#endif
// A note whose channel a new one takes goes on without one: the reverb plays it
// (30 ms late and no brighter than 5 kHz), as the PS1 with its 24 voices would
#define GHOSTS 4
#define ALL_VOICES (MAX_VOICES + GHOSTS)
#define NO_CHANNEL 100
#define MASTER_VOLUME 32        // below the effects, like the PS1 mix (48 drove the limiter
                                // below half the volume most of the time in the city)
// The DS mixer adds up the channels and clips once a side gets more than
// about one channel at full volume: the police station's and the city's
// pieces summed 160-390 (peaks 730) and crackled. The music keeps the sum of
// its channel volumes under MIX_LIMIT, coming down in the frame the notes
// start; it holds that for a second and then goes back up by 1/256 a frame
// (it rose 2/256 at once: the level pumped with every chord).
#define MIX_LIMIT (160 * 16)    // in the 11-bit volumes below (160 of 127 a channel)
static int mix_gain = 256;      // 256 = 1
#define GAIN_HOLD 60
static int gain_hold;
#define DUCKED 40               // while a voice clip plays
static int duck = 127;
// scd_op_80 (0x80053dac): the music at a percentage of the volume it had at
// the first such command of the room (0x800df0f0, kept at 0x800d081a, which
// each room start forgets); 100 = as before. Room 604's scene turns it down.
static int scale = 100;
static int bgm_volume = 100, mono; // the options menu (0x800e050c, 0x800c6221)
#define FADE_FRAMES 90          // fade out (FUN_800755b8(seq, 0x7f, 0x5a))
#define PROGRAMS 16             // programs whose volume and pan sce_bgm_control sets

typedef struct {
    uint8_t program, lo, hi, centre;
    int8_t fine;
    uint8_t volume, pan;
    uint8_t bend_range;         // pitch bend reach in semitones: down << 4 | up (VAB pbmin, pbmax)
    uint32_t offset, size, loop;
    uint16_t adsr1, adsr2;      // the VAB tone's SPU envelope (0, 0: none, held at full)
    uint32_t wet, wet_size, wet_loop, wet_every; // what the reverb hears of it: samples, every nth;
                                // size 0: the tone has no reverb
} MusicTone;

// A loaded file: its tones and samples, and the volume and pan sce_bgm_control
// gives the whole bank and each program (the VAB header's and program attributes')
typedef struct {
    uint8_t *data;
    const MusicTone *tones;
    int num_tones;
    int format, bytes;          // SoundFormat_*, bytes per sample
    uint8_t vol, pan, prog_vol[PROGRAMS], prog_pan[PROGRAMS];
} Bank;

enum { P_MAIN, P_SUB1, P_SUB2, PLAYERS };
// S_WAIT: loaded, waits for sce_bgm_control to start it; S_STOP: stopped,
// a start plays it from the beginning
enum { S_NONE, S_WAIT, S_PLAY, S_PAUSE, S_STOP };

typedef struct {
    Bank *bank;
    const uint8_t *seq, *seq_end, *pos, *loop_pos;
    uint8_t status, loop_status;
    uint32_t ticks_per_frame;   // 16.16
    uint32_t tick_acc;          // 16.16 ticks to run
    int32_t wait_ticks;
    uint16_t resolution;
    uint8_t program[16], ch_volume[16], ch_pan[16];
    int16_t ch_bend[16];
    int state;
    int fade;                   // frames left fading out, 0 = none
} Player;

typedef struct {
    int ch;                     // DS channel, -1 = free
    const Player *pl;
    const Bank *bank;           // the bank the tone lies in
    const MusicTone *tone;
    uint8_t midi, note, velocity;
    uint8_t phase;              // ENV_*: where in its envelope
    int32_t level;              // SPU envelope level, 0..0x7FFF
    // ch: the voice's own DS channel (its index) while it sounds
    uint16_t volume;            // before the envelope (voice_mix), DS volume 0..2047
    uint16_t sent;              // the DS volume last set
    uint16_t frames;            // frames left for samples that play once (0 = loops); never
                                // more than the sample lasts, or the channel may be another's
    uint32_t rate;              // its sample rate now (pitch bends change it)
    uint32_t start;             // when it started (the oldest held note gives way)
    uint8_t pan;                // the DS pan
    ReverbSend send;            // the reverb's place in it
} Voice;

static Bank main_bank, sub_bank;
static Player players[PLAYERS];
static Voice voices[ALL_VOICES];
// frames a music channel is lent to an effect (music_lend): no note starts there
static uint16_t lent[MAX_VOICES];

static void voices_init(void)
{
    static int ready;
    if (!ready) {
        for (int i = 0; i < ALL_VOICES; i++)
            voices[i].ch = -1;
        ready = 1;
    }
}
static int music_steals_held, music_steals_fading; // notes that took a sounding voice (the host test counts them)
static int music_ghosts_lost;   // ... held ones that found no place in the reverb's mix either
static uint32_t note_count;
static int current_main = -1, current_sub = -1;

static void set_tempo(Player *p, uint32_t us_per_quarter)
{
    if (!us_per_quarter)
        us_per_quarter = 500000;
    // ticks per second = resolution * 1e6 / tempo; per frame / 60
    p->ticks_per_frame = (uint32_t)(((uint64_t)p->resolution * 1000000ull << 16) / us_per_quarter / 60);
}

static uint32_t varlen(Player *p)
{
    uint32_t v = 0;
    while (p->pos < p->seq_end) {
        uint8_t b = *p->pos++;
        v = v << 7 | (b & 0x7F);
        if (!(b & 0x80))
            break;
    }
    return v;
}

static void voice_stop(Voice *v)
{
    if (v->ch >= 0 && v->ch != NO_CHANNEL)
        soundKill(v->ch);
    v->ch = -1;
}

// The SPU's ADSR envelope (psx-spx "SPU Volume and ADSR Generator"), which
// libsnd sets from the VAB tone: attack up to full, decay (exponential) down to
// the sustain level, sustain (rising or falling at its rate while the note is
// held: bells and plucks fade out on their own, e.g. the city's SUB_01, else a
// looped sample rang on like a siren), release after the note off. A rate
// gives a step every 2^max(0, shift - 11) samples of step << max(0, 11 - shift);
// summed here over the 735 samples of a 60 Hz frame.
enum { ENV_ATTACK, ENV_DECAY, ENV_SUSTAIN, ENV_RELEASE };
#define ENV_MAX 0x7FFF
#define ENV_SILENT 0x100            // 1/128 of full: under one step of the DS volume

static int32_t env_delta(int shift, int step, int exp_dec, int exp_inc, int32_t level)
{
    int64_t per = (int64_t)step * ((int64_t)1 << (shift < 11 ? 11 - shift : 0));
    int64_t cycles = (int64_t)1 << (shift > 11 ? shift - 11 : 0);
    if (exp_inc && level > 0x6000)
        cycles *= 4;
    if (exp_dec)
        per = per * level / 0x8000;
    return (int32_t)(per * 735 / cycles);
}

// One frame of the envelope; 0 when the voice has died away.
static int envelope_step(Voice *v)
{
    const MusicTone *t = v->tone;
    int a1 = t->adsr1, a2 = t->adsr2;
    if (!a1 && !a2) // converted without the envelope: held, a short release
        a1 = 0x80FF, a2 = 0x5FCB;
    int32_t l = v->level;
    switch (v->phase) {
    case ENV_ATTACK: {
        int rate = (a1 >> 8) & 0x7F;
        l += env_delta(rate >> 2, 7 - (rate & 3), 0, a1 >> 15, l);
        if (l >= ENV_MAX) {
            l = ENV_MAX;
            v->phase = ENV_DECAY;
        }
        break;
    }
    case ENV_DECAY: {
        int32_t target = ((a1 & 15) + 1) * 0x800;
        if (l > target)
            l += env_delta(((a1 >> 4) & 15) * 4, -8, 1, 0, l);
        if (l <= target) {
            l = target > ENV_MAX ? ENV_MAX : target;
            v->phase = ENV_SUSTAIN;
        }
        break;
    }
    case ENV_SUSTAIN: {
        int rate = (a2 >> 6) & 0x7F, dec = (a2 >> 14) & 1;
        if (rate != 0x7F)
            l += env_delta(rate >> 2, dec ? -8 + (rate & 3) : 7 - (rate & 3), dec && (a2 >> 15), !dec && (a2 >> 15), l);
        break;
    }
    case ENV_RELEASE:
        l += env_delta(a2 & 0x1F, -8, (a2 >> 5) & 1, 0, l);
        break;
    }
    // an exponential fade only nears 0: once this voice's DS volume (0..127)
    // is down to 0 it is done and frees its channel for the next note
    int fading = v->phase == ENV_RELEASE || (v->phase == ENV_SUSTAIN && ((a2 >> 14) & 1) && ((a2 >> 6) & 0x7F) != 0x7F);
    if (fading && (l < ENV_SILENT || v->volume * l / ENV_MAX == 0))
        l = 0;
    v->level = l < 0 ? 0 : l > ENV_MAX ? ENV_MAX : l;
    return v->level > 0 || v->phase == ENV_ATTACK;
}

// What the DS channel gets: the voice's volume, its envelope, the limiter.
// 11 bits (soundChSetVolume: 0..127 times 1, 1/2, 1/4 or 1/16): with
// soundSetVolume's 0..127 a quiet voice (20-40 at the music's level) had few
// steps, and a fading note reached 0 and ended at -25 dB - in the main hall's
// sparse piano piece the notes broke off.
static int voice_volume(const Voice *v)
{
    return v->volume * v->level / ENV_MAX * mix_gain / 256;
}

static void voice_send(Voice *v)
{
    int volume = voice_volume(v);
    if (volume != v->sent) {
        if (v->ch != NO_CHANNEL)
            soundChSetVolume(v->ch, volume);
        v->sent = volume;
    }
}

// A voice's volume and pan as libsnd mixes them: tone, channel volume (cc 7)
// and pan (cc 10), velocity, program and whole bank (sce_bgm_control).
static void voice_mix(const Voice *v, int *volume, int *pan)
{
    const MusicTone *t = v->tone;
    const Bank *b = v->bank;
    int vol = b->vol, bgm_pan = b->pan - 64;
    if (t->program < PROGRAMS) {
        vol = vol * b->prog_vol[t->program] / 127;
        bgm_pan += b->prog_pan[t->program] - 64;
    }
    int x = t->volume * v->pl->ch_volume[v->midi] / 127 * v->velocity / 127 * MASTER_VOLUME * 16 / 127 * duck / 127;
    x = x * scale / 100 * bgm_volume / 100;
    x = x * vol / 127;
    if (v->pl->fade)
        x = x * v->pl->fade / FADE_FRAMES;
    *volume = x;
    int p = v->pl->ch_pan[v->midi] + (t->pan - 64) + bgm_pan;
    *pan = mono ? 64 : p < 0 ? 0 : p > 127 ? 127 : p;
}

// libsnd applies volume and pan changes to the notes already sounding
// (piece 07 swells its held chords with 246 volume changes). pl NULL: all
// players; midi -1: all channels.
static void voices_update(const Player *pl, int midi)
{
    for (int i = 0; i < ALL_VOICES; i++) {
        Voice *v = &voices[i];
        if (v->ch < 0 || (pl && v->pl != pl) || (midi >= 0 && v->midi != midi))
            continue;
        int volume, pan;
        voice_mix(v, &volume, &pan);
        v->volume = volume;
        voice_send(v);
        v->pan = (uint8_t)pan;
        if (v->ch != NO_CHANNEL)
            soundSetPan(v->ch, pan);
    }
}

static void music_duck_unlocked(int on)
{
    int d = on ? DUCKED : 127;
    if (d != duck) {
        duck = d;
        voices_update(NULL, -1);
    }
}

static void player_silence(const Player *pl)
{
    for (int i = 0; i < ALL_VOICES; i++)
        if (voices[i].pl == pl)
            voice_stop(&voices[i]);
}

// back to the beginning of its sequence
static void player_rewind(Player *p)
{
    p->resolution = p->seq[8] << 8 | p->seq[9];
    set_tempo(p, p->seq[10] << 16 | p->seq[11] << 8 | p->seq[12]);
    p->pos = p->loop_pos = p->seq + 15;
    p->status = p->loop_status = 0;
    p->tick_acc = 0;
    p->fade = 0;
    p->wait_ticks = varlen(p);
    for (int c = 0; c < 16; c++) {
        p->program[c] = 0;
        p->ch_volume[c] = 100;
        p->ch_pan[c] = 64;
        p->ch_bend[c] = 0;
    }
}

static void player_set(Player *p, Bank *bank, uint32_t off, uint32_t size, int state)
{
    player_silence(p);
    p->bank = bank;
    p->seq = bank->data + off;
    p->seq_end = p->seq + size;
    p->state = size >= 16 ? state : S_NONE;
    if (p->state != S_NONE)
        player_rewind(p);
}

static void player_clear(Player *p)
{
    player_silence(p);
    p->seq = NULL;
    p->state = S_NONE;
    p->fade = 0;
}

static void bank_free(Bank *b)
{
    for (int i = 0; i < PLAYERS; i++)
        if (players[i].bank == b)
            player_clear(&players[i]);
    for (int i = 0; i < ALL_VOICES; i++)
        if (voices[i].bank == b)
            voice_stop(&voices[i]);
    asset_free(b->data);
    b->data = NULL;
    b->num_tones = 0;
}

// Files read before the lock is taken (music_preload): reading 100-400 KB
// from the card under it held the music thread - the main piece stood still
// while a room's sub loaded, and came back late.
typedef struct {
    char path[40];
    uint8_t *data;
    uint32_t size;
} Preload;
static Preload preloads[2];

static void preload_file(const char *path)
{
    for (int i = 0; i < 2; i++) // music_room_files was here before
        if (preloads[i].data && !strcmp(preloads[i].path, path))
            return;
    for (int i = 0; i < 2; i++)
        if (!preloads[i].data) {
            snprintf(preloads[i].path, sizeof(preloads[i].path), "%s", path);
            preloads[i].data = asset_load(path, &preloads[i].size);
            if (preloads[i].data)
                DC_FlushRange(preloads[i].data, preloads[i].size); // the ARM7 reads the samples from RAM
            return;
        }
}

static void preload_drop(void)
{
    for (int i = 0; i < 2; i++) {
        asset_free(preloads[i].data);
        preloads[i].data = NULL;
    }
}

// music/<name>.bin (tools/bgm2ds.py): RMU1 / RMU2 header, then the tones
static int bank_load(Bank *b, const char *path, uint32_t magic, uint32_t head)
{
    voices_init();
    bank_free(b);
    b->vol = 127;
    b->pan = 64;
    memset(b->prog_vol, 127, sizeof(b->prog_vol));
    memset(b->prog_pan, 64, sizeof(b->prog_pan));
    uint32_t size = 0;
    b->data = NULL;
    for (int i = 0; i < 2 && !b->data; i++)
        if (preloads[i].data && !strcmp(preloads[i].path, path)) {
            b->data = preloads[i].data;
            size = preloads[i].size;
            preloads[i].data = NULL;
        }
    if (!b->data) {
        b->data = asset_load(path, &size);
        if (b->data)
            DC_FlushRange(b->data, size); // the ARM7 reads the samples from RAM
    }
    if (!b->data || size < head || *(uint32_t *)b->data != magic) {
        asset_free(b->data);
        b->data = NULL;
        return 0;
    }
    b->num_tones = ((uint16_t *)b->data)[6];
    b->format = ((uint16_t *)b->data)[7] == 1 ? SoundFormat_8Bit : SoundFormat_16Bit;
    b->bytes = b->format == SoundFormat_8Bit ? 1 : 2;
    b->tones = (const MusicTone *)(b->data + head);
    return 1;
}

static void main_unload(void)
{
    bank_free(&main_bank);
    current_main = -1;
}

static void sub_unload(void)
{
    bank_free(&sub_bank);
    current_sub = -1;
}

// the banks music_preload is about to replace
static void music_unload_unlocked(int main, int sub)
{
    if (sub)
        sub_unload();
    if (main)
        main_unload();
}

static void music_stop_unlocked(void)
{
    sub_unload();
    main_unload();
}

int music_playing(void) { return players[P_MAIN].state == S_PLAY; }

// Hz for note on tone t, bend in 1/8192 of the tone's reach: VAB bytes 12 / 13
// (pbmin down, pbmax up) give it in semitones, from 0 (no bend) to 12. It was
// taken as 2 for all: piece 07 bends its tones by 1, MAIN00 by 6 / 12. The
// fine tune (VAB "shift", 1/128 semitone) raises the pitch (libsnd FUN_8007e3e4).
static uint32_t note_rate(const MusicTone *t, int note, int bend)
{
    int reach = bend < 0 ? t->bend_range >> 4 : t->bend_range & 15;
    float semis = (float)(note - t->centre) + t->fine / 128.0f + bend * (float)reach / 8192.0f;
    float hz = 44100.0f * powf(2.0f, semis / 12.0f);
    return hz > 65535.0f ? 65535 : (uint32_t)hz;
}

static void note_off(const Player *p, int midi, int note)
{
    for (int i = 0; i < ALL_VOICES; i++) {
        Voice *v = &voices[i];
        if (v->ch >= 0 && v->pl == p && v->midi == midi && v->note == note && v->phase != ENV_RELEASE)
            v->phase = ENV_RELEASE;
    }
}

// The note that gives way (but not except): the quietest one fading out (its
// end is least heard), else the oldest held one; NULL if none sounds.
static Voice *voice_to_give(const Voice *except)
{
    Voice *v = NULL;
    for (int i = 0; i < MAX_VOICES; i++) {
        Voice *o = &voices[i];
        if (o != except && o->ch >= 0 && o->phase == ENV_RELEASE &&
            (!v || o->sent < v->sent || (o->sent == v->sent && o->start < v->start)))
            v = o;
    }
    if (!v)
        for (int i = 0; i < MAX_VOICES; i++) {
            Voice *o = &voices[i];
            if (o != except && o->ch >= 0 && (!v || o->start < v->start))
                v = o;
        }
    return v;
}

// Starts the tone on the voice's own channel. The DS plays the loop point
// plus the length (SOUNDxPNT + SOUNDxLEN) and repeats from the loop point:
// soundPlaySample took the whole sample as the length, so every pass of a
// loop ran on into the next tone's data (426 of the 683 music tones loop).
static int voice_start(Voice *v, const Bank *b, const MusicTone *t, uint32_t rate, int volume, int pan)
{
    unsigned size = t->size & ~3u;
    int looped = t->loop != 0xFFFFFFFF && t->loop / 4 * 4 < size;
    unsigned pnt = looped ? t->loop / 4 : 0, len = size / 4 - pnt;
    if (!len)
        return -1;
    int ch = (int)(v - voices);
    soundPreparePcm((unsigned)ch | SOUND_START, (unsigned)volume, (unsigned)pan, soundTimerFromHz(rate ? rate : 1),
                    looped ? SoundMode_Repeat : SoundMode_OneShot, (SoundFmt)b->format, b->data + t->offset, pnt, len);
    return ch;
}

// v loses its channel to another note: the reverb plays it on. With no place
// left the quietest of these gives way.
static void ghost(const Voice *v)
{
    if (!v->tone->wet_size || v->send.pos == REVERB_DONE)
        return;
    Voice *g = &voices[MAX_VOICES];
    for (int i = MAX_VOICES; i < ALL_VOICES && g->ch >= 0; i++)
        if (voices[i].ch < 0 || voices[i].sent < g->sent)
            g = &voices[i];
    const Voice *lost = g->ch < 0 ? NULL : g->sent > v->sent ? v : g;
    music_ghosts_lost += lost && lost->phase != ENV_RELEASE;
    if (lost == v)
        return;
    *g = *v;
    g->ch = NO_CHANNEL;
}

static void play_tone(const Player *p, const Bank *b, const MusicTone *t, int midi, int note, int velocity)
{
    if (!t->size)
        return;
    Voice *v = NULL;
    for (int i = 0; i < MAX_VOICES && !v; i++)
        if (voices[i].ch < 0 && !lent[i])
            v = &voices[i];
    if (!v)
        v = voice_to_give(NULL);
    if (!v)
        return; // all lent out or none sounds to give way
    if (v->ch >= 0) {
        if (v->phase == ENV_RELEASE)
            music_steals_fading++;
        else
            music_steals_held++;
        ghost(v);
    }
    voice_stop(v);
    v->pl = p;
    v->bank = b;
    v->tone = t;
    v->midi = midi;
    v->note = note;
    v->velocity = velocity;
    v->start = note_count++;
    int volume, pan;
    voice_mix(v, &volume, &pan);
    v->volume = volume;
    v->phase = ENV_ATTACK;
    v->level = 0;
    envelope_step(v); // its first frame: most attacks are there at once
    v->sent = voice_volume(v);
    v->pan = (uint8_t)pan;
    v->send = (ReverbSend){ .data = (const int8_t *)b->data + t->wet, .size = t->wet_size, .loop = t->wet_loop };
    uint32_t rate = note_rate(t, note, p->ch_bend[midi]);
    int looped = t->loop != 0xFFFFFFFF;
    v->ch = voice_start(v, b, t, rate, v->sent, pan);
    v->rate = rate ? rate : 1;
    v->frames = looped ? 0 : (uint16_t)(t->size / b->bytes * 60 / v->rate);
    if (!looped && !v->frames)
        v->frames = 1;
}

static int has_program(const Bank *b, int program)
{
    for (int i = 0; i < b->num_tones; i++)
        if (b->tones[i].program == program)
            return 1;
    return 0;
}

// libsnd plays every tone of the program whose key range holds the note:
// 24 of the 52 pieces layer two (e.g. a left / right pair, slightly detuned)
static void note_on(const Player *p, int midi, int note, int velocity)
{
    int prog = p->program[midi];
    const Bank *b = p->bank;
    if (b != &main_bank && !has_program(b, prog) && main_bank.data)
        b = &main_bank; // a SUB playing the MAIN's instruments (see the top)
    for (int i = 0; i < b->num_tones; i++)
        if (b->tones[i].program == prog && note >= b->tones[i].lo && note <= b->tones[i].hi)
            play_tone(p, b, &b->tones[i], midi, note, velocity);
}

static void bend(const Player *p, int midi)
{
    for (int i = 0; i < ALL_VOICES; i++) {
        Voice *v = &voices[i];
        if (v->ch < 0 || v->pl != p || v->midi != midi)
            continue;
        uint32_t rate = note_rate(v->tone, v->note, p->ch_bend[midi]);
        if (!rate)
            rate = 1;
        if (v->ch != NO_CHANNEL)
            soundSetFreq(v->ch, rate);
        if (v->frames) { // played once, faster: it ends sooner (0 stays a loop)
            uint32_t left = v->frames * v->rate / rate;
            v->frames = (uint16_t)(left ? left : 1);
        }
        v->rate = rate;
    }
}

// One event at pos; returns 0 at the end of the sequence.
static int event(Player *p)
{
    if (p->pos >= p->seq_end)
        return 0;
    if (*p->pos & 0x80)
        p->status = *p->pos++;
    const uint8_t *pos = p->pos;
    int c = p->status & 0x0F;
    switch (p->status & 0xF0) {
    case 0x80:
        note_off(p, c, pos[0]);
        p->pos += 2;
        break;
    case 0x90:
        if (pos[1])
            note_on(p, c, pos[0], pos[1]);
        else
            note_off(p, c, pos[0]);
        p->pos += 2;
        break;
    case 0xA0:
        p->pos += 2;
        break;
    case 0xB0: {
        int cc = pos[0], value = pos[1];
        p->pos += 2;
        if (cc == 7 || cc == 10) {
            (cc == 7 ? p->ch_volume : p->ch_pan)[c] = value;
            voices_update(p, c);
        } else if (cc == 99 && value == 20) { // loop start
            p->loop_pos = p->pos;
            p->loop_status = p->status;
        } else if (cc == 99 && value == 30) { // loop end: back to the start
            p->pos = p->loop_pos;
            p->status = p->loop_status;
        }
        break;
    }
    case 0xC0:
        p->program[c] = *p->pos++;
        break;
    case 0xD0:
        p->pos++;
        break;
    case 0xE0:
        p->ch_bend[c] = (int16_t)((pos[0] | pos[1] << 7) - 8192);
        p->pos += 2;
        bend(p, c);
        break;
    case 0xF0:
        if (p->status == 0xFF) {
            int type = *p->pos++;
            if (type == 0x2F) { // end: start over at the loop point
                p->pos = p->loop_pos;
                p->status = p->loop_status;
                break;
            }
            if (type == 0x51) {
                set_tempo(p, p->pos[0] << 16 | p->pos[1] << 8 | p->pos[2]);
                p->pos += 3;
            }
        }
        break;
    }
    return 1;
}

static void player_frame(Player *p)
{
    if (p->state != S_PLAY)
        return;
    if (p->fade && --p->fade % 6 == 0) {
        if (!p->fade) { // faded out: stopped, a start plays it again
            player_silence(p);
            p->state = S_STOP;
            return;
        }
        voices_update(p, -1);
    }
    p->tick_acc += p->ticks_per_frame;
    int guard = 0;
    while (p->tick_acc >= (uint32_t)p->wait_ticks << 16 && guard++ < 256) {
        p->tick_acc -= (uint32_t)p->wait_ticks << 16;
        if (!event(p)) {
            p->pos = p->loop_pos;
            p->status = p->loop_status;
        }
        p->wait_ticks = varlen(p);
    }
}

// One 60 Hz step of the voices and sequences.
static void music_step(void)
{
    for (int i = 0; i < MAX_VOICES; i++)
        if (lent[i])
            lent[i]--;
    for (int i = 0; i < ALL_VOICES; i++) {
        Voice *v = &voices[i];
        if (v->ch < 0)
            continue;
        if (v->frames && --v->frames == 0) {
            v->ch = -1; // played out
            continue;
        }
        if (!envelope_step(v))
            voice_stop(v); // died away
    }
    for (int i = 0; i < PLAYERS; i++)
        player_frame(&players[i]);
    // the limiter, with this frame's new notes in
    int total = 0;
    for (int i = 0; i < MAX_VOICES; i++)
        if (voices[i].ch >= 0)
            total += voices[i].volume * voices[i].level / ENV_MAX;
    int want = total > MIX_LIMIT ? MIX_LIMIT * 256 / total : 256;
    if (want < mix_gain) {
        mix_gain = want;
        gain_hold = GAIN_HOLD;
    } else if (gain_hold) {
        gain_hold--;
    } else if (mix_gain < want) {
        mix_gain++;
    }
    for (int i = 0; i < ALL_VOICES; i++)
        if (voices[i].ch >= 0)
            voice_send(&voices[i]);
}

// ---------------------------------------------------------------- reverb
// The effects' (sound.c) of a room with reverb, by DS channel
static struct { ReverbSend send; const void *bank; } effects[16];

static void send_volume(ReverbSend *s, int volume, int pan)
{
    s->left = (uint16_t)(volume * (128 - pan) / 128);
    s->right = (uint16_t)(volume * pan / 128);
}

static void reverb_step_all(void)
{
    ReverbSend *sends[ALL_VOICES + 16];
    int n = 0, heard = 0;
    for (int i = ALL_VOICES - 1; i >= 0; i--) { // those without a channel first
        Voice *v = &voices[i];
        if (v->ch < 0 || !v->tone->wet_size || v->send.pos == REVERB_DONE)
            continue;
        v->send.step = reverb_step(v->rate / v->tone->wet_every);
        send_volume(&v->send, v->sent, v->pan);
        sends[n++] = &v->send;
        heard += v->ch == NO_CHANNEL;
    }
    for (int i = 0; i < 16; i++)
        if (effects[i].bank) {
            if (effects[i].send.pos == REVERB_DONE)
                effects[i].bank = NULL;
            else
                sends[n++] = &effects[i].send;
        }
    reverb_frame(sends, n, heard, mono);
}

// The sequencer steps 60 times a second. On the DS a thread of its own does
// it, woken by a 60 Hz timer and above the game's priority: stepped from the
// main loop (music_frame) the notes came in pairs whenever a pass took two
// frames (full rooms) and stalled while a camera or room loaded - the music
// lagged and stuttered. A recursive mutex keeps the game's calls (a new room's
// music, sce_bgm_control, the effects taking a channel) apart from it. The
// host tests (no threads) step it from music_frame as before.
#define CATCH_UP 6
#ifdef ARM9
static RMutex music_mutex;
#define MUSIC_LOCK() rmutexLock(&music_mutex)
#define MUSIC_UNLOCK() rmutexUnlock(&music_mutex)
static Thread music_thread;
static u8 music_stack[8192] __attribute__((aligned(8)));
static TickTask clock_task;
static volatile uint32_t clock_frames;
static uint32_t frames_done;
static void clock_tick(TickTask *t)
{
    (void)t;
    clock_frames++;
}
// A wake-up of threadTimerWait that comes while the thread is not waiting
// (it waits for the lock, or a sound command) is lost: one step each wake
// fell behind for good. A clock half a frame ahead counts the frames due.
static int music_thread_main(void *arg)
{
    (void)arg;
    static TickTask timer;
    frames_done = clock_frames;
    threadTimerStart(&timer, 60);
    for (;;) {
        threadTimerWait(&timer);
        MUSIC_LOCK();
        uint32_t due = clock_frames - frames_done;
        frames_done += due;
        if (due > CATCH_UP)
            due = CATCH_UP;
        while (due--)
            music_step();
        reverb_step_all();
        MUSIC_UNLOCK();
    }
    return 0;
}
#else
#define MUSIC_LOCK() ((void)0)
#define MUSIC_UNLOCK() ((void)0)
static TickTask clock_task;
static volatile uint32_t clock_frames;
static uint32_t frames_done;

static void clock_tick(TickTask *t)
{
    (void)t;
    clock_frames++;
}
#endif

// The effects have channels of their own now (sound.c): no note gives way.
static int music_yield_unlocked(void) { return 0; }

// An effect that finds its own channels busy borrows one the music is not
// using for so many frames; -1 if every music channel sounds or is lent.
static int music_lend_unlocked(int frames)
{
    voices_init();
    for (int i = 0; i < MAX_VOICES; i++)
        if (voices[i].ch < 0 && !lent[i]) {
            lent[i] = (uint16_t)(frames < 1 ? 1 : frames > 60000 ? 60000 : frames);
            return i;
        }
    return -1;
}

void music_frame(void)
{
    static int started;
    voices_init();
#ifdef ARM9
    if (!started) {
        started = 1;
        tickTaskStart(&clock_task, clock_tick, ticksFromHz(120), ticksFromHz(60)); // half a frame ahead
        threadPrepare(&music_thread, music_thread_main, NULL, &music_stack[sizeof(music_stack)], MAIN_THREAD_PRIO - 4);
        threadStart(&music_thread);
    }
    return;
#endif
    if (!started) {
        started = 1;
        tickTaskStart(&clock_task, clock_tick, ticksFromHz(60), ticksFromHz(60));
        frames_done = clock_frames;
        return;
    }
    uint32_t due = clock_frames - frames_done;
    frames_done += due;
    if (due > CATCH_UP)
        due = CATCH_UP;
    while (due--)
        music_step();
    reverb_step_all();
}

// bgm_table.bin: u8 stages, u8 first room[stages], u16 rooms, then main, sub
// per room: Leon A's, Claire A's, Leon B's, Claire B's, the extra modes' (the blocks of INIT_TBL.DAT).
// The first is the one in use, kept in RAM: sce_bgmtbl_set changes it and saves
// keep it, as the PS1's copy at 0x800cc2cc is part of its save state.
static uint8_t *table;

static uint32_t table_size;

static int table_load(void)
{
    if (!table)
        table = asset_load("nitro:/music/bgm_table.bin", &table_size);
    return table != NULL;
}

static uint8_t *table_pairs(int *bytes)
{
    if (!table_load())
        return NULL;
    int stages = table[0];
    *bytes = 2 * (table[1 + stages] | table[2 + stages] << 8);
    return table + 3 + stages;
}

void music_table_reset(int which)
{
    scale = 100; // a new game: full volume
    int bytes;
    uint32_t size = 0;
    uint8_t *again = table ? asset_load("nitro:/music/bgm_table.bin", &size) : NULL;
    if (again && size == table_size) // stays where it is: it lay in the rooms' memory otherwise
        memcpy(table, again, size);
    asset_free(again);
    uint8_t *pairs = table_pairs(&bytes);
    if (pairs && which && pairs + (which + 1) * bytes <= table + table_size)
        memcpy(pairs, pairs + which * bytes, bytes);
}

int music_table_get(uint8_t *out, int max)
{
    int bytes;
    uint8_t *pairs = table_pairs(&bytes);
    if (!pairs || bytes > max)
        return 0;
    memcpy(out, pairs, bytes);
    return bytes;
}

void music_table_put(const uint8_t *in, int max)
{
    int bytes;
    uint8_t *pairs = table_pairs(&bytes);
    if (pairs && bytes <= max)
        memcpy(pairs, in, bytes);
}

// sce_bgmtbl_set (opcode 0x57 -> FUN_80057330)
void music_table_set(int stage, int room, int main, int sub)
{
    if (!table_load() || stage < 1 || stage > table[0])
        return;
    int stages = table[0];
    int index = table[stage] + room;
    if (index >= (table[1 + stages] | table[2 + stages] << 8))
        return;
    table[3 + stages + 2 * index] = main;
    table[4 + stages + 2 * index] = sub;
}


// Room music (FUN_80055ed8). The main byte's bits 0-5 pick MAINxx, bits 6-7
// how it starts: 0 at once, else loaded and waiting for the room script's
// sce_bgm_control start. The same piece goes on across rooms; entered with a
// waiting mode it fades out instead. The sub byte's bits 0-5 pick SUB_xx (0xFF
// none), bit 6 / 7 make its first / second sequence wait (FUN_80056828, the
// others start at once, FUN_8005631c); a new main reloads it as well.
static void music_entry(int entry, int sub_entry);

// the room's main and sub bytes from the table; 0 if it has none
static int room_entry(int stage, int room, int *entry, int *sub_entry)
{
    if (!table_load())
        return 0;
    int stages = table[0];
    if (stage < 1 || stage > stages)
        return 0;
    int rooms = table[1 + stages] | table[2 + stages] << 8;
    int index = table[stage] + room; // first room of the stage + room
    if (index >= rooms)
        return 0;
    *entry = table[3 + stages + 2 * index];
    *sub_entry = table[4 + stages + 2 * index];
    return 1;
}

static void music_room_unlocked(int stage, int room)
{
    int entry, sub_entry;
    if (room_entry(stage, room, &entry, &sub_entry))
        music_entry(entry, sub_entry);
}

// The files music_entry will load, read now without the lock (the game's
// thread is the only one that changes current_main / current_sub). The banks
// they replace go first (under the lock, quickly), as music_entry frees them
// anyway: read beside them, the new ones split the heap, and a room's big
// enemy sound bank (207's: 260 KB) found no room left - its zombies were mute.
static void music_unload_unlocked(int main, int sub);
static void music_preload(int entry, int sub_entry)
{
    char path[40];
    int reloaded = entry == 0xFF && current_main >= 0;
    int load_main = entry != 0xFF && ((entry & 0x3F) != current_main || !main_bank.data);
    if (load_main)
        reloaded = 1;
    int sub = sub_entry == 0xFF ? -1 : sub_entry & 0x3F;
    int load_sub = sub >= 0 && (sub != current_sub || reloaded);
    if (load_main || load_sub || reloaded) {
        MUSIC_LOCK();
        music_unload_unlocked(load_main || entry == 0xFF, 1);
        MUSIC_UNLOCK();
    }
    if (load_main) {
        snprintf(path, sizeof(path), "nitro:/music/main%02x.bin", entry & 0x3F);
        preload_file(path);
    }
    if (load_sub) {
        snprintf(path, sizeof(path), "nitro:/music/sub_%02x.bin", sub);
        preload_file(path);
    }
}

// A pair the way the room table gives it, without a room (the ending's
// FUN_80056410 with its own u16: main | sub << 8, 0xFF none)
static void music_pair_unlocked(int main, int sub) { music_entry(main, sub); }

static void music_entry(int entry, int sub_entry)
{
    int reloaded = 0;
    char path[40];
    Player *m = &players[P_MAIN];
    if (entry == 0xFF) {
        if (current_main >= 0)
            reloaded = 1;
        main_unload();
    } else if ((entry & 0x3F) == current_main && main_bank.data) {
        if (!(entry >> 6)) { // still waiting from the last room, or stopped: this one starts it
            if (m->state == S_STOP)
                player_rewind(m);
            if (m->state == S_WAIT || m->state == S_STOP)
                m->state = S_PLAY;
        } else if (m->state == S_PLAY && !m->fade) {
            m->fade = FADE_FRAMES;
        }
    } else {
        reloaded = 1;
        sub_unload(); // the PS1 frees the subs before it loads a main
        main_unload();
        snprintf(path, sizeof(path), "nitro:/music/main%02x.bin", entry & 0x3F);
        if (bank_load(&main_bank, path, MUSIC_MAGIC, 16)) {
            const uint32_t *h = (const uint32_t *)main_bank.data;
            player_set(m, &main_bank, h[1], h[2], (entry >> 6) ? S_WAIT : S_PLAY);
            current_main = entry & 0x3F;
        }
    }
    int sub = sub_entry == 0xFF ? -1 : sub_entry & 0x3F;
    if (sub != current_sub || reloaded) {
        sub_unload();
        if (sub < 0)
            return;
        snprintf(path, sizeof(path), "nitro:/music/sub_%02x.bin", sub);
        if (!bank_load(&sub_bank, path, MUSIC_MAGIC2, 24))
            return;
        const uint32_t *h = (const uint32_t *)sub_bank.data;
        player_set(&players[P_SUB1], &sub_bank, h[1], h[2], (sub_entry & 0x40) ? S_WAIT : S_PLAY);
        player_set(&players[P_SUB2], &sub_bank, h[4], h[5], (sub_entry & 0x80) ? S_WAIT : S_PLAY);
        current_sub = sub;
    } else {
        for (int i = 0; i < 2; i++) {
            Player *s = &players[P_SUB1 + i];
            if ((sub_entry & (0x40 << i)) && s->state == S_PLAY && !s->fade)
                s->fade = FADE_FRAMES;
        }
    }
}

// sce_bgm_control (opcode 0x51 -> FUN_8005702c): id 0 = the main music, 1 and
// 2 the sub's two sequences; operation 0 nop, 1 start, 2 stop, 3 resume, 4
// pause, 5 fade out (90 frames); type 0 = the whole bank (VAB header volume
// and pan), n = program n - 1 (the main's bank for id 0, else the sub's). The
// last two bytes are volume and pan, each stored minus 1; 0 leaves the value
// as it is (sce_bgm_control 0, 2, 0, 0, 0 only stops).
static void music_control_unlocked(int id, int op, int type, int volume, int pan)
{
    if (id < 0 || id >= PLAYERS)
        return;
    Player *p = &players[id];
    if (p->state != S_NONE) {
        if (op == 1 || op == 3) { // start / resume
            if (p->state == S_STOP)
                player_rewind(p);
            p->state = S_PLAY;
            p->fade = 0;
        } else if (op == 4 && p->state == S_PLAY) { // pause: silent, resumes where it was
            player_silence(p);
            p->state = S_PAUSE;
        } else if (op == 2) { // stopped, not gone: its bank stays, a start replays it
            player_silence(p);
            p->state = S_STOP;
        } else if (op == 5 && p->state == S_PLAY && !p->fade) {
            p->fade = FADE_FRAMES;
        }
    }
    Bank *b = id == P_MAIN ? &main_bank : &sub_bank;
    uint8_t *v = type == 0 ? &b->vol : type <= PROGRAMS ? &b->prog_vol[type - 1] : NULL;
    uint8_t *pn = type == 0 ? &b->pan : type <= PROGRAMS ? &b->prog_pan[type - 1] : NULL;
    if (v && volume)
        *v = volume - 1 > 127 ? 127 : volume - 1;
    if (pn && pan)
        *pn = pan - 1 > 127 ? 127 : pan - 1;
    if (volume || pan)
        voices_update(NULL, -1);
}

// the game's entry points, apart from the music thread
void music_duck(int on) { MUSIC_LOCK(); music_duck_unlocked(on); MUSIC_UNLOCK(); }
void music_scale(int percent)
{
    MUSIC_LOCK();
    int s = percent < 0 ? 0 : percent > 100 ? 100 : percent;
    if (s != scale) {
        scale = s;
        voices_update(NULL, -1);
    }
    MUSIC_UNLOCK();
}
void music_settings(int percent, int one_channel)
{
    MUSIC_LOCK();
    voices_init(); // called at boot: until then every voice seems to play on channel 0
    bgm_volume = percent;
    mono = one_channel;
    voices_update(NULL, -1);
    MUSIC_UNLOCK();
}
int music_volume(void) { return bgm_volume; }
void music_stop(void) { MUSIC_LOCK(); music_stop_unlocked(); MUSIC_UNLOCK(); }
int music_yield(void) { MUSIC_LOCK(); int r = music_yield_unlocked(); MUSIC_UNLOCK(); return r; }
int music_lend(int frames) { MUSIC_LOCK(); int r = music_lend_unlocked(frames); MUSIC_UNLOCK(); return r; }
// An effect on DS channel ch feeds the reverb (bank NULL: the one there does not)
void music_reverb_effect(int ch, const void *bank, const void *data, uint32_t samples, int sixteen, int rate, int volume, int pan)
{
    MUSIC_LOCK();
    effects[ch].bank = bank;
    if (bank) {
        ReverbSend *s = &effects[ch].send;
        *s = (ReverbSend){ .data = data, .size = samples, .loop = REVERB_ONCE, .wide = (uint8_t)sixteen,
                           .step = reverb_step((uint32_t)rate) };
        send_volume(s, volume << 4, pan);
    }
    MUSIC_UNLOCK();
}
// ... its bank is freed
void music_reverb_forget(const void *bank)
{
    MUSIC_LOCK();
    for (int i = 0; i < 16; i++)
        if (effects[i].bank == bank)
            effects[i].bank = NULL;
    MUSIC_UNLOCK();
}
void music_room_files(int stage, int room)
{
    int entry, sub_entry;
    if (room_entry(stage, room, &entry, &sub_entry))
        music_preload(entry, sub_entry);
}
void music_room(int stage, int room)
{
    music_room_files(stage, room);
    MUSIC_LOCK();
    music_room_unlocked(stage, room);
    MUSIC_UNLOCK();
    preload_drop(); // what was not taken
}
void music_pair(int main, int sub)
{
    music_preload(main, sub);
    MUSIC_LOCK();
    music_pair_unlocked(main, sub);
    MUSIC_UNLOCK();
    preload_drop();
}
void music_control(int id, int op, int type, int volume, int pan)
{
    MUSIC_LOCK();
    music_control_unlocked(id, op, type, volume, pan);
    MUSIC_UNLOCK();
}
