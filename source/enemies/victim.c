// re2ds - Leon in an enemy's move for him: where he is, his blood, who killed him.
#include <nds.h>
#include <stdint.h>

#include "victim.h"
#include "anim.h"
#include "game.h"
#include "grab.h"
#include "state.h"

// A part's own colours (flag 0x80: +0x98 first, +0x9c second, r in the low byte) as one even tint
void tint_mix(uint8_t rgb[3], uint32_t first, uint32_t second)
{
    for (int c = 0; c < 3; c++)
        rgb[c] = (uint8_t)((3 * (first >> 8 * c & 255) + (second >> 8 * c & 255)) / 8);
}

void leon_blood(int part, uint32_t first, uint32_t second)
{
    uint8_t rgb[3];
    tint_mix(rgb, first, second);
    game_player_part_tint(part, rgb);
}

// Leon in the hands of an enemy dies: he is let go first, or main.c would not hear of it
void held_killed(void)
{
    game_player_grabbed(0);
    game_player_killed();
}

// Whoever kills Leon with a scene of its own is named for the death sequence (0x800c79a8 with
// 0x800c77b4 & 0x100); plain blows are not
void credit_kill(const Enemy *e, int later)
{
    game_player_killer((int)(e - enemies), types[e->type].type, later);
}

// Leon in the enemy's move n for him, from the point both moves go from (grab.ax / az / dir)
void victim_pose(const Enemy *e, int n, int key, int16_t dir)
{
    const EnemyType *t = &types[e->type];
    int anim = t->set_start[SET_PLAYER] + n;
    if (t->num_sets <= SET_PLAYER || anim >= t->model.header->num_anims)
        return;
    int count = t->model.anims[anim].count;
    int32_t x, z;
    key = key < count ? key : count - 1;
    grab_place(&t->model, anim, key, &x, &z);
    game_player_pose(&t->model, anim, key, x, z, dir);
}

// The enemy's own move holds the point (FUN_80015534 / FUN_80015658)
void anchor_set(const Enemy *e)
{
    int32_t ox, oz;
    turned_offset(&types[e->type].model, e->anim, e->key, e->dir, &ox, &oz);
    grab.ax = e->x - ox;
    grab.az = e->z - oz;
    grab.dir = e->dir;
}

void anchor_follow(Enemy *e)
{
    int32_t ox, oz;
    turned_offset(&types[e->type].model, e->anim, e->key, e->dir, &ox, &oz);
    e->x = grab.ax + ox;
    e->z = grab.az + oz;
}
