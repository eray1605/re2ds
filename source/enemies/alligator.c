// re2ds - the alligator.
//
// The alligator of the sewer (type 0x23, room 40A; overlay 0x80100000, docs/
// enemy-others.md section 12). A chase along a fixed course: it surfaces when
// the room script sets member 0x17 (obj+0x1d4), crawls down the channel by its
// animation's root motion, turns at x < -0x45d5 and again at z > -0x1c9b and
// eats Leon at the end. 25240 HP. The way out is the gas cylinder: once Leon
// has dropped it (flags 5:00 / 5:01, room script function 10) the alligator
// bites on it just after the first turn and crawls on with it in its jaws; a
// shot then blows it up (hit type 1, 0x801020ec): it sets flag 5:0x1e, which
// the room script waits for.
// Hurt by more than 240, past the second turn it gives up and swims away
// (types 2 / 3).
#include <math.h>
#include <nds.h>
#include <stdint.h>
#include <stdlib.h>
#include <string.h>

#include "alligator.h"
#include "anim.h"
#include "assets.h"
#include "body.h"
#include "enemy.h"
#include "game.h"
#include "kinds.h"
#include "move.h"
#include "pose.h"
#include "script.h"
#include "state.h"
#include "victim.h"
#include "voice.h"

// under water until the script calls it: in nobody's way
static int alligator_sunk(const Enemy *e) { return is_alligator(e) && e->state == ALG_WAIT && !e->sub; }

// Leon's collision bits (0x800c7802, FUN_8003316c): he ran into one of its three cylinders, snout,
// head or trunk, or it into him
static int alligator_touches(const Enemy *e, const EnemyTarget *p)
{
    const Body *b;
    if (p->dead || !p->can_grab || abs(p->y - e->y) >= 1800)
        return 0;
    for (int n = bodies(e, &b); n > 0; n--, b++) {
        int32_t x, z;
        body_at(e, b, &x, &z);
        int64_t dx = p->x - x, dz = p->z - z, touch = b->radius + player_half() + ALG_TOUCH;
        if (dx * dx + dz * dz < touch * touch)
            return 1;
    }
    return 0;
}

// Nobody moves it (status 4): Leon gives way, dead or alive (FUN_800328d4 from his side), and
// slides along it; enemy_blocks_player would stop him
void alligator_push(const Enemy *e, const EnemyTarget *p)
{
    const Body *b;
    if (alligator_sunk(e) || p->dead || abs(p->y - e->y) >= 1800)
        return;
    int32_t px = p->x, pz = p->z;
    for (int n = bodies(e, &b); n > 0; n--, b++) {
        int32_t x, z;
        body_at(e, b, &x, &z);
        float dx = (float)(px - x), dz = (float)(pz - z), dist = sqrtf(dx * dx + dz * dz);
        float over = (float)(b->radius + player_half()) - dist;
        if (over <= 0)
            continue;
        int32_t mx = (int32_t)(dx * over / (dist + 1)), mz = (int32_t)(dz * over / (dist + 1));
        game_player_shove(mx, mz);
        px += mx;
        pz += mz;
    }
}

AlligatorScene alg;

// FUN_80101b80 / FUN_80101c48: the step t of n of a move by a, eased in (a t^2 / n^2) or
// out; what to add this tick
static int ease_in_step(int n, int t, int a) { return a * t * t / (n * n) - a * (t - 1) * (t - 1) / (n * n); }
static int ease_out_step(int n, int t, int a) { return ease_in_step(n, n - t + 1, a); }

// Touched on the way (FUN_801012d0, from modes 1, 2, 3 and 7): Leon runs into it (his
// collision flag 0x800c7802) while not held, not unhittable, and it holds nothing but the
// cylinder: obj+0x224 = 1. FUN_8010135c, every tick, then bends its body: part 6's z turn
// by +40 and part 7's by -200 over 8 ticks (steps 2 / 3, eased in and out), back over 6
// (steps 4 / 5). In steps 4 / 5 a Leon still touching it is thrown (FUN_8010154c): hit from
// the front or behind (player routine 5, state 2 / 3), 60 HP (30 once it is hurt,
// obj+0x218 bit 0x20), blood on him (0x80103c04), and the lunge waits 70 ticks again
// (obj+0x238). Not ported: the PS1 also turns him to the channel's axis (FUN_8001503c).
static void alligator_touch_start(Enemy *e, const EnemyTarget *p)
{
    if (!e->ag_flinch && alligator_touches(e, p))
        e->ag_flinch = 1;
}

// A key of its move with all of its way (FUN_80019c2c): the turns carry it sideways too, no wall
// is asked. 1 at the end
static int alligator_step(Enemy *e)
{
    const Model *m = &types[e->type].model;
    int32_t ox, oz, x, z;
    int was = e->key;
    if (anim_step(e, NULL))
        return 1;
    turned_offset(m, e->anim, was, e->dir, &ox, &oz);
    turned_offset(m, e->anim, e->key, e->dir, &x, &z);
    e->x += x - ox;
    e->z += z - oz;
    return 0;
}

static void alligator_throw(Enemy *e, const EnemyTarget *p)
{
    if (!alligator_touches(e, p))
        return;
    // FUN_8010154c: player routine 5, state 2 or 3 (FUN_800152b0: facing the way it faces,
    // from behind), turned 0x600 toward the channel's axis by where it is
    int behind = ((p->dir - e->dir + 8192) & 32767) < 16384;
    int axis = e->z >= -8999 ? (behind ? 0 : 0x800) : e->x >= -15599 ? (behind ? 0x800 : 0)
               : (behind ? 0xC00 : 0x400);
    int16_t face = (int16_t)(turn_once_re2((p->dir / 8) & 0xFFF, axis, 0x600) * 8);
    game_player_face(face);
    game_blood(0, p->x, p->y - 800, p->z, e->dir, 20, p->y);
    // thrown with the room's moves: 0x80102f30 from the front, 0x801030ac from behind
    static const PlayerFling flung[2] = { { 18, 19, -800, 150, 15 }, { 20, 17, 800, 120, 120 } };
    if (game_player_damage(e->hp < ALG_HP ? 30 : 60) == 2)
        game_player_killed();
    else
        game_player_flung(NULL, &flung[behind], behind, face, 0x800);
    e->timer = 70;
}

static void alligator_flinch_tick(Enemy *e, const EnemyTarget *p)
{
    static const int8_t steps[4] = {4, 4, 3, 3};
    static const int8_t by[4][2] = {{20, -100}, {20, -100}, {-20, 100}, {-20, 100}};
    if (!e->ag_flinch)
        return;
    if (e->ag_flinch == 1) {
        e->ag_tick = 0;
        e->ag_flinch = 2;
    }
    int k = e->ag_flinch - 2, t = ++e->ag_tick, n = steps[k];
    for (int j = 0; j < 2; j++)
        e->ag_bend[j] += (int16_t)(k & 1 ? ease_out_step(n, t, by[k][j]) : ease_in_step(n, t, by[k][j]));
    if (t == n) {
        e->ag_tick = 0;
        e->ag_flinch = e->ag_flinch == 5 ? 0 : e->ag_flinch + 1;
        if (!e->ag_flinch && !alg.bite)
            e->ag_bend[0] = e->ag_bend[1] = 0;
    }
    if (k >= 2)
        alligator_throw(e, p);
}

static void cylinder_slide(int member, int to, int step)
{
    int v;
    if (game_object_member(ALG_CYLINDER, member, &v))
        game_object_member_set(ALG_CYLINDER, member, nearer((int16_t)v, to, step));
}

static void alligator_bite_tick(Enemy *e)
{
    static const struct { uint8_t ticks, out; int16_t by[2]; uint8_t dx, dy; } steps[6] = {
        { 13, 0, { 240, -320 }, 0, 0 },    { 6, 0, { -140, -60 }, 70, 0 }, { 6, 1, { -140, -60 }, 145, 25 },
        { 7, 0, { 75, 100 }, 100, 55 },    { 7, 1, { 75, 100 }, 0, 0 },    { 0, 0, { 0, 0 }, 100, 30 },
    };
    if (!alg.bite)
        return;
    if (alg.bite == 1) {
        flag_set(5, 0x1D, 1);
        alg.bite_t = 0;
        alg.bite = 2;
    }
    int k = alg.bite - 2, n = steps[k].ticks, t = alg.bite_t++;
    if (n)
        for (int j = 0; j < 2; j++) { // their first tick (t = 0): nothing, or all of it
            int by = steps[k].by[j];
            e->ag_bend[j] += (int16_t)(steps[k].out ? (t ? ease_out_step(n, t, by) : by) : t ? ease_in_step(n, t, by) : 0);
        }
    if (k == 0) {
        int z;
        if (game_object_member(ALG_CYLINDER, 0x0D, &z) && (int16_t)z - e->z < 8100)
            game_object_member_set(ALG_CYLINDER, 0x0D, e->z + 8100);
    } else {
        if (steps[k].dx)
            cylinder_slide(0x0B, 1750, steps[k].dx);
        if (steps[k].dy)
            cylinder_slide(0x0C, -210, steps[k].dy);
    }
    if (n && alg.bite_t == n) {
        alg.bite_t = 0;
        alg.bite++;
        if (k == 0) {
            update_pose(e);
            game_object_hang(ALG_CYLINDER, (int)(e - enemies), 6);
        }
    }
}

// 0x80101d18: strongly for 7 ticks, weakly for 10
static void alligator_shake_tick(void)
{
    if (!alg.shake)
        return;
    alg.shake--;
    flag_set(1, 0x1D, alg.shake > 10);
    flag_set(1, 0x1C, alg.shake > 0 && alg.shake <= 10);
}

// The camera stays where the scene puts it (1:0x17), black bars (1:0x1b)
// The sounds of its keys; at a step (sound 2) the picture trembles (0x801003f0)
static void alligator_keys(Enemy *e)
{
    static const uint8_t sounds[][3] = {
        { 0, 76, 2 }, { 0, 162, 2 }, { 1, 12, 2 }, { 1, 25, 2 }, { 2, 50, 2 }, { 2, 110, 2 }, { 3, 50, 4 }, { 3, 77, 4 },
        { 5, 2, 1 }, { 5, 80, 3 }, { 6, 6, 4 }, { 6, 30, 2 }, { 6, 34, 2 }, { 7, 4, 4 }, { 7, 25, 2 }, { 7, 36, 2 },
        { 7, 44, 2 }, { 7, 45, 4 }, { 7, 115, 4 }, { 8, 8, 4 }, { 8, 63, 4 }, { 8, 90, 2 },
    };
    if (alg.roar)
        alg.roar--;
    uint32_t played = key_sounds(e, &alg.mark, sounds, sizeof(sounds) / sizeof(sounds[0]));
    if (played & 1u << 2)
        alg.shake = 18;
    if (played & 1u << 4)
        alg.roar = 55;
}

static void alligator_scene(int on)
{
    flag_set(1, 0x17, on);
    flag_set(1, 0x1B, on);
}

static void room_sound_at(const Enemy *e, int sound) // the room bank's
{
    const int x = e->x, y = e->y, z = e->z;
    const uint8_t ins[12] = { 0x36, 2, (uint8_t)sound, 1, 0, 0, (uint8_t)x, (uint8_t)(x >> 8), (uint8_t)y, (uint8_t)(y >> 8),
                              (uint8_t)z, (uint8_t)(z >> 8) };
    game_se_on(ins);
}

// 0x80103d38: blood and scraps from the head for eight ticks
static void alligator_scraps(const Enemy *e)
{
    static const struct { uint8_t part, id, sub, sx, sy, sz; int16_t x, z; int16_t size; } fx[5] = {
        { 6, 0x26, 3, 2, 2, 4, 300, 200, 0x2000 / 64 }, { 7, 0, 6, 4, 2, 2, 300, 200, 0x4000 / 64 },
        { 7, 0, 3, 4, 2, 2, 300, 200, 0x4000 / 64 },    { 6, 8, 2, 2, 2, 4, 300, 200, 0x4000 / 64 },
        { 6, 8, 2, 2, 2, 4, 300, 200, 0x4000 / 64 },
    };
    for (int k = alg.fx == 1 ? 0 : 1; k < 5; k++) {
        int32_t at[3], local[3] = { (int8_t)rnd() * fx[k].sx + fx[k].x, (int8_t)rnd() * fx[k].sy,
                                    (int8_t)rnd() * fx[k].sz + fx[k].z };
        bone_point(e, fx[k].part, local, &at[0], &at[1], &at[2]);
        game_enemy_effect(fx[k].id, fx[k].sub, at[0], at[1], at[2], fx[k].size, k ? ((int8_t)rnd() * 16) & 0xFFF : 0);
    }
}

// Hit type 1 (0x801020ec): a shot at the cylinder in its jaws. In slow motion - from cameras 6 / 13
// and far enough down the channel seen from camera 5 - the cylinder bursts, the head's part 7 flies
// off, and it is pushed on and turned to its place while move 9 plays. It stays there.
static void alligator_blast(Enemy *e, const EnemyTarget *p)
{
    if (e->sub == 0) {
        static const int16_t at[6][3] = { { 0, -2800, 0 }, { 300, -2100, 0 }, { 0, -700, 0 },
                                          { 0, 0, 300 },   { 0, -1400, -200 }, { -500, -400, 8 } };
        int cut = game_cut_shown(), dir = (e->dir / 8) & 0xFFF, was = e->anim, key = e->key;
        sound_at(e, 4);
        if (e->kill_flag) { // FUN_800188ac
            flag_set(e->kill_flag >> 8, e->kill_flag & 0xFF, 1);
            e->kill_flag = 0;
        }
        flag_set(1, 0x17, 1);
        alg.cut = -1;
        if ((cut == 6 || cut == 13) && e->z < -13300) {
            alg.cut = (int8_t)cut;
            game_player_unseen(1);
            game_cut_change(5);
        }
        e->ag_flinch = alg.bite = 0;
        e->ag_bend[0] = e->ag_bend[1] = 0;
        alg.light = 3678;
        game_object_hang(ALG_CYLINDER, -1, 0);
        for (int k = 0; k < 6; k++) { // 0x80103240
            const int32_t local[3] = { at[k][0], at[k][1], at[k][2] };
            int32_t q[3];
            if (game_object_point(ALG_CYLINDER, local, q))
                game_enemy_effect(3, 0x0F, q[0], q[1], q[2], (k == 0 || k == 3 || k == 4 ? 0x2000 : 0x3000) / 64, 0);
        }
        game_object_burst(ALG_CYLINDER);
        // part 7 flies away from Leon and apart (0x8010419c, 0x80103534)
        int32_t hx, hy, hz;
        bone_point(e, 7, (const int32_t[3]){ 0, 0, 0 }, &hx, &hy, &hz);
        int off = (angle_between(hx, hz, p->x, p->z) / 8 + 2048) & 0xFFF;
        const uint8_t bomb[16] = { 0x7A, 0, 7, 0x38, 0x20, 0x20, (uint8_t)off, (uint8_t)(off >> 8), 700 & 0xFF, 700 >> 8, 0, 0,
                                   (uint8_t)-500, (uint8_t)(-500 >> 8), 70, 0 };
        enemy_part_bomb((int)(e - enemies), bomb);
        room_sound_at(e, 0x0F);
        game_slow_motion(1);
        alg.to = (int16_t)(dir + 160);
        if (dir == 3072) {
            if (e->z > -3000)
                e->z = -3000;
            if (was == 2 || was == 3)
                dir += key * 512 / 150 + (was == 3 ? 512 : 0);
            e->dir = (dir * 8) & 32767;
        }
        if (e->x >= -23294)
            e->z -= 1000;
        alg.v = -500;
        alg.acc = 40;
        alg.hold = 9;
        alg.fx = 0;
        alg.shake = 18;
        set_anim(e, SET_GAIT, 9, 0);
        e->sub = 1;
    }
    if (alg.fx < 8) {
        alg.fx++;
        alligator_scraps(e);
    }
    if (e->sub > 1)
        return;
    int end = alligator_step(e);
    if (end && alg.cut >= 0) {
        game_cut_change(alg.cut);
        game_player_unseen(0);
        alg.cut = -1;
    }
    if (e->key == 31)
        alg.shake = 18;
    if (alg.hold)
        alg.hold--;
    else
        game_object_member_set(ALG_CYLINDER, 0, 0);
    alg.v += alg.acc;
    if (alg.acc)
        alg.acc -= 2;
    e->x -= (alg.v * cosLerp(e->dir)) >> 12; // FUN_80014c68, half a turn round
    e->z += (alg.v * sinLerp(e->dir)) >> 12;
    if (alg.to == 3232)
        e->x = nearer(e->x, -25800, 200);
    else
        e->z = nearer(e->z, 600, 200);
    e->dir = (int16_t)(turn_once_re2((e->dir / 8) & 0xFFF, alg.to & 0xFFF, 75) * 8);
    alg.light = alg.light - 20 > 3478 ? alg.light - 20 : 3478;
    if (end) {
        flag_set(5, 0x1E, 1);
        flag_set(1, 0x17, 0);
        flag_set(1, 0x1C, 0);
        flag_set(1, 0x1D, 0);
        alg.shake = 0;
        game_slow_motion(0);
        e->flags |= EF_HOLD;
        e->state = ST_DEAD;
    }
}

// Hit type 2 (0x8010262c; scenario B: 3, 0x80102898): hurt enough past the second turn it gives up,
// shown from camera 9 (B: 7, or 14 in its place) without Leon, then camera 8 again. Camera 9 makes
// the room script's function 11 change the cameras of the channel (cut_replace).
static void alligator_away(Enemy *e)
{
    int b = flag_get(1, 1);
    switch (e->sub) {
    case 0:
        alligator_scene(1);
        flag_set(2, 7, 1);
        if (b && e->kill_flag) {
            flag_set(e->kill_flag >> 8, e->kill_flag & 0xFF, 1);
            e->kill_flag = 0;
        }
        e->ag_flinch = 0;
        e->ag_bend[0] = e->ag_bend[1] = 0;
        alg.loops = 0;
        e->sub = 1;
        break;
    case 1:
        game_player_unseen(1);
        game_cut_change(!b ? 9 : flag_get(0x1D, 0x10) ? 14 : 7);
        if (alg.hold) { // hit in the turn itself (obj+0x225)
            e->x = -20125;
            e->z = -904;
            e->dir = b ? 0 : (int16_t)(3072 * 8);
        } else if (!b) {
            e->dir = (e->dir - 1024 * 8) & 32767;
        }
        set_anim(e, SET_GAIT, b ? 8 : 7, 0);
        e->sub = 2;
        // fall through
    case 2:
        if (b)
            e->z = nearer(e->z, 0, 20);
        if (!alligator_step(e))
            break;
        if (!b) {
            room_sound_at(e, 0x0E);
            set_anim(e, SET_GAIT, 1, 0);
            e->sub = 3;
            break;
        }
        e->sub = 4;
        // fall through
    case 3:
        if (e->sub == 3) {
            if (!alligator_step(e))
                break;
            e->key = 0; // the next one goes on from here
            if (++alg.loops < 5)
                break;
        }
        game_cut_change(8);
        alligator_scene(0);
        flag_set(2, 7, 0);
        game_player_unseen(0);
        if (!b)
            set_anim(e, SET_GAIT, 8, 0);
        e->flags |= EF_HOLD;
        e->state = ST_DEAD;
        break;
    }
}

static void alligator_spawn(Enemy *e)
{
    memset(&alg, 0, sizeof(alg));
    e->hp = ALG_HP + 240;       // 0x80104442 (easy 0x80104440: also 240)
    e->floor_y = e->y;
    e->hidden = 1;              // under water until the script calls it
    set_anim(e, SET_GAIT, 0, 0);
    new_state(e, ALG_WAIT);
}

static void alligator_tick(Enemy *e, int i, const EnemyTarget *p, uint32_t d)
{
    int32_t fwd;
    (void)i;
    if (e->cooldown)
        e->cooldown--;
    if (e->state == ALG_CRAWL || e->state == ALG_TURN || e->state == ALG_END)
        alligator_touch_start(e, p);
    alligator_flinch_tick(e, p);
    alligator_bite_tick(e);
    alligator_shake_tick();
    if (alg.flinch_wait)
        alg.flinch_wait--;
    switch (e->state) {
    case ALG_WAIT: // 0x801007d8: surfaces (anim 6), turns (anim 3, +0x400); cameras 0 and 1 show it
        if (e->sub == 0) {
            if (!e->trigger)
                break;
            e->hidden = 0;
            alligator_scene(1);
            set_anim(e, SET_GAIT, 6, 0);
            e->sub = 1;
        } else if (e->sub == 1) {
            if (e->key == 70)
                game_cut_change(0);
            if (alligator_step(e)) {
                game_cut_change(1);
                e->z = -0x52DC;     // into the channel's lane
                set_anim(e, SET_GAIT, 3, 0);
                e->sub = 2;
            }
        } else if (alligator_step(e)) {
            e->dir = (e->dir + 0x400 * 8) & 32767;
            e->timer = 110;     // obj+0x238
            alligator_scene(0);
            e->leg = 0;
            new_state(e, ALG_CRAWL);
        }
        break;
    case ALG_CRAWL:
        if (e->sub == 0 || anim_step(e, &fwd)) {
            // anim 1 is the quick lunge, anim 0 the crawl (modes 2 / 1)
            set_anim(e, SET_GAIT, d > 5000 && !e->timer && (!alg.bite || alg.bite == 7) ? 1 : 0, 0);
            e->sub = 1;
            fwd = 0;
        }
        if (e->timer)
            e->timer--;
        if (fwd > 0) {
            e->x += (fwd * cosLerp(e->dir)) >> 12;
            e->z -= (fwd * sinLerp(e->dir)) >> 12;
        }
        if (e->leg == 0 && e->x < -0x45d5) {
            e->leg = 1;
            e->ag_back = (int16_t)(-0x45d5 - e->x);
            new_state(e, ALG_TURN);
        } else if (e->leg == 1 && e->z > -0x1c9b) {
            e->leg = 2;
            e->ag_back = (int16_t)(e->z + 0x1c9b);
            new_state(e, ALG_TURN);
        } else if (e->leg == 1 && flag_get(5, 0) && !alg.bite) { // 0x80100a8c: the cylinder hangs before it
            int z;
            if (game_object_member(ALG_CYLINDER, 0x0D, &z) && (int16_t)z - e->z >= 8601 && (int16_t)z - e->z < 9000) {
                alg.bite = 1;
                if (e->anim == 1)
                    set_anim(e, SET_GAIT, 0, 0);
            }
        }
        break;
    case ALG_TURN: // anim 2 then 3, a quarter turn; what it went too far is taken back, 6 a tick
        if (e->ag_back > 0) {
            if (e->leg == 1)
                e->x += 6;
            else
                e->z -= 6;
            e->ag_back -= 6;
        }
        if (e->sub == 0) {
            sound_at(e, 4);
            set_anim(e, SET_GAIT, 2, 0);
            e->sub = 1;
        } else if (e->sub == 1) {
            if (alligator_step(e)) {
                set_anim(e, SET_GAIT, 3, 0);
                e->sub = 2;
            }
        } else if (alligator_step(e)) {
            e->dir = (e->dir + 0x400 * 8) & 32767;
            new_state(e, e->leg == 2 ? ALG_END : ALG_CRAWL);
        }
        break;
    case ALG_END: // 0x80101200: anim 0 to key 0x42, then it has him (mode 4)
        if (e->sub == 0) {
            set_anim(e, SET_GAIT, 0, 0);
            e->sub = 1;
        }
        if (e->sub == 1) {
            alligator_step(e);
            if (e->key <= 0x42)
                break;
            e->ag_flinch = 0; // mode 4 (0x80101024)
            e->ag_bend[0] = e->ag_bend[1] = 0;
            e->sub = 2;
            if (p->dead)
                break;
            // 0x80100f2c: both are put in their places before another camera
            game_player_damage(500);
            game_player_grabbed(1);
            flag_set(1, 0x17, 1);
            game_cut_change(flag_get(1, 1) && flag_get(0x1D, 0x10) ? 14 : 7);
            game_object_member_set(ALG_CYLINDER, 0, 0);
            e->x = -0x5A26;
            game_set_player_pos(e->x + 0x2993, p->y, -0x393);
            set_anim(e, SET_GAIT, 4, 0);
            e->sub = 3;
        } else if (e->sub == 2) {
            anim_step(e, NULL);
        } else if (e->sub == 3) {
            alligator_step(e);
            if (e->key == 13) {
                anchor_set(e);
                game_set_player_pos(p->x, e->y, p->z); // in its jaws: his move goes from its height
                credit_kill(e, 0);
                set_anim(e, SET_GAIT, 5, 0);
                e->prey = 1;
                e->sub = 4;
            }
        } else { // it eats him: moves 5 and - for him - 1 of the third set
            if (anim_step(e, NULL) && e->sub == 4) {
                set_anim(e, SET_GAIT, 11, 0);
                e->sub = 5;
            }
            anchor_follow(e);
            if (e->prey == 4)
                game_player_voice(2);
            victim_pose(e, 1, e->prey - 1, e->dir);
            if (e->prey < 255)
                e->prey++;
        }
        break;
    case ALG_FLINCH:
        if (e->sub == 0) {
            set_anim(e, SET_GAIT, 10, 0);
            if (!alg.roar)
                sound_at(e, 0);
            e->sub = 1;
        }
        if (anim_step(e, NULL))
            new_state(e, ALG_CRAWL);
        break;
    case ALG_AWAY:
        alligator_away(e);
        break;
    case ST_DYING:
        alligator_blast(e, p);
        break;
    default:
        anim_step(e, NULL);
        break;
    }
}

// FUN_80101e40: what a hit does
static void alligator_shot(Enemy *e)
{
    if (e->state == ALG_WAIT || e->state >= ST_DYING || e->state == ALG_AWAY)
        return;
    if (alg.bite == 7) { // type 1: the cylinder goes up
        e->hp = -1;
        new_state(e, ST_DYING);
        return;
    }
    // types 2 / 3: only past the second turn (obj+0x218 bit 0x10, set from key
    // 0x71 of that turn and at the end), in camera 8
    int turning = e->state == ALG_TURN && e->sub == 2; // obj+0x225
    if (e->hp < ALG_HP && game_cut_shown() == 8 &&
        (e->state == ALG_END || (turning && e->leg == 2 && e->key > 0x71))) {
        alg.hold = (uint8_t)turning;
        new_state(e, ALG_AWAY);
        return;
    }
    if (e->state == ALG_CRAWL && !alg.flinch_wait && !(rnd() & 3)) { // type 4, one time in four
        alg.flinch_wait = 120 + (rnd() & 0x3F);
        new_state(e, ALG_FLINCH);
    } else
        sound_at(e, 5);
}

static void alligator_turn(Enemy *e, int i, const EnemyTarget *p, uint32_t d)
{
    alligator_tick(e, i, p, d);
    alligator_keys(e);
}

static void alligator_struck(Enemy *e, int i, const Hit *h)
{
    (void)i;
    e->hp -= h->damage;
    game_blood(0, e->x, e->y - 500, e->z, h->dir, 20, e->floor_y);
    alligator_shot(e);
}

static int alligator_bodies(const Enemy *e, const Body **list) // dead it is still in the way
{
    static const Body alive[] = { { -1, 3000, 600 }, { -1, 450, 1450 }, { -1, 1900, 950 } },
        shut[] = { { -1, 3000, 600 }, { -1, -150, 5500, 4800 }, { -1, 1900, 950 } }; // B: shuts half the channel (0x80102ad4)
    *list = e->state == ST_DEAD && e->anim == types[e->type].set_start[SET_GAIT] + 8 && flag_get(1, 1) ? shut : alive;
    return off_floor(e) || e->airborne || e->hidden ? 0 : 3;
}

const EnemyKind alligator_kind = {
    .spawn = alligator_spawn,
    .tick = alligator_turn,
    .struck = alligator_struck,
    .bodies = alligator_bodies,
    .unmoved = 1,
};
