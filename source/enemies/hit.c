// re2ds - whom a shot, the knife, the flames or the rocket hit.
#include <math.h>
#include <nds.h>
#include <stdint.h>
#include <stdlib.h>

#include "hit.h"
#include "aim.h"
#include "birkin.h"
#include "body.h"
#include "crow.h"
#include "enemy.h"
#include "game.h"
#include "hit_tables.h"
#include "kinds.h"
#include "licker.h"
#include "path.h"
#include "roach.h"
#include "state.h"
#include "surface.h"
#include "train.h"

// further down
static int enemy_struck(int i, int box, int zone, int weapon, int32_t x, int32_t z, int16_t dir, int aim);

// stagger lost per hit, by weapon id (0x8010ca57); at 0 twice it falls over
const uint8_t stagger_hit[20] = { 0, 9, 15, 15, 35, 0, 0, 0, 0, 0, 0, 0, 20, 0, 0, 0, 0, 0, 0, 0 };

// What a weapon does to this enemy (hit_tables.h: damage by distance, the hit lock). The
// shotguns check three / four times a shot, the custom magnum three (main.c): each check takes
// the nearest one not locked, so they hit up to three or four in a row.
static const WeaponHit *weapon_hit(const Enemy *e, int weapon)
{
    int type = types[e->type].type;
    if (weapon < 1 || weapon > HIT_WEAPONS || type < 0x10 || type >= 0x40)
        return NULL;
    return &hit_tables[type - 0x10][weapon - 1];
}

// What the hit checks read of an enemy by its type, from 0x20 on; the first row is the zombies'
// (the init of each overlay). zones: obj+0 bits 26-28, what of it can be hit: 1 the legs, 2 the
// body, 4 what is out of reach from below. near: how much farther a box from near reaches for it
// (obj+0x1ee). Its first cylinder: ahead (obj+0x94), radius (0x9a), y and half height (0x98, 0x9e).
typedef struct { int16_t zones, near, ahead, radius, up, half; } HitBody;
static const HitBody hit_bodies[1 + 0x1c] = {
    { 3, 500, 0, 500, -1500, 1500 },
    [1 + 0x00] = { 3, 600, 500, 0, -1000, 1000 },       // dog
    [1 + 0x01] = { 2, 300, 0, 350, -350, 530 },         // crow
    [1 + 0x02] = { 3, 700, 672, 592, 0, 600 },          // lickers (on a wall: hit_body)
    [1 + 0x04] = { 3, 700, 672, 592, 0, 600 },
    [1 + 0x03] = { 7, 1100, 3000, 600, 0, 2000 },       // alligator
    [1 + 0x05] = { 3, 800, 0, 1000, -1400, 1400 },      // spider
    [1 + 0x06] = { 1, 20, 0, 10, -10, 10 },             // its young
    [1 + 0x07] = { 1, 300, 0, 200, -200, 200 },         // G embryo
    [1 + 0x08] = { 3, 800, 0, 1300, -1500, 1500 },      // G adult
    [1 + 0x09] = { 7, 800, 0, 1, 0, 100 },              // cockroach
    [1 + 0x0a] = { 7, 800, 0, 700, -1700, 1700 },       // tyrant
    [1 + 0x0b] = { 7, 800, 0, 1000, -1800, 1800 },      // second tyrant
    [1 + 0x0d] = { 3, 800, 0, 800, 0, 500 },            // arm
    [1 + 0x0e] = { 3, 800, 800, 700, -1500, 1500 },     // Ivy
    [1 + 0x0f] = { 6, 1200, 0, 500, -500, 500 },        // vine
    [1 + 0x10] = { 3, 500, 0, 800, -1500, 1500 },       // G1
    [1 + 0x11] = { 3, 800, 0, 900, -1500, 1500 },       // G2
    [1 + 0x13] = { 7, 900, 0, 1100, -2000, 2000 },      // Birkin in 509
    [1 + 0x14] = { 7, 800, 400, 1400, -2000, 2000 },    // the last form (1100 before its change)
    [1 + 0x16] = { 3, 5700, -2000, 6000, -1500, 1500 }, // the last Birkin
    [1 + 0x19] = { 3, 800, 800, 700, -1500, 1500 },     // Ivy
    [1 + 0x1a] = { 3, 900, 0, 800, -800, 1000 },        // moth
    [1 + 0x1b] = { 2, 400, 0, 100, 0, 200 },            // larva
};

// ... now, for a shooter at height y; with the middle of its cylinder (obj+0x84 / 0x8c)
static HitBody hit_body(const Enemy *e, int32_t y, int32_t *x, int32_t *z)
{
    int type = types[e->type].type;
    HitBody h = hit_bodies[type >= 0x20 && type < 0x3c && hit_bodies[1 + type - 0x20].zones ? 1 + type - 0x20 : 0];
    if (is_zombie(e)) {
        if (on_ground(e))
            h = (HitBody){ 1, 500, 0, 200, -350, 350 };
    } else if (is_dog(e)) { // 0x80110f1c
        if (e->dg_stage)
            h.zones = 1, h.up = -500, h.half = 500;
        else if (e->dg_leap)
            h.zones = 6;
    } else if (is_licker(e)) { // by obj+0x232 (0x8010e4e8)
        if (on_wall(e))
            h = (HitBody){ 6, 484, 672, 384, -200, 600 };
        else if (e->surface == SURF_CEILING)
            h.zones = 4;
        else if (e->state == LICK_HANG && e->sub == 2)
            h.zones = 0;        // lets itself fall
        else if (e->lk_low && e->state != LICK_HURT && e->state != LICK_FALL && e->state != LICK_JUMP)
            h.zones = 1;        // low on the floor: only aimed down
    } else if (is_spider(e)) {  // 0x80113108
        int32_t over = y - e->y;
        if (e->state == ST_DEAD)
            h.zones = 1;
        else if (is_spiderling(e))
            h.zones = e->airborne ? 3 : 1;
        else if (e->surface == SURF_CEILING)
            h.zones = 4, h.up = 0;
        else if (on_wall(e))
            h.zones = over > 4200 ? 4 : over < 2100 ? 7 : 6;
    } else if (is_ivy(e)) {
        h.ahead = e->iv_body;
    } else if (is_g2(e)) {
        h.radius = bk.radius;
    } else if (is_moth(e)) {    // 0x8010d140
        if (e->mo_air || e->mo_onwall)
            h.zones = 6;
    } else if (is_larva(e)) {   // 0x8010d398
        if (e->y > y - 3600)
            h.zones |= 1;
    }
    const Body b = { -1, h.ahead, h.radius };
    body_at(e, &b, x, z);
    return h;
}

// not to be hit now, whatever the shot (obj+0x1d3, the status bits 0xc000)
static int hit_spared(const Enemy *e)
{
    return !alive(e) || e->hit_lock ||
           (is_crow(e) && ((e->flags & 0x40) || e->state == CROW_LIE)) || // status 0x40 or lying (variant 3)
           (is_roach(e) && e->state == RO_CLING); // on Leon: its place is that on his part (obj+0x38)
}

// The boxes of a shot: from, length and half width, near / middle / far (0x8009ea60 + weapon * 0x18
// + aim * 8; the PS1 keeps lengths and widths as quarters). No row: what the weapon fires hits by itself.
typedef struct { int16_t from, length, half; } ShotBox;
static const ShotBox shot_boxes[][3][3] = { // aimed straight, up, down
    { { { 200, 4000, 1500 }, { 4200, 4000, 2000 }, { 8200, 30000, 2500 } },     // handguns, sub machine gun
      { { 100, 4000, 1500 }, { 4100, 4000, 2000 }, { 8200, 10000, 2500 } },
      { { 100, 4000, 1500 }, { 4100, 4000, 2000 }, { 8100, 10000, 2500 } } },
    { { { 200, 4000, 500 }, { 4200, 4000, 600 }, { 7200, 30000, 700 } },        // magnums
      { { 100, 4000, 500 }, { 4100, 4000, 600 }, { 8100, 10000, 700 } },
      { { 100, 4000, 500 }, { 4100, 4000, 600 }, { 8100, 10000, 700 } } },
    { { { 200, 4000, 2500 }, { 4200, 4000, 3500 }, { 8200, 30000, 4500 } },     // shotgun
      { { 100, 3000, 2000 }, { 3100, 6000, 3000 }, { 9100, 10000, 4000 } },
      { { 100, 4000, 2000 }, { 4100, 4000, 3000 }, { 8100, 10000, 4000 } } },
    { { { 200, 4000, 2500 }, { 4200, 4000, 4000 }, { 8200, 30000, 5000 } },     // custom shotgun
      { { 100, 3000, 2000 }, { 3100, 4000, 3500 }, { 7100, 10000, 4500 } },
      { { 100, 4000, 2000 }, { 4100, 4000, 3500 }, { 8100, 10000, 4500 } } },
    { { { 200, 9000, 2000 } }, { { 200, 9000, 2000 } }, { { 200, 9000, 2000 } } }, // spark shot
    { { { 200, 30000, 2000 }, { 200, 30000, 2000 }, { 200, 30000, 2000 } } },   // gatling gun: straight only
};
#define SHOT_GATLING 5
static const int8_t shot_kind[HIT_WEAPONS + 1] = { -1, -1, 0, 0, 0, 1, 1, 2, 3, -1, -1, -1, -1, 0, 4, 0, -1, -1, SHOT_GATLING };

// The zone (0 legs, 1 body, 2 above) a box of the shot meets at a height dy against the shooter's
// (FUN_8003e750 and the masks 0x8009ef14), -1 none, -2 it passes above or below. pair: the
// weapon's heights aimed 0 up, 1 straight, 2 down; the farther boxes lie a third of them higher
// or lower each (shift).
static int shot_zone(const int16_t w[6], int pair, int shift, int dy, int zones)
{
    static const uint8_t masks[2][9] = { { 4, 2, 1, 2, 1, 4, 1, 2, 4 }, { 4, 2, 0, 2, 0, 0, 1, 2, 0 } };
    int a = w[2 * pair], b = w[2 * pair + 1], third = (a - b) / 3;
    a += shift * third;
    b += shift * third;
    if (dy < a || dy > b)
        return -2;
    const uint8_t *m = masks[pair == 1] + (dy < b + 2 * third ? 6 : dy < b + third ? 3 : 0);
    for (int k = 0; k < 3; k++)
        if (m[k] & zones)
            return m[k] >> 1;
    return -1;
}

// A shot (FUN_8003dd8c) by whoever stands at x, y, z facing dir: of the enemies he sees whose
// middle is in one of its boxes, at a height the weapon hits that type at, the nearest one. A
// box counts over the ones before it, also when what it meets there cannot be hit. Returns the
// enemy hit or -1. The weapon's row says what it does (weapon_hit; damage[3] and range are only
// for one without).
static int shot_meets(int32_t x, int32_t y, int32_t z, int16_t dir, int weapon, int aim, int *hit_box, int *hit_zone)
{
    int best = -1, best_box = 0, best_zone = 0, kind = weapon >= 1 && weapon <= HIT_WEAPONS ? shot_kind[weapon] : -1;
    int64_t best_d = 0;
    if (kind < 0)
        return -1;
    int32_t c = cosLerp(dir), s = sinLerp(dir);
    for (int i = 0; i < MAX_ENEMIES; i++) {
        const Enemy *e = &enemies[i];
        const WeaponHit *wh = hit_spared(e) ? NULL : weapon_hit(e, weapon);
        if (!wh)
            continue;
        int32_t tx, tz;
        HitBody h = hit_body(e, y, &tx, &tz);
        // a zombie on the ground: aimed level or up only one well below him (0x80100380)
        if (is_licker(e) && h.zones == 1 && (weapon == 7 || weapon == 8))
            h.zones = 3; // a low one: not under a shotgun's shot (0x8010e56c)
        if (!h.zones || (is_zombie(e) && on_ground(e) && weapon != 0x0E && weapon != 0x12 &&
                         ((aim == AIM_UP && e->y > y - 1500) || (aim == AIM_STRAIGHT && e->y > y - 1000))))
            continue;
        int32_t dx = tx - x, dz = tz - z;
        int32_t along = (int32_t)(((int64_t)dx * c - (int64_t)dz * s) >> 12);
        int32_t across = abs((int32_t)(((int64_t)dx * s + (int64_t)dz * c) >> 12));
        int box = 0, zone = -1;
        for (int k = 0; k < 3; k++) {
            const ShotBox *b = &shot_boxes[kind][aim][k];
            if (!b->length || along < b->from || along > b->from + b->length + (k ? 0 : h.near) ||
                across > b->half + h.radius)
                continue;
            static const uint8_t pairs[3] = { 1, 0, 2 }, spins[3] = { 1, 2, 0 }; // by aim; the gatling gun's three boxes
            int pair = kind == SHOT_GATLING ? spins[k] : pairs[aim];
            int met = shot_zone(hit_windows[wh->window], pair, kind == SHOT_GATLING ? 0 : pair == 0 ? k : pair == 2 ? -k : 0,
                                e->y - y, h.zones);
            if (met == -2)
                continue;
            box = k;
            zone = met;
        }
        int64_t d = (int64_t)dx * dx + (int64_t)dz * dz;
        if (zone < 0 || (best >= 0 && d >= best_d))
            continue;
        if (is_last(e)) // as big as the carriage: its front is in sight
            tx = e->x + GM_FRONT, tz = e->z;
        if (game_sight_blocked(x, y + EYE_PLAYER, z, tx, e->y + EYE_ENEMY, tz))
            continue;
        best = i;
        best_d = d;
        best_box = box;
        best_zone = zone;
    }
    *hit_box = best_box;
    *hit_zone = best_zone;
    return best;
}

int enemy_hit(int32_t x, int32_t y, int32_t z, int16_t dir, int range, int weapon, const uint16_t damage[3], int aim)
{
    (void)range, (void)damage;
    int box, zone, best = shot_meets(x, y, z, dir, weapon, aim, &box, &zone);
    return best < 0 ? -1 : enemy_struck(best, box, zone, weapon, x, z, dir, aim);
}

// Whom a shot would hit, without doing it (FUN_8003dd8c with 0x8000: the spark shot)
int enemy_in_shot(int32_t x, int32_t y, int32_t z, int16_t dir, int weapon, int aim)
{
    int box, zone;
    return shot_meets(x, y, z, dir, weapon, aim, &box, &zone);
}

// The middle of an enemy's first cylinder (obj+0x84..0x8c); 0: it is not there
int enemy_middle(int slot, int32_t out[3])
{
    if (slot < 0 || slot >= MAX_ENEMIES || !present(&enemies[slot]))
        return 0;
    HitBody h = hit_body(&enemies[slot], leon_now.y, &out[0], &out[2]);
    out[1] = enemies[slot].y + h.up;
    return 1;
}

// Whom a bolt turns to (FUN_80042ae8): the nearest one within reach and 800 / 4096 of its way, -1 none
int enemy_bolt_target(const int32_t at[3], int16_t dir, int reach)
{
    int best = -1;
    int64_t best_d = (int64_t)reach * reach;
    for (int i = 0; i < MAX_ENEMIES; i++) {
        const Enemy *e = &enemies[i];
        if (!alive(e))
            continue;
        int64_t dx = e->x - at[0], dz = e->z - at[2], d = dx * dx + dz * dz;
        int off = (int)(atan2f((float)-dz, (float)dx) * (32768.0f / 6.2831853f)) - dir;
        off = ((off + 16384) & 32767) - 16384;
        if (d < best_d && off > -800 * 8 && off < 800 * 8) {
            best = i;
            best_d = d;
        }
    }
    return best;
}

// The part of an enemy nearest to a point; -1: it is not there
int enemy_near_part(int slot, const int32_t at[3])
{
    static const int32_t none[3];
    int best = -1;
    int64_t best_d = 0;
    if (slot < 0 || slot >= MAX_ENEMIES || !present(&enemies[slot]))
        return -1;
    int bones = types[enemies[slot].type].model.header->num_bones;
    for (int b = 0; b < bones && b < POSE_BONES; b++) {
        int32_t p[3];
        if (!enemy_part_point(slot, b, none, p))
            continue;
        int64_t dx = p[0] - at[0], dy = p[1] - at[1], dz = p[2] - at[2], d = dx * dx + dy * dy + dz * dz;
        if (best < 0 || d < best_d) {
            best = b;
            best_d = d;
        }
    }
    return best;
}

// What hits by a box of its own (FUN_800439f0): the knife, the flames, the rocket. box: from,
// length, half width along dir at the point at. The first enemy whose cylinder it meets, HIT_ALL:
// every one, by the damage from near (HIT_MIDDLE, HIT_FAR: from there); HIT_HEIGHT: its legs when it meets it low, HIT_LEVEL: its
// legs when it stands on Leon's floor. Returns the (last) one hit or -1.
int enemy_hit_box(const int32_t at[3], int16_t dir, const int16_t box[3], int weapon, int flags, int aim)
{
    int hit = -1;
    int32_t c = cosLerp(dir), s = sinLerp(dir);
    for (int i = 0; i < MAX_ENEMIES; i++) {
        const Enemy *e = &enemies[i];
        if (hit_spared(e) || !weapon_hit(e, weapon))
            continue;
        int32_t tx, tz;
        HitBody h = hit_body(e, leon_now.y, &tx, &tz);
        int32_t dx = tx - at[0], dz = tz - at[2];
        int32_t along = (int32_t)(((int64_t)dx * c - (int64_t)dz * s) >> 12);
        int32_t across = abs((int32_t)(((int64_t)dx * s + (int64_t)dz * c) >> 12));
        if (abs(at[1] - (e->y + h.up)) > h.half + 100 || along < box[0] || along > box[0] + box[1] + h.near ||
            across > box[2] + h.near)
            continue;
        int zone = 1;
        if (flags & HIT_HEIGHT) {
            if (e->y + h.up / 2 < at[1])
                zone = 0;
            if ((h.zones & 4) && at[1] < e->y + h.up / 2 * 3)
                zone = 2;
        }
        if ((flags & HIT_LEVEL) && abs(e->y - leon_now.y) < 1800)
            zone = 0;
        hit = enemy_struck(i, flags & HIT_FAR ? 2 : flags & HIT_MIDDLE ? 1 : 0, zone, weapon, at[0], at[2], dir, aim);
        if (!(flags & HIT_ALL))
            break;
    }
    return hit;
}

// ... what it does to the enemy i
static int enemy_struck(int i, int box, int zone, int weapon, int32_t x, int32_t z, int16_t dir, int aim)
{
    Enemy *e = &enemies[i];
    const WeaponHit *wh = weapon_hit(e, weapon);
    const Hit h = { weapon, box, zone, wh->damage[box], aim, x, z, dir };
    e->hit_lock = wh->lock;
    kind_of(e)->struck(e, i, &h);
    return i;
}
