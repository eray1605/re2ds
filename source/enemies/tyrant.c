// re2ds - Mr. X.
//
// The Tyrant (type 0x2a; overlay of CDEMD0.EMS at 0x80100000, states in
// table 0x80104cb4; docs/enemy-others.md). 20000+ HP: shots only slow him
// down. He walks at Leon (turning 0x30 a tick) whenever he is closer than
// 5500 and, in reach and facing him, swipes or punches: three attacks
// (states 25 / 26 / 27: keys, range and damage below). The animation numbers
// are those of the state routines; a spawn with the hold status (0x4000)
// stands until the room script clears it.
#include <math.h>
#include <nds.h>
#include <stdint.h>
#include <stdlib.h>
#include <string.h>

#include "tyrant.h"
#include "anim.h"
#include "assets.h"
#include "birkin_g2.h"
#include "body.h"
#include "enemy.h"
#include "game.h"
#include "move.h"
#include "script.h"
#include "state.h"
#include "surface.h"
#include "victim.h"
#include "voice.h"

#define TY_STAND 0
#define TY_WALK 1
#define TY_ATTACK 3
#define TY_PAUSE 4
#define TY_FLINCH 5             // routine 2 kinds 0 / 1 (0x80103fbc / 0x80104078): moves 4 / 5, 9
#define TY_RISE 6               // ... kind 3's end: move 11
#define TY_DOWN 23              // ... kind 3 (0x801040e8): move 10, then he lies (>= ST_DYING: never hit)
#define TY_BREAK_IN 7           // held variant 6 (state 15, 0x8010372c): through the wall with move 16
#define TY_SCENE 8              // held variant 4 (state 13, 0x80103050): room 604's scene
#define TY_WALK_ANIM 1
#define TY_FAST_ANIM 8
#define TY_STAND_ANIM 0
#define TY_LIFE 20000           // what a shot cannot take: under it he goes down (0x80103ec8)

#define TY_FINISH 9             // mode 16 (0x80103844): the end of a Leon he has punched down
// His attacks by mode (0x80104d00), chosen in ty_decide. sweep: the hit is the sector the part has
// swept since the last tick (FUN_801003dc), else its distance (FUN_801002c0). Mode 7 (move 15) is
// never entered
#define TY_PUNCHES 0
#define TY_BACKHAND 1
#define TY_SWING 2
#define TY_BOTH 3
static const struct { uint8_t anim, part, key0, key1; uint16_t range; uint8_t damage, turn, sweep, throws; } ty_attack[5] = {
    { 2, 12, 56, 59, 850, 50, 4, 0, 1 },      // 3, 0x8010204c: both fists; it ends him
    { 6, 12, 5, 14, 600, 20, 8, 1, 1 },       // 4, 0x801022cc: a punch
    { 7, 15, 5, 14, 600, 20, 8, 1, 1 },       // 5, 0x80102444: ... with the other hand
    { 12, 12, 47, 50, 550, 40, 8, 0, 0 },     // 6, 0x801025b0: the swing
    { 3, 12, 21, 25, 750, 30, 24, 0, 1 },     // 8, 0x801029d4: the backhand, running up
};

// His moves are those of the second set: the init swaps the first two (0x80101354), but not for
// variant 7. The first holds one walk only
static void ty_anim(Enemy *e, int n, int key)
{
    set_anim(e, (e->flags & 0x0F) == 7 ? SET_GAIT : SET_MAIN, n, key);
}

// What he can take beyond 20000 (tables 0x80104660 / 0x80104674, EASY): by the class of the spawn
// (status 0x300), and some rooms have their own - with a class
static int ty_life(Enemy *e)
{
    static const uint16_t life[2][10] = { { 250, 450, 300, 300, 220, 300, 400, 300, 400, 350 },
                                          { 180, 340, 220, 240, 175, 240, 310, 240, 310, 300 } };
    static const struct { uint16_t room; uint8_t cls; } rooms[7] = {
        { 0x117, 1 }, { 0x10D, 1 }, { 0x507, 1 }, { 0x109, 1 }, { 0x20D, 1 }, { 0x20C, 2 }, { 0x602, 2 } };
    int id = (script_stage + 1) << 8 | script_room;
    for (int k = 0; k < 7; k++)
        if (rooms[k].room == id) {
            e->flags = (e->flags & ~0x300) | rooms[k].cls << 8;
            return TY_LIFE + life[easy() != 0][3 + k];
        }
    int cls = e->flags >> 8 & 3;
    return cls ? TY_LIFE + life[easy() != 0][cls - 1] : 20250;
}

static void tyrant_spawn(Enemy *e)
{
    e->hp = ty_life(e);
    e->floor_y = e->y;
    memset(e->ty_wait, 0, sizeof(e->ty_wait));
    e->ty_fast = 0;
    e->ty_box = e->ty_stuck = 0;
    e->ty_px = e->ty_pz = 0;
    ty_anim(e, TY_STAND_ANIM, 0);
    new_state(e, TY_STAND);
}

// A shot (routine 2, FUN_80103eb8): under 20000 HP he goes down (kind 3);
// else he flinches with move 4 or 5 - or 9 with status 0x20 - turning to
// Leon, unless a draw (FUN_80100630, taken as 1 in 4 here) lets it pass.
static void tyrant_shot(Enemy *e)
{
    if (e->state >= ST_DYING || e->state == TY_RISE || e->state == TY_FINISH)
        return;
    if (e->hp < TY_LIFE) {
        // down counts as beaten (FUN_800188ac): his set flag - room 10D drops an item on it
        if (e->kill_flag) {
            flag_set(e->kill_flag >> 8, e->kill_flag & 0xFF, 1);
            e->kill_flag = 0;
        }
        new_state(e, TY_DOWN);
        ty_anim(e, 10, 0);
        e->trigger = 0;
        return;
    }
    if (e->state == TY_FLINCH || !(rnd() & 3))
        return;
    new_state(e, TY_FLINCH);
    ty_anim(e, 4 + (rnd() & 1), 0);
}

// One keyframe of the room's animation (or his own) with its root motion,
// free of the room's walls (obj[0] | 8 in the scene); 1 on the last key.
int ty_scene_step(Enemy *e, int moves)
{
    const Model *m = anim_model(e);
    const ModelAnim *a = &m->anims[e->anim];
    if (!a->count)
        return 1;
    int prev = e->key;
    e->key = (e->key + 1) % a->count;
    if (moves) {
        int32_t fwd = frame_speed(m, a, e->key) - (e->key == 0 ? 0 : frame_speed(m, a, prev));
        e->x += (fwd * cosLerp(e->dir)) >> 12;
        e->z -= (fwd * sinLerp(e->dir)) >> 12;
    }
    return e->key == a->count - 1;
}

static void ty_room_anim(Enemy *e, int i, int n, int key)
{
    e->anim_set = room_sets[i];
    e->anim = n < e->anim_set->header->num_anims ? n : 0;
    int count = e->anim_set->anims[e->anim].count;
    e->key = count ? key % count : 0;
}

static void ty_own_anim(Enemy *e, int n)
{
    if (e->anim_set || e->anim != types[e->type].set_start[SET_MAIN] + n) { // variant 4: swapped
        e->anim_set = NULL;
        ty_anim(e, n, 0);
    }
}

// Room 604 (held, variant 4; state 13 0x80103050, steps table 0x8010009c):
// the script drives him with member 0x17 = 1 ... 8. He waits above the room
// (y -25000), drops with his own move 14 from key 51 (1000 a frame down
// to -18000) and lands; 2 / 3 his own moves 1 and 9; 4 room move 1; 5 turns
// round with room move 1, then his own move 8; 6 room move 2; 7 room move 3;
// 8 turns round, room move 4, then room move 0. All free of the room's walls.
static void tyrant_scene(Enemy *e, int i)
{
    int t = e->trigger;
    switch (e->sub) {
    case 0:
        e->y = -25000;
        e->trigger = 0;
        e->sub = 1;
        break;
    case 1:
        if (t != 1)
            break;
        e->y = -24000;
        ty_own_anim(e, 14); // his own set: steps 1-3 call FUN_800289d4 with the routine's set
        {
            int count = anim_model(e)->anims[e->anim].count;
            e->key = count ? 51 % count : 0;
        }
        e->sub = 2;
        // fall through
    case 2:
        ty_scene_step(e, 0);
        e->y += 1000;
        if (e->y >= -18000) {
            e->y = -18000;
            e->sub = 3;
        }
        break;
    case 3:
        if (ty_scene_step(e, 0))
            e->sub = 4;
        break;
    case 4:
        if (t == 2)
            e->sub = 5;
        break;
    case 5:
        ty_own_anim(e, 1);
        ty_scene_step(e, 0);
        if (t == 3) {
            ty_own_anim(e, 9);
            e->sub = 6;
        }
        break;
    case 6:
        if (ty_scene_step(e, 0))
            e->sub = 7;
        break;
    case 7:
        if (t == 4) {
            ty_room_anim(e, i, 1, 0);
            e->sub = 8;
        }
        break;
    case 8:
        if (ty_scene_step(e, 1))
            e->sub = 9;
        break;
    case 9:
        if (t == 5) {
            e->dir = (e->dir + 16384) & 32767;
            ty_room_anim(e, i, 1, 0);
            e->sub = 10;
        }
        break;
    case 10:
        if (e->anim_set && ty_scene_step(e, 1))
            ty_own_anim(e, 8);
        else if (!e->anim_set)
            ty_scene_step(e, 0);
        if (t == 6) {
            ty_room_anim(e, i, 2, 0);
            e->sub = 11;
        }
        break;
    case 11:
        ty_scene_step(e, 1);
        if (t == 7) {
            ty_room_anim(e, i, 3, 0);
            e->sub = 12;
        }
        break;
    case 12:
        if (ty_scene_step(e, 1))
            e->sub = 13;
        break;
    case 13:
        if (t == 8) {
            e->dir = (e->dir + 16384) & 32767;
            ty_room_anim(e, i, 4, 0);
            e->sub = 14;
        }
        break;
    case 14:
        if (ty_scene_step(e, 1)) {
            ty_room_anim(e, i, 0, 0);
            e->sub = 15;
        }
        break;
    case 15:
        if (ty_scene_step(e, 1))
            e->sub = 16;
        break;
    default: // the scene is over: the script takes it from here
        break;
    }
}

// What he does next (FUN_8010197c), looked at on every step
static void ty_decide(Enemy *e, const EnemyTarget *p, uint32_t d)
{
    if (p->dead || p->hp < 0 || !p->can_grab)
        return;
    int a = (((angle_to(e, p->x, p->z) - e->dir + 16384) & 32767) - 16384) / 8, off = abs(a), attack = -1;
    if (off < 0x2AA && d < 2000 && p->hp < 71) { // a wall behind Leon
        int dir = angle_to(e, p->x, p->z);
        if (game_wall_at(p->x + ((700 * cosLerp(dir)) >> 12), p->y, p->z - ((700 * sinLerp(dir)) >> 12), 0))
            attack = 3;
    }
    if (attack < 0 && p->hp < 51 && !e->ty_wait[TY_BOTH] && off < 0x2AA && d < 2200)
        attack = 0;
    if (attack < 0 && e->ty_wait[TY_PUNCHES] && !e->ty_wait[TY_SWING] && off < 0x2AA && d < 2200)
        attack = 3;
    if (attack < 0 && !e->ty_wait[TY_PUNCHES] && d < (p->hp < 41 ? 2000 : 2200)) {
        if (p->hp < 41 ? off < 500 : off < 800 && (off > 35 || d < 1600))
            attack = a > 0 ? 1 : 2;
        else
            e->dir = (e->dir + turn_delta(e, p->x, p->z, 0x20)) & 32767;
    }
    if (attack < 0 && !e->ty_wait[TY_BACKHAND] && (e->flags & 0x300) != 0x100 && !e->ty_fast && p->hp >= 81 &&
        (rnd() & 0x1F) == 8 && d - 3201 <= 498 && off < 200)
        attack = 4;
    if (attack < 0)
        return;
    e->aggr = (uint8_t)attack;
    new_state(e, TY_ATTACK);
}

// The blow lands (once an attack)
static int ty_reaches(Enemy *e, const EnemyTarget *p, uint32_t d, int part, int *behind)
{
    const typeof(ty_attack[0]) *a = &ty_attack[e->aggr];
    int32_t at[3];
    int px = e->ty_px, pz = e->ty_pz;
    g2_point(e, part, 0, at);
    e->ty_px = (int16_t)at[0];
    e->ty_pz = (int16_t)at[2];
    if (e->timer2 || e->key < a->key0 || e->key > a->key1 || !p->can_grab || p->dead)
        return 0;
    if (!a->sweep) {
        int64_t dx = p->x - at[0], dz = p->z - at[2];
        if (dx * dx + dz * dz > (int64_t)a->range * a->range)
            return 0;
    } else {
        float nx = (float)(at[0] - e->x), nz = (float)(at[2] - e->z), ox = (float)(px - e->x), oz = (float)(pz - e->z);
        if (d >= (uint32_t)(sqrtf(nx * nx + nz * nz) + sqrtf(ox * ox + oz * oz) + 2 * 400 + 500) / 2)
            return 0;
        int from = angle_to(e, px, pz) / 8, to = angle_to(e, at[0], at[2]) / 8, span = (to - from) & 0xFFF;
        if (span > 0x7FF) {
            from = to;
            span = 0x1000 - span;
        }
        int in = (angle_to(e, p->x, p->z) / 8 - (from - a->range)) & 0xFFF;
        if (!in || in >= span + 2 * a->range)
            return 0;
    }
    e->timer2 = 1;
    // the side the hand comes from (FUN_80100784)
    int from = (int)(atan2f((float)-(p->z - pz), (float)(p->x - px)) * 32768.0f / (2.0f * 3.14159265f));
    *behind = ((from - p->dir + 8192) & 32767) < 16384;
    return 1;
}

// Leon's side of the end (0x80103c18): he sinks down, is struck, lies
static struct { int32_t x, z; int16_t dir; uint8_t step, anim, key, ticks, half; } ty_end;

static void ty_leon_tick(Enemy *e)
{
    const EnemyType *t = &types[e->type];
    int same = ((e->dir - ty_end.dir + 8192) & 32767) < 16384;
    int to = angle_re2(e->x - ty_end.x, e->z - ty_end.z) + (same ? 0x800 : 0);
    int first = t->set_start[SET_PLAYER], count;
#define TY_END_KEYS(n) (t->model.anims[first + (n)].count)
    switch (ty_end.step) {
    case 0:
        game_player_voice(1 + same);
        ty_end.anim = 3;
        ty_end.key = 0;
        ty_end.step = 1;
        break;
    case 1: // from key 6 on at half speed
        ty_end.dir = (int16_t)(turn_once_re2(ty_end.dir / 8, to & 0xFFF, 0x40) * 8);
        ty_end.half ^= 1;
        if ((ty_end.key < 6 || ty_end.half) && ty_end.key + 1 < TY_END_KEYS(3))
            ty_end.key++;
        if (ty_end.key >= 26) {
            game_player_voice(1 + same);
            ty_end.anim = 0;
            ty_end.key = 16;
            ty_end.step = 2;
        }
        break;
    case 2:
        ty_end.dir = (int16_t)(turn_once_re2(ty_end.dir / 8, to & 0xFFF, 0x10) * 8);
        if (ty_end.key + 1 < TY_END_KEYS(0))
            ty_end.key++;
        else
            ty_end.step = 3;
        break;
    case 3:
        if (++ty_end.ticks >= 36) {
            game_player_voice(1 + same);
            ty_end.anim = 5;
            ty_end.key = 0;
            ty_end.step = 4;
        }
        break;
    case 4:
        count = TY_END_KEYS(5);
        if (ty_end.key < 12 && ty_end.key + 1 < count)
            ty_end.key++;
        break;
    }
#undef TY_END_KEYS
    game_player_pose(&t->model, first + ty_end.anim, ty_end.key, ty_end.x, ty_end.z, ty_end.dir);
}

static void ty_draw_near(Enemy *e, int ahead, int aside, int step)
{
    int32_t c = cosLerp(e->dir), sn = sinLerp(e->dir);
    int32_t dx = e->x + ((ahead * c + aside * sn) >> 12) - ty_end.x, dz = e->z + ((aside * c - ahead * sn) >> 12) - ty_end.z;
    float far = sqrtf((float)dx * dx + (float)dz * dz);
    if (far > step) {
        dx = (int32_t)(dx * step / far);
        dz = (int32_t)(dz * step / far);
    }
    ty_end.x += dx;
    ty_end.z += dz;
}

static void ty_finish(Enemy *e, const EnemyTarget *p)
{
    int same = ((e->dir - ty_end.dir + 8192) & 32767) < 16384;
    int ahead = same ? 1600 : 2000, aside = same ? 300 : 270;
    if (e->sub == 0) {
        memset(&ty_end, 0, sizeof(ty_end));
        ty_end.x = p->x;
        ty_end.z = p->z;
        ty_end.dir = p->dir;
        e->timer = 0;
        e->sub = 1;
    }
    int to = (angle_re2(ty_end.x - e->x, ty_end.z - e->z) + 0x60) & 0xFFF;
    if (e->sub == 1) {
        anim_step(e, NULL);
        ty_draw_near(e, ahead, aside, 300);
        e->dir = (int16_t)(turn_once_re2(e->dir / 8, to, 0x30) * 8);
        if (++e->timer > 6) {
            ty_anim(e, 12, 9);
            e->sub = 2;
        }
    } else if (e->sub == 2) {
        anim_step(e, NULL);
        ty_draw_near(e, ahead, aside, 250);
        if (e->key == 50) {
            int32_t at[3];
            g2_point(e, 12, 0, at);
            game_blood(0, at[0], at[1], at[2], e->dir, 40, p->y);
        }
        if (e->key == 63) {
            ty_anim(e, 13, 0);
            e->sub = 3;
        }
    } else {
        e->dir = (int16_t)(turn_once_re2(e->dir / 8, to, 0x30) * 8);
        anim_step(e, NULL);
        if (e->key == 149)
            e->key = 116;
    }
    ty_leon_tick(e);
}

// A key of his move with its way, against the room's walls
static int ty_step(Enemy *e, int i, uint32_t d)
{
    int32_t fwd;
    int done = anim_step(e, &fwd);
    if (fwd < 0)
        move_dir(e, i, (e->dir + 16384) & 32767, -fwd);
    else if (d > 900)
        move_dir(e, i, e->dir, fwd);
    return done;
}

// Walking into the side of a box (facing within 80 of it) counts; once it did 16 ticks on end
// the count stays, from 61 on he turns 32 a tick more, away from the box's middle
// (FUN_8010110c), until 93, with the long steps for one tick.
static void ty_turn(Enemy *e, int32_t gx, int32_t gz)
{
    int count;
    const RoomBox *b = game_room_boxes(&count);
    if (e->ty_box && e->ty_box <= count) {
        b += e->ty_box - 1;
        int into = (box_side(b, e->x, e->z) * 0x400 + 0x800) * 8;
        int off = ((into - e->dir + 16384) & 32767) - 16384;
        if (off >= -80 * 8 && off < 80 * 8)
            e->ty_stuck++;
        else if (e->ty_stuck < 16)
            e->ty_stuck = 0;
    }
    e->dir = (e->dir + turn_delta(e, gx, gz, e->ty_fast ? 0x20 : 0x30)) & 32767;
    if (e->ty_stuck < 61 || !e->ty_box || e->ty_box > count)
        return;
    if (e->ty_stuck >= (e->ty_fast ? 49 : 93))
        e->ty_stuck = 0;
    int off = ((angle_to(e, b->x + b->w / 2, b->z + b->d / 2) - e->dir + 16384) & 32767) - 16384;
    e->dir = (e->dir + (off > 0 ? -32 * 8 : 32 * 8)) & 32767;
}

static void tyrant_tick(Enemy *e, int i, const EnemyTarget *p, uint32_t d)
{
    int32_t fwd;
    int far = d >= ((e->flags & 0x300) == 0x100 ? 0x1965 : 0x157D);
    for (int k = 0; k < 4; k++)
        if (e->ty_wait[k])
            e->ty_wait[k]--;
    switch (e->state) {
    case TY_STAND:
        anim_step(e, NULL);
        // Held (status 0x4000), the PS1 starts him in state 9 + variant (table 0x80104c90).
        // Variant 6 (rooms 20C, 20D) waits for member 0x17 = 1 from the script, then
        // breaks in through the wall; the others (604's scene: variant 4, steps 1-8) are
        // left standing until the script clears the hold (member 7).
        if ((e->flags & EF_HOLD) && (e->flags & 0x0F) == 4 && room_sets[i]) {
            new_state(e, TY_SCENE);
            e->sub = 0;
            tyrant_scene(e, i);
            break;
        }
        if ((e->flags & EF_HOLD) && (e->flags & 0x0F) == 6 && e->trigger == 1) {
            e->trigger = 0;
            new_state(e, TY_BREAK_IN);
            ty_anim(e, 16, 0);
            break;
        }
        if (!(e->flags & EF_HOLD) && !p->dead && same_floor(e, p))
            new_state(e, TY_WALK);
        break;
    case TY_SCENE:
        if (!(e->flags & EF_HOLD)) { // the script let him go (member 7)
            e->anim_set = NULL;
            ty_anim(e, TY_STAND_ANIM, 0);
            new_state(e, TY_STAND);
            break;
        }
        tyrant_scene(e, i);
        break;
    case TY_BREAK_IN: { // no room collision on the way (obj[0] | 8), then he walks free
        int done = anim_step(e, &fwd);
        e->x += (fwd * cosLerp(e->dir)) >> 12;
        e->z -= (fwd * sinLerp(e->dir)) >> 12;
        if (done) {
            e->flags &= ~EF_HOLD;
            new_state(e, TY_WALK);
        }
        break;
    }
    case TY_WALK: // modes 1 and 2 (0x80101d6c, 0x80101ee4): from afar with long steps until he is close
        if (e->ty_fast ? d < 0xED7 : far) {
            e->ty_fast ^= 1;
            e->sub = 0;
        }
        if (e->sub == 0) {
            ty_anim(e, e->ty_fast ? TY_FAST_ANIM : TY_WALK_ANIM, 0);
            e->sub = 1;
            e->ty_stuck = 0;
        }
        if (p->dead || (e->flags & EF_HOLD)) {
            ty_anim(e, TY_STAND_ANIM, 0);
            new_state(e, TY_STAND);
            break;
        }
        ty_turn(e, e->has_goal ? e->goal_x : p->x, e->has_goal ? e->goal_z : p->z);
        step_box = 0;
        ty_step(e, i, d);
        e->ty_box = (uint8_t)step_box;
        ty_decide(e, p, d);
        break;
    case TY_ATTACK: {
        const typeof(ty_attack[0]) *a = &ty_attack[e->aggr];
        if (e->sub == 0) {
            ty_anim(e, a->anim, 0);
            e->sub = 1;
            e->timer2 = 0;
            if (e->aggr == 4)
                e->ty_wait[TY_BACKHAND] = 200;
        }
        if (e->aggr == 0 && e->key > 0 && e->key < 52 && (d > 0x1068 || !in_cone(e, p->x, p->z, 0x352))) {
            e->ty_wait[TY_BOTH] = 30; // he got away: not again so soon
            new_state(e, TY_WALK);
            break;
        }
        int done = ty_step(e, i, d), behind = 0;
        e->dir = (e->dir + turn_delta(e, p->x, p->z, a->turn)) & 32767;
        if (ty_reaches(e, p, d, a->part, &behind)) {
            int32_t y = p->y - 1500;
            const EnemyType *t = &types[e->type];
            int first = t->set_start[SET_PLAYER];
            sound_at(e, 2);
            game_blood(0, e->ty_px, y, e->ty_pz, e->dir, 25, p->y);
            // 0x8010432c from the front: thrown back; 0x801044a8 from behind: on his face
            const PlayerFling f[2] = { { (int16_t)(first + 2), (int16_t)(first + 3), -600, 112, 15 },
                                       { (int16_t)(first + 4), (int16_t)(first + 1), 500, 30, 60 } };
            if (game_player_damage(a->damage) == 2) {
                if (e->aggr == 0 && t->num_sets > SET_PLAYER) {
                    credit_kill(e, 0);
                    game_player_grabbed(1);
                    new_state(e, TY_FINISH);
                    ty_finish(e, p);
                    break;
                }
                game_player_killed();
            } else if (a->throws && t->num_sets > SET_PLAYER) {
                game_player_flung(&t->model, &f[behind], behind, behind ? e->dir : (e->dir + 16384) & 32767, 0x200);
            } else {
                game_player_hurt(((p->dir - e->dir + 8192) & 32767) < 16384 ? 2 : 1);
            }
        }
        if (done) {
            if (e->aggr == 1 || e->aggr == 2)
                e->ty_wait[TY_PUNCHES] = 35;
            else if (e->aggr == 3)
                e->ty_wait[TY_SWING] = 50;
            new_state(e, TY_WALK);
        }
        break;
    }
    case TY_FINISH:
        ty_finish(e, p);
        break;
    case TY_FLINCH:
        e->dir = (e->dir + turn_delta(e, p->x, p->z, 8)) & 32767;
        if (ty_step(e, i, d))
            new_state(e, TY_WALK);
        break;
    case TY_DOWN: { // falls, then lies until the room script wakes him (member 0x17, obj+0x1d4)
        const ModelAnim *a = &anim_model(e)->anims[e->anim];
        if (e->key + 1 < a->count)
            anim_step(e, NULL);
        else if (e->trigger) {
            e->trigger = 0;
            e->hp = ty_life(e);
            new_state(e, TY_RISE);
            ty_anim(e, 11, 0);
        }
        break;
    }
    case TY_RISE:
        if (anim_step(e, NULL))
            new_state(e, TY_WALK);
        break;
    default:
        anim_step(e, NULL);
        break;
    }
}

static void tyrant_struck(Enemy *e, int i, const Hit *h)
{
    (void)i;
    e->hp -= h->damage;
    game_blood(0, e->x, e->y - 1800, e->z, h->dir, 20, e->floor_y);
    tyrant_shot(e);
}

static int tyrant_bodies(const Enemy *e, const Body **list)
{
    static const Body body[] = { { -1, 0, 700 } };
    *list = body;
    return body_there(e) && e->state != TY_SCENE && e->state != TY_BREAK_IN;
}

const EnemyKind tyrant_kind = {
    .spawn = tyrant_spawn,
    .tick = tyrant_tick,
    .struck = tyrant_struck,
    .bodies = tyrant_bodies,
    .wall = 700,
};
