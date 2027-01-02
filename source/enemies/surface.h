// re2ds - walls and ceilings as ground: the lickers and the spiders walk on them.
#pragma once

#include <stdint.h>

#include "assets.h"
#include "state.h"

// ---------------------------------------------------------------- surfaces
// Lickers cling to walls and ceilings. The PS1 turns the model by a rotation
// on top of its facing, in world space (FUN_80072938 multiplies the delta in
// before the object's matrix): M = T(pos) * R(surface) * Ry(dir). A wall is a
// side of a room box (obj+0x16b): side s faces out along
// (cos s*90, 0, -sin s*90), i.e. +x, -z, -x, +z (FUN_8004cd24 / FUN_8004c8b8),
// and R turns the model's up (-y) that way. Spawn status bits 8..11 (licker
// init 0x80103158): 1 Rz +90 (side 0), 2 Rz -90 (side 2), 3 Rx -90 (side 3),
// 4 Rx +90 (side 1), 5 Rx 180 + Ry 180 (the ceiling: Rz 180).
#define SURF_FLOOR 0
#define SURF_WALL 1             // + the side 0..3
#define SURF_CEILING 5
#define BOX_CLIMB 0x0200        // RoomBox.flag: lickers crawl on its sides (FUN_801007ac)

// What lies 2200 ahead on its wall (FUN_801007ac)? Also notes the quadrant
// it crawls toward and keeps it on the side of its box.
#define WA_ON 0x80000000u       // the wall goes on
#define WA_EDGE 0x40000000u     // it ends: round the corner onto the box's next side
#define WA_STOP 0x20000000u     // a box it cannot crawl on: it gets down
                                // otherwise: the side of a box across its way

void surface_vec(const Enemy *e, int32_t x, int32_t y, int32_t z, int32_t out[3]);
void surface_turn(const Enemy *e);
int light_body(const Enemy *e); // ... for an enemy: from where its part 0 is
int32_t body_y(const Enemy *e, int32_t up);
int surface_step(Enemy *e, int turned);
int32_t box_face(const RoomBox *b, int side);
int box_side(const RoomBox *b, int32_t x, int32_t z);
int box_near(const RoomBox *b, int32_t x, int32_t z, int32_t r, uint32_t level, uint16_t mask);
uint32_t level_bit(int32_t y);
uint32_t wall_ahead(Enemy *e);
void wall_turn(Enemy *e, int k, int dist);
void surface_leave(Enemy *e);

static inline int on_wall(const Enemy *e) { return e->surface >= SURF_WALL && e->surface < SURF_CEILING; }
static inline int wall_side(const Enemy *e) { return e->surface - SURF_WALL; }

// up on a wall or the ceiling: not in anybody's way on the floor
static inline int off_floor(const Enemy *e) { return e->surface != SURF_FLOOR; }
