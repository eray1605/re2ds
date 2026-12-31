// re2ds - what lies behind the dead: three splashes of blood and the writing
// YOU DIED (DIEDEMO.BIN 0x80191490, 0x801914EC). See died.c.
#pragma once

#include <stdint.h>

// the texture of 256 x 256 texels the pictures go to (tools/die2ds.py), 0 if the file is missing
int died_load(const char *path, int texture);
void died_free(void);             // the sound, which died_load has loaded too
void died_start(int blood);       // from now on; blood: his killer is named
void died_tick(void);             // one game tick
void died_draw(void);             // behind everything else of the frame

// main.c
void game_texture_write(void *dst, const uint8_t *src, int bytes);
