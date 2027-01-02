// re2ds - an enemy's skeleton: the pose it is shown in and where its parts are.
#pragma once

#include <stdint.h>

#include "assets.h"
#include "state.h"

// ---- the tentacles' parts
typedef struct {
    int32_t r[3][3], t[3];
} GmMtx;

extern const GmMtx gm_one;

void arm_bone(const Enemy *e, int bone, int32_t *x, int32_t *y, int32_t *z);
void bone_turn(int32_t r[3][3], const int16_t *rot, int32_t out[3][3]);
void chain_point(const Model *m, const int16_t *rot_all, int max, const int16_t *ofs, int bone,
                        const int32_t *local, int32_t t[3]);
void bone_point(const Enemy *e, int bone, const int32_t *local, int32_t *x, int32_t *y, int32_t *z);
void update_pose(Enemy *e);
void gm_turn(int32_t r[3][3], int rx, int ry, int rz);
void gm_apply(const GmMtx *m, const int32_t v[3], int32_t out[3]);
GmMtx part_matrix(const Enemy *e, int part);
