// re2ds - the alligator.
#pragma once

#include <stdint.h>

#include "enemy.h"
#include "state.h"
#include "voice.h"

#define ALG_WAIT 10             // mode 0 (0x801007d8)
#define ALG_CRAWL 11            // modes 1 / 2 (0x80100938, 0x80100bf4, 0x80100cb0)
#define ALG_TURN 12             // mode 3 (0x80100d04)
#define ALG_END 13              // mode 7 (0x80101200): reached the end
#define ALG_FLINCH 15           // hit type 4 (0x80102b44)
#define ALG_AWAY 16             // hit types 2 / 3 (0x8010262c / 0x80102898)
#define ALG_HP 25000
#define ALG_CYLINDER 1          // the room object that is the gas cylinder (0x800c8118)
#define ALG_TOUCH 100           // he is put out of its bodies at once, so this near to one counts

// what its scenes need (there is only one)
typedef struct {
    uint8_t bite, bite_t;       // obj+0x226, 0x15a: 1-6 it snaps at the cylinder, 7 has it
    uint8_t shake;              // ticks the picture still trembles (obj+0x227, 0x16a)
    uint8_t flinch_wait;        // obj+0x22e: until a hit can stop it again
    uint8_t fx, hold, loops;    // the explosion's tick (0x231); until the cylinder is gone (0x16b), away: hit in
                                // the turn; lunges away
    int8_t cut;                 // the camera to go back to, -1 none (obj+0x218 & 0x40)
    int16_t v, acc, to;         // the explosion pushes it (0x144, 0x80111714), turns it (0x80111710)
    int16_t light;              // obj+0x176: its colours, 4096 = as they are
    KeyMark mark;
    uint8_t roar;               // ticks since it roared that no hit makes it roar again (obj+0x232)
} AlligatorScene;

extern AlligatorScene alg;
extern const EnemyKind alligator_kind;

void alligator_push(const Enemy *e, const EnemyTarget *p);
