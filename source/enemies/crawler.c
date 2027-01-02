// re2ds - zombies on the floor: torn apart, they crawl on.
#include <nds.h>
#include <stdint.h>
#include <string.h>

#include "crawler.h"
#include "anim.h"
#include "enemy.h"
#include "game.h"
#include "grab.h"
#include "legs.h"
#include "move.h"
#include "pose.h"
#include "script.h"
#include "shadow.h"
#include "state.h"
#include "voice.h"
#include "zombie.h"
#include "zombie_hit.h"

#define A_CR_HIT 0x06           // hit (0x801077c8), from a random key 0-7
#define A_CR_DIE 0x07           // dies (0x80108954)

#define CR_TURN 0x18            // a frame, RE2 units, while it moves on

#define ST_CR_HIT 12

static void crawl_on(Enemy *e)
{
    e->state = ST_CRAWL;
    e->sub = 1;
    set_anim(e, SET_MAIN, A_CRAWL, rnd() & 0xF);
}

// the hit (0x801077c8): animation 6 from a random key 0-7, a groan; then on
void crawler_hit(Enemy *e)
{
    e->state = ST_CR_HIT;
    e->sub = 1;
    set_anim(e, SET_MAIN, A_CR_HIT, rnd() & 7);
    if (!e->moan_pause) {
        sound_at(e, SND_MOAN + 2);
        e->moan_pause = MOAN_PAUSE;
    }
}

// death (0x80108954): animation 7, blood, a groan (0xb / 0xd)
void crawler_die(Enemy *e, int i)
{
    e->state = ST_DYING;
    e->sub = 1;
    e->routine = 1;
    set_anim(e, SET_MAIN, A_CR_DIE, 0);
    game_blood(0, e->x, e->y - 300, e->z, e->dir, 20, e->y);
    sound_at(e, (rnd() & 1) ? SND_MOAN + 3 : SND_MOAN + 1);
    grab_lost(i);
}

// Leon's leg within 1300 and +-45 degrees in front (its two arm cones of
// 0x80102e14 / 0x801039a4), nobody else holding him
static int crawler_can_grab(const Enemy *e, const EnemyTarget *p, uint32_t d)
{
    return d < CR_GRAB_DISTANCE && grab.enemy < 0 && p->can_grab && same_level(e, p) &&
           (e->state == ST_CR_LIE ? in_cone(e, p->x, p->z, 0x200) : arms_reach(e, p)); // lying: 0x801039a4
}

// The crawler routine 0x80101178: crawls at Leon (0x80102f58: animation 5,
// turning CR_TURN a frame toward its goal while its motion is over 20),
// grabs his leg, or lies still until he comes near (0x801039a4).
void crawler_tick(Enemy *e, int i, const EnemyTarget *p, uint32_t d)
{
    int32_t fwd;
    switch (e->state) {
    case ST_GRAB:
        grab_zombie(e, i, p->pressed);
        return;
    case ST_DYING:
        fallen(e, i);
        return;
    case ST_CR_HIT:
        if (anim_step(e, NULL))
            crawl_on(e);
        return;
    case ST_CR_LIE:
        if (crawler_can_grab(e, p, d))
            start_grab(e, i, p);
        return;
    }
    if (e->state != ST_CRAWL)
        crawl_on(e);
    if (crawler_can_grab(e, p, d)) {
        start_grab(e, i, p);
        return;
    }
    anim_step(e, &fwd);
    if (fwd > 20)
        turn_toward(e, e->has_goal ? e->goal_x : p->x, e->has_goal ? e->goal_z : p->z, CR_TURN);
    walk(e, i, fwd);
}

// Torn in two by the shotgun (0x8010663c): it reels back (set 1 animation 4,
// from behind 3) with blood, a groan and sound 9.
void zombie_split(Enemy *e, int i, int16_t dir)
{
    e->flinch = 0;
    e->state = ST_SPLIT;
    e->sub = 1;
    e->standing = 0;
    e->routine = 1;
    e->split_dead = e->hp < 0;
    e->floor_y = e->y;
    set_anim(e, SET_MAIN, shot_from_behind(e, dir) ? A_RECOIL - 1 : A_RECOIL, 0);
    blood_burst(e, dir, 1900);
    sound_at(e, (rnd() & 1) ? SND_MOAN + 2 : SND_MOAN + 3);
    sound_at(e, SND_TEAR);
    grab_lost(i);
}

// The legs shot away (0x80107378: the shotguns aimed down, the magnums' killing hit there): it
// falls on its face (set 1 animation 1); half the time a shin with its foot bursts (parts 3, 4;
// the PS1 lets the part rise 30 frames, dark red, then drops it), then half the time the whole
// other leg (5-7). At the end it is a crawler, with 10 HP if the hit was deadly - or dead, 1 in
// 4 of those that lost a leg.
#define SPLIT_LEGS 10

// variant 1 from now on: crawls on, or lies still until Leon comes near (crawler states 0 / 2)
void become_crawler(Enemy *e, int crawls)
{
    e->flags = (e->flags & ~EF_VARIANT) | 1;
    if (crawls) {
        crawl_on(e);
        return;
    }
    e->state = ST_CR_LIE;
    e->sub = 1;
    set_anim(e, SET_MAIN, A_LIE, 0);
}

void zombie_legs(Enemy *e, int i, int16_t dir)
{
    e->flinch = 0;
    e->state = ST_SPLIT;
    e->sub = SPLIT_LEGS;
    e->standing = 0;
    e->routine = 1;
    e->split_dead = e->hp < 0;
    e->floor_y = e->y;
    set_anim(e, SET_MAIN, A_FALL, rnd() & 7);
    if (rnd() & 1) {
        e->hide_bones |= 1 << 3 | 1 << 4;
        sound_at(e, SND_STOMP);
        if (rnd() & 1) {
            e->hide_bones |= 1 << 5 | 1 << 6 | 1 << 7;
            blood_burst(e, (int16_t)(rnd() * 128), 300);
        }
    }
    blood_burst(e, dir, 300);
    if (e->kill_flag) { // counts as killed even if it lives on (FUN_800188ac)
        flag_set(e->kill_flag >> 8, e->kill_flag & 0xFF, 1);
        e->kill_flag = 0;
    }
    moan(e, SND_MOAN + 2);
    grab_lost(i);
}

// At key 20 it comes apart: the legs (parts 1-7) stay as they stand, the
// upper body falls - 10 a frame and 5 more each (55 after key 34), back up
// at 1/8 when its root is 200 above the floor, twice (sound 4) - and at the
// end of the animation crawls on: kind 0x2001, HP 10 if the hit was deadly.
void split_tick(Enemy *e, int i)
{
    int32_t fwd;
    int done = anim_step(e, &fwd);
    if (e->sub == SPLIT_LEGS) {
        walk(e, i, fwd);
        if (!done)
            return;
        if (e->split_dead && !(rnd() & 3) && (e->hide_bones & LEG_BONES)) {
            e->state = ST_DEAD;
            start_pool(e, i);
            body_start(e);
            return;
        }
        if (e->split_dead)
            e->hp = 10;
        become_crawler(e, rnd() & 1);
        return;
    }
    Legs *l = &legs[i];
    if (!l->on) {
        walk(e, i, fwd);
        if (e->key >= 20) {
            l->on = 1;
            l->step = 0;
            l->x = e->x;
            l->y = e->y;
            l->z = e->z;
            l->dir = e->dir;
            if (!e->pose_valid)
                update_pose(e); // the pose of this very key, not the last one drawn
            memcpy(l->rot, e->pose_rot, sizeof(l->rot));
            memcpy(l->ofs, e->pose_ofs, sizeof(l->ofs));
            // Stood on the floor: the reel at key 20 has the body thrown back and the
            // feet off the ground, and the legs hung in the air. Their lower ankle
            // (parts 4 and 7) goes where it is standing: 224 above the floor.
            {
                int32_t ax, ay, az, low = INT32_MIN;
                static const int feet[2] = { 4, 7 };
                for (int f = 0; f < 2; f++) {
                    bone_point(e, feet[f], NULL, &ax, &ay, &az);
                    if (ay > low)
                        low = ay;
                }
                if (low != INT32_MIN)
                    l->y += (e->floor_y - 224) - low;
            }
            e->hide_bones |= LEG_BONES;
            e->fall_v = 10;
            e->bounces = 2;
            game_blood(0, e->x, e->y - 1100, e->z, e->dir, 30, e->y);
            sound_at(e, SND_TEAR);
        }
    } else if (e->bounces) {
        e->y += e->fall_v;
        e->fall_v += e->key > 34 ? 55 : 5;
        if (e->y + e->pose_ofs[1] > e->floor_y - 200) {
            e->fall_v = -(e->fall_v >> 3);
            e->y = e->floor_y - 300 - e->pose_ofs[1];
            e->bounces--;
            sound_at(e, SND_THUD);
        }
    }
    if (done) {
        e->flags = (e->flags & ~EF_VARIANT) | 1;
        e->y = e->floor_y;
        if (e->split_dead)
            e->hp = 10;
        if (l->on)
            legs_go(e, l);
        crawl_on(e);
    }
}
