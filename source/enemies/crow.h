// re2ds - crows.
#pragma once

#include "kinds.h"
#include "state.h"

#define CROW_PERCH 0            // sits, wakes when Leon comes near (0x8010d6c0 / 0x8010d7a0)
#define CROW_WAKE 1             // up to 7 ticks (0x8010db9c)
#define CROW_TAKEOFF 2          // (0x8010dc34)
#define CROW_OUT 3              // status 0x40: out through the wall (0x8010dec4)
#define CROW_FLY 4              // flies about (0x8010e0ac / 0x8010e1b0)
#define CROW_CLIMB 5            // (0x8010e2f0 / 0x8010e39c)
#define CROW_SINK 6             // (0x8010e490 / 0x8010e53c)
#define CROW_LAND 7             // (0x8010e630)
#define CROW_SHARP 8            // turns sharply (0x8010e964)
#define CROW_LOOK 9             // on the floor, turns to where it wants to go (0x8010eabc)
#define CROW_WALL 10            // flew into a wall: falls, then up again (0x8010eb80)
#define CROW_STOOP 11           // slowly at him (0x8010ed30 / 0x8010ed98)
#define CROW_BUMP 12            // flew into him, both hurt (0x8010efb0)
#define CROW_DIVE 13            // dives at his head (0x8010f1d0 / 0x8010f244)
#define CROW_ON 14              // at his head, pecks (0x8010f460 / 0x8010f480)
// status 0x4000: routine 4 (0x801104a8, table 0x80111a00) by variant, waiting for the room
// script's member 0x17 (room 109)
#define CROW_HELD 15            // 0 (0x80110520): sits until bit 0, then takes off (state 1)
#define CROW_INTRO 16           // 1 (0x80110608): on bit 1 a fixed flight over the room
#define CROW_BURST 17           // 2 (0x801107c4): unseen until bit 2, then bursts in
#define CROW_LIE 18             // 3 (0x80110958): lies twitching in its blood, shots pass it
#define CROW_OVER 250           // it lies this high above the floor

// what it does on its perch (0x8010d7a0): now and then one of its small moves
enum { WAIT = 7, PLAY, BACK, CALL, PEER, PEERED, HOP, HOPPED };

extern const EnemyKind crow_kind;

void crow_foot(Enemy *e, int keep);

// in the air: Leon passes under it
static inline int crow_up(const Enemy *e) { return is_crow(e) && e->floor_y - e->y > 2 * CROW_OVER; }
static inline int crow_hops(const Enemy *e) { return e->state == CROW_PERCH && (e->sub == HOP || e->sub == HOPPED); }
