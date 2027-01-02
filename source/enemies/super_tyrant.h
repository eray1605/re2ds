// re2ds - the second tyrant.
#pragma once

#include <stdint.h>

#include "kinds.h"
#include "pose.h"
#include "state.h"

enum { SUT_ENTER = 10, SUT_STAND, SUT_DRAW, SUT_REACT, SUT_WALK = 15, SUT_SWING, SUT_BOTH, SUT_CHARGE, SUT_STAB };
#define SUT_PIECES 15

typedef struct {
    int32_t r[3][3], x, y, z;   // the part as it was, where it is
    int16_t angle, speed, vy, t;
    int16_t roll, start, spin, accel; // about the part's z axis (RE2 units)
    uint8_t side, gone;
} SutPiece;
typedef struct {
    int anim, key;              // obj+0x14c / 0x14d: the key counter is the next one to be shown
    int bearing;                // Leon's a tick ago (RE2 units)
    int32_t prev[2][2];         // the hit part's last place (obj+0x22c / 0x22e)
    int pause, timer;           // obj+0x22a / 0x234
    uint8_t hit, guard, kill, light; // obj+0x158; 0x21c & 1, & 8; 0x236
    uint32_t lot[2][2];         // FUN_80100e1c's counters: 1 in 4, 1 in 3
    uint8_t beat;               // the heart: 0x21e, 0x80104bb8, the shape's weight
    int8_t beat_n;
    int16_t weight, shown;
    // Leon, killed by both hands
    int8_t corpse;              // 1 reels, 2 on the claw
    uint8_t corpse_back;
    int corpse_key;
    int32_t cx, cz, tx, tz;
    int16_t cdir;
    // the end
    uint8_t scene, step, burst, dark, lit; // lit: his flames burn
    uint8_t red;                // his claw, once Leon hangs on it
    int t, cut;
    int32_t ex, ez, lx, ly, lz;
    int16_t ldir;
    SutPiece piece[SUT_PIECES];
} SuperTyrant;

extern SuperTyrant sut;
extern const EnemyKind sut_kind;

void sut_part(const Enemy *e, int part, GmMtx *out);
void sut_draw(const EnemyType *t, const Enemy *e);

static inline int sut_outside(const Enemy *e) { return is_super_tyrant(e) && e->state == SUT_ENTER; }
