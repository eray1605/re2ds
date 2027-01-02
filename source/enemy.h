// re2ds - enemies and other characters set by the room scripts (sce_em_set).
//
// Models come from tools/em2ds.py (model/emXX.bin, _tex.bin, _sets.bin).
// Zombies (docs/enemy-zombie.md) and dogs (docs/enemy-others.md) have their
// own behaviour; the other types still behave like zombies.
#pragma once

#include <stdint.h>

#include "assets.h"

// sce_em_set slots 0..31 like the PS1's 33 object slots (0x800c7a14; room
// 40B sets 24 cockroaches), plus the partner (Ada, Sherry: slot 0xff in the
// scripts, work_set 2), moved by the room scripts like the people
#define MAX_ENEMIES 33
#define PARTNER_SLOT 32
#define RBJ_SLOTS 16    // room animation sets exist for slots 0..15 (tools/rbj2ds.py)

void enemy_room_reset(void);   // frees all enemy models (room change)
void enemy_room_start(void);   // after the new room's scripts ran once: the motions they gave (0x80046e3c)
// the room's path zones (tools/blk2ds.py, kept by the caller), NULL if none
void enemy_set_zones(const void *data);
// the room's own animations for the enemy in slot (RBJ, tools/rbj2ds.py), NULL if none
void enemy_set_room_set(int slot, const Model *set);
// plc_* script commands for the enemy in slot (plc.h)
int enemy_plc(int slot, const uint8_t *ins); // 0: no enemy in slot
// sce_em_set: slot, type (0x10.. ), flags (bytes 4..5: variant | status << 8),
// position, facing (RE2 units)
// voice: kind of voice (byte 7), see enemy_sound_set
void enemy_spawn(int slot, int type, int flags, int voice, int32_t x, int32_t y, int32_t z, int16_t dir_re2);
// after the room's spawns: index of its enemy sound set (sound/enemNN.bin)
// from the voice kind pairs of sound/enem_pairs.bin, -1 if none
int enemy_sound_set(const uint8_t *pairs);
// sce_em_set's motion and control word: what the object starts with when the
// room starts (enemy_room_start)
void enemy_set_motion(int slot, int motion, int ctr);
void enemy_set_skin(int slot, int model); // sce_em_set's model byte: zombie clothes
void enemy_set_shadow(int slot, int r, int g, int b, int w, int h, int ox, int oz); // kage_set
void enemy_shadow_init(void);   // the shadow texture, before the enemies' (VRAM)
void enemy_player_shadow(int32_t x, int32_t y, int32_t z, int16_t dir, int pool); // Leon's, after the bodies

#define NOISE_WALK 0x02
#define NOISE_RUN 0x04
typedef struct {
    int32_t x, y, z;
    int16_t dir;                // DS units
    int noise;                  // NOISE_*
    int pressed;                // a key went down since the last tick (struggling free)
    int can_grab;               // walks or stands under control (not climbing, not held)
    int held;                   // an enemy holds or throws him
    int aiming;                 // has his weapon raised (player state 5)
    int hurt;                   // plays a hurt move (an enemy's second blow may still land)
    int swatted;                // ... staggers from a tentacle's blow (the last Birkin may still bite)
    int dead;
    int hp;
    int partner;                // the partner (enemies/partner.c builds it for the spiders and dogs)
} EnemyTarget;
void enemy_tick(const EnemyTarget *player); // once per game tick

// How an enemy throws Leon (main.c, game_player_flung): slides with one move at speed (along his
// facing), changing by ease for four ticks and by step after, then the other move
typedef struct { int16_t slide, land, speed, ease, step; } PlayerFling;
int enemy_grabbing(void);       // a zombie holds Leon
// The partner's health (0x800cc780): kept while she is away, 0 at a new game,
// 200 from room 410 on (scd_op_89); her object takes it while she follows Leon
void enemy_partner_hp_set(int hp, int poison); // ... and her poison (0x800cc77f bit 0)
int enemy_partner_hp(void);
int enemy_partner_poisoned(void);
int enemy_partner_afraid(void); // Sherry stays behind, crouching: no door opens
int enemy_partner_sherry(void); // it is Sherry, not Ada
int enemy_partner_died(void);   // she was killed: the death sequence (0x800c77b4 & 0x04000000)
#define NOISE_SHOT 0x01
// auto-aim: nearest living enemy Leon sees within range (0 = any); -1 none
int enemy_aim_target(int32_t x, int32_t y, int32_t z, int range, int32_t *tx, int32_t *tz);
// ... and another one after the target from, in front of him (dir in DS units)
int enemy_aim_change(int from, int32_t x, int32_t y, int32_t z, int16_t dir, int32_t *tx, int32_t *tz);
// what Leon's head turns to, seen from his head (x, y, z) facing dir: the
// nearest standing one within range and +-cone (RE2 units) of dir, else the
// nearest lying one; -1 none
int enemy_look_target(int32_t x, int32_t y, int32_t z, int16_t dir, int range, int cone);
// the point of it his head turns to; 0 when it is gone
int enemy_look_point(int slot, int32_t *x, int32_t *y, int32_t *z);
// shot toward dir (FUN_8003dd8c): the weapon's boxes and heights by aim, AIM_*, Leon's aim posture
// (zombies on the ground are only hit aiming down); returns the enemy hit or -1
#define AIM_STRAIGHT 0
#define AIM_UP 1
#define AIM_DOWN 2
int enemy_hit(int32_t x, int32_t y, int32_t z, int16_t dir, int range, int weapon, const uint16_t damage[3], int aim);
// ... by a box at a point (FUN_800439f0: knife, flames, rocket): from, length, half width along dir
#define HIT_ALL 1               // every one it meets, else the first
#define HIT_HEIGHT 2            // the legs when it meets it low
#define HIT_LEVEL 4             // the legs when it is on Leon's floor
#define HIT_MIDDLE 8            // the damage from the middle distance (the flags' upper four bits)
#define HIT_FAR 16              // ... from far
int enemy_hit_box(const int32_t at[3], int16_t dir, const int16_t box[3], int weapon, int flags, int aim);
// Claire's weapons: whom a shot would hit, the middle of an enemy, whom a bolt turns to and where it sticks
int enemy_in_shot(int32_t x, int32_t y, int32_t z, int16_t dir, int weapon, int aim);
int enemy_middle(int slot, int32_t out[3]);
int enemy_bolt_target(const int32_t at[3], int16_t dir, int reach);
int enemy_near_part(int slot, const int32_t at[3]);
// room script access (work_set 3): member 7 = flags; 0 if unknown
int enemy_member_get(int slot, int member, int *value);
void enemy_member_set(int slot, int member, int value);
// reserve_*: GX RAM still needed after the enemies (the effects; the masks come first)
void enemy_draw(int reserve_vertices, int reserve_polygons);
void enemy_draw_clinging(int bone); // the cockroaches on this part of Leon's, in its matrix
int enemy_count(void);
// player collision with enemies (walls are checked in main.c)
int enemy_rocket_fired(int32_t x, int32_t z, int16_t dir); // 1: the end of the second tyrant begins
// obj+0 of a character, which the room scripts change (member 0, its upper half member 1)
#define CHAR_NO_BODY 0x0002     // walks through the others, they through it (0x80032914)
#define CHAR_STAYS 0x0004       // the others do not push it away (0x80032930)
#define CHAR_NO_WALLS 0x0008    // walls do not stop it (0x8003323c)
#define CHAR_NO_SHADOW 0x0400   // (0x80025e00)
#define CHAR_HI_HIDDEN 0x0008   // not drawn (0x8002679c)
int enemy_blocks_player(int32_t from_x, int32_t from_z, int32_t x, int32_t z);
// main.c: draws the room objects part bone of character who carries (0 Leon, 1 the partner, 2 + slot)
void game_draw_attached(int who, int bone);
int enemy_part_point(int slot, int bone, const int32_t local[3], int32_t out[3]);
void enemy_part_bomb(int slot, const uint8_t *ins); // sce_parts_bomb: the part bursts
void enemy_part_down(int slot, const uint8_t *ins); // sce_parts_down: the part drops off
void enemy_part_set(int slot, int part, int field, int value); // parts_set

// plc_neck (scd_op_41, 0x800531d8) and the head turn it drives (FUN_80017160):
// mode = obj+0x1c0 (0x80 | the bits of the scene's mode; 0 = looking about on
// its own), p = obj+0x170/2/4, speed = the neck part's +0xa4/+0xa5, turn = its
// +0x98/+0x9a (RE2 units, added to the head's y / z turn).
typedef struct {
    uint8_t mode;
    uint8_t speed[2];
    int16_t p[3];
    int16_t turn[2];
} Neck;
void neck_set(Neck *n, const uint8_t *ins);
// one tick of a scene's head turn: head = the head part's place, body = the
// facing (RE2 units) incl. the root's turn, anim = the head's own y / z turn
void neck_step(Neck *n, const int32_t head[3], int body, const int anim[2]);
void enemy_neck_set(int slot, const uint8_t *ins);
int enemy_head_point(int slot, int32_t out[3]);
// an enemy stands in the box (middle, half sizes): a pushed room object stops
int enemy_in_box(int32_t cx, int32_t cy, int32_t cz, int32_t hx, int32_t hy, int32_t hz);
extern int enemy_spawn_calls, enemy_last_error;
extern int enemy_jumps, enemy_jump_max, enemy_toggles; // moves > 200 per tick, largest, draw on/off while visible

void model_gx_cost(const Model *m, int *vertices, int *polygons);
// a mesh 0 that bends over several parts (tools/em2ds.py: Ada, Leon's clothes 0x0A): its matrices
// for the pose (DS units), stored for the display list; to be called in the character's frame
void model_skin(const Model *m, const uint8_t *skin, const int32_t (*rot)[3], const int32_t ofs[3]);
int model_skin_ok(const Model *m, const uint8_t *skin, uint32_t size);
void enemy_debug_print(int tick);   // host tests only
int enemy_skin_fades(void);     // Marvin's (0x4a) turns into a zombie's just now
