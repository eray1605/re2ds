// re2ds - small spiders.
#include <nds.h>
#include <stdint.h>
#include <stdlib.h>
#include <string.h>

#include "spiderling.h"
#include "anim.h"
#include "enemy.h"
#include "game.h"
#include "move.h"
#include "partner.h"
#include "spider.h"
#include "state.h"
#include "voice.h"

Stain stains[MAX_STAINS];
static uint8_t stain_next;

// What a small one leaves on the floor (0x80100c70): its shadow, now green, stays in the PS1's list
// when the object goes (0x8001adc4) - not of one that dies in the air or in the water.
void stains_reset(void) { memset(stains, 0, sizeof(stains)); }

static void spiderling_stain(const Enemy *e)
{
    stains[stain_next].x = e->x;
    stains[stain_next].y = e->y;
    stains[stain_next].z = e->z;
    stains[stain_next].dir = e->dir;
    stains[stain_next].on = 1;
    stain_next = (stain_next + 1) % MAX_STAINS;
}

// The small ones (0x26, overlay at 0x80100000; states 0x8010107c). Variant 0 is never seen: the
// one the others are copied from. 1 HP; dead they are gone at once.
#define SPL_MOTHER 0
#define SPL_CRAWL 1             // stops and goes on (0x801002f4)
#define SPL_DROP 2              // falls out of the big one (0x80100724)
#define SPL_LEAP 3              // at him (0x8010085c)
#define SPL_SWIM 4              // (0x801009c0)
#define SPL_SINK 5              // dead in the water: goes under, turning (0x80100d1c)
#define SPL_JITTER 120          // its facing shakes by this (obj+0x21e)

// The floor where it is now (obj+0x1c2, FUN_8004c348 every tick): another one only when the box it
// stood on before is known to end there
static int32_t spiderling_floor(const Enemy *e, int32_t from_x, int32_t from_z)
{
    return game_ground(from_x, from_z, e->y) == e->floor_y ? game_ground(e->x, e->z, e->y) : e->floor_y;
}

void spiderling_dies(Enemy *e)
{
    if (!e->airborne && spider_water(e)) { // neither blood nor sound
        e->hp = -1;
        e->hit_lock = 2;
        new_state(e, SPL_SINK);
        return;
    }
    if (!e->airborne)
        sound_at(e, SND_SPIDER_SMALL);
    if (!e->airborne)
        spiderling_stain(e);
    game_enemy_effect(0, 25, e->x, e->y, e->z, 0x1000 / 64, e->dir / 8);
    e->active = 0;
}

void spiderling_spawn(Enemy *e)
{
    static const uint8_t start[8] = { SPL_MOTHER, SPL_MOTHER, SPL_CRAWL, SPL_SWIM, SPL_DROP, SPL_DROP, SPL_MOTHER, SPL_MOTHER };
    int v = e->flags & 7; // 0x80101074
    e->hp = 1;
    e->hit_lock = 6;
    e->cooldown = rnd() & 0x1F;
    e->turned = SPL_JITTER;
    e->speed = v >= 4 ? 200 : 0;
    e->hidden = v == 0;
    set_anim(e, SET_GAIT, 0, 0);
    new_state(e, start[v]);
}

// under his foot (0x801003cc): within 500 of one who walks or runs
static int spiderling_trodden(const Enemy *e)
{
    const Enemy *a = &enemies[PARTNER_SLOT];
    int64_t dx = leon_now.x - e->x, dz = leon_now.z - e->z;
    if (dx * dx + dz * dz < 500 * 500 && (leon_now.noise & (NOISE_WALK | NOISE_RUN)) && abs(leon_now.y - e->y) < 900)
        return 1;
    dx = a->x - e->x, dz = a->z - e->z;
    return a->active && a->following && !a->follow_safe && dx * dx + dz * dz < 500 * 500 && abs(a->y - e->y) < 900;
}

void spiderling_tick(Enemy *e, int i, const EnemyTarget *p, uint32_t d)
{
    int32_t x = e->x, z = e->z;
    if (e->state == SPL_MOTHER)
        return;
    if (e->state != SPL_LEAP)
        anim_step(e, NULL);
    switch (e->state) {
    case SPL_CRAWL:
        if (e->sub == 0) {
            if (e->sub2 == 0) { // 0x801004f8: one time in four it runs from him
                e->sub2 = 1;
                e->timer = (rnd() + 30) & 63;
                e->turn_rate = (0x1111 >> (rnd() & 15)) & 1 ? -64 : 64;
            }
            if (e->timer-- <= 0)
                e->sub = 1, e->sub2 = 0;
        } else { // 0x8010060c
            if (e->sub2 == 0) {
                e->sub2 = 1;
                e->speed = (rnd() & 0x3F) + 90;
                e->timer = rnd() & 0x4E;
            }
            turn_toward(e, p->x, p->z, e->turn_rate);
            e->dir = (e->dir + e->turned * 8) & 32767;
            e->turned = -e->turned;
            if (e->timer-- <= 0)
                e->sub = e->sub2 = 0;
            move_dir(e, i, (int16_t)((e->dir + e->turned * 8) & 32767), e->speed);
            if (spider_water(e)) { // not into water
                e->x = x;
                e->z = z;
            } else { // over an edge: it falls (0x801006f4)
                e->floor_y = spiderling_floor(e, x, z);
                if (e->y < e->floor_y) {
                    new_state(e, SPL_DROP);
                    break;
                }
            }
        }
        if (e->cooldown)
            e->cooldown--;
        if (d < 2000 && !e->cooldown && p->can_grab && in_cone(e, p->x, p->z, 0x100))
            new_state(e, SPL_LEAP);
        if (spiderling_trodden(e))
            spiderling_dies(e);
        break;
    case SPL_DROP:
        if (e->sub == 0) {
            e->sub = 1;
            e->airborne = 1;
            e->vspeed = 40;
        }
        e->hit_lock = 2; // nothing hits it (obj+0x1d3 = 255)
        move_dir(e, i, e->dir, e->speed);
        e->y += e->vspeed;
        e->vspeed = e->vspeed < 800 ? e->vspeed + 40 : 800;
        if (spider_water(e) && e->y > spider_water(e)) {
            e->y = spider_water(e) + 10;
            e->airborne = 0;
            game_enemy_effect(26, 0, e->x, e->y, e->z, 0x400 / 64, e->dir / 8);
            new_state(e, SPL_SWIM);
        } else if (e->y >= e->floor_y) {
            e->y = e->floor_y;
            e->airborne = 0;
            new_state(e, SPL_CRAWL);
        }
        break;
    case SPL_LEAP:
        if (e->sub == 0) {
            e->sub = 1;
            e->speed = (rnd() & 0x3F) + 90;
            e->vspeed = -300;
            e->airborne = 1;
            e->iv_hit = 0;
        }
        move_dir(e, i, e->dir, e->speed);
        e->y += e->vspeed;
        e->vspeed += 40;
        // 0x80100dc4: 1 HP, once a leap; it bounces off
        if (!e->iv_hit && d < LEON_RADIUS + 10 && p->can_grab && p->y - e->y >= 0 && p->y - e->y < 3000) {
            e->iv_hit = 1;
            if (p->partner)
                partner_bitten(e, 1);
            else {
                game_player_damage_spare(1); // FUN_8003cf38(1, 1): it never kills
                game_player_hurt(((p->dir - e->dir + 8192) & 32767) < 16384 ? 3 : 0);
            }
            game_enemy_effect(0, 1, e->x, e->y, e->z, 0x800 / 64, e->dir / 8);
            e->speed = 90;
            e->dir = (e->dir + 16384) & 32767;
        }
        if (spider_water(e) && e->y > spider_water(e)) {
            e->y = spider_water(e) + 10;
            e->airborne = 0;
            game_enemy_effect(26, 0, e->x, e->y, e->z, 0x400 / 64, e->dir / 8);
            spiderling_dies(e);
        } else if (e->y >= e->floor_y) {
            e->y = e->floor_y;
            e->airborne = 0;
            e->cooldown = (rnd() & 0x1F) + 30;
            new_state(e, SPL_CRAWL);
        }
        break;
    case SPL_SINK:
        e->hit_lock = 2;
        e->y += 30;
        e->dir = (e->dir + 32 * 8) & 32767;
        e->tilt = (e->tilt + 64 * 8) & 32767;
        if (e->y >= e->floor_y || !spider_water(e))
            e->active = 0;
        break;
    case SPL_SWIM: // on the spot, 450 ticks, then it goes under
        if (e->sub == 0) {
            e->sub = 1;
            e->timer = 450;
            e->turn_rate = rnd() & 1 ? 32 : -32;
            e->timer2 = rnd() & 0x1F;
        }
        e->dir = (e->dir + (e->turned + e->turn_rate) * 8) & 32767;
        if (spider_water(e))
            e->y = spider_water(e) + 10;
        e->turned = -e->turned;
        if (!(++e->timer2 & 15)) {
            game_enemy_effect(26, 0, e->x, e->y, e->z, 0x400 / 64, e->dir / 8);
            e->timer2 += rnd() & 7;
        }
        if (d < 2000 && p->can_grab && in_cone(e, p->x, p->z, 0x100))
            new_state(e, SPL_LEAP);
        else if (!spider_water(e))
            new_state(e, SPL_CRAWL);
        else if (--e->timer <= 0)
            spiderling_dies(e);
        break;
    }
}
