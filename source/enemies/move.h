// re2ds - how enemies turn, walk and keep apart, and the angles and distances they go by.
#pragma once

#include <stdint.h>
#include <stdlib.h>

#include "enemy.h"
#include "state.h"
#include "surface.h"

#define CONTACT_DISTANCE 800    // ENEMY_RADIUS + the player's radius (main.c)

#define LEON_RADIUS 450

extern int step_box;   // the last box touched + 1, 0 = none
extern uint64_t walked;   // the enemies that took a step in this tick (bits)

int crowded(int i, int32_t x, int32_t z);
int player_half(void);
int angle_between(int32_t from_x, int32_t from_z, int32_t x, int32_t z);
void turn_toward(Enemy *e, int32_t x, int32_t z, int rate);
int in_cone(const Enemy *e, int32_t x, int32_t z, int half);
void fast_step(Enemy *e, int i, int moves);
int step_to(Enemy *e, int i, int32_t mx, int32_t mz, int32_t y);
void stand_aside(Enemy *e, int i);
void walk(Enemy *e, int i, int32_t step_len);
int angle_re2(int32_t x, int32_t z);
int turn_delta(const Enemy *e, int32_t x, int32_t z, int rate);
int move_dir(Enemy *e, int i, int16_t dir, int32_t dist);
int turn_once_re2(int from, int to, int step);
int32_t nearer(int32_t v, int32_t to, int step);
void turn_to_dir(Enemy *e, int16_t dir, int rate);
int facing_like(const Enemy *e, int16_t dir, int half);

static inline int angle_to(const Enemy *e, int32_t x, int32_t z) { return angle_between(e->x, e->z, x, z); }
static inline int same_level(const Enemy *e, const EnemyTarget *p) { return level_bit(e->y) == level_bit(p->y); }
static inline int same_floor(const Enemy *e, const EnemyTarget *p) { return abs(p->y - e->floor_y) < 1000; }
