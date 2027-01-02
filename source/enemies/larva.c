// re2ds - the moth's larvae.
//
// The moth's larvae (type 0x3b; overlay 0x80100000). Spawn variant & 15
// picks the mode (table 0x80101418): 0 crawls at Leon and spits, 1 drops from
// the ceiling, 2 / 7 release more larvae (when the room script sets member
// 0x17, room 614), 3-6 sit on walls, 8 crawls in circles (room 613). 1 HP:
// any hit kills; it shrinks away (0x80100ebc).
#include <nds.h>
#include <stdint.h>

#include "larva.h"
#include "anim.h"
#include "enemy.h"
#include "game.h"
#include "kinds.h"
#include "move.h"
#include "pose.h"
#include "shadow.h"
#include "state.h"
#include "voice.h"

static uint8_t larva_lock = 0xFF; // one spits at a time (0x800c77f0 & 0x10)

// The poison flies (FUN_80112828): effect 0x1d of the room's ESP, palette row 1, from 1000
// ahead of its body (part 0 + (1000, 0, -100) turned by the body or, with bit 0x80, by its
// wall / ceiling rotation). Every moving part of the sub is a drop of its own (handler byte
// 0x20): sub 0 four, sub 1 three, sub 2 (the drop from the ceiling) one; speed along the throw
// and up below; each gains 10 downward a frame. Handler 32 (0x8001fa94) hurts each frame what
// it meets: FUN_80043f94(point, 800, 20) - Leon and the partner, within 800 across and inside
// the body's height, not unhittable - and the effect's poison bit poisons (0x8001fae8); sub 2
// (handler 0x38, 0x80021798) within 600. On the floor (handler 0x34) it ends in smoke. DS: one
// step a game tick, the sprite drawn by roomfx.

// World position of a part's joint from the shown pose (M = M_parent *
// T(pos) * Rx * Ry * Rz, then the enemy's turn about y like glRotateYi).

#define LV_CRAWL 10             // mode 0 (0x80100504)
#define LV_SPIT 11              // mode 0 step 1 (0x8010073c)
#define LV_DROP 12              // mode 1 (0x8010088c)
#define LV_SIT 13               // modes 3-6
#define LV_CIRCLE 14            // mode 5 (0x80100cfc)
#define LV_SPAWNER 15           // mode 2 (0x801009a8): batches at Leon, again and again
#define LV_SPAWNER5 16          // mode 4 (0x80100e20): five at its place per signal
// the spit (effect 0x2b) has no hit: its parts run effect handler 2 only, which hurts nobody

static void larva_spawn(Enemy *e)
{
    static const uint8_t modes[16] = { 0, 1, 2, 3, 3, 3, 3, 4, 5, 0, 0, 0, 0, 0, 0, 0 };
    e->hp = 1;
    e->floor_y = e->y;
    e->timer2 = (int16_t)((rnd() & 0xF) << 8);
    set_anim(e, SET_GAIT, 0, rnd() & 15);
    switch (modes[e->flags & 15]) {
    case 0: new_state(e, LV_CRAWL); break;
    case 1: new_state(e, LV_DROP); break;
    case 2: e->hidden = 1; new_state(e, LV_SPAWNER); break;
    case 4: e->hidden = 1; new_state(e, LV_SPAWNER5); break;
    case 3: new_state(e, LV_SIT); break;
    default: new_state(e, LV_CIRCLE); break;
    }
}

// one more larva (FUN_80101308): variant 0x6001 (drops from the ceiling) at
// (x, the spawner's height, z), while the room has fewer than 24 larvae (20
// with one moth, 13 with two: 0x80101424 by FUN_80019ebc's count of 0x3a)
static int larva_release(const Enemy *e, int32_t x, int32_t z)
{
    static const uint8_t limit[3] = { 24, 20, 13 };
    int larvae = 0, moths = 0, slot = -1;
    for (int k = 0; k < PARTNER_SLOT; k++) {
        const Enemy *o = &enemies[k];
        if (!o->active) {
            if (slot < 0)
                slot = k;
            continue;
        }
        int t = types[o->type].type;
        if (t == TYPE_LARVA && o->state < ST_DYING && !o->hidden)
            larvae++;
        else if (t == TYPE_MOTH && o->state < ST_DYING)
            moths++;
    }
    if (slot < 0 || larvae >= limit[moths < 2 ? moths : 2])
        return 0;
    enemy_spawn(slot, TYPE_LARVA, 0x6001, e->voice, x, e->y, z, (int16_t)(rnd() << 4));
    return 1;
}

// The spawners (invisible), waiting for the room script's member 0x17.
// Mode 2 (0x801009f8): then 269-300 ticks (10 more a tick while Leon walks,
// 15 while he runs); at 0 or with Leon dead, one time in two a batch of two
// (five one time in four) at his place. Mode 4 (0x80100e70): five at its own
// place, the member cleared. A batch (0x80100b50): one a tick within +-112 of
// the place, after some a pause of 1-2 ticks (0x8010144c).
static void larva_spawner(Enemy *e, const EnemyTarget *p)
{
    static const uint8_t pause[8] = { 0, 2, 0, 0, 0, 1, 2, 0 };
    if (e->sub == 0) { // waiting
        if (e->state == LV_SPAWNER5) {
            if (e->trigger) {
                e->trigger = 0;
                e->lv_batch = 5;
                e->lv_x = (int16_t)e->x;
                e->lv_z = (int16_t)e->z;
                e->sub = 1;
                e->timer = 0;
            }
            return;
        }
        if (e->sub2 == 0) {
            e->sub2 = 1;
            e->timer = 300 - (rnd() & 0x1F);
        }
        if (!e->trigger)
            return;
        e->timer -= (p->noise & NOISE_RUN) ? 15 : (p->noise & NOISE_WALK) ? 10 : 0;
        if (--e->timer <= 0 || p->dead) {
            if ((0x5335 >> (rnd() & 15)) & 1) {
                e->lv_batch = ((0x990 >> (rnd() & 15)) & 1) ? 5 : 2;
                e->lv_x = (int16_t)p->x;
                e->lv_z = (int16_t)p->z;
                e->sub = 1;
            }
            e->timer = 0;
        }
        return;
    }
    if (e->timer > 0) { // the pause between two
        e->timer--;
        return;
    }
    while (e->lv_batch) {
        e->lv_batch--;
        if (!larva_release(e, e->lv_x + ((rnd() & 15) - 7) * 16, e->lv_z + ((rnd() & 15) - 7) * 16))
            break;
        e->timer = pause[rnd() & 7];
        if (e->timer)
            return;
    }
    e->lv_batch = 0;
    e->sub = 0;
    e->sub2 = 0;
}

static void larva_tick(Enemy *e, int i, const EnemyTarget *p, uint32_t d)
{
    switch (e->state) {
    case LV_CRAWL: // 2 a tick, turns 2 toward Leon every 4 ticks
        if (e->sub == 0) {
            e->sub = 1;
            e->turned = rnd() & 7;
        }
        if (e->cooldown)
            e->cooldown--;
        if (--e->turned <= 0) {
            int t = turn_delta(e, p->x, p->z, 2);
            e->dir = (e->dir + (e->cooldown ? -t : t)) & 32767;
            e->turned = 4;
        }
        move_dir(e, i, e->dir, 2);
        anim_step(e, NULL);
        if (!e->cooldown && larva_lock == 0xFF && in_cone(e, p->x, p->z, 0x100) && d < 1800 &&
            (0x27e4 >> (rnd() & 15) & 1) && !p->dead) {
            larva_lock = (uint8_t)i;
            e->cooldown = 90;
            new_state(e, LV_SPIT);
        }
        break;
    case LV_SPIT:
        if (e->sub == 0) {
            set_anim(e, SET_GAIT, 1, 0);
            e->timer = 30;
            e->sub = 1;
        }
        anim_step(e, NULL);
        if (e->sub == 1 && --e->timer <= 0) {
            set_anim(e, SET_GAIT, 0, 0);
            if (!e->pose_valid)
                update_pose(e);
            int32_t x, y, z;
            bone_point(e, 2, NULL, &x, &y, &z);
            game_enemy_effect(0x2B, 0, x, y, z, 0x1000 / 64, e->dir / 8);
            sound_at(e, 0);
            e->sub = 2;
        } else if (e->sub == 2) {
            if (larva_lock == i)
                larva_lock = 0xFF;
            new_state(e, LV_CRAWL);
            e->sub = 1;
        }
        break;
    case LV_DROP: // falls, 40 more a tick up to 600
        if (e->sub == 0) {
            e->vspeed = 0x28;
            e->sub = 1;
        }
        if (e->vspeed < 600)
            e->vspeed += 0x28;
        e->y += e->vspeed;
        if (e->y >= 0 && e->floor_y < 0) {
            e->y = 0;
            e->floor_y = 0;
        }
        if (e->y >= e->floor_y && e->vspeed > 0x28) {
            e->y = e->floor_y;
            sound_at(e, 1);
            new_state(e, LV_CRAWL);
        }
        anim_step(e, NULL);
        break;
    case LV_CIRCLE: // turns 2 a tick one way, 2048 ticks, then the other
        if (e->sub == 0) {
            e->turn_rate = (rnd() & 1) ? 2 : -2;
            e->timer2 = 0x1000;
            e->sub = 1;
        }
        e->dir = (e->dir + e->turn_rate * 8) & 32767;
        move_dir(e, i, e->dir, 2);
        anim_step(e, NULL);
        e->timer2 -= 2;
        if (e->timer2 < 0) {
            e->turn_rate = -e->turn_rate;
            e->timer2 = 0x1000;
        }
        break;
    case ST_DYING: // 0x80100ebc: flattens 0x200 a tick in its growing pool; a while on (0x80101473
                   // by the weapon: timer) both shrink away, 128 a tick (0x8010104c)
        if (e->sub == 0) {
            e->flat[1] -= 0x200;
            shadows[i].w += 16;
            shadows[i].h += 32;
            if (e->flat[1] < 256) {
                e->flat[1] = 256;
                e->sub = 1;
            }
        } else if (e->timer > 0) {
            e->timer--;
        } else {
            e->flat[0] = e->flat[0] > 129 ? e->flat[0] - 128 : 1;
            shadows[i].h = shadows[i].h > 4 ? shadows[i].h - 4 : 0;
            shadows[i].w = shadows[i].w > 12 ? shadows[i].w - 12 : 0;
            if (!shadows[i].w) {
                shadows[i].w = shadows[i].h = 0;
                e->hidden = 1;
                e->state = ST_DEAD;
            }
        }
        break;
    case LV_SPAWNER:
    case LV_SPAWNER5:
        larva_spawner(e, p);
        break;
    default:
        anim_step(e, NULL);
        break;
    }
}

static void larva_shot(Enemy *e, int i, int weapon)
{
    // its effect (0x80101488: id, sub, size) by the weapon (0x8010145f), else 0, and how long it
    // lies flat (0x80101473)
    static const uint8_t lies[20] = { 0, 1, 1, 1, 1, 1, 1, 1, 1, 5, 15, 5, 45, 1, 15, 1, 15, 1, 1, 1 };
    int32_t x, y, z;
    if (weapon < 0 || weapon >= 20)
        weapon = 0;
    if (!e->pose_valid)
        update_pose(e);
    bone_point(e, 0, NULL, &x, &y, &z);
    int dir = angle_to(e, leon_x, leon_z) / 8;
    if (weapon == 0x0A || weapon == 0x10)
        game_enemy_effect(5, 4, x, y, z, 0x1000 / 64, dir);
    else if (weapon == 0x0B)
        game_enemy_effect(4, 0x0F, x, y, z, 0x0C00 / 64, dir);
    else
        game_enemy_effect(0, 9, x, y, z, 0x1800 / 64, dir);
    set_anim(e, SET_GAIT, 0, 0);
    e->flat[0] = e->flat[1] = 4096;
    e->body_dark = 64; // the PS1 mixes its corners with 00 40 00 and 10 10 10 (0x80028844)
    e->timer = lies[weapon];
    shadows[i].rgb[0] = shadows[i].rgb[2] = 0xAF;
    shadows[i].rgb[1] = 0x4F;
    if (larva_lock == i)
        larva_lock = 0xFF;
    e->hp = -1;
    sound_at(e, 2);
    new_state(e, ST_DYING);
}

static void larva_reset(void) { larva_lock = 0xFF; }

static void larva_struck(Enemy *e, int i, const Hit *h)
{
    game_blood(1, e->x, e->y - 100, e->z, h->dir, 10, e->floor_y);
    larva_shot(e, i, h->weapon);
}

static int larva_step_bodies(const Enemy *e, const Body **list)
{
    (void)e;
    static const Body body[] = { { -1, 0, 100 } };
    *list = body;
    return 1;
}

const EnemyKind larva_kind = {
    .reset = larva_reset,
    .spawn = larva_spawn,
    .tick = larva_tick,
    .struck = larva_struck,
    .step_bodies = larva_step_bodies,
    .wall = 200,
    .no_body = 1,
};
