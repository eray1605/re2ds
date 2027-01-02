// re2ds - an enemy's skeleton: the pose it is shown in and where its parts are.
#include <nds.h>
#include <stdint.h>
#include <string.h>

#include "pose.h"
#include "alligator.h"
#include "assets.h"
#include "birkin.h"
#include "enemy.h"
#include "ivy.h"
#include "kinds.h"
#include "moth.h"
#include "state.h"

#define POSE_BLEND_TICKS 7

void arm_bone(const Enemy *e, int bone, int32_t *x, int32_t *y, int32_t *z)
{
    bone_point(e, bone, NULL, x, y, z);
}

void bone_turn(int32_t r[3][3], const int16_t *rot, int32_t out[3][3]) // out = r * Rx * Ry * Rz
{
    int32_t cx = cosLerp(rot[0]), sx = sinLerp(rot[0]), cy = cosLerp(rot[1]), sy = sinLerp(rot[1]);
    int32_t cz = cosLerp(rot[2]), sz = sinLerp(rot[2]);
    int32_t q[3][3] = {
        { (cy * cz) >> 12, (-cy * sz) >> 12, sy },
        { (cx * sz + ((sx * sy) >> 12) * cz) >> 12, (cx * cz - ((sx * sy) >> 12) * sz) >> 12, (-sx * cy) >> 12 },
        { (sx * sz - ((cx * sy) >> 12) * cz) >> 12, (sx * cz + ((cx * sy) >> 12) * sz) >> 12, (cx * cy) >> 12 },
    };
    for (int i = 0; i < 3; i++)
        for (int j = 0; j < 3; j++)
            out[i][j] = (r[i][0] * q[0][j] + r[i][1] * q[1][j] + r[i][2] * q[2][j]) >> 12;
}

// The joint of bone (or a point in its own frame) relative to the character's
// place, unturned: the skeleton of m in the pose rot (bone b's turn at
// rot[3 b], bones beyond max use bone 0's) with the root at ofs.
void chain_point(const Model *m, const int16_t *rot_all, int max, const int16_t *ofs, int bone,
                        const int32_t *local, int32_t t[3])
{
    // fixed point (4096 = 1): the ARM9 has no FPU
    int chain[16], n = 0;
    for (int b = bone; b >= 0 && n < 16; b = m->bones[b].parent)
        chain[n++] = b;
    int32_t r[3][3] = { { 4096, 0, 0 }, { 0, 4096, 0 }, { 0, 0, 4096 } };
    t[0] = t[1] = t[2] = 0;
    for (int c = n - 1; c >= 0; c--) {
        int b = chain[c];
        int32_t p[3];
        for (int j = 0; j < 3; j++)
            p[j] = m->bones[b].parent < 0 ? ofs[j] : m->bones[b].pos[j];
        for (int j = 0; j < 3; j++)
            t[j] += (r[j][0] * p[0] + r[j][1] * p[1] + r[j][2] * p[2]) >> 12;
        if (c == 0 && !local)
            break; // the joint itself: its own turn does not move it
        int32_t nr[3][3];
        bone_turn(r, rot_all + 3 * (b < max ? b : 0), nr);
        memcpy(r, nr, sizeof(r));
        if (c == 0)
            for (int j = 0; j < 3; j++)
                t[j] += (r[j][0] * local[0] + r[j][1] * local[1] + r[j][2] * local[2]) >> 12;
    }
}

// ... or a point in the part's own frame (local, as the PS1's part matrices)
void bone_point(const Enemy *e, int bone, const int32_t *local, int32_t *x, int32_t *y, int32_t *z)
{
    int32_t t[3];
    int16_t bent[POSE_BONES][3];
    const int16_t *rot = &e->pose_rot[0][0];
    if ((e->ag_bend[0] || e->ag_bend[1]) && is_alligator(e)) { // as draw_bone
        memcpy(bent, e->pose_rot, sizeof(bent));
        bent[6][2] = (bent[6][2] + e->ag_bend[0] * 8) & 32767;
        bent[7][2] = (bent[7][2] + e->ag_bend[1] * 8) & 32767;
        rot = &bent[0][0];
    }
    chain_point(&types[e->type].model, rot, POSE_BONES, e->pose_ofs, bone, local, t);
    if (e->tilt && (is_vine(e) || is_moth(e))) { // Ivy's own, the moth on a wall: bent about z first
        int32_t ct = cosLerp(e->tilt), st = sinLerp(e->tilt), x0 = t[0];
        t[0] = (ct * x0 - st * t[1]) >> 12;
        t[1] = (st * x0 + ct * t[1]) >> 12;
    }
    int32_t cd = cosLerp(e->dir), sd = sinLerp(e->dir);
    int32_t wx = (cd * t[0] + sd * t[2]) >> 12, wy = t[1], wz = (-sd * t[0] + cd * t[2]) >> 12;
    if (e->roll && !e->surface) { // drawn turned about x after its facing (glRotateXi first)
        int32_t cr = cosLerp(e->roll), sr = sinLerp(e->roll), y0 = wy;
        wy = (cr * y0 - sr * wz) >> 12;
        wz = (sr * y0 + cr * wz) >> 12;
    }
    *x = e->x + wx;
    *y = e->y + wy;
    *z = e->z + wz;
}

// ---------------------------------------------------------------- pose
// Ticks a new move is eased in over (obj+0x14e as it starts).
static int blend_ticks(const Enemy *e)
{
    if (is_spider(e) && e->state < ST_DYING)
        return 3;
    if (is_alligator(e)) { // the third argument of its FUN_80019c2c
        static const uint8_t ticks[11] = { 32, 4, 16, 0, 0, 0, 0, 0, 0, 0, 3 };
        int a = e->anim - types[e->type].set_start[SET_GAIT];
        return a == 1 && e->state == ALG_AWAY ? 7 : a >= 0 && a < 11 ? ticks[a] : 0;
    }
    return POSE_BLEND_TICKS;
}

// The pose to draw this tick: the animation's keyframe, eased in over blend_ticks after the
// animation changed (shown = new + (shown - new) * left / (ticks + 1), as FUN_80028a4c does for
// every character).
void update_pose(Enemy *e)
{
    if (is_train(e))
        return; // gm_play
    const Model *fm = anim_model(e);
    const ModelAnim *a = &fm->anims[e->anim];
    if (!a->count)
        return;
    int key = e->key < a->count ? e->key : a->count - 1;
    int frame = ANIM_FRAME(fm->anim_pool[a->first + key]);
    const ModelFrame *f = model_frame(fm, frame);
    const int16_t *rot = model_frame_rot(fm, frame);
    int bones = types[e->type].model.header->num_bones;
    if (fm->header->num_bones < bones)
        bones = fm->header->num_bones;
    if (bones > POSE_BONES)
        bones = POSE_BONES;
    if (!e->pose_valid || e->no_blend)
        e->pose_blend = 0;
    else if (fm != e->pose_set || e->anim != e->pose_anim)
        e->pose_blend = (uint8_t)blend_ticks(e);
    e->no_blend = 0;
    e->pose_set = fm;
    e->pose_anim = e->anim;
    e->pose_valid = 1;
    int plant = is_ivy(e) && bones > 13;
    if (plant && e->iv_neck_shown) // blend from the move's own turn
        e->pose_rot[IV_NECK_BONE][1] = (int16_t)((e->pose_rot[IV_NECK_BONE][1] - e->iv_neck_shown * 8) & 32767);
    int w = e->pose_blend, of = w ? blend_ticks(e) + 1 : 1;
    for (int b = 0; b < bones; b++)
        for (int k = 0; k < 3; k++) {
            int32_t to = rot[b * 3 + k] & 32767;
            int32_t d = ((e->pose_rot[b][k] - to + 16384) & 32767) - 16384;
            e->pose_rot[b][k] = (int16_t)((to + d * w / of) & 32767);
        }
    for (int k = 0; k < 3; k++) {
        int low = k != 1 ? 0 : e->g1_slim[1] == 0xEB8 ? 0xEB8 : is_glast(e) ? bk.height : 0; // obj+0x1de
        int32_t to = low ? f->offset[k] * low >> 12 : f->offset[k];
        e->pose_ofs[k] = (int16_t)(to + (e->pose_ofs[k] - to) * w / of);
    }
    if (plant)
        ivy_petal_pose(e);
    if (e->mo_beat && is_moth(e))
        moth_beat_pose(e);
    if (e->pose_blend)
        e->pose_blend--;
}

void gm_turn(int32_t r[3][3], int rx, int ry, int rz) // r * Rx * Ry * Rz (DS units)
{
    int32_t cx = cosLerp(rx), sx = sinLerp(rx), cy = cosLerp(ry), sy = sinLerp(ry), cz = cosLerp(rz), sz = sinLerp(rz);
    int32_t q[3][3] = {
        { (cy * cz) >> 12, (-cy * sz) >> 12, sy },
        { (cx * sz + ((sx * sy) >> 12) * cz) >> 12, (cx * cz - ((sx * sy) >> 12) * sz) >> 12, (-sx * cy) >> 12 },
        { (sx * sz - ((cx * sy) >> 12) * cz) >> 12, (sx * cz + ((cx * sy) >> 12) * sz) >> 12, (cx * cy) >> 12 },
    };
    for (int i = 0; i < 3; i++) {
        int32_t a = r[i][0], b = r[i][1], c = r[i][2];
        for (int j = 0; j < 3; j++)
            r[i][j] = (a * q[0][j] + b * q[1][j] + c * q[2][j]) >> 12;
    }
}

void gm_apply(const GmMtx *m, const int32_t v[3], int32_t out[3])
{
    int32_t x = v[0], y = v[1], z = v[2];
    for (int i = 0; i < 3; i++)
        out[i] = m->t[i] + ((m->r[i][0] * x + m->r[i][1] * y + m->r[i][2] * z) >> 12);
}

const GmMtx gm_one = { { { 4096, 0, 0 }, { 0, 4096, 0 }, { 0, 0, 4096 } }, { 0, 0, 0 } };

// where a part is, turned as enemy_draw and draw_bone do
GmMtx part_matrix(const Enemy *e, int part)
{
    const Model *m = &types[e->type].model;
    GmMtx w = gm_one;
    int chain[16], n = 0;
    gm_turn(w.r, e->roll, e->dir, e->tilt);
    w.t[0] = e->x;
    w.t[1] = e->y;
    w.t[2] = e->z;
    for (int c = part; c >= 0 && n < 16; c = m->bones[c].parent)
        chain[n++] = c;
    while (n--) {
        int c = chain[n];
        int32_t at[3], to[3];
        for (int k = 0; k < 3; k++)
            at[k] = m->bones[c].parent < 0 ? e->pose_ofs[k] : m->bones[c].pos[k];
        gm_apply(&w, at, to);
        memcpy(w.t, to, sizeof(to));
        gm_turn(w.r, e->pose_rot[c][0], e->pose_rot[c][1], e->pose_rot[c][2]);
    }
    return w;
}

// where a point of a part is in the room (main.c: a carried object let go, super_reset)
int enemy_part_point(int slot, int bone, const int32_t local[3], int32_t out[3])
{
    if (slot == 0xFF)
        slot = PARTNER_SLOT;
    if (slot < 0 || slot >= MAX_ENEMIES || !present(&enemies[slot]))
        return 0;
    const Enemy *e = &enemies[slot];
    if (bone < 0 || bone >= types[e->type].model.header->num_bones)
        return 0;
    bone_point(e, bone, local, &out[0], &out[1], &out[2]);
    return 1;
}
