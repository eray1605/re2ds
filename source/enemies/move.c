// re2ds - how enemies turn, walk and keep apart, and the angles and distances they go by.
#include <math.h>
#include <nds.h>
#include <stdint.h>
#include <stdlib.h>
#include <string.h>

#include "move.h"
#include "anim.h"
#include "body.h"
#include "crow.h"
#include "enemy.h"
#include "game.h"
#include "grab.h"
#include "kinds.h"
#include "licker.h"
#include "script.h"
#include "state.h"
#include "super_tyrant.h"
#include "surface.h"
#include "zombie.h"

#define ENEMY_RADIUS 400

// Would moving enemy i to (x, z) push it deeper into another enemy?
int crowded(int i, int32_t x, int32_t z)
{
    const Enemy *e = &enemies[i];
    if (off_floor(e) || (is_moth(e) && e->mo_air) || is_spiderling(e) || // a flying moth passes over the others
        (e->script_flags & (CHAR_NO_BODY | CHAR_STAYS)))
        return 0;
    for (int j = 0; j < MAX_ENEMIES; j++) {
        const Enemy *o = &enemies[j];
        if (j == i || !present(o) || o->state >= ST_DYING || is_person(o) || off_floor(o) || is_spiderling(o) ||
            (o->script_flags & CHAR_NO_BODY))
            continue; // people are the scripts' (Kendo's body in 101 wedged a zombie into the window)
        int64_t ox = o->x - x, oz = o->z - z, cx = o->x - e->x, cz = o->z - e->z;
        int64_t now = ox * ox + oz * oz, before = cx * cx + cz * cz;
        if (now < (int64_t)(4 * ENEMY_RADIUS * ENEMY_RADIUS) && now < before)
            return 1;
    }
    return 0;
}

// Would the player's step from (from_x, from_z) to (x, z) push him deeper
// into an enemy? Same rule as for walls: moving away is always allowed.
int player_half(void) // obj+0x9a by who is played: main.c, body_half
{
    int t = game_player_type();
    return t == PLAYER_SHERRY ? 250 : t == PLAYER_ADA || (t < 10 && (t & 1)) ? 350 : LEON_RADIUS;
}

static int person_half(const Enemy *e) // table 0x80011308, by type; the zombies 350
{
    int t = types[e->type].type;
    return is_girl(e) ? 250 : t == 0x40 || t == 0x42 ? 500 : is_person(e) && t >= 0x48 && !(t & 1) ? 450 : 350;
}

int enemy_blocks_player(int32_t from_x, int32_t from_z, int32_t x, int32_t z)
{
    for (int i = 0; i < MAX_ENEMIES; i++) {
        const Enemy *e = &enemies[i];
        if (!present(e) || e->state >= ST_DYING || kind_of(e)->no_body || is_alligator(e) || is_spiderling(e) ||
            (is_zombie(e) && e->state == ST_DOWN) ||
            (is_licker(e) && e->state == LICK_SCRIPT) || (off_floor(e) && !(is_licker(e) && on_wall(e))) || crow_up(e) || ((is_gb(e) || is_glast(e)) && e->airborne) ||
            sut_outside(e) || (e->script_flags & CHAR_NO_BODY))
            continue;
        int64_t nx = e->x - x, nz = e->z - z, ox = e->x - from_x, oz = e->z - from_z;
        int64_t now = nx * nx + nz * nz, before = ox * ox + oz * oz;
        const Body *b;
        int parts = bodies(e, &b);
        int touch = player_half() + person_half(e);
        if (!parts && !off_floor(e) && now < (int64_t)touch * touch && now < before)
            return 1;
        for (; parts > 0; parts--, b++) {
            int32_t bx, bz;
            body_at(e, b, &bx, &bz);
            nx = bx - x, nz = bz - z, ox = bx - from_x, oz = bz - from_z;
            now = nx * nx + nz * nz, before = ox * ox + oz * oz;
            if (now < (int64_t)(b->radius + player_half()) * (b->radius + player_half()) && now < before)
                return 1;
        }
    }
    return 0;
}

// an enemy standing in the box (main.c: a pushed object stops at one, FUN_80033b10)
int enemy_in_box(int32_t cx, int32_t cy, int32_t cz, int32_t hx, int32_t hy, int32_t hz)
{
    for (int i = 0; i < MAX_ENEMIES; i++) {
        const Enemy *e = &enemies[i];
        if (!present(e) || e->state >= ST_DYING || kind_of(e)->no_body || is_last(e) || off_floor(e) || ((is_gb(e) || is_glast(e)) && e->airborne))
            continue;
        int32_t dx = e->x - cx, dy = cy - (e->y - 900), dz = e->z - cz;
        if (dx >= -(hx + 450) && dx <= hx + 450 && dz >= -(hz + 450) && dz <= hz + 450 && dy >= -(hy + 900) &&
            dy < hy + 900)
            return 1;
    }
    return 0;
}

// DS angle (32768 = 360 degrees) from the enemy to (x, z); facing = (cos, -sin)
int angle_between(int32_t from_x, int32_t from_z, int32_t x, int32_t z)
{
    return (int)(atan2f((float)-(z - from_z), (float)(x - from_x)) * 32768.0f / (2.0f * 3.14159265f)) & 32767;
}

// Turns by at most rate RE2 units (4096 = 360 degrees) toward (x, z), away
// from it if rate < 0 (0x80014ef8).
void turn_toward(Enemy *e, int32_t x, int32_t z, int rate)
{
    int want = angle_to(e, x, z);
    if (rate < 0) {
        rate = -rate;
        want += 16384;
    }
    int diff = ((want - e->dir + 16384) & 32767) - 16384;
    int step = rate * 8;
    if (diff > step)
        e->dir += step;
    else if (diff < -step)
        e->dir -= step;
    else
        e->dir = want;
    e->dir &= 32767;
}

// Is (x, z) within +-half RE2 units of the facing? (0x80014fb4)
int in_cone(const Enemy *e, int32_t x, int32_t z, int half)
{
    int diff = ((angle_to(e, x, z) - e->dir + 16384) & 32767) - 16384;
    return abs(diff) < half * 8;
}

// A fast zombie (chase 0x801019d0, lunge 0x80102218) skips a keyframe when
// its key % 3 == 2 (FUN_80029e00). The PS1 takes the root motion as the
// difference to the last frame it read (FUN_8001581c, obj+0x20c), so the
// skipped key's distance comes along: a third faster, the animation too.
void fast_step(Enemy *e, int i, int moves)
{
    if ((!e->fast && e->burning != 1) || e->key % 3 != 2)
        return;
    int32_t fwd;
    anim_step(e, &fwd);
    if (moves)
        walk(e, i, fwd);
}

// Puts enemy i, were he at (*x, *z), out of the others' cylinders by the overlap along the line
// between the middles (FUN_800330d8, FUN_800328d4). 1 = it touched one.
static int put_apart(const Enemy *e, int i, int32_t *x, int32_t *z)
{
    const Body *list, *b;
    Body own[3];
    int n = pushed_by_others(e) ? step_bodies(e, &list) : 0, touched = 0;
    if (n > 0) // a copy: a second Ivy's or G2's is written into the same list (bodies)
        memcpy(own, list, n * sizeof(own[0]));
    for (int j = 0; j < MAX_ENEMIES && n > 0; j++) {
        const Enemy *o = &enemies[j];
        int parts = j == i || !present(o) || (o->script_flags & CHAR_NO_BODY) || abs(o->y - e->y) >= 3000 ? 0 : step_bodies(o, &b);
        for (; parts > 0; parts--, b++) {
            int32_t ox, oz, cx, cz;
            body_at(o, b, &ox, &oz);
            for (int k = 0; k < n; k++) {
                int32_t r = b->radius + own[k].radius;
                body_at(e, &own[k], &cx, &cz);
                int32_t dx = cx - e->x + *x - ox, dz = cz - e->z + *z - oz;
                if (dx <= -r || dx >= r || dz <= -r || dz >= r)
                    continue;
                int32_t dist = (int32_t)sqrtf((float)dx * dx + (float)dz * dz), over = r - dist;
                if (over <= 0)
                    continue;
                *x += dx * over / (dist + 1);
                *z += dz * over / (dist + 1);
                touched = 1;
            }
        }
    }
    return touched;
}

// A step of (mx, mz) as the PS1 does it: he goes all the way and is then put out of the others
// (put_apart) and out of the room's boxes (FUN_80033224: his first cylinder's middle with his
// radius for walls, obj+0x90). 1: a box touched (it goes to step_box, obj+0x114), 2: another
// enemy. Never deeper into something than he was: then the step is done by its x and z parts,
// each only where it is free.
int step_box;            // the last box touched + 1, 0 = none
uint64_t walked;         // the enemies that took a step in this tick (bits)
int step_to(Enemy *e, int i, int32_t mx, int32_t mz, int32_t y)
{
    const Body *own;
    int32_t x = e->x + mx, z = e->z + mz, cx, cz;
    int n = step_bodies(e, &own), ahead = n > 0 ? own[0].ahead : 0, free = (e->script_flags & CHAR_NO_WALLS) != 0, wall = free ? 0 : wall_radius(e), touched = put_apart(e, i, &x, &z) ? 2 : 0;
    step_box = 0;
    walked |= 1ull << i;
    if (wall) {
        int32_t ax = (ahead * cosLerp(e->dir)) >> 12, az = -((ahead * sinLerp(e->dir)) >> 12);
        cx = x + ax;
        cz = z + az;
        step_box = game_push_out(&cx, &cz, e->x, e->z, wall, y);
        if (step_box) {
            int32_t dx = cx - ax - x, dz = cz - az - z;
            if (is_zombie(e)) { // out of a window or just up (200, then 500): 60 a tick, not all at once
                dx = dx > 60 ? 60 : dx < -60 ? -60 : dx;
                dz = dz > 60 ? 60 : dz < -60 ? -60 : dz;
            }
            x += dx;
            z += dz;
            touched |= 1;
        }
    }
    // pushed: his middle may come nearer to a wall than game_blocked's 400, but not than 100
    if (free || !game_blocked(e->x, e->z, x, z, y) || (step_box && game_enemy_fits(e->x, e->z, x, z, y))) {
        e->x = x;
        e->z = z;
        return touched;
    }
    if (game_blocked(e->x, e->z, e->x + mx, e->z, y))
        touched |= 1;
    else if (!crowded(i, e->x + mx, e->z))
        e->x += mx;
    if (game_blocked(e->x, e->z, e->x, e->z + mz, y))
        touched |= 1;
    else if (!crowded(i, e->x, e->z + mz))
        e->z += mz;
    return touched;
}

void stand_aside(Enemy *e, int i)
{
    int32_t x = e->x, z = e->z;
    if (e->routine != 8 && !off_floor(e) && !(is_zombie(e) && e->state == ST_SPLIT) && grab.enemy != i && put_apart(e, i, &x, &z))
        step_to(e, i, 0, 0, is_zombie(e) ? e->y : e->floor_y);
}

void walk(Enemy *e, int i, int32_t step_len)
{
    int32_t start_x = e->x, start_z = e->z;
    int32_t mx = (step_len * cosLerp(e->dir)) >> 12;
    int32_t mz = -((step_len * sinLerp(e->dir)) >> 12);
    e->blocked = step_to(e, i, mx, mz, e->y) & 1;
    int32_t moved = (int32_t)sqrtf((float)(e->x - start_x) * (e->x - start_x) + (float)(e->z - start_z) * (e->z - start_z));
    if (moved > 200)
        enemy_jumps++;
    if (moved > enemy_jump_max)
        enemy_jump_max = moved;
}

// RE2 angle (4096 = 360 degrees) of a world direction (FUN_80014e4c)
int angle_re2(int32_t x, int32_t z)
{
    return (int)(atan2f((float)-z, (float)x) * 4096.0f / (2.0f * 3.14159265f)) & 4095;
}

// how far to turn toward (x, z), at most rate RE2 units (FUN_80014fb4); DS units
int turn_delta(const Enemy *e, int32_t x, int32_t z, int rate)
{
    int diff = ((angle_to(e, x, z) - e->dir + 16384) & 32767) - 16384;
    int step = rate * 8;
    return diff > step ? step : diff < -step ? -step : diff;
}

// dist along dir (DS units) against the room's walls; 1 if it got all the way
int move_dir(Enemy *e, int i, int16_t dir, int32_t dist)
{
    return !step_to(e, i, (dist * cosLerp(dir)) >> 12, -((dist * sinLerp(dir)) >> 12), e->floor_y);
}

// FUN_8001503c(obj, to, step): one turn of obj+0x76 toward to by step (RE2 units), onto it
// when it is that close
int turn_once_re2(int from, int to, int step)
{
    int diff = (to - from + step) & 0xFFF;
    if (diff < 2 * step)
        return to;
    return (diff <= 0x800 ? from + step : from - step) & 0xFFF;
}

// 0x80101798, every tick: it snaps at the hanging cylinder - part 6 and 7 bend, the
// cylinder is pushed along before it and hangs on part 6 from step 3 on, sliding into place
int32_t nearer(int32_t v, int32_t to, int step) // FUN_80019adc
{
    return v < to ? (v + step < to ? v + step : to) : (v - step > to ? v - step : to);
}

void turn_to_dir(Enemy *e, int16_t dir, int rate)
{
    int diff = ((dir - e->dir + 16384) & 32767) - 16384, max = rate * 8;
    e->dir = (int16_t)((e->dir + (diff > max ? max : diff < -max ? -max : diff)) & 32767);
}

int facing_like(const Enemy *e, int16_t dir, int half)
{
    return abs(((dir - e->dir + 16384) & 32767) - 16384) < half * 8;
}
