// re2ds - an enemy's animation: a new move, its next keyframe, and how far the move carries it.
#include <nds.h>
#include <stdint.h>

#include "anim.h"
#include "assets.h"
#include "grab.h"
#include "state.h"

void set_anim(Enemy *e, int set, int n, int key)
{
    const EnemyType *t = &types[e->type];
    int a = (set < t->num_sets ? t->set_start[set] : 0) + n;
    if (a >= t->model.header->num_anims)
        a = 0;
    if (e->state_set) { // the room's set was only for state 10 (rattle_tick)
        e->state_set = 0;
        e->anim_set = NULL;
    }
    e->anim = a;
    int count = t->model.anims[a].count;
    e->key = count ? key % count : 0;
}

int32_t frame_speed(const Model *m, const ModelAnim *a, int key)
{
    return model_frame(m, ANIM_FRAME(m->anim_pool[a->first + key]))->speed[0];
}

// Next keyframe. *forward: root motion along the facing (speed x is the
// distance walked since the first keyframe; gaits 4-7 step back a little in
// places, so it may be negative). Returns 1 on the last keyframe.
int anim_step(Enemy *e, int32_t *forward)
{
    const Model *m = &types[e->type].model;
    const ModelAnim *a = &m->anims[e->anim];
    if (!a->count)
        return 1;
    int prev = e->key;
    e->key = (e->key + 1) % a->count;
    if (forward)
        *forward = frame_speed(m, a, e->key) - (e->key == 0 ? 0 : frame_speed(m, a, prev));
    return e->key == a->count - 1;
}

// Next keyframe like anim_step, with the root motion on all three axes
// (model space; FUN_8001581c), turned onto the surface by the caller.
int anim_motion(Enemy *e, int32_t m[3])
{
    const Model *mdl = &types[e->type].model;
    const ModelAnim *a = &mdl->anims[e->anim];
    m[0] = m[1] = m[2] = 0;
    if (!a->count)
        return 1;
    int prev = e->key;
    e->key = (e->key + 1) % a->count;
    const int16_t *now = model_frame(mdl, ANIM_FRAME(mdl->anim_pool[a->first + e->key]))->speed;
    const int16_t *was = model_frame(mdl, ANIM_FRAME(mdl->anim_pool[a->first + prev]))->speed;
    for (int k = 0; k < 3; k++)
        m[k] = now[k] - (e->key == 0 ? 0 : was[k]);
    return e->key == a->count - 1;
}

// World position of an animation offset (speed x/y/z) of the grab, turned
// like the PS1's RotMatrixY(dir) (x' = c x + s z, z' = -s x + c z).
void turned_offset(const Model *m, int anim, int key, int16_t dir, int32_t *x, int32_t *z)
{
    const ModelAnim *a = &m->anims[anim];
    const ModelFrame *f = model_frame(m, ANIM_FRAME(m->anim_pool[a->first + key]));
    int32_t c = cosLerp(dir), sn = sinLerp(dir);
    *x = (f->speed[0] * c + f->speed[2] * sn) >> 12;
    *z = (-f->speed[0] * sn + f->speed[2] * c) >> 12;
}

void grab_place(const Model *m, int anim, int key, int32_t *x, int32_t *z)
{
    turned_offset(m, anim, key, grab.dir, x, z);
    *x += grab.ax;
    *z += grab.az;
}

// the animation backwards (FUN_8001581c / FUN_800289d4 with 0x10000): *back = how far it goes back
int anim_back(Enemy *e, int32_t *back)
{
    const Model *m = &types[e->type].model;
    const ModelAnim *a = &m->anims[e->anim];
    if (!a->count)
        return 1;
    int prev = e->key;
    e->key = (prev + a->count - 1) % a->count;
    *back = prev ? frame_speed(m, a, prev) - frame_speed(m, a, e->key) : 0;
    return e->key == 0;
}
