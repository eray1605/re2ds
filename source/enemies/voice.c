// re2ds - the enemies' sounds.
#include <nds.h>
#include <stdint.h>

#include "voice.h"
#include "enemy.h"
#include "game.h"
#include "state.h"

uint8_t voice_first, voice_second; // PS1 0x800d0818 / 0x800d0819

// The keys of a move with a sound of their own (flag 0x8000000, the number above it, FUN_800159c8):
// plays those passed since the last call, *m is where that was. The sounds played, a bit each.
uint32_t key_sounds(Enemy *e, KeyMark *m, const uint8_t (*list)[3], int count)
{
    uint32_t played = 0;
    int anim = e->anim_set ? -1 : e->anim - types[e->type].set_start[SET_GAIT], from = anim == m->anim ? m->key : -1;
    for (int k = 0; k < count && anim >= 0; k++) {
        int key = list[k][1];
        if (list[k][0] != anim || !(e->key >= from ? key > from && key <= e->key : key > from || key <= e->key))
            continue;
        sound_at(e, list[k][2]);
        played |= 1u << list[k][2];
    }
    m->anim = (int16_t)anim;
    m->key = e->key;
    return played;
}

// The room's enemy sound set (FUN_8004f1d0): the first pair of voice kinds in
// pairs (u8 count, then (first, second) per set) that matches the room's;
// enemies of the pair's second kind use sound + 16. -1 if none.
int enemy_sound_set(const uint8_t *pairs)
{
    if (!pairs || !voice_first)
        return -1;
    for (int i = 0; i < pairs[0]; i++) {
        int a = pairs[1 + 2 * i], b = pairs[2 + 2 * i];
        int fits = a == voice_first && (!voice_second || voice_second == b);
        int swapped = !fits && b == voice_first && (!voice_second || voice_second == a);
        if (!fits && !swapped)
            continue;
        for (int k = 0; k < MAX_ENEMIES; k++) {
            Enemy *e = &enemies[k];
            e->voice_ofs = (e->voice == voice_first && swapped) ||
                           (e->voice == voice_second && voice_second && !swapped) ? 16 : 0;
        }
        return i;
    }
    return -1;
}

void voices_reset(void) { voice_first = voice_second = 0; }

void sound_at(const Enemy *e, int sound)
{
    game_enemy_sound(sound + e->voice_ofs, e->x, e->z);
}

void moan(Enemy *e, int sound)
{
    if (e->moan_pause)
        return;
    sound_at(e, sound);
    e->moan_pause = MOAN_PAUSE;
}
