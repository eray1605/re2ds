// re2ds - the moth.
//
// The giant moth (type 0x3a, room 613; overlay 0x80100000, docs/enemy-
// others.md section 8). Mostly on the floor: it rests, crawls at Leon,
// turns about, and takes off in arcs (vertical speed and gravity per flight
// class, y += vertical speed a tick: FUN_80014cf0), ramming Leon on the way
// (20 HP) or clinging to him (3 HP every 4 ticks until he shakes it off).
// Hurt to two thirds and to one third it flies off to rest on a wall; it
// also dusts spores from above. Variant 0x10 starts on the wall and waits for
// the room script (member 0x17) or a hit. Magnums, shotguns and the bowgun
// knock it out of the air. States as its AI modes (obj+5 of routine 1,
// table 0x80104a5c) + 1.
#include <nds.h>
#include <stdint.h>
#include <stdlib.h>

#include "moth.h"
#include "anim.h"
#include "bursts.h"
#include "enemy.h"
#include "game.h"
#include "grab.h"
#include "move.h"
#include "partner.h"
#include "pose.h"
#include "shadow.h"
#include "state.h"
#include "victim.h"
#include "voice.h"

static uint8_t moth_clinging;   // a moth holds Leon (0x800c77f0 & 0x20)

enum {
    MO_IDLE = 1,                // mode 0 (0x801004a0): rests 30-61 ticks (20 after a hit)
    MO_DECIDE,                  // mode 1 (0x80100558)
    MO_HOP,                     // mode 2 (0x80100738): take off, arc, land, wait
    MO_CLING,                   // mode 3 (0x80100c50): onto Leon, holds, lets go
    MO_TURN,                    // mode 4 (0x8010117c): turns to Leon, wobbling
    MO_WALK,                    // mode 5 (0x801014d8): walks at Leon for half the way
    MO_AWAY,                    // mode 6 (0x80101674): turns about towards a wall
    MO_WALL,                    // mode 7 (0x80101808): lands on a wall, rests, leaves
    MO_SPORE,                   // mode 8 (0x80101b9c): rises, flutters, dusts spores
    MO_CRAWL,                   // mode 9 (0x80101e04): crawls at Leon (no wings, or far)
    MO_PERCH,                   // mode 10 (0x801020f0): variant 0x10 on the wall
    MO_GLIDE,                   // mode 11 (0x80102220): take off, long glide, land
    MO_FLEE,                    // mode 12 (0x801026fc): walks off for 450 ticks
    MO_BURN,                    // routine 2, the flamethrower's step 2 (0x80103060): the wings burn off
    MO_FALL,                    // routine 2, magnums / shotguns / bowgun (0x80102b14): knocked down
};
#define MO_HEIGHT 0x30F         // flying height over the floor
#define MO_REACH 0x73A          // FUN_80104448: within 1850 ...
#define MO_CONE 0x180           // ... and +-0x180 of its facing
#define MO_RAM_DAMAGE 20        // FUN_801044f4 (FUN_8003cf38(20) / FUN_8006139c(20))
// flight class (obj+0x222, table 0x80104ab0): forward speed, the vertical
// speed the take-off ends below, gravity
static const int16_t mo_flight[4][3] = { { 500, -140, 10 }, { 360, -340, 30 }, { 180, -320, 40 }, { 10, -200, 40 } };

// Its effects (table 0x80104c44: id, sub, size) from the middle of a part towards Leon
// (0x8010468c) ...
static const struct { uint8_t id, sub; uint16_t size; } mo_fx[14] = {
    { 0, 0x19, 0x2000 }, { 0, 0x19, 0x2800 }, { 0, 1, 0x1800 }, { 5, 4, 0x1000 }, { 5, 1, 0x1000 }, { 0x20, 0, 0x2800 },
    { 0x21, 0, 0x2000 }, { 5, 4, 0x1800 }, { 4, 0x0F, 0x1000 }, { 4, 0x0F, 0x1800 }, { 6, 0, 0x1000 }, { 4, 0x0C, 0x2000 },
    { 0, 9, 0x2800 }, { 5, 1, 0x1800 } };
#define MO_FX_FLOOR 6           // the dust its wings stir up, on the floor
static void moth_effect(Enemy *e, int part, int kind)
{
    int32_t x, y, z;
    if (!e->pose_valid)
        update_pose(e);
    bone_point(e, part, NULL, &x, &y, &z);
    game_enemy_effect(mo_fx[kind].id, mo_fx[kind].sub, x, y, z, mo_fx[kind].size / 64, angle_to(e, leon_x, leon_z) / 8);
}

// ... or from one of 18 points along its facing (0x801047b8, table 0x80104c98: part, x, y, z)
static void moth_effect_at(Enemy *e, int kind, int at)
{
    static const int16_t points[18][4] = {
        { 3, 0, 0, 0 }, { 3, -200, 0, -1400 }, { 3, 400, 0, -800 }, { 4, 0, 0, -500 }, { 5, 0, 0, 0 }, { 5, 200, 0, 1300 },
        { 5, -300, 0, 900 }, { 6, 0, 0, 400 }, { 3, -600, -200, -1300 }, { 3, 500, -100, -1400 }, { 5, 700, -300, 1500 },
        { 5, -400, -200, 1600 }, { 0, 0, -300, 0 }, { 0, 0, -290, 0 }, { 0, -500, -300, 600 }, { 0, -750, 50, -450 },
        { 0, -900, -50, 200 }, { 0, -1000, 300, -700 } };
    const int16_t *q = points[at];
    const int32_t local[3] = { q[1], q[2], q[3] };
    int32_t x, y, z;
    if (!e->pose_valid)
        update_pose(e);
    if (kind == MO_FX_FLOOR) { // under the part, the point turned with its body only (0x801048d4)
        bone_point(e, q[0], NULL, &x, &y, &z);
        x += (q[1] * cosLerp(e->dir) + q[3] * sinLerp(e->dir)) >> 12;
        z += (-q[1] * sinLerp(e->dir) + q[3] * cosLerp(e->dir)) >> 12;
        y = e->floor_y;
    } else {
        bone_point(e, q[0], local, &x, &y, &z);
    }
    game_enemy_effect(mo_fx[kind].id, mo_fx[kind].sub, x, y, z, mo_fx[kind].size / 64, e->dir / 8);
}

static void moth_dust(Enemy *e) // 0x801008ac: taking off, landing, rising to dust its spores
{
    static const uint8_t at[6] = { 1, 8, 3, 10, 6, 7 };
    for (int k = 0; k < 6; k++)
        moth_effect_at(e, MO_FX_FLOOR, at[k]);
}

static const uint8_t mo_hit_fx[20] = { 0, 0, 0, 0, 0, 1, 1, 1, 1, 3, 3, 9, 1, 1, 11, 0, 3, 3, 0, 3 }; // 0x80104b6b
static void moth_light_fx(Enemy *e, int weapon) // 0x80102850: in the middle or 300 over it (0x80104b7f)
{
    if ((0x2A3FC >> weapon & 1) && !e->mo_onwall)
        moth_effect_at(e, mo_hit_fx[weapon], 12);
    else
        moth_effect(e, 0, mo_hit_fx[weapon]);
}

// Its wings beat over the animation (0x801040c0: 0x8010416c 12 ticks after a hit on the floor,
// 0x8010420c while they burn): from -256 up to 768 and back, 512 a tick (0x80104324)
static void moth_beat(Enemy *e, int ticks)
{
    e->mo_beat = (uint8_t)ticks;
    e->mo_beat_at = -256;
    e->mo_beat_down = 0;
}

static void moth_beat_tick(Enemy *e)
{
    if (!e->mo_beat)
        return;
    if (e->mo_beat != 255)
        e->mo_beat--;
    e->mo_beat_at += e->mo_beat_down ? -512 : 512;
    if (e->mo_beat_at >= 768 || e->mo_beat_at <= -256) {
        e->mo_beat_at = e->mo_beat_down ? -256 : 768;
        e->mo_beat_down ^= 1;
    }
    e->pose_valid = 0;
}

void moth_beat_pose(Enemy *e) // parts 3 and 4, mirrored 5 and 6 (0x8010400c)
{
    for (int k = 3; k < 7; k++) {
        e->pose_rot[k][0] = (int16_t)((k < 5 ? -e->mo_beat_at : e->mo_beat_at) * 8 & 32767);
        e->pose_rot[k][1] = 0;
    }
}

static void moth_spawn(Enemy *e)
{
    e->hp = easy() ? 200 : 250;  // 0x801001ac
    e->floor_y = e->y < -1800 ? 0 : e->y;
    e->mo_wings = 1;            // obj+0x221 bit 0
    e->mo_wing_hp = 30;         // obj+0x22f (0x80100358)
    e->mo_rests = 2;            // obj+0x22d
    if (e->flags & 0x10) {
        e->mo_onwall = 1;
        e->mo_air = 1;
        set_anim(e, SET_GAIT, 8, 0);
        new_state(e, MO_PERCH);
    } else {
        e->y = e->floor_y;
        set_anim(e, SET_GAIT, 0, 0);
        new_state(e, MO_IDLE);
    }
}

// x, z, forward speed and vertical speed along its facing + off (FUN_80014cf0)
static void moth_fly(Enemy *e, int i, int16_t off)
{
    move_dir(e, i, (int16_t)((e->dir + off) & 32767), e->speed);
    e->y += e->vspeed;
}

// Within reach of Leon, in its cone, he alive and not held (FUN_80104448)
static int moth_reaches(const Enemy *e, const EnemyTarget *p, uint32_t d)
{
    return d < MO_REACH && in_cone(e, p->x, p->z, MO_CONE) && !p->dead && p->can_grab && grab.enemy < 0;
}

// Two thirds and one third of its HP send it off to rest (0x801029dc); a
// hit on the wall too
static void moth_hurt_check(Enemy *e)
{
    if (e->mo_onwall)
        e->mo_rest = 1;
    int max = easy() ? 200 : 250;
    if (e->mo_rests && !e->mo_rest && e->mo_wings && e->hp < e->mo_rests * max / 3) {
        e->mo_rest = 1;
        e->mo_rests--;
    }
}

// ... and flies off then (0x801006f4)
static int moth_to_rest(Enemy *e)
{
    if (!(e->flags & 1) && e->mo_rest && e->mo_wings) {
        new_state(e, MO_AWAY);
        return 1;
    }
    return 0;
}

static void moth_cling_start(Enemy *e)
{
    new_state(e, MO_CLING);
}

// The ram on the way (FUN_801044f4): Leon, else the partner, thrown back
// (FUN_80104614: routine 2, state 2 + side); once a flight
static void moth_ram(Enemy *e, const EnemyTarget *p, uint32_t d)
{
    if (e->mo_rammed || !e->mo_bump)
        return;
    e->dir = (e->dir + turn_delta(e, p->x, p->z, 4)) & 32767;
    EnemyTarget her;
    if (!moth_reaches(e, p, d)) { // not Leon: the partner (0x80104590)
        if (!partner_target(&her) || !moth_reaches(e, &her, (uint32_t)partner_distance(e)))
            return;
        p = &her;
    }
    sound_at(e, 4);
    if (p->partner) {
        partner_bitten(e, MO_RAM_DAMAGE);
    } else if (game_player_damage(MO_RAM_DAMAGE) == 2) {
        game_player_killed();
    } else {
        game_player_hurt(((p->dir - e->dir + 8192) & 32767) < 16384 ? 2 : 1);
    }
    e->mo_rammed = 1;
    e->dir = (e->dir + ((rnd() & 1) ? 0x80 : -0x80) * 8) & 32767;
}

// mid-air: a wall when it may rest (mode 7), Leon when it may cling (mode 3),
// while it moves up or down slowly (|vertical speed| < 2 x gravity)
static int moth_air_checks(Enemy *e, const EnemyTarget *p, uint32_t d, int blocked)
{
    if (abs(e->vspeed) >= 2 * e->mo_grav)
        return 0;
    if (e->mo_wall_ok && blocked) {
        new_state(e, MO_WALL);
        return 1;
    }
    if (e->mo_grab && moth_reaches(e, p, d)) {
        moth_cling_start(e);
        return 1;
    }
    return 0;
}

// take-off (0x801007b0): rising faster and faster until the class's speed
static void moth_takeoff(Enemy *e)
{
    int c = e->mo_class < 4 ? e->mo_class : 3;
    if (e->sub2 == 0) {
        e->sub2 = 1;
        e->vspeed = -20;
        e->speed = 0;
        e->mo_grav = mo_flight[c][2];
        e->mo_air = 1;
        e->mo_rammed = 0;
        set_anim(e, SET_GAIT, 1, 0);
        moth_dust(e);
    }
    e->vspeed -= 20;
    e->y += -0x36 + (e->vspeed >> 4);
    if (e->vspeed < mo_flight[c][1]) {
        e->sub = 1;
        e->sub2 = 0;
        e->speed = mo_flight[c][0];
        set_anim(e, SET_GAIT, 4, 0);
    }
}

// the landing (0x80100ae4): onto the floor, a small bounce, slowing down
static void moth_landing(Enemy *e, int i)
{
    if (e->sub2 == 0) {
        e->sub2 = 1;
        set_anim(e, SET_GAIT, 0, 0);
        e->y = e->floor_y;
        e->vspeed = -80;
        moth_dust(e);
        sound_at(e, 7);
    }
    moth_fly(e, i, 0);
    e->speed -= 10;
    if (e->speed < 11)
        e->speed = 5;
    e->vspeed += 30;
    if (e->vspeed > 0 && e->y >= e->floor_y) {
        e->y = e->floor_y;
        e->sub = 3;
        e->sub2 = 0;
        e->mo_air = 0;
        sound_at(e, 7);
    }
}

// after it: 15-30 ticks, then decides again (crawls when Leon is dead)
static void moth_landed(Enemy *e, const EnemyTarget *p)
{
    if (e->sub2 == 0) {
        e->sub2 = 1;
        e->timer = (rnd() & 15) + 15;
    }
    if (--e->timer <= 0)
        new_state(e, p->dead ? MO_CRAWL : MO_DECIDE);
    else
        moth_to_rest(e);
}

// the arc of mode 2 (0x8010092c): gravity all the way; lands within its
// flying height over the floor on the way down
static void moth_arc(Enemy *e, int i, const EnemyTarget *p, uint32_t d)
{
    moth_ram(e, p, d);
    e->vspeed += e->mo_grav;
    int32_t x0 = e->x, z0 = e->z;
    moth_fly(e, i, 0);
    int blocked = e->speed > 8 && abs(e->x - x0) + abs(e->z - z0) < e->speed / 2;
    if (e->vspeed < 0 || e->y + MO_HEIGHT < e->floor_y) {
        moth_air_checks(e, p, d, blocked);
    } else {
        e->sub = 2;
        e->sub2 = 0;
    }
}

// the glide of mode 11 (0x80102298): up until it stops rising, down to half
// that height, there gravity turns about (it levels out), then holds; lands
// within 0xc3 of the floor
static void moth_glide(Enemy *e, int i, const EnemyTarget *p, uint32_t d)
{
    moth_ram(e, p, d);
    e->vspeed += e->mo_grav;
    int32_t x0 = e->x, z0 = e->z;
    moth_fly(e, i, 0);
    int blocked = e->speed > 8 && abs(e->x - x0) + abs(e->z - z0) < e->speed / 2;
    switch (e->mo_phase) {
    case 0:
        if (e->vspeed >= 0) {
            e->mo_phase = 1;
            e->mo_apex = (int16_t)((e->y - e->floor_y) >> 1);
        }
        break;
    case 1:
        if (e->y >= e->mo_apex) {
            e->mo_phase = 2;
            e->mo_grav = (int16_t)-e->mo_grav;
        }
        break;
    case 2:
        if (e->floor_y <= e->y + 0xC3) {
            e->sub = 2;
            e->sub2 = 0;
            return;
        }
        if (e->vspeed <= e->mo_grav) {
            e->mo_phase = 3;
            e->vspeed = (int16_t)abs(e->mo_grav);
            e->mo_grav = 0;
        }
        break;
    default:
        if (e->floor_y <= e->y + 0xC3) {
            e->sub = 2;
            e->sub2 = 0;
            return;
        }
        break;
    }
    if (e->mo_phase < 2)
        moth_air_checks(e, p, d, blocked);
}

// the walk at Leon (FUN_801013ec): the zone path, turning by the mode's
// rate (away when he is dead); 75 a tick, 50 with wings, half on the keys without the EDD's
// flag 0x10000 (0x801014a0): 19-38 of the walk's 40
static void moth_walk_on(Enemy *e, int i, const EnemyTarget *p)
{
    int32_t gx = e->has_goal ? e->goal_x : p->x, gz = e->has_goal ? e->goal_z : p->z;
    int t = turn_delta(e, gx, gz, e->mo_turn);
    e->dir = (e->dir + (p->dead ? -t : t)) & 32767;
    anim_step(e, NULL);
    int half = e->key >= 19 && e->key <= 38;
    move_dir(e, i, e->dir, (e->mo_wings ? 50 : 75) >> half);
}

// its wobble about x (obj+0x74) while it turns, walks, turns away and crawls: table
// 0x80104ad0 by a tick counter (RE2 units); 0 in the other modes
static const int8_t mo_wobble[8] = { 0, 12, 24, 12, 0, -12, -24, -12 };
#define MO_WALL_PITCH (-0x400 * 8) // obj+0x78 on a wall (0x801018f4, 0x8010218c): anim 8

static void moth_tick(Enemy *e, int i, const EnemyTarget *p, uint32_t d)
{
    e->roll = 0;
    moth_beat_tick(e);
    if (!e->hit_lock)
        e->mo_struck = 0;
    if (e->mo_flames)
        e->mo_flames--;
    if (e->mo_burning)
        e->hit_lock = 2; // out of reach of shots (obj+0x1d3 | 0x80)
    if (e->iv_shots && !(rnd() & 3)) { // struck by the Spark Shot it smokes (obj+0x233)
        e->iv_shots--;
        moth_effect_at(e, 10, rnd() & 3);
        moth_effect_at(e, 10, (rnd() & 3) | 4);
    } else if (e->iv_shots) {
        e->iv_shots--;
        moth_effect(e, rnd() % 3, 10);
    }
    if (e->mo_cool)
        e->mo_cool--;
    if (moth_clinging && grab.enemy != i) // another one holds Leon (0x800c77f0 & 0x20)
        e->mo_cool = 60;
    switch (e->state) {
    case MO_IDLE:
        if (e->sub == 0) {
            e->sub = 1;
            e->timer = e->mo_quick ? 20 : (rnd() & 0x1F) + 30;
            e->mo_quick = 0;
            set_anim(e, SET_GAIT, 0, 0);
        }
        anim_step(e, NULL);
        if (--e->timer <= 0)
            new_state(e, MO_DECIDE);
        break;
    case MO_DECIDE: { // 0x80100558: far - walk or turn (tables 0x80104a90), crawl without wings;
                      // within 6000 and no cooldown: turn, or spores one time in eight (0x80104a98)
        int r = rnd() & 7;
        if (d > 6000 || e->mo_cool) { // class 0 over 10000, else 1; it rams on the way
            e->mo_class = d > 10000 ? 0 : 1;
            new_state(e, !e->mo_wings ? MO_CRAWL : (r & 1) ? MO_TURN : MO_WALK);
            e->mo_bump = 1;
            e->mo_grab = 0;
        } else {                      // class 2; it clings
            e->mo_class = 2;
            new_state(e, e->mo_wings && r == 0 ? MO_SPORE : MO_TURN);
            e->mo_bump = 0;
            e->mo_grab = 1;
        }
        anim_step(e, NULL);
        moth_to_rest(e);
        break;
    }
    case MO_HOP: // 0x80100738: steps 0 take-off, 1 arc, 2 landing, 3 wait
        anim_step(e, NULL);
        if (e->sub == 0)
            moth_takeoff(e);
        else if (e->sub == 1)
            moth_arc(e, i, p, d);
        else if (e->sub == 2)
            moth_landing(e, i);
        else
            moth_landed(e, p);
        break;
    case MO_GLIDE: // 0x80102220 / table 0x80104b10
        anim_step(e, NULL);
        if (e->sub == 0) {
            moth_takeoff(e);
            e->mo_phase = 0;
        } else if (e->sub == 1) {
            moth_glide(e, i, p, d);
        } else if (e->sub == 2) {
            moth_landing(e, i);
        } else {
            moth_landed(e, p);
        }
        break;
    case MO_TURN: { // 0x8010117c: turns 0x30 a tick (away when Leon is dead) for up to 60 ticks,
                    // wobbling in bouts of 15-30; then the glide, or crawls without wings
        int t = turn_delta(e, p->x, p->z, 0x30);
        if (e->sub == 0) {
            e->sub = 1;
            e->timer2 = 60;
            e->timer = (rnd() & 15) + 15;
            set_anim(e, SET_GAIT, 3, 0);
        }
        e->dir = (e->dir + (p->dead ? -t : t)) & 32767;
        e->roll = (int16_t)(mo_wobble[e->timer & 7] * 8); // obj+0x158 & 7
        anim_step(e, NULL);
        if (--e->timer <= 0) {
            e->timer = (rnd() & 15) + 15;
            set_anim(e, SET_GAIT, e->anim == types[e->type].set_start[SET_GAIT] + 3 ? 0 : 3, 0);
        }
        if (--e->timer2 <= 0 || t == 0)
            new_state(e, e->mo_wings && !p->dead ? MO_GLIDE : MO_CRAWL);
        else if (!e->mo_wings && !e->mo_cool && moth_reaches(e, p, d))
            moth_cling_start(e);
        else
            moth_to_rest(e);
        break;
    }
    case MO_WALK: // 0x801014d8: half the way at 50 a tick, then the glide; the class goes up
                  // (far: decides again over 10000 / 6000; class 1 within: clings, no ram)
        if (e->sub == 0) {
            e->sub = 1;
            set_anim(e, SET_GAIT, 2, 0);
            e->timer = (int16_t)((d >> 1) / 50);
            e->mo_turn = 0x10;
        }
        e->roll = (int16_t)(mo_wobble[(e->timer >> 1) & 7] * 8); // (obj+0x158 & 0xe) / 2
        moth_walk_on(e, i, p);
        if (--e->timer <= 0) {
            int next = MO_GLIDE;
            if (e->mo_class == 0 && d > 10000) {
                next = MO_DECIDE;
            } else if (e->mo_class == 1) {
                if (d > 6000) {
                    next = MO_DECIDE;
                } else {
                    e->mo_bump = 0;
                    e->mo_grab = 1;
                }
            }
            e->mo_class++;
            new_state(e, next);
        } else {
            moth_to_rest(e);
        }
        break;
    case MO_AWAY: // 0x80101674: turns about to the nearer quarter of the way away from Leon,
                  // 0x30 a tick (0xd0 the other way round), then glides off and may rest on a wall
        if (e->sub == 0) {
            e->sub = 1;
            int a = (angle_to(e, p->x, p->z) / 8 + 0x800) & 0xFFF;
            int want = (a & 0xC00) + (a & 0x200) * 2;
            int diff = ((want - e->dir / 8) & 0xFFF);
            e->mo_turn = diff < 0x800 ? 0x30 : -0x30;
            e->timer2 = (int16_t)(diff < 0x800 ? diff : 0x1000 - diff);
            e->mo_target = (int16_t)want;
            set_anim(e, SET_GAIT, 3, 0);
        }
        e->dir = (e->dir + e->mo_turn * 8) & 32767;
        e->roll = (int16_t)(mo_wobble[(e->timer2 / 0x30) & 7] * 8); // its tick count (obj+0x16b)
        anim_step(e, NULL);
        e->timer2 -= 0x30;
        if (e->timer2 <= 0) {
            e->dir = (int16_t)((e->mo_target * 8) & 32767);
            e->mo_wall_ok = 1;
            e->mo_class = 1;
            new_state(e, MO_GLIDE);
        }
        break;
    case MO_WALL: // 0x80101808: lands on the wall (anim 5), rests 135-165 ticks or until hit,
                  // then leaves it backwards, spinning, and falls to the floor
    case MO_PERCH: // 0x801020f0: variant 0x10 - waits for the room script (member 0x17) or a hit
        if (e->sub == 0) {
            e->sub = 1;
            e->mo_onwall = 1;
            e->mo_rest = 0;
            set_anim(e, SET_GAIT, e->state == MO_WALL ? 5 : 8, 0);
            if (e->state == MO_PERCH)
                e->tilt = MO_WALL_PITCH;
            e->timer = (int16_t)((int8_t[]){ 0, 15, 0, -15, 0, 15, 0, -15 }[rnd() & 7] + 150);
            break;
        }
        if (e->sub == 1) {
            int done = anim_step(e, NULL);
            if (e->state == MO_WALL && done && e->anim != types[e->type].set_start[SET_GAIT] + 8) {
                set_anim(e, SET_GAIT, 8, 0);
                e->tilt = (int16_t)(e->tilt + MO_WALL_PITCH);
            }
            if (e->mo_rest || e->mo_burning || (e->state == MO_WALL ? --e->timer <= 0 : (e->trigger != 0))) {
                e->sub = 2;
                e->speed = -70;
                e->vspeed = 0;
                e->mo_base = e->dir;
                e->mo_turn = (rnd() & 1) ? 0x40 : (int8_t)0xC0;
                set_anim(e, SET_GAIT, 4, 0);
            }
            break;
        }
        anim_step(e, NULL);
        if (e->mo_burning) // 0x80103244
            moth_effect_at(e, 3, rnd() & 7);
        e->dir = (e->dir + e->mo_turn * 8) & 32767;
        e->tilt = e->tilt < -128 * 8 ? (int16_t)(e->tilt + 128 * 8) : 0; // back 128 a tick (0x80101a58)
        if (e->vspeed < 500)
            e->vspeed += 10;
        move_dir(e, i, (int16_t)((e->mo_base + 16384) & 32767), 70);
        e->y += e->vspeed;
        if (e->y + MO_HEIGHT >= e->floor_y) {
            e->y = e->floor_y;
            sound_at(e, 7);
            e->tilt = 0;
            e->mo_air = e->mo_onwall = e->mo_wall_ok = e->mo_rest = e->mo_burning = 0;
            new_state(e, MO_IDLE);
        }
        break;
    case MO_SPORE: // 0x80101b9c: up 0x6f a tick to its flying height, six bouts of 15 ticks
                   // fluttering 8 up / down (sound 5), spores below; down again
        if (e->sub == 0) {
            e->sub = 1;
            e->mo_air = 1;
            e->timer2 = 6;
            e->timer = 15;
            e->mo_turn = -8;
            e->mo_phase = 0;
            set_anim(e, SET_GAIT, 4, 0);
            moth_dust(e);
        }
        anim_step(e, NULL);
        if (e->sub == 1) {
            if (e->mo_phase == 0) {
                e->y -= 0x6F;
                if (e->y <= e->floor_y - MO_HEIGHT)
                    e->mo_phase = 1;
            } else {
                e->y += e->mo_turn;
                if (e->timer == 15 || e->timer == 7)
                    sound_at(e, 5);
                if (--e->timer <= 0) {
                    e->timer = 15;
                    e->mo_turn = (int8_t)-e->mo_turn;
                    if (--e->timer2 <= 0) {
                        e->sub = 2;
                        set_anim(e, SET_GAIT, 0, 0);
                    }
                }
            }
            if (e->timer2 < 6) { // spores: room effect 0x20 (entry 5 of 0x80104c44, FUN_801048d4)
                int32_t ox = 0x400 - (rnd() << 4), oz = (rnd() << 4) - 0x600; // in its frame
                int32_t c = cosLerp(e->dir), s = sinLerp(e->dir);
                game_enemy_effect(0x20, 0, e->x + ((ox * c + oz * s) >> 12), e->y - ((rnd() & 0x1F) * 8 + 0x32),
                             e->z + ((-ox * s + oz * c) >> 12), 0x2800 / 64, e->dir / 8);
            }
        } else {
            if (e->y < e->floor_y)
                e->y += 0x6F;
            if (e->y >= e->floor_y && anim_step(e, NULL)) {
                e->y = e->floor_y;
                e->mo_air = 0;
                new_state(e, MO_DECIDE);
            }
        }
        break;
    case MO_CRAWL: { // 0x80101e04: the zone path at Leon, 0x18 a tick, 75 (37 on slow keys) for
                     // its distance / 75 ticks, pausing; then turns (mode 4). Clings when close.
        if (e->sub == 0) {
            e->sub = 1;
            set_anim(e, SET_GAIT, 3, 0);
            e->timer = (int16_t)(d / 75);
            e->timer2 = (rnd() & 15) + 0x1F;
            e->mo_turn = 0x18;
        }
        if (e->sub == 1) {
            int32_t gx = e->has_goal ? e->goal_x : p->x, gz = e->has_goal ? e->goal_z : p->z;
            e->dir = (e->dir + turn_delta(e, gx, gz, 0x18)) & 32767;
            e->roll = (int16_t)(mo_wobble[(e->timer >> 1) & 7] * 8); // (obj+0x158 & 0xe) / 2
            anim_step(e, NULL);
            move_dir(e, i, e->dir, 75);
            if (--e->timer2 <= 0) {
                e->sub = 2;
                e->timer2 = (rnd() & 0x1F) + 15;
                set_anim(e, SET_GAIT, 0, 0);
            }
            if (--e->timer <= 0) {
                new_state(e, MO_TURN);
                break;
            }
        } else {
            anim_step(e, NULL);
            if (--e->timer2 <= 0 || d < 3000) {
                e->sub = 1;
                e->timer2 = (rnd() & 0x1F) + 15;
                set_anim(e, SET_GAIT, 3, 0);
            }
        }
        if (!e->mo_cool && !moth_clinging && moth_reaches(e, p, d))
            moth_cling_start(e);
        break;
    }
    case MO_FLEE: // 0x801026fc: walks off (50 a tick) for 450 ticks or until Leon is within 1700
        if (e->sub == 0) {
            e->sub = 1;
            e->timer = 450;
            e->mo_turn = 0x10;
            set_anim(e, SET_GAIT, 2, 0);
        }
        moth_walk_on(e, i, p);
        if (--e->timer <= 0 || d < 1700)
            new_state(e, MO_DECIDE);
        else
            moth_to_rest(e);
        break;
    case MO_CLING: // 0x80100c8c / 0x80100d8c / 0x80100f84
        if (e->sub == 0) { // onto him: (distance - 1000, 500 from behind) in 26 ticks
            int behind = ((p->dir - e->dir + 8192) & 32767) < 16384;
            e->sub = 1;
            e->timer = 26;
            e->speed = (int16_t)(((int)d - (behind ? 500 : 1000)) / 26);
            set_anim(e, SET_GAIT, 9, 0);
            moth_clinging = 1;
            grab.enemy = i;
            grab.step = 1;
            grab.key = 0;
            grab.ax = p->x;
            grab.az = p->z;
            grab.dir = (angle_to(e, p->x, p->z) + 16384) & 32767; // Leon faces the moth
            game_player_grabbed(1);
            game_player_voice((rnd() & 1) ? 2 : 0);
        }
        if (e->sub == 1) {
            move_dir(e, i, e->dir, e->speed);
            turn_toward(e, p->x, p->z, 0x18);
            if (!e->mo_wings)
                e->y -= 0x37;
            if (anim_step(e, NULL) || --e->timer <= 0) {
                set_anim(e, SET_GAIT, 10, 0);
                e->sub = 2;
                e->timer = 20;      // shaken off: -1 a key
                e->timer2 = 20;     // its hold: -3 a bite
                e->misses = 0;
            }
        } else if (e->sub == 2) {
            e->timer -= p->pressed ? 1 : 0;
            if (e->timer <= 0 || e->timer2 < 1) {
                e->sub = 3;
                e->sub2 = 0;
                break;
            }
            anim_step(e, NULL);
            if (!(rnd() & 7)) // blood at its forelegs (0x80104aec)
                moth_effect(e, (0x6 >> (rnd() & 3) & 1) ? 9 : 12, 2);
            e->y += (++e->misses & 2) ? 0x20 : -0x20;
            if ((e->misses & 3) == 0) {
                e->timer2 -= 3;
                if (game_player_damage(3) == 2) {
                    grab.step = 6;
                    e->sub = 3;
                    e->sub2 = 0;
                }
            }
        } else { // lets go: backwards 100, falling ever faster, spinning, onto the floor
            if (e->sub2 == 0) {
                e->sub2 = 1;
                e->speed = 100;
                e->vspeed = 40;
                e->mo_base = e->dir;
                set_anim(e, SET_GAIT, 4, 0);
                if (grab.enemy == i) {
                    grab.enemy = -1;
                    if (grab.step == 6)
                        held_killed();
                    else
                        game_player_grabbed(0);
                }
            }
            if (e->sub2 == 1) {
                if (e->vspeed < 500)
                    e->vspeed += 40;
                e->dir = (e->dir + 0x80 * 8) & 32767;
                move_dir(e, i, (int16_t)((e->mo_base + 16384) & 32767), e->speed);
                e->y += e->vspeed;
                anim_step(e, NULL);
                if (e->y + MO_HEIGHT >= e->floor_y) {
                    e->y = e->floor_y;
                    e->mo_air = 0;
                    moth_clinging = 0;
                    sound_at(e, 7);
                    if (e->mo_wings) {
                        e->mo_cool = 120;
                        new_state(e, MO_DECIDE);
                    } else {
                        e->sub2 = 2;
                        e->timer = 30;
                        set_anim(e, SET_GAIT, 0, 0);
                    }
                }
            } else if (--e->timer <= 0) {
                e->mo_cool = 60;
                new_state(e, MO_DECIDE);
            }
        }
        break;
    case MO_FALL: // 0x80102c3c: knocked out of the air - turned away from Leon, the arc down with
                  // gravity 40 (0x8010092c), landing, a pause (table 0x80104b94)
        anim_step(e, NULL);
        if (e->sub == 0) {
            e->sub = 1;
            e->speed = 0;
            if (e->vspeed < 0)
                e->vspeed = 40;
            e->mo_grav = 40;
            e->mo_bump = e->mo_grab = e->mo_wall_ok = 0;
            turn_toward(e, p->x, p->z, -0x100);
            set_anim(e, SET_GAIT, 4, 0);
        }
        if (e->sub == 1) {
            e->vspeed += e->mo_grav;
            e->y += e->vspeed;
            if (e->mo_burning) // 0x80103020
                moth_effect_at(e, 3, rnd() & 7);
            if (e->vspeed >= 0 && e->y + MO_HEIGHT >= e->floor_y) {
                if (e->mo_burning) {
                    new_state(e, MO_BURN);
                    break;
                }
                e->sub = 2;
                e->sub2 = 0;
            }
        } else if (e->sub == 2) {
            moth_landing(e, i);
        } else {
            moth_landed(e, p);
        }
        break;
    case MO_BURN: // the wings beat and shrink, 128 a tick from 4095, flames every other tick
                  // (0x801040c0); under 1025 only the stumps are left, at full size, and it goes on
        if (e->sub == 0) {
            e->sub = 1;
            e->y = e->floor_y;
            e->mo_air = 0;
            e->mo_wing_scale = 4095;
            moth_beat(e, 255);
            set_anim(e, SET_GAIT, 0, 0);
        }
        anim_step(e, NULL);
        if (e->mo_wing_scale) {
            e->mo_wing_scale -= 128;
            if (e->mo_wing_scale & 128)
                moth_effect_at(e, 3, rnd() & 7);
            if (e->mo_wing_scale >= 1025)
                break;
            e->mo_wing_scale = 0;
            e->mo_stumps = 1;
            break;
        }
        e->mo_wings = e->mo_burning = e->mo_beat = 0;
        new_state(e, MO_DECIDE);
        break;
    case ST_DYING: // routine 3 (0x801036d0): sound 6; in the air the arc down first, then
                   // animation 7 on the floor (0x801037e4) and it stays (routine 7)
        if (e->sub == 0) {
            e->sub = e->mo_air ? 1 : 2;
            sound_at(e, 6);
            if (e->sub == 1) {
                if (e->vspeed < 0)
                    e->vspeed = 40;
                e->speed = 0;
                turn_toward(e, p->x, p->z, -0x100);
                set_anim(e, SET_GAIT, 4, 0);
            }
        }
        if (e->sub == 1) {
            anim_step(e, NULL);
            e->vspeed += 40;
            e->y += e->vspeed;
            if (e->vspeed >= 0 && e->y + MO_HEIGHT >= e->floor_y)
                e->sub = 2;
            break;
        }
        if (e->sub == 2) {
            e->sub = 3;
            e->y = e->floor_y;
            e->mo_air = 0;
            set_anim(e, SET_GAIT, 7, 0);
        }
        if (anim_step(e, NULL)) {
            e->state = ST_DEAD;
            shadows[i].rgb[0] = shadows[i].rgb[2] = 0xAF; // 0x80103e14
            shadows[i].rgb[1] = 0x4F;
            shadows[i].pool = 90;
        }
        break;
    default:
        anim_step(e, NULL);
        break;
    }
    if (grab.enemy == i && e->state == MO_CLING) {
        const EnemyType *t = &types[e->type];
        int base = t->num_sets > 2 ? t->set_start[2] : 0;
        int n = t->model.anims[base].count ? t->model.anims[base].count : 1;
        grab.key = (grab.key + 1) % n;
        game_player_pose(&t->model, base, grab.key, grab.ax, grab.az, grab.dir);
    }
}

// A hit (routine 2, table 0x80104b1c by the weapon: obj+5 = Leon's weapon
// id, the partner's shot 3). Knife, handguns, the Colt, the SMG: sound 3, it
// goes on (0x80102850). Magnums, shotguns, the bowgun (0x80102a80): in the
// air knocked down (MO_FALL), on the floor a short rest. Every hit may send it
// off to rest (moth_hurt_check); one on the wall makes it leave.
static void moth_shot(Enemy *e, int i, int16_t dir, int weapon, int near)
{
    (void)dir;
    int fx = mo_hit_fx[weapon = weapon < 20 ? weapon : 0];
    if (e->hp < 0) {
        grab_lost(i);
        if (e->state == MO_CLING)
            moth_clinging = 0;
        e->roll = e->tilt = 0; // 0x80103644: straightened
        e->mo_beat = e->mo_burning = 0;
        switch (weapon) { // table 0x80104bcc
        case 5: case 6: case 7: case 8: case 9: case 0x11: case 0x13: // 0x8010384c
            if (weapon == 9)
                moth_effect(e, 0, 4);
            moth_effect(e, 2, 1);
            if (weapon == 9 && !near)
                break;
            if (weapon >= 9) { // all of it 40 20 50
                e->body_dark = 64;
                moth_effect(e, 0, 13);
            }
            burst_part(e, 2, -20, 2, 0, 0, 3072, 0x101010); // its hind part
            for (int k = 14; k < 18; k++) {
                moth_effect_at(e, 1, k);
                moth_effect_at(e, 12, k);
            }
            break;
        case 0x0A: case 0x10: // 0x80103a38: burnt
            for (int k = 0; k < 4 && e->mo_wings; k++) {
                moth_effect_at(e, 4, rnd() & 7);
                moth_effect_at(e, 3, rnd() & 7);
            }
            for (int k = 12; k < 16; k++)
                moth_effect_at(e, 4, k);
            e->body_dark = 64;
            break;
        case 0x0B: // 0x80103b2c: acid
            for (int k = 0; k < 4; k++)
                moth_effect_at(e, 8 + k / 2, (rnd() & 3) | (k & 1) << 2);
            e->body_dark = 64;
            break;
        case 0x0E: // 0x80103cf0
            moth_effect(e, 2, 11);
            e->iv_shots = 45;
            e->body_dark = 64;
            break;
        }
        moth_effect(e, 0, fx); // 0x801036d0
        new_state(e, ST_DYING);
        return;
    }
    if (weapon != e->mo_struck) // not again while the flamethrower or the SMG stays on it (obj+0x23b)
        sound_at(e, 3);
    e->mo_struck = (uint8_t)weapon;
    moth_hurt_check(e);
    // hit table 0x80104b1c by weapon (item id): 5-8 and 12 knock it down (0x80102a80); so do
    // the rocket launcher (0x11) and the grenade rounds (9) after an effect (0x80102d84), and
    // the acid rounds (11, 0x80103284). The flamethrower (0x10, 0x801033e4 / 0x80103478):
    // 6 off its wings' health (obj+0x22f, 30) a hit, a light hit (0x80102850) while they
    // last; at 0 it is knocked down and burns on the floor (0x80103060), where the wings burn
    // off (obj+0x221 = 0). The flame rounds (10) are Claire's and not ported.
    int burnt = 0;
    if (weapon == 0x10) {
        e->mo_wing_hp = e->mo_wing_hp > 6 ? e->mo_wing_hp - 6 : 0;
        burnt = e->mo_wings && !e->mo_wing_hp;
        if (!burnt && !e->mo_flames) {
            moth_effect_at(e, 3, rnd() & 7);
            e->mo_flames = 15;
        }
    }
    int heavy = (weapon >= 5 && weapon <= 9) || weapon == 11 || weapon == 12 || weapon == 14 || weapon == 0x11 || weapon == 0x13;
    if (!heavy && !burnt) {
        if (weapon == 0x0F || weapon == 0x12) // 0x80102d20
            moth_effect(e, rnd() & 1, 0);
        moth_light_fx(e, weapon);
        return;
    }
    if (weapon == 9 || weapon == 0x11 || weapon == 0x13) {
        moth_effect(e, 0, 7);
    } else if (weapon == 11) {
        moth_effect_at(e, 8, rnd() & 3);
        moth_effect_at(e, 8, (rnd() & 3) | 4);
    } else if (weapon == 14) {
        e->iv_shots = 20;
    }
    if (e->state == MO_CLING || e->mo_burning)
        return;
    if (burnt) {
        e->mo_burning = 1;
        if (!e->mo_onwall)
            new_state(e, e->mo_air ? MO_FALL : MO_BURN);
    } else if (e->mo_onwall) {
        moth_light_fx(e, weapon);
    } else if (!e->mo_air) {
        moth_beat(e, 12);
        e->mo_quick = 1;
        e->mo_cool = 0;
        new_state(e, MO_IDLE);
    } else {
        moth_effect(e, 0, fx);
        if (e->state != MO_FALL)
            new_state(e, MO_FALL);
    }
}

static void moth_reset(void) { moth_clinging = 0; }

static void moth_struck(Enemy *e, int i, const Hit *h)
{
    e->hp -= h->damage;
    game_blood(1, e->x, e->y, e->z, h->dir, 20, e->floor_y);
    moth_shot(e, i, h->dir, h->weapon, h->box == 0);
}

static int moth_step_bodies(const Enemy *e, const Body **list)
{
    static const Body body[] = { { -1, 0, 800 } };
    *list = body;
    return !e->mo_air;
}

const EnemyKind moth_kind = {
    .reset = moth_reset,
    .spawn = moth_spawn,
    .tick = moth_tick,
    .struck = moth_struck,
    .blood_w = 10,
    .blood_h = 14,
    .step_bodies = moth_step_bodies,
    .wall = 800,
    .no_body = 1,
};
