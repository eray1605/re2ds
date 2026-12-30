// re2ds - the options menu (the PS1's COMMON/BIN/CONFIG.BIN) on the lower screen
#pragma once

// Runs until it is left, calling frame_fn once per DS frame (it waits for the vblank and keeps the
// music going). Changes settings (save.h), applies and keeps them.
// Returns 1 if RESET THE GAME? was answered YES.
int options_run(void (*frame_fn)(void));
void options_apply(void);   // settings to the sound and the music
