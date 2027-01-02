// re2ds - an enemy's part that flies apart into its polygons (0x800281e4).
#pragma once

#include <stdint.h>

#include "state.h"

// A part that bursts (part flags 0x4a, moved by 0x800281e4, drawn by 0x8002c86c / 0x8002cbbc):
// it stays turned as it was and flies up by up (faster down by down each tick) and on by out
// (slowing by brake), its triangles going apart along their normals, all in one colour without
// the lights; gone after 30 ticks
#define MAX_BURSTS 12

typedef struct {
    uint8_t on, slot, part, tick;
    int16_t dir, up, down, out, brake; // part + 0x98, 0x9a, 0x9e, 0x9c, 0xa4
    int16_t scale;
    uint8_t rgb[3];                    // part + 112: 128 = the texture as it is
    int32_t r[3][3], t[3];
} Burst;

extern Burst bursts[MAX_BURSTS];

Burst *burst_part(Enemy *e, int part, int up, int down, int out, int brake, int scale, uint32_t rgb);
void bursts_reset(void);
void bursts_tick(void);
void bursts_draw(const Enemy *e, int slot, int poly_id, int reserve_vertices, int reserve_polygons);
