// re2ds - Birkin's first form (G1).
#include <nds.h>
#include <stdint.h>
#include <stdlib.h>
#include <string.h>

#include "birkin_g1.h"
#include "actor.h"
#include "anim.h"
#include "assets.h"
#include "birkin.h"
#include "body.h"
#include "enemy.h"
#include "game.h"
#include "grab.h"
#include "kinds.h"
#include "move.h"
#include "path.h"
#include "pose.h"
#include "script.h"
#include "shapes.h"
#include "state.h"
#include "super_tyrant.h"
#include "victim.h"
#include "voice.h"

// further down
static void g1_scene_tick(Enemy *e, int i);

// obj+0x21c
#define G1F_RAGE 1
#define G1F_METER 2             // the meter runs down
#define G1F_LOW 4               // was under 200 HP
#define G1F_DEAD 0x10
#define G1F_PIPE 0x20           // had the pipe in a wall: the next swing is the quick one

// what a hit adds to the meter, by weapon (0x8010752f + weapon)
static const uint8_t g1_points[19] = { 0, 1, 4, 4, 4, 10, 20, 6, 7, 10, 10, 20, 6, 4, 20, 1, 0, 20, 2 };
// where he goes over the railing in room 303 (0x801073dc) and, by area (0x80107400: x, z, width,
// depth), the way he faces for it (0x801074c0, RE2 units)
static const int16_t g1_exit[5][2] = {
    { -25000, -25400 }, { -12200, -25300 }, { -17800, -19700 }, { -23600, -14500 }, { -12300, -14500 },
};
static const struct { int16_t x, z, w, d, dir; } g1_edge[5] = {
    { -25500, -26500, 4100, 2700, 3072 }, { -14100, -26600, 3000, 2500, 3072 }, { -19200, -21400, 2700, 3800, 0 },
    { -25300, -15600, 3900, 2400, 1024 }, { -14500, -15600, 3400, 2700, 1024 },
};

static void g1_breathe(Enemy *e, int base)
{
    for (int part = 1; part <= 2; part++)
        shape_set(e, part, 1, base - bk_breaths[bk.breath] * 5);
}

// His face as he screams at the end of the change (0x80106bd8): four triangles and two quads of the
// head (part 3, first page) show other places of the texture. As the lists of the PS1 name them
// (0x80100128, 0x80100130), counted in the display list.
#define G1_HEAD 3
#define G1_HEAD_TRIS 106
#define G1_HEAD_QUADS 23
static struct {
    uint8_t found, frame;       // corners found (20); the frame the list shows
    uint16_t at[20];            // words of model.data
} g1_face;

void g1_find_face(const EnemyType *t)
{
    static const uint8_t faces[6] = { 32, 85, 92, 104, G1_HEAD_TRIS + 9, G1_HEAD_TRIS + 22 };
    static const uint8_t params[4] = { 1, 1, 1, 2 }; // 0x20-0x23: colour, normal, texture, vertex
    const uint32_t *words = (const uint32_t *)t->model.data;
    uint32_t off = t->model.lists[G1_HEAD * t->pages];
    int corner = 0, n = 0;
    memset(&g1_face, 0, sizeof(g1_face));
    if (!off)
        return;
    const uint32_t *w = words + off / 4, *end = w + 1 + w[0];
    for (w++; w < end;)
        for (uint32_t cmds = *w++; cmds; cmds >>= 8) {
            int cmd = cmds & 255;
            if (cmd == 0x22) {
                int face = corner < G1_HEAD_TRIS * 3 ? corner / 3 : G1_HEAD_TRIS + (corner - G1_HEAD_TRIS * 3) / 4;
                corner++;
                for (int k = 0; k < 6; k++)
                    if (faces[k] == face && n < 20 && w - words <= 0xFFFF)
                        g1_face.at[n++] = (uint16_t)(w - words);
            }
            w += cmd == 0x40 ? 1 : cmd >= 0x20 && cmd <= 0x23 ? params[cmd - 0x20] : 0;
        }
    if (n == 20 && corner == G1_HEAD_TRIS * 3 + G1_HEAD_QUADS * 4)
        g1_face.found = 20;
}

static void g1_face_tick(const EnemyType *t)
{
    static const uint8_t script[5][2] = { { 0, 5 }, { 1, 4 }, { 2, 40 }, { 1, 4 }, { 0, 2 } }; // frame, ticks (0x8010750c)
    static const uint8_t place[3][2] = { { 0x2F, 0x3E }, { 0x43, 0x5F }, { 0x43, 0x6D } };     // 0x80100134
    if (bk.face_at == 5)
        return;
    if (bk.face_hold) {
        bk.face_hold--;
        return;
    }
    int f = script[bk.face_at][0], was = g1_face.frame;
    bk.face_hold = script[bk.face_at++][1];
    if (f == was || !g1_face.found)
        return;
    uint32_t *words = (uint32_t *)t->model.data;
    for (int k = 0; k < g1_face.found; k++) {
        words[g1_face.at[k]] += (uint32_t)((place[f][0] - place[was][0]) * 16 + (place[f][1] - place[was][1]) * 0x100000);
        DC_FlushRange(&words[g1_face.at[k]], 4);
    }
    g1_face.frame = (uint8_t)f;
}

static void g1_spawn(Enemy *e)
{
    int v = e->flags & 0xFFF;
    bk_reset();
    bk.eye_part[0] = 4;
    bk.eye_page[0] = 2;
    // but for variants 1 and 3 he is still slimmer and has no pipe yet: the parts but the right
    // arm's drawn at 0xc28 / 0xeb8 / 0xc28 of 0x1000, the hand with mesh 16
    if (v != 1 && v != 3) {
        e->g1_slim[0] = 0xC28;
        e->g1_slim[1] = 0xEB8;
        e->g1_bare = 1;
        shape_set(e, 1, 1, 4096); // still a man's chest and arm
        shape_set(e, 2, 1, 4096);
        shape_set(e, 4, 1, 4096);
        shape_set(e, 4, 2, 0);
        shape_place_all(e, 4);
        shape_set(e, 5, 1, 4096);
    }
    if (!e->kill_flag) {
        if (v == 2 || v == 4) {
            new_state(e, v == 2 ? G1_IMPLANT : G1_VISIT);
            set_anim(e, SET_GAIT, v == 2 ? 20 : 1, 0);
            e->no_blend = 1;
        }
        return;
    }
    e->g1_fight = 1;
    if (v == 1) {
        new_state(e, G1_WALK);
        set_anim(e, SET_GAIT, 1, 0);
    } else {
        new_state(e, G1_CHANGE);
        set_anim(e, SET_GAIT, 14, 0);
    }
}

static void g1_enter(Enemy *e, int state) { new_state(e, state); }

static int g1_turn(const Enemy *e, int dir_re2, int rate)
{
    int diff = ((dir_re2 * 8 - e->dir + 16384) & 32767) - 16384, step = rate * 8;
    return diff > step ? step : diff < -step ? -step : diff;
}

// backs off, turning 32 a tick to Leon; half as fast while the pose eases in (obj+0x14e >= 21)
static void g1_back_off(Enemy *e, int i, const EnemyTarget *p, int slow)
{
    int32_t back;
    e->dir = (e->dir + turn_delta(e, p->x, p->z, 32)) & 32767;
    anim_back(e, &back);
    if (e->timer2 < 11)
        back /= 2;
    if (slow)
        back /= 2;
    if (e->timer2 < 127)
        e->timer2++;
    if (back > 0)
        move_dir(e, i, (e->dir + 16384) & 32767, back);
}

// Leon within range (x and z) of the pipe: n1 or n2 along it from the hand (part 6, FUN_800151d4)
static int g1_pipe_near(Enemy *e, const EnemyTarget *p, int n1, int n2, int range)
{
    if (!e->pose_valid)
        update_pose(e);
    for (int k = 0; k < 2; k++) {
        int32_t at[3] = { k ? n2 : n1, 387, 0 }, x, y, z;
        bone_point(e, G1_HAND, at, &x, &y, &z);
        int64_t dx = p->x - x, dz = p->z - z;
        if (dx * dx + dz * dz < (int64_t)range * range)
            return 1;
    }
    return 0;
}

// the pipe in a wall (r around the point along it):
// sparks (effect 0x1061fa0, four of them)
static int g1_pipe_wall(Enemy *e, int along, int r)
{
    int32_t at[3] = { along, along ? 387 : 0, 0 }, x, y, z;
    if (!e->pose_valid)
        update_pose(e);
    bone_point(e, G1_HAND, at, &x, &y, &z);
    if (!game_wall_at(x, y + (along ? 150 : 0), z, r))
        return 0;
    for (int k = 0; k < 4; k++)
        game_enemy_effect(1, 6, x - (int)(rnd() & 0x7F) + 0x40, y - (int)(rnd() & 0xFF) + 0x80,
                          z - (int)(rnd() & 0x7F) + 0x40, 0x1FA0 / 64, e->dir / 8);
    g1_enter(e, G1_STUCK);
    e->cooldown = 30;
    return 1;
}

// A swing hits Leon: he flies the way the pipe goes (to one side of the line between them, the
// back-hand e->g1_second to the other): on his face when he looks that way, else he is turned
// against it and thrown on his back (0x801015f0, 0x801061d8)
static void g1_swing_hit(Enemy *e, const EnemyTarget *p, int quick)
{
    int a = angle_to(e, p->x, p->z) + (e->g1_second ? 8192 : -8192);
    int same = ((p->dir - a + 8192) & 32767) < 16384, first = types[e->type].set_start[2];
    const Model *set = &types[e->type].model;
    sound_at(e, 6);
    game_blood(0, p->x, p->y - 1400, p->z, (int16_t)(a & 32767), 30, p->y);
    e->g1_flags &= ~G1F_RAGE;
    game_player_damage_spare(30); // only the last blow at a Leon who is down kills (G1_FINISH)
    if (same) {
        game_player_down(set, first, 1);
    } else if (quick && !e->g1_second) {
        game_player_down(set, first, 2); // on his face, already falling
    } else {
        game_player_face((int16_t)((a + 16384) & 32767));
        game_player_down(set, first, 0);
    }
}

static void g1_swing_aim(Enemy *e, const EnemyTarget *p, int rate)
{
    e->dir = (e->dir + turn_delta(e, p->x, p->z, rate)) & 32767;
    if (e->g1_second && !in_cone(e, p->x, p->z, 0x400))
        e->dir = (e->dir + 0x80 * 8) & 32767;
}

// keys with the frame flags 0x10000 / 0x20000 (the pipe hits)
static int g1_hit_key(const Enemy *e)
{
    int a = e->anim - types[e->type].set_start[SET_GAIT], k = e->key;
    return a == 2 ? k >= 28 && k <= 36 : a == 4 ? k >= 32 && k <= 39 : a == 6 ? k >= 42 && k <= 45
         : a == 8 ? k >= 11 && k <= 22 : a == 11 ? k >= 23 && k <= 26 : 0;
}

static void g1_check(Enemy *e, const EnemyTarget *p, uint32_t d) // 0x80100ef8, the later ones win
{
    int next = -1, near = in_cone(e, p->x, p->z, 0x338);
    if (near && d < 1500) {
        next = G1_BACK;
        if (e->cooldown < 10 && (rnd() & 1))
            next = G1_CHOP;
    }
    if (!e->cooldown && p->can_grab) {
        if (near && d > 1800 && d < 3000) {
            next = G1_SWING;
            if ((e->g1_flags & G1F_RAGE) && (rnd() & 3))
                next = G1_QUICK;
            if (e->g1_flags & G1F_PIPE)
                next = G1_QUICK;
        }
        if (in_cone(e, p->x, p->z, 0x270) && d > 1800 && d < 2500 && !(rnd() & 3))
            next = G1_QUICK;
        if (near && d < 1800)
            next = G1_CHOP;
    }
    if (!p->can_grab && d < 3000)
        next = G1_FINISH;
    if (next >= 0)
        g1_enter(e, next);
}

// Leon cut down (his routine 6, 0x80106630): move 7 of the third set on him, blood for 10 frames
static void g1_victim_tick(Enemy *e)
{
    const EnemyType *t = &types[e->type];
    int anim = t->set_start[2] + 7;
    if (!e->g1_kill || anim >= t->model.header->num_anims)
        return;
    int key = e->g1_kill - 1, count = t->model.anims[anim].count;
    if (key < 10)
        game_blood(1, grab.ax, e->floor_y - 1400 + key * 60, grab.az, (int16_t)(rnd() << 7), 20, e->floor_y);
    if (key == 5) {
        leon_blood(8, 64, 0x202030);
        leon_blood(0, 128, 0x101030);
    }
    game_player_pose(&t->model, anim, key < count ? key : count - 1, grab.ax, grab.az, grab.dir);
    if (key < count)
        e->g1_kill++;
}

static void g1_tremble(Enemy *e, int more) // part 2 to and fro, by obj+0x15a
{
    shape_set(e, 2, 1, shape_get(e, 2, 1) + bk.shake * bk.a);
    bk.shake += more;
    bk.a = -bk.a;
}

static void g1_looks(Enemy *e) // 0x80100330: the end of every frame
{
    if (!types[e->type].shapes)
        return;
    if (!e->pose_valid)
        update_pose(e);
    bk.breath = (bk.breath + 1) & 63;
    if (bk.burns)
        bk.burns--;
    bk_spray(e, 2);
    eye_step(&bk.eye[0], -17, 20, -17, 20);
    bk_twitch(e, 2);
}

static void g1_tick(Enemy *e, int i, const EnemyTarget *p, uint32_t d)
{
    int32_t fwd = 0;
    int rage = e->g1_flags & G1F_RAGE;
    g1_victim_tick(e);
    if (e->cooldown)
        e->cooldown--;
    if ((e->g1_flags & G1F_METER) && e->g1_decay-- == 0) { // 1 off every 16 frames
        if (e->g1_meter)
            e->g1_meter--;
        e->g1_decay = 15;
        if (!e->g1_meter)
            e->g1_flags &= ~G1F_METER;
    }
    if (e->g1_flags & G1F_LOW)
        e->g1_flags |= G1F_RAGE;
    switch (e->state) {
    case G1_CHANGE: // 0x80102bc8
        if (e->sub < 4)
            g1_breathe(e, 4096);
        switch (e->sub) {
        case 0: // waits for the script
            anim_step(e, NULL);
            if (e->trigger & 1) {
                e->sub = 1;
                e->timer = 120;
            }
            break;
        case 1:
            anim_step(e, &fwd);
            if (fwd > 0)
                move_dir(e, i, e->dir, fwd);
            if (e->timer-- <= 0) {
                e->sub = 2;
                set_anim(e, SET_GAIT, 18, 0);
            }
            break;
        case 2: { // tears the pipe off (in his hand from key 118 on)
            int done = anim_step(e, &fwd);
            if (fwd > 0)
                move_dir(e, i, e->dir, fwd);
            if (e->key >= 118)
                e->g1_bare = 0;
            if (done) {
                e->sub = 3;
                e->timer = 90;
                bk.shake = 5;
                bk.a = 1;
            }
            break;
        }
        case 3:
            if (e->timer-- <= 0) {
                e->sub = 4;
                set_anim(e, SET_GAIT, 15, 0);
            }
            if (e->timer < 40) // the shoulder starts to tremble
                g1_tremble(e, 5);
            break;
        case 4: { // grows
            if (e->g1_slim[0]) {
                e->g1_slim[0] += 30;
                e->g1_slim[1] += 10;
                if (e->g1_slim[0] > 0x1000)
                    e->g1_slim[0] = 0;
            }
            int done = anim_step(e, &fwd);
            if (fwd > 0)
                move_dir(e, i, e->dir, fwd);
            if (e->key == 15) { // blood where the shoulder bursts
                static const int16_t burst[5][3] = { { 0, 0, 0x1000 }, { 1, -200, 0x1000 }, { 0, -400, 0xC18 }, { 0, -600, 0x830 }, { 1, 200, 0x830 } };
                for (int k = 0; k < 5; k++)
                    bk_effect(e, 0, burst[k][0], burst[k][2], e->dir / 8, 2, 100, burst[k][1], -200);
            }
            if (e->key >= 21) { // chest, shoulder and arm to their new shape, the eye on it still shut
                shape_down(e, 1, 1, 200);
                shape_down(e, 2, 1, 200);
                int arm = shape_get(e, 4, 1) - 200;
                shape_set(e, 4, 2, arm < 0 ? 4096 : shape_get(e, 4, 2) + 200);
                shape_set(e, 4, 1, arm < 0 ? 0 : arm);
            }
            g1_tremble(e, 0);
            shape_down(e, 5, 1, 100);
            shape_place_all(e, 5);
            if (done) {
                bk.b = 10;
                bk.breath = 0;
                e->sub = 5;
                e->timer = 90;
                set_anim(e, SET_GAIT, 19, 0);
            }
            break;
        }
        case 5:
            if (e->timer-- <= 0) {
                e->sub = 6;
                bk.face_at = bk.face_hold = 0;
                bk_look(0, 0);
            }
            g1_breathe(e, 0);
            if (bk.shake > 0)
                g1_tremble(e, -10);
            if (e->timer < 70) { // the eye opens, looks one way and the other
                shape_down(e, 4, 2, bk.b * 10);
                bk.b++;
            }
            if (e->timer == 40)
                bk_look(-10, 14);
            else if (e->timer == 10)
                bk_look(-10, -14);
            break;
        default: { // his move 19 to key 50, then from the start to the end
            int done = anim_step(e, NULL);
            if (e->sub == 6 && e->key == 50) {
                e->sub = 7;
                bk.face_at = bk.face_hold = 0;
                set_anim(e, SET_GAIT, 19, 0);
            } else if (e->sub == 7 && done) {
                g1_enter(e, G1_WALK);
            }
            g1_face_tick(&types[e->type]);
            break;
        }
        }
        break;
    case G1_WALK: { // 0x801010c0
        if (e->sub == 0) {
            set_anim(e, SET_GAIT, rage ? 12 : 1, 0);
            e->sub = 1;
            e->timer = 16; // the pose eases in: half speed
        }
        int32_t gx = e->has_goal ? e->goal_x : p->x, gz = e->has_goal ? e->goal_z : p->z;
        e->dir = (e->dir + turn_delta(e, gx, gz, 16)) & 32767;
        if (!in_cone(e, gx, gz, 0x338))
            e->dir = (e->dir + turn_delta(e, gx, gz, 32)) & 32767;
        int done = anim_step(e, &fwd);
        if (e->timer) {
            e->timer--;
            fwd /= 2;
        }
        if (!camera_view_area(e->x, e->z)) // out of the picture he is faster
            fwd += 40;
        if (fwd > 0)
            move_dir(e, i, e->dir, fwd);
        if (done && !(rnd() & 3))
            sound_at(e, 7);
        if (!p->dead)
            g1_check(e, p, d);
        break;
    }
    case G1_SWING:
    case G1_QUICK: { // 0x80101238: move 4 (11 the quick one; in a rage from key 33 / 17), then the back-hand 8
        int quick = e->state == G1_QUICK;
        if (e->sub == 0) {
            set_anim(e, SET_GAIT, quick ? 11 : 4, rage ? (quick ? 17 : 33) : 0);
            if (rage)
                sound_at(e, 3);
            if (quick)
                e->g1_flags &= ~G1F_PIPE;
            e->g1_second = 0;
            e->timer = rage ? 3 : 15;
            e->timer2 = 0;
            e->sub = 1;
        }
        int done = anim_step(e, &fwd);
        if (e->timer) {
            e->timer--;
            fwd /= 2;
        }
        if (fwd > 0)
            move_dir(e, i, e->dir, fwd);
        if (done) {
            e->cooldown = (uint8_t)(e->timer2 + 30);
            g1_enter(e, G1_WALK);
            break;
        }
        if (!e->g1_second && e->key > 5 && e->key < (quick ? 20 : 30)) { // Leon got away: gives up
            e->dir = (e->dir + turn_delta(e, p->x, p->z, 32)) & 32767;
            if (d > 3800 || !in_cone(e, p->x, p->z, 0x52C)) {
                e->cooldown = 10;
                g1_enter(e, (rnd() & 3) ? G1_WALK : G1_ROAR);
                break;
            }
        }
        // missed: the back-hand; after a hit one time in four (never after the quick one's)
        if (e->anim == types[e->type].set_start[SET_GAIT] + (quick ? 11 : 4) && e->key == (quick ? 30 : 46) &&
            (!e->g1_second || (!quick && !(rnd() & 3)))) {
            set_anim(e, SET_GAIT, 8, 0);
            e->g1_second = 1;
            break;
        }
        if (!g1_hit_key(e))
            break;
        g1_swing_aim(e, p, 32);
        if (p->can_grab && !p->dead && g1_pipe_near(e, p, 500, 1100, 900)) {
            g1_swing_hit(e, p, quick);
            e->g1_second = 1;
            e->timer2 = 15;
        }
        g1_pipe_wall(e, 800, 400);
        break;
    }
    case G1_CHOP: { // 0x801019f0: move 2 (in a rage from key 10)
        if (e->sub == 0) {
            set_anim(e, SET_GAIT, 2, rage ? 10 : 0);
            e->sub = 1;
        }
        e->dir = (e->dir + turn_delta(e, p->x, p->z, 8)) & 32767;
        int done = anim_step(e, &fwd);
        if (fwd > 0)
            move_dir(e, i, e->dir, fwd);
        if (g1_hit_key(e)) {
            e->dir = (e->dir + turn_delta(e, p->x, p->z, 16)) & 32767;
            if (p->can_grab && !p->dead && g1_pipe_near(e, p, 500, 1000, 800)) {
                sound_at(e, 6);
                game_blood(0, p->x, p->y - 1400, p->z, e->dir, 30, p->y);
                e->g1_flags &= ~G1F_RAGE;
                game_player_damage_spare(20);
                game_player_down(&types[e->type].model, types[e->type].set_start[2], 2);
            }
        }
        if (done) {
            e->cooldown = 15;
            g1_enter(e, G1_WALK);
        }
        break;
    }
    case G1_BACK: // 0x801023e8 / 0x80102484: too close, 60 frames back
        if (e->sub == 0) {
            set_anim(e, SET_GAIT, rage ? 12 : 1, 0);
            e->timer = 60;
            e->timer2 = 0;
            e->sub = 1;
        }
        g1_back_off(e, i, p, 0);
        if (e->timer-- <= 0 || (d > 2500 && in_cone(e, p->x, p->z, 0x400)))
            g1_enter(e, G1_WALK);
        break;
    case G1_FINISH: // 0x80101c54
        switch (e->sub) {
        case 0: // backs off to the right distance while Leon is down: 60-90 frames to get away
            set_anim(e, SET_GAIT, rage ? 12 : 1, 0);
            e->timer = 60;
            e->g1_wait = 90;
            e->timer2 = 0;
            e->g1_second = 0;
            e->sub = 1;
            // fall through
        case 1: {
            g1_back_off(e, i, p, d > 2400);
            int in_reach = d > 2000 && d < 3300 && in_cone(e, p->x, p->z, 0x100);
            if (e->timer)
                e->timer--;
            if (in_reach) {
                if (!e->timer)
                    e->sub = 2;
                e->g1_second = 1;
            }
            if (e->g1_wait-- == 0) {
                if (e->g1_second)
                    e->sub = 2;
                else
                    g1_enter(e, (rnd() & 1) ? G1_WALK : G1_ROAR);
                e->cooldown = 10;
            }
            break;
        }
        case 2:
            set_anim(e, SET_GAIT, 6, rage ? 10 : 0);
            e->g1_second = 0;
            e->sub = 3;
            // fall through
        case 3: { // the blow (move 6)
            int done = anim_step(e, &fwd);
            if (fwd > 0)
                move_dir(e, i, e->dir, fwd);
            if (g1_hit_key(e)) {
                if (e->key == 42 && g1_pipe_wall(e, 0, 200))
                    break;
                // the flag that Leon is down is not asked: it gets him all the same
                if (!e->g1_second && !p->dead && p->hp >= 0 && g1_pipe_near(e, p, 300, 1100, 600)) {
                    game_player_damage(500);
                    credit_kill(e, 0);
                    game_player_grabbed(1);
                    game_player_voice(3);
                    sound_at(e, 1);
                    grab.ax = p->x;
                    grab.az = p->z;
                    grab.dir = p->dir;
                    e->g1_kill = 1;
                    e->g1_second = 1;
                    e->g1_flags &= ~G1F_RAGE;
                }
            }
            if (done) {
                e->sub = 4;
                if (!e->g1_second) {
                    e->cooldown = 10;
                    g1_enter(e, (rnd() & 1) ? G1_WALK : G1_ROAR);
                }
            }
            break;
        }
        case 4: // Leon is dead: back 60 frames, once more, then he walks away
            set_anim(e, SET_GAIT, 1, 0);
            e->timer = 60;
            e->timer2 = 0;
            e->sub = 5;
            // fall through
        case 5:
            g1_back_off(e, i, p, 0);
            if (e->timer-- <= 0) {
                e->sub = 7;
                set_anim(e, SET_GAIT, 6, 0);
            }
            break;
        case 7:
            if (e->key == 43) {
                sound_at(e, 1);
                game_blood(0, grab.ax, e->floor_y - 200, grab.az, e->dir, 20, e->floor_y);
            }
            if (anim_step(e, NULL)) {
                e->sub = 9;
                set_anim(e, SET_GAIT, 19, 0);
            }
            break;
        case 9:
            if (anim_step(e, NULL)) {
                e->sub = 11;
                set_anim(e, SET_GAIT, 1, 0);
            }
            break;
        default:
            e->dir = (e->dir + turn_delta(e, p->x, p->z, -32)) & 32767;
            anim_step(e, &fwd);
            if (fwd > 0)
                move_dir(e, i, e->dir, fwd);
            break;
        }
        break;
    case G1_STUCK: // 0x801025b0
        if (e->sub == 0) {
            set_anim(e, SET_GAIT, 7, 0);
            e->g1_flags |= G1F_PIPE;
            e->sub = 1;
        }
        e->dir = (e->dir + turn_delta(e, p->x, p->z, 16)) & 32767;
        if (anim_step(e, NULL)) {
            e->cooldown = 40;
            g1_enter(e, (rnd() & 1) ? G1_WALK : G1_ROAR);
            if (!(rnd() & 1) && p->can_grab && in_cone(e, p->x, p->z, 0x100)) {
                g1_enter(e, G1_FINISH); // the deadly blow at once
                e->sub = 2;
            }
        }
        break;
    case G1_ROAR: // 0x80102700
        if (e->sub == 0) {
            set_anim(e, SET_GAIT, 17, 0);
            e->dir = (e->dir + turn_delta(e, p->x, p->z, 64)) & 32767;
            e->g1_flags |= G1F_RAGE;
            e->sub = 1;
        }
        if (anim_step(e, NULL)) {
            e->cooldown = 10;
            e->g1_flags |= G1F_RAGE;
            g1_enter(e, G1_WALK);
        }
        break;
    case G1_REEL:
    case G1_LAST:
        if (e->sub == 0) { // hit from behind move 9, else 10
            int behind = ((p->dir - e->dir + 8192) & 32767) < 16384;
            set_anim(e, SET_GAIT, behind ? 9 : 10, 0);
            e->sub = 1;
            if (e->state == G1_LAST) {
                e->g1_flags |= G1F_RAGE | G1F_DEAD;
                if (e->kill_flag) {
                    flag_set(e->kill_flag >> 8, e->kill_flag & 0xFF, 1);
                    e->kill_flag = 0;
                }
            }
        }
        if (e->state == G1_LAST)
            e->hp = 0;
        if (e->sub == 1) {
            e->hit_lock = 2; // out of reach of shots
            int done = anim_step(e, &fwd);
            if (fwd)
                move_dir(e, i, fwd > 0 ? e->dir : (e->dir + 16384) & 32767, abs(fwd));
            if (!done)
                break;
            if (e->state == G1_REEL) {
                sound_at(e, 7);
                g1_enter(e, G1_ROAR);
                break;
            }
            set_anim(e, SET_GAIT, 17, 0);
            e->sub = 2;
        } else if (e->sub == 2) {
            e->dir = (e->dir + turn_delta(e, p->x, p->z, 16)) & 32767;
            if (anim_step(e, NULL)) {
                set_anim(e, SET_GAIT, 4, 33);
                sound_at(e, 3);
                e->g1_second = 0;
                e->sub = 3;
            }
        } else {
            int done = anim_step(e, &fwd);
            if (fwd > 0)
                move_dir(e, i, e->dir, fwd);
            if (!e->g1_second && e->key == 46) {
                set_anim(e, SET_GAIT, 8, 0);
                e->g1_second = 1;
            } else if (done) {
                g1_enter(e, G1_FLEE);
            } else if (g1_hit_key(e)) {
                g1_swing_aim(e, p, 16);
                if (p->can_grab && !p->dead && g1_pipe_near(e, p, 500, 1100, 900))
                    g1_swing_hit(e, p, 0);
            }
        }
        break;
    case G1_FLEE: { // 0x801027f8
        if (e->sub == 0) { // the nearest of the places
            int64_t best = INT64_MAX;
            for (int k = 0; k < 5; k++) {
                int64_t dx = e->x - g1_exit[k][0], dz = e->z - g1_exit[k][1];
                if (dx * dx + dz * dz < best) {
                    best = dx * dx + dz * dz;
                    e->g1_spot = (uint8_t)k;
                }
            }
            set_anim(e, SET_GAIT, 14, 0);
            e->sub = 1;
            e->sight_timer = 7;
        }
        if (e->sub >= 3) { // over the railing and down (move 16): nothing holds him
            e->hp = -1;
            e->hit_lock = 2;
            int done = anim_step(e, &fwd);
            e->x += (fwd * cosLerp(e->dir)) >> 12;
            e->z -= (fwd * sinLerp(e->dir)) >> 12;
            if (done) {
                e->hidden = 1;
                e->state = ST_DEAD;
            }
            break;
        }
        e->hp = 0;
        int32_t gx = g1_exit[e->g1_spot][0], gz = g1_exit[e->g1_spot][1];
        if (e->sight_timer == 7) // after the one to Leon
            update_goal_at(e, gx, gz);
        if (e->has_goal) {
            gx = e->goal_x;
            gz = e->goal_z;
        }
        if (e->sub == 1) {
            for (int k = 4; k >= 0; k--)
                if (e->x >= g1_edge[k].x && e->x < g1_edge[k].x + g1_edge[k].w && e->z >= g1_edge[k].z &&
                    e->z < g1_edge[k].z + g1_edge[k].d) {
                    e->sub = 2;
                    e->timer = g1_edge[k].dir;
                }
        }
        if (e->sub == 1)
            e->dir = (e->dir + turn_delta(e, gx, gz, 16)) & 32767;
        else
            e->dir = (e->dir + g1_turn(e, e->timer, 32)) & 32767;
        anim_step(e, &fwd);
        int moved = fwd <= 0 || move_dir(e, i, e->dir, fwd);
        if (e->sub == 2 && !moved && abs(g1_turn(e, e->timer, 2048)) < 16 * 8) { // at the railing
            set_anim(e, SET_GAIT, 16, 0);
            e->sub = 3;
        }
        break;
    }
    default:
        anim_step(e, NULL);
        break;
    }
}

static void g1_shot(Enemy *e, int weapon, int box)
{
    bk_marks(e, weapon, box);
    bk.twitch = 1;
    bk.twitch_step = 0;
    if (weapon != 1 && weapon != 16)
        sound_at(e, 8);
    if (e->g1_flags & G1F_DEAD) {
        e->hp = 0;
        return;
    }
    if (e->hp < 0) {
        g1_enter(e, G1_LAST);
        return;
    }
    if (!(e->g1_flags & G1F_LOW) && e->hp < 200) {
        e->g1_meter = 50;
        e->g1_flags |= G1F_LOW;
    }
    if (e->state == G1_REEL)
        return;
    if (!(e->g1_flags & G1F_RAGE)) {
        int n = weapon > 0 && weapon < 19 ? g1_points[weapon] : 0;
        if (weapon == 9) // the grenade: half of it farther off
            n = box == 0 ? n : n / 2;
        e->g1_meter += n;
        if (!(e->g1_flags & G1F_METER)) {
            e->g1_flags |= G1F_METER;
            e->g1_decay = 15;
        }
    }
    if (e->g1_meter < 12)
        return;
    e->g1_meter = 0;
    e->g1_flags &= ~G1F_METER;
    g1_enter(e, G1_REEL);
}

static void g1_start(Enemy *e)
{
    actor_spawn(e);
    g1_spawn(e);
}

static void g1_turns(Enemy *e, int i, const EnemyTarget *p, uint32_t d)
{
    if (is_g1(e)) { // a scene has him but for the change it starts itself
        if (!flag_get(2, 7) || e->state == G1_CHANGE || e->state == G1_FLEE)
            g1_tick(e, i, p, d);
        g1_looks(e);
    } else if (g1_scene(e)) {
        g1_scene_tick(e, i);
        g1_looks(e);
    } else {
        anim_step(e, NULL);
    }
}

static void g1_struck(Enemy *e, int i, const Hit *h)
{
    (void)i;
    actor_bleed(e, h);
    if (is_g1(e))
        g1_shot(e, h->weapon, h->box);
}

static int g1_spared(const Enemy *e) { return g1_scene(e) || (is_g1(e) ? e->state == G1_CHANGE : actor_stands(e)); }

static int g1_bodies(const Enemy *e, const Body **list)
{
    static const Body body[] = { { -1, 0, 800 } };
    *list = body;
    return body_there(e) && is_g1(e) && e->state != G1_CHANGE && e->state != G1_FLEE;
}

const EnemyKind g1_kind = {
    .reset = bk_reset,
    .spawn = g1_start,
    .tick = g1_turns,
    .struck = g1_struck,
    .spared = g1_spared,
    .bodies = g1_bodies,
    .wall = 800,
};

// Room 219. Member 0x17 leads him; the parts not in the picture are left out.
#define G1_ARM_PARTS (0xFFFFu & ~(7u << 4 | 63u << 10))
static void g1_embryo_drop(Enemy *e, int32_t y) // out of his hand (0x801038e0): turned 600 / 0 / 1024
{
    GmMtx m = gm_one;
    gm_turn(m.r, 600 * 8, 0, 1024 * 8);
    memcpy(bk.em[0].r, m.r, sizeof(m.r));
    bk.em[0].world = 1;
    bk.em[0].y = y;
}

static void g1_mouth_tick(const Enemy *e) // 0x80103dd0: what still shows of it in Ben's mouth
{
    if (!bk.em[1].step)
        return;
    int32_t at[3] = { 246 + 16, -251 + 112, 0 }, o[3];
    if (bk.em[1].step == 1) {
        bk.em[1].on = bk.em[1].step = 2;
        bk.em[1].w = 4096;
        bk.em[1].way = 1;
        bk.em[1].flip = (rnd() & 3) + 1;
        bk.em[1].wait = 30;
        bk.em[1].sx = 4096;
    }
    if (bk.em[1].step == 2) {
        if (bk.em[1].wait-- == 0) {
            bk.em[1].step = 3;
            bk.em[1].wait = 60;
        }
    } else if (bk.em[1].step == 3) {
        bk.em[1].sx -= 20;
        if (bk.em[1].wait-- == 0)
            bk.em[1].step = 4;
    } else {
        bk.em[1].sx -= 512;
        if (bk.em[1].sx < 0) {
            bk.em[1].step = bk.em[1].on = 0;
            return;
        }
    }
    shape_set((Enemy *)e, 18, 1, 4096 - bk.em[1].w);
    shape_set((Enemy *)e, 18, 2, bk.em[1].w);
    bk.em[1].w += bk.em[1].way * 1024;
    for (int k = 0; k < 3; k++) { // it wriggles; blood each time it turns
        if (k == 0 ? bk.em[1].flip-- != 0 : k == 1 ? bk.em[1].w >= 0 : bk.em[1].w <= 4096)
            continue;
        bk.em[1].way = k == 0 ? -bk.em[1].way : k == 1 ? 1 : -1;
        bk.em[1].flip = (rnd() & 3) + 1;
        if (k)
            bk.em[1].w += bk.em[1].way * 1024;
        if (enemy_part_point(0, BONE_HEAD, at, o))
            game_enemy_effect(0, 0x14, o[0], o[1], o[2], (rnd() + 3548) / 64, 0);
    }
}

static void g1_eye_opens(Enemy *e, int shut) // as the script wants it: +10 faster each frame
{
    int8_t *n = shut ? &bk.a : &bk.b;
    int w = shape_get(e, 4, 2) + (shut ? *n * 10 : -*n * 10);
    if (*n < 90)
        ++*n;
    shape_set(e, 4, 2, w < 0 ? 0 : w > 4096 ? 4096 : w);
}

static void g1_scene_tick(Enemy *e, int i)
{
    int32_t fwd = 0;
    int bits = e->trigger, implant = e->state == G1_IMPLANT;
    if (!types[e->type].shapes) {
        anim_step(e, NULL);
        return;
    }
    if (implant) switch (e->sub) { // 0x801034d0
    case 0: // the hand over Ben
        bk.hidden = G1_ARM_PARTS;
        bk.em[0].on = 1;
        bk.em[0].rx = -200;
        bk.em[0].sx = 4096;
        bk.em[0].sz = 0;
        shape_set(e, 4, 1, 0);
        shape_set(e, 4, 2, 4096);
        e->sub = 1;
        /* fallthrough */
    case 1:
        if (bits & 1) {
            e->sub = 2;
            bk.b = 1;
        }
        break;
    case 2: { // the embryo grows out of it
        int done = anim_step(e, NULL);
        bk.em[0].sz += 409;
        shape_set(e, 17, 1, 4096 - bk.b * 4096);
        shape_set(e, 17, 2, bk.b * 4096);
        bk.b ^= 1;
        if (done)
            e->sub = 3;
        break;
    }
    case 3:
        shape_set(e, 17, 1, shape_get(e, 17, 1) - 128);
        e->sub = 5;
        break;
    case 5:
        shape_set(e, 17, 1, shape_get(e, 17, 1) + 256);
        bk.em[0].sz -= 20;
        e->sub = 6;
        e->timer = 30;
        e->timer2 = 0;
        bk.em[1].step = 1;
        break;
    case 6:
        shape_set(e, 17, 2, shape_get(e, 17, 2) + 256);
        bk.em[0].rx += e->timer2;
        e->timer2 += e->timer < 5 ? -3 : 3;
        if (e->timer-- == 0) {
            GmMtx m;
            sut_part(e, G1_HAND, &m);
            int32_t at[3] = { 12, 134, 30 }, to[3];
            gm_apply(&m, at, to);
            g1_embryo_drop(e, to[1]);
            e->sub = 7;
            e->timer = 30;
            bk.a = 3;
            set_anim(e, SET_GAIT, 0, 0);
        }
        break;
    case 7: { // falls to the floor, turning, and bounces
        anim_step(e, NULL);
        GmMtx m = gm_one, r;
        gm_turn(m.r, e->timer2 * 8, 0, 0);
        for (int a = 0; a < 3; a++)
            for (int b = 0; b < 3; b++)
                r.r[a][b] = (m.r[a][0] * bk.em[0].r[0][b] + m.r[a][1] * bk.em[0].r[1][b] + m.r[a][2] * bk.em[0].r[2][b]) >> 12;
        memcpy(bk.em[0].r, r.r, sizeof(r.r));
        e->timer2 -= 2;
        bk.em[0].y += e->timer;
        e->timer += 9;
        if (bk.em[0].y > 0) {
            bk.em[0].y = 0;
            e->timer = -(e->timer >> 3);
            if (bk.a-- == 0) {
                e->sub = 8;
                e->timer = 8;
                set_anim(e, SET_GAIT, 1, 0);
                bk.a = bk.b = 0;
            }
            shape_set(e, 17, 2, shape_get(e, 17, 2) - 256);
        }
        shape_set(e, 17, 2, shape_get(e, 17, 2) - 256);
        move_dir(e, i, (e->dir + 16384) & 32767, 20);
        break;
    }
    default: // it lies there and writhes, he comes to
        shape_set(e, 17, 2, shape_get(e, 17, 2) + (e->sub == 8 ? 64 : -64));
        if (e->timer-- == 0) {
            e->sub ^= 1;
            e->timer = 8;
        }
        if (bits & 2)
            g1_eye_opens(e, 0);
        if (bits & 4) {
            anim_step(e, &fwd);
            if (fwd > 0)
                move_dir(e, i, e->dir, fwd);
        }
        break;
    } else { // 0x801042d4
        static const uint8_t bit[7] = { 1, 2, 0, 0, 4, 0x10, 0 };
        int done = 0;
        if (e->sub == 0) {
            bk.hidden = G1_ARM_PARTS;
            shape_set(e, 4, 1, 0);
            shape_set(e, 4, 2, 4096);
        } else if (e->sub == 3 && e->anim_set) { // the room's own move
            const ModelAnim *a = &e->anim_set->anims[0];
            e->key++;
            fwd = frame_speed(e->anim_set, a, e->key) - frame_speed(e->anim_set, a, e->key - 1);
            done = e->key >= a->count - 1;
            if (fwd > 0)
                move_dir(e, i, e->dir, fwd);
        } else if (e->sub < 6 && e->sub != 4) {
            done = anim_step(e, &fwd);
            if (fwd > 0)
                move_dir(e, i, e->dir, fwd);
        }
        if (e->sub < 6 && bit[e->sub])
            done = (bits & bit[e->sub]) != 0;
        if (done) {
            e->sub++;
            if (e->sub == 2 || e->sub == 6) {
                set_anim(e, SET_GAIT, 0, 0);
                if (room_sets[i] && room_sets[i]->header->num_anims > 0 && room_sets[i]->anims[0].count > 1) {
                    e->anim_set = room_sets[i];
                    e->anim = 0;
                }
                if (e->sub == 2)
                    e->sub = 3;
            } else if (e->sub == 4) {
                e->anim_set = NULL;
                set_anim(e, SET_GAIT, 1, 0);
            }
        }
        if (bits & 8)
            g1_eye_opens(e, 0);
    }
    if (bits & 0x20)
        bk_look(-10, 14);
    if (bits & 0x40)
        bk_look(-10, -14);
    if (bits & 0x80)
        bk_look(0, 0);
    if (bits & 0x100)
        g1_eye_opens(e, 1);
    if (implant)
        g1_mouth_tick(e);
    g1_breathe(e, 4096);
}

void g1_embryo_draw(const EnemyType *t, const Enemy *e) // meshes 17 and 18
{
    for (int k = 0; k < 2; k++) {
        const Enemy *o = k ? &enemies[0] : e;
        if (!bk.em[k].on || (k && (!o->active || !o->pose_valid)) || t->extra < 3)
            continue;
        GmMtx m;
        int32_t at[3] = { k ? 246 : 12, k ? -251 : 134, k ? 0 : 30 };
        if (k == 0 && bk.em[0].world) {
            memcpy(m.r, bk.em[0].r, sizeof(m.r));
            m.t[0] = -20922;
            m.t[1] = bk.em[0].y;
            m.t[2] = -25020;
        } else {
            int32_t to[3];
            sut_part(o, k ? BONE_HEAD : G1_HAND, &m);
            gm_apply(&m, at, to);
            memcpy(m.t, to, sizeof(to));
            gm_turn(m.r, (k ? 0 : bk.em[0].rx * 8) & 32767, 0, 0);
        }
        glPushMatrix();
        glTranslatef32(m.t[0], m.t[1], m.t[2]);
        gm_turn_gl(m.r);
        glScalef32(bk.em[k].sx, 4096, k ? 4096 : bk.em[k].sz);
        gm_lists(t, 17 + k);
        glPopMatrix(1);
    }
}
