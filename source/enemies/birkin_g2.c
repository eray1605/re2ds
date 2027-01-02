// re2ds - Birkin's second form (G2).
//
// William Birkin, second form (type 0x31; room 509, overlay at 0x80100000,
// docs/enemy-others.md section 13). 700 HP (easy 600). Variant 0 is the fight,
// 2 / 3 are the puppets of the scenes (5000 HP, room 500). The room script
// runs his entrance through member 0x17 (obj+0x1d4): bit 1 starts it, he sets
// bit 2 when he has landed, bit 4 starts the fight. Mode 1 (0x80100c4c)
// chooses by distance and facing: close (< 1500, +-0x400) mode 5, a lunge at
// 2500..3400 (mode 2, 0x80101178: 20 HP), a swipe within 2500 (mode 4,
// 0x80101b78: 15 HP; at low health the grab that kills, 500), a sweep when
// Leon runs (mode 8, 0x80104884: 30 HP). Below 100 HP he changes (mode 6,
// 0x80102d48) and goes on in his second manner (variant 1, tables 0x80107af4 /
// 0x80107b10): gait anim 2, one claw (0x80102a08) for modes 2 and 4.
#include <nds.h>
#include <stdint.h>
#include <string.h>

#include "birkin_g2.h"
#include "anim.h"
#include "assets.h"
#include "birkin.h"
#include "body.h"
#include "enemy.h"
#include "game.h"
#include "grab.h"
#include "move.h"
#include "pose.h"
#include "shadow.h"
#include "shapes.h"
#include "state.h"
#include "victim.h"
#include "voice.h"

#define G2_ARM_PARTS 0x1F0u     // parts 4-8: all the cable car and the lift ever show of him
#define G2F_GROWN 1             // bk.step: chest and shoulders are swollen, he breathes with them (obj+0x21c & 0x20)

static int g2_variant(const Enemy *e) { return e->flags & 0xFFF & EF_VARIANT; }

// the claw through the roof of the cable car: it can be shot
static int g2_claw_out(const Enemy *e) { return g2_variant(e) == 2 && e->sub >= 1 && e->sub <= 5; }

static void g2_scale(int part, int x, int y, int z) // a part's own scale (flag 0x400), 4096 = off
{
    bk.scale[part][0] = (int16_t)x;
    bk.scale[part][1] = (int16_t)y;
    bk.scale[part][2] = (int16_t)z;
    if (y >= 4096)
        bk.scaled &= ~(1u << part);
    else
        bk.scaled |= 1u << part;
}

static void g2_spawn(Enemy *e)
{
    e->hp = easy() ? 600 : 700;
    e->floor_y = e->y;
    e->g2_time = 2000;
    e->g2_heal = 5;
    bk_reset();
    bk.radius = 900;
    bk.eye_part[0] = 4;
    bk.eye_page[0] = 2;
    shape_set(e, 2, 1, 4096); // the shoulders as they are before the entrance, the eye shut
    shape_set(e, 4, 1, 4096);
    int v = g2_variant(e);
    if (v == 2 || v == 3) {
        e->hp = 5000;
        shadows[e - enemies].w = 0; // off (0x8010087c, 0x80100920)
        bk.hidden = ~0u;
        bk.tinted = 3u << 4; // parts 4 and 5 in the dark (0x80103448, 0x80104e40)
        memset(bk.tint[4], 64, 3);
        memset(bk.tint[5], 96, 3);
        set_anim(e, SET_GAIT, 0, 0);
        new_state(e, G2_PUPPET);
        return;
    }
    g2_scale(3, 4096, 512, 4096); // the claws and the head still to grow
    for (int part = 6; part <= 8; part++)
        g2_scale(part, 2048, 512, 2048);
    bk.hidden = 1u << 3;
    set_anim(e, SET_GAIT, 0x13, 0);
    new_state(e, G2_ENTER);
}

#define G2_CLAW_PART 6          // the claw (FUN_801078a0)
#define G2_HAND_PART 11         // the other hand (FUN_8010794c)

static void g2_walk(Enemy *e, int cooldown) // back to mode 1
{
    e->cooldown = (uint8_t)cooldown;
    new_state(e, G2_WALK);
    e->sub = 1;
    set_anim(e, SET_GAIT, e->aggr ? 2 : 1, 0);
}

void g2_point(Enemy *e, int part, int along, int32_t out[3])
{
    const int32_t at[3] = { 0, along, 0 };
    if (!e->pose_valid)
        update_pose(e);
    bone_point(e, part < types[e->type].model.header->num_bones ? part : 0, at, &out[0], &out[1], &out[2]);
}

// Leon within r (x and z, FUN_800151d4) of a point along the part
static int g2_near(Enemy *e, const EnemyTarget *p, int part, int along, int32_t r)
{
    int32_t at[3];
    g2_point(e, part, along, at);
    int64_t dx = p->x - at[0], dz = p->z - at[2];
    return dx * dx + dz * dz < (int64_t)r * r;
}

// The claw is bloody once it has hit Leon (0x801050f4)
static void g2_claw_blood(void)
{
    for (int part = 6; part <= 8; part++)
        bk_tint(part, 64, 48);
}

// A blow of the claw: it never kills (FUN_8003cf38's second argument 1). kind 1 / 2: the hurt
// from the front / behind
static void g2_strike(Enemy *e, const EnemyTarget *p, int damage, int kind, int sound, int blood)
{
    g2_claw_blood();
    sound_at(e, sound);
    game_blood(0, p->x, p->y - 1400, p->z, e->dir, 30, p->y);
    e->g2_blood = (uint8_t)blood;
    e->g2_again = 0;
    game_player_damage_spare(damage);
    game_player_hurt(kind);
}

// The claw's tip scrapes along a wall (FUN_8004c348): sound 7 and sparks, every 7 frames
static void g2_wall(Enemy *e)
{
    int32_t at[3];
    if (e->g2_scrape)
        return;
    g2_point(e, G2_CLAW_PART, 1000, at);
    if (!game_wall_at(at[0], at[1], at[2], 400))
        return;
    e->g2_scrape = 7;
    sound_at(e, 7);
    for (int k = 0; k < 2; k++)
        game_enemy_effect(1, 6, at[0] - (int)(rnd() & 0x7F) + 0x40, at[1] - (int)(rnd() & 0xFF) + 0x80,
                          at[2] - (int)(rnd() & 0x7F) + 0x40, 0x1FA0 / 64, e->dir / 8);
}

// Leon run through (0x80106e58): the move of the third set, from the same point as his killer's
static void g2_victim_tick(Enemy *e)
{
    const EnemyType *t = &types[e->type];
    int anim = t->set_start[2];
    if (!e->g2_kill || anim >= t->model.header->num_anims)
        return;
    int key = e->g2_kill - 1, count = t->model.anims[anim].count;
    int32_t x, z;
    grab_place(&t->model, anim, key < count ? key : count - 1, &x, &z);
    if (key >= 7 && key < count && !(key & 3))
        game_blood(1, x, e->floor_y - 1400, z, (int16_t)(rnd() << 7), 20, e->floor_y);
    if (key == 10) {
        game_player_voice(3);
        leon_blood(8, 48, 0x101030); // 0x80106f04
        leon_blood(0, 96, 0x101030);
    }
    if (key == 89 || key == 98)
        game_player_thud();
    game_player_pose(&t->model, anim, key < count ? key : count - 1, x, z, (grab.dir + 16384) & 32767);
    if (key < count)
        e->g2_kill++;
}

// Anim 9 from key 1, at key 10 over into 11 with the blow on its keys 0-13 (modes 4 and 8)
static int g2_swing(Enemy *e, int i, const EnemyTarget *p, int damage)
{
    int32_t fwd;
    int done = anim_step(e, &fwd), anim = e->anim - types[e->type].set_start[SET_GAIT];
    if (fwd > 0)
        move_dir(e, i, e->dir, fwd);
    if (done)
        return 1;
    if (anim == 11 && e->key <= 13) {
        e->g2_guard = 1;
        e->dir = (e->dir + turn_delta(e, p->x, p->z, 0x20)) & 32767;
        if (p->can_grab && !p->dead &&
            (g2_near(e, p, G2_CLAW_PART, 0, 800) || g2_near(e, p, G2_CLAW_PART, 500, 800)))
            g2_strike(e, p, damage, 1, 4, 5);
        g2_wall(e);
    }
    if (anim == 9 && e->key >= 10) {
        set_anim(e, SET_GAIT, 11, 0);
        e->g2_second = 1;
    }
    return 0;
}

// Mode 7 (0x80103aa0): the script's bit 1 starts it. He stands without a head (anim 0x13, its
// end), the new one grows (0x14, 0x15), the eye on his arm opens and looks (0x16 held), the claws
// grow (0x16); then he sets bit 2. On bit 4 he leaps down roaring (anim 0x0f) and fights.
static void g2_claw_grow(Enemy *e, int part, int from)
{
    int n = (e->key - from) * 32;
    if (n <= 0 || !(bk.scaled >> part & 1))
        return;
    int x = bk.scale[part][0] + n, y = bk.scale[part][1] + n;
    g2_scale(part, x > 4096 ? 4096 : x, y, x > 4096 ? 4096 : x);
    if (e->key & 1)
        bk_effect(e, 0, 0x14, rnd() * 8 + 2048, 0, part, -100, 100, 0);
}

static void g2_enter(Enemy *e, int i)
{
    int w1 = shape_get(e, 2, 1), w2 = shape_get(e, 2, 2), key = e->key, odd = key & 1 ? 1 : -1;
    if (!e->pose_valid)
        update_pose(e);
    if (e->sub < 8) { // chest and belly breathe
        int s = 4096 - bk_breaths[bk.breath];
        for (int part = 0; part <= 2; part++)
            g2_scale(part, s, s, s);
    }
    switch (e->sub) {
    case 0:
        if (e->trigger & 1)
            e->sub = 2;
        break;
    case 2: // the shoulders heave
        w2 = key >= 6 && key <= 34 ? (key - 10) * 8 : key >= 36 && key <= 59 ? -(key - 35) * 4
             : key >= 61 && key <= 74 ? (key - 60) * 8 : key >= 76 ? -(key - 75) * 2 : 0;
        w2 += odd * 60;
        shape_set(e, 2, 1, w1 - w2);
        shape_set(e, 2, 2, shape_get(e, 2, 2) + w2);
        if (anim_step(e, NULL)) {
            e->sub = 3;
            e->timer2 = 0;
            bk.b = 0;
            set_anim(e, SET_GAIT, 0x14, 0);
        }
        break;
    case 3: // ... and burst: the head
        anim_step(e, NULL);
        if (e->timer2 > 30 && !bk.b) {
            w1 -= (e->timer2 - 30) * 4;
            w2 += (e->timer2 - 30) * 4;
            if (w2 > 4096) {
                w2 = 4096;
                w1 = 0;
                bk.b = 1;
            }
        }
        if (bk.b == 1) {
            w2 -= 128;
            if (w2 < 0) {
                w2 = 0;
                bk.b = 2;
            }
        }
        shape_set(e, 2, 1, w1 + odd * 120);
        shape_set(e, 2, 2, w2 - odd * 120);
        if (e->timer2 == 41)
            bk_effect(e, 0, 3, 0x1FA0, e->dir / 8, 3, 0, 0, 0);
        if (e->timer2 >= 46) {
            bk.hidden = 0;
            g2_scale(3, 4096, bk.scale[3][1] + (e->timer2 - 45) * 2, 4096);
            if (!(bk.scaled >> 3 & 1)) {
                shape_set(e, 2, 1, 0);
                shape_set(e, 2, 2, 0);
                e->sub = 4;
                set_anim(e, SET_GAIT, 0x15, 0);
            }
        }
        e->timer2++;
        break;
    case 4:
        if (anim_step(e, NULL)) {
            e->sub = 5;
            e->timer2 = 0;
            set_anim(e, SET_GAIT, 0x16, 0);
        }
        break;
    case 5: // the eye
        if (e->timer2 == 20)
            bk_look(-15, 0);
        else if (e->timer2 == 30)
            bk_look(-15, 8);
        shape_down(e, 4, 1, e->timer2 * 16);
        if (++e->timer2 > 45) {
            bk_look(0, 0);
            e->sub = 6;
        }
        break;
    case 6: // the claws, one after the other
        g2_claw_grow(e, 8, 15);
        g2_claw_grow(e, 6, 20);
        g2_claw_grow(e, 7, 40);
        if (anim_step(e, NULL)) {
            e->trigger |= 2;
            e->sub = 7;
            e->timer2 = 0;
            set_anim(e, SET_GAIT, 0, 0);
        }
        break;
    case 7:
        if (e->timer2 > 30)
            anim_step(e, NULL);
        else
            e->timer2++;
        if (e->trigger & 4) {
            sound_at(e, 9);
            e->sub = 8;
            e->timer2 = 0;
            bk.scaled = bk.hidden = 0;
            set_anim(e, SET_GAIT, 0x0f, 0);
        }
        break;
    case 8: // the leap
    case 9: {
        int done = e->sub == 9 && anim_step(e, NULL);
        e->y += e->timer2++ * 30;
        if (e->sub == 8 && e->y >= e->floor_y - 1999)
            e->sub = 9;
        else if (e->sub == 9 && e->y >= e->floor_y - 399)
            e->y = e->floor_y;
        if (e->sub == 8 || e->key < 12)
            move_dir(e, i, e->dir, 200);
        if (done) {
            e->y = e->floor_y;
            e->cooldown = 10;
            new_state(e, G2_WALK);
        }
        break;
    }
    }
}

// What grows in mode 6 (0x80102d48): from key 21 the chest, from 61 the shoulders, his box all the
// time; blood out of both
static void g2_grow(Enemy *e)
{
    int key = e->key, past = key < 61 ? 0 : key > 91 ? 31 : key - 60;
    if (!e->pose_valid)
        update_pose(e);
    if (key == 30 || key == 35 || key == 50)
        bk_effect(e, 0, 0, 5072, e->dir / 8, 3, 300, 0, 0);
    if (key >= 6 && key <= 24)
        for (int sub = 0; sub < 2; sub++)
            bk_effect(e, 0, sub, sub ? 0x17B8 : 6072, rnd() * 16, 2, 400, -44 - rnd() * 2, 128 - rnd());
    if (key >= 21 && key <= 61 && !(key & 3)) {
        int x = 364 - (rnd() & 0x7F);
        bk_effect(e, 0, 0, 5072, e->dir / 8, 2, x, 200, 364 - (rnd() & 0x7F));
        bk_effect(e, 0, 0, 5072, e->dir / 8, 2, x, 200, -236 - (rnd() & 0x7F));
    }
    if (key == 15)
        bk_tint(2, 0x101030, 0x101020);
    if (key == 40)
        bk_tint(1, 0x101040, 0x101020);
    if (bk.radius < 1100)
        bk.radius += 5;
    shape_set(e, 2, 1, past * 128);
    shape_set(e, 2, 2, past * 64 - (key & 1) * 128);
    if (key >= 21 && !(bk.step & G2F_GROWN)) {
        int w = shape_get(e, 1, 1) + 64;
        shape_set(e, 1, 1, w > 4096 ? 4096 : w);
        if (w > 4096)
            bk.step |= G2F_GROWN;
    }
}

static void g2_looks(Enemy *e) // 0x80100284: the end of every frame
{
    if (!types[e->type].shapes)
        return;
    if (!e->pose_valid)
        update_pose(e);
    bk.breath = (bk.breath + 1) & 63;
    if (bk.burns)
        bk.burns--;
    if (bk.step & G2F_GROWN) {
        int s = bk.breath & 1 ? -128 : 128;
        shape_set(e, 1, 1, 4096 - bk_breaths[bk.breath] * 16);
        if (e->state != G2_CHANGE) {
            shape_set(e, 2, 1, shape_get(e, 2, 1) - s);
            shape_set(e, 2, 2, shape_get(e, 2, 2) + s);
        }
        if (bk.breath & 16)
            bk_look(15 - rnd() % 30, 15 - rnd() % 30);
    }
    bk_spray(e, 2);
    eye_step(&bk.eye[0], -17, 20, -17, 20);
    bk_twitch(e, 1);
}

// Variant 2, on the roof of the cable car (room 500; modes 0 / 1: 0x80103244, 0x801033a0). The
// script's 0x10 + n lets his claw through at place n: anim 0x10 down, 0x12 groping, 0x11 away
// again. A hit drives it out.
static void g2_roof_blow(Enemy *e, const EnemyTarget *p, int32_t r, int second)
{
    int n = e->anim - types[e->type].set_start[SET_GAIT], key = e->key;
    int hits = n == 0x10 ? key >= 9 && key <= 11 : (key >= 15 && key <= 19) || (key >= 43 && key <= 52); // frame flags 0x30000
    if (!hits || !p->can_grab || p->dead || !g2_near(e, p, G2_CLAW_PART, 0, r))
        return;
    sound_at(e, 2);
    int dead = game_player_damage(5) == 2;
    if (game_player_damage(second) == 2 || dead)
        game_player_killed();
    else
        game_player_hurt(1);
    g2_claw_blood();
    e->g2_blood = 5;
}

static void g2_roof(Enemy *e, const EnemyTarget *p)
{
    static const int16_t places[6][2] = { { -25056, -22878 }, { -20574, -23130 }, { -16020, -23040 },
                                          { -25020, -25344 }, { -22014, -25200 }, { -15948, -25596 } }; // 0x80107b3c
    switch (e->sub) {
    case 0:
        if (!(e->trigger & 0x10) || (e->trigger & 0xF) > 5)
            break;
        e->x = places[e->trigger & 0xF][0];
        e->z = places[e->trigger & 0xF][1];
        set_anim(e, SET_GAIT, 0x10, 0);
        sound_at(e, 3);
        e->sub = 1;
        break;
    case 1:
    case 2: { // his back to Leon
        int down = e->sub == 1;
        if (down || (e->key >= 21 && e->key <= 33)) {
            e->dir = (e->dir + 16384) & 32767;
            e->dir = (e->dir + turn_delta(e, p->x, p->z, down ? 128 : 8) + 16384) & 32767;
        }
        int done = anim_step(e, NULL);
        if (down && e->key == 4)
            bk.hidden = ~G2_ARM_PARTS;
        if (down && e->key >= 5 && e->key <= 9)
            e->y += 300;
        if (down && e->key == 8)
            sound_at(e, 1);
        g2_roof_blow(e, p, down ? 800 : 500, down ? 5 : 2);
        if (done) {
            e->sub = down ? 2 : 4;
            set_anim(e, SET_GAIT, down ? 0x12 : 0x11, 0);
            e->timer = 5;
        }
        break;
    }
    case 4: // out again
        if (e->timer) {
            e->timer--;
            e->y -= 300;
        }
        if (anim_step(e, NULL) && !e->timer) {
            e->trigger &= ~0x10;
            bk.hidden = ~0u;
            e->dir = (int16_t)(rnd() * 128);
            e->sub = 0;
        }
        break;
    }
}

// Variant 3, the lift (room 505; mode 9, 0x80104e0c): on bit 1 the arm reaches in with the
// room's moves 0 and 1 and draws back
static int g2_room_step(Enemy *e)
{
    if (!e->anim_set)
        return 1;
    if (e->key < e->anim_set->anims[e->anim].count - 1)
        e->key++;
    return e->key >= e->anim_set->anims[e->anim].count - 1;
}

static void g2_lift(Enemy *e, int i)
{
    const Model *set = room_sets[i];
    if (!set || set->header->num_anims < 2)
        return;
    int done;
    switch (e->sub) {
    case 0:
        e->anim_set = set;
        e->anim = e->key = 0;
        bk.a = 0;
        e->timer2 = 0; // his speed (obj+0x144)
        if (e->trigger & 1)
            e->sub = 1;
        break;
    case 1:
        if (e->key == 17)
            bk.hidden &= ~(1u << 4);
        if (e->key == 14)
            bk.hidden &= ~(1u << 5);
        if (e->key == 11)
            bk.hidden &= ~(7u << 6);
        done = g2_room_step(e);
        move_dir(e, i, e->dir, e->timer2);
        if (e->key >= 11)
            e->timer2 += 70;
        if (done) {
            e->sub = 2;
            e->timer = 10;
            e->anim = 1;
            e->key = 0;
        }
        break;
    case 2: // shaking
        if (e->timer-- == 0) {
            e->sub = 3;
            e->timer2 = 0;
        }
        e->x += 16 - (rnd() & 31);
        e->z += 16 - (rnd() & 31);
        break;
    case 3:
        done = g2_room_step(e);
        move_dir(e, i, e->dir, e->timer2);
        e->timer2 -= 4;
        if (e->key == 25)
            bk.hidden |= 1u << 4;
        if (e->key == 30)
            bk.hidden |= 1u << 5;
        if (done) {
            bk.hidden |= 7u << 6;
            e->sub = 0;
        }
        break;
    }
}

static void g2_tick(Enemy *e, int i, const EnemyTarget *p, uint32_t d)
{
    int32_t fwd;
    g2_victim_tick(e);
    if (e->g2_held && e->state != G2_SWIPE) { // stopped with Leon on his claw
        e->g2_held = 0;
        game_player_grabbed(0);
    }
    if (e->cooldown)
        e->cooldown--;
    if (e->g2_scrape)
        e->g2_scrape--;
    if (e->g2_window && --e->g2_window == 0 && e->g2_points && --e->g2_points)
        e->g2_window = 16; // a point less every 16 frames
    if (e->state != G2_PUPPET && e->state != G2_ENTER && e->state != G2_CHANGE && e->g2_time) {
        if (e->hp <= 500)
            e->g2_time--;
        if (e->g2_heal)
            e->g2_heal--;
        else {
            e->g2_heal = 7;
            if (!easy() && !e->aggr && e->hp > 0 && e->hp < 500)
                e->hp++; // he heals: one every 8 frames
        }
    }
    if (e->g2_blood) {
        int32_t at[3];
        e->g2_blood--;
        g2_point(e, G2_CLAW_PART, 1000, at);
        game_blood(e->g2_blood & 1, at[0], at[1], at[2], e->dir, 15, e->floor_y);
    }
    switch (e->state) {
    case G2_PUPPET:
        if (g2_variant(e) == 2)
            g2_roof(e, p);
        else
            g2_lift(e, i);
        break;
    case G2_ENTER:
        g2_enter(e, i);
        break;
    case G2_WALK: {
        if (e->sub == 0) {
            set_anim(e, SET_GAIT, e->aggr ? 2 : 1, 0);
            e->sub = 1;
            break;
        }
        int delta = turn_delta(e, p->x, p->z, in_cone(e, p->x, p->z, 0x338) ? 0x20 : 0x30);
        e->dir = (e->dir + delta) & 32767;
        if (anim_step(e, &fwd) && (rnd() & 1))
            sound_at(e, 13);
        if (fwd > 0)
            move_dir(e, i, e->dir, fwd);
        if (e->aggr) { // variant 1's check (0x80100e8c)
            if (d < 1500 && in_cone(e, p->x, p->z, 0x400))
                new_state(e, G2_PATH);
            else if (!p->dead && p->can_grab && !e->cooldown && d < 3000 && in_cone(e, p->x, p->z, 0x270))
                new_state(e, G2_CLAW);
            break;
        }
        // 0x80100c4c, later ones over earlier ones: below 100 HP the change; close by
        // (< 1500, +-0x400) mode 5; the lunge 2501-3399 (+-0x400, no cooldown), the swipe
        // within 2500 (+-0x4c8, cooldown under 10), the sweep within 3400 while the
        // cooldown runs (+-0x270, Leon running, 1 in 4) - none with Leon held
        if (e->hp < 100 || !e->g2_time) {
            e->aggr = 1;
            new_state(e, G2_CHANGE);
            break;
        }
        if (d < 1500 && in_cone(e, p->x, p->z, 0x400)) {
            new_state(e, G2_PATH);
            break;
        }
        if (p->dead || !p->can_grab)
            break;
        int next = -1;
        if (!e->cooldown && d > 2500 && d < 3400 && in_cone(e, p->x, p->z, 0x400))
            next = G2_LUNGE;
        if (d < 2500 && in_cone(e, p->x, p->z, 0x4c8) && e->cooldown < 10)
            next = G2_SWIPE;
        if (e->cooldown && d < 3400 && (p->noise & 4) && in_cone(e, p->x, p->z, 0x270) && !(rnd() & 3))
            next = G2_SWEEP;
        // Leon below 60 HP: an attack chosen is held back (mode 3) two times, the third goes
        if (next >= 0 && p->hp > 0 && p->hp < 60) {
            if (++e->g2_hold < 3)
                next = G2_HOLD;
            else
                e->g2_hold = 0;
        }
        if (next >= 0)
            new_state(e, next);
        break;
    }
    case G2_HOLD: // anim 0x17 (blend 0x0f: turns 32 a tick to Leon while it lasts); at its end
                  // within 3400 the lunge (mode 2) or, 1 in 4, a feint: anim 6 to key 18, then
                  // mode 1 (cooldown 15); farther mode 1 (15). Its check (0x8010186c): below 100
                  // the change; from key 11, Leon coming at it (his speed obj+0x144 > 0 facing it,
                  // or < 0 backing into it - here: nearer than a tick ago) within 1500 and
                  // +-0x400: the swipe; outside +-0x400 or 5001 away: from key 26 mode 1 (10)
        if (e->sub == 0) {
            set_anim(e, SET_GAIT, 0x17, 0);
            e->timer = 15;
            e->timer2 = (int16_t)(d < 32767 ? d : 32767);
            e->sub = 1;
        }
        if (e->hp < 100 || !e->g2_time) {
            e->aggr = 1;
            new_state(e, G2_CHANGE);
            break;
        }
        {
            int near = in_cone(e, p->x, p->z, 0x400), coming = (int)d < e->timer2;
            e->timer2 = (int16_t)(d < 32767 ? d : 32767);
            if (e->sub == 1) {
                if (e->timer > 0) {
                    e->timer--;
                    e->dir = (e->dir + turn_delta(e, p->x, p->z, 32)) & 32767;
                }
                int done = anim_step(e, &fwd);
                if (fwd > 0)
                    move_dir(e, i, e->dir, fwd);
                if (p->can_grab && !p->dead && e->key >= 11 && near && d < 1500 && coming) {
                    e->g2_hold = 0;
                    new_state(e, G2_SWIPE);
                    break;
                }
                if ((!near || d > 5000) && e->key >= 26) {
                    e->cooldown = 10;
                    new_state(e, G2_WALK);
                    e->sub = 1;
                    set_anim(e, SET_GAIT, 1, 0);
                    break;
                }
                if (done) {
                    if (d < 3400 && (rnd() & 3)) {
                        new_state(e, G2_LUNGE);
                    } else if (d < 3400) {
                        set_anim(e, SET_GAIT, 6, 0);
                        e->sub = 3;
                    } else {
                        e->cooldown = 15;
                        new_state(e, G2_WALK);
                        e->sub = 1;
                        set_anim(e, SET_GAIT, 1, 0);
                    }
                }
            } else { // the feint
                anim_step(e, &fwd);
                if (fwd > 0)
                    move_dir(e, i, e->dir, fwd);
                if (e->key == 18) {
                    e->cooldown = 15;
                    new_state(e, G2_WALK);
                    e->sub = 1;
                    set_anim(e, SET_GAIT, 1, 0);
                }
            }
        }
        break;
    case G2_PATH: // anim 1 (2 in variant 1) backwards (FUN_8001581c with 1, FUN_800289d4 with
                  // 0x10080) for 40 ticks (obj+0x158), turning 32 a tick to Leon,
                  // half speed for 11 ticks (obj+0x14e, the blend counter from 0x1f, >= 21);
                  // its check (0x80102818): +-0x400 and 2501 or more away:
                  // mode 1; at the end mode 1, but within 3000 and +-0x400 mode 2 or 4 (rand &
                  // 1; with Leon at 0 HP 4) - variant 1 the claw for both
        if (e->sub == 0) {
            set_anim(e, SET_GAIT, e->aggr ? 2 : 1, 0);
            e->timer = 40;
            e->sub = 1;
        }
        e->dir = (e->dir + turn_delta(e, p->x, p->z, 32)) & 32767;
        anim_back(e, &fwd);
        if (e->timer >= 30) // obj+0x14e, the blend from the last pose (31 down), still >= 21
            fwd /= 2;
        if (fwd > 0)
            move_dir(e, i, (e->dir + 16384) & 32767, fwd);
        if (in_cone(e, p->x, p->z, 0x400) && d > 2500) {
            new_state(e, G2_WALK);
            e->sub = 1;
            break;
        }
        if (--e->timer < 0) {
            int next = G2_WALK;
            if (!p->dead && p->can_grab && d < 3000 && in_cone(e, p->x, p->z, 0x400))
                next = e->aggr ? G2_CLAW : (rnd() & 1) || p->hp <= 0 ? G2_SWIPE : G2_LUNGE;
            new_state(e, next);
            if (next == G2_WALK)
                e->sub = 1;
        }
        break;
    case G2_CHANGE: // anim 0x0e, sound 12, HP held (9000 while it plays); he grows and bleeds
                    // (g2_grow); then mode 1 with his HP back (at most 100) and the cooldown 10
        if (e->sub == 0) {
            set_anim(e, SET_GAIT, 0x0e, 0);
            sound_at(e, 12);
            e->timer2 = (int16_t)e->hp;
            e->sub = 1;
            if (!e->pose_valid)
                update_pose(e);
            bk_effect(e, 0, 0, 5072, e->dir / 8, 3, 400, 100, 0);
        }
        e->hp = 9000;
        g2_grow(e);
        {
            int done = anim_step(e, &fwd);
            if (fwd > 0)
                move_dir(e, i, e->dir, fwd);
            if (done) {
                e->hp = e->timer2 > 100 ? 100 : e->timer2;
                e->cooldown = 10;
                new_state(e, G2_WALK);
                e->sub = 1;
                set_anim(e, SET_GAIT, 2, 0);
            }
        }
        break;
    case G2_CLAW: { // anim 12 or 13, turning 8 a tick to Leon (16 more on the hit keys: frame
                    // flag 0x10000, 27-34 / 26-43); there part 6 or 500 along it within 800
                    // (x and z, FUN_800151d4), once: FUN_8003cf38(5) twice, sound 6, blood;
                    // at the end mode 1, cooldown 20
        static const uint8_t hit_keys[2][2] = { { 27, 34 }, { 26, 43 } };
        if (e->sub == 0) {
            e->iv_hit = (uint8_t)(rnd() & 1);
            set_anim(e, SET_GAIT, 12 + e->iv_hit, 0);
            e->g2_guard = 0;
            e->sub = 1;
        }
        e->dir = (e->dir + turn_delta(e, p->x, p->z, 8)) & 32767;
        int done = anim_step(e, &fwd);
        if (fwd > 0)
            move_dir(e, i, e->dir, fwd);
        const uint8_t *k = hit_keys[e->iv_hit & 1];
        if (e->key >= k[0] && e->key <= k[1]) {
            e->g2_guard = 1;
            e->dir = (e->dir + turn_delta(e, p->x, p->z, 16)) & 32767;
            if (e->sub == 1 && p->can_grab && !p->dead) {
                static const int32_t at[2][3] = { { 0, 0, 0 }, { 0, 500, 0 } };
                if (!e->pose_valid)
                    update_pose(e);
                for (int n = 0; n < 2 && e->sub == 1; n++) {
                    int32_t hx, hy, hz;
                    bone_point(e, 6 < types[e->type].model.header->num_bones ? 6 : 0, at[n], &hx, &hy, &hz);
                    int64_t dx = p->x - hx, dz = p->z - hz;
                    if (dx * dx + dz * dz < 800 * 800) {
                        e->sub = 2;
                        sound_at(e, 6);
                        game_blood(0, p->x, p->y - 1400, p->z, e->dir, 30, p->y);
                        g2_claw_blood();
                        int r = game_player_damage(5);
                        if (r != 2)
                            r = game_player_damage(5);
                        if (r == 2)
                            game_player_killed();
                        else
                            game_player_hurt(((p->dir - e->dir + 8192) & 32767) < 16384 ? 2 : 1);
                    }
                }
            }
        }
        if (done) {
            e->cooldown = 20;
            new_state(e, G2_WALK);
            e->sub = 1;
            set_anim(e, SET_GAIT, 2, 0);
        }
        break;
    }
    case G2_LUNGE: { // 0x80101178: anim 6 (from key 15 while Leon has more than 60 HP), the blow on
                     // keys 27-34; Leon within 3000 at key 40: anim 7, a second one on 11-21, which
                     // gets him even while he reels
        if (e->sub == 0) {
            set_anim(e, SET_GAIT, 6, p->hp > 60 ? 15 : 0);
            e->timer = 15;
            e->g2_second = e->g2_again = e->g2_guard = 0;
            e->sub = 1;
        }
        int done = anim_step(e, &fwd);
        if (e->timer > 0) { // half as far while the pose blends in (obj+0x14e)
            e->timer--;
            fwd /= 2;
        }
        if (fwd > 0)
            move_dir(e, i, e->dir, fwd);
        if (done) {
            g2_walk(e, 20);
            break;
        }
        if (!e->g2_second && e->key >= 6 && e->key <= 18) {
            e->dir = (e->dir + turn_delta(e, p->x, p->z, 8)) & 32767;
            if (d > 3800 || !in_cone(e, p->x, p->z, 0x590)) {
                g2_walk(e, 10);
                break;
            }
        }
        if (!e->g2_second && e->key == 40 && d < 3000) {
            set_anim(e, SET_GAIT, 7, 0);
            e->timer = 15;
            e->g2_second = 1;
            e->g2_again = !p->can_grab && p->hp > 0;
        }
        if (e->g2_second ? e->key >= 11 && e->key <= 21 : e->key >= 27 && e->key <= 34) {
            e->g2_guard = 1;
            e->dir = (e->dir + turn_delta(e, p->x, p->z, 0x20)) & 32767;
            if (e->g2_second && !in_cone(e, p->x, p->z, 0x400))
                e->dir = (e->dir + 0x80 * 8) & 32767;
            if ((p->can_grab || e->g2_again) && !p->dead &&
                (g2_near(e, p, G2_CLAW_PART, -300, 1200) || g2_near(e, p, G2_CLAW_PART, 400, 1200))) {
                // from the side it swings to; the second one from the other side
                int behind = ((p->dir - (angle_to(e, p->x, p->z) - 8192) + 8192) & 32767) < 16384;
                g2_strike(e, p, 20, 1 + (behind ^ e->g2_second), 3, 6);
            }
            g2_wall(e);
        }
        break;
    }
    case G2_SWIPE: // 0x80101b78: the hand seizes Leon (anim 5) and drags him along; weak, he is run
                   // through, else let go and struck
        switch (e->sub) {
        case 0:
            set_anim(e, SET_GAIT, 5, 0);
            e->dir = (e->dir + turn_delta(e, p->x, p->z, 0x20)) & 32767;
            e->g2_second = 0;
            e->sub = 1;
            // fall through
        case 1: {
            int done = anim_step(e, &fwd);
            if (fwd > 0)
                move_dir(e, i, e->dir, fwd);
            if (!done && e->key >= 5 && e->key <= 20) {
                if (!e->g2_second) {
                    e->dir = (e->dir + turn_delta(e, p->x, p->z, 0x80)) & 32767;
                    if (p->can_grab && !p->dead && g2_near(e, p, G2_HAND_PART, 0, 800)) {
                        e->g2_second = e->g2_held = 1;
                        grab.dir = p->dir;
                        game_player_grabbed(1);
                        game_player_voice(0);
                        sound_at(e, 8);
                    }
                }
                if (e->g2_held) {
                    int32_t at[3], x = p->x, z = p->z;
                    int diff = ((angle_to(e, x, z) + 16384 - grab.dir + 16384) & 32767) - 16384;
                    g2_point(e, G2_HAND_PART, 0, at);
                    if (!game_blocked(x, z, at[0], z, p->y))
                        x = at[0];
                    if (!game_blocked(x, z, x, at[2], p->y))
                        z = at[2];
                    grab.dir = (int16_t)((grab.dir + (diff > 2048 ? 2048 : diff < -2048 ? -2048 : diff)) & 32767);
                    if (types[e->type].set_start[2] < types[e->type].model.header->num_anims)
                        game_player_pose(&types[e->type].model, types[e->type].set_start[2], 0, x, z, grab.dir);
                    if (!(e->key & 3))
                        game_blood(0, x, p->y - 1400, z, e->dir, 15, p->y);
                }
                break;
            }
            if (e->g2_held) {
                e->g2_held = 0;
                game_player_grabbed(0);
            }
            if (e->g2_second)
                e->dir = (e->dir + turn_delta(e, p->x, p->z, 0x40)) & 32767;
            if (!done)
                break;
            if (!e->g2_second || p->dead)
                g2_walk(e, 15);
            else if (p->hp <= 20)
                e->sub = 2;
            else if (((rnd() >> (rnd() & 3)) & 3) == 0)
                new_state(e, G2_LUNGE);
            else
                e->sub = 5;
            break;
        }
        case 2: { // both moves go from one point (FUN_80015534)
            int32_t ox, oz;
            e->dir = (int16_t)angle_to(e, p->x, p->z);
            set_anim(e, SET_GAIT, 9, 0);
            turned_offset(&types[e->type].model, e->anim, 0, e->dir, &ox, &oz);
            grab.ax = e->x - ox;
            grab.az = e->z - oz;
            grab.dir = e->dir;
            g2_claw_blood();
            game_player_damage(500);
            credit_kill(e, 0);
            game_player_grabbed(1);
            e->g2_kill = 1;
            e->sub = 3;
            break;
        }
        case 3: {
            int32_t ox, oz, at[3];
            if (anim_step(e, NULL)) {
                set_anim(e, SET_GAIT, 0x17, 0);
                e->sub = 4;
                break;
            }
            turned_offset(&types[e->type].model, e->anim, e->key, e->dir, &ox, &oz);
            e->x = grab.ax + ox;
            e->z = grab.az + oz;
            if (e->key == 6)
                sound_at(e, 5);
            if (e->key >= 7 && !(e->key & 3)) {
                g2_point(e, G2_CLAW_PART, 0, at);
                game_blood(1, at[0], at[1], at[2], e->dir, 20, e->floor_y);
            }
            break;
        }
        case 4: // Leon is dead
            anim_step(e, NULL);
            break;
        case 5:
            set_anim(e, SET_GAIT, 9, 1);
            e->dir = (e->dir + turn_delta(e, p->x, p->z, 0x20)) & 32767;
            e->g2_second = 0;
            e->sub = 6;
            // fall through
        default:
            if (g2_swing(e, i, p, 15))
                g2_walk(e, e->g2_second ? (rnd() & 7) + 10 : 30);
            break;
        }
        break;
    case G2_SWEEP: // 0x80104884: the blow alone, 30
        if (e->sub == 0) {
            set_anim(e, SET_GAIT, 9, 1);
            e->g2_second = e->g2_guard = 0;
            e->sub = 1;
        }
        if (!e->g2_second)
            e->dir = (e->dir + turn_delta(e, p->x, p->z, 0x20)) & 32767;
        if (g2_swing(e, i, p, 30))
            g2_walk(e, 10);
        break;
    case G2_FLINCH: // 0x801065f4: up to key 15
        if (e->sub == 0) {
            set_anim(e, SET_GAIT, ((p->dir - e->dir + 8192) & 32767) < 16384 ? 3 : 4, 0);
            sound_at(e, 9);
            e->g2_hold++;
            e->sub = 1;
        }
        anim_step(e, &fwd); // from behind forward, else back
        if (fwd)
            move_dir(e, i, e->dir, fwd);
        if (e->key >= 15)
            g2_walk(e, e->cooldown);
        break;
    case ST_DYING:
        if (e->sub == 0) {
            set_anim(e, SET_GAIT, 10, 0);
            sound_at(e, 8);
            e->sub = 1;
        }
        if (anim_step(e, NULL))
            e->state = ST_DEAD;
        break;
    default:
        anim_step(e, NULL);
        break;
    }
}

// Each weapon wears him down (points 0x80107b5b by its number, 0x8010516c); at 12 he flinches -
// not in the middle of an attack - and once for falling below 200 HP
static void g2_shot(Enemy *e, int weapon, int box)
{
    static const uint8_t points[19] = { 3, 1, 4, 4, 3, 10, 20, 6, 10, 8, 20, 8, 3, 2, 20, 1, 0, 20, 2 };
    if (e->state == G2_PUPPET && e->sub == 2) { // away with it (obj+0x1d3)
        e->sub = 4;
        e->timer = 5;
        set_anim(e, SET_GAIT, 0x11, 0);
    }
    if (e->state == G2_PUPPET || e->state == G2_ENTER)
        return;
    bk_marks(e, weapon, box);
    bk.twitch = 1;
    if (e->state == G2_CHANGE) { // HP 9000 while it plays: nothing happens
        e->hp = 9000;
        return;
    }
    if (e->hp < 0) {
        if (e->aggr) {
            new_state(e, ST_DYING);
            return;
        }
        e->hp = 10; // he has to change first (0x80106758, obj+0x21c & 0x100)
    }
    if (weapon != 1)
        sound_at(e, 2);
    if (!e->g2_low && e->hp < 200) {
        e->g2_points = 50;
        e->g2_low = 1;
    }
    if (e->state == G2_FLINCH)
        return;
    e->g2_points += weapon >= 0 && weapon < 19 ? points[weapon] : 0;
    if (!e->g2_window)
        e->g2_window = 16;
    if (e->g2_points < 12 || e->state == G2_SWIPE ||
        ((e->state == G2_LUNGE || e->state == G2_SWEEP || e->state == G2_CLAW) && e->g2_guard))
        return;
    e->g2_points = e->g2_window = 0;
    new_state(e, G2_FLINCH);
}

static void g2_turns(Enemy *e, int i, const EnemyTarget *p, uint32_t d)
{
    g2_tick(e, i, p, d);
    g2_looks(e);
}

static void g2_struck(Enemy *e, int i, const Hit *h)
{
    (void)i;
    if (e->state != G2_PUPPET && e->state != G2_ENTER)
        e->hp -= h->damage;
    game_blood(0, e->x, e->y - 1600, e->z, h->dir, 20, e->floor_y);
    g2_shot(e, h->weapon, h->box);
}

static int g2_spared(const Enemy *e)
{
    return e->state == G2_ENTER || e->state == G2_CHANGE || (e->state == G2_PUPPET && !g2_claw_out(e));
}

static int g2_bodies(const Enemy *e, const Body **list)
{
    static Body body[] = { { -1, 0, 900 } }; // grows in his change
    body[0].radius = bk.radius;
    *list = body;
    return body_there(e) && e->state != G2_PUPPET && e->state != G2_ENTER;
}

const EnemyKind g2_kind = {
    .reset = bk_reset,
    .spawn = g2_spawn,
    .tick = g2_turns,
    .struck = g2_struck,
    .spared = g2_spared,
    .bodies = g2_bodies,
    .wall = 900,
};
