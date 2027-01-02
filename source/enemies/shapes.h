// re2ds - meshes that change their shape: skins over several parts, blended shapes, turning eyes.
#pragma once

#include <nds.h>
#include <stdint.h>

#include "pose.h"
#include "state.h"

enum { SH_PARTS, SH_BONES, SH_ROWS, SH_PLACES };
enum { SP_PART, SP_SHAPES, SP_VERTICES, SP_CORNERS, SP_ROWS };

// What the overlays of the Birkins keep once (there is never a second one in a room)
typedef struct {                // an iris: its texture shifted (0x80106804), in texels
    int8_t v, u, to_v, to_u;
    int16_t dv, du, av, au;
} Eye;

// Where the corners of a mesh are in the model's lists, in their order (the pages' lists one
// after the other): for the shapes of the last Birkin's head and the second tyrant's heart (morph)
#define MORPH_VERTICES 700

// emXX_chest.bin (tools/em2ds.py), behind its first numbers: list of the opening, of the other
// left hand, of the 15 parts with blood, shapes, parts, lists
enum { CH_OPEN, CH_HAND, CH_BLOOD, CH_SHAPES = CH_BLOOD + 15, CH_PARTS, CH_RECORDS, CH_DATA };

void gm_skin(const uint8_t *skin, const GmMtx *rel);
void gm_turn_gl(const int32_t r[3][3]);
void gm_lists(const EnemyType *t, int mesh);
void morph(const EnemyType *t, const int16_t *weight);
void chest_shape(EnemyType *t, int16_t weight);
int shape_get(const Enemy *e, int part, int k);
void shape_set(Enemy *e, int part, int k, int w);
void shape_place_all(Enemy *e, int part);
void shapes_draw(const EnemyType *t);
void eye_step(Eye *y, int v_low, int v_high, int u_low, int u_high);
void part_light(const uint8_t *tint);
void part_colour(const uint8_t *rgb);

static inline void eye_shift(int u, int v) // the texture coordinates of what is drawn next, in texels (inline: draw_bone)
{
    glMatrixMode(GL_TEXTURE);
    glLoadIdentity();
    if (u || v)
        glTranslatef32(u * 65536, v * 65536, 0);
    glMatrixMode(GL_MODELVIEW);
}
