// re2ds - an enemy's animation: a new move, its next keyframe, and how far the move carries it.
#pragma once

#include <stdint.h>

#include "assets.h"
#include "state.h"

void set_anim(Enemy *e, int set, int n, int key);
int32_t frame_speed(const Model *m, const ModelAnim *a, int key);
int anim_step(Enemy *e, int32_t *forward);
int anim_motion(Enemy *e, int32_t m[3]);
void turned_offset(const Model *m, int anim, int key, int16_t dir, int32_t *x, int32_t *z);
void grab_place(const Model *m, int anim, int key, int32_t *x, int32_t *z);
int anim_back(Enemy *e, int32_t *back);
