// re2ds - people: Marvin, Ben, Irons and the others, and the lab's machines.
#include <nds.h>
#include <stdint.h>

#include "person.h"
#include "anim.h"
#include "embryo.h"
#include "enemy.h"
#include "game.h"
#include "kinds.h"
#include "partner.h"
#include "pose.h"
#include "script.h"
#include "state.h"
#include "zombie.h"
#include "zombie_hit.h"

// machines of the lab the scripts set like enemies (0x3e a column in 60D,
// 0x3f an apparatus in 608 / 611): they only play their animation
#define ST_PROP 30

// Marvin's skin (0x80059738 at the start, then 0x80059d0c / 0x8005a0f0 every tick): flag 0x200 fades it
// into a zombie's and goes out when that is done (the scene waits for it), 0x100 shows it at once, and so
// does either of them at the start.
void marvin_turns(Enemy *e)
{
    int start = e->zombified == TURN_START;
    if (start)
        e->zombified = 0;
    if ((e->flags & 0x100) || (start && (e->flags & 0x200)))
        e->zombified = TURN_TICKS;
    else if ((e->flags & 0x200) && e->zombified < TURN_TICKS)
        e->zombified++;
    e->flags &= ~(e->zombified >= TURN_TICKS ? 0x300 : 0x100);
}

// ---------------------------------------------------------------- Ben and the embryo (301)
// Room 301, Leon A, event 4: the embryo in Ben (type 0x27 variant 1) waits unseen until bit 0 of
// its member 0x17 is set (function 27). Then Ben gets routine 8 (0x80063184): the room's move 0
// for him, 175 keys, while his chest beats and bulges (the shapes in his model) and blood comes;
// from key 40 / 50 on his clothes and his head are bloody, from key 51 the chest tears open, and
// at key 70 the embryo comes out of it. Room 300 has Irons (0x40) dead, his chest open (flag
// 0x200); 301 shows Ben so once it is over. Irons' own scene (0x8006284c) is Claire's.
static void chest_blood(const Enemy *e, int sub, int size, int x, int y, int z, int turn)
{
    const int32_t local[3] = { x, y, z };
    int32_t p[3];
    bone_point(e, 0, local, &p[0], &p[1], &p[2]);
    game_enemy_effect(0, sub, p[0], p[1], p[2], size / 64, (e->dir / 8 + turn) & 0xFFF);
}

void chest_spawn(Enemy *e)
{
    int type = types[e->type].type;
    if (type != TYPE_IRONS && type != TYPE_BEN && type != TYPE_BEN2)
        return;
    if (e->flags & 0x200) { // 0x8005905c / 0x80059474
        e->ch_weight = 4096;
        e->ch_open = 1;
        e->ch_blood = 3;
    }
    if (type == TYPE_IRONS)
        e->ch_hand = (e->flags & 0x800) != 0;
    else if (e->flags & 0x100) // 0x8005a844
        e->ch_blood = 3;
}

#define CHEST_DONE 3
static void chest_tick(Enemy *e, int i)
{
    if (e->ch_step == CHEST_DONE)
        return;
    if (e->ch_step == 1) {
        e->ch_step = 2;
        e->anim_set = room_sets[i];
        e->state_set = 1;
        e->anim = 0;
        e->key = 0;
        update_pose(e);
        e->ch_open = 1;
        e->ch_weight = 512;
        e->ch_beat = 5;
        chest_blood(e, 0, 6000, 200, -400, -200, 0);
        chest_blood(e, 0, 6000, 150, -350, -200, 0x800);
    } else if (e->key + 1 < anim_model(e)->anims[e->anim].count) {
        e->key++;
    } else {
        e->ch_step = CHEST_DONE;
        return;
    }
    if (e->key < 42) {
        if (!(e->key & 3)) {
            int n = e->ch_spurts++;
            chest_blood(e, 1, 0xBB8, 200, 30 * n - 400, 15 * n - 200, 0);
            chest_blood(e, 0, 5000, 100, 25 * n - 350, 15 * n - 200, 0x800);
        }
        e->ch_weight += e->ch_beat >= 4 ? 200 : -80;
        if (e->ch_beat-- == 0)
            e->ch_beat = 5;
    }
    if (e->key == 40)
        e->ch_blood |= 1;
    if (e->key == 50)
        e->ch_blood |= 2;
    if (e->key >= 51)
        e->ch_weight = e->ch_weight + 200 > 4096 ? 4096 : e->ch_weight + 200;
    if (e->key >= 36 && e->key < 55 && !(e->key & 3))
        chest_blood(e, 2, 0x1770, 0, 0, 0, 0);
    if (e->key == 70 && embryo_waits(&enemies[1]))
        enemies[1].sub = EC_BREAK;
}

// the partner follows Leon; no script of Leon's gives another one routine 1
static void person_tick(Enemy *e, int i, const EnemyTarget *p, uint32_t d)
{
    if (e->ch_step) {
        chest_tick(e, i);
        return;
    }
    if (i == PARTNER_SLOT && flag_get(FOLLOW_FLAG_ARRAY, FOLLOW_FLAG)) {
        partner_follow(e, i, p, d);
    } else if (i == PARTNER_SLOT && e->following && e->state >= PT_DIE) {
        partner_hurt_tick(e, i); // dead she stays so
    } else {
        if (i == PARTNER_SLOT)
            seen_n = 0;
        if (e->following) {
            e->following = 0;
            e->follow_safe = 0;
            set_anim(e, SET_MAIN, PA_STAND, 0);
        }
        anim_step(e, NULL);
    }
}

static void person_spawn(Enemy *e)
{
    zombie_spawn(e); // the same start: they stand
    set_anim(e, SET_MAIN, 2, 0);
}

const EnemyKind person_kind = {
    .spawn = person_spawn,
    .tick = person_tick,
    .struck = zombie_struck,
    .unmoved = 1,
};

// Machines of the lab the scripts set like enemies: they only play their animation
static void prop_spawn(Enemy *e)
{
    set_anim(e, SET_GAIT, 0, 0);
    e->state = ST_PROP; // >= ST_DYING: never aimed at or hit
}

static void prop_tick(Enemy *e, int i, const EnemyTarget *p, uint32_t d)
{
    (void)i, (void)p, (void)d;
    anim_step(e, NULL);
}

const EnemyKind prop_kind = {
    .spawn = prop_spawn,
    .tick = prop_tick,
    .struck = zombie_struck,
    .unmoved = 1,
    .no_body = 1,
};
