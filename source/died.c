// re2ds - what lies behind the dead (DIEDEMO.BIN 0x80191490, 0x801914EC; docs/engine-notes.md 8)
//
// The writing is a grid of 16 x 16 fields, 480 x 176 units, seen from above through a camera of its
// own: 1008 over the ground, 208 to the screen. It comes up from 530 to 671, brightest in the
// middle, then its lower edge drips, and at last it goes away in rings of waves. The blood is the
// same grid drawn three times, one after the other, each coming up in a few ticks; it runs down
// and fades as the writing comes.
#include "died.h"

#include <nds.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "assets.h"
#include "sound.h"

#define DIED_MAGIC 0x31454944   // "DIE1"
typedef struct {
    uint32_t magic;
    uint16_t palette[256];      // the blood's, from HUES on the writing's
} DiedHeader;                   // then 48 KB, LZ77 packed: the blood 256 x 128, the writing 256 x 64
#define HUES 248
#define BLOOD_BYTES (256 * 128)
#define TEXT_BYTES (256 * 64)

#define GRID 17
#define BLOOD_TICKS 101
static int tex = -1;
static void *sound;
static struct {
    int on, blood;              // blood: ticks of it left, 0 = none (more)
    int phase, t, delay;
    int speed, hold;            // of its coming up: units a tick, ticks until one less
    int16_t y[GRID][GRID], z[GRID][GRID]; // [column][row]
    uint8_t dist[GRID][GRID];   // from its middle
    uint8_t light[GRID][GRID];
} text;

int died_load(const char *path, int texture)
{
    char snd[40];
    tex = -1;
    text.on = 0;
    snprintf(snd, sizeof(snd), "%.*s_snd.bin", (int)strlen(path) - 4, path);
    died_free();
    sound = sound_bank_load(snd);
    DiedHeader *h = asset_load(path, NULL);
    uint8_t *raw = h && h->magic == DIED_MAGIC && texture >= 0 ? malloc(BLOOD_BYTES + TEXT_BYTES) : NULL;
    if (raw) {
        decompress(h + 1, raw, LZ77);
        DC_FlushRange(raw, BLOOD_BYTES + TEXT_BYTES);
        DC_FlushRange(h, sizeof(*h));
        glBindTexture(0, texture);
        glColorSubTableEXT(0, 0, 256, 0, 0, h->palette);
        game_texture_write(glGetTexturePointer(texture), raw, BLOOD_BYTES + TEXT_BYTES);
        tex = texture;
        free(raw);
    }
    asset_free(h);
    return tex >= 0;
}

void died_free(void)
{
    if (sound)
        sound_bank_free(sound);
    sound = NULL;
}

static int root(int v)
{
    int r = 0;
    while ((r + 1) * (r + 1) <= v)
        r++;
    return r;
}

void died_start(int blood) // 0x801915B4
{
    text.on = 1;
    text.blood = blood ? BLOOD_TICKS : 0;
    text.phase = text.t = 0;
    text.delay = blood ? 52 : 22;
    text.speed = 15;
    text.hold = 1;
    for (int c = 0; c < GRID; c++)
        for (int r = 0; r < GRID; r++) {
            int dx = 240 - c * 30, dz = 80 - r * 11, d = root(dx * dx + dz * dz);
            text.y[c][r] = 530;
            text.z[c][r] = (int16_t)(r * 11 + 8);
            text.dist[c][r] = d > 255 ? 255 : d;
            text.light[c][r] = 32;
        }
    if (blood && sound)
        sound_play_flat(sound, 0);
}

static void text_comes(void) // 0x80191A6C
{
    if (++text.t < text.delay)
        return;
    for (int c = 0; c < GRID; c++)
        for (int r = 0; r < GRID; r++) {
            text.y[c][r] += text.speed;
            int l = text.light[c][r] + (255 - text.dist[c][r]) / 28;
            text.light[c][r] = l > 250 ? 250 : l;
        }
    if (--text.hold <= 0) {
        text.hold = text.speed == 4 ? 3 : text.speed == 3 ? 5 : text.speed == 2 ? 8 : 1;
        text.speed -= text.speed > 0;
    }
    if (text.t > text.delay + 48) {
        text.phase = 1;
        text.t = 0;
    }
}

static void text_drips(void) // 0x80192098
{
    for (int c = 0; c < GRID; c++) {
        if (c & 1)
            text.z[c][15] += rand() & 1;
        else if (text.t & 1)
            for (int r = 12; r < GRID; r++)
                text.z[c][r] += rand() & 1;
    }
    if (++text.t >= 61) {
        text.phase = 2;
        text.t = 0;
    }
}

static void text_waves(void) // 0x8019241C
{
    for (int c = 0; c < GRID; c++)
        for (int r = 0; r < GRID; r++) {
            int d = text.dist[c][r], l = text.light[c][r] - ((255 - d) >> 5);
            int32_t s = sinLerp((int16_t)((d * 64 - text.t * 128) * 8)) >> 6;
            text.y[c][r] = (int16_t)(671 + s * text.t / (d * 20 / 255 + 80));
            text.light[c][r] = l < 0 ? 0 : l;
        }
    if (++text.t >= 201)
        text.on = 0;
}

void died_tick(void)
{
    if (!text.on)
        return;
    if (text.blood)
        text.blood--;
    if (text.phase == 0)
        text_comes();
    else if (text.phase == 1)
        text_drips();
    else
        text_waves();
}

// ---------------------------------------------------------------- drawing
// its camera, for vertices in whole units: x and z to the screen (320 x 240 there), y the distance.
// The depth is the same everywhere, just before the farthest there is.
#define SCALE 16
static void camera(int32_t depth) // of 4096
{
    m4x4 m = { { 0 } };
    m.m[0] = SCALE * 4096 * 208 / 160;
    m.m[4 + 2] = -SCALE * depth;
    m.m[4 + 3] = -SCALE * 4096;
    m.m[8 + 1] = -SCALE * 4096 * 208 / 120;
    m.m[12 + 0] = -240 * SCALE * 208 / 160;
    m.m[12 + 1] = 88 * SCALE * 208 / 120;
    m.m[12 + 2] = 1008 * SCALE * depth / 4096;
    m.m[12 + 3] = 1008 * SCALE;
    glLoadMatrix4x4(&m);
}

// The writing's texels: A5I3 at the end of the same texture, with the end of its palette. (libnds
// knows one format and one palette per texture.)
static void text_texture(void)
{
    uint32_t texels = ((uint32_t)glGetTexturePointer(tex) + BLOOD_BYTES) >> 3 & 0xFFFF;
    glBindTexture(0, tex);
    int palette = 0; // in units of 16 bytes
    glGetColorTableParameterEXT(0, GL_COLOR_TABLE_FORMAT_EXT, &palette);
    GFX_TEX_FORMAT = texels | TEXTURE_SIZE_256 << 20 | TEXTURE_SIZE_64 << 23 | GL_RGB8_A5 << 26 | TEXGEN_TEXCOORD;
    GFX_PAL_FORMAT = palette + HUES / 8;
}

static void corner(int u, int v, int x, int y, int z)
{
    GFX_TEX_COORD = TEXTURE_PACK(u << 4, v << 4);
    glVertex3v16((int16_t)x, (int16_t)y, (int16_t)z);
}

static const uint8_t around[4][2] = { { 0, 0 }, { 0, 1 }, { 1, 1 }, { 1, 0 } }; // column, row

static void text_draw(void)
{
    text_texture();
    for (int c = 0; c < GRID - 1; c++)
        for (int r = 0; r < GRID - 1; r++) {
            int most = 0;
            for (int k = 0; k < 4; k++) {
                int l = text.light[c + around[k][0]][r + around[k][1]];
                most = l > most ? l : most;
            }
            if (most < 8)
                continue;
            // the PS1 adds it to the picture: as bright as it is, it covers what lies behind
            glPolyFmt(POLY_ALPHA(most >= 248 ? 31 : most >> 3) | POLY_CULL_NONE | POLY_ID(40));
            glBegin(GL_QUADS);
            for (int k = 0; k < 4; k++) {
                int i = c + around[k][0], j = r + around[k][1], l = text.light[i][j] * 255 / most;
                glColor3b(l, l, l);
                corner(16 * i, 4 * j, i * 30, text.y[i][j], text.z[i][j]);
            }
            glEnd();
        }
}

static void blood_draw(void) // 0x801928C0
{
    static const struct { int16_t x, z, from, up, y, ticks, last; } splash[3] = {
        { 90, 0, 0, 14, 360, 5, 600 }, { 260, -112, 4, 14, 200, 5, 440 }, { -270, -84, 9, 10, 160, 3, 320 },
    };
    int left = text.blood, now = BLOOD_TICKS - 1 - left;
    glBindTexture(0, tex);
    for (int n = 0; n < 3; n++) {
        int t = now - splash[n].from;
        if (t <= 0 && n)
            continue;
        int up = t < splash[n].ticks, y = up ? splash[n].y + splash[n].up * t * t : splash[n].last;
        int light = up ? 40 * t : 200, alpha = 31;
        if (left <= 40) { // half of it with half of what is behind, below 20 all of it
            light = 3 * left * (left < 20 ? 2 : 1);
            alpha = 16;
        }
        if (light <= 0)
            continue;
        light = light * 255 / 200;
        camera(4060 + 4 * n);
        glPolyFmt(POLY_ALPHA(alpha) | POLY_CULL_NONE | POLY_ID(41 + n));
        glColor3b(light, light, light);
        glBegin(GL_QUADS);
        for (int c = 0; c < GRID - 1; c += 2) {
            // it runs down, each strip at its own speed (0x80192D48)
            int run = now < 21 ? 0 : (cosLerp((int16_t)(c * 64 * 8)) + cosLerp((int16_t)((n * 7 + c) * 256 * 8)) + 4096)
                                     / 320 * (now - 20);
            int kind = c >> 1 & 3;
            int side[2] = { kind == 2 ? 320 : 640, kind == 1 ? 320 : 640 }; // left, right
            for (int r = 0; r < GRID - 1; r++)
                for (int k = 0; k < 4; k++) {
                    int i = c + 2 * around[k][0], j = r + around[k][1];
                    int z = text.z[i][j] + splash[n].z + run * (j + 1) / side[around[k][0]];
                    if (j == 16)
                        z += run >> 4;
                    corner(16 * i, 8 * j, i * 30 + splash[n].x, y, 2 * z);
                }
        }
        glEnd();
    }
}

void died_draw(void)
{
    if (!text.on || tex < 0)
        return;
    glMatrixMode(GL_PROJECTION);
    glPushMatrix();
    glMatrixMode(GL_MODELVIEW);
    glPushMatrix();
    glLoadIdentity();
    glMatrixMode(GL_PROJECTION);
    if (text.blood)
        blood_draw();
    if (text.phase || text.t >= text.delay) {
        camera(4050);
        text_draw();
    }
    glPopMatrix(1);
    glMatrixMode(GL_MODELVIEW);
    glPopMatrix(1);
    glBindTexture(0, 0);
}
