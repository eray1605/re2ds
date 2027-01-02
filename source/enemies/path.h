// re2ds - the way to Leon through the room's zones.
#pragma once

#include <stdint.h>

#include "enemy.h"
#include "state.h"

// ---------------------------------------------------------------- path zones
// The room's zones (tools/blk2ds.py): rectangles with a neighbour mask.
typedef struct {
    int16_t x0, z0, x1, z1;
    uint16_t unknown, next;
} Zone;

extern const Zone *zones;
extern int zone_count;

int zone_at(int32_t x, int32_t z);
void update_goal_at(Enemy *e, int32_t tx, int32_t tz);
void crow_goal(Enemy *e, const EnemyTarget *p, int zone);

// a zone of the room at random (FUN_800471f8), -1 without any
static inline int crow_zone(void) { return zone_count ? rnd() % zone_count : -1; }
static inline void update_goal(Enemy *e, const EnemyTarget *p) { update_goal_at(e, p->x, p->z); }
