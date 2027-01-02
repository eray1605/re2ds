// re2ds - dogs.
//
// Cerberus (type 0x20; dog overlay of CDEMD0.EMS, linked at 0x80100000,
// states in table 0x80105288; docs/enemy-others.md). Unlike the zombie it
// moves by a speed of its own (obj+0x144, FUN_80014c68), not by the
// animation's root motion. All its animations are in set 0.
#include <nds.h>
#include <stdint.h>
#include <stdlib.h>

#include "dog.h"
#include "anim.h"
#include "bursts.h"
#include "enemy.h"
#include "game.h"
#include "kinds.h"
#include "move.h"
#include "partner.h"
#include "path.h"
#include "pose.h"
#include "state.h"
#include "victim.h"
#include "voice.h"
#include "zombie.h"

static uint8_t dog_feast;       // ... has him by the throat: they come and look (& 0x40)
static uint8_t dog_alert;       // a dog has jumped at Leon: the others hunt too (0x800c77f0 & 0x20)

#define DOG_IDLE 0              // walks about, sniffs (state 0, 0x80100708 / 0x801004cc)
#define DOG_CIRCLE 1            // walks up beside Leon (0x801007a8)
#define DOG_HUNT 2              // runs at him (0x80100aa4, sub states 0x801052ec)
#define DOG_ATTACK 3            // jumps and bites (0x80101170, sub states 0x8010530c)
#define DOG_HOWL 5              // growls and barks at him (0x80101a78)
#define DOG_BACK 6              // hops back (0x80101b40)
#define DOG_KILL 7              // at his throat (0x80101c80, 0x80101fbc)
#define DOG_STRAY 8             // runs off for a while (0x801020e4)
#define DOG_LOST 9              // he is on another floor (0x80102214)
#define DOG_WATCH 11            // another one has him (0x80102328)
#define DOG_FEED 12             // eats (0x801024a0)
#define DOG_FENCE 13            // room 21A: behind the fence (0x80102744)
#define DOG_THROUGH 14          // ... out through the hole (0x80102ac0)
#define DOG_REAR 15             // ... leaps at the fence (0x80102cec)
#define DOG_HURT 19             // routine 2: thrown back by a hit, gets up (0x801031d8, 0x8010335c, 0x8010347c)
#define D_SNIFF 0x00
#define D_WALK 0x01
#define D_RUN 0x02              // turning: 0x0D left, 0x0C right (0x801054cc)
#define D_RUN_LEFT 0x0D
#define D_RUN_RIGHT 0x0C
#define D_GROWL 0x03
#define D_BARK 0x04
#define D_GET_UP 0x07
#define D_HOP 0x09
#define D_EAT 0x0E
#define D_THROWN 0x11
#define D_DOWN 0x12
#define D_JUMP 0x14
#define D_LAND 0x15
#define D_BOUNCE 0x16
#define DOG_GRAVITY 40
#define DOG_BITE 20             // x1.5 (FUN_8003cf38): 30 HP
#define SND_DOG_HIT 1
#define SND_DOG_JUMP 3
#define SND_DOG_BARK 4
#define SND_DOG_DIE 7
#define SND_DOG_LAND 10
#define SND_DOG_LAND_HARD 11

// health (0x801051d4) + rand & 3
static const uint8_t dog_hp[16] = { 129, 95, 95, 95, 129, 80, 95, 95, 80, 95, 69, 80, 69, 95, 69, 80 };
static const uint8_t dog_hp_easy[16] = { 67, 67, 92, 75, 92, 75, 67, 69, 75, 67, 40, 67, 40, 67, 40, 79 }; // 0x801051f4
// circling: offsets from Leon, x and z picked apart (0x801052cc)
static const int16_t dog_offset[8] = { 1024, 0, -512, 0, -1024, 0, 512, 0 };
// pause before it turns to Leon again after a bite (0x80105244)
static const uint8_t dog_pause[8] = { 7, 31, 15, 15, 15, 15, 7, 31 };
// ticks it runs off or about (0x8010524c)
static const uint8_t dog_rest[8] = { 10, 20, 30, 20, 30, 20, 10, 20 };
// thrown back along Leon's facing plus one of these (0x801053c0), RE2 units
static const int16_t dog_throw[8] = { 0x80, -0xC0, -0x80, 0xC0, -0x100, 0x100, 0x100, -0x100 };

static void dog_anim(Enemy *e, int anim, int key) { set_anim(e, SET_GAIT, anim, key); }

// keeps the keyframe when only the gait changes (the PS1 writes the
// animation number alone, obj+0x14c)
static void dog_run_anim(Enemy *e, int delta)
{
    int want = delta < 0 ? D_RUN_LEFT : delta > 0 ? D_RUN_RIGHT : D_RUN;
    if (e->anim != types[e->type].set_start[SET_GAIT] + want)
        dog_anim(e, want, e->key);
}

static void dog_speed_up(Enemy *e, int by, int max)
{
    if (e->speed < max && (e->speed += by) > max)
        e->speed = max;
}

static void dog_slow_down(Enemy *e, int by, int min)
{
    if (e->speed > min && (e->speed -= by) < min)
        e->speed = min;
}

// in the air: falls; 1 when it lands
static int dog_fall(Enemy *e)
{
    e->y += e->vspeed;
    e->vspeed += DOG_GRAVITY;
    if (e->vspeed > 0 && e->y >= e->floor_y) {
        e->y = e->floor_y;
        e->airborne = 0;
        return 1;
    }
    return 0;
}

static void dog_spawn(Enemy *e)
{
    // start state by spawn variant (init 0x801000f4, table 0x8010527c)
    static const uint8_t start[10] = { DOG_IDLE, DOG_CIRCLE, DOG_HUNT, 4, 10, DOG_FEED, DOG_THROUGH, DOG_FENCE, DOG_REAR, DOG_IDLE };
    int v = e->flags & EF_VARIANT;
    e->hp = (easy() ? dog_hp_easy : dog_hp)[rnd() & 15] + (rnd() & 3);
    e->floor_y = e->y;
    e->dg_zone = -1;
    new_state(e, v < 10 ? start[v] : DOG_IDLE);
    if (e->state == 4 || e->state == 10) // asleep (variants 3 and 4): none on the disc
        e->state = DOG_IDLE;
    if (v == 2 || v == 6)
        dog_anim(e, D_RUN, rnd() & 15);
    else if (v == 7 || v == 8)
        dog_anim(e, D_SNIFF, 0);
    else
        dog_anim(e, D_WALK, rnd() & 0x3F);
    if (v == 7 || v == 8) { // behind the fence of room 21A
        e->dg_cage = 1;
        e->aggr = (rnd() & 3) + 1;
        e->sub2 = v == 7;
    }
}

// Drops from the part while e->dg_drool lasts, one a call (FUN_80104f04, table 0x801054d0): slaver
// (kind 6) or blood
static void dog_drips(Enemy *e, int part, int kind)
{
    static const struct { uint8_t sub; uint16_t fan, size; } fx[4] = {
        { 1, 0, 0x1000 }, { 0, 512, 0x800 }, { 1, 512, 0x800 }, { 2, 512, 0x800 } };
    if (!e->dg_drool)
        return;
    e->dg_drool--;
    if (part >= types[e->type].model.header->num_bones || (part < 16 && (e->hide_bones >> part & 1)))
        return;
    int32_t x, y, z;
    bone_point(e, part, NULL, &x, &y, &z);
    if (kind == 6) {
        game_enemy_effect(0, 0x15, x, y, z, 0x400 / 64, e->dir / 8);
        return;
    }
    int fan = fx[kind].fan;
    game_enemy_effect(kind ? 9 : 0, fx[kind].sub, x, y, z, fx[kind].size / 64,
                      e->dir / 8 + (fan ? (rnd() & (fan * 2 - 1)) - fan : 0));
}

// now and then it slavers for a while (states 0 to 2)
static void dog_slavers(Enemy *e)
{
    if (!e->dg_drool && !(rnd() & 0x3F))
        e->dg_drool = dog_pause[rnd() & 7];
    dog_drips(e, 4, 6);
}

// Leon is on another floor (FUN_801050c8): it gives up
static int dog_lost(Enemy *e, const EnemyTarget *p)
{
    if (same_floor(e, p))
        return 0;
    new_state(e, DOG_LOST);
    dog_alert = 0;
    return 1;
}

// by the room's zones to the one it picked (FUN_80046fb0 with a zone); 1 once it is in it
static int dog_to_zone(Enemy *e, const EnemyTarget *p)
{
    crow_goal(e, p, e->dg_zone);
    return e->dg_zone >= 0 && zone_at(e->x, e->z) == e->dg_zone;
}

static void dog_go(Enemy *e, int i, int16_t dir, int32_t dist) { e->blocked = !move_dir(e, i, dir, dist); }

// state 0: straight on at 30 a tick up to a wall, then (1 in 32: sniffs for 90 ticks) toward one of
// the room's zones, turning 16 a tick, until the way is free (0x801004cc). It wakes when Leon comes
// within 4000 on its floor, when it gets to the zone or another dog has leapt; at a shot it hunts.
static void dog_idle(Enemy *e, int i, const EnemyTarget *p, uint32_t d)
{
    int there = 0;
    switch (e->sub) {
    case 0:
        e->sub = 1;
        e->speed = 30;
        e->dg_cage = e->dg_safe = 0;
        break;
    case 1:
        dog_go(e, i, e->dir, e->speed);
        if (e->blocked) {
            e->sub = rnd() & 0x1F ? 3 : 2;
            e->dg_zone = (int8_t)crow_zone();
            if (e->sub == 2) {
                e->timer = 90;
                dog_anim(e, D_SNIFF, 0);
            }
        }
        break;
    case 2:
        if (--e->timer <= 0) {
            e->sub = 3;
            dog_anim(e, D_WALK, 0);
        }
        break;
    case 3:
        there = dog_to_zone(e, p);
        if (e->dg_zone >= 0)
            e->dir = (e->dir + turn_delta(e, e->cr_gx, e->cr_gz, 16)) & 32767;
        else // a room without zones
            e->dir = (e->dir + 16 * 8) & 32767;
        dog_go(e, i, e->dir, e->speed);
        if (!e->blocked)
            e->sub = 1;
        break;
    }
    anim_step(e, NULL);
    dog_slavers(e);
    if (!same_floor(e, p))
        return;
    int near = d < 4000 || there || dog_alert;
    if (near || (p->noise & NOISE_SHOT)) {
        if (e->sub == 2)
            dog_anim(e, D_WALK, 0);
        new_state(e, near ? DOG_CIRCLE : DOG_HUNT);
    }
}

// state 1: walks at a point up to 1024 beside Leon, turning 16 a tick. Within
// 3000 its aggression rises by 1 a tick (21 while he runs); with him straight
// ahead (+-11 degrees) and more than 600 away it jumps. Above 64, at a shot or
// when another dog attacked: hunts.
static void dog_circle(Enemy *e, int i, const EnemyTarget *p, uint32_t d)
{
    if (e->sub == 0) {
        e->sub = 1;
        e->speed = 30;
        e->aggr = 0;
        e->dg_cage = e->dg_safe = 0;
        e->circ_x = dog_offset[rnd() & 7];
        e->circ_z = dog_offset[rnd() & 7];
    }
    int32_t gx = e->has_goal ? e->goal_x : p->x + e->circ_x, gz = e->has_goal ? e->goal_z : p->z + e->circ_z;
    e->dir = (e->dir + turn_delta(e, gx, gz, 16)) & 32767;
    dog_go(e, i, e->dir, e->speed);
    int ahead = in_cone(e, p->x, p->z, 0x80);
    if (d < 3000) {
        e->aggr += (p->noise & NOISE_RUN) ? 21 : 1;
        if (ahead && d > 600)
            new_state(e, DOG_ATTACK);
    } else {
        if (e->aggr)
            e->aggr--;
        if (ahead && (p->noise & NOISE_RUN))
            e->aggr += 20;
    }
    if (e->aggr > 64 || (p->noise & NOISE_SHOT) || dog_alert) {
        new_state(e, DOG_HUNT);
        e->aggr = 0;
    }
    anim_step(e, NULL);
    dog_slavers(e);
    dog_lost(e, p);
}

// Can it jump at Leon now (FUN_80104b6c)? 1 yes; -1 he is not ahead
// (+-22.5 degrees); -2 he is dead, or down to 20 HP and looking away (it would rather have his
// throat, until it has missed too often); -4 he is ahead but cannot be bitten now
// (held, hurt); 0 too far or on another floor.
static int dog_can_attack(const Enemy *e, const EnemyTarget *p, uint32_t d)
{
    if (p->dead)
        return -2;
    if (d >= 4000 || !same_floor(e, p))
        return 0;
    if (!in_cone(e, p->x, p->z, 0x100))
        return -1;
    if (!p->can_grab)
        return -4;
    int behind = ((p->dir - e->dir + 8192) & 32767) < 16384; // FUN_800152b0
    return p->hp > 20 || !behind || e->misses >= 600 ? 1 : -2;
}

// state 2: runs at Leon, faster up to 240 a tick, turning up to 96 a tick (32 to 64 with a second
// dog in the room). Every tick he is not ahead counts 10; past 450 it slows down, turns round
// (180 degrees, drifting on) and runs again (sub 2, 0x80100dd0).
static void dog_hunt(Enemy *e, int i, const EnemyTarget *p, uint32_t d)
{
    static const uint8_t pack[8] = { 0x20, 0x40, 0x30, 0x40, 0x20, 0x40, 0x30, 0x40 }; // 0x801052fc
    int32_t gx = e->has_goal ? e->goal_x : p->x, gz = e->has_goal ? e->goal_z : p->z;
    int delta = 0;
    switch (e->sub) {
    case 0:
        dog_anim(e, D_RUN, 0);
        e->sub = 1;
        e->turn_rate = 0x60;
        e->dg_cage = e->dg_safe = e->dg_nobite = 0;
        for (int k = 0; k < MAX_ENEMIES; k++)
            if (k != i && enemies[k].active && is_dog(&enemies[k])) {
                e->turn_rate = pack[rnd() & 7];
                break;
            }
        break;
    case 1: {
        dog_speed_up(e, 40, 240);
        if (e->cooldown) {
            if (!--e->cooldown || e->blocked)
                e->cooldown = 0;
        } else {
            delta = turn_delta(e, gx, gz, e->turn_rate);
            if (!delta && e->dg_stuck > 15)
                delta = e->turn_rate * 8;
        }
        e->dir = (e->dir + delta) & 32767;
        dog_go(e, i, e->dir, e->speed);
        dog_run_anim(e, delta);
        int r = dog_can_attack(e, p, d), round = r == -4;
        if (r == 1 || r == -2) {
            if (r < 0)
                e->misses += 10;
            new_state(e, r == 1 ? DOG_ATTACK : DOG_STRAY);
            break;
        }
        if (r < 0)
            e->misses += 10;
        if (e->misses > 450) {
            if (p->hp > 20)
                e->misses = 0;
            round = 1;
        }
        if (round) {
            e->sub = 2;
            e->timer2 = 1; // slowing down
            e->turned = 0;
        }
        break;
    }
    case 2: // U-turn
        delta = turn_delta(e, gx, gz, 0x60);
        dog_go(e, i, (e->dir - e->turned) & 32767, e->speed); // drifts on
        dog_run_anim(e, delta);
        if (e->timer2 == 1) {
            dog_slow_down(e, 6, 10);
            if (e->speed < 11)
                e->timer2 = 2;
        } else {
            dog_speed_up(e, 6, 240);
        }
        e->turned += delta;
        e->dir = (e->dir + delta) & 32767;
        if (abs(e->turned) > 0x7FF * 8 || delta == 0)
            e->sub = 1;
        break;
    }
    anim_step(e, NULL);
    dog_lost(e, p);
}

// The bite (FUN_80104c84): Leon within 1000 of its head (700 when he is down
// to 20 HP or less) on its floor, while it rises. 1 bit, 2 has him by the throat
static int dog_bites_at(Enemy *e, const EnemyTarget *p, int for_her)
{
    int32_t hx, hy, hz;
    if (e->dg_nobite || e->dg_bite)
        return e->dg_nobite ? 0 : e->dg_bite;
    bone_point(e, 4, NULL, &hx, &hy, &hz);
    float dx = (float)(p->x - hx), dz = (float)(p->z - hz);
    int range = p->hp > 20 ? 1000 : 700;
    if (!p->can_grab || !same_floor(e, p) || dx * dx + dz * dz >= (float)range * range)
        return 0;
    e->misses = 0;
    e->dg_bite = 1;
    game_blood(0, p->x, p->y - 1400, p->z, e->dir, 20, p->y);
    if (p->partner) { // 0x80104d68, then thrown (0x80105050); killed she just falls
        partner_bitten(e, DOG_BITE);
        return 1;
    }
    int behind = ((p->dir - e->dir + 8192) & 32767) < 16384; // FUN_800152b0
    int r = game_player_damage(DOG_BITE);
    if (r != 2) {
        game_player_hurt(behind ? 2 : 1);
    } else if (behind || for_her || types[e->type].num_sets <= SET_PLAYER) {
        game_player_killed();
    } else {
        game_player_grabbed(1);
        e->speed = 0;
        e->dg_safe = 1;
        e->dg_bite = 2;
    }
    return e->dg_bite;
}

// Leon first, then the partner, whoever it goes for (0x80104c84); its throat scene only when it goes
// for him (obj+0x227)
static int dog_bites(Enemy *e, const EnemyTarget *p)
{
    EnemyTarget her;
    int r = dog_bites_at(e, &leon_now, p->partner);
    return r || !partner_target(&her) ? r : dog_bites_at(e, &her, p->partner);
}

// crouches for the leap (FUN_80101304)
static void dog_crouch(Enemy *e, int up)
{
    e->timer = 8;
    e->speed = 65;
    e->vspeed = -up;
    e->dg_bite = e->dg_drool = 0;
    dog_anim(e, D_JUMP, 0);
}

// ... for 8 ticks moving 65 a tick, then it is off: 280 forward; 1 then
static int dog_springs(Enemy *e, int i)
{
    dog_go(e, i, e->dir, e->speed);
    anim_step(e, NULL);
    if (--e->timer)
        return 0;
    e->sub = 1;
    e->sub2 = 0;
    e->speed = 280;
    e->airborne = 1;
    sound_at(e, SND_DOG_JUMP);
    return 1;
}

// in the air (FUN_801013ec): 1 bit, 2 at his throat, -1 past the top of the leap, 0 rises
static int dog_flies(Enemy *e, int i, const EnemyTarget *p)
{
    dog_go(e, i, e->dir, e->speed);
    e->y += e->vspeed;
    e->vspeed += DOG_GRAVITY;
    int bit = dog_bites(e, p);
    if (e->vspeed >= 0 && bit != 1)
        return -1;
    anim_step(e, NULL);
    return bit;
}

static void dog_comes_down(Enemy *e) // past the top without a bite
{
    e->sub = 2;
    e->sub2 = 0;
    dog_anim(e, D_LAND, 0);
}

// comes down, runs on (FUN_801014d8); 1 when done
static int dog_lands(Enemy *e, int i)
{
    if (!e->sub2) {
        dog_go(e, i, e->dir, e->speed);
        if (dog_fall(e)) {
            e->sub2 = 1;
            sound_at(e, SND_DOG_LAND);
        }
        if (e->key != 8)
            anim_step(e, NULL);
        return 0;
    }
    dog_go(e, i, e->dir, e->speed);
    dog_slow_down(e, 64, 240);
    return anim_step(e, NULL);
}

// off Leon or the fence, back first (0x801015e8, 0x80102e50); 1 when done
static int dog_bounces(Enemy *e, int i, int turn, int most)
{
    int done = 0;
    if (!e->sub2) {
        dog_go(e, i, (e->dir + 16384) & 32767, e->speed);
        if (dog_fall(e)) {
            e->sub2 = 1;
            sound_at(e, SND_DOG_LAND);
        }
        if (e->key < 0x11)
            anim_step(e, NULL);
        else
            e->speed = 0;
    } else {
        done = anim_step(e, NULL);
    }
    if (e->turned < most) {
        e->dir = (e->dir + turn * 8) & 32767;
        e->turned += turn;
    }
    return done;
}

// state 3: crouches, then leaps (280 forward, 280 up, gravity 40); bites on the way up. Missed: it
// comes down running and hunts again. Bit: bounces off backward, turning round, and pauses
// before the next run.
static void dog_attack(Enemy *e, int i, const EnemyTarget *p)
{
    switch (e->sub) {
    case 0: // 0x801011d0
        if (!e->sub2) {
            e->sub2 = 1;
            dog_crouch(e, 280);
        }
        if (dog_springs(e, i)) {
            e->dg_leap = 1;
            dog_alert = 1;
        }
        break;
    case 1: { // 0x80101348
        int r = dog_flies(e, i, p);
        if (r == 1) {
            e->sub = 3;
            e->sub2 = 0;
            e->turned = 0;
            e->speed >>= 2;
            e->dg_bite = e->dg_leap = 0;
            e->dg_drool = 4;
            dog_anim(e, D_BOUNCE, 0);
        } else if (r < 0 && e->dg_bite == 2) {
            e->dg_leap = 0;
            new_state(e, DOG_KILL);
        } else if (r < 0) {
            dog_comes_down(e);
            e->dg_leap = 0;
            e->misses += 20;
        }
        break;
    }
    case 2: // 0x80101498
        if (dog_lands(e, i)) {
            new_state(e, DOG_HUNT);
            e->cooldown = 0;
        }
        break;
    case 3:
        if (dog_bounces(e, i, 0x80, 0x800)) {
            new_state(e, DOG_HUNT);
            e->cooldown = dog_pause[rnd() & 7];
        }
        break;
    }
    dog_drips(e, 4, 0);
}

// state 5 (0x80101a78): back on its feet with Leon ahead it growls first
static void dog_howl(Enemy *e)
{
    if (!e->sub) {
        e->sub = 1;
        e->dg_drool = 32;
        dog_anim(e, D_GROWL, 0);
    }
    if (anim_step(e, NULL)) {
        if (e->sub == 2) {
            new_state(e, DOG_HUNT);
        } else {
            e->sub = 2;
            dog_anim(e, D_BARK, 0);
            sound_at(e, SND_DOG_BARK);
        }
    }
    dog_drips(e, 4, 6);
}

// state 6 (0x80101b40): ... or it hops back, turning to him
static void dog_hop_back(Enemy *e, int i, const EnemyTarget *p)
{
    if (!e->sub) {
        e->sub = 1;
        e->speed = 50;
        dog_anim(e, D_HOP, 0);
    }
    if (e->key < 15) {
        if (e->key > 7)
            dog_slow_down(e, 32, 30);
        dog_go(e, i, (e->dir + 16384) & 32767, e->speed);
        e->dir = (e->dir + turn_delta(e, p->x, p->z, 0x40)) & 32767;
    }
    if (anim_step(e, NULL))
        new_state(e, DOG_HUNT);
}

// state 8 (0x801020e4): runs off to one of the room's zones for 40 to 60 ticks
static void dog_stray(Enemy *e, int i, const EnemyTarget *p)
{
    if (!e->sub) {
        e->sub = 1;
        e->dg_zone = (int8_t)crow_zone();
        e->timer = dog_rest[rnd() & 7] + 30;
        e->misses += 300;
    }
    int delta = 0;
    if (e->dg_zone >= 0) {
        dog_to_zone(e, p);
        delta = turn_delta(e, e->cr_gx, e->cr_gz, e->turn_rate);
    }
    e->dir = (e->dir + delta) & 32767;
    dog_go(e, i, e->dir, e->speed);
    dog_run_anim(e, delta);
    if (--e->timer <= 0) {
        new_state(e, DOG_HUNT);
        e->cooldown = 0;
    }
    anim_step(e, NULL);
    dog_lost(e, p);
}

// state 9 (0x80102214): stands for 60 ticks, then walks about
static void dog_gives_up(Enemy *e)
{
    if (!e->sub) {
        e->sub = 1;
        e->timer = 60;
        dog_anim(e, D_SNIFF, 0);
    }
    if (--e->timer <= 0) {
        new_state(e, DOG_IDLE);
        dog_anim(e, D_WALK, 0);
    }
    anim_step(e, NULL);
}

// state 11 (0x80102328): another dog has Leon: it walks up and looks on
static void dog_watch(Enemy *e, int i, const EnemyTarget *p, uint32_t d)
{
    if (!e->sub) {
        e->sub = 1;
        e->speed = 30;
        dog_anim(e, D_WALK, rnd() & 0x3F);
    }
    if (e->sub == 1) {
        int32_t gx = e->has_goal ? e->goal_x : p->x, gz = e->has_goal ? e->goal_z : p->z;
        e->dir = (e->dir + turn_delta(e, gx, gz, 16)) & 32767;
        dog_go(e, i, e->dir, e->speed);
        if (d < 2500 && in_cone(e, p->x, p->z, 0x100)) {
            e->sub = 2;
            dog_anim(e, D_SNIFF, 0);
        }
    }
    anim_step(e, NULL);
}

// state 12 (0x801024e0): eats
static void dog_feed(Enemy *e, int i)
{
    int32_t fwd;
    if (!e->sub) {
        e->sub = 1;
        dog_anim(e, D_EAT, rnd() & 0x3F);
    }
    if (e->key == 1 || e->key == 11 || e->key == 33 || e->key == 57) { // EDD flags 0x10000 / 0x20000
        e->dg_drool = 1;
        dog_drips(e, 4, 0);
        if (e->key == 57 && !(rnd() & 3)) {
            e->dg_drool = 1;
            dog_drips(e, 4, (rnd() & 1) + 1);
        }
    }
    anim_step(e, &fwd);
    move_dir(e, i, e->dir, fwd);
}

// state 13 (0x80102744), behind the fence of room 21A: a few turns of standing about, then it runs,
// turning 127 a tick for 10 to 30 ticks and on until it looks at the fence (-x). Seven times in 16
// it leaps at it (state 15), else it runs up to it and stands about again
static void dog_fence(Enemy *e, int i)
{
    static const uint8_t moves[8] = { 0x0B, 0x1A, 0x0B, 0x1A, 0x1A, 0x1A, 0x0B, 0x1A }; // 0x80105330
    int32_t fwd;
    if (!e->sub) { // 0x80102798
        if (!e->sub2) {
            e->sub2 = 1;
            e->aggr = (rnd() & 3) + 1;
            dog_anim(e, moves[rnd() & 7], 0);
        }
        int own = e->anim == types[e->type].set_start[SET_GAIT] + 0x0B ? e->speed : 0;
        int done = anim_step(e, &fwd);
        move_dir(e, i, e->dir, fwd + own);
        if (done && --e->aggr <= 0) {
            e->sub = 1;
            e->sub2 = 0;
        } else if (done) {
            dog_anim(e, moves[rnd() & 7], 0);
        }
        return;
    }
    if (!e->sub2) { // 0x801028fc
        e->sub2 = 1;
        e->speed = 240;
        e->timer = dog_rest[rnd() & 7];
        e->turned = rnd() & 1 ? 127 : -127;
        dog_anim(e, D_RUN, 0);
    }
    if (e->sub2 < 3)
        e->dir = (e->dir + e->turned * 8) & 32767;
    if (e->sub2 == 1 && --e->timer <= 0) {
        e->sub2 = 2;
    } else if (e->sub2 == 2 && e->dir / 8 >= 0x780 && e->dir / 8 <= 0x880) {
        if (0x1B68 >> (rnd() & 15) & 1) {
            new_state(e, DOG_REAR);
            e->sub2 = 1;
            return;
        }
        e->sub2 = 3;
        e->turned = 0;
    }
    dog_go(e, i, e->dir, e->speed);
    dog_run_anim(e, e->turned);
    anim_step(e, NULL);
    if (e->sub2 == 3 && e->blocked)
        e->sub = e->sub2 = 0;
}

// State 14 (0x80102ac0): through the hole in the fence, then it hunts. State 15 (0x80102cec): leaps
// at the fence; the room's script shakes it when member 0x17 says so. Both wait for sub2 = 1
// (member 5), which the script sets.
static void dog_at_fence(Enemy *e, int i, const EnemyTarget *p)
{
    int rear = e->state == DOG_REAR;
    switch (e->sub) {
    case 0: // 0x80102b10
        if (!e->sub2) {
            e->airborne = 0;
            e->dg_safe = 1;
            break;
        }
        if (e->sub2 == 1) {
            e->sub2 = 2;
            dog_crouch(e, 320);
        }
        dog_springs(e, i);
        break;
    case 1: { // 0x80102c2c, 0x80102d3c
        e->dg_nobite = 1;
        int r = dog_flies(e, i, p);
        if (r < 0)
            dog_comes_down(e);
        if (rear && e->blocked) {
            e->sub = 3;
            e->sub2 = 0;
            e->turned = 0;
            e->trigger = 1;
            e->speed = -(e->speed >> 1);
            dog_anim(e, D_BOUNCE, 0);
        }
        break;
    }
    case 2: // 0x80102ca0, 0x80102e08
        if (!dog_lands(e, i))
            break;
        e->dg_safe = 0;
        new_state(e, rear ? DOG_FENCE : DOG_HUNT);
        e->sub = rear;
        e->cooldown = 0;
        break;
    case 3: // 0x80102e50
        if (dog_bounces(e, i, 0x100, 0x400)) {
            e->dg_safe = 0;
            new_state(e, DOG_FENCE);
            e->sub = 1;
        }
        break;
    }
}

// Shot (0x801031d8): thrown back along Leon's facing plus a bit to a side (240 a tick, 10 less
// every tick; half its speed and falling first when hit in the air), lies, gets up
// and growls or hops back. Hit again on the ground it lies down anew and is up at once after that.
static void dog_thrown_start(Enemy *e)
{
    e->state = e->hp < 0 ? ST_DYING : DOG_HURT;
    e->sub = e->airborne ? 1 : 2;
    e->sub2 = 0;
    e->speed = e->airborne ? e->speed >> 1 : 240;
    e->dg_still = 0;
    e->dg_stage = 1;
    dog_anim(e, D_THROWN, 0);
    e->dg_drool = 1;
    dog_drips(e, 0, 0);
}

// parts 2-4 and 7-10 (0x801042d4, table 0x801054a4) are torn off: they burst (bits 0x4a)
static void dog_torn(Enemy *e)
{
    for (int k = 0; k < 16; k++)
        if (0x079C >> k & 1)
            burst_part(e, k, -150, 10, 800, -100, 4096, 0x101040);
    e->hide_bones |= 0x079C;
    e->dg_drool = 18;
    e->dg_torn = 1;
    sound_at(e, SND_TEAR);
}

// near: the weapon's near distance (obj+0x1d2 < 3)
static void dog_shot(Enemy *e, const EnemyTarget *p, int16_t player_dir, int weapon, int near)
{
    int stage = e->dg_stage, fire = weapon == 10 || weapon == 16;
    e->push_dir = (player_dir + dog_throw[rnd() & 7] * 8) & 32767;
    if (e->hp < 0) { // routine 3, by the weapon (0x8010543c)
        int leaping = e->airborne && e->dg_leap;
        dog_thrown_start(e);
        if ((stage & 0x3F) == 2) // it lay already
            e->speed = 0;
        if (weapon == 5 || weapon == 6 || weapon == 17 || (weapon == 9 && near)) { // 0x80104528
            dog_torn(e);
        } else if ((weapon == 7 || weapon == 8) && near && leaping && (rnd() & 5)) { // 0x801041c8
            dog_torn(e); // what is left of it flies on into Leon
            e->speed = 280;
            e->sub = 4;
            if (!p->partner && !p->dead && p->can_grab)
                game_player_hurt(((p->dir - e->dir + 8192) & 32767) < 16384 ? 2 : 1);
        } else {
            sound_at(e, SND_DOG_DIE);
        }
        if (fire && (near || weapon == 16)) // 0x80104608
            e->charred = 1;
        for (int k = 0; fire && k < 6; k++) {
            int32_t x, y, z;
            bone_point(e, rnd() & 15, NULL, &x, &y, &z);
            game_enemy_effect(5, 3, x, y, z, 0x1000 / 64, e->dir / 8);
        }
        return;
    }
    // hits that throw it up (0x80103ec4)
    if ((weapon == 4 || weapon == 15 || weapon == 18) && !e->airborne && !stage) {
        e->airborne = 1;
        e->vspeed = -140;
        e->speed = 240;
    }
    sound_at(e, SND_DOG_HIT);
    if (!stage || e->dg_cage) {
        dog_thrown_start(e);
    } else { // 0x801037e4
        e->dg_stage |= 0x80;
        e->dg_drool = 1;
        dog_drips(e, 0, 0);
        if ((stage & 0x7F) == 1) {
            e->sub = e->airborne ? 1 : 2;
            e->sub2 = 0;
        } else {
            e->sub = 3;
            e->sub2 = 1;
            if (!(stage & 0x40))
                dog_anim(e, D_DOWN, 0);
            e->dg_stage |= 0x40;
            e->dg_still = 1;
        }
    }
    if (fire)
        e->dg_safe = 1;
}

static void dog_thrown(Enemy *e, int i, const EnemyTarget *p, uint32_t d)
{
    int dead = e->state == ST_DYING;
    switch (e->sub) {
    case 1: // falls (0x8010335c)
        dog_go(e, i, e->push_dir, e->speed);
        if (dog_fall(e)) {
            int feet = (0x404 >> (rnd() & 15) & 1) && !(e->dg_stage & 0x80) && !dead && !e->dg_cage;
            sound_at(e, feet ? SND_DOG_LAND : SND_DOG_LAND_HARD);
            e->sub = feet ? 3 : 2;
            e->sub2 = 0;
            e->dg_still = 1;
        }
        if (e->key != 3)
            anim_step(e, NULL);
        break;
    case 2: // slides, lies, gets up (0x8010347c; dead 0x80104094)
        if (!e->dg_still) {
            dog_go(e, i, e->push_dir, e->speed);
            dog_slow_down(e, 10, 0);
        }
        if (!anim_step(e, NULL))
            break;
        if (!e->sub2) {
            e->sub2 = 1;
            e->dg_stage = (e->dg_stage & 0xC0) | 2;
            dog_anim(e, D_DOWN, 0);
        } else if (dead) {
            e->state = ST_DEAD;
        } else if (e->sub2 == 1) {
            e->sub2 = 2;
            dog_anim(e, D_GET_UP, 0);
        } else {
            e->dg_stage = 0;
            e->dg_safe = 0;
            new_state(e, e->dg_cage ? DOG_FENCE : in_cone(e, p->x, p->z, 0x200) ? DOG_HOWL : DOG_BACK);
            if (e->dg_cage)
                e->sub = 1;
        }
        break;
    case 3: // on its feet again (0x80103600)
        if (!e->sub2) {
            e->sub2 = 1;
            e->dg_safe = 0;
            dog_anim(e, D_BOUNCE, 15);
        }
        if (anim_step(e, NULL)) {
            e->dg_stage = 0;
            new_state(e, DOG_HUNT);
        }
        break;
    case 4: // shot to pieces in its leap (0x80104378)
        if (e->airborne) {
            if (!e->sub2 && d < 1400) {
                e->speed = 0;
                e->sub2 = 1;
            }
            dog_go(e, i, e->dir, e->speed);
            if (dog_fall(e))
                e->sub2 = 0;
            if (e->key != 3)
                anim_step(e, NULL);
        } else {
            dog_go(e, i, e->dir, e->speed);
            if (anim_step(e, NULL)) {
                if (e->sub2)
                    e->state = ST_DEAD;
                e->sub2 = 1;
                e->speed = 0;
                dog_anim(e, D_DOWN, 0);
            }
        }
        break;
    }
    if (e->dg_torn && e->state != ST_DEAD) {
        dog_drips(e, 1, 0);
        dog_drips(e, 1, (rnd() & 1) + 1);
    }
}

// Paws on the floor: the EDD flag 0x40000 of these keyframes plays sound 8
// (em20 entry 0x80100460): walk, run (straight / turning), anim 9, the leap
static const uint8_t dog_steps[][3] = {
    { D_WALK, 5, 39 }, { D_RUN, 1, 15 }, { D_RUN_LEFT, 1, 15 }, { D_RUN_RIGHT, 1, 15 }, { 9, 11, 22 }, { D_JUMP, 2, 2 },
};
#define SND_DOG_STEP 8

static void dog_step_sound(const Enemy *e, int anim, int key)
{
    // and the frames with a sound of their own (flag 0x8000000, FUN_800159c8): its throat scene,
    // eating, about behind the fence
    static const uint8_t voices[][3] = { { 0x17, 45, 5 }, { 0x18, 24, 2 }, { D_EAT, 1, 6 }, { D_EAT, 33, 6 },
        { 0x0B, 6, 0 }, { 0x0B, 35, 0 }, { 0x0B, 48, 0 }, { 0x1A, 15, 12 }, { 0x1A, 28, 0 } };
    int n = anim - types[e->type].set_start[SET_GAIT];
    for (unsigned k = 0; k < sizeof(voices) / sizeof(voices[0]); k++)
        if (voices[k][0] == n && voices[k][1] == key)
            sound_at(e, voices[k][2]);
    for (unsigned k = 0; k < sizeof(dog_steps) / sizeof(dog_steps[0]); k++)
        if (dog_steps[k][0] == n && (key == dog_steps[k][1] || key == dog_steps[k][2])) {
            sound_at(e, SND_DOG_STEP);
            return;
        }
}

// It brings Leon down from the front: both moves go from one point (move 0 of the third set for
// him, 0x17 for it). It stays at his throat for 12 frames, then they fall
static void dog_kill(Enemy *e, int i)
{
    if (e->sub == 0) {
        dog_anim(e, 0x17, 0);
        anchor_set(e);
        e->sub = 1;
        e->timer = 12;
        e->vspeed = 0;
        e->prey = 1;
        credit_kill(e, 12);
    } else if (e->sub == 1) {
        int done = anim_step(e, NULL);
        anchor_follow(e);
        if (done) {
            dog_anim(e, 0x18, 0);
            e->sub = 2;
        } else if (e->key == 98) {
            e->dg_drool = 18;
        }
        e->prey++;
    } else {
        int32_t fwd;
        int done = anim_step(e, &fwd);
        move_dir(e, i, e->dir, fwd);
        if (done && e->sub == 2) {
            dog_anim(e, 0x19, 0);
            e->sub = 3;
        } else if (done && ++e->sub == 5) {
            new_state(e, DOG_FEED);
        }
    }
    dog_drips(e, 4, 0);
    if (e->timer) {
        if (!--e->timer)
            dog_feast = 1;
    } else if (e->airborne && dog_fall(e))
        e->vspeed = 0;
    if (e->sub == 1 || e->prey)
        victim_pose(e, 0, e->prey - 1, (e->dir + 16384) & 32767);
}

static void dog_tick(Enemy *e, int i, const EnemyTarget *p, uint32_t d)
{
    int anim = e->anim, key = e->key;
    int32_t x = e->x, z = e->z;
    dog_step_sound(e, anim, key);
    switch (e->state) {
    case DOG_IDLE: dog_idle(e, i, p, d); break;
    case DOG_CIRCLE: dog_circle(e, i, p, d); break;
    case DOG_HUNT: dog_hunt(e, i, p, d); break;
    case DOG_ATTACK: dog_attack(e, i, p); break;
    case DOG_HOWL: dog_howl(e); break;
    case DOG_BACK: dog_hop_back(e, i, p); break;
    case DOG_KILL: dog_kill(e, i); break;
    case DOG_STRAY: dog_stray(e, i, p); break;
    case DOG_LOST: dog_gives_up(e); break;
    case DOG_WATCH: dog_watch(e, i, p, d); break;
    case DOG_FEED: dog_feed(e, i); break;
    case DOG_FENCE: dog_fence(e, i); break;
    case DOG_THROUGH:
    case DOG_REAR: dog_at_fence(e, i, p); break;
    case DOG_HURT:
    case ST_DYING: dog_thrown(e, i, p, d); break;
    default: anim_step(e, NULL); break;
    }
    if (dog_feast && e->state <= DOG_HUNT) // 0x80105108
        new_state(e, DOG_WATCH);
    // 16 ticks on the spot and the run turns anyway (obj+0x230)
    e->dg_stuck = e->x != x || e->z != z ? 0 : e->dg_stuck < 255 ? e->dg_stuck + 1 : 255;
}

static void dog_reset(void) { dog_alert = dog_feast = 0; }

static void dog_turn(Enemy *e, int i, const EnemyTarget *p, uint32_t d) // it goes for the partner, too
{
    EnemyTarget her;
    const EnemyTarget *t = enemy_target(i, p, &d, &her, 1);
    dog_tick(e, i, t, d);
}

static void dog_struck(Enemy *e, int i, const Hit *h)
{
    e->hp -= h->damage;
    game_blood(0, e->x, e->y - 700, e->z, h->dir, 20, e->floor_y);
    if (h->weapon >= 5 && h->weapon <= 8 && h->box < 2)
        game_blood(0, e->x, e->y - 600, e->z, h->dir + 0x800, 30, e->floor_y);
    dog_shot(e, &leon_now, h->dir, h->weapon, h->box == 0);
}

static int dog_spared(const Enemy *e) { return e->dg_safe; }

static int dog_step_bodies(const Enemy *e, const Body **list) // a radius of 0 still keeps the others'
{
    (void)e;
    static const Body body[] = { { -1, 500, 0 } };
    *list = body;
    return 1;
}

const EnemyKind dog_kind = {
    .reset = dog_reset,
    .spawn = dog_spawn,
    .tick = dog_turn,
    .struck = dog_struck,
    .spared = dog_spared,
    .blood_w = 8,
    .blood_h = 8,
    .step_bodies = dog_step_bodies,
    .wall = 600,
};
