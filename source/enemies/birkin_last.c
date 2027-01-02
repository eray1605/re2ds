// re2ds - Birkin's fourth and fifth form.
//
// Birkin's last form in the lab (type 0x34, room 617; overlay 0x64f800 of
// CDEMD0.EMS, docs/enemy-others.md section 14). 1000 HP (easy 900). It waits
// (mode 13, anim 0x17) until the script sets member 0x17 bit 1, drops from
// above, lands (anims 0x19, 9) and fights: it walks at Leon (anim 2) and
// claws (mode 2: anim 3 or 4, 15 HP). Below 700 HP it changes (mode 0: anims
// 0x0b, 0x0c, 0x0a, 700 HP again, easy 500), reports bit 2 to the script
// (which plays a scene and answers with 0x10) and fights on. When it dies
// (0x801072e8, anim 0x11) it reports bit 4: the script's ending.
#include <math.h>
#include <nds.h>
#include <stdint.h>

#include "birkin_last.h"
#include "anim.h"
#include "assets.h"
#include "birkin.h"
#include "body.h"
#include "enemy.h"
#include "game.h"
#include "grab.h"
#include "move.h"
#include "pose.h"
#include "shadow.h"
#include "shapes.h"
#include "state.h"
#include "surface.h"
#include "victim.h"
#include "voice.h"

static void glast_spawn(Enemy *e)
{
    e->hp = easy() ? 900 : 1000;
    e->floor_y = 0;             // the floor of 617 (the script sets y -0x2328 before the drop)
    e->aggr = 0;                // obj+0x10e: 1 after the change
    bk_reset();
    bk.eye_part[0] = 16;
    bk.eye_page[0] = 2;
    bk.eye_part[1] = 10;
    bk.eye_page[1] = 2;
    for (int part = 0; part < 27; part++) // the second shape of all parts is the first form
        shape_set(e, part, 1, 4096);
    shape_place_all(e, 0);
    set_anim(e, SET_GAIT, 0x17, 0);
    new_state(e, GL_WAIT);
}

static void glast_walk(Enemy *e)
{
    set_anim(e, SET_GAIT, 2, 0);
    new_state(e, GL_WALK);
    e->sub = 1;
}

static int glast_claw_near(Enemy *e, const EnemyTarget *p)
{
    static const int32_t at[2][3] = { { 0, 0, 0 }, { 0, 600, 0 } };
    if (!e->pose_valid)
        update_pose(e);
    for (int n = 0; n < 2; n++) {
        int32_t x, y, z;
        bone_point(e, e->iv_hit ? 14 : 18, at[n], &x, &y, &z);
        int64_t dx = p->x - x, dz = p->z - z, r = n ? 1500 : 1700;
        if (dx * dx + dz * dz < r * r)
            return 1;
    }
    return 0;
}

// ---- after the change (obj+0x10e bit 0): he walks, charges, leaps at Leon and onto the two
// blocks of machinery (3600 high), hops aside, swipes, and throws him. Modes 3-17: checks
// 0x8010aaa4.., actions 0x8010aaec..; the counters run in the frame loop (0x80100134).
#define GL2_WALK 3              // 0x80102644, check 0x801021a4
#define GL2_CHARGE 4            // 0x80102830
#define GL2_LEAP 5              // 0x80102ee8
#define GL2_LAND 6              // 0x801037a0
#define GL2_WALL 7              // 0x801038d4
#define GL2_STAND 10            // 0x801040bc
#define GL2_HOP 11              // 0x80104190
#define GL2_CROUCH 12           // 0x80104714
#define GL2_SWIPE 14            // 0x80104b1c
#define GL2_THROW 15            // 0x80104eb8
#define GL2_CLIMB 16            // 0x801052c0
#define GL2_ACROSS 17           // ... from one block to the other
// obj+0x21a
#define GLF_WINDOW 0x001        // the hits of the last frames are counted (gl_points)
#define GLF_HIT 0x002           // this attack has hit
#define GLF_JUMP 0x004
#define GLF_CLUNG 0x008         // this leap has been off a wall already
#define GLF_FALL 0x010
#define GLF_LEDGE 0x020         // up on a block
#define GLF_AIR 0x080           // hits do not stop him, he dies when he has landed
#define GL_LEDGE_Y (-3600)      // 0xf1f0
#define GL_CLAW_PART 10         // part + 0x700

static const int16_t gl_ledge[8][2] = { // 0x8010a970: four places on each block
    { -18000, -11000 }, { -18000, -14500 }, { -18000, -18000 }, { -18000, -21300 },
    { -9000, -11000 }, { -9000, -14500 }, { -9000, -18000 }, { -9000, -21300 },
};
static const int16_t gl_floor_at[16][2] = { // 0x8010a998: eight round each block
    { -21800, -7400 }, { -21800, -16200 }, { -21800, -25100 }, { -18000, -25200 },
    { -13200, -25200 }, { -13200, -16100 }, { -13200, -7300 }, { -17900, -7300 },
    { -13800, -7300 }, { -13900, -16200 }, { -13900, -25400 }, { -9200, -25400 },
    { -5100, -25400 }, { -5100, -16700 }, { -5100, -7200 }, { -9100, -7200 },
};
static struct {
    uint8_t count, list[4];     // the places on a block in front of him (0x8010a990 / 994)
    uint8_t near;               // the place on the floor nearest to Leon (0x8010a9d8)
} gl_spots;

static void gl_mode(Enemy *e, int mode)
{
    e->gl_mode = (uint8_t)mode;
    e->sub = 0;
}

static void gl_hop(Enemy *e, int kind)
{
    gl_mode(e, GL2_HOP);
    e->gl_hop = (uint8_t)kind;
}

static void gl_turn(Enemy *e, int32_t x, int32_t z, int rate)
{
    e->dir = (int16_t)((e->dir + turn_delta(e, x, z, rate)) & 32767);
}

static void gl_look(Enemy *e, const EnemyTarget *p) // FUN_8010a728
{
    int side = rnd() >> (rnd() & 3) & 1;
    if (e->x < -15000)
        side = 0;
    if (e->x > -11800)
        side = 1;
    int block = (e->gl_flags & GLF_LEDGE ? side ^ 1 : side) * 4;
    gl_spots.count = 0;
    for (int k = block; k < block + 4; k++)
        if (in_cone(e, gl_ledge[k][0], gl_ledge[k][1], 0x270))
            gl_spots.list[gl_spots.count++] = (uint8_t)k;
    int64_t best = INT64_MAX;
    for (int k = side * 8; k < side * 8 + 8; k++) {
        int64_t dx = p->x - gl_floor_at[k][0], dz = p->z - gl_floor_at[k][1];
        if (dx * dx + dz * dz < best) {
            best = dx * dx + dz * dz;
            gl_spots.near = (uint8_t)k;
        }
    }
}

// the floor under him (obj+0x1c2, FUN_8004c348): the top of a block his body is over
static int32_t gl_floor(const Enemy *e, int32_t r)
{
    int n;
    const RoomBox *b = game_room_boxes(&n);
    int32_t body = e->y + (e->pose_valid ? e->pose_ofs[1] : -2200), floor = 0;
    for (; n > 0; n--, b++) {
        int32_t top = -1800 * (b->type >> 6 & 31) - 100 * (b->type >> 11);
        if (b->shape < 10 && body <= top && top < floor && box_near(b, e->x, e->z, r, ~0u, BOX_ENEMY))
            floor = top;
    }
    return floor;
}

static int32_t gl_depth(const RoomBox *b, int32_t x, int32_t z, int32_t r)
{
    int32_t a = x - (b->x - r), c = b->x + b->w + r - x, d = z - (b->z - r), f = b->z + b->d + r - z;
    a = a < c ? a : c;
    d = d < f ? d : f;
    return a < d ? a : d;
}

// a wall of his level in the way, with his own radius (obj+0x90)? On a block the rails round it
// (flag 0x200) stop him too, but not in a jump
static int gl_wall(const Enemy *e, int32_t x, int32_t z)
{
    int n;
    const RoomBox *b = game_room_boxes(&n);
    uint16_t mask = BOX_ENEMY | ((e->gl_flags & GLF_LEDGE) && !(e->gl_flags & GLF_AIR) ? 0x200 : 0);
    for (; n > 0; n--, b++)
        if (b->shape < 10 && box_near(b, x, z, e->gl_radius, 1u << e->gl_level, mask) &&
            gl_depth(b, x, z, e->gl_radius) > gl_depth(b, e->x, e->z, e->gl_radius))
            return 1;
    return 0;
}

static void gl_move(Enemy *e, int32_t vx, int32_t vz)
{
    e->blocked = 0;
    if (gl_wall(e, e->x + vx, e->z))
        e->blocked = 1;
    else
        e->x += vx;
    if (gl_wall(e, e->x, e->z + vz))
        e->blocked = 1;
    else
        e->z += vz;
}

static void gl_forward(Enemy *e, int32_t speed) // FUN_80014c68
{
    gl_move(e, (speed * cosLerp(e->dir)) >> 12, -((speed * sinLerp(e->dir)) >> 12));
}

static void gl_aim(Enemy *e, int dir, int32_t speed) // FUN_8010a144: the flight's speed along dir (DS units)
{
    e->gl_vx = (int16_t)((speed * cosLerp(dir & 32767)) >> 12);
    e->gl_vz = (int16_t)(-((speed * sinLerp(dir & 32767)) >> 12));
}

static void gl_drop(Enemy *e, int gravity)
{
    e->y += e->vspeed;
    e->vspeed = (int16_t)(e->vspeed + gravity - e->gl_grav);
    e->gl_grav += 2;
}

static int32_t gl_dist(const Enemy *e, int32_t x, int32_t z)
{
    float dx = (float)(x - e->x), dz = (float)(z - e->z);
    return (int32_t)sqrtf(dx * dx + dz * dz);
}

// the claw reaches Leon (FUN_800151d4): the point ahead along part 10 within r, and nothing
// has him yet (0x800c79c7)
static int gl_reach(Enemy *e, const EnemyTarget *p, int32_t ahead, int64_t r)
{
    if (p->dead || !p->can_grab)
        return 0;
    if (!e->pose_valid)
        update_pose(e);
    const int32_t at[3] = { ahead, 0, 0 };
    int32_t x, y, z;
    bone_point(e, GL_CLAW_PART, at, &x, &y, &z);
    int64_t dx = p->x - x, dz = p->z - z;
    return dx * dx + dz * dz < r * r;
}

// quarter: the swipe comes from the side (his angle - 0x400)
static void gl_blow(Enemy *e, const EnemyTarget *p, int damage, int deadly, int light, int quarter, int sound)
{
    int from = angle_to(e, p->x, p->z) - (quarter ? 8192 : 0);
    int behind = ((p->dir - from + 8192) & 32767) < 16384;
    e->gl_blood = 6;
    sound_at(e, sound);
    if (!deadly)
        game_player_damage_spare(damage);
    else if (game_player_damage(damage) == 2) {
        game_player_killed();
        return;
    }
    game_player_hurt(light ? 0 : 1 + behind);
}

// The first form's claw kills him (0x80108650): move 0 of the third set, on its own from where he
// stands. The one arm (part 18) takes his head along, the other opens his body
static void glast_torn_start(Enemy *e, const EnemyTarget *p)
{
    const EnemyType *t = &types[e->type];
    if (t->num_sets <= SET_PLAYER || t->set_start[SET_PLAYER] >= t->model.header->num_anims) {
        game_player_killed();
        return;
    }
    game_player_killer((int)(e - enemies), 0x134, 0); // the first form: no wait
    game_player_grabbed(1);
    grab.ax = p->x;
    grab.az = p->z;
    grab.dir = p->dir;
    e->prey = 1;
    e->gl_torn = !e->iv_hit;
    if (e->gl_torn)
        game_player_head_torn((int)(e - enemies), 18, 0, 600, 300);
    leon_blood(e->gl_torn ? 0 : 1, 64, 48);
    for (int k = 0; k < 3; k++)
        game_blood(k & 1, p->x, p->y - (e->gl_torn ? 2600 : 1400), p->z, (p->dir + k * 16384) & 32767, 30, p->y);
}

static void glast_torn_tick(Enemy *e, const EnemyTarget *p)
{
    if (!e->prey)
        return;
    int key = e->prey - 1;
    if (key < 60 && (key & 1)) {
        game_blood(rnd() & 1, p->x, p->y - (e->gl_torn ? 2200 : 1400), p->z, p->dir, 25, p->y);
        if (e->gl_torn) {
            static const int32_t at[3] = { 0, 600, 300 };
            int32_t x, y, z;
            bone_point(e, 18, at, &x, &y, &z);
            game_blood(rnd() & 1, x, y, z, 0, 15, p->y);
        }
    }
    victim_pose(e, 0, key, grab.dir);
    if (e->prey < 255)
        e->prey++;
}

static void gl_landed(Enemy *e, int32_t floor)
{
    e->y = floor;
    e->vspeed = 0;
    gl_mode(e, GL2_LAND);
}

// 0x801021a4: later cases override earlier ones, as in the original
static void gl_check(Enemy *e, const EnemyTarget *p, uint32_t d)
{
    int mode = GL2_WALK, hop = 0;
    int near = in_cone(e, p->x, p->z, 0x338), ahead = in_cone(e, p->x, p->z, 0x2c8);
    if (e->gl_flags & GLF_LEDGE) {
        e->gl_off++;
        if (gl_spots.count >= 3) {
            mode = GL2_ACROSS;
            e->gl_off = 0;
            if (e->gl_across)
                e->gl_across--;
        }
        if (!e->gl_across && ahead) {
            mode = GL2_LEAP;
            e->gl_off = 0;
            if (d > 8000 || !(rnd() & 3)) {
                mode = GL2_HOP;
                hop = 5;
            }
        }
        if (e->gl_off > 150) {
            mode = GL2_LEAP;
            if (d > 8000) {
                mode = GL2_HOP;
                hop = 5;
            }
            if (gl_spots.count) {
                mode = GL2_ACROSS;
                e->gl_off = 0;
                if (e->gl_across)
                    e->gl_across--;
            }
        }
    } else {
        if (!p->dead && p->can_grab) {
            if (near && d < 3300 && !e->cooldown) {
                mode = GL2_SWIPE;
                if (e->gl_swipes)
                    e->gl_swipes--;
            }
            if (!e->gl_throw_cd && in_cone(e, p->x, p->z, 0x100) && d < 3800 && (!e->gl_swipes || p->hp < 30)) {
                gl_mode(e, GL2_THROW);
                e->gl_swipes = (uint8_t)(3 + (rnd() & 3));
                return;
            }
        }
        if (!near)
            e->gl_off++;
        if ((gl_spots.count > 2 && !near && !e->gl_leap_cd) ||
            (gl_spots.count && !in_cone(e, p->x, p->z, 0x5f4) && e->gl_leap_cd < 45 && e->gl_off > 100)) {
            mode = GL2_CLIMB;
            e->gl_across = (uint8_t)(1 + (rnd() & 1));
        }
        if (ahead && d > 3000 && !e->gl_leap_cd && e->sees) {
            mode = p->aiming ? GL2_CROUCH : GL2_LEAP; // Leon aims (player state 5): he waits first
            e->gl_leaps++;
        }
        if (e->gl_leaps > 4 && gl_spots.count) {
            mode = GL2_CLIMB;
            e->gl_across = (uint8_t)(1 + (rnd() & 3));
        }
        if (e->gl_off > 200) {
            mode = e->sees ? GL2_LEAP : GL2_CHARGE;
            if ((rnd() & 3) && gl_spots.count) {
                mode = GL2_CLIMB;
                e->gl_across = (uint8_t)(1 + (rnd() & 1));
            }
        }
        if (d > 8000 && !e->gl_leap_cd && !e->sees)
            mode = GL2_CHARGE;
        if (near && d < 2500 && (p->dead || p->hp < 0))
            mode = GL2_STAND;
    }
    if (mode == GL2_HOP)
        gl_hop(e, hop);
    else if (mode != GL2_WALK)
        gl_mode(e, mode);
}

// Leon in his grip, then thrown (0x801082bc, killed 0x80108a30): moves 1 and 2 of the third set
static void gl_leon_tick(Enemy *e, const EnemyTarget *p)
{
    const EnemyType *t = &types[e->type];
    int anim = t->set_start[2] + (e->gl_held < 3 ? 1 : 2);
    if (!e->gl_held)
        return;
    if (anim >= t->model.header->num_anims) {
        game_player_thrown(e->gl_kills);
        e->gl_held = 0;
        return;
    }
    const ModelAnim *a = &t->model.anims[anim];
    int32_t x = p->x, z = p->z;
    int16_t dir = p->dir;
    int key = e->gl_held_key;
    if (e->gl_held == 1) {      // drawn to his place in the move
        int want = (grab.dir + 16384) & 32767, diff = ((want - dir + 16384) & 32767) - 16384;
        x += (grab.ax - x) / 2;
        z += (grab.az - z) / 2;
        dir = (int16_t)((dir + (diff > 2048 ? 2048 : diff < -2048 ? -2048 : diff)) & 32767);
        if (key + 1 >= 8) {
            e->gl_held = 2;
            dir = (int16_t)want;
            game_player_voice(1);
        }
    } else if (e->gl_held == 2) {
        grab_place(&t->model, anim, key, &x, &z);
        dir = (grab.dir + 16384) & 32767;
        if (e->gl_kills && key == 30) { // 0x80108bcc
            static const uint8_t parts[7] = { 0, 1, 2, 5, 8, 9, 12 };
            for (int k = 0; k < 7; k++)
                leon_blood(parts[k], 48, 0x202020);
        }
        if (key + 1 >= a->count) {
            e->gl_held = 3;
            e->gl_held_key = 0;
            grab.ax = x;
            grab.az = z;
            grab.dir = (int16_t)((dir + (e->gl_kills ? 100 : 300) * 8) & 32767);
            game_player_pose(&t->model, anim, key, x, z, dir);
            return;
        }
    } else {                    // thrown on his back, half as far again as the move goes
        int32_t fwd = frame_speed(&t->model, a, key) - (key ? frame_speed(&t->model, a, key - 1) : 0);
        fwd += fwd >> 1;
        dir = grab.dir;
        x = grab.ax - ((fwd * cosLerp(dir)) >> 12);
        z = grab.az + ((fwd * sinLerp(dir)) >> 12);
        if (game_blocked(grab.ax, grab.az, x, grab.az, p->y))
            x = grab.ax;
        if (game_blocked(x, grab.az, x, z, p->y))
            z = grab.az;
        grab.ax = x;
        grab.az = z;
        if (key < 10)
            game_blood(key & 1, x, p->y - 1500, z, (int16_t)(rnd() << 7), 20, p->y);
        if (key == 3)
            game_player_voice(2);
        if (key + 1 >= a->count || (e->gl_kills && key >= 35)) {
            game_player_pose(&t->model, anim, key, x, z, dir);
            game_player_thrown(e->gl_kills);
            e->gl_held = 0;
            return;
        }
    }
    e->gl_held_key++;
    game_player_pose(&t->model, anim, key, x, z, dir);
}

static void gl_throw_tick(Enemy *e, const EnemyTarget *p)
{
    const Model *m = &types[e->type].model;
    if (e->sub == 0) {
        int32_t ox, oz;
        set_anim(e, SET_GAIT, 0x1b, 0);
        e->dir = (int16_t)angle_to(e, p->x, p->z);
        turned_offset(m, e->anim, 0, e->dir, &ox, &oz);
        e->gl_x = (int16_t)(e->x - ox);
        e->gl_z = (int16_t)(e->z - oz);
        grab.ax = e->gl_x;
        grab.az = e->gl_z;
        grab.dir = e->dir;
        game_player_grabbed(1);
        e->gl_held = 1;
        e->gl_held_key = 0;
        e->gl_kills = game_player_damage(p->hp > 170 ? p->hp - 100 : 70) == 2;
        if (e->gl_kills)
            credit_kill(e, 0);
        e->sub = 1;
    }
    int done = anim_step(e, NULL);
    int32_t ox, oz;
    turned_offset(m, e->anim, e->key, e->dir, &ox, &oz);
    e->x = e->gl_x + ox;
    e->z = e->gl_z + oz;
    if (e->key >= 8) {
        const int32_t at[3] = { 0x86c - 2 * rnd(), 0x100 - 2 * rnd(), 0x100 - 2 * rnd() };
        int32_t x, y, z;
        bone_point(e, GL_CLAW_PART, at, &x, &y, &z);
        game_blood(e->key & 1, x, y, z, e->dir, 15, e->floor_y);
    }
    if (done) {
        gl_mode(e, GL2_WALK);
        e->gl_throw_cd = 150;
        e->cooldown = e->gl_leap_cd = e->gl_kills ? 250 : 150;
    }
}

// the leap's place by Leon (FUN_8010a574): 1500 short of him; from a block, when that is in a
// wall, one of the places round him (0x8010a94c)
static void gl_leap_at(Enemy *e, const EnemyTarget *p, int32_t *x, int32_t *z)
{
    static const int16_t round[9][2] = { { 0, 0 }, { 700, 700 }, { 700, -700 }, { -700, 700 }, { -700, 700 },
                                         { 1400, 1400 }, { 1400, -1400 }, { -1400, 1400 }, { -1400, -1400 } };
    int back = (angle_to(e, p->x, p->z) + 16384) & 32767;
    *x = p->x + ((1500 * cosLerp(back)) >> 12);
    *z = p->z - ((1500 * sinLerp(back)) >> 12);
    if (!(e->gl_flags & GLF_LEDGE))
        return;
    int n;
    const RoomBox *b = game_room_boxes(&n);
    for (int k = 0; k < 10; k++) {
        int hit = 0;
        for (int i = 0; i < n && !hit; i++)
            hit = b[i].shape < 10 && box_near(&b[i], *x, *z, 1400, 1, 0x500);
        if (!hit || k == 9)
            break;
        *x = p->x + round[k][0];
        *z = p->z + round[k][1];
    }
}

// in the air in modes 5 and 16: the end of the jump, then up (anim 13) and down (14)
static void gl_rise(Enemy *e, const EnemyTarget *p, int faster)
{
    if (e->sub == 3) {
        set_anim(e, SET_GAIT, 0x0d, 0);
        e->sub = 4;
    }
    gl_turn(e, p->x, p->z, 0x20);
    if (e->gl_flags & GLF_FALL)
        gl_turn(e, p->x, p->z, faster);
    gl_drop(e, 120);
    if (e->vspeed > 0 && !(e->gl_flags & GLF_FALL)) {
        e->gl_flags |= GLF_FALL;
        set_anim(e, SET_GAIT, 0x0e, 0);
    }
}

static void gl_leap_tick(Enemy *e, const EnemyTarget *p)
{
    int32_t fwd, floor;
    switch (e->sub) {
    case 0:
        set_anim(e, SET_GAIT, 6, 0);
        e->sub = 1;
        e->gl_grav = 0;
        e->gl_off = 0;
        e->gl_vx = e->gl_vz = 0;
        e->gl_flags &= ~GLF_HIT;
        if (rnd() & 1)
            e->gl_flags |= GLF_JUMP;
        // fall through
    case 1:
        gl_turn(e, p->x, p->z, 0x10);
        anim_step(e, &fwd);
        // (the original adds the move's way along the room's x here, whichever way he faces)
        e->gl_vx = (int16_t)fwd;
        e->gl_vz = 0;
        if (e->key == 0x13) {
            int32_t x, z;
            gl_leap_at(e, p, &x, &z);
            int32_t dist = gl_dist(e, x, z), speed = dist >> 4;
            if (speed < 400 && (rnd() & 1))
                speed = 400;
            if (speed > 600)
                speed = 600;
            if ((e->x < -20900 || e->x > -6200 || e->z < -24500 || e->z > -7700) && !(rnd() & 3)) {
                speed += 300;   // by the edge of the room now and then past him
                turn_toward(e, x, z, -0x40);
            }
            if (e->gl_flags & GLF_LEDGE)
                speed = dist / 21;
            e->vspeed = -900;
            gl_aim(e, angle_to(e, x, z), speed);
            e->gl_flags |= GLF_JUMP | GLF_AIR;
            gl_turn(e, x, z, 0x20);
            sound_at(e, 2);
            e->sub = 2;
        }
        if (e->key > 15 && e->y > -1500 && gl_reach(e, p, 1400, 1500))
            gl_blow(e, p, 15, 0, 1, 0, 7);
        break;
    case 2:
        gl_drop(e, 120);
        e->sub = 3;
        break;
    default:
        gl_rise(e, p, 0x80);
        floor = gl_floor(e, 0);
        if (e->y > floor)
            gl_landed(e, floor);
        if (!(e->gl_flags & GLF_CLUNG) && e->y < -3200 && !in_cone(e, p->x, p->z, 0x40)) {
            int n;
            const RoomBox *b = game_room_boxes(&n);
            for (; n > 0; n--, b++)
                if (b->shape < 10 && box_near(b, e->x, e->z, 1700, 1u << e->gl_level, 0x1100)) {
                    int side = box_side(b, e->x, e->z), along = side & 1 ? 0 : 0x400; // 0x80108e48
                    if (((along - e->dir / 8 + 0x400) & 4095) >= 0x800)
                        along |= 0x800;
                    gl_mode(e, GL2_WALL);
                    e->gl_flags |= GLF_CLUNG;
                    e->gl_side = (uint8_t)side;
                    e->gl_along = (int16_t)along;
                    break;
                }
        }
        if ((e->gl_flags & GLF_FALL) && e->y > -2000 && gl_reach(e, p, 1000, 2000)) {
            e->gl_flags |= GLF_HIT;
            gl_blow(e, p, 30, 1, 0, 0, 7);
        }
        if (!gl_floor(e, 1400) || e->y > GL_LEDGE_Y)
            e->gl_level = 0;
        break;
    }
    gl_move(e, e->gl_vx, e->gl_vz);
}

static void gl_wall_tick(Enemy *e, const EnemyTarget *p) // runs along the wall and off it
{
    static const int16_t mirrored[4] = { 3072, 0, 1024, 2048 }; // 0x8010ab6c
    if (e->sub == 2) {
        gl_turn(e, p->x, p->z, 0x20);
        gl_drop(e, 120);
        int32_t floor = gl_floor(e, 0);
        if (e->y > -1500 && gl_reach(e, p, 1000, 2000)) {
            e->gl_flags |= GLF_HIT;
            gl_blow(e, p, 30, 1, 0, 0, 6);
        }
        if (e->y > floor)
            gl_landed(e, floor);
        gl_move(e, e->gl_vx, e->gl_vz);
        return;
    }
    if (e->sub == 0) {
        e->gl_b = e->gl_along == mirrored[e->gl_side & 3];
        set_anim(e, SET_GAIT, e->gl_b ? 0x10 : 7, 0);
        e->gl_vx = 400;
        e->gl_vz = 0;
        e->gl_level = 0;
        e->sub = 1;
    }
    if (e->key < 15) {
        turn_to_dir(e, (int16_t)(e->gl_along * 8), 0x80);
        gl_forward(e, e->gl_vx);
        e->gl_vx = e->gl_vx > 40 ? e->gl_vx - 40 : 0;
    }
    if (e->key >= 14 && e->key < 22)
        e->y += 20 + (rnd() & 127);
    if (e->key > 21) {
        int turn = turn_delta(e, p->x, p->z, 0x80);
        if (e->gl_b ? turn > 0 : turn < 0)
            e->dir = (int16_t)((e->dir + turn) & 32767);
        e->gl_vx += 100;
    }
    if (anim_step(e, NULL)) {
        set_anim(e, SET_GAIT, 0x0e, 0);
        e->vspeed = 100;
        e->gl_flags &= ~GLF_FALL;
        e->sub = 2;
    }
}

static void gl_hop_tick(Enemy *e, const EnemyTarget *p, int32_t gx, int32_t gz)
{
    int32_t floor;
    switch (e->sub) {
    case 0:
        set_anim(e, SET_GAIT, 0x13, 0);
        e->gl_grav = 0;
        e->gl_flags |= GLF_JUMP;
        e->sub = 1;
        // fall through
    case 1: {
        anim_step(e, NULL);
        if (e->key != 0x12)
            return;
        sound_at(e, 2);
        int dir = angle_to(e, p->x, p->z), speed = 550, bit = rnd() >> (rnd() & 3) & 1;
        e->vspeed = -400;
        switch (e->gl_hop) {
        case 1: dir += (0x200 - bit * 0x400) * 8; break;
        case 2: dir += (0x400 - bit * 0x800) * 8; break;
        case 3: dir += (0xa00 - bit * 0x400) * 8; break;
        case 4: dir += 0x800 * 8; break;
        case 5: { // from a block to the floor, a way off from Leon
            int k = ((gl_spots.near + rnd() % 3 + 3) & 7) | (gl_spots.near & 8);
            speed = gl_dist(e, gl_floor_at[k][0], gl_floor_at[k][1]) / 5;
            dir = angle_to(e, gl_floor_at[k][0], gl_floor_at[k][1]);
            e->vspeed = -600;
            break;
        }
        }
        gl_aim(e, dir, speed);
        e->gl_dx = (int16_t)(-e->gl_vx / 5);
        e->gl_dz = (int16_t)(-e->gl_vz / 5);
        gl_turn(e, gx, gz, 0x80);
        e->gl_flags |= GLF_AIR;
        e->sub = 2;
        return;
    }
    case 2:
        if (anim_step(e, NULL)) {
            e->key = anim_model(e)->anims[e->anim].count - 1;
            e->sub = 3;
        }
        // fall through
    case 3:
        gl_turn(e, p->x, p->z, 0x100);
        gl_drop(e, 140);
        floor = gl_floor(e, 0);
        if (e->y > floor) {
            e->y = floor;
            e->vspeed = 0;
            set_anim(e, SET_GAIT, 0x14, 6);
            e->gl_flags &= ~(GLF_JUMP | GLF_AIR);
            sound_at(e, floor ? 4 : 3);
            e->sub = 4;
        }
        if (!gl_floor(e, 1400) || e->y > GL_LEDGE_Y) {
            e->gl_level = 0;
            e->gl_flags &= ~GLF_LEDGE;
        }
        break;
    default:
        e->gl_vx += e->gl_dx;
        if ((e->gl_vx < 0) == (e->gl_dx < 0))
            e->gl_vx = 0;
        e->gl_vz += e->gl_dz;
        if ((e->gl_vz < 0) == (e->gl_dz < 0))
            e->gl_vz = 0;
        if (anim_step(e, NULL)) {
            gl_mode(e, e->gl_hop == 5 ? GL2_CHARGE : GL2_WALK);
            e->gl_hop_cd = 60;
            e->cooldown = 0;
        }
        break;
    }
    gl_move(e, e->gl_vx, e->gl_vz);
}

static void gl_climb_tick(Enemy *e, const EnemyTarget *p) // onto a block, or from one to the other
{
    if (e->sub == 0) {
        if (!gl_spots.count) {  // (chosen in this tick's check, so there is one)
            gl_mode(e, GL2_WALK);
            return;
        }
        e->gl_spot = gl_spots.list[rnd() % gl_spots.count];
    }
    int32_t x = gl_ledge[e->gl_spot][0], z = gl_ledge[e->gl_spot][1], floor;
    switch (e->sub) {
    case 0:
        set_anim(e, SET_GAIT, 6, 0);
        e->gl_grav = 0;
        e->gl_b = 0;
        e->gl_leaps = 0;
        e->gl_off = 0;
        e->gl_flags &= ~GLF_HIT;
        e->sub = 1;
        // fall through
    case 1:
        gl_turn(e, x, z, 0x10);
        anim_step(e, NULL);
        if (e->key == 0x13) {
            int across = e->gl_mode == GL2_ACROSS;
            e->vspeed = across ? -800 : -1100;
            e->gl_b = across ? 16 : 18; // frames to the place
            e->gl_flags |= GLF_JUMP | GLF_AIR;
            gl_turn(e, x, z, 0x20);
            sound_at(e, 2);
            e->sub = 2;
        }
        break;
    case 2:
        gl_turn(e, x, z, 0x40);
        gl_drop(e, 120);
        e->sub = 3;
        break;
    default:
        gl_rise(e, p, 0x20);
        floor = gl_floor(e, 0);
        if (e->y < -3800)
            e->gl_level = 2;
        if (e->y > floor)
            gl_landed(e, floor);
        else if (e->y > GL_LEDGE_Y)
            e->gl_level = 0;
        break;
    }
    if (e->gl_b) {
        int32_t step = gl_dist(e, x, z) / e->gl_b--;
        gl_aim(e, angle_to(e, x, z), step);
        e->x += e->gl_vx;
        e->z += e->gl_vz;
    }
}

static void gl_charge_tick(Enemy *e, const EnemyTarget *p, uint32_t d, int32_t gx, int32_t gz)
{
    int32_t fwd;
    if (e->sub == 0) {
        set_anim(e, SET_GAIT, 0, 0);
        e->gl_a = 0;            // 0x80 the end is near (after so many moves more), 0x40 a hit slows him
        e->timer = 0;           // frames at a wall
        e->gl_b = 0;            // ... turning from it
        e->gl_flags &= ~GLF_HIT;
        gl_turn(e, gx, gz, 0x40);
        if (rnd() & 1)
            sound_at(e, 10);
        e->sub = 1;
    }
    if (!(e->gl_flags & GLF_HIT)) {
        if (e->gl_b) {
            e->gl_b--;
            turn_toward(e, e->gl_x, e->gl_z, -0x20);
        } else {
            gl_turn(e, gx, gz, 0x40);
        }
    }
    int done = anim_step(e, &fwd);
    int32_t third = fwd / 3;
    if (!in_cone(e, gx, gz, 0x200) || (e->gl_a & 0x40))
        fwd -= third;
    if (!in_cone(e, gx, gz, 0x400) || (e->gl_a & 0x40))
        fwd -= third;
    if (done && (e->gl_a & 0x80)) {
        if (!(e->gl_a & 15)) {
            if (rnd() & 1)
                gl_hop(e, 4);
            else
                gl_mode(e, GL2_WALK);
            e->gl_leap_cd = 90;
            if (e->gl_a & 0x40)
                e->cooldown = p->hp < 30 ? 0 : 30;
        }
        e->gl_a--;
    }
    fwd += 10;
    if (!e->blocked) {
        e->timer = 0;
    } else if (++e->timer > 90) {
        int n;
        const RoomBox *b = game_room_boxes(&n);
        for (; n > 0; n--, b++)
            if (b->shape < 10 && box_near(b, e->x, e->z, 1700, 1, 0x500)) {
                e->gl_b = 4;
                e->gl_x = (int16_t)(b->x + b->w / 2);
                e->gl_z = (int16_t)(b->z + b->d / 2);
                break;
            }
    }
    if (fwd > 200 && !(e->gl_a & 0x40) && gl_reach(e, p, 1400, 1500)) {
        e->gl_flags |= GLF_HIT;
        gl_blow(e, p, 20, 0, 0, 0, 7);
        turn_toward(e, p->x, p->z, -0x80);
    }
    if (d < 4500 && !(e->gl_a & 0x80))
        e->gl_a = 0x81;
    gl_forward(e, fwd);
    if (e->gl_blood)
        turn_toward(e, p->x, p->z, -0x10);
}

static void glast_second(Enemy *e, const EnemyTarget *p, uint32_t d)
{
    int32_t fwd, gx = e->has_goal ? e->goal_x : p->x, gz = e->has_goal ? e->goal_z : p->z;
    int done;
    if (e->gl_leap_cd)
        e->gl_leap_cd--;
    if (e->gl_hop_cd)
        e->gl_hop_cd--;
    if (e->gl_throw_cd)
        e->gl_throw_cd--;
    if (e->gl_radius < 1400)    // 500 when he lands on a block, then growing back
        e->gl_radius += 10;
    if (e->hp < 0 && !(e->gl_flags & GLF_AIR) && !e->gl_held) {
        e->airborne = 0;
        e->floor_y = e->y;
        new_state(e, ST_DYING);
        return;
    }
    gl_look(e, p);
    if (e->gl_mode == GL2_WALK)
        gl_check(e, p, d);
    switch (e->gl_mode) {
    case GL2_WALK:
        if (e->sub == 0) {
            set_anim(e, SET_GAIT, 5, 0);
            sound_at(e, 0);
            e->sub = 1;
        }
        done = anim_step(e, &fwd);
        if (fwd > 20)
            gl_turn(e, gx, gz, 4);
        if (fwd > 30)
            gl_turn(e, gx, gz, 8);
        if (e->gl_flags & GLF_LEDGE)
            gl_turn(e, gx, gz, 16);
        else if (d < 3500 && ++e->gl_close > 150 && e->gl_swipes > 1) { // too long at him: away
            gl_hop(e, 4);
            e->gl_close = 0;
        }
        if (done)
            sound_at(e, 0x0b);
        gl_forward(e, fwd);
        break;
    case GL2_CHARGE: gl_charge_tick(e, p, d, gx, gz); break;
    case GL2_LEAP: gl_leap_tick(e, p); break;
    case GL2_LAND:
        if (e->sub == 0) {
            set_anim(e, SET_GAIT, 0x0f, 2);
            e->gl_flags &= ~(GLF_JUMP | GLF_CLUNG | GLF_FALL | GLF_LEDGE | GLF_AIR);
            if (e->y == GL_LEDGE_Y) {
                e->gl_flags |= GLF_LEDGE;
                e->gl_level = 2;
                e->gl_radius = 500;
                sound_at(e, 4);
            } else {
                e->gl_level = 0;
                sound_at(e, 3);
            }
            e->sub = 1;
        }
        if (anim_step(e, NULL)) {
            e->gl_leap_cd = 90;
            gl_mode(e, (e->gl_flags & GLF_HIT) && !(rnd() & 3) ? GL2_STAND : GL2_WALK);
        }
        break;
    case GL2_WALL: gl_wall_tick(e, p); break;
    case GL2_STAND:
        if (e->sub == 0) {
            set_anim(e, SET_GAIT, 0x12, 0);
            e->sub = 1;
        }
        done = anim_step(e, &fwd);
        if (done)
            gl_mode(e, p->dead || p->hp < 0 ? GL2_STAND : GL2_WALK);
        gl_forward(e, fwd);
        break;
    case GL2_HOP: gl_hop_tick(e, p, gx, gz); break;
    case GL2_CROUCH: // Leon aims at him: he ducks for 30 frames, then leaps from there
        if (e->sub == 0) {
            set_anim(e, SET_GAIT, 0x15, 0);
            e->gl_flags &= ~GLF_HIT;
            e->sub = 1;
        }
        if (e->sub == 3) {
            set_anim(e, SET_GAIT, 6, 8);
            e->gl_grav = 0;
            gl_turn(e, p->x, p->z, 0x10);
            e->gl_flags |= GLF_AIR;
            sound_at(e, 2);
            gl_mode(e, GL2_LEAP);
            e->sub = 1;
            break;
        }
        done = anim_step(e, &fwd);
        gl_forward(e, fwd);
        if (e->sub == 1) {
            if (done) {
                set_anim(e, SET_GAIT, 0x16, 0);
                e->timer = 30;
                e->sub = 2;
            }
        } else if (e->timer-- == 0) {
            e->sub = 3;
            if (!in_cone(e, p->x, p->z, 0x400))
                gl_hop(e, 4);
        }
        break;
    case GL2_SWIPE:
        if (e->sub == 0) {
            set_anim(e, SET_GAIT, 0x1a, 0);
            e->gl_b = 0;
            e->sub = 1;
        }
        done = anim_step(e, &fwd);
        if (e->key >= 16 && e->key <= 30) { // frame flag 0x10000
            gl_turn(e, p->x, p->z, 0x10);
            if (gl_reach(e, p, 1400, 1500))
                gl_blow(e, p, 20, 1, 0, 1, 6);
        }
        if (done) {             // (the original never sets the hit bit here, it is an earlier leap's)
            gl_mode(e, GL2_WALK);
            e->cooldown = 15;
            if (e->gl_flags & GLF_HIT) {
                e->cooldown = (uint8_t)(15 + (rnd() & 15));
                e->gl_leap_cd = 90;
                if ((rnd() & 1) && d < 3600 && e->gl_swipes > 1)
                    gl_hop(e, 3 + (rnd() & 1));
            }
        }
        gl_forward(e, fwd);
        break;
    case GL2_THROW: gl_throw_tick(e, p); break;
    default: gl_climb_tick(e, p); break;
    }
    if (e->gl_blood) {          // blood at the claw and at Leon for six frames
        const int32_t at[3] = { 1900, 0x100 - 2 * rnd(), 0x100 - 2 * rnd() };
        int32_t x, y, z;
        e->gl_blood--;
        bone_point(e, GL_CLAW_PART, at, &x, &y, &z);
        game_blood(e->gl_blood & 1, x, y, z, e->dir, 20, e->floor_y);
        game_blood(e->gl_blood & 1, p->x, p->y - 1500, p->z, (int16_t)(rnd() << 7), 15, p->y);
    }
    e->floor_y = gl_floor(e, 0);
    e->airborne = (e->gl_flags & GLF_AIR) || e->y < -1800; // out of everybody's way
}

// ---- how he looks (docs/enemy-others.md 14). The first form is the second shape of every part;
// the chest, part 10, has four more, which move by moods (obj+0x228, table 0x8010aba8)
#define GL_CHEST 10
enum { GLC_BREATHES = 0, GLC_GAPES = 3, GLC_OPENS, GLC_SHUTS, GLC_CHEWS };
#define GLB_CHANGED 1           // bk.step: the second form's shape (obj+0x10e bit 0)

static void gl_chest_mood(int mood)
{
    bk.look_mode = (uint8_t)mood;
    bk.look = 0;
}

// The jaws: shape bk.a (3 or 4) against the other. bk.w[0] = how far (obj+0x22c), w[1] = the speed (0x22a)
static void gl_chest(Enemy *e)
{
    static const int16_t far[32] = { // 0x8010abcc
        812, 1900, 63, 900, 1500, 963, 100, 697, 1320, 1597, 32, 530, 1435, 349, 130, 59,
        456, 1912, 756, 692, 1287, 1592, 896, 1400, 30, 478, 597, 960, 687, 1364, 974, 43,
    };
    int one = bk.a, other = 7 - bk.a, w = shape_get(e, GL_CHEST, one), v = shape_get(e, GL_CHEST, other);
    if (bk.look_mode != GLC_BREATHES)
        shape_set(e, GL_CHEST, 2, shape_get(e, GL_CHEST, 2) / 2);
    switch (bk.look_mode) {
    case GLC_BREATHES: // 0x801091c8
        if (bk.look == 0) {
            bk.look = 1;
            bk.breath = 0;
        }
        if (bk.look == 1) {
            shape_set(e, GL_CHEST, 2, shape_get(e, GL_CHEST, 2) / 2);
            shape_set(e, GL_CHEST, 3, shape_get(e, GL_CHEST, 3) / 2);
        }
        shape_set(e, GL_CHEST, bk.look == 1 ? 4 : bk.look, bk_breaths[bk.breath] * 16); // 2: shape 2, 3: shape 3
        if (bk.breath == 63)
            bk.look = bk.look == 3 ? 1 : bk.look + 1;
        bk.breath = (bk.breath + 1) & 63;
        return;
    case GLC_GAPES: // 0x801098a8
        if (bk.look == 0) {
            bk.look = 1;
            bk.w[1] = 8;
        }
        if (bk.look == 1) {
            w = w - bk.w[1] < -824 ? -824 : w - bk.w[1];
            v = v - bk.w[1] < 0 ? 0 : v - bk.w[1];
            if (bk.w[1] < 4096)
                bk.w[1] *= 2;
            if (w == -824 && !v) {
                bk.look = 2;
                bk.w[1] = 0;
            }
        } else {
            w += bk.w[1]++;
            if (w > 0) {
                w = 0;
                gl_chest_mood(GLC_BREATHES);
            }
        }
        break;
    case GLC_OPENS: // 0x80109a80
        if (bk.look == 0) {
            bk.look = 1;
            bk.w[1] = 0;
            bk.w[0] = far[rnd() & 31] + 2048;
            one = bk.a = 3 + (rnd() >> (rnd() & 3) & 1);
            other = 7 - one;
            w = shape_get(e, GL_CHEST, one);
            v = shape_get(e, GL_CHEST, other);
        }
        w += bk.w[1];
        bk.w[1] += 8;
        v += bk.w[1] / 3;
        if (v > 4096 - bk.w[0])
            v = 4096 - bk.w[0];
        if (w > bk.w[0]) {
            w = bk.w[0];
            gl_chest_mood(GLC_CHEWS);
        }
        break;
    case GLC_SHUTS: // 0x80109c24
        if (bk.look == 0) {
            bk.look = 1;
            bk.w[1] = 0;
        }
        w = w < bk.w[1] ? 0 : w - bk.w[1];
        v = v < bk.w[1] ? 0 : v - bk.w[1];
        bk.w[1] += 2;
        if (!w && !v)
            gl_chest_mood(GLC_BREATHES);
        break;
    case GLC_CHEWS: { // 0x80109d68: from one to the other and back
        if (bk.look == 0) {
            bk.look = 1;
            bk.b = 0;           // slowing down (obj+0x22f)
            bk.w[1] = 0;
            bk.w[0] = rnd() / 2 + 128;
        }
        int to = bk.look == 1 ? 1 : -1, brake = to > 0 ? 8 : 4;
        w -= to * bk.w[1];
        v += to * bk.w[1];
        if (bk.b) {
            bk.w[1] -= brake;
            if (bk.w[1] < 0) {
                bk.w[0] = to > 0 ? v - rnd() / 2 - 312 : v + rnd() / 2 + 376;
                bk.look = to > 0 ? 2 : 1;
                bk.w[1] = 0;
                bk.b = 0;
            }
        } else {
            bk.w[1] += brake / 2;
            if (bk.w[1] > 256)
                bk.w[1] = 256;
            if (to > 0 ? v > bk.w[0] : v < bk.w[0])
                bk.b = 1;
        }
        break;
    }
    }
    shape_set(e, GL_CHEST, one, w);
    shape_set(e, GL_CHEST, other, v);
}

static void gl_changed(void)
{
    if (bk.step & GLB_CHANGED)
        return;
    bk.step |= GLB_CHANGED;
    bk.hidden |= 1u << 26;
    bk.a = 3;
    gl_chest_mood(GLC_OPENS);
}

static void gl_bleed(Enemy *e, int part, int size) // blood or its drops from a part, any way
{
    bk_effect(e, 0, rnd() & 1, size + rnd() * 4, rnd() * 16, part, 0, 0, 0);
}

// Step 3 of the change (0x80100ce8): the chest swells and shrinks, in the last second the part under it too
static void gl_quiver(Enemy *e)
{
    int t = e->timer, sign = t & 1 ? -1 : 1, w = bk.shake + bk_breaths[bk.breath] * 3;
    if (!e->pose_valid)
        update_pose(e);
    if (t < 80) {
        w += (rnd() & 63) * sign;
        if (!(t & 1)) {
            gl_bleed(e, 11, 2096);
            gl_bleed(e, 15, 2096);
        }
    }
    if (t < 30) {
        if (!(t & 1)) {
            gl_bleed(e, 11, 4096);
            gl_bleed(e, 15, 4096);
        }
        w += (rnd() & 63) * sign;
        bk.breath = (bk.breath + 1) & 63;
        shape_set(e, 26, 1, bk.shake + bk_breaths[bk.breath] * 3);
        bk.shake -= 48;
    }
    shape_set(e, GL_CHEST, 1, w);
    bk.breath = (bk.breath + 1) & 63;
}

// Step 5 (0x80100f98): all parts go over to the second form, the shadow with them
static void gl_burst(Enemy *e)
{
    Shadow *s = &shadows[e - enemies];
    if (!e->pose_valid)
        update_pose(e);
    s->w = s->w + 100 > 2300 ? 2300 : s->w + 100;
    s->h = s->h < 1310 ? 1300 : s->h - 10;
    for (int part = 0; part < 26; part++)
        if (part != GL_CHEST && shape_get(e, part, 1))
            shape_down(e, part, 1, 64);
    int sign = bk.b ? -1 : 1;
    if (e->key && !(bk.step & GLB_CHANGED)) {
        int w = shape_get(e, GL_CHEST, 1) - bk.shake + rnd() * sign;
        if (w < 0) {
            w = 0;
            gl_changed();
        }
        shape_set(e, GL_CHEST, 1, w);
        shape_down(e, 26, 1, bk.shake);
        w = (rnd() & 63) * sign;
        shape_set(e, GL_CHEST, 1, shape_get(e, GL_CHEST, 1) + w);
        shape_set(e, 26, 1, shape_get(e, 26, 1) + w);
    }
    bk.shake += 2;
    bk.b = !bk.b;
    if (e->key == 120)
        gl_chest_mood(GLC_GAPES);
    if (e->key == 140)
        gl_chest_mood(GLC_OPENS);
    if ((e->key & 1) && e->key < 45) {
        gl_bleed(e, 11, 4096);
        gl_bleed(e, 15, 3096);
        gl_bleed(e, 16, 4096);
    }
}

// His death (0x801072e8): blood, the chest swells (shape 5), then the limbs shrink away under it
// and the shadow turns to blood
static void gl_melt(Enemy *e)
{
    static const uint8_t limbs[8] = { 0, 9, 5, 6, 7, 1, 2, 3 };
    static const int16_t heave[8] = { 31, 40, 22, -20, -30, 10, 22, 0 };
    if (!types[e->type].shapes)
        return;
    if (!e->pose_valid)
        update_pose(e);
    int w = shape_get(e, GL_CHEST, 5);
    if (e->sub == 1) {
        int key = e->key;
        if ((key >= 11 && key <= 89) || (key > 90 && !(key & 3)))
            for (int k = 0; k < 2; k++)
                bk_effect(e, 0, rnd() & 1, (key > 90 ? 4096 + rnd() * 8 : 5096 + rnd() * 4) - k * 2000, rnd() * 16, GL_CHEST,
                          925 - rnd() * 2, 125 - rnd() * 2, 125 - rnd() * 2);
        if (key == 50)
            bk_tint(GL_CHEST, 48, 0x202020);
        if (key > 60) {
            w += 4;
            bk.height = (int16_t)((bk.height ? bk.height : 4096) - 4 < 2048 ? 2048 : (bk.height ? bk.height : 4096) - 4);
        }
        shape_set(e, GL_CHEST, 5, w > 2048 ? 2048 : w);
        shape_place_all(e, GL_CHEST); // it draws all the others in (FUN_800485d0)
        return;
    }
    Shadow *s = &shadows[e - enemies]; // to the colour of blood (0x80107cec)
    s->rgb[0] = s->rgb[0] > 0x10 ? s->rgb[0] - 1 : 0x10;
    s->rgb[1] = s->rgb[2] = s->rgb[1] < 0xBF ? s->rgb[1] + 1 : 0xBF;
    int size = bk.scaled & 1 ? bk.scale[0][0] : 4096;
    if (size > 128)
        size -= 8;
    for (int k = 0; k < 8; k++) {
        bk.scaled |= 1u << limbs[k];
        for (int c = 0; c < 3; c++)
            bk.scale[limbs[k]][c] = (int16_t)size;
    }
    if (!(bk.shake++ & 7))
        for (int k = 0; k < 2; k++)
            bk_effect(e, 0, rnd() & 1, 4096 + rnd() * 8, rnd() * 16, GL_CHEST, (k ? 325 : 925) - rnd() * 2, 125 - rnd() * 2,
                      125 - rnd() * 2);
    w += 2;
    if (bk.twitch) {            // obj+0x16b: rests before it heaves again, by obj+0x16a
        bk.twitch--;
    } else {
        w += heave[bk.look_wait] * 2;
        if (++bk.look_wait > 7) {
            bk.look_wait = 0;
            bk.twitch = (uint8_t)((rnd() & 31) + 10);
        }
    }
    if (bk.height < 4096)       // the pose rises again
        bk.height += 16;
    shape_set(e, GL_CHEST, 5, w);
    shape_place_all(e, GL_CHEST);
}

static void gl_looks(Enemy *e) // the end of every frame (0x801002d0)
{
    if (!types[e->type].shapes || e->state == ST_DEAD)
        return;
    if (!e->pose_valid)
        update_pose(e);
    if (e->aggr) { // the higher he is, the smaller his shadow
        Shadow *s = &shadows[e - enemies];
        int32_t y = e->y < -9000 ? -9000 : e->y;
        s->w = (uint16_t)(y * 23 / 100 + 2300);
        s->h = (uint16_t)(y * 13 / 100 + 1300);
    }
    bk_spray(e, 9);
    if (bk.step & GLB_CHANGED)
        gl_chest(e);
    if (!(e->key & 31))
        for (int k = 0; k < 2; k++) {
            bk.eye[k].to_v = (int8_t)(15 - rnd() % 30);
            bk.eye[k].to_u = (int8_t)(15 - rnd() % 30);
        }
    eye_step(&bk.eye[0], -17, 18, -12, 15);
    eye_step(&bk.eye[1], -17, 18, -12, 15);
}

static void glast_tick(Enemy *e, int i, const EnemyTarget *p, uint32_t d)
{
    int32_t fwd;
    if (e->cooldown)
        e->cooldown--;
    if ((e->gl_flags & GLF_WINDOW) && e->gl_window-- == 0) { // a point less every 16 frames
        if (e->gl_points)
            e->gl_points--;
        e->gl_window = 15;
        if (!e->gl_points)
            e->gl_flags &= ~GLF_WINDOW;
    }
    gl_leon_tick(e, p);
    glast_torn_tick(e, p);
    switch (e->state) {
    case GL_WAIT:
        anim_step(e, NULL);
        if (e->trigger & 1) {
            e->vspeed = 0;
            init_shadow(e);
            new_state(e, GL_DROP);
        }
        break;
    case GL_DROP: // falls (speed + 30 a tick), lands: anims 0x19 and 9
        if (e->sub == 0) {
            e->vspeed += 0x1e;
            e->y += e->vspeed;
            if (e->y >= e->floor_y) {
                e->y = e->floor_y;
                set_anim(e, SET_GAIT, 0x19, 0);
                sound_at(e, 0);
                e->sub = 1;
            }
        } else if (anim_step(e, NULL)) {
            if (e->sub == 1) {
                set_anim(e, SET_GAIT, 9, 0);
                e->sub = 2;
            } else {
                e->cooldown = 30;   // obj+0x21e
                glast_walk(e);
            }
        }
        break;
    case GL_WALK: {
        int delta = turn_delta(e, p->x, p->z, in_cone(e, p->x, p->z, 0x338) ? 0x10 : 0x20);
        e->dir = (e->dir + delta) & 32767;
        anim_step(e, &fwd);
        if (fwd > 0)
            move_dir(e, i, e->dir, fwd);
        // check 0x8010157c
        if (!e->aggr && e->hp < 700) {
            new_state(e, GL_CHANGE);
            break;
        }
        if (p->dead || !p->can_grab)
            break;
        if (!e->cooldown && d < 4000 && in_cone(e, p->x, p->z, 0x200))
            new_state(e, GL_CLAW);
        else if (d < 2000 && in_cone(e, p->x, p->z, 0x400))
            new_state(e, GL_PATH);
        break;
    }
    case GL_PATH: { // anim 2 (0x1f0002) for 40 ticks (obj+0x158), turning 32 a tick to the next
                    // point of the zone path at Leon (obj+0x1c4 / 0x1c6, FUN_80046fb0 - Leon
                    // himself outside the zones), 64 when off by more than 824; at half speed
                    // for its first 11 ticks (obj+0x14e, the blend counter from 0x1f, >= 21).
                    // Its check (0x80103df4): below 700 the change;
                    // 2501-3999 away, within +-0x200 and no cooldown the claw
        if (e->sub == 0) {
            set_anim(e, SET_GAIT, 2, 0);
            e->timer = 40;
            e->sub = 1;
        }
        int32_t gx = e->has_goal ? e->goal_x : p->x, gz = e->has_goal ? e->goal_z : p->z;
        e->dir = (e->dir + turn_delta(e, gx, gz, 32)) & 32767;
        if (!in_cone(e, gx, gz, 824))
            e->dir = (e->dir + turn_delta(e, gx, gz, 32)) & 32767;
        anim_step(e, &fwd);
        if (e->timer >= 30) // obj+0x14e, the blend from the last pose (31 down), still >= 21
            fwd /= 2;
        if (fwd > 0)
            move_dir(e, i, e->dir, fwd);
        if (!e->aggr && e->hp < 700) {
            new_state(e, GL_CHANGE);
            break;
        }
        if (!p->dead && p->can_grab && !e->cooldown && d > 2500 && d < 4000 && in_cone(e, p->x, p->z, 0x200)) {
            new_state(e, GL_CLAW);
            break;
        }
        if (--e->timer < 0)
            glast_walk(e);
        break;
    }
    case GL_CLAW: { // 0x80101874: anim 3 or 4 (always 4 within 2500). On the hit keys (frame flag
                    // 0x10000) he turns 128 a tick; the claw - part 18 / 14 - hits within 1700, or
                    // 1500 of the point 600 along it. The other arm follows once (0x8010ab68: at key
                    // 30 / 19, from key 7 / 20) while Leon is within 4000 and +-0x200, and may hit
                    // him again. After a hit anim 9 first (steps 2 / 3)
        static const uint8_t hit_keys[2][2] = { { 26, 30 }, { 14, 17 } }, other[2][2] = { { 30, 7 }, { 19, 20 } };
        if (e->sub == 0) {
            e->iv_hit = d < 2500 ? 1 : rnd() & 1;
            set_anim(e, SET_GAIT, 3 + e->iv_hit, 0);
            e->dir = (e->dir + turn_delta(e, p->x, p->z, 0x20)) & 32767;
            e->sub = 1;
            e->sub2 = 0;        // 1 = the other arm's turn, 2 = this arm has hit
            sound_at(e, 0);
        }
        if (e->sub == 4)        // Leon is dead: he stands there
            break;
        int done = anim_step(e, &fwd);
        if (e->sub == 3) {
            if (done && p->dead) {
                e->sub = 4;
            } else if (done || (e->key >= 26 && (!in_cone(e, p->x, p->z, 824) || d > 5000))) {
                e->cooldown = done ? 10 : 5;
                glast_walk(e);
            }
            break;
        }
        if (fwd > 0)
            move_dir(e, i, e->dir, fwd);
        if (!(e->sub2 & 1) && !p->dead && e->key == other[e->iv_hit][0] && d < 4000 && in_cone(e, p->x, p->z, 0x200)) {
            int key = other[e->iv_hit][1];
            e->iv_hit ^= 1;
            e->sub2 = 1;
            set_anim(e, SET_GAIT, 3 + e->iv_hit, key);
            e->dir = (e->dir + turn_delta(e, p->x, p->z, 0x20)) & 32767;
        }
        if (e->key >= hit_keys[e->iv_hit][0] && e->key <= hit_keys[e->iv_hit][1]) {
            e->dir = (e->dir + turn_delta(e, p->x, p->z, 128)) & 32767;
            if (!(e->sub2 & 2) && !p->dead && (p->can_grab || ((e->sub2 & 1) && p->hurt)) && glast_claw_near(e, p)) {
                e->sub = 2;     // obj+0x21a bit 1: he has hit
                bk_tint(e->iv_hit ? 14 : 19, 64, 48); // 0x80105780: the claw stays bloody
                e->sub2 |= 2;
                sound_at(e, 3);
                game_blood(0, p->x, p->y - 1400, p->z, e->dir, 30, p->y);
                // the side he is struck from picks the move, mirrored for the other arm
                int side = ((p->dir - e->dir - turn_delta(e, p->x, p->z, 2048) + 16384) & 32767) < 16384;
                if (game_player_damage(15) == 2)
                    glast_torn_start(e, p);
                else
                    game_player_hurt(1 + (side ^ e->iv_hit));
            }
        }
        if (done && (e->sub == 2 || p->dead)) {
            set_anim(e, SET_GAIT, 9, 0);
            e->sub = 3;
        } else if (done) {
            e->cooldown = 10;
            glast_walk(e);
        }
        break;
    }
    case GL_CHANGE: // anims 0x0b, 0x0c, then 0x0a; reports bit 2 and 8, waits for 0x10
        if (e->sub == 0) {
            set_anim(e, SET_GAIT, 0x0b, 0);
            e->hp = easy() ? 500 : 700;
            e->trigger |= 2;
            sound_at(e, 0x0b);
            e->sub = 1;
        } else if (e->sub == 1) {
            if (anim_step(e, NULL)) {
                e->sub = 2;
                e->timer = 150;
                bk.shake = 4096;
            }
        } else if (e->sub == 2) { // stands and quivers
            gl_quiver(e);
            if (e->timer-- == 0) {
                set_anim(e, SET_GAIT, 0x0c, 0);
                bk.shake = 0;
                e->sub = 3;
            }
        } else if (e->sub == 3) {
            int done = anim_step(e, NULL);
            gl_burst(e);
            if (done) {
                set_anim(e, SET_GAIT, 0x0a, 0);
                e->aggr = 1;
                gl_changed();
                shape_set(e, GL_CHEST, 1, 0);
                shape_set(e, 26, 1, 0);
                e->sub = 4;
            }
        } else if (e->sub == 4) {
            if (anim_step(e, NULL)) {
                e->trigger |= 8;
                set_anim(e, SET_GAIT, 5, 0);
                e->sub = 5;
            }
        } else {
            if (anim_step(e, &fwd))
                sound_at(e, 0x0b);
            if (fwd > 0)
                move_dir(e, i, e->dir, fwd);
            if (e->trigger & 0x10) { // 0x801014c4
                e->cooldown = 90;
                e->gl_throw_cd = 90;
                e->gl_radius = 1350;
                e->gl_flags = 0;
                gl_chest_mood(GLC_SHUTS);
                new_state(e, GL_SECOND);
                gl_mode(e, GL2_WALK);
            }
        }
        break;
    case GL_SECOND: glast_second(e, p, d); break;
    case GL_FLINCH: // 0x80106dc8: anim 8 from key 5
        if (e->sub == 0) {
            set_anim(e, SET_GAIT, 8, 5);
            e->sub = 1;
        }
        if (anim_step(e, NULL))
            glast_walk(e);
        break;
    case ST_DYING: // anim 0x11, bit 4 for the script, then it melts (anim 0x1c)
        if (e->sub == 0) {
            set_anim(e, SET_GAIT, 0x11, 0);
            sound_at(e, 0x0d);
            e->trigger |= 4;
            e->sub = 1;
        } else if (e->sub == 1) {
            int done = anim_step(e, NULL);
            gl_melt(e);
            if (done) {
                set_anim(e, SET_GAIT, 0x1c, 0);
                e->sub = 2;
                bk.look_wait = 0;
                bk.twitch = (uint8_t)((rnd() & 31) + 10);
                bk.shake = 0;
            }
        } else {
            anim_step(e, NULL);
            gl_melt(e);
            if (!types[e->type].shapes || shape_get(e, GL_CHEST, 5) > 5096)
                e->state = ST_DEAD;
        }
        break;
    default:
        anim_step(e, NULL);
        break;
    }
}

// What a hit does. First form (0x80106958): points by the weapon (0x8010ab73) that run down
// again; at twelve he flinches. Second form (0x80106e5c): one hit in four on the floor makes him
// hop aside (one in four of these back) or, one in four again, leap; a charge ends.
static void glast_shot(Enemy *e, int weapon, int box)
{
    static const uint8_t points[19] = { 8, 1, 3, 3, 3, 10, 15, 5, 8, 10, 8, 8, 3, 2, 20, 2, 2, 20, 4 };
    if (e->state == GL_WAIT || e->state == GL_DROP || e->state == GL_CHANGE)
        return;
    bk_marks(e, weapon, box);
    if (e->aggr && (e->gl_flags & GLF_AIR))
        return;                 // dead or not, he lands first
    if (weapon != 1 && weapon != 0x10 && weapon != 0x0c)
        sound_at(e, e->aggr ? 0x0d : 2);
    if (!e->aggr && e->state == GL_FLINCH)
        return;
    e->gl_points += weapon >= 0 && weapon < 19 ? points[weapon] : 3;
    if (!(e->gl_flags & GLF_WINDOW)) {
        e->gl_flags |= GLF_WINDOW;
        e->gl_window = 15;
    }
    if (!e->aggr) {
        if (e->gl_points >= 12) {
            e->gl_points = 0;
            e->gl_flags &= ~GLF_WINDOW;
            new_state(e, GL_FLINCH);
        }
        return;
    }
    e->gl_off += 20;
    if (e->gl_mode == GL2_CHARGE) {
        e->gl_a = 0xc0;
        sound_at(e, 0x0b);
    }
    if (!e->gl_hop_cd && e->y == 0 && !(rnd() & 3) && !(e->gl_flags & GLF_JUMP)) {
        gl_hop(e, rnd() & 3 ? 1 : 4);
        if (!(rnd() & 3))
            gl_mode(e, GL2_LEAP);
    }
}

static void glast_turn(Enemy *e, int i, const EnemyTarget *p, uint32_t d)
{
    glast_tick(e, i, p, d);
    gl_looks(e);
}

static void glast_struck(Enemy *e, int i, const Hit *h)
{
    (void)i;
    if (e->state == GL_SECOND && (e->gl_mode == GL2_THROW || e->gl_held))
        return;                 // obj+0x1d3 & 0x80: nothing hits him while he has Leon
    if (e->state != GL_WAIT && e->state != GL_DROP && e->state != GL_CHANGE) {
        e->hp -= h->damage;
        if (e->hp < 0 && !e->aggr)
            e->hp = 1; // the first form cannot die: it changes at 700
    }
    game_blood(0, e->x, e->y - 1200, e->z, h->dir, 20, e->floor_y);
    glast_shot(e, h->weapon, h->box);
}

static int glast_bodies(const Enemy *e, const Body **list)
{
    static const Body body[] = { { -1, 400, 1400 }, { 26, 0, 1000 } };
    *list = body;
    return body_there(e) && e->state != GL_WAIT && e->state != GL_DROP ? 2 : 0;
}

const EnemyKind glast_kind = {
    .reset = bk_reset,
    .spawn = glast_spawn,
    .tick = glast_turn,
    .struck = glast_struck,
    .bodies = glast_bodies,
    .unmoved = 1,
};
