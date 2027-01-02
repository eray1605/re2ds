// re2ds - what fire and acid do to an enemy.
#pragma once

#include "state.h"

#define FLAMES_2C 2             // flame_set of 603's burning arm

#define FIRE_FX 0x60            // a burning zombie's flames: FIRE_FX + slot * 3 + k

// FUN_80106068: it burns. Three flames (core effect 5 sub 3, looping) follow its parts, by
// rand & 1: the chest (size 10000, 200 up its part), the head (5000) and the hips (5096, 200
// up); or the chest, the hips (5000, 200 up) and a leg (part 6, 5096, 200 down) - a part
// shot off has none. Not for the flamethrower: its parts darken to 0x40-0x70 of 0x80 (one
// dimming here). Burning, it walks as fast as the fast zombies (status 0x80: FUN_80029e00
// skips a key) and loses 1 HP every 8 frames, turning 64 or -64 (burn_drain).
#define CHARRED_DIM 20          // about 0x50 / 0x80 of its colours

void burn_flames(Enemy *e, int start);
void zombie_burn(Enemy *e, int charred);
void grenade_burns(Enemy *e);
void zombie_acid(Enemy *e);
void melt_tick(Enemy *e);
void acid_arm(Enemy *e);
void acid_dies(Enemy *e);
int burn_drain(Enemy *e);
