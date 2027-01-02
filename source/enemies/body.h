// re2ds - how much room an enemy takes: its cylinders, for the others, Leon and the walls.
#pragma once

#include <stdint.h>

#include "enemy.h"
#include "state.h"

int body_there(const Enemy *e); // alive, on the floor and to be met
int bodies(const Enemy *e, const Body **list);
void body_at(const Enemy *e, const Body *b, int32_t *x, int32_t *z);
int step_bodies(const Enemy *e, const Body **list);
int pushed_by_others(const Enemy *e);
int wall_radius(const Enemy *e);
void push_out(Enemy *e, const EnemyTarget *p);
