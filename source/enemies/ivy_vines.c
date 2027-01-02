// re2ds - the vines on Ivy's body, and those on their own.
#include <nds.h>
#include <stdint.h>
#include <stdlib.h>
#include <string.h>

#include "ivy_vines.h"
#include "anim.h"
#include "draw.h"
#include "enemy.h"
#include "game.h"
#include "grab.h"
#include "ivy.h"
#include "kinds.h"
#include "load.h"
#include "move.h"
#include "pose.h"
#include "state.h"
#include "surface.h"
#include "voice.h"

IvyVine ivy_vines[MAX_VINES];

static uint8_t vines_burn;      // 0x800c77f0 bit 0x10: the first vine burns, the others follow

// Her init (0x80100158) makes four vines, three with variant bit 0x10: which of the eight
// places on her body (0x801055b8: her part, the side), by a random row (0x801055f8). One of
// them (rand & 3; with three there may be none) lashes on when she is down.
void ivy_vines_gone(int slot)
{
    for (int k = 0; k < MAX_VINES; k++)
        if (ivy_vines[k].body.active && ivy_vines[k].owner == slot)
            ivy_vines[k].body.active = 0;
}

static void vine_anim(IvyVine *v, int anim, int key, int blend)
{
    set_anim(&v->body, SET_GAIT, anim, key);
    v->blend = (uint8_t)blend;
}

void ivy_vines_make(const Enemy *e)
{
    static const uint8_t place[8][2] = { { 14, 2 }, { 15, 2 }, { 20, 1 }, { 21, 1 }, { 1, 2 }, { 5, 1 }, { 9, 2 }, { 10, 1 } };
    static const uint8_t rows[4][4] = { { 2, 3, 5, 6 }, { 0, 1, 4, 7 }, { 0, 3, 6, 7 }, { 1, 2, 6, 7 } };
    int slot = (int)(e - enemies), n = (e->flags & 0x10) ? 3 : 4, t = load_type(TYPE_VINE);
    if (t < 0 || types[t].model.header->num_anims < 7)
        return;
    int row = rnd() & 3, lasher = rnd() & 3;
    for (int k = 0, i = 0; k < n && i < MAX_VINES; i++) {
        IvyVine *v = &ivy_vines[i];
        if (v->body.active)
            continue;
        memset(v, 0, sizeof(*v));
        v->body.active = 1;
        v->body.type = (int8_t)t;
        v->body.floor_y = e->floor_y;
        v->owner = (uint8_t)slot;
        v->part = place[rows[row][k]][0];
        v->mask = place[rows[row][k]][1];
        v->num = (uint8_t)k;
        v->lasher = k == lasher;
        v->routine = 1;
        v->base = (int16_t)((rnd() & 0xFF) * 2);
        v->scale = 4096;
        vine_anim(v, 0, rnd() & 15, 0);
        k++;
    }
}

// ---- Ivy's own vines (0x801003c0, 0x80102268, 0x801022a4 of overlay 0x2f)
// What she tells them (obj+0x225): the mode + 1; 0x40: of routine 2 (she falls); 0x80: only
// the one with this number, otherwise those of these sides
void ivy_command(Enemy *e, int cmd, int mask)
{
    e->iv_cmd = (uint8_t)cmd;
    e->iv_mask = (uint8_t)mask;
}

// Her death by the weapon (routine 3, table 0x80105718)
void ivy_death_command(Enemy *e)
{
    switch (e->iv_weapon) {
    case 0x09: // 0x80103c80: the grenade tears those of one side off, or none
        ivy_command(e, 0x46, rnd() % 3);
        break;
    case 0x11: // 0x80104134: the rocket all
    case 0x13:
        ivy_command(e, 0x46, 3);
        break;
    case 0x0B: // 0x80103f18: the acid round burns them all; she is dark at once
        ivy_command(e, 0x45, 3);
        e->body_dark = 64;
        break;
    case 0x0E: // 0x80103fb0: the Spark Shot
        e->body_dark = 64;
        // fall through
    case 0x0A: // 0x80103dd4: flame round, flamethrower
    case 0x10:
        ivy_command(e, 7, 3);
        e->iv_wilt = 1;
        break;
    }
}

// 0x80104dfc, every tick after her own mode: Leon within 1500 for 90 ticks (nobody held), the
// vines of the side he is on lash, 15 ticks later the next ones may
void ivy_vines_choice(Enemy *e, const EnemyTarget *p, uint32_t d)
{
    if (p->dead)
        return;
    if (d >= 1500) {
        e->iv_pause = 90;
        return;
    }
    if (e->iv_pause) {
        e->iv_pause--;
        return;
    }
    int side = turn_delta(e, p->x, p->z, 0x100) < 0 ? 1 : 2;
    if (e->iv_side[side - 1] || grab.enemy >= 0)
        return;
    ivy_command(e, 4, side);
    e->iv_side[side - 1] = 15;
}

// 0x80101c60: where her part is, turned with her
static void vine_place(IvyVine *v)
{
    const Enemy *o = &enemies[v->owner];
    Enemy *b = &v->body;
    arm_bone(o, v->part, &b->x, &b->y, &b->z);
    b->roll = o->roll;
    b->dir = (int16_t)((o->dir + v->yaw * 8) & 32767);
    b->tilt = (int16_t)((v->bend * 8) & 32767);
    b->floor_y = o->floor_y;
}

// its parts bleed (0x801020bc, table 0x80102310)
static void vine_effect(IvyVine *v, int bone, int kind)
{
    static const struct { uint8_t id, sub; uint16_t size; } fx[4] = {
        { 0, 0x11, 0x1000 }, { 0, 0x11, 0x800 }, { 4, 0x0F, 0xC00 }, { 6, 0, 0x1000 } };
    int32_t x, y, z;
    if (!v->body.pose_valid)
        return;
    arm_bone(&v->body, bone, &x, &y, &z);
    game_enemy_effect(fx[kind].id, fx[kind].sub, x, y, z, fx[kind].size / 64, v->body.dir / 8);
}

static void vine_go(IvyVine *v, int routine, int mode)
{
    v->routine = (uint8_t)routine;
    v->mode = (uint8_t)mode;
    v->step = v->sub = 0;
}

static int vine_play(IvyVine *v)
{
    if (v->blend)
        v->blend--;
    return anim_step(&v->body, NULL);
}

// 0x80101f64 for hers: 5, or nothing when he cannot be hit now
static void vine_lash_hit(IvyVine *v, const EnemyTarget *p)
{
    if (!v->body.iv_hit && v->body.key >= 3 && v->body.key <= 14) // flag 0x20000
        v->body.iv_hit = (uint8_t)vine_hit(&v->body, p, 5);
}

// She is up (routine 1, table 0x80102268)
static void vine_live(IvyVine *v, const Enemy *o, const EnemyTarget *p)
{
    Enemy *b = &v->body;
    switch (v->mode) {
    case 0: case 1: case 2: // 0x80100488: hangs, each from another key
        if (!v->step) {
            v->step = 1;
            v->bend = 0;
            v->yaw = v->base;
            vine_anim(v, v->mode, v->num << (v->mode + 2), 7);
        }
        vine_play(v);
        break;
    case 3: // 0x8010050c: the lash
        if (v->step == 0) {
            v->count = (int16_t)(v->num * 2 + (rnd() & 3) + 1);
            v->step = 1;
        } else if (v->step == 1) {
            if (--v->count <= 0) { // out to its side, a little towards him
                vine_anim(v, 4, 0, 7);
                b->iv_hit = 0;
                v->aim = (int16_t)(o->dir / 8 + ((v->mask & 2) ? 0x400 : -0x400));
                int diff = ((angle_to(o, p->x, p->z) / 8 - v->aim + 0x800) & 0xFFF) - 0x800;
                v->aim += diff > 0x100 ? 0x100 : diff < -0x100 ? -0x100 : diff;
                v->step = 2;
            }
        }
        if (v->step == 2) {
            int back = b->key >= 15 && b->key <= 25; // flag 0x10000
            v->yaw = (int16_t)(v->aim - o->dir / 8);
            v->bend += ((v->mask & 1) != 0) == back ? 20 : -20;
            int done = vine_play(v);
            vine_lash_hit(v, p);
            if (done) {
                v->lasher &= 0x7F;
                vine_go(v, 1, 2);
            }
        } else {
            vine_play(v);
        }
        if (!p->can_grab)
            b->iv_hit = 1;
        break;
    case 4: // 0x80100864: she holds him: spread, then round him
        if (v->step == 0) {
            vine_anim(v, 5 + (rnd() & 1), rnd() & 7, 7);
            v->count = (int16_t)(angle_to(b, p->x, p->z) / 8);
            v->step = 1;
        }
        if (v->step == 1) {
            v->yaw = (int16_t)(v->count - o->dir / 8);
            v->bend -= (rnd() & 0x1F) | 0x100;
            if (v->bend < -0x3FF)
                v->step = 2;
        } else if (v->step == 2) {
            if (o->iv_mask) {
                vine_anim(v, 1, v->num * 8, 7);
                v->step = 3;
            }
        } else if (v->step == 3) {
            v->yaw = (int16_t)(v->count - o->dir / 8);
            v->bend += (rnd() & 0x1F) | 0x100;
            vine_play(v);
            if (v->bend >= 0)
                v->step = 4;
        }
        vine_play(v);
        break;
    case 5: // 0x80100a50: twitches
        if (!v->step) {
            v->step = 1;
            v->bend = 0;
            v->yaw = v->base;
            vine_anim(v, 5, rnd() & 7, 7);
        }
        if (vine_play(v))
            vine_go(v, 1, 2);
        break;
    case 6: // 0x80100af8: burnt or shot to pieces with her
        v->cut = 1;
        vine_play(v);
        v->lasher &= 0x7F;
        vine_go(v, 1, 2);
        break;
    default: // 7 (0x80100b54): laid on the ground, she is among the plants
        vine_play(v);
        v->bend = 0x400;
        break;
    }
    // 0x801003c0: her word
    int to = (o->iv_cmd & 0x7F) - 1;
    if (o->iv_cmd && v->routine == 1 && v->mode != to &&
        ((o->iv_cmd & 0x80) ? o->iv_mask == v->num : (o->iv_mask & v->mask) != 0)) {
        if (to & 0x40)
            vine_go(v, 2, to & 15);
        else
            vine_go(v, 1, to);
    }
}

// She is down, or it is off her (routine 2, table 0x801022a4)
static void vine_fallen(IvyVine *v, const Enemy *o, const EnemyTarget *p)
{
    Enemy *b = &v->body;
    int32_t x, y, z;
    switch (v->mode) {
    case 0: // 0x80100ed4: sinks with her to the floor
        if (v->step == 0) {
            v->aim = (rnd() & 1) ? 0x18 : -0x18;
            v->yaw = v->base;
            vine_anim(v, 1, v->num * 8, 15);
            v->count = 0;
            v->step = 1;
        }
        if (v->step == 1) {
            v->bend += v->aim;
            v->yaw += 0x18;
            if (abs(v->bend) > 0x3FF) {
                v->aim = v->aim > 0 ? 8 : -8;
                v->step = 2;
            }
        } else if (v->step == 2) {
            v->yaw -= 8;
            v->bend -= v->aim;
            arm_bone(b, 2, &x, &y, &z);
            if (o->floor_y <= y || ++v->count >= 128) // (the limit is this port's: once back up)
                v->step = 3;
        } else if (v->step == 3) {
            if (vine_play(v)) {
                vine_anim(v, 3, v->num, 15);
                v->step = 4;
            }
            break;
        } else if (v->step == 4) {
            if (vine_play(v)) {
                if (v->lasher == 1 && !v->cut) {
                    vine_go(v, 2, 2);
                    b->cooldown = 0;
                    v->lashes = 2;
                } else {
                    v->step = 5;
                }
            }
            break;
        }
        if (v->step < 3)
            vine_play(v);
        break;
    case 2: // 0x8010120c: the one that lashes on, twice at the most
        if (v->step == 0) { // 0x801012e4
            if (v->sub == 0) {
                v->count = (int16_t)((rnd() & 0x1F) + 30);
                v->sub = 1;
            }
            if (v->sub == 1) {
                if (--v->count == 0) {
                    vine_anim(v, 3, 60, 7);
                    v->sub = 2;
                }
            } else if (vine_play(v)) {
                v->sub = 0;
            }
            int64_t dx = p->x - b->x, dz = p->z - b->z;
            if (dx * dx + dz * dz < 1000 * 1000 && !b->cooldown) {
                v->step = 1;
                v->sub = 0;
            }
        } else if (v->step == 1) { // 0x80101404: swings up, hits, and down again
            if (v->sub == 0) {
                vine_anim(v, 4, 0, 7);
                b->iv_hit = v->swung = v->ended = 0;
                v->aim = v->bend;
                v->bend &= 0xFFF;
                v->sub = 1;
            }
            if (v->sub == 1) {
                int diff = 0x800 - v->bend;
                if (abs(diff) > 0x100) {
                    v->bend += diff < 1 ? -0x100 : 0x100;
                    v->swung++;
                }
                vine_play(v);
                vine_lash_hit(v, p);
                if (b->key >= 15 && b->key <= 25)
                    v->sub = 2;
            } else if (v->sub == 2) {
                if (!v->ended && vine_play(v))
                    v->ended = 1;
                if (v->swung) {
                    v->bend += v->aim < 1 ? 0x100 : -0x100;
                    v->swung--;
                } else {
                    vine_anim(v, 3, 60, 7);
                    v->bend = v->aim;
                    v->sub = 3;
                }
            } else {
                vine_play(v);
                if (v->blend)
                    break;
                v->lashes = b->iv_hit ? 0 : v->lashes - 1;
                if (v->lashes) {
                    v->step = v->sub = 0;
                    b->cooldown = 60;
                } else {
                    v->step = 2;
                }
            }
        }
        break;
    case 4: // 0x8010170c: burns, shrinks
        if (v->step == 0) {
            v->step = 1;
            v->scale = 4096;
            b->body_dark = 64;
            vine_effect(v, 0, 2);
            vine_anim(v, 5, rnd() & 7, 7);
        }
        if (v->step == 1 && (v->scale -= 32) < 0xA00) {
            v->scale = 0xA00;
            v->step = 2;
        }
        if (v->step == 1)
            vine_play(v);
        break;
    case 5: // 0x80101894: torn off (there each part flies for itself): 100 on, 200 up, 5 faster
            // down a tick, turning
        if (v->step == 0) {
            v->step = 1;
            for (int k = 0; k < 3; k++)
                vine_effect(v, k, 0);
            b->body_dark = 64;
            v->vx = (int16_t)((100 * cosLerp(o->dir)) >> 12);
            v->vz = (int16_t)-((100 * sinLerp(o->dir)) >> 12);
            v->vy = -200;
        }
        if (v->step == 1) {
            if (!game_blocked(b->x, b->z, b->x + v->vx, b->z + v->vz, b->floor_y)) {
                b->x += v->vx;
                b->z += v->vz;
            }
            b->y += v->vy;
            v->vy += 5;
            b->tilt = (int16_t)((b->tilt - 30 * 8) & 32767);
            if (v->vy > 0 && b->y >= b->floor_y - 60) {
                b->y = b->floor_y - 60;
                b->tilt = 0;
                v->step = 2;
            }
        }
        return; // on its own
    }
}

void ivy_vines_reset(void)
{
    memset(ivy_vines, 0, sizeof(ivy_vines));
    vines_burn = 0;
}

void ivy_vines_tick(const EnemyTarget *p)
{
    for (int k = 0; k < MAX_VINES; k++) {
        IvyVine *v = &ivy_vines[k];
        if (!v->body.active)
            continue;
        const Enemy *o = &enemies[v->owner];
        if (!present(o) || !is_ivy(o)) {
            v->body.active = 0;
            continue;
        }
        if (v->body.cooldown)
            v->body.cooldown--;
        if (v->routine == 1)
            vine_live(v, o, p);
        else
            vine_fallen(v, o, p);
        if (v->cut && o->iv_wilt && v->body.body_dark < 128)
            v->body.body_dark++; // 0x80102048
        if (!(v->routine == 2 && v->mode == 5))
            vine_place(v);
        update_pose(&v->body);
    }
}

// The room's vines (0x2f of routine 1 mode 9)
void room_vine_tick(Enemy *e, const EnemyTarget *p, uint32_t d)
{
    if (e->cooldown)
        e->cooldown--;
    switch (e->state) {
    case IV_SWAY:
        if ((e->flags & 0xFF) < 0x20) { // only the model for Ivy's own (ivy_vines): not drawn
            anim_step(e, NULL);
            break;
        }
        // the room's vines, mode 9 (0x80100c54): member 0x17 = 1 (the room script) or another
        // vine burning: routine 3 state 10 (0x0a03)
        if (e->trigger == 1 || vines_burn) {
            new_state(e, IV_BURN);
            break;
        }
        // step 0 (0x80100ce4): sways by anim 1 or 2
        // (from key rand & 15 at first); unless it is 0x2021, it lashes when Leon is within
        // 2000 and its pause (obj+0x222) is over
        if (e->sub == 0) {
            set_anim(e, SET_GAIT, 1 + (rnd() & 1), rnd() & 15);
            e->sub = 1;
        }
        if (e->sub == 1) {
            if (anim_step(e, NULL))
                set_anim(e, SET_GAIT, 1 + (rnd() & 1), 0);
            if ((e->flags & 0xFFFF) != 0x2021 && !e->cooldown && d < 2000) {
                set_anim(e, SET_GAIT, 4, 0);
                e->dir = 1024 * 8;
                e->iv_hit = 0;
                e->sub = 2;
            }
            break;
        }
        // step 1 (0x80100dd8): the lash, anim 4 turned to 0x400; once a swing it hits on the
        // keys flagged 0x20000 (3-14) for 1; then the pause is 30-45, turned to 0x800
        {
            int done = anim_step(e, NULL);
            if (!e->iv_hit && e->key >= 3 && e->key <= 14)
                e->iv_hit = (uint8_t)vine_hit(e, p, 1);
            if (done) {
                e->cooldown = 30 + (rnd() & 15);
                e->dir = 2048 * 8;
                e->sub = 0;
            }
        }
        break;
    case IV_BURN: // anim 5 or 6 (from key rand & 7) facing 0x800, sound 8 for the first one;
                  // every 12 ticks effect 5 sub 6 from parts 0-2 (table 0x80102310: 0x1000,
                  // from obj+0x176 2048 down 0x800); obj+0x176 falls 32 a tick from 4096 (its
                  // parts darken, 0x80102048 - not drawn here); below 0 it is gone (routine 7)
        if (e->sub == 0) {
            set_anim(e, SET_GAIT, 5 + (rnd() & 1), rnd() & 7);
            e->dir = 2048 * 8;
            e->timer = 1;
            e->timer2 = 4096;
            if (!vines_burn)
                sound_at(e, 8);
            vines_burn = 1;
            e->sub = 1;
        }
        anim_step(e, NULL);
        if (--e->timer == 0) {
            if (!e->pose_valid)
                update_pose(e);
            for (int b = 0; b < 3 && b < types[e->type].model.header->num_bones; b++) {
                int32_t x, y, z;
                arm_bone(e, b, &x, &y, &z);
                game_enemy_effect(5, 6, x, y, z, e->timer2 > 2048 ? 0x1000 / 64 : 0x800 / 64, e->dir / 8);
            }
            e->timer = 12;
        }
        e->timer2 -= 32;
        if (e->timer2 < 0)
            e->flags |= EF_OFF;
        break;
    }
}

// Ivy's vines, right after her
void ivy_vines_draw(int slot, int poly_id, int reserve_vertices, int reserve_polygons)
{
    const Enemy *o = &enemies[slot];
    for (int k = 0; k < MAX_VINES; k++) {
        IvyVine *v = &ivy_vines[k];
        const Enemy *b = &v->body;
        if (!b->active || v->owner != slot || !b->pose_valid)
            continue;
        const EnemyType *t = &types[b->type];
        while (GFX_BUSY)
            ;
        if (GFX_VERTEX_RAM_USAGE + t->vertices + reserve_vertices > VERTEX_LIMIT ||
            GFX_POLYGON_RAM_USAGE + t->polygons + reserve_polygons > POLYGON_LIMIT)
            break;
        if (b->body_dark)
            game_light_dim(31 - b->body_dark * 31 / 128);
        glPolyFmt(POLY_ALPHA(31) | cull_models | POLY_ID(poly_id) | light_body(o));
        glPushMatrix();
        glTranslatef32(b->x, b->y, b->z);
        if (b->roll)
            glRotateXi(b->roll);
        glRotateYi(b->dir);
        if (b->tilt)
            glRotateZi(b->tilt);
        if (v->scale != 4096)
            glScalef32(v->scale, v->scale, v->scale);
        for (int n = 0; n < t->model.header->num_bones; n++)
            if (t->model.bones[n].parent < 0)
                draw_bone(t, b, n);
        glPopMatrix(1);
    }
}
