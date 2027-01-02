// re2ds - an enemy holds Leon: the zombies' grab, and who has him.
#include <nds.h>
#include <stdint.h>

#include "grab.h"
#include "anim.h"
#include "assets.h"
#include "enemy.h"
#include "game.h"
#include "kinds.h"
#include "move.h"
#include "script.h"
#include "shadow.h"
#include "state.h"
#include "victim.h"
#include "voice.h"
#include "zombie.h"
#include "zombie_hit.h"

#define P_GRAB_FRONT 0          // grabbed from the front; + 1 struggle, + 2 break free
#define P_GRAB_BACK 3           // from behind
#define P_DIE_BACK 0x0F

#define A_CR_GRAB 0x0E          // grabs Leon's leg; + 1 bites (loops), + 2 lets go

#define CR_BITE_KEY 1           // table 0x80100014: key 1, 5 (x1.5: 7 HP)
#define CR_BITE_DAMAGE 5
#define CR_STOMP_KEY 22         // of A_CR_GRAB + 2: Leon's foot on its head (part 8 off)
#define CR_KICK_KEY 27          // ... Ada's kick
#define SND_KICK 8

#define BITE_KEY 16             // keyframe of the bite (table 0x80100014)
#define BITE_DAMAGE 20          // before the PS1's x1.5 (FUN_8003cf38): 30 HP
#define STRUGGLE 148            // -2 per frame, -5 more per frame with a key pressed

Grab grab = { .enemy = -1 };

// Grab Leon: he must be within +-45 degrees in front (two +-22.5 degree cones
// for the arms, FUN_800150f8), closer than 1200, and nobody else holds him.
// Every zombie grab needs Leon's floor level (obj+0x106, -y / 1800: chase 0x80101884, lunge
// 0x801020cc, crawler 0x80102e88 / 0x80103a34, dive 0x801044ac, turn 0x801045a8, hit
// 0x801058e8). The PS1 takes it from the spawn's byte 6, which is -y / 1800 for every zombie
// of disc 1. (floor_y is not kept for zombies.)
int can_grab(const Enemy *e, const EnemyTarget *p, uint32_t d)
{
    return d < GRAB_DISTANCE && grab.enemy < 0 && p->can_grab && same_level(e, p) &&
           arms_reach(e, p);
}

// Leon's first animation of the grab (zombie set 2): 0 from the front, 3
// from behind; a crawler at his leg 6 / 10 (FUN_8010ae98, table at its
// 0x8010cd50 + 8). + 1 he struggles, + 2 he breaks free.
#define P_CR_STOMP 9            // then he stamps on the crawler's head
static int grab_first(void)
{
    return grab.crawler ? (grab.back ? 10 : 6) : (grab.back ? P_GRAB_BACK : P_GRAB_FRONT);
}

void start_grab(Enemy *e, int i, const EnemyTarget *p)
{
    const Model *m = &types[e->type].model;
    e->state = ST_GRAB;
    e->sub = 1;
    e->standing = 0;
    e->dir = angle_to(e, p->x, p->z); // turns to Leon at once
    grab.crawler = is_crawler(e);
    set_anim(e, SET_MAIN, grab.crawler ? A_CR_GRAB : A_GRAB, 0);
    grab.enemy = i;
    grab.dir = e->dir;
    // from behind if Leon looks the same way as the zombie (FUN_800152b0)
    grab.back = ((p->dir - e->dir + 8192) & 32767) < 16384;
    // anchor: the zombie's position minus its own animation offset
    grab.ax = grab.az = 0;
    int32_t ox, oz;
    grab_place(m, e->anim, e->key, &ox, &oz);
    grab.ax = e->x - ox;
    grab.az = e->z - oz;
    grab.step = 1;
    grab.anim = types[e->type].set_start[SET_PLAYER] + grab_first();
    grab.key = 0;
    game_player_grabbed(1);
    game_player_voice((rnd() & 1) ? 2 : 0);
    moan(e, (rnd() & 1) ? SND_MOAN : SND_MOAN + 1);
}

// Leon's side of the grab (FUN_8010a8f8 front / back, FUN_8010b3a4 dying)
void grab_player(const Enemy *e)
{
    const EnemyType *t = &types[e->type];
    const Model *m = &t->model;
    int base = t->set_start[SET_PLAYER];
    int count = m->anims[grab.anim].count;
    switch (grab.step) {
    case 1: // grabbed
        if (++grab.key >= count) {
            grab.anim = base + grab_first() + 1;
            grab.key = 0;
            grab.step = 3;
        }
        break;
    case 3: // struggles
        grab.key = (grab.key + 1) % count;
        break;
    case 4: // breaks free
        grab.anim = base + grab_first() + 2;
        grab.key = 0;
        grab.step = 5;
        break;
    case 5:
        if (++grab.key >= count) {
            if (grab.crawler) { // free: he stamps on its head, from behind turned round
                grab.anim = base + P_CR_STOMP;
                grab.key = 0;
                grab.back = 0;
                grab.step = 8;
                break;
            }
            grab.enemy = -1;
            game_player_grabbed(0);
            return;
        }
        break;
    case 8:
        if (++grab.key >= count) {
            grab.enemy = -1;
            game_player_grabbed(0);
            return;
        }
        break;
    case 6: // dies
        grab.anim = base + (grab.back ? P_DIE_BACK : P_DIE_FRONT);
        grab.key = 0;
        grab.step = 7;
        game_player_voice(3);
        break;
    case 7:
        if (grab.key + 1 >= count) {
            game_player_died();
            return;
        }
        grab.key++;
        break;
    }
    int32_t x, z;
    grab_place(m, grab.anim, grab.key, &x, &z);
    // front: Leon faces the zombie; from behind he looks the same way
    int16_t pdir = grab.back ? grab.dir : (grab.dir + 16384) & 32767;
    game_player_pose(m, grab.anim, grab.key, x, z, pdir);

    // blood at his neck (part 8): a splash per bite, spurts while he dies
    // (FUN_8001b8fc 0x17d0 / 0xbd0 in FUN_8010a8f8 and FUN_8010b3a4)
    if (grab.step == 3 && grab.key == 15) {
        int16_t dir = pdir + (rnd() * 2 + (grab.back ? 0x800 : 0) - 0x100) * 8;
        game_blood(0, x, e->y - 2200, z, dir, 30, e->y);
        game_blood(2, x, e->y - 2200, z, dir + 0x800, 20, e->y);
    } else if (grab.step == 7 && grab.key >= 41 && grab.key <= 98 && !(grab.key & 1)) {
        int32_t y = e->y - 2200 + (grab.key - 41) * 30;
        game_blood(1, x, y, z, rnd() << 7, 15 + (rnd() & 7), e->y);
    } else if (grab.step == 7 && grab.key >= 100 && grab.key < 105) {
        game_blood(0, x, e->y - 300, z, rnd() << 7, 8, e->y);
        leon_blood(8, 64, 0x202030); // 0x8010b574
        leon_blood(0, 128, 0x101030);
    }
}

// The zombie that holds Leon is shot down or taken away: he is free, unless his own part (the push,
// the stamp, his death) is under way, which goes on without it (grab_player)
void grab_reset(void) { grab.enemy = -1; }

void grab_lost(int slot)
{
    if (grab.enemy != slot || (grab.step >= 4 && is_zombie(&enemies[slot])))
        return;
    grab.enemy = -1;
    if (game_player_hp() < 0)
        held_killed();
    else
        game_player_grabbed(0);
}

void grab_zombie(Enemy *e, int i, int pressed)
{
    const Model *m = &types[e->type].model;
    int32_t x, z;
    switch (e->sub) {
    case 1: // grabs
        if (anim_step(e, NULL)) {
            set_anim(e, SET_MAIN, (grab.crawler ? A_CR_GRAB : A_GRAB) + 1, 0);
            grab.struggle = STRUGGLE;
            e->sub = 3;
        }
        break;
    case 3: // bites
        anim_step(e, NULL);
        if (grab.step == 3) {
            grab.struggle -= 2 + (pressed ? 5 : 0);
            if (grab.struggle < 0) {
                e->sub = 4;
                grab.step = 4;
                break;
            }
        }
        if (e->key == (grab.crawler ? CR_BITE_KEY : BITE_KEY)) {
            sound_at(e, SND_BITE);
            // the crawler's bite never kills (0x80102888: the crawler bit as second argument)
            int r = grab.crawler ? game_player_damage_spare(CR_BITE_DAMAGE) : game_player_damage(BITE_DAMAGE);
            if (r == 1) {         // down to 0 HP the first time: he tears free
                e->sub = 4;
                grab.step = 4;
            } else if (r == 2) {  // dead: keeps eating
                e->sub = 9;
                grab.step = 6;
                credit_kill(e, 0);
            }
        }
        break;
    case 4: // pushed away (a crawler: shaken off, and Leon stamps on it)
        set_anim(e, SET_MAIN, (grab.crawler ? A_CR_GRAB : A_GRAB) + 2, 0);
        e->sub = grab.crawler ? 7 : 5;
        break;
    case 7: // 0x801025a4 sub 5 of a crawler: part 8 comes off at key 22, dead at the end
        if (anim_step(e, NULL)) {
            e->hp = -1;
            e->sub = 6;
        } else if (game_player_type() == PLAYER_ADA) { // later, another sound, the head stays (0x80102abc)
            if (e->key == CR_KICK_KEY)
                sound_at(e, SND_KICK);
        } else if (e->key == CR_STOMP_KEY) {
            e->hide_bones |= 1 << BONE_HEAD;
            blood_burst(e, (e->dir + 16384) & 32767, 300);
            sound_at(e, SND_STOMP);
        }
        break;
    case 6: // dead, until Leon's stamp is over
        if (grab.enemy != i) {
            e->state = ST_DEAD;
            start_pool(e, i);
            return;
        }
        break;
    case 5: { // staggers back; from key 7 on it has let go and collides
        int32_t x0, z0;
        turned_offset(m, e->anim, e->key, e->dir, &x0, &z0);
        int done = anim_step(e, NULL);
        if (e->key == 3)
            tear_arm(e);
        if (e->key < 7) {
            grab_place(m, e->anim, e->key, &x, &z);
            e->x = x;
            e->z = z;
        } else {
            turned_offset(m, e->anim, e->key, e->dir, &x, &z);
            // and 30 a frame more, away from him (0x80102c10)
            int32_t dx = x - x0 - ((30 * cosLerp(e->dir)) >> 12), dz = z - z0 + ((30 * sinLerp(e->dir)) >> 12);
            if (!game_blocked(e->x, e->z, e->x + dx, e->z, e->y))
                e->x += dx;
            if (!game_blocked(e->x, e->z, e->x, e->z + dz, e->y))
                e->z += dz;
            if (e->key == 22 && ((rnd() >> (rnd() & 3)) & 15) != 2) { // 15 in 16 go down (0x80102c48)
                topple(e, 1, 20);
                return;
            }
            if (e->key < 25)
                knock_others(e, i);
        }
        if (done) {
            if (grab.enemy == i && grab.step < 4)
                grab.enemy = -1;
            enter_state(e, ST_LURK);
        }
        return;
    }
    case 9: // eats the body
        anim_step(e, NULL);
        break;
    }
    if (e->sub != 5) {
        grab_place(m, e->anim, e->key, &x, &z);
        e->x = x;
        e->z = z;
    }
}
