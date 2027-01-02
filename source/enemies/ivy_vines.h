// re2ds - the vines on Ivy's body, and those on their own.
#pragma once

#include <stdint.h>

#include "enemy.h"
#include "state.h"

// The vines on an Ivy's body (type 0x2f, variants 1-8 on the PS1: objects of her own; here
// they take no slot, the room scripts count on those). vines_tick
#define MAX_VINES 8             // two Ivys with four
typedef struct {
    Enemy body;                 // place, pose, animation; body.active: in use
    uint8_t owner;              // her slot (obj+0x1b4)
    uint8_t part;               // the part of hers it grows from (obj+0x10e - 1)
    uint8_t mask;               // its side: 1 or 2 (obj+0x219)
    uint8_t num;                // 0-3 (obj+0x218)
    uint8_t lasher;             // lashes on when she lies dead (obj+0x223)
    uint8_t routine, mode, step, sub; // obj+4..7
    uint8_t cut;                // she burnt: it does not lash on (obj+0x22a)
    uint8_t lashes;             // ... so many times (obj+0x22f)
    uint8_t swung;              // ticks it swung up (obj+0x16a)
    uint8_t ended;              // the lash's animation is through (obj+0x16b)
    uint8_t blend;              // ticks left of the change of pose (obj+0x14e)
    int16_t yaw, base;          // turned from her facing, its rest (obj+0x220 / 0x224), RE2 units
    int16_t bend;               // about z (obj+0x226)
    int16_t count;              // obj+0x158
    int16_t aim;                // obj+0x15a
    int16_t scale;              // obj+0x176, 4096 = whole
    int16_t vx, vy, vz;         // burst off: its flight
} IvyVine;

extern IvyVine ivy_vines[MAX_VINES];

void ivy_vines_gone(int slot);
void ivy_vines_make(const Enemy *e);
void ivy_command(Enemy *e, int cmd, int mask);
void ivy_death_command(Enemy *e);
void ivy_vines_choice(Enemy *e, const EnemyTarget *p, uint32_t d);
void ivy_vines_reset(void);
void ivy_vines_tick(const EnemyTarget *p);
void room_vine_tick(Enemy *e, const EnemyTarget *p, uint32_t d);
void ivy_vines_draw(int slot, int poly_id, int reserve_vertices, int reserve_polygons);
