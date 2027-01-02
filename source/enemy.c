// re2ds - enemies (see enemy.h): they come into the room, a tick of theirs, and they leave it. What
// each kind does is in enemies/, one file each.
#include <math.h>
#include <nds.h>
#include <stdint.h>
#include <string.h>

#include "enemy.h"
#include "assets.h"
#include "script.h"

#include "enemies/acid.h"
#include "enemies/anim.h"
#include "enemies/body.h"
#include "enemies/burning.h"
#include "enemies/bursts.h"
#include "enemies/crow.h"
#include "enemies/game.h"
#include "enemies/grab.h"
#include "enemies/ivy_vines.h"
#include "enemies/kinds.h"
#include "enemies/legs.h"
#include "enemies/licker.h"
#include "enemies/load.h"
#include "enemies/move.h"
#include "enemies/neck.h"
#include "enemies/partner.h"
#include "enemies/path.h"
#include "enemies/person.h"
#include "enemies/pieces.h"
#include "enemies/pose.h"
#include "enemies/scene_moves.h"
#include "enemies/shadow.h"
#include "enemies/spider.h"
#include "enemies/state.h"
#include "enemies/voice.h"
#include "enemies/zombie.h"
#include "enemies/zombie_hit.h"
#include "enemies/zombie_vomit.h"

#define ZONE_HP 13              // hits its upper body takes before an arm can come off (obj+0x152)

static const uint8_t hp_table_easy[16] = { 54, 28, 54, 54, 70, 40, 54, 100, 40, 54, 70, 54, 54, 70, 54, 40 };
#define HP_FEW_BONUS 15
#define HP_FEW_OBJECTS 4

// gait (set 0 animation) per zombie, picked at random (0x80100004)
static const uint8_t gaits[8] = { 0, 2, 0, 2, 0, 2, 2, 0 };

static uint8_t room_started;    // the room's first tick ran (motions applied, HP set)
static int objects;             // 0x800c77ef: the room's objects but the partner

void enemy_room_reset(void)
{
    for (int i = 0; i < MAX_TYPES; i++)
        if (types[i].type)
            free_type(&types[i]);
    memset(enemies, 0, sizeof(enemies));
    pieces_reset();
    bursts_reset();
    acid_reset();
    vomit_reset();
    legs_reset();
    shadows_reset();
    grab_reset();
    voices_reset();
    kinds_reset();
    enemy_last_error = 0; // the debug screen shows this room's
    room_started = 0;
}

void enemy_spawn(int slot, int type, int flags, int voice, int32_t x, int32_t y, int32_t z, int16_t dir_re2)
{
    enemy_spawn_calls++;
    if (slot == 0xFF)
        slot = PARTNER_SLOT;
    if (slot < 0 || slot >= MAX_ENEMIES) {
        enemy_last_error = 5;
        return;
    }
    if (enemies[slot].burning) // a new one in its slot: the old one's flames go
        for (int k = 0; k < 3; k++)
            game_enemy_effect_end(FIRE_FX + slot * 3 + k);
    int t = load_type(type);
    if (t < 0)
        return;
    Enemy *e = &enemies[slot];
    memset(e, 0, sizeof(*e));
    ivy_vines_gone(slot);
    legs[slot].on = 0;
    pieces[slot].on = 0;
    for (int k = 0; k < MAX_BURSTS; k++)
        if (bursts[k].slot == slot)
            bursts[k].on = 0;
    e->active = 1;
    e->type = t;
    e->x = x;
    e->y = y;
    e->z = z;
    e->dir = (dir_re2 * 8) & 32767;
    if (types[t].model.header->num_anims == 0) {
        e->active = 0;
        enemy_last_error = 4;
        return;
    }
    e->flags = flags & 0xFFFF;
    e->kill_flag = (flags >> 16) & 0xFFFF; // script.c: the set flag's array and bit
    shadows[slot].w = shadows[slot].h = shadows[slot].pool = 0;
    if (type != TYPE_GLAST) // the last form has its own only when it drops (0x80104990)
        init_shadow(e);
    e->voice = voice;
    if (voice && voice != voice_first) { // PS1: the room's first and a second voice kind
        if (!voice_first)
            voice_first = voice;
        else
            voice_second = voice;
    }
    e->gait = gaits[(rnd() >> (rnd() & 3)) & 7];
    e->hp = (easy() ? hp_table_easy : hp_table)[(rnd() >> (rnd() & 3)) & 15];
    e->hp_bonus = !easy() && type <= 0x1F; // zombies only (0x8010c494); the room script sets all
                                           // its enemies before the first tick
    if (type == 0x11) {    // fixed 250
        e->hp = 250;
        e->hp_bonus = 0;
    }
    e->stagger = (rnd() & 0xF) + 0x10;
    e->zone_upper = ZONE_HP;
    // a third of the zombies (and type 0x11, and status bit 0x80 of obj+0x10e)
    // are fast (obj+0x21a 0x8000, 0x80100674) and stagger less easily
    int r = rnd() >> (rnd() & 3);
    if (type <= 0x1F && (type == 0x11 || r % 3 == 0)) {
        e->fast = 1;
        e->stagger = (rnd() & 0xF) + 0x20;
    }
    if (type <= 0x1F && (e->flags & 0x80))
        e->fast = 1;
    e->sight_timer = slot & 7;
    e->routine = 1;
    chest_spawn(e);
    // 0x8005923c, 0x800596d8; Ada's (0x80059294) also when she comes along (0x400)
    int ada = type == TYPE_ADA || type == TYPE_ADA2;
    if (ada || type == 0x42 || type == 0x47 || type == 0x49 || type == TYPE_MARVIN)
        e->armed = (flags & (ada ? 0xC00 : 0x800)) != 0;
    e->person_new = ada || is_girl(e);
    if (type == TYPE_MARVIN)
        e->zombified = TURN_START;

    kind_of(e)->spawn(e);
}

// Members the room scripts read (FUN_8005202c lists all): 0 = object flags,
// bit 0 set while the enemy exists (rooms 20F0, 4070, 6160, 7000 test it);
// 7 = flags (obj+0x10e).
// 2 / 3 = routine and state (obj+4 / 5), 0x0B-0x0D position, 0x0F facing,
// 0x14 / 0x15 destination, 0x17 the script's signal (obj+0x1d4: the
// alligator surfaces), 0x1A target object (routine 8).
int enemy_member_get(int slot, int member, int *value)
{
    if (slot < 0 || slot >= MAX_ENEMIES)
        return 0;
    const Enemy *e = &enemies[slot];
    if (member == 0) {
        *value = e->active | (e->script_flags & ~1);
        return 1;
    }
    if (!e->active)
        return 0;
    switch (member) {
    case 1: *value = e->script_flags_hi; return 1;
    case 2: *value = e->routine; return 1;
    case 3:
        *value = e->routine != 1 ? e->mode : !is_zombie(e) ? e->state
               : e->state == ST_RATTLE ? 10 : e->state == ST_HANG ? 15
               : e->state == ST_KNOCKED ? 9 : e->state;
        return 1;
    case 5:
        if (!is_crow(e))
            return 0;
        *value = e->sub2;
        return 1;
    case 9: *value = e->zone; return 1;
    case 0x2A: // the arms only (101: the zombie Kendo's shot takes one off)
        if (!is_zombie(e))
            return 0;
        *value = e->lost_arms;
        return 1;
    case 7: *value = e->flags; return 1;
    case 0x17: *value = e->trigger; return 1;
    case 0x18: case 0x19: case 0x1a: *value = e->answer[member - 0x18]; return 1;
    case 0x0B: *value = e->x; return 1;
    case 0x0C: *value = e->y; return 1;
    case 0x0D: *value = e->z; return 1;
    case 0x0F: *value = e->dir / 8; return 1;
    case 0x11: *value = e->y > 0 ? 0 : (900 - e->y) / 1800; return 1; // the floor: follows the height here: nothing to set
    }
    return 0;
}

// Another type for a character (obj+8): the model stays, so its kind is relabelled
static void change_type(Enemy *e, int type)
{
    EnemyType *t = &types[e->type];
    if (type > 0 && type <= 0x1F && is_person(e) && t->model.header->num_anims == 56) // the zombies' 3 sets
        t->type = type, t->kind = enemy_kind_of(type);
}

void enemy_member_set(int slot, int member, int value)
{
    if (slot < 0 || slot >= MAX_ENEMIES || !enemies[slot].active)
        return;
    Enemy *e = &enemies[slot];
    switch (member) {
    case 0: e->script_flags = (uint16_t)value; break;
    case 1: e->script_flags_hi = (uint16_t)value; break;
    case 2:
        e->routine = value;
        if (!value && is_zombie(e))
            zombie_start(e);
        break;
    case 6: change_type(e, value); break;
    case 3: // the state / mode starts once both are written (scripts set 2 first)
        if (e->routine == 8) {
            e->mode = value;
            start_script_mode(e);
        } else if (e->routine == 1 && is_dog(e)) {
            if (value < 16) {
                new_state(e, value);
                e->airborne = e->dg_stage = 0;
            }
        } else if (e->routine == 1 && is_zombie(e) && value >= 13 && value <= 15) { // numbered apart here
            if (value == 13)
                zombie_renew(e);
            else
                enter_state(e, value == 14 ? ST_VOMIT : ST_HANG);
        } else if (e->routine == 1 && value != e->state) {
            enter_state(e, value);
        }
        break;
    case 4: // the sub state (obj+6): only state 8's is taken over (Kendo's room)
        if (is_dog(e)) {
            e->sub = value;
        } else if (e->routine == 1 && e->state == ST_EAT && value == EAT_RISE) {
            e->sub = EAT_RISE;
            set_anim(e, SET_MAIN, A_SCRIPT_EAT, 0);
        }
        break;
    case 5: // obj+7: room 21A sends its dogs through the fence, 109 makes its crows listen (CROW_HELD)
        if (is_dog(e) || is_crow(e))
            e->sub2 = value;
        break;
    case 7: e->flags = value; break;
    case 9: e->zone = (uint8_t)value; break;
    case 0x0B: e->x = (int16_t)value; break;
    case 0x0C: e->y = (int16_t)value; break;
    case 0x0D: e->z = (int16_t)value; break;
    case 0x0F: e->dir = ((int16_t)value * 8) & 32767; break;
    case 0x14: e->dest_x = value; break;
    case 0x15: e->dest_z = value; break;
    case 0x17: e->trigger = value; break;
    case 0x1D: // obj+0x146: 10B's licker falls past the second camera at 100 at once
        if (is_licker(e))
            e->vspeed = value;
        break;
    case 0x2A:
        if (is_zombie(e))
            e->lost_arms = value & (ARM_9 | ARM_12);
        break;
    case 0x18: e->answer[0] = (uint16_t)value; break;
    case 0x1A: // room 202's scenes keep a wait of their own in it
        e->target = value;
        e->answer[2] = (uint16_t)value;
        break;
    }
}

// The room's start (FUN_80046e3c, after its scripts set the objects): an
// object with a motion from sce_em_set runs it like plc_motion - mode = high
// byte - 1 (0 the room's animation set, 1-3 its own), animation = low byte,
// flags = the control word (Marvin in 202: 0x0105, 0x14 - room animation 5,
// looping at half speed: he lies there from the start).
void enemy_room_start(void)
{
    room_started = 1;
    objects = 0;
    for (int i = 0; i < MAX_ENEMIES; i++) {
        Enemy *e = &enemies[i];
        if (!e->active)
            continue;
        objects += i != PARTNER_SLOT;
        if (e->motion >> 8) {
            const uint8_t ins[4] = { 0x3F /* plc_motion */, (e->motion >> 8) - 1, e->motion & 0xFF,
                                     e->motion_ctr & 0xFF };
            enemy_plc(i, ins);
        }
    }
}

// Clothes (zombie init 0x80100674, FUN_800169f4 retargets every face of a
// mesh to another texture page and its palette). The textures of types 0x12
// and 0x1f hold four 128-pixel pages: 0 heads and hands, 1-3 whole bodies.
// Type 0x1f: the body (all bones but 8, 11, 14) takes page model & 0x3f (the
// sce_em_set byte, obj+0x1cf), or, when that is 0, a random one of 1-3 -
// e.g. 1 a light shirt, 2 a jacket, 3 a police uniform. Type 0x12: half of
// them get the second head (8 -> page 2), half the third body (page 3, with
// the hands 11 / 14 on page 2).
#define BODY_BONES 0x36FF       // 0-7, 9, 10, 12, 13
void enemy_set_skin(int slot, int model)
{
    if (slot == 0xFF)
        slot = PARTNER_SLOT;
    if (slot < 0 || slot >= MAX_ENEMIES || !enemies[slot].active)
        return;
    Enemy *e = &enemies[slot];
    memset(e->bone_page, 0, sizeof(e->bone_page));
    e->skin = (uint8_t)model;
    int type = types[e->type].type, page = 0;
    if (type == 0x1F) {
        if (!(model & 0xC0))
            page = (rnd() + (rnd() << (rnd() & 3))) % 3 + 1;
        if (model & 0x3F)
            page = model & 0x3F;
        for (int b = 0; b < 16 && page; b++)
            if (BODY_BONES >> b & 1)
                e->bone_page[b] = page + 1;
    } else if (type == 0x12) {
        if (rnd() & 1)
            e->bone_page[8] = 2 + 1;
        if (!(rnd() & 1)) {
            for (int b = 0; b < 16; b++)
                if (BODY_BONES >> b & 1)
                    e->bone_page[b] = 3 + 1;
            e->bone_page[11] = e->bone_page[14] = 2 + 1;
        }
    }
}

void enemy_set_motion(int slot, int motion, int ctr)
{
    if (slot == 0xFF)
        slot = PARTNER_SLOT;
    if (slot >= 0 && slot < MAX_ENEMIES && enemies[slot].active) {
        enemies[slot].motion = motion;
        enemies[slot].motion_ctr = ctr;
    }
}

void enemy_tick(const EnemyTarget *p)
{
    leon_x = p->x;
    leon_z = p->z;
    leon_now = *p;
    walked = 0;
    pieces_tick();
    bursts_tick();
    for (int i = 0; i < MAX_ENEMIES; i++)
        if (legs[i].on && legs[i].step)
            legs_tick(&enemies[i], &legs[i]);
    kinds_begin(p);
    acid_tick(p);
    vomit_tick(p);
    if (!room_started) // host tests without enemy_room_start
        enemy_room_start();
    for (int i = 0; i < MAX_ENEMIES; i++)
        if (enemies[i].active && enemies[i].hp_bonus) {
            if (objects < HP_FEW_OBJECTS)
                enemies[i].hp += HP_FEW_BONUS;
            enemies[i].hp_bonus = 0;
        }
    for (int i = 0; i < MAX_ENEMIES; i++) {
        Enemy *e = &enemies[i];
        if (!present(e) || !anim_model(e)->anims[e->anim].count)
            continue;
        if (e->hit_lock)
            e->hit_lock--;
        if (e->person_new) { // 0x80058f64: status 0x400 brings Ada or Sherry along, without it she is the scene's
            e->person_new = 0;
            flag_set(FOLLOW_FLAG_ARRAY, FOLLOW_FLAG, (e->flags & 0x400) != 0);
        }
        if (shadows[i].pool) {
            shadows[i].pool--;
            shadows[i].w += kind_of(e)->blood_w ? kind_of(e)->blood_w : POOL_GROWTH;
            shadows[i].h += kind_of(e)->blood_h ? kind_of(e)->blood_h : POOL_GROWTH;
            if (is_licker(e) && shadows[i].pool > LICK_POOL - 16) { // to blood in 15 ticks (0x80100d0c)
                shadows[i].rgb[0] -= 7;
                shadows[i].rgb[1] += 4;
                shadows[i].rgb[2] += 4;
            }
        }
        if (e->kill_flag && e->hp < 0) { // killed: it stays dead (scd_op_44 skips it)
            flag_set(e->kill_flag >> 8, e->kill_flag & 0xFF, 1);
            e->kill_flag = 0;
        }
        const EnemyKind *kind = kind_of(e);
        float fdx = (float)(p->x - e->x), fdz = (float)(p->z - e->z);
        uint32_t d = (uint32_t)sqrtf(fdx * fdx + fdz * fdz);
        if (e->moan_pause)
            e->moan_pause--;
        if (e->sight_timer-- == 0) {
            e->sight_timer = 7;
            e->sees = !game_sight_blocked(e->x, e->y + EYE_ENEMY, e->z, p->x, p->y + EYE_PLAYER, p->z);
            if (e->following)
                update_goal_at(e, e->follow_x, e->follow_z);
            else
                update_goal(e, p);
        }
        if (e->push > 0) // thrown back / heavy recoil (0x80109550, 0x80105b00)
            push_tick(e, i);
        if (e->bleed) {
            if (!(e->bleed & 1))
                game_blood(0, e->x, e->y - 1800 - (rnd() & 0x1FF), e->z, e->push_dir + (rnd() & 0xFFF) - 0x800,
                           10 + (rnd() & 15), e->y);
            e->bleed--;
        }
        enemy_neck_tick(e);
        if (types[e->type].turns)
            marvin_turns(e);
        if (e->state == ST_DEAD) {
            shadow_dies(e, i);
            if (e->body_step && e->body_step != BODY_STILL && is_zombie(e))
                body_tick(e);
            if (is_spider(e))
                spider_dead(e, i);
            // status 0x80 (burnt): its colours go down 1 of 128 every 4 frames until the
            // chest's is 0x10 (0x8010a74c)
            if ((e->burning == 1 || (e->flags & 0x80)) && is_zombie(e) && e->body_dark < (e->charred ? 0x30 : 0x70) &&
                !(++e->burn_tick & 3))
                e->body_dark++;
            continue;
        }
        if (e->plc.active) {
            plc_step(e, i);
            continue;
        }
        if (e->victim) { // falls, then stays down
            const ModelAnim *a = &anim_model(e)->anims[e->anim];
            if (e->key + 1 < a->count)
                e->key++;
            // the blood of Leon's death in the same animation (FUN_8010b3a4):
            // spurts rising from the neck, then on the floor (Kendo, 101)
            if (e->key >= 41 && e->key <= 98 && !(e->key & 1))
                game_blood(1, e->x, e->y - 2200 + (e->key - 41) * 30, e->z, rnd() << 7, 15 + (rnd() & 7), e->y);
            else if (e->key >= 100 && e->key < 105)
                game_blood(0, e->x, e->y - 300, e->z, rnd() << 7, 8, e->y);
            continue;
        }
        if (e->routine == 8 && !is_person(e))
            script_mode(e, i);
        else
            kind->tick(e, i, p, d);
    }
    if (grab.enemy >= 0) {
        const Enemy *h = &enemies[grab.enemy];
        if (is_zombie(h) ? grab.step >= 4 || (h->state == ST_GRAB && present(h) && h->routine == 1) : h->state == ST_GRAB)
            grab_player(h);
        else if (is_zombie(h) || !present(h)) // reset or taken by the room script while it held him
            grab_lost(grab.enemy);
    }
    for (int i = 0; i < MAX_ENEMIES; i++)
        if (present(&enemies[i])) {
            update_pose(&enemies[i]);
            if (is_crow(&enemies[i]) && crow_hops(&enemies[i]))
                crow_foot(&enemies[i], 1);
        }
    ivy_vines_tick(p); // on her parts, so after her pose
    if (!p->held && !flag_get(2, 7))
        for (int i = 0; i < MAX_ENEMIES; i++)
            if (present(&enemies[i]) && !enemies[i].plc.active)
                push_out(&enemies[i], p);
    for (int i = 0; i < MAX_ENEMIES; i++) // whoever took no step is put out of the others all the same
        if (present(&enemies[i]) && !enemies[i].plc.active && !(walked >> i & 1))
            stand_aside(&enemies[i], i);
    for (int i = 0; i < MAX_ENEMIES; i++) {
        Enemy *e = &enemies[i];
        if (e->melt_ticks && present(e))
            melt_tick(e);
        if (!e->burning)
            continue;
        if (present(e)) {
            burn_flames(e, 0);
        } else { // gone (the room script): its flames too
            for (int k = 0; k < 3; k++)
                game_enemy_effect_end(FIRE_FX + i * 3 + k);
            e->burning = 0;
        }
    }
}
