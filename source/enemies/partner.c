// re2ds - Ada or Sherry at Leon's side.
//
// The partner following Leon while flag 1:3 is set (0x800c77d4 & 0x10000000;
// room 304 sets it as Ada comes along): the people's routine 1 (0x8005bdac ->
// FUN_8005be50). Every tick she heads for a point by Leon (FUN_8005bb74, table
// 0x800a0674: 1000 from him at his facing +-1300, the nearer one; 800 at 1920,
// behind him, while enemies threaten; Leon himself when it lies outside the
// room's zones), by the zone paths like a zombie. States as obj+5: 0 stands
// (set 1 animation 2), 1 walks (0) from 3000 away, 2 runs (1) from 5000 back
// to walking under 3000, stopping under 300 to turn to Leon's facing (11; his
// back while she is behind him); 3 steps aside when he walks at her within
// 1000 or runs at her within 4000 (2000 while she walks): walks on turning
// 0x80 a tick away to the side she stands on of his facing until she faces
// his way; 4 turns to him when she has been bumping into things or close by
// him for 60 ticks; 12 turns to her way first; 5 shoots. Blocked for 60 ticks
// she turns about for 30 (running 15). See docs/enemy-others.md section 17.
#include <math.h>
#include <nds.h>
#include <stdint.h>
#include <stdlib.h>

#include "partner.h"
#include "aim.h"
#include "anim.h"
#include "enemy.h"
#include "game.h"
#include "grab.h"
#include "kinds.h"
#include "move.h"
#include "path.h"
#include "pose.h"
#include "script.h"
#include "state.h"
#include "voice.h"

uint8_t partner_poison;  // 0x800cc77f bit 0: a spider's spit hit her (0x8001fb68)

enum { PS_RAISE, PS_AIM, PS_FIRE, PS_LOWER }; // state 5's steps (obj+6, tables 0x800a09b8 / 0x800a09d0)
static const uint8_t pa_aim[3] = { 11, 15, 13 }, pa_fire[3] = { 10, 14, 12 }; // straight / down / up (0x800115ec / 0x800115f8)
enum { PAIM_STRAIGHT, PAIM_DOWN, PAIM_UP };
static const uint16_t partner_damage[3] = { 16, 15, 14 }; // the zombies' row (every type has its own)
#define PARTNER_WEAPON 0x03 // 0x8005e228: row 2 of the enemy's table, the Browning's; its values are the VP70's
// the point by Leon per kind (obj+0x21c & 3) and the kind per mode (0x800a06b8)
static const int16_t follow_points[3][3] = { { 1000, 1300, -1300 }, { 0, 0, 0 }, { 800, 1920, 1920 } };
static const uint8_t mode_kind[11] = { 0, 0, 0, 2, 2, 0, 0, 2, 2, 2, 2 };
// ... Sherry's (0x800a0a1c)
static const int16_t girl_points[3][3] = { { 700, 1100, -1100 }, { 0, 0, 0 }, { 600, 2176, 1920 } };
static const uint8_t girl_kind[11] = { 0, 2, 2, 0, 0, 2, 2, 0, 0, 2, 2 };

// the three nearest enemies she sees (FUN_80060d18, every tick): alive, not
// held by a script, not lying as if dead, in sight from her head
int seen[3], seen_n;
uint32_t seen_d[3];

static void partner_look(const Enemy *e)
{
    seen_n = 0;
    for (int j = 0; j < MAX_ENEMIES; j++) {
        const Enemy *o = &enemies[j];
        if (o == e || !alive(o) || o->hp < 0 || (o->flags & EF_HOLD) || o->plc.active)
            continue;
        if (game_sight_blocked(e->x, e->y + EYE_ENEMY, e->z, o->x, o->y + EYE_ENEMY, o->z))
            continue;
        float dx = (float)(o->x - e->x), dz = (float)(o->z - e->z);
        uint32_t dd = (uint32_t)sqrtf(dx * dx + dz * dz);
        int k = seen_n < 3 ? seen_n++ : 3;
        while (k > 0 && seen_d[k - 1] > dd) {
            if (k < 3) {
                seen[k] = seen[k - 1];
                seen_d[k] = seen_d[k - 1];
            }
            k--;
        }
        if (k < 3) {
            seen[k] = j;
            seen_d[k] = dd;
        }
    }
}

// Leon faces the point (FUN_80014fb4(Leon, x, z, 0x400) == 0)
static int leon_cone(const EnemyTarget *p, int32_t x, int32_t z, int half)
{
    int a = (int)(atan2f((float)-(z - p->z), (float)(x - p->x)) * 32768.0f / 6.2831853f) & 32767;
    return abs(((a - p->dir + 16384) & 32767) - 16384) < half * 8;
}

// FUN_80061090(obj, 3000), every 16 ticks: 0 no enemy seen; seen but none
// within 3000: 2 / 4 Leon faces it or not, with more 6 / 8 / 10 he faces all
// / none / some; within 3000: 1 / 3 she faces it or not, with more 5 / 7 / 9
static int partner_mode(const Enemy *e, const EnemyTarget *p)
{
    unsigned low = 0, high = 0, near = 0;
    for (int k = 0; k < seen_n; k++) {
        const Enemy *o = &enemies[seen[k]];
        if (seen_d[k] < 3000) {
            high |= in_cone(e, o->x, o->z, 0x400) ? 0x10000 : 0x20000;
            near++;
        }
        low |= leon_cone(p, o->x, o->z, 0x400) ? 1 : 2;
    }
    if (!seen_n)
        return 0;
    if (!high)
        return seen_n < 2 ? low * 2 : low * 2 + 4;
    return near > 1 ? (high >> 15) + 3 : (high >> 15) - 1;
}

// her animations by health (fine / caution / danger): stand 0x800115d4, walk
// (also turning to Leon) 0x800115dc, run 0x800115e4, stepping aside 0x800115e8
static const uint8_t pa_stand[3] = { PA_STAND, 5, 8 }, pa_walk[3] = { PA_WALK, 3, 6 },
                     pa_run[3] = { PA_RUN, 4, 7 }, pa_aside[3] = { PA_WALK, 9, 9 };

// Sherry's steps standing (obj+6) and what she does there
enum { GS_IDLE = 1, GS_LOOK = 3, GS_DUCK, GS_DOWN, GS_UP };
#define PA_DUCK 6               // of set 0
#define PA_LOOK_LEFT 9          // of set 1, + 1: held; 11 the other side
#define PA_LOOK_RIGHT 11

// over 500 deep (obj+0x10c against the floor's obj+0x1c2)
static int in_deep_water(const Enemy *e)
{
    int32_t water = game_effect_water(e->x, e->z);
    return water && water < e->y - 500;
}

static void partner_enter(Enemy *e, int state)
{
    e->state = state;
    e->sub = 1;
    e->timer = 60;              // obj+0x158
    e->timer2 = 0;              // obj+0x16a
    if (state == PT_STAND) {    // 0x8005c950 step 0: HP x 4096 / 200 (her maximum, obj+0x162)
        int level = e->hp * 4096 / 200;
        e->follow_health = level < 800 ? 2 : level < 2000 || partner_poison ? 1 : 0;
    }
    int h = e->follow_health < 3 ? e->follow_health : 0;
    set_anim(e, SET_MAIN, state == PT_STAND ? pa_stand[h] : state == PT_RUN ? pa_run[h]
                        : state == PT_ASIDE || state == PT_TURN ? pa_aside[h] : pa_walk[h], 0);
    if (state == PT_TURN && is_girl(e))
        e->timer = 50;          // 0x800606bc
    if (state == PT_STAND && e->follow_afraid && !in_deep_water(e)) { // 0x8005fdd8 step 0
        e->sub = GS_DUCK;
        set_anim(e, SET_GAIT, PA_DUCK, 0);
    }
}

// 0x501: she raises the gun at the enemy (0x8005debc step 0)
static void partner_attack_on(Enemy *e, int target, int aim)
{
    e->state = PT_ATTACK;
    e->sub = PS_RAISE;
    e->follow_target = (int8_t)target;
    e->follow_aim = (uint8_t)aim;
    e->follow_armed = 1;
    set_anim(e, SET_MAIN, PA_RAISE, 0);
}

// The reactions go by the nearest one's class (0x800a0954 by type: 1 the
// spiders, 2 the small ones, 0 the rest; tables 0x800a0994 Leon fires,
// 0x800a09a0 standing, 0x800a09ac walking). The small spiders' do nothing.
static int react_class(void)
{
    int t = types[enemies[seen[0]].type].type;
    return t == TYPE_SPIDER ? 1 : t == TYPE_SPIDERLING ? 2 : 0;
}

// a spider's: by its height over her (dy = its y - hers, -Y up) within -4999
// .. 1999 she aims at it: up under -2000, down from -499 on, else straight
static int partner_spider_aim(const Enemy *e, const Enemy *o)
{
    int32_t dy = o->y - e->y;
    if (dy < -4999 || dy >= 2000)
        return -1;
    return dy < -2000 ? PAIM_UP : dy >= -499 ? PAIM_DOWN : PAIM_STRAIGHT;
}

// ... at enemy j, if it is alive and not held by its status 0x2000
static int react_spider_at(Enemy *e, int j, int held_too)
{
    const Enemy *o = &enemies[j];
    int aim = partner_spider_aim(e, o);
    if (o->hp < 0 || (!held_too && (o->flags & 0x2000)) || aim < 0)
        return 0;
    partner_attack_on(e, j, aim);
    return 1;
}

// Mode 10's pick when Leon fires (FUN_8006120c): of the ones she sees the
// last (the farthest) within +-0x400 of her facing, else the last of all.
// One down or held (status 0x2000; for a spider only down) gives way to
// FUN_80061318: the last other one she sees that does not hold Leon, else
// the one holding him. -1 none.
static int partner_pick(const Enemy *e, int held_counts)
{
    int ahead = -1, other = -1;
    for (int k = 0; k < seen_n; k++) {
        const Enemy *o = &enemies[seen[k]];
        if (in_cone(e, o->x, o->z, 0x400))
            ahead = seen[k];
        else
            other = seen[k];
    }
    int t = ahead >= 0 ? ahead : other;
    if (t < 0 || (enemies[t].hp >= 0 && !(held_counts && (enemies[t].flags & 0x2000))))
        return t;
    int alt = -1, holder = 0;
    for (int k = 0; k < seen_n; k++) {
        if (seen[k] == grab.enemy)
            holder = 1;
        else if (seen[k] != t)
            alt = seen[k];
    }
    return alt >= 0 ? alt : holder ? grab.enemy : -1;
}

// the zombies': standing she shoots the nearest standing one; one crawling
// she shoots down at, but a standing one within 3000 behind it comes first
// (0x8005c608). The spiders' (0x8005c7ec): the nearest, or the second within
// 2000.
static void react_stand(Enemy *e)
{
    int c = react_class();
    if (c) {
        if (c == 1 && !react_spider_at(e, seen[0], 0) && seen_n > 1 && seen_d[1] < 2000)
            react_spider_at(e, seen[1], 0);
        return;
    }
    const Enemy *o = &enemies[seen[0]];
    if (!on_ground(o)) {
        partner_attack_on(e, seen[0], 0);
        return;
    }
    if (is_crawler(o))
        partner_attack_on(e, seen[0], 1);
    if (seen_n > 1 && !on_ground(&enemies[seen[1]]) && seen_d[1] < 3000)
        partner_attack_on(e, seen[1], 0);
}

// ... when Leon fires (0x8005c4fc, modes 0 and the even ones; a spider's
// 0x8005c6e4: when the nearest is within 1500): the nearest, in mode 10 her
// pick (partner_pick)
static void react_fire(Enemy *e)
{
    int c = react_class();
    int t = e->follow_mode == 10 ? partner_pick(e, c == 0) : seen[0];
    if (t < 0 || c == 2)
        return;
    if (c == 1) {
        if (seen_d[0] < 1500)
            react_spider_at(e, t, 1);
        return;
    }
    const Enemy *o = &enemies[t];
    if (o->hp < 0)
        return;
    if (!on_ground(o))
        partner_attack_on(e, t, 0);
    else if (is_crawler(o))
        partner_attack_on(e, t, 1);
}

// ... walking (0x8005cd94): the nearest standing within 2500, or crawling
// (a spider's, 0x8005ce54: the nearest within 2500)
static void react_walk(Enemy *e)
{
    int c = react_class();
    if (c) {
        if (c == 1 && seen_d[0] < 2500)
            react_spider_at(e, seen[0], 0);
        return;
    }
    const Enemy *o = &enemies[seen[0]];
    if (!on_ground(o) && seen_d[0] < 2500)
        partner_attack_on(e, seen[0], 0);
    else if (is_crawler(o))
        partner_attack_on(e, seen[0], 1);
}

// the way from Leon to her
static int from_leon(const Enemy *e, const EnemyTarget *p)
{
    return (int)(atan2f((float)-(e->z - p->z), (float)(e->x - p->x)) * 32768.0f / 6.2831853f) & 32767;
}

// Leon does not face away from her (FUN_800152d0 == 0)
static int leon_faces(const Enemy *e, const EnemyTarget *p)
{
    return abs(((from_leon(e, p) - p->dir + 16384) & 32767) - 16384) <= 0x400 * 8;
}

// 0x8005da48 step 0: the side of Leon's facing she stands on (FUN_80014fb4)
static void partner_aside(Enemy *e, const EnemyTarget *p)
{
    partner_enter(e, PT_ASIDE);
    int rel = (from_leon(e, p) - p->dir) & 32767;
    e->follow_turn = rel > 16384 && rel < 32768 - 8 ? -1 : 1;
}

static void partner_point(Enemy *e, const EnemyTarget *p)
{
    const int16_t *pt = (is_girl(e) ? girl_points : follow_points)[e->follow_kind < 3 ? e->follow_kind : 0];
    int64_t best = INT64_MAX;
    for (int k = 0; k < 2; k++) {
        int16_t a = (int16_t)(p->dir + pt[1 + k] * 8);
        int32_t x = p->x + ((pt[0] * cosLerp(a)) >> 12), z = p->z - ((pt[0] * sinLerp(a)) >> 12);
        int64_t dx = x - e->x, dz = z - e->z;
        if (dx * dx + dz * dz < best) {
            best = dx * dx + dz * dz;
            e->follow_x = (int16_t)x;
            e->follow_z = (int16_t)z;
        }
    }
    if (zone_count && zone_at(e->follow_x, e->follow_z) < 0) {
        e->follow_x = (int16_t)p->x;
        e->follow_z = (int16_t)p->z;
    }
}

// State 5 (0x8005dddc / 0x8005de18): up (animation 9, turning to the enemy
// at 0xd8), aim (11 / 15 down) up to 30 ticks, fire (10 / 14) while her shots
// hit and it stands - or crawls, while it is near - down again (9 backwards
// from key 1), then 30 ticks before she raises it again.
static void partner_lower(Enemy *e)
{
    e->sub = PS_LOWER;
    set_anim(e, SET_MAIN, PA_RAISE, 0);
    int count = anim_model(e)->anims[e->anim].count;
    e->key = count > 1 ? count - 2 : 0;
}

static void partner_fire(Enemy *e)
{
    e->sub = PS_FIRE;
    set_anim(e, SET_MAIN, pa_fire[e->follow_aim], 0);
    int32_t x, y, z;
    static const int32_t muzzle[3] = { 138, 615, 8 }; // from the hand, part 11 (0x8005e228)
    if (e->pose_valid) {
        bone_point(e, 11, muzzle, &x, &y, &z);
    } else {
        x = e->x + ((600 * cosLerp(e->dir)) >> 12);
        y = e->y - 1400;
        z = e->z - ((600 * sinLerp(e->dir)) >> 12);
    }
    game_partner_shot(x, y, z);
    static const uint8_t aims[3] = { AIM_STRAIGHT, AIM_DOWN, AIM_UP };
    e->follow_armed = enemy_hit(e->x, e->y, e->z, e->dir, 0, PARTNER_WEAPON, partner_damage,
                                aims[e->follow_aim < 3 ? e->follow_aim : 0]) >= 0;
}

static void partner_attack(Enemy *e)
{
    const Enemy *t = e->follow_target >= 0 && e->follow_target < MAX_ENEMIES ? &enemies[e->follow_target] : NULL;
    if (e->follow_delay)
        e->follow_delay--;
    switch (e->sub) {
    case PS_RAISE:
        if (t)
            turn_toward(e, t->x, t->z, 0xd8);
        if (anim_step(e, NULL)) {
            e->sub = PS_AIM;
            e->timer = 0;
            e->follow_delay = 7;
        }
        break;
    case PS_AIM: // 0x8005e0c4 then 0x8005e154; the zombies' check 0x8005dfdc
        if (!e->follow_armed) {
            partner_lower(e);
            break;
        }
        if (!e->follow_aim || !e->follow_delay) {
            if (!t || !alive(t) || t->hp < 0 || t->hit_lock) {
                partner_lower(e);
                break;
            }
            if (!on_ground(t) || ((e->follow_mode & 1) && e->follow_aim)) {
                partner_fire(e);
                break;
            }
            partner_lower(e);
            break;
        }
        if (!e->timer) {
            set_anim(e, SET_MAIN, pa_aim[e->follow_aim], 0);
            e->timer = 30;
        }
        anim_step(e, NULL);
        if (--e->timer <= 0)
            partner_lower(e);
        break;
    case PS_FIRE: // 0x8005e228
        if (anim_step(e, NULL)) {
            e->sub = PS_AIM;
            e->timer = 0;
        }
        break;
    default: // 0x8005e44c
        if (e->key > 0) {
            e->key--;
        } else {
            partner_enter(e, PT_STAND);
            e->follow_cool = 30;
        }
        break;
    }
}

// The partner's health. 0x800cc780 keeps it while she is away (people's init
// 0x80059404 and splc_ret give it to her object as she follows Leon again); a
// new game starts it at 0 (BSS) and room 410's scd_op_89 sets 200, so before
// that a single bite kills her, as on the PS1.
static int16_t partner_hp_kept;
static uint8_t partner_dead;    // 0x800c77b4 & 0x04000000 from her death on (main.c: the death sequence)

void enemy_partner_hp_set(int hp, int poison)
{
    partner_hp_kept = (int16_t)hp;
    partner_poison = (uint8_t)poison;
    partner_dead = 0;
    Enemy *a = &enemies[PARTNER_SLOT];
    if (a->active && a->following)
        a->hp = (int16_t)hp;
}

int enemy_partner_hp(void) { return partner_hp_kept; }
int enemy_partner_poisoned(void) { return partner_poison; }
int enemy_partner_died(void) { return partner_dead; }
int enemy_partner_sherry(void) { return enemies[PARTNER_SLOT].active && is_girl(&enemies[PARTNER_SLOT]); }

// Sherry crouches somewhere, left behind: Claire does not go through a door without her (0x8004dcfc)
int enemy_partner_afraid(void)
{
    const Enemy *a = &enemies[PARTNER_SLOT];
    return a->active && a->following && a->follow_afraid && flag_get(FOLLOW_FLAG_ARRAY, FOLLOW_FLAG);
}

// FUN_8006139c (mode 0) and the bite's own reaction after it (the spiders'
// 0x80105e28, the dogs' 0x80105050): the damage comes off her HP and the kept
// HP; under 0 she dies (routine 3), else she is thrown (routine 2, state 2 +
// 1 when the enemy faces her way, FUN_800152b0). Nothing hits her again until
// she is up (obj+0x1d3 & 0x80). 2 = she died.
int partner_bitten(const Enemy *src, int damage)
{
    return partner_hit(damage, 0, 2 + (((enemies[PARTNER_SLOT].dir - src->dir + 8192) & 32767) < 16384));
}

// ... move: 0 / 1 staggers, 2 / 3 thrown back / forward; spare (mode 1): it leaves her 0 HP
int partner_hit(int damage, int spare, int move)
{
    Enemy *a = &enemies[PARTNER_SLOT];
    if (!a->active || !a->following || a->follow_safe)
        return 0;
    a->hp = (int16_t)(a->hp - damage);
    partner_hp_kept = (int16_t)(partner_hp_kept - damage);
    if (spare && a->hp < 0)
        a->hp = partner_hp_kept = 0;
    a->follow_safe = 1;
    a->sub = 0;
    if (a->hp < 0) {
        a->state = PT_DIE;
        return 2;
    }
    a->state = PT_HIT;
    a->follow_hit = (uint8_t)move;
    return 0;
}

int partner_distance(const Enemy *e)
{
    float dx = (float)(enemies[PARTNER_SLOT].x - e->x), dz = (float)(enemies[PARTNER_SLOT].z - e->z);
    return (int)sqrtf(dx * dx + dz * dz);
}

// The partner as a target; 0: she is not along, or nothing hits her now
int partner_target(EnemyTarget *her)
{
    const Enemy *a = &enemies[PARTNER_SLOT];
    if (!a->active || !a->following || a->follow_safe || a->state >= PT_DIE || !flag_get(FOLLOW_FLAG_ARRAY, FOLLOW_FLAG))
        return 0;
    *her = leon_now;
    her->x = a->x;
    her->y = a->y;
    her->z = a->z;
    her->dir = a->dir;
    her->hp = a->hp;
    her->pressed = her->dead = 0;
    her->can_grab = her->partner = 1;
    return 1;
}

// Routine 2 (0x80059b60 by state): 0-1 struck (set 0 animation 5), 2-3 thrown
// back / forward (3 / 4, 200 a tick while the animation blends in, 3 ticks),
// her sound 0; at the end she follows again from state 0. Routine 3
// (0x800609f0): falls dead (2), sound 3, the death bit; then 7, nothing.
void partner_hurt_tick(Enemy *e, int i)
{
    switch (e->state) {
    case PT_HIT:
        if (e->sub == 0) {
            e->sub = 1;
            if (e->follow_hit < 2) {
                set_anim(e, SET_GAIT, PA_STRUCK, 0);
                e->timer = 0;
            } else {
                set_anim(e, SET_GAIT, PA_THROWN + (e->follow_hit & 1), 0);
                e->speed = (e->follow_hit & 1) * 400 - 200;
                e->timer = 3;
            }
            sound_at(e, 0);
        }
        if (e->timer) {
            e->timer--;
            move_dir(e, i, e->dir, e->speed);
        }
        if (anim_step(e, NULL)) {
            e->follow_safe = 0;
            partner_enter(e, PT_STAND);
        }
        break;
    case PT_DIE:
        if (e->sub == 0) {
            e->sub = 1;
            set_anim(e, SET_GAIT, PA_DIE, 0);
            sound_at(e, 3);
            partner_dead = 1;
            seen_n = 0;
        }
        if (anim_step(e, NULL))
            e->state = PT_GONE;
        break;
    default: // routine 7: she lies there
        break;
    }
}

// The one a spider or a dog goes for: the partner while she follows Leon when
// it is the nearest enemy she sees (FUN_80060d18 marks it in obj+0x1f4's top
// bits) and nearer her than him (the spiders' 0x80105ea0 -> obj+0x237); a dog
// that is her nearest always, and her second when nearer her and she has 21
// HP or more (0x80105130 -> obj+0x227). Else Leon. d becomes the distance.
const EnemyTarget *enemy_target(int i, const EnemyTarget *p, uint32_t *d, EnemyTarget *buf, int dog)
{
    const Enemy *a = &enemies[PARTNER_SLOT];
    if (!a->active || !a->following || a->state >= PT_DIE || !flag_get(FOLLOW_FLAG_ARRAY, FOLLOW_FLAG))
        return p;
    int k = 0;
    while (k < seen_n && seen[k] != i)
        k++;
    if (k >= seen_n)
        return p;
    int nearer = seen_d[k] < *d;
    if (!(k == 0 && (dog || nearer)) && !(dog && k == 1 && nearer && a->hp >= 21))
        return p;
    *buf = *p;
    buf->x = a->x;
    buf->y = a->y;
    buf->z = a->z;
    buf->dir = a->dir;
    buf->pressed = 0;
    buf->can_grab = !a->follow_safe;
    buf->dead = 0;
    buf->hp = a->hp;
    buf->partner = 1;
    *d = seen_d[k];
    return buf;
}

// One step; deep water takes a third of it (0x8005d534). Did it run into something (obj+0x110 & 1)?
static void partner_step(Enemy *e, int i, int32_t fwd)
{
    if (in_deep_water(e))
        fwd -= fwd / 3;
    int32_t x0 = e->x, z0 = e->z;
    walk(e, i, fwd);
    e->follow_blocked = (uint8_t)(fwd > 8 && abs(e->x - x0) + abs(e->z - z0) < fwd / 2);
}

// Sherry (types 0x45 and, in Claire's jacket, 0x4f; 0x8005f3ec): the same looks, modes and moves, but one
// decision table for every mode (0x800a0a28) and no gun. The point by Claire is nearer (600 / 700).
//   0 stands (0x8005fbcc / 0x8005fdd8): walks once it is 1501 away; at the point (200) she turns her head
//     to her side (9 / 11, then 10 / 12 over and over) until it is over 400 away.
//   Left more than 8000 behind she is afraid (obj+0x21c & 0x2000): she crouches where she is (set 0
//     animation 6, not in deep water) until the point is within 3000 again. An enemy within 6000 she sees
//     drives her out: away from it, running when it is under 5000, till it is over 7000 off.
//   1 walks (0x80060014): runs from 2001 on; at 150: 11. 2 runs (0x800602cc) down to 1000.
//   11 to Claire's facing (0x8006065c), 12 as Ada's from 50 ticks (0x800606bc), 13, 3 and 4 Ada's.
static void girl_afraid(Enemy *e)
{
    e->follow_afraid = 1;
    e->follow_back = 0;
}

// Blocked for 60 ticks she turns about for 15, or along the way to an enemy within 3000 for 30, running
static int girl_blocked(Enemy *e, const Enemy *near)
{
    if (!e->follow_blocked) {
        if (!e->follow_back)
            e->follow_stuck = 0;
        return 0;
    }
    if (e->follow_back || ++e->follow_stuck <= 60)
        return 0;
    e->follow_stuck = 0;
    e->follow_back = 15;
    e->follow_back_dir = (int16_t)((e->dir + (0x880 - (rnd() >> (rnd() & 3) & 1) * 0x100) * 8) & 32767);
    if (near && seen_d[0] < 3000) {
        e->follow_back = 30;
        e->follow_back_dir = (int16_t)(angle_to(e, near->x, near->z) & 32767);
    }
    partner_enter(e, PT_RUN);
    return 1;
}

static void girl_follow(Enemy *e, int i, const EnemyTarget *p, uint32_t d, uint32_t dist, int32_t wx, int32_t wz)
{
    const Enemy *near = seen_n ? &enemies[seen[0]] : NULL;
    uint32_t nd = near ? seen_d[0] : 0xFFFF;
    int32_t fwd;
    switch (e->state) {
    case PT_STAND:
        e->follow_blocked = 0;
        if (e->follow_afraid) {
            if (near && nd < 6000) {
                partner_enter(e, PT_WALK);
                break;
            }
            if (dist < 3000) {
                if (e->sub == GS_DOWN) {
                    e->sub = GS_UP;
                    e->key = anim_model(e)->anims[e->anim].count - 1;
                } else if (e->sub == GS_IDLE) {
                    e->follow_afraid = 0;
                    partner_enter(e, PT_STAND);
                }
            }
        } else if (dist >= 8000) {
            girl_afraid(e);
            if (e->sub >= GS_LOOK)
                partner_enter(e, PT_STAND);
        } else if (dist > 1500) {
            partner_enter(e, in_cone(e, wx, wz, 0x400) ? PT_WALK : PT_TURN);
            break;
        } else if (dist < 200 && e->sub == GS_IDLE) {
            int rel = (angle_to(e, p->x, p->z) - e->dir) & 32767;
            e->sub = GS_LOOK;
            e->follow_turn = 0;
            set_anim(e, SET_MAIN, rel < 16384 ? PA_LOOK_LEFT : PA_LOOK_RIGHT, 0);
        } else if (dist > 400 && e->sub >= GS_LOOK) {
            partner_enter(e, PT_STAND);
        }
        if (e->sub == GS_UP) { // the same backwards
            if (--e->key <= 0) {
                e->follow_afraid = 0;
                partner_enter(e, PT_STAND);
            }
        } else if (e->sub != GS_DOWN && anim_step(e, NULL)) {
            if (e->sub == GS_DUCK) {
                e->sub = GS_DOWN;
            } else if (e->sub == GS_LOOK && !e->follow_turn) {
                e->follow_turn = 1;
                e->anim++;
                e->key = 0;
            }
        }
        break;
    case PT_TURN:
        if (e->timer)
            e->timer--;
        if (dist < 100) {
            partner_enter(e, PT_ALIGN);
            break;
        }
        if ((e->timer < 30 && dist > 1000) || !e->timer) {
            partner_enter(e, PT_SPIN);
            break;
        }
        if (near && nd < 1500 && !e->follow_blocked)
            turn_toward(e, near->x, e->z, 0x30);
        else
            turn_toward(e, wx, wz, -0x30);
        anim_step(e, &fwd);
        partner_step(e, i, fwd);
        break;
    case PT_WALK:
        if (girl_blocked(e, near))
            break;
        if (e->follow_afraid) {
            if (near && nd < 5000) {
                partner_enter(e, PT_RUN);
                break;
            }
            if (near && nd > 7000) {
                partner_enter(e, PT_STAND);
                break;
            }
            if (near)
                turn_toward(e, near->x, near->z, -0x28);
            if (dist < 4000)
                e->follow_afraid = 0;
        } else if (dist > 8000) {
            girl_afraid(e);
            partner_enter(e, PT_STAND);
            break;
        } else if (dist < 150) {
            partner_enter(e, PT_ALIGN);
            break;
        } else if (dist > 2000) {
            partner_enter(e, PT_RUN);
            break;
        } else if (dist < 2000 && (p->noise & NOISE_RUN) && leon_faces(e, p)) {
            partner_aside(e, p);
            break;
        } else if (near && nd < 1500 && in_cone(e, near->x, near->z, 1200) && !e->follow_blocked) {
            turn_toward(e, near->x, near->z, -0x28);
        } else {
            turn_toward(e, wx, wz, 0x28);
        }
        anim_step(e, &fwd); // 0x8005d3bc
        partner_step(e, i, fwd);
        // 60 ticks in a row blocked close to the point, or close to Claire: turns to her (4)
        e->timer = dist < 1500 && e->follow_blocked ? e->timer - 1 : 60;
        e->timer2 = d < 1500 ? e->timer2 + 1 : 0;
        if (e->timer <= 0 || e->timer2 >= 60)
            partner_enter(e, PT_FACE);
        break;
    case PT_RUN:
        if (girl_blocked(e, near))
            break;
        if (e->follow_back) {
            turn_to_dir(e, e->follow_back_dir, 0x50);
            e->follow_back--;
        } else if (e->follow_afraid) {
            if (near && nd > 7000) {
                partner_enter(e, PT_STAND);
                break;
            }
            if (near)
                turn_toward(e, near->x, near->z, -0x38);
            if (dist < 3000)
                e->follow_afraid = 0;
        } else if (dist > 8000) {
            girl_afraid(e);
            partner_enter(e, PT_STAND);
            break;
        } else if (dist < 1000) {
            partner_enter(e, PT_WALK);
            break;
        } else if (near && nd < 2000 && in_cone(e, near->x, near->z, 0x400) && !e->follow_blocked) {
            turn_toward(e, near->x, near->z, -0x48);
        } else {
            turn_toward(e, wx, wz, 0x48);
        }
        anim_step(e, &fwd);
        partner_step(e, i, fwd);
        break;
    case PT_ALIGN:
        anim_step(e, NULL);
        if (facing_like(e, p->dir, 0x50))
            partner_enter(e, PT_STAND);
        else
            turn_to_dir(e, p->dir, 0xa0);
        break;
    }
}

void partner_follow(Enemy *e, int i, const EnemyTarget *p, uint32_t d)
{
    if (!e->following) {
        e->following = 1;
        e->hp = partner_hp_kept;
        e->follow_safe = 0;
        e->follow_health = 0;   // obj+0x151 = 0 (0x80059454); her first stand works it out
        e->anim_set = NULL; // her own animations, not the room's
        e->follow_mode = e->follow_kind = e->follow_new = 0;
        e->follow_afraid = e->follow_blocked = e->follow_back = e->follow_stuck = 0;
        e->follow_mode_timer = 0;
        e->follow_cool = 0;
        e->follow_target = -1;
        partner_enter(e, PT_STAND);
    }
    if (e->state >= PT_HIT) {
        partner_hurt_tick(e, i);
        return;
    }
    partner_look(e);
    if (e->follow_mode_timer-- == 0) { // FUN_8005be50
        e->follow_mode_timer = 15;
        int mode = partner_mode(e, p);
        e->follow_new = 0;
        if (mode != e->follow_mode) {
            e->follow_kind = (is_girl(e) ? girl_kind : mode_kind)[mode];
            e->follow_new = 1;
        }
        e->follow_mode = (uint8_t)mode;
    }
    if (e->follow_cool)
        e->follow_cool--;
    int mode = e->follow_mode, odd = mode & 1;
    partner_point(e, p);
    float gx = (float)(e->follow_x - e->x), gz = (float)(e->follow_z - e->z);
    uint32_t dist = (uint32_t)sqrtf(gx * gx + gz * gz); // obj+0x21e
    int32_t wx = e->has_goal ? e->goal_x : e->follow_x, wz = e->has_goal ? e->goal_z : e->follow_z;
    int walking = (p->noise & NOISE_WALK) != 0, running = (p->noise & NOISE_RUN) != 0;
    const Enemy *near = seen_n ? &enemies[seen[0]] : NULL;
    int32_t fwd;
    if (is_girl(e) && e->state != PT_ASIDE && e->state != PT_FACE && e->state != PT_SPIN) {
        girl_follow(e, i, p, d, dist, wx, wz);
        return;
    }
    switch (e->state) {
    case PT_STAND: // 0x8005c950; with an enemy near 0x8005cbc0
        anim_step(e, NULL);
        if (odd) {
            if (near && !e->follow_cool)
                react_stand(e);
            if (dist > 3000)
                partner_enter(e, in_cone(e, wx, wz, 0x400) ? PT_WALK : PT_TURN);
            break;
        }
        if (near && (p->noise & NOISE_SHOT) && !e->follow_cool)
            react_fire(e);
        if (e->follow_new || (mode == 10 && dist > 500) || dist > 3000)
            partner_enter(e, in_cone(e, wx, wz, 0x400) ? PT_WALK : PT_TURN);
        else if (leon_faces(e, p) && in_cone(e, p->x, p->z, 0x200) && ((running && d < 4000) || (walking && d < 1000)))
            partner_aside(e, p);
        break;
    case PT_TURN: // 0x8005f2bc (modes 1-10: 0x8005f1a0) / 0x8005db18: the way lies behind her
        // (stand: not within +-0x400): she walks on in her step-aside animation
        // turning away from it at 0x30 - in modes 1-10 to the x of an enemy
        // within 1500 (its x, her own z) - then turns on the spot (13) when
        // she was at it 30 ticks with the point by Leon over 1000 away, he
        // runs with it over 700 away, or after 60; under 200: 11
        if (e->timer)
            e->timer--;
        if (dist < 200) {
            partner_enter(e, PT_ALIGN);
            break;
        }
        if ((e->timer < 30 && dist > 1000) || (dist > 700 && running) || !e->timer) {
            partner_enter(e, PT_SPIN);
            break;
        }
        if (mode && near && seen_d[0] < 1500 && !e->follow_blocked)
            turn_toward(e, near->x, e->z, 0x30);
        else
            turn_toward(e, wx, wz, -0x30);
        anim_step(e, &fwd);
        partner_step(e, i, fwd);
        break;
    case PT_SPIN: // 0x8005f394 / 0x8005dcf8: on the spot to the point by Leon at 0xa0, then walks
        anim_step(e, NULL);
        if (in_cone(e, e->follow_x, e->follow_z, 0x50))
            partner_enter(e, PT_WALK);
        else
            turn_toward(e, e->follow_x, e->follow_z, 0xa0);
        break;
    case PT_WALK: // 0x8005d1e4 / 0x8005d3bc (enemies: 0x8005cf14), running 0x8005d768 / 0x8005d8ec
    case PT_RUN: { // (0x8005d590)
        int run = e->state == PT_RUN;
        // 0x8005d060: hurt (her health column) she reacts to the nearest at
        // any distance, else to one under 2000 and nearer her than Leon
        if (mode && near && !run && !e->follow_back && !e->follow_cool &&
            (e->follow_health || (seen_d[0] < 2000 && seen_d[0] < d)))
            react_walk(e);
        if (e->state == PT_ATTACK)
            break;
        anim_step(e, &fwd);
        if (e->follow_back) {
            turn_to_dir(e, e->follow_back_dir, mode && run ? 0x50 : 0x28);
            e->follow_back--;
        } else if (mode && near && !e->follow_blocked &&
                   seen_d[0] < (run ? 2000u : 1500u) && in_cone(e, near->x, near->z, run ? 0x400 : 0x4b0)) {
            turn_toward(e, near->x, near->z, run ? -0x38 : -0x28); // keeps away from it
        } else {
            turn_toward(e, wx, wz, run ? 0x38 : 0x28);
        }
        partner_step(e, i, fwd);
        int blocked = e->follow_blocked;
        if (!blocked) {
            e->follow_stuck = 0;
        } else if (!e->follow_back && ++e->follow_stuck > 60) { // turns about
            e->follow_stuck = 0;
            e->follow_back = run ? 15 : 30;
            e->follow_back_dir = (int16_t)((e->dir + (0x880 - (rnd() & 1) * 0x100) * 8) & 32767);
        }
        if (run) {
            if (dist < 3000)
                partner_enter(e, PT_WALK);
            break;
        }
        if (dist < 300) {
            partner_enter(e, PT_ALIGN);
            break;
        }
        if (dist > 5000) {
            partner_enter(e, PT_RUN);
        } else if (dist < 2000 && running && leon_faces(e, p)) {
            partner_aside(e, p);
        } else if (!mode && ((dist < 1500 && blocked) || d < 1500)) {
            if (--e->timer <= 0)
                partner_enter(e, PT_FACE);
        } else {
            e->timer = 60;
        }
        break;
    }
    case PT_ASIDE: // 0x8005da48 / 0x8005db18: walks on turning till she faces Leon's way
        if ((facing_like(e, p->dir, 0x200) && e->timer2 > 5) || e->timer2 > 120) {
            partner_enter(e, PT_STAND);
            break;
        }
        e->dir = (int16_t)((e->dir + e->follow_turn * (e->timer2 ? 0x80 : 0x60) * 8) & 32767);
        anim_step(e, &fwd);
        walk(e, i, fwd);
        e->timer2++;
        break;
    case PT_FACE: // 0x8005dc90: on the spot to Leon
        anim_step(e, NULL);
        if (in_cone(e, p->x, p->z, 0x50))
            partner_enter(e, PT_STAND);
        else
            turn_toward(e, p->x, p->z, 0x50);
        break;
    case PT_ATTACK:
        partner_attack(e);
        break;
    case PT_ALIGN: { // 0x8005f0d0: on the spot to Leon's facing; behind him to his back (0x8005f130)
        int16_t want = (int16_t)((p->dir + (e->follow_kind == 2 ? 16384 : 0)) & 32767);
        anim_step(e, NULL);
        if (facing_like(e, want, 0x50))
            partner_enter(e, PT_STAND);
        else
            turn_to_dir(e, want, 0xa0);
        break;
    }
    default:
        partner_enter(e, PT_STAND);
        break;
    }
}
