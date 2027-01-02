// re2ds - the drops of acid spiders and Ivy spit.
#include <nds.h>
#include <stdint.h>
#include <string.h>

#include "acid.h"
#include "enemy.h"
#include "game.h"
#include "partner.h"
#include "spider.h"
#include "state.h"

#define ACID_FX 0xE0            // roomfx numbers ACID_FX + k
#define ACID_RADIUS 800
#define ACID_GRAVITY 10

Acid acid[MAX_ACID];

// effect 0x1d's sub (0 / 1 / 2, as above) | palette row << 3, thrown from (x, y, z) along
// dir_re2; it ends at floor_y
void acid_throw(Enemy *e, int type, int dir_re2, int32_t x, int32_t y, int32_t z, int32_t floor_y)
{
    static const int16_t speed[8][2] = { { 150, -80 }, { 180, -90 }, { 210, -100 }, { 235, -95 },
                                         { 75, 0 }, { 90, 0 }, { 105, 0 }, { 0, 0 } };
    static const uint8_t first[4] = { 0, 4, 7, 8 };
    int sub = type & 7;
    if (sub > 2)
        sub = 0;
    int32_t c = cosLerp(dir_re2 * 8), s = sinLerp(dir_re2 * 8);
    for (int n = first[sub], k = 0; n < first[sub + 1] && k < MAX_ACID; k++) {
        Acid *a = &acid[k];
        if (a->on)
            continue;
        a->on = 1;
        a->from = (int8_t)(e - enemies);
        a->radius = sub == 2 ? 600 : ACID_RADIUS;
        a->x = x;
        a->y = y;
        a->z = z;
        a->vx = (speed[n][0] * c) >> 12;
        a->vz = -((speed[n][0] * s) >> 12);
        a->vy = speed[n][1];
        a->floor = floor_y;
        game_enemy_effect_at(ACID_FX + k, 0x1d, type, x, y, z, 0, dir_re2);
        n++;
    }
}

// does it meet this body (x, y, z: its feet)?
static int acid_meets(const Acid *a, int32_t x, int32_t y, int32_t z)
{
    float dx = (float)(a->x - x), dz = (float)(a->z - z);
    return a->y <= y && a->y >= y - 1800 && dx * dx + dz * dz < (float)a->radius * a->radius;
}

// the spiders' poison in flight (spider_spit)
void acid_reset(void) { memset(acid, 0, sizeof(acid)); } // their sprites go with the room's effects

void acid_tick(const EnemyTarget *p)
{
    int struck = 0; // one drop hurts him, the others pass (obj+0x1d3 & 0x80)
    for (int k = 0; k < MAX_ACID; k++) {
        Acid *a = &acid[k];
        if (!a->on)
            continue;
        a->x += a->vx;
        a->y += a->vy;
        a->z += a->vz;
        a->vy += ACID_GRAVITY;
        Enemy *e = &enemies[a->from];
        const Enemy *pt = &enemies[PARTNER_SLOT];
        int hit = 0;
        if (!struck && !p->dead && p->can_grab && acid_meets(a, p->x, p->y, p->z)) {
            spider_poison(e, p);
            hit = struck = 1;
        } else if (pt->active && pt->following && pt->state < PT_DIE && !pt->follow_safe &&
                   acid_meets(a, pt->x, pt->y, pt->z)) {
            EnemyTarget her = *p;
            her.x = pt->x;
            her.y = pt->y;
            her.z = pt->z;
            her.dir = pt->dir;
            her.partner = 1;
            spider_poison(e, &her);
            hit = 1;
        }
        if (hit || a->y >= a->floor) {
            a->on = 0;
            game_enemy_effect_end(ACID_FX + k);
            if (!hit) { // 0x34: smoke (0x030f), its sound
                game_enemy_effect(3, 0x0F, a->x, a->floor, a->z, 0, 0);
                game_enemy_sound(SND_SPIDER_ACID, a->x, a->z);
            }
        } else {
            game_enemy_effect_move(ACID_FX + k, a->x, a->y, a->z);
        }
    }
}
