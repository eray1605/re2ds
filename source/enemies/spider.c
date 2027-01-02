// re2ds - spiders.
//
// Giant spider (type 0x25; overlay slot 1 at 0x8010d000, floor states in
// table 0x801132e8; docs/enemy-others.md) and the small ones (0x26). The
// spider moves by its own speed (no root motion). Variants 2..3 put it on
// the ceiling, 4..11 on a wall (init 0x8010d1ec, surface obj+0x222); there it
// has its own states (tables 0x80113334 ceiling, 0x80113364 / 0x80113394
// wall): it walks the ceiling, goes down a wall near Leon, attacks from it
// and climbs back. Shot, it loses legs; dead it falls (spider_shot).
#include <math.h>
#include <nds.h>
#include <stdint.h>
#include <stdlib.h>

#include "spider.h"
#include "acid.h"
#include "anim.h"
#include "assets.h"
#include "body.h"
#include "bursts.h"
#include "enemy.h"
#include "game.h"
#include "kinds.h"
#include "move.h"
#include "partner.h"
#include "pieces.h"
#include "pose.h"
#include "shadow.h"
#include "spiderling.h"
#include "state.h"
#include "surface.h"
#include "voice.h"

static int8_t spider_lock = -1; // the spider going between a wall and the ceiling (0x800c77f0 & 0x20)

#define SP_IDLE 0               // decides (0x8010d708; the ceiling's 0x8010e36c)
#define SP_WALK 1               // the ceiling: walks at him (0x8010d850 + the wall check 0x8010e4a8)
#define SP_MEET 3               // the ceiling: another spider is on a wall close by (state 11, 0x8010eb4c)
#define SP_WANDER 4             // (0x8010da00)
#define SP_TURN 5               // turns on the spot (0x8010db04)
#define SP_CHARGE 7             // crouches, aims, rushes, bites (0x8010dc64; the ceiling's 0x8010e678 spits)
#define SP_SPIT 8               // spits poison (0x8010df0c)
#define SP_EVADE 9              // jumps aside (0x8010e198)
#define SP_HURT 10              // flinches (0x8010fcd8)
#define SP_TO_WALL 11           // from the ceiling onto a wall (0x8010e920)
#define SP_W_DOWN 12            // on a wall: down to 3500 above him (0x8010ed40 / 0x8010ee94)
#define SP_W_PAUSE 13           // (0x8010ef78)
#define SP_W_WAIT 14            // set on a wall: until he comes (0x8010fb34)
#define SP_W_TURN 15            // the head toward his side (0x8010f050)
#define SP_W_RUSH 16            // along the wall, bites (0x8010f738)
#define SP_W_SPIT 17            // (0x8010f8dc)
#define SP_W_CLIMB 18           // head up, up the wall (0x8010f1ec)
#define SP_TO_CEILING 19        // from a wall onto the ceiling (0x8010f47c)
#define SP_FALL 21              // dying: down from the ceiling (0x80110efc)
#define SP_FALL_WALL 22         // ... off a wall (0x80111244)
#define SP_CURL 23              // ... on the floor (0x80110d10)
#define SP_BITE 20              // x1.5 (FUN_80112974): 30 HP
#define SP_SPIT_DAMAGE 20       // the acid effect 0x1d's hit (handler 32, 0x8001fa94: FUN_80043f94, 20 within 800)

enum { SPA_IDLE, SPA_HURT, SPA_WALK, SPA_SLOW, SPA_CROUCH, SPA_RUSH, SPA_STOP = 7, SPA_EVADE, SPA_SPIT = 11,
       SPA_DIE, SPA_TWITCH, SPA_CLIMB };

// health (0x801131cc) + rand & 3
static const uint8_t spider_hp[16] = { 109, 109, 109, 109, 129, 109, 109, 129, 109, 109, 109, 129, 109, 99, 109, 109 };
static const uint8_t spider_hp_easy[16] = { 79, 89, 99, 79, 49, 89, 79, 69, 89, 69, 89, 89, 99, 69, 49, 79 }; // 0x801061ec
// up a wall: turning by this a tick, at random (0x80113384)
static const int8_t sp_climb_turn[8] = { 64, -64, 64, -64, 32, -64, 64, -32 };

// The spider turns its own model: M = Rx(obj+0x74) * Ry(facing) * Rz(obj+0x78),
// like the bones. On the ceiling z 0x800: it hangs upside down, so it faces
// and walks along its facing + 0x800 (obj+0x21a) and aims at Leon mirrored
// through itself (FUN_80112114). On a wall (FUN_8010ec88) its head points
// down: an even side turns z 0x400 and the head's turn within the wall
// (obj+0x226) is about x; an odd side turns x by its facing (side * 0x400)
// and the head's turn adds to the facing (FUN_80112284).
static void spider_pose(Enemy *e)
{
    int s = wall_side(e);
    e->roll = e->tilt = 0;
    if (e->surface == SURF_CEILING) {
        e->tilt = 0x800 * 8;
    } else if (on_wall(e) && (s & 1)) {
        e->roll = (int16_t)(s * 0x400 * 8);
        e->dir = ((s * 0x400 + e->wall_head) * 8) & 32767;
    } else if (on_wall(e)) {
        e->roll = (int16_t)(e->wall_head * 8);
        e->tilt = 0x400 * 8;
        e->dir = (s * 0x400 * 8) & 32767;
    }
}

// a model-space vector in the world: Rx(roll) * Ry(dir) * Rz(tilt) * v (FUN_801122e4)
static void spider_vec(const Enemy *e, int32_t x, int32_t y, int32_t z, int32_t out[3])
{
    int32_t c = cosLerp(e->tilt), s = sinLerp(e->tilt);
    int32_t x1 = (c * x - s * y) >> 12, y1 = (s * x + c * y) >> 12;
    c = cosLerp(e->dir), s = sinLerp(e->dir);
    int32_t x2 = (c * x1 + s * z) >> 12, z2 = (c * z - s * x1) >> 12;
    c = cosLerp(e->roll), s = sinLerp(e->roll);
    out[0] = x2;
    out[1] = (c * y1 - s * z2) >> 12;
    out[2] = (s * y1 + c * z2) >> 12;
}

// the water it stands in (FUN_8004ef44, obj+0x10c), 0 = none
int32_t spider_water(const Enemy *e)
{
    int32_t water = game_effect_water(e->x, e->z);
    return water < e->floor_y ? water : 0;
}

// blood, fire, smoke at one of its parts (FUN_80112660, table 0x8011351c)
enum { SPF_HIT, SPF_BLEED, SPF_SPURT, SPF_RAPID, SPF_FIRE, SPF_FLAME, SPF_SMOKE, SPF_SMOKE2, SPF_SPLASH, SPF_9, SPF_SPARK };
static void spider_effect(const Enemy *e, int part, int kind)
{
    static const struct { uint8_t id, sub; uint16_t size; } fx[11] = {
        { 0, 25, 0x2000 }, { 0, 25, 0x2800 }, { 9, 10, 0x800 }, { 0, 9, 0x1000 }, { 0x85, 3, 0x1400 }, { 0x85, 4, 0x1000 },
        { 0x84, 15, 0xC00 }, { 0x84, 15, 0x1400 }, { 26, 0, 0x1800 }, { 0x86, 0, 0x1000 }, { 0x84, 12, 0x1000 } };
    int32_t t[3], o[3];
    if (!e->pose_valid || part >= types[e->type].model.header->num_bones)
        return;
    chain_point(&types[e->type].model, &e->pose_rot[0][0], POSE_BONES, e->pose_ofs, part, NULL, t);
    spider_vec(e, t[0], t[1], t[2], o);
    if (fx[kind].id & 0x80)
        o[1] -= 100;
    else if (e->surface == SURF_CEILING)
        o[1] += 800;
    else if (on_wall(e))
        o[0] += 400;
    game_enemy_effect(fx[kind].id & 0x7F, fx[kind].sub, e->x + o[0], e->y + o[1], e->z + o[2], fx[kind].size / 64, 0);
}

// ... at up to n of its legs, those that are there
static void spider_flames(const Enemy *e, int n, int kind)
{
    while (n-- > 0) {
        int part = (rnd() & 15) + 3;
        if (e->dark_parts >> part & 1)
            continue;
        if (kind >= 0)
            spider_effect(e, part, kind);
        spider_effect(e, part, SPF_FLAME);
    }
}

// a part of it bursts, away behind it
static void spider_burst_part(Enemy *e, int part, int up, int down, int out, int brake)
{
    Burst *b = burst_part(e, part, up, down, out, brake, 4096, 0x2f2f2f);
    if (b)
        b->dir = (int16_t)((e->dir + 16384) & 32767);
    e->dark_parts |= 1u << part; // gone too when no burst was free
}

// a leg goes, if chance has one that is there and more than two are left (FUN_80112b48)
static void spider_lose_leg(Enemy *e)
{
    if (e->sp_weapon == 14)
        return;
    int r = rnd() & 7, left = 8;
    for (int k = 0; k < 8; k++)
        left -= e->sp_lost >> k & 1;
    if (left < 3 || (e->sp_lost >> r & 1)) {
        spider_effect(e, SP_ABDOMEN, SPF_BLEED);
        return;
    }
    e->sp_lost |= 1 << r;
    for (int k = 0; k < 2; k++)
        spider_burst_part(e, SP_LEG_PART(r) + k, -120, 10, 600, -100);
    spider_effect(e, SP_LEG_PART(r), SPF_BLEED);
}

// The acid (0x80110930): the lower half of a leg drops off (0x801109dc,
// bits 0x1062), the upper one stays, smoking; both are eaten dark
static void spider_acid_leg(Enemy *e)
{
    int r = rnd() & 7, left = 8;
    for (int k = 0; k < 8; k++)
        left -= e->sp_lost >> k & 1;
    if (left >= 3 && !(e->sp_lost >> r & 1)) {
        e->sp_lost |= 1 << r;
        spider_drop_part(e, SP_LEG_PART(r) + 1);
    }
    e->sp_acid |= 1 << r;
    spider_effect(e, SP_LEG_PART(r), SPF_SMOKE2);
}

// n small ones come out of it (FUN_80112c90): only where the room has set one (FUN_8001a8b0
// copies it: room 201), and never more than 17
static void spider_brood(const Enemy *e, int variant, int n)
{
    int32_t x = e->x, y = e->y, z = e->z;
    int small = 0, side = on_wall(e) ? wall_side(e) : -1, water = spider_water(e) != 0;
    for (int k = 0; k < PARTNER_SLOT; k++)
        small += enemies[k].active && is_spiderling(&enemies[k]);
    if (!small || e->sp_weapon == 14)
        return;
    if (n > 17 - small)
        n = 17 - small;
    for (int k = PARTNER_SLOT - 1; k >= 0 && n > 0; k--) { // from the end: the scripts count from 0
        if (enemies[k].active)
            continue;
        int dir = side < 0 ? rnd() * 16 : side * 0x400 - 0x200 + rnd() * 4;
        enemy_spawn(k, TYPE_SPIDERLING, 0x2000 | variant | water, e->voice, x, y, z, (int16_t)(dir & 0xFFF));
        enemies[k].floor_y = e->floor_y;
        n--;
    }
}

// its steps by the animations' marks (0x80112f0c, flag 0x100000), and the spit (FUN_800159c8)
static void spider_steps(Enemy *e)
{
    static const uint8_t keys[16][4] = { { 99, 99, 99, 99 }, { 0, 4, 99, 99 }, { 0, 8, 99, 99 }, { 1, 18, 99, 99 },
        { 99, 99, 99, 99 }, { 1, 3, 99, 99 }, { 3, 7, 99, 99 }, { 3, 8, 12, 13 }, { 99, 99, 99, 99 }, { 99, 99, 99, 99 },
        { 99, 99, 99, 99 }, { 99, 99, 99, 99 }, { 99, 99, 99, 99 }, { 99, 99, 99, 99 }, { 0, 17, 30, 99 }, { 10, 16, 30, 99 } };
    static const uint8_t sounds[3] = { 8, 9, 8 }; // 0x80113560
    if (e->anim == SPA_SPIT && e->key == 5)
        sound_at(e, SND_SPIDER_SPIT);
    for (int k = 0; k < 4 && e->anim < 16; k++)
        if (keys[e->anim][k] == e->key) {
            sound_at(e, spider_water(e) ? SND_SPIDER_WADE : sounds[e->sp_step % 3]);
            e->sp_step = (e->sp_step + 1) % 3;
        }
}

// how far its foot went (0x80111ff4): the steps' length; none without that leg
static void spider_foot(Enemy *e)
{
    int32_t t[3];
    if (!e->pose_valid)
        return;
    chain_point(&types[e->type].model, &e->pose_rot[0][0], POSE_BONES, e->pose_ofs, SP_FOOT, NULL, t);
    int32_t c = cosLerp(e->dir), s = sinLerp(e->dir), x = (c * t[0] + s * t[2]) >> 12, z = (c * t[2] - s * t[0]) >> 12;
    float dx = (float)(x - e->sp_fx), dz = (float)(z - e->sp_fz);
    e->sp_walk = (e->sp_lost & 1 << 4) || (!e->sp_fx && !e->sp_fz) ? 0 : (int16_t)sqrtf(dx * dx + dz * dz);
    e->sp_fx = (int16_t)x;
    e->sp_fz = (int16_t)z;
}

// on a wall: dist along where its head points
static void spider_crawl(Enemy *e, int32_t dist)
{
    int32_t w[3];
    spider_vec(e, dist, 0, 0, w);
    e->x += w[0];
    e->y += w[1];
    e->z += w[2];
}

// where it aims: Leon, or on the ceiling Leon mirrored through it
static void spider_aim(const Enemy *e, const EnemyTarget *p, int32_t *x, int32_t *z)
{
    int up = e->surface != SURF_FLOOR;
    *x = up ? 2 * e->x - p->x : p->x;
    *z = up ? 2 * e->z - p->z : p->z;
}

// 0 within +-rate, else rate to his side (FUN_80112114 / FUN_80014fb4)
static int spider_turn(const Enemy *e, const EnemyTarget *p, int rate)
{
    int32_t x, z;
    spider_aim(e, p, &x, &z);
    int diff = ((angle_to(e, x, z) - e->dir + 16384) & 32767) - 16384;
    return diff >= -rate * 8 && diff < rate * 8 ? 0 : diff > 0 ? rate * 8 : -rate * 8;
}

static int spider_cone(const Enemy *e, const EnemyTarget *p, int half)
{
    int32_t x, z;
    spider_aim(e, p, &x, &z);
    return in_cone(e, x, z, half);
}

// along dir (+ 0x800 on the ceiling) against the walls of its own height
static int spider_move(Enemy *e, int i, int dir, int32_t dist)
{
    int32_t floor_y = e->floor_y;
    if (e->surface == SURF_CEILING) {
        dir += 16384;
        e->floor_y = e->y;
    }
    int moved = move_dir(e, i, (int16_t)(dir & 32767), dist);
    e->floor_y = floor_y;
    return moved;
}

// On a wall: the turn from straight out of the wall (side * 0x400) toward
// Leon, 0 within +-rate, else +-rate (FUN_801125b8 / FUN_80014fb4)
static int spider_wall_aim(const Enemy *e, const EnemyTarget *p, int rate)
{
    int u = (rate + angle_re2(p->x - e->x, p->z - e->z) - wall_side(e) * 0x400) & 0xFFF;
    return u < 2 * rate ? 0 : u > 0x800 ? -rate : rate;
}

// turns the head within the wall (FUN_80112284: side 0 the other way)
static void spider_wall_turn(Enemy *e, int t)
{
    if (wall_side(e) == 0)
        t = -t;
    e->wall_head = (int16_t)((e->wall_head + t) & 0xFFF);
    spider_pose(e);
}

static const RoomBox *spider_box(const Enemy *e)
{
    int n;
    const RoomBox *boxes = game_room_boxes(&n);
    return e->wall_box > 0 && e->wall_box <= n ? &boxes[e->wall_box - 1] : NULL;
}

// within 2500 of the end of side s of its wall box the head's turn `head`
// points to? (FUN_80112390)
static int spider_wall_end(const Enemy *e, int s, int head)
{
    const RoomBox *b = spider_box(e);
    if (!b)
        return 1;
    if (!(s & 1))
        return (head & 0xFFF) == 0x400 ? e->z > box_face(b, 3) - 2500 : e->z < box_face(b, 1) + 2500;
    return ((head - 0x400 + s * 0x400) & 0xFFF) != 0x400 ? e->x > box_face(b, 0) - 2500 : e->x < box_face(b, 2) + 2500;
}

// Leon within 3000 of the wall's plane (FUN_80112454)
static int spider_wall_near(const Enemy *e, const EnemyTarget *p, int side)
{
    const RoomBox *b = spider_box(e);
    if (!b)
        return 0;
    int32_t d = (side & 1 ? p->z : p->x) - box_face(b, side);
    return abs(d) < 3000;
}

// a box with a flag of mask within r on its height's floor level (FUN_80048964)
static int spider_box_near(const Enemy *e, int32_t r, uint16_t mask)
{
    int n;
    const RoomBox *boxes = game_room_boxes(&n);
    for (int b = 0; b < n; b++)
        if (box_near(&boxes[b], e->x, e->z, r, level_bit(e->y), mask))
            return 1;
    return 0;
}

// the wall it faces, of a box with flag 0x400 within 800 (FUN_801121a0):
// its side + 1, 0 = none; the box goes to wall_box
static int spider_find_wall(Enemy *e)
{
    int n;
    const RoomBox *boxes = game_room_boxes(&n);
    int level = -e->y / 1800;
    int want = (((e->dir >> 3) + 0x200) & 0xC00) >> 10;
    for (int b = 0; b < n; b++) {
        if (!box_near(&boxes[b], e->x, e->z, 800, level_bit(e->y), BOX_ENEMY))
            continue;
        if (box_side(&boxes[b], e->x, e->z) == want && (uint32_t)(level < 0 ? 0 : level) <= boxes[b].floors) {
            e->wall_box = b + 1;
            return want + 1;
        }
    }
    return 0;
}

// onto a wall, head down (FUN_8010ec88)
static void spider_on_wall(Enemy *e, int side)
{
    e->surface = SURF_WALL + side;
    e->wall_head = 0;
    spider_pose(e);
    set_anim(e, SET_GAIT, SPA_IDLE, 0);
}

static void spider_spawn(Enemy *e)
{
    e->floor_y = e->y;
    if (is_spiderling(e)) {
        spiderling_spawn(e);
        return;
    }
    e->hp = (easy() ? spider_hp_easy : spider_hp)[rnd() & 15] + (rnd() & 3);
    e->sp_zone = 6;
    set_anim(e, SET_GAIT, SPA_IDLE, rnd() & 15);
    new_state(e, SP_IDLE);
    int v = e->flags & 0xF;
    if (v == 2 || v == 3) {
        e->surface = SURF_CEILING;
        e->top_y = e->y + 1250;
        spider_pose(e);
    } else if (v >= 4 && v <= 11) {
        int side = (v - 4) >> 1;
        int level = (e->flags >> 4) & 0xF;
        e->dir = (side * 0x400 * 8) & 32767;
        e->top_y = level ? level * -1800 + 1250 : -3960;
        spider_find_wall(e);
        spider_on_wall(e, side);
        new_state(e, SP_W_WAIT);
    }
}

static void spider_hurts(Enemy *e, const EnemyTarget *p, int damage)
{
    if (p->partner) { // 0x801059ec, then thrown (0x80105e28)
        partner_bitten(e, damage);
        return;
    }
    if (game_player_damage(damage) == 2)
        game_player_killed();
    else
        game_player_hurt(((p->dir - e->dir + 8192) & 32767) < 16384 ? 2 : 1);
}

// its poison reaches him (the spit flies as an effect on the PS1, FUN_80112828)
void spider_poison(Enemy *e, const EnemyTarget *p)
{
    game_blood(1, p->x, p->y - 1500, p->z, e->dir, 20, p->y);
    spider_hurts(e, p, SP_SPIT_DAMAGE);
    if (p->partner)
        partner_poison = 1; // the effect on her (0x8001fb54): only her animations show it
    else
        game_player_poison(); // the spit's effect has bit 8 of byte 30 (0x8001fae8)
}

// the spiders' (palette row 1)
static void spider_spit(Enemy *e, int sub, int dir_re2, int32_t floor_y)
{
    int32_t o[3];
    spider_vec(e, 1000, -300, -100, o); // part 0 sits about 300 off its surface
    acid_throw(e, sub | 1 << 3, dir_re2, e->x + o[0], e->y + o[1], e->z + o[2], floor_y);
}

// Leon, or else the partner, within reach and 4300 in height (FUN_80112a64)
static int spider_bites(Enemy *e, int32_t reach)
{
    EnemyTarget her = leon_now;
    const Enemy *a = &enemies[PARTNER_SLOT];
    her.x = a->x;
    her.y = a->y;
    her.z = a->z;
    her.dir = a->dir;
    her.can_grab = a->active && a->following && !a->follow_safe;
    her.partner = 1;
    for (int k = 0; k < 2; k++) {
        const EnemyTarget *p = k ? &her : &leon_now;
        float dx = (float)(p->x - e->x), dz = (float)(p->z - e->z);
        if (!p->can_grab || abs(p->y - e->y) >= 0x10CC || dx * dx + dz * dz >= (float)reach * reach)
            continue;
        spider_hurts(e, p, SP_BITE);
        sound_at(e, SND_SPIDER_BITE);
        return 1;
    }
    return 0;
}

// The ceiling's walk (0x8010e4a8) near a wall: by a box with flag 0x200 (a
// stretch the spiders keep off) nothing; by one with flag 0x400 within 800,
// if no spider is going between a wall and the ceiling and its wait is over
// (obj+0x232), onto the wall it faces, when that wall goes on 2500 both ways
// and Leon is within 3000 of it; otherwise it wanders off. Another spider on a
// wall within 2500 (the one the init noted, obj+0x240, FUN_80019ebc) comes
// first: state 11 (SP_MEET).
static void spider_wall_check(Enemy *e, int i, const EnemyTarget *p)
{
    if (spider_box_near(e, 800, BOX_CLIMB) || !spider_box_near(e, 800, BOX_ENEMY))
        return;
    for (int k = 0; k < MAX_ENEMIES; k++) {
        const Enemy *o = &enemies[k];
        if (k == i || !present(o) || !is_spider(o) || is_spiderling(o) || o->state >= ST_DYING || !on_wall(o))
            continue;
        float dx = (float)(o->x - e->x), dz = (float)(o->z - e->z);
        if (dx * dx + dz * dz < 2500.0f * 2500.0f) {
            // its turn, taken once (FUN_80014fb4(other, 0x40)): 0 when the other is within
            // +-0x40 ahead, else 0x40 a tick to its side
            EnemyTarget other = *p;
            other.x = o->x;
            other.z = o->z;
            int t = spider_turn(e, &other, 0x40);
            e->turn_rate = (int16_t)t;
            new_state(e, SP_MEET);
            return;
        }
    }
    if (e->climb_wait || spider_lock >= 0) {
        new_state(e, SP_WANDER);
        return;
    }
    int side = spider_find_wall(e) - 1;
    if (side < 0 || spider_wall_end(e, side, 0x400) || spider_wall_end(e, side, 0xC00) || !spider_wall_near(e, p, side))
        return;
    spider_lock = (int8_t)i;
    new_state(e, SP_TO_WALL);
    e->timer2 = (int16_t)side;
}

// States floor and ceiling share. 1 if it was one of them.
static int spider_common(Enemy *e, int i, const EnemyTarget *p, uint32_t d)
{
    int up = e->surface == SURF_CEILING;
    switch (e->state) {
    case SP_WALK: // 0x8010d850: anim 2, turning 48, its foot's way + 100 a tick (0x80113310)
        if (e->sub == 0) {
            set_anim(e, SET_GAIT, SPA_WALK, 0);
            e->timer = rnd() & 0x2E;
            e->sub = 1;
        }
        e->dir = (e->dir + spider_turn(e, p, 48)) & 32767;
        anim_step(e, NULL);
        spider_move(e, i, e->dir, e->sp_walk + 100);
        if (e->timer-- <= 0 || (!up && d < 1500))
            new_state(e, SP_IDLE);
        if (up)
            spider_wall_check(e, i, p);
        return 1;
    case SP_WANDER: // 0x8010da00: anim 3, turning +-0x18 on the spot for up to 63 ticks
        if (e->sub == 0) {
            set_anim(e, SET_GAIT, SPA_SLOW, 0);
            e->timer = (rnd() + 10) & 0x3F;
            e->turned = (rnd() & 1) ? 0x18 * 8 : -0x18 * 8;
            e->sub = 1;
        }
        e->dir = (e->dir + e->turned) & 32767;
        anim_step(e, NULL);
        if (e->timer-- <= 0)
            new_state(e, SP_IDLE);
        return 1;
    case SP_TURN: { // 0x8010db04: anim 2, 0x80 a tick, 60..91 ticks at most
        if (e->sub == 0) {
            set_anim(e, SET_GAIT, SPA_WALK, 0);
            e->timer = (rnd() & 0x1F) + 60;
            e->sub = 1;
        }
        int delta = spider_turn(e, p, 0x80);
        e->dir = (e->dir + delta) & 32767;
        anim_step(e, NULL);
        if (e->sub == 2)
            new_state(e, SP_IDLE);
        else if (e->timer-- <= 0 || delta == 0)
            e->sub = 2;
        return 1;
    }
    case SP_SPIT: // 0x8010df0c: anim 11, the poison at once: sub obj+0x222 (0 floor, 1 ceiling), along
                  // its facing + obj+0x21a; no turning
        if (e->sub == 0) {
            set_anim(e, SET_GAIT, SPA_SPIT, 0);
            spider_spit(e, up, (e->dir / 8 + (up ? 0x800 : 0)) & 0xFFF, e->floor_y);
            e->sub = 1;
        }
        if (anim_step(e, NULL)) {
            e->cooldown = 15;
            new_state(e, SP_IDLE);
        }
        return 1;
    case SP_EVADE: // 0x8010e198: jumps aside at 400..463 (anim 8)
        if (e->sub == 0) {
            set_anim(e, SET_GAIT, SPA_EVADE, 0);
            e->push_dir = (angle_to(e, p->x, p->z) + (rnd() << 3) + ((rnd() & 1) ? 0x800 * 8 : 0) + 0x380 * 8) & 32767;
            e->speed = (rnd() & 0x3F) + 400;
            e->sub = 1;
        }
        e->dir = (e->dir + spider_turn(e, p, 0x60)) & 32767;
        spider_move(e, i, (int16_t)(e->push_dir - (up ? 16384 : 0)), e->speed);
        if (anim_step(e, NULL))
            new_state(e, SP_IDLE);
        return 1;
    case SP_HURT: { // 0x8010fcd8: anim 1; near or stabbed it jumps aside, else by chance (0x80113410)
        static const uint8_t next[8] = { SP_WALK, SP_EVADE, SP_WALK, SP_EVADE, SP_WALK, SP_TURN, SP_WALK, SP_TURN };
        if (anim_step(e, NULL))
            new_state(e, e->sp_near ? SP_EVADE : next[rnd() & 7]);
        return 1;
    }
    }
    return 0;
}

// up there: the states the floor has not (or has otherwise)
static int spider_ceiling(Enemy *e, int i, const EnemyTarget *p, uint32_t d)
{
    switch (e->state) {
    case SP_IDLE: { // 0x8010e36c
        if (e->sub == 0) {
            set_anim(e, SET_GAIT, SPA_IDLE, 0);
            e->timer = (rnd() + 10) & 0x1F;
            e->sub = 1;
        }
        anim_step(e, NULL);
        int next = -1, facing = !spider_turn(e, p, 0x80), chance = (0x340 >> (rnd() & 15)) & 1;
        if (e->timer-- <= 0)
            next = (rnd() & 1) ? SP_WANDER : SP_WALK;
        if (p->noise & NOISE_SHOT)
            next = (rnd() & 1) ? SP_TURN : SP_EVADE;
        if (!e->cooldown && d > 3000 && d < 7500)
            next = facing && chance ? SP_CHARGE : SP_WALK;
        if (!e->cooldown && d < 3000 && facing)
            next = chance ? SP_SPIT : SP_CHARGE;
        if (next >= 0)
            new_state(e, next);
        return 1;
    }
    case SP_MEET: // 0x8010eb4c: anim 2, its turn each tick, walking on, 60 ticks; then decides
        if (e->sub == 0) {
            set_anim(e, SET_GAIT, SPA_WALK, 0);
            e->timer = 60;
            e->sub = 1;
        }
        e->dir = (e->dir + e->turn_rate) & 32767;
        anim_step(e, NULL);
        spider_move(e, i, e->dir, e->sp_walk + 100);
        if (--e->timer <= 0)
            new_state(e, SP_IDLE);
        return 1;
    case SP_CHARGE: // 0x8010e678: creeps, aims, rushes along the ceiling dripping poison
        switch (e->sub) {
        case 0:
            set_anim(e, SET_GAIT, SPA_CROUCH, 0);
            e->sub = 1;
            // fall through
        case 1:
            spider_move(e, i, e->dir, 100);
            if (anim_step(e, NULL)) {
                set_anim(e, SET_GAIT, SPA_RUSH, 0);
                e->timer = (rnd() & 0x1F) + 0x2D;
                e->sub = 2;
            }
            break;
        case 2: { // aims (0x40)
            int t = spider_turn(e, p, 0x40);
            e->dir = (e->dir + t) & 32767;
            anim_step(e, NULL);
            if (!t) {
                e->timer = (rnd() & 0x1F) + 10;
                e->timer2 = 1;
                e->sub = 3;
            } else if (e->timer-- <= 0) {
                e->sub = 4;
            }
            break;
        }
        case 3: { // 300 a tick, a drop every 12 ticks
            e->dir = (e->dir + spider_turn(e, p, 0x10)) & 32767;
            int moved = spider_move(e, i, e->dir, 300);
            anim_step(e, NULL);
            if (--e->timer2 <= 0) {
                sound_at(e, SND_SPIDER_SPIT);
                spider_spit(e, 2, e->dir / 8, e->floor_y); // 0x8a: sub 2, it falls straight down
                e->timer2 = 12;
            }
            if (e->timer-- <= 0 || !spider_cone(e, p, 0x200) || !moved)
                e->sub = 4;
            break;
        }
        case 4:
            set_anim(e, SET_GAIT, SPA_STOP, 0);
            e->sub = 5;
            // fall through
        case 5:
            spider_move(e, i, e->dir, 100);
            if (anim_step(e, NULL)) {
                e->cooldown = 60;
                new_state(e, SP_IDLE);
            }
            break;
        }
        return 1;
    case SP_TO_WALL: { // 0x8010e920: turns to the wall (0x18 a tick) and goes over its edge (anim 14)
        int want = (e->timer2 * 0x400 * 8) & 32767;
        if (e->sub == 0) {
            set_anim(e, SET_GAIT, SPA_SLOW, 0);
            e->sub = 1;
        }
        if (e->sub == 1) {
            int diff = ((want - e->dir + 16384) & 32767) - 16384;
            if (abs(diff) <= 0x18 * 8) {
                e->dir = want;
                set_anim(e, SET_GAIT, SPA_CLIMB, 0);
                e->sub = 2;
            } else {
                e->dir = (e->dir + (diff > 0 ? 0x18 : -0x18) * 8) & 32767;
            }
            anim_step(e, NULL);
            return 1;
        }
        spider_move(e, i, e->dir, 25);
        if (anim_step(e, NULL)) {
            // 450 on, 1250 down: on the wall (here onto its face), head down
            int side = e->timer2;
            const RoomBox *b = spider_box(e);
            int a = (e->dir + 16384) & 32767;
            e->x += (450 * cosLerp(a)) >> 12;
            e->z -= (450 * sinLerp(a)) >> 12;
            if (b && (side & 1))
                e->z = box_face(b, side);
            else if (b)
                e->x = box_face(b, side);
            e->y += 1250;
            e->top_y = e->y;
            spider_on_wall(e, side);
            if (spider_lock == i)
                spider_lock = -1;
            new_state(e, SP_W_DOWN);
        }
        return 1;
    }
    }
    return 0;
}

// on a wall
static void spider_wall(Enemy *e, int i, const EnemyTarget *p, uint32_t d)
{
    switch (e->state) {
    case SP_W_DOWN: // 0x8010ed40 / 0x8010ee94: down to 3500 above him, 100 a tick
        if (e->sub == 0) {
            int32_t dy = p->y - e->y, water = spider_water(e);
            e->timer = dy > 0xDAC ? (dy - 0xDAC) / 100 : 0;
            if (e->timer && water) // not nearer than 2200 to water
                e->timer = water > e->y + 0x898 ? (water - e->y - 0x898) / 100 : 0;
            if (!e->timer) {
                new_state(e, SP_W_PAUSE);
                e->sub = 1;
                e->timer = (rnd() & 0xF) + 30;
                anim_step(e, NULL);
                break;
            }
            e->timer += rnd() & 3;
            set_anim(e, SET_GAIT, SPA_WALK, 0);
            e->sub = 1;
        }
        anim_step(e, NULL);
        if (e->timer > 0) {
            spider_crawl(e, 100);
            e->timer--;
        }
        if (e->timer <= 0) {
            new_state(e, SP_W_PAUSE);
            e->timer = (rnd() & 0xF) + 0xF;
        }
        break;
    case SP_W_PAUSE: // 0x8010ef78
        if (e->sub == 0) {
            set_anim(e, SET_GAIT, SPA_IDLE, 0);
            e->sub = 1;
        }
        anim_step(e, NULL);
        if (--e->timer <= 0)
            new_state(e, d < 3000 && ((0x340 >> (rnd() & 15)) & 1) ? SP_W_SPIT : SP_W_TURN);
        break;
    case SP_W_WAIT: // 0x8010fb34: within 7200, or he is near its wall
        anim_step(e, NULL);
        if (d < 0x1C20 || spider_wall_near(e, p, wall_side(e)))
            new_state(e, d < 3000 ? SP_W_SPIT : SP_W_TURN);
        break;
    case SP_W_TURN: // 0x8010f050: the head to his side (+-0x400), 0x20 a tick
        switch (e->sub) {
        case 0: {
            int t = spider_wall_aim(e, p, 0x20);
            if (!t) {
                new_state(e, SP_W_SPIT);
                return;
            }
            e->turned = (int16_t)t;
            e->speed = (t > 0) != (wall_side(e) == 0) ? 0x400 : 0xC00; // the head's goal
            e->sub = 1;
        }
            // fall through
        case 1:
            e->timer = (rnd() & 0xF) + 0xF;
            set_anim(e, SET_GAIT, SPA_WALK, e->key);
            e->sub = 2;
            // fall through
        case 2:
            spider_wall_turn(e, e->turned);
            anim_step(e, NULL);
            if (e->wall_head == e->speed) {
                new_state(e, SP_W_RUSH);
            } else if (--e->timer <= 0) {
                e->timer = (rnd() & 0xF) + 1;
                set_anim(e, SET_GAIT, SPA_IDLE, 0);
                e->sub = 3;
            }
            break;
        case 3:
            anim_step(e, NULL);
            if (--e->timer <= 0)
                e->sub = 1;
            break;
        }
        break;
    case SP_W_RUSH: // 0x8010f738: 300 a tick along the wall; bites within 2000 (0x10cc in height)
        switch (e->sub) {
        case 0:
            set_anim(e, SET_GAIT, SPA_CROUCH, 0);
            e->sub = 1;
            // fall through
        case 1:
            if (anim_step(e, NULL)) {
                set_anim(e, SET_GAIT, SPA_RUSH, 0);
                e->sub = 2;
            }
            break;
        case 2:
            spider_crawl(e, 300);
            anim_step(e, NULL);
            if (spider_bites(e, 2000)) {
                e->sub = 3;
            } else if (spider_wall_end(e, wall_side(e), e->wall_head)) {
                e->sub = 3;
            }
            if (e->sub == 3)
                set_anim(e, SET_GAIT, SPA_STOP, 0);
            break;
        case 3:
            if (anim_step(e, NULL)) {
                e->timer2 = 0;
                new_state(e, SP_W_CLIMB);
            }
            break;
        }
        break;
    case SP_W_SPIT: // 0x8010f8dc: turns the head 0x40 a tick for 16 at most, spits
        switch (e->sub) {
        case 0:
            e->timer = 0x10;
            set_anim(e, SET_GAIT, SPA_HURT, 0);
            e->sub = 1;
            // fall through
        case 1: {
            int t = spider_wall_aim(e, p, 0x40);
            spider_wall_turn(e, t);
            anim_step(e, NULL);
            if (!t || --e->timer <= 0) { // 0x88 / 0x89 (within 3000: sub 1), along FUN_8010fa94's facing
                set_anim(e, SET_GAIT, SPA_SPIT, 0);
                int16_t h = wall_side(e) ? e->wall_head : (int16_t)-e->wall_head;
                spider_spit(e, d < 3000 ? 1 : 0, (wall_side(e) * 0x400 + h - (h >> 2)) & 0xFFF, e->floor_y);
                e->sub = 2;
            }
            break;
        }
        case 2:
            if (anim_step(e, NULL)) {
                e->timer2 = 0;
                new_state(e, SP_W_CLIMB);
            }
            break;
        }
        break;
    case SP_W_CLIMB: // 0x8010f1ec: the head up (turning at random; 0x40 after a hit), up to the top
        switch (e->sub) {
        case 0:
            e->turned = e->timer2 ? 0x40 : sp_climb_turn[rnd() & 7];
            e->sub = 1;
            // fall through
        case 1:
            e->timer = e->timer2 ? -1 : (rnd() & 0xF) + 0xF;
            set_anim(e, SET_GAIT, abs(e->turned) == 32 ? SPA_WALK : SPA_HURT, e->key);
            e->sub = 2;
            // fall through
        case 2: {
            int r = abs(e->turned);
            spider_wall_turn(e, e->turned);
            anim_step(e, NULL);
            if (((e->wall_head + r - 0x800) & 0xFFF) <= 2 * r) {
                e->sub = spider_lock < 0 ? 5 : 4;
                set_anim(e, SET_GAIT, SPA_IDLE, 0);
            } else if (e->timer > 0 && --e->timer == 0) {
                e->timer = (rnd() & 0xF) + 0xF;
                set_anim(e, SET_GAIT, SPA_IDLE, 0);
                e->sub = 3;
            }
            break;
        }
        case 3:
            anim_step(e, NULL);
            if (--e->timer <= 0)
                e->sub = 1;
            break;
        case 4: // another is going up or down: waits
            anim_step(e, NULL);
            if (spider_lock < 0)
                e->sub = 5;
            break;
        case 5:
            e->wall_head = 0x800;
            spider_pose(e);
            spider_lock = (int8_t)i;
            set_anim(e, SET_GAIT, SPA_WALK, 0);
            e->sub = 6;
            // fall through
        case 6:
            spider_crawl(e, 100);
            anim_step(e, NULL);
            if (e->y <= e->top_y) {
                e->y = e->top_y;
                new_state(e, SP_TO_CEILING);
            }
            break;
        }
        break;
    case SP_TO_CEILING: // 0x8010f47c: over the edge (anim 14, 25 a tick up), then 1225 into the room
        if (e->sub == 0) {
            set_anim(e, SET_GAIT, SPA_IDLE, 0);
            e->sub = 1;
        }
        if (e->sub == 1) { // not while another hangs there within 2500
            for (int k = 0; k < MAX_ENEMIES; k++) {
                const Enemy *o = &enemies[k];
                float dx = (float)(o->x - e->x), dz = (float)(o->z - e->z);
                if (k != i && present(o) && is_spider(o) && o->state < ST_DYING && o->surface == SURF_CEILING &&
                    dx * dx + dz * dz < 2501.0f * 2501.0f) {
                    anim_step(e, NULL);
                    return;
                }
            }
            set_anim(e, SET_GAIT, SPA_CLIMB, 0);
            e->sub = 2;
        }
        e->y -= 25;
        if (anim_step(e, NULL)) {
            e->dir = ((wall_side(e) * 0x400 + 0x800) * 8) & 32767;
            e->surface = SURF_CEILING;
            spider_pose(e);
            e->y = e->top_y - 1250;
            e->wall_box = 0;
            e->climb_wait = 150;
            spider_move(e, i, e->dir, 1225);
            if (spider_lock == i)
                spider_lock = -1;
            new_state(e, SP_IDLE);
        }
        break;
    default:
        anim_step(e, NULL);
        break;
    }
}

// The abdomen bursts (0x80111814) and small ones come out
static void spider_burst(Enemy *e)
{
    spider_effect(e, SP_ABDOMEN, SPF_BLEED);
    spider_burst_part(e, SP_ABDOMEN, -240, 15, 0, 0);
    spider_effect(e, SP_ABDOMEN, SPF_BLEED);
    for (int k = 0; k < 4; k++)
        spider_effect(e, SP_ABDOMEN, SPF_SPURT);
    spider_brood(e, 2, (rnd() & 3) + 6);
}

static int spider_heavy(int weapon) { return (weapon >= 5 && weapon <= 9) || weapon == 17; } // magnums, shotguns, rockets
static int spider_fire(int weapon) { return weapon == 9 || weapon == 10 || weapon == 16; }

// on the floor or in the water: the splash (0x80110ff8), and fire goes out (kind 7)
static void spider_lands(Enemy *e)
{
    e->y = e->floor_y;
    e->vspeed = 0;
    e->surface = SURF_FLOOR;
    e->wall_box = 0;
    int32_t water = spider_water(e);
    sound_at(e, water ? SND_SPIDER_SPLASH : SND_SPIDER_LAND);
    if (!water)
        return;
    static const int16_t at[8][2] = { { 0, 0 }, { 250, 500 }, { 250, -500 }, { 500, 1000 }, { 500, -1000 }, { 750, 500 },
                                      { 750, -500 }, { 1000, 0 } }; // 0x801134ac
    for (int k = 0; k < 8; k++)
        game_enemy_effect(26, 0, e->x + at[k][0], water, e->z + at[k][1], 0x2000 / 64, e->dir / 8);
    e->sp_float = 1;
    if (spider_fire(e->sp_weapon))
        spider_effect(e, 0, SPF_SMOKE2);
}

// Dying (routine 3). From the ceiling it drops upright, 40 a tick more each tick (0x80110efc),
// off a wall as it hangs from 480 on (0x80111244) and turns over below; its legs curl up
// (anim 12) and at that move's mark it is dead (routine 7).
static void spider_dying(Enemy *e)
{
    switch (e->state == ST_DYING ? e->sub : 0) {
    case SP_FALL:
        if (e->key < 180)
            anim_step(e, NULL);
        e->y += e->vspeed;
        e->vspeed += 40;
        if (e->y >= e->floor_y) {
            spider_lands(e);
            e->sub = SP_CURL;
        }
        break;
    case SP_FALL_WALL:
        anim_step(e, NULL);
        e->y += e->vspeed;
        e->vspeed += 40;
        if (e->y + 400 >= e->floor_y) {
            int s = wall_side(e);
            int dir = -(e->wall_head + ((s & 1) ? s * 0x400 : 0));
            spider_lands(e);
            spider_pose(e);
            e->dir = (dir * 8) & 32767;
            set_anim(e, SET_GAIT, SPA_DIE, 9);
            e->sub = SP_CURL;
        }
        break;
    case SP_CURL:
        anim_step(e, NULL);
        if (e->key < (e->lie_alt ? 12 : 180))
            break;
        if (!e->lie_alt && !e->sp_corpse) { // 1 HP: another shot opens it
            e->hp = 1;
            e->sp_corpse = 1;
        }
        if (!e->sp_float && spider_water(e))
            e->sp_float = 3;
        e->state = ST_DEAD;
        e->sub = 0;
        break;
    }
}

// Dead (routine 7, 0x80111c7c): every 30..61 ticks it twitches (anim 13). Its blood spreads
// (0x80111d6c); in water it goes under, comes up and bobs (0x80111e9c).
void spider_dead(Enemy *e, int i)
{
    static const int8_t bob[8] = { 0, 8, 16, 32, 32, 16, 8, 0 }; // 0x80113514
    if (e->sub == 0) {
        if (anim_step(e, NULL)) {
            e->sub = 1;
            e->timer = (rnd() & 0x1F) + 30;
        }
    } else if (--e->timer <= 0) {
        set_anim(e, SET_GAIT, SPA_TWITCH, 0);
        e->sub = 0;
    }
    int32_t water = spider_water(e);
    if (!e->sub2) {
        e->sub2 = 1;
        if (!water) {
            enemy_set_shadow(i, 0xbf, 0x10, 0xbf, shadows[i].w ? shadows[i].w : 800, shadows[i].h ? shadows[i].h : 800, 0, 0);
            shadows[i].pool = 90;
        }
    }
    if (!water || !e->sp_float)
        return;
    if (e->sp_float == 1) {
        e->sp_float = 2;
        e->vspeed = 140;
        e->speed = 0;
    }
    if (e->sp_float == 2) {
        e->speed += e->vspeed;
        e->y = water + e->speed + 70;
        e->vspeed -= 15;
        if (e->vspeed > 0) {
            if (e->y >= e->floor_y) {
                e->y = e->floor_y;
                e->vspeed = 0;
            }
        } else {
            if (e->vspeed < -70)
                e->vspeed = -70;
            if (e->y <= water) {
                e->y = water;
                e->sp_float = 3;
            }
        }
    } else {
        e->y = water + 70 + bob[(e->timer2++ & 63) >> 3];
    }
}

static void spider_tick(Enemy *e, int i, const EnemyTarget *p, uint32_t d)
{
    if (is_spiderling(e)) {
        spiderling_tick(e, i, p, d);
        return;
    }
    if (e->cooldown)
        e->cooldown--;
    if (e->climb_wait)
        e->climb_wait--;
    if (e->sp_fire)
        e->sp_fire--;
    if (e->state == ST_DYING) {
        spider_dying(e);
        return;
    }
    spider_foot(e);
    if (off_floor(e))
        e->floor_y = p->y;
    if (on_wall(e)) {
        spider_wall(e, i, p, d);
        spider_steps(e);
        return;
    }
    if ((e->surface == SURF_CEILING && spider_ceiling(e, i, p, d)) || spider_common(e, i, p, d)) {
        spider_steps(e);
        return;
    }
    switch (e->state) {
    case SP_IDLE: { // 0x8010d708: the later of these wins
        if (e->sub == 0) {
            set_anim(e, SET_GAIT, SPA_IDLE, 0);
            e->timer = (rnd() + 10) & 0x1F;
            e->sub = 1;
        }
        anim_step(e, NULL);
        int next = -1, facing = !spider_turn(e, p, 0x80);
        if (e->timer-- <= 0)
            next = (rnd() & 1) ? SP_WANDER : SP_WALK;
        if (d < 8000 && spider_turn(e, p, 0x400))
            next = SP_TURN;
        if (p->noise & NOISE_SHOT)
            next = (rnd() & 1) ? SP_TURN : SP_EVADE;
        if (!e->cooldown && facing) {
            if (d > 3000 && d < 7500)
                next = SP_CHARGE;
            if (d > 1000 && d < 6000)
                next = (0x340 >> (rnd() & 15)) & 1 ? SP_SPIT : SP_CHARGE;
        }
        if (next >= 0)
            new_state(e, next);
        break;
    }
    case SP_CHARGE: // 0x8010dc64
        switch (e->sub) {
        case 0: // crouches (anim 4), creeping on
            set_anim(e, SET_GAIT, SPA_CROUCH, 0);
            e->sub = 1;
            // fall through
        case 1:
            spider_move(e, i, e->dir, 100);
            if (anim_step(e, NULL)) {
                set_anim(e, SET_GAIT, SPA_RUSH, 0);
                e->timer = (rnd() & 0x1F) + 20;
                e->sub = 2;
            }
            break;
        case 2: { // aims (0x40 a tick)
            int delta = spider_turn(e, p, 0x40);
            e->dir = (e->dir + delta) & 32767;
            anim_step(e, NULL);
            if (delta == 0) {
                set_anim(e, SET_GAIT, SPA_RUSH, 0);
                e->timer = (rnd() & 0x1F) + 10;
                e->sub = 3;
            } else if (e->timer-- <= 0) {
                e->sub = 4;
            }
            break;
        }
        case 3: { // rushes at 300, turning 0x10, until it runs into something
            turn_toward(e, p->x, p->z, 0x10);
            int moved = spider_move(e, i, e->dir, 300);
            anim_step(e, NULL);
            if (spider_bites(e, 1500) || e->timer-- <= 0 || !moved || spider_turn(e, p, 0x200))
                e->sub = 4;
            break;
        }
        case 4: // stops (anim 7)
            set_anim(e, SET_GAIT, SPA_STOP, 0);
            e->sub = 5;
            // fall through
        case 5:
            spider_move(e, i, e->dir, 100);
            if (anim_step(e, NULL)) {
                e->cooldown = 15;
                new_state(e, SP_IDLE);
            }
            break;
        }
        break;
    default:
        anim_step(e, NULL);
        break;
    }
    spider_steps(e);
}

// Shot dead (table 0x80113440). The heavy weapons burst it (0x80111454); burnt it is dark
// (0x801119e0), like after acid (0x80111b0c) and the spark shot (0x80111be0).
static void spider_dies(Enemy *e, int weapon)
{
    int fire = spider_water(e) ? SPF_FLAME : SPF_FIRE;
    if (spider_lock == e - enemies)
        spider_lock = -1;
    if (e->sp_corpse == 1) { // lay dead already: it bursts open (0x801113c4, 0x8011177c)
        e->sp_corpse = 2;
        if (spider_heavy(weapon))
            spider_burst(e);
        else {
            spider_brood(e, 2, (rnd() & 3) + 1);
            spider_effect(e, 0, SPF_HIT);
        }
        set_anim(e, SET_GAIT, SPA_TWITCH, 0);
        e->sub = 0;
        return;
    }
    if (spider_fire(weapon)) {
        spider_effect(e, 0, fire);
        spider_flames(e, weapon == 9 ? 3 : 4, fire);
        if (weapon != 9)
            e->body_dark = 81; // 0x202f2f of 0x808080
    } else if (weapon == 11) {
        e->body_dark = 90; // 0x101f3f
        spider_effect(e, SP_ABDOMEN, SPF_SMOKE2);
        spider_effect(e, 0, SPF_SMOKE);
        spider_effect(e, 1, SPF_SMOKE);
        e->sp_corpse = 2;
    } else if (weapon == 14) {
        e->body_dark = 65; // 0x3f3f3f
        spider_effect(e, SP_ABDOMEN, SPF_SPARK);
        spider_effect(e, 0, SPF_SPARK);
    }
    if (spider_heavy(weapon))
        spider_burst(e);
    else if (weapon != 1)
        spider_effect(e, 0, SPF_HIT);
    e->state = ST_DYING;
    e->sub2 = 0;
    e->lie_alt = 0;
    if (on_wall(e)) {
        e->vspeed = 480;
        set_anim(e, SET_GAIT, SPA_HURT, 0);
        e->sub = SP_FALL_WALL;
    } else if (e->surface == SURF_CEILING) {
        e->surface = SURF_FLOOR;
        spider_pose(e);
        e->y += 800;
        e->vspeed = 40;
        set_anim(e, SET_GAIT, SPA_DIE, 9);
        e->sub = SP_FALL;
    } else {
        e->lie_alt = spider_heavy(weapon); // dead at once (key 12)
        set_anim(e, SET_GAIT, SPA_DIE, 0);
        e->sub = SP_CURL;
    }
}

// Shot (routine 2, table 0x801133b0 by weapon). It flinches (0x8010fcd8), on a wall it goes up
// (0x8010feb0), between wall and ceiling it goes on (obj+0x236). Rapid fire (0x80110690) and the
// heavy weapons (0x8010ff60) take a leg; hit by those on wall or ceiling, a spider of an odd
// variant loses one or two small ones (an even one would fall: 0x80110134, 0x80110494 - no
// room of disc 1 has such a one, not ported). The flamethrower (0x80110afc) stops nothing.
static void spider_shot(Enemy *e, int weapon, int box)
{
    if (is_spiderling(e)) {
        spiderling_dies(e);
        return;
    }
    static const uint8_t rapid_parts[4] = { 0, 1, 2, SP_ABDOMEN };
    int between = e->state == SP_TO_WALL || e->state == SP_W_CLIMB || e->state == SP_TO_CEILING;
    int heavy = spider_heavy(weapon) || weapon == 14;
    e->sp_weapon = (uint8_t)weapon;
    e->sp_near = weapon == 1 || box == 0 || heavy;
    if (e->hp < 0) {
        spider_dies(e, weapon);
        return;
    }
    if (weapon == 16) {
        if (!e->sp_fire) {
            spider_flames(e, 5, -1);
            e->sp_fire = 30;
        }
        return;
    }
    if (heavy) {
        if (weapon == 14)
            spider_effect(e, 0, SPF_SPARK);
        spider_lose_leg(e);
        if (off_floor(e) && !between && (e->flags & 1))
            spider_brood(e, 4, (rnd() & 1) + 1);
        if (weapon == 9)
            spider_flames(e, 2 - box, -1);
    } else {
        if (weapon == 4 || weapon == 15 || weapon == 18) {
            spider_effect(e, rapid_parts[rnd() & 3], SPF_RAPID);
            int leg = rnd() & 7;
            if (!(e->sp_lost >> leg & 1))
                spider_effect(e, SP_LEG_PART(leg), SPF_RAPID);
            if ((e->sp_zone -= 2 - box) < 0) {
                spider_lose_leg(e);
                e->sp_zone = 6;
            }
        } else if (weapon == 10) {
            spider_flames(e, 5, -1);
        } else if (weapon == 11) {
            spider_acid_leg(e);
        }
        if (weapon != 1)
            spider_effect(e, on_wall(e) ? 1 : 0, SPF_HIT);
    }
    if (between)
        return;
    if (on_wall(e)) {
        e->timer2 = 1;
        new_state(e, SP_W_CLIMB);
        return;
    }
    set_anim(e, SET_GAIT, SPA_HURT, 0);
    new_state(e, SP_HURT);
    e->sub = 1;
}

static void spider_reset(void)
{
    spider_lock = -1;
    stains_reset();
}

static void spider_turns(Enemy *e, int i, const EnemyTarget *p, uint32_t d) // it goes for the partner, too
{
    EnemyTarget her;
    const EnemyTarget *t = enemy_target(i, p, &d, &her, 0);
    spider_tick(e, i, t, d);
}

static void spider_struck(Enemy *e, int i, const Hit *h)
{
    (void)i;
    e->hp -= h->damage;
    spider_shot(e, h->weapon, h->box);
}

static int spider_bodies(const Enemy *e, const Body **list)
{
    static const Body body[] = { { -1, 0, 1000 } };
    *list = body;
    return body_there(e);
}

const EnemyKind spider_kind = {
    .reset = spider_reset,
    .spawn = spider_spawn,
    .tick = spider_turns,
    .struck = spider_struck,
    .blood_w = 8,
    .blood_h = 8,
    .bodies = spider_bodies,
    .wall = 800,
};

const EnemyKind spiderling_kind = {
    .spawn = spider_spawn,
    .tick = spider_turns,
    .struck = spider_struck,
    .blood_w = 8,
    .blood_h = 8,
};
