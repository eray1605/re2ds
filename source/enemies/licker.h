// re2ds - lickers.
#pragma once

#include "state.h"

#define LICK_SCRIPT 16          // licker set by a room script: waits for member 0x17 (states 16-18, 22)
                                // (often parked outside the room, e.g. 1020, 1060, 11D0)
#define LICK_POOL 112
#define LICK_IDLE 0             // listens (state 0, 0x801017c8)
#define LICK_TURN 2             // turns to the sound (0x801019a4)
#define LICK_DECIDE 1           // picks the next by distance, direction and his health (state 15, 0x80104808)
#define LICK_HEAR 3             // raises its head and listens (state 14, 0x8010281c)
#define LICK_REST 4             // lies down again (0x80101c08)
#define LICK_BACK 5             // crawls away from him backwards (state 6, 0x80101efc)
#define LICK_CRAWL 6            // crawls at him (state 19, 0x8010291c)
#define LICK_RUN 7              // rushes at him (state 20, 0x80102a2c)
#define LICK_PROWL 8            // goes to where it heard him (state 12, 0x8010263c)
#define LICK_CLAW 9             // (state 8, 0x801020bc)
#define LICK_TONGUE 10          // (state 9, 0x801023c4)
#define LICK_JUMP 11            // (state 10, 0x80103cec)
#define LICK_HURT 12            // flinches, pushed back (0x8010574c)
#define LICK_WALL 13            // crawls along the walls (state 7, 0x801039a4)
#define LICK_DOWN 14            // climbs down the wall and steps off (state 13, 0x801044b0)
#define LICK_HANG 17            // on the ceiling until it drops (states 11 / 16 / 17 / 23)
#define LICK_FALL 18            // shot off a wall or the ceiling (hit routine 2, 0x801059a8)
#define LICK_CLIMB 19           // up a wall to the ceiling, then over to him (states 1 / 21)
#define LICK_CLAW_DAMAGE 25     // x1.5: 37 HP
#define LICK_TONGUE_DAMAGE 15   // x1.5: 22 HP

extern const EnemyKind licker_kind;
