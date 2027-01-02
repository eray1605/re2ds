// re2ds - zombies (types 0x10-0x1f; docs/enemy-zombie.md).
#include <nds.h>
#include <stdint.h>
#include <stdlib.h>
#include <string.h>

#include "zombie.h"
#include "aim.h"
#include "anim.h"
#include "assets.h"
#include "burning.h"
#include "crawler.h"
#include "enemy.h"
#include "game.h"
#include "grab.h"
#include "kinds.h"
#include "move.h"
#include "pose.h"
#include "shadow.h"
#include "state.h"
#include "surface.h"
#include "tyrant.h"
#include "voice.h"
#include "zombie_hit.h"
#include "zombie_vomit.h"

// further down
static void lunge(Enemy *e, int i, const EnemyTarget *p, uint32_t d);

// health (zombie init 0x80100674): (rand >> (rand & 3)) & 15 picks one from
// 0x8010c494, or on EASY from 0x8010c4b4; on NORMAL +15 while fewer than 4
// objects are in the room (0x800c77ef, counted as the room activates them)
const uint8_t hp_table[16] = { 80, 94, 128, 75, 60, 95, 58, 75, 50, 83, 79, 66, 80, 65, 82, 65 };

// Turning while chasing from afar (0x8010c748): frames to keep a course, bit
// 15 = turn away from Leon for that long. The zombies weave toward him.
static const uint16_t wander[32] = {
    0x00be, 0x8032, 0x0096, 0x8040, 0x006e, 0x8040, 0x00b4, 0x8034,
    0x008c, 0x8034, 0x0078, 0x803a, 0x0096, 0x804e, 0x008c, 0x8032,
    0x0096, 0x803e, 0x0096, 0x8048, 0x006e, 0x8046, 0x0078, 0x804a,
    0x00b4, 0x8022, 0x006e, 0x8034, 0x00c8, 0x8042, 0x00b4, 0x8042,
};

// Starts a state (what the PS1 does in step 0 of it).
void enter_state(Enemy *e, int state)
{
    e->state = state;
    e->sub = 1;
    e->standing = 0;
    switch (state) {
    case ST_LURK:
        set_anim(e, SET_MAIN, A_STAND, rnd() & 0x1F);
        e->timer = rnd() + 150;
        e->timer2 = rnd() + 300;
        break;
    case ST_CHASE:
        set_anim(e, SET_GAIT, e->gait, rnd() & 0x1F);
        e->wander_idx = (rnd() & 0xF) << 1;
        e->timer = (wander[e->wander_idx] & 0x7FFF) + rnd();
        e->turn_timer = (rnd() & 0x1F) + 30;
        e->timer2 = (rnd() >> 3) + 100;
        break;
    case ST_LUNGE:
        set_anim(e, SET_GAIT, e->gait + 4, rnd() & 0x1F); // the arms-up gaits
        e->timer = (rnd() & 0x3F) + 180;
        e->veer_wait = (rnd() & 0x1F) + 45;
        e->veer = 0;
        break;
    case ST_LYING:
        set_anim(e, SET_MAIN, e->lie_alt ? A_LIE - 1 : A_LIE, 0);
        break;
    case ST_EAT:
        set_anim(e, SET_MAIN, A_EAT, 0);
        break;
    }
}

// State 13 (0x80104868), which the scripts of rooms 100, 102, 104, 105, 114 and 11D set: the
// zombie is as new - HP (without the +15), stagger, zones, limbs - and chases Leon (variant 6)
// or lurks. The rooms put it in another place with it when Leon has come round, so that one
// left behind walks at him from the front. All parts are drawn again in their own colours and obj+0
// is as at the start (0x0c000001); the shadow stays the script's (kage_set just before, room 100),
// type 0x1f may get other clothes (0x801049e8), the others keep theirs.
void zombie_renew(Enemy *e)
{
    Enemy old = *e;
    int slot = (int)(e - enemies);
    Shadow shadow = shadows[slot];
    enemy_spawn(slot, types[old.type].type, old.flags | old.kill_flag << 16, old.voice, old.x, old.y, old.z,
                (int16_t)(old.dir / 8));
    e->hp = hp_table[rnd() & 15];
    e->hp_bonus = 0;
    e->fast = 0;
    e->stagger = (rnd() & 0xF) + 0x10;
    e->trigger = old.trigger;
    e->zone = old.zone;
    memcpy(e->answer, old.answer, sizeof(e->answer));
    e->dest_x = old.dest_x;
    e->dest_z = old.dest_z;
    e->target = old.target;
    if (types[old.type].type == 0x1F)
        enemy_set_skin(slot, old.skin);
    else
        memcpy(e->bone_page, old.bone_page, sizeof(e->bone_page));
    e->skin = old.skin;
    shadow.pool = shadow.dead = 0;
    shadows[slot] = shadow;
    enter_state(e, (e->flags & 0x3F) == 6 ? ST_CHASE : ST_LURK);
}

// Routine 0 of a zombie (0x80100674): it starts anew where it stands. Room 202 makes Marvin one
// so (type 0x1e, flags 0, routine 0); his model has the zombies' moves. What the init does not
// write stays: the parts a script switched off or coloured (parts_set), the members 0x14-0x1a.
void zombie_start(Enemy *e)
{
    Enemy old = *e;
    int slot = (int)(e - enemies);
    enemy_spawn(slot, types[old.type].type, old.flags | old.kill_flag << 16, old.voice, old.x, old.y,
                old.z, (int16_t)(old.dir / 8));
    enemy_set_skin(slot, old.skin);
    e->parts_off = old.parts_off;
    e->tint = old.tint;
    e->trigger = old.trigger;
    memcpy(e->answer, old.answer, sizeof(e->answer));
    e->dest_x = old.dest_x;
    e->dest_z = old.dest_z;
    e->target = old.target;
    e->zone = old.zone;
    e->script_flags = old.script_flags;
    e->script_flags_hi = old.script_flags_hi;
    e->zombified = old.zombified;
}

// noise: what Leon does (PS1 0x800c77f2): NOISE_WALK, NOISE_RUN
static void lurk(Enemy *e, int i, int32_t px, int32_t pz, uint32_t d, int noise)
{
    // decision (0x801011fc): Leon in front - after him; a noise behind -
    // turns round to it (state 12)
    int front90 = in_cone(e, px, pz, 0x400), front70 = in_cone(e, px, pz, 800);
    if (d < 5000 && front90 && e->sees) {
        enter_state(e, ST_CHASE);
        return;
    }
    if (is_zombie(e) && // the stand-ins have neither the animation nor the grab
        ((d < 3000 && !front70 && (noise & 0x15) && e->sees && !(rnd() & 1)) ||
         (d < 2000 && !front90 && e->sees && (noise & 0x17) && (rnd() & 1)))) {
        turn_round(e, px, pz);
        return;
    }
    // movement (0x8010135c)
    int32_t fwd;
    if (e->sub == 2) { // shuffle a little toward Leon
        e->sub = 3;
        set_anim(e, SET_GAIT, e->gait, 0);
        e->timer = rnd() + 150;
    }
    if (e->sub == 3) {
        turn_toward(e, e->has_goal ? e->goal_x : px, e->has_goal ? e->goal_z : pz, 16);
        anim_step(e, &fwd);
        walk(e, i, fwd);
        if (e->timer-- == 1)
            enter_state(e, ST_LURK); // stand again
        if (d < 3000 || (d < 7500 && e->sees))
            enter_state(e, ST_CHASE);
        return;
    }
    anim_step(e, NULL); // standing
    if (e->timer2-- == 0) {
        e->timer2 = rnd() + 300;
        if (rnd() & 1)
            moan(e, SND_MOAN + 1);
    }
    if (e->timer2 == 0 && !(rnd() & 1))
        e->sub = 2;
    if (e->timer == 0) {
        if (d < 7500 && e->sees)
            enter_state(e, ST_CHASE);
    } else {
        e->timer--;
    }
}

// Within reach of an arm it still has: each covers 45 degrees to its side (FUN_800150f8 at the
// facing +0x100 / -0x100, +-0x100; 0x801018a4 / 0x801018f0)
int arms_reach(const Enemy *e, const EnemyTarget *p)
{
    int diff = ((angle_to(e, p->x, p->z) - e->dir + 16384) & 32767) - 16384;
    return diff >= 0 ? diff < 0x200 * 8 && !(e->lost_arms & ARM_9)
                     : diff >= -0x200 * 8 && !(e->lost_arms & ARM_12);
}

static int strike(Enemy *e, const EnemyTarget *p, uint32_t d)
{
    if (is_zombie(e) || d >= GRAB_DISTANCE || !p->can_grab || !in_cone(e, p->x, p->z, 0x200))
        return 0;
    if (e->cooldown) {
        e->cooldown--;
        return 0;
    }
    e->cooldown = 40;
    sound_at(e, SND_BITE);
    game_blood(0, p->x, p->y - 1500, p->z, e->dir, 20, p->y);
    if (game_player_damage(10) == 2)
        game_player_killed();
    else
        game_player_hurt(((p->dir - e->dir + 8192) & 32767) < 16384 ? 2 : 1);
    return 1;
}

// Down on its back (back) or its face, the fall's animation from key on, its stagger new
void topple(Enemy *e, int back, int key)
{
    fall(e, 0); // Leon's side of the push goes on (grab_lost)
    e->fall_back = (uint8_t)back;
    set_anim(e, SET_MAIN, A_FALL + back, key);
    e->stagger = (rnd() & 0xF) + 0x10;
    e->stagger_out = 0;
    moan(e, (rnd() & 1) ? SND_MOAN + 2 : SND_MOAN + 3);
}

// The one Leon pushed away (keys 7-24) runs into others on their feet: state 9 for them, back
// if they look the same way as it does, else forward (0x80102d20, 0x800152b0). obj+0x0d is the
// one its box (500 to each side) touches.
#define PUSH_CONTACT 1000
void knock_others(Enemy *e, int i)
{
    for (int k = 0; k < MAX_ENEMIES; k++) {
        Enemy *o = &enemies[k];
        if (k == i || !present(o) || !is_zombie(o) || is_person(o) || is_crawler(o) || o->hp < 0 || o->routine != 1 ||
            (o->state != ST_LURK && o->state != ST_CHASE && o->state != ST_LUNGE && o->state != ST_EAT &&
             o->state != ST_RECOIL && o->state != ST_TURN && o->state != ST_VOMIT && o->state != ST_RATTLE) ||
            level_bit(o->y) != level_bit(e->y) || abs(o->x - e->x) > PUSH_CONTACT || abs(o->z - e->z) > PUSH_CONTACT)
            continue;
        int back = ((o->dir - e->dir + 8192) & 32767) < 16384, alt = rnd() & 1;
        o->state = ST_KNOCKED;
        o->sub = 1;
        o->standing = 0;
        o->flinch = 0;
        o->fall_back = (uint8_t)back;
        o->push = 400;
        o->push_dir = back ? (o->dir + 16384) & 32767 : o->dir;
        // 3 forward; back 4, or 13 from key 20 on (0x801000d8)
        set_anim(o, SET_MAIN, !back ? A_RECOIL - 1 : alt ? A_GRAB + 2 : A_RECOIL, (rnd() & 3) + (back && alt ? 20 : 0));
        if (rnd() & 1)
            moan(o, SND_MOAN + 2);
        sound_at(e, SND_THUD);
        return;
    }
}

// Shoved 400 a frame, 30 less each; when that is over 7 in 8 fall, the others find their feet
static void knocked_tick(Enemy *e)
{
    if (e->sub == 1) {
        e->push += 20; // push_tick has moved it and taken 50
        if (e->push < 0) {
            e->push = 0;
            e->sub = 2;
            if ((rnd() >> (rnd() & 3)) & 7) {
                topple(e, e->fall_back, e->fall_back * 5 + 10);
                return;
            }
        }
    }
    if (anim_step(e, NULL)) {
        e->push = 0;
        enter_state(e, ST_CHASE);
    }
}

// State 10 (0x801040b8; the chase and the lunge decide it, 0x80101794 / 0x80102024): the room
// script names a wall by member 0x17 - 0x8000 or 0x4000 and its direction - and the zombie has
// run into something. With its gait it turns there, 32 a frame, on the spot, then plays the
// room's animations for it (0 / 1 for 0x8000, 2-5 for 0x4000) for 60-187 frames and goes on
// chasing. Member 0x18 tells the script: 0x4000 at it, 0x8000 on the frames flagged 0x10 in
// the EDD (the DS keeps bits 0-3 only: rattle_keys). In rooms 102 and 11D the script then
// shakes the gate and plays its sound.
static const uint8_t rattle_keys[6][2] = { { 11, 28 }, { 11, 32 }, { 20, 45 }, { 20, 32 }, { 19, 44 }, { 28, 28 } };

static int zombie_rattles(Enemy *e, int i)
{
    if (!is_zombie(e) || !(e->trigger & 0xC000) || !e->blocked || !room_sets[i] ||
        room_sets[i]->header->num_anims < 6)
        return 0;
    e->state = ST_RATTLE;
    e->sub = 1;
    e->flinch = 0;
    e->standing = 0;
    e->timer2 = (e->trigger & 0x4000) ? 2 * ((rnd() & 1) + 1) : 0;
    set_anim(e, SET_GAIT, e->gait, rnd() & 3);
    return 1;
}

static void rattle_tick(Enemy *e, int i)
{
    e->answer[0] |= 0x4000;
    if (e->sub == 1) {
        anim_step(e, NULL);
        int u = (32 + (e->trigger & 0xFFF) - e->dir / 8) & 0xFFF;
        if (u >= 64)
            e->dir = (e->dir + (u > 0x800 ? -32 : 32) * 8) & 32767;
        else
            e->sub = 2;
        return;
    }
    const Model *set = room_sets[i];
    if (!set) {
        enter_state(e, ST_CHASE);
        return;
    }
    if (e->sub == 2)
        e->timer = (rnd() & 0x7F) + 60;
    int count = e->sub == 3 ? set->anims[e->anim].count : 0;
    if (e->sub == 2 || e->key + 1 >= count) {
        e->sub = 3;
        e->anim_set = set;
        e->state_set = 1;
        e->anim = (int16_t)(e->timer2 + (rnd() & 1));
        e->key = rnd() & 7;
    } else {
        e->key++;
    }
    e->answer[0] &= 0x7FFF;
    if (e->key == rattle_keys[e->anim][0] || e->key == rattle_keys[e->anim][1])
        e->answer[0] |= 0x8000;
    if (e->timer-- == 0)
        enter_state(e, ST_CHASE);
}

static void hang_tick(Enemy *e, int i)
{
    const Model *set = room_sets[i];
    if (e->sub < 2) {
        if (set && e->anim_set != set) {
            e->anim_set = set;
            e->state_set = 1;
            e->anim = 0;
            e->key = 0;
        }
        if (e->trigger & 1)
            e->sub = 2;
        return;
    }
    if (set && !ty_scene_step(e, 1))
        return;
    e->flags &= ~EF_HOLD;
    e->state = ST_DOWN;
    e->sub = 3;
    e->fall_back = 0;
    set_anim(e, SET_MAIN, A_GET_UP, 0);
    moan(e, SND_MOAN + 2);
}

static void chase(Enemy *e, int i, const EnemyTarget *p, uint32_t d)
{
    int32_t px = p->x, pz = p->z;
    int32_t gx = e->has_goal ? e->goal_x : px, gz = e->has_goal ? e->goal_z : pz; // path
    // decision (0x8010167c): grab, or eat Leon's body
    if (strike(e, p, d))
        return;
    if (is_zombie(e) && can_grab(e, p, d)) {
        start_grab(e, i, p);
        return;
    }
    if (p->dead && d < 1000 && in_cone(e, px, pz, 0x200)) {
        enter_state(e, ST_EAT);
        e->sub = EAT_LEON; // 0x60801: state 8, sub 6
        return;
    }
    // a noise behind it: turns round (state 12)
    if (is_zombie(e) && !in_cone(e, px, pz, 0x400) &&
        ((d < 3500 && (p->noise & 0x15) && !(rnd() & 3)) || (d < 2500 && (p->noise & 0x17) && !(rnd() & 1)))) {
        turn_round(e, px, pz);
        return;
    }
    if (zombie_rattles(e, i))
        return;
    if (zombie_vomits(e, i, p, d))
        return;
    // movement (0x801019d0)
    if (e->timer-- == 0) {
        e->wander_idx = (e->wander_idx + 1) & 31;
        e->timer = (wander[e->wander_idx] & 0x7FFF) + (rnd() & 0x1F);
        e->dir = (e->dir + ((rnd() & 1) ? 16 : -16) * 8) & 32767;
    }
    int rate = 8;
    if (d > 5000 && (wander[e->wander_idx] & 0x8000))
        rate = -8;
    turn_toward(e, gx, gz, rate);
    if (e->turn_timer-- == 0) {
        e->turn_timer = (rnd() & 0xF) + 30;
        turn_toward(e, gx, gz, 16);
        if (!(rnd() & 0x1F))
            moan(e, SND_MOAN);
        else if (!(rnd() & 0x1F))
            moan(e, SND_MOAN + 1);
    }
    if (d < 3000)
        turn_toward(e, gx, gz, 16);

    // touching Leon while another zombie holds him: stand instead of
    // walking on the spot
    if (d < CONTACT_DISTANCE) {
        if (!e->standing) {
            set_anim(e, SET_MAIN, A_STAND, 0);
            e->standing = 1;
        }
        anim_step(e, NULL);
        return;
    }
    if (e->standing) {
        set_anim(e, SET_GAIT, e->gait, 0);
        e->standing = 0;
    }
    int32_t fwd;
    anim_step(e, &fwd);
    walk(e, i, fwd);
    if ((e->fast || e->burning == 1) && e->key % 3 == 2)
        turn_toward(e, gx, gz, 8);
    fast_step(e, i, 1);
    if (burn_drain(e))
        return;

    // now and then, or when Leon is close in front or runs: arms up (state 2)
    if (e->timer2-- == 1) {
        e->timer2 = (rnd() >> 3) + 100;
        if (!(rnd() & 3) && d < 5000)
            goto lunge;
    }
    if ((d < 2000 && in_cone(e, px, pz, 0x200) && grab.enemy < 0) ||
        ((p->noise & NOISE_RUN) && d < 2500 && in_cone(e, px, pz, 0x52C)))
        goto lunge;
    return;
lunge:
    enter_state(e, ST_LUNGE);
    if (rnd() & 1)
        moan(e, SND_MOAN + 1);
    else
        moan(e, SND_MOAN);
}

// arms up, toward Leon (0x80102218); back to shuffling after a while
static void lunge(Enemy *e, int i, const EnemyTarget *p, uint32_t d)
{
    if (strike(e, p, d))
        return;
    if (is_zombie(e) && can_grab(e, p, d)) {
        start_grab(e, i, p);
        return;
    }
    // a noise behind it: turns round (0x80101f0c)
    if (is_zombie(e) && d < 3000 && !in_cone(e, p->x, p->z, 0x400) && (p->noise & 0x17) && !(rnd() & 1)) {
        turn_round(e, p->x, p->z);
        return;
    }
    if (zombie_rattles(e, i))
        return;
    if (zombie_vomits(e, i, p, d))
        return;
    // against a wall: every 45-76 such ticks it turns away for 5-12 (0x801022f4)
    int32_t gx = e->has_goal ? e->goal_x : p->x, gz = e->has_goal ? e->goal_z : p->z;
    if (e->veer) {
        e->veer--;
        turn_toward(e, gx, gz, -16);
    } else {
        turn_toward(e, gx, gz, 16);
    }
    if (e->blocked && e->veer_wait-- == 0) {
        e->veer_wait = (rnd() & 0x1F) + 45;
        e->veer = (rnd() & 7) + 5;
    }
    if (d >= CONTACT_DISTANCE) {
        int32_t fwd;
        anim_step(e, &fwd);
        walk(e, i, fwd);
    } else {
        anim_step(e, NULL);
    }
    fast_step(e, i, d >= CONTACT_DISTANCE);
    if (burn_drain(e))
        return;
    if (e->timer-- == 0 || grab.enemy >= 0 ||
        ((d > 5000 || !in_cone(e, p->x, p->z, 0x400)) && e->timer < 120))
        enter_state(e, ST_CHASE);
}

// State 8 (0x80103ab0): sub 1 eats (animation 0x12) as long as the hold
// flag 0x4000 is set; sub 3 plays 0x15 once to its end and then goes after
// Leon (state 1). The room script sets sub 3 for the zombies over Kendo's
// body in room 101 (event 0x11: routine 1, state 8, sub 3, hold cleared).
// Sub 6 / 7 eat the dead Leon and keep turning to him.
static void eat(Enemy *e, const EnemyTarget *p)
{
    switch (e->sub) {
    case EAT_HOLD:
        anim_step(e, NULL);
        if (!(e->flags & EF_HOLD)) {
            e->sub = EAT_RISE;
            set_anim(e, SET_MAIN, A_SCRIPT_EAT, 0);
        }
        break;
    case EAT_RISE:
        if (anim_step(e, NULL))
            enter_state(e, ST_CHASE);
        break;
    default:
        turn_toward(e, p->x, p->z, 0x10);
        anim_step(e, NULL);
        break;
    }
}

void lying(Enemy *e)
{
    switch (e->sub) {
    case 1: // down until the room script clears the hold flag
        if (!(e->flags & EF_HOLD)) {
            set_anim(e, SET_MAIN, e->lie_alt ? A_GET_UP + 1 : A_GET_UP, rnd() & 0xF);
            e->sub = 3;
            moan(e, (rnd() & 1) ? SND_MOAN + 2 : (rnd() & 1) ? SND_MOAN + 1 : SND_MOAN);
        }
        break;
    case 3: // getting up
        if (anim_step(e, NULL))
            enter_state(e, ST_CHASE);
        break;
    }
}

// Routine 8 (zombie 0x80109c3c, modes from table 0x8010cd3c): the room
// script drives the zombie. 0 stands, 1 shuffles toward the destination
// (turn 0x24, gait from set 0), 2 lunges at the target object and holds it,
// 3 eats the target.
#define A_SCRIPT_LUNGE 0x0A
#define A_SCRIPT_HOLD 0x18
#define LUNGE_HOLD_KEY 0x11
// Mode 3 eats (0x80109f9c): animation 0x15, then one of 0x12-0x14 (table
// 0x801000a8) after another, every second one with blood at the mouth
// (effect 0x17b8 at part 8, 200 out) on its keyframes flagged 0x10000 (EDD
// flag bit 4, the same in every zombie model; the DS keeps only bits 0-3).
static const uint8_t eat_anims[8] = { 0x12, 0x13, 0x14, 0x12, 0x13, 0x14, 0x12, 0x13 };
static int eat_bite_key(int anim, int key)
{
    switch (anim) {
    case 0x12: return key == 20 || key == 45;
    case 0x13: return key == 21 || key == 45 || key == 70;
    case 0x14: return key == 12 || key == 22;
    }
    return 0;
}

void start_script_mode(Enemy *e)
{
    e->sub = 1;
    e->flinch = 0;
    switch (e->mode) {
    case 0: set_anim(e, SET_MAIN, A_STAND, 0); break;
    case 1: set_anim(e, SET_GAIT, e->gait, 0); break;
    case 2: set_anim(e, SET_MAIN, A_SCRIPT_LUNGE, 0); break;
    case 3: set_anim(e, SET_MAIN, A_SCRIPT_EAT, rnd() & 7); break;
    }
}

void script_mode(Enemy *e, int i)
{
    int32_t step;
    const Enemy *t = e->target >= 2 && e->target - 2 < MAX_ENEMIES ? &enemies[e->target - 2] : NULL;
    switch (e->mode) {
    case 1:
        turn_toward(e, e->dest_x, e->dest_z, 0x24);
        anim_step(e, &step);
        walk(e, i, step);
        break;
    case 2:
        if (t)
            turn_toward(e, t->x, t->z, 0x400);
        anim_step(e, NULL);
        if (e->sub == 1 && e->key == LUNGE_HOLD_KEY) {
            e->sub = 2;
            set_anim(e, SET_MAIN, A_SCRIPT_HOLD, 0);
            // the victim plays the zombie's set 2 (FUN_80015534): here its fall
            Enemy *v = e->target >= 2 && e->target - 2 < MAX_ENEMIES ? &enemies[e->target - 2] : NULL;
            const EnemyType *zt = &types[e->type];
            if (v && v->active && is_person(v) && zt->num_sets > SET_PLAYER) {
                v->plc.active = 0;
                v->victim = 1;
                v->anim_set = &zt->model;
                v->anim = zt->set_start[SET_PLAYER] + P_DIE_FRONT;
                v->key = 0;
            }
        }
        break;
    case 3: {
        if (t)
            turn_toward(e, t->x, t->z, 0x10);
        int done = anim_step(e, NULL);
        int n = e->anim - types[e->type].set_start[SET_MAIN];
        if (e->sub == 3 && eat_bite_key(n, e->key)) {
            int32_t x, y, z;
            arm_bone(e, BONE_HEAD, &x, &y, &z);
            x += (200 * cosLerp(e->dir)) >> 12;
            z -= (200 * sinLerp(e->dir)) >> 12;
            game_blood(0, x, y, z, rnd() << 4, 20, e->y);
        }
        if (done) { // the next mouthful, with blood every second time
            set_anim(e, SET_MAIN, eat_anims[rnd() & 7], 0);
            e->sub = e->sub == 3 ? 1 : 3;
        }
        break;
    }
    default:
        anim_step(e, NULL);
        break;
    }
}

void zombie_spawn(Enemy *e)
{
    if (is_crawler(e)) { // half the HP; 3 crawls, 1 lies in wait, 5 / 7 lie as dead (HP -1)
        int v = e->flags & EF_VARIANT;
        e->hp /= 2;
        if (v == 5 || v == 7) {
            e->hp = -1;
            e->hp_bonus = 0;
        }
        if (v == 3) {
            e->state = ST_CRAWL;
            set_anim(e, SET_MAIN, A_CRAWL, rnd() & 0xF);
        } else {
            e->state = ST_CR_LIE;
            set_anim(e, SET_MAIN, A_LIE, 0);
        }
        return;
    }
    // start state by spawn variant (zombie init 0x80100674)
    int state = ST_LURK;
    switch (e->flags & EF_VARIANT) {
    case 2: e->lie_alt = 1; state = ST_LYING; break;
    case 4: state = ST_LYING; break;
    case 5: e->lie_alt = 1; e->flags |= EF_HOLD; state = ST_LYING; break; // lies as if dead
    case 7: e->flags |= EF_HOLD; state = ST_LYING; break;
    case 1: state = ST_LUNGE; break;
    case 6: state = ST_CHASE; break;
    case 8: state = ST_EAT; break;
    case 10: state = ST_HANG; break;
    }
    enter_state(e, state);
}

static void zombie_tick(Enemy *e, int i, const EnemyTarget *p, uint32_t d)
{
    if (is_crawler(e)) {
        crawler_tick(e, i, p, d);
        return;
    }
    if (e->state != ST_SPLIT)
        e->floor_y = e->y;
    if (e->vomit_cool) // 0x80100480
        e->vomit_cool--;
    if (e->flinch) { // the hit: bends while it goes on
        zombie_flinch(e, i, p, d);
        return;
    }
    switch (e->state) {
    case ST_SPLIT: split_tick(e, i); break;
    case ST_DYING:
    case ST_DOWN: fallen(e, i); break;
    case ST_LURK: lurk(e, i, p->x, p->z, d, p->noise); break;
    case ST_CHASE: chase(e, i, p, d); break;
    case ST_LUNGE: lunge(e, i, p, d); break;
    case ST_GRAB: grab_zombie(e, i, p->pressed); break;
    case ST_LYING: lying(e); break;
    case ST_RECOIL: recoil(e, i, p, d); break;
    case ST_SMG: smg_tick(e, p, d); break;
    case ST_TURN: turn_tick(e, i, p, d); break;
    case ST_DIVE: dive_tick(e, i, p, d); break;
    case ST_HEADLESS: headless_tick(e, i, p); break;
    case ST_VOMIT: vomit_state(e); break;
    case ST_RATTLE: rattle_tick(e, i); break;
    case ST_HANG: hang_tick(e, i); break;
    case ST_KNOCKED: knocked_tick(e); break;
    case ST_EAT: eat(e, p); break;
    default: anim_step(e, NULL); break;
    }
}

static int zombie_spared(const Enemy *e)
{
    return (is_crawler(e) && e->hp < 0) ||  // lies as if dead (HP -1)
           (is_zombie(e) && (e->state == ST_SPLIT || e->state == ST_DIVE || e->state == ST_HEADLESS)); // obj+0x1d3 | 0x80
}

static int zombie_step_bodies(const Enemy *e, const Body **list)
{
    static const Body up[] = { { -1, 0, 500 } }, low[] = { { -1, 0, 200 } };
    *list = on_ground(e) ? low : up;
    return is_zombie(e); // not the types nobody has taken on
}

const EnemyKind zombie_kind = {
    .spawn = zombie_spawn,
    .tick = zombie_tick,
    .struck = zombie_struck,
    .spared = zombie_spared,
    .step_bodies = zombie_step_bodies,
};

// A zombie that fell dead goes to routine 7 (0x8010a380, states 0x8010019c):
// it lies in pose 0x17 (0x16 fallen backward) and one in three twitches -
// the pose's ten keys again, 40 times after 1-16 frames, then 30 times after
// 60-123 frames, then it lies still (the others lie still at once).
void body_start(Enemy *e)
{
    set_anim(e, SET_MAIN, e->fall_back ? A_LIE - 1 : A_LIE, 0);
    e->body_count = 40;
    e->body_step = rnd() % 3 == 0 ? 1 : BODY_STILL;
}

void body_tick(Enemy *e)
{
    switch (e->body_step) {
    case 1: // the twitch
    case 5:
        if (anim_step(e, NULL))
            e->body_step++;
        break;
    case 2: // 0x8010a54c
        e->body_wait = (rnd() & 15) + 1;
        e->body_step = 3;
        if (e->body_count-- == 0) {
            e->body_step = 4;
            e->body_count = 30;
        }
        break;
    case 3:
        if (e->body_wait-- == 0)
            e->body_step = 1;
        break;
    case 4:
        if (e->body_wait-- == 0)
            e->body_step = 5;
        break;
    case 6: // 0x8010a5fc
        e->body_wait = (rnd() & 63) + 60;
        e->body_step = 4;
        if (e->body_count-- == 0)
            e->body_step = BODY_STILL;
        break;
    }
}

// falling (dead or knocked down), lying, getting up
void fallen(Enemy *e, int i)
{
    int32_t fwd;
    if (e->sub == 1) { // falls with the animation's motion
        int done = anim_step(e, &fwd);
        walk(e, i, fwd);
        if (done) {
            // on its face, 1 in 4 is not dead yet: a crawler with 1 HP, 7 in 8 of them lie in wait (0x80108858)
            if (e->state == ST_DYING && e->crawl_after && !e->fall_back && !(rnd() & 3)) {
                e->crawl_after = 0;
                e->hp = 1;
                become_crawler(e, !(rnd() & 7));
                return;
            }
            if (e->state == ST_DYING) {
                e->state = ST_DEAD;
                start_pool(e, i);
                body_start(e);
                return;
            }
            e->sub = 2;
        }
        return;
    }
    if (e->state != ST_DOWN)
        return;
    if (e->sub == 2) {
        if (e->timer-- > 0)
            return;
        set_anim(e, SET_MAIN, e->fall_back ? A_GET_UP + 1 : A_GET_UP, 0);
        e->sub = 3;
        moan(e, SND_MOAN + 2);
    } else if (anim_step(e, NULL)) {
        enter_state(e, ST_CHASE);
    }
}
