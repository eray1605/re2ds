// re2ds - a zombie is hit: it reels, falls, loses an arm or its head, burns.
#pragma once

#include <stdint.h>

#include "enemy.h"
#include "kinds.h"
#include "state.h"

#define FLAMES_GRENADE 3

void tear_arm(Enemy *e);
void fall(Enemy *e, int dying);
void push_tick(Enemy *e, int i);
void blood_burst(const Enemy *e, int16_t dir, int32_t up);
int shot_from_behind(const Enemy *e, int16_t dir);
void zombie_flinch(Enemy *e, int i, const EnemyTarget *p, uint32_t d);
void smg_tick(Enemy *e, const EnemyTarget *p, uint32_t d);
void recoil(Enemy *e, int i, const EnemyTarget *p, uint32_t d);
void turn_round(Enemy *e, int32_t px, int32_t pz);
void turn_tick(Enemy *e, int i, const EnemyTarget *p, uint32_t d);
void headless_tick(Enemy *e, int i, const EnemyTarget *p);
void dive_tick(Enemy *e, int i, const EnemyTarget *p, uint32_t d);
void zombie_struck(Enemy *e, int i, const Hit *h);

// the bend of the upper body now, RE2 units (+ = back). Inline: draw_bone in the ITCM asks for it
static inline int flinch_bend(const Enemy *e)
{
    if (!e->flinch || !is_zombie(e))
        return 0;
    int n = e->flinch - 1;
    return (n < 4 ? n * e->flinch_bend * 8 : (20 - n) * e->flinch_bend) * e->flinch_dir;
}
