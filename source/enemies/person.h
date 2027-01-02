// re2ds - people: Marvin, Ben, Irons and the others, and the lab's machines.
#pragma once

#include "state.h"

#define TURN_START 255          // enemy zombified: his first tick is still to come
#define TURN_TICKS 127          // his skin fades that long
#define TURN_GUN 8              // the hand with the gun, of his extra meshes

extern const EnemyKind person_kind;
extern const EnemyKind prop_kind;

void marvin_turns(Enemy *e);
void chest_spawn(Enemy *e);
