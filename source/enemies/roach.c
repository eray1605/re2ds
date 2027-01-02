// re2ds - cockroaches.
//
// The cockroaches of the sewer pipe (type 0x29, room 40B: 24 of them; overlay
// docs/enemy-others.md section 15). They crawl on the inside of the round
// pipe - the overlay has its axis built in: along x at z -0x6270, y -0x708,
// radius 0x708 - and from its upper half jump at Leon (mode 2, 0x8010088c),
// cling to a place on one of his parts (mode 3, 90 + rand / 16 ticks, faster
// while he struggles) and fall off (mode 4). That holds him (his routine 5,
// 0x801016b4) but takes no health; when many have clung for long, one more
// kills him at once. Any hit kills one, and so does his foot.
#include <math.h>
#include <nds.h>
#include <stdint.h>
#include <stdlib.h>
#include <string.h>

#include "roach.h"
#include "anim.h"
#include "enemy.h"
#include "game.h"
#include "kinds.h"
#include "move.h"
#include "state.h"
#include "victim.h"
#include "voice.h"

// further down
static void roach_splash(Enemy *e, int id, int sub, int size);

// where they cling (0x80101b54): Leon's part, the place on it, how it is turned there
const int16_t roach_place[32][7] = {
    { 8, 245, -306, 10, 0, 2048, -1024 }, { 8, 97, -316, -106, 9017, -546, -4165 },
    { 8, -43, -253, 50, 7998, -41, -4835 }, { 1, 150, -569, -102, 460, 2000, 3426 },
    { 1, 207, -169, 90, 3906, 2160, 2976 }, { 1, 134, -168, -194, 3546, 2160, 2846 },
    { 1, 182, 0, -40, 284, 2286, 3036 }, { 2, 125, 353, 90, 143, 1460, 3046 },
    { 3, 60, 279, -30, 29, 2100, 3044 }, { 5, 120, 256, 80, 269, 1580, 2882 },
    { 6, 47, 136, -100, 69, 2522, 3052 }, { 9, -23, 230, -116, 3515, 3416, 2876 },
    { 10, 80, -30, -50, 285, 3356, 3486 }, { 11, -30, -30, -50, 133, 3576, 3197 },
    { 12, -14, -20, -70, 0, 2866, 190 }, { 13, 19, -4, 40, 1280, 1126, 1876 },
    { 13, 82, 206, 37, 1849, 36, 960 }, { 0, -208, -674, 65, 2319, 1842, 1139 },
    { 0, -202, -314, -74, 1769, 1842, 999 }, { 1, -177, -14, 162, 2689, 1842, 959 },
    { 2, 163, -14, -58, 3992, 3468, 3095 }, { 3, -180, -194, -8, 4, 162, 2945 },
    { 4, -1, -354, -23, 64, 3678, 3088 }, { 6, -213, -354, 47, 3851, 4058, 3049 },
    { 7, -23, -354, 47, 226, 4058, 3039 }, { 10, 33, -354, 47, 4031, 4058, 3379 },
    { 13, -34, -214, 35, 55, 4058, 3119 }, { 1, -153, -214, -237, 405, 3378, 3409 },
    { 1, 8, -214, 226, 545, 798, 2529 }, { 8, 245, -306, 10, 0, 2048, -1024 },
    { 8, 97, -316, -106, 9017, -546, -4165 }, { 8, -43, -253, 50, 7998, -41, -4835 },
};
RoachSwarm roach;

// put on the pipe at its angle (obj+0x218: 0 = its side to +z, 0x400 the top, 0xc00 the bottom)
static void roach_on_pipe(Enemy *e)
{
    int a = e->turned & 4095;
    e->z = RO_PIPE_Z + ((RO_PIPE_R * cosLerp(a * 8)) >> 12);
    e->y = RO_PIPE_Y - ((RO_PIPE_R * sinLerp(a * 8)) >> 12);
    e->roll = (int16_t)(((a - 0xC00) * 8) & 32767); // upright at the bottom
    e->tilt = 0;
}

// ... at the angle of its place (0x8010180c)
static void roach_to_pipe(Enemy *e)
{
    int dz = e->z - RO_PIPE_Z, dy = e->y - RO_PIPE_Y;
    e->turned = (int16_t)((int)(atan2f((float)-dy, (float)dz) * 2048.0f / 3.14159265f) & 4095);
    roach_on_pipe(e);
}

static void roach_reset(void) { memset(&roach, 0, sizeof(roach)); }

static void roach_spawn(Enemy *e)
{
    e->hp = 10;
    e->floor_y = 0;
    e->dir = rnd() << 7;
    e->hide_bones = RO_WINGS;
    roach_to_pipe(e);
    set_anim(e, SET_GAIT, 1, 0);
    new_state(e, RO_IDLE);
}

static void roach_leaves(Enemy *e) // its place on him is free again
{
    if (e->ro_place)
        roach.taken &= ~(1u << (e->ro_place - 1));
    e->ro_place = 0;
}

// off him; the last one lets him go
static void roach_off(void)
{
    if (roach.on && --roach.on == 0 && roach.holds) {
        roach.holds = 0;
        game_player_grabbed(0);
    }
}

// the place on Leon it flies to
static void roach_goal(const Enemy *e, int32_t at[3])
{
    const int16_t *r = roach_place[(e->ro_place - 1) & 31];
    const int32_t local[3] = { r[1], r[2], r[3] };
    game_effect_place(0x80 | r[0], 0, local, at);
}

static void roach_fly(Enemy *e, const EnemyTarget *p)
{
    int32_t at[3];
    switch (e->sub) {
    case 0: { // takes a free place, spreads its wings
        sound_at(e, 3);
        int n = rnd() >> 3;
        for (int k = 0; k < 32 && (roach.taken >> n & 1); k++)
            n = k < 31 ? rnd() >> 3 : 0;
        while (n < 31 && (roach.taken >> n & 1))
            n++;
        roach.taken |= 1u << n;
        e->ro_place = (uint8_t)(n + 1);
        e->hide_bones = 0;
        e->timer = e->timer2 = 0;
        e->speed = e->vspeed = e->ro_gain = 0;
        set_anim(e, SET_GAIT, 2, 0);
        e->sub = 1;
        break;
    }
    case 1:
        if (anim_step(e, NULL)) { // upright, faces him, and off
            e->roll = e->tilt = 0;
            e->dir = angle_to(e, p->x, p->z);
            set_anim(e, SET_GAIT, 3, 0);
            e->sub = 2;
        }
        break;
    default: {
        anim_step(e, NULL);
        if (++e->timer2 == 16) {
            e->timer2 = 0;
            sound_at(e, 3);
        }
        float dz = (float)(RO_PIPE_Z - e->z), dy = (float)(RO_PIPE_Y - e->y), r = sqrtf(dz * dz + dy * dy);
        if (r > RO_PIPE_R) { // at the wall: slides along it, or stays there when its time is up
            if (e->ro_clung || e->timer >= 90) {
                e->ro_clung = 0;
                e->hide_bones = RO_WINGS;
                roach_leaves(e);
                roach_to_pipe(e);
                set_anim(e, SET_GAIT, 1, 0);
                new_state(e, RO_IDLE);
                break;
            }
            e->z = RO_PIPE_Z - (int32_t)(dz * RO_PIPE_R / r);
            e->y = RO_PIPE_Y - (int32_t)(dy * RO_PIPE_R / r);
            e->vspeed = 0;
        }
        if (e->timer < 90)
            e->timer++;
        roach_goal(e, at);
        int64_t gx = e->x - at[0], gz = e->z - at[2];
        if (gx * gx + gz * gz < 200 * 200 && abs(e->y - at[1]) < 200) {
            e->ro_clung = 1;
            roach.on++;
            if (p->can_grab || roach.holds) {
                const EnemyType *t = &types[e->type];
                if (!roach.holds)
                    game_player_grabbed(1);
                roach.holds = 1;
                roach.move = roach.key = 0;
                game_player_voice(1); // 0x4000001
                if (t->num_sets > SET_PLAYER)
                    game_player_pose(&t->model, t->set_start[SET_PLAYER], 0, p->x, p->z, p->dir);
                if (roach.count > 225 && !roach.killed) {
                    roach.killed = 1;
                    roach.holds = 0;
                    game_player_damage(500);
                    held_killed();
                }
            }
            new_state(e, RO_CLING);
            break;
        }
        if (!e->ro_clung && e->timer < 90) {
            int diff = ((angle_to(e, at[0], at[2]) - e->dir + 16384) & 32767) - 16384;
            e->dir = (e->dir + (diff > 64 * 8 ? 64 * 8 : diff < -64 * 8 ? -64 * 8 : diff)) & 32767;
            int v = at[1] - (e->y + e->vspeed);
            e->vspeed = (int16_t)(v > 100 ? 100 : v < -100 ? -100 : v);
        } else {
            e->vspeed++; // has lost him: down
        }
        e->y += e->vspeed;
        if (e->speed < 200)
            e->speed += e->ro_gain++;
        e->x += (e->speed * cosLerp(e->dir)) >> 12;
        e->z -= (e->speed * sinLerp(e->dir)) >> 12;
        break;
    }
    }
}

// falls (0x8010105c, 0x801013f8): 1 when it is down
static int roach_drops(Enemy *e)
{
    e->timer += 2;
    e->vspeed += e->timer;
    e->y += e->vspeed;
    if (e->y < 0)
        return 0;
    e->y = 0;
    return 1;
}

static void roach_tick(Enemy *e, int i, const EnemyTarget *p, uint32_t d)
{
    (void)i;
    if (e->ro_late && --e->ro_late == 0)
        roach_splash(e, 6, 0, 0xC00);
    if (e->state <= RO_JUMP) {
        if (e->x > -0x1C84)
            e->x = -0x1C84;
        if (e->x < -0x6978)
            e->x = -0x6978;
        if (d < 0x226 && p->y - 32 < e->y && (p->noise & (NOISE_WALK | NOISE_RUN)) && !p->dead) {
            roach_leaves(e); // under his foot (0x8010018c)
            e->hp = -1;
            new_state(e, ST_DYING);
            e->sub = 4;
        } else if (roach.killed && e->state != RO_JUMP) {
            new_state(e, RO_JUMP);
        }
    }
    switch (e->state) {
    case RO_IDLE: // anim 1, then 0 and 1 in turn a few times, then crawls
        if (anim_step(e, NULL)) {
            if (rnd() & 2)
                set_anim(e, SET_GAIT, !e->anim, 0);
            else
                new_state(e, RO_CRAWL);
        }
        break;
    case RO_CRAWL: // speed up to 140, heading turns 0x20 toward a random aim
        if (e->sub == 0) {
            e->speed = 0;
            e->sub = 1;
        }
        if (e->sub == 1) {
            if ((rnd() & 3) == 0) { // a new decision
                if (e->y < RO_PIPE_Y && (rnd() & 3) == 0) {
                    new_state(e, RO_JUMP);
                    break;
                }
                set_anim(e, SET_GAIT, 1, 0);
                new_state(e, RO_IDLE);
                break;
            }
            if ((rnd() & 3) == 2)
                sound_at(e, 0);
            e->goal_x = (int16_t)(e->dir - 0x400 * 8 + (rnd() << 6));
            e->sub = 2;
        }
        if (e->speed < 0x8c)
            e->speed += 0x14;
        int diff = ((e->goal_x - e->dir + 16384) & 32767) - 16384;
        if (diff > 0x20 * 8) diff = 0x20 * 8;
        if (diff < -0x20 * 8) diff = -0x20 * 8;
        if (diff == 0)
            e->sub = 1;
        e->dir = (e->dir + diff) & 32767;
        // along the axis (x) and round it (the angle, 0x64000 / 0x113fa0 per unit)
        e->x += (e->speed * cosLerp(e->dir)) >> 12;
        int side = -((e->speed * sinLerp(e->dir)) >> 12);
        e->turned = (int16_t)((e->turned + side * 0x64000 / 0x113fa0) & 4095);
        roach_on_pipe(e);
        break;
    case RO_JUMP:
        roach_fly(e, p);
        break;
    case RO_CLING: // on him: drawn with his part (enemy_draw_clinging); keys shorten it 8 a tick
        if (e->sub == 0) {
            sound_at(e, 3);
            set_anim(e, SET_GAIT, 2, 0);
            e->timer = (rnd() >> 4) + 90;
            e->sub = 1;
        }
        e->x = p->x;
        e->y = p->y - 1100;
        e->z = p->z;
        anim_step(e, NULL);
        e->timer -= p->pressed ? 8 : 1;
        if (e->timer < 0 && !roach.killed) {
            int32_t at[3];
            roach_goal(e, at);
            e->x = at[0], e->y = at[1], e->z = at[2];
            roach_off();
            new_state(e, RO_FALL);
        }
        if (roach.on > 2)
            roach.count++;
        break;
    case RO_FALL: // drops off, away from him
        if (e->sub == 0) {
            e->goal_x = angle_between(p->x, p->z, e->x, e->z);
            e->dir = 0;
            e->roll = e->tilt = 0;
            e->vspeed = 20;
            e->timer = 0;
            e->sub = 1;
        }
        e->x += (50 * cosLerp(e->goal_x)) >> 12;
        e->z -= (50 * sinLerp(e->goal_x)) >> 12;
        e->tilt = (e->tilt - 16 * 8) & 32767;
        if (roach_drops(e)) {
            sound_at(e, 1);
            roach_leaves(e);
            e->hide_bones = RO_WINGS;
            roach_to_pipe(e);
            set_anim(e, SET_GAIT, 1, 0);
            new_state(e, RO_IDLE);
        }
        break;
    case ST_DYING:
        switch (e->sub) {
        case 0: // shot (0x801013f8): falls, on its back, slides to the bottom
            e->timer = 0;
            e->vspeed = 50;
            e->sub = 1;
            // fall through
        case 1:
            if (e->ro_gain)
                e->tilt = (e->tilt - 16 * 8) & 32767;
            else
                e->roll = (e->roll + 16 * 8) & 32767;
            if (roach_drops(e)) {
                e->hide_bones = 0;
                set_anim(e, SET_GAIT, 4, 0);
                e->sub = 2;
            }
            break;
        case 2:
            if (anim_step(e, NULL))
                e->sub = 3;
            break;
        case 3: {
            int32_t z = e->z;
            e->y += 20;
            roach_to_pipe(e);
            if (e->z == z)
                e->state = ST_DEAD;
            break;
        }
        default: // trodden on (0x801015b0): stays at key 0
            sound_at(e, 2);
            game_enemy_effect(0, 16, e->x, e->y, e->z, 0xC00 / 64, 0);
            e->hide_bones = 0;
            set_anim(e, SET_GAIT, 4, 0);
            e->state = ST_DEAD;
            break;
        }
        break;
    default:
        break;
    }
}

// once a tick for all: the count starts again with less than three on him (0x80100214); his move
static void roach_swarm_tick(const EnemyTarget *p)
{
    if (roach.on < 3)
        roach.count = 0;
    if (!roach.holds)
        return;
    for (int i = 0; i < MAX_ENEMIES; i++) {
        const EnemyType *t = &types[enemies[i].type];
        if (!present(&enemies[i]) || !is_roach(&enemies[i]) || t->num_sets <= SET_PLAYER)
            continue;
        if (++roach.key >= t->model.anims[t->set_start[SET_PLAYER] + roach.move].count) {
            roach.key = 0;
            roach.move = 1;
        }
        game_player_pose(&t->model, t->set_start[SET_PLAYER] + roach.move, roach.key, p->x, p->z, p->dir);
        return;
    }
}

// The splash by weapon (0x8010197c, table 0x80100024): nothing for the knife and 0x0c, the
// flamethrower's kind (0x0e) seven ticks later
static void roach_splash(Enemy *e, int id, int sub, int size)
{
    game_enemy_effect(id, sub, e->x, e->y, e->z, size / 64, (rnd() & 0xFF) << 4);
}

static void roach_hit_fx(Enemy *e, int weapon)
{
    switch (weapon) {
    case 0x01: case 0x0C:
        break;
    case 0x09: case 0x0A: case 0x10: case 0x11: case 0x13:
        roach_splash(e, 5, 4, 0x1300);
        break;
    case 0x0B:
        roach_splash(e, 4, 9, 0x800);
        break;
    case 0x0E:
        e->ro_late = 7;
        break;
    default:
        roach_splash(e, 0, 16, 0x1000);
        break;
    }
}

// any hit kills it (routine 2 is its death too)
static void roach_shot(Enemy *e, int weapon)
{
    if (e->state < ST_DYING)
        roach_hit_fx(e, weapon);
    e->ro_gain = e->state == RO_JUMP || e->state == RO_FALL;
    roach_leaves(e);
    new_state(e, ST_DYING);
}

static void roach_struck(Enemy *e, int i, const Hit *h)
{
    (void)i;
    e->hp -= h->damage;
    roach_shot(e, h->weapon);
}

const EnemyKind roach_kind = {
    .reset = roach_reset,
    .begin = roach_swarm_tick,
    .spawn = roach_spawn,
    .tick = roach_tick,
    .struck = roach_struck,
    .no_body = 1,
};
