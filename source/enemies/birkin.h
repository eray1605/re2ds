// re2ds - what Birkin's forms have in common: eyes, breath, blood.
#pragma once

#include <stdint.h>

#include "shapes.h"
#include "state.h"
#include "voice.h"

typedef struct {
    Eye eye[2];
    int8_t eye_part[2], eye_page[2]; // -1: none; the page of the part whose faces are the iris
    KeyMark mark;               // the G adult's sounds
    uint8_t face_at, face_hold; // G1's face as he screams (obj+0x225 / 0x224)
    uint32_t hidden;            // parts not drawn (part flag 0x4000)
    uint32_t scaled;            // parts drawn with a scale of their own (0x400)
    uint32_t hung;              // ... and those hanging as far off as the part they are on is scaled (0x800)
    int16_t scale[29][3];
    uint32_t tinted;            // parts with colours of their own (0x80)
    uint8_t tint[29][3];
    uint8_t breath;             // obj+0x21e: counts 0-63
    uint8_t twitch, twitch_step; // the eye after a hit (obj+0x220 / 0x221)
    int16_t twitch_speed;       // ... (obj+0x222)
    uint8_t spray, spray_n;     // blood that goes right through him (obj+0x227 / 0x228)
    int16_t spray_dir;          // ... away from Leon, RE2 units (obj+0x22a)
    uint8_t burns;              // frames before the flamethrower leaves fire on him again (obj+0x22c)
    int16_t shake;              // a part trembling before the change (obj+0x15a, sign 0x16a)
    int8_t a, b;                // the scene's counts (obj+0x16a / 0x16b)
    int16_t radius;             // G2: his box, growing in the change (obj+0x9a)
    int16_t height;             // the last form: how high his pose stands as he melts (obj+0x1de), 0 = all
    int16_t body;               // all of him larger or smaller (obj+0x176), 0 = whole
    uint8_t step;               // 0x33: the change (obj+7), then breathing in or out (obj+0x22c)
    int16_t w[2];               // ... its weights (obj+0x158 / 0x15a), the breath (obj+0x22e)
    uint8_t look_mode, look, look_wait; // ... how the eye moves (obj+0x228 - 0x22a)
    uint8_t sparks;             // ... frames of the spark shot's sparks left (obj+0x219)
    struct {                    // meshes 17 / 18 in room 219: the embryo in his hand, in Ben's mouth
        uint8_t on, world;      // drawn; no longer on his hand
        int16_t rx, sx, sz;
        int32_t y;
        int32_t r[3][3];
        uint8_t step, wait, flip;
        int8_t way;
        int16_t w;
    } em[2];
} BirkinLooks;

extern BirkinLooks bk;
extern const int8_t bk_breaths[64];

void bk_reset(void);
void bk_look(int v, int u);
void bk_effect(const Enemy *e, int id, int sub, int size, int dir, int part, int x, int y, int z);
void bk_tint(int part, uint32_t first, uint32_t second);
void shape_down(Enemy *e, int part, int k, int step);
void bk_twitch(Enemy *e, int k);
void bk_spray(const Enemy *e, int part);
void bk_marks(Enemy *e, int weapon, int box);
