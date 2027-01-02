// re2ds - G embryos.
//
// The free G embryos (type 0x27, CDEMD0.EMS sector 0x78a; routines 0x80103570:
// init 0x801001cc, 1 0x801005c0 - decisions 0x80103590, actions 0x801035b0 by
// obj+5 -, 3 death 0x80102b90). Variant 3 (room 303's script) crawls about
// with 2-3 HP; variant 2 is laid by the G adult (1-2 HP) and lies stunned
// first. They hop at Leon, jump onto him and climb to his head to bite (10),
// and he steps on them when he walks or runs within 400 of one. Variant 0 only
// brings the model for the G adult's and is never seen, 1 comes out of Ben
// (embryo_scene).
#include <nds.h>
#include <stdint.h>
#include <stdlib.h>
#include <string.h>

#include "embryo.h"
#include "actor.h"
#include "anim.h"
#include "assets.h"
#include "enemy.h"
#include "g_adult.h"
#include "game.h"
#include "grab.h"
#include "kinds.h"
#include "move.h"
#include "pose.h"
#include "shadow.h"
#include "state.h"
#include "victim.h"
#include "voice.h"

static uint8_t em_off;          // the embryo (slot + 1) that jumps off Leon: all do (0x800c77f0 & 1)

int embryo_waits(const Enemy *e)
{
    return e->active && types[e->type].type == TYPE_G_EMBRYO && (e->flags & EF_VARIANT) == 1;
}

// to a point of Ben's torso, facing as he does
static void embryo_at_ben(Enemy *e, int x, int y, int z)
{
    const Enemy *ben = &enemies[0];
    const int32_t local[3] = { x, y, z };
    if (ben->active && ben->pose_valid)
        bone_point(ben, 0, local, &e->x, &e->y, &e->z);
    e->dir = ben->dir;
}

static void embryo_blood(const Enemy *e, int sub, int size)
{
    game_enemy_effect(0, sub, e->x, e->y - 87, e->z, size / 64, e->dir / 8);
}

// The embryo's state 3 (0x80100c98, steps 0x8010000c); e->sub is the step. While it writhes in
// Ben's chest only its last five parts are seen.
static void embryo_scene(Enemy *e, int i)
{
    static const uint8_t writhe[8] = { 4, 4, 5, 4, 5, 5, 4, 5 };
    switch (e->sub) {
    case EC_START:
        set_anim(e, SET_GAIT, 4, 0);
        e->sub = EC_WAIT;
        e->timer = 5;
        /* fallthrough */
    case EC_WAIT:
        anim_step(e, NULL);
        if (!(e->trigger & 1) || !enemies[0].active || !types[enemies[0].type].chest || !room_sets[0])
            break;
        enemies[0].plc.active = 0;
        enemies[0].ch_step = 1;
        enemies[0].ch_spurts = 0;
        e->hidden = 0;
        e->hide_bones = 0x1F;
        e->sub = EC_WRITHE;
        break;
    case EC_WRITHE:
        anim_step(e, NULL);
        embryo_at_ben(e, 0, -400, -200);
        if (e->timer-- == 0) {
            set_anim(e, SET_GAIT, writhe[rnd() & 7], 0);
            e->timer = (rnd() & 7) + 8;
            embryo_blood(e, 1, 0x7D0);
        }
        break;
    case EC_BREAK: // out of the chest by the move's own way, 60 keys
        set_anim(e, SET_GAIT, 6, 0);
        e->no_blend = 1;
        e->hide_bones = 0;
        e->sub = EC_OUT;
        embryo_at_ben(e, 100, 0, -100);
        embryo_blood(e, 2, 0xFA0);
        break;
    case EC_OUT: {
        int last = anim_step(e, NULL);
        const Model *m = anim_model(e);
        const ModelFrame *f = model_frame(m, ANIM_FRAME(m->anim_pool[m->anims[e->anim].first + e->key]));
        embryo_at_ben(e, 100 + f->speed[0], f->speed[1], -100);
        if (last)
            e->sub = EC_FALL;
        break;
    }
    case EC_FALL:
        set_anim(e, SET_GAIT, 3, 0);
        e->sub = EC_FALLING;
        e->vspeed = 100;
        e->timer = 0;
        embryo_blood(e, 1, 0xFA0);
        embryo_blood(e, 0, 5000);
        /* fallthrough */
    case EC_FALLING:
        anim_step(e, NULL);
        move_dir(e, i, e->dir, 300);
        e->y += e->vspeed;
        e->vspeed += 15 * e->timer++;
        if (e->y >= e->floor_y) {
            e->y = e->floor_y;
            e->sub = EC_CRAWL;
            set_anim(e, SET_GAIT, 0, 0);
            e->speed = 80;
            e->em_burst = 0;
        }
        break;
    case EC_CRAWL: // away to the point in its members 0x17 / 0x18
        turn_toward(e, (int16_t)e->trigger, (int16_t)e->answer[0], 0x10);
        if (e->speed < 60)
            e->speed = 60;
        if (e->speed > 150)
            e->speed -= 30;
        if (e->em_burst-- == 0) {
            e->em_burst = 10;
            e->em_half = 5;
        }
        e->speed += e->em_burst > e->em_half ? e->em_burst * 4 : -40;
        anim_step(e, NULL);
        move_dir(e, i, e->em_was[0], e->speed); // it follows its head
        break;
    }
}

static void embryo_trail(Enemy *e) // 0x8010015c: at the end of every tick
{
    memmove(e->em_was, e->em_was + 1, sizeof(e->em_was) - sizeof(e->em_was[0]));
    e->em_was[5] = e->dir;
}

enum {
    EM_WANDER = 1,              // state 1 (0x80100674 / 0x801006d4)
    EM_HOP,                     // state 2 (0x80100af4)
    EM_LATCH = 4,               // state 4 (0x80101348, steps 0x80100044)
    EM_BACK,                    // state 5 (0x80102010)
    EM_EMERGE,                  // state 6 (0x8010231c): laid
    EM_LURK,                    // state 7 (0x80102848)
};
#define EM_TREAD 15             // ticks from one footstep of his walk to the next
#define EM_SQUASH 400           // Leon steps on it within this (0x800c77f2 & 6: walks / runs)

static void embryo_spawn(Enemy *e)
{
    int v = e->flags & EF_VARIANT;
    e->em_free = 1;
    for (int k = 0; k < 6; k++)
        e->em_was[k] = e->dir;
    e->hp_bonus = 0;
    e->floor_y = e->y;
    e->speed = 80;
    if (v == 2) {
        e->hp = (rnd() & 1) + 1;
        e->dark_parts = 0x3F2;  // parts 1 and 4-9 are not out yet (0x80100400)
        e->em_scale = 2048;
        new_state(e, EM_EMERGE);
    } else {
        e->hp = (rnd() & 1) + 2;
        new_state(e, EM_WANDER);
    }
    set_anim(e, SET_GAIT, 0, rnd() & 7);
}

// out of reach (obj+0x1d3 | 0x80): in the G adult's hold until it is on the floor, and on Leon
int embryo_safe(const Enemy *e)
{
    return embryo_free(e) && ((e->state == EM_EMERGE && e->sub < 4) || (e->state == EM_LATCH && e->sub != 10));
}

// Stepped on, or shot: routine 3 (0x80102bcc) - move 9, blood, flames or acid by the weapon,
// sliding to a stop, then it melts away. Stepped on (0x80100720): more blood, at once from step 1
static void embryo_die(Enemy *e, int squashed, int weapon)
{
    if (grab.enemy == (int)(e - enemies) && grab.step < 2)
        grab.step = 2; // Leon rights himself
    e->hp = -1;
    set_anim(e, SET_GAIT, 9, rnd() & 7);
    new_state(e, ST_DYING);
    e->sub = 1;
    e->timer = 0;
    e->em_burnt = 0;
    if (squashed) {
        e->speed = 0;
        for (int k = 0; k < 3; k++)
            game_enemy_effect(0, 8, e->x, e->y, e->z, (k ? 0x17D0 : 0x1FA0) / 64, rnd() * 16);
        return;
    }
    ga_effect(e, 0, 0, 8, 0x17D0, 0, 0, -(e->dir / 8));
    int fire = weapon == 9 || weapon == 10 || weapon == 16 || weapon == 17;
    if (fire || weapon == 11 || weapon == 14) {
        game_enemy_effect(fire ? 5 : 4, fire ? 4 : 0xF, e->x, e->y, e->z, (3096 + rnd() * 4) / 64, e->dir / 8);
        e->em_burnt = 1;
    }
    if (weapon == 12)
        e->speed = 0;
    sound_at(e, 3);
}

static int embryo_squashed(Enemy *e, const EnemyTarget *p, uint32_t d)
{
    if (d < EM_SQUASH && (p->noise & (NOISE_WALK | NOISE_RUN))) {
        embryo_die(e, 1, 0);
        return 1;
    }
    return 0;
}

// its speed this tick along its facing (FUN_80014c68)
static void embryo_move(Enemy *e, int i)
{
    move_dir(e, i, e->dir, e->speed);
}

// Laid (state 6, 0x8010231c): 91 ticks it comes out at the G adult's part 4, small and writhing,
// falls, and lies stunned 120-151 ticks, growing to its size
static void embryo_laid(Enemy *e, const EnemyTarget *p, uint32_t d)
{
    if (e->sub == 0) {
        e->sub = 1;
        set_anim(e, SET_GAIT, 12, 0);
        e->timer = 90;
        e->timer2 = 30;
        sound_at(e, 7);
    }
    if (e->sub == 1) {
        const Enemy *g = &enemies[e->em_owner ? e->em_owner - 1 : 0];
        if (e->timer == 60)
            e->dark_parts &= ~2u;
        if (e->em_owner && present(g) && types[g->type].type == TYPE_G_ADULT && g->pose_valid) {
            const int32_t at[3] = { e->timer2, e->timer2 / 5 + 60, 64 - (rnd() & 0x7F) };
            bone_point(g, 4, at, &e->x, &e->y, &e->z);
        }
        anim_step(e, NULL);
        e->timer2 += 5;
        if (e->timer-- == 0) {
            e->sub = 3;
            e->vspeed = 0;
            e->dark_parts = 0;
            sound_at(e, 7);
        }
        return;
    }
    if (e->sub == 3) {
        anim_step(e, NULL);
        e->y += e->vspeed;
        e->vspeed += 30;
        if (e->y > e->floor_y) {
            e->y = e->floor_y;
            e->sub = 5;
            set_anim(e, SET_GAIT, 11, 0);
            e->timer = (rnd() & 0x1F) + 120;
            e->em_swing = 1;
            sound_at(e, 5);
        }
        return;
    }
    if (e->em_scale) {
        e->em_scale += 18 + e->em_swing * 30;
        e->em_swing = -e->em_swing;
        if (e->em_scale > 4096)
            e->em_scale = 4096;
    }
    if (e->timer == 60)
        set_anim(e, SET_GAIT, 9, 0);
    if ((e->timer & 0x3F) && !(rnd() & 0x1F))
        sound_at(e, 5);
    e->x += 16 - (rnd() & 0x1F);
    e->z += 16 - (rnd() & 0x1F);
    e->dir = (e->dir + (128 - (int)rnd()) * 8) & 32767;
    if (e->timer < 64 && e->body_dark < 26) // its parts' colour: 0xc0 less 1 a tick from 90 on, to 0x66
        e->body_dark++;
    anim_step(e, NULL);
    if (embryo_squashed(e, p, d))
        return;
    if (e->timer-- == 0) {
        e->speed = 80;
        e->em_scale = 0;
        new_state(e, EM_WANDER);
    }
}

// Dead (0x80102d40): slides to a stop, then every part melts down to the floor in 103 ticks, its
// shadow turning into a pool; 31 ticks on (routine 7, 0x80102ffc) what is left fades in 80
static void embryo_melt(Enemy *e, int i)
{
    int slot = (int)(e - enemies);
    Shadow *s = &shadows[slot];
    if (e->sub == 1) {
        anim_step(e, NULL);
        embryo_move(e, i);
        e->speed -= e->timer * 20;
        e->timer++;
        if (e->speed < 0) {
            e->speed = 0;
            e->sub = 2;
            e->timer = rnd() & 7;
            e->flat[0] = e->flat[1] = 4096;
            e->flat_world = 1;
        }
    } else if (e->sub == 2) {
        if (e->timer == 30 || e->timer == 60) // moves 10, 11 from the key it is at
            set_anim(e, SET_GAIT, e->timer == 30 ? 10 : 11, e->key);
        if (!(++e->timer & 31) && !e->em_burnt) {
            const int32_t at[3] = { 64 + rnd() / 2, 200, 64 - rnd() / 2 };
            int32_t x, y, z;
            bone_point(e, 0, at, &x, &y, &z);
            game_enemy_effect(0, 8, x, y, z, 0x5F4 / 64, rnd() * 16);
        }
        e->flat[0] += 10;
        if (s->w && s->rgb[1] > 0x20) {
            s->rgb[0] += 3;
            s->rgb[1] -= 4;
            s->rgb[2] += 3;
            s->w += 10;
            s->h += 10;
        }
        anim_step(e, NULL);
        if (e->flat[1] <= 40) {
            e->flat[1] = 1;
            e->sub = 3;
            e->timer = 0;
        } else {
            e->flat[1] -= 40;
        }
    } else {
        if (++e->timer >= 31) {
            e->em_fade = (uint8_t)(1 + (111 - e->timer) * 30 / 80);
        }
        if (s->rgb[1])
            s->rgb[1]--;
        if (s->rgb[0] > 1) {
            s->rgb[0] -= 2;
            s->rgb[2] -= 2;
        }
        if (e->timer >= 111) {
            e->hidden = 1;
            e->state = ST_DEAD;
            s->w = s->h = 0;
            if (e->em_owner) // no script knows it: the slot is free for the next (0x8001adc4)
                e->active = 0;
        }
    }
    if (e->y < e->floor_y)
        e->y = e->y + 100 > e->floor_y ? e->floor_y : e->y + 100;
}

static int embryo_has_leon(void) { return grab.enemy >= 0 && is_embryo(&enemies[grab.enemy]) && grab.step < 4; }

// Leon's routine 5 from step on, with this one's moves (0x800c77f8 = 5, 0x800c79a8)
static void embryo_seize(Enemy *e, const EnemyTarget *p, int step)
{
    int had = embryo_has_leon();
    if (!had && !p->can_grab && step < 4)
        return; // something else has him
    grab.enemy = (int)(e - enemies);
    grab.step = step;
    if (had)
        return;
    grab.key = 0;
    grab.anim = 0;
    grab.ax = p->x;
    grab.az = p->z;
    grab.dir = p->dir;
    game_player_grabbed(1);
}

static void embryo_leon_move(int n)
{
    grab.anim = n;
    grab.key = 0;
}

// Leon's side (0x80103258, steps 0x801000b4 by his obj+6): 0/1 struggles, 2/3 rights himself, 4-7 it
// goes down his throat (his trunk, then his head go dark), 8/9 he falls dead
static void embryo_leon(Enemy *e)
{
    const EnemyType *t = &types[e->type];
    int first = t->num_sets > 2 ? t->set_start[2] : 0, step = grab.step, turn = 0;
    int32_t head[3];
    if (first + 4 >= t->model.header->num_anims)
        return;
    game_character_head(0, head);
    switch (grab.step) {
    case 0: embryo_leon_move(0); game_player_voice(0); break;
    case 2: embryo_leon_move(4); break;
    case 4: embryo_leon_move(1); leon_blood(0, 64, 0x101010); break;
    case 6: embryo_leon_move(2); leon_blood(8, 64, 0x101010); break;
    case 8:
        embryo_leon_move(3);
        game_enemy_effect(0, 2, head[0], head[1], head[2], 0x13E8 / 64, grab.dir / 8);
        game_enemy_effect(0, 2, head[0], head[1], head[2], 0x1000 / 64, (grab.dir / 8 + 2048) & 0xFFF);
        break;
    default: turn = 1; break;
    }
    if (!turn)
        grab.step = step + 1;
    const Model *m = &t->model;
    const ModelAnim *a = &m->anims[first + grab.anim];
    if (turn) {
        int last = grab.key + 1 >= a->count, prev = grab.key;
        if (last && step == 3) {
            grab.enemy = -1;
            game_player_grabbed(0);
            return;
        }
        if (!last || step < 9)
            grab.key = last ? 0 : grab.key + 1;
        if (step == 9 && !last) {
            int32_t fwd = frame_speed(m, a, grab.key) - frame_speed(m, a, prev);
            grab.ax += (fwd * cosLerp(grab.dir)) >> 12;
            grab.az -= (fwd * sinLerp(grab.dir)) >> 12;
            if (grab.key < 15 && !(grab.key & 1))
                game_enemy_effect(0, 0, head[0], head[1], head[2], (1024 + rnd() * 8) / 64, grab.dir / 8);
            if (grab.key == 5 || grab.key == 45 || grab.key == 48)
                game_enemy_effect(0, 2, head[0], head[1], head[2], 0x1000 / 64, grab.dir / 8);
        }
    }
    game_player_pose(m, first + grab.anim, grab.key, grab.ax, grab.az, grab.dir);
}

// round a point at a radius (FUN_80102ae8), em_ang from Leon's facing
static void embryo_round(Enemy *e, const EnemyTarget *p, int32_t x, int32_t z, int radius)
{
    int16_t a = (int16_t)((p->dir + e->em_ang * 8) & 32767);
    e->x = x + ((radius * cosLerp(a)) >> 12);
    e->z = z - ((radius * sinLerp(a)) >> 12);
    turn_toward(e, p->x, p->z, 0x400);
}

static void embryo_drip(const Enemy *e, int sub, int size, int dir) // at its part 3
{
    static const int32_t at[3] = { 100, 200, 0 };
    int32_t x, y, z;
    bone_point(e, 3, at, &x, &y, &z);
    game_enemy_effect(0, sub, x, y, z, size / 64, (e->dir / 8 + dir) & 0xFFF);
}

static void embryo_drops(const Enemy *e, int sub, int size)
{
    embryo_drip(e, sub, size + rnd() * 2, 2560 - (int)rnd() * 4);
}

// On Leon (state 4, 0x80101348, steps 0x80100044 by obj+6): 0-2 up to his hip while he still walks
// about, 3 swings round him 60-91 ticks, 4/5 he is held (his routine 5), 6 up to his head, 7/8 bites:
// 10 HP and one of its own, 9/10 jumps off, and all the others with it. Until the bite he shakes it
// off: 390-453, less 16 a tick for a key, 48 a footstep. Killed: 11-14 it goes down his throat
static void embryo_on_leon(Enemy *e, int i, const EnemyTarget *p)
{
    static const uint8_t noise[4] = { 0, 8, 10, 11 }; // 0x8010003c
    const EnemyType *t = &types[e->type];
    int32_t head[3];
    game_character_head(0, head);
    if (em_off && !(enemies[em_off - 1].state == EM_LATCH && enemies[em_off - 1].sub == 10))
        em_off = 0;
    if (e->sub < 9 && (em_off || p->dead))
        e->sub = 9;
    int shake = 0;
    switch (e->sub) {
    case 0:
        e->sub = 1;
        set_anim(e, SET_GAIT, 7, 0);
        e->em_ang = (int16_t)(((angle_between(p->x, p->z, e->x, e->z) - p->dir) & 32767) / 8);
        e->em_swing = 64 - (rnd() & 1) * 128;
        e->em_shake = (int16_t)((rnd() & 0x3F) + 390);
        e->em_spent = 0;
        /* fallthrough */
    case 1: {
        anim_step(e, NULL);
        embryo_round(e, p, p->x, p->z, 300);
        e->em_ang += e->em_swing;
        e->y -= 150;
        const ModelAnim *a = &t->model.anims[t->num_sets > 2 ? t->set_start[2] : 0]; // his hip as he stands
        int32_t hip = p->y + model_frame(&t->model, ANIM_FRAME(t->model.anim_pool[a->first]))->offset[1];
        if (abs(hip - (e->y - 300)) < 300)
            e->sub = 2;
        break;
    }
    case 2:
        e->sub = 3;
        e->timer = (rnd() & 0x1F) + 60;
        e->em_swing = 4;
        e->em_burst = 7;
        e->em_half = 8;
        /* fallthrough */
    case 3:
        anim_step(e, NULL);
        embryo_round(e, p, p->x, p->z, 300);
        if (e->timer-- == 0)
            e->sub = 4;
        e->y -= 3;
        e->em_ang += e->em_swing;
        e->em_swing += e->em_half;
        if (e->em_burst-- == 0) {
            e->em_burst = 15;
            e->em_half = -e->em_half;
        }
        shake = 1;
        break;
    case 4:
        e->sub = 5;
        e->timer = (rnd() & 0xF) + 15;
        if (rnd() & 1)
            sound_at(e, 1);
        e->em_half = 0;
        /* fallthrough */
    case 5:
        anim_step(e, NULL);
        if (e->timer >= 0 && e->timer-- == 0) {
            embryo_seize(e, p, 0);
            e->em_half = 5;
        }
        if (e->em_half && --e->em_half == 0)
            e->sub = 6;
        embryo_round(e, p, p->x, p->z, 300);
        shake = 1;
        break;
    case 6: { // to 0x200 beside his face
        int off = (832 - e->em_ang) & 0xFFF;
        if (off < 640)
            e->em_ang = 512;
        else
            e->em_ang += off <= 2048 ? 320 : -320;
        e->y -= 200;
        if (abs(head[1] - e->y) < 200 || e->y < head[1])
            e->sub = 7;
        embryo_round(e, p, p->x, p->z, 300);
        shake = 1;
        break;
    }
    case 7:
        set_anim(e, SET_GAIT, 8, 0);
        e->sub = 8;
        e->timer = (rnd() & 0xF) + 45;
        if (--e->hp < 0)
            e->em_spent = 1;
        if (game_player_damage(10) == 2) {
            e->sub = 11;
            credit_kill(e, 0);
            break;
        }
        /* fallthrough */
    case 8:
        anim_step(e, NULL);
        embryo_round(e, p, head[0], head[2], 350);
        if (e->timer-- == 0) {
            e->sub = 9;
            e->dir = (e->dir + 16384) & 32767;
        }
        if (!(e->timer & 3) && e->timer > 10)
            embryo_drops(e, 1, 1524);
        if (!(e->timer & 7))
            sound_at(e, noise[rnd() & 3]);
        break;
    case 9:
        e->sub = 10;
        e->vspeed = e->em_spent ? 300 : 100;
        e->speed = e->em_spent ? 200 : 120;
        e->timer = 0;
        set_anim(e, SET_GAIT, 3, 0);
        e->dir = (int16_t)((e->em_spent ? p->dir - (rnd() * 2 + 256) * 8 : e->dir + (2304 - (int)rnd() * 2) * 8) & 32767);
        if (!p->dead)
            embryo_seize(e, p, 2);
        em_off = (uint8_t)(i + 1);
        break;
    case 10:
        if (e->key == 1 && em_off == i + 1)
            em_off = 0;
        anim_step(e, NULL);
        embryo_move(e, i);
        e->y += e->vspeed;
        e->vspeed += e->timer++ * 15;
        if (e->y > e->floor_y) {
            e->y = e->floor_y;
            if (e->em_spent)
                embryo_die(e, 0, 0);
            else
                new_state(e, EM_WANDER);
        }
        break;
    case 11:
        set_anim(e, SET_GAIT, 15, 0);
        e->sub = 12;
        e->timer = 120;
        e->em_swing = 250;
        embryo_seize(e, p, 4);
        e->y -= 100;
        e->dark_parts = 0xC;
        e->em_scale = 4096;
        /* fallthrough */
    case 12: // head first, ever smaller
        e->em_scale -= 15;
        anim_step(e, NULL);
        embryo_round(e, p, head[0], head[2], e->em_swing);
        if (e->timer-- == 0)
            e->sub = 13;
        if (!(e->timer & 3)) {
            embryo_drops(e, 1, 3524);
            embryo_drops(e, 1, 1524);
            embryo_drops(e, 1, 1524);
            if (e->timer < 30)
                embryo_drops(e, 3, 2524);
        }
        if (!(e->timer & 7))
            sound_at(e, noise[rnd() & 3]);
        if (e->timer == 60) {
            grab.step = 6;
            e->dark_parts |= 2;
            sound_at(e, 4);
        }
        if (e->timer < 60) {
            e->em_swing -= 2;
            e->y += 5;
        }
        if (e->timer == 5) {
            embryo_drip(e, 1, 0x1F40, 2048);
            e->dark_parts = ~0u;
            sound_at(e, 4);
        }
        break;
    case 13:
        grab.step = 8;
        e->sub = 14;
        break;
    }
    if (!(p->noise & NOISE_WALK))
        e->em_tread = 0;
    else if (!e->em_tread--)
        e->em_tread = EM_TREAD - 1;
    if (shake) {
        // 0x800c77f2 & 2 is there when he starts to walk and when a foot comes down (0x80039ce0)
        int tread = (p->noise & NOISE_WALK) && e->em_tread == EM_TREAD - 1;
        e->em_shake -= ((p->pressed ? 1 : 0) + (tread ? 3 : 0)) * 16;
        if (e->em_shake < 0) {
            e->sub = 9;
            e->dir = (e->dir + 16384) & 32767;
        }
    }
}

static void embryo_tick(Enemy *e, int i, const EnemyTarget *p, uint32_t d)
{
    switch (e->state) {
    case EM_WANDER: // speed in bursts (30..120), steering by the zone path, now and then at Leon;
                    // Leon within 3000 and +-0x80: hops (2); after 20-51 ticks one time in two
                    // it stops (5), or lurks (7)
        if (embryo_squashed(e, p, d))
            break;
        if (d < 3000 && in_cone(e, p->x, p->z, 0x80) && !p->dead) {
            new_state(e, EM_HOP);
            break;
        }
        if (e->sub == 0) {
            e->sub = 1;
            set_anim(e, SET_GAIT, 0, 0);
            e->timer = (rnd() & 0x1F) + 20;
            e->em_burst = 0;
            e->turned = 0;
        }
        e->speed -= 10;
        if (e->speed < 30)
            e->speed = 30;
        if (e->speed > 120)
            e->speed -= 30;
        if (e->em_burst-- <= 0) {
            int n = (rnd() & 15) + 10;
            e->em_burst = n;
            e->em_half = n >> 1;
        }
        e->speed += e->em_half < e->em_burst ? e->em_burst * 3 : -20;
        {
            int32_t gx = e->has_goal ? e->goal_x : p->x, gz = e->has_goal ? e->goal_z : p->z;
            int side = turn_delta(e, gx, gz, 0x10);
            if ((rnd() & 3) == 0 && (rnd() & 1)) // now and then a little away from Leon
                turn_toward(e, p->x, p->z, -0x20);
            // the turn builds up: 4 more a tick (12 while it still turns the other way), and
            // it stays when the way is ahead (obj+0x15a): it squirms in curves
            if (side > 0) {
                e->turned += 4;
                if (e->turned < -0x40)
                    e->turned += 8;
            } else if (side < 0) {
                e->turned -= 4;
                if (e->turned > 0x40)
                    e->turned -= 8;
            }
            if (e->turned > 0x100)
                e->turned = 0x100;
            if (e->turned < -0x100)
                e->turned = -0x100;
            e->dir = (e->dir + e->turned * 8) & 32767;
        }
        anim_step(e, NULL);
        move_dir(e, i, e->em_was[0], e->speed); // it follows its head: where it faced 6 ticks ago
        if (--e->timer <= 0) {
            e->timer = (rnd() & 0x1F) + 20;
            if (rnd() & 1)
                new_state(e, (rnd() & 1) ? EM_LURK : EM_BACK);
        }
        break;
    case EM_HOP: // at Leon: up at -180, 200 faster (300 at most), turning 0x28; gravity 15 more each
                 // tick; within 700 of a free Leon: onto him (4); landed: 1, or 7 half the time
        if (e->sub == 0) {
            e->sub = 1;
            set_anim(e, SET_GAIT, 2, 0);
            e->vspeed = -180;
            e->speed = e->speed + 200 > 300 ? 300 : e->speed + 200;
            e->timer = 0;
            e->sub2 = 0;
        }
        turn_toward(e, p->x, p->z, 0x28);
        anim_step(e, NULL);
        embryo_move(e, i);
        e->y += e->vspeed;
        e->vspeed += e->timer * 15;
        e->timer++;
        if (e->vspeed > 0 && !e->sub2) {
            e->sub2 = 1;
            set_anim(e, SET_GAIT, 3, 0);
        }
        if (d < 700 && !p->dead && (p->can_grab || embryo_has_leon())) { // several may sit on him
            new_state(e, EM_LATCH);
            break;
        }
        if (e->y > e->floor_y) {
            e->y = e->floor_y;
            e->speed -= 150;
            new_state(e, (rnd() & 1) ? EM_LURK : EM_WANDER);
        }
        break;
    case EM_BACK: // turns to Leon (0x100) slowing down, watches him 30-61 ticks (turning 0x80 when
                  // he is out of +-0x200), then crawls on (1) or backs off: turning away, faster
        if (embryo_squashed(e, p, d))
            break;
        if (e->sub == 0) {
            e->sub = 1;
            set_anim(e, SET_GAIT, 1, 0);
            e->timer = 0;
        }
        anim_step(e, NULL);
        if (e->sub == 1) {
            turn_toward(e, p->x, p->z, 0x100);
            embryo_move(e, i);
            e->speed -= e->timer * 2;
            e->timer++;
            if (e->speed < 0) {
                e->sub = 2;
                e->speed = 0;
                e->timer = (rnd() & 0x1F) + 30;
                e->em_burst = 0;
            }
        } else if (e->sub == 2) {
            if (!in_cone(e, p->x, p->z, 0x200))
                e->em_burst = 1;
            if (in_cone(e, p->x, p->z, 0x20))
                e->em_burst = 0;
            if (e->em_burst)
                turn_toward(e, p->x, p->z, 0x80);
            if (e->timer-- == 0) {
                if (rnd() & 1) {
                    new_state(e, EM_WANDER);
                } else {
                    e->sub = 3;
                    set_anim(e, SET_GAIT, 0, 0);
                }
            }
        } else {
            embryo_move(e, i);
            turn_toward(e, p->x, p->z, -8);
            e->speed += 10;
            if (e->speed > 100) {
                e->speed = 100;
                new_state(e, EM_WANDER);
            }
        }
        break;
    case EM_LURK: // slows down turning 0x40 to Leon, waits 60-91 ticks; Leon within 2500: lunges
                  // (anim 13 by its root motion), then crawls on at 100 (80 when he stayed away)
        if (embryo_squashed(e, p, d))
            break;
        if (e->sub == 0) {
            e->sub = 1;
            set_anim(e, SET_GAIT, 0, 0);
            e->timer = 0;
        }
        if (e->sub == 1) {
            turn_toward(e, p->x, p->z, 0x40);
            anim_step(e, NULL);
            embryo_move(e, i);
            e->speed -= e->timer * 5;
            e->timer++;
            if (e->speed < 0) {
                e->speed = 0;
                e->sub = 2;
                e->timer = (rnd() & 0x1F) + 60;
            }
        } else if (e->sub == 2) {
            if (d < 2500 && !p->dead) {
                e->sub = 3;
                set_anim(e, SET_GAIT, 13, 0);
                turn_toward(e, p->x, p->z, 0x100);
                break;
            }
            anim_step(e, NULL);
            if (e->timer-- == 0) {
                e->speed = 80;
                new_state(e, EM_WANDER);
            }
        } else {
            int32_t fwd;
            int done = anim_step(e, &fwd);
            walk(e, i, fwd);
            if (done) {
                e->speed = 100;
                new_state(e, EM_WANDER);
            }
        }
        break;
    case EM_EMERGE:
        embryo_laid(e, p, d);
        break;
    case EM_LATCH:
        embryo_on_leon(e, i, p);
        break;
    case ST_DYING:
        embryo_melt(e, i);
        break;
    default:
        anim_step(e, NULL);
        break;
    }
    if (grab.enemy == i)
        embryo_leon(e);
}

// any hit: HP 1-3 against the weapons' damage (routine 2 does nothing; routine 3)
static void embryo_shot(Enemy *e, int weapon)
{
    if (e->hp < 0 && e->state < ST_DYING)
        embryo_die(e, 0, weapon);
}

static void embryo_reset(void) { em_off = 0; }

static void embryo_start(Enemy *e)
{
    int v = e->flags & EF_VARIANT;
    actor_spawn(e);
    if (v == 2 || v == 3) // the free ones (3 of 303's script, 2 laid by the G adult)
        embryo_spawn(e);
    else if (v < 2)
        e->hidden = 1; // 0 only brings the model for the G adult's (303), 1 waits in Ben
}

static void embryo_turn(Enemy *e, int i, const EnemyTarget *p, uint32_t d)
{
    if (embryo_free(e)) {
        embryo_tick(e, i, p, d);
        embryo_trail(e);
    } else if (embryo_waits(e)) {
        embryo_scene(e, i);
        embryo_trail(e);
    } else {
        anim_step(e, NULL);
    }
}

static void embryo_struck(Enemy *e, int i, const Hit *h)
{
    (void)i;
    if (!embryo_free(e)) {
        actor_bleed(e, h);
        return;
    }
    e->hp -= h->damage;
    game_blood(0, e->x, e->y - 100, e->z, h->dir, 10, e->floor_y);
    embryo_shot(e, h->weapon);
}

static int embryo_spared(const Enemy *e) { return actor_stands(e) || embryo_safe(e); }

const EnemyKind embryo_kind = {
    .reset = embryo_reset,
    .spawn = embryo_start,
    .tick = embryo_turn,
    .struck = embryo_struck,
    .spared = embryo_spared,
    .wall = 200,
    .unmoved = 1,
};
