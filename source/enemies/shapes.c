// re2ds - meshes that change their shape: skins over several parts, blended shapes, turning eyes.
#include <nds.h>
#include <stdint.h>
#include <stdlib.h>
#include <string.h>

#include "shapes.h"
#include "assets.h"
#include "pose.h"
#include "script.h"
#include "state.h"
#include "train.h"

// ---- drawing
// The skins' matrices go into the matrix stack from slot 16 on, the mesh's list restores the
// one of each corner (tools/em2ds.py: part A and B, A's weight, the rest offset of each).
void gm_skin(const uint8_t *skin, const GmMtx *rel)
{
    int n = skin[0] | skin[1] << 8;
    for (int k = 0; k < n; k++) {
        const uint8_t *r = skin + 2 + 16 * k;
        const GmMtx *a = &rel[r[0]], *b = &rel[r[1]];
        int16_t v[7];
        memcpy(v, r + 2, sizeof(v));
        int32_t oa[3] = { v[1], v[2], v[3] }, ob[3] = { v[4], v[5], v[6] }, ta[3], tb[3], w = v[0];
        gm_apply(a, oa, ta);
        gm_apply(b, ob, tb);
        m4x3 m;
        for (int row = 0; row < 3; row++) {
            for (int col = 0; col < 3; col++)
                m.m[3 * col + row] = (a->r[row][col] * w + b->r[row][col] * (4096 - w)) >> 12;
            m.m[9 + row] = (ta[row] * w + tb[row] * (4096 - w)) >> 12;
        }
        glPushMatrix();
        glMultMatrix4x3(&m);
        glStoreMatrix(GM_SKIN_SLOT + k);
        glPopMatrix(1);
    }
}

// Ada's trunk (FUN_800189bc; Leon's clothes 0x0A: FUN_80018d6c), for the display list of mesh 0: the
// parts' places from the pose, in the frame the character is drawn in. The head is not in it.
void model_skin(const Model *m, const uint8_t *skin, const int32_t (*rot)[3], const int32_t ofs[3])
{
    GmMtx rel[SKIN_BONES];
    for (int b = 0; b < m->header->num_bones && b < SKIN_BONES; b++) {
        const ModelBone *bone = &m->bones[b];
        rel[b] = gm_one;
        if (bone->parent >= 0 && bone->parent < b) {
            int32_t at[3] = { bone->pos[0], bone->pos[1], bone->pos[2] };
            rel[b] = rel[bone->parent];
            gm_apply(&rel[bone->parent], at, rel[b].t);
        } else {
            memcpy(rel[b].t, ofs, sizeof(rel[b].t));
        }
        gm_turn(rel[b].r, rot[b][0], rot[b][1], rot[b][2]);
    }
    gm_skin(skin, rel);
}

// is it a skin model_skin can draw, of size bytes?
int model_skin_ok(const Model *m, const uint8_t *skin, uint32_t size)
{
    int n = size >= 2 ? skin[0] | skin[1] << 8 : 0;
    if (n < 1 || n > SKIN_MATRICES || size != 2u + 16 * n)
        return 0;
    for (int k = 0; k < n; k++)
        for (int p = 0; p < 2; p++)
            if (skin[2 + 16 * k + p] >= SKIN_BONES || skin[2 + 16 * k + p] >= m->header->num_bones)
                return 0;
    return 1;
}

void gm_turn_gl(const int32_t r[3][3]) // the current matrix times r
{
    m4x3 m;
    for (int row = 0; row < 3; row++) {
        for (int col = 0; col < 3; col++)
            m.m[3 * col + row] = r[row][col];
        m.m[9 + row] = 0;
    }
    glMultMatrix4x3(&m);
}

void gm_lists(const EnemyType *t, int mesh)
{
    const Model *m = &t->model;
    for (int p = 0; p < t->pages; p++) {
        uint32_t off = m->lists[mesh * t->pages + p];
        if (!off)
            continue;
        glBindTexture(0, t->tex[p]);
        glCallList((const u32 *)((const uint8_t *)m->data + off));
    }
}

// A mesh between its shapes (FUN_80048738; weights 4096 = 1): its corners in the lists are
// written anew
static void morph_lists(const EnemyType *t, const int16_t *shape, int shapes, int n, int corners, const uint16_t *at_words,
                        const int16_t *weight)
{
    const uint16_t *which = (const uint16_t *)(shape + shapes * n * 3);
    static int16_t v[MORPH_VERTICES][3];
    for (int k = 0; k < n; k++)
        for (int c = 0; c < 3; c++) {
            int32_t at = shape[k * 3 + c];
            for (int s = 0; s < shapes - 1; s++)
                if (weight[s])
                    at = (at * (4095 - weight[s]) + shape[((s + 1) * n + k) * 3 + c] * weight[s]) >> 12;
            v[k][c] = (int16_t)at;
        }
    uint32_t *words = (uint32_t *)t->model.data;
    for (int k = 0; k < corners; k++) {
        const int16_t *q = v[which[k]];
        words[at_words[k]] = (uint16_t)q[0] | (uint32_t)(uint16_t)q[1] << 16;
        words[at_words[k] + 1] = (uint16_t)q[2];
    }
    uint32_t from = at_words[0], to = at_words[corners - 1] + 2u;
    DC_FlushRange(words + from, (to - from) * 4);
}

void morph(const EnemyType *t, const int16_t *weight)
{
    uint16_t h[4];
    memcpy(h, t->morph, sizeof(h));
    morph_lists(t, (const int16_t *)(t->morph + 8), h[1], h[2], h[3], t->morph_at, weight);
}

// Ben's or Irons' torso between closed (0) and torn open (4096, the last shape), and what hangs
// on it: the head and the arms
void chest_shape(EnemyType *t, int16_t weight)
{
    if (!t->chest || t->chest_shown == weight)
        return;
    t->chest_shown = weight;
    const int16_t *c = t->chest;
    int shapes = c[CH_SHAPES];
    int16_t w[8] = { 0 };
    if (shapes > 8)
        return;
    w[shapes - 2] = weight;
    const int16_t *q = c + CH_DATA;
    for (int k = 0; k < c[CH_PARTS]; k++, q += 1 + 3 * shapes) {
        ModelBone *b = (ModelBone *)&t->model.bones[q[0]]; // the asset lies in main memory
        if (q[0] < t->model.header->num_bones)
            for (int i = 0; i < 3; i++)
                b->pos[i] = (int16_t)(weight ? (q[1 + i] * (4095 - weight) + q[1 + 3 * (shapes - 1) + i] * weight) >> 12 : q[1 + i]);
    }
    for (int k = 0; k < CHEST_LISTS; k++) {
        morph_lists(t, q + 3, shapes, q[1], q[2], t->chest_at[k], w);
        q += 3 + shapes * q[1] * 3 + q[2];
    }
}

static ShapePart *shape_part(const Enemy *e, int part)
{
    const EnemyType *t = &types[e->type];
    for (int k = 0; t->shape_parts && k < t->shapes[SH_PARTS]; k++)
        if (t->shape_parts[k].rec[SP_PART] == part)
            return &t->shape_parts[k];
    return NULL;
}

// where the shapes of a part put the bones from first on: all of them (FUN_800485d0, all 1) or
// those that hang on it
static void shape_places(Enemy *e, const ShapePart *p, int all)
{
    const EnemyType *t = &types[e->type];
    int bones = t->shapes[SH_BONES], part = p->rec[SP_PART];
    const int16_t *rest = t->shapes + SH_PLACES;
    for (int b = 1; b < bones; b++) {
        if (!all && t->model.bones[b].parent != part)
            continue;
        ModelBone *bone = (ModelBone *)&t->model.bones[b]; // the asset lies in main memory
        for (int c = 0; c < 3; c++) {
            int32_t at = rest[b * 3 + c];
            for (int k = 0; k < p->rec[SP_SHAPES] - 1; k++)
                if (p->w[k])
                    at = (at * (4095 - p->w[k]) + rest[(p->rec[SP_ROWS + k] * bones + b) * 3 + c] * p->w[k]) >> 12;
            bone->pos[c] = (int16_t)at;
        }
    }
}

// the weight of shape k (1: the first past the rest) of a part, 4096 = 1
int shape_get(const Enemy *e, int part, int k)
{
    const ShapePart *p = shape_part(e, part);
    return p && k < p->rec[SP_SHAPES] ? p->w[k - 1] : 0;
}

void shape_set(Enemy *e, int part, int k, int w)
{
    ShapePart *p = shape_part(e, part);
    if (!p || k >= p->rec[SP_SHAPES])
        return;
    p->w[k - 1] = (int16_t)w;
    p->dirty = 1;
    shape_places(e, p, 0);
}

void shape_place_all(Enemy *e, int part)
{
    const ShapePart *p = shape_part(e, part);
    if (p)
        shape_places(e, p, 1);
}

void shapes_draw(const EnemyType *t)
{
    for (int k = 0; t->shape_parts && k < t->shapes[SH_PARTS]; k++) {
        ShapePart *p = &t->shape_parts[k];
        if (!p->dirty)
            continue;
        p->dirty = 0;
        morph_lists(t, p->rec + SP_ROWS + p->rec[SP_SHAPES] - 1, p->rec[SP_SHAPES], p->rec[SP_VERTICES], p->rec[SP_CORNERS],
                    p->at, p->w);
    }
}

// An iris goes to its place (to_v, to_u) like on a spring: 1 a frame faster, two thirds of the
// speed when it has passed it (0x80106804, 0x8010a250, 0x80104de8)
static void eye_axis(int8_t *at, int to, int16_t *speed, int16_t *push, int low, int high)
{
    int was = *push;
    if (to < *at)
        *push = -1;
    if (*at < to)
        *push = 1;
    if (*push == -was)
        *speed = *speed * 2 / 3;
    if (*at == to && abs(*speed) < 3)
        *push = *speed = 0;
    *speed += *push;
    int v = (int8_t)(*at + *speed);
    *at = (int8_t)(v > high ? high : v < low ? low : v);
}

void eye_step(Eye *y, int v_low, int v_high, int u_low, int u_high)
{
    eye_axis(&y->v, y->to_v, &y->dv, &y->av, v_low, v_high);
    eye_axis(&y->u, y->to_u, &y->du, &y->au, u_low, u_high);
}

// The light of game_light_character (main.c) halved for one part, a colour added; NULL: whole again
void part_light(const uint8_t *tint)
{
    const uint8_t *l = game_light_record(-1);
    if (!l)
        return;
    int c[3], full = tint ? 15 : 31;
    for (int k = 0; k < 3; k++)
        c[k] = ((l[13 + k] >> (tint != NULL)) + (tint ? tint[k] : 0)) >> 3;
    glMaterialf(GL_DIFFUSE, RGB15(full, full, full));
    glMaterialf(GL_EMISSION, RGB15(c[0], c[1], c[2]));
}

// A part drawn in a colour of its own (part + 0x70, 128 = as it is) in the room's light. NULL: back
void part_colour(const uint8_t *rgb)
{
    const uint8_t *l = game_light_record(-1);
    int full[3], c[3];
    if (!l || !rgb) {
        part_light(NULL);
        return;
    }
    for (int k = 0; k < 3; k++) {
        full[k] = rgb[k] > 127 ? 31 : rgb[k] >> 2;
        c[k] = l[13 + k] * rgb[k] >> 10;
        c[k] = c[k] > 31 ? 31 : c[k];
    }
    glMaterialf(GL_DIFFUSE, RGB15(full[0], full[1], full[2]));
    glMaterialf(GL_EMISSION, RGB15(c[0], c[1], c[2]));
}
