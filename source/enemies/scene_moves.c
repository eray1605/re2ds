// re2ds - the room scripts move an enemy (plc_*).
//
// The character as plc.c sees it: the room's set for mode 0, its own model
// for the rest. Zombies walk with their gait (set 0) and stand with set 1's
// first animation; people (Kendo) walk with set 0's first and stand with set
// 1's third (0x800116bc / 0x800116c8: walk 0, stand 2 of those sets).
#include <nds.h>
#include <stdint.h>

#include "scene_moves.h"
#include "anim.h"
#include "assets.h"
#include "enemy.h"
#include "kinds.h"
#include "plc.h"
#include "pose.h"
#include "state.h"
#include "zombie.h"

static PlcBody enemy_body(const Enemy *e, int slot)
{
    const EnemyType *t = &types[e->type];
    int set0 = t->num_sets > 0 ? t->set_start[0] : 0, set1 = t->num_sets > 1 ? t->set_start[1] : set0;
    int set2 = t->num_sets > 2 ? t->set_start[2] : set1;
    PlcBody b = { .x = e->x, .z = e->z, .dir = e->dir, .set = anim_model(e), .anim = e->anim,
                  .key = e->key, .room_set = room_sets[slot], .own_set = &t->model, .own_first = set0,
                  .own_first2 = set1, .own_first3 = set2,
                  .walk_anim = set0 + (is_person(e) ? 0 : e->gait),
                  .idle_anim = is_person(e) ? set1 + 2 : set1 + A_STAND,
                  .table = t->type >= FIRST_PERSON_TYPE ? t->type - FIRST_PERSON_TYPE : 16 };
    if (b.idle_anim >= t->model.header->num_anims)
        b.idle_anim = 0;
    return b;
}

static void enemy_body_back(Enemy *e, const PlcBody *b)
{
    e->x = b->x;
    e->z = b->z;
    e->dir = b->dir;
    e->anim_set = b->set == &types[e->type].model ? NULL : b->set;
    e->anim = b->anim;
    e->key = b->key;
    e->no_blend |= b->no_blend;
}

int enemy_plc(int slot, const uint8_t *ins)
{
    if (slot < 0 || slot >= MAX_ENEMIES || !enemies[slot].active)
        return 0;
    Enemy *e = &enemies[slot];
    PlcBody b = enemy_body(e, slot);
    int was = e->plc.active;
    plc_command(&e->plc, &b, ins);
    enemy_body_back(e, &b);
    if (was && !e->plc.active) { // plc_ret: back to its own routine
        e->anim_set = NULL;
        e->following = 0; // the partner starts her follow states afresh
        if (is_person(e))
            set_anim(e, SET_MAIN, 2, 0);
        else
            enter_state(e, e->state);
    }
    return 1;
}

// Where bone stands in the keyframe the character shows (anim / key of its
// set, not eased), relative to its place, turned by its facing: x and z.
static void key_bone_point(const Enemy *e, int bone, int32_t out[2])
{
    const Model *fm = anim_model(e);
    const Model *m = &types[e->type].model;
    out[0] = out[1] = 0;
    if (e->anim >= fm->header->num_anims || bone >= m->header->num_bones)
        return;
    const ModelAnim *a = &fm->anims[e->anim];
    if (!a->count)
        return;
    int key = e->key < a->count ? e->key : a->count - 1;
    int frame = ANIM_FRAME(fm->anim_pool[a->first + key]);
    int32_t t[3];
    chain_point(m, model_frame_rot(fm, frame), fm->header->num_bones, model_frame(fm, frame)->offset, bone, NULL, t);
    int32_t cd = cosLerp(e->dir), sd = sinLerp(e->dir);
    out[0] = (cd * t[0] + sd * t[2]) >> 12;
    out[1] = (-sd * t[0] + cd * t[2]) >> 12;
}

// plc flags 1 / 2 (0x80015ba0, after each tick of routine 4): a foot (PS1
// part 4, or part 7 for 2: the end of the bone chains 0-1-2-3-4 and
// 0-1-5-6-7) stays where it stood, the body moves by its slide instead; room
// 114's zombie steps forward so, setting the foot it stands on by turns.
#define PLC_FOOT_A 4
#define PLC_FOOT_B 7

void plc_step(Enemy *e, int slot)
{
    int lock = e->plc.active ? e->plc.flags & 3 : 0;
    int32_t before[2][2], bx = e->x, bz = e->z;
    for (int k = 0; k < 2; k++)
        if (lock >> k & 1)
            key_bone_point(e, k ? PLC_FOOT_B : PLC_FOOT_A, before[k]);
    PlcBody b = enemy_body(e, slot);
    plc_tick(&e->plc, &b);
    enemy_body_back(e, &b);
    for (int k = 0; k < 2; k++)
        if (lock >> k & 1) {
            int32_t after[2];
            key_bone_point(e, k ? PLC_FOOT_B : PLC_FOOT_A, after);
            // the foot where it stood before the tick (bx, bz: the body then)
            e->x = bx + before[k][0] - after[0];
            e->z = bz + before[k][1] - after[1];
        }
}
