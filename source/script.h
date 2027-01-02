// re2ds - interpreter for the RE2 room scripts (SCD bytecode).
//
// Each room has an init script (runs to completion on entry) and a main
// script whose function 0 starts as thread 0; more threads are started with
// EVT_EXEC or by event AOTs. Threads run once per game tick until they yield
// (sleep, evt_next, end of a loop iteration, message) or end.
//
// Block semantics (checked against all rooms with tools/scd_disasm.py --check):
//   if:    length from the end of the instruction; points past the else
//          instruction (into the else body) or past the endif.
//   else:  length from the start of the instruction to the end of the else body.
//   while: conditions follow the instruction, length points past ewhile.
//   do:    body, edwhile, then the conditions; length points past them.
//   for, switch, case: length from the end of the instruction.
//   Instructions of odd length are padded with a 0 byte (= nop).
#pragma once

#include <stdint.h>

#include "assets.h"

#define NUM_AOTS 32
#define NUM_FLAG_ARRAYS 64     // flag arrays (ck / set), 256 bits each
#define NUM_VARS 64            // script variables (cmp / save / calc)

// AOT (area of trigger) types = the "id" byte of aot_set and friends
enum {
    SCE_AUTO = 0,
    SCE_DOOR = 1,
    SCE_ITEM = 2,
    SCE_NORMAL = 3,
    SCE_MESSAGE = 4,
    SCE_EVENT = 5,
    SCE_FLAG_CHG = 6,          // sets flag data[0]:data[2] = data[4] (handler 0x8004e168)
    SCE_WATER = 7,             // s16 data[0]: the water's surface (0x8004e1d4: obj+0x10c)
    SCE_SAVE = 9,              // typewriter
    SCE_ITEMBOX = 10,
    SCE_DAMAGE = 11,           // hurt kind data[0], damage data[2] (0x8004e61c)
    SCE_STATUS = 12,           // opens the status screen (0x8004e794)
    SCE_DRAWER = 13,           // a desk locked with the small key: lock, item AOT, camera (0x8004e7d4)
    SCE_TERMINAL = 14,         // a computer: data[0] | data[2] << 4 picks the program (0x80036a90)
};

// Script variables the engine keeps up to date
#define VAR_AOT_FRONT 0        // the AOT whose area the point before Leon is in (SAT 0x20)
#define VAR_AOT_HERE 1         // ... Leon himself is in (SAT 0x40)
#define VAR_ITEM_USED 2        // the item USEd on the status screen (0x800cc3ec)
#define VAR_STAGE 0x18         // current stage, 0-based (0x800cc418) ...
#define VAR_ROOM 0x19          // ... and room
#define VAR_CUT 0x1A           // current camera (room 102 waits for it to open the gate)
#define VAR_ROOM_OLD 0x1B      // where Leon came from: stage (1-based) << 8 | room, -1 in a new game, 255 in a loaded one
#define VAR_CUT_OLD 0x1C       // the camera before (0x800cc420)
#define VAR_RND 0x1D           // a random number, new every frame and on sce_rnd

#define VAR_PLAYER_TYPE 0x20   // who is played (0 Leon, 0x0E Ada, ...); taken over at the next door

// Flag arrays with a known meaning
#define FLAG_EXTRA_MODE 1, 6   // The 4th Survivor or The To-fu Survivor (0x800c77d4 & 0x02000000)
#define FLAGS_LOCKS 31         // 0x800cc630: door lock n is open (n = key id & 0x3F)
#define FLAGS_ITEM_PICKED 8    // bit n set = item AOT with picked index n taken, stages 1-4 ...
#define FLAGS_ITEM_PICKED_5 34 // ... and from stage 5 on, which counts anew (0x800512e4, 0x80051418)
#define FLAGS_ITEM_USABLE 10   // bit n set = item n can be USEd here (SCE_FLAG_CHG, every frame)
#define FLAGS_DRAWER 63        // DS: desks unlocked (the PS1 keeps them with the doors' locks, 0x800cc630)
#define FLAGS_MASKS 13         // arrays 13-28: camera 0-15's mask groups shown (MaskQuad.group);
#define MASK_CAMERAS 16        // all set on room entry (0x8004f6c4), the room scripts clear some

typedef struct {
    uint8_t active;
    uint8_t type;              // SCE_*
    uint8_t sat;               // AOT_SAT_* (formats.h)
    uint8_t floor;
    int16_t x[4], z[4];        // trigger quad
    uint8_t data[18];          // type specific, see below
    uint8_t inside;            // player was inside last tick (auto triggers fire on entry)
    uint8_t super;             // AOT_ON_*: the quad goes with an object or a body
} Aot;
#define AOT_ON_OBJECT 0x80     // + its number: the shelves of 112, the cage of 20D
#define AOT_ON_BODY 0xC0       // + 0 the player, 1 the partner, 2 + n enemy n: what the dead carry
// data layout:
//   door:    int16 next x, y, z, dir (RE2 units); u8 stage (0-based), room,
//            camera, floor, texture, door type, knock, key id, key type
//   item:    u16 item id, amount, picked flag index; u8 model, act
//   message: u8 message id, ...
//   event:   u8 thread, ?, opcode (0x18 = gosub), function, ...

extern Aot aots[NUM_AOTS];

// Instruction sizes in bytes (opcode included), 0 = unknown; shared with the
// door program player (door.c)
extern const uint8_t scd_op_size[256];

// Engine hooks, implemented in main.c
void game_show_message(const char *text);   // pauses play until closed
void game_aot_on(int n);                     // aot_on: runs AOT n as if Leon had used it
int game_busy(void);                         // a terminal runs: scripts and play wait
int game_message_open(void);
void game_background_scroll(int rows);     // sce_scr_move: the pan of rooms 200 and 216, 0..240
void game_cut_change(int cam);             // force a camera
void game_set_player_pos(int32_t x, int32_t y, int32_t z);
void game_set_player_dir(int16_t dir_re2);
void game_set_box_flag(int box, int flag);  // sca_id_set: collision box on/off
// se_on: bank 0 = core/door, 2 = room (sound/<rdt>.bin), 3 = ?, 4 = weapon
// (FUN_80057364: tables 0x800d36c0[bank])
void game_se_on(const uint8_t *ins); // the 12-byte se_on instruction
void game_bgm_control(int id, int op, int type, int left, int right);
void game_bgmtbl_set(int stage, int room, int main, int sub); // a room's music from now on
void game_item_get(int item, int count);  // sce_item_get: into the inventory, else the item box
int game_keys(int pressed);               // PS1 action bits held (0) / newly pressed (1): 0x01 up, 0x02 right,
                                          // 0x04 down, 0x08 left, 0x10 / 0x20 aim up / down, 0x40 fire, 0x80
                                          // action, 0x100 aim, 0x200 run, 0x1000 confirm, 0x2000 cancel
void game_object_super(int n, int parent, int part, const int16_t pos[3], const int16_t dir[3]); // super_set
void game_object_super_reset(int n, const int16_t dir[3]);
void game_super_on(int work, int index, const uint8_t *ins); // super_on: the work object put at a parent's point                                        // super_reset
void game_espr_on2(const uint8_t *ins, int is_3d);   // sce_espr_on2 / sce_espr3d_on2
void game_espr_kill2(int handle);                // sce_espr_kill2
void game_espr_task(int kind, int index); // sce_espr_task
void game_mirror_set(const uint8_t *ins);  // mirror_set
int game_player_poisoned(void);                  // poison_ck
void game_player_cure(void);                     // poison_clr
int game_sight_blocked(int32_t x0, int32_t y0, int32_t z0, int32_t x1, int32_t y1, int32_t z1); // a room box between
void game_shake(int x, int y);                   // sce_shake_on
void game_lines_begin(void);                     // 0x77-0x79: rows of the picture shifted sideways
void game_line(int row, int x);                  // row 0..239, x PS1 pixels (< 0: to the left)
void game_lines_end(void);
void game_neck_set(int work, int index, const uint8_t *ins); // plc_neck
uint8_t *game_light_record(int cam); // the room light table's record of a camera (-1: the shown one), or NULL
void game_enemy_part_set(int slot, int part, int field, int value); // parts_set
void game_enemy_part_fx(int slot, const uint8_t *ins, int drop); // sce_parts_bomb (0) / sce_parts_down (1)
void game_fade_set(int n, int kind, int step);   // sce_fade_set
void game_fade_adjust(int n, int level);         // sce_fade_adjust
void game_player_heal(int item, int amount);     // plc_heal (and the status screen's herbs)
void game_map_hint(int n);                       // st_map_hint: the map shows a room to go to (1-4)
void game_partner_hp(int hp);                    // scd_op_89: the partner's HP (and the kept one)
void game_movie(int n);                     // movie_on: plays movie table entry n
// sce_em_set: enemy / character in slot `slot` (enemy.c)
// voice: kind of voice (byte 7), picks the enemy sound set of the room
void game_spawn_enemy(int slot, int type, int flags, int voice, int x, int y, int z, int dir_re2);
void game_enemy_motion(int slot, int motion, int ctr); // sce_em_set's motion, control word
void game_enemy_skin(int slot, int model);            // sce_em_set's model byte (obj+0x1cf)
// kage_set: an enemy's shadow - the colour the PS1 subtracts (r, g, b),
// size along / across its facing, offset from its body (enemies/shadow.c)
void game_enemy_shadow(int slot, int r, int g, int b, int w, int h, int ox, int oz);
void game_cut_be_set(int cam, int n, int on); // cut_be_set: a camera zone on / off
// enemy object members for the room scripts (member_set / member_copy /
// member_cmp after work_set 3): 0 if the member is not modelled
int game_enemy_member(int slot, int member, int *value);
void game_enemy_member_set(int slot, int member, int value);
// the same for Leon (work_set 1): 0x0B-0x0D position, 0x0F facing
int game_player_member(int member, int *value);
void game_player_member_set(int member, int value);
// plc_* commands (plc.h) for the work object: type 1 = Leon, 3 = enemy index;
// 0 if there is no such object to take it
int game_plc(int work_type, int index, const uint8_t *ins);
// xa_on: voice clip n of the stage (kind 0) or of the common table (kind 1)
void game_voice(int kind, int n);
void game_voice_volume(int v);   // xa_vol
void game_music_scale(int percent); // scd_op_80
int game_voice_playing(void);  // wsleeping waits for it (PS1 0x800c77d4 & 0x20)
// obj_model_set: place model ins[1] of the room (the whole 38-byte instruction)
void game_object_set(const uint8_t *ins);
// an item AOT whose item is already taken: its model stays hidden
void game_object_hide(int model);
// work_set 4: members 0x0B-0x0D position, 0x0F facing of room object n
int game_object_member(int n, int member, int *value);
// sce_espr_on (the 16-byte instruction) / sce_espr_kill: room effect sprites
void game_espr_on(const uint8_t *ins);
void game_espr3d_on(const uint8_t *ins); // sce_espr3d_on at a world position (room 204's drops)
void game_espr_kill(int id, int type, int kind, int index);
// flr_set: the room's floor sound area n on / off (RoomFloorSound.floor & 0x80)
void game_floor_sound_set(int n, int on);
void game_object_member_set(int n, int member, int value);

void script_room_enter(const Room *room);   // resets AOTs/threads, runs init, starts main, all threads once
void script_tick(void);                      // ends with variables 0-2 back to -1
// After every frame's scripts (FUN_8004f484): variables 0-2 back to -1;
// flag array 10 is cleared before the next AOT check (aot_frame_reset)
void script_aot_frame_reset(void);
void script_set_var(int n, int value);
int script_get_var(int n);
void script_start_event(int function);      // run a main-script function as a new thread

int flag_get(int array, int bit);
void flag_set(int array, int bit, int value);

int cut_replace(int cam);                   // camera after cut_replace remapping
void script_camera_changed(int previous, int cam); // keeps cut_old and VAR_CUT current
int cut_auto_enabled(void);

// Leon's inventory: 8 slots, 10 with the side pack of room 214 (inventory_slots); item 0 = empty;
// count = quantity, or the rounds in a weapon (0 = empty gun, still there); ENDLESS = never used up
// (the rewards of the ending)
#define ENDLESS 0xFF
#define INV_PLAIN 8
#define INV_SLOTS 10                // the most there are
#define SIDE_PACK 8, 0x3F           // flag: Leon wears it
typedef struct {
    uint8_t item, count;
} InvSlot;
extern InvSlot inventory[INV_SLOTS];
int inventory_slots(void);          // how many there are now
extern int inventory_equipped;      // slot of the weapon in hand, -1 = none
// The weapons 0x0e-0x13 take two slots side by side, both with the same item: always the first ones,
// so that their halves are known from the order. The left one is the weapon's slot (its count, in hand).
int item_large(int item);
int item_max(int item);             // most in one slot: a weapon's magazine, a stack
int inventory_half(int slot);       // 0 one slot, 1 / 2 a large weapon's left / right
int inventory_left(int slot);       // the slot, or the left one of the two
int inventory_free(void);           // empty slots
// make WARN=1: what the scripts ask for and the port does not have goes to the emulator's debug
// output (stderr), once each.
#ifdef SCRIPT_WARN
void script_warn(int what, int a, int b); // what: 0 opcode a skipped, 1 / 2 member b of work type a read / set, 3 bank a silent
#else
#define script_warn(what, a, b) ((void)0)
#endif

int inventory_has(int item);
int inventory_add(int item, int amount); // 0 if there is no room
void inventory_remove(int item);
void inventory_use_one(int item);   // one off the stack
void inventory_clear(int slot);     // empty (both halves), the slots after it close up
void inventory_close_gaps(void);    // after an item was set to 0; what is in hand moves along
int inventory_exchange(int slot, InvSlot *box); // with a slot of the item box; 0 if there is no room
// Inventories of older saves: large weapons in one slot, gaps. What finds no room goes to rest.
int inventory_tidy(InvSlot rest[INV_SLOTS]);
void inventory_reset(void);

// Another player with things of their own (FUN_8006448c, at the door to the parts played as Ada):
// Leon's are put aside, and come back at the door to his next part. Kept in the save games.
// The types: 0-10 even Leon (with the side pack, the bandage, other clothes), 1-9 odd Claire
#define PLAYER_CLAIRE 0x01
#define PLAYER_HUNK 0x0C
#define PLAYER_TOFU 0x0D
#define PLAYER_ADA 0x0E
#define PLAYER_SHERRY 0x0F
#define ITEMS_PUT_ASIDE 4, 0x7F     // flag: Leon's things wait in the stash
typedef struct {
    InvSlot items[INV_PLAIN];
    int8_t equipped;
    uint8_t poison;                 // 0x800cc2af
    int16_t hp;                     // 0x800cc2ba
    InvSlot more[INV_SLOTS - INV_PLAIN]; // ... the side pack's (last: the save games of version 8)
} PlayerStash;
extern PlayerStash player_stash;
// At a door, before the new room (FUN_80046660): the scripts may have named another player in
// VAR_PLAYER_TYPE. Ada (rooms 305-307 and 404-410 of Leon's A) has her own things and full health,
// Leon gets his back. from: who is played; returns who is now.
int script_player_change(int from, int16_t *hp, uint8_t *poison);
int game_player_type(void);         // main.c: who is played now
int game_claire(void);              // ... Claire, in whatever clothes

// What a save game keeps of the scripts: every flag array and variable.
#define SCRIPT_STATE_SIZE (NUM_FLAG_ARRAYS * 32 + NUM_VARS * 2)
void script_state_get(uint8_t *out);
void script_state_set(const uint8_t *in);
void script_state_reset(void);      // a new game

// debug counters
extern int script_threads_running;
extern int script_room;             // its number in the stage
extern int script_stage;            // 0-based stage of the room (main.c sets it before script_room_enter)
static inline int flags_item_picked(void) { return script_stage < 4 ? FLAGS_ITEM_PICKED : FLAGS_ITEM_PICKED_5; }
extern int script_unknown_ops;
