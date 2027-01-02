// re2ds - parts that come off an enemy, and their colours.
#pragma once

#include <stdint.h>

#include "assets.h"
#include "enemy.h"
#include "state.h"

// A part the room script makes drop off (sce_parts_down): the bones in mask,
// in the pose they had, fall from where they were to the floor and lie there.
typedef struct {
    uint8_t on, landed;
    uint32_t mask;
    int32_t x, y, z, drop, fall_v;
    int32_t floor;
    int16_t vx, vz;             // its flight a tick
    uint8_t drop_ticks;         // the G adult's arm: how long it bleeds (part+121)
    uint16_t flat[2];           // melting there (across, up), 4096 = whole; 0 = not
    uint8_t half;               // bounces up at half its speed, not a quarter
    uint8_t grav, bounces, held; // held: ticks in Leon's hands before it falls (tear_arm)
    uint8_t goes;               // gone when it touches the floor the second time (0x800280c4):
                                // all but the G adult's arm, which has a routine of its own
    uint8_t spin;               // ticks left to turn to the facing below (part + 0x7a)
    int16_t to[3];              // RE2 units, in the room (part + 0x3e)
    int16_t dir;
    int16_t rot[POSE_BONES][3];
    int16_t ofs[3];
} Piece;

// The colours a room script gives an enemy's parts (parts_set field 0 / 1): 128 = as they are.
// Rooms 106, 112 and 201 fade figures in and out of the dark, 702 shows Ada as a shadow.
#define TINT_PARTS 24
typedef struct { uint8_t slot, rgb[TINT_PARTS][3]; } PartTint;

extern Piece pieces[MAX_ENEMIES];
extern PartTint part_tints[4];

uint16_t part_mask(const Model *m, int part);
Piece *drop_parts(Enemy *e, uint16_t mask, int16_t dir, int out, int up, int grav);
void piece_lies(Piece *pc, const Enemy *e);
void spider_drop_part(Enemy *e, int part);
void pieces_reset(void);
void pieces_tick(void);
