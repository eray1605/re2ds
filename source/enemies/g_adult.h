// re2ds - the G adult.
#pragma once

#include "state.h"

// ---------------------------------------------------------------- G adult
// The G adult of room 303 (type 0x28, CDEMD0.EMS sector 0x7c3 at 0x80100000;
// init 0x80100504, routine 1 0x80100b0c: mode obj+0x10e - 0 its fight, 1 the
// scenes' -, states obj+5 by decisions 0x8010635c and actions 0x80106384).
// HP 600 (EASY 450). Its state 1 (0x80100d5c / 0x80100f7c) walks the zone path
// to Leon in its move 1, turning 16 (8 when slow) a frame, and decides:
//  - Leon outside +-1224 of its facing for more than 60 frames (counted while
//    outside +-1024) within 6000: state 2, its move 8, a turn about;
//  - the way 2000 ahead free, fewer than five embryos and no pause: state 6;
//  - Leon within +-824: under 3500 (no swipe pause, Leon free) state 3, under
//    2000 state 9.
// State 3 (0x80101200), move 4: turns to Leon at 8 on keys 6-29 (more than
// 4500 away or outside +-1224: back to 1, 15 frames without a swipe), keeps
// its facing + 512 on him (4 a frame, 32 on keys 54-75) and hits on keys 54-75
// when part 12 is within 800 of him or part 10 within 1000: 30 (x1.5) and a
// hurt reaction, sound 6, blood at part 12. At the end it faces 1024 further.
// State 6 (0x80101770), move 5 for 120 frames: lays an embryo (0x8001a8b0 type
// 0x27, variant 2) at part 4 at once, at frame 100 another and at 90 one more
// half the time; then 300 + rand frames without laying (half as long with
// fewer than four out), and Leon within 4000: state 3.
// State 9 (0x801030dc): backs off (move 1 backward, 10 a frame) for 130-161
// frames; then state 3 as from state 1, 2 when Leon is behind it, or 1 beyond
// 3500. States 2, 3, 6 cannot be stopped by a hit (obj+0x222).
// Hits (routine 2, 0x80103d34): the weapon's points (table 0x80106634, second byte) come
// off a count of 6 (never under 1); at 1 with Leon within +-450 of its facing
// - 574 it is 0 and it reels (0x80104220): move 2, then move 9 for 180 frames
// stumbling about, moves 11 and 3; an arm comes off, melts and grows again (0x80104600).
// Any other hit: it twitches (table 0x801063ac: move 6; acid, Spark Shot and rocket 0x80104f5c,
// move 10 after it). Dying in its turn (state 2) it lives on at 0 HP; dead: move 7, then it
// melts in moves 14 - 16 and leaves embryos (0x801052a8).
#define GA_GROW 10              // state 8
#define GA_WALK 15
#define GA_TURN 16
#define GA_SWIPE 17
#define GA_LAY 18
#define GA_BACK 19
#define GA_REEL 13
#define GA_TWITCH 12
#define GA_SAC 1                // the part that is left of it
#define GA_ARM 9                // the arm that comes off: this part and the three after it

extern const EnemyKind g_adult_kind;

void ga_effect(Enemy *e, int part, int id, int sub, int size, int jitter, int up, int dir);
