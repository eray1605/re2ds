// re2ds - zombies on the floor: torn apart, they crawl on.
#pragma once

#include <stdint.h>

#include "enemy.h"
#include "state.h"

void crawler_hit(Enemy *e);
void crawler_die(Enemy *e, int i);
void crawler_tick(Enemy *e, int i, const EnemyTarget *p, uint32_t d);
void zombie_split(Enemy *e, int i, int16_t dir);
void become_crawler(Enemy *e, int crawls);
void zombie_legs(Enemy *e, int i, int16_t dir);
void split_tick(Enemy *e, int i);
