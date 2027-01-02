// re2ds - the last Birkin in the train: his body.
#pragma once

#include <nds.h>
#include <stdint.h>

#include "kinds.h"
#include "state.h"

#define GM_HEAD 2               // the part its head is drawn with, the tentacles hang on
#define GM_MOUTH 4
#define GM_FRONT 3500           // its face, ahead of its place
#define GM_SKIN_SLOT 16         // tools/em2ds.py SKIN_SLOT
#define SKIN_MATRICES 14
#define SKIN_BONES 16

typedef struct {
    uint8_t flags, window, points; // GMF_*; the hits' window (0x221) and sum (0x222)
    uint8_t quake, pause;       // 0x225 frames the picture shakes; 0x229 until the head snaps again
    uint8_t busy;               // 0x228 bits 4-7: a tentacle is striking
    uint8_t a, b;               // 0x16a / 0x16b
    int16_t t1, t2;             // 0x158 / 0x15a
    uint8_t head, hsub, hb;     // 0x218 / 0x219 / 0x21b
    int8_t hc;                  // 0x220
    int16_t ht, hv;             // 0x21c / 0x21e
    int16_t w[4];               // the shapes' weights (4096 = 1)
    int16_t box;                // 0xb4: the mouth's cylinder, ahead of its place
    int16_t start_y;            // 0x80105904
    int16_t speed;              // 0x144 this tick
    int16_t look;               // part 1's turn toward Leon (RE2 units)
    uint8_t looks;              // obj+0x1c0 bit 0 is clear
    uint8_t hit;                // Leon was hit in this tick already
    uint8_t shaking;            // it has set 1:0x1c / 1:0x1d
    int16_t victim;             // Leon in its mouth: his move's key + 1
    int16_t vx, vz;             // ... where he is
    int16_t shown[4];           // the weights the mesh in memory has
    uint8_t shown_ok;
} TrainBody;

typedef struct {
    uint8_t cmd, sub, mode;     // obj+5 / 6; obj+0x219: 0 at the head, 1 free, 2 near it
    uint8_t a, b;
    int16_t t1, t2;
    int16_t roll, yaw, tilt;    // obj+0x74 / 76 / 78 (RE2 units)
    int16_t sc[4], sy, sz;      // the parts' x scale, part 0's y and z
    int16_t anchor, len;        // 0x21a / 0x21c
    uint8_t own;                // 0x220 bit 0: parts 1-3 keep their scale
    uint8_t across;             // part 0 flag 0x2000: scaled along the room's axes
    uint8_t touch;              // its outer half touches Leon (0x220 bits 1 / 2)
    uint8_t quake;              // 0x222
    uint8_t dark;               // of 128
} Tentacle;

extern TrainBody gm;
extern Tentacle gt[4];
extern const EnemyKind gm_kind;

void gm_find_eyes(const EnemyType *t);
void gm_word(Enemy *e, int anim, int key, int blend);
int gm_play(Enemy *e, int weight);
void gm_draw(const EnemyType *t, const Enemy *e);

static inline Enemy *gm_body(void) { return enemies[0].active && is_last(&enemies[0]) ? &enemies[0] : NULL; }
