// re2ds - Leon in an enemy's move for him: where he is, his blood, who killed him.
#pragma once

#include <stdint.h>

#include "state.h"

void tint_mix(uint8_t rgb[3], uint32_t first, uint32_t second);
void leon_blood(int part, uint32_t first, uint32_t second);
void held_killed(void);
void credit_kill(const Enemy *e, int later);
void victim_pose(const Enemy *e, int n, int key, int16_t dir);
void anchor_set(const Enemy *e);
void anchor_follow(Enemy *e);
