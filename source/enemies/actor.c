// re2ds - actors of a scene: what does not act on its own.
//
// The G forms and the second tyrant (types 0x27, 0x28, 0x2b, 0x2c, 0x30, 0x33;
// docs/enemy-others.md sections 16, 18 and 19). In the scenes the room scripts move
// them with plc_* (that works for every enemy); between the commands, without a
// set flag (sce_em_set byte 9 = 0xff: 301, 219, 603), they play their idle
// animation and nothing else (ACT_STAND). The fights have their own code: em_*,
// ga_*, sut_*, g1_*, gb_*.
#include <nds.h>
#include <stdint.h>

#include "actor.h"
#include "anim.h"
#include "burning.h"
#include "enemy.h"
#include "game.h"
#include "state.h"

static const struct ActorType {
    uint8_t type;
    int16_t hp, hp_easy;        // from the overlay's init (sh 0x156; EASY: 0x800c77b4 & 0x20)
    int8_t idle;                // animation of set 0
} actor_types[] = {
    // the G adult 600 / EASY 450 (0x80100520), G1 500 / 400 (0x801004ac), G2 900 / 750
    // (0x801002f8): the DS had taken the EASY numbers for all
    { 0x27, 1, 1, 0 },          // G embryo
    { 0x28, 600, 450, 0 },      // G adult
    { 0x2b, 10000, 10000, 5 },  // the second tyrant (actor_spawn)
    { 0x2c, 1, 1, 0 },          // the burning arm
    { 0x30, 500, 400, 0 },      // G1
    { 0x33, 900, 750, 0 },      // G2 (B)
};

static const struct ActorType *actor_of(const Enemy *e)
{
    for (unsigned k = 0; k < sizeof(actor_types) / sizeof(actor_types[0]); k++)
        if (actor_types[k].type == types[e->type].type)
            return &actor_types[k];
    return NULL;
}

// An actor as its overlay's init leaves it. A part of a scene never acts on its own, nor do the
// embryo's variants 0 and 1: 303's unseen one (set flag 0x63) stays in state 0, which is empty
// (0x80100664, 0x8010066c)
void actor_spawn(Enemy *e)
{
    const struct ActorType *a = actor_of(e);
    int hp = easy() ? a->hp_easy : a->hp;
    e->hp = hp < 0 ? 32767 : hp;
    e->hp_bonus = 0;            // the zombies' +15 is theirs
    e->floor_y = e->y;
    set_anim(e, SET_GAIT, a->idle, rnd() & 7);
    e->state = ACT_STAND;
}

void actor_bleed(Enemy *e, const Hit *h)
{
    if (e->hp < 32767)
        e->hp -= h->damage;
    game_blood(0, e->x, e->y - 1200, e->z, h->dir, 20, e->floor_y);
}

// The burning clawed arm of 603's scene (Leon B)
static void claw_arm_spawn(Enemy *e) // 0x80100064
{
    actor_spawn(e);
    set_anim(e, SET_GAIT, 0, 0);
    e->burning = 1;
    e->flame_set = FLAMES_2C;
    burn_flames(e, 1);
}

static void claw_arm_tick(Enemy *e, int i, const EnemyTarget *p, uint32_t d) // 0x801000d0: still until the
{
    (void)i, (void)p, (void)d;
    if (!e->sub && e->trigger) // script's member 0x17, its one move, and still again
        e->sub = 1;
    if (e->sub == 1 && anim_step(e, NULL))
        e->sub = 2;
}

static void claw_arm_struck(Enemy *e, int i, const Hit *h)
{
    (void)i;
    actor_bleed(e, h);
}

const EnemyKind claw_arm_kind = {
    .spawn = claw_arm_spawn,
    .tick = claw_arm_tick,
    .struck = claw_arm_struck,
    .spared = actor_stands,
};
