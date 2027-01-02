// re2ds - the enemies' sounds.
#pragma once

#include <stdint.h>

#include "state.h"

#define SND_MOAN 10             // 10..13
#define MOAN_PAUSE 150          // frames between moans (obj+0x239)

typedef struct { int16_t anim, key; } KeyMark; // the key key_sounds was at (anim -1: none)

extern uint8_t voice_first, voice_second;   // PS1 0x800d0818 / 0x800d0819

uint32_t key_sounds(Enemy *e, KeyMark *m, const uint8_t (*list)[3], int count);
void voices_reset(void);
void sound_at(const Enemy *e, int sound);
void moan(Enemy *e, int sound);
