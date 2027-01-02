// re2ds - an enemy holds Leon: the zombies' grab, and who has him.
#pragma once

#include <stdint.h>

#include "enemy.h"
#include "state.h"

#define GRAB_DISTANCE 1200

// The grab: one zombie at a time (PS1 flag 0x80 in 0x800c79c7). Zombie and
// Leon stand at an anchor plus their animation's offset (speed x/y/z), turned
// to the zombie's facing (FUN_80015534 / FUN_80015658), so the two animations
// fit together.
typedef struct {
    int8_t enemy;               // -1 = none
    uint8_t back;               // grabbed from behind
    uint8_t step;               // Leon: 1 grab, 3 struggle, 4/5 break free, 6/7 dies
    int32_t ax, az;             // anchor
    int16_t dir;                // the zombie's facing when it grabbed
    int anim, key;              // Leon's animation (zombie model, set 2)
    int16_t struggle;
    uint8_t crawler;            // a crawler holds his leg
} Grab;

extern Grab grab;

int can_grab(const Enemy *e, const EnemyTarget *p, uint32_t d);
void start_grab(Enemy *e, int i, const EnemyTarget *p);
void grab_player(const Enemy *e);
void grab_reset(void);
void grab_lost(int slot);
void grab_zombie(Enemy *e, int i, int pressed);
