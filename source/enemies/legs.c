// re2ds - the legs a zombie leaves behind when it is torn apart.
#include <nds.h>
#include <stdint.h>
#include <string.h>

#include "legs.h"
#include "assets.h"
#include "enemy.h"
#include "pose.h"
#include "state.h"
#include "zombie.h"

Legs legs[MAX_ENEMIES];

void legs_reset(void) { memset(legs, 0, sizeof(legs)); }

void legs_go(const Enemy *e, Legs *l)
{
    int32_t at[3], c = cosLerp(l->dir), s = sinLerp(l->dir);
    chain_point(&types[e->type].model, &l->rot[0][0], POSE_BONES, l->ofs, 1, NULL, at);
    l->x += (c * at[0] + s * at[2]) >> 12; // from where the hips are
    l->z += (-s * at[0] + c * at[2]) >> 12;
    l->y = e->floor_y;
    l->dir = e->dir;
    l->step = LEGS_WALK;
    l->key = 0;
    l->timer = (rnd() & 31) + 10;
}

// 0x80029248 with the parts 0x7e: 1-6 go 7/8 of the way to the key each frame, foot 7 is left out
// and moves with the crawler. Returns 1 at the animation's end.
static int legs_pose(const Enemy *e, Legs *l, int set, int anim)
{
    const EnemyType *t = &types[e->type];
    const Model *m = &t->model;
    int n = (set < t->num_sets ? t->set_start[set] : 0) + anim;
    if (n >= m->header->num_anims || !m->anims[n].count)
        return 1;
    const ModelAnim *a = &m->anims[n];
    if (l->key >= a->count)
        l->key = 0;
    int frame = ANIM_FRAME(m->anim_pool[a->first + l->key]);
    const int16_t *rot = model_frame_rot(m, frame);
    int down = l->step >= LEGS_DOWN; // the hips stay as they fell (part 1's flag 0x40)
    for (int k = 0; k < 3; k++) {
        if (!down) {
            l->rot[0][k] = rot[k] & 32767;
            l->ofs[k] = k == 1 ? model_frame(m, frame)->offset[1] : 0;
        }
        for (int b = down ? 2 : 1; b < 7; b++) {
            int32_t to = rot[b * 3 + k] & 32767;
            int32_t d = ((l->rot[b][k] - to + 16384) & 32767) - 16384;
            l->rot[b][k] = (int16_t)((to + d / 8) & 32767);
        }
        l->rot[7][k] = e->pose_rot[7][k];
    }
    if (l->step == LEGS_REST || l->step == LEGS_STILL)
        return 0;
    l->key++;
    if (l->key < a->count)
        return 0;
    l->key = 0;
    return 1;
}

void legs_tick(const Enemy *e, Legs *l)
{
    int len = 0;
    switch (l->step) {
    case LEGS_WALK:
        legs_pose(e, l, SET_GAIT, e->gait);
        len = 10 + (rnd() & 7);
        if (l->timer-- == 0)
            l->step = LEGS_TRIP;
        break;
    case LEGS_TRIP:
        l->key = 0;
        l->step = LEGS_FALL; // fall through
    case LEGS_FALL:
        if (legs_pose(e, l, SET_MAIN, A_FALL))
            l->step = LEGS_DOWN;
        len = 30;
        break;
    case LEGS_DOWN:
        l->key = 0;
        l->step = LEGS_TWITCH;
        if (rnd() & 1) {
            l->step = LEGS_STILL;
            break;
        } // fall through
    case LEGS_TWITCH:
        if (legs_pose(e, l, SET_MAIN, A_LIE - 1))
            l->step = LEGS_PAUSE;
        break;
    case LEGS_PAUSE:
        l->timer = (rnd() & 31) + 60;
        l->step = LEGS_REST;
        if (!(rnd() & 15)) {
            l->step = LEGS_STILL;
            break;
        } // fall through
    case LEGS_REST:
        legs_pose(e, l, SET_MAIN, A_LIE - 1);
        if (l->timer-- == 0)
            l->step = LEGS_TWITCH;
        break;
    case LEGS_STILL:
        legs_pose(e, l, SET_MAIN, A_LIE - 1);
        break;
    }
    l->x += cosLerp(l->dir) * len >> 12;
    l->z -= sinLerp(l->dir) * len >> 12;
}
