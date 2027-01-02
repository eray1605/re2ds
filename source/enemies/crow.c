// re2ds - crows.
//
// Crow (type 0x21; overlay of CDEMD0.EMS at 0x8010d000, each state a check - table 0x801118c4 - and
// an action - table 0x80111900; docs/enemy-others.md section 3). They hunt as a flock: one at a time
// (crow_lock) attacks Leon and holds him, and calls the others, who flutter about his head until he
// has shaken it off.
#include <nds.h>
#include <stdint.h>
#include <stdlib.h>

#include "crow.h"
#include "anim.h"
#include "enemy.h"
#include "game.h"
#include "kinds.h"
#include "move.h"
#include "path.h"
#include "pieces.h"
#include "pose.h"
#include "shadow.h"
#include "state.h"
#include "voice.h"

static int8_t crow_lock = -1;   // the crow attacking now (0x800c77f0 & 1)
typedef struct { uint8_t on, step, key; int8_t slot; } CrowHold; // Leon in its hold (crow_hold_tick)
static CrowHold crow_hold;

#define C_PERCH 0x00
#define C_GLIDE 0x03
#define C_FLAP 0x04
#define C_PECK 0x05
#define C_OUT 0x06
#define C_TAKEOFF 0x07
#define C_LOOK 0x08
#define C_HIT 0x09
#define C_HOP 0x0A
#define C_DOWN 0x0B
#define CROW_PECK 5             // x1.5 (FUN_8003cf38): 7 HP
#define CROW_SHAKE 100          // -1 per tick, -3 more per key pressed (FUN_8001532c)
#define CROW_RADIUS 350         // its body; 100 close to him in the dive (FUN_801116f8)

#define SND_CROW_CAW 1
#define SND_CROW_PECK 2
#define SND_CROW_HIT 3
#define SND_CROW_BUMP 4
#define SND_CROW_FLOOR 5
#define SND_CROW_PERCHED 6
// cr_flags (obj+0x22a)
#define CRF_WAKE 0x01           // sitting it takes off when its time is up
#define CRF_CALLED 0x08         // another holds him: there too (with 0x40)
#define CRF_LEAVE 0x10          // he is free: away
#define CRF_LATE 0x80           // they killed him: they circle 120 ticks more

static void crow_anim(Enemy *e, int anim, int key) { set_anim(e, SET_GAIT, anim, key); }

// Leon in its hold (his routine 5: 0x8011170c, 0x80111748): moves 0-2 of its third set, where he
// stands. He fends it off with 0, then 1 over and over until it lets go, then 2.
static void crow_hold_tick(const EnemyTarget *p)
{
    if (!crow_hold.on)
        return;
    const Enemy *e = &enemies[crow_hold.slot];
    if (!present(e) || !is_crow(e)) { // the script took it away
        crow_hold.on = 0;
        game_player_grabbed(0);
        if (game_player_hp() < 0)
            game_player_killed();
        return;
    }
    const EnemyType *t = &types[e->type];
    if (crow_hold.step < 2 && (e->state != CROW_ON || crow_lock != crow_hold.slot)) {
        if (game_player_hp() < 0) {
            crow_hold.on = 0;
            game_player_grabbed(0);
            game_player_killed();
            return;
        }
        crow_hold.step = 2;
        crow_hold.key = 0;
    } else if (++crow_hold.key >= t->model.anims[t->set_start[SET_PLAYER] + crow_hold.step].count) {
        crow_hold.key = 0;
        if (crow_hold.step == 2) {
            crow_hold.on = 0;
            game_player_grabbed(0);
            return;
        }
        crow_hold.step = 1;
    }
    game_player_pose(&t->model, t->set_start[SET_PLAYER] + crow_hold.step, crow_hold.key, p->x, p->z, p->dir);
}

static void crow_hold_start(const Enemy *e, int i, const EnemyTarget *p)
{
    const EnemyType *t = &types[e->type];
    if (t->num_sets <= SET_PLAYER)
        return;
    crow_hold.on = 1;
    crow_hold.step = crow_hold.key = 0;
    crow_hold.slot = (int8_t)i;
    game_player_grabbed(1);
    game_player_pose(&t->model, t->set_start[SET_PLAYER], 0, p->x, p->z, p->dir);
}

// feathers (0x80111644: effect 12 of the room) and blood (0x80111568)
static void crow_feathers(const Enemy *e, int n)
{
    for (; n > 0; n--)
        game_enemy_effect(12, 0, e->x + (int8_t)rnd() * 4, e->y + (int8_t)rnd() * 4, e->z + (int8_t)rnd() * 4,
                          0x800 / 64, rnd() << 4);
}

static void crow_blood(const Enemy *e)
{
    game_enemy_effect(0, 1, e->x + (int8_t)rnd(), e->y + (int8_t)rnd(), e->z + (int8_t)rnd(), 0x2800 / 64, rnd() << 4);
}

static void crow_spawn(Enemy *e)
{
    e->hp = 10;
    e->floor_y = e->y;
    e->cr_wp = -1;
    crow_anim(e, C_PERCH, rnd() % 5);
    new_state(e, CROW_PERCH);
    if (e->flags & 0x4000) { // 0x8010d2fc: routine 4, the status bit cleared
        int v = e->flags & 0xF;
        e->flags &= ~0x4000;
        e->cr_flags |= CRF_WAKE;
        new_state(e, v == 1 ? CROW_INTRO : v == 2 ? CROW_BURST : v == 3 ? CROW_LIE : CROW_HELD);
        if (v == 2)
            e->hidden = 1;
    }
}

// along dir by dist; the walls that stop it: 1 one across x, 2 one across z
static int crow_go(Enemy *e, int16_t dir, int32_t dist)
{
    int32_t mx = (dist * cosLerp(dir)) >> 12, mz = -((dist * sinLerp(dir)) >> 12);
    int walls = 0;
    if ((e->flags & 0x40) || !game_blocked(e->x, e->z, e->x + mx, e->z, e->floor_y)) // 0x40: obj[0] | 8
        e->x += mx;
    else
        walls |= 1;
    if ((e->flags & 0x40) || !game_blocked(e->x, e->z, e->x, e->z + mz, e->floor_y))
        e->z += mz;
    else
        walls |= 2;
    return walls;
}

// along its facing at its speed, rising / sinking by vspeed (FUN_80014cf0)
static void crow_move(Enemy *e)
{
    e->cr_wall = (uint8_t)crow_go(e, e->dir, e->speed);
    e->y += e->vspeed;
}

static void crow_turn(Enemy *e, int32_t x, int32_t z, int rate)
{
    e->dir = (e->dir + turn_delta(e, x, z, rate)) & 32767;
}

static void crow_gain(Enemy *e, int more)
{
    if (e->speed < 300)
        e->speed += more;
}

// for so many ticks to one of the room's zones instead of Leon (FUN_800471f8)
static void crow_stray(Enemy *e, int ticks)
{
    e->cr_wp_t = (uint8_t)ticks;
    e->cr_wp = (int8_t)crow_zone();
}

// a word to all but the one attacking (0x801114f8)
static void crow_tell(int bits)
{
    for (int k = 0; k < MAX_ENEMIES; k++) {
        Enemy *o = &enemies[k];
        if (!present(o) || !is_crow(o) || k == crow_lock)
            continue;
        o->cr_flags |= bits;
        o->cr_wp_t = 0;
        o->cr_wp = -1;
    }
}

// Against a wall (0x80111060): at full speed head on it falls; after 10 ticks along it, it turns
// away or (1 in 128) lands.
static void crow_at_wall(Enemy *e, int walls)
{
    if (!walls) {
        e->cr_bump = 0;
        return;
    }
    if (!e->cr_bump && e->speed > 230) {
        int a = (e->dir / 8 + ((walls & 1) ? 0x80 : 0x480)) & 0x7FF; // the normal is 0 / 0x800 or 0x400 / 0xc00
        if (a < 0x100)
            new_state(e, CROW_WALL);
    }
    if (e->cr_bump > 10)
        new_state(e, rnd() & 0x7F ? CROW_SHARP : CROW_LAND);
    if (e->speed > 100)
        e->speed -= 4;
    e->cr_bump++;
}

static int crow_touches(const Enemy *e, const EnemyTarget *p, uint32_t d)
{
    return d < LEON_RADIUS + CROW_RADIUS && e->y > p->y - 3000; // obj+0x0d = 0
}

// Attacks (0x801111bc): called, or the first to have him ahead +-22.5 degrees and in sight, 901 to
// 7199 away. One that touches him at full speed runs into him, or turns away after 10 ticks.
static void crow_attack(Enemy *e, int i, const EnemyTarget *p, uint32_t d)
{
    if (p->dead)
        return;
    if ((e->cr_flags & CRF_CALLED) && e->sees) {
        new_state(e, CROW_DIVE);
        e->cooldown = 0;
        e->cr_flags &= ~CRF_CALLED;
    } else if (e->cooldown) {
        e->cooldown--;
    } else if (d >= 901 && d < 7200 && crow_lock < 0 && e->sees && in_cone(e, p->x, p->z, 0x100)) {
        crow_lock = i;
        new_state(e, rnd() & 15 ? CROW_DIVE : CROW_STOOP);
    } else if (crow_touches(e, p, d)) {
        if (!e->cr_touch && e->speed > 230 && crow_lock < 0 && p->can_grab && in_cone(e, p->x, p->z, 0x100))
            new_state(e, CROW_BUMP);
        if (e->cr_touch > 10) {
            new_state(e, CROW_SHARP);
            crow_stray(e, rnd() & 0x7F);
        }
        if (e->speed > 100)
            e->speed -= 4;
        e->cr_touch++;
    } else {
        e->cr_touch = 0;
    }
}

// he is free (0x801113cc): away, no attack for 30 ticks
static void crow_leaves(Enemy *e)
{
    if (!(e->cr_flags & CRF_LEAVE))
        return;
    crow_stray(e, rnd() & 0x9D);
    e->cooldown = 30;
    new_state(e, CROW_FLY);
    e->cr_flags &= ~(CRF_LEAVE | CRF_CALLED);
}

// Falls by gravity 20 from where it is, lies stunned up to 15 ticks, gets up. 1 when it is up.
static int crow_tumble(Enemy *e)
{
    switch (e->sub) {
    case 0:
        crow_anim(e, C_HIT, 0);
        e->speed = e->vspeed = 0;
        e->cr_bump = e->cr_touch = 0;
        e->sub = 1;
        // fall through
    case 1:
        if (e->key + 1 < anim_model(e)->anims[e->anim].count)
            e->key++;
        e->vspeed += 20;
        e->y += e->vspeed;
        if (e->y > e->floor_y - CROW_OVER) {
            sound_at(e, SND_CROW_FLOOR);
            e->y = e->floor_y - CROW_OVER;
            crow_anim(e, C_DOWN, 0);
            e->timer = rnd() & 15;
            e->sub = 3;
        }
        return 0;
    case 3:
        if (e->timer-- == 0)
            e->sub = 4;
        return 0;
    default:
        return anim_step(e, NULL);
    }
}

// In the hop its foot (part 11) stays where it is and the body moves (0x80103fac). keep 0:
// only notes where it is now
#define CROW_FOOT 11
void crow_foot(Enemy *e, int keep)
{
    int32_t x, y, z;
    if (!e->pose_valid)
        return;
    bone_point(e, CROW_FOOT, NULL, &x, &y, &z);
    if (keep) {
        e->x += e->cr_foot[0] - (x - e->x);
        e->z += e->cr_foot[1] - (z - e->z);
        bone_point(e, CROW_FOOT, NULL, &x, &y, &z);
    }
    e->cr_foot[0] = (int16_t)(x - e->x);
    e->cr_foot[1] = (int16_t)(z - e->z);
}

static void crow_idle(Enemy *e)
{
    switch (e->sub) {
    case 0:
        e->timer = rnd() % 100;
        e->sub = WAIT;
        break;
    case 1:
        crow_anim(e, C_PERCH, rnd() % 5);
        e->timer = 5;
        e->sub = CALL;
        break;
    case 2: crow_anim(e, 1, 0); e->sub = PLAY; break;
    case 3: crow_anim(e, 1, 0); e->sub = BACK; break;
    case 4: crow_anim(e, 1, 0); e->sub = PEER; break;
    case 5: crow_anim(e, 2, rnd() % 7); e->sub = PLAY; break;
    case 6: // hops: the move backwards to key 15-19, on from there, then back to its place
        e->cr_home[0] = (int16_t)e->x;
        e->cr_home[1] = (int16_t)e->z;
        crow_foot(e, 0);
        crow_anim(e, C_HOP, 0);
        e->key = anim_model(e)->anims[e->anim].count - 1;
        e->timer = rnd() % 5 + 15;
        e->sub = HOP;
        break;
    case WAIT:
        if (e->timer-- <= 0) {
            int n = rnd() % 7;
            e->sub = n < 6 || !(rnd() & 15) ? n : 0;
        }
        break;
    case CALL:
        if (e->timer-- == 0 && (rnd() & 1))
            sound_at(e, SND_CROW_PERCHED);
        // fall through
    case PLAY:
        if (anim_step(e, NULL))
            e->sub = 0;
        break;
    case HOPPED:
        if (anim_step(e, NULL)) {
            e->sub = 0;
            e->x = e->cr_home[0];
            e->z = e->cr_home[1];
        }
        break;
    case BACK: { // the same move backwards
        int n = anim_model(e)->anims[e->anim].count;
        e->key = e->key ? e->key - 1 : n - 1;
        if (e->key == 0)
            e->sub = 0;
        break;
    }
    case PEER: // the head away, stays so, and back
        if (anim_step(e, NULL)) {
            e->timer = rnd() % 100;
            e->sub = PEERED;
        }
        break;
    case PEERED:
        if (e->timer-- <= 0)
            e->sub = 3;
        break;
    case HOP: {
        int n = anim_model(e)->anims[e->anim].count;
        e->key = e->key ? e->key - 1 : n - 1;
        if (n - 1 - e->key >= e->timer)
            e->sub = HOPPED;
        break;
    }
    }
}

// lands (0x8010e630)
static void crow_land(Enemy *e, const EnemyTarget *p)
{
    int32_t low = e->floor_y - CROW_OVER;
    switch (e->sub) {
    case 0: // down 120 a tick to 300 above it
        crow_anim(e, C_GLIDE, 0);
        e->speed = 50;
        e->vspeed = 120;
        e->cr_bump = 0;
        e->timer = 0;
        e->sub = 1;
        // fall through
    case 1:
        if (e->timer-- <= 0) {
            if (rnd() & 1)
                sound_at(e, SND_CROW_CAW);
            e->timer = 15;
        }
        crow_move(e);
        if (e->y - low > -300)
            e->sub = 2;
        anim_step(e, NULL);
        return;
    case 2: // 15 ticks at 15, 5 more, then down
    case 3:
        if (e->sub == 2) {
            crow_anim(e, C_HOP, 0);
            e->speed = 50;
            e->vspeed = 15;
        }
        if (rnd() & 1)
            sound_at(e, SND_CROW_CAW);
        e->timer = e->sub == 2 ? 15 : 5;
        e->sub2 = e->sub + 1;
        e->sub = 5;
        break;
    case 4:
        e->speed = 10;
        e->vspeed = 0;
        e->timer = 255;
        e->y = low;
        e->sub = 5;
        break;
    case 5:
        break;
    default: // looks round to where it wants to go
        crow_turn(e, e->cr_gx, e->cr_gz, 0x60);
        crow_move(e);
        e->y = low;
        if (anim_step(e, NULL)) {
            if (p->dead && !e->cr_late) {
                new_state(e, CROW_PERCH);
            } else {
                e->timer2 = rnd() << 1;
                new_state(e, CROW_TAKEOFF);
            }
        }
        return;
    }
    if (--e->timer == 0)
        e->sub = e->sub2;
    crow_move(e);
    if (e->y > low)
        e->y = low;
    if (anim_step(e, NULL)) {
        e->speed = 10;
        e->sub = 6;
        crow_anim(e, C_LOOK, 0);
    }
}

// at his head (0x8010f480). The one attacking holds him and pecks each time it comes down, the
// others only flutter about him.
static void crow_on(Enemy *e, int i, const EnemyTarget *p)
{
    int lead = crow_lock == i, away = 0;
    if (e->sub == 0) {
        if (p->dead || (lead && !p->can_grab)) {
            away = 1;
        } else {
            e->speed = e->vspeed = 0;
            if (lead) {
                crow_tell(CRF_CALLED);
                crow_hold_start(e, i, p);
            }
            e->y = e->cr_y;
            crow_turn(e, p->x, p->z, 0x800);
            crow_anim(e, C_PECK, 0);
            e->turned = CROW_SHAKE;
            e->speed = 300;
            e->sub = 1;
        }
    }
    if (e->sub == 1 && !away) {
        if (lead) {
            game_enemy_effect(0, 1, e->x, e->y + 500, e->z, 0x1000 / 64, e->dir / 8);
            if (!(rnd() & 3))
                crow_feathers(e, 1);
            sound_at(e, SND_CROW_PECK);
            // only a Leon who is at 0 HP already dies of it (obj+0x218, 0x80102480)
            int r = p->hp > 0 ? game_player_damage_spare(CROW_PECK) : game_player_damage(CROW_PECK);
            if (r == 2)
                crow_tell(CRF_LATE);
            away = r != 0;
        } else if (!(rnd() & 7)) {
            crow_feathers(e, 1);
        }
        e->timer = 4;
        e->sub = 2;
    }
    if (!away) {
        anim_step(e, NULL);
        e->turned -= 1 + (p->pressed ? 3 : 0);
        away = e->turned < 0;
    }
    if (away) { // to one of the zones, and the others too
        crow_stray(e, rnd() & 0x7F);
        new_state(e, CROW_FLY);
        if (lead)
            crow_tell(CRF_LEAVE);
        return;
    }
    switch (e->sub) {
    case 2: // then up, slowing, for 3-10 ticks
        if (e->timer-- == 0) {
            e->cr_v = 150;
            e->timer = e->timer2 = (rnd() & 7) + 2;
            e->sub = 3;
        }
        break;
    case 3:
        e->y -= e->cr_v;
        e->cr_v -= 15;
        if (e->timer-- == 0)
            e->sub = 4;
        break;
    case 4: // and down again as long
        e->cr_v += 15;
        e->y += e->cr_v;
        if (e->timer2-- == 0) {
            crow_anim(e, C_PECK, 0);
            e->sub = 1;
        }
        break;
    }
}

// lies in its blood (0x80110958, routine 7's 0x80110958 / 0x80110e7c): the pool grows 60 ticks; if
// it twitches, ever rarer. 1 when it lies still.
static int crow_lie(Enemy *e, int i, int twitches)
{
    if (e->cr_lie == 0) { // obj+0x1d3 = 0x80 (enemy_hit skips it)
        crow_anim(e, C_DOWN, 0);
        e->timer = twitches ? (rnd() & 31) + 25 : 11; // obj+0x219, and obj+0x158 the same
        e->cr_count = (uint8_t)e->timer;
        // FUN_80016984(shadow, 0xbfbf10): the blood colour, 400 x 400, growing 10 a
        // tick on both sides for 60 of its waiting ticks
        shadows[i].rgb[0] = 0x10;
        shadows[i].rgb[1] = 0xbf;
        shadows[i].rgb[2] = 0xbf;
        shadows[i].w = shadows[i].h = 400;
        shadows[i].pool = 0;
        e->cr_pool = 60;
        e->cr_lie = 1;
    }
    if (!twitches) {
        if (e->timer) {
            e->timer--;
            anim_step(e, NULL);
        }
        if (!e->cr_pool)
            return 1;
        e->cr_pool--;
        shadows[i].w += 10;
        shadows[i].h += 10;
        return 0;
    }
    if (e->cr_lie == 1) { // waits, then twitches: from key 11 for 6 ticks once the pauses
                          // reach 91, else from key 0 for 12 or key 11 for 7
        if (e->timer-- == 0) {
            int from_start = e->cr_count < 91 && (rnd() & 1);
            crow_anim(e, C_DOWN, from_start ? 0 : 11);
            e->timer = from_start ? 12 : e->cr_count < 91 ? 7 : 6;
            e->cr_lie = 2;
        }
        if (e->cr_pool) {
            e->cr_pool--;
            shadows[i].w += 10;
            shadows[i].h += 10;
        }
    } else if (e->cr_lie == 2) { // the twitch: at half speed once the pauses reach 91
        if (e->cr_count < 91 || !(++e->cr_odd & 1)) {
            if (e->key == 0 && (rnd() & 1) && e->cr_count < 90)
                sound_at(e, SND_CROW_HIT);
            anim_step(e, NULL);
            e->timer--;
        }
        if (e->timer <= 0) { // the next pause 10-25 longer; from 151 on it lies still
            e->cr_count += 10 + (rnd() & 15);
            e->timer = e->cr_count;
            e->cr_lie = e->cr_count < 151 ? 1 : 3;
        }
    }
    return e->cr_lie == 3;
}

// Dies (routine 3, table 0x801119b4 by weapon)
enum { CROW_DROPS, CROW_BURSTS, CROW_PINNED, CROW_BLOWN };
static void crow_dies(Enemy *e, int i)
{
    int32_t low = e->floor_y - CROW_OVER;
    switch (e->sub) {
    case 0: // in the air
        if (e->key + 1 < anim_model(e)->anims[e->anim].count)
            e->key++;
        if (e->cr_death == CROW_DROPS) { // tumbling, feathers behind it (0x8010f900)
            if (e->timer-- == 0)
                crow_feathers(e, 2);
            e->vspeed += 20;
            e->y += e->vspeed;
            crow_go(e, e->push_dir, e->speed);
            if (abs(e->tilt) < 0x800 * 8)
                e->tilt += e->cr_v * 8;
        } else {
            int walls = crow_go(e, e->push_dir, e->speed);
            e->y += e->vspeed;
            e->vspeed += 20;
            if (walls && e->y <= low) {
                if (e->cr_death == CROW_PINNED) { // the bolt nails it to the wall (0x8010ff80)
                    int up = (rnd() & 1) * 0x800 + 0x400;
                    e->tilt = (walls & 1) ? (int16_t)(up * 8) : 0;
                    e->roll = (int16_t)((walls & 1) ? (rnd() << 4) * 8 : up * 8);
                    e->dir = (walls & 1) ? 0 : (int16_t)((rnd() << 4) * 8);
                    crow_anim(e, C_FLAP, 3);
                    e->timer = e->cr_count = (rnd() & 31) + 25;
                    shadows[i].w = shadows[i].h = 0;
                    e->sub = 4;
                } else { // off the wall and down (0x80110248)
                    sound_at(e, SND_CROW_HIT);
                    crow_blood(e);
                    e->push_dir = (e->push_dir + 0x800 * 8) & 32767;
                    e->speed = 20;
                    e->vspeed = 0;
                    e->sub = 3;
                }
                return;
            }
        }
        if (e->y > low) {
            e->y = low;
            e->tilt = 0;
            e->vspeed = 0;
            if (e->cr_death != CROW_PINNED)
                sound_at(e, SND_CROW_FLOOR);
            e->timer = e->cr_death == CROW_DROPS ? 11 : e->cr_death == CROW_PINNED ? 8 : 16;
            if (e->cr_death == CROW_DROPS)
                crow_anim(e, C_DOWN, 0);
            e->sub = 1;
        }
        break;
    case 1: // on the floor: the first flutter, or slides on
        if (e->cr_death == CROW_DROPS) {
            anim_step(e, NULL);
        } else {
            crow_go(e, e->push_dir, e->speed);
            e->speed >>= 1;
        }
        if (e->timer-- == 0)
            e->sub = 2;
        break;
    case 2:
        if (crow_lie(e, i, e->cr_death != CROW_BLOWN))
            e->state = ST_DEAD;
        break;
    case 3:
        e->y += e->vspeed;
        e->vspeed += 20;
        crow_go(e, e->push_dir, e->speed);
        if (e->y > low) {
            sound_at(e, SND_CROW_FLOOR);
            e->y = low;
            e->sub = 2;
        }
        break;
    case 4: // on the wall (0x80110c10) it flaps, ever rarer, ...
        if (e->timer-- == 0) {
            crow_anim(e, C_FLAP, 0);
            e->timer = e->cr_count < 121 ? (rnd() & 7) * 5 + 5 : (rnd() & 1) * 5 + 10;
            e->sub = 5;
        }
        break;
    case 5:
        if (e->cr_count <= 100 || !(++e->cr_odd & 1)) {
            anim_step(e, NULL);
            if (e->cr_count < 100)
                anim_step(e, NULL);
            e->timer--;
        }
        if (e->timer <= 0) {
            e->cr_count += 10 + (rnd() & 15);
            e->timer = e->cr_count;
            e->sub = e->cr_count < 151 ? 4 : 6;
        }
        break;
    case 6: // ... then comes off and drops
        e->y += e->vspeed;
        e->vspeed += 20;
        if (e->y > low) {
            sound_at(e, SND_CROW_FLOOR);
            crow_anim(e, C_DOWN, 0);
            e->y = low;
            e->roll = e->tilt = 0;
            shadows[i].w = shadows[i].h = 400;
            e->timer = 11;
            e->sub = 7;
        }
        break;
    default:
        anim_step(e, NULL);
        if (e->timer-- == 0)
            e->state = ST_DEAD;
        break;
    }
}

// what it decides (table 0x801118c4)
static void crow_checks(Enemy *e, int i, const EnemyTarget *p, uint32_t d, int walls)
{
    int calm = p->dead && !e->cr_late;
    switch (e->state) {
    case CROW_PERCH:
        if (calm && d < 1800)
            break;
        if (d <= 1800 || ((p->noise & NOISE_RUN) && d < 5401) || (p->noise & NOISE_SHOT) ||
            ((e->cr_flags & CRF_WAKE) && e->timer2-- == 0))
            new_state(e, CROW_WAKE);
        break;
    case CROW_FLY:
        if (d > 7200)
            new_state(e, rnd() & 1 ? CROW_LAND : CROW_SHARP);
        if (!(rnd() & 15)) {
            e->timer2 = rnd() & 63;
            new_state(e, e->y <= p->y - 3600 ? CROW_SINK : CROW_CLIMB);
        }
        goto flies;
    case CROW_CLIMB:
    case CROW_SINK:
        if (e->state == CROW_CLIMB ? e->y < p->y - 4800 : e->y > p->y - 1800)
            new_state(e, CROW_FLY);
        if (e->timer2-- <= 0)
            new_state(e, CROW_FLY);
    flies:
        crow_at_wall(e, walls);
        if (calm) {
            if (d < 1800)
                new_state(e, CROW_LAND);
        } else {
            crow_attack(e, i, p, d);
            crow_leaves(e);
        }
        break;
    case CROW_STOOP:
    case CROW_DIVE:
        if (!in_cone(e, p->x, p->z, e->state == CROW_DIVE ? 0xC0 : 0x60) || !e->sees)
            new_state(e, CROW_FLY);
        crow_leaves(e);
        break;
    case CROW_SHARP:
    case CROW_BUMP:
    case CROW_ON:
        crow_leaves(e);
        break;
    }
}

// what it does (table 0x80111900)
static void crow_acts(Enemy *e, int i, const EnemyTarget *p, uint32_t d)
{
    switch (e->state) {
    case CROW_PERCH: crow_idle(e); break;
    case CROW_WAKE:
        if (e->sub == 0) {
            e->timer = rnd() & 7;
            e->sub = 1;
        }
        if (e->timer-- <= 0)
            new_state(e, (e->flags & 0x40) ? CROW_OUT : CROW_TAKEOFF);
        break;
    case CROW_TAKEOFF:
        if (e->sub == 0) {
            int k = rnd() & 7;
            if (rnd() & 1)
                sound_at(e, SND_CROW_CAW);
            if (!(rnd() & 7))
                crow_feathers(e, 1);
            crow_anim(e, C_TAKEOFF, k);
            e->cr_bump = 0;
            e->speed = (rnd() & 0x1F) + 100;
            e->vspeed = -10;
            e->timer = 9 - k;
            e->sub = 1;
            e->cr_flags |= CRF_WAKE;
        }
        if (--e->timer <= 0) { // climbs in steps (0x8010dc34 cases 1-4)
            static const int16_t climb[4][2] = { { -80, 6 }, { -60, 4 }, { -100, 9 }, { -80, 255 } };
            int s = e->sub - 1 < 4 ? e->sub - 1 : 3;
            e->vspeed = climb[s][0];
            e->timer = climb[s][1];
            if (e->sub == 2 && (rnd() & 1))
                sound_at(e, SND_CROW_CAW);
            if (e->sub == 4 && !(rnd() & 7))
                crow_feathers(e, 1);
            if (e->sub < 5)
                e->sub++;
        }
        // half the ticks to him, half to the point his place minus its own (the PS1's slip)
        if (rnd() & 1)
            crow_turn(e, p->x - e->x, p->z - e->z, 0x20);
        else
            crow_turn(e, p->x, p->z, 0x20);
        crow_move(e);
        crow_gain(e, 1);
        if (anim_step(e, NULL))
            new_state(e, CROW_FLY);
        break;
    case CROW_OUT: // 13 ticks straight on, then a body like the others, sinking and turning to him
        if (e->sub == 0) {
            if (rnd() & 1)
                sound_at(e, SND_CROW_CAW);
            crow_anim(e, C_OUT, rnd() & 7);
            e->cr_bump = 0;
            e->speed = (rnd() & 7) + 60;
            e->vspeed = 0;
            e->timer = 12;
            e->cr_flags |= CRF_WAKE;
            e->sub = 1;
        } else if (e->sub == 2) {
            e->flags &= ~0x40;
            e->speed = (rnd() & 7) + 80;
            e->vspeed = 80;
            e->sub = 3;
        }
        crow_turn(e, p->x, p->z, e->sub == 3 ? 0x20 : 0);
        crow_move(e);
        crow_gain(e, 1);
        if (e->sub == 1 && e->timer-- == 0)
            e->sub = 2;
        if (anim_step(e, NULL)) {
            e->flags &= ~0x40;
            new_state(e, CROW_FLY);
        }
        break;
    case CROW_FLY:
        if (e->sub == 0) { // glides or flaps for 0..31 ticks
            int flap = !(rnd() & 1);
            crow_anim(e, flap ? C_FLAP : C_GLIDE, 0);
            if (flap && !(rnd() & 7))
                crow_feathers(e, 1);
            e->aggr = flap ? 3 : 2; // speed gain
            e->timer = rnd() & 0x1F;
            e->vspeed = 0;
            e->sub = 1;
        }
        crow_turn(e, e->cr_gx, e->cr_gz, 0x20);
        crow_move(e);
        crow_gain(e, e->aggr);
        anim_step(e, NULL);
        if (e->timer-- == 0)
            e->sub = 0;
        break;
    case CROW_CLIMB:
    case CROW_SINK:
        if (e->sub == 0) {
            crow_anim(e, e->state == CROW_CLIMB ? C_FLAP : C_GLIDE, 0);
            e->vspeed = e->state == CROW_CLIMB ? -40 : 40;
            e->sub = 1;
        }
        crow_turn(e, e->cr_gx, e->cr_gz, 0x20);
        crow_move(e);
        crow_gain(e, e->state == CROW_CLIMB ? 2 : 1);
        anim_step(e, NULL);
        break;
    case CROW_LAND: crow_land(e, p); break;
    case CROW_SHARP:
        if (e->sub == 0) {
            if (!(rnd() & 7))
                crow_feathers(e, 1);
            crow_anim(e, C_FLAP, 0);
            e->timer = rnd() & 0x3F;
            e->cr_bump = 0;
            e->vspeed = 0;
            e->sub = 1;
        }
        crow_turn(e, e->cr_gx, e->cr_gz, 0x60);
        crow_move(e);
        anim_step(e, NULL);
        if (in_cone(e, e->cr_gx, e->cr_gz, 0x60) || e->timer-- == 0)
            new_state(e, CROW_FLY);
        break;
    case CROW_LOOK:
        if (e->sub == 0) {
            crow_anim(e, C_LOOK, 0);
            e->sub = 1;
        }
        crow_turn(e, e->cr_gx, e->cr_gz, 0x60);
        if (anim_step(e, NULL)) {
            e->timer2 = rnd() & 15;
            new_state(e, CROW_PERCH);
        }
        break;
    case CROW_WALL:
        if (e->sub == 0)
            sound_at(e, SND_CROW_HIT);
        if (crow_tumble(e))
            new_state(e, CROW_LOOK);
        break;
    case CROW_BUMP: // no damage, he staggers (his routine 2, sub 0 / 1)
        if (e->sub == 0) {
            game_player_hurt(((p->dir - e->dir + 8192) & 32767) < 16384 ? 3 : 0);
            sound_at(e, SND_CROW_BUMP);
        }
        if (crow_tumble(e)) {
            int ahead = in_cone(e, e->cr_gx, e->cr_gz, 0x400);
            e->timer2 = rnd() & 15;
            new_state(e, ahead ? CROW_LOOK : CROW_PERCH);
        }
        break;
    case CROW_STOOP:
        if (e->sub == 0) {
            crow_anim(e, C_FLAP, 0);
            e->cr_y = p->y - 2700;
            e->vspeed = 0;
            sound_at(e, SND_CROW_CAW);
            e->sub = 1;
        }
        crow_turn(e, p->x, p->z, 0x60);
        crow_gain(e, 5);
        anim_step(e, NULL);
        if (abs(e->cr_y - e->y) >= 40)
            e->y += e->cr_y > e->y ? 40 : -40;
        if (!crow_touches(e, p, d)) {
            crow_move(e);
        } else if (abs(e->cr_y - e->y) < 360) {
            if (e->speed < 231 || !p->can_grab) {
                crow_stray(e, rnd() & 0x7F);
                new_state(e, CROW_SHARP);
            } else {
                new_state(e, CROW_BUMP);
            }
        }
        break;
    case CROW_DIVE: { // to the height of his head, 60 a tick; those called are quicker
        int lead = crow_lock == i;
        if (e->sub == 0) {
            crow_anim(e, C_FLAP, 0);
            e->cr_y = p->y - 2880;
            e->speed = e->vspeed = 0;
            sound_at(e, SND_CROW_CAW);
            e->sub = 1;
        }
        crow_turn(e, p->x, p->z, lead ? 0x60 : 0x180);
        crow_gain(e, lead ? 4 : 12);
        anim_step(e, NULL);
        if (abs(e->cr_y - e->y) > 60)
            e->y += e->cr_y > e->y ? 60 : -60;
        if (d >= 650)
            crow_move(e);
        else if (abs(e->cr_y - e->y) < 100)
            new_state(e, CROW_ON);
        break;
    }
    case CROW_ON: crow_on(e, i, p); break;
    }
}

static void crow_tick(Enemy *e, int i, const EnemyTarget *p, uint32_t d)
{
    e->floor_y = p->y; // it lands on Leon's floor
    if (crow_lock >= 0 && !(present(&enemies[crow_lock]) && is_crow(&enemies[crow_lock])))
        crow_lock = -1;
    switch (e->state) {
    case CROW_HELD: // sits until the script sets bit 0 of member 0x17, or Leon shoots once it
                    // listens (member 5 raised by 109's function 14; 0x801105b4)
        anim_step(e, NULL);
        if ((e->trigger & 1) || (e->sub2 && (p->noise & NOISE_SHOT))) {
            e->trigger = 0;
            new_state(e, CROW_WAKE);
        }
        return;
    case CROW_INTRO: // on bit 1: flaps up (300 a tick, rising 20) at (-12500, -12852) for 3 ticks,
                     // then at (-3919, -12288) for 60, turning 0x60; then flies about (4)
        if (e->sub == 0) {
            anim_step(e, NULL);
            if (e->trigger & 2) {
                e->trigger = 0;
                crow_anim(e, C_FLAP, 0);
                e->speed = 300;
                e->vspeed = -20;
                e->timer = 3;
                e->sub = 1;
                sound_at(e, 1);
            }
            return;
        }
        turn_toward(e, e->sub == 1 ? -12500 : -3919, e->sub == 1 ? -12852 : -12288, 0x60);
        crow_move(e);
        anim_step(e, NULL);
        if (--e->timer < 0) {
            if (e->sub == 1) {
                sound_at(e, 1);
                e->timer = 60;
                e->sub = 2;
            } else {
                new_state(e, CROW_FLY);
            }
        }
        return;
    case CROW_BURST: // unseen until bit 2, then flies straight in at 300 slowing 10 a tick for 6
                     // ticks (through the wall: obj[0] bit 8), then flies about (4)
        if (e->sub == 0) {
            if (e->trigger & 4) {
                e->trigger = 0;
                e->hidden = 0;
                crow_anim(e, C_FLAP, 0);
                e->speed = 300;
                e->vspeed = 0;
                e->timer = 6;
                e->sub = 1;
            }
            return;
        }
        e->x += (e->speed * cosLerp(e->dir)) >> 12;
        e->z -= (e->speed * sinLerp(e->dir)) >> 12;
        e->speed -= 10;
        anim_step(e, NULL);
        if (--e->timer < 0)
            new_state(e, CROW_FLY);
        return;
    case CROW_LIE:
        crow_lie(e, i, 1);
        return;
    case ST_DYING:
        crow_dies(e, i);
        return;
    case ST_DEAD:
        return;
    }
    // now and then up to 127 ticks to another zone (0x8010d4e4), not when called
    if (!e->cr_wp_t && !(rnd() & 31))
        crow_stray(e, rnd() & 0x7F);
    int strays;
    if (p->dead) {
        strays = e->cr_late && e->cr_wp_t;
        if (e->cr_late)
            e->cr_late--;
    } else {
        strays = e->cr_wp_t && !(e->cr_flags & CRF_CALLED);
    }
    crow_goal(e, p, strays ? e->cr_wp : -1);
    if (strays && --e->cr_wp_t == 0)
        e->cr_wp = -1;
    int walls = e->cr_wall;
    e->cr_wall = 0;
    crow_checks(e, i, p, d, walls);
    crow_acts(e, i, p, d);
    // 0x8011147c
    if (crow_lock == i && (e->state < CROW_STOOP || e->state > CROW_ON))
        crow_lock = -1;
    if (e->cr_flags & CRF_LATE) {
        e->cr_flags &= ~CRF_LATE;
        e->cr_late = 120;
    }
    // smaller the higher it is (0x8010d26c)
    int over = e->floor_y - e->y;
    shadows[i].w = shadows[i].h = over > CROW_OVER ? 0x57E40 / ((over + 1550) / 2) : 400;
}

// Hit, always dead (0x8010f888: 10 HP, every weapon does 15 or more)
static void crow_shot(Enemy *e, int i, int16_t dir, int weapon)
{
    static const uint8_t deaths[19] = {
        [5] = CROW_BURSTS, [6] = CROW_BURSTS, [7] = CROW_BLOWN, [8] = CROW_BLOWN, [9] = CROW_BURSTS,
        [10] = CROW_BURSTS, [11] = CROW_BURSTS, [12] = CROW_PINNED, [17] = CROW_BURSTS,
    };
    if (crow_lock == i)
        crow_lock = -1;
    new_state(e, ST_DYING);
    e->hp = -1; // whatever the weapon did (0x8010f888)
    e->cr_death = weapon >= 0 && weapon < 19 ? deaths[weapon] : CROW_DROPS;
    e->push_dir = dir;
    e->cr_lie = 0;
    e->cr_odd = 0;
    if (e->cr_death == CROW_BURSTS) { // its parts burst or come off (0x8010fc6c)
        static const uint16_t groups[5] = { 0x0006, 0x0038, 0x01C0, 0x0800, 0x1000 };
        uint16_t off = 0;
        for (int k = 0, r = rnd(); k < 5; k++)
            if (!(r >> k & 1))
                off |= groups[k];
        if (off)
            drop_parts(e, off, (int16_t)((dir + rnd() * 4 * 8) & 32767), (rnd() & 0x7F) + 100, 0, 20)->goes = 1;
        e->hide_bones |= 0x1FFF;
        for (int k = 0; k < 3; k++)
            crow_blood(e);
        crow_feathers(e, (rnd() & 3) | 8);
        shadows[i].w = shadows[i].h = 0;
        e->state = ST_DEAD;
        return;
    }
    sound_at(e, SND_CROW_HIT);
    crow_anim(e, C_HIT, 0);
    crow_blood(e);
    if (e->cr_death == CROW_DROPS) {
        crow_feathers(e, (rnd() & 1) | 2);
        e->speed = 100;
        e->vspeed = 0;
        e->cr_v = rnd() & 1 ? 200 : -200;
        e->timer = 3;
    } else if (e->cr_death == CROW_PINNED) {
        crow_feathers(e, (rnd() & 3) + 3);
        e->speed = 200; // half the bolt's; its speed itself is a guess
    } else {
        crow_feathers(e, (rnd() & 3) + 5);
        e->dir = dir;
        e->speed = 600;
    }
}

static void crow_reset(void)
{
    crow_lock = -1;
    crow_hold.on = 0;
}

static void crow_struck(Enemy *e, int i, const Hit *h)
{
    e->hp -= h->damage; // it has 10 HP, every weapon does 15 or more
    game_blood(0, e->x, e->y - 200, e->z, h->dir, 15, e->floor_y);
    crow_shot(e, i, h->dir, h->weapon);
}

static int crow_step_bodies(const Enemy *e, const Body **list)
{
    static const Body body[] = { { -1, 0, 350 } };
    *list = body;
    return !crow_up(e);
}

const EnemyKind crow_kind = {
    .reset = crow_reset,
    .begin = crow_hold_tick,
    .spawn = crow_spawn,
    .tick = crow_tick,
    .struck = crow_struck,
    .step_bodies = crow_step_bodies,
};
