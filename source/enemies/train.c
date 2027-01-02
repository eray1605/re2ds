// re2ds - the last Birkin in the train: his body.
//
// Room 704, the train (docs/enemy-others.md section 21): a body (type 0x36, overlay at
// 0x80100000, enemy 0) that fills the carriage and creeps toward Leon along +x, and four
// tentacles (0x37, enemies 1-4) that hang at its head part and take its commands. The body's
// state is obj+5, its head's own machine obj+0x218 / 0x219 (four shapes blended over the
// mesh); a tentacle's command is obj+5 too, written by the body (FUN_80104c94).
// Both have skins that bend over several parts (tools/em2ds.py SKINS, gm_draw).
#include <math.h>
#include <nds.h>
#include <stdint.h>
#include <string.h>

#include "train.h"
#include "anim.h"
#include "assets.h"
#include "birkin.h"
#include "body.h"
#include "enemy.h"
#include "game.h"
#include "grab.h"
#include "kinds.h"
#include "move.h"
#include "pose.h"
#include "script.h"
#include "shapes.h"
#include "state.h"
#include "tentacle.h"
#include "voice.h"

static Body gm_bodies[2] = { { -1, -2000, 6000 }, { -1, 0x898, 1300 } }; // its cylinders (gm_tick moves the second)

#define GM_WAIT 10              // obj+5 0 (0x8010096c)
#define GM_ADVANCE 11           // 1 (0x80100d1c)
#define GM_ENTER 12             // 2 (0x8010111c): the scene
#define GM_BACK 13              // 3 (0x8010181c)
#define GM_KILL 14              // 4 (0x80101ab4): bites Leon to death
#define GM_FLINCH 15            // routine 2 (0x80102adc)
#define GMF_WINDOW 1            // obj+0x226: hits are counted
#define GMF_FIRM 2              // ... on the way: no flinch, no death yet
#define GMF_DEAD 4              // ... shot dead on the way
#define GMF_REST 8

enum { SH_SWAY, SH_LIFT, SH_FLAT, SH_SNAP }; // the shapes 1-4 (+0xc, +0x10, +0x14, +0x18)

TrainBody gm;

// The irises of its two eyes: only some faces of the head's third page turn (lists 0x80105340 /
// 0x80105350), so their texture places are written anew in the list, as they are read from it here
#define GM_IRIS_CORNERS 75
static struct {
    int n;                      // GM_IRIS_CORNERS, or it was not found as it should be
    uint16_t at[GM_IRIS_CORNERS]; // words of model.data
    uint8_t eye[GM_IRIS_CORNERS];
    int8_t v[2], u[2];          // as the list has them
} gm_iris;

void gm_find_eyes(const EnemyType *t)
{
    static const uint8_t params[4] = { 1, 1, 1, 2 }; // 0x20-0x23: colour, normal, texture, vertex
    const uint32_t *words = (const uint32_t *)t->model.data;
    uint32_t off = t->pages > 2 ? t->model.lists[GM_HEAD * t->pages + 2] : 0, place = 0;
    memset(&gm_iris, 0, sizeof(gm_iris));
    if (!off)
        return;
    const uint32_t *w = words + off / 4, *end = w + 1 + w[0];
    for (w++; w < end;)
        for (uint32_t cmds = *w++; cmds; cmds >>= 8) {
            int cmd = cmds & 255;
            if (cmd == 0x22)
                place = (uint32_t)(w - words);
            // the faces of the two lists are all those with this corner of the page
            if (cmd == 0x23 && (words[place] & 0xFFFF) >= 64 * 16 && words[place] >> 16 >= 190 * 16) {
                if (gm_iris.n == GM_IRIS_CORNERS || place > 0xFFFF) {
                    gm_iris.n = 0;
                    return;
                }
                gm_iris.at[gm_iris.n] = (uint16_t)place;
                gm_iris.eye[gm_iris.n++] = (int16_t)w[1] < 0;
            }
            w += cmd == 0x40 ? 1 : cmd >= 0x20 && cmd <= 0x23 ? params[cmd - 0x20] : 0;
        }
}

static void gm_eyes_draw(const EnemyType *t)
{
    uint32_t *words = (uint32_t *)t->model.data;
    if (gm_iris.n != GM_IRIS_CORNERS)
        return;
    int du[2], dv[2], moved = 0;
    for (int k = 0; k < 2; k++) {
        du[k] = bk.eye[k].u - gm_iris.u[k];
        dv[k] = bk.eye[k].v - gm_iris.v[k];
        moved |= du[k] | dv[k];
        gm_iris.u[k] = bk.eye[k].u;
        gm_iris.v[k] = bk.eye[k].v;
    }
    if (!moved)
        return;
    for (int c = 0; c < GM_IRIS_CORNERS; c++) {
        int k = gm_iris.eye[c];
        words[gm_iris.at[c]] += (uint32_t)(du[k] * 16 + dv[k] * 0x100000);
    }
    uint32_t from = gm_iris.at[0], to = gm_iris.at[GM_IRIS_CORNERS - 1] + 1u;
    DC_FlushRange(words + from, (to - from) * 4);
}

static void gm_eyes(const Enemy *e) // 0x801001a0: each looks somewhere else every 16 keys, 0x80104de8
{
    for (int k = 0; k < 2; k++) {
        Eye *y = &bk.eye[k];
        if (gm.flags & GMF_REST) {
            y->to_v = y->to_u = 0;
        } else if ((e->key & 15) == 7 * k) {
            y->to_v = (int8_t)(15 - rnd() % 30);
            y->to_u = (int8_t)(15 - rnd() % 30);
        }
        eye_step(y, -15, 15, -15, 15);
    }
}

Tentacle gt[4];

static void train_reset(void)
{
    memset(&gm, 0, sizeof(gm));
    memset(gt, 0, sizeof(gt));
    gm_bodies[1].ahead = 0x898;
}

void gm_word(Enemy *e, int anim, int key, int blend) // obj+0x14c
{
    set_anim(e, SET_GAIT, anim, key);
    e->pose_blend = (uint8_t)blend;
}

// FUN_800289d4: shows the keyframe, eased from the pose shown (its share weight * the blend
// counter / 4096), and goes on; 1 at the animation's end
int gm_play(Enemy *e, int weight)
{
    const Model *m = &types[e->type].model;
    const ModelAnim *a = &m->anims[e->anim];
    if (!a->count)
        return 1;
    int frame = ANIM_FRAME(m->anim_pool[a->first + e->key]), bones = m->header->num_bones;
    const ModelFrame *f = model_frame(m, frame);
    const int16_t *rot = model_frame_rot(m, frame);
    int w = e->pose_valid ? weight * e->pose_blend : 0;
    if (w > 4096)
        w = 4096;
    for (int b = 0; b < bones && b < POSE_BONES; b++)
        for (int k = 0; k < 3; k++) {
            int to = rot[b * 3 + k] & 32767, d = ((e->pose_rot[b][k] - to + 16384) & 32767) - 16384;
            e->pose_rot[b][k] = (int16_t)((to + d * w / 4096) & 32767);
        }
    for (int k = 0; k < 3; k++)
        e->pose_ofs[k] = (int16_t)(f->offset[k] + (e->pose_ofs[k] - f->offset[k]) * w / 4096);
    e->pose_valid = 1;
    if (e->pose_blend)
        e->pose_blend--;
    if (++e->key < a->count)
        return 0;
    e->key = 0;
    return 1;
}

static int gm_motion(const Enemy *e) // FUN_8001581c: the way of the keyframe about to be shown
{
    const Model *m = &types[e->type].model;
    const ModelAnim *a = &m->anims[e->anim];
    return e->key ? frame_speed(m, a, e->key) - frame_speed(m, a, e->key - 1) : 0;
}

static void gm_go(Enemy *e, int v) // FUN_80014c68: nothing stops it but its own limits
{
    gm.speed = (int16_t)v;
    e->x += (v * cosLerp(e->dir)) >> 12;
    e->z -= (v * sinLerp(e->dir)) >> 12;
}

static void gm_to(Enemy *e, int state)
{
    e->state = (uint8_t)state;
    e->sub = 0;
}

// blood at a point of a part, spread at random by up to n
static void gm_bleed(Enemy *e, int part, int px, int py, int pz, int n, int amount)
{
    int32_t at[3], local[3] = { px, py, pz };
    for (int k = 0; k < 3 && n; k++)
        local[k] += n - 2 * n * rnd() / 256;
    bone_point(e, part, local, &at[0], &at[1], &at[2]);
    game_blood(rnd() & 1, at[0], at[1], at[2], (int16_t)(rnd() << 7), amount, 0);
}

// ---- the body
static void gt_order(int d) // a free tentacle strikes, by the pattern gm.a (0x801053c8)
{
    static const uint16_t orders[8][2] = { { 0x301, 0x301 }, { 0xD01, 0xD01 }, { 0x301, 0x301 }, { 0xD01, 0x301 },
                                           { 0xD01, 0x301 }, { 0xD01, 0xD01 }, { 0xD01, 0xD01 }, { 0x301, 0xD01 } };
    uint8_t list[4];
    int n = gt_free(list);
    if (!n)
        return;
    if (d < 7000)
        gm.a = 0;
    int id = list[rnd() % n];
    gt_send(id, orders[gm.a & 7][rnd_mask(1)]);
}

static void gt_die_one(void)
{
    uint8_t list[4];
    int n = gt_free(list);
    if (n)
        gt_send(list[rnd() % n], 0xE01);
}

// Leon has no health left and stands before it: it bites him to death
static int gm_kills(Enemy *e, const EnemyTarget *p)
{
    if (!p->can_grab || p->dead || p->hp >= 1 || (gm.flags & GMF_DEAD) || gm.hit || e->hp < 0)
        return 0;
    gm.hit = 1;
    gm_to(e, GM_KILL);
    game_player_damage(500);
    gm.head = 4;
    gm.hsub = 0;
    return 1;
}

static void gm_die(Enemy *e)
{
    e->hp = -1;
    gm.quake = 0xF0;
    gm.flags &= ~(GMF_FIRM | GMF_WINDOW);
    gm_word(e, 6, 0, 0x1F);
    e->state = ST_DYING;
    e->sub = 1;
    e->trigger |= 2; // the room script goes on (704 function 7)
    sound_at(e, 10);
    for (int k = 0; k < 7; k++)
        gm_bleed(e, k, 0, 0, 0, 0, 20);
    gm.head = 5;
    gm.hsub = 0;
    gm.b = 0;
    sound_at(e, 13);
}

static void gm_dying(Enemy *e)
{
    static const int16_t path[4][3] = { { 1903, -1046, -2310 }, { 1703, -2646, -750 }, { 2393, -546, 1410 }, { 1443, -2266, 1410 } };
    ModelBone *head = (ModelBone *)&types[e->type].model.bones[GM_HEAD];
    switch (e->sub) {
    case 1:
        if (gm_play(e, 0x80)) {
            gm_word(e, 7, 0, 0x1F);
            e->sub = 2;
            gm.t1 = 250;
        }
        if (gm.b >> 4 < 3) { // blood along its face
            const int16_t *from = path[gm.b >> 4], *to = path[(gm.b >> 4) + 1];
            int s = gm.b & 15;
            gm_bleed(e, GM_HEAD, from[0] + (to[0] - from[0]) / 16 * s, from[1] + (to[1] - from[1]) / 16 * s,
                     from[2] + (to[2] - from[2]) / 16 * s, 0, 20);
            gm.b++;
        }
        if (e->key == 60)
            gm.b = 0;
        if (!(e->key & 3))
            gt_die_one();
        break;
    case 2:
        if (gm_play(e, 0x80))
            gm_word(e, rnd() & 3 ? 6 : 8, 0, 0x1F);
        if (gm.t1-- == 0) {
            e->sub = 3;
            gm.flags |= GMF_REST;
            gm_word(e, 10, 0, 0x1F);
            gm.t1 = 0;
        }
        if (!(e->key & 3))
            gt_die_one();
        break;
    case 3: // sinks down and turns dark
        if (!(gm.t1 & 1) && gm_play(e, 0x80))
            e->sub = 4;
        // fall through
    case 4: {
        if ((++gm.t1 & 1) && e->body_dark < 0x50)
            e->body_dark++;
        int w = gm.w[SH_FLAT];
        gm.w[SH_FLAT] = (int16_t)(w + (w > 0xC00 ? 4 : w > 0x800 ? 8 : w > 0x400 ? 12 : 16));
        if (gm.w[SH_FLAT] > 0x1000)
            e->sub = 5;
        int down = gm.w[SH_FLAT] * 0xB86 / 4096;
        head->pos[1] = (int16_t)(4500 - down);
        e->y = down;
        break;
    }
    case 5:
        if (gm.hsub >= 5)
            e->state = ST_DEAD;
        break;
    }
}

static void gm_entrance(Enemy *e) // state 2: the scene of function 6
{
    static const uint8_t order[4] = { 0, 2, 1, 3 };
    switch (e->sub) {
    case 0:
        gm_word(e, 1, 0, 0x1F);
        memset(gm.w, 0, sizeof(gm.w));
        if (!(e->trigger & 1))
            return;
        e->sub = 1;
        e->x = -9000;
        e->z = -23400;
        gm.t1 = 0;
        e->hidden = 0;
        gm.start_y = e->pose_ofs[1];
        gm.head = 3;
        gm.hsub = 0;
        sound_at(e, 10);
        break;
    case 1: {
        int t = ++gm.t1, id = t == 10 ? 0 : t == 0x1E ? 2 : t == TYPE_G_ADULT ? 3 : -1;
        if (id >= 0) {
            gt[id].sub = 1;
            gt[id].sc[0] = 0;
        }
        if (t == TYPE_G_ADULT)
            sound_at(e, 9);
        if (t != 0x5A)
            return;
        e->sub = 2;
        for (int k = 0; k < 4; k++)
            gt[k].sub = 6;
        sound_at(e, 11);
        sound_at(e, 10);
        break;
    }
    case 2: {
        int v = gm_motion(e);
        e->sub += gm_play(e, 0x80);
        gm_go(e, v);
        gm.w[SH_LIFT] = (int16_t)(((e->pose_ofs[1] - gm.start_y) * 0x113F) >> 11);
        break;
    }
    case 3:
        gm.t1 = 0;
        e->sub = 4;
        gm_word(e, 3, 0, 0x1F);
        sound_at(e, 9);
        // fall through
    case 4:
        gm_play(e, 0x80);
        if (gm.t1 == 0x1E) {
            for (int k = 0; k < 4; k++)
                gt[k].sub = 8;
            sound_at(e, 0);
        }
        if (++gm.t1 != 0x5A)
            return;
        e->sub = 5;
        gm.t1 = 0;
        sound_at(e, 10);
        break;
    case 5: {
        static const uint8_t at[4] = { 0x14, 0x28, 0x2D, 0x38 };
        gm_play(e, 0x80);
        for (int k = 0; k < 4; k++)
            if (gm.t1 == at[k]) {
                gt_send(k, 0x901);
                sound_at(e, 0);
            }
        if (++gm.t1 != 0x6E)
            return;
        e->sub = 6;
        gm.t1 = 0;
        gm_word(e, 4, 0, 0x1F);
        for (int k = 0; k < 4; k++)
            gt[k].sub = 7;
        sound_at(e, 11);
        break;
    }
    case 6: {
        int v = gm_motion(e);
        e->sub += gm_play(e, 0x80);
        gm_go(e, v);
        gm.w[SH_LIFT] = (int16_t)(((e->pose_ofs[1] - gm.start_y) * 0x227E) >> 12);
        break;
    }
    case 7:
        gm.w[SH_LIFT] = 0;
        gm_word(e, 2, 0, 0x1F);
        e->sub = 8;
        for (int k = 0; k < 4; k++)
            gt[k].sub = 9;
        sound_at(e, 10);
        // fall through
    case 8:
        e->sub += gm_play(e, 0x80);
        break;
    case 9:
        gm_word(e, 0, 0, 0x1F);
        e->sub = 10;
        gm.t1 = 0;
        sound_at(e, 9);
        // fall through
    case 10: {
        static const uint8_t at[4] = { 0x14, 0x23, 0x28, 0x32 };
        gm_play(e, 0x80);
        for (int k = 0; k < 4; k++)
            if (gm.t1 == at[k]) {
                gt_send(order[k], 0xA01);
                sound_at(e, 0);
            }
        if (++gm.t1 == 0x6E)
            e->sub = 11;
        break;
    }
    case 11:
        gm_word(e, 2, 0, 0x1F);
        e->sub = 12;
        gt_send(0, 0x40A01);
        gt_send(2, 0x40A01);
        sound_at(e, 10);
        // fall through
    case 12:
        e->sub += gm_play(e, 0x80);
        break;
    case 13:
        gm_word(e, 0, 0, 0x1F);
        e->sub = 14;
        gm.head = gm.hsub = 0;
        gm.t1 = 0x3C;
        sound_at(e, 9);
        gt_send_all(0x601);
        // fall through
    case 14:
        gm_play(e, 0x80);
        if (gm.t1-- != 0)
            return;
        gm_to(e, GM_ADVANCE);
        gm.looks = 1;
        sound_at(e, 10);
        sound_at(e, 9);
        break;
    }
}

static void gm_advance(Enemy *e) // state 1: pulls itself forward by the four
{
    static const uint8_t order[4][4] = { { 0, 2, 1, 3 }, { 1, 2, 3, 0 }, { 3, 0, 2, 1 }, { 3, 1, 2, 0 } };
    gm.flags |= GMF_FIRM;
    if (e->sub == 0) {
        gm_word(e, 5, 0, 0x1F);
        e->sub = 1;
        gt_send_all(0xB01);
        sound_at(e, 10);
        gm.b = (uint8_t)rnd_mask(3);
    }
    const uint8_t *o = order[gm.b & 3];
    if (e->sub == 1) {
        switch (e->key) {
        case 0: gt_send(o[0], 0xB01); break;
        case 7: gt_send(o[1], 0xB01); break;
        case 10: gt_send(o[2], 0xB01); break;
        case 15: gt_send(o[3], 0xB01); break;
        case 55:
            gt_send(o[0], 0x70B01);
            gt_send(o[2], 0x70B01);
            sound_at(e, 9);
            break;
        case 61:
            gt_send(o[1], 0x70B01);
            gt_send(o[3], 0x70B01);
            break;
        case 90: sound_at(e, 11); break;
        }
        int v = gm_motion(e);
        v += v >> 1;
        e->sub += gm_play(e, 0x80);
        if (e->x < 12000)
            gm_go(e, v);
        else
            gm.speed = (int16_t)v;
        return;
    }
    if (e->sub == 2) {
        gm_word(e, 2, 0, 0x1F);
        e->sub = 3;
        sound_at(e, 10);
    }
    gm_play(e, 0x80);
    if (e->key == 25) {
        gt_send(o[0], 0x90B01);
        gt_send(o[2], 0x90B01);
        sound_at(e, 9);
    }
    if (e->key == 15) {
        gt_send(o[1], 0x90B01);
        gt_send(o[3], 0x90B01);
    }
    if (e->key == 85) {
        gm_to(e, GM_WAIT);
        gm.flags &= ~GMF_FIRM;
    }
}

static void gm_wait(Enemy *e, int d) // state 0: the tentacles strike
{
    if (e->sub == 0) {
        uint8_t list[4];
        gm_word(e, 0, 0, 0x1F);
        e->sub = 1;
        gm.t1 = (int16_t)(0x78 + (rnd() & 0x1F));
        gm.b = 0;
        if (e->x < 8000 || d > 11000) {
            if (gt_free(list) == 4) {
                gm_to(e, GM_ADVANCE);
                return;
            }
            gm.b = 1;
            gm.t1 = 10;
        }
        gm.a = d < 7000 ? 0 : (uint8_t)rnd_mask(7);
    }
    if (gm_play(e, 0x80) && (rnd() & 3))
        sound_at(e, 9);
    if (!(gm.t1 & 15) && !(gm.b & 1))
        gt_order(d);
    if (gm.t1 && --gm.t1)
        return;
    gm.b |= 1;
    if (gm.busy >> 4 & ~gm.busy & 15)
        return;
    int next = GM_BACK;
    if ((rnd() & 3) && e->x < 10000)
        next = GM_ADVANCE;
    if (d > 10000)
        next = GM_ADVANCE;
    if (e->x > 9000 && !(rnd() & 1))
        next = GM_BACK;
    if (e->x < 7000 && !(rnd() & 1))
        next = GM_ADVANCE;
    gm_to(e, next);
}

static void gm_back(Enemy *e, int d) // state 3
{
    gm.flags |= GMF_FIRM;
    if (e->sub == 0) {
        gm_word(e, 2, 0, 0x1F);
        e->sub = 1;
        gm.t1 = gm.t2 = 0;
        gm.b = 0;
        sound_at(e, 11);
        gm.a = (uint8_t)rnd_mask(7);
    }
    if (gm.b == 0 && ++gm.t1 == 0x32) {
        gm.b = 1;
        sound_at(e, 11);
    }
    if (gm.b == 1 && gm.t1-- == 1) {
        gm.b = 2;
        sound_at(e, 10);
    }
    gm.speed = gm.t1;
    if (e->x > 4000)
        e->x -= gm.t1;
    if (gm_play(e, 0x80)) {
        gm_to(e, GM_WAIT);
        gm.flags &= ~GMF_FIRM;
    }
    if (!(gm.t2++ & 0x1F))
        gt_order(d);
}

// Leon in its mouth (0x80103780): drawn to the point both moves start from, then along with it
static void gm_victim_tick(Enemy *e)
{
    const EnemyType *t = &types[e->type];
    const Model *m = &t->leon;
    if (gm.victim <= 0 || !m->data)
        return;
    int anim = 0, key = gm.victim - 1, count = m->anims[anim].count;
    int16_t to = (int16_t)((grab.dir + 16384) & 32767);
    int32_t x, z;
    grab_place(m, anim, key < count ? key : count - 1, &x, &z);
    if (key <= 8) {
        gm.vx += (x - gm.vx) >> 1;
        gm.vz += (z - gm.vz) >> 1;
        x = gm.vx;
        z = gm.vz;
        int diff = ((to - grab.anim + 16384) & 32767) - 16384;
        grab.anim = (grab.anim + (diff > 0x800 ? 0x800 : diff < -0x800 ? -0x800 : diff)) & 32767;
        if (key == 0 || key == 8)
            game_player_voice(1);
    } else {
        grab.anim = to;
    }
    game_player_pose(m, anim, key < count ? key : count - 1, x, z, (int16_t)grab.anim);
    if (key < count)
        gm.victim++;
}

static void gm_bite(Enemy *e, const EnemyTarget *p) // state 4
{
    int32_t ox, oz;
    if (e->sub == 0) {
        gm_word(e, 9, 0, 7);
        e->sub = 1;
        turned_offset(&types[e->type].model, e->anim, 0, e->dir, &ox, &oz);
        grab.ax = e->x - ox;
        grab.az = e->z - oz;
        grab.dir = e->dir;
        grab.anim = p->dir; // here: the way he faces
        gm.vx = (int16_t)p->x;
        gm.vz = (int16_t)p->z;
        gm.victim = 1;
        game_player_grabbed(1);
        sound_at(e, 6);
    }
    if (e->sub == 1) {
        if (e->key == 10)
            sound_at(e, 7);
        if (e->key >= 16 && e->key < 16 + 14)
            gm_bleed(e, GM_MOUTH, 0, 0, 0, 256, 20);
        turned_offset(&types[e->type].model, e->anim, e->key, e->dir, &ox, &oz);
        e->x = grab.ax + ox;
        e->z = grab.az + oz;
        if (gm_play(e, 0x200))
            e->sub = 2;
        return;
    }
    if (e->sub == 2) {
        gm_word(e, 2, 0, 7);
        e->sub = 3;
        sound_at(e, 10);
        gm.t2 = 0x96;
    }
    gm_play(e, 0x200);
    if (gm.t2 && --gm.t2)
        return;
    if (gm.w[SH_SWAY] < 6000 && gm.head == 4)
        gm.head = gm.hsub = 0;
}

// ---- its head
// To and fro between two shapes: up to more than high, then under low, faster and faster up to
// a limit and slowing past the end
static void gm_swing(int high, int low)
{
    int16_t *s = &gm.w[SH_SWAY];
    int up = gm.hsub == 1, step = up ? 6 : 8, top = up ? 0xA2 : 0xC0;
    if (up)
        gm.w[SH_SNAP] >>= 1;
    *s += up ? gm.hv : -gm.hv;
    if (gm.hv < top && !gm.hb) {
        gm.hv += step;
        if (gm.hv >= top) {
            gm.hb = 1;
            gm.hv = (int16_t)top;
        }
    }
    if (up ? *s > high : *s < low) {
        gm.hv -= step;
        if (gm.hv < 0) {
            gm.hsub = up ? 2 : 1;
            gm.hv = up ? 8 : 6;
            gm.hb = 0;
        }
    }
}

static int gm_mouth_near(const Enemy *e, const EnemyTarget *p, int32_t r)
{
    int64_t dx = p->x - (e->x + gm.box + 900), dz = p->z - e->z;
    return dx * dx + dz * dz < (int64_t)r * r;
}

static void gm_snap(Enemy *e, const EnemyTarget *p) // mode 1: the head darts at him
{
    switch (gm.hsub) {
    case 0:
        gm.hsub = 1;
        gm.ht = gm.hv = 0;
        gm.hb = 0;
        // fall through
    case 1:
        gm.w[SH_SNAP] >>= 1;
        gm.w[SH_SWAY] -= gm.ht;
        if (gm.w[SH_SWAY] < -0xFD0)
            gm.hsub = 2;
        gm.w[SH_SNAP] += gm.ht >> 1;
        gm.ht += 0x20;
        break;
    case 2:
        gm.w[SH_SWAY] += gm.ht;
        if (gm.w[SH_SWAY] > 0)
            gm.w[SH_SWAY] = 0;
        gm.w[SH_SNAP] += gm.ht;
        if (gm.w[SH_SNAP] > 0x15C4) {
            gm.hsub = 3;
            gm.hv = 15;
            sound_at(e, 6);
        }
        e->x += gm.ht >> 3;
        if (e->x > 12000)
            e->x -= gm.ht >> 3;
        if (gm.ht >> 3 > 10)
            gm.quake = 4;
        gm.box += 500;
        if (gm.box > 0xE74)
            gm.box = 0xE74;
        if (gm_mouth_near(e, p, 1500) && !p->dead && !gm.hit &&
            (p->can_grab || (!gm.hb && p->hp >= 0 && p->hurt && p->swatted))) {
            gm.hit = 1;
            game_player_damage_spare(40);
            game_player_hurt(2);
            gm.hb = 10;
            sound_at(e, 14);
        }
        gm.ht += 0x100;
        break;
    case 3:
        if (gm.hv-- == 0)
            gm.hsub = 4;
        gm.w[SH_SNAP] += 0x40 - (gm.hv & 1) * 0x100;
        break;
    case 4:
        gm.w[SH_SNAP] -= gm_mouth_near(e, p, 3000) ? 0x60 : 0x40;
        if (gm.w[SH_SNAP] < 0) {
            gm.w[SH_SNAP] = 0;
            gm.head = gm.hsub = 0;
            gm.pause = 5;
        }
        gm.box -= 15;
        if (gm.box < 0x898)
            gm.box = 0x898;
        break;
    }
    if (gm.hb) {
        gm.hb--;
        gm_bleed(e, GM_MOUTH, 1200, 0x138, 0x100, 128, 30);
        gm_bleed(e, GM_MOUTH, 1400, 0x138, 0x100, 128, 30);
        game_blood(rnd() & 1, p->x, p->y - 1400, p->z, (int16_t)(rnd() << 7), 20, p->y);
    }
}

static void gm_head_tick(Enemy *e, const EnemyTarget *p, uint32_t d)
{
    // how far the head sways to its first shape in the entrance (0x80105828)
    static const int16_t gape[110] = {
        -15, -30, -50, -70, -60, -30, 0, 31, 64, 99, 136, 175, 215, 257, 301, 341, 384, 414, 440, 460, 467, 473,
        478, 482, 478, 490, 483, 497, 488, 503, 492, 506, 493, 508, 493, 509, 494, 511, 496, 512, 497, 511, 497, 511,
        496, 510, 495, 510, 495, 509, 494, 508, 493, 507, 492, 506, 491, 505, 490, 504, 489, 503, 488, 502, 487, 500,
        485, 473, 461, 449, 437, 425, 410, 400, 390, 380, 370, 358, 344, 330, 315, 300, 285, 270, 256, 240, 222, 202,
        183, 168, 150, 135, 110, 95, 80, 65, 50, 38, 20, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0 };
    int16_t *sway = &gm.w[SH_SWAY];
    switch (gm.head) {
    case 0: // sways, looks for a chance
        if (gm.hsub == 0) {
            gm.hsub = 1;
            gm.hv = 6;
            gm.hb = 0;
        }
        gm_swing(8000, -0x224);
        if (d < 6000 && !gm.pause && in_cone(e, p->x, p->z, 0x80) && p->can_grab && !p->dead && !gm.hit &&
            !(gm.flags & GMF_DEAD) && e->state != ST_DYING) {
            if (!gm_kills(e, p)) {
                gm.head = 1;
                gm.hsub = 0;
            }
        }
        break;
    case 1:
        gm_snap(e, p);
        break;
    case 3: // the entrance
        switch (gm.hsub) {
        case 0:
            gm.hsub = 1;
            gm.hv = 6;
            gm.hb = 0;
            // fall through
        case 1:
            gm_swing(0x2134, -0x418);
            break;
        case 2:
            gm_swing(0x2134, -0x418);
            if (*sway >= 1 && *sway <= 0x7FF)
                gm.hsub = 6;
            break;
        case 6:
            gm.hc = 0;
            gm.hsub = 7;
            // fall through
        case 7:
            *sway = (int16_t)(8000 - 0x18 * gape[gm.hc]);
            if (++gm.hc == 110)
                gm.hsub = 6;
            break;
        }
        break;
    case 4: // chews on Leon
        switch (gm.hsub) {
        case 0:
            gm.hsub = 1;
            gm.ht = gm.hv = 0;
            // fall through
        case 1:
            if (gm.w[SH_SNAP]) {
                gm.w[SH_SNAP] >>= 1;
                gm.ht = 0x400;
            }
            *sway -= gm.ht;
            if (*sway < -4048)
                gm.hsub = 2;
            gm.ht += 32;
            break;
        case 2:
            *sway += gm.ht;
            if (*sway <= 10000)
                break;
            gm.hsub = 3;
            gm.hb = (uint8_t)(64 + (rnd() & 63));
            gm.ht = 0;
            gm.hv = (int16_t)(rnd() + 2 * rnd() + 4 * rnd() + 8 * rnd() + 16 * rnd());
            sound_at(e, rnd() & 1 ? 6 : 14);
            gm_bleed(e, GM_MOUTH, 0, 0, 0, 256, 20);
            gm_bleed(e, GM_MOUTH, 0, 0, 0, 256, 20);
            break;
        case 3:
            *sway -= gm.ht;
            if (*sway < gm.hv) {
                gm.hsub = 2;
                gm.ht = (int16_t)(0x800 + rnd() * 4);
            }
            gm.ht += gm.hb;
            break;
        }
        break;
    case 5: // dies
        switch (gm.hsub) {
        case 0:
            gm.hsub = 1;
            gm.ht = gm.hv = 0;
            // fall through
        case 1:
            gm.w[SH_SNAP] >>= 1;
            *sway -= gm.ht;
            if (*sway < -4048)
                gm.hsub = 2;
            gm.ht += 32;
            break;
        case 2:
            *sway += 32 + rnd() * 4 * (gm.hv & 1 ? -1 : 1);
            if (*sway > 8000)
                *sway = 8000;
            if (*sway < -5000)
                *sway = -5000;
            if (++gm.hv > 300)
                gm.hsub = 3;
            if (gm.hv & 1)
                gm_bleed(e, GM_MOUTH, 0, 0, 0, 128, gm.hv > 250 ? 10 : 20);
            break;
        case 3:
            *sway += 64;
            if (*sway > 12000)
                gm.hsub = 4;
            break;
        case 4:
            *sway -= 128;
            if (*sway < 0)
                gm.hsub = 5;
            break;
        }
        break;
    }
}

// its upper part turns after Leon (FUN_8001797c: 8 a frame, +-0xd4)
static void gm_look(Enemy *e, const EnemyTarget *p)
{
    int32_t at[3];
    int want = 0;
    if (gm.looks && e->state != ST_DYING) {
        bone_point(e, 1, NULL, &at[0], &at[1], &at[2]);
        int to = (int)(atan2f((float)-(p->z - at[2]), (float)(p->x - at[0])) * 4096.0f / 6.2831853f);
        want = ((to - e->dir / 8 - e->pose_rot[1][1] / 8 + 2048) & 0xFFF) - 2048;
        want = want > 0xD4 ? 0xD4 : want < -0xD4 ? -0xD4 : want;
    }
    int step = want - gm.look;
    gm.look += step > 8 ? 8 : step < -8 ? -8 : step;
}

static void gm_shake(void) // FUN_80104cac: the picture, by the body's way and what strikes the carriage
{
    int weak = gm.quake || gm.speed > 20;
    if (gm.quake)
        gm.quake--;
    for (int k = 0; k < 4; k++)
        weak |= gt[k].quake;
    int strong = gm.speed > 120;
    if (!weak && !strong && !gm.shaking)
        return;
    gm.shaking = weak || strong;
    flag_set(1, 0x1C, weak != 0);
    flag_set(1, 0x1D, strong);
}

static void gm_push_leon(Enemy *e, const EnemyTarget *p) // its two cylinders: he gives way
{
    const Body *b;
    int n = bodies(e, &b);
    if (p->held || p->dead || flag_get(2, 7))
        return;
    for (; n > 0; n--, b++) {
        int32_t x, z;
        body_at(e, b, &x, &z);
        float dx = (float)(p->x - x), dz = (float)(p->z - z), dist = sqrtf(dx * dx + dz * dz);
        float over = b->radius + LEON_RADIUS - dist;
        if (over > 0) {
            game_player_shove((int32_t)(dx * over / (dist + 1)), (int32_t)(dz * over / (dist + 1)));
            return;
        }
    }
}

static void gm_flinch(Enemy *e) // 0x80102adc
{
    gm.flags |= GMF_FIRM;
    if (e->sub == 0) {
        gm_word(e, 8, 0, 0x1F);
        e->sub = 1;
        sound_at(e, 12);
    }
    if (e->key == 15)
        sound_at(e, 9);
    int v = gm_motion(e);
    if (gm_play(e, 0x80)) {
        gm_to(e, GM_WAIT);
        gm.flags &= ~GMF_FIRM;
    }
    gm_go(e, v);
}

static void gm_tick(Enemy *e, const EnemyTarget *p, uint32_t d)
{
    gm.speed = 0;
    gm.hit = 0;
    if ((gm.flags & GMF_WINDOW) && gm.window-- == 0) { // a point less every 16 frames
        if (gm.points)
            gm.points--;
        gm.window = 15;
        if (!gm.points)
            gm.flags &= ~GMF_WINDOW;
    }
    if (e->state != ST_DYING && e->state != GM_FLINCH && (gm.flags & (GMF_FIRM | GMF_DEAD)) == GMF_DEAD)
        gm_die(e);
    if (e->state == GM_WAIT && e->x > 9000 && d < 6000 && in_cone(e, p->x, p->z, 0x80))
        gm_kills(e, p);
    switch (e->state) {
    case GM_WAIT: gm_wait(e, (int)d); break;
    case GM_ADVANCE: gm_advance(e); break;
    case GM_ENTER: gm_entrance(e); break;
    case GM_BACK: gm_back(e, (int)d); break;
    case GM_KILL: gm_bite(e, p); break;
    case GM_FLINCH: gm_flinch(e); break;
    case ST_DYING: gm_dying(e); break;
    }
    gm_victim_tick(e);
    if (gm.pause)
        gm.pause--;
    if ((gm.flags & (GMF_FIRM | GMF_DEAD)) == (GMF_FIRM | GMF_DEAD)) { // shot dead on the way
        if (!(e->key & 7)) {
            gm_bleed(e, 0, 0, 0, 0, 128, 15);
            gm_bleed(e, GM_MOUTH, 0, 0, 0, 128, 15);
            gm_bleed(e, 5, 0, 0, 0, 128, 15);
        } else if ((e->key & 7) == 4) {
            gm_bleed(e, 6, 0, 0, 0, 128, 15);
            gm_bleed(e, 1, 1200, 400, 0, 128, 15);
        }
    }
    gm_eyes(e);
    gm_shake();
    gm_head_tick(e, p, d);
    gm_look(e, p);
    gm_bodies[1].ahead = gm.box;
    gm_push_leon(e, p);
}

static void gm_spawn(Enemy *e)
{
    memset(&gm, 0, sizeof(gm));
    bk_reset();
    ((ModelBone *)&types[e->type].model.bones[GM_HEAD])->pos[1] = 4500;
    e->hp = easy() ? 400 : 600;
    e->dir = 0; // whatever the script says
    e->hidden = 1;
    gm.box = 0x898;
    gm_word(e, 0, 0, 0);
    gm_play(e, 0x100);
    gm_to(e, GM_ENTER);
}

// Effects of the grenades and of fire on its front: x, y, z from its head part
static void gm_burst(const Enemy *e, int id, int sub, int size, int part, int x, int y, int z)
{
    int32_t at[3], local[3] = { x, y, z };
    bone_point(e, part, local, &at[0], &at[1], &at[2]);
    game_enemy_effect(id, sub, at[0], at[1], at[2], size / 64, e->dir / 8);
}

// Hit (0x801025c8, dying 0x80102be8). Its front is a wall 0xc6f before its place: the blood
// comes out where Leon's line meets it.
static void gm_shot(Enemy *e, int weapon, int32_t lx, int32_t lz, int16_t dir)
{
    static const uint8_t points[21] = { 0, 5, 5, 5, 5, 14, 20, 14, 20, 14, 14, 14, 5, 5, 20, 1, 1, 20, 1, 0, 0 }; // 0x80105407
    int32_t c = cosLerp(dir), s = -sinLerp(dir), z = e->z, x = e->x + 0xC6F, y = -1400;
    if (c < -0x40) {
        z = lz + s * (x - lx) / c;
        z = z > -0x5014 ? -0x5014 : z < -26000 ? -26000 : z;
        if (weapon != 0x10 && !(weapon >= 9 && weapon <= 12)) {
            if (weapon == 1)
                z = lz;
            game_blood(rnd() & 1, x, y, z, dir + 16384, 20, 0);
            game_blood(rnd() & 1, x + 500, y, z - rnd() + 128, dir + 16384, 15, 0);
            if (z >= -23999 && z < -23999 + 0x5DB) { // into its mouth
                int16_t back = (int16_t)((dir + 16384) & 32767);
                game_blood(0, e->x + gm.box + 500, y, e->z, back, 25, 0);
                game_blood(1, e->x + gm.box + 500, y, e->z, back, 25, 0);
                if (weapon != 1)
                    sound_at(e, 8);
            }
        }
    }
    int32_t head[3];
    bone_point(e, GM_HEAD, NULL, &head[0], &head[1], &head[2]);
    int dx = (int)(x - head[0]), dy = (int)(y - head[1]), dz = (int)(z - head[2]);
    if (weapon == 9 || weapon == 0x11) { // 0x80102228
        gm_burst(e, 5, 4, 0x2710, GM_HEAD, dx, dy, dz);
        gm_burst(e, 4, 0xF, 0x1000 + rnd() * 4, GM_HEAD, dx, dy, dz);
    } else if (weapon == 10) { // 0x80101da8
        static const int16_t by[4] = { -812, -1224, 812, 1224 };
        gm_burst(e, 5, 4, 0x2710, GM_HEAD, dx, dy, dz);
        gm_burst(e, 4, 0xF, 0x1000 + rnd() * 4, GM_HEAD, dx, dy, dz);
        gm_burst(e, 5, 4, 0x2710, GM_HEAD, dx + 800, dy, dz);
        for (int k = 0; k < 4; k++)
            gm_burst(e, 5, 4, (k & 1 ? 4000 : 8000) + rnd() * 4, GM_HEAD, dx, dy + 256 - 2 * rnd(), dz + by[k]);
    } else if (weapon == 11) { // 0x80101ffc
        static const int16_t by[4] = { 0, -612, 612, 0 };
        for (int k = 0; k < 4; k++)
            gm_burst(e, 4, 0xF, (k == 3 ? 6000 : 8000) + rnd() * 4, GM_HEAD, dx + (k ? 0 : 800), dy + 256 - 2 * rnd(), dz + by[k]);
    } else if (weapon == 14) { // 0x801022dc
        static const int16_t at[4][3] = { { 4241, 2356, 256 }, { 4241, 3756, 1296 }, { 3441, 2856, -1104 }, { 1741, 756, 196 } };
        for (int k = 0; k < 4; k++)
            gm_burst(e, 6, 0, 0x2838 + rnd() * 4, 0, at[k][0] - 2 * rnd(), at[k][1] - 2 * rnd(), at[k][2] - 2 * rnd());
        gm_burst(e, 4, 0xF, 6000 + rnd() * 4, 0, at[0][0] - 256, at[0][1] - 256, 0);
    }
    if (e->hp < 0) {
        gm.quake = 0xF0;
        if (gm.flags & GMF_FIRM) { // it dies when the move is over
            e->hp = 0;
            gm.flags |= GMF_DEAD;
        } else {
            gm_die(e);
        }
        return;
    }
    int n = weapon >= 0 && weapon < 21 ? points[weapon] : 0;
    if (n > 10)
        gm.quake = 7;
    if ((gm.flags & GMF_FIRM) || e->state == GM_ENTER || e->state == GM_KILL)
        return;
    gm.points += (uint8_t)n;
    if (!(gm.flags & GMF_WINDOW)) {
        gm.flags |= GMF_WINDOW;
        gm.window = 15;
    }
    if (gm.points < 15)
        return;
    gm.points = gm.window = 0;
    gm.flags = (uint8_t)((gm.flags & ~GMF_WINDOW) | GMF_FIRM);
    gm_to(e, GM_FLINCH);
}

static void gm_shape(const EnemyType *t) // the head's
{
    if (!t->morph || (gm.shown_ok && !memcmp(gm.shown, gm.w, sizeof(gm.w))))
        return;
    morph(t, gm.w);
    memcpy(gm.shown, gm.w, sizeof(gm.w));
    gm.shown_ok = 1;
}

void gm_draw(const EnemyType *t, const Enemy *e)
{
    const Model *m = &t->model;
    GmMtx base = gm_one, rel[4];
    if (!t->skin || (is_tentacle(e) && gt[gt_id(e) & 3].sc[0] <= 0)) // drawn in: nothing of it to see
        return;
    glPushMatrix();
    if (is_tentacle(e)) {
        const Tentacle *g = &gt[gt_id(e) & 3];
        gt_parts(e, g, &base, rel);
        glTranslatef32(base.t[0], base.t[1], base.t[2]);
        if (g->across) // squeezed along the room's axes, else along its first part (FUN_800195cc)
            glScalef32(g->sc[0], g->sy, g->sz);
        gm_turn_gl(base.r);
        if (!g->across)
            glScalef32(g->sc[0], g->sy, g->sz);
        gm_skin(t->skin, rel);
        gm_lists(t, 0);
    } else {
        gm_turn(base.r, 0, e->dir, 0);
        base.t[0] = e->x;
        base.t[1] = e->y;
        base.t[2] = e->z;
        int32_t ofs[3] = { e->pose_ofs[0], e->pose_ofs[1], e->pose_ofs[2] }, at[3];
        gm_apply(&base, ofs, at);
        gm_turn(base.r, e->pose_rot[0][0], e->pose_rot[0][1], e->pose_rot[0][2]);
        for (int k = 0; k < 4; k++) {
            rel[k] = gm_one;
            for (int c = 0; c < 3 && k; c++)
                rel[k].t[c] = m->bones[k].pos[c];
        }
        gm_turn(rel[1].r, e->pose_rot[1][0], (e->pose_rot[1][1] + gm.look * 8) & 32767, e->pose_rot[1][2]);
        gm_shape(t);
        gm_eyes_draw(t);
        if (e->body_dark)       // dying: to 48, 48, 64 of 128 (0x801034f4)
            part_colour((const uint8_t[3]){ 128 - e->body_dark, 128 - e->body_dark, e->body_dark > 64 ? 64 : 128 - e->body_dark });
        glTranslatef32(at[0], at[1], at[2]);
        gm_turn_gl(base.r);
        gm_skin(t->skin, rel);
        for (int k = 2; k < 4; k++) {
            glPushMatrix();
            glTranslatef32(rel[k].t[0], rel[k].t[1], rel[k].t[2]);
            gm_lists(t, k);
            glPopMatrix(1);
        }
        glPushMatrix();
        gm_lists(t, 0);
        glPopMatrix(1);
        if (e->body_dark)
            part_light(NULL);
    }
    glPopMatrix(1);
}

static void gm_turns(Enemy *e, int i, const EnemyTarget *p, uint32_t d)
{
    (void)i;
    gm_tick(e, p, d);
}

static void gm_struck(Enemy *e, int i, const Hit *h)
{
    (void)i;
    e->hp -= h->damage;
    gm_shot(e, h->weapon, h->x, h->z, h->dir);
}

static int gm_spared(const Enemy *e) { return e->state == GM_ENTER || (gm.flags & GMF_DEAD); }

static int gm_body_list(const Enemy *e, const Body **list)
{
    *list = gm_bodies;
    return body_there(e) ? 2 : 0;
}

const EnemyKind gm_kind = {
    .reset = train_reset,
    .spawn = gm_spawn,
    .tick = gm_turns,
    .struck = gm_struck,
    .spared = gm_spared,
    .bodies = gm_body_list,
    .unmoved = 1,
};
