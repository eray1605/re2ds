// re2ds - actors of a scene: what does not act on its own.
#pragma once

#include "state.h"

#define ACT_STAND 14            // an actor of a scene

extern const EnemyKind claw_arm_kind;

void actor_spawn(Enemy *e);
void actor_bleed(Enemy *e, const Hit *h);

static inline int actor_stands(const Enemy *e) { return e->state == ACT_STAND; } // a part of a scene: never aimed at
