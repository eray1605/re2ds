// re2ds - the drops of acid spiders and Ivy spit.
#pragma once

#include <stdint.h>

#include "enemy.h"
#include "state.h"

// the spiders' poison in flight (spider_spit, spider.c)
#define MAX_ACID 12             // a spit is four drops

typedef struct {
    uint8_t on;
    int8_t from;                // the spider's slot
    int16_t radius;             // it hits within: 800, the drop from the ceiling 600
    int32_t x, y, z, vx, vy, vz, floor;
} Acid;

extern Acid acid[MAX_ACID];

void acid_throw(Enemy *e, int type, int dir_re2, int32_t x, int32_t y, int32_t z, int32_t floor_y);
void acid_reset(void);
void acid_tick(const EnemyTarget *p);
