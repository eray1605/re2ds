// re2ds - cockroaches.
#pragma once

#include <stdint.h>

#include "state.h"

#define RO_IDLE 10              // mode 0 (0x8010051c)
#define RO_CRAWL 11             // mode 1 (0x80100608)
#define RO_JUMP 12              // mode 2
#define RO_CLING 13             // mode 3 (0x80100e58)
#define RO_FALL 14              // mode 4 (0x8010105c)
#define RO_PIPE_Z (-0x6270)
#define RO_PIPE_Y (-0x708)
#define RO_PIPE_R 0x708
#define RO_WINGS (1 << 2 | 1 << 3) // parts 2 and 3: only seen in the air and on a dead one

typedef struct {
    uint32_t taken;             // places in use (0x80101d14)
    uint16_t count;             // ticks of all on him together while more than two are (0x80101d20)
    uint8_t on;                 // how many cling to him (0x80101d18)
    uint8_t killed;             // they have killed him: all go for him and stay (0x80101d1c)
    uint8_t holds;              // he is held, plays set 2: move and key
    uint8_t move, key;
} RoachSwarm;

extern const int16_t roach_place[32][7];
extern RoachSwarm roach;
extern const EnemyKind roach_kind;
