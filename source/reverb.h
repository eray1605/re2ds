// re2ds - the PS1 sound chip's reverb (see reverb.c): the music's in every
// room, the effects' in the rooms that ask for it.
#pragma once

#include <stdint.h>

#define REVERB_CH_LEFT 11       // the DS channels its two sides play on
#define REVERB_CH_RIGHT 12
#define REVERB_RATE 11024       // Hz it is worked out at (half the SPU's)

// A sound that feeds it: the same sample its DS channel plays, or a smaller
// copy of it. The caller keeps the place in it (pos, frac) between blocks.
typedef struct {
    const int8_t *data;
    uint32_t size, loop;        // samples; loop start or REVERB_ONCE
    uint32_t pos, frac;         // the next sample, 16 bits of fraction
    uint32_t step;              // samples per block sample, 16.16 (reverb_step)
    uint16_t left, right;       // what the DS channel gives each side: volume (0..2047) x pan (0..128)
                                // / 128
    uint8_t wide;               // 16-bit samples
} ReverbSend;
#define REVERB_ONCE 0xFFFFFFFFu
#define REVERB_DONE 0xFFFFFFFFu // pos of a sound that has played out

static inline uint32_t reverb_step(uint32_t hz) { return (uint32_t)(((uint64_t)hz << 16) / REVERB_RATE); }

// One block, up to now's place in time: 60 times a second (the music's
// thread). The first `heard` of the sounds have no DS channel: they are heard
// from here, too. mono: both sides from the middle.
void reverb_frame(ReverbSend *const *sends, int count, int heard, int mono);
uint32_t reverb_late(void);     // times it came too late to be heard in time
