// re2ds - background music: plays the PS1 SEQ sequences of music/*.bin
// (tools/bgm2ds.py) on the DS sound channels, one note per channel.
#pragma once

#include <stdint.h>

void music_stop(void);
void music_frame(void);             // every DS frame (60 Hz)
int music_playing(void);
// Room music like the PS1 (FUN_80055ed8): the BGM table entry of the room
// picks MAINxx and SUB_xx; the same music keeps playing across rooms.
void music_room(int stage, int room);
void music_room_files(int stage, int room); // its files already, ahead of the room's (main.c, load_room)
void music_pair(int main, int sub);   // a MAIN / SUB pair as in the table (0xFF none)
void music_table_set(int stage, int room, int main, int sub); // sce_bgmtbl_set
void music_table_reset(int which);               // new game: its table, 0 Leon A, 1 Claire A, 2 Leon B, 3 Claire B, 4 the extra modes
int music_table_get(uint8_t *out, int max);      // the room pairs for a save; bytes
void music_table_put(const uint8_t *in, int max);   // from a save
void music_control(int id, int op, int type, int volume, int pan); // sce_bgm_control
void music_scale(int percent); // scd_op_80: the music at a percentage of its volume
void music_duck(int on);      // quieter while a voice clip plays
void music_settings(int percent, int one_channel); // the options menu: volume 0-100, mono
int music_volume(void);       // ... the movies' sound follows it (0x800cf1c6)
int music_yield(void);
int music_lend(int frames); // a music channel free for an effect for so many frames, -1 none        // no DS channel left for an effect: the quietest note stops (1 if one did)
// The effects' reverb (sound.c, reverb.c): the sample on DS channel ch, volume 0-127; bank NULL: none
void music_reverb_effect(int ch, const void *bank, const void *data, uint32_t samples, int sixteen, int rate, int volume, int pan);
void music_reverb_forget(const void *bank);
