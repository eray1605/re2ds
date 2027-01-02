// re2ds - a zombie is hit: it reels, falls, loses an arm or its head, burns.
#include <math.h>
#include <nds.h>
#include <stdint.h>
#include <stdlib.h>

#include "zombie_hit.h"
#include "anim.h"
#include "assets.h"
#include "burning.h"
#include "crawler.h"
#include "enemy.h"
#include "game.h"
#include "grab.h"
#include "hit.h"
#include "kinds.h"
#include "move.h"
#include "pieces.h"
#include "pose.h"
#include "state.h"
#include "voice.h"
#include "zombie.h"

// further down
static void zombie_dive(Enemy *e, const EnemyTarget *p);

#define A_TURN 0x19             // turns on the spot (state 12 sub 0); 0x1b steps off
#define A_TURN_STEP 0x1B
#define A_DIVE 0x0A             // the dive (state 11), the room script's lunge too

// Hits from the side with the upper body destroyed (0x801051c8): the forearm and the hand on
// that side fly off (sound 9; 200 up, 10 back, 50 faster down a frame), blood at both ends,
// half the time the upper arm becomes a stump (mesh 15; type 0x1e has none). From then on it
// does not grab to that side. One arm only.
static void shoot_arm(Enemy *e, int side12)
{
    int arm = side12 ? 12 : 9;
    const EnemyType *t = &types[e->type];
    if (arm + 2 >= t->model.header->num_bones)
        return;
    sound_at(e, SND_TEAR);
    e->lost_arms |= side12 ? ARM_12 : ARM_9;
    if (rnd() & 1 && t->type != 0x1E && t->extra > 0)
        e->stump = (uint8_t)arm;
    piece_lies(drop_parts(e, part_mask(&t->model, arm + 1), (e->dir + 16384) & 32767, 10, 200, 50), e);
    for (int k = 0; k < 2; k++) {
        int32_t x, y, z;
        bone_point(e, arm + k, NULL, &x, &y, &z);
        game_blood(0, x, y, z, (int16_t)(rnd() * 128 & 32767), 30, e->y);
    }
}

// Leon pushing it away, 1 in 16 (0x80102948): he tears an arm out (0x8010c138). It stays in his
// hands, half way to him, for 60 frames, bleeding every 4th, then falls. The PS1 notes the
// other arm as lost (0x40 for part 9, 0x20 for part 12), so that is kept.
void tear_arm(Enemy *e)
{
    int s = rnd();
    if (!is_zombie(e) || is_crawler(e) || e->lost_arms || ((s >> (rnd() & 3)) & 15))
        return;
    int side12 = (rnd() & 2) != 0, arm = side12 ? 12 : 9;
    const Model *m = &types[e->type].model;
    if (arm + 2 >= m->header->num_bones)
        return;
    int32_t x, y, z;
    e->lost_arms = side12 ? ARM_9 : ARM_12;
    Piece *pc = drop_parts(e, part_mask(m, arm), 0, 0, 20, 30);
    bone_point(e, arm, NULL, &x, &y, &z);
    pc->x += (leon_x - x) / 2;
    pc->z += (leon_z - z) / 2;
    pc->y += 200;
    pc->held = 60;
    pc->goes = 1; // 0x8010c418
    sound_at(e, SND_TEAR);
    game_blood(0, x, y, z, e->dir, 20, e->y);
}

void fall(Enemy *e, int dying)
{
    e->fall_back = rnd() & 1;
    e->routine = 1; // shot down: leaves the room script's control
    e->state = dying ? ST_DYING : ST_DOWN;
    e->sub = 1;
    e->standing = 0;
    e->flinch = 0;
    e->timer = rnd() / 2 + 60; // knocked down: lies this long
    set_anim(e, SET_MAIN, A_FALL + e->fall_back, 0);
    grab_lost((int)(e - enemies));
}

// the shotgun's impulse: pushed along push_dir, 50 less every tick
void push_tick(Enemy *e, int i)
{
    int32_t mx = (e->push * cosLerp(e->push_dir)) >> 12, mz = -((e->push * sinLerp(e->push_dir)) >> 12);
    if (!game_blocked(e->x, e->z, e->x + mx, e->z, e->y) && !crowded(i, e->x + mx, e->z))
        e->x += mx;
    if (!game_blocked(e->x, e->z, e->x, e->z + mz, e->y) && !crowded(i, e->x, e->z + mz))
        e->z += mz;
    e->push -= 50;
}

// a burst of blood where the shell hits (0x80109550: two big ones, then 1-4
// spatters fanned around the shot direction)
void blood_burst(const Enemy *e, int16_t dir, int32_t up)
{
    int n = 3 + (rnd() & 3);
    for (int k = 0; k < n; k++)
        game_blood(0, e->x, e->y - up - (rnd() & 0x3FF), e->z, dir + (rnd() & 0x1FFF) - 0x1000,
                   20 + (rnd() & 31), e->y);
}

// Hit from behind (obj+0x1d0 & 0x20): the shot goes the way the zombie faces.
int shot_from_behind(const Enemy *e, int16_t dir)
{
    return abs(((dir - e->dir + 16384) & 32767) - 16384) < 8192;
}

// The normal hit (0x80105378): the zombie goes on in its gait (switching to
// it, 15 frames of blending) at half its speed, turning 0x10 a frame to its
// goal, while its upper body bends - part 0 turned by -a about z, part 1
// (the hips, with the legs) back by +a: a = frame * bend * 8 for frames
// 0..3, then 16..0 * bend over 17 frames; bend 0x18 (weapon 0x10: 2), its
// sign 1 from the front (back), -1 from behind (forward). From the 5th
// frame it may grab Leon (within 0x514 in front). Then (sub 3) it lunges or
// chases (each half the time). Each hit starts it again.
static void zombie_flinch_start(Enemy *e, int behind, int bend)
{
    // shot at: comes for Leon. The PS1's hit (routine 2) overwrites the state, so a turn
    // or the vomiting is over too
    if (e->state == ST_LURK || e->state == ST_EAT || e->state == ST_TURN || e->state == ST_VOMIT ||
        e->state == ST_RATTLE || e->state == ST_HANG || e->state == ST_KNOCKED)
        enter_state(e, ST_CHASE);
    if (!e->anim_set && e->anim != types[e->type].set_start[SET_GAIT] + e->gait)
        set_anim(e, SET_GAIT, e->gait, rnd() & 0x1F);
    e->flinch = 1;
    e->flinch_dir = behind ? -1 : 1;
    e->flinch_bend = (uint8_t)bend;
}

void zombie_flinch(Enemy *e, int i, const EnemyTarget *p, uint32_t d)
{
    int32_t fwd;
    turn_toward(e, e->has_goal ? e->goal_x : p->x, e->has_goal ? e->goal_z : p->z, 0x10);
    anim_step(e, &fwd);
    walk(e, i, fwd / 2);
    if (e->flinch > 4 && e->state != ST_GRAB && is_zombie(e) && can_grab(e, p, d)) {
        e->flinch = 0;
        start_grab(e, i, p);
        return;
    }
    if (++e->flinch > 21) { // sub 3 (0x801059ac)
        e->flinch = 0;
        if (e->state != ST_CHASE && e->state != ST_LUNGE)
            return;
        if (is_zombie(e) && in_cone(e, p->x, p->z, 0x200) && d < 4000 && grab.enemy < 0 && !(rnd() & 15))
            zombie_dive(e, p);
        else if (is_zombie(e) && !in_cone(e, p->x, p->z, 0x400) && (rnd() & 1))
            turn_round(e, p->x, p->z);
        else
            enter_state(e, (rnd() & 1) ? ST_LUNGE : ST_CHASE);
    }
}

// Reels back (0x80105b00; out of stagger, or the shotgun from middle
// distance): set 1 animation 4 shoved 450 back (the PS1 in one frame; here
// 200 + 150 + 100 + 50 over four), from behind animation 3 forward; then it
// comes on again.
static void zombie_recoil(Enemy *e, int behind)
{
    e->flinch = 0;
    e->state = ST_RECOIL;
    e->sub = 1;
    e->standing = 0;
    set_anim(e, SET_MAIN, behind ? A_RECOIL - 1 : A_RECOIL, 0);
    if (!behind) {
        e->push_dir = (e->dir + 16384) & 32767;
        e->push = 200;
    }
}

// The hit table (0x8010c764 + weapon * 36 + hit zone obj+0x1d2 * 4) gives the sub machine
// gun (15) and the gatling (18) their own reaction (0x80107e30) instead of the bend: set 1
// animation 28, 29 or 30 (0x80100124[rand & 7]: 29 28 30 28 28 29 28 30, blend 7), blood at
// the chest or the hips (effect 7000 / 6096), a groan (sound 12) at most every 150 frames,
// pushed once away from Leon by 20-83 and 64 - (rand & 127) aside, its facing jittered by as
// much and turned 16 to him; at the end chase or lunge, 1 in 8 the dive (state 11) when it
// faces him (+-0x200) within 5000 and he is free
static void zombie_smg(Enemy *e, int i, int16_t dir, int32_t lx, int32_t lz)
{
    static const uint8_t anims[8] = { 29, 28, 30, 28, 28, 29, 28, 30 };
    e->flinch = 0;
    e->state = ST_SMG;
    e->sub = 1;
    set_anim(e, SET_MAIN, anims[rnd() & 7], 0);
    game_blood(0, e->x, e->y - ((rnd() % 3) ? 1500 : 900), e->z, dir, 10, e->y);
    if (!e->moan_pause) {
        sound_at(e, SND_MOAN + 2);
        e->moan_pause = MOAN_PAUSE;
    }
    move_dir(e, i, dir, 20 + (rnd() & 63));
    int aside = 64 - (rnd() & 127);
    move_dir(e, i, (int16_t)((dir + (aside < 0 ? -8192 : 8192)) & 32767), aside < 0 ? -aside : aside);
    e->dir = (e->dir + (64 - (rnd() & 127)) * 8) & 32767;
    turn_toward(e, lx, lz, 16);
}

void smg_tick(Enemy *e, const EnemyTarget *p, uint32_t d)
{
    if (!anim_step(e, NULL))
        return;
    if (in_cone(e, p->x, p->z, 0x200) && d < 5000 && grab.enemy < 0 && !(rnd() & 7))
        zombie_dive(e, p);
    else
        enter_state(e, (rnd() & 1) ? ST_LUNGE : ST_CHASE);
}

// at its end (0x80105f74): 1 in 4 the dive when it faces him (+-0x200) within 4000 and he
// is free; else, he behind it (outside +-900) within 3000, 1 in 2 it turns round; else chase
// or lunge
void recoil(Enemy *e, int i, const EnemyTarget *p, uint32_t d)
{
    int32_t fwd;
    int done = anim_step(e, &fwd);
    walk(e, i, fwd);
    if (!done)
        return;
    if (is_zombie(e) && in_cone(e, p->x, p->z, 0x200) && d < 4000 && grab.enemy < 0 && !(rnd() & 3))
        zombie_dive(e, p);
    else if (is_zombie(e) && d < 3000 && !in_cone(e, p->x, p->z, 900) && (rnd() & 1))
        turn_round(e, p->x, p->z);
    else
        enter_state(e, (rnd() & 1) ? ST_LUNGE : ST_CHASE);
}

// The turn toward (x, z) the PS1's FUN_80014fb4 gives: 0 within +-rate, else +-rate (DS units)
static int cone_step(const Enemy *e, int32_t x, int32_t z, int rate)
{
    int u = (rate + angle_to(e, x, z) / 8 - e->dir / 8) & 0xFFF;
    return (u < 2 * rate ? 0 : u > 0x800 ? -rate : rate) * 8;
}

// State 12 (0x80104680), a noise behind it: animation 0x19 (blend 7), turned 32 to Leon and
// then 190 a frame his way (FUN_80014fb4 taken once) until he is within +-320 or the
// animation ends, a groan (10); then 0x1b, turning 32 a frame with its root motion, back to
// the chase at its end or key 25. In its first 11 keys it grabs him within 1300 (the arm
// cones, 0x80104548).
void turn_round(Enemy *e, int32_t px, int32_t pz)
{
    e->flinch = 0;
    e->state = ST_TURN;
    e->sub = 1;
    e->standing = 0;
    set_anim(e, SET_MAIN, A_TURN, 0);
    turn_toward(e, px, pz, 32);
    e->timer = cone_step(e, px, pz, 190);
    moan(e, SND_MOAN);
}

void turn_tick(Enemy *e, int i, const EnemyTarget *p, uint32_t d)
{
    int32_t fwd;
    if (e->sub == 1) {
        if (in_cone(e, p->x, p->z, 320))
            e->timer = 0, e->sub = 2;
        e->dir = (e->dir + e->timer) & 32767;
        if (anim_step(e, NULL))
            e->sub = 2;
        return;
    }
    if (e->sub == 2) {
        set_anim(e, SET_MAIN, A_TURN_STEP, 0);
        e->sub = 3;
    } else if (d < CR_GRAB_DISTANCE && e->key < 11 && grab.enemy < 0 && p->can_grab &&
               same_level(e, p) && arms_reach(e, p)) {
        start_grab(e, i, p);
        return;
    }
    turn_toward(e, p->x, p->z, 32);
    int done = anim_step(e, &fwd);
    walk(e, i, fwd);
    if (done || e->key == 25)
        enter_state(e, ST_CHASE);
}

// State 11 (0x801042d8): it throws itself at Leon's legs - animation 0xa (blend 15), turned
// 128 to its goal, a groan (10 / 11); out of reach of shots and the auto-aim's last choice
// (obj+0x1d3 | 0x80, +0x10e | 0x2000). Its root motion is read every other frame (the
// distance since the last read, two keys), a quarter of that in between; it turns 16 a frame to its goal up to key 18. From then on, Leon within
// +-0x100 and 1800 on its floor and free, it becomes a crawler holding his leg (variant 1,
// crawler state 1); at the end it lies (state 5 sub 2) and gets up, stagger 16-31.
static void zombie_dive(Enemy *e, const EnemyTarget *p)
{
    e->flinch = 0;
    e->state = ST_DIVE;
    e->sub = 1;
    e->standing = 0;
    e->timer = 0;
    e->speed = e->vspeed = 0;
    e->stagger_out = 0;
    set_anim(e, SET_MAIN, A_DIVE, 0);
    turn_toward(e, e->has_goal ? e->goal_x : p->x, e->has_goal ? e->goal_z : p->z, 128);
    moan(e, (rnd() & 1) ? SND_MOAN : SND_MOAN + 1);
}

// Headless (0x80109204 sub 4, 0x80108b2c sub 6): on with its gait, turning 8 a frame to its
// goal, for 30-93 frames (the shotgun's 15-46); then it falls forward (set 1 animation 1)
// and lies dead
void headless_tick(Enemy *e, int i, const EnemyTarget *p)
{
    int32_t fwd;
    turn_toward(e, e->has_goal ? e->goal_x : p->x, e->has_goal ? e->goal_z : p->z, 8);
    anim_step(e, &fwd);
    walk(e, i, fwd);
    if (e->timer-- == 0) {
        fall(e, 1);
        e->fall_back = 0;
        set_anim(e, SET_MAIN, A_FALL, 0);
    }
}

void dive_tick(Enemy *e, int i, const EnemyTarget *p, uint32_t d)
{
    int32_t fwd;
    int done = anim_step(e, &fwd);
    e->vspeed += fwd; // the root motion since the last frame read (FUN_8001581c, obj+0x20c)
    if (++e->timer & 1) {
        e->speed = e->vspeed;
        e->vspeed = 0;
    } else {
        e->speed /= 4;
    }
    walk(e, i, e->speed);
    if (e->key < 18) {
        turn_toward(e, e->has_goal ? e->goal_x : p->x, e->has_goal ? e->goal_z : p->z, 16);
    } else if (in_cone(e, p->x, p->z, 0x100) && d < 1800 && grab.enemy < 0 && p->can_grab && same_level(e, p)) {
        e->flags = (e->flags & ~EF_VARIANT) | 1; // a crawler from now on
        start_grab(e, i, p);
        return;
    }
    if (done) {
        e->state = ST_DOWN;
        e->sub = 2;
        e->fall_back = 0;
        e->timer = rnd() / 2 + 60;
        e->stagger = (rnd() & 0xF) + 0x10;
    }
}

// What a hit does to a zombie besides its damage: the flamethrower (0x10) sets it alight from its
// 10th hit (+0x23a, the flinch 0x80105378 and on the ground 0x80104e80), the launcher's flame round
// (10) and acid round (11) on the ground, from near (the recoil 0x80105b00) or when they kill
// (0x80108470), the grenade (9) on the ground, it and the rocket (0x11) when they kill
static void weapon_burns(Enemy *e, int weapon, int down, int near)
{
    int dead = e->hp < 0;
    if (weapon == 0x10) {
        if (e->flame_hits >= 9)
            zombie_burn(e, 0);
        if (e->flame_hits < 255)
            e->flame_hits++;
    } else if (weapon == 0x0A && (down || dead || near)) {
        zombie_burn(e, 1);
    } else if (weapon == 0x0B && (dead ? is_crawler(e) && !e->acid : down || near)) { // dead: acid_dies
        zombie_acid(e);
    } else if ((weapon == 0x09 && (down || dead)) || (weapon == 0x11 && dead)) {
        grenade_burns(e);
    }
}

void zombie_struck(Enemy *e, int i, const Hit *h)
{
    int weapon = h->weapon, box = h->box, zone = h->zone, aim = h->aim;
    int32_t x = h->x, z = h->z;
    int16_t dir = h->dir;
    if (is_crawler(e)) {
        e->hp -= h->damage;
        game_blood(0, e->x, e->y - 300, e->z, dir, 20, e->y);
        weapon_burns(e, weapon, 0, 1); // 0x801078a0, dead 0x80108a40
        if (e->hp < 0)
            crawler_die(e, i);
        else if (e->state != ST_GRAB)
            crawler_hit(e);
        return;
    }
    e->hp -= h->damage;
    game_blood(0, e->x, e->y - 2300, e->z, dir, 20, e->y);
    int standing = e->state != ST_LYING && e->state != ST_DOWN && e->state != ST_GRAB;
    int bomb = weapon == 0x09 || weapon == 0x11, etched = e->acid;
    // shot dead by the grenade or the rocket: burning, but not when only the legs go or the rocket
    // was not near (0x80107378, 0x80109550)
    if (is_zombie(e) && !is_person(e) && !(bomb && standing && (box == 0 ? zone == 0 : box == 1 && weapon == 0x11)))
        weapon_burns(e, weapon, e->state == ST_LYING || e->state == ST_DOWN, box == 0);
    int shotgun = weapon == 7 || weapon == 8;
    if (shotgun) // the shotgun's spread: a burst of blood, not the handgun's splash
        blood_burst(e, dir, box == 0 ? 1600 : 1400);
    // Head bursts: the shotgun aimed up from near (0x80108b2c: head and arms)
    // and the magnums' killing hit (0x80109204) take the head off (part 8): it
    // dies, half the time (rand & 1) after walking on headless (headless_tick).
    if (is_zombie(e) && !is_person(e) && !is_crawler(e) && standing && zone == 0 &&
        (shotgun || (bomb && box == 0) || ((weapon == 5 || weapon == 6) && e->hp < 0))) {
        zombie_legs(e, i, dir);
        return;
    }
    // The grenade from near does the same to one it kills a quarter of the time, else it throws it
    // back (0x80108c34); the rocket always.
    int bombed = bomb && is_zombie(e) && !is_person(e) && standing && e->hp < 0;
    int tears = (shotgun && aim == AIM_UP && box == 0) || (bombed && box == 0 && (weapon == 0x11 || !(rnd() & 3)));
    if (!is_person(e) && standing &&
        (tears || ((weapon == 5 || weapon == 6) && e->hp < 0))) {
        e->hide_bones |= 1 << BONE_HEAD;
        if (tears) { // 0x80108b2c: the arm of parts 9-11 too, half the time the other (12-14)
            uint16_t off = (e->lost_arms & ARM_9) ? 0 : 0x0E00;
            if (!(e->lost_arms & ARM_12) && !(rnd() & 1))
                off |= 0x7000;
            e->hide_bones |= (e->lost_arms & ARM_9) ? 0x0E00 : 0; // its rest just goes
            off &= ~e->hide_bones;
            if (off)
                piece_lies(drop_parts(e, off, dir, 100, 0, 30), e); // 0x80108d9c, 0x80108e58
            e->stump = 0;
            e->torn = 1; // the chest is mesh 16 now
        }
        if (e->hp >= 0)
            e->hp = -1;
        blood_burst(e, dir, 1900);
        blood_burst(e, (dir + 0x2000) & 32767, 2000);
        sound_at(e, SND_TEAR);
        if (rnd() & 1) { // walks on with its gait (blend 15), out of reach of shots (obj+0x1d3 | 0x80)
            e->state = ST_HEADLESS;
            e->sub = 1;
            e->flinch = 0;
            e->standing = 0;
            e->routine = 1;
            e->timer = tears ? (rnd() & 0x1F) + 15 : (rnd() & 0x3F) + 30;
            set_anim(e, SET_GAIT, e->gait, 0);
            grab_lost(i);
            return;
        }
        e->push_dir = dir;
        e->push = tears ? 300 : 0;
        fall(e, 1);
        return;
    }
    // the arms (0x801051c8): on its feet, alive and not out of stagger, the upper body's zone
    // used up (the legs have their own), hit from the side
    if (is_zombie(e) && !is_person(e) && zone == 1) {
        static const uint8_t handgun[3] = { 4, 2, 0 }, other[3] = { 2, 1, 0 };
        e->zone_upper -= ((weapon >= 1 && weapon <= 4) || weapon == 13 ? handgun : other)[box];
        if (e->zone_upper < 0)
            e->zone_upper = -1;
        // from where he stands, not where he aims (0x8003e630)
        int from = (int)(atan2f((float)-(e->z - z), (float)(e->x - x)) * 32768.0f / 6.2831853f);
        int side = ((from - e->dir + 16384) & 32767) - 16384;
        if (e->zone_upper < 0 && e->hp >= 0 && standing && e->stagger > 0 && !e->lost_arms &&
            abs(side) >= 0x200 * 8 && abs(side) < 0x600 * 8)
            shoot_arm(e, side > 0);
    }
    // The shotgun (zombie tables 0x8010c764 / 0x8010ca48, weapons 7 and 8,
    // upper body): near it throws the zombie over (0x8010663c; the PS1 then
    // often uses "thrown backward" 0x80109550 - impulse 400, -50 per tick,
    // a burst of blood, sound 0xb / 0xd - and crawlers / head bursts, which
    // need parts this port does not have yet: thrown backward always).
    // Middle distance: the heavy recoil 0x80105b00 (impulse 450, bleeding for
    // 10 ticks, sound 0xc / 0xd) when it survives; far: the normal hit.
    // The magnums kill with every hit; the PS1 bursts the head then
    // (0x80109204, part 8 flies off, which this port does not have yet):
    // the burst of blood and the fall
    if ((weapon == 5 || weapon == 6) && !is_person(e) && e->hp < 0) {
        blood_burst(e, dir, 1900);
        fall(e, 1);
        sound_at(e, (rnd() & 1) ? SND_MOAN + 3 : SND_MOAN + 1);
        return;
    }
    if ((weapon == 7 || weapon == 8) && !is_person(e) && box < 2) {
        e->push_dir = dir;
        if (box == 0) {
            // 0x8010663c, the upper body from near: one on its feet that lives
            // is torn in two, a dead one a quarter of the time, else it is
            // thrown back (0x80109550). Aimed up the PS1 tears off the head
            // and arms instead (0x80108b2c), aimed down the legs (zombie_legs)
            if (aim == AIM_STRAIGHT && e->state != ST_LYING && e->state != ST_DOWN && e->state != ST_GRAB &&
                (e->hp >= 0 || !(rnd() & 3))) {
                zombie_split(e, i, dir);
                return;
            }
            blood_burst(e, dir, 1900);
            e->push = 400;
            fall(e, e->hp < 0);
            sound_at(e, (rnd() & 1) ? SND_MOAN + 3 : SND_MOAN + 1);
            return;
        }
        if (e->hp >= 0 && e->state != ST_LYING && e->state != ST_DOWN && e->state != ST_GRAB) {
            e->bleed = 10;
            if (!e->moan_pause) {
                sound_at(e, (rnd() & 1) ? SND_MOAN + 2 : SND_MOAN + 3);
                e->moan_pause = MOAN_PAUSE;
            }
            zombie_recoil(e, shot_from_behind(e, dir));
            return;
        }
    }
    if (bombed && box < 2 && (box == 0 || weapon == 0x11)) { // 0x80109550
        e->push_dir = dir;
        blood_burst(e, dir, 1900);
        e->push = 400;
        fall(e, 1);
        sound_at(e, (rnd() & 1) ? SND_MOAN + 3 : SND_MOAN + 1);
        return;
    }
    if (e->hp < 0) { // dies (0x80108470)
        int down = !standing;
        fall(e, 1);
        e->crawl_after = !down && is_zombie(e) && !is_person(e) && !is_crawler(e);
        if (weapon == 0x0B && is_zombie(e) && !is_person(e))
            acid_dies(e);
        sound_at(e, (rnd() & 1) ? SND_MOAN + 3 : SND_MOAN + 1);
        return;
    }
    if (e->state == ST_LYING || e->state == ST_DOWN || e->state == ST_GRAB)
        return;
    // the hit (0x80105378): a groan, and it bends (zombie_flinch); each costs
    // stagger (obj+0x223, table 0x8010ca57 by weapon), which comes back while
    // it has more than 80 HP. A hit while out of stagger (the dispatcher
    // 0x80104e80): the first time it reels back (0x80105b00), the next time
    // (or a stab) it falls
    if (!e->moan_pause) {
        sound_at(e, (rnd() & 1) ? SND_MOAN + 1 : SND_MOAN + 2);
        e->moan_pause = MOAN_PAUSE;
    }
    // the grenade launcher's tables from near (0x8010c8a8, 0x8010c8cc, 0x8010c8f0): 0x80105b00
    if (weapon >= 0x09 && weapon <= 0x0B && box == 0 && e->state != ST_RECOIL) {
        zombie_recoil(e, shot_from_behind(e, dir));
        if (weapon == 0x0B && !etched && is_zombie(e) && !is_person(e))
            acid_arm(e);
        return;
    }
    if (e->stagger <= 0) {
        if (e->stagger_out || weapon == 1) {
            e->stagger = (rnd() & 0xF) + 0x10;
            e->stagger_out = 0;
            fall(e, 0);
        } else {
            e->stagger_out = 1;
            zombie_recoil(e, shot_from_behind(e, dir));
        }
        return;
    }
    if (weapon > 0 && weapon < 20)
        e->stagger -= stagger_hit[weapon];
    if (e->stagger <= 0 && e->hp > 80)
        e->stagger = (rnd() & 0xF) + 0x10;
    if ((weapon == 0x0F || weapon == 0x12) && is_zombie(e) && !is_person(e) && !is_crawler(e) && e->state != ST_RECOIL)
        zombie_smg(e, i, dir, x, z);
    else if (e->state != ST_RECOIL && e->state != ST_SMG)
        zombie_flinch_start(e, shot_from_behind(e, dir), weapon == 0x10 ? 2 : 0x18);
}
