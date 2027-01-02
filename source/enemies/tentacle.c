// re2ds - the last Birkin in the train: his tentacles.
#include <math.h>
#include <nds.h>
#include <stdint.h>
#include <stdlib.h>
#include <string.h>

#include "tentacle.h"
#include "assets.h"
#include "enemy.h"
#include "game.h"
#include "kinds.h"
#include "move.h"
#include "pose.h"
#include "script.h"
#include "state.h"
#include "train.h"
#include "voice.h"
#include "zombie_hit.h"

// FUN_80104ac4: part 0 in the room and parts 0-3 in part 0's frame. A part's place is
// stretched with the part it hangs on, part 1's not while the tentacle is scaled across.
void gt_parts(const Enemy *e, const Tentacle *g, GmMtx *base, GmMtx rel[4])
{
    const Model *m = &types[e->type].model;
    int32_t ofs[3] = { e->pose_ofs[0], e->pose_ofs[1], e->pose_ofs[2] }, t[3];
    *base = gm_one;
    gm_turn(base->r, (g->roll & 0xFFF) * 8, (g->yaw & 0xFFF) * 8, (g->tilt & 0xFFF) * 8);
    base->t[0] = e->x;
    base->t[1] = e->y;
    base->t[2] = e->z;
    gm_apply(base, ofs, t);
    memcpy(base->t, t, sizeof(t));
    gm_turn(base->r, e->pose_rot[0][0], e->pose_rot[0][1], e->pose_rot[0][2]);
    rel[0] = gm_one;
    for (int k = 1; k < 4; k++) {
        int s = k == 1 && g->across ? 4096 : g->sc[k - 1];
        int32_t at[3] = { (m->bones[k].pos[0] * s) >> 12, m->bones[k].pos[1], m->bones[k].pos[2] };
        rel[k] = rel[k - 1];
        gm_apply(&rel[k - 1], at, rel[k].t);
        gm_turn(rel[k].r, e->pose_rot[k][0], e->pose_rot[k][1], e->pose_rot[k][2]);
    }
}

void gt_point(const Enemy *e, const Tentacle *g, int part, int along, int32_t out[3])
{
    GmMtx base, rel[4];
    int32_t at[3] = { along, 0, 0 };
    gt_parts(e, g, &base, rel);
    gm_apply(&rel[part], at, at);
    gm_apply(&base, at, out);
}

int gt_id(const Enemy *e) { return (int)(e - enemies) - 1; }

void gt_send(int id, int word) // FUN_80104c94: routine | command << 8 | sub << 16
{
    if (!enemies[1 + id].active || !is_tentacle(&enemies[1 + id]))
        return;
    gt[id].cmd = (uint8_t)(word >> 8);
    gt[id].sub = (uint8_t)(word >> 16);
}

void gt_send_all(int word) // FUN_80104c54
{
    for (int k = 0; k < 4; k++)
        gt_send(k, word);
}

int gt_free(uint8_t list[4])
{
    int n = 0;
    for (int k = 0; k < 4; k++)
        if (!(gm.busy >> k & 1) && !(gm.busy >> (k + 4) & 1))
            list[n++] = (uint8_t)k;
    return n;
}

static void gt_busy(int id, int on)
{
    if (on)
        gm.busy |= (uint8_t)(0x10 << id);
    else
        gm.busy &= (uint8_t)~(0x10 << id);
}

// Leon struck: his moves are the third set's (0x801056e8, main.c)
static void gt_strike(Enemy *e, int kind)
{
    const EnemyType *t = &types[e->type];
    const Enemy *b = gm_body();
    gm.hit = 1;
    if (t->leon.data)
        game_player_swatted(&t->leon, 0, kind, b ? b->x : e->x, b ? b->z : e->z,
                        (int16_t)((gt_id(e) < 2 ? 0x280 : 0xd80) * 8));
}

static int gt_facing(const Tentacle *g, const EnemyTarget *p) // FUN_800152b0: 0 he looks the same way
{
    return ((p->dir / 8 - g->yaw + 1024) & 0xFFF) < 2048 ? 0 : 1;
}

static void gt_shake(Enemy *e, int t) // jerks to and fro
{
    int s = t & 1 ? -1 : 1;
    e->x += (rnd() & 15) * s;
    e->y += (rnd() & 15) * s;
    e->z += (rnd() & 15) * s;
}

static void gt_bend(Enemy *e, int a, int b, int c, int d) // the parts' z turns (RE2 units)
{
    const int add[4] = { a, b, c, d };
    for (int k = 0; k < 4; k++)
        e->pose_rot[k][2] = (int16_t)((e->pose_rot[k][2] + add[k] * 8) & 32767);
}

static void gt_aim(Tentacle *g, const Enemy *e, int32_t y, int32_t z, int rate) // FUN_80104c84; 0: at once
{
    int want = (int)(atan2f((float)(z - e->z), (float)(y - e->y)) * 4096.0f / 6.2831853f) & 0xFFF;
    int diff = ((want - g->roll + 2048) & 0xFFF) - 2048;
    if (!rate || abs(diff) < rate)
        g->roll = (int16_t)want;
    else
        g->roll = (int16_t)((g->roll + (diff > 0 ? rate : -rate)) & 0xFFF);
}

// Grips the floor or a wall: has the tip reached something (y > 0 or < -5000, z outside the
// carriage)?
static int gt_grips(const Enemy *e, const Tentacle *g)
{
    int32_t tip[3];
    gt_point(e, g, 3, 0x5DC, tip);
    return tip[1] > 0 || tip[1] < -5000 || tip[2] < -27000 || tip[2] > -0x4D58;
}

// ... then it presses down on it: part 0 one way, the others the other, until it would fold over
static void gt_press(Enemy *e, Tentacle *g)
{
    gt_bend(e, g->t2, -g->t2, -g->t2, -(g->t2 >> 1));
    g->t2 -= g->a * 2;
    int sum = g->tilt;
    for (int k = 0; k < 4; k++)
        sum += e->pose_rot[k][2] / 8;
    if (((unsigned)(sum & 0xFFF) - 0x801) < 0x7FF) {
        gt_bend(e, -g->t2, g->t2, g->t2, g->t2 >> 1);
        g->t2 = 0;
        g->a = 0;
    }
}

static void gt_curl(Enemy *e, const Tentacle *g, int from, int to, int back) // 9 sub 7, 0xb sub 7
{
    if (g->t1 < 10)
        gt_bend(e, -2 * g->t1, 2 * g->t1, 2 * g->t1, g->t1);
    if (g->t1 >= from && g->t1 < to)
        gt_shake(e, g->t1);
    if (g->t1 > back)
        gt_bend(e, 4, -4, -4, -2);
}

static void gt_reach(Enemy *e, Tentacle *g) // held at the anchor while its root moves
{
    int v = ((g->anchor - e->x) * 256) / 8192;
    g->sc[0] = (int16_t)((v * g->len) >> 8);
}

static void gt_drip(Enemy *e, const Tentacle *g, int part, int amount)
{
    int32_t at[3];
    gt_point(e, g, part, 0, at);
    game_blood(rnd() & 1, at[0], at[1], at[2], (int16_t)(rnd() << 7), amount, 0);
}

static void gt_idle(Tentacle *g) { g->cmd = g->sub = 0; }

static void gt_command(Enemy *e, Tentacle *g, const EnemyTarget *p, uint32_t d)
{
    static const int16_t swat_roll[4] = { 896, 1088, 2976, 3200 };
    static const uint8_t swat_keys[2][4] = { { 30, 55, 60, 70 }, { 38, 50, 20, 60 } };
    int id = gt_id(e);
    int32_t ly = p->y - 1600, lz = p->z;
    const Enemy *body = gm_body();
    int free_leon = p->can_grab && !p->dead && !gm.hit;
    switch (g->cmd) {
    case 0: // drawn in (0x80100a44)
        if (g->sub == 0) {
            gm_word(e, 0, 0, 0x3F);
            g->sub = 1;
            e->hidden = 1;
        }
        break;
    case 3: // strikes sideways (0x8010137c)
        switch (g->sub) {
        case 0:
            gm_word(e, 0, 0, 0);
            g->sub = 1;
            e->hidden = 0;
            g->tilt = -0x240;
            g->yaw = 0;
            g->roll = swat_roll[id];
            g->own = g->across = 0;
            gt_busy(id, 1);
            sound_at(e, 0);
            // fall through
        case 1:
            gm_play(e, 0x40);
            g->sc[0] += 0x40;
            if (g->sc[0] > 0xC00) {
                g->sub = 2;
                g->b = rnd() & 1;
                gm_word(e, 7 + g->b, 0, 0x1F);
            }
            if (g->sc[0] > 0x7E8) {
                g->tilt += 0x20;
                if (g->tilt > 0x20)
                    g->tilt = 0x20;
            }
            break;
        case 2:
            gm_play(e, 0x80);
            g->sc[0] += 0x40;
            if (g->sc[0] > 0x1000) {
                g->sc[0] = 0x1000;
                g->sub = 3;
            }
            if (e->key > swat_keys[g->b][0] && e->key < swat_keys[g->b][1])
                g->tilt += 8;
            break;
        case 3: {
            const uint8_t *k = swat_keys[g->b];
            if (gm_play(e, 0x80)) {
                g->sub = 4;
                gm_word(e, 0, 0, 0x1F);
            }
            if (e->key > k[0] && e->key < k[1])
                g->tilt += 8;
            if (e->key > k[2] && e->key < k[3]) {
                g->tilt += 4;
                if (g->touch && free_leon && body && body->hp >= 0) {
                    if (game_player_damage(15) == 2) {
                        gm.hit = 1;
                        game_player_killed();
                    } else {
                        gt_strike(e, d > 6000 ? 2 : gt_facing(g, p));
                    }
                    sound_at(e, 3);
                }
            }
            break;
        }
        case 4:
            gm_play(e, 0x80);
            g->sc[0] -= 0x40;
            if (g->sc[0] < 0) {
                g->sc[0] = 0;
                gt_idle(g);
                gt_busy(id, 0);
            }
            break;
        }
        break;
    case 4: // waves about (0x801017ec)
        if (g->sub == 0) {
            g->sub = 1;
            gm_word(e, 9 + (rnd() & 3), rnd() % 90, 0x3F);
            g->t2 = 0x3C + (rnd() & 15);
        }
        gt_aim(g, e, ly, lz, 8);
        gm_play(e, 0x40);
        if (g->t2-- == 0) // (it counts on: the next one only after 65536 frames)
            gm_word(e, 9 + rnd() % 3, rnd() % 90, 0x3F);
        break;
    case 5: // comes out toward him (0x801019b8)
        if (g->sub == 0) {
            gm_word(e, 0, 0, 0);
            g->sub = 1;
            e->hidden = 0;
            g->tilt = -0x20;
            g->yaw = 0;
            gt_aim(g, e, ly, lz, 0);
        }
        gm_play(e, g->sub == 1 ? 0x40 : 0x80);
        g->sc[0] += 0x40;
        if (g->sub == 1 && g->sc[0] > 0x800) {
            g->sub = 2;
            gm_word(e, 9, 0, 0x1F);
        } else if (g->sub == 2 && g->sc[0] > 0x1000) {
            g->sc[0] = 0x1000;
            g->cmd = 4;
            g->sub = 0;
        }
        break;
    case 6: // back in (0x80101b2c)
        if (g->sub == 0) {
            gm_word(e, 0, 0, 0x1F);
            g->sub = 1;
        }
        gm_play(e, 0x80);
        g->sc[0] -= 0x40;
        if (g->sc[0] < 0) {
            g->sc[0] = 0;
            gt_idle(g);
        }
        break;
    case 7: // one blow while it is out (0x80101bc0)
        if (g->sub == 0) {
            g->sub = 1;
            gm_word(e, 7, 0, 0x1F);
        }
        gt_aim(g, e, ly - 500, lz, 0x40);
        if (gm_play(e, 0x80)) {
            g->cmd = 4;
            g->sub = 0;
        }
        break;
    case 8: { // the entrance: bursts in (0x80101c78), moved on by the body
        static const uint8_t anims[4] = { 14, 14, 16, 15 };
        switch (g->sub) {
        case 0:
            gm_word(e, anims[id], 0, 0);
            e->hidden = 0;
            if (id == 1)
                g->mode = 2;
            g->roll = g->yaw = g->tilt = 0;
            g->sc[0] = 0;
            break;
        case 1:
            g->sub = 2;
            g->mode = 1;
            sound_at(e, 0);
            // fall through
        case 2:
            g->sub += gm_play(e, 0x100);
            g->sc[0] += 0x100;
            if (g->sc[0] > 0x1000)
                g->sc[0] = 0x1000;
            break;
        case 3:
            gm_word(e, 0, 0, 7);
            g->t1 = 0;
            g->sub = 4;
            sound_at(e, 2);
            g->quake = 7;
            // fall through
        case 4:
            if (g->t1 < 5)
                e->x -= 10 * g->t1;
            if (g->t1 >= 6 && g->t1 < 6 + 0x1D)
                e->x += 10;
            if (g->t1 == 0x24)
                g->sub = 5;
            g->t1++;
            break;
        case 5: // rests until the body's 6
            g->t1 = 0;
            break;
        case 6:
            if (g->t1 < 0x14)
                e->x -= g->t1;
            if (g->t1 >= 0x10 && g->t1 < 0x10 + 0xA4)
                gt_shake(e, g->t1);
            if (g->t1 > 0xA0)
                e->x += 5;
            if (g->t1 == 0xB4)
                g->sub = 7;
            g->t1++;
            break;
        case 8:
            gm_play(e, 0x200);
            g->sc[0] -= 0x40;
            g->yaw += id < 2 ? -0x10 : 0x10;
            if (g->sc[0] < 0x800) {
                g->sc[0] = 0;
                g->sub = 9;
                sound_at(e, 0);
            }
            break;
        }
        break;
    }
    case 9:   // the entrance: grips the floor (0x80101ff8)
    case 0xB: { // the same while the body advances (0x801029e4)
        static const int16_t scene[4][3] = { { 2304, 0, 128 }, { 2816, 0, 128 }, { 64, 0, -64 }, { 1920, 0, 128 } };
        static const int16_t walk[4][4][2] = {
            { { 1920, 128 }, { 64, -64 }, { 64, -64 }, { 1536, 128 } },
            { { 2048, 128 }, { 2560, 128 }, { 896, 128 }, { 2048, 128 } },
            { { 2944, 128 }, { 3072, 128 }, { 896, 128 }, { 1280, 128 } },
            { { 2304, 128 }, { 2816, 128 }, { 64, -64 }, { 1920, 128 } },
        };
        int fight = g->cmd == 0xB;
        switch (g->sub) {
        case 0:
            gm_word(e, 0, 0, 0);
            if (fight) {
                const int16_t *w = walk[rnd() & 3][id];
                g->roll = w[0];
                g->yaw = 0;
                g->tilt = w[1];
                g->mode = 0;
                gt_busy(id, 0);
            } else {
                g->roll = scene[id][0];
                g->yaw = scene[id][1];
                g->tilt = scene[id][2];
                g->mode = 2;
            }
            g->own = g->across = 0; // sent again before it had let go
            g->t2 = 0x40;
            g->a = 0;
            g->t1 = 0;
            g->sub = 1;
            g->sc[0] = 0;
            e->hidden = 0;
            sound_at(e, 0);
            // fall through
        case 1:
            gm_play(e, 0x40);
            g->sc[0] += g->t1;
            g->t1 += 8;
            if (g->sc[0] > 0xC00) {
                g->sub = 2;
                gm_word(e, 2, 0, 0x1F);
            }
            g->tilt -= g->t2;
            g->t2 -= 4;
            break;
        case 2:
            gm_play(e, 0x80);
            g->sc[0] += g->t1;
            g->t1 += 0x10;
            if (g->sc[0] > 0x1000) {
                g->sc[0] = 0x1000;
                g->sub = 3;
                sound_at(e, 15);
            }
            // fall through
        case 3:
            g->tilt -= g->t2;
            if (g->sub == 3)
                g->t2 -= 4;
            if (gt_grips(e, g) && !g->a)
                g->sub = 4;
            if (fight && g->touch && free_leon) {
                game_player_damage_spare(15);
                gt_strike(e, gt_facing(g, p));
            }
            break;
        case 4:
            g->t2 = 0x40;
            g->t1 = 0x3C;
            g->sub = 5;
            g->a = 1;
            if (!fight)
                g->mode = 1;
            sound_at(e, 2);
            g->quake = 7;
            // fall through
        case 5: {
            int over = g->t1-- == 0;
            if (over) {
                g->sub = 6;
                gm_word(e, 0, 0, 0x3F);
                g->t1 = 8;
                g->anchor = (int16_t)(e->x + 0x2000);
                g->len = g->sc[0];
            }
            gt_press(e, g);
            if (!g->t2 && !over)
                g->t1 = 0;
            break;
        }
        case 6:
            if (fight) {
                g->own = 1;
                g->across = 1;
                gt_reach(e, g);
            }
            g->t1 = 0; // rests until the body's 7
            break;
        case 7:
            if (fight && !g->own) { // sent before it had its hold
                g->own = g->across = 1;
                g->anchor = (int16_t)(e->x + 0x2000);
                g->len = g->sc[0];
                g->t1 = 0;
            }
            if (fight)
                gt_curl(e, g, 6, 0x50, 0x50);
            else
                gt_curl(e, g, 8, 8 + 0xA7, 0xA5);
            if (g->t1 == (fight ? 0x5A : 0xB4))
                g->sub = 8;
            if (fight)
                gt_reach(e, g);
            g->t1++;
            break;
        case 8:
            if (fight) {
                g->a = 0;
                gm_word(e, 0, 0, 0x3F);
                gt_reach(e, g);
            }
            break;
        case 9:
            if (!fight) {
                gm_play(e, 0x40);
                g->sc[0] -= g->t1;
                g->t1 += 4;
                g->tilt += 8;
                if (g->sc[0] < 0) {
                    g->sc[0] = 0;
                    g->sub = 10;
                    sound_at(e, 0);
                }
                break;
            }
            g->tilt--;
            g->sc[0] += 0x80;
            if (g->sc[0] > g->len) {
                g->sc[0] = g->len;
                g->own = g->across = 0;
                g->sub = 10;
                sound_at(e, 0);
            }
            gm_play(e, 0x40);
            break;
        case 10:
            if (!fight)
                break;
            gm_play(e, 0x40);
            g->sc[0] -= g->t1;
            g->t1++;
            g->tilt--;
            if (g->sc[0] < 0) {
                g->sc[0] = 0;
                gt_idle(g);
            }
            break;
        }
        break;
    }
    case 0xA: { // the entrance: out and waving (0x801026c8)
        static const int16_t scene[4][3] = { { 768, 0, 32 }, { 1536, 0, 32 }, { 2560, 0, 32 }, { 3584, 0, 32 } };
        switch (g->sub) {
        case 0:
            gm_word(e, 0, 0, 0);
            g->sub = 1;
            e->hidden = 0;
            g->roll = scene[id][0];
            g->yaw = scene[id][1];
            g->tilt = scene[id][2];
            g->mode = 0;
            sound_at(e, 0);
            // fall through
        case 1:
            gm_play(e, 0x40);
            g->sc[0] += 0x40;
            if (g->sc[0] > 0x800) {
                g->sub = 2;
                gm_word(e, 9 + id % 3, 0, 0x1F);
            }
            break;
        case 2:
            gm_play(e, 0x80);
            g->sc[0] += 0x40;
            if (g->sc[0] > 0x1000) {
                g->sc[0] = 0x1000;
                g->sub = 3;
                g->t1 = 0x1E + (rnd() & 15);
            }
            break;
        case 3:
            gm_play(e, 0x40);
            if (g->t1-- == 0) {
                gm_word(e, 9 + rnd() % 3, rnd() % 90, 0x3F);
                g->t1 = 0x3C + (rnd() & 15);
            }
            break;
        case 4:
            g->sub = 5;
            gm_word(e, 7 + (rnd() & 1), 0, 0x1F);
            // fall through
        case 5:
            if (gm_play(e, 0x80)) {
                g->sub = 3;
                gm_word(e, 9 + rnd() % 3, 0, 0x3F);
                g->t1 = 0x1E + (rnd() & 15);
            }
            break;
        }
        break;
    }
    case 0xD: { // sweeps the floor (0x8010347c)
        static const int16_t sweep[4][2] = { { 23, -128 }, { 21, -256 }, { 21, -256 }, { 23, -128 } };
        switch (g->sub) {
        case 0:
            gm_word(e, 0, 0, 0);
            g->sub = 1;
            e->hidden = 0;
            g->tilt = sweep[id][1];
            g->roll = 0;
            g->own = g->across = 0;
            gt_busy(id, 1);
            sound_at(e, 0);
            // fall through
        case 1: {
            int diff = ((angle_to(e, p->x, p->z) / 8 - g->yaw + 2048) & 0xFFF) - 2048;
            g->yaw += diff > 0x10 ? 0x10 : diff < -0x10 ? -0x10 : diff;
            gm_play(e, 0x40);
            g->sc[0] += 0x40;
            if (g->sc[0] > 0xDF4) {
                g->sub = 2;
                g->t2 = 0;
                gm_word(e, sweep[id][0], 0, 0x1F);
            }
            g->tilt -= 8;
            break;
        }
        case 2:
            g->sc[0] += 0x40;
            if (g->sc[0] > 0x1000) {
                g->sub = 3;
                g->sc[0] = 0x1000;
            }
            g->b = 0;
            // fall through
        case 3:
            if (e->key > 0x14) {
                g->tilt += g->t2;
                g->t2 += 8;
                if (g->tilt > 0)
                    g->tilt = 0;
            }
            if (e->key >= 0x1A && e->key < 0x1A + 7 && g->touch && !gm.hit) {
                if (free_leon) {
                    game_player_damage_spare(15);
                    gt_strike(e, 3);
                    sound_at(e, 3);
                    g->b = 1;
                } else if (!g->b && p->hurt && !p->dead && p->hp >= 0) { // once more on the way
                    game_player_damage_spare(10);
                    gt_strike(e, 4);
                    sound_at(e, 3);
                    g->b = 1;
                }
            }
            if (gm_play(e, 0x80))
                g->sub = 4;
            break;
        case 4:
            g->sub = 5;
            gm_word(e, 0, 0, 0x3F);
            // fall through
        case 5:
            gm_play(e, 0x40);
            g->sc[0] -= 0x80;
            if (g->sc[0] < 0) {
                g->sc[0] = 0;
                gt_idle(g);
                gt_busy(id, 0);
            }
            break;
        }
        break;
    }
    case 0xE: // the body dies: torn off (0x80103880)
        switch (g->sub) {
        case 0:
            gm_word(e, 0, 0, 0);
            g->sub = 1;
            e->hidden = 0;
            g->tilt = g->yaw = g->roll = 0;
            g->own = g->across = 0;
            gt_busy(id, 1);
            // fall through
        case 1:
            gm_play(e, 0x40);
            g->sc[0] += 0x100;
            if (g->sc[0] > 0x800) {
                g->sub = 2;
                gm_word(e, 17 + (rnd() & 3), 0, 0x1F);
            }
            if (!(e->key & 1))
                gt_drip(e, g, 0, 20);
            break;
        case 2:
            g->sub += gm_play(e, 0x80);
            g->sc[0] += 0x100;
            if (g->sc[0] > 0x1000) {
                g->sc[0] = 0x1000;
                g->sub = 3;
                gm_word(e, 17 + (rnd() & 1), 0, 0x1F);
                g->mode = 1;
                g->t1 = 100 + (rnd() & 0x1F);
                g->a = 3;
            }
            if (!(e->key & 3))
                gt_drip(e, g, 0, 20);
            break;
        case 3:
            if (gm_play(e, 0x80))
                gm_word(e, 17 + (rnd() & 1), 0, 0x1F);
            if (g->t1-- == 0) {
                g->sub = 4;
                gm_word(e, 19 + (rnd() & 1), 0, 0x3F);
                g->a = 3;
            }
            if (!(e->key & 7))
                gt_drip(e, g, 0, 15);
            break;
        case 4: { // falls, bounces
            gm_play(e, 0x40);
            int v = g->t1;
            e->y += v;
            g->t1 = (int16_t)(v + 2);
            if (g->t1 >= 0x3D)
                g->t1 = (int16_t)(v + 0x20);
            else if (!(e->key & 1))
                gt_drip(e, g, 0, 15);
            if (e->y > -0x32) {
                e->y -= g->t1;
                g->t1 = (int16_t)(-g->t1 >> 4);
                if (g->a-- == 0) {
                    g->sub = 5;
                    g->t1 = 0x96;
                }
                for (int k = 0; k < 3; k++)
                    gt_drip(e, g, k, 15);
                sound_at(e, 1);
            }
            break;
        }
        case 5:
            if (gm_play(e, 0x40))
                gm_word(e, 19 + (rnd() & 1), 0, 0x3F);
            if (g->t1-- == 0) {
                g->sub = 6;
                gm_word(e, 9 + (rnd() + rnd()) % 3, 0, 0x7F);
            }
            if (!(g->t1 & 3) && g->dark < 0x60)
                g->dark++;
            if (!(e->key & 1))
                gt_drip(e, g, 0, 10);
            break;
        case 6: // withers
            gm_play(e, 0x20);
            g->sc[0] -= 6;
            g->sy -= 0x20;
            g->sz += 0x10;
            if (g->dark < 0x60)
                g->dark++;
            if (e->pose_blend <= 0x40) {
                g->sub = 7;
                e->state = ST_DEAD;
            }
            break;
        }
        break;
    case 0xF: // enemy 1 first comes through the wall by itself (0x80103f90)
        if (g->sub == 0) {
            gm_word(e, 13, 0, 0);
            g->tilt = g->yaw = g->roll = 0;
            g->sc[0] = 0x1000;
            if (e->trigger & 1) {
                g->sub = 1;
                e->hidden = 0;
            }
        } else if (g->sub == 1) {
            g->sub += gm_play(e, 0x40);
        } else {
            g->cmd = 8;
            g->sub = 0;
            g->mode = 0;
            g->sc[0] = 0;
        }
        break;
    }
}

// The outer half's cylinders (FUN_80104e84): 800 at part 3, 600 at part 2, half-way and at part
// 1, 500 up and down. Leon is pushed out of them.
static void gt_collide(Enemy *e, Tentacle *g, const EnemyTarget *p)
{
    static const int16_t radius[4] = { 800, 600, 600, 600 };
    GmMtx base, rel[4];
    int32_t at[4][3];
    g->touch = 0;
    if (g->cmd == 0xE || g->cmd == 0xF || e->hidden || g->sc[0] <= 0)
        return;
    gt_parts(e, g, &base, rel);
    gm_apply(&base, rel[3].t, at[0]);
    gm_apply(&base, rel[2].t, at[1]);
    gm_apply(&base, rel[1].t, at[2]);
    for (int k = 0; k < 3; k++)
        at[3][k] = (at[1][k] + at[2][k]) / 2;
    int32_t mx = 0, mz = 0;
    for (int k = 0; k < 4; k++) {
        float dx = (float)(p->x + mx - at[k][0]), dz = (float)(p->z + mz - at[k][2]);
        float dist = sqrtf(dx * dx + dz * dz), over = radius[k] + LEON_RADIUS - dist;
        if (over <= 0 || abs(p->y - 900 - at[k][1]) >= 1400)
            continue;
        g->touch = 1;
        int32_t ax = (int32_t)(dx * over / (dist + 1)), az = (int32_t)(dz * over / (dist + 1));
        if (g->cmd == 0xD) { // status 0x100000: 100 a frame at most
            ax = ax > 100 ? 100 : ax < -100 ? -100 : ax;
            az = az > 100 ? 100 : az < -100 ? -100 : az;
        }
        mx += ax;
        mz += az;
    }
    if ((mx || mz) && !p->held && !p->dead && !flag_get(2, 7))
        game_player_shove(mx, mz);
}

static void gt_tick(Enemy *e, int i, const EnemyTarget *p, uint32_t d)
{
    static const int16_t root[4][3] = { { 965, -2243, -1933 }, { 1615, -706, -2440 }, { 1409, -683, 2495 }, { 957, -2426, 1958 } };
    Tentacle *g = &gt[(i - 1) & 3];
    const Enemy *b = gm_body();
    if (b && g->mode != 1) {
        int32_t at[3] = { root[(i - 1) & 3][0], root[(i - 1) & 3][1], root[(i - 1) & 3][2] };
        if (g->mode == 2) {
            at[1] = at[1] / 2 - (i == 2 || i == 3 ? 1500 : 1300);
            at[2] /= 2;
        }
        bone_point(b, GM_HEAD, at, &e->x, &e->y, &e->z);
    }
    gt_command(e, g, p, d);
    if (g->quake)
        g->quake--;
    if (!g->own)
        g->sc[1] = g->sc[2] = g->sc[3] = g->sc[0];
    gt_collide(e, g, p);
    e->roll = (int16_t)((g->roll & 0xFFF) * 8);
    e->dir = (int16_t)((g->yaw & 0xFFF) * 8);
    e->tilt = (int16_t)((g->tilt & 0xFFF) * 8);
    e->body_dark = g->dark;
}

static void gt_spawn(Enemy *e)
{
    int id = gt_id(e);
    e->hp = -1; // never aimed at, never hit
    e->hidden = 1;
    e->state = 10;
    if (id < 0 || id > 3) {
        e->active = 0;
        return;
    }
    Tentacle *g = &gt[id];
    memset(g, 0, sizeof(*g));
    g->sy = g->sz = 4096;
    gm_word(e, 0, 0, 0);
    gm_play(e, 0x100);
    g->cmd = 8;
    if ((e->flags & 0xFFF) == 1) {
        g->cmd = 0xF;
        g->mode = 1;
    }
}

static int gt_spared(const Enemy *e)
{
    (void)e;
    return 1;
}

const EnemyKind gt_kind = {
    .spawn = gt_spawn,
    .tick = gt_tick,
    .struck = zombie_struck,
    .spared = gt_spared,
    .unmoved = 1,
    .no_body = 1,
};
