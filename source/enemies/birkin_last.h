// re2ds - Birkin's fourth and fifth form.
#pragma once

#include <nds.h>

#include "state.h"

#define GL_WAIT 10              // mode 13 (0x80104910)
#define GL_DROP 11
#define GL_WALK 12              // mode 1 (0x80101670)
#define GL_CLAW 13              // mode 2 (0x80101874)
#define GL_CHANGE 14            // mode 0 (0x80100bd4)
#define GL_FLINCH 15            // routine 2 of the first form (0x80106958)
#define GL_PATH 16              // mode 8 (0x80103ecc): 40 ticks along the zone path at Leon
#define GL_SECOND 17            // after the change: gl_mode

extern const EnemyKind glast_kind;
