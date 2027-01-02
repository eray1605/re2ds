// re2ds - the second tyrant.
//
// The second tyrant of 702 (type 0x2b; overlay 0x911, init 0x80101b20,
// main 0x8010187c): 20000 + 200 HP (EASY 250, 0x80104b40 / 0x80104b42). Every frame
// member 0x1a = Leon farther than 2800 while he walks (0x80101d80), 0x19 = 1 once under
// 20000 (0x80101ac4), and the HP never go under 10000 (0x80101adc): only
// the rocket kills him (enemy_rocket_fired, sut_scene). Only flag 2:2 stops him, not a scene's 2:7.
//
// His states (routine 1, table 0x80104b54):
//   8 comes in (0x80102df4): stands in move 10's first key until member 0x17 = 1, its first 16
//     keys, the rest at 2, then holds, goes back through it; at 3 the fight begins.
//   1 walks (0x80101d44): move 1, turning 32 a frame to Leon. After 220 frames without a hit
//     (obj+0x234), facing him (300) and more than 3500 away: 4. Within reach (2300, 1 in 64 2600;
//     1900 when Leon is under 81 HP): 3 with Leon at 40 or less; facing him (400) 2 or 3, 2 only
//     straight on (140). Out of reach, 6500 - 7500 away and facing him: 4 too.
//   2 swing (0x80101fd4): move 2, hit with part 10 on keys 14-19 (200 + 500 around it,
//     FUN_80100790); a pause of 30 after a hit. At its key 20 with Leon hit, alive, in front
//     (-149..299) and within 1800: 5.
//   3 both hands (0x8010226c): move 4, parts 10 and 16 on keys 15-19: throws Leon
//     (FUN_80101300, main.c game_player_tossed). Broken off when he is out of reach, or at key 30
//     without a hit. If it kills him: 7, then 2 and 5 with the dead Leon.
//   4 charge (0x80102584): move 8, part 10 on keys 27-33 (400), throws him; nothing stops it. From
//     within 7 m (700 to a side) he strikes at once.
//   5 stab (0x801027d0): move 9, part 10 on keys 6-10, at key 15 back to 1 (pause 30). A dead Leon
//     is pulled onto the claw and lifted: from key 41 move 3 with Leon's move 0 of set 2.
//   6 stands (0x80102b68), turning away from the dead Leon 8 a frame.
//   7 draws the dead Leon in front of him (0x80102c04).
// Damage (0x80100bf8: FUN_8003cf38(n, 0), x1.5): the swing 15, both hands 25, the
// charge 30, the stab 10; sound 5 with each.
#include <math.h>
#include <nds.h>
#include <stdint.h>
#include <stdlib.h>
#include <string.h>

#include "super_tyrant.h"
#include "actor.h"
#include "anim.h"
#include "assets.h"
#include "body.h"
#include "enemy.h"
#include "game.h"
#include "grab.h"
#include "kinds.h"
#include "move.h"
#include "pose.h"
#include "script.h"
#include "shadow.h"
#include "shapes.h"
#include "state.h"
#include "victim.h"
#include "voice.h"
#include "zombie_hit.h"

// further down
static void sut_scene(Enemy *e, const EnemyTarget *p);

#define SUT_FLAMES 14
#define SUT_FX 0x90             // roomfx numbers 0x90-0x9d

SuperTyrant sut;

static void sut_reset(void) { memset(&sut, 0, sizeof(sut)); }

static void sut_enter(Enemy *e, int state)
{
    new_state(e, state);
    sut.anim = -1;
    sut.key = 0;
    sut.hit = 0;
    sut.guard = 0;
}

static void sut_spawn(Enemy *e)
{
    memset(&sut, 0, sizeof(sut));
    sut.shown = -1;
    sut_enter(e, SUT_ENTER);
    set_anim(e, SET_GAIT, 10, 0);
}

static void sut_at(const Enemy *e, int32_t ahead, int32_t side, int32_t *x, int32_t *z) // (x, z) turned to his facing
{
    int32_t c = cosLerp(e->dir), s = sinLerp(e->dir);
    *x = e->x + ((ahead * c + side * s) >> 12);
    *z = e->z + ((-ahead * s + side * c) >> 12);
}

// FUN_80019c2c (moving) / FUN_80019b3c: shows the counter's key, steps on by the way between the
// keys, forward and sideways; 1 past the last key, which moves him no more (the counter starts over)
static int sut_play(Enemy *e, int i, int anim, int moving, int back)
{
    const Model *m = &types[e->type].model;
    const ModelAnim *a = &m->anims[anim];
    if (sut.anim != anim) {
        sut.anim = anim;
        sut.key = 0;
    }
    if (anim >= m->header->num_anims || !a->count)
        return 1;
    int k = sut.key < a->count ? sut.key : a->count - 1;
    set_anim(e, SET_GAIT, anim, back ? a->count - 1 - k : k);
    if (++sut.key >= a->count) {
        sut.key = 0;
        return 1;
    }
    if (moving) {
        const int16_t *now = model_frame(m, ANIM_FRAME(m->anim_pool[a->first + k]))->speed;
        const int16_t *was = k ? model_frame(m, ANIM_FRAME(m->anim_pool[a->first + k - 1]))->speed : NULL;
        int32_t x, z;
        sut_at(e, now[0] - (was ? was[0] : 0), now[2] - (was ? was[2] : 0), &x, &z);
        if (e->state == SUT_ENTER) { // the walls do not hold him yet
            e->x = x;
            e->z = z;
        } else {
            if (!game_blocked(e->x, e->z, x, e->z, e->y) && !crowded(i, x, e->z))
                e->x = x;
            if (!game_blocked(e->x, e->z, e->x, z, e->y) && !crowded(i, e->x, z))
                e->z = z;
        }
    }
    return 0;
}

// FUN_80100790: the sector the part swept since the last call: Leon nearer the body than the mean
// of the two reaches + (500 + his half width obj+0x9a) / 2, and his bearing from the body within
// the angle between the two places (the short way) widened by range on each side. Once a move.
#define SUT_LEON_HALF 400       // Leon's obj+0x9a (PLAYER_RADIUS in main.c)
static int sut_reaches(Enemy *e, const EnemyTarget *p, uint32_t d, int part, int key0, int key1, int range, int half)
{
    int32_t x, y, z, *prev = sut.prev[part == 16];
    bone_point(e, part, NULL, &x, &y, &z);
    int32_t px = prev[0], pz = prev[1];
    prev[0] = x;
    prev[1] = z;
    if (sut.key < key0 || sut.key > key1 || sut.hit)
        return 0;
    if (!sut.corpse && !p->can_grab && !(e->state == SUT_STAB && p->hurt)) // the stab follows the swing's hit
        return 0;
    float r_now = sqrtf((float)(x - e->x) * (x - e->x) + (float)(z - e->z) * (z - e->z));
    float r_was = sqrtf((float)(px - e->x) * (px - e->x) + (float)(pz - e->z) * (pz - e->z));
    if ((float)d >= (r_now + r_was + 500 + SUT_LEON_HALF * half) / 2)
        return 0;
    int a0 = angle_re2(px - e->x, pz - e->z), a1 = angle_re2(x - e->x, z - e->z);
    if (a1 < a0) {
        int t = a0;
        a0 = a1;
        a1 = t;
    }
    int width = (a1 - a0) & 0xFFF;
    if (width >= 2048) { // the short way round
        a0 = a1 - 4096;
        width = 4096 - width;
    }
    a0 -= range;
    width += 2 * range;
    int v = (angle_re2(p->x - e->x, p->z - e->z) - a0) & 0xFFF;
    if (v <= 0 || v >= width)
        return 0;
    game_blood(0, p->x, y, p->z, e->dir, 25, p->y);
    sound_at(e, 5);
    sut.hit = 1;
    return 1;
}

static int sut_behind(const Enemy *e, int16_t dir) { return ((dir - e->dir + 8192) & 32767) < 16384; }

static void sut_corpse_hurt(const Enemy *e, const EnemyTarget *p)
{
    sut.corpse = 1;
    sut.corpse_back = (uint8_t)sut_behind(e, p->dir);
    sut.corpse_key = 0;
}

static int sut_draw_to(int32_t x, int32_t z, int step) // the dead Leon (FUN_800199dc); 1 there
{
    float dx = (float)(x - sut.cx), dz = (float)(z - sut.cz), dist = sqrtf(dx * dx + dz * dz);
    if (dist <= step) {
        sut.cx = x;
        sut.cz = z;
        return 1;
    }
    sut.cx += (int32_t)(dx * step / dist);
    sut.cz += (int32_t)(dz * step / dist);
    return 0;
}

static void sut_turn_corpse(const Enemy *e, int rate)
{
    int to = (int)(atan2f((float)-(e->z - sut.cz), (float)(e->x - sut.cx)) * 32768.0f / (2.0f * 3.14159265f));
    int diff = ((to - sut.cdir + 16384) & 32767) - 16384, step = rate * 8;
    sut.cdir = (int16_t)((sut.cdir + (diff > step ? step : diff < -step ? -step : diff)) & 32767);
}

static void sut_corpse_tick(Enemy *e)
{
    const EnemyType *t = &types[e->type];
    int anim = t->set_start[2];
    if (sut.corpse == 2 && t->num_sets > 2 && anim < t->model.header->num_anims) {
        int last = t->model.anims[anim].count - 1, key = sut.corpse_key < last ? sut.corpse_key : last;
        grab_place(&t->model, anim, key, &sut.cx, &sut.cz);
        if (key < 0x50 && !(key & 3)) {
            int32_t x, y, z;
            bone_point(e, 10, NULL, &x, &y, &z);
            game_blood(0, x, y, z, (int16_t)(rnd() << 7), 20, e->y);
        }
        game_player_pose(&t->model, anim, key, sut.cx, sut.cz, sut.cdir);
        if (sut.corpse_key < 0x6C)
            sut.corpse_key++;
        return;
    }
    game_player_hurt_pose(sut.corpse_back, sut.corpse_key++, sut.cx, sut.cz, sut.cdir);
}

static int sut_throw(Enemy *e, int i, const EnemyTarget *p, int damage) // 1: it killed him
{
    if (game_player_damage(damage) == 2)
        return 1;
    game_player_tossed(&types[e->type].model, types[e->type].set_start[2], i);
    (void)p;
    return 0;
}

static void sut_stab(Enemy *e, int i, const EnemyTarget *p, uint32_t d)
{
    const Model *m = &types[e->type].model;
    if (e->sub == 0) {
        sut_at(e, 900, -180, &sut.tx, &sut.tz);
        e->sub = 1;
    }
    if (e->sub == 1) {
        if (sut_reaches(e, p, d, 10, 6, 10, 200, 1)) {
            if (sut.kill)
                sut_corpse_hurt(e, p);
            else if (game_player_damage(10) == 2)
                game_player_killed();
            else
                game_player_hurt(sut_behind(e, p->dir) ? 2 : 1);
        }
        if (sut.key == 15 && !sut.kill) {
            sut_enter(e, SUT_WALK);
            sut.pause = 30;
            return;
        }
        sut_play(e, i, 9, 1, 0);
        e->dir = (e->dir + turn_delta(e, p->x, p->z, 0x20)) & 32767;
        if (!sut.kill)
            return;
        sut_draw_to(sut.tx, sut.tz, 200);
        if (sut.key == 41) {
            sut.anim = 3;
            sut.key = 10;
            e->sub = 2;
        }
        return;
    }
    int32_t ox, oz;
    if (sut.key == 11) { // both moves go from one point (FUN_80015534)
        turned_offset(m, 3, 11, e->dir, &ox, &oz);
        grab.ax = e->x - ox;
        grab.az = e->z - oz;
        grab.dir = e->dir;
        sut.corpse = 2;
        sut.red = 1;
        sut.corpse_key = 0;
        sut.cdir = (int16_t)((e->dir + 16384) & 32767);
    }
    int32_t was[3], now[3];
    int first = sut.key == 10;
    if (first)
        bone_point(e, 10, NULL, &was[0], &was[1], &was[2]);
    if (sut_play(e, i, 3, 0, 0)) {
        sut_enter(e, SUT_STAND);
        return;
    }
    if (first) { // FUN_80100b08: the claw stays where it was, he goes with it
        e->no_blend = 1;
        update_pose(e);
        bone_point(e, 10, NULL, &now[0], &now[1], &now[2]);
        e->x += was[0] - now[0];
        e->z += was[2] - now[2];
        return;
    }
    turned_offset(m, 3, e->key, e->dir, &ox, &oz);
    e->x = grab.ax + ox;
    e->z = grab.az + oz;
}

static void sut_fight(Enemy *e, int i, const EnemyTarget *p, uint32_t d)
{
    int a = (((angle_to(e, p->x, p->z) - e->dir + 16384) & 32767) - 16384) / 8; // RE2 units
    switch (e->state) {
    case SUT_ENTER:
        if (e->sub == 0) {
            sut_play(e, i, 10, 0, 0);
            e->sub = 1;
        }
        if (e->sub == 1) {
            if (e->trigger == 1) {
                sut.key = 1;
                sut.light = 1;
                e->sub = 2;
            }
            break;
        }
        if (e->sub == 2) {
            if (sut.key < 16)
                sut_play(e, i, 10, 1, 0);
            else if (e->trigger == 2)
                e->sub = 3;
            break;
        }
        if (e->sub == 3) {
            if (sut_play(e, i, 10, 1, 0)) {
                e->sub = 4;
                e->timer = 0;
            }
        } else if (e->sub == 4) {
            if (++e->timer >= 6)
                e->sub = 5;
        } else {
            sut_play(e, i, 10, 0, 1);
        }
        if (e->trigger == 3)
            sut_enter(e, SUT_WALK);
        break;
    case SUT_WALK: {
        int next = 0;
        e->answer[2] = d > 2800;
        if (p->dead || p->hp < 0) {
            sut_enter(e, SUT_STAND);
            break;
        }
        if (sut.timer > 220 && abs(a) < 300 && d > 3500) {
            next = SUT_CHARGE;
            sut.timer = 0;
        } else if (!sut.pause && !p->held) {
            uint32_t reach = (rnd() & 0x3F) == 1 ? 2600 : 2300;
            if (p->hp < 81)
                reach = 1900;
            if (d < reach && p->hp <= 40) {
                next = SUT_BOTH;
            } else if (d < reach && abs(a) < 400) {
                next = (a <= sut.bearing || (rnd() & 3) > 2) && a < 140 && (rnd() & 3) < 3 ? SUT_SWING : SUT_BOTH;
            } else {
                uint32_t near = (rnd() & 0x3F) == 0x17 ? 5500 : 6500;
                if (d > near && d < 7500 && abs(a) < 300)
                    next = SUT_CHARGE;
                else
                    e->dir = (e->dir + turn_delta(e, p->x, p->z, 0x20)) & 32767;
            }
        }
        sut_play(e, i, 1, 1, 0);
        e->dir = (e->dir + turn_delta(e, p->x, p->z, 0x20)) & 32767;
        sut.bearing = (int8_t)a;
        if (next)
            sut_enter(e, next);
        break;
    }
    case SUT_SWING: {
        if (sut_reaches(e, p, d, 10, 14, 19, 200, 1)) {
            sut.pause = 30;
            if (sut.kill) {
                sut_corpse_hurt(e, p);
            } else {
                sut.timer = 0;
                if (game_player_damage(15) == 2)
                    game_player_killed();
                else
                    game_player_hurt(sut_behind(e, p->dir) ? 2 : 1);
            }
        }
        int end = sut_play(e, i, 2, 1, 0), front = a >= -149 && a < 300 && d < 1800;
        e->dir = (e->dir + turn_delta(e, p->x, p->z, 0x10)) & 32767;
        if (sut.kill && sut.hit && front) {
            int32_t x, z;
            sut_turn_corpse(e, 0x80);
            sut_at(e, 100, 200, &x, &z);
            sut_draw_to(x, z, 150);
        }
        if (sut.key == 20 && (sut.kill || (sut.hit && !p->dead && p->hp >= 0 && front)))
            sut_enter(e, SUT_STAB);
        else if (end)
            sut_enter(e, SUT_WALK);
        break;
    }
    case SUT_BOTH: {
        // both calls run, each with its own last place
        int hit = sut_reaches(e, p, d, 10, 15, 19, 170, 3);
        hit |= sut_reaches(e, p, d, 16, 15, 19, 170, 3);
        if (hit) {
            sut.timer = 0;
            sut.pause = 48;
            if (sut_throw(e, i, p, 25)) {
                game_player_voice(3);
                sut_corpse_hurt(e, p);
                sut.cx = p->x;
                sut.cz = p->z;
                sut.cdir = p->dir;
                sut_enter(e, SUT_DRAW);
                sut.kill = 1;
                credit_kill(e, 0);
                break;
            }
        }
        if (p->hp >= 81 && sut.key >= 10 && sut.key <= 12 && d >= 2901) {
            sut_enter(e, SUT_WALK);
            break;
        }
        if (sut.key == 30 && !sut.hit) {
            e->dir = (e->dir + turn_delta(e, p->x, p->z, 0x20)) & 32767;
            sut_enter(e, SUT_WALK);
            break;
        }
        int end = sut_play(e, i, 4, 1, 0);
        e->dir = (e->dir + turn_delta(e, p->x, p->z, 8)) & 32767;
        if (end)
            sut_enter(e, SUT_WALK);
        break;
    }
    case SUT_CHARGE: {
        if (e->sub == 0) {
            sut.guard = 1; // 0x21c & 1: no hit stops him
            e->sub = 1;
        }
        if (sut.key < 27 && sut.anim == 8 && abs(a) > 700) { // Leon beside him: strikes at once
            sut.key = 27;
            e->no_blend = 1;
            sut.guard = 0;
        }
        if (sut.key >= 0x16 && sut.key <= 0x19)
            for (int k = 9; k <= 11; k++) {
                int32_t x, y, z;
                bone_point(e, k, NULL, &x, &y, &z);
                game_enemy_effect(1, 6, x, y, z, 0x800 / 64, 0);
            }
        int end = sut_play(e, i, 8, 1, 0);
        if (sut_reaches(e, p, d, 10, 27, 33, 400, 2)) {
            sut.timer = 0;
            if (sut_throw(e, i, p, 30))
                game_player_killed();
        }
        e->dir = (e->dir + turn_delta(e, p->x, p->z, sut.key < 20 ? 0x40 : 0x10)) & 32767;
        if (end)
            sut_enter(e, SUT_WALK);
        break;
    }
    case SUT_STAB:
        sut_stab(e, i, p, d);
        break;
    case SUT_DRAW: {
        int32_t x, z;
        if (e->sub < 2) {
            if (e->sub == 0) {
                e->sub = 1;
                e->timer = 0;
            }
            if (++e->timer == 7) {
                e->timer = 0;
                e->sub = 2;
            }
            if (!sut.t) {
                sut_at(e, 2000, 0, &x, &z);
                sut.t = sut_draw_to(x, z, 400);
            }
            sut_turn_corpse(e, 0x100);
            e->dir = (e->dir + turn_delta(e, sut.cx, sut.cz, 0x100)) & 32767;
        } else if (++e->timer == 15) {
            sut.t = 0;
            sut_enter(e, SUT_SWING);
            break;
        }
        sut.key = 0;
        sut_play(e, i, 2, 0, 0);
        break;
    }
    case SUT_REACT: // e->aggr: the move, 5 from behind, 6 / 7 from the front
        if (e->aggr != 5)
            e->dir = (e->dir + turn_delta(e, p->x, p->z, 8)) & 32767;
        if (sut_play(e, i, e->aggr, 1, 0))
            sut_enter(e, SUT_WALK);
        break;
    default: // SUT_STAND: turns away from Leon (0x80102b68: the angle is Leon's to him)
        if (p->hp < 0) {
            int to = (int)(atan2f((float)-(e->z - p->z), (float)(e->x - p->x)) * 32768.0f / (2.0f * 3.14159265f));
            int diff = ((to - e->dir + 16384) & 32767) - 16384;
            e->dir = (int16_t)((e->dir + (diff > 64 ? 64 : diff < -64 ? -64 : diff)) & 32767);
        }
        break;
    }
}

// 0x80102f90: what a hit does by the weapon (obj+0x21f = its item): nothing, or a chance to break
// off what he does. Its counters pick one hit in every block of n (FUN_80100e1c).
static void sut_shot(Enemy *e, int weapon, int from_behind)
{
    static const uint8_t lots[0x13] = { 0, 4, 0, 0, 0, 4, 4, 3, 3, 3, 0, 3, 0, 4, 3, 0, 4, 0, 4 };
    if (e->state < SUT_REACT || e->state > SUT_STAB || sut.kill)
        return;
    sut.timer = 0;
    int n = weapon > 0 && weapon < (int)sizeof(lots) ? lots[weapon] : 0;
    if (!n)
        return;
    uint32_t *lot = sut.lot[n == 3];
    if (lot[0] > 0x20 || !--lot[0]) {
        lot[0] = (uint32_t)n;
        lot[1] = 0x80000000u >> ((rnd() & 0xFF) % n);
    }
    int drawn = lot[1] >> 31;
    lot[1] <<= 1;
    if (!drawn || sut.guard)
        return;
    sut_enter(e, SUT_REACT);
    e->aggr = from_behind ? 5 : 6 + (rnd() & 1);
}

// The flames on him (init, FUN_8010e4dc): core effect 5 sub 3, held by his parts
static const struct { uint16_t size; uint8_t part; int16_t at[3]; } sut_flames[SUT_FLAMES] = {
    { 0x3000, 5, { -350, -300, 0 } },   { 0x1C81, 4, { 390, -200, 400 } },   { 0x13E9, 5, { 300, -100, -70 } },
    { 0x1C1D, 4, { 100, 0, 0 } },       { 0x15A9, 13, { 600, -200, -250 } }, { 0x25BD, 5, { -300, -200, -200 } },
    { 0x1D5B, 5, { -300, -100, 330 } }, { 0x14E2, 5, { -150, 300, 280 } },   { 0x173A, 6, { 0, 300, -300 } },
    { 0x173A, 12, { 300, 600, 0 } },    { 0x1866, 13, { -70, 800, -200 } },  { 0x18CA, 13, { 0, 0, 0 } },
    { 0x17F9, 8, { -400, -300, 0 } },   { 0x17F9, 8, { 240, 240, 250 } },
};

static void sut_flames_tick(Enemy *e)
{
    if (sut.burst || e->y > 5000 || !e->pose_valid) // still parked under the room
        return;
    for (int k = 0; k < SUT_FLAMES; k++) {
        int32_t at[3] = { sut_flames[k].at[0], sut_flames[k].at[1], sut_flames[k].at[2] }, x, y, z;
        bone_point(e, sut_flames[k].part, at, &x, &y, &z);
        if (!sut.lit)
            game_enemy_effect_at(SUT_FX + k, 5, 3, x, y, z, sut_flames[k].size / 64, 0);
        else
            game_enemy_effect_move(SUT_FX + k, x, y, z);
    }
    sut.lit = 1;
}

// FUN_801017e8: the third light of the shown cut stands 4500 over him, orange
static void sut_light(const Enemy *e)
{
    uint8_t *l = game_light_record(-1);
    if (!l)
        return;
    int16_t at[3] = { (int16_t)e->x, (int16_t)(e->y - 4500), (int16_t)e->z };
    uint16_t range = 7000;
    l[3] = 0;
    l[10] = 0xAA;
    l[11] = 0x46;
    l[12] = 0;
    memcpy(l + 0x1C, at, sizeof(at));
    memcpy(l + 0x26, &range, sizeof(range));
}

static void sut_heart(void) // FUN_80100c30: 40 frames a beat
{
    int n;
    switch (sut.beat) {
    case 0:
        sut.beat = 1;
        sut.beat_n = 0; // fall through
    case 1:
    case 3:
        n = sut.beat_n++;
        n = n * n * 0x800 / 100;
        sut.weight = (int16_t)(sut.beat == 1 ? n : 0x1000 - n);
        if (sut.beat_n == 10)
            sut.beat++;
        break;
    default:
        n = --sut.beat_n;
        n = n * n * 0x800 / 100;
        sut.weight = (int16_t)(sut.beat == 2 ? 0x1000 - n : n);
        if (!sut.beat_n)
            sut.beat = sut.beat == 2 ? 3 : 1;
        break;
    }
}

static void sut_tick(Enemy *e, int i, const EnemyTarget *p, uint32_t d)
{
    if (flag_get(2, 2))
        return;
    e->floor_y = e->y;
    e->answer[2] = 0;
    if (sut.scene) {
        sut_scene(e, p);
    } else {
        sut_fight(e, i, p, d);
        if (sut.corpse)
            sut_corpse_tick(e);
        sut_heart();
    }
    if (sut.light)
        sut_light(e);
    sut_flames_tick(e);
    if (e->hp < 20000)
        e->answer[1] = 1;
    if (e->hp < 10000)
        e->hp = 10000;
    if (sut.pause)
        sut.pause--;
    sut.timer++;
}

// Leon fires the rocket launcher (0x8010187c): it hits whenever he faces the tyrant within 300,
// at any range, and the end begins with the shot
int enemy_rocket_fired(int32_t x, int32_t z, int16_t dir)
{
    for (int i = 0; i < MAX_ENEMIES; i++) {
        Enemy *e = &enemies[i];
        if (!present(e) || !is_super_tyrant(e) || sut.scene || sut.kill || e->state == SUT_ENTER || e->state >= ST_DYING)
            continue;
        int to = (int)(atan2f((float)-(e->z - z), (float)(e->x - x)) * 32768.0f / (2.0f * 3.14159265f));
        if (abs(((to - dir + 16384) & 32767) - 16384) >= 300 * 8)
            continue;
        sut.scene = 1;
        sut.step = 0;
        e->state = ST_DYING; // never aimed at again
        return 1;
    }
    return 0;
}

// ---------------------------------------------------------------- the second tyrant's end
// Routine 3 (0x8010346c): he stands at (-14547, -14636), Leon aims from (-19025, -20861) in cut
// 11 while the script's function 15 speaks (member 0x18 = 1, back 3); the rocket leaves his hand
// (not to be seen himself) 10000, 5000 and 3000 in front of him in cuts 8, 9 and 10; he bursts, 15
// of his parts fly off; when the voice has ended Leon and the pieces are back where the shot fell
// and the flag of his death is set. The polygons of the other parts fly apart (sut_fly).
#define SUT_X -14547
#define SUT_Z -14636
static const uint8_t sut_parts[SUT_PIECES] = { 1, 2, 4, 6, 8, 9, 10, 11, 12, 14, 15, 16, 17, 18, 19 };
#define SUT_SMOKES(part) ((part) != 8 && (part) < 15 && ((part) < 9 || (part) > 11)) // 0x8010465a

void sut_part(const Enemy *e, int part, GmMtx *out)
{
    const Model *m = &types[e->type].model;
    int chain[16], n = 0;
    for (int b = part; b >= 0 && n < 16; b = m->bones[b].parent)
        chain[n++] = b;
    *out = gm_one;
    gm_turn(out->r, 0, e->dir, 0);
    out->t[0] = e->x;
    out->t[1] = e->y;
    out->t[2] = e->z;
    while (n--) {
        int b = chain[n];
        int32_t at[3], to[3];
        for (int c = 0; c < 3; c++)
            at[c] = m->bones[b].parent < 0 ? e->pose_ofs[c] : m->bones[b].pos[c];
        gm_apply(out, at, to);
        memcpy(out->t, to, sizeof(to));
        gm_turn(out->r, e->pose_rot[b][0], e->pose_rot[b][1], e->pose_rot[b][2]);
    }
}

static void sut_burst(Enemy *e) // 0x80100108
{
    for (int k = 0; k < SUT_PIECES; k++) {
        SutPiece *q = &sut.piece[k];
        GmMtx m;
        memset(q, 0, sizeof(*q));
        sut_part(e, sut_parts[k], &m);
        memcpy(q->r, m.r, sizeof(q->r));
        q->x = m.t[0];
        q->y = m.t[1];
        q->z = m.t[2];
        q->start = (int16_t)angle_re2(m.r[0][0], m.r[0][1]); // the turn about its own z axis
        q->roll = q->start;
        q->side = ((q->roll - 0x400) & 0xFFFF) < 0x800;
        q->angle = (int16_t)((rnd() & 0xFF) << 4);
        q->speed = 200 + (int8_t)rnd() / 2;
        q->vy = -200 + (int8_t)rnd();
        q->spin = (int16_t)((int8_t)rnd() * 2);
    }
    shadows[e - enemies].w = 0;
    sut.burst = 1;
}

static void sut_pieces_tick(const Enemy *e) // 0x8010024c
{
    for (int k = 0; k < SUT_PIECES; k++) {
        SutPiece *q = &sut.piece[k];
        q->t++;
        q->vy += q->t * q->t * 98 / 20 - (q->t - 1) * (q->t - 1) * 98 / 20;
        if (q->y >= 0) {
            q->speed /= 20;
            q->vy = -(q->vy / 28);
            q->y = 0;
            q->t = 0;
            q->accel = q->roll < 0x400 || (q->roll > 0x800 && q->roll < 0xC00) ? 10 : -10; // falls over
        }
        q->roll = (q->roll + q->spin) & 0xFFF;
        q->spin += q->accel;
        int side = ((q->roll - 0x400) & 0xFFFF) < 0x800;
        if (!q->accel)
            q->side = side;
        else if (side != q->side)
            q->spin = -(q->spin / 20);
        if (q->spin < 10 && (abs(q->roll - 0x400) < 10 || abs(q->roll - 0xC00) < 10))
            q->spin = q->accel = 0;
        int dir = (e->dir + q->angle * 8) & 32767;
        q->x += (q->speed * cosLerp(dir)) >> 12;
        q->z -= (q->speed * sinLerp(dir)) >> 12;
        q->y += q->vy;
    }
}

static void sut_leon_ahead(Enemy *e, int32_t ahead) // FUN_801016cc
{
    int32_t x, z;
    sut_at(e, ahead, 0, &x, &z);
    game_set_player_pos(x, 200, z);
    sut.ldir = (int16_t)((angle_re2(e->x - x, e->z - z) - 0x32) & 0xFFF); // RE2 units here
    game_set_player_dir(sut.ldir);
}

static void sut_scene(Enemy *e, const EnemyTarget *p)
{
    static const struct { int8_t cut; int16_t ahead; uint8_t ticks; } shots[3] = { { 8, 10000, 40 }, { 9, 5000, 32 }, { 10, 3000, 10 } };
    switch (sut.step) {
    case 0:
        sut.ex = e->x;
        sut.ez = e->z;
        e->x = SUT_X;
        e->z = SUT_Z;
        e->dir = 0x598 * 8;
        set_anim(e, SET_GAIT, 5, 10);
        e->no_blend = 1;
        sut.lx = p->x;
        sut.ly = p->y;
        sut.lz = p->z;
        sut.cdir = p->dir;
        sut.cut = game_cut_shown();
        game_set_player_pos(-19025, 200, -20861);
        game_set_player_dir(0x151);
        game_player_scene(1);
        flag_set(2, 7, 1);
        flag_set(2, 0, 1);
        flag_set(1, 0x17, 1);
        flag_set(1, 0x1B, 1);
        game_cut_change(11);
        e->answer[0] = 1;
        sut.step = 1;
        break;
    case 1:
        if (e->answer[0] == 2)
            flag_set(2, 0, 0);
        if (e->answer[0] != 3)
            break;
        flag_set(2, 0, 1);
        game_player_scene(2);
        sut.step = 2; // fall through
    case 2:
    case 3:
    case 4:
    case 5:
    case 6:
    case 7: { // 2, 4, 6: the cut; 3, 5, 7: the rocket flies
        int k = (sut.step - 2) / 2;
        if (!(sut.step & 1)) {
            game_scene_rocket(0, 0);
            game_cut_change(shots[k].cut);
            sut_leon_ahead(e, shots[k].ahead);
            sut.t = 0;
            sut.step++;
        }
        if (sut.t == 1)
            game_scene_rocket(k == 2 ? 2 : 1, (int16_t)(sut.ldir * 8));
        if (++sut.t == shots[k].ticks)
            sut.step++;
        break;
    }
    case 8:
        game_scene_rocket(0, 0);
        flag_set(1, 0x1D, 1);
        game_enemy_effect(3, 0x1F, e->x, -1800, e->z, 0x5000 / 64, 0);
        game_scene_blast();
        for (int k = 0; k < SUT_FLAMES; k++)
            game_enemy_effect_end(SUT_FX + k);
        game_voice(0, 3);
        sut_burst(e);
        sut.t = 0;
        sut.step = 9;
        break;
    case 9:
        sut_pieces_tick(e);
        if (sut.t++ < 14)
            game_enemy_effect(3, 0x1F, e->x + (int8_t)rnd() * 20, -2500 + (int8_t)rnd() * 20, e->z + (int8_t)rnd() * 20,
                              0x5000 / 64, 0);
        if (sut.t == 16) {
            flag_set(1, 0x1D, 0);
            for (int k = 0; k < SUT_PIECES; k++)
                if (SUT_SMOKES(sut_parts[k]))
                    game_enemy_effect(4, 0x0E, sut.piece[k].x, sut.piece[k].y, sut.piece[k].z, 0x2000 / 64, (rnd() & 0xFF) << 4);
        }
        if (sut.t < 40 || game_voice_playing()) // 40: should the voice be missing
            break;
        if (e->kill_flag)
            flag_set(e->kill_flag >> 8, e->kill_flag & 0xFF, 1);
        game_set_player_pos(sut.lx, 0, sut.lz);
        game_set_player_dir(sut.cdir / 8);
        sut.light = 0;
        sut.step = 10;
        break;
    case 10:
        if (e->answer[0] != 4)
            break;
        for (int k = 0; k < SUT_PIECES; k++) { // where he was when the shot fell; none in a wall
            SutPiece *q = &sut.piece[k];
            q->x += sut.ex - SUT_X;
            q->z += sut.ez - SUT_Z;
            for (int s = 0; s < 5; s++) // within 0x400
                q->gone |= game_wall_at(q->x + (s == 1 ? 624 : s == 2 ? -624 : 0), 0, q->z + (s == 3 ? 624 : s == 4 ? -624 : 0),
                                        400) != 0;
        }
        sut.dark = 1;
        e->x = sut.ex;
        e->z = sut.ez;
        game_cut_change(sut.cut);
        flag_set(1, 0x17, 0);
        flag_set(1, 0x1B, 0);
        flag_set(2, 7, 0);
        flag_set(2, 0, 0);
        game_player_scene(0);
        e->kill_flag = 0; // over: nothing moves here any more
        e->state = ST_DEAD;
        break;
    }
}

// The polygons of a part fly off along the normal of their first corner, all in one dark red
// (part flag 0x40, 0x8002c868 / 0x8002cbe8; set by 0x8010158c); way: 0x800960e8 for the tick
static void sut_fly(const EnemyType *t, int part, int way)
{
    static const uint8_t params[4] = { 1, 1, 1, 2 }; // 0x20-0x23: colour, normal, texture, vertex
    const Model *m = &t->model;
    for (int p = 0; p < t->pages; p++) {
        uint32_t off = m->lists[part * t->pages + p];
        if (!off)
            continue;
        const uint32_t *w = (const uint32_t *)((const uint8_t *)m->data + off);
        const uint32_t *end = w + 1 + w[0];
        int corners = 3, corner = 0, by[3] = { 0, 0, 0 };
        glBindTexture(0, t->tex[p]);
        for (w++; w < end;) {
            uint32_t cmds = *w++;
            for (; cmds; cmds >>= 8) {
                int cmd = cmds & 255;
                if (cmd == 0x40) {
                    corners = *w & 1 ? 4 : 3;
                    corner = 0;
                    glBegin((int)*w++);
                    glNormal(0);        // the colour is the same for all
                } else if (cmd == 0x41) {
                    glEnd();
                } else if (cmd == 0x21 && corner == 0) {
                    for (int c = 0; c < 3; c++)
                        by[c] = ((int32_t)(*w << (22 - 10 * c)) >> 22) * 4096 / 511 >> 10;
                } else if (cmd == 0x22) {
                    glTexCoord2t16((int16_t)*w, (int16_t)(*w >> 16));
                } else if (cmd == 0x23) {
                    glVertex3v16((int16_t)((int16_t)w[0] + by[0] * way), (int16_t)((int16_t)(w[0] >> 16) + by[1] * way),
                                 (int16_t)((int16_t)w[1] + by[2] * way));
                    corner = corner + 1 == corners ? 0 : corner + 1;
                }
                if (cmd >= 0x20 && cmd <= 0x23)
                    w += params[cmd - 0x20];
            }
        }
    }
}

void sut_draw(const EnemyType *t, const Enemy *e)
{
    static const uint8_t burst[6] = { 0, 3, 5, 7, 13, 20 };
    static const int16_t ways[16] = { 180, 354, 522, 684, 840, 990, 1134, 1272, 1404, 1530, 1650, 1764, 1872, 1974, 2070, 2160 };
    if (sut.step == 9 && sut.t < 16) {  // gone when the smoke comes (0x80103c0c)
        if (game_light_record(-1)) {    // or part_light would not set it back
            glMaterialf(GL_DIFFUSE, 0);
            glMaterialf(GL_EMISSION, RGB15(0x38 >> 2, 0x20 >> 2, 0x20 >> 2));
        }
        for (int k = 0; k < 6; k++) {
            GmMtx at;
            sut_part(e, burst[k], &at);
            glPushMatrix();
            glTranslatef32(at.t[0], at.t[1] - 10 * sut.t, at.t[2]);
            gm_turn_gl(at.r);
            sut_fly(t, burst[k], ways[sut.t]);
            glPopMatrix(1);
        }
        part_light(NULL);
    }
    for (int k = 0; k < SUT_PIECES; k++) {
        const SutPiece *q = &sut.piece[k];
        if (q->gone)
            continue;
        int32_t r[3][3];
        memcpy(r, q->r, sizeof(r));
        gm_turn(r, 0, 0, ((q->roll - q->start) & 0xFFF) * 8);
        glPushMatrix();
        glTranslatef32(q->x, q->y, q->z);
        gm_turn_gl(r);
        gm_lists(t, sut_parts[k]);
        glPopMatrix(1);
    }
}

static void sut_start(Enemy *e)
{
    actor_spawn(e);
    e->hp = 20000 + (easy() ? 250 : 200); // 0x80101b84: EASY 0x80104b40, else 0x80104b42
    if (is_super_tyrant(e))
        sut_spawn(e);
}

static void sut_turn(Enemy *e, int i, const EnemyTarget *p, uint32_t d)
{
    if (is_super_tyrant(e))
        sut_tick(e, i, p, d);
    else
        anim_step(e, NULL);
}

static void sut_struck(Enemy *e, int i, const Hit *h)
{
    (void)i;
    if (is_super_tyrant(e) && h->weapon == 0x11) // enemy_rocket_fired, or nothing
        return;
    actor_bleed(e, h);
    if (is_super_tyrant(e))
        sut_shot(e, h->weapon, shot_from_behind(e, h->dir));
}

static int sut_bodies(const Enemy *e, const Body **list)
{
    static const Body body[] = { { -1, 0, 1000 } };
    *list = body;
    return body_there(e) && is_super_tyrant(e) && !sut_outside(e);
}

const EnemyKind sut_kind = {
    .reset = sut_reset,
    .spawn = sut_start,
    .tick = sut_turn,
    .struck = sut_struck,
    .spared = actor_stands,
    .bodies = sut_bodies,
    .wall = 1000,
};
