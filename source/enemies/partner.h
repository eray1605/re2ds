// re2ds - Ada or Sherry at Leon's side.
#pragma once

#include <stdint.h>

#include "enemy.h"
#include "state.h"

enum { PT_STAND, PT_WALK, PT_RUN, PT_ASIDE, PT_FACE, PT_ATTACK, PT_ALIGN = 11, PT_TURN = 12, PT_SPIN = 13,
       PT_HIT = 16, PT_DIE, PT_GONE }; // the people's routines 2, 3 and 7 (below ST_DYING / ST_DEAD)
#define PA_DIE 2                // of set 0: falls dead (0x800609f0)
#define PA_THROWN 3             // ... thrown back (+1 forward, 0x800608a8)
#define PA_STRUCK 5             // ... struck (0x800607a8)
#define PA_WALK 0
#define PA_RUN 1
#define PA_STAND 2
#define PA_RAISE 9              // the gun up; backwards: down (0x8005debc, 0x8005e44c)
#define FOLLOW_FLAG_ARRAY 1
#define FOLLOW_FLAG 3

extern uint8_t partner_poison;   // 0x800cc77f bit 0: a spider's spit hit her (0x8001fb68)
extern int seen[3], seen_n;
extern uint32_t seen_d[3];

int partner_bitten(const Enemy *src, int damage);
int partner_hit(int damage, int spare, int move);
int partner_distance(const Enemy *e);
int partner_target(EnemyTarget *her);
void partner_hurt_tick(Enemy *e, int i);
const EnemyTarget *enemy_target(int i, const EnemyTarget *p, uint32_t *d, EnemyTarget *buf, int dog);
void partner_follow(Enemy *e, int i, const EnemyTarget *p, uint32_t d);
