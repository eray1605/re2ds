// re2ds - room effect sprites (see roomfx.h).
#include <nds.h>
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "assets.h"
#include "roomfx.h"
#include "script.h"

#define ROOMFX_MAGIC 0x32455252  // "RRE2"
#define MAX_EFFECTS 8
#define MAX_PALETTES 4
#define MAX_INSTANCES 96        // as the PS1 (0x800d0838, 124 bytes each)
// The PS1 draws a texel size * scale / 4096 * 16 units wide (0x8007339c: size
// * the camera's distance / (16 * depth) on the screen)
#define WORLD_PER_TEXEL 16
#define TOWARD_CAMERA 300
#define TEX_BUDGET (96 * 1024)    // texture memory for the room's effects (enemies need theirs; only rooms
                                  // 108, 109 and 601 can use more than 64 KB)
#define FX_POLY_ID 40             // .. 59: the DS does not blend translucent polygons of one id with each other
// The core effects use two texture pages (CORE01.TIM halves): they share
// them, so at most 64 KB, uploaded when first used

typedef struct {
    uint8_t id, palettes, frames, sprites, subs, log2;
    uint16_t tpage;               // bits 5-6: how its semi-transparent parts blend
    uint32_t offset;
} EffectEntry;

typedef struct { uint8_t sprite, count, time, size; } Frame; // time 255: go to frame <sprite>, 0: end
typedef struct { uint8_t u, v; int8_t x, y; } Sprite;
// One step of a part's program (24 bytes, as on the disc)
typedef struct {
    uint8_t a, b;                 // the handlers: a before all are moved, b after its place is known
    uint8_t p2, p3;               // for them (mostly: the first frame, a time)
    uint16_t sx, sy;              // scale, 4096 = 1
    int8_t ax, ay, az;            // added to the speed each tick
    uint8_t next;                 // steps on at the change (or a handler)
    int16_t vx, vy, vz;           // speed
    uint16_t w18, w20, w22;       // for the handlers (mostly: flags, texture page bits, a range)
} Record;
#define FX_ANIMATED 0x0001
#define FX_MOVED 0x0002
#define FX_TURNED 0x0200          // a flat quad with its own angles, not facing the camera
#define FX_OWN_WAY 0x0400         // moves along its owner's axes, not along its direction
#define FX_FOLLOWS 0x0800         // stays with its owner (FUN_8001d278)
#define FX_BLENDED 0x1000
#define FX_SHOWN 0x2000
#define FX_AGAIN 0x4000
#define FX_ON 0x8000
#define LIE_TICKS 60
#define GRAVITY 6                  // as effect.c
// A thrown casing moves by its movement entry (FUN_8001d070: the speed
// +0x0c..0x10 grows by the bytes +8..10 each frame; CORE00.ESP effect 2:
// 0, +10, 0) and bounces on the floor (FUN_8002038c, the entry's floor
// handler 0x2c): back up at 40 % of its speed, on at 60 %; on a wall
// (FUN_8002047c, handler 0x2d) its way along turns round. Each contact plays
// FUN_80057364(u16 +0x12 << 16 | 1). +0x12 is in
// the effect's movement entry (CORE00.ESP effect 2, copied by FUN_8001b8fc):
// 0x0102 for the handgun casing (sub 0), 0x0109 for the shotgun shell (sub 2),
// i.e. bank 1 (the weapon's ARMSnn) sound 2 / 9. Here only the first contact
// plays it, once a shot: the later bounces stay quiet.
#define THROWN_GRAVITY 10
// Movement steps per game tick. By the code above a casing thrown from the
// hand (about 2770 up) lands after some 29 ticks (1.2 s), but in the original
// its clink is heard right after the shot: two steps a tick (as at 50 Hz),
// set by ear against the PS1 game until the cause is found.
#define THROWN_STEPS 2
#define BOUNCE_UP 40
#define BOUNCE_ON 60
#define BOUNCE_MIN 40              // slower than this it stays down (about 3 clicks)

typedef struct {
    const EffectEntry *e;
    const uint16_t *palette;      // palettes x 16 colours
    const Frame *frames;
    const Sprite *sprites;
    const uint16_t *subs;         // the table of the sub effects
    const uint8_t *texels;
    int tex;                      // GL name, 0 = not uploaded
    int pal[MAX_PALETTES];        // palette holders (glAssignColorTable)
    uint8_t failed;
    uint8_t strength[MAX_PALETTES]; // glow(): the palette's brightest colour, 31 = full
    int8_t owner;                 // core effect whose texture (the same page) this one uses, -1 = own
} Effect;

typedef struct {
    Record rec;                   // a copy: the handlers change it
    const Record *program;
    uint8_t steps, step;
    uint8_t active, thrown;       // thrown: roomfx_throw (casings), lies a while after landing
    uint8_t effect, id, type, row;
    uint8_t lender;               // the effect whose palettes row counts in (palette_row)
    uint8_t frame, timer;
    uint8_t parent;               // the first part's instance + 1: the others end with it
    uint8_t state;                // +0x1b, for the handlers
    uint8_t held;                 // the engine moves it (roomfx_set_pos)
    uint8_t handle;               // sce_espr_on2's number for sce_espr_kill2, 0 none
    uint8_t scripted;             // started by sce_espr_on: owner below
    int8_t owner_kind, owner_index; // its bytes 4 / 5 (0x80052db4: the world, Leon, ...)
    uint16_t flags;               // FX_...
    uint16_t size, tpage;
    int16_t dir;                  // RE2 units
    int16_t time, bounce;         // +0x42, +0x4a, for the handlers
    int16_t turn[3];              // FX_TURNED: angles in the owner's frame (RE2 units)
    int32_t local[3], moved[3];   // the place in the owner's frame, and how far it has moved
    int32_t floor;                // under it when it was started; thrown: lands here
    int16_t m[3][3];              // the owner's axes (4096 = 1) and place
    int32_t t[3];
    int32_t x, y, z;              // in the room
    int32_t px, py, pz;           // a tick ago
    int32_t vx, vy, vz;           // thrown
    uint8_t lying;                // thrown: ticks left on the floor
    uint8_t sound;                // thrown: weapon sound on each floor contact
} Instance;

// effects[0 .. num_effects) are the room's, then the core ones (CORE00.ESP)
static uint8_t *data, *core_data;
static Effect effects[2 * MAX_EFFECTS];
static int num_effects, num_core, tex_used;

static int parse(uint8_t *blob, uint32_t size, Effect *out, int max)
{
    if (!blob || size < 8 || *(uint32_t *)blob != ROOMFX_MAGIC)
        return 0;
    int n = *(uint16_t *)(blob + 4);
    if (n > max)
        n = max;
    for (int i = 0; i < n; i++) {
        Effect *f = &out[i];
        memset(f, 0, sizeof(*f));
        f->owner = -1;
        f->e = (const EffectEntry *)(blob + 8) + i;
        const uint8_t *p = blob + f->e->offset;
        f->palette = (const uint16_t *)p;
        p += f->e->palettes * 32;
        f->frames = (const Frame *)p;
        p += f->e->frames * 4;
        f->sprites = (const Sprite *)p;
        p += f->e->sprites * 4;
        f->subs = (const uint16_t *)p;
        for (int k = f->e->subs ? f->e->subs - 1 : -1; k >= 0; k = -1) { // the texels follow the last one
            p += f->subs[k] * 4;
            int parts = *(const uint16_t *)p;
            for (p += 4; parts > 0; parts--)
                p += 4 + *(const uint16_t *)p * sizeof(Record);
        }
        f->texels = p;
    }
    DC_FlushRange(blob, size);
    return n;
}

static int brightest(uint16_t c)
{
    int r = c & 31, g = c >> 5 & 31, b = c >> 10 & 31;
    return r > g ? (r > b ? r : b) : (g > b ? g : b);
}

// Most effects are only added to (or subtracted from) the picture on the PS1: what is nearly black
// in them is not to be seen. The DS blends by an alpha, which made boxes of it. So an effect that
// is never drawn another way loses its darkest colours and gets a dim palette brightened, to be
// drawn with less alpha. Effects that share a page (group) keep what one of them needs.
#define GLOW_CUT 7                // of 31
static int glows(const Effect *f)
{
    int blended = 0;
    for (int s = 0; s < f->e->subs; s++) {
        const uint8_t *p = (const uint8_t *)f->subs + f->subs[s] * 4;
        int parts = *(const uint16_t *)p;
        for (p += 4; parts > 0; parts--) {
            int steps = *(const uint16_t *)p;
            const Record *r = (const Record *)(p + 4);
            for (int k = 0; k < steps; k++) {
                if ((r[k].w18 & (FX_ON | FX_SHOWN)) != (FX_ON | FX_SHOWN) || r[k].b == 0x44 || r[k].a == 0x08)
                    continue;     // (0x08 has angles there)
                if (!(r[k].w18 & FX_BLENDED) || !((f->e->tpage | r[k].w20) >> 5 & 3))
                    return 0;
                blended = 1;
            }
            p += 4 + steps * sizeof(Record);
        }
    }
    return blended;
}

static void glow(Effect *group, int count, int first)
{
    int level[16] = { 0 };
    const uint8_t *texels = group[first].texels;
    int bytes = 128 << group[first].e->log2;
    for (int i = first; i < count; i++) {
        Effect *f = &group[i];
        int rows = f->e->palettes < MAX_PALETTES ? f->e->palettes : MAX_PALETTES;
        if (i != first && f->owner != first)
            continue;
        int on = glows(f);
        for (int r = 0; r < rows; r++) {
            uint16_t *pal = (uint16_t *)f->palette + 16 * r;
            int most = 0;
            for (int c = 1; c < 16; c++)
                most = brightest(pal[c]) > most ? brightest(pal[c]) : most;
            f->strength[r] = on && most ? (uint8_t)most : 31;
            for (int c = 1; c < 16 && most; c++) {
                int l = on ? brightest(pal[c]) * 31 / most : 31;
                level[c] = l > level[c] ? l : level[c];
                if (on)
                    pal[c] = (uint16_t)((pal[c] & 0x8000) | (pal[c] & 31) * 31 / most |
                                        ((pal[c] >> 5 & 31) * 31 / most) << 5 | ((pal[c] >> 10 & 31) * 31 / most) << 10);
            }
        }
    }
    int cut = 0;
    for (int c = 1; c < 16; c++)
        cut |= (level[c] < GLOW_CUT) << c;
    if (!cut)
        return;
    uint8_t *t = (uint8_t *)texels;
    for (int k = 0; k < bytes; k++) {
        if (cut >> (t[k] & 15) & 1)
            t[k] &= 0xF0;
        if (cut >> (t[k] >> 4) & 1)
            t[k] &= 0x0F;
    }
    DC_FlushRange(t, bytes);
}

static Instance inst[MAX_INSTANCES];
static uint8_t next_handle;      // the number the next instance gets (roomfx_on2)

void roomfx_unload(void)
{
    for (int i = 0; i < num_effects; i++) {
        if (effects[i].tex)
            glDeleteTextures(1, &effects[i].tex);
        for (int r = 0; r < MAX_PALETTES; r++)
            if (effects[i].pal[r])
                glDeleteTextures(1, &effects[i].pal[r]);
    }
    memset(effects, 0, MAX_EFFECTS * sizeof(Effect));
    memset(inst, 0, sizeof(inst));
    num_effects = tex_used = 0;
    asset_free(data);
    data = NULL;
}

// 270 KB that stay: read before the first room, or they lie in the middle of the heap for good
void roomfx_init(void)
{
    uint32_t size;
    if (core_data)
        return;
    core_data = asset_load("nitro:/effect/core_fx.bin", &size);
    num_core = parse(core_data, size, effects + MAX_EFFECTS, MAX_EFFECTS);
    for (int i = MAX_EFFECTS; i < MAX_EFFECTS + num_core; i++) { // the same page: one texture
        Effect *f = &effects[i];
        for (int j = MAX_EFFECTS; j < i && f->owner < 0; j++)
            if (effects[j].owner < 0 && effects[j].e->log2 == f->e->log2 &&
                !memcmp(effects[j].texels, f->texels, 128 << f->e->log2))
                f->owner = j;
    }
    for (int i = MAX_EFFECTS; i < MAX_EFFECTS + num_core; i++)
        if (effects[i].owner < 0)
            glow(effects, MAX_EFFECTS + num_core, i);
    if (num_core)
        DC_FlushRange(core_data, size); // the palettes
}

void roomfx_load(int stage, int room)
{
    uint32_t size;
    roomfx_init(); // (unless main did)
    for (int i = MAX_EFFECTS; i < MAX_EFFECTS + num_core; i++) { // textures again per room
        Effect *f = &effects[i];
        if (f->tex && f->owner < 0)
            glDeleteTextures(1, &f->tex);
        for (int r = 0; r < MAX_PALETTES; r++)
            if (f->pal[r])
                glDeleteTextures(1, &f->pal[r]);
        f->tex = 0;
        f->failed = 0;
        memset(f->pal, 0, sizeof(f->pal));
    }
    roomfx_unload();

    char path[48];
    snprintf(path, sizeof(path), "nitro:/room/room%d%02x0_esp.bin", stage, room);
    data = asset_load(path, &size);
    num_effects = parse(data, size, effects, MAX_EFFECTS);
    for (int i = 0; i < num_effects; i++)
        glow(effects, i + 1, i);
    if (num_effects)
        DC_FlushRange(data, size);
    if (!num_effects && data) {
        asset_free(data);
        data = NULL;
    }
}

void game_texture_wait(int bytes); // main.c: until a texture can be loaded unseen

// texture and palettes on first use, the room's within the budget
static int upload(Effect *f)
{
    if (f->tex || f->failed)
        return f->tex != 0;
    int bytes = 128 << f->e->log2, core = f >= effects + MAX_EFFECTS;
    if (f->owner >= 0) { // the page another core effect has uploaded
        Effect *o = &effects[f->owner];
        if (!upload(o)) {
            f->failed = 1;
            return 0;
        }
        f->tex = o->tex;
        goto palettes;
    }
    if (!core && tex_used + bytes > TEX_BUDGET) {
        f->failed = 1;
        return 0;
    }
    glGenTextures(1, &f->tex);
    glBindTexture(0, f->tex);
    game_texture_wait(bytes);
    if (!glTexImage2D(0, 0, GL_RGB16, TEXTURE_SIZE_256, f->e->log2 - 3, 0,
                      TEXGEN_TEXCOORD | GL_TEXTURE_COLOR0_TRANSPARENT, f->texels)) {
        glDeleteTextures(1, &f->tex);
        f->tex = 0;
        f->failed = 1;
        return 0;
    }
    if (!core)
        tex_used += bytes;
palettes:;
    int rows = f->e->palettes < MAX_PALETTES ? f->e->palettes : MAX_PALETTES;
    for (int r = 0; r < rows; r++) {
        glGenTextures(1, &f->pal[r]);
        glBindTexture(0, f->pal[r]);
        glColorTableEXT(0, 0, 16, 0, 0, f->palette + 16 * r);
    }
    glBindTexture(0, f->tex);
    glAssignColorTable(0, f->pal[0]);
    return 1;
}

// the room's effect with this id, else the core one
static Effect *find(int id)
{
    for (int i = 0; i < num_effects; i++)
        if (effects[i].e->id == id)
            return &effects[i];
    for (int i = MAX_EFFECTS; i < MAX_EFFECTS + num_core; i++)
        if (effects[i].e->id == id)
            return &effects[i];
    return NULL;
}

// The palette row of an instance. The PS1 keeps the palettes of all effects below each other in VRAM
// (the room's by slot from (288, 480), 0x8001b724; the core ones as TEX_PAL.TIM has them, at
// (272, 480)), so a row past an effect's own is one of another effect: the dust under a thrown
// Leon (4, row 10) has effect 0's third, 503's 0x15 with row 5 the third of 0x16.
static void palette_row(Instance *n, int row)
{
    static const uint8_t core_row[8] = { 8, 12, 14, 0, 0, 4, 17, 18 }; // CLUT row - 480 by id (CORE00.ESP)
    int own = n->effect, to = own, at = row;
    if (own >= MAX_EFFECTS) {
        int y = effects[own].e->id < 8 ? core_row[effects[own].e->id] + row : row;
        for (int i = MAX_EFFECTS; i < MAX_EFFECTS + num_core && at >= effects[to].e->palettes; i++)
            if (effects[i].e->id < 8 && y >= core_row[effects[i].e->id] &&
                y < core_row[effects[i].e->id] + effects[i].e->palettes) {
                to = i;
                at = y - core_row[effects[i].e->id];
            }
    } else {
        while (to < num_effects && at >= effects[to].e->palettes)
            at -= effects[to++].e->palettes;
    }
    if ((own < MAX_EFFECTS && to >= num_effects) || at >= MAX_PALETTES || at >= effects[to].e->palettes ||
        (to != own && !upload(&effects[to])))
        to = own, at = 0;
    n->lender = (uint8_t)to;
    n->row = (uint8_t)at;
}

static int16_t rd16(const uint8_t *p) { return (int16_t)(p[0] | p[1] << 8); }

static int rnd(void) { return rand() & 0xFF; } // 0x80015988 gives 0..255

static int shown(const Instance *n) { return n->active && (n->flags & (FX_ON | FX_SHOWN)) == (FX_ON | FX_SHOWN); }

static void set_frame(Instance *n, int frame)
{
    const Effect *f = &effects[n->effect];
    n->frame = frame < f->e->frames ? frame : 0;
    n->timer = f->frames[n->frame].time;
}

static int owner_point(const Instance *n, int32_t x, int32_t y, int32_t z, int32_t out[3])
{
    const int32_t local[3] = { x, y, z };
    return game_effect_place(n->owner_kind, n->owner_index, local, out);
}

// The owner's matrix as it is now; 0: it is not in the room (the last one stays)
static int owner_matrix(Instance *n)
{
    int32_t t[3], p[3];
    if (!owner_point(n, 0, 0, 0, t))
        return 0;
    for (int k = 0; k < 3; k++) {
        owner_point(n, k == 0 ? 4096 : 0, k == 1 ? 4096 : 0, k == 2 ? 4096 : 0, p);
        for (int j = 0; j < 3; j++)
            n->m[j][k] = (int16_t)(p[j] - t[j]);
    }
    memcpy(n->t, t, sizeof(t));
    return 1;
}

static void placed(const Instance *n, const int32_t v[3], int32_t out[3])
{
    for (int j = 0; j < 3; j++)
        out[j] = n->t[j] + ((n->m[j][0] * v[0] + n->m[j][1] * v[1] + n->m[j][2] * v[2]) >> 12);
}

// Its place in the room (FUN_8001d278): the start in the owner's frame; what it has moved since is
// turned by its direction about the room's up, or (FX_OWN_WAY, and every flat quad) by the owner
static void place(Instance *n)
{
    if ((n->flags & FX_FOLLOWS) && n->owner_kind) {
        // the parts of one effect ask for the same matrix one after another
        const Instance *o = n->parent ? &inst[n->parent - 1] : NULL;
        if (o && o->active && (o->flags & FX_FOLLOWS) && o->owner_kind == n->owner_kind &&
            o->owner_index == n->owner_index) {
            memcpy(n->m, o->m, sizeof(n->m));
            memcpy(n->t, o->t, sizeof(n->t));
        } else {
            owner_matrix(n);
        }
    }
    n->px = n->x;
    n->py = n->y;
    n->pz = n->z;
    int32_t v[3] = { n->local[0], n->local[1], n->local[2] }, p[3];
    int own = n->flags & (FX_OWN_WAY | FX_TURNED);
    for (int k = 0; k < 3 && own; k++)
        v[k] += n->moved[k];
    placed(n, v, p);
    if (!own) {
        int32_t c = cosLerp((int16_t)(n->dir * 8)), s = sinLerp((int16_t)(n->dir * 8));
        p[0] += (c * n->moved[0] + s * n->moved[2]) >> 12;
        p[1] += n->moved[1];
        p[2] += (-s * n->moved[0] + c * n->moved[2]) >> 12;
    }
    n->x = p[0];
    n->y = p[1];
    n->z = p[2];
}

// FUN_8001b8fc: every part of a sub effect in an instance of its own, taken from the end. local is
// in the owner's frame (0x80052db4: 0 the world), size 4096 = 1. Returns the first part.
static Instance *fx_start(int id, int type, int kind, int index, const int32_t local[3], int size, int dir_re2, int held)
{
    Effect *f = find(id);
    if (!f || !f->e->subs || !upload(f))
        return NULL;
    int sub = type & 7, slot = MAX_INSTANCES;
    if (sub >= f->e->subs)
        sub = 0;
    const uint8_t *p = (const uint8_t *)f->subs + f->subs[sub] * 4;
    int parts = *(const uint16_t *)p;
    p += 4;
    if (held) // the engine moves one sprite: the first part that is to be seen
        for (; parts > 1; parts--) {
            const Record *r = (const Record *)(p + 4);
            int seen = 0;
            for (int k = 0; k < *(const uint16_t *)p; k++)
                seen |= r[k].w18 & FX_SHOWN;
            if (seen)
                break;
            p += 4 + *(const uint16_t *)p * sizeof(Record);
        }
    Instance *first = NULL;
    for (int part = 0; part < (held ? 1 : parts); part++) {
        while (--slot >= 0 && inst[slot].active)
            ;
        if (slot < 0)
            break;
        Instance *n = &inst[slot];
        memset(n, 0, sizeof(*n));
        n->steps = (uint8_t)*(const uint16_t *)p;
        n->program = (const Record *)(p + 4);
        p += 4 + n->steps * sizeof(Record);
        n->rec = n->program[0];
        n->active = 1;
        n->flags = FX_ON | FX_SHOWN | FX_ANIMATED | FX_MOVED;
        n->effect = (uint8_t)(f - effects);
        n->id = (uint8_t)id;
        n->type = (uint8_t)type;
        palette_row(n, (uint8_t)type >> 3);
        n->tpage = f->e->tpage;
        n->size = (uint16_t)size;
        n->dir = (int16_t)dir_re2;
        n->time = 1;
        n->held = (uint8_t)held;
        n->handle = next_handle;
        n->owner_kind = (int8_t)kind;
        n->owner_index = (int8_t)index;
        memcpy(n->local, local, sizeof(n->local));
        set_frame(n, 0);
        if (first) {
            n->parent = (uint8_t)(first - inst + 1);
            memcpy(n->m, first->m, sizeof(n->m));
            memcpy(n->t, first->t, sizeof(n->t));
        } else if (!owner_matrix(n)) {
            n->active = 0;
            return NULL;
        }
        int32_t at[3];
        placed(n, n->local, at);
        n->x = n->px = at[0];
        n->y = n->py = at[1];
        n->z = n->pz = at[2];
        if (!first)
            first = n;
    }
    return first;
}

static int fx_size(int size) { return size ? (size * 64 > 0xFFFF ? 0xFFFF : size * 64) : 4096; }

void roomfx_spawn_state(int state, int id, int type, int32_t x, int32_t y, int32_t z, int size, int dir_re2)
{
    const int32_t at[3] = { x, y, z };
    Instance *n = fx_start(id, type, 0, 0, at, fx_size(size), dir_re2, 0);
    if (n)
        n->state = (uint8_t)state;
}

void roomfx_spawn(int id, int type, int32_t x, int32_t y, int32_t z, int size, int dir_re2)
{
    const int32_t at[3] = { x, y, z };
    fx_start(id, type, 0, 0, at, fx_size(size), dir_re2, 0);
}

void roomfx_spawn_owned(int id, int type, int kind, int index, const int32_t local[3], int size, int dir_re2)
{
    fx_start(id, type, kind, index, local, fx_size(size), dir_re2, 0);
}

void roomfx_throw(int id, int first, int row, int32_t x, int32_t y, int32_t z, int32_t vx, int32_t vy, int32_t vz,
                  int32_t floor_y, int scale, int sound)
{
    Effect *f = find(id);
    if (!f || !upload(f) || first >= f->e->frames)
        return;
    for (int i = 0; i < MAX_INSTANCES; i++) {
        Instance *n = &inst[i];
        if (n->active)
            continue;
        memset(n, 0, sizeof(*n));
        n->active = 1;
        n->handle = next_handle;
        n->id = id;
        n->effect = f - effects;
        n->type = row << 3;
        palette_row(n, row);
        n->frame = first;
        n->thrown = 1;
        n->flags = FX_ON | FX_SHOWN;
        n->sound = sound;
        n->timer = f->frames[first].time;
        n->x = x;
        n->y = y;
        n->z = z;
        n->vx = vx;
        n->vy = vy;
        n->vz = vz;
        n->floor = floor_y;
        n->size = scale;
        n->rec.sx = n->rec.sy = 4096;
        return;
    }
}

void roomfx_spawn_turned(int id, int type, int kind, int index, const int32_t local[3], int size, int dir_re2,
                         const int16_t turn[3])
{
    Instance *n = fx_start(id, type, kind, index, local, fx_size(size), dir_re2, 0);
    if (n)
        memcpy(n->turn, turn, sizeof(n->turn));
}

void roomfx_grenade(int weapon, int kind, int index, const int32_t local[3], int size, int dir_re2,
                    const int16_t speed[3], int falls)
{
    Instance *n = fx_start(2, 0x0C, kind, index, local, fx_size(size), dir_re2, 0);
    if (!n)
        return;
    n->state = (uint8_t)(weapon - 0x09);
    n->rec.vx = speed[0];
    n->rec.vy = speed[1];
    n->rec.vz = speed[2];
    n->rec.ax = (int8_t)-falls;
}

// The axes of a turned quad (0x80072f34): RotMatrix of its angles, Rx * Ry *
// Rz, in the owner's frame.
static void turn_axes(const Instance *n, float out[2][3])
{
    float a = n->turn[0] * (6.2831853f / 4096.0f), cx = cosf(a), sx = sinf(a);
    a = n->turn[1] * (6.2831853f / 4096.0f);
    float cy = cosf(a), sy = sinf(a);
    a = n->turn[2] * (6.2831853f / 4096.0f);
    float cz = cosf(a), sz = sinf(a);
    const float axis[2][3] = { { cy * cz, cx * sz + sx * sy * cz, sx * sz - cx * sy * cz },
                               { -cy * sz, cx * cz - sx * sy * sz, sx * cz + cx * sy * sz } };
    for (int k = 0; k < 2; k++)
        for (int j = 0; j < 3; j++)
            out[k][j] = (n->m[j][0] * axis[k][0] + n->m[j][1] * axis[k][1] + n->m[j][2] * axis[k][2]) / 4096.0f;
}

// sce_espr_on / sce_espr3d_on (scd_op_3a 0x80052920, scd_op_54 0x80052a6c):
// op, ?, id, sub | row << 3, owner kind, owner index, u16 size (4096 = 1; the
// fires of room 100: 0x2400..0x4000), s16 x, y, z, then the
// direction or, 3D, three angles and the direction. The place is in the
// owner's frame, turned with it (FUN_8001d278): kind 0 the world, 1 Leon, 2 the
// partner, 3 an enemy, 4 a room object, 0x80 | who << 5 | n the n-th part of a
// character. No such owner: no effect.
static void scripted_on(const uint8_t *ins, int is_3d)
{
    const int32_t local[3] = { rd16(ins + 8), rd16(ins + 10), rd16(ins + 12) };
    Instance *n = fx_start(ins[2], ins[3], (int8_t)ins[4], (int8_t)ins[5], local, (uint16_t)rd16(ins + 6),
                           rd16(ins + (is_3d ? 20 : 14)), 0);
    if (!n)
        return;
    int me = (int)(n - inst) + 1;
    for (int i = 0; i < MAX_INSTANCES; i++)
        if (inst[i].active && (i == me - 1 || inst[i].parent == me))
            inst[i].scripted = 1;
    for (int k = 0; k < 3 && is_3d; k++) // the first part's only
        n->turn[k] = rd16(ins + 14 + 2 * k);
}

void roomfx_3d_on(const uint8_t *ins) { scripted_on(ins, 1); }
void roomfx_on(const uint8_t *ins) { scripted_on(ins, 0); }

// sce_espr_task (scd_op_82, 0x80052cac): kind, index - ends every effect the
// owner (0x80052db4: kind 0 the world, 1 Leon, 2 the partner, 3 an enemy,
// 4 an object, as sce_espr_on's bytes 4 / 5) has; kind 6 ends them all
// (0x8001ca68). Rooms 500, 613, 617.
void roomfx_kill_owner(int kind, int index)
{
    for (int i = 0; i < MAX_INSTANCES; i++)
        if (inst[i].active && (kind == 6 || (inst[i].scripted && inst[i].owner_kind == (int8_t)kind &&
                                             inst[i].owner_index == (int8_t)index)))
            inst[i].active = 0;
}

// sce_espr_on2 / sce_espr3d_on2 (scd_op_64 0x800529c0, scd_op_75
// 0x80052b30): as sce_espr_on / sce_espr3d_on, with a number in byte 1 that
// sce_espr_kill2 (scd_op_65) ends the effect by - room 20D's three flames.
void roomfx_on2(const uint8_t *ins, int is_3d)
{
    next_handle = ins[1];
    if (is_3d)
        roomfx_3d_on(ins);
    else
        roomfx_on(ins);
    next_handle = 0;
}

void roomfx_kill2(int handle)
{
    for (int i = 0; i < MAX_INSTANCES; i++)
        if (inst[i].active && handle && inst[i].handle == handle)
            inst[i].active = 0;
}

void roomfx_set_pos(int handle, int32_t x, int32_t y, int32_t z)
{
    for (int i = 0; i < MAX_INSTANCES; i++)
        if (inst[i].active && handle && inst[i].handle == handle) {
            inst[i].local[0] = inst[i].x = x;
            inst[i].local[1] = inst[i].y = y;
            inst[i].local[2] = inst[i].z = z;
        }
}

void roomfx_spawn_handle(int handle, int id, int type, int32_t x, int32_t y, int32_t z, int size, int dir_re2)
{
    const int32_t at[3] = { x, y, z };
    next_handle = handle;
    fx_start(id, type, 0, 0, at, fx_size(size), dir_re2, 1);
    next_handle = 0;
}

// sce_espr_kill (scd_op_4c 0x80052c00, FUN_8001c8e8): only the owner's
void roomfx_kill(int id, int type, int kind, int index)
{
    for (int i = 0; i < MAX_INSTANCES; i++)
        if (inst[i].active && inst[i].id == id && inst[i].type == type && inst[i].owner_kind == (int8_t)kind &&
            (!kind || inst[i].owner_index == (int8_t)index))
            inst[i].active = 0;
}

// One movement step of a thrown casing; 1 on a floor contact.
static int thrown_step(Instance *n)
{
    if (game_blocked(n->x, n->z, n->x + n->vx, n->z + n->vz, n->floor)) {
        n->vx = -n->vx;
        n->vz = -n->vz;
    }
    n->x += n->vx;
    n->y += n->vy;
    n->z += n->vz;
    n->vy += THROWN_GRAVITY;
    if (n->y < n->floor)
        return 0;
    n->y = n->floor;
    if (n->sound) {
        game_casing_sound(n->sound, n->x, n->y, n->z);
        n->sound = 0;
    }
    if (n->vy > BOUNCE_MIN) {
        n->vy = -n->vy * BOUNCE_UP / 100;
        n->vx = n->vx * BOUNCE_ON / 100;
        n->vz = n->vz * BOUNCE_ON / 100;
    } else {
        n->lying = LIE_TICKS;
    }
    return 1;
}

// ---- the parts' programs: a table of small handlers (0x80095d00) ----

static void fx_end(Instance *n)
{
    n->rec.a = n->rec.b = 0;
    n->flags = 0;
    n->active = 0;
}

// on to a later record (FUN_8001d614): this one's flags, first frame and blending, that one's rest
static void fx_step(Instance *n, int frame)
{
    n->flags = n->rec.w18;
    n->tpage |= n->rec.w20;
    set_frame(n, frame);
    n->step += n->rec.next;
    if (n->step >= n->steps)
        n->step = n->steps - 1;
    n->rec = n->program[n->step];
}

static void fx_step_random(Instance *n) { fx_step(n, n->rec.p2 + rnd() % (n->rec.w22 + 1)); } // FUN_8001d710

// the speeds of these are for a size of 3000
static void fx_scale_speed(Instance *n)
{
    n->rec.ax = (int8_t)(n->rec.ax * n->size / 3000);
    n->rec.ay = (int8_t)(n->rec.ay * n->size / 3000);
    n->rec.az = (int8_t)(n->rec.az * n->size / 3000);
    n->rec.vx = (int16_t)(n->rec.vx * n->size / 3000);
    n->rec.vy = (int16_t)(n->rec.vy * n->size / 3000);
    n->rec.vz = (int16_t)(n->rec.vz * n->size / 3000);
}

static void fx_stop(Instance *n) // it stays where it is and plays its frames to the end
{
    n->rec.a = n->rec.b = 0;
    n->rec.ay = 0;
    n->rec.vy = 0;
}

static Instance *fx_child(const Instance *n, int id, int type, int size, int dir) // at n's start, same owner
{
    Instance *c = fx_start(id, type, n->owner_kind, n->owner_index, n->local, size, dir, 0);
    if (c) {
        c->scripted = n->scripted;
        c->handle = n->handle;
    }
    return c;
}

static Instance *fx_here(const Instance *n, int id, int type, int size, int dir) // where n is now
{
    const int32_t at[3] = { n->x, n->y, n->z };
    return fx_start(id, type, 0, 0, at, size, dir, 0);
}

static void fx_splashes(Instance *n, int sub, int percent) // 0x800240dc's: a column of effect 0x1a
{
    fx_child(n, 0x1A, (n->type & 0xF8) | sub, n->size * percent / 100, n->dir + rnd() % 30 * 400);
}

static int under_water(const Instance *n)
{
    int32_t level = game_effect_water(n->x, n->z);
    return level && level < n->y;
}

static int in_a_box(const Instance *n)
{
    int inside;
    game_effect_floor(n->x, n->y, n->z, &inside);
    return inside;
}

static void fx_tick_one(Instance *n);

// The grenades' bursts (0x800205fc, 0x800208fc, 0x80020f88), a step a tick; r->w18 counts them,
// n->bounce: it met somebody or its time was up (the entry's flag 0x80), so not on a wall or the floor
static void fx_burst(Instance *n, int kind)
{
    static const uint8_t sound[3] = { 0x11, 0x12, 0x13 };
    Record *r = &n->rec;
    int step = r->w18++;
    if (step == 0) {
        r->a = 0;
        r->b = (uint8_t)(0x2F + kind);
        n->flags = FX_ON | (kind == 1 ? 0 : FX_OWN_WAY) | (kind == 2 ? FX_ANIMATED | FX_MOVED : 0);
        game_casing_sound(sound[kind], n->x, n->y, n->z);
        game_grenade_hits(n->x, n->y, n->z, n->dir, 0x09 + kind, n->bounce ? 1 : 2);
    }
    switch (kind) {
    case 0:
        if (step == 0) {
            fx_here(n, 3, 0x1F, 0x1700, 0);
            fx_here(n, 4, 0x0C, 0x1F00, 0);
            fx_here(n, 4, 0x1D, 0x1700, 0);
        } else if (step == 4) {
            fx_here(n, 4, 0x15, 0x2700, 0);
            fx_end(n);
        }
        break;
    case 1:
        if (step) {
            fx_end(n);
            break;
        }
        fx_here(n, 4, 0x0C, 0x2800, 0);
        fx_here(n, 4, 0x1D, 0x2700, 0);
        for (int k = 0; k < 3 && !n->bounce; k++) { // three fires creep on along the floor
            Instance *c = fx_here(n, 5, 5, 0x1C00 + rnd() % 8 * 0x300, n->dir + (k == 1 ? 400 : k == 2 ? -400 : 0) + rnd() % 40);
            if (c) {
                c->rec.vx += rnd() % 25;
                c->rec.ay += rnd() % 8;
                c->bounce = 1; // it burns who comes near
            }
        }
        break;
    default:
        if (step == 0) { // it sinks on, invisible, and leaves clouds behind
            r->ax = -23;
            r->ay = 0;
            r->vx = 0;
            r->vy = 240;
            fx_here(n, 3, 0x0F, 0x2000, n->dir);
            fx_here(n, 4, 0x0C, 0x2000, n->dir);
            fx_here(n, 4, 0x1D, 0x1800, n->dir);
        } else if (step == 1) {
            fx_here(n, 3, 0x1F, 0x2000, n->dir);
        } else if (step == 2) {
            fx_here(n, 3, 0x14, 0x2000, n->dir);
        } else if (step == 3) {
            fx_here(n, 4, 0x0D, 0x2800, n->dir);
        } else {
            fx_here(n, 3, 0x0F, 0x2000, n->dir);
            fx_end(n);
        }
        break;
    }
}

static void run(Instance *n, int handler)
{
    Record *r = &n->rec;
    int inside;
    int32_t level;
    Instance *c;
    switch (handler) {
    case 0x01: // the usual first record
        fx_step(n, r->p2);
        break;
    case 0x02:
        fx_step_random(n);
        break;
    case 0x04: // waits
        if (r->p3)
            r->p3--;
        else
            fx_step(n, r->p2);
        break;
    case 0x05: // falls: p2 on the floor, p3 at a wall (0x8001d974)
        if (under_water(n)) {
            fx_here(n, 0x1A, 1, n->size, 0);
            fx_end(n);
            break;
        }
        level = game_effect_floor(n->x, n->y, n->z, &inside);
        if (level >= n->y && !inside) {
            n->floor = level;
            break;
        }
        handler = level >= n->y && level == n->floor ? r->p3 : r->p2;
        if (handler != 0x05)
            run(n, handler);
        break;
    case 0x06: // ends after p2 ticks
        if (r->p2)
            r->p2--;
        else
            fx_end(n);
        break;
    case 0x07: // a shot's flash; its sound is played by the shot itself here
        if (!n->state) // but not the partner's (0x8001db98, 0x8005e3a4)
            game_flash_light();
        n->type += r->p3;
        fx_step(n, r->p2);
        break;
    case 0x08: // a flat flame: a little different each time (0x8001dbe4)
        fx_step(n, r->p2);
        r->sx += rnd() % 5 * 0x200;
        set_frame(n, n->frame + rnd() % 2);
        n->local[0] += (int8_t)r->p2;
        n->local[1] += (int8_t)r->p3;
        n->local[2] += (int8_t)r->next;
        n->turn[0] = (int16_t)(r->w18 + rnd() % 5 * 3);
        n->turn[1] = (int16_t)(r->w20 + rnd() % 5 * 3);
        break;
    case 0x09:
        r->sx += 0x100;
        run(n, 0x14);
        break;
    case 0x0A: // a casing: not to be seen yet (0x8001dda8)
        n->flags = FX_ON | FX_ANIMATED | FX_MOVED;
        set_frame(n, r->w18 & 0xFF);
        if (n->type != 6) {
            r->vz = rnd() % 4 * 5;
            r->vy -= rnd() % 3 * 10;
        }
        break;
    case 0x0B:
        fx_step(n, r->p2);
        fx_scale_speed(n);
        break;
    case 0x0C: // blood: another one follows at frame p2, with next only ten in all (0x8001e01c)
        if (n->frame == r->p2 && (!r->next || n->state < 10)) {
            if (r->next)
                n->state++;
            c = fx_child(n, n->id, n->type, r->next && n->state >= 6 ? n->size * 800 / 1000 : n->size, n->dir);
            if (c)
                c->state = n->state;
        }
        if (r->next && n->frame > 0x12) {
            r->ay = 0;
            n->size = n->size * 980 / 1000;
        }
        if (r->next && n->frame > 0x14)
            r->vy = 0;
        break;
    case 0x0D:
        n->flags = FX_ON | FX_SHOWN | FX_ANIMATED | FX_MOVED;
        r->a = 0;
        break;
    case 0x0E: // explosions (0x8001e294, 0x80021e90): of them only the light
    case 0x3E:
        if (!n->state && (handler == 0x3E || !r->p2))
            game_flash_light();
        n->state = 1;
        break;
    case 0x10: // from here on it falls (0x8001eb0c)
        n->floor = game_effect_floor(n->x, n->y, n->z, &inside);
        r->a = r->next;
        r->b = 0x05;
        break;
    case 0x0F: // ... it flies (0x8001e780)
        level = game_effect_water(n->x, n->z);
        if (level && level < n->y) {
            fx_here(n, 0x1A, 5, 0x1C00, n->dir);
            run(n, r->p2 + n->state);
            break;
        }
        r->next--;
        if (game_grenade_hits(n->x, n->y, n->z, n->dir, 0x09 + n->state, 0) || !r->next) {
            n->bounce = 1;
            run(n, r->p2 + n->state);
        } else if (in_a_box(n)) { // a step and a third back
            n->moved[0] -= r->vx + r->vx / 3;
            n->moved[1] -= r->vy + r->vy / 3;
            n->moved[2] -= r->vz + r->vz / 3;
            place(n);
            run(n, r->p3 + n->state);
        }
        break;
    case 0x11: // a grenade leaves the launcher (0x8001eb7c); state: its kind
        n->flags = FX_ON | FX_SHOWN | FX_BLENDED | FX_OWN_WAY | FX_ANIMATED | FX_MOVED;
        n->tpage |= 0x20;
        set_frame(n, 18);
        r->a = 0x16;
        r->b = 0x0F;
        r->next = n->state ? 15 : 10 + rnd() % 3;
        run(n, 0x0F);
        break;
    case 0x13: // a fire: grows, burns down, is out (0x8001eca4)
        if (n->bounce && r->w22 < 16)
            r->w22++;
        else if (n->bounce && r->sx > 4096 && game_grenade_hits(n->x, n->y - 100, n->z, n->dir, 0x0A, 3)) // 0x80020118
            run(n, 0x32);
        if (n->state == 3) {
            if (n->time) {
                n->time--;
            } else {
                n->state = 2;
                n->time = rnd() % 8 + 30;
            }
        } else if (n->state == 0) {
            fx_end(n);
        } else if (n->time == 0) {
            n->time = n->state == 2 ? rnd() % 11 + 90 : 0;
            n->state--;
        } else {
            n->time--;
            r->sx = r->sx * (n->state == 1 ? 990 : 1009) / 1000;
            r->sy = r->sy * (n->state == 1 ? 980 : 1002) / 1000;
        }
        break;
    case 0x14:
        if (in_a_box(n))
            fx_end(n);
        break;
    case 0x15: // drips
        if (r->p2) {
            if (!(r->p2 & 1) && n->x + n->y + n->z != 0)
                fx_here(n, 3, 9, n->size + 0xB00, 0);
            r->p2--;
        }
        break;
    case 0x16: // a grenade's smoke (0x8001f018)
        fx_here(n, 3, 0x0B, n->size * 150 / 100, 0);
        break;
    case 0x17: // the rocket's smoke
        fx_here(n, 3, 0x0A, 0x1800, 0);
        break;
    case 0x18: // the rocket (0x8001f0c4); whom it hits: main.c
        if (n->x > 32000 || n->x < -32000 || n->z > 32000 || n->z < -32000) {
            fx_end(n);
        } else if (in_a_box(n)) { // a step and a third back
            n->moved[0] -= r->vx + r->vx / 3;
            n->moved[1] -= r->vy + r->vy / 3;
            n->moved[2] -= r->vz + r->vz / 3;
            place(n);
            run(n, r->p3);
        }
        break;
    case 0x19: // water puts it out
        if (under_water(n))
            fx_end(n);
        break;
    case 0x1B: // a flame grenade's fire is thrown out (0x8001f480)
        n->flags = FX_ON | FX_SHOWN | FX_BLENDED | FX_ANIMATED | FX_MOVED;
        n->tpage |= 0x20;
        set_frame(n, rnd() % 3);
        n->floor = game_effect_floor(n->x, n->y, n->z, &inside);
        r->a = 0x3A;
        r->b = 0x1C;
        n->state = 2;
        n->time = 8 + rnd() % 3;
        break;
    case 0x1C: // ... falls: p2 on the floor, p3 at a wall (0x8001f5b4)
        if (under_water(n)) {
            fx_end(n);
            break;
        }
        if (r->vx < 0)
            r->ax = 0, r->vx = 0;
        level = game_effect_floor(n->x, n->y - 900, n->z, &inside);
        if (level < n->y)
            run(n, r->p2);
        else if (inside)
            run(n, level == n->floor ? r->p3 : r->p2);
        else
            n->floor = level;
        break;
    case 0x1D: // ... and creeps on, smaller ones behind it (0x8001f740)
        if (r->vx <= 0)
            r->ax = 0, r->vx = 0;
        else if (r->vx > 60 && r->p2 % 15 == 0)
            if ((c = fx_here(n, 5, 4, n->size * 4 / 5, n->dir)))
                c->bounce = 1;
        r->p2++;
        game_effect_floor(n->x, n->y - 100, n->z, &inside);
        if (inside)
            run(n, r->p3);
        break;
    case 0x1E:
        fx_step_random(n);
        n->state = n->type == 4 ? 2 : 3;
        n->time = n->type == 4 ? rnd() % 8 + 2 : rnd() % 6 * 50 + 700;
        break;
    case 0x21: // sparks now and then (0x8001fc58)
        if (!r->p3) {
            n->flags = FX_ON | FX_SHOWN | FX_BLENDED | FX_FOLLOWS | FX_ANIMATED | FX_MOVED;
            r->p3 = rnd() % 30 + 60;
        } else {
            r->p3--;
            if (n->frame == 0x12) {
                set_frame(n, 0x0B);
                n->flags = FX_ON;
            }
        }
        break;
    case 0x22: // a feather swings down (0x8001fd24)
        if (!r->w18) {
            if (r->vy < 1)
                r->w18 = 1;
        } else if (r->vy < n->bounce) {
            r->w18 = 0;
            run(n, 0x24);
        }
        break;
    case 0x23:
        fx_end(n);
        break;
    case 0x24: // to the other side, from where it was a tick ago (0x8001fed0)
        r->vx = (int16_t)(n->time * (rnd() % 70 + 50));
        r->vz = (int16_t)(n->time * (rnd() % 50));
        r->vy = (int16_t)(rnd() % 20 + 40);
        n->time = -n->time;
        n->bounce = r->vy * -3 / 10;
        break;
    case 0x25: // on the floor
        r->p2 = r->p3 = 0;
        r->ax = 0;
        r->vx = 0;
        fx_stop(n);
        set_frame(n, 6);
        n->flags &= FX_ON | FX_SHOWN | FX_ANIMATED;
        break;
    case 0x26:
        r->ax = 0;
        r->vx = 0;
        r->p3 = 0;
        break;
    case 0x27: // glass breaks on the floor
        r->a = 0x54;
        r->b = 0;
        fx_here(n, 0x14, 0, n->size, 0);
        break;
    case 0x29: // a window's shards, half now, half next
        fx_child(n, 9, r->p2, 0x800, rnd() << 4);
        fx_child(n, 9, r->p2 + 1, 0x1000, rnd() << 4);
        fx_child(n, 9, r->p2 + 2, 0xC00, rnd() << 4);
        r->a = 0x2A;
        break;
    case 0x2A:
        fx_child(n, 9, r->p2 + 3, 0xC00, rnd() << 4);
        fx_child(n, 9, r->p2 + 4, 0xA00, rnd() << 4);
        r->a = 0;
        break;
    case 0x2B: // a drop of blood spreads on the floor
        r->a = r->b = 0;
        set_frame(n, 30);
        n->flags &= ~FX_MOVED;
        break;
    case 0x2C: // a casing springs up once
        r->p2 = 0x23;
        r->vx = r->vx * 60 / 100;
        r->vy = r->vy * -40 / 100;
        r->vz = rnd() % 4 * 3;
        game_casing_sound(r->w18 & 0xFF, n->x, n->y, n->z);
        break;
    case 0x2D:
        r->p3 = 0x23;
        r->vx = -r->vx;
        r->vz = rnd() % 4 * 3;
        game_casing_sound(r->w18 & 0xFF, n->x, n->y, n->z);
        break;
    case 0x2E: // a flame grenade's fire on the floor (0x80020520)
        r->ay = 0;
        r->vy = 0;
        r->p2 = 0;
        r->a = 0x13;
        r->b = 0x1D;
        r->vx = 180;
        r->ax = (int8_t)(-10 - rnd() % 11);
        n->time = 38 + rnd() % 8;
        break;
    case 0x2F: // a grenade bursts
    case 0x30:
    case 0x31:
        fx_burst(n, handler - 0x2F);
        break;
    case 0x32: // the fire is at a wall (0x80021330)
        r->p2 = 0x40;
        r->p3 = 0;
        r->ax = 0;
        r->vx = 0;
        break;
    case 0x33: // a splash of vomit
        fx_here(n, 3, 0x0F, 0x1400, 0);
        fx_end(n);
        break;
    case 0x3A: // a short flame (0x80021bb4)
        if (n->state == 0) {
            fx_end(n);
        } else if (n->time == 0) {
            n->time = n->state == 2 ? rnd() % 2 + 2 : 0;
            n->state--;
        } else {
            n->time--;
            r->sx = r->sx * (n->state == 1 ? 880 : 1010) / 1000;
            r->sy = r->sy * (n->state == 1 ? 800 : 1007) / 1000;
        }
        break;
    case 0x3B:
        fx_step_random(n);
        n->state = 2;
        n->time = rnd() % 4 + 10;
        break;
    case 0x40: // ... on the floor below it (0x8002204c)
        r->ay = 0;
        r->vy = 0;
        r->p2 = 0;
        n->moved[1] += n->floor - n->y;
        r->b = 0;
        break;
    case 0x41: // now and then, a little different in size (0x80022098)
        if (!r->p3) {
            if (n->frame == r->p2) {
                set_frame(n, r->next);
                n->flags &= ~(FX_SHOWN | FX_ANIMATED | FX_MOVED);
                r->p3 = rnd() % 50 + 50;
            }
        } else if (--r->p3 == 0) {
            n->flags |= FX_SHOWN | FX_ANIMATED | FX_MOVED;
            r->sx = r->sy = n->size - rnd() % 10 * 10;
        }
        break;
    case 0x44: // falling water (0x800223e0): splashes on somebody, in water, on the floor
        if (n->frame == 10)
            set_frame(n, 6);
        if (game_effect_touches(n->x, n->y, n->z, 150)) {
            set_frame(n, 11);
            fx_stop(n);
            r->sy = 0x1000;
            fx_here(n, 0x1A, 0, n->size + rnd() % 8 * 0x80, n->dir - (rnd() % 10 * 12 - 0x270));
            fx_here(n, 0x1A, 0, n->size + rnd() % 8 * 0x80, n->dir + rnd() % 10 * 12 + 0xD90);
            break;
        }
        r->sy += 0x78;
        if (under_water(n)) {
            set_frame(n, 11);
            fx_stop(n);
            r->sy = 0x1000;
            break;
        }
        if (game_effect_floor(n->x, n->y, n->z, &inside) < n->y) {
            set_frame(n, 8);
            fx_stop(n);
        }
        break;
    case 0x46: // the flamethrower's flame, shorter where it meets something (0x80022b0c)
        game_flash_light();
        r->p2--;
        if (r->p2 == 0)
            r->ay = -10;
        if (!r->p3) {
            int hit = game_flame_hits(n->x, n->y, n->z, n->dir);
            if (under_water(n)) {
                n->size = n->size * 65 / 100;
                fx_here(n, 3, 0x0F, 0x2000, 0);
            } else if (in_a_box(n)) {
                n->size = n->size * 70 / 100;
            } else if (!hit) {
                break;
            }
            r->ax = r->ay = 0;
            r->vx = 0;
            r->vy = 20;
            set_frame(n, 12);
            r->p2 = 6;
            r->p3 = 1;
        } else if (r->p2 == 3) {
            fx_here(n, 4, 0x0C, 0x2000, 0);
        }
        break;
    case 0x47: // a jet of water that is already running (0x80022e68)
        fx_step(n, r->p2);
        for (int age = 2; age < 64; age++) {
            if (age & 3)
                continue;
            c = fx_start(0x1C, 2, 0, 0, n->local, n->size, n->dir, 0);
            if (!c)
                break;
            for (int k = 0; k < age && c->active; k++) {
                run(c, c->rec.a);
                fx_tick_one(c);
                c->rec.w18 = 0;
            }
            c->flags = FX_ON | FX_SHOWN | FX_BLENDED | FX_ANIMATED | FX_MOVED;
            c->rec.w18 = 6;
            c->rec.a = 0;
            c->rec.b = 0x44;
            level = game_effect_water(c->x, c->z);
            if (!level)
                level = game_effect_floor(c->x, c->y, c->z, &inside);
            if (level < c->y) {
                set_frame(c, 10);
                fx_stop(c);
                c->rec.sy = 0x1000;
                break;
            }
        }
        r->a = 0x55;
        r->b = 0;
        n->flags = FX_ON;
        break;
    case 0x49:
        if (n->frame == r->p2) {
            r->ax = -3;
            r->ay = -1;
            r->vx /= 2;
            r->a = 0;
        }
        break;
    case 0x4A:
        for (int k = 0; k < 10; k++)
            fx_splashes(n, 0, 100);
        fx_end(n);
        break;
    case 0x4B: // the waterfall of 407, until flag 4:0x76 turns it off (0x800232d8)
        if (!flag_get(4, 0x76)) {
            n->flags = FX_ON;
        } else if (++r->w20 >= 0x5B) {
            fx_end(n);
            break;
        }
        if (r->w18 % 5 == 0) {
            if (r->w20)
                r->sx = r->sx * 80 / 100;
            c = fx_child(n, n->id, 1, n->size, n->dir);
            if (c) {
                c->flags = FX_ON | FX_SHOWN | FX_BLENDED | FX_FOLLOWS | FX_ANIMATED | FX_MOVED;
                if (r->w20)
                    c->rec.sx = r->sx;
            }
        }
        r->w18++;
        break;
    case 0x4E:
        fx_step_random(n);
        fx_scale_speed(n);
        break;
    case 0x52: { // something heavy falls into water (0x800240dc)
        static const struct { uint8_t row; int16_t up, percent; } column[] = {
            { 0, 0, 180 }, { 0, -300, 150 }, { 0, -290, 120 }, { 1, -260, 115 }, { 1, -230, 100 }, { 2, -190, 90 },
            { 3, 190, 90 }, { 3, 230, 105 }, { 4, 260, 110 }, { 4, 290, 140 }, { 4, 300, 170 } };
        n->flags = FX_ON | FX_MOVED;
        for (unsigned k = 0; k < sizeof(column) / sizeof(column[0]); k++)
            if (column[k].row == r->p2) {
                n->local[1] += column[k].up * n->size / 4096;
                fx_splashes(n, 1, column[k].percent);
            }
        if (++r->p2 > 4) {
            fx_child(n, 0x1A, (n->type & 0xF8) + 4, n->size, n->dir);
            fx_end(n);
        }
        break;
    }
    case 0x54:
        fx_end(n);
        fx_here(n, 0x14, 0, n->size, 0);
        break;
    case 0x55: // the jet goes on
        if (!(r->w18 & 3))
            fx_start(0x1C, 2, 0, 0, n->local, n->size, n->dir, 0);
        r->w18++;
        break;
    case 0x56: // casings and shells in a row (0x80024ccc)
        if (r->p2 == 0 || r->p2 == 1 || r->p2 == 3 || r->p2 == 6)
            for (int k = r->p2 == 1 || r->p2 == 3 ? 2 : 1; k > 0; k--)
                fx_child(n, 2, 6, n->size, n->dir + rnd() % 30 * 400);
        if (r->p2++ == 6)
            fx_end(n);
        break;
    case 0x57:
        if (under_water(n) || game_effect_floor(n->x, n->y, n->z, &inside) < n->y) {
            set_frame(n, 8);
            fx_stop(n);
        }
        break;
    }
}

// FUN_8001d070: the place, the second handler, the movement, the frames
static void fx_tick_one(Instance *n)
{
    Record *r = &n->rec;
    place(n);
    if (n->y > 20000 || n->y < -40000) { // far out of the room (handlers that are not ported)
        fx_end(n);
        return;
    }
    // (nothing of the engine's own ends or bounces: enemies/ and main.c move them)
    if (!n->held)
        run(n, r->b);
    if (!n->active)
        return;
    if ((n->flags & FX_MOVED) && !n->held) {
        n->moved[0] += r->vx;
        n->moved[1] += r->vy;
        n->moved[2] += r->vz;
        r->vx += r->ax;
        r->vy += r->ay;
        r->vz += r->az;
    }
    if (n->flags & FX_ANIMATED) {
        const Effect *f = &effects[n->effect];
        if (n->timer == 0) {
            int next = n->frame + 1;
            if (next >= f->e->frames || (f->frames[next].time == 0 && f->frames[next].sprite == 0)) {
                fx_end(n);
                return;
            }
            if (f->frames[next].time == 255) // go to
                next = f->frames[next].sprite;
            set_frame(n, next);
        }
        n->timer--;
    }
}

void roomfx_tick(void)
{
    // FUN_8001ccec: first every part's first handler, then the rest
    for (int i = 0; i < MAX_INSTANCES; i++) {
        Instance *n = &inst[i];
        if (!n->active || n->thrown || !(n->flags & FX_ON))
            continue;
        if (n->parent && !inst[n->parent - 1].active)
            fx_end(n);
        else
            run(n, n->rec.a);
    }
    for (int i = 0; i < MAX_INSTANCES; i++) {
        Instance *n = &inst[i];
        if (!n->active)
            continue;
        if (!n->thrown) {
            if (n->flags & FX_AGAIN) {
                n->flags = FX_ON | FX_SHOWN | FX_ANIMATED | FX_MOVED;
                run(n, n->rec.a);
            }
            if (n->active && (n->flags & FX_ON))
                fx_tick_one(n);
            continue;
        }
        const Effect *f = &effects[n->effect];
        if (n->lying) { // on the floor: still, then gone
            if (--n->lying == 0)
                n->active = 0;
            continue;
        }
        int landed = 0;
        for (int k = 0; k < THROWN_STEPS && !n->lying; k++)
            landed |= thrown_step(n);
        if (landed)
            continue;
        if (n->timer > 1) {
            n->timer--;
            continue;
        }
        int next = n->frame + 1;
        if (next < f->e->frames && f->frames[next].time == 255)
            next = f->frames[next].sprite;
        if (next >= f->e->frames || f->frames[next].time == 0)
            n->active = 0;
        else
            set_frame(n, next);
    }
}

#define TEXEL_BITS 12 // a texel's way over the screen, bits after the point
static int to_v16(int64_t v)
{
    v >>= TEXEL_BITS;
    return v > 32767 ? 32767 : v < -32767 ? -32767 : (int)v;
}

// quads: the sprites of every shown frame
int roomfx_count(void)
{
    int c = 0;
    for (int i = 0; i < MAX_INSTANCES; i++)
        if (shown(&inst[i]))
            c += effects[inst[i].effect].frames[inst[i].frame].count;
    return c;
}

void roomfx_draw(const int32_t cam_from[3], const int32_t cam_to[3], int screen)
{
    if (!roomfx_count())
        return;
    float f[3], r[3], u[3], len;
    for (int k = 0; k < 3; k++)
        f[k] = (float)(cam_to[k] - cam_from[k]);
    len = sqrtf(f[0] * f[0] + f[1] * f[1] + f[2] * f[2]);
    int32_t nearer[3];
    for (int k = 0; k < 3; k++)
        nearer[k] = (int32_t)(-f[k] / len * TOWARD_CAMERA);
    r[0] = f[2];
    r[1] = 0.0f;
    r[2] = -f[0];
    len = sqrtf(r[0] * r[0] + r[2] * r[2]);
    r[0] /= len;
    r[2] /= len;
    // screen down on the billboard = world +Y tilted with the camera
    u[0] = r[1] * f[2] - r[2] * f[1];
    u[1] = r[2] * f[0] - r[0] * f[2];
    u[2] = r[0] * f[1] - r[1] * f[0];
    len = sqrtf(u[0] * u[0] + u[1] * u[1] + u[2] * u[2]);
    for (int k = 0; k < 3; k++)
        u[k] /= len;
    if (u[1] < 0) // keep "down" pointing down (+Y)
        for (int k = 0; k < 3; k++)
            u[k] = -u[k];

    // The PS1 blends half and half, adds, subtracts or adds a quarter; the DS has only an alpha:
    // what adds is nearly solid, what adds a quarter faint, what subtracts a black veil.
    static const uint8_t alphas[4] = { 16, 28, 14, 9 };
    for (int i = 0; i < MAX_INSTANCES; i++) {
        const Instance *n = &inst[i];
        if (!shown(n))
            continue;
        const Effect *fx = &effects[n->effect];
        const Effect *lender = &effects[n->lender]; // mostly fx itself
        int blend = n->flags & FX_BLENDED ? n->tpage >> 5 & 3 : -1, dark = blend == 2 ? 0 : 255;
        int alpha = n->thrown ? 28 : blend < 0 ? 31 : (alphas[blend] * lender->strength[n->row] + 15) / 31;
        glPolyFmt(POLY_ALPHA(alpha > 0 ? alpha : 1) | POLY_CULL_NONE | // (alpha 0 = wireframe)
                  POLY_ID(FX_POLY_ID + i % 20));
        glColor3b(dark, dark, dark);
        const Frame *fr = &fx->frames[n->frame];
        glBindTexture(0, fx->tex);
        glAssignColorTable(0, lender->pal[n->row] ? lender->pal[n->row] : fx->pal[0]);
        glBindTexture(0, fx->tex);
        // a turned one is sized by the camera's distance / 16 (0x80073640)
        float k = (n->flags & FX_TURNED ? screen / 16.0f : WORLD_PER_TEXEL) * n->size / 4096.0f;
        float axes[2][3];
        const float *ax = r, *ay = u;
        if (n->flags & FX_TURNED) {
            turn_axes(n, axes);
            ax = axes[0];
            ay = axes[1];
        }
        // one texel right and one down in the room: soft float once per effect, not per corner
        float kx = k * n->rec.sx, ky = k * n->rec.sy; // (4096 = 1: TEXEL_BITS)
        int32_t right[3], down[3];
        for (int c = 0; c < 3; c++) {
            right[c] = (int32_t)(ax[c] * kx);
            down[c] = (int32_t)(ay[c] * ky);
        }
        glPushMatrix();
        glTranslatef32(n->x + nearer[0], n->y + nearer[1], n->z + nearer[2]);
        glBegin(GL_QUADS);
        for (int s = fr->sprite; s < fr->sprite + fr->count && s < fx->e->sprites; s++) {
            const Sprite *sp = &fx->sprites[s];
            // corners in texels from the anchor: x right, y down
            int x0 = sp->x, x1 = sp->x + fr->size, y0 = sp->y, y1 = sp->y + fr->size, u0 = sp->u, u1 = sp->u + fr->size;
            const int xs[4] = { x0, x1, x1, x0 }, ys[4] = { y0, y0, y1, y1 };
            const int us[4] = { u0, u1, u1, u0 }, vs[4] = { sp->v, sp->v, sp->v + fr->size, sp->v + fr->size };
            for (int c = 0; c < 4; c++) {
                glTexCoord2t16(inttot16(us[c]), inttot16(vs[c]));
                glVertex3v16(to_v16((int64_t)right[0] * xs[c] + (int64_t)down[0] * ys[c]),
                             to_v16((int64_t)right[1] * xs[c] + (int64_t)down[1] * ys[c]),
                             to_v16((int64_t)right[2] * xs[c] + (int64_t)down[2] * ys[c]));
            }
        }
        glEnd();
        glPopMatrix(1);
    }
}
