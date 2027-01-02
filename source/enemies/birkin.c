// re2ds - what Birkin's forms have in common: eyes, breath, blood.
//
// What types 0x30, 0x31, 0x33 and 0x34 share: shapes, the eye, what a weapon leaves on them.
#include <nds.h>
#include <stdint.h>
#include <string.h>

#include "birkin.h"
#include "game.h"
#include "kinds.h"
#include "move.h"
#include "pose.h"
#include "shapes.h"
#include "state.h"
#include "victim.h"

BirkinLooks bk;

void bk_reset(void)
{
    memset(&bk, 0, sizeof(bk));
    bk.eye_part[0] = bk.eye_part[1] = -1;
    bk.mark.anim = -1;
}

// How chest and shoulders (parts 1 and 2) of G1 and G2 go as he breathes (0x801074cc), by bk.breath
const int8_t bk_breaths[64] = {
    12, 23, 35, 43, 51, 60, 66, 71, 75, 79, 82, 86, 89, 92, 94, 96, 97, 98, 99, 100, 99, 98, 97, 96, 94, 92, 89, 87, 85, 83, 80, 78,
    75, 72, 68, 65, 62, 58, 54, 49, 44, 39, 34, 29, 24, 19, 13, 7, 0, -6, -15, -11, -26, -30, -32, -34, -35, -35, -34, -31, -25, -20, -10, 0,
};

void bk_look(int v, int u) // where the first eye is to look
{
    bk.eye[0].to_v = (int8_t)v;
    bk.eye[0].to_u = (int8_t)u;
}

// an effect at a point of a part (FUN_8001b8fc with the part's matrix; dir in RE2 units)
void bk_effect(const Enemy *e, int id, int sub, int size, int dir, int part, int x, int y, int z)
{
    int32_t at[3] = { x, y, z }, o[3];
    bone_point(e, part, at, &o[0], &o[1], &o[2]);
    game_enemy_effect(id, sub, o[0], o[1], o[2], size / 64, dir);
}

// a part's own colours (part flag 0x80, +0x98 / +0x9c, r in the low byte): two of the corners of
// every face in the first, one half the second (0x80028844) - here the whole part, evenly
void bk_tint(int part, uint32_t first, uint32_t second)
{
    tint_mix(bk.tint[part], first, second);
    bk.tinted |= 1u << part;
}

void shape_down(Enemy *e, int part, int k, int step)
{
    int w = shape_get(e, part, k) - step;
    shape_set(e, part, k, w < 0 ? 0 : w);
}

// The eye on his shoulder after a hit: it swells and looks somewhere, then back (0x80106dc0)
void bk_twitch(Enemy *e, int k)
{
    if (!bk.twitch)
        return;
    int w = shape_get(e, 4, k);
    if (!bk.twitch_step) {
        w += 1024;
        if (w > 4096) {
            w = 4096;
            bk.twitch_step = 1;
            bk.twitch_speed = 0;
            bk_look(14 - rnd() % 28, 14 - rnd() % 28);
        }
    } else {
        w -= bk.twitch_speed;
        bk.twitch_speed += 100;
        if (w < 0) {
            w = 0;
            bk.twitch = bk.twitch_step = 0;
            bk_look(0, 0);
        }
    }
    shape_set(e, 4, k, w);
}

// After a shotgun's or magnum's hit the blood goes on through him for three frames, eight
// pieces a frame away from Leon and 100 farther each (0x801054a0)
void bk_spray(const Enemy *e, int part)
{
    if (!bk.spray)
        return;
    int c = cosLerp((bk.spray_dir * 8) & 32767), s = sinLerp((bk.spray_dir * 8) & 32767);
    int32_t x0, y0, z0;
    bone_point(e, part, NULL, &x0, &y0, &z0);
    int32_t from = -(int8_t)bk.spray_n * 100;
    x0 = e->x + ((from * c) >> 12);
    z0 = e->z - ((from * s) >> 12);
    for (int k = 0; k < 8; k++) {
        int32_t x = x0 - ((100 * k * c) >> 12), z = z0 + ((100 * k * s) >> 12);
        int sub = 1, size = 1628 - rnd() - bk.spray_n * (k == 7 ? 30 : 36);
        if (k & 1) {
            x += 128 - rnd();
            z += 128 - rnd();
            sub = 1 - (rnd() & 1);
        }
        game_enemy_effect(0, sub, x, y0 + 200, z, size / 64, bk.spray_dir);
        if (k == 1 && bk.spray_n == 1) {
            game_enemy_effect(0, 2, x, y0 + 200, z, 0x17D0 / 64, (bk.spray_dir + 2048) & 4095);
            game_enemy_effect(0, 2, x, y0 + 200, z, 0xC18 / 64, (bk.spray_dir + 2048) & 4095);
        }
        bk.spray_n++;
    }
    if (bk.spray_n > 17)
        bk.spray = 0;
}

// What burns, smokes or sparks on him after a hit: by weapon, at these parts (0x80104cf0-0x801051d0
// of G1, 0x801056d8-0x80105c34 of G2, 0x801057d4-0x80105e7c of the last form)
enum { FX_FIRE, FX_SMOKE, FX_SPARK };
typedef struct {
    uint8_t type, weapon, part, fx;
    uint16_t size;
} WeaponMark;
static const WeaponMark weapon_marks[] = {
    { 0x30, 9, 2, FX_FIRE, 4096 }, { 0x30, 9, 0, FX_FIRE, 5096 }, { 0x30, 9, 15, FX_FIRE, 2096 },
    { 0x30, 9, 2, FX_SMOKE, 4096 }, { 0x30, 9, 0, FX_SMOKE, 2096 }, { 0x30, 9, 15, FX_SMOKE, 1096 },
    { 0x30, 10, 2, FX_FIRE, 6096 }, { 0x30, 10, 0, FX_FIRE, 8096 }, { 0x30, 10, 5, FX_FIRE, 4096 }, { 0x30, 10, 15, FX_FIRE, 4096 },
    { 0x30, 11, 2, FX_SMOKE, 6096 }, { 0x30, 11, 0, FX_SMOKE, 8096 }, { 0x30, 11, 5, FX_SMOKE, 4096 }, { 0x30, 11, 15, FX_SMOKE, 4096 },
    { 0x30, 11, 10, FX_SMOKE, 6096 }, { 0x30, 11, 3, FX_SMOKE, 4096 }, { 0x30, 11, 3, FX_SMOKE, 4096 }, { 0x30, 11, 7, FX_SMOKE, 4096 },
    { 0x30, 17, 2, FX_FIRE, 15096 }, { 0x30, 17, 0, FX_FIRE, 10096 }, { 0x30, 17, 1, FX_FIRE, 8096 }, { 0x30, 17, 3, FX_FIRE, 8096 },
    { 0x30, 17, 5, FX_FIRE, 8096 }, { 0x30, 17, 8, FX_FIRE, 8096 }, { 0x30, 17, 2, FX_SMOKE, 6096 }, { 0x30, 17, 0, FX_SMOKE, 6096 },
    { 0x30, 14, 2, FX_SPARK, 6096 }, { 0x30, 14, 2, FX_SPARK, 6096 }, { 0x30, 14, 0, FX_SPARK, 7096 }, { 0x30, 14, 1, FX_SPARK, 7096 },
    { 0x30, 14, 13, FX_SPARK, 5096 }, { 0x30, 14, 7, FX_SPARK, 5096 }, { 0x30, 14, 4, FX_SPARK, 5096 },
    { 0x30, 14, 1, FX_SMOKE, 4096 }, { 0x30, 14, 10, FX_SMOKE, 4096 }, { 0x30, 14, 4, FX_SMOKE, 4096 },
    { 0x31, 9, 2, FX_FIRE, 6096 }, { 0x31, 9, 0, FX_FIRE, 7096 }, { 0x31, 9, 15, FX_FIRE, 4096 }, { 0x31, 9, 4, FX_FIRE, 4096 },
    { 0x31, 9, 2, FX_SMOKE, 4096 }, { 0x31, 9, 0, FX_SMOKE, 2096 }, { 0x31, 9, 15, FX_SMOKE, 1096 }, { 0x31, 9, 4, FX_SMOKE, 1096 },
    { 0x31, 10, 2, FX_FIRE, 15096 }, { 0x31, 10, 0, FX_FIRE, 10096 }, { 0x31, 10, 5, FX_FIRE, 4096 }, { 0x31, 10, 15, FX_FIRE, 8096 },
    { 0x31, 10, 13, FX_FIRE, 6096 }, { 0x31, 10, 10, FX_FIRE, 4096 }, { 0x31, 10, 3, FX_SMOKE, 6096 },
    { 0x31, 11, 2, FX_SMOKE, 6096 }, { 0x31, 11, 0, FX_SMOKE, 8096 }, { 0x31, 11, 5, FX_SMOKE, 4096 }, { 0x31, 11, 15, FX_SMOKE, 4096 },
    { 0x31, 11, 4, FX_SMOKE, 4096 }, { 0x31, 11, 10, FX_SMOKE, 4096 },
    { 0x31, 17, 2, FX_FIRE, 15096 }, { 0x31, 17, 0, FX_FIRE, 10096 }, { 0x31, 17, 1, FX_FIRE, 8096 }, { 0x31, 17, 3, FX_FIRE, 8096 },
    { 0x31, 17, 5, FX_FIRE, 8096 }, { 0x31, 17, 10, FX_FIRE, 8096 }, { 0x31, 17, 2, FX_SMOKE, 6096 }, { 0x31, 17, 0, FX_SMOKE, 6096 },
    { 0x31, 14, 2, FX_SPARK, 6096 }, { 0x31, 14, 2, FX_SPARK, 6096 }, { 0x31, 14, 0, FX_SPARK, 7096 }, { 0x31, 14, 1, FX_SPARK, 7096 },
    { 0x31, 14, 12, FX_SPARK, 5096 }, { 0x31, 14, 13, FX_SPARK, 5096 }, { 0x31, 14, 10, FX_SPARK, 5096 }, { 0x31, 14, 4, FX_SPARK, 5096 },
    { 0x31, 14, 16, FX_SPARK, 5096 }, { 0x31, 14, 1, FX_SMOKE, 4096 }, { 0x31, 14, 12, FX_SMOKE, 4096 }, { 0x31, 14, 4, FX_SMOKE, 4096 },
    { 0x34, 9, 10, FX_FIRE, 6096 }, { 0x34, 9, 0, FX_FIRE, 7096 }, { 0x34, 9, 15, FX_FIRE, 4096 }, { 0x34, 9, 5, FX_FIRE, 4096 },
    { 0x34, 9, 2, FX_SMOKE, 4096 }, { 0x34, 9, 0, FX_SMOKE, 2096 }, { 0x34, 9, 15, FX_SMOKE, 1096 }, { 0x34, 9, 4, FX_SMOKE, 1096 },
    { 0x34, 10, 10, FX_FIRE, 6096 }, { 0x34, 10, 0, FX_FIRE, 8096 }, { 0x34, 10, 5, FX_FIRE, 4096 }, { 0x34, 10, 1, FX_FIRE, 4096 },
    { 0x34, 10, 15, FX_FIRE, 4096 }, { 0x34, 10, 12, FX_FIRE, 4096 },
    { 0x34, 11, 10, FX_SMOKE, 6096 }, { 0x34, 11, 0, FX_SMOKE, 8096 }, { 0x34, 11, 5, FX_SMOKE, 4096 }, { 0x34, 11, 26, FX_SMOKE, 4096 },
    { 0x34, 11, 16, FX_SMOKE, 4096 }, { 0x34, 11, 1, FX_SMOKE, 4096 },
    { 0x34, 17, 10, FX_FIRE, 18096 }, { 0x34, 17, 0, FX_FIRE, 15096 }, { 0x34, 17, 15, FX_FIRE, 9096 }, { 0x34, 17, 5, FX_FIRE, 10096 },
    { 0x34, 17, 1, FX_FIRE, 10096 }, { 0x34, 17, 11, FX_FIRE, 10096 }, { 0x34, 17, 26, FX_FIRE, 15096 }, { 0x34, 17, 23, FX_FIRE, 10096 },
    { 0x34, 17, 20, FX_FIRE, 10096 }, { 0x34, 17, 2, FX_SMOKE, 8096 }, { 0x34, 17, 0, FX_SMOKE, 8096 }, { 0x34, 17, 15, FX_SMOKE, 8096 },
    { 0x34, 17, 4, FX_SMOKE, 8096 }, { 0x34, 17, 26, FX_SMOKE, 8096 },
    { 0x34, 14, 26, FX_SPARK, 6096 }, { 0x34, 14, 26, FX_SPARK, 6096 }, { 0x34, 14, 0, FX_SPARK, 7096 }, { 0x34, 14, 1, FX_SPARK, 7096 },
    { 0x34, 14, 12, FX_SPARK, 5096 }, { 0x34, 14, 13, FX_SPARK, 5096 }, { 0x34, 14, 10, FX_SPARK, 5096 }, { 0x34, 14, 4, FX_SPARK, 5096 },
    { 0x34, 14, 16, FX_SPARK, 5096 }, { 0x34, 14, 1, FX_SMOKE, 4096 }, { 0x34, 14, 12, FX_SMOKE, 4096 }, { 0x34, 14, 4, FX_SMOKE, 4096 },
};

void bk_marks(Enemy *e, int weapon, int box)
{
    int type = types[e->type].type, first = 1;
    if ((weapon == 5 || weapon == 6) && !bk.spray) { // 0x80104a2c
        bk.spray = 1;
        bk.spray_n = 0;
        bk.spray_dir = (int16_t)(angle_to(e, leon_x, leon_z) / 8);
    }
    if (weapon == 16) { // the flamethrower: as a flame round, not again for 45 frames
        if (bk.burns || type == TYPE_GLAST)
            return;
        bk.burns = 45;
        weapon = 10;
    } else if (weapon != 14 && box != 0) { // the grenades only from near
        return;
    }
    if (!e->pose_valid)
        update_pose(e);
    for (unsigned k = 0; k < sizeof(weapon_marks) / sizeof(weapon_marks[0]); k++) {
        const WeaponMark *m = &weapon_marks[k];
        if (m->type != type || m->weapon != weapon)
            continue;
        if (m->fx == FX_SPARK) {
            int x = 128 - rnd(), y = (first ? -472 : 128) - rnd(), z = 128 - rnd();
            bk_effect(e, 6, 0, m->size + rnd() * 8, e->dir / 8, m->part, x, y, z);
        } else {
            bk_effect(e, m->fx == FX_FIRE ? 5 : 4, m->fx == FX_FIRE ? 4 : 0xF, m->size + rnd() * 4, e->dir / 8, m->part, 0, 0, 0);
        }
        first = 0;
    }
}
