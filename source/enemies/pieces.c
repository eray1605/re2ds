// re2ds - parts that come off an enemy, and their colours.
#include <math.h>
#include <nds.h>
#include <stdint.h>
#include <string.h>

#include "pieces.h"
#include "assets.h"
#include "bursts.h"
#include "enemy.h"
#include "game.h"
#include "kinds.h"
#include "pose.h"
#include "state.h"
#include "surface.h"

Piece pieces[MAX_ENEMIES];

PartTint part_tints[4];
static int part_tint_count;

// The enemy whose part a script makes burst or drop, NULL: none, or not that part
static Enemy *part_owner(int slot, int part)
{
    if (slot == 0xFF)
        slot = PARTNER_SLOT;
    if (slot < 0 || slot >= MAX_ENEMIES || !present(&enemies[slot]) || part < 0 || part >= 16 ||
        part >= types[enemies[slot].type].model.header->num_bones)
        return NULL;
    return &enemies[slot];
}

// sce_parts_bomb (scd_op_7a, 0x80054c58): pad, part, RGB, s16 direction, speed, its gain a tick,
// speed down, its gain (part + 0x70, 0x98, 0x9c, 0xa4, 0x9a, 0x9e; bits 0x4a): the part leaves
// the body and flies apart. Room 101's zombie loses its arm to Kendo's shotgun so (part 12
// bursts, 13 drops). The blood comes from the script's own effects.
void enemy_part_bomb(int slot, const uint8_t *ins)
{
    Enemy *e = part_owner(slot, ins[2]);
    if (!e)
        return;
    Burst *b = burst_part(e, ins[2], ins16(ins + 12), ins16(ins + 14), ins16(ins + 8), ins16(ins + 10), 4096,
                          ins[3] | ins[4] << 8 | (uint32_t)ins[5] << 16);
    if (b)
        b->dir = (int16_t)(ins16(ins + 6) * 8 & 32767);
    e->hide_bones |= (uint16_t)(1u << ins[2]);
}

// the bone and all below it
uint16_t part_mask(const Model *m, int part)
{
    uint16_t mask = 0;
    for (int b = 0; b < m->header->num_bones && b < 16; b++)
        for (int a = b; a >= 0; a = m->bones[a].parent)
            if (a == part) {
                mask |= 1u << b;
                break;
            }
    return mask;
}

// The parts in mask come off in their pose and fall: at first out along dir (DS units) and up
// by so much a tick, faster down by grav each (part + 0x38 / 0x3a / 0x3c / 0x79, 0x80027f10)
Piece *drop_parts(Enemy *e, uint16_t mask, int16_t dir, int out, int up, int grav)
{
    if (!e->pose_valid)
        update_pose(e);
    Piece *pc = &pieces[e - enemies];
    memset(pc, 0, sizeof(*pc));
    pc->on = 1;
    pc->mask = mask;
    pc->x = e->x;
    pc->y = e->y;
    pc->z = e->z;
    pc->dir = e->dir;
    pc->floor = is_zombie(e) ? e->y : e->floor_y;
    pc->vx = (int16_t)((out * cosLerp(dir)) >> 12);
    pc->vz = (int16_t)-((out * sinLerp(dir)) >> 12);
    pc->fall_v = -up;
    pc->grav = (uint8_t)grav;
    pc->bounces = 2;
    memcpy(pc->rot, e->pose_rot, sizeof(pc->rot));
    memcpy(pc->ofs, e->pose_ofs, sizeof(pc->ofs));
    e->hide_bones |= mask;
    return pc;
}

// sce_parts_down (scd_op_7b, 0x80054d10): part, s16 direction, speed, speed down, u8 its gain a
// tick, s16 x 3 the facing it turns to in 16 ticks (part + 0x38, 0x3c, 0x3a, 0x79, 0x3e; bits
// 0x1062, moved by 0x80027f10): the part drops off with those below it, and is gone when it
// comes down the second time.
void enemy_part_down(int slot, const uint8_t *ins)
{
    Enemy *e = part_owner(slot, ins[1]);
    if (!e)
        return;
    Piece *pc = drop_parts(e, part_mask(&types[e->type].model, ins[1]), (int16_t)(ins16(ins + 2) * 8 & 32767),
                           ins16(ins + 4), -ins16(ins + 6), ins[8]);
    pc->goes = 1;
    pc->spin = 16;
    for (int k = 0; k < 3; k++)
        pc->to[k] = ins16(ins + 10 + 2 * k);
}

// What 0x80027f10 moves (part bit 0x20) is gone at its second touch of the floor; till then a
// zombie's arm turns flat, in 16 ticks (part + 0x3e: 0, its facing, 1024)
void piece_lies(Piece *pc, const Enemy *e)
{
    pc->goes = 1;
    pc->spin = 16;
    pc->to[0] = 0;
    pc->to[1] = e->dir / 8;
    pc->to[2] = 1024;
}

// A step of a dropped part's turn (0x80028160): from its facing in the room to the given one,
// by 1/16, 2/16 ... of what is left; the joints above it stay, so its own turn is what gives
static void piece_spin_part(const Model *m, Piece *pc, int part)
{
    int32_t up[3][3] = { { 4096, 0, 0 }, { 0, 4096, 0 }, { 0, 0, 4096 } }, is[3][3], to[3][3], own[3][3];
    int chain[16], n = 0;
    for (int b = m->bones[part].parent; b >= 0 && n < 16; b = m->bones[b].parent)
        chain[n++] = b;
    gm_turn(up, 0, pc->dir, 0);
    while (n--)
        gm_turn(up, pc->rot[chain[n]][0], pc->rot[chain[n]][1], pc->rot[chain[n]][2]);
    memcpy(is, up, sizeof(is));
    gm_turn(is, pc->rot[part][0], pc->rot[part][1], pc->rot[part][2]);
    memset(to, 0, sizeof(to));
    to[0][0] = to[1][1] = to[2][2] = 4096;
    gm_turn(to, (pc->to[0] & 0xFFF) * 8, (pc->to[1] & 0xFFF) * 8, (pc->to[2] & 0xFFF) * 8);
    int w = 4096 - pc->spin * 256;
    for (int i = 0; i < 3; i++)
        for (int j = 0; j < 3; j++)
            is[i][j] = (is[i][j] * (4096 - w) + to[i][j] * w) >> 12;
    for (int i = 0; i < 3; i++) // in the frame of the part above
        for (int j = 0; j < 3; j++)
            own[i][j] = (up[0][i] * is[0][j] + up[1][i] * is[1][j] + up[2][i] * is[2][j]) >> 12;
    const float unit = 32768.0f / 6.2831853f; // Rx * Ry * Rz taken apart
    float cy = sqrtf((float)(own[0][0] * own[0][0] + own[0][1] * own[0][1]));
    pc->rot[part][0] = (int16_t)((int)(atan2f((float)-own[1][2], (float)own[2][2]) * unit) & 32767);
    pc->rot[part][1] = (int16_t)((int)(atan2f((float)own[0][2], cy) * unit) & 32767);
    pc->rot[part][2] = (int16_t)((int)(atan2f((float)-own[0][1], (float)own[0][0]) * unit) & 32767);
}

static void piece_spin(const Model *m, Piece *pc)
{
    pc->spin--;
    for (int b = 0; b < m->header->num_bones && b < 32; b++) // each one that came off, not those on it
        if ((pc->mask >> b & 1) && (m->bones[b].parent < 0 || !(pc->mask >> m->bones[b].parent & 1)))
            piece_spin_part(m, pc, b);
}

// A spider's part drops off, 100 a tick out behind it, 30 faster down each. The spider may hang on a
// wall or the ceiling: the piece keeps the part's own turn in the room, those above it none.
void spider_drop_part(Enemy *e, int part)
{
    const Model *m = &types[e->type].model;
    const float unit = 32768.0f / 6.2831853f; // Rx * Ry * Rz taken apart, as piece_spin_part
    if (part >= m->header->num_bones || part >= POSE_BONES || (e->dark_parts >> part & 1))
        return;
    Piece *pc = drop_parts(e, 0, (int16_t)((e->dir + 16384) & 32767), 100, 0, 30);
    GmMtx w = part_matrix(e, part);
    int32_t at[3];
    int inside;
    float cy = sqrtf((float)(w.r[0][0] * w.r[0][0] + w.r[0][1] * w.r[0][1]));
    memset(pc->rot, 0, sizeof(pc->rot));
    memset(pc->ofs, 0, sizeof(pc->ofs));
    chain_point(m, &pc->rot[0][0], POSE_BONES, pc->ofs, part, NULL, at);
    pc->rot[part][0] = (int16_t)((int)(atan2f((float)-w.r[1][2], (float)w.r[2][2]) * unit) & 32767);
    pc->rot[part][1] = (int16_t)((int)(atan2f((float)w.r[0][2], cy) * unit) & 32767);
    pc->rot[part][2] = (int16_t)((int)(atan2f((float)-w.r[0][1], (float)w.r[0][0]) * unit) & 32767);
    pc->dir = 0;
    pc->x = w.t[0] - at[0];
    pc->y = w.t[1] - at[1];
    pc->z = w.t[2] - at[2];
    if (off_floor(e))
        pc->floor = game_effect_floor(w.t[0], w.t[1], w.t[2], &inside);
    pc->mask = 1u << part;
    e->dark_parts |= pc->mask;
    piece_lies(pc, e);
}

// a dropped part falls until its lowest joint is near the floor
static int piece_at_wall(const Model *m, const Piece *pc) // the first part of it (box flag 0x2000)
{
    int n, b = __builtin_ctz(pc->mask | 1u << 31);
    int32_t t3[3];
    if (b >= m->header->num_bones)
        return 0;
    chain_point(m, &pc->rot[0][0], POSE_BONES, pc->ofs, b, NULL, t3);
    const RoomBox *boxes = game_room_boxes(&n);
    for (int k = 0; k < n; k++)
        if (box_near(&boxes[k], pc->x + t3[0], pc->z + t3[2], 100, level_bit(pc->y + pc->drop + t3[1]), 0x2000))
            return 1;
    return 0;
}

void pieces_reset(void)
{
    memset(pieces, 0, sizeof(pieces));
    part_tint_count = 0;
}

void pieces_tick(void)
{
    for (int i = 0; i < MAX_ENEMIES; i++) {
        Piece *pc = &pieces[i];
        if (!pc->on || pc->landed)
            continue;
        const Enemy *e = &enemies[i];
        if (!e->active) {
            pc->on = 0;
            continue;
        }
        const Model *m = &types[e->type].model;
        if (pc->spin)
            piece_spin(m, pc);
        int32_t low = INT32_MIN;
        for (int b = 0; b < m->header->num_bones && b < 32; b++)
            if (pc->mask >> b & 1) {
                int32_t t3[3];
                chain_point(m, &pc->rot[0][0], POSE_BONES, pc->ofs, b, NULL, t3);
                if (pc->y + t3[1] > low)
                    low = pc->y + t3[1];
            }
        if (low == INT32_MIN) {
            pc->landed = 1;
            continue;
        }
        if (pc->held) {
            if (!(--pc->held & 3))
                game_blood(0, pc->x, low, pc->z, (int16_t)(rnd() * 128 & 32767), 10, pc->floor);
            continue;
        }
        pc->x += pc->vx;
        pc->z += pc->vz;
        pc->drop += pc->fall_v;
        pc->fall_v += pc->grav;
        // a wall within 100 turns it back at a quarter of its speed (0x80028124)
        if (pc->goes && (pc->vx || pc->vz) && piece_at_wall(m, pc)) {
            pc->vx = (int16_t)(-pc->vx / 4);
            pc->vz = (int16_t)(-pc->vz / 4);
        }
        int32_t rest = pc->floor - 80; // a joint lies about this high
        if (low + pc->drop >= rest) { // bounces twice at a quarter (0x8002802c)
            pc->drop = rest - low;
            pc->fall_v = -pc->fall_v / (pc->half ? 2 : 4);
            pc->vx /= 4;
            pc->vz /= 4;
            if (pc->goes) { // blood each time (0x80028084), the second time it is gone
                game_enemy_effect(0, is_spider(e) ? 24 : 0, pc->x, pc->floor, pc->z, 0x7D0 / 64, rnd() << 4); // obj+0 0xc00000
                if (pc->goes++ == 2)
                    pc->on = 0;
            } else if (!pc->bounces--) {
                pc->landed = 1;
            }
        }
    }
}

// parts_set (scd_op_6e, 0x80051d4c, jump table 0x80010ee0): pad, part, field, u16 value into the
// part's record (172 bytes each from obj+0x198). Field 0 is its colour red | green << 8 (+0x70),
// 1 blue (+0x72): the GPU colour of its polygons, 0x80 as it is; rooms 106, 112 and 201 fade
// figures with it, 702 shows Ada as a shadow. Field 2 is the low half of its flags (+0), of which
// the scripts switch bit 0, drawn or not: 201 takes the licker outside the window away part by
// part. Fields 3-6 (the flags' high half, its turn +0x68..) are used by no room of disc 1.
void enemy_part_set(int slot, int part, int field, int value)
{
    if (slot == 0xFF)
        slot = PARTNER_SLOT;
    if (slot < 0 || slot >= MAX_ENEMIES || part < 0 || part >= 32)
        return;
    Enemy *e = &enemies[slot];
    if (field == 2)
        e->parts_off = value & 1 ? e->parts_off & ~(1u << part) : e->parts_off | 1u << part;
    if (field > 1 || part >= TINT_PARTS)
        return;
    if (!e->tint) {
        int k = 0;
        while (k < part_tint_count && part_tints[k].slot != slot)
            k++;
        if (k == (int)(sizeof(part_tints) / sizeof(part_tints[0])))
            return;
        if (k == part_tint_count)
            part_tint_count++;
        part_tints[k].slot = (uint8_t)slot;
        memset(part_tints[k].rgb, 128, sizeof(part_tints[k].rgb));
        e->tint = (uint8_t)(k + 1);
    }
    uint8_t *rgb = part_tints[e->tint - 1].rgb[part];
    if (field == 0) {
        rgb[0] = value & 0xFF;
        rgb[1] = value >> 8 & 0xFF;
    } else {
        rgb[2] = value & 0xFF;
    }
}
