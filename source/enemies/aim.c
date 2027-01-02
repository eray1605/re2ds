// re2ds - whom Leon aims at.
#include <nds.h>
#include <stdint.h>

#include "aim.h"
#include "enemy.h"
#include "game.h"
#include "grab.h"
#include "kinds.h"
#include "move.h"
#include "pose.h"
#include "state.h"
#include "surface.h"
#include "train.h"
#include "zombie.h"

int enemy_grabbing(void) { return grab.enemy >= 0; }

int alive(const Enemy *e)
{
    if (is_spider(e) && e->state == ST_DEAD)
        return present(e) && e->sp_corpse == 1 && e->hp >= 0; // its body can be shot open
    if (!present(e) || e->state >= ST_DYING || is_person(e) || e->hidden)
        return 0;
    return !kind_of(e)->spared || !kind_of(e)->spared(e);
}

// A zombie on the ground (status obj+0x10e bit 0x2000: set when it is
// knocked down or spawns lying, cleared when it gets up) is a target only
// if no standing one is in sight.
int on_ground(const Enemy *e)
{
    if (is_spider(e)) // status 0x4000000 alone
        return is_spiderling(e) ? !e->airborne : e->state == ST_DEAD;
    return is_zombie(e) && (e->state == ST_DOWN || e->state == ST_LYING || is_crawler(e));
}

// Nearest living enemy Leon can see within range (0 = any), for the
// auto-aim when he raises a weapon (FUN_8003ed74): standing ones first, those
// on the ground only if there is none. -1 if none.
int enemy_aim_target(int32_t x, int32_t y, int32_t z, int range, int32_t *tx, int32_t *tz)
{
    int best = -1, low = -1;
    int64_t best_d = 0, low_d = 0;
    for (int i = 0; i < MAX_ENEMIES; i++) {
        const Enemy *e = &enemies[i];
        if (!alive(e))
            continue;
        int32_t fx = is_last(e) ? e->x + GM_FRONT : e->x; // as big as the carriage: its front counts
        int64_t dx = fx - x, dz = e->z - z, d = dx * dx + dz * dz;
        if (range && d > (int64_t)range * range)
            continue;
        if (game_sight_blocked(x, y + EYE_PLAYER, z, fx, e->y + EYE_ENEMY, e->z))
            continue;
        if (on_ground(e)) {
            if (low < 0 || d < low_d) {
                low = i;
                low_d = d;
            }
        } else if (best < 0 || d < best_d) {
            best = i;
            best_d = d;
        }
    }
    if (best < 0)
        best = low;
    if (best >= 0) {
        *tx = enemies[best].x;
        *tz = enemies[best].z;
    }
    return best;
}

// The control TYPE C's left shoulder button (FUN_800425a8): from the target on through the objects
// and round, the last one before it that lives, stands within +-0x400 of his facing and is in
// sight; there may be only the target itself. -1 if none.
int enemy_aim_change(int from, int32_t x, int32_t y, int32_t z, int16_t dir, int32_t *tx, int32_t *tz)
{
    int found = -1, start = from < 0 ? MAX_ENEMIES - 1 : from;
    for (int k = 1; k <= MAX_ENEMIES; k++) {
        int i = (start + k) % MAX_ENEMIES;
        const Enemy *e = &enemies[i];
        if (!alive(e) || (i == from && found >= 0))
            continue;
        int32_t fx = is_last(e) ? e->x + GM_FRONT : e->x;
        if (((0x400 + angle_re2(fx - x, e->z - z) - (dir >> 3)) & 0xFFF) >= 0x800 ||
            game_sight_blocked(x, y + EYE_PLAYER, z, fx, e->y + EYE_ENEMY, e->z))
            continue;
        found = i;
        *tx = e->x;
        *tz = e->z;
    }
    return found;
}

// Leon's head (FUN_8003a9e8, every 45 ticks): of the objects not held by
// a script (status 0xc000), the nearest standing one within range whose
// position is within +-cone of his facing and in sight from his head; else
// the nearest lying one (status 0x2000) at any distance. He looks at the
// part obj+0x1c1 of it: the head (part 8) of people, zombies and lickers,
// here the root of the others.
static int look_bone(const Enemy *e)
{
    int bone = is_zombie(e) || is_person(e) || is_licker(e) ? 8 : 0;
    return bone < types[e->type].model.header->num_bones ? bone : 0;
}

int enemy_look_point(int slot, int32_t *x, int32_t *y, int32_t *z)
{
    if (slot < 0 || slot >= MAX_ENEMIES)
        return 0;
    Enemy *e = &enemies[slot];
    if (!present(e) || e->hidden)
        return 0;
    if (off_floor(e)) {
        *x = e->x;
        *y = body_y(e, 900);
        *z = e->z;
        return 1;
    }
    if (!e->pose_valid)
        update_pose(e);
    arm_bone(e, look_bone(e), x, y, z);
    return 1;
}

int enemy_look_target(int32_t x, int32_t y, int32_t z, int16_t dir, int range, int cone)
{
    int best = -1, lying = -1;
    int64_t best_d = (int64_t)range * range, lying_d = INT64_MAX;
    for (int i = 0; i < MAX_ENEMIES; i++) {
        const Enemy *e = &enemies[i];
        if (!present(e) || e->hidden || is_tentacle(e) || (e->flags & 0x4000))
            continue;
        int64_t dx = e->x - x, dz = e->z - z, d = dx * dx + dz * dz;
        int down = e->state >= ST_DYING || on_ground(e);
        if (d >= (down ? lying_d : best_d))
            continue;
        if (((cone + angle_re2((int32_t)dx, (int32_t)dz) - (dir >> 3)) & 0xFFF) >= 2 * cone)
            continue; // FUN_80014fb4
        int32_t hx, hy, hz;
        if (!enemy_look_point(i, &hx, &hy, &hz) || game_sight_blocked(x, y, z, hx, hy, hz))
            continue;
        if (down) {
            lying = i;
            lying_d = d;
        } else {
            best = i;
            best_d = d;
        }
    }
    return best >= 0 ? best : lying;
}
