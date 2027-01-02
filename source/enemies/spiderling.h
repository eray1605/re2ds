// re2ds - small spiders.
#pragma once

#include <stdint.h>

#include "enemy.h"
#include "state.h"

#define MAX_STAINS 17           // spiderling_stain: as many as there are small ones
typedef struct { int32_t x, y, z; int16_t dir; uint8_t on; } Stain;

extern Stain stains[MAX_STAINS];

void stains_reset(void);
void spiderling_dies(Enemy *e);
void spiderling_spawn(Enemy *e);
void spiderling_tick(Enemy *e, int i, const EnemyTarget *p, uint32_t d);
