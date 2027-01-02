// re2ds - Birkin's third form.
//
// The other scenario's Birkin (type 0x33, room 509 with flag 1:1; overlay CDEMD0.EMS 0x5f3000
// at 0x80100000, docs/enemy-others.md section 19). 900 HP (easy 750). Routines 0x80106388, the
// fight's states obj+5 at 0x801063a8:
//   0 the change (script: member 0x17 = 1, 2, 3; he answers with member 0x18 = 1), 1 stands,
//   2 walks, 3 spins to Leon, 4 swings one arm and maybe the other, 5 a chain of blows (after
//   his roar), 6 seizes a Leon under 20 HP, 7 leaps onto the ledge and down by him, 8 staggers,
//   9 roars (then he comes running)
// Hits do not stop him but wear down obj+0x226 (40): above 600 HP he staggers, below he roars.
#include <math.h>
#include <nds.h>
#include <stdint.h>
#include <stdlib.h>

#include "birkin_b.h"
#include "actor.h"
#include "anim.h"
#include "assets.h"
#include "birkin.h"
#include "body.h"
#include "enemy.h"
#include "game.h"
#include "grab.h"
#include "kinds.h"
#include "move.h"
#include "path.h"
#include "pose.h"
#include "script.h"
#include "shapes.h"
#include "state.h"
#include "victim.h"
#include "voice.h"

#define GB_INTRO 8              // its state 0

static const int32_t gb_ledge[3] = { 5000, -6000, -16600 };
// by weapon - 1: what a hit takes off obj+0x226, above and below 600 HP (0x8010655c, 0x80106570)
static const uint8_t gb_wear[2][18] = {
    { 10, 10, 10, 10, 20, 10, 10, 10, 10, 40, 10, 10, 10, 20, 4, 4, 40, 4 },
    { 10, 10, 10, 10, 20, 10, 20, 40, 20, 40, 40, 10, 10, 40, 10, 20, 40, 4 },
};
// by the room's zone (0x80106344, 0x80106410): the way out of it (RE2 angle), the zone whose
// middle he lands in when Leon is there
static const int16_t gb_way[11] = { 0x800, 0xA00, 0xC00, 0, 0x600, 0x400, 0xC00, 0xC00, 0x400, 0x400, 0xC00 };
static const uint8_t gb_land[11] = { 0, 2, 2, 10, 5, 5, 6, 10, 8, 8, 10 };
// [his zone] bit Leon's zone: near enough, he does not leap (0x8010641c; under 450 HP 0x80106495)
static const uint16_t gb_near[2][11] = {
    { 0x013, 0x007, 0x4CE, 0x488, 0x333, 0x330, 0x4CE, 0x4CE, 0x330, 0x330, 0x4CE },
    { 0x013, 0x007, 0x046, 0x488, 0x031, 0x130, 0x4C4, 0x4C8, 0x320, 0x300, 0x4C8 },
};
// the blows' points (0x80106330): part, range
static const struct { uint8_t part; int16_t range; } gb_reach[5] = {
    { 13, 1700 }, { 19, 1500 }, { 6, 800 }, { 9, 1200 }, { 6, 1200 },
};
// the frames' sounds (flags 0x8000000, FUN_800159c8): animation, key, sound
static const uint8_t gb_sounds[][3] = {
    { 1, 0, 0 }, { 1, 26, 0 }, { 2, 0, 0 }, { 2, 34, 0 }, { 3, 1, 0 }, { 3, 26, 0 }, { 7, 25, 1 }, { 8, 11, 1 },
    { 9, 13, 1 }, { 9, 23, 1 }, { 9, 33, 1 }, { 9, 44, 1 }, { 10, 35, 0 }, { 10, 56, 0 }, { 11, 69, 11 },
    { 11, 119, 3 }, { 14, 1, 8 },
};

// the parts with a shape for before the change (0x80106380)
static const uint8_t gb_grown[8] = { 2, 3, 6, 9, 10, 17, 18, 19 };

static void gb_spawn(Enemy *e)
{
    int v = e->flags & EF_VARIANT;
    bk_reset();
    bk.eye_part[0] = 11;
    bk.eye_page[0] = 2;
    if (!e->kill_flag || v > 1)
        return;                 // variant 2 is a scene's (0x801049dc)
    e->gb_fight = 1;
    e->gb_wear_left = 40;
    if (v == 1) {               // changed already
        new_state(e, GB_STAND);
        return;
    }
    new_state(e, GB_INTRO);
    set_anim(e, SET_GAIT, 10, 0);
    e->gb_claws = 1; // not there yet
    for (unsigned k = 0; k < sizeof(gb_grown); k++)
        shape_set(e, gb_grown[k], 1, 4095);
    shape_set(e, 11, 1, 4095);
    bk.body = 3480;
    bk.step = 3;
}

// one key on, with its sound and root motion; 1 at the end, *free_way = 0 at a wall (standing
// still there too)
static int gb_step(Enemy *e, int i, int *free_way)
{
    int32_t fwd = 0;
    int done = anim_step(e, &fwd), a = e->anim - types[e->type].set_start[SET_GAIT];
    for (unsigned k = 0; k < sizeof(gb_sounds) / sizeof(gb_sounds[0]); k++)
        if (gb_sounds[k][0] == a && gb_sounds[k][1] == e->key)
            sound_at(e, gb_sounds[k][2]);
    if (fwd)
        e->blocked = !move_dir(e, i, fwd > 0 ? e->dir : (e->dir + 16384) & 32767, abs(fwd));
    if (free_way)
        *free_way = !e->blocked;
    return done;
}

// turns step to e->gb_dir (FUN_80104308); 1 when it faces there
static int gb_face(Enemy *e, int step)
{
    int diff = ((e->gb_dir * 8 - e->dir + 16384) & 32767) - 16384;
    if (abs(diff) < step * 8)
        return 1;
    e->dir = (e->dir + (diff > 0 ? step : -step) * 8) & 32767;
    return 0;
}

static int gb_same_way(const Enemy *e, const EnemyTarget *p) // FUN_800152b0
{
    return ((p->dir - e->dir + 8192) & 32767) < 16384;
}

// does blow n reach Leon? (FUN_80105b9c) A chain's next blow gets a Leon still held by the last.
static int gb_reaches(Enemy *e, const EnemyTarget *p, int n)
{
    static const int32_t zero[3];
    int32_t x, y, z;
    if (p->dead || !(p->can_grab || e->gb_throw))
        return 0;
    if (!e->pose_valid)
        update_pose(e);
    bone_point(e, gb_reach[n].part, zero, &x, &y, &z);
    int64_t dx = p->x - x, dz = p->z - z;
    return dx * dx + dz * dz < (int64_t)gb_reach[n].range * gb_reach[n].range && abs(e->y - y) < 0xCE4;
}

// Leon's routine 5 while he is thrown (0x80104fa4: kind 0 / 1) or carried by the claw (0x801050d4:
// 2 / 3): his own hurt moves 3 / 4
static void gb_throw_leon(Enemy *e, const EnemyTarget *p, int kind)
{
    if (!e->gb_throw) {
        game_player_grabbed(1);
        grab.ax = p->x;
        grab.az = p->z;
        grab.dir = p->dir;
    }
    e->gb_throw = (uint8_t)(kind + 1);
    e->gb_throw_key = 0;
    game_player_voice((kind & 1) + 1);
}

static void gb_let_go(Enemy *e)
{
    if (e->gb_throw)
        game_player_grabbed(0);
    e->gb_throw = 0;
}

static void gb_leon_tick(Enemy *e, const EnemyTarget *p)
{
    const EnemyType *t = &types[e->type];
    if (e->gb_kill) { // cut in two by the claw (0x80105208): move 6 of the third set, his root motion
        int anim = t->set_start[2] + 6;
        if (anim >= t->model.header->num_anims)
            return;
        const ModelAnim *a = &t->model.anims[anim];
        int key = e->gb_kill - 1;
        if (key + 1 < a->count) {
            int32_t fwd = frame_speed(&t->model, a, key + 1) - frame_speed(&t->model, a, key);
            grab.ax += (fwd * cosLerp((grab.dir + 16384) & 32767)) >> 12;
            grab.az -= (fwd * sinLerp((grab.dir + 16384) & 32767)) >> 12;
            e->gb_kill++;
        }
        if (key == 120) { // frame flag 0x10000: his head is off (0x801052f0), blood on the trunk
            game_player_head_torn(100, 0, 0, 0, 0);
            leon_blood(0, 64, 0x101020);
            leon_blood(9, 64, 0x101020);
            leon_blood(13, 64, 0x101020);
        }
        if (key >= 120 && key <= 131)
            game_blood(key & 1, grab.ax, e->floor_y - 1500, grab.az, (int16_t)(rnd() << 7), 20, e->floor_y);
        game_player_pose(&t->model, anim, key, grab.ax, grab.az, grab.dir);
        return;
    }
    if (!e->gb_throw)
        return;
    int kind = e->gb_throw - 1, count = game_player_hurt_pose(kind & 1, e->gb_throw_key, grab.ax, grab.az, grab.dir);
    if (kind < 2) { // flung 600 a frame, 90 less each: along the room's x, whatever way he faces
        int32_t v = 600 - 90 * e->gb_throw_key;
        int32_t x = grab.ax + (v > 0 ? (kind ? v : -v) : 0);
        if (!game_blocked(grab.ax, grab.az, x, grab.az, p->y))
            grab.ax = x;
    } else if (e->state == GB_CHAIN && e->anim == t->set_start[SET_GAIT] + 9) {
        int part = e->key == 14 || e->key == 15 ? 9 : e->key >= 27 && e->key <= 29 ? 6 : 0;
        if (part) { // he hangs on the claw
            static const int32_t zero[3];
            int32_t x, y, z;
            bone_point(e, part, zero, &x, &y, &z);
            if (!game_blocked(grab.ax, grab.az, x, z, p->y)) {
                grab.ax = x;
                grab.az = z;
            }
        }
    }
    if (++e->gb_throw_key >= count)
        gb_let_go(e);
}

static void gb_blow(Enemy *e, const EnemyTarget *p, int damage, int kind, int sound)
{
    sound_at(e, sound);
    game_blood(0, p->x, p->y - 1400, p->z, e->dir, 30, p->y);
    if (game_player_damage(damage) == 2) {
        gb_let_go(e);
        game_player_killed();
    } else if (kind < 4) {
        gb_throw_leon(e, p, kind);
    } else {
        gb_let_go(e);
        game_player_down(&types[e->type].model, types[e->type].set_start[2], kind - 4);
    }
}

static void gb_walk(Enemy *e, const EnemyTarget *p) // back to state 2; Leon dead: 1 (FUN_80101cd8)
{
    new_state(e, p->dead || p->hp < 0 ? GB_STAND : GB_WALK);
}

static void gb_spin_check(Enemy *e, const EnemyTarget *p, uint32_t d) // FUN_8010165c
{
    if (d < 4500 && !p->dead && !in_cone(e, p->x, p->z, 0x400) && ((0x1558 >> (rnd() & 15) & 1) || e->gb_turn))
        new_state(e, GB_SPIN);
}

static void gb_leap_check(Enemy *e, const EnemyTarget *p) // FUN_801032b8
{
    int a = zone_at(e->x, e->z), b = zone_at(p->x, p->z);
    if (p->dead || e->gb_leap_cd || a < 0 || b < 0 || a > 10 || b > 10)
        return;
    if (!(gb_near[e->hp < (easy() ? 375 : 450)][a] >> b & 1) && (0x1A0 >> (rnd() & 15) & 1))
        new_state(e, GB_LEAP);
}

static int gb_side(const Enemy *e, const EnemyTarget *p) { return turn_delta(e, p->x, p->z, 64) < 0; }

static void gb_attack_check(Enemy *e, const EnemyTarget *p, uint32_t d) // FUN_801012dc
{
    int near = in_cone(e, p->x, p->z, 0x300);
    if (p->dead || p->hp < 0)
        return;
    if (p->hp < 20 && !gb_same_way(e, p)) {
        if (!e->gb_cd[0] && near && d < 3500)
            new_state(e, GB_SEIZE);
    } else if (e->gb_run) {
        if (!e->gb_cd[0] && near && d < 3000)
            new_state(e, GB_CHAIN);
    } else if (e->gb_cd[0] && e->gb_cd[1]) {
        e->gb_cd[rnd() & 1] = 0;
        sound_at(e, 10);
    } else {
        int side = gb_side(e, p);
        if (!e->gb_cd[side] && near && d < (side ? 3000u : 4000u))
            new_state(e, GB_SWING);
    }
}

static void gb_quake(Enemy *e, int flag, int ticks) // FUN_80106288: flags 1:0x1c / 1:0x1d
{
    flag_set(1, flag, 1);
    e->gb_quake = (uint8_t)ticks;
}

// off the ground at key 10 of his move 13: to (x, z) in n ticks, up at vy
static void gb_jump(Enemy *e, int32_t x, int32_t z, int n, int vy)
{
    float dx = (float)(x - e->x), dz = (float)(z - e->z);
    e->gb_x = (int16_t)x;
    e->gb_z = (int16_t)z;
    e->gb_speed = (int16_t)(sqrtf(dx * dx + dz * dz) / n);
    e->gb_dir = (int16_t)angle_re2(x - e->x, z - e->z);
    e->vspeed = vy;
    set_anim(e, SET_GAIT, 13, 0);
    e->timer = 0;
}

static void gb_fly(Enemy *e, int16_t dir, int gravity)
{
    e->x += (e->gb_speed * cosLerp(dir)) >> 12;
    e->z -= (e->gb_speed * sinLerp(dir)) >> 12;
    e->y += e->vspeed;
    e->vspeed += gravity;
    if (!e->timer && anim_step(e, NULL)) { // the move once, then its last pose
        e->key = anim_model(e)->anims[e->anim].count - 1;
        e->timer = 1;
    }
}

static void gb_shape(Enemy *e, int part, int w) { shape_set(e, part, 1, w); }

// The change (0x80100820): arm by arm, trembling, then the trunk; the eye opens; at last he
// swells for a moment. The steps end at the keys the move's flags name.
static void gb_change(Enemy *e, int still)
{
    int odd = ++bk.a & 1;
    if (bk.step >= 7 && bk.step <= 10) { // the small arms with it
        bk.w[0] = bk.w[0] > 512 ? bk.w[0] - 512 : 0;
        gb_shape(e, 9, bk.w[0]);
        gb_shape(e, 6, bk.w[0]);
    }
    switch (bk.step) {
    case 3:
        gb_shape(e, 10, odd ? 4095 : 3840);
        gb_shape(e, 17, odd ? 4095 : 3840);
        if (e->sub == 4 && e->key >= 23) {
            bk.step = 4;
            bk.w[0] = 4095;
        }
        break;
    case 4:
        bk.w[0] = bk.w[0] > 384 ? bk.w[0] - 384 : 0;
        gb_shape(e, 17, bk.w[0]);
        gb_shape(e, 10, odd ? 4095 : 3584);
        if (e->key >= 49) {
            bk.step = 5;
            bk.w[0] = 4095;
        }
        break;
    case 5:
        bk.w[0] = bk.w[0] > 256 ? bk.w[0] - 256 : 0;
        gb_shape(e, 10, bk.w[0]);
        if (e->key >= 84) {
            bk.step = 6;
            bk.w[0] = bk.w[1] = 4095;
        }
        break;
    case 6: {
        static const uint8_t part[5] = { 9, 6, 2, 3, 18 };
        if (!still)
            break;
        for (int k = 0; k < 5; k++)
            gb_shape(e, part[k], odd ? 4095 : 3328);
        bk.w[1] -= 256;
        gb_shape(e, 11, bk.w[1] < 0 ? 0 : bk.w[1]);
        if (bk.w[1] < 0) {
            bk.step = 7;
            bk.w[0] = bk.w[1] = 4095;
        }
        break;
    }
    case 7:
        bk.body += odd ? 30 : -30;
        bk.w[1] = bk.w[1] > 1024 ? bk.w[1] - 1024 : 0;
        gb_shape(e, 2, bk.w[1]);
        gb_shape(e, 3, bk.w[1]);
        gb_shape(e, 18, bk.w[1]);
        gb_shape(e, 19, bk.w[1]);
        if (!bk.w[1])
            bk.step = 8;
        break;
    case 8:
        bk.body += odd ? 30 : -30;
        if (e->key >= 105)
            bk.step = 9;
        break;
    case 9:
        bk.body += 500;
        if (bk.body >= 4480) {
            bk.body = 4607;
            bk.step = 10;
        }
        break;
    default:
        bk.body = bk.body > 4100 ? bk.body - 5 : 4095;
        break;
    }
}

// The end of every frame (0x80100170): the eye goes up and down and to the side Leon is on
// (0x80105410), the chest heaves (0x80105794); sparks and the blood through him
static void gb_looks(Enemy *e, const EnemyTarget *p)
{
    static const uint8_t burn[8] = { 23, 25, 26, 27, 2, 4, 17, 11 }; // 0x80106374
    if (!types[e->type].shapes)
        return;
    if (!e->pose_valid)
        update_pose(e);
    if (bk.sparks) {
        bk.sparks--;
        for (int k = 0; k < 2; k++)
            bk_effect(e, 6, 0, 0x1000, e->dir / 8, burn[rnd() & 7], 300, 0, 0);
    }
    if (bk.burns)
        bk.burns--;
    bk_spray(e, 9);
    Eye *y = &bk.eye[0];
    int u = y->to_u;
    if (bk.look_mode == 2) { // hit: it shuts and opens again (0x801055f8)
        bk.look_wait += bk.look ? -1 : 1;
        if (bk.look_wait >= 8)
            bk.look = 1;
        shape_set(e, 11, 1, bk.look_wait * 512);
        if (!bk.look_wait)
            bk.look_mode = bk.look = 0;
    } else if (bk.look_mode == 1) { // here and there (0x8010554c)
        if (bk.look_wait) {
            bk.look_wait--;
        } else {
            int step = (rnd() & 15) - 7, r = rnd(), v = y->to_v + (r & 1 ? step : 0);
            y->to_v = (int8_t)(v > 15 ? 15 : v < -15 ? -15 : v);
            u += r & 2 ? step : 0;
            bk.look_wait = rnd() & 7;
        }
    } else if (bk.look == 0) {
        y->to_v = -15;
        bk.look = 1;
    } else if (bk.look == 1) {
        y->to_v += rnd() & 3;
        if (y->to_v >= 16) {
            y->to_v = 15;
            bk.look = 2;
        }
    } else if (bk.look == 2) {
        y->to_v -= rnd() & 3;
        if (y->to_v < -15) {
            y->to_v = -15;
            bk.look = 3;
            bk.look_wait = (rnd() & 3) * 30 + 1;
        }
    } else if (--bk.look_wait == 0) {
        bk.look = 1;
    }
    if (!bk.look_mode)
        u += turn_delta(e, p->x, p->z, 1) > 0 ? 2 : -2;
    y->to_u = (int8_t)(u > 15 ? 15 : u < -15 ? -15 : u);
    eye_step(y, -17, 20, -17, 20);
    if (e->state == GB_INTRO)
        return;
    if (bk.step == 1) {
        bk.w[0] -= 2048;
        if (bk.w[0] < 0)
            bk.w[0] = bk.step = 0;
    } else {
        bk.w[0] += 512;
        if (bk.w[0] > 10240) {
            bk.w[0] = 10240;
            bk.step = 1;
        }
    }
    shape_set(e, 2, 2, bk.w[0] < 4096 ? 0 : bk.w[0] - 4096);
    shape_set(e, 2, 3, bk.w[0] < 4096 ? 4096 - bk.w[0] : 0);
}

static void gb_intro(Enemy *e, int i)
{
    switch (e->sub) {
    case 0:
        if (e->trigger == 1)
            e->sub = 1;
        break;
    case 1: // walks in
        gb_step(e, i, NULL);
        if (e->trigger == 2)
            e->sub = 2;
        break;
    case 2:
        if (e->trigger == 3) {
            e->sub = 3;
            e->timer = 31;
            bk.look_mode = 1;
            bk.look_wait = 0;
            set_anim(e, SET_GAIT, 5, 0);
        }
        break;
    case 3: // eases into the pose
        gb_change(e, 0);
        if (--e->timer == 0)
            e->sub = 4;
        break;
    case 4: // his body changes shape; at key 85 still for 16
        gb_change(e, e->key == 85 && e->timer < 16);
        if (e->key == 85 && e->timer < 16) {
            e->timer++;
            if (e->timer & 1) {
                int32_t x, y, z;
                static const int32_t zero[3];
                if (!e->pose_valid)
                    update_pose(e);
                bone_point(e, 2 + (e->timer >> 1 & 1), zero, &x, &y, &z);
                game_blood(1, x, y, z, (int16_t)(rnd() << 7), 15, e->floor_y);
            }
            break;
        }
        if (gb_step(e, i, NULL)) {
            e->sub = 5;
            set_anim(e, SET_GAIT, 6, 0);
            sound_at(e, 11);
        }
        break;
    case 5: // roars, the claws come out
        e->gb_claws = e->gb_claws + 0x100 > 0xFFF ? 0 : e->gb_claws + 0x100;
        if (anim_step(e, NULL)) {
            e->key = anim_model(e)->anims[e->anim].count - 1;
            e->gb_claws = 0;
            e->sub = 6;
            e->timer = 30;
        }
        break;
    default:
        if (--e->timer <= 0) {
            e->answer[0] = 1; // the script waits for it
            e->floor_y = 0;
            for (unsigned k = 0; k < sizeof(gb_grown); k++)
                gb_shape(e, gb_grown[k], 0);
            bk.body = bk.step = 0; // breathes from here on
            bk.look_mode = bk.look = 0;
            bk.w[0] = 0;
            new_state(e, GB_STAND);
        }
        break;
    }
}

// dead he runs to the shaft's wall, climbs the rail and leaps up out of the picture (0x80104384)
static void gb_die(Enemy *e, int i)
{
    int ok = 1;
    e->hit_lock = 2;
    switch (e->sub) {
    case 0: {
        int zone = zone_at(e->x, e->z);
        e->y = e->floor_y; // shot out of a leap he cannot be
        e->airborne = 0;
        e->gb_dir = zone >= 0 && zone <= 10 ? gb_way[zone] : e->dir / 8;
        set_anim(e, SET_GAIT, 4, 0);
        sound_at(e, 10);
        e->sub = 1;
        break;
    }
    case 1:
        if (gb_step(e, i, NULL)) {
            set_anim(e, SET_GAIT, 2, 0);
            e->timer = 0;
            e->sub = 2;
        }
        break;
    case 2:
        gb_face(e, 16);
        gb_step(e, i, &ok);
        // at the wall; the DS gives up looking for one after 10 s
        if ((!ok && abs(((e->gb_dir * 8 - e->dir + 16384) & 32767) - 16384) < 0x400 * 8) || ++e->timer > 300) {
            set_anim(e, SET_GAIT, 17, 0);
            sound_at(e, 12);
            e->sub = 3;
        }
        break;
    case 3:
        gb_face(e, 24);
        gb_step(e, i, NULL);
        if (e->key == 31) {
            set_anim(e, SET_GAIT, 18, 0);
            e->timer = 2;
            e->sub = 4;
        }
        break;
    case 4:
        anim_step(e, NULL);
        if (e->key == 21 && --e->timer == 0) {
            set_anim(e, SET_GAIT, 19, 0);
            e->sub = 5;
        }
        break;
    case 5:
        anim_step(e, NULL);
        if (e->key == 12) {
            e->gb_speed = 220;
            e->vspeed = -1000;
            e->timer = 0;
            e->sub = 6;
        }
        break;
    case 6: {
        int slant = (e->gb_dir & 0x3FF) != 0, top = e->floor_y - (slant ? 1500 : 1600);
        gb_fly(e, e->dir, 160);
        if (e->vspeed > 0 && e->y > top) {
            e->y = top;
            set_anim(e, SET_GAIT, 15, 0);
            sound_at(e, slant ? 9 : 8);
            e->sub = 7;
        }
        break;
    }
    case 7:
        if (anim_step(e, NULL)) {
            set_anim(e, SET_GAIT, 20, 0);
            sound_at(e, 6);
            e->vspeed = -900;
            e->timer = 0;
            e->sub = 8;
        }
        break;
    case 8:
        gb_fly(e, e->dir, 160);
        if (e->vspeed >= 0) {
            sound_at(e, 14);
            e->sub = 9;
        }
        break;
    case 9:
        if (e->timer || anim_step(e, NULL)) {
            e->key = anim_model(e)->anims[e->anim].count - 1;
            e->sub = 10;
        }
        break;
    default:
        e->y -= 180;
        if (e->y < e->floor_y - 13000) {
            e->hidden = 1;
            e->state = ST_DEAD;
        }
        break;
    }
}

static void gb_tick(Enemy *e, int i, const EnemyTarget *p, uint32_t d)
{
    int ok, count;
    if (flag_get(2, 7) && e->state != GB_INTRO && e->state != ST_DYING)
        return; // a scene has him
    if (e->gb_quake && --e->gb_quake == 0) {
        flag_set(1, 0x1C, 0);
        flag_set(1, 0x1D, 0);
    }
    gb_leon_tick(e, p);
    if (e->gb_cd[0])
        e->gb_cd[0]--;
    if (e->gb_cd[1])
        e->gb_cd[1]--;
    if (e->gb_leap_cd)
        e->gb_leap_cd--;
    switch (e->state) {
    case GB_INTRO:
        gb_intro(e, i);
        break;
    case ST_DYING:
        gb_die(e, i);
        break;
    case GB_STAND: // 0x80101004
        if (e->sub == 0) {
            set_anim(e, SET_GAIT, 0, 0);
            e->timer = 60;
            sound_at(e, 10);
            e->sub = 1;
        }
        anim_step(e, NULL);
        if (e->timer-- <= 1 && !p->dead)
            new_state(e, GB_WALK);
        break;
    case GB_WALK: { // 0x801010b8: move 1, after the roar 3
        if (e->sub == 0) {
            set_anim(e, SET_GAIT, e->gb_run + 1, 0);
            e->gb_turn = 0;
            e->gb_bump = 0;
            e->sub = 1;
        }
        int32_t gx = e->has_goal ? e->goal_x : p->x, gz = e->has_goal ? e->goal_z : p->z, ox = e->x, oz = e->z;
        if (e->sub == 1) {
            if (!p->dead)
                e->dir = (e->dir + turn_delta(e, gx, gz, d > 5000 ? 32 : 24)) & 32767;
            if (e->gb_bump > 20) { // stuck at a wall: out of the zone the set way
                int zone = zone_at(e->x, e->z);
                e->gb_dir = zone >= 0 && zone <= 10 ? gb_way[zone] : e->dir / 8;
                e->timer = 45;
                e->sub = 2;
            }
        } else if (gb_face(e, 16) || --e->timer <= 0) {
            e->sub = 1;
            e->gb_bump = 0;
        }
        gb_step(e, i, &ok);
        e->gb_bump = !ok && abs(e->x - ox) < 12 && abs(e->z - oz) < 12 ? e->gb_bump + 1 : 0;
        gb_attack_check(e, p, d);
        gb_spin_check(e, p, d);
        gb_leap_check(e, p);
        break;
    }
    case GB_SPIN: { // 0x801014a0: 64 a frame, up to 32; the third time the same way round the other
        if (e->sub == 0) {
            set_anim(e, SET_GAIT, e->gb_run + 1, 0);
            e->gb_dir = (int16_t)(turn_delta(e, p->x, p->z, 64) / 8);
            int8_t way = e->gb_dir > 0 ? 1 : -1;
            if (e->gb_way == way && ++e->gb_spins > 2) {
                e->gb_spins = 0;
                e->gb_dir = -e->gb_dir;
            }
            e->gb_way = way;
            e->timer = 32;
            e->gb_turn = 0;
            e->sub = 1;
        }
        e->dir = (e->dir + e->gb_dir * 8) & 32767;
        if (--e->timer <= 0 || in_cone(e, p->x, p->z, 64) || !e->gb_dir) {
            new_state(e, GB_WALK);
            gb_attack_check(e, p, d);
            gb_leap_check(e, p);
        }
        anim_step(e, NULL); // twice as fast, on the spot
        anim_step(e, NULL);
        break;
    }
    case GB_SWING: { // 0x801017ac / 0x801018a4: move 7 or 8 by the side Leon is on
        if (e->sub == 0) {
            if (!e->timer2) {
                e->gb_arm = (uint8_t)gb_side(e, p);
                e->gb_more = 0x5A0 >> (rnd() & 15) & 1;
            }
            set_anim(e, SET_GAIT, 7 + e->gb_arm, 0);
            e->gb_hit = 0;
            e->gb_spins = 0;
            e->sub = 1;
            gb_step(e, i, NULL);
            break;
        }
        int done = gb_step(e, i, NULL), arm = e->gb_arm, k = e->key;
        if (done) {
            e->timer2 = 0;
            if (!e->gb_turn)
                e->gb_cd[arm] = (uint8_t)(e->gb_hit + 10 + (rnd() & 7));
            gb_walk(e, p);
            if (e->state == GB_WALK)
                gb_spin_check(e, p, d);
            e->gb_turn = 0;
            e->gb_leap_cd = (uint8_t)(e->gb_hit * 4 + 60);
            break;
        }
        if (!e->timer2 && e->gb_more && k >= (arm ? 18 : 31)) { // the other arm right after it
            if (in_cone(e, p->x, p->z, 0x440) || (0x5A0 >> (rnd() & 15) & 1)) {
                e->dir = (e->dir + turn_delta(e, p->x, p->z, 64)) & 32767;
                e->sub = 0;
                e->gb_arm ^= 1;
            } else {
                e->gb_turn = 1; // spins at the end instead
            }
            e->timer2 = 1;
            if (!e->sub)
                break;
        }
        if (!e->gb_hit && k >= (arm ? 14 : 25) && k <= (arm ? 17 : 31) && gb_reaches(e, p, arm)) {
            gb_blow(e, p, 20, gb_same_way(e, p), 3);
            e->gb_hit = 15;
        }
        break;
    }
    case GB_CHAIN: // 0x80101d44...
        if (e->sub == 0) {
            set_anim(e, SET_GAIT, 9, 0);
            e->gb_dir = (int16_t)(turn_delta(e, p->x, p->z, 32) / 8);
            e->gb_spins = 0;
            e->gb_hit = 0;
            e->sub = 1;
            break;
        }
        if (e->sub == 1) { // up to key 16: seizes him (part 9 within 1200) or gives up
            gb_step(e, i, NULL);
            e->dir = (e->dir + e->gb_dir * 8) & 32767;
            if ((e->key == 14 || e->key == 15) && gb_reaches(e, p, 3)) {
                gb_blow(e, p, 10, 2 + gb_same_way(e, p), 13);
                e->gb_hit = 4;
                e->sub = 2;
            } else if (e->key == 16) {
                set_anim(e, SET_GAIT, 12, 0);
                e->sub = 4;
            }
        } else if (e->sub == 2) { // the blows of the frame flags 3, 2, 1
            int k, n;
            count = gb_step(e, i, NULL);
            k = e->key;
            n = k >= 26 && k <= 28 ? 3 : k >= 34 && k <= 36 ? 2 : k >= 45 && k <= 49 ? 1 : 0;
            if (!count && n && n != e->gb_hit && gb_reaches(e, p, n - 1)) {
                if (n == 1)
                    gb_blow(e, p, 20, 4 + gb_same_way(e, p), 3);
                else
                    gb_blow(e, p, n == 3 ? 10 : 20, 2 + gb_same_way(e, p), n == 3 ? 13 : 3);
                e->gb_hit = (uint8_t)n;
            }
            if (count) { // roars
                set_anim(e, SET_GAIT, 6, 0);
                sound_at(e, 11);
                e->sub = 3;
            }
        } else if (e->sub == 3) {
            if (gb_step(e, i, NULL)) {
                set_anim(e, SET_GAIT, 0, 0);
                e->timer = 31;
                e->sub = 5;
            }
        } else if (e->sub == 4) { // missed
            if (gb_step(e, i, NULL)) {
                e->gb_run = 0;
                e->gb_cd[0] = 30;
                sound_at(e, 10);
                new_state(e, GB_WALK);
            }
        } else {
            anim_step(e, NULL);
            if (--e->timer <= 0) {
                e->gb_run = 0;
                e->gb_cd[0] = 60;
                gb_walk(e, p);
            }
        }
        break;
    case GB_SEIZE: // 0x801022b4
        switch (e->sub) {
        case 0:
            set_anim(e, SET_GAIT, 6, 0);
            e->sub = 1;
            break;
        case 1:
            gb_step(e, i, NULL);
            if (e->key == 27) {
                e->gb_dir = in_cone(e, p->x, p->z, 64) ? 0 : (int16_t)(turn_delta(e, p->x, p->z, 16) / 8);
                set_anim(e, SET_GAIT, 11, 0);
                e->sub = 2;
            }
            break;
        case 2:
            e->dir = (e->dir + e->gb_dir * 8) & 32767;
            gb_step(e, i, NULL);
            if (e->key >= 21 && e->key <= 29 && gb_reaches(e, p, 4)) {
                if (p->hp < 20 && !gb_same_way(e, p)) { // through him (0x80102608)
                    gb_let_go(e);
                    game_player_damage(500);
                    credit_kill(e, 0);
                    game_player_grabbed(1);
                    grab.ax = p->x;
                    grab.az = p->z;
                    grab.dir = (e->dir + 16384) & 32767;
                    e->gb_kill = (uint8_t)(e->key + 1);
                    bk.look_mode = 1;
                    sound_at(e, 4);
                    e->sub = 4;
                    break;
                }
                sound_at(e, 13);
                game_blood(0, p->x, p->y - 1400, p->z, e->dir, 30, p->y);
                if (game_player_damage(10) == 2)
                    game_player_killed();
                else
                    game_player_hurt(gb_same_way(e, p) ? 2 : 1);
            }
            if (e->key == 30) {
                set_anim(e, SET_GAIT, 12, 0);
                e->sub = 3;
            }
            break;
        case 3:
            if (gb_step(e, i, NULL)) {
                e->gb_run = 0;
                e->gb_cd[0] = 60;
                sound_at(e, 10);
                gb_walk(e, p);
            }
            break;
        case 4: // Leon on the claw to the end of the move
            if (gb_step(e, i, NULL)) {
                set_anim(e, SET_GAIT, 6, 0);
                sound_at(e, 10);
                e->sub = 5;
            }
            break;
        case 5:
            if (gb_step(e, i, NULL)) {
                set_anim(e, SET_GAIT, 0, 0);
                e->sub = 6;
            }
            break;
        default:
            anim_step(e, NULL);
            break;
        }
        break;
    case GB_LEAP:
        switch (e->sub) {
        case 0: // 0x80102a3c: up to the ledge
            gb_jump(e, gb_ledge[0], gb_ledge[2], 17, -1354);
            e->gb_spins = 0;
            e->sub = 1;
            break;
        case 1:
        case 4:
            if (e->sub == 1)
                gb_face(e, 128);
            anim_step(e, NULL);
            if (e->key == 10) {
                sound_at(e, 6);
                e->airborne = 1;
                e->sub++;
            }
            break;
        case 2:
            gb_fly(e, e->dir, GB_GRAVITY);
            if (e->vspeed >= 0 && e->y > e->floor_y + gb_ledge[1] - 1) {
                e->x = gb_ledge[0];
                e->y = e->floor_y + gb_ledge[1];
                e->z = gb_ledge[2];
                e->vspeed = 0;
                sound_at(e, 7);
                gb_quake(e, 0x1C, 7);
                set_anim(e, SET_GAIT, 1, 0);
                float dx = (float)(p->x - e->x), dz = (float)(p->z - e->z);
                e->timer = (int16_t)(sqrtf(dx * dx + dz * dz) / 16);
                e->sub = 3;
            }
            break;
        case 3: { // 0x80102c9c: steps about up there, the longer the farther Leon is
            int32_t fwd = 0;
            anim_step(e, &fwd);
            e->timer -= (int16_t)abs(fwd);
            if (e->timer < 0) { // 0x80102db4: down into the zone by Leon
                int zone = zone_at(p->x, p->z);
                const Zone *z = &zones[zone >= 0 && zone <= 10 && gb_land[zone] < zone_count ? gb_land[zone] : 0];
                if (zone_count)
                    gb_jump(e, (z->x0 + z->x1) / 2, (z->z0 + z->z1) / 2, 22, -852);
                else
                    gb_jump(e, p->x, p->z, 22, -852);
                e->dir = e->gb_dir * 8 & 32767;
                e->sub = 4;
            }
            break;
        }
        case 5:
            gb_fly(e, (int16_t)(e->gb_dir * 8 & 32767), GB_GRAVITY);
            if (e->vspeed > 851 && e->gb_speed) { // over the place: straight down, facing Leon
                e->gb_speed = 0;
                e->dir = (int16_t)angle_to(e, p->x, p->z);
            }
            if (e->y + 200 >= e->floor_y) {
                e->x = e->gb_x;
                e->y = e->floor_y;
                e->z = e->gb_z;
                e->vspeed = 0;
                e->airborne = 0;
                set_anim(e, SET_GAIT, 14, 0);
                e->sub = 6;
            }
            break;
        default:
            count = gb_step(e, i, NULL);
            if (e->key == 1)
                gb_quake(e, 0x1D, 7);
            if (count) {
                e->gb_leap_cd = 60 + ((0x57EA >> (rnd() & 15) & 1) ? 60 : 0);
                gb_walk(e, p);
            }
            break;
        }
        break;
    case GB_STAGGER: // 0x80103350
        if (e->sub == 0) {
            set_anim(e, SET_GAIT, 4, 0);
            sound_at(e, 10);
            e->sub = 1;
            break;
        }
        count = gb_step(e, i, NULL);
        if (e->sub == 1 && e->key == 16) { // Leon is far off: leaps at once
            int a = zone_at(e->x, e->z), b = zone_at(p->x, p->z);
            if (a >= 0 && b >= 0 && a <= 10 && b <= 10 && !(gb_near[1][a] >> b & 1)) {
                e->gb_firm = 0;
                new_state(e, GB_LEAP);
                break;
            }
            e->sub = 2;
        }
        if (count) {
            e->gb_firm = 0;
            new_state(e, GB_WALK);
        }
        break;
    case GB_ROAR: // 0x801034cc: from now on he runs, until his chain of blows is over
        if (e->sub == 0) {
            e->gb_run = 2;
            set_anim(e, SET_GAIT, 6, 0);
            sound_at(e, 11);
            e->sub = 1;
            break;
        }
        if (gb_step(e, i, NULL)) {
            e->gb_firm = 0;
            new_state(e, GB_WALK);
        }
        break;
    default:
        anim_step(e, NULL);
        break;
    }
}

// What the weapons leave on him (0x80106510): fire, smoke and sparks at parts by chance
static void gb_marks(Enemy *e, int weapon, int box)
{
    static const uint8_t part[8] = { 23, 25, 26, 27, 2, 4, 17, 11 };
    bk_marks(e, weapon == 5 || weapon == 6 ? weapon : 0, box);
    if (!e->pose_valid)
        update_pose(e);
    if (weapon == 9 || weapon == 10 || weapon == 16 || weapon == 17) {
        if (weapon == 16 && bk.burns)
            return;
        if (weapon == 16)
            bk.burns = 30;
        for (int k = weapon == 10 || weapon == 16 ? 6 : 3; k; k--)
            bk_effect(e, 5, 4, 0x1800, e->dir / 8, part[rnd() & 7], 300, 0, 0);
    } else if (weapon == 11) {
        for (int k = 0; k < 4; k++)
            bk_effect(e, 4, 0xF, 0x1800, e->dir / 8, part[rnd() & 7], 300, 0, 0);
    } else if (weapon == 14) {
        bk.sparks = 45;
        for (int k = 0; k < 3; k++)
            bk_effect(e, 4, k < 2 ? 0xF : 0xC, k < 2 ? 0x1000 : 0x1800, e->dir / 8, 2 + (rnd() & 1), 300, 0, 0);
    }
}

static void gb_shot(Enemy *e, int weapon, int box)
{
    gb_marks(e, weapon, box);
    bk.look_mode = 2;
    bk.look = bk.look_wait = 0;
    if (weapon != 16)
        sound_at(e, 2);
    if (e->hp < 0) {
        gb_let_go(e);
        new_state(e, ST_DYING);
        return;
    }
    // not while Leon is nearly dead, he leaps or is staggering already
    if (weapon < 1 || weapon > 18 || e->gb_firm || e->airborne || game_player_hp() < 20)
        return;
    int low = e->hp < (easy() ? 500 : 600);
    e->gb_wear_left -= gb_wear[low][weapon - 1];
    if (e->gb_wear_left > 0)
        return;
    e->gb_wear_left = 40;
    if (low && e->gb_run)
        return;
    e->gb_turn = 0;
    e->gb_firm = 1;
    e->timer2 = 0;
    new_state(e, low ? GB_ROAR : GB_STAGGER);
}

static void gb_start(Enemy *e)
{
    actor_spawn(e);
    gb_spawn(e);
}

static void gb_turns(Enemy *e, int i, const EnemyTarget *p, uint32_t d)
{
    if (!is_gb(e)) {
        anim_step(e, NULL);
        return;
    }
    gb_tick(e, i, p, d);
    gb_looks(e, p);
}

static void gb_struck(Enemy *e, int i, const Hit *h)
{
    (void)i;
    actor_bleed(e, h);
    if (is_gb(e))
        gb_shot(e, h->weapon, h->box);
}

static int gb_spared(const Enemy *e) { return is_gb(e) ? e->state == GB_INTRO || e->airborne : actor_stands(e); }

static int gb_bodies(const Enemy *e, const Body **list)
{
    static const Body body[] = { { -1, 0, 1100 } };
    *list = body;
    return body_there(e) && is_gb(e) && e->state != GB_INTRO;
}

const EnemyKind gb_kind = {
    .reset = bk_reset,
    .spawn = gb_start,
    .tick = gb_turns,
    .struck = gb_struck,
    .spared = gb_spared,
    .bodies = gb_bodies,
    .wall = 1200,
};
