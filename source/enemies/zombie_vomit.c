// re2ds - zombies that cannot reach Leon spit at him.
#include <nds.h>
#include <stdint.h>
#include <string.h>

#include "zombie_vomit.h"
#include "anim.h"
#include "enemy.h"
#include "game.h"
#include "grab.h"
#include "kinds.h"
#include "move.h"
#include "partner.h"
#include "pose.h"
#include "state.h"
#include "voice.h"
#include "zombie.h"

#define A_VOMIT 0x11            // state 14: effect 10 and sound 5 at key 10
#define VOMIT_KEY 10
#define VOMIT_COOL 60           // obj+0x23e: frames before the next one

// the zombies' vomit in flight (vomit_tick, below)
#define MAX_VOMIT 8
#define VOMIT_FX 0xD0           // roomfx numbers VOMIT_FX + k
#define VOMIT_SPEED 48
#define VOMIT_GRAVITY 11
#define VOMIT_RADIUS 500
#define VOMIT_DAMAGE 5
#define VOMIT_LIFE 23           // the effect's frames
#define SND_SPLASH 6            // 0x03060001
typedef struct {
    uint8_t on, wave, wait, age;
    int8_t from;                // the zombie's slot
    int16_t dir;                // RE2 units
    int32_t run, drop, vy;      // the way from its head
} Vomit;
static Vomit vomit[MAX_VOMIT];

// State 14 (0x80104cb4; the chase and the lunge decide it, 0x80101700 / 0x80101f90): it
// vomits. At Leon within 2000 and within 45 degrees in front, on another floor level
// (obj+0x106), nobody holding him; or at the partner, when it is one of the three nearest
// she sees (obj+0x1f4, 0x80060d18), within 2000 and +-0x100 of its facing. obj+0x23e must be
// 0. It stands and plays animation 0x11; at key 10 the room's effect 10 (0x0a001000) leaves
// its head (part matrix + 0x5a8 = 72 + 8 * 172), sound 5. At the end back to lurking,
// obj+0x23e = 60. (Player kind 15 needs no other level: Leon never is that.)
int zombie_vomits(Enemy *e, int i, const EnemyTarget *p, uint32_t d)
{
    if (!is_zombie(e) || e->vomit_cool)
        return 0;
    int at_her = 0;
    const Enemy *her = &enemies[PARTNER_SLOT];
    for (int k = 0; k < seen_n; k++)
        at_her |= seen[k] == i && seen_d[k] < 2000 && in_cone(e, her->x, her->z, 0x100);
    if (!at_her && (d >= 2000 || same_level(e, p) || grab.enemy >= 0 || !in_cone(e, p->x, p->z, 0x200)))
        return 0;
    enter_state(e, ST_VOMIT);
    e->speed = 0;
    set_anim(e, SET_MAIN, A_VOMIT, 0);
    return 1;
}

// is (x, y, z) in the body standing at (bx, by, bz)? *over: above or below it at all
static int vomit_meets(int32_t x, int32_t y, int32_t z, int32_t bx, int32_t by, int32_t bz, int *over)
{
    float dx = (float)(x - bx), dz = (float)(z - bz);
    int near = dx * dx + dz * dz < (float)VOMIT_RADIUS * VOMIT_RADIUS;
    if (over)
        *over = near;
    return near && y <= by && y >= by - 1800;
}

static void vomit_start(Enemy *e, int wave, int dir_re2)
{
    int k = 0;
    while (k < MAX_VOMIT && vomit[k].on)
        k++;
    if (k == MAX_VOMIT)
        return;
    Vomit *v = &vomit[k];
    memset(v, 0, sizeof(*v));
    v->on = 1;
    v->from = (int8_t)(e - enemies);
    v->wave = (uint8_t)wave;
    v->wait = wave ? 4 : 5; // acts at count 4; the copies start at 1 (0x8001fa60)
    v->dir = (int16_t)dir_re2;
    v->vy = 0;
    static const int32_t head[3] = { 0, 0, 0 };
    int32_t x, y, z;
    bone_point(e, BONE_HEAD, head, &x, &y, &z);
    game_enemy_effect_at(VOMIT_FX + k, 10, 0, x, y, z, 0x1000 / 64, dir_re2);
}

// The vomit in flight: 48 a frame along the throw, 11 a frame faster down, from the head it
// goes on following (effect flag 0x800). Handler 31 (0x8001f97c) waits 4 frames and sends
// the next wave, four in all; from then on handler 53 (0x800214c0) hurts Leon or the partner
// within 500 and inside the body's height (FUN_80043f94(point, 500, 5): 5, x1.5 for Leon,
// the light reaction, sound 6; it flies on, but he cannot be hit again while he reels). On
// the floor handler 51 (0x80021374): sound 6 and the splash 0x030f1400. Its frames last 23.
void vomit_reset(void) { memset(vomit, 0, sizeof(vomit)); }

void vomit_tick(const EnemyTarget *p)
{
    for (int k = 0; k < MAX_VOMIT; k++) {
        Vomit *v = &vomit[k];
        if (!v->on)
            continue;
        Enemy *e = &enemies[v->from];
        if (!present(e) || ++v->age > VOMIT_LIFE) {
            v->on = 0;
            game_enemy_effect_end(VOMIT_FX + k);
            continue;
        }
        v->run += VOMIT_SPEED;
        v->drop += v->vy;
        v->vy += VOMIT_GRAVITY;
        static const int32_t head[3] = { 0, 0, 0 };
        int32_t x, y, z;
        bone_point(e, BONE_HEAD, head, &x, &y, &z);
        x += (v->run * cosLerp(v->dir * 8)) >> 12;
        z -= (v->run * sinLerp(v->dir * 8)) >> 12;
        y += v->drop;
        game_enemy_effect_move(VOMIT_FX + k, x, y, z);
        if (v->wait) {
            if (--v->wait == 0 && v->wave < 3)
                vomit_start(e, v->wave + 1, v->dir);
            continue;
        }
        Enemy *her = &enemies[PARTNER_SLOT];
        int under_leon = 0;
        if (vomit_meets(x, y, z, p->x, p->y, p->z, &under_leon) && !p->dead && p->can_grab) {
            sound_at(e, SND_SPLASH);
            if (game_player_damage(VOMIT_DAMAGE) == 2)
                game_player_killed();
            else
                game_player_hurt(0);
        } else if (her->active && her->following && her->state < PT_DIE && !her->follow_safe &&
                   vomit_meets(x, y, z, her->x, her->y, her->z, NULL)) {
            sound_at(e, SND_SPLASH);
            partner_bitten(e, VOMIT_DAMAGE);
        } else {
            // the floor under it (FUN_8004c348): the zombie's, or Leon's when he is below
            int32_t floor = under_leon && p->y > e->y ? p->y : e->y;
            if (y >= floor) {
                sound_at(e, SND_SPLASH);
                game_enemy_effect(3, 0x0F, x, floor, z, 0x1400 / 64, 0);
                v->on = 0;
                game_enemy_effect_end(VOMIT_FX + k);
            }
        }
    }
}

void vomit_state(Enemy *e)
{
    if (e->key == VOMIT_KEY && e->pose_valid) {
        vomit_start(e, 0, e->dir / 8);
        sound_at(e, 5);
    }
    if (anim_step(e, NULL)) {
        enter_state(e, ST_LURK);
        e->vomit_cool = VOMIT_COOL;
    }
}
