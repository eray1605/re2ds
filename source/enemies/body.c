// re2ds - how much room an enemy takes: its cylinders, for the others, Leon and the walls.
#include <math.h>
#include <nds.h>
#include <stdint.h>
#include <stdlib.h>

#include "body.h"
#include "aim.h"
#include "alligator.h"
#include "embryo.h"
#include "enemy.h"
#include "game.h"
#include "kinds.h"
#include "move.h"
#include "pose.h"
#include "state.h"
#include "surface.h"

// alive, on the floor and to be met
int body_there(const Enemy *e) { return e->state < ST_DYING && !off_floor(e) && !e->airborne && !e->hidden; }

int bodies(const Enemy *e, const Body **list)
{
    *list = NULL;
    return kind_of(e)->bodies ? kind_of(e)->bodies(e, list) : 0;
}

void body_at(const Enemy *e, const Body *b, int32_t *x, int32_t *z)
{
    int32_t y;
    *x = e->x + ((b->ahead * cosLerp(e->dir) + b->side * sinLerp(e->dir)) >> 12);
    *z = e->z - ((b->ahead * sinLerp(e->dir) - b->side * cosLerp(e->dir)) >> 12);
    if (off_floor(e)) { // a licker's on its wall
        int32_t v[3];
        surface_vec(e, b->ahead, 0, 0, v);
        *x = e->x + v[0];
        *z = e->z + v[2];
    }
    if (b->part >= 0 && e->pose_valid)
        bone_point(e, b->part, NULL, x, &y, z);
}

// The cylinders the enemies keep each other away with (obj+0x84.., per type from its init): the
// ones Leon meets (bodies) and those of the rest. A radius of 0 (dogs) still keeps the others'.
int step_bodies(const Enemy *e, const Body **list)
{
    int n = bodies(e, list);
    if (n || !kind_of(e)->step_bodies || !body_there(e))
        return n;
    return kind_of(e)->step_bodies(e, list);
}

// All that go through the list of the others (FUN_800330d8, or their own loop over
// FUN_800328d4: lickers, the G adult). Not the alligator (status 4), the G adult's embryos, the
// last form, the train.
int pushed_by_others(const Enemy *e) { return !(e->script_flags & (CHAR_NO_BODY | CHAR_STAYS)) && !kind_of(e)->unmoved; }

// its radius for the walls, 0 = the old test alone (game_blocked)
int wall_radius(const Enemy *e)
{
    if (is_zombie(e))
        return on_ground(e) ? 200 : 500;
    return e->airborne || e->mo_air || off_floor(e) ? 0 : kind_of(e)->wall;
}

void push_out(Enemy *e, const EnemyTarget *p)
{
    const Body *b;
    int n = bodies(e, &b);
    if (is_alligator(e)) {
        alligator_push(e, p);
        return;
    }
    if (is_train(e) || e->g1_kill || e->gb_kill || e->gb_throw || abs(e->y - p->y) > 3000 ||
        embryo_safe(e))
        return;
    for (; n > 0; n--, b++) {
        int32_t x, z;
        body_at(e, b, &x, &z);
        float dx = (float)(x - p->x), dz = (float)(z - p->z), dist = sqrtf(dx * dx + dz * dz);
        float over = b->radius + LEON_RADIUS - dist;
        if (over <= 0)
            continue;
        int32_t mx = (int32_t)(dx * over / (dist + 1)), mz = (int32_t)(dz * over / (dist + 1));
        if (off_floor(e)) { // a licker keeps to its wall: Leon gives way
            game_player_shove(-mx, -mz);
            continue;
        }
        if (!game_blocked(e->x, e->z, e->x + mx, e->z, e->floor_y))
            e->x += mx;
        if (!game_blocked(e->x, e->z, e->x, e->z + mz, e->floor_y))
            e->z += mz;
    }
}
