// re2ds - Ivy, the plants.
//
// Ivy (type 0x2e; the purple one 0x39 is the same but for its colours and its acid's; overlay
// 0x80100000, docs/enemy-others.md section 11). It wakes when Leon is within 10000 and walks at
// him turning 6 a tick. It has two fronts, each with 13 animations of its own (iv_half): with
// Leon at its back it leans over instead of turning round. It swipes (15), spits acid (20, the
// effect's hit), holds Leon over its mouth (20 twice) and bites the head off one without health.
// The vines on it are separate objects (type 0x2f) it makes itself: ivy_vines below, 5 a lash.
// The room's own 0x2f objects are room_vine_tick's.
#include <math.h>
#include <nds.h>
#include <stdint.h>
#include <stdlib.h>

#include "ivy.h"
#include "acid.h"
#include "anim.h"
#include "assets.h"
#include "body.h"
#include "bursts.h"
#include "enemy.h"
#include "game.h"
#include "grab.h"
#include "ivy_vines.h"
#include "kinds.h"
#include "legs.h"
#include "move.h"
#include "partner.h"
#include "path.h"
#include "pose.h"
#include "script.h"
#include "state.h"
#include "surface.h"
#include "victim.h"
#include "voice.h"

// further down
// The swipe's hit (0x80104c18): one of four parts of her arms near him
static int ivy_swipe_hit(Enemy *e, const EnemyTarget *p);

static uint8_t ivy_spared;        // an Ivy's blow left Leon with 0 HP (0x800c77f0 & 0x20)

static void ivy_anim(Enemy *e, int n) { set_anim(e, SET_GAIT, e->iv_half * 13 + n, 0); }

static void ivy_spawn(Enemy *e)
{
    // HP 0x80105568 (easy 0x80105588) + rand & 3, 50 less (easy 20) after flag 4:0xa4
    static const uint8_t hp[2][16] = {
        { 107, 100, 107, 129, 107, 100, 129, 100, 129, 100, 99, 129, 79, 100, 99, 129 },
        { 99, 79, 99, 89, 109, 79, 89, 109, 109, 69, 109, 79, 69, 69, 69, 79 },
    };
    e->floor_y = e->y;
    if (is_vine(e)) {
        e->hp = (e->flags & 0xFF) == 0x21 ? 32767 : 1; // 0x2021 cannot be cut (0x8010012c)
        e->hidden = (e->flags & 0xFF) == 0; // variant 0 only brings the model (0x80102154)
        // 0x8010012c: the room's (variant 0x20 on) hang turned up 0x400 (obj+0x74); all but
        // 0x2021 face 0x800
        if ((e->flags & 0xFF) >= 0x20)
            e->roll = 0x400 * 8;
        if ((e->flags & 0xFF) >= 0x20 && (e->flags & 0xFFFF) != 0x2021)
            e->dir = 2048 * 8;
        set_anim(e, SET_GAIT, 0, rnd() & 15);
        new_state(e, IV_SWAY);
        return;
    }
    e->hp = hp[easy()][rnd() & 15] + (rnd() & 3);
    if (flag_get(4, 0xa4))
        e->hp -= easy() ? 20 : 50;
    e->iv_half_hp = e->hp / 2;
    e->iv_body = 800;
    ivy_anim(e, 0);
    // 0x80105638 by the variant's low digit: 1 walks at once, 7 is planted, the others wait
    new_state(e, (e->flags & 15) == 1 ? IV_WALK : IV_WAIT);
    if ((e->flags & EF_VARIANT) == 7) {
        ivy_anim(e, 12);
        new_state(e, IV_PLANTED);
    }
    e->iv_pause = 90;
    ivy_vines_make(e);
}

static int vine_hit_her(Enemy *e, const EnemyTarget *p, int damage) // Leon not: the partner (0x80101f64)
{
    EnemyTarget her;
    return !p->partner && partner_target(&her) ? vine_hit(e, &her, damage) : 0;
}

int vine_hit(Enemy *e, const EnemyTarget *p, int damage)
{
    if (!p->can_grab || p->dead || level_bit(p->y) != level_bit(e->y))
        return vine_hit_her(e, p, damage);
    if (!e->pose_valid)
        update_pose(e);
    for (int b = 1; b <= 2 && b < types[e->type].model.header->num_bones; b++) {
        int32_t x, y, z;
        arm_bone(e, b, &x, &y, &z);
        int64_t dx = p->x - x, dz = p->z - z;
        if (dx * dx + dz * dz >= 700 * 700)
            continue;
        int behind = ((p->dir - e->dir + 8192) & 32767) < 16384;
        if (p->partner) {
            partner_hit(damage, 1, behind); // staggers on the spot (0x80101fdc)
        } else {
            game_player_damage_spare(damage); // 0x80101e80: never kills
            game_player_hurt(behind ? 2 : 1);
        }
        sound_at(e, 0);
        return 1;
    }
    return vine_hit_her(e, p, damage);
}

// ---- Ivy herself. She has two fronts: obj+0x231 says which one is hers now (moves 13-25 are
// the mirror images of 0-12, their root motion runs backwards). Leon at her back makes her swap
// them (mode 2) instead of turning round: turning she does only 6 a tick.
static int16_t ivy_face(const Enemy *e) { return (int16_t)((e->dir + e->iv_half * 16384) & 32767); }

static int iv_clamp(int v, int by) { return v > by ? by : v < -by ? -by : v; }

// how far (x, z) seen from (ox, oz) is off the facing + extra (RE2 units); DS units, signed
static int ivy_off(const Enemy *e, int32_t ox, int32_t oz, int32_t x, int32_t z, int extra)
{
    return ((angle_between(ox, oz, x, z) - ivy_face(e) - extra * 8 + 3 * 16384) & 32767) - 16384;
}

// the neck's turn in the move itself (part 9's obj part +0x6a), RE2 units
static int ivy_neck_anim(const Enemy *e)
{
    const Model *m = &types[e->type].model;
    const ModelAnim *a = &m->anims[e->anim];
    if (!a->count || m->header->num_bones <= IV_NECK_BONE)
        return 0;
    int y = model_frame_rot(m, ANIM_FRAME(m->anim_pool[a->first + e->key]))[IV_NECK_BONE * 3 + 1];
    return (((y & 32767) ^ 16384) - 16384) / 8;
}

// Her head follows Leon (0x80017738, part 9: up to 512 to a side, 12 a tick), or turns back
// (obj+0x1c0 & 2)
static void ivy_neck(Enemy *e, const EnemyTarget *p, int follow)
{
    int want = 0;
    if (follow) {
        want = ivy_off(e, e->x, e->z, p->x, p->z, ivy_neck_anim(e)) / 8;
        want = iv_clamp(want, 512);
    }
    e->iv_neck = (int16_t)(e->iv_neck + iv_clamp(want - e->iv_neck, 12));
}

// Her steps. What the walls and the others hold up is her body, 800 before her (obj+0x94); in the
// swipe and the turn (sway) it stays where it is while the root sways about it.
static void ivy_step(Enemy *e, int i, int32_t dist, int sway)
{
    int32_t c = cosLerp(e->dir), s = sinLerp(e->dir);
    int32_t mx = (dist * c) >> 12, mz = -((dist * s) >> 12);
    if (sway) {
        e->x += mx;
        e->z += mz;
        e->iv_body = (int16_t)(e->iv_body - dist);
        return;
    }
    int32_t x = e->x + ((e->iv_body * c) >> 12), z = e->z - ((e->iv_body * s) >> 12);
    if (!game_blocked(x, z, x + mx, z, e->floor_y) && !crowded(i, e->x + mx, e->z)) {
        e->x += mx;
        x += mx;
    }
    if (!game_blocked(x, z, x, z + mz, e->floor_y) && !crowded(i, e->x, e->z + mz))
        e->z += mz;
}

static void ivy_stand(Enemy *e) { e->iv_body = e->iv_half ? -800 : 800; }

// an effect from one of her parts (0x80104f3c, table 0x8010578c)
// towards Leon
static void ivy_effect(Enemy *e, int part, int kind)
{
    static const struct { uint8_t id, sub; uint16_t size; } fx[11] = {
        { 0, 0x11, 0x1800 }, { 0, 0x11, 0x1000 }, { 5, 4, 0x1000 }, { 5, 1, 0x1000 },
        { 0, 0x1D, 0x1000 }, { 0, 0x05, 0x800 }, { 0, 0x1D, 0x1800 }, { 4, 0x0F, 0xC00 },
        { 4, 0x0F, 0x1400 }, { 6, 0, 0x1000 }, { 4, 0x0C, 0x1800 } };
    int32_t x, y, z;
    if (!e->pose_valid)
        update_pose(e);
    arm_bone(e, part, &x, &y, &z);
    game_enemy_effect(fx[kind].id, fx[kind].sub, x, y, z, fx[kind].size / 64, angle_to(e, leon_x, leon_z) / 8);
}

static const uint8_t ivy_fx_part[16] = { 0, 1, 9, 14, 5, 10, 20, 17, 2, 21, 10, 0, 7, 15, 3, 9 }; // 0x80105608
static void ivy_effects(Enemy *e, int kind, int n) // 0x80103654: n neighbours of the table
{
    int first = rnd() & 7;
    for (int k = 0; k < n; k++)
        ivy_effect(e, ivy_fx_part[(first + k) & 15], kind);
}

static void ivy_holes(Enemy *e, int n) // 0x80103798, 0x80103fb0: any parts of it (the Spark Shot)
{
    while (n--)
        ivy_effect(e, ivy_fx_part[rnd() & 15], 10);
}

static void ivy_torn(Enemy *e, int first, int end) // 0x80103ae0: these limbs burst, dark green
{
    for (int k = first; k < end; k++)
        burst_part(e, k, -150, 10, 300, -100, 4096, 0x104010);
}

// Her petals (parts 11-13) opened by iv_swell, 0x100 at most (0x80104d20, in update_pose);
// 0x8010493c opens or closes them by iv_petal_by a tick. 1 when they get there
static void ivy_petals(Enemy *e, int to, int by)
{
    e->iv_petal = (uint8_t)to;
    e->iv_petal_by = (uint8_t)by;
    e->iv_petal_done = 0;
}

static void ivy_petals_tick(Enemy *e)
{
    if (!e->iv_petal || e->iv_petal_done)
        return;
    e->iv_open = 1;
    if (e->iv_petal == 1) {
        e->iv_swell += e->iv_petal_by;
        if (e->iv_swell >= 0x100) {
            e->iv_swell = 0x100;
            e->iv_petal_done = 1;
        }
    } else if ((e->iv_swell -= e->iv_petal_by) <= 0) {
        e->iv_swell = 0;
        e->iv_open = 0;
        e->iv_petal_done = 1;
    }
}

void ivy_petal_pose(Enemy *e) // over the move's own turns
{
    int v = e->iv_swell * 8;
    e->pose_rot[IV_NECK_BONE][1] = (int16_t)((e->pose_rot[IV_NECK_BONE][1] + e->iv_neck * 8) & 32767);
    e->iv_neck_shown = e->iv_neck;
    if (!e->iv_open)
        return;
    e->pose_rot[11][2] = (int16_t)(-v & 32767);
    e->pose_rot[12][1] = (int16_t)v;
    e->pose_rot[12][2] = (int16_t)(2 * v);
    e->pose_rot[13][1] = (int16_t)(-v & 32767);
    e->pose_rot[13][2] = (int16_t)(2 * v);
}

// Half her health gone: the petals open for good first (mode 7, 0x80104dac)
static int ivy_opens(Enemy *e)
{
    if (e->hp > e->iv_half_hp || e->hp < 0 || e->iv_open)
        return 0;
    new_state(e, IV_OPEN);
    return 1;
}

static void ivy_spit(Enemy *e)
{
    int32_t x, y, z;
    if (!e->pose_valid)
        update_pose(e);
    arm_bone(e, IV_MOUTH_BONE, &x, &y, &z);
    // obj+0x224 = obj+0x23e, + 8 (palette row 1) for type 0x39: sub 0 (150 on, 80 up), sub 1
    // (75, 0). It flies like the spiders' (acid_tick: 20 within 800, and it poisons)
    acid_throw(e, e->iv_sub | (types[e->type].type == TYPE_IVY2 ? 1 << 3 : 0),
               (ivy_face(e) / 8 + ivy_neck_anim(e)) & 4095, x, y, z, e->floor_y);
    sound_at(e, 3);
}

static const uint8_t ivy_waits[4] = { 15, 30, 60, 45 }; // 0x80105670

// The choice (0x80100c7c, 0x80100d94), every tick of modes 1 and 3
static void ivy_choice(Enemy *e, int i, const EnemyTarget *p, uint32_t d)
{
    if (d < 3000 && !e->iv_turned && abs(ivy_off(e, e->x, e->z, p->x, p->z, 0x800)) < 0x200 * 8)
        new_state(e, IV_TURN); // at her back
    if (p->dead) {
        new_state(e, IV_WAIT);
        return;
    }
    if (grab.enemy >= 0) { // somebody holds him (0x800c77f0 & 0x80)
        e->cooldown = 30;
        e->iv_bite_wait = 30;
        return;
    }
    int swiping = 0, other = 1; // is there a second one that may finish him?
    for (int k = 0; k < MAX_ENEMIES; k++)
        if (k != i && present(&enemies[k]) && is_ivy(&enemies[k])) {
            swiping |= enemies[k].iv_swiping;
            if (enemies[k].state < ST_DYING && !enemies[k].iv_half)
                other = 0;
        }
    if (ivy_spared && !e->iv_half) { // his last hit left him 0 HP: she takes his head
        if (d <= 2700 && !game_player_hp() && p->can_grab &&
            abs(ivy_off(e, e->x, e->z, p->x, p->z, 0)) < 0x100 * 8)
            new_state(e, IV_KILL);
        return;
    }
    if (ivy_spared && !other)
        return;
    if (!e->iv_bite_wait && p->can_grab) { // her head (part 11) within 1500, facing him
        int32_t x, y, z;
        if (!e->pose_valid)
            update_pose(e);
        arm_bone(e, IV_MOUTH_BONE, &x, &y, &z);
        int64_t dx = p->x - x, dz = p->z - z;
        int off = ivy_off(e, x, z, p->x, p->z, e->iv_neck), a = ivy_neck_anim(e) & 4095;
        if (dx * dx + dz * dz < 1501 * 1501 && abs(off) < 0x200 * 8 && (0x800 - a) * (off > 0 ? 1 : off < 0 ? -1 : 0) >= 0) {
            new_state(e, IV_GRAB);
            return;
        }
    }
    if (abs(ivy_off(e, e->x, e->z, p->x, p->z, ivy_neck_anim(e))) >= 0x100 * 8)
        return;
    if (d <= 4000) { // never at a running Leon
        if (!e->cooldown && !swiping && p->can_grab && !(p->noise & NOISE_RUN))
            new_state(e, IV_SWIPE);
    } else if (d <= 9000 && !e->iv_spit_wait) {
        e->iv_sub = 0;
        new_state(e, IV_SPIT);
    }
}

static int ivy_swipe_her(Enemy *e, const EnemyTarget *p) // Leon not: the partner
{
    EnemyTarget her;
    return !p->partner && partner_target(&her) ? ivy_swipe_hit(e, &her) : 0;
}

static int ivy_swipe_hit(Enemy *e, const EnemyTarget *p)
{
    static const struct { uint8_t part; int16_t r; } at[4] = { { 21, 1000 }, { 23, 800 }, { 15, 1000 }, { 17, 800 } };
    if (!p->can_grab || p->dead || level_bit(p->y) != level_bit(e->y))
        return ivy_swipe_her(e, p);
    for (int k = 0; k < 4; k++) {
        int32_t x, y, z;
        arm_bone(e, at[k].part, &x, &y, &z);
        int64_t dx = p->x - x, dz = p->z - z;
        if (dx * dx + dz * dz >= (int64_t)at[k].r * at[k].r)
            continue;
        int r = p->partner ? partner_hit(IV_SWIPE_DAMAGE, 0, 2 + (((p->dir - ivy_face(e) + 8192) & 32767) < 16384)) :
                             game_player_damage(IV_SWIPE_DAMAGE);
        if (p->partner) {
            ; // thrown, or dead
        } else if (r == 2) {
            game_player_killed();
        } else {
            if (r == 1)
                ivy_spared = 1;
            game_player_hurt(((p->dir - ivy_face(e) + 8192) & 32767) < 16384 ? 2 : 1);
        }
        sound_at(e, 1);
        return 1;
    }
    return ivy_swipe_her(e, p);
}

static void ivy_swipe_over(Enemy *e) // 0x80101830
{
    e->cooldown = ivy_waits[rnd() & 3];
    e->iv_spit_wait = ivy_waits[rnd() & 3] + 30;
    e->iv_bite_wait = e->iv_hit ? 15 : 0;
    ivy_stand(e);
    new_state(e, IV_WALK);
    ivy_opens(e);
}

// Leon in her hold: off along where her head points (0x80105258)
static void ivy_hold_place(const Enemy *e, int32_t off)
{
    int dir = (ivy_face(e) + (ivy_neck_anim(e) + e->iv_neck) * 8) & 32767;
    grab.ax = e->x + ((off * cosLerp(dir)) >> 12);
    grab.az = e->z - ((off * sinLerp(dir)) >> 12);
}

static void ivy_player(Enemy *e, int n) // his move n there, at its key iv_prey
{
    const EnemyType *t = &types[e->type];
    int anim = (t->num_sets > IV_SET_PLAYER ? t->set_start[IV_SET_PLAYER] : 0) + n;
    if (anim < t->model.header->num_anims && t->model.anims[anim].count)
        game_player_pose(&t->model, anim, e->iv_prey % t->model.anims[anim].count, grab.ax, grab.az, grab.dir);
}

static void ivy_let_go(Enemy *e)
{
    e->sub = 5;
    e->iv_prey = 0;
    ivy_anim(e, 11);
}

// Mode 10 (0x801029ac, 0x80102b50, 0x80102ea0) and Leon's routine 5 (0x80104218, 0x80104348,
// 0x801044c4)
static void ivy_grab_tick(Enemy *e, int i, const EnemyTarget *p)
{
    if (e->sub == 0) { // anims 8, his 0: drawn to 1471 in 7 ticks
        float dx = (float)(p->x - e->x), dz = (float)(p->z - e->z);
        grab.enemy = i;
        grab.step = 1;
        grab.crawler = 0;
        grab.dir = p->dir;
        grab.struggle = 30;
        e->iv_pull = (int16_t)((int)sqrtf(dx * dx + dz * dz) - 1471);
        e->iv_bites = 3;
        e->iv_pause = 90;
        e->iv_was_open = e->iv_open;
        e->iv_open = 0;
        e->iv_petal = 0;
        e->iv_prey = 0;
        ivy_command(e, 5, 3); // the vines spread ...
        ivy_anim(e, 8);
        game_player_grabbed(1);
        game_player_voice(1);
        sound_at(e, 13);
        e->sub = 1;
        return;
    }
    int done = anim_step(e, NULL);
    if (e->sub == 1) {
        int want = ((angle_between(p->x, p->z, e->x, e->z) - grab.dir + 16384) & 32767) - 16384;
        grab.dir = (int16_t)((grab.dir + iv_clamp(want, 0x100 * 8)) & 32767);
        int left = 7 - e->iv_prey;
        ivy_hold_place(e, 1471 + (left > 0 ? e->iv_pull * left / 8 : 0));
        ivy_player(e, 0);
        e->iv_prey++;
        if (done) {
            grab.dir = (int16_t)((ivy_face(e) + 16384) & 32767);
            ivy_anim(e, 9);
            e->timer = 45;
            e->iv_prey = 0;
            e->sub = 2;
        }
        return;
    }
    if (e->sub == 5) { // lets go (anim 11, his 4: he staggers back)
        const Model *m = &types[e->type].model;
        int anim = types[e->type].set_start[IV_SET_PLAYER] + 4;
        if (types[e->type].num_sets > IV_SET_PLAYER && anim < m->header->num_anims && e->iv_prey > 0 &&
            e->iv_prey < m->anims[anim].count) {
            const ModelAnim *a = &m->anims[anim];
            int32_t by = frame_speed(m, a, e->iv_prey) - frame_speed(m, a, e->iv_prey - 1);
            int32_t x = grab.ax - ((by * cosLerp(grab.dir)) >> 12), z = grab.az + ((by * sinLerp(grab.dir)) >> 12);
            if (!game_blocked(grab.ax, grab.az, x, grab.az, p->y))
                grab.ax = x;
            if (!game_blocked(grab.ax, grab.az, grab.ax, z, p->y))
                grab.az = z;
        }
        ivy_player(e, 4);
        e->iv_prey++;
        if (done) {
            grab.enemy = -1;
            game_player_grabbed(0);
            if (e->iv_was_open) {
                e->iv_open = 1;
                e->iv_swell = 0x100;
            }
            e->cooldown = e->iv_spit_wait = 30;
            e->iv_bite_wait = 45;
            new_state(e, IV_WALK);
        }
        return;
    }
    // holds him (anims 9, his 1, both over and over), 1471 to 1187 off within 31 ticks
    e->iv_held = (uint8_t)(e->iv_prey == 0 ? 0 : e->iv_held < 31 ? e->iv_held + 1 : 31);
    ivy_hold_place(e, 1187 + 284 * (31 - e->iv_held) / 31);
    ivy_player(e, 1);
    e->iv_prey = (uint8_t)(e->iv_prey >= 250 ? 250 - 21 : e->iv_prey + 1);
    if (e->sub == 2 && --e->timer <= 0) {
        e->iv_bites--;
        if (e->iv_bites) {
            if (ivy_spared && !e->iv_half) { // nothing left of him: his head
                anchor_set(e);
                new_state(e, IV_KILL);
                e->sub = 3;
                return;
            }
            sound_at(e, 3);
            e->sub = 3;
            e->sub2 = 3;
            e->timer = 1;
        }
    }
    if (e->sub == 3 && --e->timer <= 0) { // three spurts in his face, then the damage
        const int32_t at[3] = { e->iv_half ? -200 : 200, -450, 0 };
        int32_t x, y, z;
        bone_point(e, IV_MOUTH_BONE, at, &x, &y, &z);
        game_enemy_effect(0x1D, 3, x, y, z, 0xC00 / 64, ivy_face(e) / 8);
        e->timer = 4;
        if (--e->sub2 == 0) {
            e->timer = 25;
            e->sub = 2;
            int r = game_player_damage(IV_BITE_DAMAGE);
            if (r == 2) { // his own death (routine 3), not hers to show
                grab.enemy = -1;
                held_killed();
                e->iv_open = e->iv_was_open;
                new_state(e, IV_WAIT);
                return;
            }
            if (r == 1)
                ivy_spared = 1;
            game_player_voice(2);
            game_enemy_effect(4, 0x0F, grab.ax, p->y - 1400, grab.az, 0x1400 / 64, grab.dir / 8);
        }
    }
    grab.struggle -= p->pressed ? 1 : 0;
    if (grab.struggle < 0 || !e->iv_bites)
        ivy_let_go(e);
}

// Mode 6 (0x80101d6c, 0x80101f78, 0x801020c8) and Leon's routine 6 (0x80104618, 0x80104670,
// 0x801047a8): without HP left he is walked to her, taken up and loses his head
static void ivy_kill_tick(Enemy *e, int i, const EnemyTarget *p)
{
    if (e->sub == 0) {
        grab.enemy = i;
        grab.step = 1;
        grab.crawler = 0;
        grab.ax = p->x;
        grab.az = p->z;
        grab.dir = p->dir;
        e->iv_prey = 0;
        e->iv_pause = 90;
        ivy_command(e, 5, 3);
        ivy_anim(e, 0);
        game_player_grabbed(1);
        sound_at(e, 12);
        e->sub = 1;
    }
    int done = anim_step(e, NULL);
    if (e->sub == 1) {
        int turn = iv_clamp(((angle_between(grab.ax, grab.az, e->x, e->z) - grab.dir + 16384) & 32767) - 16384, 0x100 * 8);
        float dx = (float)(e->x - grab.ax), dz = (float)(e->z - grab.az), far = sqrtf(dx * dx + dz * dz);
        grab.dir = (int16_t)((grab.dir + turn) & 32767);
        if (far > 1500) {
            grab.ax += (int32_t)(dx * 100 / far);
            grab.az += (int32_t)(dz * 100 / far);
        }
        ivy_player(e, 3);
        e->iv_prey++;
        if (abs(turn) >= 0x100 * 8 || far > 1500)
            return;
        ivy_command(e, 5, 0xFF);
        e->iv_open = 0;
        e->iv_petal = 0;
        ivy_anim(e, 8);
        anchor_set(e);
        e->iv_prey = 1;
        e->sub = 2;
        return;
    }
    if (e->sub == 2) { // anims 8, 9 and his 0, 1
        int first = types[e->type].set_start[SET_GAIT] + 8;
        if (e->iv_prey == 1 && e->anim == first) {
            game_player_damage(500);
            credit_kill(e, 0);
        }
        victim_pose(e, e->anim == first ? 0 : 1, e->key, (grab.dir + 16384) & 32767);
        e->iv_prey = 2;
        if (done) {
            if (e->anim == first)
                ivy_anim(e, 9);
            else
                e->sub = 3;
        }
        return;
    }
    if (e->sub == 3) { // anims 10 and his 2: the bite
        if (game_player_hp() >= 0) { // straight from the hold
            game_player_damage(500);
            credit_kill(e, 0);
        }
        ivy_anim(e, 10);
        ivy_command(e, 3, 3);
        e->sub = 4;
        done = 0;
    }
    victim_pose(e, 2, e->sub == 4 ? e->key : 100, (grab.dir + 16384) & 32767);
    if (e->sub == 4) {
        if (e->key == 26) {
            game_player_head_torn(100, 0, 0, 0, 0); // it is gone
            sound_at(e, 7);
        }
        if (e->key == 26 || e->key == 32)
            ivy_effect(e, IV_MOUTH_BONE, 8);
        if (e->key >= 69) {
            ivy_effect(e, 11 + rnd() % 3, 4);
            if (!(rnd() & 3))
                ivy_effect(e, 11 + rnd() % 3, 5);
        }
        if (done) {
            ivy_anim(e, 0);
            e->iv_open = 1;
            e->iv_swell = 0x100;
            e->sub = 5;
        }
    } else if (!(rnd() & 15)) {
        ivy_effect(e, 11 + rnd() % 3, 4);
    }
}

static void ivy_tick(Enemy *e, int i, const EnemyTarget *p, uint32_t d)
{
    int32_t fwd = 0;
    int follow = 0, done;
    if (is_vine(e)) {
        room_vine_tick(e, p, d);
        return;
    }
    e->iv_cmd = e->iv_mask = 0; // 0x80100038
    e->iv_swiping = 0;
    if (game_player_hp() > 0)
        ivy_spared = 0;
    int32_t from_x = e->x, from_z = e->z;
    if (e->iv_shots) { // struck by the Spark Shot it smokes on (obj+0x23c)
        e->iv_shots--;
        ivy_effect(e, ivy_fx_part[rnd() & 15], 9);
    }
    if (e->state == ST_DYING) {
        if (e->sub == 0) {
            ivy_anim(e, 12);
            e->sub = 1;
            sound_at(e, 2);
            ivy_death_command(e);
        } else {
            ivy_command(e, 6, 3); // 0x80103a90: twitching until she is down (key 67's flag 0x10000)
            if (e->key == 67 || e->key == 68)
                ivy_command(e, 0x41, 3);
        }
        if ((e->iv_weapon == 0x0A || e->iv_weapon == 0x10) && e->body_dark < 120)
            e->body_dark++; // 0x801040c0
        done = anim_step(e, &fwd);
        if (e->key)
            ivy_step(e, i, fwd, 0);
        if (done)
            e->state = ST_DEAD;
        return;
    }
    if (e->state >= ST_DYING)
        return;
    if (e->iv_struck) { // routine 2 (0x8010319c...): a tick for the hit, then on where she was
        e->iv_struck = 0;
        // 0x801031cc: they twitch; the acid round burns one away (0x80103768)
        if (e->iv_weapon == 0x0B)
            ivy_command(e, 0xC5, rnd() & 3);
        else
            ivy_command(e, 6, 3);
        if (e->state == IV_WAIT)
            new_state(e, IV_WALK);
        return;
    }
    if (e->cooldown)
        e->cooldown--;
    if (e->iv_bite_wait)
        e->iv_bite_wait--;
    if (e->iv_spit_wait)
        e->iv_spit_wait--;
    if (e->iv_turned)
        e->iv_turned--;
    for (int k = 0; k < 2; k++)
        if (e->iv_side[k])
            e->iv_side[k]--;
    ivy_petals_tick(e);
    if (!(e->iv_clock++ & 7))
        update_goal_at(e, p->x, p->z); // FUN_80046fb0: by the room's path zones
    int32_t gx = e->has_goal ? e->goal_x : p->x, gz = e->has_goal ? e->goal_z : p->z;

    switch (e->state) {
    case IV_WAIT:
        if (e->sub == 0) {
            ivy_command(e, 1, 3);
            ivy_anim(e, 0);
            e->sub = 1;
        }
        anim_step(e, NULL);
        if (e->sub == 1) {
            if (!(e->flags & EF_HOLD) && d < 10000 && !p->dead) { // 0x80100924: 30 ticks on
                ivy_command(e, 3, 3);
                e->timer = 30;
                e->sub = 2;
            }
        } else if (--e->timer <= 0) {
            new_state(e, IV_WALK);
            e->iv_still = 0;
        }
        follow = e->sub == 2;
        ivy_opens(e);
        break;
    case IV_PLANTED: // anim 12 held until flag 4:0x5f (room 60B's script), then anim 12 played
                     // through (it rises), then still until the script sets member 0x17: walks
        if (e->sub == 0) {
            if (!e->sub2) { // 0x80102fe4
                ivy_command(e, 8, 3);
                e->sub2 = 1;
            }
            if (flag_get(4, 0x5F)) {
                e->sub = 1;
                e->timer = 51;
            }
            break;
        }
        if (e->sub == 1) {
            if (e->timer) { // 0x801030c0: they beat about as she rises
                e->timer--;
                ivy_command(e, 4, 3);
            }
            if (anim_step(e, NULL)) {
                ivy_anim(e, 0);
                e->sub = 2;
            }
            break;
        }
        anim_step(e, NULL);
        if (e->trigger) {
            e->flags &= 0x0FFF;
            e->iv_still = 0;
            new_state(e, IV_WALK);
        }
        break;
    case IV_WALK:
        follow = 1;
        if (e->sub == 0) {
            ivy_anim(e, 1);
            ivy_command(e, 3, 3);
            e->iv_still = 0;
            e->sub = 1;
        } else {
            e->dir = (int16_t)((e->dir + iv_clamp(ivy_off(e, e->x, e->z, gx, gz, 0), 6 * 8)) & 32767);
            anim_step(e, &fwd);
            if (e->sub == 1) {
                ivy_step(e, i, fwd, 0);
                if (!e->iv_pause) { // he keeps close: she stands and beats about her
                    e->sub = 2;
                    e->timer = 90;
                }
                if (e->iv_still > 120) {
                    new_state(e, IV_AWAY);
                    break;
                }
            } else {
                e->cooldown = 0;
                if (--e->timer <= 0) {
                    e->sub = 1;
                    e->iv_still = 0;
                }
            }
        }
        if (!ivy_opens(e))
            ivy_choice(e, i, p, d);
        break;
    case IV_AWAY: // mode 3: stuck for 121 ticks, she turns away from him, 6 a tick for 90 degrees
        follow = 1;
        if (e->sub == 0) {
            int off = ivy_off(e, e->x, e->z, p->x, p->z, 0);
            e->sub = off > 0 || (off == 0 && (rnd() & 1)) ? 1 : 2;
            e->timer = 0x400;
        }
        e->dir = (int16_t)((e->dir + (e->sub == 1 ? -6 * 8 : 6 * 8)) & 32767);
        anim_step(e, NULL);
        if ((e->timer -= 6) < 0)
            new_state(e, IV_WALK);
        if (!ivy_opens(e))
            ivy_choice(e, i, p, d);
        break;
    case IV_TURN: // mode 2: anim 7, at its end (0x801012b8) her back is her front
        if (e->sub == 0) {
            ivy_anim(e, 7);
            e->sub = 1;
            break;
        }
        done = anim_step(e, &fwd);
        ivy_step(e, i, fwd, 1);
        if (done) {
            e->iv_half ^= 1;
            ivy_stand(e);
            e->iv_neck = 0;
            e->iv_turned = 60;
            e->cooldown = e->iv_bite_wait = e->iv_spit_wait = 0;
            new_state(e, IV_WALK);
            // with Leon running (routine 1 state 2) 6 times in 16 at once the short spit
            if (!ivy_opens(e) && (p->noise & NOISE_RUN) && (0xBD0 >> (rnd() & 15) & 1)) {
                e->iv_sub = 1;
                new_state(e, IV_SPIT);
            }
        }
        break;
    case IV_OPEN: // mode 7: stands while the petals open, 8 a tick
        if (e->sub == 0) {
            ivy_petals(e, 1, 8);
            ivy_anim(e, 0);
            e->sub = 1;
        } else {
            if (!(rnd() & 7))
                ivy_effect(e, 11 + rnd() % 3, 4);
            if (e->iv_petal_done) {
                e->iv_petal = 0;
                new_state(e, IV_WALK);
                break;
            }
        }
        anim_step(e, NULL);
        break;
    case IV_SWIPE: // anim 2: hits on keys 55-62 (flag 0x10000), out against a wall on 55-79 (0x20000)
        follow = 1;
        if (e->sub == 0) {
            ivy_anim(e, 2);
            e->iv_pause = 90; // 0x80101684
            e->iv_hit = 0;
            e->iv_swiping = 1;
            e->sub = 1;
            break;
        }
        done = anim_step(e, &fwd);
        if (e->sub == 1) {
            e->iv_swiping = e->key < 55;
            ivy_step(e, i, fwd, 1);
            if (e->key >= 55 && e->key <= 62 && !e->iv_hit)
                e->iv_hit = (uint8_t)ivy_swipe_hit(e, p);
            if (e->key >= 55) {
                int wall = 0;
                e->iv_side[0]++;
                e->iv_side[1]++;
                for (int k = 17; k <= 23 && !wall; k += 6) {
                    int32_t x, y, z;
                    arm_bone(e, k, &x, &y, &z);
                    wall = game_wall_at(x, y, z, 40);
                }
                if (wall && !done) { // bounces off (anim 6)
                    ivy_anim(e, 6);
                    e->sub = 2;
                    break;
                }
            }
        } else {
            ivy_step(e, i, fwd, 0);
            if (e->key <= 3 && !e->iv_hit)
                e->iv_hit = (uint8_t)ivy_swipe_hit(e, p);
        }
        if (done)
            ivy_swipe_over(e);
        break;
    case IV_SPIT: // mode 5: closed petals open first (32 a tick), spit, and close
        follow = 1;
        if (e->sub == 0) {
            ivy_anim(e, 0);
            e->iv_pause = 90;
            e->sub = 1;
            if (!e->iv_open) {
                ivy_petals(e, 1, 32);
                e->sub = 2;
            }
            break;
        }
        anim_step(e, NULL);
        if (e->sub == 1) { // open for good: at key 16 of anim 0, over at 36
            if (e->key == 16)
                ivy_spit(e);
            done = e->key >= 36;
        } else {
            done = 0;
            if (e->iv_petal_done) {
                done = e->sub == 3;
                if (!done) {
                    ivy_spit(e);
                    ivy_petals(e, 2, 32);
                    e->sub = 3;
                }
            }
        }
        if (done) { // 0x80101cc4
            e->iv_petal = 0;
            e->iv_sub = 0;
            e->iv_spit_wait = ivy_waits[rnd() & 3] + 60;
            new_state(e, IV_WALK);
        }
        break;
    case IV_GRAB:
        ivy_grab_tick(e, i, p);
        break;
    case IV_KILL:
        ivy_kill_tick(e, i, p);
        break;
    default:
        anim_step(e, NULL);
        break;
    }
    ivy_neck(e, p, follow);
    if (e->x == from_x && e->z == from_z) {
        if (e->iv_still < 255)
            e->iv_still++;
    } else {
        e->iv_still = 0;
    }
    if (e->state != IV_KILL)
        ivy_vines_choice(e, p, d); // over the mode's own command (0x80104dfc)
}

// legs: aimed down (obj+0x1d2 % 3 == 0); near: the weapon's near distance (obj+0x1d2 < 3)
static void ivy_shot(Enemy *e, int i, int weapon, int legs, int near)
{
    if (is_vine(e)) {
        if (e->hp < 0)
            e->hidden = 1, e->state = ST_DEAD;
        return;
    }
    e->iv_weapon = (uint8_t)weapon;
    if (e->state == IV_KILL)
        return;
    if (e->hp < 0) {
        if (grab.enemy == i) {
            grab.enemy = -1;
            game_player_grabbed(0);
        }
        e->iv_petal = 0;
        // by the weapon (table 0x80105718)
        switch (weapon) {
        case 0x05: case 0x06: case 0x07: case 0x08: // 0x80103b78: the lower half of a leg, or two petals
            ivy_effect(e, legs ? 5 : 11, 0);
            if (near || weapon == 0x06 || weapon == 0x08)
                ivy_torn(e, legs ? 6 : 12, legs ? 9 : 14);
            break;
        case 0x09: case 0x11: case 0x13: // 0x80103d00: those from any distance ...
            ivy_effect(e, legs ? 5 : 11, 0);
            ivy_effect(e, legs ? 5 : 11, 3);
            ivy_torn(e, legs ? 6 : 12, legs ? 9 : 14);
            if (weapon != 0x09) { // ... and by the rocket (0x80104134) one of her arms
                int arm = (rnd() & 1) ? 14 : 20;
                ivy_torn(e, arm, arm + 6);
                ivy_effect(e, arm, 0);
            }
            break;
        case 0x0A: case 0x10:
            ivy_effects(e, 3, 6);
            ivy_effects(e, 3, 6);
            break;
        case 0x0B:
            ivy_effects(e, 8, 4);
            break;
        case 0x0E:
            ivy_holes(e, 3);
            e->iv_shots = 45;
            break;
        default:
            ivy_effect(e, 10, 1);
        }
        new_state(e, ST_DYING);
        return;
    }
    // routine 2 (table 0x801056c4)
    static const uint8_t spots[8] = { 11, 10, 14, 20, 0, 1, 5, 21 }; // 0x80105714
    switch (weapon) {
    case 0x04: case 0x0F: case 0x12: // 0x801034d8
        ivy_effect(e, spots[rnd() & 7], 0);
        if (weapon == 0x12)
            ivy_effect(e, spots[rnd() & 7], 1);
        break;
    case 0x09:
        ivy_effect(e, legs ? 5 : 11, 2);
        break;
    case 0x0A: case 0x10: // the flamethrower's only once in 60 ticks (obj+0x23f)
        if (weapon == 0x0A || !(e->iv_clock & 0x38))
            ivy_effects(e, 2, 6);
        break;
    case 0x0B:
        ivy_effects(e, 7, 2);
        break;
    case 0x0E:
        ivy_holes(e, 2);
        e->iv_shots = 15;
        break;
    }
    if (weapon != 0x01 && weapon != 0x04 && weapon != 0x0F && weapon != 0x12) // 0x8010319c; not the knife
        ivy_effect(e, !legs ? 10 : (rnd() & 1) ? 7 : 3, 1);
    if (weapon != 0x10)
        sound_at(e, 2);
    e->iv_struck = 1;
}

static void ivy_reset(void)
{
    ivy_spared = 0;
    ivy_vines_reset();
}

static void ivy_struck(Enemy *e, int i, const Hit *h)
{
    if (e->hp < 30000)
        e->hp -= h->damage;
    ivy_shot(e, i, h->weapon, h->zone == 0, h->box == 0);
}

static void vine_struck(Enemy *e, int i, const Hit *h)
{
    if (e->hp < 30000)
        e->hp -= h->damage;
    game_blood(1, e->x, e->y, e->z, h->dir, 15, e->floor_y);
    ivy_shot(e, i, h->weapon, h->zone == 0, h->box == 0);
}

static int ivy_bodies(const Enemy *e, const Body **list)
{
    static Body body[] = { { -1, 0, 700 } };
    body[0].ahead = e->iv_body; // where it is changes
    *list = body;
    return body_there(e);
}

const EnemyKind ivy_kind = {
    .reset = ivy_reset,
    .spawn = ivy_spawn,
    .tick = ivy_tick,
    .struck = ivy_struck,
    .blood_w = 8,
    .blood_h = 8,
    .bodies = ivy_bodies,
};

const EnemyKind vine_kind = {
    .spawn = ivy_spawn,
    .tick = ivy_tick,
    .struck = vine_struck,
    .no_body = 1,
};
