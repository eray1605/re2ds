// re2ds - what fire and acid do to an enemy.
#include <nds.h>
#include <stdint.h>

#include "burning.h"
#include "g_adult.h"
#include "game.h"
#include "pieces.h"
#include "pose.h"
#include "state.h"
#include "voice.h"
#include "zombie.h"
#include "zombie_hit.h"

static const struct { uint8_t bone; int16_t up; uint8_t size; } flame_parts[4][3] = {
    { { 0, 200, 10000 / 64 }, { BONE_HEAD, 0, 5000 / 64 }, { 3, 200, 5096 / 64 } },
    { { 0, 0, 10000 / 64 }, { 3, 200, 5000 / 64 }, { 6, -200, 5096 / 64 } },
    // 603's burning arm (type 0x2c, 0x8010014c): sub 1; the third sits 100 behind its part
    { { 0, 0, 0x1600 / 64 }, { 1, 500, 0x1600 / 64 }, { 2, 0, 0x1200 / 64 } },
    // FUN_8010634c, the grenade's and the rocket's: two
    { { 0, 200, 10000 / 64 }, { 3, 200, 5096 / 64 }, { 0, 0, 0 } },
};

void burn_flames(Enemy *e, int start)
{
    int i = (int)(e - enemies);
    if (!e->pose_valid)
        update_pose(e);
    if (start)
        e->flames_out = 0;
    for (int k = 0; k < 3; k++) {
        int bone = flame_parts[e->flame_set][k].bone;
        int handle = FIRE_FX + i * 3 + k;
        if (!flame_parts[e->flame_set][k].size)
            continue;
        if (bone >= types[e->type].model.header->num_bones || (k && (e->hide_bones >> bone & 1)) || (!start && (e->flames_out >> k & 1))) {
            game_enemy_effect_end(handle);
            continue;
        }
        int own = e->flame_set == FLAMES_2C;
        const int32_t local[3] = { 0, flame_parts[e->flame_set][k].up, own && k == 2 ? -100 : 0 };
        int32_t x, y, z;
        bone_point(e, bone, local, &x, &y, &z);
        int32_t water = game_effect_water(x, z);
        if (water && water < y) { // handler 25 (0x8001f3ec): this flame is out; the zombie stays charred and goes on losing HP
            e->flames_out |= 1 << k;
            game_enemy_effect_end(handle);
        } else if (start)
            game_enemy_effect_at(handle, 5, own ? 1 : 3, x, y, z, flame_parts[e->flame_set][k].size, e->dir / 8);
        else
            game_enemy_effect_move(handle, x, y, z);
    }
}

void zombie_burn(Enemy *e, int charred)
{
    if (e->burning == 1)
        return;
    e->burning = 1;
    e->charred = charred;
    e->flame_set = rnd() & 1;
    burn_flames(e, 1);
}

// FUN_8010634c: the grenade or the rocket leaves it charred with two flames; they cost it nothing
void grenade_burns(Enemy *e)
{
    if (e->burning == 1)
        return;
    e->burning = 2;
    e->charred = 1;
    e->flame_set = FLAMES_GRENADE;
    burn_flames(e, 1);
}

// FUN_80106250: an acid round eats at it. Fumes (core effect 4 sub 0xf) at the chest, an arm and the
// hips, those parts dark and yellow (acid_colour). It loses 1 HP every 8 frames like a burning one,
// but at its own pace, and sways (burn_drain).
void zombie_acid(Enemy *e)
{
    e->acid = 1;
    ga_effect(e, 0, 4, 0x0F, 6000, 0, 0, 0);
    if (!(e->hide_bones >> 12 & 1))
        ga_effect(e, 12, 4, 0x0F, 4000, 0, 0, 0);
    if (!(e->hide_bones >> 3 & 1))
        ga_effect(e, 3, 4, 0x0F, 4000, 0, 0, 0);
}

// Parts melt (part flag 0x10, 0x800282dc): for so many ticks each triangle's first corner runs
// further down (melt_lists), then they drop off and are gone when they touch the floor (0x80028098)
static void zombie_melts(Enemy *e, uint16_t mask, int ticks, int gain)
{
    mask &= (uint16_t)~e->hide_bones;
    if (!mask)
        return;
    e->melted |= mask;
    e->melt_ticks = (uint8_t)ticks;
    e->melt_gain = (uint8_t)gain;
    e->drip = 0;
    e->drip_floor = e->y;
    for (int b = 0; b < 16; b++)
        if (mask >> b & 1)
            ga_effect(e, b, 4, 0x0F, ticks > 30 ? 3000 : 4000, 0, 0, 0);
}

void melt_tick(Enemy *e)
{
    e->drip += e->melt_gain;
    e->drip_floor = e->y;
    if (--e->melt_ticks)
        return;
    uint16_t mask = e->melted & (uint16_t)~e->hide_bones;
    if (!mask)
        return;
    Piece *pc = drop_parts(e, mask, 0, 0, 0, 30);
    piece_lies(pc, e);
    pc->goes = 2;
}

// The recoil from the first acid round (0x80105d50): half the time a forearm and its hand melt
// off, the other arm (0x20 / 0x40) counts as whole again
void acid_arm(Enemy *e)
{
    if (rnd() & 1)
        return;
    int s = rnd(), side12 = (s >> (rnd() & 3)) & 1;
    if (types[e->type].model.header->num_bones < 15)
        return;
    e->lost_arms = side12 ? ARM_12 : (e->lost_arms | ARM_9);
    zombie_melts(e, side12 ? 0x6000 : 0x0C00, 50, 5);
}

// It dies of acid (0x80108660): half the time the head melts, and it will not crawl on (0x80108890)
void acid_dies(Enemy *e)
{
    zombie_acid(e);
    if (rnd() & 1) {
        zombie_melts(e, 1 << BONE_HEAD, 30, 10);
        e->crawl_after = 0;
    }
}

// the chase and the lunge (0x80101d50 / 0x80102440): 1 if it burnt to death
int burn_drain(Enemy *e)
{
    if (e->acid) // 0x80101e38 / 0x801024ec: it sways
        e->dir = (e->dir + (64 - rnd() / 2) * 8) & 32767;
    if ((e->burning != 1 && !e->acid) || (++e->burn_tick & 7))
        return 0;
    int s = rnd();
    s = (s >> (rnd() & 3)) & 1;
    e->dir = (e->dir + (64 - s * 128) * 8) & 32767;
    if (--e->hp >= 0)
        return 0;
    fall(e, 1); // routine 3 with the flame or the acid round's death (0x80108470)
    if (e->acid)
        acid_dies(e);
    sound_at(e, (rnd() & 1) ? SND_MOAN + 3 : SND_MOAN + 1);
    return 1;
}
