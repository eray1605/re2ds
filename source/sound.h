// re2ds - sound banks converted from PS1 VABs (see formats.h, SoundBankHeader).
#pragma once

#include "formats.h"

void sound_init(void);
// Loads a bank; returns NULL if the file is missing.
void *sound_bank_load(const char *path);
void sound_bank_free(void *bank);
int sound_bank_plays(const void *bank); // a sound of it has not ended yet
// Plays the sample whose key range contains note; returns the DS channel or -1. volume: what the
// distance leaves of 127, times the tone's own. note + SOUND_HIGHER: a semitone higher.
// SOUND_ECHO: in the room's reverb whatever its tone says (the steps, FUN_8005797c).
#define SOUND_HIGHER 0x100
#define SOUND_ECHO 0x200
int sound_play(const void *bank, int note, int volume, int pan);
int sound_play_flat(const void *bank, int note); // heard the same everywhere, only the tone's volume
void sound_room(const void *room_bank); // a new room's: do its effects have reverb?
// Length in DS frames (60 Hz) of the sample for note, 0 if none.
int sound_frames(const void *bank, int note);
void sound_settings(int percent, int one_channel); // the options menu: the effects' volume 0-100, mono
// a DS channel of the effects' (13-15; voice: 15, for a voice clip or a movie)
int sound_channel(int voice);

// Voice clips of cutscenes (xa_on; tools/xa2ds.py: voice/s<stage>_<nn>.bin).
// One at a time; a new one stops the old.
void voice_play(int stage, int clip);  // stage 0: the common clips (xa_on 1, n)
int voice_playing(void);     // the clip has not finished yet
void voice_frame(void);      // once per DS frame: counts down, frees the clip
void voice_stop(void);
// xa_vol (scd_op_5f, 0x80053d70): the clips' volume 0-127 (0x800cd6a0); each
// room starts at 120 (FUN_8004f484), the DS's full volume.
void voice_volume(int v);
const char *voice_key(void); // the playing clip's name ("s2_13"), NULL if none
uint32_t voice_ms(void);     // how far into it
