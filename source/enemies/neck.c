// re2ds - heads that turn to what they look at.
//
// Modes (table 0x800111e0) as obj+0x1c0 bits, always with 0x80: 0 -> 0x12
// (the head as the animation has it), 1 -> 0x04 (looks at a point, or with
// p[1] = 0x8000 at character p[0]), 2 -> 0x08 (p[1] / p[2]: a fixed turn from
// the facing and up / down), 3 -> 0x2a (nods p[0] times), 4 -> 0x58 (shakes
// its head p[0] times), 5 -> 0x04 at a character (p[0] 1 Leon, 2 the partner,
// else enemy p[1]), 6 -> 0 (looks about on its own again). Bit 1: no turn at
// all. Speeds: bytes 8 / 9 (else 0x60 a frame); clamps 0x200 / 0x138.
#include <math.h>
#include <nds.h>
#include <stdint.h>
#include <stdlib.h>

#include "neck.h"
#include "enemy.h"
#include "game.h"
#include "kinds.h"
#include "pose.h"
#include "state.h"

#define NECK_CLAMP_Y 0x200
#define NECK_CLAMP_Z 0x138
#define NECK_DEFAULT_SPEED 0x60
#define NECK_AT_CHARACTER (-32768)

void neck_set(Neck *n, const uint8_t *ins)
{
    static const uint8_t bits[7] = { 0x12, 0x04, 0x08, 0x2a, 0x58, 0x04, 0x00 };
    int mode = ins[1] < 7 ? ins[1] : 6;
    n->mode = mode == 6 ? 0 : 0x80 | bits[mode];
    for (int k = 0; k < 3; k++)
        n->p[k] = (int16_t)(ins[2 + 2 * k] | ins[3 + 2 * k] << 8);
    if (mode == 5) { // 0x800532a8: the character's number
        n->p[0] = n->p[0] == 1 ? 0 : n->p[0] == 2 ? 1 : n->p[1] + 2;
        n->p[1] = NECK_AT_CHARACTER;
    }
    n->speed[0] = ins[8];
    n->speed[1] = ins[9];
}

static int neck_angle(int a) { return ((a + 2048) & 4095) - 2048; }
static int neck_clamp(int v, int m) { return v > m ? m : v < -m ? -m : v; }

void neck_step(Neck *n, const int32_t head[3], int body, const int anim[2])
{
    if (!(n->mode & 0x80) || (n->mode & 1))
        return;
    int rel[2] = { 0, 0 }; // the head's turn from the facing / up-down wanted
    int32_t t[3];
    if ((n->mode & 4) && (n->p[1] != NECK_AT_CHARACTER || game_character_head(n->p[0], t))) {
        if (n->p[1] != NECK_AT_CHARACTER) {
            t[0] = n->p[0];
            t[1] = n->p[1];
            t[2] = n->p[2];
        }
        float dx = (float)(t[0] - head[0]), dz = (float)(t[2] - head[2]);
        int yaw = (int)(atan2f(-dz, dx) * 4096.0f / 6.2831853f);
        int up = (int)(atan2f((float)(head[1] - t[1]), sqrtf(dx * dx + dz * dz)) * 4096.0f / 6.2831853f);
        rel[0] = neck_angle(yaw - body);
        rel[1] = -up;
    }
    if (n->mode & 8) {
        rel[0] = n->p[1];
        rel[1] = n->p[2];
    }
    if (n->mode & 0x40) { // shaking: p[1] goes from one side to the other
        if (!n->p[2]) {
            n->p[2] = 1;
            n->p[1] = NECK_CLAMP_Y - 128;
        }
        rel[0] = n->p[1];
    }
    if (n->mode & 0x20) { // nodding: p[1] between down and level
        if (!n->p[2]) {
            n->p[2] = 1;
            n->p[1] = NECK_CLAMP_Z;
        }
        rel[1] = n->p[1];
    }
    int want[2];
    want[0] = (n->mode & 2) ? 0 : neck_angle(neck_clamp(neck_angle(rel[0]), NECK_CLAMP_Y) - anim[0]);
    want[1] = (n->mode & 0x10) ? 0 : neck_angle(neck_clamp(neck_angle(rel[1]), NECK_CLAMP_Z) - anim[1]);
    for (int k = 0; k < 2; k++) {
        int speed = n->speed[k] ? n->speed[k] : NECK_DEFAULT_SPEED;
        int d = neck_angle(want[k] - n->turn[k]);
        n->turn[k] += neck_clamp(d, speed);
        int there = abs(d) <= speed;
        if (there && k == 0 && (n->mode & 0x40)) {
            n->p[1] = -n->p[1];
            if (--n->p[0] <= 0)
                n->mode = 0x92;
        }
        if (there && k == 1 && (n->mode & 0x20)) {
            n->p[1] = n->p[1] ? 0 : NECK_CLAMP_Z;
            if (--n->p[0] <= 0)
                n->mode = 0x92;
        }
    }
}

void enemy_neck_set(int slot, const uint8_t *ins)
{
    if (slot == 0xFF)
        slot = PARTNER_SLOT;
    if (slot >= 0 && slot < MAX_ENEMIES && enemies[slot].active)
        neck_set(&enemies[slot].neck, ins);
}

// the head part's place of a character (a scene looks at it)
int enemy_head_point(int slot, int32_t out[3])
{
    return enemy_look_point(slot == 0xFF ? PARTNER_SLOT : slot, &out[0], &out[1], &out[2]);
}

// a person's head turned as the scene wants it (people only: their part 8 is the head)
void enemy_neck_tick(Enemy *e)
{
    if (!(e->neck.mode & 0x80)) {
        for (int k = 0; k < 2; k++) // back to the animation's head
            e->neck.turn[k] -= neck_clamp(e->neck.turn[k], NECK_DEFAULT_SPEED);
        return;
    }
    if (!is_person(e) || types[e->type].model.header->num_bones <= BONE_HEAD)
        return;
    if (!e->pose_valid)
        update_pose(e);
    int32_t head[3];
    bone_point(e, BONE_HEAD, NULL, &head[0], &head[1], &head[2]);
    int anim[2] = { e->pose_rot[BONE_HEAD][1] / 8, e->pose_rot[BONE_HEAD][2] / 8 };
    neck_step(&e->neck, head, e->dir / 8 + e->pose_rot[0][1] / 8, anim);
}
