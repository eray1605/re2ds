// re2ds - the enemies' shadows and the pools of blood they turn into.
#pragma once

#include <stdint.h>

#include "enemy.h"
#include "state.h"

// Shadows (obj+0x16c, FUN_80016254): a flat quad on the floor under the body,
// turned with it, that the PS1 draws subtracting a colour from the picture.
// The character's init makes it (0x80015e20, table shadow_kinds); the room scripts
// change it (kage_set, scd_op_60): colour, HALF the size along / across the facing (the quad
// goes from -w - 2 to w, 0x80016418), offset - room 100's zombies 0xbf 0xbf 0xbf (grey) and
// 400 x 600, the corpses of 113, 119, 301 0x10 0xbf 0xbf (red is left: blood)
// and 800-2000. A zombie that dies gets the blood colour and its shadow grows
// by 5 a frame on both sides for 120 frames (routine 7, 0x8010a380).
typedef struct {
    uint16_t w, h;
    int16_t ox, oz;
    uint8_t rgb[3];
    uint8_t pool;               // frames the blood still spreads
    int8_t part;                // the part it follows (the init's pointer +0x14), SH_BODY = the body's place
    uint8_t dead;               // shadow_dies has been here
} Shadow;

#define POOL_FRAMES 120
#define POOL_GROWTH 5

extern Shadow shadows[MAX_ENEMIES];
extern int shadow_tex;

void init_shadow(const Enemy *e);
void shadow_dies(const Enemy *e, int i);
void start_pool(const Enemy *e, int i);
void shadows_reset(void);
void draw_shadow(const Enemy *e, const Shadow *s);
void shadow_quad(int32_t x, int32_t y, int32_t z, int16_t dir, int w, int h, const uint8_t rgb[3]);
