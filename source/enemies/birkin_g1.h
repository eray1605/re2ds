// re2ds - Birkin's first form (G1).
#pragma once

#include "kinds.h"
#include "state.h"

// ---------------------------------------------------------------- Birkin G1
// William Birkin with the pipe, first form (type 0x30; room 303 of Leon B, overlay CDEMD0.EMS
// 0x54f000 at 0x80100000, docs/enemy-others.md section 18). 500 HP (easy 400). Set with a flag he
// fights; the scenes' ones (219, no flag) stay actors. States obj+5: a check (table 0x8010744c)
// and a move (0x80107484):
//   variant 0: 10 (0x80102bc8) the change, started by the script through member 0x17
//   1 walk, 2 swing, 3 chop, 4 the blow that kills a Leon who is down, 5 backs off, 6 the pipe
//   stuck in a wall, 7 the quick swing, 8 roars (then he is in a rage until he hits), 9 flees
// Hits fill a meter (obj+0x219): at 12 he reels, then roars. From under 200 HP on he is in a rage
// for good and nothing stops him. Dead he reels, swings once more and flees over the railing.
#define G1_LAST 8               // routine 3 (0x80105e10): reels, gets up, one last swing
#define G1_REEL 9               // routine 2 (0x80104be0)
#define G1_WALK 11
#define G1_SWING 12
#define G1_CHOP 13
#define G1_FINISH 14
#define G1_BACK 15
#define G1_STUCK 16
#define G1_QUICK 17
#define G1_ROAR 18
#define G1_FLEE 19
#define G1_CHANGE 10
#define G1_IMPLANT 4            // room 219, Leon A (variant 2): the embryo from his hand into Ben
#define G1_VISIT 6              // ... Leon B (variant 4)
#define G1_HAND 6

extern const EnemyKind g1_kind;

void g1_find_face(const EnemyType *t);
void g1_embryo_draw(const EnemyType *t, const Enemy *e);

static inline int g1_scene(const Enemy *e) { return types[e->type].type == TYPE_G1 && (e->state == G1_IMPLANT || e->state == G1_VISIT); }
