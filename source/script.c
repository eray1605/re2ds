// re2ds - interpreter for the RE2 room scripts (see script.h).
#include <stdlib.h>
#include <math.h>
#include <string.h>

#include "script.h"
#include "enemy.h"
#include "plc.h"

#define NUM_THREADS 12
#define MAX_BLOCKS 16
#define MAX_CALLS 8
#define BUDGET 2000            // instructions per thread and tick (guards endless loops)

// Instruction sizes in bytes, opcode included (OpenBiohazard2 fileio/rdt_scd.go);
// 0 = unknown opcode.
const uint8_t scd_op_size[256] = {
    [0] = 1, [1] = 1, [2] = 1, [3] = 4, [4] = 4, [5] = 2, [6] = 4, [7] = 4, [8] = 1, [9] = 4,
    [10] = 3, [11] = 1, [12] = 1, [13] = 6, [14] = 2, [15] = 4, [16] = 2, [17] = 4, [18] = 2,
    [19] = 4, [20] = 6, [21] = 2, [22] = 2, [23] = 6, [24] = 2, [25] = 2, [26] = 2, [29] = 4,
    [32] = 1, [33] = 4, [34] = 4, [35] = 6, [36] = 4, [37] = 3, [38] = 6, [39] = 4, [40] = 1,
    [41] = 2, [42] = 1, [43] = 6, [44] = 20, [45] = 38, [46] = 3, [47] = 4, [48] = 1, [49] = 1,
    [50] = 8, [51] = 8, [52] = 4, [53] = 3, [54] = 12, [55] = 4, [57] = 8, [58] = 16, [59] = 32,
    [60] = 2, [61] = 3, [62] = 6, [63] = 4, [64] = 8, [65] = 10, [66] = 1, [67] = 4, [68] = 22,
    [70] = 10, [71] = 2, [72] = 16, [75] = 3, [76] = 5, [77] = 22, [78] = 22, [80] = 4,
    [81] = 6, [82] = 6, [83] = 6, [84] = 22, [87] = 8, [88] = 4, [89] = 4, [90] = 2, [91] = 2,
    [92] = 3, [93] = 2, [94] = 2, [95] = 2, [96] = 14, [97] = 4, [98] = 2, [99] = 1,
    [100] = 16, [101] = 2, [102] = 1, [103] = 28, [104] = 40, [105] = 30, [106] = 6,
    [107] = 4, [108] = 1, [109] = 4, [110] = 6, [111] = 2, [122] = 16, [123] = 16,
    // missing in OpenBiohazard2: read from the PS1 handlers (jump table
    // 0x8009f560, 138 entries; each advances thread+0x1c by its size).
    // 0x1b (a loop block) is still left out.
    [28] = 1, [56] = 3, [69] = 5, [73] = 8, [74] = 2, [79] = 4, [85] = 6, [86] = 4,
    [112] = 1, [113] = 1, [114] = 16, [115] = 8, [116] = 4, [117] = 22, [118] = 3, [119] = 4,
    [120] = 6, [121] = 1, [124] = 6, [125] = 6, [126] = 6, [127] = 6, [128] = 2, [129] = 3,
    [130] = 3, [131] = 1, [132] = 2, [133] = 6, [134] = 1, [135] = 1, [136] = 3, [137] = 1,
};

enum {
    OP_NOP = 0, OP_EVT_END = 1, OP_EVT_NEXT = 2, OP_EVT_CHAIN = 3, OP_EVT_EXEC = 4, OP_EVT_KILL = 5,
    OP_IF = 6, OP_ELSE = 7, OP_ENDIF = 8, OP_SLEEP = 9, OP_WSLEEP = 11, OP_WSLEEPING = 12,
    OP_FOR = 13, OP_NEXT = 14, OP_WHILE = 15, OP_EWHILE = 16, OP_DO = 17, OP_EDWHILE = 18,
    OP_SWITCH = 19, OP_CASE = 20, OP_DEFAULT = 21, OP_ESWITCH = 22, OP_GOTO = 23, OP_GOSUB = 24,
    OP_RETURN = 25, OP_BREAK = 26, OP_WORK_COPY = 29, OP_CK = 33, OP_SET = 34, OP_CMP = 35, OP_SAVE = 36,
    OP_COPY = 37, OP_CALC = 38, OP_CALC2 = 39, OP_SCE_RND = 40, OP_CUT_CHG = 41, OP_SCR_MOVE = 109, OP_CUT_OLD = 42,
    OP_MESSAGE_ON = 43, OP_AOT_SET = 44, OP_OBJ_MODEL_SET = 45, OP_FLR_SET = 56, OP_SCE_ESPR_ON = 58, OP_SCE_ESPR_KILL = 76, OP_WORK_SET = 46, OP_SPEED_SET = 47, OP_ADD_SPEED = 48, OP_ADD_ASPEED = 49, OP_POS_SET = 50, OP_DIR_SET = 51,
    OP_MEMBER_SET = 52, OP_MEMBER_SET2 = 53, OP_SE_ON = 54, OP_SCA_ID_SET = 55, OP_DIR_CK = 57, OP_SCE_EM_SET = 68, OP_DOOR_AOT_SET = 59, OP_CUT_AUTO = 60, OP_MEMBER_COPY = 61, OP_MEMBER_CMP = 62,
    OP_AOT_RESET = 70, OP_AOT_ON = 71, OP_CUT_REPLACE = 75, OP_ITEM_AOT_SET = 78,
    OP_SCE_TRG_CK = 80, OP_SCE_BGM_CONTROL = 81, OP_KEEP_ITEM_CK = 94, OP_SCE_ITEM_LOST = 98, OP_SCE_ITEM_GET = 118, OP_LINES_BEGIN = 119, OP_LINE = 120, OP_LINES_END = 121, OP_AOT_SET_4P = 103, OP_DOOR_AOT_SET_4P = 104,
    OP_ITEM_AOT_SET_4P = 105, OP_PLC_MOTION = 63, OP_PLC_DEST = 64, OP_PLC_RET = 66, OP_PLC_FLG = 67, OP_PLC_ROT = 88,
    OP_PLC_CNT = 91, OP_PLC_STOP = 102, OP_XA_ON = 89, OP_XA_VOL = 95, OP_BGM_SCALE = 128,
    OP_SPLC_RET = 112, OP_SPLC_SCE = 113, OP_MIRROR_SET = 115, OP_MOVIE_ON = 111, OP_SCE_BGMTBL_SET = 87,
    OP_KAGE_SET = 96, OP_CUT_BE_SET = 97, OP_SCE_ESPR3D_ON = 84,
    OP_PLC_NECK = 65, OP_SUPER_SET = 72, OP_SUPER_RESET = 73, OP_SUPER_ON = 114, OP_SCE_SHAKE_ON = 92, OP_SCE_EM_POS_CK = 133, OP_PARTS_SET = 110,
    OP_SCE_ESPR_ON2 = 100, OP_SCE_ESPR_KILL2 = 101, OP_SCE_ESPR3D_ON2 = 117, OP_SCE_ESPR_TASK = 130,
    OP_SCE_KEY_CK = 79, OP_SCE_FADE_SET = 83, OP_WEAPON_CHG = 90, OP_SCE_FADE_ADJUST = 116,
    OP_LIGHT_POS_SET = 106, OP_LIGHT_KIDO_SET = 107, OP_LIGHT_COLOR_SET = 124, OP_LIGHT_POS_CAM_SET = 125,
    OP_LIGHT_KIDO_CAM_SET = 126, OP_LIGHT_COLOR_CAM_SET = 127, OP_SCE_PARTS_BOMB = 122,
    OP_SCE_PARTS_DOWN = 123,
    OP_SCE_AMMO_CMP = 129, OP_PLC_HEAL = 131, OP_POISON_CK = 134, OP_POISON_CLR = 135, OP_SCE_ITEM_LOST2 = 136,
    OP_PARTNER_HEAL = 137,
};

enum { B_IF, B_FOR, B_WHILE, B_DO, B_DOCOND, B_SWITCH };

// The light commands (handlers 0x800546b4 - 0x8005492c) change the room's
// light table in place (40 bytes a camera, tools/lit2ds.py); the next room
// loads it anew. Axis 11 / 12 / 13 picks x / y / z of a light's place.
static void light_place(int cam, int light, int axis, uint16_t v)
{
    uint8_t *L = game_light_record(cam);
    if (!L || light > 2 || axis < 11 || axis > 13)
        return;
    uint8_t *p = L + 16 + 6 * light + 2 * (axis - 11);
    p[0] = v & 0xFF;
    p[1] = v >> 8;
}

static void light_range(int cam, int light, uint16_t v)
{
    uint8_t *L = game_light_record(cam);
    if (!L || light > 2)
        return;
    L[34 + 2 * light] = v & 0xFF;
    L[35 + 2 * light] = v >> 8;
}

static void light_colour(int cam, int light, const uint8_t *rgb)
{
    uint8_t *L = game_light_record(cam);
    if (L && light <= 2)
        memcpy(L + 4 + 3 * light, rgb, 3);
}

typedef struct {
    uint8_t type;
    uint16_t start, end;       // block covers [start, end) of the code
    uint16_t loop;             // for: body start; docond: do body start
    uint16_t count;            // for: iterations left
} Block;

typedef struct {
    uint8_t active;
    const uint8_t *code;       // SCD block (function table + bytecode)
    uint16_t code_size;        // its bytes: a jump to the end ends the thread
    uint16_t pc;
    uint16_t sleep;
    uint8_t wait_message;
    uint8_t work_type;         // work_set: 1 = player, 3 = enemy, 4 = object
    uint8_t work_index;        // which enemy / object
    int16_t speed[12];         // speed_set: 0-2 position speed, 3-5 rotation speed (added by
                               // add_speed), 6-11 their accelerations (add_aspeed); thread+0x158
    int nblocks, ncalls;
    Block blocks[MAX_BLOCKS];
    struct {
        uint16_t pc;
        uint8_t nblocks;
    } calls[MAX_CALLS];
} Thread;

Aot aots[NUM_AOTS];
int script_threads_running;
int script_stage, script_room;
int script_unknown_ops;
int script_unknown_at = -1;   // diagnostics: op << 16 | pc of the last one

static Thread threads[NUM_THREADS];
static const Room *cur_room;
static uint8_t flags[NUM_FLAG_ARRAYS][32];
static int16_t vars[NUM_VARS];
static void script_rnd(void);
static uint8_t cam_map[32];
#define FLAG_CUT_HELD 1, 0x17   // no automatic cuts (0x800c77d4 & 0x100): cut_chg, scenes of the enemies
static uint8_t old_cam;         // the camera before the last cut of a script (0x800d0811): cut_old
InvSlot inventory[INV_SLOTS];
int inventory_equipped = -1;

static inline int16_t rd16(const uint8_t *p) { return (int16_t)(p[0] | p[1] << 8); }
static inline uint16_t ru16(const uint8_t *p) { return (uint16_t)(p[0] | p[1] << 8); }

static uint16_t function_start(const uint8_t *code, int n)
{
    uint16_t table_size = ru16(code);
    if (n < 0 || 2 * n >= table_size)
        return 0xFFFF;
    return ru16(code + 2 * n);
}

// ------------------------------------------------------------ flags, vars
int flag_get(int array, int bit)
{
    if (array < 0 || array >= NUM_FLAG_ARRAYS || bit < 0 || bit > 255)
        return 0;
    return (flags[array][bit >> 3] >> (bit & 7)) & 1;
}

void flag_set(int array, int bit, int value)
{
    if (array < 0 || array >= NUM_FLAG_ARRAYS || bit < 0 || bit > 255)
        return;
    if (value)
        flags[array][bit >> 3] |= 1 << (bit & 7);
    else
        flags[array][bit >> 3] &= ~(1 << (bit & 7));
}

int cut_replace(int cam) { return cam >= 0 && cam < 32 ? cam_map[cam] : cam; }
int cut_auto_enabled(void) { return !flag_get(FLAG_CUT_HELD); }

// The PS1 keeps the number (0x800cc2a8): the status screen sets it to 10 when it opens with the
// flag set (0x80063fc4), whoever is played.
int inventory_slots(void) { return flag_get(SIDE_PACK) ? INV_SLOTS : INV_PLAIN; }

int inventory_has(int item)
{
    for (int i = 0; i < inventory_slots(); i++)
        if (inventory[i].item && inventory[i].item == item)
            return 1;
    return 0;
}

// Ammunition, ink ribbons and small keys stack (0x8006d380, 0x8006b884); everything else takes a slot.
static int stacks(int item) { return item >= 0x14 && item <= 0x1F; }

int item_large(int item) { return item >= 0x0E && item <= 0x13; } // 0x80064a80

int item_max(int item) // table 0x800a1dec
{
    static const uint8_t most[0x20] = {
        0, 1, 18, 13, 18, 8, 8, 5, 7, 250, 250, 250, 18, 6, 100, 100,
        100, 4, 100, 100, 250, 250, 250, 100, 250, 250, 250, 100, 100, 240, 250, 250,
    };
    return item >= 0 && item < 0x20 ? most[item] : 1;
}

int inventory_half(int slot)
{
    if (slot < 0 || slot >= INV_SLOTS || !item_large(inventory[slot].item))
        return 0;
    int before = 0;
    while (slot - before > 0 && inventory[slot - before - 1].item == inventory[slot].item)
        before++;
    return before & 1 ? 2 : 1;
}

int inventory_left(int slot) { return inventory_half(slot) == 2 ? slot - 1 : slot; }

int inventory_free(void)
{
    int n = 0;
    for (int i = 0; i < inventory_slots(); i++)
        n += !inventory[i].item;
    return n;
}

void inventory_close_gaps(void) // FUN_80064bf0
{
    int to = 0, in_hand = -1;
    for (int i = 0; i < INV_SLOTS; i++) {
        if (!inventory[i].item)
            continue;
        if (i == inventory_equipped)
            in_hand = to;
        inventory[to++] = inventory[i];
    }
    memset(inventory + to, 0, (size_t)(INV_SLOTS - to) * sizeof(InvSlot));
    inventory_equipped = in_hand;
}

// the new item (0x80064fb8): a large weapon into the first two slots, the others move up
static int put_new(int item, int amount)
{
    int free = inventory_free();
    if (free < (item_large(item) ? 2 : 1))
        return 0;
    inventory_close_gaps();
    InvSlot s = { (uint8_t)item, (uint8_t)amount };
    if (item_large(item)) {
        memmove(inventory + 2, inventory, (INV_SLOTS - 2) * sizeof(InvSlot));
        inventory[0] = inventory[1] = s;
        if (inventory_equipped >= 0)
            inventory_equipped += 2;
    } else {
        inventory[inventory_slots() - free] = s;
    }
    return 1;
}

// a stack that takes all of it (0x8006d380), -1 if there is none
static int stack_for(int item, int amount)
{
    for (int i = 0; stacks(item) && i < inventory_slots(); i++)
        if (inventory[i].item == item && inventory[i].count + amount <= item_max(item))
            return i;
    return -1;
}

int inventory_add(int item, int amount)
{
    int i = stack_for(item, amount);
    if (i < 0)
        return put_new(item, amount);
    inventory[i].count += amount;
    return 1;
}

void inventory_clear(int slot)
{
    slot = inventory_left(slot);
    if (inventory_half(slot))
        inventory[slot + 1].item = 0;
    inventory[slot].item = 0;
    inventory_close_gaps();
}

void inventory_remove(int item)
{
    for (int i = 0; i < inventory_slots(); i++)
        if (item && inventory[i].item == item) {
            inventory_clear(i);
            return;
        }
}

void inventory_use_one(int item)
{
    for (int i = 0; i < inventory_slots(); i++)
        if (item && inventory[i].item == item) {
            if (inventory[i].count > 1)
                inventory[i].count--;
            else
                inventory_clear(i);
            return;
        }
}

int inventory_exchange(int slot, InvSlot *box) // FUN_8006b884
{
    slot = inventory_left(slot);
    InvSlot mine = inventory[slot], its = *box;
    if (stacks(its.item) && its.item == mine.item) { // filled up; a full one: the counts change places
        int most = item_max(its.item), sum = mine.count + its.count;
        if (mine.count == most) {
            inventory[slot].count = its.count;
            box->count = (uint8_t)most;
        } else {
            inventory[slot].count = (uint8_t)(sum > most ? most : sum);
            box->count = (uint8_t)(sum > most ? sum - most : 0);
        }
        if (!box->count)
            box->item = 0;
        return 1;
    }
    if (!mine.item) {
        int stack = stack_for(its.item, its.count);
        if (stack >= 0) {
            inventory[stack].count += its.count;
            box->item = box->count = 0;
            return 1;
        }
    }
    if (item_large(its.item) == item_large(mine.item) && mine.item && its.item) { // in its place
        if (inventory_equipped == slot)
            inventory_equipped = -1;
        inventory[slot] = its;
        if (item_large(its.item))
            inventory[slot + 1] = its;
    } else {
        // its place counts as free: one slot, or a large weapon's two
        int room = inventory_free() + (!mine.item ? 0 : item_large(mine.item) ? 2 : 1);
        if (its.item && room < (item_large(its.item) ? 2 : 1))
            return 0;
        inventory_clear(slot);
        if (its.item)
            put_new(its.item, its.count);
    }
    *box = mine;
    return 1;
}

int inventory_tidy(InvSlot rest[INV_SLOTS])
{
    InvSlot had[INV_SLOTS];
    int n = 0, over = 0, in_hand = inventory_equipped, held = 0;
    if (in_hand >= 0)
        in_hand = inventory_left(in_hand);
    for (int i = 0; i < INV_SLOTS; i++) {
        if (!inventory[i].item)
            continue;
        if (i == in_hand)
            held = inventory[i].item; // weapons are there once
        had[n++] = inventory[i];
        if (item_large(inventory[i].item) && i + 1 < INV_SLOTS && inventory[i + 1].item == inventory[i].item)
            i++;
    }
    memset(inventory, 0, sizeof(inventory));
    inventory_equipped = -1;
    for (int large = 0; large < 2; large++) // the large ones last: they go in front, or have no room
        for (int i = 0; i < n; i++) {
            int k = large ? n - 1 - i : i;
            if (item_large(had[k].item) == large && !put_new(had[k].item, had[k].count))
                rest[over++] = had[k];
        }
    for (int i = 0; held && i < INV_SLOTS; i++)
        if (inventory[i].item == held) {
            inventory_equipped = i;
            break;
        }
    return over;
}

// ------------------------------------------------------------ who is played
PlayerStash player_stash;

static void inventory_for_player(int type)
{
    if (type == PLAYER_ADA || type == PLAYER_SHERRY) {
        static const InvSlot ada[] = { { 0x03, 13 }, { 0x14, 45 }, { 0x23, 1 } }, sherry[] = { { 0x23, 1 } }; // 0x800a139c
        if (!flag_get(ITEMS_PUT_ASIDE)) { // the PS1 does not ask: no room goes from one to the other
            memcpy(player_stash.items, inventory, sizeof(player_stash.items));
            memcpy(player_stash.more, inventory + INV_PLAIN, sizeof(player_stash.more));
            player_stash.equipped = (int8_t)inventory_equipped;
        }
        flag_set(ITEMS_PUT_ASIDE, 1);
        memset(inventory, 0, sizeof(inventory));
        if (type == PLAYER_ADA)
            memcpy(inventory, ada, sizeof(ada));
        else
            memcpy(inventory, sherry, sizeof(sherry));
        inventory_equipped = type == PLAYER_ADA ? 0 : -1;
    } else if (flag_get(ITEMS_PUT_ASIDE)) {
        memcpy(inventory, player_stash.items, sizeof(player_stash.items));
        memcpy(inventory + INV_PLAIN, player_stash.more, sizeof(player_stash.more));
        inventory_equipped = player_stash.equipped;
        flag_set(ITEMS_PUT_ASIDE, 0);
    }
}

static int player_type_wanted(void) // with the clothes chosen in room 208
{
    int type = script_get_var(VAR_PLAYER_TYPE);
    if (type >= 12)
        return type;
    if (type & 1)
        return flag_get(0x1D, 6) ? 9 : type;
    return flag_get(0x1D, 0x0F) ? 10 : flag_get(0x1D, 5) ? 8 : type;
}

int script_player_change(int from, int16_t *hp, uint8_t *poison)
{
    int to = script_get_var(VAR_PLAYER_TYPE) == from ? from : player_type_wanted();
    script_set_var(VAR_PLAYER_TYPE, to);
    if (to == from)
        return to;
    inventory_for_player(to);
    if (to == PLAYER_ADA || to == PLAYER_SHERRY) {
        if (from != PLAYER_ADA && from != PLAYER_SHERRY) {
            player_stash.hp = *hp;
            player_stash.poison = *poison;
        }
        *hp = 200; // the type's most (obj+0x162)
        *poison = 0;
    } else if (from == PLAYER_ADA || from == PLAYER_SHERRY) {
        *hp = player_stash.hp;
        *poison = player_stash.poison;
    }
    return to;
}

// ------------------------------------------------------------ save games
void script_state_get(uint8_t *out)
{
    memcpy(out, flags, sizeof(flags));
    memcpy(out + sizeof(flags), vars, sizeof(vars));
}

void script_state_set(const uint8_t *in)
{
    memcpy(flags, in, sizeof(flags));
    memcpy(vars, in + sizeof(flags), sizeof(vars));
}

void script_state_reset(void)
{
    memset(flags, 0, sizeof(flags));
    memset(vars, 0, sizeof(vars));
    vars[VAR_ROOM_OLD] = vars[VAR_CUT_OLD] = -1; // FUN_8002b9f8
}

void inventory_reset(void)
{
    memset(inventory, 0, sizeof(inventory));
    inventory_equipped = -1;
}

// ------------------------------------------------------------ AOTs
static void aot_rect(Aot *a, const uint8_t *p)  // p: x, z, w, d
{
    int16_t x = rd16(p), z = rd16(p + 2), w = rd16(p + 4), d = rd16(p + 6);
    a->x[0] = x;     a->z[0] = z;
    a->x[1] = x + w; a->z[1] = z;
    a->x[2] = x + w; a->z[2] = z + d;
    a->x[3] = x;     a->z[3] = z + d;
}

static void aot_quad(Aot *a, const uint8_t *p)  // p: 4 x (x, z)
{
    for (int k = 0; k < 4; k++) {
        a->x[k] = rd16(p + 4 * k);
        a->z[k] = rd16(p + 4 * k + 2);
    }
}

// Common head of all AOT instructions: op, aot, id, sat, floor, super
static Aot *aot_head(const uint8_t *ins)
{
    if (ins[1] >= NUM_AOTS)
        return NULL;
    Aot *a = &aots[ins[1]];
    a->active = 1;
    a->type = ins[2];
    a->sat = ins[3];
    a->floor = ins[4];
    a->super = ins[5];
    a->inside = 0;
    return a;
}

static void op_aot(const uint8_t *ins)
{
    Aot *a = aot_head(ins);
    if (!a)
        return;
    memset(a->data, 0, sizeof(a->data));
    switch (ins[0]) {
    case OP_AOT_SET:            // + x z w d, data[6]
        aot_rect(a, ins + 6);
        memcpy(a->data, ins + 14, 6);
        break;
    case OP_AOT_SET_4P:         // + 4 points, data[6]
        aot_quad(a, ins + 6);
        memcpy(a->data, ins + 22, 6);
        break;
    case OP_DOOR_AOT_SET:       // + x z w d, door data[18]
        aot_rect(a, ins + 6);
        memcpy(a->data, ins + 14, 18);
        break;
    case OP_DOOR_AOT_SET_4P:
        aot_quad(a, ins + 6);
        memcpy(a->data, ins + 22, 18);
        break;
    case OP_ITEM_AOT_SET:       // + x z w d, item data[8]
        aot_rect(a, ins + 6);
        memcpy(a->data, ins + 14, 8);
        break;
    case OP_ITEM_AOT_SET_4P:
        aot_quad(a, ins + 6);
        memcpy(a->data, ins + 22, 8);
        break;
    }
    // the PS1 skips items already taken (and the model lying there)
    if (a->type == SCE_ITEM && flag_get(flags_item_picked(), a->data[4] | a->data[5] << 8)) {
        a->active = 0;
        game_object_hide(a->data[6]);
    }
}

// aot_reset: op, aot, id, sat, data[6] (position stays)
static void op_aot_reset(const uint8_t *ins)
{
    if (ins[1] >= NUM_AOTS)
        return;
    Aot *a = &aots[ins[1]];
    a->type = ins[2];
    a->sat = ins[3];
    memcpy(a->data, ins + 4, 6);
}

#ifdef SCRIPT_WARN
#include <stdio.h>
void script_warn(int what, int a, int b)
{
    static const char *const texts[4] = { "opcode %02x skipped", "work type %d: member %02x unknown (or nobody there)",
                                          "work type %d: member %02x set, cannot be read back", "sound bank %d is silent" };
    static uint8_t seen[4][256 * 8 / 8]; // a bit per what, a (8 bits, 3 with a member) and b
    int k = what == 1 || what == 2 ? (a & 7) << 8 | (b & 0xFF) : a & 0xFF;
    if (seen[what][k >> 3] >> (k & 7) & 1)
        return;
    seen[what][k >> 3] |= 1 << (k & 7);
    fprintf(stderr, "script, room %d%02X: ", vars[VAR_STAGE] + 1, vars[VAR_ROOM] & 0xFF);
    fprintf(stderr, texts[what], a, b);
    fputc('\n', stderr);
}
#endif

// ------------------------------------------------------------ work object
// The object work_set selected: 1 = Leon, 2 = the partner, 3 = enemy, 4 = room object.
// Members 0x0B-0x0D position, 0x0F facing (RE2 units).
static int work_member_get(const Thread *t, int member, int *value)
{
    switch (t->work_type) {
    case 1: return game_player_member(member, value);
    case 2: return game_enemy_member(PARTNER_SLOT, member, value);
    case 3: return game_enemy_member(t->work_index, member, value);
    case 4: return game_object_member(t->work_index, member, value);
    }
    return 0;
}

static int work_member(const Thread *t, int member, int *value)
{
    int known = work_member_get(t, member, value);
    if (!known)
        script_warn(1, t->work_type, member);
    return known;
}

static int character_member(int k, int member, int *value)
{
    return k == 0 ? game_player_member(member, value)
                  : game_enemy_member(k == 1 ? PARTNER_SLOT : k - 2, member, value);
}

static void work_member_set(const Thread *t, int member, int value)
{
#ifdef SCRIPT_WARN
    int old; // cannot be read back: mostly not kept either (or nobody there)
    if (!work_member_get(t, member, &old))
        script_warn(2, t->work_type, member);
#endif
    switch (t->work_type) {
    case 1: game_player_member_set(member, value); break;
    case 2: game_enemy_member_set(PARTNER_SLOT, member, value); break;
    case 3: game_enemy_member_set(t->work_index, member, value); break;
    case 4: game_object_member_set(t->work_index, member, value); break;
    }
}

// ------------------------------------------------------------ threads
static Thread *start_thread(int slot, const uint8_t *code, uint16_t code_size, int function)
{
    uint16_t pc = function_start(code, function);
    if (pc == 0xFFFF)
        return NULL;
    if (slot < 0 || slot >= NUM_THREADS) { // any free one from 2 on (FUN_8004f79c)
        for (slot = 2; slot < NUM_THREADS && threads[slot].active; slot++)
            ;
        if (slot == NUM_THREADS)
            return NULL;
    }
    Thread *t = &threads[slot];
    memset(t, 0, sizeof(*t));
    t->active = 1;
    t->code = code;
    t->code_size = code_size;
    t->pc = pc;
    return t;
}

void script_start_event(int function)
{
    if (cur_room && cur_room->exec_script)
        start_thread(-1, cur_room->exec_script, cur_room->header->size_exec, function);
}

static int call_base(const Thread *t)
{
    return t->ncalls ? t->calls[t->ncalls - 1].nblocks : 0;
}

static Block *push_block(Thread *t, int type, int start, int end)
{
    if (t->nblocks == MAX_BLOCKS)
        return NULL;
    Block *b = &t->blocks[t->nblocks++];
    b->type = type;
    b->start = start;
    b->end = end;
    b->loop = 0;
    b->count = 0;
    return b;
}

// Leave every block whose range no longer contains pc; a do loop whose conditions passed jumps
// back. No loop yields by itself (0x800503a4, 0x8005045c return 1 = go on): the scripts have an
// evt_next in each.
static void unwind(Thread *t)
{
    int base = call_base(t);
    while (t->nblocks > base) {
        Block *b = &t->blocks[t->nblocks - 1];
        if (t->pc >= b->start && t->pc < b->end)
            return;
        t->nblocks--;
        if (b->type == B_DOCOND && t->pc == b->end) {
            t->pc = b->loop;
            return;
        }
    }
}

// A condition failed: leave the innermost if / while / do-condition.
static void condition_failed(Thread *t)
{
    for (int i = t->nblocks - 1; i >= call_base(t); i--) {
        Block *b = &t->blocks[i];
        if (b->type == B_IF) {
            t->pc = b->end;
            // into the else body: the if block now ends with it
            if (b->end >= 4 && t->code[b->end - 4] == OP_ELSE) {
                b->end = b->end - 4 + ru16(t->code + b->end - 2);
                t->nblocks = i + 1;
            } else {
                t->nblocks = i;
            }
            return;
        }
        if (b->type == B_WHILE || b->type == B_DOCOND) {
            t->pc = b->end;
            t->nblocks = i;
            return;
        }
    }
    // condition outside any if/loop: ignored
}

static int compare(int16_t a, int op, int16_t b)
{
    switch (op) {
    case 0: return a == b;
    case 1: return a > b;
    case 2: return a >= b;
    case 3: return a < b;
    case 4: return a <= b;
    case 5: return a != b;
    default: return (a & b) != 0;
    }
}

static int16_t calc(int16_t a, int op, int16_t b)
{
    switch (op) {
    case 0: return a + b;
    case 1: return a - b;
    case 2: return a * b;
    case 3: return b ? a / b : 0;
    case 4: return b ? a % b : 0;
    case 5: return a | b;
    case 6: return a & b;
    case 7: return a ^ b;
    case 8: return ~a;
    case 9: return a << (b & 15);
    case 10: return (uint16_t)a >> (b & 15);
    default: return a >> (b & 15);
    }
}

static int16_t *var(int n) { return &vars[n < NUM_VARS ? n : 0]; }

static void script_cut(int cam) // 0x80050e1c
{
    int from = vars[VAR_CUT];
    game_cut_change(cam);
    old_cam = (uint8_t)from;
}

// Runs one thread until it yields or ends.
static void run_thread(Thread *t)
{
    if (t->wait_message) {
        if (game_message_open())
            return;
        t->wait_message = 0;
    }
    if (t->sleep) {
        t->sleep--;
        return;
    }
    for (int budget = BUDGET; budget > 0 && t->active; budget--) {
        unwind(t);
        if (t->code_size && t->pc >= t->code_size) { // ran off the block (room 10F's init
            t->active = 0;                          // jumps to its end): as evt_end
            return;
        }
        const uint8_t *ins = t->code + t->pc;
        int op = ins[0];
        int size = scd_op_size[op];
        if (size == 0) {
            script_unknown_ops++;
            script_unknown_at = op << 16 | t->pc;
            t->active = 0;
            return;
        }
        int cond = -1; // condition result of this instruction, -1 = not a condition
        int next = t->pc + size;

        switch (op) {
        case OP_EVT_END:
        case OP_RETURN:
            if (t->ncalls) {
                t->ncalls--;
                next = t->calls[t->ncalls].pc;
                t->nblocks = t->calls[t->ncalls].nblocks;
            } else {
                t->active = 0;
                return;
            }
            break;
        case OP_EVT_NEXT:
            t->pc = next;
            return;
        case OP_EVT_CHAIN: { // replace this event with another function
            uint16_t pc = function_start(t->code, ins[3]);
            if (pc == 0xFFFF) {
                t->active = 0;
                return;
            }
            t->nblocks = t->ncalls = 0;
            next = pc;
            break;
        }
        case OP_EVT_EXEC:
            start_thread(ins[1] == 0xFF ? -1 : ins[1], t->code, t->code_size, ins[3]);
            break;
        case OP_EVT_KILL:
            if (ins[1] < NUM_THREADS && &threads[ins[1]] != t)
                threads[ins[1]].active = 0;
            break;
        case OP_IF:
            push_block(t, B_IF, t->pc, next + ru16(ins + 2));
            break;
        case OP_ELSE: // reached the end of the if body
            next = t->pc + ru16(ins + 2);
            break;
        case OP_SLEEP:
            t->sleep = ru16(ins + 2); // yields n times (0x8004ffbc), this one counted
            if (t->sleep)
                t->sleep--;
            t->pc = next;
            return;
        case OP_WSLEEP: // 0x80050024: goes straight on to wsleeping
            break;
        case OP_WSLEEPING: // scd_op_0c: yields until the voice clip has ended
            if (!game_voice_playing())
                t->pc = next;
            return;
        case OP_XA_ON: // scd_op_59: kind, u16 clip
            game_voice(ins[1], ru16(ins + 2));
            break;
        case OP_XA_VOL: // scd_op_5f: volume 0-127 of the voice clips
            game_voice_volume(ins[1]);
            break;
        case OP_MIRROR_SET: // scd_op_73: axis, s16 plane, s16 low, s16 high
            game_mirror_set(ins);
            break;
        case OP_SPLC_RET: // scd_op_70 (0x80054a8c): the partner back to following Leon
            // (routine 1, aimed at him, 0x800c77d4 | 0x10000000 = flag 1:3)
            flag_set(1, 3, 1);
            break;
        case OP_SPLC_SCE: // scd_op_71 (0x80054b28): the partner to the scene (routine
            // 0x0604: stands; no target; HP -1), the follow bit cleared
            flag_set(1, 3, 0);
            break;
        case OP_BGM_SCALE: // scd_op_80: the music at ins[1] percent of its volume
            game_music_scale(ins[1]);
            break;
        case OP_FOR:
            if (ru16(ins + 4) == 0) {
                next += ru16(ins + 2);
            } else {
                Block *b = push_block(t, B_FOR, t->pc, next + ru16(ins + 2));
                if (b) {
                    b->loop = next;
                    b->count = ru16(ins + 4);
                }
            }
            break;
        case OP_NEXT:
            if (t->nblocks > call_base(t)) {
                Block *b = &t->blocks[t->nblocks - 1];
                if (b->type == B_FOR && --b->count > 0)
                    next = b->loop;
            }
            break;
        case OP_WHILE:
            push_block(t, B_WHILE, t->pc, next + ru16(ins + 2));
            break;
        case OP_EWHILE:
            if (t->nblocks > call_base(t) && t->blocks[t->nblocks - 1].type == B_WHILE)
                next = t->blocks[--t->nblocks].start; // the conditions again
            break;
        case OP_DO:
            push_block(t, B_DO, t->pc, next + ru16(ins + 2));
            break;
        case OP_EDWHILE:
            if (t->nblocks > call_base(t) && t->blocks[t->nblocks - 1].type == B_DO) {
                Block *d = &t->blocks[t->nblocks - 1];
                Block *c = push_block(t, B_DOCOND, t->pc, d->end);
                if (c)
                    c->loop = d->start + scd_op_size[OP_DO];
            }
            break;
        case OP_SWITCH: {
            uint16_t end = next + ru16(ins + 2);
            int16_t value = *var(ins[1]);
            uint16_t target = end, p = next;
            while (p < end) {
                if (t->code[p] == OP_CASE) {
                    if (rd16(t->code + p + 4) == value) {
                        target = p + 6;
                        break;
                    }
                    p += 6 + ru16(t->code + p + 2);
                } else if (t->code[p] == OP_DEFAULT) {
                    target = p + 2;
                    break;
                } else {
                    break;
                }
            }
            push_block(t, B_SWITCH, t->pc, end);
            next = target;
            break;
        }
        case OP_GOTO:
            next = t->pc + rd16(ins + 4);
            break;
        case OP_GOSUB: {
            uint16_t pc = function_start(t->code, ins[1]);
            if (pc != 0xFFFF && t->ncalls < MAX_CALLS) {
                t->calls[t->ncalls].pc = next;
                t->calls[t->ncalls].nblocks = t->nblocks;
                t->ncalls++;
                next = pc;
            }
            break;
        }
        case OP_BREAK:
            for (int i = t->nblocks - 1; i >= call_base(t); i--) {
                int type = t->blocks[i].type;
                if (type == B_FOR || type == B_WHILE || type == B_DO || type == B_SWITCH) {
                    next = t->blocks[i].end;
                    t->nblocks = i;
                    break;
                }
            }
            break;

        case OP_CK:
            cond = flag_get(ins[1], ins[2]) == ins[3];
            break;
        case OP_SET:
            flag_set(ins[1], ins[2], ins[3] == 7 ? !flag_get(ins[1], ins[2]) : ins[3]);
            break;
        case OP_CMP:
            cond = compare(*var(ins[2]), ins[3], rd16(ins + 4));
            break;
        case OP_SAVE:
            *var(ins[1]) = rd16(ins + 2);
            break;
        case OP_COPY:
            *var(ins[1]) = *var(ins[2]);
            break;
        case OP_WORK_COPY: { // scd_op_1d: variable, offset, size (0 = byte, else u16)
            // Scenes write a variable into the parameters of the instruction
            // that follows: positions in a loop (room 200 lowers Leon with
            // pos_set), sound positions, the scroll value. The room data is in
            // RAM and loaded again on the next visit, as on the PS1.
            int at = next + ins[2], wide = ins[3] != 0;
            if (!t->code_size || at + wide < t->code_size) {
                uint8_t *dst = (uint8_t *)t->code + at;
                int16_t v = *var(ins[1]);
                dst[0] = (uint8_t)v;
                if (wide)
                    dst[1] = (uint8_t)(v >> 8);
            }
            break;
        }
        case OP_CALC:
            *var(ins[3]) = calc(*var(ins[3]), ins[2], rd16(ins + 4));
            break;
        case OP_CALC2:
            *var(ins[2]) = calc(*var(ins[2]), ins[1], *var(ins[3]));
            break;
        case OP_KEEP_ITEM_CK:
            cond = inventory_has(ins[1]);
            break;
        case OP_SCE_ITEM_GET: // item, count (scd_op_76: someone hands Leon an item)
            game_item_get(ins[1], ins[2]);
            break;
        case OP_SCE_ITEM_LOST: // item (scd_op_62: placed, used up)
            inventory_remove(ins[1]);
            break;
        case OP_MEMBER_CMP: { // pad, member, compare op, s16 value
            // Leon and room objects too (position, facing): room 206's
            // painting falls `while member_cmp 00 0c 03 a0 f6` (its y under
            // -2400) - taken as always true, the event never ended and the
            // automatic cuts stayed off. A member not modelled counts as true.
            int value;
            if (t->work_type == 2 || t->work_type == 3)
                cond = game_enemy_member(t->work_type == 2 ? PARTNER_SLOT : t->work_index, ins[2], &value) &&
                       compare((int16_t)value, ins[3], rd16(ins + 4));
            else
                cond = !work_member(t, ins[2], &value) || compare((int16_t)value, ins[3], rd16(ins + 4));
            break;
        }
        case OP_DIR_CK: { // scd_op_39 (0x80052764, FUN_80014fb4): pad, s16 x, z, angle -
                          // the point lies within the angle to either side of the work object's facing
            int x, z, dir;
            cond = 1;
            if (work_member(t, 0x0B, &x) && work_member(t, 0x0D, &z) && work_member(t, 0x0F, &dir)) {
                int w = rd16(ins + 6);
                int to = (int)(atan2f((float)-(rd16(ins + 4) - z), (float)(rd16(ins + 2) - x)) * 4096.0f / 6.2831853f);
                cond = ((w + to - dir) & 0xFFF) < 2 * w;
            }
            break;
        }
        case OP_SCE_EM_POS_CK: { // scd_op_85 (0x80054f0c, FUN_8004d000): two characters (0 Leon, 1 the
                                 // partner, 2 + slot an enemy) with no room box between them
            int a[3], b[3], ok = 1;
            for (int k = 0; k < 3; k++) {
                ok &= character_member(ins[1], 0x0B + k, &a[k]);
                ok &= character_member(ins[2], 0x0B + k, &b[k]);
            }
            cond = !ok || !game_sight_blocked(a[0], a[1] - 1000, a[2], b[0], b[1] - 1000, b[2]);
            break;
        }
        // scd_op_4f / 50 (0x80053a90 / 0x80053acc): wanted result, u16 action
        // bits - held (0x800c5f4c) / newly pressed (0x800c5f50)
        case OP_SCE_KEY_CK:
        case OP_SCE_TRG_CK:
            cond = ((game_keys(op == OP_SCE_TRG_CK) & ru16(ins + 2)) != 0) == (ins[1] != 0);
            break;
        // scd_op_53 (0x80053bd8): fade number, kind (2 darkens, 1 brightens),
        // colours, s16 step a frame of 0x8000: > 0 from nothing up, < 0 from
        // full down. scd_op_74 (0x80053cb8): number, s16 level.
        case OP_SCE_FADE_SET:
            game_fade_set(ins[1], ins[2], rd16(ins + 4));
            break;
        case OP_SCE_FADE_ADJUST:
            game_fade_adjust(ins[1], rd16(ins + 2));
            break;
        case OP_WEAPON_CHG: { // scd_op_5a (0x800543e4): the weapon in hand, 0 = none
            inventory_equipped = -1;
            for (int i = 0; ins[1] && i < inventory_slots(); i++)
                if (inventory[i].item == ins[1]) {
                    inventory_equipped = i;
                    break;
                }
            break;
        }
        case OP_SCE_AMMO_CMP: { // scd_op_81 (0x80054208): the rounds in the weapon in hand, compare op, value
            int rounds = inventory_equipped >= 0 ? inventory[inventory_equipped].count : 0;
            cond = compare((int16_t)rounds, ins[1], ins[2]);
            break;
        }
        case OP_SCE_ITEM_LOST2: // scd_op_88 (0x80054340): item, count taken off it; gone at 0
            for (int i = 0; i < inventory_slots(); i++)
                if (inventory[i].item && inventory[i].item == ins[1]) {
                    if (inventory[i].count > ins[2])
                        inventory[i].count -= ins[2];
                    else
                        inventory_remove(ins[1]);
                    break;
                }
            break;
        case OP_PLC_HEAL: // scd_op_83 (0x80054e6c): full health, the poison gone
            game_player_heal(0, 0x7FFF);
            break;
        case OP_PARTNER_HEAL: // scd_op_89 (0x80054b90, room 410): the partner's HP, the kept
            game_partner_hp(200); // one (0x800cc780) and her maximum to 200
            break;
        case OP_POISON_CK: // scd_op_86 (0x80054fd8): poisoned?
            cond = game_player_poisoned();
            break;
        case OP_POISON_CLR: // scd_op_87 (0x80054ff8)
            game_player_cure();
            break;

        case OP_CUT_CHG: // scd_op_29: also stops the automatic cuts until cut_auto 1 or cut_old
            flag_set(FLAG_CUT_HELD, 1);
            script_cut(ins[1] & 0x7F);
            break;
        case OP_SCR_MOVE:
            game_background_scroll(rd16(ins + 2));
            break;
        case OP_CUT_OLD: // scd_op_2a (0x80050db4): back, and the automatic cuts go on
            flag_set(FLAG_CUT_HELD, 0);
            script_cut(old_cam);
            break;
        case OP_SCE_RND: // scd_op_28
            script_rnd();
            break;
        case OP_CUT_AUTO:
            flag_set(FLAG_CUT_HELD, !ins[1]);
            break;
        case OP_CUT_REPLACE: // scd_op_4b (0x80050ec8): the two numbers change places in the zone table,
                             // on top of what was changed before (119 puts it back with 04 02)
            for (int c = 0; c < 32; c++) {
                if (cam_map[c] == ins[1])
                    cam_map[c] = ins[2];
                else if (cam_map[c] == ins[2])
                    cam_map[c] = ins[1];
            }
            break;
        case OP_CUT_BE_SET: // scd_op_61: camera, n-th zone from its first, on
            game_cut_be_set(ins[1], ins[2], ins[3]);
            break;
        case OP_MESSAGE_ON: {
            // The English disc leaves the spoken lines (Marvin, Ada, ...) empty
            // or only page codes: those show nothing.
            const char *text = cur_room ? room_message(cur_room, ins[2]) : NULL;
            int blank = 1;
            for (const char *c = text; c && *c && blank; c++)
                blank = *c == '\f' || *c == '\n' || *c == ' ';
            if (text && !blank) {
                game_show_message(text);
                t->wait_message = 1;
                t->pc = next;
                return;
            }
            break;
        }
        case OP_AOT_SET:
        case OP_AOT_SET_4P:
        case OP_DOOR_AOT_SET:
        case OP_DOOR_AOT_SET_4P:
        case OP_ITEM_AOT_SET:
        case OP_ITEM_AOT_SET_4P:
            op_aot(ins);
            break;
        case OP_AOT_RESET:
            op_aot_reset(ins);
            break;
        case OP_OBJ_MODEL_SET:
            game_object_set(ins);
            break;
        case OP_FLR_SET: // scd_op_38: floor sound area on (1) / off (else)
            game_floor_sound_set(ins[1], ins[2] == 1);
            break;
        case OP_SCE_ESPR_ON: // scd_op_3a: an effect of the room's ESP
            game_espr_on(ins);
            break;
        case OP_SCE_ESPR3D_ON: // scd_op_54: id, sub, object it follows (0: none),
                               // u16 parameter, s16 x y z, s16 vector[3], s16 dir
            game_espr3d_on(ins);
            break;
        case OP_SCE_ESPR_ON2: // scd_op_64: as sce_espr_on, byte 1 its number
            game_espr_on2(ins, 0);
            break;
        case OP_SCE_ESPR3D_ON2: // scd_op_75
            game_espr_on2(ins, 1);
            break;
        case OP_SCE_ESPR_TASK: // scd_op_82: owner kind, index (6: every effect)
            game_espr_task(ins[1], ins[2]);
            break;
        case OP_SCE_ESPR_KILL2: // scd_op_65: the number
            game_espr_kill2(ins[1]);
            break;
        case OP_SCE_ESPR_KILL: // scd_op_4c: id, type, owner kind, index
            game_espr_kill(ins[1], ins[2], ins[3], ins[4]);
            break;
        case OP_WORK_SET:
            t->work_type = ins[1];
            t->work_index = ins[2];
            break;
        case OP_MEMBER_SET: // member, u16 value
            work_member_set(t, ins[1], ru16(ins + 2));
            break;
        case OP_MEMBER_SET2: // member, variable
            work_member_set(t, ins[1], (uint16_t)*var(ins[2]));
            break;
        case OP_MEMBER_COPY: { // variable, member
            int value;
            if (work_member(t, ins[2], &value))
                *var(ins[1]) = (int16_t)value;
            break;
        }
        case OP_SPEED_SET: // scd_op_2f: index, s16 value
            if (ins[1] < 12)
                t->speed[ins[1]] = rd16(ins + 2);
            break;
        case OP_ADD_SPEED: { // scd_op_30: position += speed 0-2, rotation += 3-5 (only the
                             // facing, member 0x0F, is modelled)
            int value;
            for (int k = 0; k < 3; k++)
                if (t->speed[k] && work_member(t, 0x0B + k, &value))
                    work_member_set(t, 0x0B + k, (int16_t)value + t->speed[k]);
            if (t->speed[4] && work_member(t, 0x0F, &value))
                work_member_set(t, 0x0F, (uint16_t)(value + t->speed[4]));
            if (t->work_type == 4) // room objects turn about x and z too (members 0x0e, 0x10)
                for (int k = 3; k <= 5; k += 2)
                    if (t->speed[k] && work_member(t, 0x0E + (k - 3), &value))
                        work_member_set(t, 0x0E + (k - 3), (int16_t)value + t->speed[k]);
            break;
        }
        case OP_ADD_ASPEED: // scd_op_31
            for (int k = 0; k < 6; k++)
                t->speed[k] += t->speed[6 + k];
            break;
        case OP_PLC_DEST: // pad, mode, arrival bit (flag array 5), x, z
            // The scenes wait for the bit after each destination (room 202:
            // do evt_next while ck 5:0x21 0); one arrival must not answer
            // for the next walk, so it is cleared here for the moving modes.
            // Nobody there to walk: arrived at once.
            if (plc_moves(ins[2]))
                flag_set(5, ins[3], 0);
            if (!game_plc(t->work_type, t->work_index, ins))
                flag_set(5, ins[3], 1);
            break;
        case OP_PLC_MOTION:
        case OP_PLC_FLG:
        case OP_PLC_RET:
        case OP_PLC_ROT:
        case OP_PLC_CNT:
        case OP_PLC_STOP:
            game_plc(t->work_type, t->work_index, ins);
            break;
        case OP_SCE_EM_SET: { // pad, slot, type, variant, status, floor, sound, model,
                              // set flag, x, y, z, dir, motion, ctr flag
            // The set flag: an enemy killed once stays dead. scd_op_44 skips the
            // enemy when its bit is set: array 6 in stages 1-3, array 7 later (or
            // with system flag 1:6). The enemy sets it when it dies (enemy.c).
            int flags = ru16(ins + 4);
            if (ins[9] != 0xFF) {
                int array = (script_stage > 2 || flag_get(1, 6)) ? 7 : 6;
                if (flag_get(array, ins[9]))
                    break;
                flags |= (array << 24) | (ins[9] << 16);
            }
            game_spawn_enemy(ins[2], ins[3], flags, ins[7], rd16(ins + 10), rd16(ins + 12),
                             rd16(ins + 14), rd16(ins + 16));
            game_enemy_motion(ins[2], ru16(ins + 18), ru16(ins + 20));
            game_enemy_skin(ins[2], ins[8]);
            break;
        }
        case OP_KAGE_SET: // scd_op_60: work 1 / 2 / 3 + index, the colour, u16 size, s16 offset
            if (ins[1] == 2 || ins[1] == 3)
                game_enemy_shadow(ins[1] == 2 ? PARTNER_SLOT : ins[2], ins[3], ins[4], ins[5], ru16(ins + 6),
                                  ru16(ins + 8), rd16(ins + 10), rd16(ins + 12));
            break;
        case OP_SE_ON: // bank, s16 sound (low byte = number), position source, offset
            game_se_on(ins);
            break;
        case OP_SCE_BGM_CONTROL: // id, operation, type, left, right
            game_bgm_control(ins[1], ins[2], ins[3], ins[4], ins[5]);
            break;
        case OP_SCE_BGMTBL_SET: // scd_op_57: 0, room, stage, u16 main|sub, u16 OR'd in
            game_bgmtbl_set(ins[3], ins[2], ins[4] | ins[6], ins[5] | ins[7]);
            break;
        case OP_MOVIE_ON: // scd_op_6f: movie number (FUN_80031494). Flag 0:0x16 is
            // set while a movie plays and the scripts wait for it to clear (room
            // 200's "do ... edwhile ck 0 0x16 1"). The movie plays right here
            // (a missing one is skipped), so it has ended when the flag clears.
            game_movie(ins[1]);
            flag_set(0, 0x16, 0);
            break;
        case OP_AOT_ON: // scd_op_47: calls the AOT's handler (0x8009f490 by type)
            game_aot_on(ins[1]);
            if (ins[1] < NUM_AOTS && aots[ins[1]].type == SCE_DOOR)
                break; // only noted (0x8004de90): the thread goes on, the room changes after this tick
            t->pc = next;
            return; // the PS1 runs the handler's program before the thread goes on
        case OP_SCA_ID_SET:
            game_set_box_flag(ins[1], ru16(ins + 2));
            break;
        case OP_POS_SET:
            if (t->work_type == 1) {
                game_set_player_pos(rd16(ins + 2), rd16(ins + 4), rd16(ins + 6));
            } else { // members 0x0B-0x0D
                for (int k = 0; k < 3; k++)
                    work_member_set(t, 0x0B + k, rd16(ins + 2 + 2 * k));
            }
            break;
        case OP_DIR_SET:
            if (t->work_type == 1) {
                game_set_player_dir(rd16(ins + 4));
            } else { // members 0x0E-0x10 (the enemies keep only their facing)
                for (int k = 0; k < 3; k++)
                    work_member_set(t, 0x0E + k, rd16(ins + 2 + 2 * k));
            }
            break;
        case OP_PARTS_SET: // scd_op_6e: pad, part, field, u16 value (work object's part)
            if (t->work_type == 3)
                game_enemy_part_set(t->work_index, ins[2], ins[3], ru16(ins + 4));
            else if (t->work_type == 2)
                game_enemy_part_set(0xFF, ins[2], ins[3], ru16(ins + 4));
            break;
        case OP_LIGHT_POS_SET: // scd_op_6a: pad, light, axis, u16 (the shown camera's light)
            light_place(-1, ins[2], ins[3], ru16(ins + 4));
            break;
        case OP_LIGHT_KIDO_SET: // scd_op_6b: light, u16 range
            light_range(-1, ins[1], ru16(ins + 2));
            break;
        case OP_LIGHT_COLOR_SET: // scd_op_7c: light, r, g, b
            light_colour(-1, ins[1], ins + 2);
            break;
        case OP_LIGHT_POS_CAM_SET: // scd_op_7d: camera, light, axis, u16
            light_place(ins[1], ins[2], ins[3], ru16(ins + 4));
            break;
        case OP_LIGHT_KIDO_CAM_SET: // scd_op_7e: pad, camera, light, u16 range
            light_range(ins[2], ins[3], ru16(ins + 4));
            break;
        case OP_LIGHT_COLOR_CAM_SET: // scd_op_7f: camera, light, r, g, b
            light_colour(ins[1], ins[2], ins + 3);
            break;
        case OP_SCE_PARTS_BOMB: // scd_op_7a (the work object's part bursts)
            if (t->work_type == 3 || t->work_type == 2)
                game_enemy_part_fx(t->work_type == 2 ? 0xFF : t->work_index, ins, 0);
            break;
        case OP_SCE_PARTS_DOWN: // scd_op_7b (... drops off)
            if (t->work_type == 3 || t->work_type == 2)
                game_enemy_part_fx(t->work_type == 2 ? 0xFF : t->work_index, ins, 1);
            break;
        case OP_PLC_NECK: // scd_op_41: mode, s16 x y z, speed y, speed z (the work object's head)
            game_neck_set(t->work_type, t->work_index, ins);
            break;
        case OP_SCE_SHAKE_ON: // scd_op_5c: s8 x, s8 y - the picture's offset
            game_shake((int8_t)ins[1], (int8_t)ins[2]);
            break;
        case OP_LINES_BEGIN: // scd_op_77: layer (1: before all), u16 depth
            game_lines_begin();
            break;
        case OP_LINE: // scd_op_78: picture row (work_copy writes it), s16 x, s16 y (0 in all rooms)
            game_line(ins[1], rd16(ins + 2));
            break;
        case OP_LINES_END: // scd_op_79
            game_lines_end();
            break;
        case OP_SUPER_SET: // pad, parent, part, s16 place x y z, s16 turn x y z
            if (t->work_type == 4) {
                int16_t pos[3], dir[3];
                for (int k = 0; k < 3; k++) {
                    pos[k] = rd16(ins + 4 + 2 * k);
                    dir[k] = rd16(ins + 10 + 2 * k);
                }
                game_object_super(t->work_index, ins[2], ins[3], pos, dir);
            }
            break;
        case OP_SUPER_ON: // scd_op_72: pad, parent, part, s16 place x y z, s16 turn x y z (once)
            game_super_on(t->work_type, t->work_index, ins);
            break;
        case OP_SUPER_RESET: // pad, s16 turn x y z
            if (t->work_type == 4) {
                int16_t dir[3];
                for (int k = 0; k < 3; k++)
                    dir[k] = rd16(ins + 2 + 2 * k);
                game_object_super_reset(t->work_index, dir);
            }
            break;
        case 0x84: // st_map_hint (0x80054ea4): the map shows where to go next
            game_map_hint(ins[1]);
            break;
        case 0x00: case 0x08: case 0x14: case 0x16: case 0x1C: case 0x20: // nop, endif, case, eswitch
        case 0x5D: case 0x6C: // mizu_div_set, rbj_reset: nothing to do on the DS (engine-notes.md)
            break;
        default:
            script_warn(0, op, 0); // not implemented yet: skipped
            break;
        }

        t->pc = next;
        if (cond == 0)
            condition_failed(t);
    }
}

// VAR_RND (0x800cc422) from the PS1's generator FUN_8004f338, which the
// script runner (FUN_8004fb28) calls every frame before the threads and
// sce_rnd once more. Room 204's dripping blood waits for it to be over 0x7148
// (`if cmp 00 1d 01 48 71`): it stayed 0 and the drops never came.
static uint32_t rnd_seed = 0x2D53A1;
static void script_rnd(void)
{
    rnd_seed = ((rnd_seed + ((rnd_seed & 0x7FFFFFFF) >> 15)) & 0xFFFF) + (rnd_seed & 0x7FFF8000) * 2;
    vars[VAR_RND] = (int16_t)rnd_seed;
}

static void run_threads(void) // FUN_8004fc5c
{
    script_threads_running = 0;
    for (int i = 0; i < NUM_THREADS; i++) {
        if (threads[i].active) {
            run_thread(&threads[i]);
            script_threads_running++;
        }
    }
    // FUN_8004f484 after the threads: the AOT and item variables last one
    // frame (room 206's frame function: "cmp 00 02 00 2f" = the lighter used)
    vars[VAR_AOT_FRONT] = vars[VAR_AOT_HERE] = vars[VAR_ITEM_USED] = -1;
}

// Every frame the PS1 (FUN_8004fbdc from the main loop) draws a random
// number and starts the main script's function 1 afresh in thread 0, before
// the threads run: the rooms' checks that go on all the time - room 101 stops
// its fight music there once the four zombies' kill flags are set.
void script_tick(void)
{
    script_rnd();
    if (cur_room && cur_room->exec_script)
        start_thread(0, cur_room->exec_script, cur_room->header->size_exec, 1);
    run_threads();
}

// The PS1 clears flag array 10 (its first 128 bits) with the variables; here
// it is cleared just before the AOT check that sets it again, so that the
// status screen, opened between two frames, still sees this frame's.
void script_aot_frame_reset(void)
{
    memset(flags[FLAGS_ITEM_USABLE], 0, 16);
}

void script_set_var(int n, int value) { *var(n) = (int16_t)value; }
int script_get_var(int n) { return *var(n); }

void script_camera_changed(int previous, int cam)
{
    vars[VAR_CUT_OLD] = previous;
    vars[VAR_CUT] = cam;
}

void script_room_enter(const Room *room)
{
    cur_room = room;
    script_rnd();
    vars[VAR_AOT_FRONT] = vars[VAR_AOT_HERE] = vars[VAR_ITEM_USED] = -1; // FUN_8004fb28
    memset(flags[FLAGS_ITEM_USABLE], 0, 16);
    for (int c = 0; c < MASK_CAMERAS; c++) // FUN_8004f5a0: 256 bytes from 0x800cc524
        memset(flags[FLAGS_MASKS + c], 0xFF, 16);
    memset(aots, 0, sizeof(aots));
    memset(threads, 0, sizeof(threads));
    for (int i = 0; i < 32; i++)
        cam_map[i] = i;
    // The room start (0x80046660) clears 1:0x0c-0x1f (the held camera, the bars, the shaking), the
    // door before it group 2 (0x80025274): some scenes end in a door with both still set (601, 607)
    for (int i = 0x0C; i < 0x20; i++)
        flag_set(1, i, 0);
    for (int i = 0; i < 0x20; i++)
        flag_set(2, i, 0);
    script_unknown_ops = 0;

    // init script: run function 0 to completion
    if (room->init_script) {
        Thread *t = start_thread(0, room->init_script, room->header->size_init, 0);
        for (int guard = 0; t && t->active && guard < 64; guard++) {
            t->sleep = 0;
            run_thread(t);
        }
        if (t)
            t->active = 0;
    }
    // the main script's function 0 in thread 1 (FUN_8004fb28); thread 0 is
    // its function 1's, every frame (script_tick)
    if (room->exec_script)
        start_thread(1, room->exec_script, room->header->size_exec, 0);

    // Doors the converter found in the scripts but that were not set (the init
    // script stopped early at an unsupported opcode): add them so every room
    // stays reachable. Not in the extra modes: there the scripts leave out all but the way (307, 21B).
    for (int i = 0; !flag_get(FLAG_EXTRA_MODE) && i < room->header->num_doors; i++) {
        const RoomDoor *d = &room->doors[i];
        if (d->aot >= NUM_AOTS || aots[d->aot].active)
            continue;
        Aot *a = &aots[d->aot];
        a->active = 1;
        a->type = SCE_DOOR;
        a->sat = d->sat;
        a->floor = d->floor;
        memcpy(a->x, d->x, sizeof(a->x));
        memcpy(a->z, d->z, sizeof(a->z));
        uint8_t *p = a->data;
        int16_t dir = (int16_t)(d->next_dir / 8);
        memcpy(p, d->next, 6);
        memcpy(p + 6, &dir, 2);
        p[8] = d->next_stage - 1;
        p[9] = d->next_room;
        p[10] = d->next_camera;
        p[11] = d->next_floor;
        p[13] = d->door_type;
        p[15] = d->key_id;
        p[16] = d->key_type;
    }

    // All threads once before the first picture (0x8004fba4): most rooms put their enemies, objects
    // and effects there in the main script's function 0, a few choose the camera
    run_threads();
}
