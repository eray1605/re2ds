// re2ds - the G adult.
#include <nds.h>
#include <stdint.h>

#include "g_adult.h"
#include "actor.h"
#include "anim.h"
#include "assets.h"
#include "birkin.h"
#include "body.h"
#include "enemy.h"
#include "game.h"
#include "kinds.h"
#include "move.h"
#include "pieces.h"
#include "pose.h"
#include "script.h"
#include "shadow.h"
#include "shapes.h"
#include "state.h"
#include "voice.h"

// further down
static void ga_shape(Enemy *e);

enum { GAG_BODY = 1, GAG_16Y = 2, GAG_16X = 4, GAG_18Y = 8, GAG_BREATH = 0x20 }; // bk.step, what has grown: obj+0x21e
static const uint8_t ga_weapon_points[19] = { 0, 3, 1, 1, 1, 3, 3, 2, 2, 0, 0, 0, 0, 1, 0, 0, 0, 0, 0 };
static int ga_weapon, ga_low;   // the weapon of the hit g_adult_shot is told of; from near at its legs
static int32_t ga_leon_x, ga_leon_z; // Leon at the last tick (a hit comes between ticks)

static int embryos_out(void)
{
    int n = 0;
    for (int k = 0; k < MAX_ENEMIES; k++)
        if (enemies[k].active && types[enemies[k].type].type == TYPE_G_EMBRYO && enemies[k].state < ST_DYING &&
            !enemies[k].hidden)
            n++;
    return n;
}

static Enemy *ga_embryo(const Enemy *e, int variant, int32_t x, int32_t z, int16_t dir_re2) // FUN_8001a8b0
{
    for (int k = 0; k < PARTNER_SLOT; k++)
        if (!enemies[k].active) {
            enemy_spawn(k, TYPE_G_EMBRYO, variant, 0, x, e->floor_y, z, dir_re2);
            enemies[k].em_owner = (int8_t)(e - enemies + 1);
            return &enemies[k];
        }
    return NULL;
}

static void ga_lay_one(const Enemy *e, int16_t dir_re2)
{
    int32_t x, y, z;
    bone_point(e, 4, NULL, &x, &y, &z);
    Enemy *o = ga_embryo(e, 2, x, z, dir_re2);
    if (o)
        o->y = y; // its floor stays the adult's
}

// An effect at a part, off by up to jitter each way (and up), turned dir from its facing
void ga_effect(Enemy *e, int part, int id, int sub, int size, int jitter, int up, int dir)
{
    int32_t x, y, z, at[3] = { 0, -up, 0 };
    for (int k = 0; k < 3 && jitter; k++)
        at[k] += jitter - (int)rnd() * jitter / 128;
    if (!e->pose_valid)
        update_pose(e);
    bone_point(e, part, at, &x, &y, &z);
    game_enemy_effect(id, sub, x, y, z, size / 64, (e->dir / 8 + dir) & 0xFFF);
}

typedef struct { uint8_t part, fire; uint16_t size; } GaFx; // fire: effect 5:4, else the acid's 4:0xf
static void ga_effects(Enemy *e, const GaFx *f, int n)
{
    for (; n--; f++)
        ga_effect(e, f->part, f->fire ? 5 : 4, f->fire ? 4 : 0x0F, f->size + rnd() * 4, 0, 0, 0);
}

static const GaFx ga_acid[4] = { { 2, 0, 6096 }, { 0, 0, 8096 }, { 5, 0, 4096 }, { 16, 0, 4096 } }; // 0x801032e0

static void ga_smoke(Enemy *e) // 0x801036c4: the Spark Shot
{
    static const struct { uint8_t part, up; uint16_t size; } at[7] = { { 0, 1, 6096 }, { 0, 0, 6096 }, { 1, 1, 7096 },
        { 1, 0, 7096 }, { 9, 0, 5096 }, { 5, 0, 5096 }, { 3, 0, 5096 } };
    for (int k = 0; k < 7; k++)
        ga_effect(e, at[k].part, 6, 0, at[k].size + rnd() * 8, 128, at[k].up ? 1000 : 0, 0);
}

static void ga_weapon_fx(Enemy *e, int weapon) // 0x80104050 and, dead, 0x801053b0
{
    static const GaFx fire[4] = { { 2, 1, 8096 }, { 0, 1, 8096 }, { 5, 1, 6096 }, { 16, 1, 6096 } }; // 0x8010320c
    static const GaFx grenade[6] = { { 2, 1, 8096 }, { 0, 1, 5096 }, { 16, 1, 4096 }, { 2, 0, 4096 }, { 0, 0, 4096 },
                                     { 13, 0, 3096 } }; // 0x801033b4
    static const GaFx rocket[11] = { { 2, 1, 13096 }, { 0, 1, 15960 }, { 16, 1, 13096 }, { 10, 1, 10096 }, { 3, 1, 6096 },
                                     { 9, 1, 10096 }, { 5, 1, 10096 }, { 2, 0, 6096 }, { 0, 0, 6096 }, { 13, 0, 6096 },
                                     { 9, 0, 6096 } }; // 0x801034d8
    if (weapon == 0x09)
        ga_effects(e, grenade, 6);
    else if (weapon == 0x11)
        ga_effects(e, rocket, 11);
    else if (weapon == 0x0A || (weapon == 0x10 && !e->ga_flames))
        ga_effects(e, fire, 4);
    else if (weapon == 0x0B)
        ga_effects(e, ga_acid, 4);
    else if (weapon == 0x0E) {
        ga_smoke(e);
        ga_effects(e, ga_acid, 2);
    }
    if (weapon == 0x10 && !e->ga_flames)
        e->ga_flames = 45;
    if ((weapon == 5 || weapon == 6) && !e->ga_spray) {
        e->ga_spray = 1;
        e->ga_spray_dir = (int16_t)(angle_to(e, leon_x, leon_z) / 8);
    }
}

// The magnums' blood out behind it (0x80103988): 16 sprays in 4 ticks, 200 apart, smaller and smaller
static void ga_spray_tick(Enemy *e)
{
    int32_t x, y, z;
    if (!e->ga_spray)
        return;
    if (!e->pose_valid)
        update_pose(e);
    bone_point(e, 0, NULL, &x, &y, &z);
    for (int k = 0; k < 4; k++) {
        int n = e->ga_spray - 1, out = -200 - 200 * n;
        int32_t ex = e->x + ((out * cosLerp(e->ga_spray_dir * 8)) >> 12), ez = e->z - ((out * sinLerp(e->ga_spray_dir * 8)) >> 12);
        if (k & 1) {
            ex -= (int)rnd() - 128;
            ez -= (int)rnd() - 128;
        }
        game_enemy_effect(0, k & 1 ? 9 - (rnd() & 1) : 9, ex, y, ez, (4224 - (int)rnd() - 160 * n) / 64, e->ga_spray_dir);
        if (n == 1)
            game_enemy_effect(0, 0x0A, ex, y, ez, 0x1000 / 64, (e->ga_spray_dir + 2048) & 0xFFF);
        e->ga_spray++;
    }
    if (e->ga_spray > 16)
        e->ga_spray = 0;
}

// The arm that came off (0x80104600): it falls, bounces four times, melts into the floor; when
// it has reeled long enough a new one grows, part after part.
static void ga_arm_tick(Enemy *e, int i)
{
    Piece *pc = &pieces[i];
    if (e->ga_arm == 1 && pc->on) {
        if (!pc->landed) {
            if (pc->drop_ticks < 90 && !(++pc->drop_ticks & 3)) {
                int32_t x, y, z;
                bone_point(e, GA_ARM, NULL, &x, &y, &z);
                ga_effect(e, GA_ARM, 0, 8, 4096 + rnd() * 8, 64, 0, -1024); // the stump ...
                game_enemy_effect(0, 8, pc->x + x - e->x, y + pc->drop, pc->z + z - e->z, (4096 + rnd() * 8) / 64, 0);
            }
            return;
        }
        if (!pc->flat[0])
            pc->flat[0] = pc->flat[1] = 4096;
        pc->flat[0] += 20;
        pc->flat[1] -= 40;
        pc->drop += 2;
        if (pc->flat[1] < 40)
            pc->on = 0;
    }
    if (e->ga_arm < 2)
        return;
    if (!(++e->ga_arm_ticks & 3)) {
        ga_effect(e, GA_ARM, 0, 8, 3096 + rnd() * 8, 128, 0, -1024);
        ga_effect(e, GA_ARM, 0, 0x11, 2096 + rnd() * 8, 128, 0, -1024);
    }
    e->ga_grow += e->ga_arm_ticks & 1 ? 360 : 120;
    if (e->ga_grow > 4096) {
        e->hide_bones &= (uint16_t)~(1u << (7 + e->ga_arm));
        e->ga_grow = 1;
        if (++e->ga_arm == 6)
            e->ga_arm = 0;
        if (e->ga_arm == 0)
            e->ga_grow = 0;
    }
    if (e->ga_arm)
        e->hide_bones &= (uint16_t)~(1u << (7 + e->ga_arm));
}

static void ga_enter(Enemy *e, int state, int anim)
{
    new_state(e, state);
    set_anim(e, SET_GAIT, anim, 0);
}

// The init (0x80100504): variant 1 walks at once; 0 lies as the sac the embryo has become, the
// other parts drawn into it (part + 0x8c, flags 0x400 / 0x800), and grows when the script says so.
static void ga_scale(int first, int last, int x, int y, int z)
{
    for (int part = first; part <= last; part++) {
        bk.scale[part][0] = (int16_t)x;
        bk.scale[part][1] = (int16_t)y;
        bk.scale[part][2] = (int16_t)z;
        bk.scaled |= 1u << part;
    }
}

static void ga_whole(uint32_t parts) // their flags 0xc00 go
{
    bk.scaled &= ~parts;
    bk.hung &= ~parts;
}

// The eye on its body, the whole third page of part 1 (0x80105ed4): it looks somewhere else at every
// key with a sound (0x801001e0)
static void ga_eye(Enemy *e)
{
    static const uint8_t sounds[][3] = {
        { 1, 51, 0 }, { 1, 81, 0 }, { 1, 93, 0 }, { 2, 0, 7 }, { 2, 35, 3 }, { 2, 55, 3 }, { 3, 21, 0 }, { 3, 65, 3 },
        { 4, 20, 2 }, { 4, 81, 0 }, { 4, 104, 0 }, { 6, 0, 1 }, { 7, 12, 11 }, { 7, 41, 0 }, { 7, 57, 3 }, { 7, 87, 0 },
        { 8, 4, 2 }, { 8, 34, 3 }, { 9, 7, 8 }, { 9, 15, 0 }, { 9, 21, 8 }, { 9, 29, 8 }, { 10, 7, 0 }, { 10, 57, 2 },
        { 10, 100, 0 }, { 11, 0, 5 },
    };
    if (key_sounds(e, &bk.mark, sounds, sizeof(sounds) / sizeof(sounds[0])))
        bk_look(3 - rnd() % 6, 15 - rnd() % 30);
    eye_step(&bk.eye[0], -3, 3, -15, 15);
}

static void ga_spawn(Enemy *e)
{
    bk_reset();
    bk.eye_part[0] = 1;
    bk.eye_page[0] = 2;
    e->floor_y = (e->y - 900) / 1800 * 1800; // the scene has it hang above the floor for the picture
    if ((e->flags & 0xFFF) == 1) {
        bk.step = GAG_BREATH;
        ga_enter(e, GA_WALK, 1);
        return;
    }
    e->flags |= EF_HOLD;
    bk.w[0] = 4096;
    ga_scale(2, 3, 0, 4096, 4096);
    ga_scale(4, 4, 512, 4096, 4096);
    ga_scale(9, 15, 4096, 0, 4096);
    ga_scale(16, 17, 1024, 3072, 1024);
    ga_scale(18, 22, 2048, 3072, 2048);
    bk.hung = 0x7EDC18;         // 3, 4, 10-12, 14, 15, 17-22
    bk.hidden = 0xE010;         // 4, 13-15 for now
    bk.tinted = 0x3FE14;        // 2, 4, 9-17
    for (int part = 0; part < 18; part++) {
        bk.tint[part][0] = bk.tint[part][2] = 0x60;
        bk.tint[part][1] = 0x80;
    }
    ga_enter(e, GA_GROW, 12);
    ga_shape(e);
}

// The body (part 1, FUN_80048298 / FUN_800485d0): shape 1 the sac it grows out of, 2 what is left of
// it dead. From its birth on it breathes (0x801002a8, table 0x80106308).
static void ga_shape(Enemy *e)
{
    static const int8_t breath[64] = { 12, 23, 35, 43, 51, 60, 66, 71, 75, 79, 82, 86, 89, 92, 94, 96, 97, 98, 99, 100, 99, 98,
        97, 96, 94, 92, 89, 87, 85, 83, 80, 78, 75, 72, 68, 65, 62, 58, 54, 49, 44, 39, 34, 29, 24, 19, 13, 7, 0, -6, -15, -11,
        -26, -30, -32, -34, -35, -35, -34, -31, -25, -20, -10, 0 };
    int w = bk.w[0];
    if (bk.step & GAG_BREATH)
        w -= breath[bk.breath++ & 63] * 5;
    shape_set(e, GA_SAC, 1, w);
    shape_set(e, GA_SAC, 2, e->ga_sac < 0 ? 0 : e->ga_sac);
    shape_place_all(e, GA_SAC);
}

static void ga_own_colour(int first, int last) // a step back from 60 80 60
{
    for (int part = first; part <= last; part++)
        if (bk.tinted >> part & 1) {
            bk.tint[part][2] = ++bk.tint[part][0];
            if (bk.tint[part][0] >= 0x80)
                bk.tinted &= ~(1u << part);
        }
}

// Blood at a part, sub 8 or (any) one of 8 and 0x10; at NULL: up to 64 off each way
static void ga_drip(Enemy *e, int part, int any, int size, const int32_t *at)
{
    int32_t x, y, z, near[3];
    for (int k = 0; k < 3 && !at; k++)
        near[k] = 64 - (rnd() & 0x7F);
    bone_point(e, part, at ? at : near, &x, &y, &z);
    game_enemy_effect(0, any && (rnd() & 1) ? 0x10 : 8, x, y, z, size / 64, rnd() << 4);
}

static void ga_drip_body(Enemy *e, int sub, int size)
{
    int32_t x, y, z, at[3] = { 1012 - (int)rnd() * 4, -200, 512 - (int)rnd() * 4 };
    bone_point(e, GA_SAC, at, &x, &y, &z);
    game_enemy_effect(0, sub, x, y, z, size / 64, rnd() << 4);
}

// State 8 (0x80101c10): twitches five times when the script sets member 0x17, then its sac shrinks to
// the body in beats and the limbs grow out of it with them, legs and neck last
static void ga_grow_tick(Enemy *e)
{
    static const int8_t pulse[32] = { 5, 14, 26, 37, 44, 48, 50, 48, 45, 40, 33, 26, 19, 14, 7, 0, -5, -10, -15, -19, -23, -26,
        -28, -30, -29, -27, -23, -19, -16, -11, -6, -1 }; // 0x80100004
    int16_t (*sc)[3] = bk.scale;
    switch (e->sub) {
    case 0:                     // 0x80101d04
        e->ga_count = 0;
        bk.b = (rnd() & 7) + 7;
        bk.a = 5;
        if (e->trigger & 1)
            e->sub = 1;
        break;
    case 1:
        if (bk.b-- == 0) {
            e->sub = 2;
            sound_at(e, 8);
        }
        break;
    case 2:
        if (anim_step(e, NULL)) {
            e->sub = 1;
            bk.b = (rnd() & 7) + 7;
            if (bk.a-- == 0) {
                e->sub = 3;
                bk.b = 120;
                bk.a = 0;
                sound_at(e, 9);
            }
        }
        break;
    case 3:                     // the blend held at 48 of 64: it only trembles
        anim_step(e, NULL);
        e->pose_blend = 6;
        e->ga_count++;
        if (bk.b-- == 0) {
            set_anim(e, SET_GAIT, 13, 0);
            e->sub = 4;
            e->timer = 63;
        }
        break;
    case 4:                     // gets up, eased in over 63 ticks
        e->sub += anim_step(e, NULL);
        e->pose_blend = (uint8_t)((e->timer + 7) / 8);
        if (e->timer)
            e->timer--;
        e->ga_count++;
        break;
    default:                    // 0x80101fac
        bk.w[0] = 0;
        bk.scaled = bk.hung = bk.hidden = bk.tinted = 0;
        e->flags &= ~EF_HOLD;
        ga_enter(e, GA_WALK, 1);
        return;
    }
    int n = e->ga_count, odd = n & 1;
    if (!e->pose_valid)
        update_pose(e);
    if (n >= 2 && n < 15) {
        ga_drip_body(e, 8, 6096 + rnd() * 8);
        ga_drip_body(e, 0x10, 6096 + rnd() * 8);
    }
    if (n < 2)
        return;
    if (!(bk.step & GAG_BODY)) {
        bk.w[0] -= pulse[bk.a] * 3;
        bk.a = (bk.a + 1) & 31;
        if (bk.w[0] < 0) {
            bk.w[0] = 0;
            bk.step |= GAG_BODY | GAG_BREATH;
        }
        if (!(bk.a & 1))
            ga_drip_body(e, rnd() & 1 ? 0x10 : 8, 3096 + rnd() * 8);
    }
    int beat = pulse[bk.a] * 3, often = bk.a < 15 || !(n & 7); // the count stands once the body has its shape
    if (n >= 231) {             // the head: 2, 3, 4
        if (sc[4][0] < 4096) {
            sc[4][0] += odd ? 90 : -10;
            ga_own_colour(2, 2);
            ga_own_colour(4, 4);
        } else {
            ga_whole(1u << 4);
        }
    }
    if (n >= 161) {
        bk.hidden &= ~(1u << 4);
        if (sc[2][0] < 4096) {
            const int32_t under[3] = { 64 - (rnd() & 0x7F), 64, 64 - (rnd() & 0x7F) }, over[3] = { under[0], -64, under[2] };
            sc[2][0] += odd ? 80 : 10;
            sc[3][0] += odd ? 80 : 10;
            ga_drip(e, 2, 0, 4096 + rnd() * 4, under);
            ga_drip(e, 2, 1, 3096 + rnd() * 4, over);
        } else {
            ga_whole(3u << 2);
            if (!(n & 7))
                ga_drip(e, 2, 1, 3096 + rnd() * 4, NULL);
        }
    }
    if (n >= 101) {             // the arm with the claw: 9-12
        if (sc[9][1] < 4096) {
            for (int part = 9; part < 13; part++)
                sc[part][1] += beat;
        } else {
            ga_whole(0xFu << 9);
            ga_own_colour(9, 12);
        }
        if (often)
            ga_drip(e, 9, 0, 2096 + rnd() * 8, NULL);
    }
    if (n >= 61) {              // a leg: 13-15
        bk.hidden &= ~(7u << 13);
        if (sc[13][1] < 4096) {
            for (int part = 13; part < 16; part++)
                sc[part][1] += odd ? 100 : 20;
        } else {
            ga_whole(7u << 13);
            ga_own_colour(13, 15);
        }
    }
    if (sc[16][1] < 4096 && !(bk.step & GAG_16Y)) { // the other: 16, 17 and what hangs on them, 18-22
        sc[16][1] += beat;
        sc[17][1] += beat;
        ga_drip(e, 16, 1, 3096 + rnd() * 8, NULL);
    } else {
        bk.step |= GAG_16Y;
        sc[16][1] = sc[17][1] = 4096;
        if (n >= 201)
            ga_own_colour(16, 17);
    }
    if (sc[16][0] < 4096 && !(bk.step & GAG_16X)) {
        for (int part = 16; part < 18; part++) {
            sc[part][0] += beat;
            sc[part][2] += beat;
        }
    } else {
        bk.step |= GAG_16X;
        sc[16][0] = sc[16][2] = sc[17][0] = sc[17][2] = 4096;
        ga_whole(3u << 16);
    }
    if (sc[18][1] < 4096 && !(bk.step & GAG_18Y)) {
        for (int part = 18; part < 23; part++)
            sc[part][1] += beat;
    } else {
        bk.step |= GAG_18Y;
        for (int part = 18; part < 23; part++)
            sc[part][1] = 4096;
        ga_whole(0x1Fu << 18);
    }
    for (int part = 18; part < 23; part++) {
        int by = !odd ? 10 : part == 18 ? 30 : 20;
        sc[part][0] = (int16_t)(sc[part][0] + by < 4096 ? sc[part][0] + by : 4096);
        sc[part][2] = sc[part][0];
    }
}

// turns its facing + off (RE2 units) toward Leon by up to rate
static void ga_aim(Enemy *e, const EnemyTarget *p, int off, int rate)
{
    Enemy v = *e;
    v.dir = (e->dir + off * 8) & 32767;
    e->dir = (e->dir + turn_delta(&v, p->x, p->z, rate)) & 32767;
}

static int ga_part_near(const Enemy *e, const EnemyTarget *p, int part, int range)
{
    int32_t x, y, z;
    bone_point(e, part, NULL, &x, &y, &z);
    int64_t dx = p->x - x, dz = p->z - z;
    return dx * dx + dz * dz < (int64_t)range * range;
}

static void ga_decide(Enemy *e, const EnemyTarget *p, uint32_t d, int from_back)
{
    int front = in_cone(e, p->x, p->z, 824);
    if (!in_cone(e, p->x, p->z, 1024))
        e->ga_behind += from_back ? 2 : 1;
    if (!in_cone(e, p->x, p->z, from_back ? 1524 : 1224) && d < (from_back ? 5000u : 6000u) &&
        e->ga_behind > (from_back ? 90 : 60)) {
        ga_enter(e, GA_TURN, 8);
        return;
    }
    if (!from_back && !e->ga_lay_cd && embryos_out() < 5) {
        int32_t ax = e->x + ((2000 * cosLerp(e->dir)) >> 12), az = e->z - ((2000 * sinLerp(e->dir)) >> 12);
        if (!game_blocked(e->x, e->z, ax, az, e->floor_y)) {
            ga_enter(e, GA_LAY, 5);
            return;
        }
    }
    if (!front) {
        if (from_back && d > 3500)
            ga_enter(e, GA_WALK, 1);
        return;
    }
    if (d < 3500 && p->can_grab && !e->ga_lock && (!from_back || e->ga_count < 30)) {
        ga_enter(e, GA_SWIPE, 4);
        return;
    }
    if (from_back && d > 3500)
        ga_enter(e, GA_WALK, 1);
    else if (!from_back && d < 2000)
        ga_enter(e, GA_BACK, 1);
}

static void g_adult_tick(Enemy *e, int i, const EnemyTarget *p, uint32_t d)
{
    int32_t fwd = 0;
    if (e->state == GA_GROW) {
        ga_grow_tick(e);
        return;
    }
    ga_leon_x = p->x;
    ga_leon_z = p->z;
    if (e->ga_lay_cd)
        e->ga_lay_cd--;
    if (e->ga_lock)
        e->ga_lock--;
    if (e->ga_busy)
        e->ga_busy--;
    if (e->ga_flames)
        e->ga_flames--;
    ga_spray_tick(e);
    ga_arm_tick(e, i);
    switch (e->state) {
    case GA_WALK: {
        anim_step(e, &fwd);
        int rate = fwd >= 16 ? 16 : fwd >= 11 ? 8 : 0;
        if (rate)
            e->dir = (e->dir + turn_delta(e, e->has_goal ? e->goal_x : p->x, e->has_goal ? e->goal_z : p->z, rate)) &
                     32767;
        if (fwd > 0)
            move_dir(e, i, e->dir, fwd);
        if (!p->dead)
            ga_decide(e, p, d, 0);
        break;
    }
    case GA_TURN: // turns away from Leon, then about
        e->ga_busy = 2;
        if (e->sub == 0) {
            e->sub = 1;
            e->ga_behind = 0;
        }
        e->dir = (e->dir + turn_delta(e, p->x, p->z, -32)) & 32767;
        if (anim_step(e, &fwd)) {
            e->dir = (e->dir + 2048 * 8) & 32767;
            ga_enter(e, GA_WALK, 1);
        } else if (fwd > 0) {
            move_dir(e, i, e->dir, fwd);
        }
        break;
    case GA_SWIPE: {
        e->ga_busy = 2;
        e->ga_lock = 15;
        if (e->sub == 0) {
            e->sub = 1;
            e->ga_hit = 0;
        }
        int done = anim_step(e, &fwd);
        if (fwd > 0)
            move_dir(e, i, e->dir, fwd);
        if (done) {
            e->dir = (e->dir + 1024 * 8) & 32767;
            e->dir = (e->dir + turn_delta(e, p->x, p->z, 16)) & 32767;
            ga_enter(e, GA_WALK, 1);
            break;
        }
        if (e->key >= 6 && e->key < 30) {
            e->dir = (e->dir + turn_delta(e, p->x, p->z, 8)) & 32767;
            if (d > 4500 || !in_cone(e, p->x, p->z, 1224)) {
                ga_enter(e, GA_WALK, 1);
                e->ga_lock = 15;
                break;
            }
        }
        if (e->ga_hit > 1) // Leon's blood drips off its claw (0x80101574)
            ga_effect(e, 12, 0, 1, 2072 + (--e->ga_hit - 1) * 200, 0, 0, 0);
        int window = e->key >= 54 && e->key < 76;
        ga_aim(e, p, 512, window ? 32 : 4);
        if (window && !e->ga_hit && p->can_grab && (ga_part_near(e, p, 12, 800) || ga_part_near(e, p, 10, 1000))) {
            e->ga_hit = 5;
            sound_at(e, 6);
            game_blood(0, p->x, p->y - 1400, p->z, e->dir, 30, p->y);
            // 0x80105bdc: one of two whole moves, by the side of him it stands on
            int side = ((angle_to(e, p->x, p->z) + 16384 - p->dir) & 32767) < 16384;
            const EnemyType *t = &types[e->type];
            if (game_player_damage(30) == 2)
                game_player_killed();
            else if (t->num_sets > SET_PLAYER)
                game_player_struck(&t->model, t->set_start[SET_PLAYER] + side, side);
            else
                game_player_hurt(1);
        }
        break;
    }
    case GA_LAY: {
        e->ga_busy = 2;
        if (e->sub == 0) {
            e->sub = 1;
            e->ga_count = 120;
            ga_lay_one(e, (int16_t)(e->dir / 8 - ((int)rnd() - 128)));
        }
        anim_step(e, NULL);
        if (embryos_out() < 5) {
            if (e->ga_count == 100)
                ga_lay_one(e, (int16_t)(e->dir / 8 - (int)rnd() + 2176));
            else if (e->ga_count == 90 && (rnd() & 1))
                ga_lay_one(e, (int16_t)(e->dir / 8 - (int)rnd() + 1152));
        }
        if (e->ga_count < 60 && !(e->ga_count & 15)) { // 0x80101a40: smoke
            int32_t x, y, z, at[3] = { 128 - (int)rnd(), 0, 128 - (int)rnd() };
            bone_point(e, 4, at, &x, &y, &z);
            game_enemy_effect(0, 0x15, x, y, z, 0x1000 / 64, e->dir / 8);
        }
        if (e->ga_count-- <= 0) {
            int cd = (int)rnd() + 300;
            e->ga_lay_cd = embryos_out() < 4 ? cd / 2 : cd;
            if (d < 4000 && p->can_grab)
                ga_enter(e, GA_SWIPE, 4);
            else
                ga_enter(e, GA_WALK, 1);
        }
        break;
    }
    case GA_BACK: { // its walk backward, 10 a frame
        if (e->sub == 0) {
            e->sub = 1;
            e->ga_count = 130 + (rnd() & 31);
        }
        const ModelAnim *a = &anim_model(e)->anims[e->anim];
        if (a->count)
            e->key = (e->key + a->count - 1) % a->count;
        move_dir(e, i, (e->dir + 16384) & 32767, 10);
        if (e->ga_count-- <= 0) {
            ga_enter(e, GA_WALK, 1);
            break;
        }
        if (!p->dead)
            ga_decide(e, p, d, 1);
        break;
    }
    case GA_REEL: // 0x80104220
        e->ga_busy = 82;
        if (e->sub == 0) { // its move 2, then 9 for 180 frames
            e->sub = 1;
            if (!e->ga_arm) {
                Piece *pc = drop_parts(e, part_mask(&types[e->type].model, GA_ARM), 0, 0, -100, 30);
                pc->half = 1;
                pc->bounces = 4;
                e->ga_arm = 1;
            }
        }
        if (e->sub == 1) {
            int done = anim_step(e, &fwd);
            move_dir(e, i, e->dir, fwd);
            if (done) {
                set_anim(e, SET_GAIT, 9, 0);
                e->sub = 2;
                e->ga_count = 180;
                e->timer = 0;
            }
            break;
        }
        if (e->sub > 2) { // moves 11 and 3, then on
            if (anim_step(e, NULL)) {
                if (e->sub == 3) {
                    set_anim(e, SET_GAIT, 3, 0);
                    e->sub = 4;
                } else {
                    e->ga_meter = 6;
                    ga_enter(e, GA_WALK, 1);
                }
            }
            break;
        }
        anim_step(e, NULL);
        if (e->timer-- == 0) { // stumbling about, another way every one or two ticks
            e->timer = 1 + (rnd() & 1);
            e->dir = (e->dir + (32 - (int)(rnd() & 63)) * 8) & 32767;
            e->ga_sway[0] = 16 - (int)(rnd() & 31);
            e->ga_sway[1] = 16 - (int)(rnd() & 31);
        }
        move_dir(e, i, 0, e->ga_sway[0]);
        move_dir(e, i, 24576, e->ga_sway[1]);
        if (!(e->ga_count & 3)) // the stump bleeds
            ga_effect(e, GA_ARM, 0, 9, 4096 + rnd() * 8, 64, 0, -1024);
        if (e->ga_count-- <= 0) {
            set_anim(e, SET_GAIT, 11, 0);
            e->sub = 3;
            if (e->ga_arm == 1) {
                pieces[i].on = 0;
                e->ga_arm = 2;
                e->ga_grow = 1;
                e->ga_arm_ticks = 0;
            }
        }
        break;
    case GA_TWITCH: // 0x80104d90, and 0x80104f5c
        e->ga_busy = 2;
        if (ga_weapon == 0x0E && e->sub == 0 && e->ga_heavy && !(e->key & 3))
            ga_smoke(e);
        if (e->sub == 0) {
            int done = anim_step(e, &fwd);
            move_dir(e, i, e->dir, fwd);
            if (!done)
                break;
            if (e->ga_heavy) {
                static const GaFx after[4] = { { 9, 0, 6096 }, { 13, 0, 8096 }, { 3, 0, 4096 }, { 1, 0, 4096 } };
                ga_effects(e, after, 4);
                if (ga_weapon == 0x0E) {
                    ga_smoke(e);
                    ga_effects(e, ga_acid, 2);
                }
                set_anim(e, SET_GAIT, 10, 0);
                e->sub = 1;
                break;
            }
        } else {
            int done = anim_step(e, &fwd);
            move_dir(e, i, e->dir, fwd);
            if (!done)
                break;
        }
        ga_enter(e, GA_WALK, 1);
        break;
    case ST_DYING: { // 0x801052a8
        static const int8_t pulse[8] = { 31, 40, 22, -20, -30, 10, 22, 0 }; // 0x8010009c
        Shadow *sh = &shadows[i];
        if (e->sub == 0) {
            set_anim(e, SET_GAIT, 7, e->ga_grow || e->ga_arm ? 50 : 0);
            sound_at(e, 2);
            e->sub = 1;
        }
        if (e->sub == 3) { // 0x80105ab4
            if (e->ga_pulse_wait-- <= 0) {
                e->ga_pulse_wait = (rnd() & 63) + 16;
                e->ga_pulse = 0;
            } else if (e->ga_pulse >= 0) {
                e->ga_sac = 4096 + pulse[e->ga_pulse] * 3;
                e->ga_pulse = e->ga_pulse < 7 ? e->ga_pulse + 1 : -1;
            }
            if (e->ga_count-- <= 0)
                e->state = ST_DEAD;
            break;
        }
        int done = anim_step(e, &fwd);
        if (e->sub == 1) {
            move_dir(e, i, e->dir, fwd);
            if (done) {
                set_anim(e, SET_GAIT, 14, 0);
                sound_at(e, 12);
                e->sub = 2;
                e->ga_count = 0;
                e->ga_sac = 0;
                e->ga_pulse = -1;
                e->ga_pulse_wait = (rnd() & 31) + 8;
                e->flat[0] = e->flat[1] = 4096;
                e->flat_world = 1;
            }
            break;
        }
        if (e->ga_count == 60 || e->ga_count == 120)
            set_anim(e, SET_GAIT, e->ga_count == 60 ? 15 : 16, 0);
        if (e->flat[1] > 20) {
            e->flat[1] -= 7;
            e->flat[0] -= 4;
        }
        if (sh->w && sh->rgb[1] > 0x10) { // its shadow turns into its blood
            sh->w += 5;
            sh->h += 5;
            sh->rgb[0]++;
            sh->rgb[1]--;
            sh->rgb[2]++;
        }
        e->ga_sac += 10;
        if (e->ga_pulse_wait-- <= 0) {
            e->ga_pulse_wait = (rnd() & 31) + 12;
            e->ga_pulse = 0;
        } else if (e->ga_pulse >= 0) {
            e->ga_sac -= pulse[e->ga_pulse] * 2;
            e->ga_pulse = e->ga_pulse < 7 ? e->ga_pulse + 1 : -1;
        }
        if (e->ga_count % 3 == 0) {
            int32_t x, y, z, at[3] = { 1024 - (int)rnd() * 8, -200, 1024 - (int)rnd() * 8 };
            bone_point(e, 1, at, &x, &y, &z);
            game_enemy_effect(0, 9, x, y, z, (2096 + rnd() * 8) / 64, rnd() * 16);
        }
        e->ga_count++;
        if (e->ga_sac > 4096) { // gone, and embryos crawl out, up to four with those about (0x80105a00)
            for (int n = 4 - embryos_out(); n > 0; n--)
                ga_embryo(e, 3, e->x, e->z, (int16_t)(rnd() << 4));
            e->ga_sac = 4096;
            e->dark_parts = ~(1u << GA_SAC); // one part stays, a sac that beats for 500 ticks more
            e->ga_count = 500;
            e->ga_pulse = 0;
            e->sub = 3;
        }
        break;
    }
    default:
        anim_step(e, NULL);
        break;
    }
}

static void g_adult_shot(Enemy *e)
{
    int w = ga_weapon > 0 && ga_weapon < 19 ? ga_weapon : 2;
    if (e->hp < 0) {
        if (e->state == GA_TURN) { // 0x8010525c: not while it turns about
            e->hp = 0;
            return;
        }
        ga_weapon_fx(e, w);
        e->ga_grow = 0; // an arm that was off stays off
        if (e->ga_arm > 1)
            e->hide_bones |= part_mask(&types[e->type].model, GA_ARM);
        new_state(e, ST_DYING);
        return;
    }
    sound_at(e, 5);
    if (w != 0x10) { // its blood, 800 before part 1 towards Leon (0x80103e04)
        // the first byte of 0x80106634; from 4 on a second splash
        static const uint8_t force[19] = { 0, 2, 2, 2, 2, 10, 15, 4, 6, 16, 16, 20, 6, 2, 16, 1, 4, 20, 2 };
        int32_t x, y, z;
        int a = angle_to(e, leon_x, leon_z), out = ga_low ? 500 : 800;
        if (!e->pose_valid)
            update_pose(e);
        bone_point(e, 1, NULL, &x, &y, &z);
        x += (out * cosLerp(a)) >> 12;
        z -= (out * sinLerp(a)) >> 12;
        y += ga_low ? 200 : 128 - (int)rnd();
        game_enemy_effect(0, 9, x, y, z, (8096 + rnd() * 8) / 64, a / 8);
        if (force[w] >= 4)
            game_enemy_effect(0, 8, x, y + 64 - (rnd() & 63), z, (8096 + rnd() * 8) / 64, a / 8);
        if (!(rnd() & 3)) {
            game_enemy_effect(0, 0x10, x, y, z, 0x17D0 / 64, a / 8);
            game_enemy_effect(0x1F, 8, x, y, z, 0x17D0 / 64, (a / 8 - (int)rnd() * 4 + 512) & 0xFFF);
        }
    }
    if (e->state != GA_REEL && e->ga_meter) {
        e->ga_meter -= ga_weapon_points[w];
        if (e->ga_meter <= 0)
            e->ga_meter = 1;
        Enemy v = *e;
        v.dir = (e->dir - 574 * 8) & 32767;
        if (e->ga_meter == 1 && in_cone(&v, ga_leon_x, ga_leon_z, 450))
            e->ga_meter = 0;
    }
    ga_weapon_fx(e, w);
    if (e->state == GA_TWITCH && e->ga_meter == 0)
        e->ga_meter = 1; // it goes on twitching (0x80104190)
    if (e->ga_busy || e->state == GA_REEL)
        return;
    if (e->ga_meter == 0) {
        ga_enter(e, GA_REEL, 2);
    } else {
        ga_enter(e, GA_TWITCH, 6);
        e->ga_busy = 2;
        e->ga_heavy = w == 0x0B || w == 0x0E || w == 0x11;
        if (w == 0x11)
            ga_effects(e, ga_acid, 4);
    }
}

static void g_adult_spawn(Enemy *e)
{
    actor_spawn(e);
    e->ga_fight = e->kill_flag != 0;
    e->ga_meter = 6;            // 0x80100504
    e->ga_lay_cd = 10;
    if (e->ga_fight)
        ga_spawn(e);
}

static void g_adult_turn(Enemy *e, int i, const EnemyTarget *p, uint32_t d)
{
    if (!is_g_adult(e)) {
        anim_step(e, NULL);
        return;
    }
    if (flag_get(2, 2) || e->plc.active) // 0x80100144; its scene (event 16, 2:7) does not stop it
        return;
    g_adult_tick(e, i, p, d);
    ga_eye(e);
    ga_shape(e);
}

static void g_adult_struck(Enemy *e, int i, const Hit *h)
{
    (void)i;
    actor_bleed(e, h);
    ga_weapon = h->weapon;
    ga_low = h->zone == 0 && h->box == 0; // obj+0x1d2 = 0
    if (is_g_adult(e))
        g_adult_shot(e);
}

static int g_adult_spared(const Enemy *e) { return actor_stands(e) || (is_g_adult(e) && e->state == GA_GROW); } // 0x4000

static int g_adult_bodies(const Enemy *e, const Body **list)
{
    static const Body body[] = { { -1, 0, 1300 }, { 3, 0, 800 }, { 18, 0, 800 } };
    *list = body;
    return body_there(e) && is_g_adult(e) ? 3 : 0;
}

const EnemyKind g_adult_kind = {
    .reset = bk_reset,
    .spawn = g_adult_spawn,
    .tick = g_adult_turn,
    .struck = g_adult_struck,
    .spared = g_adult_spared,
    .bodies = g_adult_bodies,
    .wall = 1300,
};
