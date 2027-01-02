// re2ds - spiders.
#pragma once

#include <stdint.h>

#include "enemy.h"
#include "state.h"

#define SND_SPIDER_BITE 1
#define SND_SPIDER_SPIT 3
#define SND_SPIDER_ACID 4        // a drop on the floor
#define SND_SPIDER_LAND 5
#define SND_SPIDER_SPLASH 6
#define SND_SPIDER_SMALL 7       // a small one bursts
#define SND_SPIDER_WADE 10
#define SP_LEG_PART(r) (3 + 2 * (r)) // a leg is two parts; 1, 2 the jaws
#define SP_FOOT 12
#define SP_ABDOMEN 19

extern const EnemyKind spider_kind, spiderling_kind;

int32_t spider_water(const Enemy *e);
void spider_poison(Enemy *e, const EnemyTarget *p);
void spider_dead(Enemy *e, int i);
