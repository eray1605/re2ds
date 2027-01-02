// re2ds - lickers.
//
// Licker (types 0x22 and the tougher 0x24; overlay of CDEMD0.EMS at
// 0x80100000, states in table 0x80107488; docs/enemy-others.md). It is blind
// and goes by sound (FUN_80100db0: any step within 3000, running or a shot
// within 9000). Attacks: the claw (state 9), the tongue (state 10) and the
// jump (state 11). Only one licker claws at a time (0x8010752c).
// Spawn status bits 8..11 put it on a wall or the ceiling (see surfaces):
// variant 1 crawls along the walls (state 7), variant 2 hangs from the
// ceiling until it hears him (state 11), variant 3 until the room script's
// signal (state 23).
#include <nds.h>
#include <stdint.h>
#include <stdlib.h>

#include "licker.h"
#include "anim.h"
#include "assets.h"
#include "body.h"
#include "enemy.h"
#include "game.h"
#include "kinds.h"
#include "move.h"
#include "script.h"
#include "state.h"
#include "surface.h"
#include "victim.h"
#include "voice.h"

// further down
static int licker_step(Enemy *e, int i);

static int8_t claw_lock = -1;   // the licker clawing now (0x8010752c)

#define SND_LICK_CLAW 5
#define SND_LICK_HIT 7
#define SND_LICK_JUMP 8
#define SND_LICK_JUMP_HIT 10

enum { LA_CRAWL, LA_TURN, LA_IDLE, LA_LISTEN, LA_CROUCH, LA_CLAW, LA_TONGUE, LA_HIT, LA_DIE, LA_DEAD,
       LA_JUMP, LA_AIR, LA_LAND, LA_PROWL, LA_REST, LA_RUN, LA_COUNT };
// animations of type 0x22 and 0x24 (the second lacks some of the first's)
static const uint8_t lick_anims[2][LA_COUNT] = {
    { 1, 2, 3, 4, 6, 7, 21, 22, 28, 11, 31, 32, 33, 0, 5, 30 },
    { 1, 2, 3, 4, 6, 7, 15, 16, 20, 11, 23, 24, 25, 0, 5, 22 },
};
// health (0x80107124)
// HP (0x22: 0x80107124, easy 0x80107144; 0x24: 0x80105860, easy 0x80105840)
static const uint8_t lick_hp[2][2][16] = {
    { { 97, 111, 91, 85, 120, 125, 109, 111, 111, 109, 91, 111, 125, 120, 97, 111 },
      { 75, 75, 80, 80, 85, 79, 72, 100, 90, 85, 92, 107, 99, 111, 100, 110 } },
    { { 90, 90, 95, 95, 100, 94, 87, 115, 105, 100, 107, 122, 114, 126, 115, 125 },
      { 140, 100, 106, 126, 135, 112, 124, 126, 126, 124, 106, 126, 112, 135, 140, 100 } },
};
// the claw's reach by keyframe 17..24 (0x80107382, read one ahead of the key)
static const uint16_t claw_reach[8] = { 3500, 4600, 4500, 4200, 3500, 3000, 2500, 2000 };

static int lick_kind(const Enemy *e) { return types[e->type].type == TYPE_LICKER2; }
static void lick_anim(Enemy *e, int which, int key) { set_anim(e, SET_GAIT, lick_anims[lick_kind(e)][which], key); }

static void licker_spawn(Enemy *e)
{
    e->hp = lick_hp[lick_kind(e)][easy()][rnd() & 15];
    // later in the story (flag 4:0xa4) they are weaker: 0x22 -10 / easy -20,
    // 0x24 -30 / easy -40 (0x80103278, 0x801030c4)
    static const uint8_t later[2][2] = { { 10, 20 }, { 30, 40 } };
    if (flag_get(4, 0xa4))
        e->hp -= later[lick_kind(e)][easy()];
    e->floor_y = e->y;
    static const uint8_t surfaces[6] = { SURF_FLOOR, SURF_WALL + 0, SURF_WALL + 2, SURF_WALL + 3, SURF_WALL + 1, SURF_CEILING };
    int at = (e->flags >> 8) & 0xF;
    e->surface = at < 6 ? surfaces[at] : SURF_FLOOR;
    lick_anim(e, LA_IDLE, rnd() & 0x3F);
    if (e->flags & EF_SCRIPTED)
        new_state(e, LICK_SCRIPT);
    else if (on_wall(e) && !lick_kind(e))
        new_state(e, LICK_WALL);
    else
        new_state(e, e->surface ? LICK_HANG : LICK_IDLE); // type 0x24 has no wall animations: it drops
}

// Status 0x4000 (start state from 0x801073bc by variant & 3): the licker is
// part of a scene and does nothing until the room script sets member 0x17.
// Variant 2 (room 201: the one passing the window outside on its wall,
// 0x80105114) then crawls along by its animation 0 and stops at the next
// signal; it never comes in. Variant 0 (16, 0x80104d14: on the ceiling) and 1
// (17, 0x80104f74: somewhere above) drop (licker_hang), 3 (22, 0x80105290)
// comes out and hunts.
static void licker_script(Enemy *e)
{
    int crawler = (e->flags & 3) == 2;
    if (e->sub == 0) {
        if (crawler && e->anim != types[e->type].set_start[SET_GAIT])
            set_anim(e, SET_GAIT, 0, 0);
        anim_step(e, NULL);
        if (!e->trigger)
            return;
        e->trigger = 0;
        if (crawler) {
            e->sub = 1;
        } else {
            e->flags &= ~EF_SCRIPTED;
            if (e->surface == SURF_CEILING || (e->flags & 3) == 1) {
                new_state(e, LICK_HANG);
                e->trigger = 1; // drops at once
                e->sub2 = 1;    // and waits down there for the scene to end
            } else {
                new_state(e, LICK_IDLE);
            }
        }
        return;
    }
    if (e->sub == 1) { // outside: no walls to stop it
        surface_step(e, 0);
        if (e->trigger) {
            e->trigger = 0;
            e->sub = 2; // stays where it stopped
        }
    }
}

// touching him (obj+0x0d)
static int licker_touches(const Enemy *e, const EnemyTarget *p)
{
    static const int16_t body[2][2] = { { 672, 592 }, { -96, 384 } }; // as in bodies()
    for (int k = 0; k < 2; k++) {
        int64_t dx = e->x + ((body[k][0] * cosLerp(e->dir)) >> 12) - p->x;
        int64_t dz = e->z - ((body[k][0] * sinLerp(e->dir)) >> 12) - p->z;
        int32_t both = body[k][1] + LEON_RADIUS + 20;
        if (dx * dx + dz * dz < (int64_t)both * both)
            return 1;
    }
    return 0;
}

// heard him? (FUN_80100db0) Lying it hears any noise within 3000, running and shots everywhere.
// With its head up (FUN_80100f00, state 14) any move within 3000 and any noise within 5000.
static int licker_hears(const Enemy *e, const EnemyTarget *p, uint32_t d)
{
    if (p->dead)
        return 0;
    if (e->lk_sure || licker_touches(e, p))
        return 1;
    if (d < (e->state == LICK_HEAR ? 5000 : 3000))
        return (p->noise & (NOISE_WALK | NOISE_RUN | NOISE_SHOT)) != 0;
    return (p->noise & (NOISE_RUN | NOISE_SHOT)) != 0;
}

// After a hit (FUN_801055cc): one he looks at goes for him, else it moves off or decides.
static void licker_after_hit(Enemy *e, const EnemyTarget *p, uint32_t d)
{
    int half = (d < 2500 ? 0x140 : 0x1E0) * 8;
    int faced = ((angle_to(e, p->x, p->z) + 16384 - p->dir + half) & 32767) < 2 * half; // by Leon
    if (faced)
        new_state(e, d < 2500 ? LICK_CRAWL : LICK_RUN);
    else
        new_state(e, d >= 2500 || (rnd() & 1) ? LICK_PROWL : LICK_DECIDE);
    if (faced && d < 2500)
        e->lk_sure = 1;
}

// What next (state 15: 0x80104808, type 0x24 0x80110ca0): near it backs off or strikes with the
// tongue, in the middle the claw, farther off the leap - rarer when he is under 100 HP.
static int licker_decide(Enemy *e, const EnemyTarget *p, uint32_t d)
{
    int other = lick_kind(e), strong = p->hp >= 100, ready = !e->cooldown;
    if (p->dead)
        return LICK_HEAR;
    if (!other && (e->flags & 0x10) && e->hp < 50 && !(rnd() & 3))
        return LICK_CLIMB;
    int ahead = in_cone(e, p->x, p->z, 0x100) ? 0 : in_cone(e, p->x, p->z, 0x200) ? 1
              : in_cone(e, p->x, p->z, 0x600) ? 2 : 3;
    if (d < 2500) {
        if (ready && !(rnd() & (other && ahead == 0 ? 1 : 3)))
            return LICK_TONGUE;
        return ready && ahead >= 2 ? LICK_TURN : LICK_BACK;
    }
    if (d < 4500) {
        if (ahead >= 2)
            return LICK_TURN;
        if (ahead == 1)
            return ready ? LICK_CLAW : rnd() & 1 ? LICK_BACK : LICK_CRAWL;
        if (!ready)
            return LICK_CRAWL;
        if (other)
            return LICK_CLAW;
        if ((rnd() & 7) <= (strong ? 2 : 1))
            return LICK_JUMP;
        return strong && (rnd() & 2) ? LICK_CRAWL : LICK_CLAW;
    }
    if (d < 6500) {
        if (ahead >= 2)
            return other ? LICK_BACK : LICK_RUN;
        if (ahead == 1) {
            if (!(rnd() & 3))
                return LICK_TURN;
            return other && (rnd() & 1) && p->hp <= 100 ? LICK_JUMP : LICK_CRAWL;
        }
        if (e->lk_sure)
            return LICK_CRAWL;
        if (other)
            return !(rnd() & 2) ? LICK_CRAWL : (rnd() & 7) > 5 ? LICK_CLAW : LICK_JUMP;
        return (rnd() & 7) <= (strong ? 4 : 1) ? LICK_JUMP : LICK_CRAWL;
    }
    if (d >= 10000 && e->lk_heard == 2)
        return LICK_PROWL;
    e->lk_heard = 2;
    if (ahead == 3)
        return LICK_PROWL;
    return (rnd() & 7) <= (strong || other ? 4 : 1) ? LICK_JUMP : LICK_RUN;
}

// On the ceiling (state 11 0x80104250, variant 2: until it hears him; 23
// 0x80102bec, variant 3, and the scene's 16 0x80104d14: until the room
// script's signal, member 0x17). It lets go with 0x12 and falls at +72 a
// tick more each tick (obj+0x146); when 0x12 is over it turns upright 0xa8c
// lower (it hung from its feet), facing the quarter it looked toward
// (+0x100, & 0xc00), and falls on with 0x13, which it plays to the end on the
// floor. The scene's variant 1 (17, 0x80104f74) is not on the ceiling: it
// falls with 0x13 at once and hisses (sound 2) when it lands. Type 0x24 has
// neither animation (its own overlay is not looked at): it turns over at once
// and falls with its jump's.
#define LICK_LET_GO_ANIM 0x12
#define LICK_FALL_ANIM 0x13
#define LICK_GRAVITY 72
#define LICK_HANG_DROP 0xA8C
#define SND_LICK_LAND 2

// upright on the floor's side of where it clung, facing the nearest quarter
static void licker_upright(Enemy *e, int32_t lower)
{
    int32_t f[3];
    surface_vec(e, 2200, 0, 0, f);
    e->dir = (((angle_re2(f[0], f[2]) + 0x100) & 0xC00) * 8) & 32767;
    e->y += lower;
    surface_leave(e);
}

static void licker_hang(Enemy *e, const EnemyTarget *p, uint32_t d)
{
    int own = !lick_kind(e);
    e->floor_y = p->y;
    switch (e->sub) {
    case 0: // up there
        anim_step(e, NULL);
        if (!e->trigger && ((e->flags & 3) == 3 || !licker_hears(e, p, d)))
            break;
        e->trigger = 0;
        e->vspeed = 0;
        if (e->surface == SURF_FLOOR) { // the scene's 17: falls as it is
            e->timer2 = 1; // hisses when it lands
            if (own)
                set_anim(e, SET_GAIT, LICK_FALL_ANIM, 0);
            e->sub = 2;
        } else if (own) {
            set_anim(e, SET_GAIT, LICK_LET_GO_ANIM, 0);
            e->sub = 1;
        } else {
            licker_upright(e, LICK_HANG_DROP);
            lick_anim(e, LA_AIR, 0);
            e->sub = 2;
        }
        break;
    case 1: // lets go (0x12)
        e->vspeed += LICK_GRAVITY;
        e->y += e->vspeed;
        if (anim_step(e, NULL)) {
            licker_upright(e, LICK_HANG_DROP);
            set_anim(e, SET_GAIT, LICK_FALL_ANIM, 0);
            e->sub = 2;
        }
        break;
    case 2: // falls (0x13) until the next step would reach the floor
        e->vspeed += LICK_GRAVITY;
        e->y += e->vspeed;
        if (own || e->key + 1 < types[e->type].model.anims[e->anim].count)
            anim_step(e, NULL);
        if (e->y + e->vspeed + LICK_GRAVITY >= e->floor_y) {
            if (e->timer2)
                sound_at(e, SND_LICK_LAND);
            if (!own)
                lick_anim(e, LA_LAND, 0);
            e->sub = 3;
        }
        break;
    case 3: // on the floor: the animation to its end
        e->y = e->floor_y;
        e->vspeed = 0;
        if (anim_step(e, NULL)) {
            int scene = e->sub2;
            lick_anim(e, LA_IDLE, 3);
            new_state(e, scene ? LICK_HANG : LICK_IDLE);
            if (scene)
                e->sub = 4;
            e->lk_low = 1;
        }
        break;
    case 4: // 16 / 17, the last step (0x80104f20, 0x801050cc): lies there until the script's second signal
        if (e->trigger) {
            e->trigger = 0;
            new_state(e, LICK_HEAR);
        }
        break;
    }
}

// On a wall (state 7, 0x801039a4): crawls along it (animation 1) while the
// wall goes on 2200 ahead (wall_ahead); into a corner it crawls onto the wall
// across with 0x11, round an edge onto the box's next side with 0x10; a box
// it cannot crawl on, or a sound of him, and it climbs down (state 13).
#define LICK_EDGE_ANIM 0x10     // root (2200, 1648, 0)
#define LICK_CORNER_ANIM 0x11   // root (2200, -1693, 0)
#define LICK_EDGE_ON 0x670
#define LICK_CORNER_ON 0x69D
static void licker_wall(Enemy *e, const EnemyTarget *p, uint32_t d)
{
    e->floor_y = p->y;
    switch (e->sub) {
    case 0:
        lick_anim(e, LA_CRAWL, e->key);
        e->sub = 1;
        // fall through
    case 1: {
        uint32_t r = wall_ahead(e);
        if (licker_hears(e, p, d) || (r & WA_STOP) || ((r & WA_EDGE) && !e->wall_box)) {
            new_state(e, LICK_DOWN);
        } else if (r & WA_ON) {
            surface_step(e, 0);
        } else if (r & WA_EDGE) {
            set_anim(e, SET_GAIT, LICK_EDGE_ANIM, 0);
            e->sub = 3;
        } else {
            set_anim(e, SET_GAIT, LICK_CORNER_ANIM, 0);
            e->timer = (int16_t)r; // the side across (obj+0x218)
            e->sub = 2;
        }
        break;
    }
    case 2: // into the corner: on along the side across
        if (anim_step(e, NULL)) {
            wall_turn(e, 2 * e->heading - wall_side(e) - e->timer, LICK_CORNER_ON);
            e->sub = 0;
        }
        break;
    case 3: // round the edge: the box's side it was heading toward
        if (anim_step(e, NULL)) {
            wall_turn(e, e->heading - wall_side(e), LICK_EDGE_ON);
            e->sub = 0;
        }
        break;
    }
}

// Up to the ceiling (state 1, 0x801035c4; state 15 picks it a quarter of
// the time for status bit 0x10 under 50 HP): anim 6, then the nearest box it
// may climb (flag 0x200, its level), at its middle; there (a climbable box
// 2200 ahead, FUN_8010029c) up round the corner with 0x11 (root 2200, -1693)
// onto that side, up the wall to the ceiling (the PS1 asks the room for its
// height; here 5400 above the floor, where 204's / 20E's ceiling lickers
// hang), 0x11 again onto it; over 179 ticks on the way it gives up. Then
// (state 21, 0x801051c8) it crawls along the ceiling to Leon (turn 0x40)
// until within 2500 or after 255 ticks, and waits there to drop (state 11).
#define LICK_CLIMB_ANIM 0x11
#define LICK_CEILING_UP 5400
static void licker_climb(Enemy *e, int i, const EnemyTarget *p, uint32_t d)
{
    int n;
    const RoomBox *boxes = game_room_boxes(&n);
    switch (e->sub) {
    case 0:
        set_anim(e, SET_GAIT, 6, 0);
        e->sub = 1;
        break;
    case 1: { // the nearest climbable box (FUN_8004d79c(0xf, 0x200, -1), FUN_8004c8b8)
        if (!anim_step(e, NULL))
            break;
        uint32_t bit = level_bit(e->y);
        int best = -1;
        int32_t best_d = INT32_MAX;
        for (int b = 0; b < n; b++) {
            if (!(boxes[b].flag & BOX_CLIMB) || !(boxes[b].floors & bit))
                continue;
            int side = box_side(&boxes[b], e->x, e->z);
            int32_t dd = abs((side & 1 ? e->z : e->x) - box_face(&boxes[b], side));
            if (dd < best_d) {
                best_d = dd;
                best = b;
            }
        }
        if (best < 0) {
            new_state(e, LICK_IDLE);
            break;
        }
        e->wall_box = best + 1;
        e->goal_x = (int16_t)(boxes[best].x + boxes[best].w / 2);
        e->goal_z = (int16_t)(boxes[best].z + boxes[best].d / 2);
        e->timer = 0;
        lick_anim(e, LA_CRAWL, 0);
        e->sub = 2;
        break;
    }
    case 2: { // to it; a climbable box 2200 ahead: up round the corner
        const RoomBox *b = e->wall_box > 0 && e->wall_box <= n ? &boxes[e->wall_box - 1] : NULL;
        if (!b || ++e->timer > 179) {
            e->wall_box = 0;
            new_state(e, LICK_IDLE);
            break;
        }
        turn_toward(e, e->goal_x, e->goal_z, 0x40);
        licker_step(e, i);
        int32_t ax = e->x + ((2200 * cosLerp(e->dir)) >> 12), az = e->z - ((2200 * sinLerp(e->dir)) >> 12);
        if (box_near(b, ax, az, 10, level_bit(e->y), BOX_CLIMB)) {
            e->timer2 = (int16_t)box_side(b, e->x, e->z);
            set_anim(e, SET_GAIT, LICK_CLIMB_ANIM, 0);
            e->sub = 3;
        }
        break;
    }
    case 3: // round the corner onto the side, heading up (FUN_801003ec / FUN_8010066c)
        if (!anim_step(e, NULL))
            break;
        {
            static const int16_t up[4] = { 16384, 24576, 0, 8192 }; // the facing whose forward is -y
            const RoomBox *b = &boxes[e->wall_box - 1];
            int side = e->timer2 & 3;
            if (side & 1)
                e->z = box_face(b, side);
            else
                e->x = box_face(b, side);
            e->surface = SURF_WALL + side;
            e->lk_climbed = 1;
            e->dir = up[side];
            e->y = e->floor_y - 1693;
            lick_anim(e, LA_CRAWL, 0);
            e->sub = 4;
        }
        break;
    case 4: // up the wall
        surface_step(e, 0);
        if (e->y <= e->floor_y - LICK_CEILING_UP + 1693) {
            set_anim(e, SET_GAIT, LICK_CLIMB_ANIM, 0);
            e->sub = 5;
        }
        break;
    case 5: // onto the ceiling, heading into the room (upside down, Rz 180, the model's
            // forward goes along 180 degrees - dir: the facing for a heading A is 180 - A)
        if (!anim_step(e, NULL))
            break;
        e->dir = ((0x800 - wall_side(e) * 0x400) * 8) & 32767;
        e->surface = SURF_CEILING;
        e->y = e->floor_y - LICK_CEILING_UP;
        e->wall_box = 0;
        e->timer = 0;
        lick_anim(e, LA_CRAWL, 0);
        e->sub = 6;
        break;
    default: { // state 21: along the ceiling to him, turning 0x40
        int want = (16384 - angle_to(e, p->x, p->z)) & 32767;
        int diff = ((want - e->dir + 16384) & 32767) - 16384;
        e->dir = (e->dir + (diff > 0x200 ? 0x200 : diff < -0x200 ? -0x200 : diff)) & 32767;
        surface_step(e, 0);
        if (d < 2500 || ++e->timer > 255)
            new_state(e, LICK_HANG);
        break;
    }
    }
}

// Down the wall (state 13, 0x801044b0): from higher than 0x903 above the
// floor it crawls down with 0x1b (1338 along the wall a go); then it steps
// off with 0x0c or 0x1a (they lean opposite ways), easing to 0x64f above the
// floor over 22 ticks, and stands 0x64f out from the wall on the floor,
// upright. The PS1 turns the crawl's motion by 0x800 (and takes 0x1a) when
// the wall's side and its heading make the plain one go up; here: whichever
// goes down.
#define LICK_STEP_OFF_ANIM 0x0C
#define LICK_STEP_OFF2_ANIM 0x1A
#define LICK_CLIMB_DOWN_ANIM 0x1B
#define LICK_STEP_HIGH 0x903
#define LICK_STEP_AT 0x64F
static void licker_down(Enemy *e, const EnemyTarget *p, uint32_t d)
{
    e->floor_y = p->y;
    switch (e->sub) {
    case 0: {
        int32_t way[3];
        surface_vec(e, 0, 0, -1000, way);
        e->down_turned = way[1] < 0;
        if (e->y < e->floor_y - LICK_STEP_HIGH) {
            set_anim(e, SET_GAIT, LICK_CLIMB_DOWN_ANIM, 0);
            e->sub = 3;
            break;
        }
        if (e->y > e->floor_y - 0x631 || e->y < e->floor_y - 0x66D) {
            e->timer2 = e->floor_y - (e->y + LICK_STEP_AT);
            e->vspeed = e->timer2 / 22;
        } else {
            e->timer2 = 0;
            e->vspeed = 0;
            e->y = e->floor_y - LICK_STEP_AT;
        }
        set_anim(e, SET_GAIT, e->down_turned ? LICK_STEP_OFF2_ANIM : LICK_STEP_OFF_ANIM, 0);
        e->sub = 1;
        break;
    }
    case 1: // steps off
        if ((uint16_t)(e->timer2 + 20) > 40) {
            e->timer2 -= e->vspeed;
            e->y += e->vspeed;
        }
        if (anim_step(e, NULL)) {
            int a = wall_side(e) * 8192; // out from the wall (0x801001a4)
            e->x += (1615 * cosLerp(a)) >> 12;
            e->z -= (1615 * sinLerp(a)) >> 12;
            e->y = e->floor_y;
            e->vspeed = 0;
            surface_leave(e);
            lick_anim(e, LA_IDLE, 0);
            e->timer = 0;
            e->sub = 2;
        }
        break;
    case 2: // a moment, then after him (state 14)
        anim_step(e, NULL);
        if (++e->timer >= 4)
            new_state(e, LICK_HEAR);
        break;
    case 3:
        if (surface_step(e, e->down_turned))
            e->sub = 0;
        break;
    }
}

// Shot on a wall or the ceiling (hit routine 2, 0x801059a8): it falls at +48
// a tick more each tick from the hit on, first still clinging and going on
// through the 4 keys of 0x17 / 0x18 (type 0x24: 0x11 / 0x12) and, till it lies on the floor, 150 a
// tick out from its wall (obj+0x144 / 0x148; from a ceiling toward +x); then upright 0x4f5
// lower, facing away from where it crawled (quarter * 0x400 - 0x800), flat (0x19) to the
// floor; dead, or up with 0x16. One that climbed up itself (0x80106114) stays put for the 6
// keys of 0x22, is set 600 out from its wall and drops straight down.
#define LICK_KNOCK_ANIM 0x17    // + 1 where the wall's side is not before the heading's
#define LICK2_KNOCK_ANIM 0x11
#define LICK_KNOCK2_ANIM 0x22
#define LICK_FLOP_ANIM 0x19
#define LICK_GET_UP_ANIM 0x16
#define LICK_FALL_GRAVITY 48
#define LICK_SHOT_DROP 0x4F5
static void licker_fall(Enemy *e, const EnemyTarget *p, uint32_t d)
{
    int own = !lick_kind(e);
    e->floor_y = p->y;
    if (e->lk_climbed && e->sub == 1)
        ; // holds on
    else if (e->y + e->vspeed + LICK_GRAVITY < e->floor_y) {
        e->vspeed += LICK_FALL_GRAVITY;
        e->y += e->vspeed;
        if (e->lk_push)
            step_to(e, (int)(e - enemies), e->lk_push == 1 ? 150 : e->lk_push == 3 ? -150 : 0,
                    e->lk_push == 2 ? -150 : e->lk_push == 4 ? 150 : 0, e->y);
    } else {
        e->y = e->floor_y;
    }
    switch (e->sub) {
    case 1: // still clinging
        if (anim_step(e, NULL) || e->y >= e->floor_y) {
            e->dir = ((e->heading * 0x400 - 0x800) * 8) & 32767;
            e->y = e->y + LICK_SHOT_DROP < e->floor_y ? e->y + LICK_SHOT_DROP : e->floor_y;
            if (e->lk_climbed && on_wall(e)) {
                int32_t out[3];
                surface_vec(e, 0, -600, 0, out);
                e->x += out[0];
                e->z += out[2];
            }
            surface_leave(e);
            if (own)
                set_anim(e, SET_GAIT, LICK_FLOP_ANIM, 0);
            else
                lick_anim(e, LA_LAND, 0);
            e->sub = 2;
        }
        break;
    case 2: // flat to the floor
        if (e->y < e->floor_y) {
            if (e->key + 1 < types[e->type].model.anims[e->anim].count)
                anim_step(e, NULL);
            break;
        }
        e->vspeed = 0;
        // up there no wall stopped it that stands down here (605): out of it, as if it came from afar
        game_push_out(&e->x, &e->z, 1 << 24, 1 << 24, 500, e->floor_y);
        e->sub = 3;
        break;
    case 3:
        if (!anim_step(e, NULL))
            break;
        if (e->hp < 0) {
            sound_at(e, SND_LICK_JUMP);
            lick_anim(e, LA_DIE, 0);
            e->state = ST_DYING;
            e->sub = 0;
        } else if (own) {
            set_anim(e, SET_GAIT, LICK_GET_UP_ANIM, 0);
            e->sub = 4;
        } else {
            e->sub = 5;
        }
        break;
    case 4:
        if (anim_step(e, NULL))
            e->sub = 5;
        break;
    case 5:
        if (e->hp < 0) { // shot again while it got up
            sound_at(e, SND_LICK_JUMP);
            lick_anim(e, LA_DIE, 0);
            e->state = ST_DYING;
            e->sub = 0;
            break;
        }
        licker_after_hit(e, p, d);
        break;
    }
}

// 2 = it kills him. The claw and the tongue only make him wince (routine 2 sub 0 / 1), the leap
// throws him forward or back (sub 2 / 3).
static int licker_hits(Enemy *e, const EnemyTarget *p, int damage, int leap)
{
    game_blood(0, p->x, p->y - 1500, p->z, e->dir, 25, p->y);
    int r = game_player_damage(damage);
    if (r == 2) {
        game_player_killed();
    } else {
        int behind = ((p->dir - e->dir + 8192) & 32767) < 16384;
        game_player_hurt(leap ? (behind ? 2 : 1) : (behind ? 3 : 0));
    }
    e->cooldown = 40; // obj+0x22e: no claw for a while
    e->timer2 = 1;    // this attack has hit
    return r;
}

// root motion of the crawl / attack animations
static int licker_step(Enemy *e, int i) // 0: something in its way
{
    int32_t fwd;
    anim_step(e, &fwd);
    return move_dir(e, i, e->dir, fwd);
}

static void licker_step_back(Enemy *e, int i) // the same backwards
{
    const Model *m = &types[e->type].model;
    const ModelAnim *a = &m->anims[e->anim];
    int prev = e->key;
    e->key = e->key ? e->key - 1 : a->count - 1;
    if (prev)
        move_dir(e, i, e->dir, frame_speed(m, a, e->key) - frame_speed(m, a, prev));
}

// a wall 1800 ahead (FUN_8010162c)
static int licker_wall_ahead(const Enemy *e)
{
    return game_blocked(e->x, e->z, e->x + ((1800 * cosLerp(e->dir)) >> 12),
                        e->z - ((1800 * sinLerp(e->dir)) >> 12), e->floor_y);
}

// The claw and the leap start with its body raised, the tongue with it low: when it is not, the
// move 6 between the two first (backwards it rises). 1 when it is.
static int licker_poses(Enemy *e, int low)
{
    int n = types[e->type].model.anims[types[e->type].set_start[SET_GAIT] + lick_anims[lick_kind(e)][LA_CROUCH]].count;
    if (e->lk_low == low)
        return 1;
    if (e->sub2 == 0) {
        lick_anim(e, LA_CROUCH, low ? 0 : n - 1);
        e->sub2 = 1;
        return 0;
    }
    e->key = low ? e->key + 1 : e->key - 1;
    if (e->key != (low ? n - 1 : 0))
        return 0;
    e->lk_low = (uint8_t)low;
    return 1;
}

static void licker_tick(Enemy *e, int i, const EnemyTarget *p, uint32_t d)
{
    switch (e->state) {
    case LICK_SCRIPT: licker_script(e); return;
    case LICK_HANG: licker_hang(e, p, d); return;
    case LICK_WALL: licker_wall(e, p, d); return;
    case LICK_DOWN: licker_down(e, p, d); return;
    case LICK_CLIMB: licker_climb(e, i, p, d); return;
    case LICK_FALL: licker_fall(e, p, d); return;
    }
    if (e->cooldown)
        e->cooldown--;
    if (claw_lock >= 0 && (!present(&enemies[claw_lock]) || enemies[claw_lock].state != LICK_CLAW))
        claw_lock = -1;
    if (e->state == LICK_DECIDE) {
        new_state(e, licker_decide(e, p, d));
        e->lk_sure = 0;
        if (e->state == LICK_CLIMB)
            return;
    }
    int last = e->key + 1 >= types[e->type].model.anims[e->anim].count;
    switch (e->state) {
    case LICK_IDLE: // lies and listens, then crawls about, along the walls
        if (licker_hears(e, p, d)) {
            e->lk_heard = 1;
            new_state(e, LICK_HEAR);
            break;
        }
        if (e->sub == 0) {
            lick_anim(e, LA_IDLE, 0);
            e->lk_low = 1;
            e->sub = 1;
        }
        if (e->sub == 1) {
            if (anim_step(e, NULL)) {
                lick_anim(e, LA_CRAWL, 0);
                e->sub = 2;
            }
            break;
        }
        if (licker_wall_ahead(e))
            e->dir = (e->dir + 12 * 8) & 32767;
        licker_step(e, i);
        if (last && !(rnd() & 3))
            e->sub = 0;
        break;
    case LICK_HEAR:
        if (e->sub == 0) {
            lick_anim(e, LA_LISTEN, 0);
            e->lk_low = 0;
            e->sub = 1;
            e->timer = 0;
        }
        if (anim_step(e, NULL) && ++e->sub == 3) { // twice, then down again
            new_state(e, LICK_REST);
            break;
        }
        if (++e->timer > 10 && licker_hears(e, p, d)) {
            e->lk_heard = e->lk_sure ? 1 : 2;
            new_state(e, LICK_DECIDE);
        }
        break;
    case LICK_REST:
        if (e->sub == 0) {
            lick_anim(e, LA_REST, 0);
            e->lk_low = 1;
            e->sub = 1;
        }
        if (anim_step(e, NULL))
            new_state(e, LICK_IDLE);
        break;
    case LICK_TURN: { // to him, 0x60 a tick, a quarter of the move's way, then 5 ticks
        int32_t fwd;
        if (e->sub == 0) {
            lick_anim(e, LA_TURN, 0);
            e->lk_low = 0;
            e->sub = 1;
            e->timer = 0;
        }
        if (e->sub == 1) {
            e->dir = (e->dir + turn_delta(e, p->x, p->z, 0x60)) & 32767;
            int done = anim_step(e, &fwd);
            move_dir(e, i, e->dir, fwd / 4);
            if (done) {
                lick_anim(e, LA_LISTEN, 0);
                e->sub = 2;
            }
        } else {
            anim_step(e, NULL);
            if (++e->timer >= 5)
                new_state(e, LICK_DECIDE);
        }
        break;
    }
    case LICK_BACK: { // the crawl backwards from its last key to key 46
        if (e->sub == 0) {
            lick_anim(e, LA_CRAWL, 0);
            e->lk_low = 1;
            e->sub = 1;
        }
        if (!e->cooldown && d < 2000) {
            new_state(e, in_cone(e, p->x, p->z, 0x300) ? LICK_TONGUE : LICK_TURN);
            break;
        }
        licker_step_back(e, i);
        if (d > 4000 && !lick_kind(e)) {
            int strong = p->hp >= 100;
            if ((rnd() & 7) <= (strong ? 2 : 1))
                new_state(e, LICK_JUMP);
            else
                new_state(e, !strong || (rnd() & 2) ? LICK_RUN : LICK_CLAW);
        }
        if (e->key == 46)
            new_state(e, LICK_DECIDE);
        break;
    }
    case LICK_CRAWL: {
        if (e->sub == 0) {
            lick_anim(e, LA_CRAWL, 0);
            e->lk_low = 1;
            e->sub = 1;
        }
        e->dir = (e->dir + turn_delta(e, e->has_goal ? e->goal_x : p->x, e->has_goal ? e->goal_z : p->z,
                                       0x10)) & 32767;
        licker_step(e, i);
        if (d > 4000)
            new_state(e, LICK_RUN);
        else if (!e->cooldown && d < 2000)
            new_state(e, LICK_TONGUE);
        else if (e->key + 1 >= types[e->type].model.anims[e->anim].count)
            new_state(e, LICK_DECIDE);
        break;
    }
    case LICK_RUN: // half the ticks straight at him, half by the way through the zones
        if (e->sub == 0) {
            lick_anim(e, LA_RUN, 0);
            e->lk_low = 1;
            e->sub = 1;
            e->timer = e->misses = 0;
        }
        if (e->misses > 5)
            e->timer++;
        if (e->misses > 20) { // stuck: round what is in its way
            if (licker_wall_ahead(e))
                e->dir = (e->dir + 0x32 * 8) & 32767;
        } else {
            int way = e->has_goal && (e->misses > 5 || !(rnd() & 2));
            e->dir = (e->dir + turn_delta(e, way ? e->goal_x : p->x, way ? e->goal_z : p->z, 0x32)) & 32767;
        }
        e->misses = licker_step(e, i) ? 0 : e->misses + 1;
        if (++e->timer > 179)
            new_state(e, LICK_IDLE);
        else if (d < 2200)
            new_state(e, LICK_DECIDE);
        break;
    case LICK_PROWL: // stands up, walks to him
        e->dir = (e->dir + turn_delta(e, e->has_goal ? e->goal_x : p->x, e->has_goal ? e->goal_z : p->z,
                                       0x40)) & 32767;
        if (e->sub == 0) {
            lick_anim(e, LA_CROUCH, 5);
            e->lk_low = 1;
            e->sub = 1;
        }
        if (e->sub == 1) {
            if (anim_step(e, NULL)) {
                lick_anim(e, LA_PROWL, 0);
                e->sub = 2;
            }
            break;
        }
        licker_step(e, i);
        if (d < 2500) {
            new_state(e, LICK_DECIDE);
        } else if (last && d > 8000) { // lost him
            e->lk_heard = 1;
            new_state(e, LICK_IDLE);
        }
        break;
    case LICK_CLAW: // keys 17..24 reach the table's distance, +-22.5 degrees
        if (e->sub == 0) {
            e->dir = (e->dir + turn_delta(e, p->x, p->z, 0x10)) & 32767;
            if (!licker_poses(e, 0))
                break;
            if (claw_lock >= 0) {
                new_state(e, LICK_DECIDE);
                break;
            }
            claw_lock = i;
            lick_anim(e, LA_CLAW, 0);
            e->sub = 1;
            e->timer2 = 0;
            last = 0;
        }
        e->dir = (e->dir + turn_delta(e, p->x, p->z, 8)) & 32767;
        licker_step(e, i);
        if (e->key == 17)
            sound_at(e, SND_LICK_CLAW);
        if (!e->timer2 && e->key >= 17 && e->key <= 24 && p->can_grab && in_cone(e, p->x, p->z, 0x100) &&
            d < claw_reach[e->key - 17])
            licker_hits(e, p, LICK_CLAW_DAMAGE, 0);
        if (last) {
            claw_lock = -1;
            new_state(e, LICK_DECIDE);
        }
        break;
    case LICK_TONGUE: // keys 1..5: within 2800, +-30 degrees
        if (e->sub == 0) {
            if (!licker_poses(e, 1))
                break;
            lick_anim(e, LA_TONGUE, 0);
            e->sub = 1;
            e->timer2 = 0;
            last = 0;
        }
        e->dir = (e->dir + turn_delta(e, p->x, p->z, 8)) & 32767;
        licker_step(e, i);
        if (!e->timer2 && e->key >= 1 && e->key <= 5 && p->can_grab && d < 2800 && in_cone(e, p->x, p->z, 0x154))
            licker_hits(e, p, LICK_TONGUE_DAMAGE, 0);
        if (last)
            new_state(e, LICK_DECIDE);
        break;
    case LICK_JUMP:
        switch (e->sub) {
        case 0: // stands up first
            e->timer2 = 0;
            if (licker_poses(e, 0)) {
                sound_at(e, SND_LICK_JUMP);
                lick_anim(e, LA_JUMP, 0);
                e->sub = 2;
            }
            break;
        case 2: // takes off, turning 6 a tick
            e->dir = (e->dir + turn_delta(e, p->x, p->z, 6)) & 32767;
            if (anim_step(e, NULL)) {
                lick_anim(e, LA_AIR, 0);
                e->speed = 550;
                e->vspeed = -245;
                e->sub = 3;
            }
            break;
        case 3: // in the air: 550 forward (-8 a tick), 245 up (+35 a tick)
            e->dir = (e->dir + turn_delta(e, p->x, p->z, 0x20)) & 32767;
            move_dir(e, i, e->dir, e->speed);
            e->speed = e->speed > 8 ? e->speed - 8 : 0;
            e->y += e->vspeed;
            e->vspeed += 35;
            if (e->key + 1 < types[e->type].model.anims[e->anim].count)
                e->key++;
            // he has to be from 199 to its one side to 711 to the other (0x80103efc)
            if (!e->timer2 && e->key >= 11 && e->key <= 14 && d < 2200 && p->can_grab &&
                ((angle_to(e, p->x, p->z) - e->dir + 199 * 8) & 32767) < 911 * 8) {
                // 80, or 100 if he has more than 110; survives with at least 40
                int damage = p->hp > 110 ? 100 : 80;
                sound_at(e, SND_LICK_JUMP_HIT);
                if (licker_hits(e, p, damage, 1) == 2)
                    credit_kill(e, 0); // the leap, not the claw or the tongue (0x80103f9c)
                else
                    game_player_hp_least(40); // 0x80103f84: also when he was only just spared
            }
            if (e->vspeed > 0 && e->y >= e->floor_y) {
                e->y = e->floor_y;
                lick_anim(e, LA_LAND, 0);
                e->sub = 4;
            }
            break;
        case 4: // slides on, 60 slower a tick
            move_dir(e, i, e->dir, e->speed);
            e->speed = e->speed > 60 ? e->speed - 60 : 0;
            if (anim_step(e, NULL))
                new_state(e, LICK_DECIDE);
            break;
        }
        break;
    case LICK_HURT: // pushed along the shot, 6 slower a tick
        move_dir(e, i, e->push_dir, e->speed);
        e->speed = e->speed > 6 ? e->speed - 6 : 0;
        if (e->y < e->floor_y) {
            e->y += 60;
            if (e->y > e->floor_y)
                e->y = e->floor_y;
        }
        if (anim_step(e, NULL))
            licker_after_hit(e, p, d);
        break;
    case ST_DYING:
        if (e->sub == 0) {
            if (anim_step(e, NULL)) {
                lick_anim(e, LA_DEAD, 0);
                e->sub = 1;
            }
        } else if (last) {
            e->state = ST_DEAD;
        } else {
            anim_step(e, NULL);
        }
        if (e->y < e->floor_y) {
            e->y += 60;
            if (e->y > e->floor_y)
                e->y = e->floor_y;
        }
        break;
    default:
        anim_step(e, NULL);
        break;
    }
}

static void licker_shot(Enemy *e, int i, int16_t dir)
{
    if (claw_lock == i)
        claw_lock = -1;
    e->push_dir = dir;
    if (off_floor(e) || e->state == LICK_FALL) { // falls off first, dead or not
        sound_at(e, SND_LICK_HIT);
        if (e->state != LICK_FALL) {
            int side = on_wall(e) ? wall_side(e) : 0;
            e->vspeed = 0;
            e->lk_push = e->lk_climbed ? 0 : side + 1;
            if (e->lk_climbed && !lick_kind(e))
                set_anim(e, SET_GAIT, LICK_KNOCK2_ANIM, 0);
            else
                set_anim(e, SET_GAIT, (lick_kind(e) ? LICK2_KNOCK_ANIM : LICK_KNOCK_ANIM) + (side >= (e->heading ? e->heading : 4)), 0);
            new_state(e, LICK_FALL);
            e->sub = 1;
        }
        return;
    }
    if (e->hp < 0) {
        sound_at(e, SND_LICK_JUMP);
        lick_anim(e, LA_DIE, 0);
        e->state = ST_DYING;
        e->sub = 0;
        return;
    }
    if (e->state == LICK_HANG)
        return; // falling: lands first
    sound_at(e, SND_LICK_HIT);
    if (e->state == LICK_JUMP && e->sub == 3)
        return; // in the air it flies on
    lick_anim(e, LA_HIT, 0);
    e->speed = 100;
    new_state(e, LICK_HURT);
    e->sub = 1;
}

static void licker_reset(void) { claw_lock = -1; }

static void licker_struck(Enemy *e, int i, const Hit *h)
{
    e->hp -= h->damage;
    game_blood(0, e->x, body_y(e, 900), e->z, h->dir, 20, e->floor_y);
    licker_shot(e, i, h->dir);
}

static int licker_spared(const Enemy *e) { return e->state == LICK_SCRIPT; }

static int licker_bodies(const Enemy *e, const Body **list)
{
    static const Body floor[] = { { -1, 672, 592 }, { -1, -96, 384 } }, // (0x80101054)
        wall[] = { { -1, 672, 384 }, { -1, -96, 384 }, { -1, 1024, 896 } }; // (0x801010d0)
    if (on_wall(e) && e->state < ST_DYING && e->state != LICK_SCRIPT && e->y > leon_now.y - 3600) {
        *list = wall; // low enough to reach whoever stands on the floor (half heights 600 / 1500)
        return 3;
    }
    *list = floor;
    return body_there(e) && e->state != LICK_SCRIPT ? 2 : 0;
}

// No radius for the walls: 1000 on the PS1, but round its part 1; here that stuck them in the halls of 605 / 616
const EnemyKind licker_kind = {
    .reset = licker_reset,
    .spawn = licker_spawn,
    .tick = licker_tick,
    .struck = licker_struck,
    .spared = licker_spared,
    .blood_w = 4,
    .blood_h = 4,
    .bodies = licker_bodies,
};
