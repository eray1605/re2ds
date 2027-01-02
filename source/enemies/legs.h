// re2ds - the legs a zombie leaves behind when it is torn apart.
#pragma once

#include <stdint.h>

#include "enemy.h"
#include "state.h"

#define LEG_BONES 0x00FE        // parts 1-7: the hips and both legs

// The legs the shotgun leaves standing (0x8010663c): from key 20 parts 1-7
// keep the world matrix they had (obj+0x120 of part 1 points at a copy) while
// the upper body falls. When it crawls off, they move for themselves (legs_tick).
typedef struct {
    uint8_t on;
    uint8_t step, key, timer;   // obj+0x219 (0 = they stand), 0x21d, 0x21f
    int32_t x, y, z;
    int16_t dir;
    int16_t rot[POSE_BONES][3];
    int16_t ofs[3];
} Legs;

// The legs without their body (0x8010b668, obj+0x21a & 1): they walk on 10-17 a frame for 11-42 frames
// in the zombie's gait, fall on (30 a frame) and lie, half of them twitching with pauses. They have a
// shadow of their own (0x8010b764), 500 x 700, that turns to blood when they lie.
enum { LEGS_WALK = 1, LEGS_TRIP, LEGS_FALL, LEGS_DOWN, LEGS_TWITCH, LEGS_PAUSE, LEGS_REST, LEGS_STILL };

extern Legs legs[MAX_ENEMIES];

void legs_reset(void);
void legs_go(const Enemy *e, Legs *l);
void legs_tick(const Enemy *e, Legs *l);
