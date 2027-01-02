// re2ds - zombies that cannot reach Leon spit at him.
#pragma once

#include <stdint.h>

#include "enemy.h"
#include "state.h"

int zombie_vomits(Enemy *e, int i, const EnemyTarget *p, uint32_t d);
void vomit_reset(void);
void vomit_tick(const EnemyTarget *p);
void vomit_state(Enemy *e);
