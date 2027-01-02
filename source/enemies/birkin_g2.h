// re2ds - Birkin's second form (G2).
#pragma once

#include <stdint.h>

#include "state.h"

#define G2_ENTER 10             // mode 7 (0x80103aa0)
#define G2_WALK 11              // mode 1 (0x80100f64)
#define G2_LUNGE 12             // mode 2
#define G2_SWIPE 13             // mode 4
#define G2_PATH 14              // mode 5 (0x80102878): too close, backs off for 40 ticks
#define G2_SWEEP 15             // mode 8
#define G2_FLINCH 16
#define G2_PUPPET 17            // variants 2 / 3: the scripts move him
#define G2_CHANGE 18            // mode 6 (0x80102d48): into the second manner
#define G2_CLAW 19              // variant 1's modes 2 / 4 (0x80102a08)
#define G2_HOLD 9               // mode 3 (0x801019d4): holds back from a Leon in danger (under ST_DYING)

extern const EnemyKind g2_kind;

void g2_point(Enemy *e, int part, int along, int32_t out[3]);
