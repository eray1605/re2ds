// Host test: source/reverb.c against the SPU's own calculation (psx-spx "SPU Reverb Formula", 16-bit
// steps at 22050 Hz, libspu's preset 3). The same sounds go through both; compared are how alike the
// two are, how loud each band is, and when the echoes come.
// Build: cc -O1 -g -fsanitize=undefined -Itests/stubs -Isource tests/reverb_host.c -o build/reverb_host -lm
// Run:   ./build/reverb_host [0-2]   (the sound in the middle, left, right; ends with "0 wrong")
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <nds.h>
#include "host_sound.h"
#include "../source/reverb.c"

// ------------------------------------------------------------ the SPU
#define SPU_LEN 9248
static const uint16_t P[32] = {
    0x00B1, 0x007F, 0x70F0, 0x4FA8, 0xBCE0, 0x4510, 0xBEF0, 0xB4C0, 0x5280, 0x4EC0, 0x0904, 0x076B, 0x0824, 0x065F, 0x07A2, 0x0616,
    0x076C, 0x05ED, 0x05EC, 0x042E, 0x050F, 0x0305, 0x0462, 0x02B7, 0x042F, 0x0265, 0x0264, 0x01B2, 0x0100, 0x0080, 0x8000, 0x8000 };
static int16_t spu[SPU_LEN];
static int spu_pos;
#define M(a) spu[(spu_pos + (a) + 2 * SPU_LEN) % SPU_LEN]
#define V(i) ((int16_t)P[i])
#define A(i) (P[i] * 4)
static void spu_wall(int to, int in, int from)
{
    int o = M(A(to) - 1), t = sat16(in + ((M(A(from)) * V(7)) >> 15));
    M(A(to)) = (int16_t)sat16((int)(((int64_t)(t - o) * V(2)) >> 15) + o);
}
static void spu_step(int l, int r, int *o)
{
    l = sat16(-l), r = sat16(-r);
    spu_wall(10, l, 16), spu_wall(11, r, 17), spu_wall(18, l, 25), spu_wall(19, r, 24);
    for (int s = 0; s < 2; s++) {
        int64_t a = (int64_t)V(3) * M(A(12 + s)) + V(4) * M(A(14 + s)) + V(5) * M(A(20 + s)) + V(6) * M(A(22 + s));
        int v = sat16((int)(a >> 15));
        for (int i = 0; i < 2; i++) {
            int at = A(26 + 2 * i + s), old = M(at - A(i));
            v = sat16(v - ((V(8 + i) * old) >> 15));
            M(at) = (int16_t)v;
            v = sat16(((v * V(8 + i)) >> 15) + old);
        }
        o[s] = v * 0x4080 >> 15;
    }
    spu_pos = (spu_pos + 1) % SPU_LEN;
}

// ------------------------------------------------------------ the comparison
#define SECS 3
#define N (22050 * SECS)
static double ref[2][N], got[2][N + OUT];
static int8_t src[N];           // the sound, at 22 kHz

static double band(const double *x, int n, double lo, double hi) // energy between two frequencies
{
    double e = 0;
    for (double f = lo; f < hi; f *= 1.03) {
        double c = 0, s = 0, w = 6.283185307 * f / 22050, cw = cos(w), sw = sin(w), a = 1, b = 0;
        for (int i = 0; i < n; i++) {
            c += x[i] * a, s += x[i] * b;
            double t = a * cw - b * sw;
            b = a * sw + b * cw, a = t;
        }
        e += (c * c + s * s) * f;
    }
    return e;
}

int main(int argc, char **argv)
{
    int wrong = 0;
    // bursts of noise below 3.5 kHz, as a played sample: 60 ms, three of them in half a second
    double lp[4] = { 0 };
    srand(3);
    for (int i = 0; i < N; i++) {
        double x = (i % 4000) < 1300 && i < 12000 ? (rand() % 2001 - 1000) / 1000.0 * 118 : 0;
        for (int k = 0; k < 4; k++)
            x = lp[k] += (x - lp[k]) * 0.55;
        src[i] = (int8_t)lrint(x);
    }
    for (int where = argc > 1 ? atoi(argv[1]) : 0; where < (argc > 1 ? atoi(argv[1]) + 1 : 3); where++) {
        int pan = where == 0 ? 64 : where == 1 ? 0 : 128, volume = 640;
        memset(spu, 0, sizeof(spu)), memset(got, 0, sizeof(got));
        for (int i = 0; i < N; i++) {
            int o[2], x = src[i] * 256 * volume / 2048;
            spu_step(x * (128 - pan) / 128, x * pan / 128, o);
            ref[0][i] = o[0], ref[1][i] = o[1];
        }
        // what the DS plays: its own clock reads the rings, the music's thread fills them at 60 Hz
        ReverbSend s = { .data = src, .size = N, .loop = REVERB_ONCE, .step = reverb_step(22049),
                         .left = (uint16_t)(volume * (128 - pan) / 128), .right = (uint16_t)(volume * pan / 128) };
        ReverbSend *sends[1] = { &s };
        // 1.6 s of nothing first: it runs, and the last sound has died away
        ReverbSend none = { .data = src, .size = 1, .loop = REVERB_ONCE, .step = 1, .left = 1 }, *nones[1] = { &none };
        u64 t0 = 0;
        for (int f = 0; f < 60 * (SECS + 2); f++) {
            host_ticks += TICK_FREQ / 60 + (f % 3 == 0);
            if (f == 110)
                t0 = host_ticks;
            // the thread gets to it up to 6 ms late
            u64 wait = f > 100 ? (u64)(rand() % 6) * TICK_FREQ / 1000 : 0;
            host_ticks += wait;
            uint32_t heard = (uint32_t)((host_ticks - host_started) * 32 / TIMER);
            static uint32_t taken;
            if (f == 0)
                taken = heard;
            for (; taken != heard; taken++) { // played since the last time
                double when = (double)taken * TIMER / 32 + (double)host_started - (double)t0;
                int i = f >= 110 ? (int)floor(when * 22050 / TICK_FREQ) : -1;
                if (i >= 0 && i < N)
                    for (int c = 0; c < 2; c++)
                        got[c][i] = out[c][taken & (OUT - 1)];
            }
            if (f < 3)
                reverb_frame(nones, 1, 0, 0);
            else
                reverb_frame(sends, f >= 110, 0, 0);
            host_ticks -= wait;
        }
        for (int c = 0; c < 2; c++) {
            double best = -1, er = 0, eg = 0;
            int lag = 0;
            for (int d = -250; d <= 250; d++) {
                double x = 0;
                for (int i = 400; i < N / 2; i++)
                    x += ref[c][i] * got[c][i + d];
                if (x > best)
                    best = x, lag = d;
            }
            for (int i = 0; i < N; i++)
                er += ref[c][i] * ref[c][i], eg += got[c][i] * got[c][i];
            double alike = best / sqrt(er * eg), db = 10 * log10(eg / er);
            printf("pan %3d %s: alike %.3f, %+.1f ms, loudness %+.1f dB; bands", pan, c ? "right" : "left ", alike, lag / 22.05, db);
            static const double edge[] = { 100, 300, 900, 1800, 3500 };
            for (int b = 0; b < 4; b++) {
                double d = 10 * log10(band(got[c], N / 2, edge[b], edge[b + 1]) / band(ref[c], N / 2, edge[b], edge[b + 1]));
                printf(" %+.1f", d);
                wrong += fabs(d) > 1.5;
            }
            printf("\n");
            wrong += alike < 0.9 || fabs(lag / 22.05) > 9 || fabs(db) > 1;
        }
    }
    printf("late %u, over %d\n", reverb_late(), reverb_over);
    wrong += reverb_late() != 0 || reverb_over;
    printf("%d wrong\n", wrong);
    return wrong != 0;
}
