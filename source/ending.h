// re2ds - the ending (COMMON/BIN/ENDING.BIN): the last movie, the picture
// and the results (rank, clear time, saves), then back to the title.
#pragma once

#include <stdint.h>

typedef struct {
    uint32_t frames;            // play time in 1/60 s
    unsigned saves;             // typewriter saves of this game
    unsigned sprays;            // first aid sprays used
    int claire, scenario_b;     // flags 1:0 and 1:1
    int special_weapon;         // flag 1:8: a special weapon was used (50 points less)
    int easy;                   // flag 1:5: no rewards
    int owned;                  // REWARD_* carried or in the item box already
    int rounds;                 // scenarios B finished before this one (0x800cc77e)
    int had_survivor, had_tofu; // flags 0x1d:0x13 and 0x1d:0x14: earned in an earlier round
    int hint;                   // Brad's special key missed in A and in B (0x1d:0x12, 8:0x9c)
} EndingStats;

// The special weapons for the next game, endless
enum { REWARD_SMG = 1, REWARD_ROCKET = 2, REWARD_GATLING = 4 };
int ending_rewards(const EndingStats *st); // the ones this game earns (without the owned ones)

// The pictures after a scenario B: a new extra mode, how to come to Brad's special key
enum { GIFT_SURVIVOR = 1, GIFT_TOFU = 2, GIFT_HINT = 4 };
int ending_gifts(const EndingStats *st);

// Runs the whole ending on the game's (lower) screen; work is a 256 x 192 buffer.
void ending_run(const EndingStats *st, uint8_t *work);
void ending_gift(int gift, uint8_t *work); // one GIFT_* picture, black before and after it
void ending_survivor(uint8_t *work);       // the end of an extra mode instead: two texts

// The rank the PS1 gives (0 = A .. 4 = E) and the parts of its score (for the docs / tests)
int ending_rank(const EndingStats *st, int *time_points, int *save_points, int *spray_points);
