// re2ds - Ivy, the plants.
#pragma once

#include "enemy.h"
#include "state.h"

#define IV_WAIT 10              // mode 0 (0x801007e4)
#define IV_WALK 11              // mode 1 (0x801009d8)
#define IV_TURN 12              // mode 2 (0x80101188): her back becomes her front
#define IV_AWAY 13              // mode 3 (0x80101464): stuck, turns off
#define IV_SWIPE 14             // mode 4 (0x80101590)
#define IV_SPIT 15              // mode 5 (0x801019b4)
#define IV_KILL 16              // mode 6 (0x80101d18): a Leon with 0 HP loses his head
#define IV_PLANTED 17           // mode 11 (0x80102f64, steps 0x801056c0): variant 7 among the plants
#define IV_GRAB 18              // mode 10 (0x80102958): holds him and spits in his face
#define IV_OPEN 19              // mode 7 (0x80102348): the petals open for good
#define IV_SWAY 10              // the room's vines (0x2f)
#define IV_BURN 11              // ... routine 3 state 10 (0x80101a54): burns away
#define IV_SWIPE_DAMAGE 15      // obj+0x21d of mode 4 (0x8010161c), its hit test 0x80104a90 (x1.5 on Leon)
#define IV_NECK_BONE 9          // follows Leon (obj+0x1c1)
#define IV_MOUTH_BONE 11        // the spit's part (obj+0x198 + 0x7ac = part 11's matrix)
#define IV_BITE_DAMAGE 20       // the grab's bite (0x80102d6c: FUN_8003cf38(20))
#define IV_SET_PLAYER 2         // Leon held: 0, 1, 2 with Ivy's 8, 9, 10; 3, 4 let go

extern const EnemyKind ivy_kind;
extern const EnemyKind vine_kind;

int vine_hit(Enemy *e, const EnemyTarget *p, int damage);
void ivy_petal_pose(Enemy *e);
