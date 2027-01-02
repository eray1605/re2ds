// re2ds - zombies (types 0x10-0x1f; docs/enemy-zombie.md).
#pragma once

#include <stdint.h>

#include "enemy.h"
#include "state.h"

// Zombie behaviour after the PS1 code (zombie overlay of CDEMD0.EMS, linked at
// 0x80100000; docs/enemy-zombie.md). States as in obj+5; only the ones
// that need no attacks yet. One game tick here is one PS1 frame.
#define ST_LURK 0               // stands, shuffles now and then (0x801011fc / 0x8010135c)
#define ST_CHASE 1              // shuffles toward Leon (0x8010167c / 0x801019d0)
#define ST_LUNGE 2              // arms up, faster at Leon (0x80101f0c / 0x80102218)
#define ST_GRAB 3               // grabs and bites (0x8010259c / 0x801025a4)
#define ST_LYING 7              // lies until EF_HOLD goes, then gets up (0x801036b4)
#define ST_RECOIL 10            // reels back from a hit (0x80105b00)
#define ST_EAT 8                // eats (variant 8, or Leon's body)
#define ST_DOWN 5               // knocked down by shots, gets up again

#define A_STAND 0x00
#define A_GET_UP 0x08           // 0x09 from the other lying pose
#define A_EAT 0x12
#define A_SCRIPT_EAT 0x15       // eats (routine 8 mode 3), gets up from the body (state 8 sub 3)
#define EAT_HOLD 1              // state 8 sub states (0x80103ab0, see eat())
#define EAT_RISE 3
#define EAT_LEON 6
#define A_LIE 0x17              // 0x16 = the other lying pose
#define A_GRAB 0x0B             // grab; + 1 bite (loops), + 2 pushed away

#define P_DIE_FRONT 0x0D

#define A_FALL 0x01             // + 0 / 1: falls forward / backward (death, knockdown)
#define A_RECOIL 0x04           // reels back (hit from the front); 0x03 forward (from behind)

// Crawlers: zombies on their arms (obj+0x10e & 1). The kind table 0x8010c678
// sends every odd spawn variant to the crawler routine 0x80101178 (rooms 11A,
// 204, 20B, 603), and the shotgun tears zombies into one (0x8010663c).
#define A_CRAWL 0x05            // crawls (0x80102f58)

#define CR_GRAB_DISTANCE 1300   // 0x514

#define ST_CRAWL 11             // obj+5 0 of the crawler routine
#define ST_SPLIT 13             // torn apart by the shotgun, then a crawler
#define ST_CR_LIE 14            // obj+5 2: lies still until Leon comes near
#define ST_SMG 15               // twitches under continuous fire (0x80107e30)
#define ST_TURN 16              // turns round to a noise behind it (state 12, 0x80104548 / 0x80104680)
#define ST_DIVE 17              // throws itself at Leon's legs (state 11, 0x801042d8)
#define ST_HEADLESS 18          // walks on without its head, then falls (0x80109204 sub 3 / 0x80108b2c sub 5)
#define ST_VOMIT 19             // Leon out of reach on another level: vomits (state 14, 0x80104cb4)
#define ST_RATTLE 4             // (below 20: those are the dead) at a wall the room script names: rattles the gate (state 10, 0x801040b8)
#define ST_KNOCKED 6            // run into by one that Leon pushed away (state 9, 0x80103d84)
#define ST_HANG 9               // holds the room's animation 0 until the script calls it (state 15, 0x80104d94)
#define ARM_9 0x20              // obj+0x21a: the arm of parts 9-11 is off, so it does not reach to its side
#define ARM_12 0x40             // ... of parts 12-14

#define SND_STOMP 2             // its head under Leon's foot
#define SND_THUD 4              // the upper body hits the floor
#define SND_TEAR 9

// Enemy sounds (bank 3, sound/enemNN.bin), + 16 for the room's second voice
#define SND_BITE 3

#define BODY_STILL 7

extern const uint8_t hp_table[16];
extern const EnemyKind zombie_kind;

void enter_state(Enemy *e, int state);
void zombie_renew(Enemy *e);
void zombie_start(Enemy *e);
int arms_reach(const Enemy *e, const EnemyTarget *p);
void topple(Enemy *e, int back, int key);
void knock_others(Enemy *e, int i);
void lying(Enemy *e);
void start_script_mode(Enemy *e);
void script_mode(Enemy *e, int i);
void zombie_spawn(Enemy *e);
void body_start(Enemy *e);
void body_tick(Enemy *e); // a dead zombie twitching (routine 7)
void fallen(Enemy *e, int i);
