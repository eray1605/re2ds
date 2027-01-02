// re2ds - arms through the windows.
//
// The zombie arms through the boarded windows (type 0x2d, overlay at
// 0x80100000; docs/enemy-others.md section 7). One model holds a left and a
// right arm (parts 1-7 and 8-14); spawn variant bit 0 picks one, the other
// is never drawn. An arm waits inside the wall, comes out when Leon passes,
// waves, reaches for him and holds him a while, then pulls back for good.
// It does no damage; any hit sends it back.
#include <math.h>
#include <nds.h>
#include <stdint.h>

#include "arm.h"
#include "anim.h"
#include "assets.h"
#include "enemy.h"
#include "game.h"
#include "grab.h"
#include "kinds.h"
#include "move.h"
#include "pose.h"
#include "state.h"
#include "voice.h"

static uint8_t arm_cooldown;    // after a hold no arm grabs for 120 ticks (0x800c77f0)
static uint8_t arm_sound_pause; // the coming-out sound at most every 60 ticks (0x80101498)

#define ARM_HIDDEN 10           // mode 0 (0x8010050c / 0x80100674)
#define ARM_WAVE 11             // mode 1 (0x801007a8 / 0x80100830)
#define ARM_REACH 12            // mode 3 (0x801009a0 / 0x80100a90)
#define ARM_HOLD 13             // mode 4 (0x80100b68), Leon's side 0x801011fc
#define ARM_RETRACT 14          // mode 5 (0x80100d34)
#define ARM_JOIN 15             // mode 6 (0x80100e40): holds on with another arm
#define ARM_GONE 22             // mode 7: nothing more (>= ST_DYING: never hit)
#define ARM_HAND0 3             // hand part of each arm (0x8010138a + variant * 7)
#define ARM_SET_PLAYER 2        // Leon held (0), let go (1)

static void arm_hand(const Enemy *e, int32_t *x, int32_t *y, int32_t *z)
{
    if (!e->pose_valid) {
        *x = e->x;
        *y = e->y - 1200;
        *z = e->z;
        return;
    }
    arm_bone(e, ARM_HAND0 + (e->flags & 1) * 7, x, y, z);
}

static uint32_t arm_hand_dist(const Enemy *e, const EnemyTarget *p)
{
    int32_t x, y, z;
    arm_hand(e, &x, &y, &z);
    float dx = (float)(p->x - x), dz = (float)(p->z - z);
    return (uint32_t)sqrtf(dx * dx + dz * dz);
}

static void arm_spawn(Enemy *e)
{
    e->hp = 250;
    e->floor_y = e->y;
    e->home_x = (int16_t)e->x;  // in the window
    e->home_z = (int16_t)e->z;
    e->home_dir = e->dir;
    e->timer = rnd() & 15;
    // the other arm's parts are never drawn (0x801000f8)
    e->hide_bones = (e->flags & 1) ? 0x00FE : 0x7F00;
    e->hidden = 1;
    set_anim(e, SET_GAIT, 0, 0);
    new_state(e, ARM_HIDDEN);
}

static void arm_retract(Enemy *e)
{
    new_state(e, ARM_RETRACT);
}

static void arm_shot(Enemy *e)
{
    if (e->state == ARM_RETRACT || e->state >= ARM_GONE || e->state == ARM_HOLD)
        return;
    sound_at(e, (rnd() & 1) ? 2 : 3);
    e->hp = 250;
    arm_retract(e);
}

static void arm_home(Enemy *e)
{
    e->x = e->home_x;
    e->z = e->home_z;
    e->hidden = 0;
    if (!arm_sound_pause) {
        sound_at(e, 4);
        arm_sound_pause = 60;
    }
    new_state(e, ARM_WAVE);
}

// Leon's side of the hold (0x801011fc): he turns to the arm (round if it got
// him from behind), plays set 2's animation 0 until let go, then 1.
static void arm_player(const Enemy *e)
{
    const EnemyType *t = &types[e->type];
    const Model *m = &t->model;
    int base = t->num_sets > ARM_SET_PLAYER ? t->set_start[ARM_SET_PLAYER] : 0;
    if (grab.step == 5) {
        if (++grab.key >= m->anims[grab.anim].count) {
            grab.enemy = -1;
            game_player_grabbed(0);
            return;
        }
    } else {
        grab.anim = base;
        grab.key = (grab.key + 1) % (m->anims[base].count ? m->anims[base].count : 1);
    }
    game_player_pose(m, grab.anim, grab.key, grab.ax, grab.az, grab.dir);
}

static void arm_tick(Enemy *e, int i, const EnemyTarget *p, uint32_t d)
{
    int16_t home_dir = e->home_dir;
    switch (e->state) {
    case ARM_HIDDEN:
        // check (0x8010050c): Leon near and in front
        if (e->sub > 1 && d < 2500 && in_cone(e, p->x, p->z, 0x400)) {
            arm_home(e);
            break;
        }
        if (e->sub == 2 && d < 3000 && in_cone(e, p->x, p->z, 0x2f8)) {
            e->sub = 3;
            e->hidden = 0;
            set_anim(e, SET_GAIT, 0, 0);
            break;
        }
        switch (e->sub) {
        case 0: // inside the wall, 400 back
            set_anim(e, SET_GAIT, 0, 0);
            e->sub = 1;
            e->x = e->home_x;
            e->z = e->home_z;
            e->x -= (400 * cosLerp(e->dir)) >> 12;
            e->z += (400 * sinLerp(e->dir)) >> 12;
            break;
        case 1:
            if (e->timer-- == 0)
                e->sub = 2;
            break;
        case 3: // slides out
            if (anim_step(e, NULL)) {
                arm_home(e);
            } else if (e->key <= 10) {
                e->x += (50 * cosLerp(e->dir)) >> 12;
                e->z -= (50 * sinLerp(e->dir)) >> 12;
            }
            break;
        }
        break;
    case ARM_WAVE:
        if (e->sub && !p->dead && p->can_grab && arm_hand_dist(e, p) < 900) {
            new_state(e, ARM_REACH);
            break;
        }
        if (e->sub == 0) {
            set_anim(e, SET_GAIT, 1 + (rnd() & 1), 0);
            e->timer = (rnd() & 0x1F) + 0x3C;
            e->sub = 1;
            if (rnd() & 1)
                sound_at(e, (rnd() & 1) ? 0 : 1);
        }
        {
            int dd = ((e->dir + turn_delta(e, p->x, p->z, 0x20) - home_dir + 16384) & 32767) - 16384;
            if (dd > 0x180 * 8)
                dd = 0x180 * 8;
            if (dd < -0x180 * 8)
                dd = -0x180 * 8;
            e->dir = (home_dir + dd) & 32767;
        }
        anim_step(e, NULL);
        if (e->timer-- == 0)
            arm_retract(e);
        break;
    case ARM_REACH:
        if (e->sub && e->key > 4 && !arm_cooldown && !p->dead && p->can_grab && arm_hand_dist(e, p) < 600) {
            new_state(e, ARM_HOLD);
            break;
        }
        if (e->sub && e->key > 4 && grab.enemy >= 0 && is_arm(&enemies[grab.enemy]) && arm_hand_dist(e, p) < 600) {
            new_state(e, ARM_JOIN);
            break;
        }
        if (e->sub == 0) {
            set_anim(e, SET_GAIT, 3, 0);
            e->sub = 1;
        }
        turn_toward(e, p->x, p->z, 0x30);
        if (anim_step(e, NULL))
            arm_retract(e);
        break;
    case ARM_HOLD:
        if (e->sub == 0) {
            set_anim(e, SET_GAIT, 5, 0);
            e->sub = 1;
            e->timer2 = 0x96;
            grab.enemy = i;
            grab.step = 1;
            grab.key = 0;
            grab.ax = p->x;
            grab.az = p->z;
            // Leon faces the arm; got from behind (FUN_800152b0) he looks away
            int to_arm = (int)(atan2f((float)-(e->home_z - p->z), (float)(e->home_x - p->x)) * 32768.0f /
                               (2.0f * 3.14159265f)) & 32767;
            int behind = ((p->dir - to_arm + 8192) & 32767) >= 16384;
            grab.dir = behind ? (to_arm + 16384) & 32767 : to_arm;
            game_player_grabbed(1);
            game_player_voice((rnd() & 1) ? 2 : 0);
        }
        if (e->sub == 1) {
            if (e->key == 0)
                sound_at(e, (rnd() & 1) ? 5 : 7);
            anim_step(e, NULL);
            e->timer2 -= 1 + (p->pressed ? 2 : 0);
            if (e->timer2 < 0) {
                e->sub = 2;
                grab.step = 5;
                grab.key = 0;
                grab.anim = types[e->type].set_start[ARM_SET_PLAYER] + 1;
            }
        } else if (e->sub == 2) {
            arm_cooldown = 120;
            arm_retract(e);
        }
        break;
    case ARM_JOIN:
        if (e->sub == 0) {
            set_anim(e, SET_GAIT, 5, 0);
            e->sub = 1;
        }
        anim_step(e, NULL);
        if (grab.enemy < 0 || !is_arm(&enemies[grab.enemy]) || grab.step == 5)
            new_state(e, ARM_WAVE);
        break;
    case ARM_RETRACT:
        if (e->sub == 0) {
            set_anim(e, SET_GAIT, 4, 0);
            e->sub = 1;
            sound_at(e, 6);
        }
        if (anim_step(e, NULL)) {
            e->hidden = 1;
            e->timer = (rnd() & 0x1F) + 0x1E;
            new_state(e, ARM_GONE);
            break;
        }
        e->x -= (30 * cosLerp(e->dir)) >> 12;
        e->z += (30 * sinLerp(e->dir)) >> 12;
        break;
    default:
        break;
    }
    if (grab.enemy == i)
        arm_player(e);
}

static void arm_reset(void) { arm_cooldown = arm_sound_pause = 0; }

static void arm_begin(const EnemyTarget *p)
{
    (void)p;
    if (arm_cooldown)
        arm_cooldown--;
    if (arm_sound_pause)
        arm_sound_pause--;
}

static void arm_struck(Enemy *e, int i, const Hit *h) // any hit sends it back into the wall (0x80100f30, 0x80100fc0)
{
    int32_t x, y, z;
    (void)i;
    arm_hand(e, &x, &y, &z);
    game_blood(0, x, y, z, h->dir, 15, e->y);
    arm_shot(e);
}

const EnemyKind arm_kind = {
    .reset = arm_reset,
    .begin = arm_begin,
    .spawn = arm_spawn,
    .tick = arm_tick,
    .struck = arm_struck,
    .no_body = 1,
};
