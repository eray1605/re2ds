// re2ds - Resident Evil 2 for the Nintendo DS (work in progress).
//
// Main screen: pre-rendered background on BG3 (8 bpp bitmap, double-buffered
// in VRAM A) with the 3D layer (BG0) on top: Leon plus the foreground masks
// as depth-tested quads.
// Sub screen: debug text and the room menu (SELECT).
//
// Conventions (verified with tools/ds_preview.py, see formats.h):
//   world units = RE2 game units = DS 20.12 fixed point, -Y is up,
//   camera = lookAt(from, to, up = -Y), models face +X, facing = (cos a, 0, -sin a).
#include <nds.h>
#include <filesystem.h>
#include <dirent.h>
#include <strings.h>
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "assets.h"
#include "script.h"
#include "died.h"
#include "door.h"
#include "debugtop.h"
#include "enemies/game.h"
#include "enemy.h"
#include "movie.h"
#include "roomfx.h"
#include "save.h"
#include "plc.h"
#include "turn.h"
#include "effect.h"
#include "music.h"
#include "menu.h"
#include "msgtop.h"
#include "ending.h"
#include "options.h"
#include "sound.h"
#include "subs.h"

// Leon's first playable room and the camera the converter picked a spawn for
#define START_STAGE 1
#define START_ROOM 0x00
// New game: Leon at the burning wreck at the east end of the street (camera
// 0), looking west, where the PS1 starts after the intro. Position chosen by
// eye; the original start data is not located yet. Zombie 0 lies close by
// and gets up two seconds in (room script exec function 2).
#define START_X 19800
#define START_Z 300
#define START_DIR 16384  // DS units: -X
#define START_CAM 0

// Animation numbers in leon.bin: 10 PLD animations, then the PL00W00 set.
// Leon's moves come from the weapon set (PLW, animations from 10 on), three
// per health level Fine / Caution / Danger (tables at 0x80010bc0 ff.): walk
// 0 / 3 / 6, run 1 / 4 / 7, stand 2 / 5 / 8. Hurt, he limps.
#define PLW_FIRST 10
static const uint8_t anim_walk_tbl[3] = { 0, 3, 6 }, anim_run_tbl[3] = { 1, 4, 7 },
                     anim_idle_tbl[3] = { 2, 5, 8 };
// turning per game frame (4096 = 360 degrees): walking, running, backing
// up, on the spot (0x80010bc8, 0x80010bd4, 0x80010bdc, 0x80010be4)
static const uint8_t turn_walk[3] = { 40, 32, 16 }, turn_run[3] = { 56, 48, 24 },
                     turn_back[3] = { 40, 16, 16 }, turn_spot[3] = { 80, 48, 32 };
static int health_level(void);
#define ANIM_WALK (PLW_FIRST + anim_walk_tbl[health_level()])
#define ANIM_RUN (PLW_FIRST + anim_run_tbl[health_level()])
#define ANIM_IDLE (PLW_FIRST + anim_idle_tbl[health_level()])
// Special moves (player states 8 and 9, pl_move_08 / pl_move_09 at
// 0x8003b6e4 / 0x8003ba78) use the room's own animation set (RBJ, see
// tools/rbj2ds.py): in room/<rdt>_rbj.bin (the room's player set) they are
// animations 6..9 when the set has them (rbj_moves).
enum { RBJ_CLIMB = 6, RBJ_JUMP = 7, RBJ_FALL = 8, RBJ_LAND = 9 };
// Rooms 306 and 405 hold Sherry's instead: she pulls herself up with more trouble
static const uint8_t rbj_move_keys[2][4] = { { 50, 15, 20, 20 }, { 133, 30, 20, 38 } };
#define JUMP_FALL_KEY 13    // the jump turns into the fall at frame 0x0E
#define JUMP_FALL_KEY_SHERRY 25 // ... hers at 0x1A (0x8003bb1c)

#define LEVEL_HEIGHT 1800   // one floor level (0x708): climb and jump height
#define CLIMB_REACH 700     // probe distance in front of Leon for climb / jump boxes

// Game logic rate. The PS1 game waits VSync(2) per gameplay frame (0x80013c94
// sets the wait to 2), so it runs at 25 Hz on PAL (SLES-00972, our disc) and
// 30 Hz on NTSC. One animation keyframe and one root-motion step per tick.
#define GAME_HZ 25
#define DS_HZ 60

// Turn speeds per game tick in RE2 units (4096 = 360 degrees), Fine state
// (docs/player-control.md). Applied per DS frame scaled to DS units.
#define TURN_PER_FRAME(t) ((t) * 8 * GAME_HZ / DS_HZ)

#define PLAYER_RADIUS 400
// obj+0x90 / 0x9a by who is played (0x80039378): Leon 450 (the walls ask with 400 here), the women 350, Sherry 250
static int body_half(int leons);
#define DOOR_REACH 620      // action button probe distance in front of Leon
#define FADE_STEPS 8        // frames per fade (brightness 0 -> -16)

// The background bitmap is 256x256 at 8 bpp = 64 KB, exactly VRAM E; its rows
// below the screen stay as movie_end cleared them (seen when the picture shakes).
// A new camera's picture is unpacked into RAM and copied over in the vblank that
// shows the first 3D frame of it, so all four big banks hold textures.
#define BG_BYTES (BG_WIDTH * BG_HEIGHT)
static uint8_t bg_ram[BG_BYTES] __attribute__((aligned(32)));

// Rooms 200 and 216 pan one view upwards (sce_scr_move 0x6d): a second picture belongs above the
// camera's, and scroll moves the window over both, 0 = the camera's alone, 240 = the one above.
static struct {
    uint8_t *above;                   // the picture above, 256 x 192 in the same palette, or NULL
    int scroll;                       // PS1 rows (0x800cc090)
    int due;                          // the view changed: show it with the next 3D frame
    uint16_t palette[256];
} pan;

typedef enum { ST_IDLE, ST_WALK, ST_RUN, ST_BACK, ST_TURN, ST_AIM, ST_FIRE, ST_RELOAD, ST_CLIMB, ST_JUMP, ST_FALL, ST_LAND,
               ST_PICKUP, ST_PUSH,
               ST_HURT, ST_SCRIPT, ST_GRABBED, ST_DEAD } PlayerState; // script: plc.c; held / killed: enemies/victim.c

typedef struct {
    uint8_t stage, room;
} RoomRef;

static Room room;
static int cur_stage, cur_room;
static char bg_prefix[16];    // e.g. "room10a"
static Model leon;
static void *room_zones;             // the room's path zones (may be absent)
static Model rbj;                   // the room's animations for Leon (special moves, cutscenes)
static int rbj_moves;                // rbj holds climb / jump / fall / land: 1 the grown-ups', 2 Sherry's
// The room's object models (items lying around, ...: tools/obj2ds.py), placed
// by obj_model_set; index = the model's number in the room
#define MAX_OBJECTS 32
#define OBJ_MAGIC 0x31424F52  // "ROB1"
// Their textures (up to 190 KB in a room) are uploaded only for placed models,
// after the room's first enemies have theirs, items first, within a budget:
// an enemy without texture memory is invisible.
#define OBJ_TEX_BUDGET (104 * 1024) // (96 KB and what the water of room 409 takes more than a plain texture)
static uint8_t *obj_data;             // room<id>_obj.bin
static int obj_count, obj_tex_count;
static int obj_tex[MAX_OBJECTS];
static uint8_t obj_tex_state[MAX_OBJECTS]; // 0 not uploaded, 1 uploaded, 2 no room for it
static uint8_t obj_tex_half[MAX_OBJECTS];  // to be uploaded at half the size (plan_object_textures)
static int obj_tex_used;              // bytes uploaded in this room
// How a texture of a see-through or animated model is drawn (upload_object_texture)
#define OBJ_FRAMES 16
static struct {
    uint8_t solid;     // obj_tex holds the parts that hide what is behind them
    uint8_t alpha;     // ... or with this alpha (blending half and half), else 31
    uint8_t palettes;  // frames: obj_tex with the palettes of frame[]
    uint8_t veils;     // frames: textures with an alpha per texel in frame[]
    uint8_t shift;     // the veils are this much smaller (2^-shift)
    uint8_t half;      // obj_tex has half the width and height
    uint8_t level;     // what they take from the picture on average (red + green + blue)
    int frame[OBJ_FRAMES];
} obj_look[MAX_OBJECTS];
static int objects_ready;             // the room's init scripts have run
static struct {
    uint8_t placed, hidden;
    uint8_t type;      // obj_model_set ins[2]: 2 = a crate that falls off ledges
    uint16_t flags;    // ins[10] | 1 (obj[0]): OBJ_*; 0x10: drawn in every camera
    uint16_t flags_hi; // its upper half (obj+2, member 1): OBJ_HI_*
    uint16_t attr;     // ins[12] (obj+0x10): OBJ_ATTR_*
    uint8_t anim, hold, frames; // ins[3] - ins[5]: 0x82 = palettes in a loop, ticks each, how many
    uint8_t tick;
    uint8_t shape;     // ins[8] (obj+0x10e): type 1, which tiles its surface has (water_shapes)
    int16_t pos[3], dir[3];
    int16_t box_ofs[3];     // its collision box: the middle from pos (x, y, z; ins[26], [28], [30])
    uint16_t box_half[3];   // ... and half its size (x, y, z; ins[32], [34], [36])
    uint8_t parent;    // what it hangs on (obj+0x80; obj_model_set ins[7], super_set): 0 the room,
                       // 0x40 Leon, 0x80 | k a character (0 Leon, 1 the partner, 2 + slot an
                       // enemy), 0xc0 | n room object n
    uint8_t part;      // 0x80 | that character's part, else the whole of it
    uint8_t aot;       // the AOT it is in (obj+0x0b, member 9)
    uint8_t push;      // ticks Leon has walked against it (obj+0x144)
    uint8_t fall;      // type 2: 0 rests, 1 starts, 2 tips over the edge, 3 / 4 the bounce (obj+4)
    uint8_t fall_t;
    int8_t fall_dx, fall_dz;
    int16_t fall_speed, fall_accel, fall_turn, fall_angle, fall_y, fall_ground;
    int16_t tilt[2];   // drawn turned about x / z by the fall (RE2 units)
    uint8_t burst;     // its polygons fly apart: ticks since, 1 = the first (part flags 0x4a)
    uint8_t shown;     // it was drawn in this frame, standing in the room
} objects[MAX_OBJECTS];
// obj[0] of a room object (obj_model_set's be_flg | 1)
#define OBJ_ON 0x0001
#define OBJ_NO_BOX 0x0002       // nothing collides with it (FUN_80034a78)
#define OBJ_NO_WALLS 0x0008     // the room's boxes do not stop it (FUN_80048e00)
#define OBJ_PUSHABLE 0x0080     // Leon pushes it (FUN_80033b10)
#define OBJ_CLIMBABLE 0x0100    // he climbs onto it (FUN_80035a2c)
#define OBJ_HI_HIDDEN 0x0008    // not drawn, by the script (member 1; 0x80033fd8, characters 0x8002679c)
#define OBJ_HI_APART 0x0020     // two with it do not stop each other (0x80034e00; 112's boxes)
// obj+0x10
#define OBJ_ATTR_OFF 0x20       // off when it is set (0x80051698): what lies in a locker, a desk or a box
#define OBJ_ATTR_UNLIT 0x10     // the room's lights leave it alone (0x80034168)
#define OBJ_ATTR_BLEND 0x02     // its semi-transparent texels blend, the way bits 2-3 say:
#define OBJ_BLEND(attr) ((attr) >> 2 & 3) // 0 half and half, 1 added, 2 subtracted, 3 a quarter added
static Model rbj_enemy[MAX_ENEMIES];  // the room's animations per enemy slot (Kendo in 101)
static Masks masks;
static int have_masks;
static int leon_tex[3];
static int mask_tex = -1;
static int mask_at, mask_used;       // the rows of it the shown view's masks take: from, how many
static int bg_id;
static void *room_bank;             // the room's sound bank (footsteps, room effects)
static int cur_cam = -1;
static struct {           // mirror_set (game_mirror_set)
    uint8_t on, axis;
    int16_t plane, low, high;
} mirror;
static int8_t first_child[64], next_sibling[64];

static const RoomRef *room_index;
static int room_count;
static const Aot *near_aot;         // trigger the action button would activate
static uint32_t pending_keys;       // keys pressed since the last game tick
static int game_tick_acc;           // accumulates GAME_HZ per DS frame
static uint8_t slow_motion;         // 2 / 3: every other DS frame counts (0x800d76ca = 4 VSyncs a frame)
static const char *message_text;    // open message, NULL = none
static uint8_t lock_open[128];      // door locks opened (key id & 0x7F)
static SaveSlot saves[SAVE_SLOTS];  // re2ds.sav as last read
static InvSlot item_box[BOX_SLOTS]; // the item box (the same in every save room)
#define FIRST_FILE 0x68              // the documents: items 0x68-0x80
#define NUM_FILES 25
static uint32_t files_found;         // bit n: document FIRST_FILE + n
#define MAP_PAGES 20
static uint32_t map_seen[MAP_PAGES];  // the map: bit n = piece n of the page visited (PS1 array 9)
static uint16_t save_count;         // saves of this game so far
// For the ending's rank: the play time (the PS1 adds the VSyncs since the
// start or the load to the saved count, 0x800cc2a0) and the first aid sprays
// used (0x800cc2be, counted on the status screen)
static uint32_t play_base;          // 1/60 s from the save
static u64 play_start;              // tickGetCount() at the start or the load
static uint16_t sprays_used;

static uint32_t play_frames(void)
{
    return play_base + (uint32_t)((tickGetCount() - play_start) * 60 / TICK_FREQ);
}
static int last_slot;               // the slot saved to or loaded from

static struct {
    int32_t x, y, z;
    int16_t dir;
    PlayerState state;
    int anim, key;
    int slope;                // RoomBox index of the slope/stairs Leon is on, -1 = none
    int32_t fall_speed;       // jump down: rises by 1 per tick, y += speed * 30 (pl_move_09)
    const Model *set;         // animation set: &leon, &rbj or an enemy's (held)
    int32_t slope_base;       // height of that slope's bottom edge
    int16_t hp;               // 200 at the start (PS1 obj+0x156)
    uint8_t aim_raised;       // weapon up (phase 1 of pl_move_05_aim)
    uint8_t aim_posture;      // 0 straight, 1 up, 2 down
    int8_t aim_target;        // enemy the auto-aim turns to, -1 none
    uint8_t aim_change;       // DS frames left to turn to another one (phase 5, 0x800424d0)
    int32_t aim_x, aim_z;
    uint8_t shot;             // fired this tick (zombies hear it)
    uint8_t fire_held;        // R + A held (continuous fire)
    uint8_t auto_stop;        // continuous fire: playing the stop move
    uint8_t ammo_tick;        // continuous fire: uses a round every 8 calls (FUN_80065594)
    uint8_t saved_once;       // survived a bite once with 0 HP (PS1 0x800c7948 & 0x1000)
    int16_t hurt_push;        // ST_HURT: pushed this far along his facing per tick ...
    uint8_t hurt_ticks;       // ... for this many ticks
    uint8_t hurt_angled;      // ... or away from a damage area (SCE_DAMAGE), at hurt_angle
    int16_t hurt_angle;
    uint8_t down_face;        // ... on his face: each key takes 3 off, else 5
    uint8_t down;             // ST_HURT: knocked down, the step (0 = just hurt), see down_tick
    int16_t down_time;        // ... frames he lies there
    int16_t down_speed;       // ... thrown so far a tick along his facing
    int16_t down_first;       // ... the enemy's moves for him: the first in player.set
    int8_t down_by;           // ... who threw him: the enemy's slot (game_player_tossed)
    PlayerFling fling;        // ... thrown by the alligator or Mr. X (game_player_flung)
    uint8_t zone;             // the last AOT he was in (obj+0x0b, member 9)
    uint8_t type;             // who is played (obj+8, member 6): VAR_PLAYER_TYPE at the door (player_change)
    int16_t member[4];        // members 0x17-0x1a (obj+0x1d4-0x1da), the scripts' own use
    uint16_t status;          // bits 12-15 of obj+0x10e (member 7), as the scripts leave them
    uint16_t flags, flags_hi; // obj+0 (members 0 / 1) as the scripts left it: CHAR_* (enemy.h)
    uint8_t lock;             // obj+0x1d3 (member 0x2b) as a script set it: 0x80 nothing can hit him
    int16_t water;            // the surface of the water he stands in (SCE_WATER), 0 none
    int32_t prev_x, prev_z;   // where he stood a tick ago (obj+0x4a / 0x4e: the side he meets an object from)
    uint8_t poison;           // poisoned (0x800c7a0c) ...
    uint8_t poison_tick;      // ... ticks to the next HP lost (0x800c7a0e)
    int8_t on_object;         // the crate he stands on (0x800c79d8), -1 none
    uint8_t push_step;        // ST_PUSH (pl_move_0a): obj+6
    uint8_t pushing;          // an object gave way this tick (0x800c77d4 & 0x2000)
    uint8_t push_grace;       // ticks he keeps pushing without it (the move's loop has a still frame)
    uint8_t pool;             // dead: ticks his shadow has grown into a pool (routine 7, 0x8003ce98)
    Plc plc;                  // the room script moves him (ST_SCRIPT)
} player;
#define PLAYER_HP 200
int game_player_max_hp(void) { return player.type == PLAYER_TOFU ? 400 : PLAYER_HP; } // obj+0x162 (0x80038e74)

// Fine / Caution / Danger as the PS1 works it out (hp < 101 or poisoned, hp < 21: 0x8003979c)
static int health_level(void) { return player.hp < 21 ? 2 : player.hp < 101 || player.poison ? 1 : 0; }

int game_player_type(void) { return player.type; }
static int claire_type(int type) { return type < 10 && (type & 1); }
int game_claire(void) { return claire_type(player.type); }

static void *voice_bank;            // the player's voice (CORE00, Ada's CORE0E; PS1 bank 4)
static void *title_bank;            // the title screen's in its place (CORE11), only there
static void *weapon_bank;         // ARMSnn (PS1 bank 1): the shot is sound 0

static void room_sound(int sound) // heard the same everywhere
{
    sound_play_flat(room_bank, sound);
}
static void *enemy_bank;            // the room's enemy sounds (ENEMSE set, bank 3)
static void *partner_bank;          // ARMS02 for the partner's shots, loaded at her first
static uint8_t *enemy_pairs;        // voice kind pairs per set (enemse2ds.py)
// Leon's death (COMMON/BIN/DIEDEMO.BIN, loaded at 0x80190000; its states are
// in table 0x80193560 and run once per game tick):
//   wait     a delay by killer (table 0x8019338c: zombies 95 ticks); the
//            common voice clip 0 starts (xa_on 1, 0: the main loop sets
//            0x800c77b4 bit 4 when Leon's HP drop below 0)
//   flash    the screen fades to white, faster and faster, and stays white
//            while that clip still plays (0x801902fc)
//   orbit    black background; a free camera 3000 away and 1000 above Leon's
//            hip circles him and closes in (0x80191200, parameters per
//            killer in 0x801933ac, the zombie row used here)
//   picture  splashes of blood and YOU DIED behind him (died.c), his light flashes red (0x80190e88)
//   fade     the camera rises and spins, the light dies, the screen fades
//            out (0x80191080); the PS1 then goes to the title, here a new
//            game starts
enum { DIE_OFF, DIE_WAIT, DIE_FLASH, DIE_ORBIT, DIE_PICTURE, DIE_FADE };
// Who killed him (0x800c79a8, set with 0x800c77b4 & 0x100): only the kills with a scene of their
// own name him, a plain blow does not. type 0 = nobody
static struct { int16_t slot, type, later; } killer;
// by the killer's type (0x80193550): the wait before the flash (0x8019338c) and the free camera
// (0x801933ac). The first form of 0x34 comes as 0x134: its own wait, 0x33's camera
typedef struct {
    uint8_t type;
    int16_t wait, radius, shrink, rise;
    int16_t spin_same, angle_same;  // Leon and his killer look the same way ...
    int16_t spin_face, angle_face;  // ... or not
    int16_t eye, ticks;             // eye height over the point it circles, how long
    uint8_t whose, bone;            // that point: a part of Leon (0) or of his killer (1)
} DieRow;
static const DieRow die_rows[] = {
    { 0x00, 180, 3000, 8, -5, 2, 600, 2, 1500, -1000, 91, 0, 0 },    // any other
    { 0x10, 95, 3000, 8, -5, 2, 600, 2, 1500, -1000, 91, 0, 0 },     // zombies
    { 0x22, 10, 3500, 8, -4, 7, 0, -7, 2048, -1000, 96, 0, 0 },
    { 0x20, 90, 3500, 10, 20, 4, 600, -4, 1500, -600, 86, 0, 2 },
    { 0x30, 145, 3000, 8, 2, 4, 600, -4, 1500, -600, 150, 0, 1 },
    { 0x27, 145, 3000, 8, 2, 4, 600, -4, 1500, -600, 120, 0, 8 },
    { 0x2e, 0, 3000, 8, 2, 4, 600, -4, 1500, -600, 120, 0, 8 },
    { 0x33, 84, 3600, 8, 2, 4, 600, -4, 1500, -600, 86, 0, 0 },
    { 0x31, 81, 3000, -6, 8, 8, 600, -8, 1500, -600, 82, 0, 0 },
    { 0x23, 0, 4000, 8, -10, 12, 600, 12, 1500, -2000, 75, 0, 0 },
    { 0x2a, 0, 3000, 8, -10, 2, 600, 2, 1500, -600, 83, 0, 0 },
    { 0x2b, 90, 3000, 8, -10, 2, 600, 2, 1500, -600, 81, 0, 0 },
    { 0x34, 95, 3500, 8, -10, 2, 600, 2, 1500, -600, 81, 0, 0 },
    { 0x36, 100, 8600, 4, -10, 2, 2148, -2, 1948, 1800, 85, 1, 0 },
    { 0x24, 10, 3500, 8, -4, 7, 0, -7, 2048, -1000, 96, 0, 0 },
};
#define DIE_SCREEN 290              // projection distance of the free camera (not traced)
static struct {
    int step, t;
    int32_t flash, flash_v, flash_a; // 0x80193706 / 04 / 00
    int32_t radius, shrink;         // 0x80193728 / 30
    int angle, spin;                // 0x8019372c / 2e, 4096 = 360 degrees
    int32_t rise, rise_acc;         // 0x80193700 / 36: eye height speed (-Y is up)
    int32_t eye[3], at[3];          // 0x8019370c, 0x80193718
    int ambient, light[3];          // the room light the PS1 changes (obj + 4, + 10)
    int partner;                    // the partner died (0x80193734): the camera circles her
    int lone;                       // no killer is named: a slow flash, then the picture at once
    const DieRow *row;
} die;
static RoomCamera die_cam;          // the free camera while die.step >= DIE_ORBIT

static void render_frame(void);
static int floor_sound(void);
static void check_camera_switch(void);
static void move_forward(int32_t dist);
static void rocket_reset(void);
static void bolts_reset(void);
static void draw_bolts(void);
static int object_blocks(int32_t from_x, int32_t from_z, int32_t x, int32_t z, int32_t y);
static void update_height(void);

// ---------------------------------------------------------------- loading
// Writes into texture VRAM (banks A-D), which the CPU can only reach while
// they are mapped as LCDC, 16 bits at a time. dst and bytes even.
static void texture_write(void *dst, const uint8_t *src, int bytes)
{
    if (!dst)
        return;
    uint8_t cr_a = VRAM_A_CR, cr_b = VRAM_B_CR, cr_c = VRAM_C_CR, cr_d = VRAM_D_CR;
    VRAM_A_CR = VRAM_ENABLE | VRAM_A_LCD;
    VRAM_B_CR = VRAM_ENABLE | VRAM_B_LCD;
    VRAM_C_CR = VRAM_ENABLE | VRAM_C_LCD;
    VRAM_D_CR = VRAM_ENABLE | VRAM_D_LCD;
    volatile uint16_t *d = dst;
    for (int i = 0; i < bytes / 2; i++)
        d[i] = src[2 * i] | src[2 * i + 1] << 8;
    VRAM_A_CR = cr_a;
    VRAM_B_CR = cr_b;
    VRAM_C_CR = cr_c;
    VRAM_D_CR = cr_d;
}

void game_texture_write(void *dst, const uint8_t *src, int bytes) { texture_write(dst, src, bytes); }

// While the CPU writes texture memory the 3D hardware reads nothing from it: whatever it draws then
// is invisible or grey. It draws from line 214 on (48 lines ahead) to line 191, so what is loaded
// in the running game has to fit between 192 and there. TEXTURE_LINE is what one line's time moves
// at the slowest measured (64 KB took 32 to 43 lines).
#define TEXTURE_LINE 1500
#define TEXTURE_LAST 212
static int view_hidden = 1;         // a room is being loaded: nothing is on the screen yet

// Before a texture of this size is loaded: waits for a vblank it fits into
void game_texture_wait(int bytes)
{
    if (view_hidden)
        return;
    int line = REG_VCOUNT;
    if (line < 192 || line + bytes / TEXTURE_LINE + 1 > TEXTURE_LAST)
        swiWaitForVBlank();
}

// One 256x256 texture for the camera masks, reserved before the enemy and
// effect textures: allocating it anew per camera (up to 64 KB) failed once
// texture memory got fragmented and left the masks white (room 102).
#define MASK_TEX_HEIGHT 256
static void reserve_mask_texture(void)
{
    uint8_t *zero = calloc(1, 256 * MASK_TEX_HEIGHT);
    static const uint16_t black[256];
    if (!zero)
        return;
    DC_FlushRange(zero, 256 * MASK_TEX_HEIGHT);
    glGenTextures(1, &mask_tex);
    glBindTexture(0, mask_tex);
    if (!glTexImage2D(0, 0, GL_RGB256, TEXTURE_SIZE_256, TEXTURE_SIZE_256, 0,
                      TEXGEN_TEXCOORD | GL_TEXTURE_COLOR0_TRANSPARENT, zero)) {
        glDeleteTextures(1, &mask_tex);
        mask_tex = -1;
    } else {
        DC_FlushRange(black, sizeof(black));
        glColorTableEXT(0, 0, 256, 0, 0, black);
    }
    free(zero);
}

static void fatal(const char *msg)
{
    consoleDemoInit();
    printf("\x1b[1;1HERROR:\n%s\n", msg);
    while (1)
        swiWaitForVBlank();
}

static void upload_leon_textures(void);

// Texture memory anew for every room, once the old room's textures are
// gone: the long-lived ones (Leon, the camera masks, the effects, the
// shadows) first, as at boot. After many rooms the free texture memory had
// fallen apart into pieces too small for a 4-page enemy: room 207's zombies
// in shirts (type 0x1f, 128 KB) stayed invisible now and then on coming back
// from the darkroom, although they fit with room to spare on a fresh start.
static void textures_rebuild(void)
{
    glResetTextures();
    mask_tex = -1;
    mask_at = mask_used = 0;
    upload_leon_textures();
    reserve_mask_texture();
    effect_load();
    enemy_shadow_init();
}

// The files of who is played (PS1: PLD numbers 0x8009c350; tools/build_assets.sh). Leon's clothes 4
// and 6 (from room 410 on, the bandage) are the meshes of 0 and 2 with another picture; 8 and 10 are
// those chosen in room 208.
static const char *player_model(void)
{
    switch (player.type) {
    case 2: case 6: return "pl02";
    case 8: return "pl08";
    case 10: return "pl0a";
    case PLAYER_ADA: return "pl0e";
    case 1: case 5: return "pl01"; // Claire's go the same way (0x8009c350)
    case 3: case 7: return "pl03";
    case 9: return "pl09";
    case PLAYER_SHERRY: return "pl0f";
    case PLAYER_HUNK: return "pl0c";
    case PLAYER_TOFU: return "pl0d";
    }
    return "leon";
}
static const char *player_picture(void)
{
    static const char *const other[8] = { [4] = "pl04", [5] = "pl05", [6] = "pl06", [7] = "pl07" };
    return player.type < 8 && other[player.type] ? other[player.type] : player_model();
}

static int leon_tex_item = -1;      // the weapon whose texture belongs on his page, -1 none yet
static void apply_weapon_texture(int item);

static void upload_leon_textures(void)
{
    uint32_t size;
    char path[40];
    snprintf(path, sizeof(path), "nitro:/model/%s_tex.bin", player_picture());
    uint8_t *tex = asset_load(path, &size);
    if (!tex)
        fatal(path);
    // Texture and palette uploads use DMA, which reads RAM, not the CPU cache.
    DC_FlushRange(tex, size);
    int pages = leon.header->num_pages;
    glGenTextures(pages, leon_tex);
    for (int p = 0; p < pages; p++) {
        const uint8_t *page = tex + p * (512 + TEX_PAGE_WIDTH * TEX_PAGE_HEIGHT);
        glBindTexture(0, leon_tex[p]);
        glTexImage2D(0, 0, GL_RGB256, TEXTURE_SIZE_128, TEXTURE_SIZE_256, 0,
                     TEXGEN_TEXCOORD | (*(const uint16_t *)page ? 0 : GL_TEXTURE_COLOR0_TRANSPARENT), page + 512);
        glColorTableEXT(0, 0, 256, 0, 0, (const uint16_t *)page);
    }
    asset_free(tex);
    if (leon_tex_item >= 0) // after a door the page is the PLD's again
        apply_weapon_texture(leon_tex_item);
}

// The brightness of the shown background's colours, for water_alphas; view_count: the views so far
static uint8_t bg_level[256];
static int view_count;

// The view with a picture above it, in the vblank that shows the 3D frame just drawn: a scene moves
// Leon and the picture in the same tick. 48 KB, about 3.3 ms, well inside the vblank.
static int lower_menu;               // a menu covers the lower screen (game_lower_menu)
static uint16_t view_palette[256];   // ... and these are the covered picture's colours

static void pan_show(void)
{
    if (!pan.due || lower_menu)
        return;
    pan.due = 0;
    int rows = (pan.scroll * BG_HEIGHT + 120) / 240; // of the picture above
    if (rows)
        dmaCopy(pan.above + (BG_HEIGHT - rows) * BG_WIDTH, BG_GFX, rows * BG_WIDTH);
    if (rows < BG_HEIGHT)
        dmaCopy(bg_ram, (uint8_t *)BG_GFX + rows * BG_WIDTH, (BG_HEIGHT - rows) * BG_WIDTH);
    for (int i = 1; i < 256; i++)
        BG_PALETTE[i] = pan.palette[i];
}

static void pan_free(void)
{
    asset_free(pan.above);
    pan.above = NULL;
    pan.due = 0;
}

static void pan_load(int cam, const uint16_t *palette)
{
    char path[64];
    snprintf(path, sizeof(path), "nitro:/bg/%s_cam%02d_up.bin", bg_prefix, cam);
    uint8_t *packed = asset_load(path, NULL);
    pan.above = packed ? asset_alloc(BG_WIDTH * BG_HEIGHT) : NULL;
    if (pan.above) {
        decompress(packed, pan.above, LZ77);
        DC_FlushRange(pan.above, BG_WIDTH * BG_HEIGHT);
        memcpy(pan.palette, palette, sizeof(pan.palette));
        pan.due = 1;
    }
    asset_free(packed);
}

void game_background_scroll(int rows)
{
    rows = rows < 0 ? 0 : rows > 240 ? 240 : rows;
    if (pan.above && rows != pan.scroll)
        pan.due = 1;
    pan.scroll = rows;
}

// Rows of the view's masks into their texture (from mask_at on), at the start of a vblank.
#define MASK_ROWS 96                // 24 KB, 12 to 17 lines
static void mask_write(int row, int rows)
{
    uint8_t *to = glGetTexturePointer(mask_tex);
    if (!to || rows <= 0)
        return;
    uint32_t banks = VRAM_CR;
    VRAM_CR = VRAM_ENABLE * 0x01010101u; // A-D as LCDC
    dmaCopyHalfWords(3, masks.pixels + 256 * row, to + 256 * (mask_at + row), 256 * rows);
    VRAM_CR = banks;
}

static void mask_colours(void)
{
    glBindTexture(0, mask_tex);
    glColorSubTableEXT(0, 0, 256, 0, 0, masks.palette);
}

// background, masks and the first 3D frame of camera cam
static void show_camera_view(int cam)
{
    char path[64];
    pan_free();

    // Background: unpack into the hidden buffer; it is shown at the end,
    // together with the first 3D frame of the new camera.
    snprintf(path, sizeof(path), "nitro:/bg/%s_cam%02d.bin", bg_prefix, cam);
    BgHeader *bg = asset_load(path, NULL);
    if (!bg) {
        // a few rooms (e.g. 30C) repeat one camera and store a single image
        snprintf(path, sizeof(path), "nitro:/bg/%s_cam00.bin", bg_prefix);
        bg = asset_load(path, NULL);
    }
    if (!bg || (bg->magic != BG_MAGIC && bg->magic != BG_MAGIC_UP))
        fatal(path);
    decompress(bg + 1, bg_ram, LZ77);
    if (bg->magic == BG_MAGIC_UP)
        pan_load(cam, bg->palette);
    for (int i = 0; i < 256; i++) // (entry 0 is shown black)
        bg_level[i] = i ? (bg->palette[i] & 31) + (bg->palette[i] >> 5 & 31) + (bg->palette[i] >> 10 & 31) : 0;
    view_count++;
    // a camera cut stops the main loop for a few frames (reading and
    // unpacking); the music then caught up with the frames at once and its
    // notes stumbled (the main hall cuts often): it keeps up between the steps
    music_frame();

    // masks for this camera (optional), into the texture reserved at start
    if (have_masks)
        asset_free(masks.data);
    snprintf(path, sizeof(path), "nitro:/mask/%s_cam%02d.bin", bg_prefix, cam);
    have_masks = mask_tex >= 0 && masks_load(&masks, path);
    if (have_masks && masks.header->tex_height > MASK_TEX_HEIGHT) {
        asset_free(masks.data);
        have_masks = 0;
    }
    int late = 0, late_row = 0; // what goes with the new picture, below
    if (have_masks) {
        DC_FlushRange(masks.data, 512 + sizeof(MaskHeader) + 256 * masks.header->tex_height);
        // The old picture still shows, with its masks: the new ones go to the other end of the
        // texture. What does not fit beside the old ones comes last, in the vblank of the cut
        // (3 % of the cuts have too many rows for that; a few of them show in the old picture).
        int rows = masks.header->used_height;
        mask_at = mask_used && !mask_at ? MASK_TEX_HEIGHT - rows : 0;
        mask_used = rows;
        late = pan.due ? 0 : rows < MASK_ROWS ? rows : MASK_ROWS;
        late_row = mask_at ? 0 : rows - late;
        int from = mask_at ? late : 0, to = from + rows - late;
        while (from < to) {
            int n = to - from > MASK_ROWS ? MASK_ROWS : to - from;
            if (!view_hidden)
                swiWaitForVBlank();
            mask_write(from, n);
            from += n;
        }
        if (pan.due)
            mask_colours();
    }
    music_frame();

    // The 3D layer shows what was flushed before the last vblank. Render the
    // new view now and flip the background in the same vblank, otherwise
    // Leon and the enemies stand at their old screen positions on the new
    // background until the next frame (or while the masks above load).
    DC_FlushRange(bg_ram, BG_BYTES);
    if (pan.due) { // the script sets the pan only after the cut: with the next frame (pan_show)
        view_hidden = 0;
        asset_free(bg);
        return;
    }
    render_frame();
    swiWaitForVBlank();
    if (have_masks) { // first: it has the shorter time (TEXTURE_LAST)
        mask_write(late_row, late);
        mask_colours();
    }
    view_hidden = 0;
    if (!lower_menu) // else game_lower_menu shows it
        dmaCopy(bg_ram, BG_GFX, BG_BYTES); // well inside the vblank (~4.5 ms)
    for (int i = 1; i < 256; i++)
        (lower_menu ? view_palette : BG_PALETTE)[i] = bg->palette[i];
    asset_free(bg);
}

static void set_camera(int cam)
{
    script_camera_changed(cur_cam, cam);
    cur_cam = cam;
    show_camera_view(cam);
}

static void delete_object_texture(int i)
{
    if (obj_look[i].solid)
        glDeleteTextures(1, &obj_tex[i]);
    int frames = obj_look[i].palettes ? obj_look[i].palettes : obj_look[i].veils;
    if (frames)
        glDeleteTextures(frames, obj_look[i].frame);
    memset(&obj_look[i], 0, sizeof(obj_look[i]));
}

static void free_objects(void)
{
    for (int i = 0; i < obj_tex_count; i++)
        if (obj_tex_state[i] == 1)
            delete_object_texture(i);
    if (obj_data)
        asset_free(obj_data);
    obj_data = NULL;
    obj_count = obj_tex_count = obj_tex_used = objects_ready = 0;
    memset(obj_tex_state, 0, sizeof(obj_tex_state));
    memset(objects, 0, sizeof(objects));
}

static int texture_size(int n) { int s = 0; while ((8 << s) < n) s++; return s; } // TEXTURE_SIZE_8 = 0

static uint32_t rd32(const uint8_t *p) { return p[0] | p[1] << 8 | p[2] << 16 | (uint32_t)p[3] << 24; }

static void load_objects(int stage, int id)
{
    char path[48];
    uint32_t size;
    free_objects();
    snprintf(path, sizeof(path), "nitro:/room/room%d%02x0_obj.bin", stage, id);
    obj_data = asset_load(path, &size);
    if (!obj_data)
        return;
    if (size < 8 || rd32(obj_data) != OBJ_MAGIC) {
        asset_free(obj_data);
        obj_data = NULL;
        return;
    }
    obj_count = obj_data[4] | obj_data[5] << 8;
    int textures = obj_data[6] | obj_data[7] << 8;
    if (obj_count > MAX_OBJECTS)
        obj_count = MAX_OBJECTS;
    if (textures > MAX_OBJECTS)
        textures = MAX_OBJECTS;
    DC_FlushRange(obj_data, size);
    obj_tex_count = textures;
    memset(obj_tex_half, 0, sizeof(obj_tex_half));
}

static void model_colour(void);
static uint16_t lit_diffuse, lit_glow; // the material light_at set
static int light_at(const uint8_t *L, int32_t x, int32_t y, int32_t z);
void game_light_part(const uint8_t *rgb);
uint8_t *game_light_record(int cam);
static const uint8_t *object_entry(int n) { return obj_data + 8 + 8 * obj_tex_count + 8 * n; }

// One texture of a room object into VRAM; 0 = no room
static int object_image(int *tex, int format, int w, int h, int params, const void *texels, const uint16_t *pal, int colours)
{
    glGenTextures(1, tex);
    glBindTexture(0, *tex);
    game_texture_wait(w * h);
    if (!glTexImage2D(0, 0, format, texture_size(w), texture_size(h), 0, TEXGEN_TEXCOORD | params, texels)) {
        glDeleteTextures(1, tex);
        return 0;
    }
    glColorTableEXT(0, 0, colours, 0, 0, pal);
    return 1;
}

// A palette entry as the PS1 draws it: nothing (0x0000), solid, or blended (bit 15, only with
// OBJ_ATTR_BLEND). The DS has an alpha instead of the PS1's four ways: what is subtracted is a black
// veil that is right over a background of brightness OBJ_BACK_DARK (water_alphas thins it where it
// is brighter), what is added light with the alpha that is right over OBJ_BACK_LIT (of 31).
// Measured over every view of the water: about 1 of 31 off on average (drawn solid, as before: 5).
#define OBJ_BACK_DARK 8
#define OBJ_BACK_LIT 8
static int veil_alpha(uint16_t c, int blend, uint16_t *colour)
{
    int r = c & 31, g = c >> 5 & 31, b = c >> 10 & 31, max = r > g ? r : g, alpha;
    max = b > max ? b : max;
    *colour = 0;
    if (blend == 2) {
        alpha = (r + g + b) * 31 / (3 * OBJ_BACK_DARK);
    } else {
        alpha = max * 31 / ((31 - OBJ_BACK_LIT) * (blend == 3 ? 4 : 1));
        if (max)
            *colour = (r * 31 / max) | (g * 31 / max) << 5 | (b * 31 / max) << 10;
    }
    return alpha > 31 ? 31 : alpha;
}

static int nearest_hue(uint16_t *hues, int *count, uint16_t c)
{
    int best = 0, dist = 1 << 20;
    for (int i = 0; i < *count; i++) {
        int dr = (hues[i] & 31) - (c & 31), dg = (hues[i] >> 5 & 31) - (c >> 5 & 31), db = (hues[i] >> 10) - (c >> 10);
        int d = dr * dr + dg * dg + db * db;
        if (d < dist)
            best = i, dist = d;
    }
    if (dist > 12 && *count < 8) {
        best = (*count)++;
        hues[best] = c;
    }
    return best;
}

// The veils of texture i: an A5I3 texture per frame. Large ones are halved: 32 KB for all frames.
#define VEIL_BYTES (32 * 1024)
static int upload_veils(int i, const uint8_t *px, const uint16_t *pal, int w, int h, int blend, int frames)
{
    int stride = w, wrap = 0, shift = 0;
    if (w == 128 && h == 128) { // the water's picture often repeats after 64 texels
        wrap = 1;
        for (int y = 0; y < 125 && wrap; y++) // (what the faces do not reach is not in the file)
            for (int x = 0; x < 125; x++)
                if (px[y * 128 + x] != px[(y & 63) * 128 + (x & 63)]) {
                    wrap = 0;
                    break;
                }
        if (wrap)
            w = h = 64;
    }
    while (((w * h) >> (2 * shift)) * frames > VEIL_BYTES)
        shift++;
    int vw = w >> shift, vh = h >> shift, n = 1 << shift;
    int level = 0;
    for (int k = 0; k < w * h; k++) {
        uint16_t c = pal[px[(k / w) * stride + k % w]];
        level += c & 0x8000 ? (c & 31) + (c >> 5 & 31) + (c >> 10 & 31) : 0;
    }
    if (vw < 8 || vh < 8 || obj_tex_used + vw * vh * frames > OBJ_TEX_BUDGET)
        return 0;
    uint8_t *out = malloc(vw * vh);
    if (!out)
        return 0;
    static uint16_t hues[8] __attribute__((aligned(4))); // (DMA does not reach the stack)
    memset(hues, 0, sizeof(hues));
    int count = 0, done = 0;
    for (; done < frames; done++) {
        uint8_t alpha[256] = { 0 }, hue[256] = { 0 };
        for (int k = 0; k < (frames > 1 ? 16 : 256); k++) {
            uint16_t c = pal[16 * done + k], colour;
            if (!(c & 0x8000))
                continue; // clear, or in the solid part
            alpha[k] = veil_alpha(c, blend, &colour);
            if (alpha[k])
                hue[k] = nearest_hue(hues, &count, colour);
        }
        for (int y = 0; y < vh; y++)
            for (int x = 0; x < vw; x++) {
                int sum = 0, best = 0;
                for (int v = 0; v < n; v++)
                    for (int u = 0; u < n; u++) {
                        int k = px[((y << shift) + v) * stride + (x << shift) + u];
                        sum += alpha[k];
                        if (alpha[k] >= alpha[best])
                            best = k;
                    }
                out[y * vw + x] = ((sum + n * n / 2) >> (2 * shift)) << 3 | hue[best];
            }
        DC_FlushRange(out, vw * vh);
        DC_FlushRange(hues, sizeof(hues));
        if (!object_image(&obj_look[i].frame[done], GL_RGB8_A5, vw, vh,
                          wrap ? GL_TEXTURE_WRAP_S | GL_TEXTURE_WRAP_T : 0, out, hues, 8))
            break;
    }
    free(out);
    if (done < frames) {
        if (done)
            glDeleteTextures(done, obj_look[i].frame);
        return 0;
    }
    // (a later frame's new colours are missing in the palettes of the frames before)
    for (int f = 0; f < frames; f++) {
        glBindTexture(0, obj_look[i].frame[f]);
        glColorSubTableEXT(0, 0, 8, 0, 0, hues);
    }
    obj_look[i].veils = frames;
    obj_look[i].shift = shift;
    obj_look[i].level = level / (w * h);
    obj_tex_used += vw * vh * frames;
    return 1;
}

// A picture at half the width and height: of each four texels the one nearest to their average, so
// that the palette stays. NULL: no memory
static uint8_t *halved(const uint8_t *px, const uint16_t *pal, int w, int h, int clear)
{
    uint8_t *out = aligned_alloc(32, w * h / 4), *to = out;
    if (!out)
        return NULL;
    for (int y = 0; y < h; y += 2)
        for (int x = 0; x < w; x += 2) {
            const uint8_t *at = px + y * w + x, four[4] = { at[0], at[1], at[w], at[w + 1] };
            int n = 0, sum[3] = { 0, 0, 0 }, best = 0, least = INT32_MAX;
            for (int k = 0; k < 4; k++) {
                if (clear && !four[k])
                    continue;
                n++;
                for (int c = 0; c < 3; c++)
                    sum[c] += pal[four[k]] >> 5 * c & 31;
            }
            for (int k = 0; n >= 2 && k < 4; k++) {
                if (clear && !four[k])
                    continue;
                int off = 0;
                for (int c = 0; c < 3; c++)
                    off += abs((pal[four[k]] >> 5 * c & 31) * n - sum[c]);
                if (off < least)
                    least = off, best = four[k];
            }
            *to++ = best; // (0 with three clear ones)
        }
    DC_FlushRange(out, w * h / 4);
    return out;
}

// The texture of model n. A model with OBJ_ATTR_BLEND lets the background through where its colours
// have bit 15 (water, glass, light), and one with ins[3] = 0x82 walks through palettes of 16 colours
// that lie one after another in its CLUT row (FUN_8003353c copies them to the one it is drawn with).
static int is_item_model(int n);

// The colours of a thing to take, its middle tones up to half brighter: they are drawn in full light
// already (OBJ_ATTR_UNLIT) and still sank into the dark rooms on the small screen
static const uint16_t *item_colours(const uint16_t *pal)
{
    static uint16_t bright[256] __attribute__((aligned(32)));
    for (int i = 0; i < 256; i++) {
        bright[i] = pal[i] & 0x8000;
        for (int c = 0; c < 15; c += 5) {
            int v = pal[i] >> c & 31;
            bright[i] |= (v + v * (31 - v) / 32) << c;
        }
    }
    DC_FlushRange(bright, sizeof(bright));
    return bright;
}

static void upload_object_texture(int n)
{
    int i = object_entry(n)[0] | object_entry(n)[1] << 8;
    if (i >= obj_tex_count || obj_tex_state[i])
        return;
    const uint8_t *e = obj_data + 8 + 8 * i;
    int w = e[0] | e[1] << 8, h = e[2] | e[3] << 8, size = w * h;
    const uint8_t *tex = obj_data + rd32(e + 4), *px = tex + 512;
    const uint16_t *pal = (const uint16_t *)tex;
    int clear = pal[0] ? 0 : GL_TEXTURE_COLOR0_TRANSPARENT;
    if (is_item_model(n))
        pal = item_colours(pal);
    int blend = objects[n].attr & OBJ_ATTR_BLEND ? OBJ_BLEND(objects[n].attr) : -1;
    int frames = objects[n].anim == 0x82 && objects[n].frames <= OBJ_FRAMES ? objects[n].frames : 1;
    int solid = 0, veiled = 0;
    for (int k = 0; k < size; k++) {
        if (px[k] > 15)
            frames = 1; // (room 204's has all 256 colours: not one the palettes are for)
        if (pal[px[k]] & 0x8000)
            veiled++;
        else if (pal[px[k]])
            solid++;
    }
    obj_tex_state[i] = 1;
    memset(&obj_look[i], 0, sizeof(obj_look[i]));
    obj_look[i].alpha = blend == 0 && veiled > solid ? 16 : 31;

    if (blend > 0 && veiled && upload_veils(i, px, pal, w, h, blend, frames)) {
        if (!solid)
            return;
        // the solid rest, without the veiled texels
        uint8_t *rest = clear && obj_tex_used + size + 512 <= OBJ_TEX_BUDGET ? malloc(size) : NULL;
        if (rest) {
            for (int k = 0; k < size; k++)
                rest[k] = pal[px[k]] & 0x8000 ? 0 : px[k];
            DC_FlushRange(rest, size);
            obj_look[i].solid = object_image(&obj_tex[i], GL_RGB256, w, h, clear, rest, pal, 256);
            free(rest);
        }
        if (obj_look[i].solid) {
            obj_tex_used += size + 512;
            return;
        }
        obj_tex_used -= ((w >> obj_look[i].shift) * (h >> obj_look[i].shift)) * obj_look[i].veils;
        delete_object_texture(i); // no room for both: solid as a whole
        obj_look[i].alpha = 31;
    } else if (blend > 0 && veiled && !solid) {
        obj_tex_state[i] = 2; // better no water than a black floor
        return;
    }
    if (frames > 1 && obj_tex_used + size / 2 + 32 * frames <= OBJ_TEX_BUDGET) {
        uint8_t *half = malloc(size / 2);
        if (half) {
            for (int k = 0; k < size / 2; k++)
                half[k] = px[2 * k] | px[2 * k + 1] << 4;
            DC_FlushRange(half, size / 2);
            obj_look[i].solid = object_image(&obj_tex[i], GL_RGB16, w, h, clear, half, pal, 16);
            free(half);
        }
        if (obj_look[i].solid) {
            glGenTextures(frames, obj_look[i].frame);
            for (int f = 0; f < frames; f++) {
                glBindTexture(0, obj_look[i].frame[f]);
                glColorTableEXT(0, 0, 16, 0, 0, pal + 16 * f);
            }
            obj_look[i].palettes = frames;
            obj_tex_used += size / 2 + 32 * frames;
            return;
        }
    }
    if (!obj_tex_half[i] && obj_tex_used + size + 512 <= OBJ_TEX_BUDGET)
        obj_look[i].solid = object_image(&obj_tex[i], GL_RGB256, w, h, clear, px, pal, 256);
    if (!obj_look[i].solid && w >= 16 && h >= 16 && obj_tex_used + size / 4 + 512 <= OBJ_TEX_BUDGET) {
        uint8_t *small = halved(px, pal, w, h, clear); // better blurred than not there (room 112's fourth shelf)
        if (small)
            obj_look[i].solid = object_image(&obj_tex[i], GL_RGB256, w / 2, h / 2, clear, small, pal, 256);
        free(small);
        if (obj_look[i].solid) {
            obj_look[i].half = 1;
            size /= 4;
        }
    }
    if (!obj_look[i].solid) {
        obj_tex_state[i] = 2;
        return;
    }
    obj_tex_used += size + 512;
}

static int is_item_model(int n)
{
    for (int i = 0; i < NUM_AOTS; i++)
        if (aots[i].active && aots[i].type == SCE_ITEM && aots[i].data[6] == n)
            return 1;
    return 0;
}

// Texture memory for an enemy type that did not fit (enemies/load.c): the room
// objects' textures give way, all but the items' (room 207's zombies in
// shirts, type 0x1f with four pages, stayed invisible behind the room's
// objects). They are not uploaded again in this room. 1 if any was freed.
int game_free_object_textures(void)
{
    int freed = 0;
    for (int n = 0; n < obj_count; n++) {
        const uint8_t *m = object_entry(n);
        int tex = m[0] | m[1] << 8;
        if (tex >= obj_tex_count || obj_tex_state[tex] != 1 || is_item_model(n))
            continue;
        delete_object_texture(tex);
        obj_tex_state[tex] = 2;
        freed = 1;
    }
    return freed;
}

// Eleven rooms have more textures than their budget (112: 180 KB), and the last ones stayed
// away: the largest go at half the size until the placed models' fit, those of items last
static void plan_object_textures(void)
{
    uint8_t want[MAX_OBJECTS] = { 0 }; // 1 a model of the room, 2 an item's
    int need = obj_tex_used;
    for (int n = 0; n < obj_count; n++) {
        int i = object_entry(n)[0] | object_entry(n)[1] << 8;
        if (!objects[n].placed || objects[n].hidden || i >= obj_tex_count || obj_tex_state[i])
            continue;
        const uint8_t *e = obj_data + 8 + 8 * i;
        if (!want[i])
            need += (e[0] | e[1] << 8) * (e[2] | e[3] << 8) + 512;
        if (want[i] < 2)
            want[i] = is_item_model(n) ? 2 : 1;
    }
    for (int kind = 1; kind <= 2; kind++)
        while (need > OBJ_TEX_BUDGET) {
            int large = -1, bytes = 128 * 64 - 1; // (smaller ones gain little)
            for (int i = 0; i < obj_tex_count; i++) {
                const uint8_t *e = obj_data + 8 + 8 * i;
                int size = (e[0] | e[1] << 8) * (e[2] | e[3] << 8);
                if (want[i] == kind && !obj_tex_half[i] && size > bytes)
                    large = i, bytes = size;
            }
            if (large < 0)
                break;
            obj_tex_half[large] = 1;
            need -= bytes * 3 / 4;
        }
}

// textures of the placed models: those of items first
static void upload_objects(void)
{
    if (!obj_data || !objects_ready)
        return;
    plan_object_textures();
    for (int pass = 0; pass < 2; pass++)
        for (int n = 0; n < obj_count; n++)
            if (objects[n].placed && !objects[n].hidden && is_item_model(n) == !pass)
                upload_object_texture(n);
}

void game_object_set(const uint8_t *ins)
{
    int n = ins[1];
    if (n >= MAX_OBJECTS)
        return; // 255: no model
    int hidden = objects[n].hidden; // an item taken before (item_aot_set comes first in some rooms)
    memset(&objects[n], 0, sizeof(objects[n]));
    objects[n].hidden = hidden;
    objects[n].placed = 1;
    objects[n].type = ins[2];
    objects[n].flags = (ins[10] | ins[11] << 8) | OBJ_ON;
    objects[n].attr = ins[12] | ins[13] << 8;
    if (objects[n].attr & OBJ_ATTR_OFF)
        objects[n].flags &= ~OBJ_ON; // open_drawer turns it on
    objects[n].anim = ins[3];
    objects[n].hold = ins[4];
    objects[n].frames = ins[5];
    objects[n].shape = ins[8];
    objects[n].parent = ins[7]; // 0x800516fc: the room, Leon, a character or an object
    objects[n].aot = 0xFF;
    for (int k = 0; k < 3; k++) {
        objects[n].pos[k] = (int16_t)(ins[14 + 2 * k] | ins[15 + 2 * k] << 8);
        objects[n].dir[k] = (int16_t)(ins[20 + 2 * k] | ins[21 + 2 * k] << 8);
        objects[n].box_ofs[k] = (int16_t)(ins[26 + 2 * k] | ins[27 + 2 * k] << 8);
        objects[n].box_half[k] = ins[32 + 2 * k] | ins[33 + 2 * k] << 8;
    }
    upload_objects(); // placed later by an event
}

void game_espr_on(const uint8_t *ins) { roomfx_on(ins); }
void game_espr3d_on(const uint8_t *ins) { roomfx_3d_on(ins); }
void game_espr_kill(int id, int type, int kind, int index) { roomfx_kill(id, type, kind, index); }
void game_enemy_part_set(int slot, int part, int field, int value) { enemy_part_set(slot, part, field, value); }
void game_enemy_part_fx(int slot, const uint8_t *ins, int drop)
{
    if (drop)
        enemy_part_down(slot, ins);
    else
        enemy_part_bomb(slot, ins);
}
void game_espr_on2(const uint8_t *ins, int is_3d) { roomfx_on2(ins, is_3d); }
void game_espr_kill2(int handle) { roomfx_kill2(handle); }
void game_espr_task(int kind, int index) { roomfx_kill_owner(kind, index); }

void game_floor_sound_set(int n, int on)
{
    if (n < room.header->num_flr) {
        RoomFloorSound *f = (RoomFloorSound *)&room.floor_sounds[n];
        f->floor = on ? f->floor & ~0x80 : f->floor | 0x80;
    }
}

void game_object_hide(int model)
{
    if (model < MAX_OBJECTS)
        objects[model].hidden = 1;
}

// The members of a room object (work_set 4; table 0x80010f00 of offsets into
// the PS1 object): 0 its flags (OBJ_*: room 10C takes OBJ_PUSHABLE off a
// statue that stands in its place), 1 their upper half (OBJ_HI_*: 111 hides
// some of its things by the camera), 6 the type, 9 the AOT it is in, 0x0a the
// attribute, 0x0b-0x0d the position, 0x0e-0x10 the rotation, 0x11 the floor,
// 0x1b the push counter, 0x20-0x25 the collision box (offset x, y, z, half
// size x, y, z).
static int object_floor(int n)
{
    int f = objects[n].pos[1] / FLOOR_HEIGHT; // obj+0x106 = y / -1800 (FUN_80033b10)
    return f < 0 ? 0 : f > 31 ? 31 : f;
}

int game_object_member(int n, int member, int *value)
{
    if (n >= MAX_OBJECTS)
        return 0;
    if (member == 0x00)
        *value = objects[n].flags;
    else if (member == 0x01)
        *value = objects[n].flags_hi;
    else if (member == 0x06)
        *value = objects[n].type;
    else if (member == 0x09)
        *value = objects[n].aot;
    else if (member == 0x0A)
        *value = objects[n].attr;
    else if (member >= 0x0B && member <= 0x0D)
        *value = objects[n].pos[member - 0x0B];
    else if (member >= 0x0E && member <= 0x10)
        *value = objects[n].dir[member - 0x0E];
    else if (member == 0x11)
        *value = object_floor(n);
    else if (member == 0x1B)
        *value = objects[n].push;
    else if (member >= 0x20 && member <= 0x22)
        *value = objects[n].box_ofs[member - 0x20];
    else if (member >= 0x23 && member <= 0x25)
        *value = objects[n].box_half[member - 0x23];
    else
        return 0;
    return 1;
}

void game_object_member_set(int n, int member, int value)
{
    if (n >= MAX_OBJECTS)
        return;
    if (member == 0x00)
        objects[n].flags = (uint16_t)value;
    else if (member == 0x01)
        objects[n].flags_hi = (uint16_t)value;
    else if (member == 0x06)
        objects[n].type = (uint8_t)value;
    else if (member == 0x09)
        objects[n].aot = (uint8_t)value;
    else if (member == 0x0A)
        objects[n].attr = (uint16_t)value;
    else if (member >= 0x0B && member <= 0x0D)
        objects[n].pos[member - 0x0B] = (int16_t)value;
    else if (member >= 0x0E && member <= 0x10)
        objects[n].dir[member - 0x0E] = (int16_t)value;
    else if (member == 0x1B)
        objects[n].push = (uint8_t)value;
    else if (member >= 0x20 && member <= 0x22)
        objects[n].box_ofs[member - 0x20] = (int16_t)value;
    else if (member >= 0x23 && member <= 0x25)
        objects[n].box_half[member - 0x23] = (uint16_t)value;
}

// FUN_8002bc00: (x, z) inside a camera's view area (the first switch zone
// whose cam0 is that camera), with the PS1's edge tests
static int in_view_area(int cam, int x, int z)
{
    for (int i = 0; i < room.header->num_switches; i++) {
        const RoomSwitch *s = &room.switches[i];
        if (s->cam0 != cam)
            continue;
        int64_t ax = x - s->x[0], az = z - s->z[0];
        int64_t x1 = s->x[1] - s->x[0], z1 = s->z[1] - s->z[0];
        int64_t x2 = s->x[2] - s->x[0], z2 = s->z[2] - s->z[0];
        int64_t x3 = s->x[3] - s->x[0], z3 = s->z[3] - s->z[0];
        return x1 * az <= z1 * ax && x3 * az >= z3 * ax && (z1 - z2) * (ax - x2) <= (x1 - x2) * (az - z2) &&
               (x3 - x2) * (az - z2) <= (z3 - z2) * (ax - x2);
    }
    return 1; // no zone for this camera
}

// its own place and turn
static void object_local_matrix(int n)
{
    // a crate (type 2) has its middle 900 above its place (0x8003400c)
    glTranslatef32(objects[n].pos[0], objects[n].pos[1] - (objects[n].type == 2 ? 900 : 0), objects[n].pos[2]);
    if (objects[n].tilt[0])
        glRotateXi(objects[n].tilt[0] * 8); // tipped over an edge (objects_tick)
    if (objects[n].tilt[1])
        glRotateZi(objects[n].tilt[1] * 8);
    glRotateXi(objects[n].dir[0] * 8);
    glRotateYi(objects[n].dir[1] * 8);
    glRotateZi(objects[n].dir[2] * 8);
}

static int object_on_part(int n)
{
    int kind = objects[n].parent & 0xC0;
    return (kind == 0x40 || kind == 0x80) && (objects[n].part & 0x80);
}

// A character's place and facing (k: 0 Leon, 1 the partner, 2 + slot an enemy)
static int character_place(int k, int32_t pos[3], int *dir)
{
    if (k == 0) {
        pos[0] = player.x;
        pos[1] = player.y;
        pos[2] = player.z;
        *dir = player.dir;
        return 1;
    }
    int slot = k == 1 ? PARTNER_SLOT : k - 2, v[4];
    if (!game_enemy_member(slot, 0, &v[0]) || !v[0])
        return 0; // nobody there
    for (int j = 0; j < 4; j++)
        if (!game_enemy_member(slot, j == 3 ? 0x0F : 0x0B + j, &v[j]))
            return 0;
    pos[0] = v[0];
    pos[1] = v[1];
    pos[2] = v[2];
    *dir = (v[3] * 8) & 32767;
    return 1;
}

// A point in the frame of character k (as character_place) in the room
static int character_point(int k, const int32_t local[3], int32_t out[3])
{
    int32_t base[3], l[3] = { local[0], local[1], local[2] };
    int dir;
    if (!character_place(k, base, &dir))
        return 0;
    int32_t c = cosLerp(dir), s = sinLerp(dir);
    out[0] = base[0] + ((c * l[0] + s * l[2]) >> 12);
    out[1] = base[1] + l[1];
    out[2] = base[2] + ((-s * l[0] + c * l[2]) >> 12);
    return 1;
}

// The matrix of object n under what it hangs on (not a part: draw_attached)
static void object_matrix(int n, int depth)
{
    int kind = objects[n].parent & 0xC0, k = objects[n].parent & 0x3F;
    int32_t pos[3];
    int dir;
    if (kind == 0xC0 && k < MAX_OBJECTS && k != n && depth < 4 && objects[k].placed) {
        object_matrix(k, depth + 1);
    } else if ((kind == 0x40 || kind == 0x80) && character_place(kind == 0x40 ? 0 : k, pos, &dir)) {
        glTranslatef32(pos[0], pos[1], pos[2]);
        glRotateYi(dir);
    }
    object_local_matrix(n);
}

// The water (type 1): tiles of 1800 x 1800 in a grid, the ones its shape has (0x80096124 the grids,
// 0x80096144 / 0x80096154 a bit mask per row: 0x8000 = the first column).
#define TILE 1800
static const struct {
    uint8_t w, h;
    uint16_t row;      // every row's mask, 0 = water_rows
} water_shapes[15] = {
    { 8, 7, 0 }, { 2, 4, 0xC000 }, { 2, 11, 0xC000 }, { 2, 5, 0xC000 }, { 11, 10, 0 },
    { 2, 12, 0xC000 }, { 3, 11, 0xE000 }, { 2, 12, 0xC000 }, { 3, 13, 0xE000 }, { 3, 5, 0xE000 },
    { 1, 2, 0x8000 }, { 1, 1, 0x8000 }, { 3, 14, 0xE000 }, { 4, 10, 0xF000 }, { 4, 8, 0xF000 },
};
static const uint16_t water_rows[2][10] = {
    { 0x3F00, 0x3E00, 0x3C00, 0x7C00, 0x7C00, 0x7C00, 0xFC00 },                                 // shape 0
    { 0x0600, 0x3FE0, 0x3FE0, 0x1F80, 0x1F80, 0x1F80, 0xFF80, 0xFF80, 0xF000, 0xF000 },         // shape 4
};

// Translucent polygons have their own ids: the DS does not blend two of one id with each other
#define OBJ_POLY_ID 36 // .. 39 (the enemies' end at 35, the effects begin at 40)

// How dense the water's black veil has to be on each tile. The PS1 takes a fixed amount from every
// colour, so that dark water turns black and the lights on it only lose a little; a veil takes a
// share. This one comes closest (least squares) over what the picture shows under the tile.
#define WATER_SURFACES 4
#define WATER_TILES 110
static struct { int view, object; uint8_t alpha[WATER_TILES]; } water_views[WATER_SURFACES];

static const uint8_t *water_alphas(int n, int level, const int16_t (*middle)[2], int tiles)
{
    int slot = n % WATER_SURFACES;
    if (water_views[slot].view == view_count && water_views[slot].object == n)
        return water_views[slot].alpha;
    water_views[slot].view = view_count;
    water_views[slot].object = n;
    const RoomCamera *c = &room.cameras[cur_cam];
    float f[3], len = 0;
    for (int k = 0; k < 3; k++) {
        f[k] = (float)(c->to[k] - c->from[k]);
        len += f[k] * f[k];
    }
    float flat = sqrtf(f[0] * f[0] + f[2] * f[2]);
    len = sqrtf(len);
    if (flat < 1)
        flat = 1; // straight down
    // the camera's axes * 1024: forward, right, down (+y)
    int fx = f[0] * 1024 / len, fy = f[1] * 1024 / len, fz = f[2] * 1024 / len;
    int rx = f[2] * 1024 / flat, rz = -f[0] * 1024 / flat;
    int dx = -fy * rz / 1024, dy = (fz * rx - fx * rz) / 1024 * -1, dz = fy * rx / 1024;
    if (dy < 0)
        dx = -dx, dy = -dy, dz = -dz;
    int scale = c->screen * 4 / 5; // 320 x 240 on 256 x 192
    for (int i = 0; i < tiles; i++) {
        int32_t squares = 0, taken = 0;
        for (int s = 0; s < 36; s++) {
            int x = objects[n].pos[0] + middle[i][0] + (s % 6 * 2 - 5) * (TILE / 12) - c->from[0];
            int y = objects[n].pos[1] - c->from[1];
            int z = objects[n].pos[2] + middle[i][1] + (s / 6 * 2 - 5) * (TILE / 12) - c->from[2];
            int depth = (x * fx + y * fy + z * fz) / 1024;
            if (depth < 64)
                continue;
            int sx = 128 + (x * rx + z * rz) / 1024 * scale / depth;
            int sy = 96 + (x * dx + y * dy + z * dz) / 1024 * scale / depth;
            if (sx < 0 || sx > 255 || sy < 0 || sy > 191)
                continue;
            int b = bg_level[((const uint8_t *)bg_ram)[sy * 256 + sx]];
            squares += b * b;
            taken += b * (b < level ? b : level);
        }
        int back = taken ? level * squares / taken : 0; // the brightness the veil would be right for
        if (back < 3 * OBJ_BACK_DARK)
            back = 3 * OBJ_BACK_DARK;
        if (back > 3 * 20)
            back = 3 * 20;
        water_views[slot].alpha[i] = 31 * 3 * OBJ_BACK_DARK / back;
    }
    return water_views[slot].alpha;
}

// FUN_8002e3f4: only the tiles whose middle lies in the view area of the shown camera. (The PS1 also
// cuts the tile under every character into 13 pieces - mizu_div_set, FUN_8002e8a0 - so that its
// sorting puts each piece before or behind the legs. The DS has a depth buffer.)
static void draw_water(int n, int level)
{
    int s = objects[n].shape, turn = objects[n].dir[1] >> 10 & 3, tiles = 0;
    static int16_t corner[WATER_TILES][2], middle[WATER_TILES][2];
    for (int z = 0; z < water_shapes[s].h; z++) {
        int row = water_shapes[s].row ? water_shapes[s].row : water_rows[s != 0][z];
        for (int x = 0; x < water_shapes[s].w; x++) {
            if (!(row & 0x8000 >> x))
                continue;
            int mx = x * TILE + TILE / 2, mz = z * TILE + TILE / 2;
            corner[tiles][0] = x * TILE;
            corner[tiles][1] = z * TILE;
            middle[tiles][0] = turn == 0 ? mx : turn == 1 ? mz : turn == 2 ? -mx : -mz;
            middle[tiles][1] = turn == 0 ? mz : turn == 1 ? -mx : turn == 2 ? -mz : mx;
            tiles++;
        }
    }
    const uint8_t *alpha = water_alphas(n, level, middle, tiles);
    for (int i = 0; i < tiles; i++) {
        if (!in_view_area(cur_cam, objects[n].pos[0] + middle[i][0], objects[n].pos[2] + middle[i][1]))
            continue;
        int x = corner[i][0], z = corner[i][1];
        glPolyFmt(POLY_ALPHA(alpha[i]) | cull_models | POLY_ID(OBJ_POLY_ID + n % 4));
        glBegin(GL_QUADS);
        glTexCoord2t16(inttot16(63), inttot16(63));
        glVertex3v16(x, 0, z);
        glTexCoord2t16(inttot16(63), 0);
        glVertex3v16(x, 0, z + TILE);
        glTexCoord2t16(0, 0);
        glVertex3v16(x + TILE, 0, z + TILE);
        glTexCoord2t16(0, inttot16(63));
        glVertex3v16(x + TILE, 0, z);
        glEnd();
    }
}

// Object n bursts (0x80034a34, drawn by 0x8002c86c / 0x8002cbbc like a part of an enemy, enemies/bursts.c
// Burst): every face goes along its normal, half as bright, all of it up 10 a tick; 29 ticks. The
// lists hold no normals: the face's own, in quarters of its length, stands for its first corner's.
#define OBJ_BURST_TICKS 29
void game_object_burst(int n)
{
    if (n >= 0 && n < MAX_OBJECTS)
        objects[n].burst = 1;
}

static void draw_object_burst(int n, uint32_t list)
{
    int t = objects[n].burst, far = 3 * t * (61 - t); // table 0x800960e8: 180, 354 ... 2790
    const uint32_t *w = (const uint32_t *)(obj_data + list);
    uint32_t len = *w++, tex[4] = { 0 };
    int16_t v[4][3];
    int corners = 3, corner = 0;
    glColor3b(128, 128, 128);
    for (uint32_t k = 0; k < len;) {
        uint32_t ids = w[k++];
        for (; ids; ids >>= 8) {
            int cmd = ids & 0xFF;
            if (cmd == 0x40) {
                corners = w[k] == 1 ? 4 : 3;
                corner = 0;
                glBegin(w[k++]);
            } else if (cmd == 0x21) { // it is not lit
                k++;
            } else if (cmd == 0x22) {
                tex[corner] = w[k++];
            } else if (cmd == 0x23) {
                v[corner][0] = (int16_t)w[k];
                v[corner][1] = (int16_t)(w[k] >> 16);
                v[corner][2] = (int16_t)w[k + 1];
                k += 2;
                if (++corner < corners)
                    continue;
                corner = 0;
                float a[3], b[3], c[3], l;
                for (int q = 0; q < 3; q++)
                    a[q] = v[1][q] - v[0][q], b[q] = v[2][q] - v[0][q];
                c[0] = a[2] * b[1] - a[1] * b[2], c[1] = a[0] * b[2] - a[2] * b[0], c[2] = a[1] * b[0] - a[0] * b[1];
                l = sqrtf(c[0] * c[0] + c[1] * c[1] + c[2] * c[2]);
                for (int j = 0; j < corners; j++) {
                    glTexCoord2t16(tex[j] & 0xFFFF, tex[j] >> 16);
                    int d[3];
                    for (int q = 0; q < 3; q++)
                        d[q] = v[j][q] + (l > 0 ? (int)floorf(c[q] * 4 / l) * far : 0);
                    glVertex3v16(d[0], d[1], d[2]);
                }
            }
        }
    }
    glEnd();
    glColor3b(255, 255, 255);
}

static void draw_object_faces(int n, uint32_t list, int water, int level)
{
    if (water) {
        model_colour();
        draw_water(n, level);
    } else if (objects[n].burst)
        draw_object_burst(n, list);
    else
        glCallList((const u32 *)(obj_data + list));
}

static void veil_matrix(int shift)
{
    glMatrixMode(GL_TEXTURE);
    glLoadIdentity();
    if (shift)
        glScalef32(4096 >> shift, 4096 >> shift, 4096);
    glMatrixMode(GL_MODELVIEW);
}

// Room object n's light (FUN_80033f70: the room's, as for the characters, from its own place): the
// polygon format's bits. The converter has given its list the normals (or not, lit 0: old files).
static int object_light(int n, int lit)
{
    if (!lit) {
        model_colour();
        return 0;
    }
    const uint8_t *L = game_light_record(-1);
    if ((objects[n].attr & OBJ_ATTR_UNLIT) || !L || objects[n].type == 1) {
        glMaterialf(GL_AMBIENT, 0);
        glMaterialf(GL_DIFFUSE, 0);
        glMaterialf(GL_EMISSION, RGB15(31, 31, 31));
        return 0;
    }
    int32_t at[3] = { 0, 0, 0 };
    for (int k = n, depth = 0; depth < 4; depth++) { // up to what it hangs on
        const int32_t o[3] = { objects[k].pos[0] + at[0], objects[k].pos[1] + at[1] - (objects[k].type == 2 ? 900 : 0),
                               objects[k].pos[2] + at[2] };
        int kind = objects[k].parent & 0xC0, up = objects[k].parent & 0x3F, dir;
        int32_t pos[3];
        memcpy(at, o, sizeof(at));
        if (kind == 0xC0 && up < MAX_OBJECTS && up != k && objects[up].placed) {
            k = up;
            continue;
        }
        if ((kind == 0x40 || kind == 0x80) && character_place(kind == 0x40 ? 0 : up, pos, &dir)) {
            int32_t c = cosLerp(dir), s = sinLerp(dir);
            at[0] = pos[0] + ((c * o[0] + s * o[2]) >> 12);
            at[1] = pos[1] + o[1];
            at[2] = pos[2] + ((-s * o[0] + c * o[2]) >> 12);
        }
        break;
    }
    return light_at(L, at[0], at[1], at[2]);
}

// Things to take are a few pixels large in the DS's picture (a ribbon in 106: 4 x 3): each shows a
// star every three seconds. Not the PS1's; it has none.
#define GLINT_EVERY 90 // ticks
static uint16_t glint_tick;

static void draw_glints(const RoomCamera *cam)
{
    if (!obj_data || flag_get(2, 7) || die.step != DIE_OFF) // a scene, his death
        return;
    for (int i = 0; i < NUM_AOTS; i++) {
        int n = aots[i].data[6], t = (glint_tick + 37 * i) % GLINT_EVERY;
        if (!aots[i].active || aots[i].type != SCE_ITEM || n >= obj_count || t >= 2 * GLINT_SIZE || !objects[n].shown)
            continue;
        const int32_t at[3] = { objects[n].pos[0], objects[n].pos[1] - 60, objects[n].pos[2] };
        effect_glint(cam->from, cam->to, at, t < GLINT_SIZE ? t + 1 : 2 * GLINT_SIZE - t);
    }
}

static void draw_objects(void)
{
    if (!obj_data)
        return;
    for (int n = 0; n < obj_count; n++) {
        const uint8_t *m = object_entry(n);
        uint32_t list = rd32(m + 4);
        int tex = m[0] | m[1] << 8;
        objects[n].shown = 0;
        if (!objects[n].placed || objects[n].hidden || !(objects[n].flags & OBJ_ON) || (objects[n].flags_hi & OBJ_HI_HIDDEN) || !list ||
            tex >= obj_tex_count || obj_tex_state[tex] != 1)
            continue;
        // the PS1 (FUN_80033f70) draws a room object only while it stands in
        // the view area of the shown camera, unless flag 0x10 is set: things
        // behind a wall in another part of the room stay hidden
        if (objects[n].type != 1 && !(objects[n].flags & 0x10) && !objects[n].parent &&
            !in_view_area(cur_cam, objects[n].pos[0], objects[n].pos[2]))
            continue;
        if (object_on_part(n))
            continue; // drawn with that part (draw_attached)
        int frame = objects[n].hold ? objects[n].tick / objects[n].hold : 0;
        // the water's tiles all show the first 64 x 64 texels (204's model of type 1 is something else)
        int water = objects[n].type == 1 && objects[n].shape < 15 && obj_look[tex].veils;
        int lights = object_light(n, m[2]);
        objects[n].shown = !objects[n].parent;
        int bits = POLY_ALPHA(31) | cull_models | POLY_ID(1) | lights;
        glPolyFmt(bits);
        glPushMatrix();
        object_matrix(n, 0);
        if (obj_look[tex].solid) {
            glBindTexture(0, obj_tex[tex]);
            if (obj_look[tex].palettes) {
                glAssignColorTable(0, obj_look[tex].frame[frame % obj_look[tex].palettes]);
                glBindTexture(0, obj_tex[tex]);
            }
            if (obj_look[tex].alpha < 31)
                glPolyFmt(POLY_ALPHA(obj_look[tex].alpha) | cull_models | POLY_ID(OBJ_POLY_ID + n % 4) | lights);
            if (obj_look[tex].half)
                veil_matrix(1);
            draw_object_faces(n, list, 0, 0);
            if (obj_look[tex].half)
                veil_matrix(0);
        }
        if (obj_look[tex].veils) {
            glBindTexture(0, obj_look[tex].frame[frame % obj_look[tex].veils]);
            glPolyFmt(POLY_ALPHA(31) | cull_models | POLY_ID(OBJ_POLY_ID + n % 4) | lights);
            veil_matrix(obj_look[tex].shift);
            draw_object_faces(n, list, water, obj_look[tex].level);
            veil_matrix(0);
        }
        glPolyFmt(POLY_ALPHA(31) | cull_models | POLY_ID(1));
        glPopMatrix(1);
    }
    model_colour(); // the normals have changed it
}

// The objects a character's part carries (super_set with a part: what
// someone holds in a scene), drawn while that part's matrix is set.
// who: 0 Leon, 1 the partner, 2 + slot an enemy.
static void model_colour(void);
static void load_lights(int stage, int id);

static void draw_torn_head(int who, int bone);

static uint64_t carriers; // who has an object on a part (bit = who), worked out once a frame

static void find_carriers(void)
{
    carriers = 0;
    for (int n = 0; obj_data && n < obj_count; n++)
        if (object_on_part(n))
            carriers |= 1ull << ((objects[n].parent & 0xC0) == 0x40 ? 0 : objects[n].parent & 0x3F);
}

void game_draw_attached(int who, int bone)
{
    draw_torn_head(who, bone);
    if (!(carriers >> who & 1))
        return;
    for (int n = 0; n < obj_count; n++) {
        if (!objects[n].placed || objects[n].hidden || !(objects[n].flags & OBJ_ON) || (objects[n].flags_hi & OBJ_HI_HIDDEN) || !object_on_part(n) ||
            (objects[n].part & 0x7F) != bone)
            continue;
        int k = (objects[n].parent & 0xC0) == 0x40 ? 0 : objects[n].parent & 0x3F;
        if (k != who)
            continue;
        const uint8_t *m = object_entry(n);
        uint32_t list = rd32(m + 4);
        int tex = m[0] | m[1] << 8;
        if (!list || tex >= obj_tex_count || obj_tex_state[tex] != 1 || !obj_look[tex].solid)
            continue; // (nothing anybody holds is see-through)
        glPushMatrix();
        object_local_matrix(n);
        glBindTexture(0, obj_tex[tex]);
        int unlit = m[2] && (objects[n].attr & OBJ_ATTR_UNLIT);
        if (unlit) {
            glMaterialf(GL_DIFFUSE, 0);
            glMaterialf(GL_EMISSION, RGB15(31, 31, 31));
        } else if (!m[2]) {
            model_colour(); // no normals: not the last colour the character's lights left
        }
        if (obj_look[tex].half)
            veil_matrix(1);
        glCallList((const u32 *)(obj_data + list)); // else in the light of who holds it
        if (obj_look[tex].half)
            veil_matrix(0);
        if (unlit)
            game_light_part(NULL);
        glPopMatrix(1);
    }
}

// The room's animation sets: slots with the same moves (room 301: Ben's and Ada's are Leon's, 102
// has six alike) share one block
static void free_room_sets(void)
{
    for (int i = 0; i < MAX_ENEMIES; i++) {
        void *d = rbj_enemy[i].data;
        rbj_enemy[i].data = NULL;
        enemy_set_room_set(i, NULL);
        if (!d || d == rbj.data)
            continue;
        for (int k = i + 1; k < MAX_ENEMIES; k++)
            if (rbj_enemy[k].data == d)
                rbj_enemy[k].data = NULL;
        asset_free(d);
    }
    asset_free(rbj.data);
    rbj.data = NULL;
}

static void share_room_set(int slot)
{
    Model *m = &rbj_enemy[slot];
    for (int k = -1; k < slot; k++) {
        const Model *o = k < 0 ? &rbj : &rbj_enemy[k];
        if (!o->data || o->size != m->size || memcmp(o->data, m->data, m->size))
            continue;
        asset_free(m->data);
        *m = *o;
        return;
    }
}

static void pick_enemy_bank(void);
static void map_door(void);

// Replaces the current room; returns 0 (and keeps the old one) if the file is
// missing. The caller places the player and calls set_camera().
static uint64_t scripted_boxes;      // boxes the room script switched (camera_occluded)

static void held_in_place(void);
static int load_room(int stage, int id)
{
    char path[48];
    snprintf(path, sizeof(path), "nitro:/room/room%d%02x0.bin", stage, id);
#ifdef DEBUG_HEAP
    asset_failed[0] = 0;
#endif
    FILE *there = asset_open(path);
    if (!there)
        return 0;
    fclose(there);
    cur_stage = stage;
    cur_room = id;
    snprintf(bg_prefix, sizeof(bg_prefix), "room%d%02x", stage, id);
    cur_cam = -1;
    pan_free();
    pan.scroll = 0;
    scripted_boxes = 0;
    // all of the old room goes before the first new file is read: loaded in between, the new ones
    // left the heap in pieces, and in the laboratory (603, 604, 617) a large one found no place
    enemy_room_reset(); // the new room's scripts spawn its enemies
    pick_enemy_bank();  // nobody there: none
    effect_clear();
    sound_bank_free(partner_bank);
    partner_bank = NULL;
    door_bank_free();
    voice_stop();
    free_room_sets();
    enemy_set_zones(NULL);
    asset_free(room_zones);
    room_zones = NULL;
    free_objects();
    roomfx_unload();
    map_door();
    // the old room's sounds too; what still plays of them (a step) may end first
    for (int wait = 0; wait < 30 && sound_bank_plays(room_bank); wait++)
        swiWaitForVBlank();
    sound_bank_free(room_bank);
    asset_free(room.data);
    room.data = NULL;
    held_in_place();
    // Nothing of the old room is left. The music comes first, as it may stay for many rooms: between
    // the room's own files it would part the memory they leave.
    music_room_files(stage, id);
    if (!room_load(&room, path))
        fatal("a room's file is damaged");
    snprintf(path, sizeof(path), "nitro:/sound/room%d%02x0.bin", stage, id);
    room_bank = sound_bank_load(path);
    sound_room(room_bank);
    // the extra modes have sets of their own, in five rooms (0x800187a0: mask bit 31 for bit 0)
    snprintf(path, sizeof(path), "nitro:/room/room%d%02x0_rbj%s.bin", stage, id, flag_get(FLAG_EXTRA_MODE) ? "_x" : "");
    if (!model_load(&rbj, path) && rbj.data) {
        asset_free(rbj.data);
        rbj.data = NULL;
    }
    rbj_moves = 0;
    for (int who = 0; who < 2 && rbj.data && rbj.header->num_anims > RBJ_LAND; who++) {
        int k = 0;
        while (k < 4 && rbj.anims[RBJ_CLIMB + k].count == rbj_move_keys[who][k])
            k++;
        if (k == 4)
            rbj_moves = who + 1;
    }
    for (int i = 0; i < MAX_ENEMIES; i++) {
        if (i >= RBJ_SLOTS && i != PARTNER_SLOT)
            continue; // no room sets there: spare the file system the misses
        if (i == PARTNER_SLOT) // the partner's set (RBJ mask bit 1)
            snprintf(path, sizeof(path), "nitro:/room/room%d%02x0_rbj_p.bin", stage, id);
        else
            snprintf(path, sizeof(path), "nitro:/room/room%d%02x0_rbj_e%d.bin", stage, id, i);
        if (model_load(&rbj_enemy[i], path)) {
            share_room_set(i);
            enemy_set_room_set(i, &rbj_enemy[i]);
        } else if (rbj_enemy[i].data)
            asset_free(rbj_enemy[i].data), rbj_enemy[i].data = NULL;
    }
    voice_volume(120); // the room start's (FUN_8004f484)
    memset(&mirror, 0, sizeof(mirror));
    // path zones for the enemies (tools/blk2ds.py)
    snprintf(path, sizeof(path), "nitro:/room/room%d%02x0_blk.bin", stage, id);
    room_zones = asset_load(path, NULL);
    enemy_set_zones(room_zones);
    load_objects(stage, id);
    roomfx_load(stage, id);
    load_lights(stage, id);
    textures_rebuild(); // the old room's textures are all freed now
    near_aot = NULL;
    return 1;
}

static void load_room_index(void)
{
    uint8_t *data = asset_load("nitro:/room/index.bin", NULL);
    if (!data)
        fatal("room/index.bin missing");
    room_count = data[0] | data[1] << 8;
    room_index = (const RoomRef *)(data + 2);
}

static void build_hierarchy(void)
{
    int n = leon.header->num_bones;
    memset(first_child, -1, sizeof(first_child));
    memset(next_sibling, -1, sizeof(next_sibling));
    for (int b = n - 1; b >= 0; b--) {
        int parent = leon.bones[b].parent;
        if (parent >= 0) {
            next_sibling[b] = first_child[parent];
            first_child[parent] = b;
        }
    }
}

// ---------------------------------------------------------------- rendering
// Camera like the PS1: lookAt(from, to) with up = -Y, projection onto a
// 320x240 screen at distance `screen`, same vertical field of view on 256x192.
// gluLookAtf32 in float: the fixed-point version breaks down for cameras that
// look almost straight down (room 102, camera 4).
// sce_shake_on (scd_op_5c, 0x80053e44): the picture moved by (x, y) PS1
// pixels - the room scripts give a new offset every frame while something
// shakes (the train, the lift) and 0 0 at the end. The background layer is
// scrolled and the 3D layer moved the same way after its projection.
static int shake_x, shake_y;        // DS pixels
static void game_shake_show(void)
{
    REG_BG3X = -shake_x << 8;       // the bitmap layer's reference point, 24.8
    REG_BG3Y = -shake_y << 8;
}
void game_shake(int x, int y)
{
    shake_x = x * 4 / 5;
    shake_y = y * 4 / 5;
    game_shake_show();
}

// Script opcodes 0x77-0x79 (0x80053ef4, 0x80053f40, 0x80053f98): single rows of the finished
// picture moved to the left (0x8002a0ec copies a row of the frame buffer over itself) - the band
// that runs down the monitor pictures of 507 and 601. The scripts give the rows anew every tick.
// Here the background and the 3D layer are scrolled row by row in the horizontal blank. Not by
// DMA: glCallList waits until all four channels rest, a repeating one never does.
#define LINES_FRAMES 6              // without new rows for this long (menu, door, end) it stops
static int8_t line_shift[2][SCREEN_HEIGHT]; // DS pixels per DS row: one shown, one being filled
static const int8_t *volatile lines_shown = line_shift[0];
static volatile uint8_t lines_left; // frames until it stops

ITCM_CODE static void lines_hblank(void)
{
    int y = REG_VCOUNT + 1, shift = 0; // what is set now counts from the next row on
    if (y == 263)
        y = 0;
    if (y > SCREEN_HEIGHT)
        return;
    if (y < SCREEN_HEIGHT)
        shift = lines_shown[y];
    else if (!--lines_left)
        irqDisable(IRQ_HBLANK);
    REG_BG0HOFS = shift;
    REG_BG3X = (shift - shake_x) << 8;
}

static int8_t *lines_next(void) { return line_shift[lines_shown == line_shift[0]]; }

void game_lines_begin(void) { memset(lines_next(), 0, SCREEN_HEIGHT); }

void game_line(int row, int x)
{
    if (x >= 0) // 0x8002a110: only to the left
        return;
    int8_t *next = lines_next();
    for (int y = row * 4 / 5; y <= row * 4 / 5 + 1 && y < SCREEN_HEIGHT; y++)
        if ((y * 5 + 2) / 4 == row)
            next[y] = (int8_t)((-x * 4 + 2) / 5);
}

void game_lines_end(void)
{
    lines_shown = lines_next();
    lines_left = LINES_FRAMES;
    irqSet(IRQ_HBLANK, lines_hblank); // (again each time: it may just have stopped itself)
    irqEnable(IRQ_HBLANK);
}

// The menus (menu.c, options.c) take the lower screen from the game: they draw over the room's
// picture, with the 3D layer off, unmoved and at full brightness. When they are done bg_ram, or the
// view with the picture above it, comes back in the same vblank as the 3D layer.
void game_lower_menu(int on)
{
    static uint32_t layers;
    static uint16_t bright;
    if (on == lower_menu)
        return;
    swiWaitForVBlank();
    if (on) {
        irqDisable(IRQ_HBLANK); // game_line's moved rows
        lines_left = 0;
        for (int i = 0; i < 256; i++)
            view_palette[i] = BG_PALETTE[i];
        layers = REG_DISPCNT & DISPLAY_BG0_ACTIVE;
        bright = REG_MASTER_BRIGHT;
        REG_DISPCNT &= ~DISPLAY_BG0_ACTIVE;
        REG_BG0HOFS = 0;
        REG_BG3X = REG_BG3Y = 0;
        setBrightness(1, 0);
        lower_menu = 1;
        return;
    }
    lower_menu = 0;
    REG_MASTER_BRIGHT = bright;
    for (int i = 0; i < 256; i++)
        BG_PALETTE[i] = view_palette[i];
    if (pan.above) {
        pan.due = 1;
        pan_show();
    } else {
        DC_FlushRange(bg_ram, BG_BYTES);
        dmaCopy(bg_ram, BG_GFX, BG_BYTES);
    }
    game_shake_show();
    REG_DISPCNT |= layers;
}

// flags 1:0x1c / 1:0x1d (0x800c77d4 & 8 / 4, FUN_80029ec4): the picture trembles by 16 fixed
// offsets (0x80095f80 / 0x80095fa0) as long as one is set: scripts, Birkin landing in 509
static void tremble_tick(void)
{
    static const int8_t offsets[2][16][2] = {
        { { 0, 1 }, { 0, 0 }, { 0, 0 }, { 0, 1 }, { 1, 1 }, { 0, 0 }, { 0, 1 }, { 0, 0 },
          { 0, 0 }, { 0, 0 }, { 0, 1 }, { 0, 1 }, { 0, 0 }, { 0, 0 }, { 1, 1 }, { 0, 0 } },
        { { 0, 2 }, { 0, 0 }, { 0, 2 }, { 0, 3 }, { 1, 0 }, { 0, 1 }, { 0, 2 }, { 0, 0 },
          { 0, 2 }, { 0, 0 }, { 2, 1 }, { 0, 2 }, { 0, 2 }, { 0, 0 }, { 1, 1 }, { 0, 2 } },
    };
    static uint8_t step, on;
    int kind = flag_get(1, 0x1C) ? 0 : flag_get(1, 0x1D) ? 1 : -1;
    if (kind >= 0) {
        step = (step + 1) & 15;
        game_shake(offsets[kind][step][0], offsets[kind][step][1]);
    } else if (on) {
        game_shake(0, 0);
    }
    on = kind >= 0;
}

void setup_camera(const int32_t from[3], const int32_t to[3], int screen)
{
    float fovy = 2.0f * atanf(120.0f / (float)screen) * 180.0f / 3.14159265f;
    glMatrixMode(GL_PROJECTION);
    glLoadIdentity();
    if (shake_x || shake_y)         // 2 / 256 and 2 / 192 of the screen per pixel
        glTranslatef32(shake_x * 32, -shake_y * 128 / 3, 0);
    gluPerspective(fovy, 256.0f / 192.0f, 0.05f, 16.0f);
    glMatrixMode(GL_MODELVIEW);
    glLoadIdentity();
    float f[3], side[3], up[3], len;
    for (int k = 0; k < 3; k++)
        f[k] = (float)(from[k] - to[k]);
    len = sqrtf(f[0] * f[0] + f[1] * f[1] + f[2] * f[2]);
    for (int k = 0; k < 3; k++)
        f[k] /= len;
    // side = up x forward with up = (0, -1, 0)
    side[0] = -f[2];
    side[1] = 0.0f;
    side[2] = f[0];
    len = sqrtf(side[0] * side[0] + side[2] * side[2]);
    side[0] /= len;
    side[2] /= len;
    up[0] = f[1] * side[2] - f[2] * side[1];
    up[1] = f[2] * side[0] - f[0] * side[2];
    up[2] = f[0] * side[1] - f[1] * side[0];
    float eye[3] = { (float)from[0], (float)from[1], (float)from[2] };
    for (int k = 0; k < 3; k++) {
        MATRIX_MULT4x3 = floattof32(side[k]);
        MATRIX_MULT4x3 = floattof32(up[k]);
        MATRIX_MULT4x3 = floattof32(f[k]);
    }
    MATRIX_MULT4x3 = (int32_t)-(eye[0] * side[0] + eye[1] * side[1] + eye[2] * side[2]);
    MATRIX_MULT4x3 = (int32_t)-(eye[0] * up[0] + eye[1] * up[1] + eye[2] * up[2]);
    MATRIX_MULT4x3 = (int32_t)-(eye[0] * f[0] + eye[1] * f[1] + eye[2] * f[2]);
}

// Distance along the view direction if (x, y, z) is within the current
// camera's view (with a margin in world units), else -1. Used to skip
// enemies that are off screen.
static const RoomCamera *view_camera(void)
{
    return die.step >= DIE_ORBIT ? &die_cam : &room.cameras[cur_cam];
}

int camera_sees(int32_t x, int32_t y, int32_t z, int32_t margin)
{
    const RoomCamera *c = view_camera();
    // the camera's axes, 14 bits after the point, worked out once per camera: 24 enemies ask every frame
    static int32_t from[3], to[3], ahead[3], right[3], down[3];
    static uint8_t known;
    if (!known || memcmp(from, c->from, sizeof(from)) || memcmp(to, c->to, sizeof(to))) {
        float f[3], r[2], len;
        for (int k = 0; k < 3; k++) {
            from[k] = c->from[k];
            to[k] = c->to[k];
            f[k] = (float)(to[k] - from[k]);
        }
        len = sqrtf(f[0] * f[0] + f[1] * f[1] + f[2] * f[2]);
        for (int k = 0; k < 3; k++)
            f[k] /= len;
        r[0] = f[2]; // right = forward x (0, -1, 0)
        r[1] = -f[0];
        len = sqrtf(r[0] * r[0] + r[1] * r[1]);
        r[0] /= len;
        r[1] /= len;
        const float d[3] = { f[1] * r[1], f[2] * r[0] - f[0] * r[1], -f[1] * r[0] };
        for (int k = 0; k < 3; k++) {
            ahead[k] = (int32_t)(f[k] * 16384.0f);
            down[k] = (int32_t)(d[k] * 16384.0f);
        }
        right[0] = (int32_t)(r[0] * 16384.0f);
        right[1] = 0;
        right[2] = (int32_t)(r[1] * 16384.0f);
        known = 1;
    }
    x -= from[0];
    y -= from[1];
    z -= from[2];
    int32_t depth = (int32_t)(((int64_t)x * ahead[0] + (int64_t)y * ahead[1] + (int64_t)z * ahead[2]) >> 14);
    if (depth < 100)
        return -1;
    int32_t sx = (int32_t)(((int64_t)x * right[0] + (int64_t)z * right[2]) >> 14);
    int32_t sy = (int32_t)(((int64_t)x * down[0] + (int64_t)y * down[1] + (int64_t)z * down[2]) >> 14);
    // on the screen: s * screen / depth against 160 (120) and the margin at that depth
    if (((int64_t)abs(sx) - margin) * c->screen > (int64_t)160 * depth || ((int64_t)abs(sy) - margin) * c->screen > (int64_t)120 * depth)
        return -1;
    return depth;
}

// The PS1 draws a character (FUN_80026598, Leon and the enemies) only while
// it stands in the view area of the shown camera, as the room objects. Room
// scripts park enemies far outside the room until they come in, and some
// cameras look out there: room 101's camera 2 showed the four zombies that
// later break through the shop window (at -32000) on top of the shelf.
int camera_view_area(int32_t x, int32_t z)
{
    return in_view_area(cur_cam, x, z);
}

static void setup_projection(const RoomCamera *c)
{
    setup_camera(c->from, c->to, c->screen);
}

// Pose blending (FUN_80028a4c): every animation change of Leon (obj+0x14c =
// 0x70000 | anim, i.e. counter 7 in byte 0x14e) eases from the shown pose
// into the new one. Per game tick: shown = new + (shown - new) * counter / 8
// (angles the short way round, root offset too), then counter - 1.
#define POSE_BLEND_TICKS 7
#define POSE_MAX_BONES 32
static int32_t pose_rot[POSE_MAX_BONES][3];
static int32_t pose_ofs[3];
static const Model *pose_set;
static int pose_anim = -1;          // -1: next update snaps (new room / game)
static int pose_blend;

static void update_pose(void)
{
    const ModelAnim *a = &player.set->anims[player.anim];
    int key = player.key < a->count ? player.key : a->count - 1;
    int frame = ANIM_FRAME(player.set->anim_pool[a->first + key]);
    const ModelFrame *f = model_frame(player.set, frame);
    const int16_t *rot = model_frame_rot(player.set, frame);
    int bones = leon.header->num_bones < POSE_MAX_BONES ? leon.header->num_bones : POSE_MAX_BONES;
    if (pose_anim < 0)
        pose_blend = 0;
    else if (player.set != pose_set || player.anim != pose_anim)
        pose_blend = POSE_BLEND_TICKS;
    pose_set = player.set;
    pose_anim = player.anim;
    int w = pose_blend;               // eighths of the shown pose that stay
    for (int b = 0; b < bones; b++)
        for (int k = 0; k < 3; k++) {
            int32_t to = rot[b * 3 + k];
            int32_t d = ((pose_rot[b][k] - to + 16384) & 32767) - 16384;
            pose_rot[b][k] = (to + d * w / 8) & 32767;
        }
    for (int k = 0; k < 3; k++)
        pose_ofs[k] = f->offset[k] + (pose_ofs[k] - f->offset[k]) * w / 8;
    if (pose_blend)
        pose_blend--;
}

// Leon looks at enemies near him (the PS1's neck, obj+0x1c0 / 0x1c1 / 0x1b8):
// every 46 ticks FUN_8003a9e8 picks the nearest he could see (enemy_look_target:
// within 7000, +-0x5dc of his facing), and FUN_80017160 turns his head (part 8)
// toward its head each tick, 0x60 at most about y and about z, to at most
// +-0x200 from his body's facing and +-0x138 up or down (part 8 +0x98..0xa2,
// set by the init 0x80039378), in place of what the animation does with it.
// Not while hurt, held, dead or moved by a script.
#define NECK_BONE 8
#define NECK_SCAN 45
#define NECK_RANGE 7000
#define NECK_CONE 0x5DC
#define NECK_YAW 0x200
#define NECK_PITCH 0x138
#define NECK_SPEED 0x60
static int neck_target = -1;        // the enemy slot he looks at (obj+0x1b8), -1 = none
static int neck_scan;               // ticks to the next look round (0x8009c370)
static int16_t neck_turn[2];        // added to the head's y / z turn, RE2 units (part 8 +0x98 / +0x9a)

static int angle12(int a) { return ((a + 2048) & 4095) - 2048; } // RE2 angle as -2048..2047
static int clamp_abs(int v, int m) { return v > m ? m : v < -m ? -m : v; }

static void leon_point(int bone, const int32_t local[3], int32_t out[3]);

static Neck player_neck;            // plc_neck on Leon (a scene turns his head)

// a character's head for a scene to look at (enemies/neck.c neck_step): 0 Leon, 1 the partner, 2 + slot
int game_character_head(int k, int32_t out[3])
{
    static const int32_t at[3];
    if (k == 0) {
        leon_point(NECK_BONE, at, out);
        return 1;
    }
    return enemy_head_point(k == 1 ? 0xFF : k - 2, out);
}

void game_neck_set(int work, int index, const uint8_t *ins)
{
    if (work == 1)
        neck_set(&player_neck, ins);
    else if (work == 2)
        enemy_neck_set(0xFF, ins);
    else if (work == 3)
        enemy_neck_set(index, ins);
}

static void update_neck(void)
{
    static const int32_t at[3];
    int32_t head[3], t[3];
    int want[2] = { 0, 0 };
    leon_point(NECK_BONE, at, head);
    if (player_neck.mode & 0x80) { // a scene has his head (FUN_80017160 with obj+0x1c0)
        const int anim[2] = { pose_rot[NECK_BONE][1] / 8, pose_rot[NECK_BONE][2] / 8 };
        player_neck.turn[0] = neck_turn[0];
        player_neck.turn[1] = neck_turn[1];
        neck_step(&player_neck, head, player.dir / 8 + pose_rot[0][1] / 8, anim);
        neck_turn[0] = player_neck.turn[0];
        neck_turn[1] = player_neck.turn[1];
        return;
    }
    if (player.state >= ST_HURT) {
        neck_target = -1;
        neck_scan = 0;
    } else if (--neck_scan < 0) {
        neck_scan = NECK_SCAN;
        neck_target = enemy_look_target(head[0], head[1], head[2], player.dir, NECK_RANGE, NECK_CONE);
    }
    if (neck_target >= 0 && enemy_look_point(neck_target, &t[0], &t[1], &t[2])) {
        // the head's turn wanted (FUN_80017bac), from the body's facing and up / down
        float dx = (float)(t[0] - head[0]), dz = (float)(t[2] - head[2]);
        int yaw = (int)(atan2f(-dz, dx) * 4096.0f / 6.2831853f);
        int up = (int)(atan2f((float)(head[1] - t[1]), sqrtf(dx * dx + dz * dz)) * 4096.0f / 6.2831853f);
        int body = player.dir / 8 + pose_rot[0][1] / 8;
        want[0] = angle12(clamp_abs(angle12(yaw - body), NECK_YAW) - pose_rot[NECK_BONE][1] / 8);
        want[1] = angle12(clamp_abs(-up, NECK_PITCH) - pose_rot[NECK_BONE][2] / 8);
    }
    for (int k = 0; k < 2; k++)
        neck_turn[k] += clamp_abs(angle12(want[k] - neck_turn[k]), NECK_SPEED);
}

static uint8_t *leon_skin;          // matrices of a trunk that bends over several parts (Ada, Leon's clothes 10)
static void draw_bone_lists(int bone)
{
    int skin = leon_skin && bone == 0; // its list goes from matrix to matrix
    if (skin)
        glPushMatrix();
    for (int p = 0; p < leon.header->num_pages; p++) {
        uint32_t off = leon.lists[bone * leon.header->num_pages + p];
        if (off) {
            glBindTexture(0, leon_tex[p]);
            glCallList((const u32 *)((const uint8_t *)leon.data + off));
        }
    }
    if (skin)
        glPopMatrix(1);
}

// The last Birkin's claw tears his head off (0x80108650): the part goes on with the claw's part,
// at a place in its frame
static struct { uint8_t on; int8_t slot, bone; int16_t at[3]; } torn_head;
void game_player_head_torn(int slot, int bone, int x, int y, int z)
{
    torn_head.on = 1;
    torn_head.slot = (int8_t)slot;
    torn_head.bone = (int8_t)bone;
    torn_head.at[0] = (int16_t)x;
    torn_head.at[1] = (int16_t)y;
    torn_head.at[2] = (int16_t)z;
}

// Blood on single parts of his (part flag 0x80, 0x80028844): the light halved and rgb added, until
// the next room; NULL: as it was. Used by enemies/victim.c (leon_blood)
static struct { uint32_t on; uint8_t rgb[POSE_MAX_BONES][3]; } leon_tint;
void game_player_part_tint(int part, const uint8_t *rgb)
{
    if (part < 0 || part >= POSE_MAX_BONES)
        return;
    leon_tint.on &= ~(1u << part);
    if (rgb) {
        leon_tint.on |= 1u << part;
        memcpy(leon_tint.rgb[part], rgb, 3);
    }
}

static void light_leon_part(int bone);
static void light_tofu(void);
void game_light_part(const uint8_t *rgb);

static void draw_torn_head(int who, int bone)
{
    if (!torn_head.on || who != torn_head.slot + 2 || bone != torn_head.bone)
        return;
    const int32_t *rot = pose_rot[NECK_BONE];
    glPushMatrix();
    glTranslatef32(torn_head.at[0], torn_head.at[1], torn_head.at[2]);
    glRotateXi(rot[0]);
    glRotateYi(rot[1]);
    glRotateZi(rot[2]);
    draw_bone_lists(NECK_BONE);
    glPopMatrix(1);
}

// The sixteenth part of the models of Ada and Sherry, no bone's: what Ada has at her hip once flag 3:0x50
// is set (0x80017dec), Sherry's pendant with flag 4:0xff (0x80017fe8). It hangs still here.
static void draw_worn(void)
{
    int sherry = player.type == PLAYER_SHERRY, n = leon.header->num_bones * leon.header->num_pages;
    if (!(sherry ? flag_get(4, 0xFF) : player.type == PLAYER_ADA && flag_get(3, 0x50)) ||
        !leon.lists[0] || (leon.lists[0] - leon.header->off_lists) / 4 < (uint32_t)(n + leon.header->num_pages))
        return;
    glPushMatrix();
    glTranslatef32(sherry ? 8 : 66, sherry ? -429 : -654, 0);
    for (int p = 0; p < leon.header->num_pages; p++)
        if (leon.lists[n + p]) {
            glBindTexture(0, leon_tex[p]);
            glCallList((const u32 *)((const uint8_t *)leon.data + leon.lists[n + p]));
        }
    glPopMatrix(1);
}

static void draw_bone(int bone)
{
    const ModelBone *b = &leon.bones[bone];
    const int32_t *rot = pose_rot[bone < POSE_MAX_BONES ? bone : 0];
    int32_t turn_y = rot[1], turn_z = rot[2];
    if (bone == NECK_BONE) {
        turn_y = (turn_y + neck_turn[0] * 8) & 32767;
        turn_z = (turn_z + neck_turn[1] * 8) & 32767;
    }

    glPushMatrix();
    if (b->parent < 0)
        glTranslatef32(pose_ofs[0], pose_ofs[1], pose_ofs[2]);
    else
        glTranslatef32(b->pos[0], b->pos[1], b->pos[2]);
    model_turn(rot[0], turn_y, turn_z);

    int tint = bone < POSE_MAX_BONES && (leon_tint.on >> bone & 1);
    if (tint)
        light_leon_part(bone);
    else if (!bone && player.type == PLAYER_TOFU)
        light_tofu(), tint = 1;
    if (bone != NECK_BONE || !torn_head.on)
        draw_bone_lists(bone);
    if (!bone)
        draw_worn();
    if (tint)
        game_light_part(NULL);
    game_draw_attached(0, bone);
    enemy_draw_clinging(bone);
    for (int c = first_child[bone]; c >= 0; c = next_sibling[c])
        draw_bone(c);
    glPopMatrix(1);
}

// mirror_set (scd_op_73, 0x80054bd8; room 20E): axis, s16 plane, s16 low,
// s16 high (0x800c77b9..; 0x800c77d4 | 0x10000 turns it on). The PS1 draws
// the characters a second time from the camera mirrored at the plane
// (0x8002dc2c; axis 0 mirrors z, 1 x, 2 y) when the line from the camera to
// the character's reflection crosses the plane between low and high on the
// other axis (0x8002dee4; axis 2 always). Here they are mirrored in place.
void game_mirror_set(const uint8_t *ins)
{
    mirror.on = 1;
    mirror.axis = ins[1];
    mirror.plane = (int16_t)(ins[2] | ins[3] << 8);
    mirror.low = (int16_t)(ins[4] | ins[5] << 8);
    mirror.high = (int16_t)(ins[6] | ins[7] << 8);
}

static void draw_player(void);
// The end scene of the second tyrant (enemies/super_tyrant.c) has Leon: aiming where it put him, or not to be
// seen while the rocket flies from his hand (obj flag 0x400)
#define SCENE_AIM 1
#define SCENE_AWAY 2
static uint8_t scene_pose;
void game_player_scene(int pose) { scene_pose = (uint8_t)pose; }
void game_slow_motion(int on) { slow_motion = on ? 2 : 0; }
void game_player_unseen(int on) // obj+0 |= 0x80400
{
    player.flags = on ? player.flags | CHAR_NO_SHADOW : player.flags & ~CHAR_NO_SHADOW;
    player.flags_hi = on ? player.flags_hi | CHAR_HI_HIDDEN : player.flags_hi & ~CHAR_HI_HIDDEN;
}
int game_light_character(int32_t x, int32_t y, int32_t z);

// Someone with his hip at (x, y, z) is in the mirror: from now on what is drawn is reflected, lit as he is,
// until game_mirror_end. 0: not to be seen there.
int game_mirror_begin(int32_t x, int32_t y, int32_t z, int poly_id)
{
    if (!mirror.on || mirror.axis > 2 || die.step >= DIE_ORBIT || !in_view_area(cur_cam, x, z))
        return 0;
    const RoomCamera *c = &room.cameras[cur_cam];
    if (mirror.axis < 2) { // 0: the plane z = plane, the mirror between low and high on x; 1 the other way
        int32_t at = mirror.axis ? z : x, eye = mirror.axis ? c->from[2] : c->from[0];
        int32_t t0 = (mirror.axis ? x : z) - mirror.plane, a3 = c->from[mirror.axis ? 0 : 2] - mirror.plane;
        if ((t0 ^ a3) < 0 || t0 + a3 == 0)
            return 0; // the camera and he on different sides of the plane
        int32_t cross = (int32_t)((int64_t)(at - eye) * a3 / (t0 + a3)) + eye;
        if (cross < mirror.low || cross >= mirror.high)
            return 0;
    }
    // reflected: the winding turns over, so the other side is culled
    int cull = cull_models == POLY_CULL_BACK ? POLY_CULL_FRONT : cull_models == POLY_CULL_FRONT ? POLY_CULL_BACK
                                                                                                 : cull_models;
    glPolyFmt(POLY_ALPHA(31) | cull | POLY_ID(poly_id) | game_light_character(x, y, z));
    glPushMatrix();
    int k = mirror.axis == 0 ? 2 : mirror.axis == 1 ? 0 : 1;
    int32_t t[3] = { 0, 0, 0 }, s[3] = { inttof32(1), inttof32(1), inttof32(1) };
    t[k] = 2 * mirror.plane;
    s[k] = -inttof32(1);
    glTranslatef32(t[0], t[1], t[2]);
    glScalef32(s[0], s[1], s[2]);
    return 1;
}

void game_mirror_end(void) { glPopMatrix(1); }

static void draw_player_mirrored(void)
{
    if (!game_mirror_begin(player.x, player.y + pose_ofs[1], player.z, 1))
        return;
    draw_player();
    game_mirror_end();
}

static void draw_player(void)
{
    if (scene_pose == SCENE_AWAY || (player.flags_hi & CHAR_HI_HIDDEN))
        return;
    // the PS1 draws him, as every character, only inside the view area of
    // the shown camera (FUN_80026598): the terminal's close-up of its screen
    // (room 200) showed his legs in it
    if (!in_view_area(cur_cam, player.x, player.z))
        return;
    if (pose_anim < 0)
        update_pose();
    glPushMatrix();
    glTranslatef32(player.x, player.y, player.z);
    glRotateYi(player.dir);
    if (leon_skin)
        model_skin(&leon, leon_skin, (const int32_t (*)[3])pose_rot, pose_ofs);
    for (int b = 0; b < leon.header->num_bones; b++)
        if (leon.bones[b].parent < 0)
            draw_bone(b);
    glPopMatrix(1);
}

// Whether a mask's vertices relative to the eye are drawn at scale 1 (0) or 4
// (1): VTX_16 holds +-32767 and some masks lie up to ~44000 units from the
// eye; at scale 4 throughout, a mask a metre away was off by up to four
// units, a pixel or two of its edge. -1: too far.
static int mask_scale(const MaskQuad *q, const int32_t eye[3])
{
    int32_t most = 0;
    for (int k = 0; k < 4; k++)
        for (int j = 0; j < 3; j++) {
            int32_t d = q->corner[k][j] - eye[j];
            if (d < 0)
                d = -d;
            if (d > most)
                most = d;
        }
    return most < 32000 ? 0 : most < 128000 ? 1 : -1;
}

static void mask_texcoord(const MaskQuad *q, int k)
{
    int v = mask_at + q->v;
    glTexCoord2t16(inttot16(k == 1 || k == 2 ? q->u + q->w : q->u), inttot16(k >= 2 ? v + q->h : v));
}

#define MASK_NEAR_Z (-4000) // the near masks' NDC z * 4096: just behind the near plane

// the PS1 draws a mask only while the room script leaves its group on (0x8004655c)
static int mask_shown(const MaskQuad *q)
{
    return cur_cam >= MASK_CAMERAS || flag_get(FLAGS_MASKS + cur_cam, q->group);
}

static void draw_masks(void)
{
    if (!have_masks)
        return;
    const RoomCamera *c = &room.cameras[cur_cam];
    glBindTexture(0, mask_tex);
    for (int s = 0; s < 2; s++) {
        glPushMatrix();
        glTranslatef32(c->from[0], c->from[1], c->from[2]);
        if (s)
            glScalef32(inttof32(4), inttof32(4), inttof32(4));
        glBegin(GL_QUADS);
        for (int i = 0; i < masks.header->num_quads; i++) {
            const MaskQuad *q = &masks.quads[i];
            if (q->depth < MASK_NEAR_DEPTH || mask_scale(q, c->from) != s || !mask_shown(q))
                continue;
            for (int k = 0; k < 4; k++) {
                int32_t v[3];
                for (int j = 0; j < 3; j++) {
                    int32_t d = q->corner[k][j] - c->from[j];
                    v[j] = s ? (d + 2) >> 2 : d;
                }
                mask_texcoord(q, k);
                glVertex3v16(v[0], v[1], v[2]);
            }
        }
        glEnd();
        glPopMatrix(1);
    }
    // the masks in front of everything (depth < MASK_NEAR_DEPTH): their
    // screen rectangles, without the camera
    glMatrixMode(GL_PROJECTION);
    glPushMatrix();
    glLoadIdentity();
    glMatrixMode(GL_MODELVIEW);
    glPushMatrix();
    glLoadIdentity();
    glBegin(GL_QUADS);
    for (int i = 0; i < masks.header->num_quads; i++) {
        const MaskQuad *q = &masks.quads[i];
        if (q->depth >= MASK_NEAR_DEPTH || !mask_shown(q))
            continue;
        for (int k = 0; k < 4; k++) {
            mask_texcoord(q, k);
            glVertex3v16(q->corner[k][0], q->corner[k][1], MASK_NEAR_Z);
        }
    }
    glEnd();
    glPopMatrix(1);
    glMatrixMode(GL_PROJECTION);
    glPopMatrix(1);
    glMatrixMode(GL_MODELVIEW);
}

// RE2 models wind their faces so that (v1 - v0) x (v2 - v0) points into the
// model (95-98 % of the faces of Leon and the zombies; the rest are concave
// spots where that test is unreliable), and the PS1 skips faces turned away
// from the camera. The DS does the same with POLY_CULL_*, and culled polygons
// take no vertex or polygon RAM, so every model costs about half. Which mode
// keeps the faces turned toward the camera depends on the view setup, so a
// test triangle that faces the camera like a visible model face tells: the
// polygon RAM counter shows whether the hardware stored it.
int cull_models = POLY_CULL_NONE;   // used for Leon and the enemies
static int gx_vertices_last, gx_polygons_last; // whole frame, for the status line

static int stores_test_triangle(int mode)
{
    static const int32_t from[3] = { 0, -1000, -5000 }, to[3] = { 0, -1000, 0 };
    setup_camera(from, to, 290);
    while (GFX_BUSY)
        ;
    int before = GFX_POLYGON_RAM_USAGE;
    glPolyFmt(POLY_ALPHA(31) | mode);
    glBegin(GL_TRIANGLES);
    glVertex3v16(0, -1000, 0);
    glVertex3v16(0, -1100, 0);
    glVertex3v16(100, -1000, 0);
    glEnd();
    while (GFX_BUSY)
        ;
    return GFX_POLYGON_RAM_USAGE > before;
}

static void calibrate_culling(void)
{
    setBrightness(1, -16); // the test frame stays dark; the game fades in later
    int back = stores_test_triangle(POLY_CULL_BACK);
    int front = stores_test_triangle(POLY_CULL_FRONT);
    if (back != front)
        cull_models = back ? POLY_CULL_BACK : POLY_CULL_FRONT;
    // else: counters unusable, keep drawing both sides
    glFlush(0);
    swiWaitForVBlank();
}

// ---------------------------------------------------------------- death
// Leon's hip (bone 0): T(pos) * Ry(dir) * root offset
static void leon_hip(int32_t t[3])
{
    int32_t c = cosLerp(player.dir), s = sinLerp(player.dir);
    t[0] = player.x + ((c * pose_ofs[0] + s * pose_ofs[2]) >> 12);
    t[1] = player.y + pose_ofs[1];
    t[2] = player.z + ((-s * pose_ofs[0] + c * pose_ofs[2]) >> 12);
}

static void leon_point(int bone, const int32_t local[3], int32_t out[3]);
int enemy_member_get(int slot, int member, int *value);

// whom the camera circles: Leon, or the partner when she died (FUN_80191200
// takes her part 0 then, 0x80191268)
static void die_target(int32_t t[3])
{
    static const int32_t zero[3] = { 0, 0, 0 };
    if (die.partner && enemy_part_point(PARTNER_SLOT, 0, zero, t))
        return;
    if (die.lone || !die.row || (!die.row->whose && !die.row->bone))
        leon_hip(t);
    else if (!die.row->whose || !enemy_part_point(killer.slot, die.row->bone, zero, t))
        leon_point(die.row->whose ? 0 : die.row->bone, zero, t);
}

// FUN_80191200, once per tick from the orbit on
static void die_camera_tick(void)
{
    int32_t t[3];
    die_target(t);
    die.radius -= die.shrink;
    die.eye[1] -= die.rise;
    die.rise += die.rise_acc;
    die.eye[0] = t[0] + ((sinLerp(die.angle * 8) * die.radius) >> 12);
    die.eye[2] = t[2] - ((cosLerp(die.angle * 8) * die.radius) >> 12);
    die.angle = (die.angle - die.spin) & 0xFFF;
    die.at[0] += (t[0] - die.at[0]) / 30;
    die.at[2] += (t[2] - die.at[2]) / 30;
    die.at[1] += (t[1] - (die.at[1] + 300)) / 5;
    for (int k = 0; k < 3; k++) {
        die_cam.from[k] = die.eye[k];
        die_cam.to[k] = die.at[k];
    }
    die_cam.screen = DIE_SCREEN;
}

// The row of 0x80193550 for a killer: all zombies are one class, 0x39 counts as 0x2e; what is
// not listed takes the first
static const DieRow *die_row(int type)
{
    int k = type == 0x134 ? 0x33 : type == 0x39 ? 0x2E : type < 0x20 ? 0x10 : type;
    for (unsigned i = 0; i < sizeof(die_rows) / sizeof(die_rows[0]); i++)
        if (die_rows[i].type == k)
            return &die_rows[i];
    return &die_rows[0];
}

// An enemy's kill with a scene of its own names him; the death sequence counts later ticks on
void game_player_killer(int slot, int type, int later)
{
    killer.slot = (int16_t)slot;
    killer.type = (int16_t)type;
    killer.later = (int16_t)later;
}

// FUN_80190644
static void die_orbit_start(void)
{
    int32_t t[3];
    if (die.lone) { // no killer (FUN_801908fc): from Leon's hip, rising faster and faster
        leon_hip(t);
        die.radius = 3000;
        die.shrink = 0;
        die.angle = (player.dir / 8) & 0xFFF;
        die.spin = 16;
        die.eye[1] = t[1] - 1000;
        die.rise = 8;
        die.rise_acc = 1;
        die.at[0] = t[0];
        die.at[1] = t[1] - 300;
        die.at[2] = t[2];
        die_camera_tick();
        return;
    }
    const DieRow *w = die.row;
    int dir = 0; // FUN_800152b0: do they look the same way?
    enemy_member_get(killer.slot, 0x0F, &dir);
    int same = ((dir - player.dir / 8 + 0x400) & 0xFFF) < 0x800;
    die_target(t);
    die.radius = w->radius;
    die.shrink = w->shrink;
    die.angle = (player.dir / 8 + (same ? w->angle_same : w->angle_face)) & 0xFFF;
    die.spin = same ? w->spin_same : w->spin_face;
    die.eye[1] = t[1] + w->eye;
    die.rise = w->rise;
    die.rise_acc = 0;
    die.at[0] = t[0];
    die.at[1] = t[1] - 300;
    die.at[2] = t[2];
    die_camera_tick();
}

// the writing and the blood, while the screen is white: into the texture of the masks, which the
// free camera has none of
static void die_load_picture(void)
{
    char path[32]; // table 0x801931cc: Hunk and To-fu have their own
    int who = player.type == PLAYER_HUNK || player.type == PLAYER_TOFU || player.type == PLAYER_SHERRY ? player.type : game_claire();
    if (die.partner && enemy_partner_sherry()) // killer 15; Ada's is Leon's own (0x800609f0)
        who = PLAYER_SHERRY;
    snprintf(path, sizeof(path), "nitro:/die/died%02x.bin", who);
    pan_free();
    died_load(path, mask_tex);
}

static void start_game(void);

// one game tick of the death sequence
static void die_tick(void)
{
    if (die.step == DIE_OFF) {
        // the main loop starts it on 0x800c77b4 & 0x04000000: Leon's death
        // (FUN_8003cf38) or the partner's (0x800609f0)
        if (player.state != ST_DEAD && !enemy_partner_died())
            return;
        memset(&die, 0, sizeof(die));
        die.step = DIE_WAIT;
        die.ambient = 60;
        die.light[0] = die.light[1] = die.light[2] = 195;
        if (player.state != ST_DEAD) {
            // hers: no killer (0x800c77b4 & 0x100 clear), so no wait
            // (0x8019059c: state + 2) and no voice clip; her sound 3 has played
            die.partner = die.lone = 1;
        } else {
            voice_play(0, 0);
            die.row = die_row(killer.type);
            die.lone = !killer.type;
        }
        if (die.lone) {
            die.step = DIE_FLASH;
            die.flash = 0x400;
        }
    }
    die.t++;
    switch (die.step) {
    case DIE_WAIT:
        // state 1 (0x801902b8). The PAL disc's state 0 goes on by 2 (0x801902a4) and so never
        // waits: there the disc's loading is the pause. Here nothing loads, so the table's wait
        // is kept
        if (die.t > killer.later + (killer.type == 0x134 ? 0 : die.row->wait)) {
            die.step = DIE_FLASH;
            die.flash = 0x400;
            die.t = 0;
        }
        break;
    case DIE_FLASH: // 0x80193706 += v, v += a, a += 24 (2 without a killer) until it saturates
        die.flash_v += die.flash_a;
        die.flash_a += die.lone ? 2 : 24;
        die.flash += die.flash_v;
        if (die.flash >= 32767 && voice_playing()) { // hold white until the clip ends
            die.flash = 32766;
            die.flash_v = 1;
            die.flash_a = 0;
        }
        if (die.flash >= 32767) {
            die.step = DIE_ORBIT;
            die.t = 0;
            bgHide(bg_id);
            die_load_picture();
            die_orbit_start();
            setBrightness(1, 0);
            if (die.lone) { // on by 2 (0x801905d4): no orbit
                die.step = DIE_PICTURE;
                died_start(0);
            }
        } else {
            setBrightness(1, die.flash * 16 / 32767);
        }
        break;
    case DIE_ORBIT:
        die_camera_tick();
        if (die.t > die.row->ticks) {
            die.step = DIE_PICTURE;
            die.t = 0;
            die.shrink = die.spin = die.rise = 0;
            died_start(1);
        }
        break;
    case DIE_PICTURE:
        died_tick();
        if (die.lone) {
        } else if (die.t >= 6 && die.t < 10) { // red flash, then towards grey
            die.light[0] = 255;
            die.light[1] = die.light[2] = 0;
        } else if (die.t >= 10 && die.t <= 20) {
            die.light[0] -= 12;
            die.light[1] += 13;
            die.light[2] += 13;
        }
        die_camera_tick();
        if (die.t >= 170) {
            die.step = DIE_FADE;
            die.t = 0;
            die.rise = 10;
            die.rise_acc = 2;
            die.spin = 16;
        }
        break;
    case DIE_FADE:
        died_tick();
        die_camera_tick();
        if (die.ambient > 0)
            die.ambient--;
        for (int k = 0; k < 3; k++)
            die.light[k] = die.light[k] > 4 ? die.light[k] - 4 : 0;
        if (die.t >= 110)
            setBrightness(1, -16 * (die.t - 110) / 53);
        if (die.t >= 163) {
            setBrightness(1, -16);
            die.step = DIE_OFF;
            died_free();
            killer.type = 0;
            bgShow(bg_id);
            start_game();
        }
        break;
    }
}

// ---------------------------------------------------------------- room lights
// The PS1 lights every character (FUN_80026598 -> FUN_80072454) with the
// shown camera's record of the room's light table (RDT LIT, tools/lit2ds.py,
// 40 bytes): per light i < 3 a type (byte 1 + i), RGB (4 + 3i), place (s16 at
// 16 + 6i) and range (u16 at 34 + 2i); the ambient RGB at 13, a gain at 0.
// A point light (type 0) shines from its place with colour * (r - d) / r,
// r = range / 16, d = the distance on the floor plane / 16 (its height not
// counted); a type 1 light is a direction (the place as vector). The light
// matrix row is -gain * the unit vector light -> character, the colour
// matrix the colours * 16 and the back colour the ambient: a channel comes
// out as ambient / 256 + sum colour / 256 * gain * falloff * (N . L) times
// the texture, 1.0 = the texture as it is. The DS does the same with its
// hardware lights from the vertex normals of the models (tools/model2ds.py),
// the ambient as the emission, light 3 for what a light has over 31; it cannot brighten past the
// texture (the PS1 can, up to twice: engine-notes.md, Room lights).
#define LIT_RECORD 40
#define MAX_LIT_CAMERAS 32
static uint8_t room_lit[MAX_LIT_CAMERAS][LIT_RECORD];
static int lit_cameras;

static void load_lights(int stage, int id)
{
    char path[48];
    uint32_t size = 0;
    snprintf(path, sizeof(path), "nitro:/room/room%d%02x0_lit.bin", stage, id);
    uint8_t *d = asset_load(path, &size);
    lit_cameras = d ? (int)(size / LIT_RECORD) : 0;
    if (lit_cameras > MAX_LIT_CAMERAS)
        lit_cameras = MAX_LIT_CAMERAS;
    if (d)
        memcpy(room_lit, d, (size_t)lit_cameras * LIT_RECORD);
    asset_free(d);
}

// the record the scripts' light commands change (script.c), NULL if none
uint8_t *game_light_record(int cam)
{
    if (cam < 0)
        cam = cur_cam;
    return cam >= 0 && cam < lit_cameras ? room_lit[cam] : NULL;
}

// The light of a shot, a flame or an explosion (0x80026310, 0x80026524): for two ticks light 2 of
// the shown camera's record is a warm one 1200 in front of Leon, 2400 up, then half as bright. Only
// the characters are lit by it: the PS1 puts the record back before it draws the objects.
static struct { uint8_t lit, step; } flash;
void game_flash_light(void) { flash.lit = 1; }

static void flash_tick(void) // after the effects of a tick
{
    flash.step = flash.step == 1 ? 2 : 0;
    if (!flash.step && flash.lit)
        flash.step = 1;
    flash.lit = 0;
}

static const uint8_t *flash_record(const uint8_t *L)
{
    static uint8_t r[LIT_RECORD];
    static const uint8_t rgb[3] = { 255, 230, 160 };
    memcpy(r, L, LIT_RECORD);
    r[3] = 0;
    for (int k = 0; k < 3; k++) {
        int c = rgb[k] >> (flash.step - 1);
        if (r[10 + k] < c)
            r[10 + k] = (uint8_t)c;
    }
    const int16_t at[3] = { (int16_t)(player.x + ((1200 * cosLerp(player.dir)) >> 12)), -2400,
                            (int16_t)(player.z - ((1200 * sinLerp(player.dir)) >> 12)) };
    const uint16_t range = 6000;
    memcpy(r + 28, at, sizeof(at));
    memcpy(r + 38, &range, sizeof(range));
    return r;
}

// colour c of 255 times k (2^20 = one of a light's 31 steps), 0-31
static int channel5(int c, int32_t k)
{
    int v = (c * k + (1 << 19)) >> 20;
    return v > 31 ? 31 : v;
}

static void model_colour(void);

// The DS lights and material for a character whose part 0 (the hip, FUN_80026598: part + 0x5c)
// is at (x, y, z); returns the POLY_FORMAT_LIGHTn bits for its glPolyFmt. Called with the camera's
// matrix current (the light vectors go through it).
// the next game_light_character's colours times dim / 31 (enemies/draw.c: parts darkening, the
// burning vines' 0x80102048); back to 31 after it
static int light_dim = 31;
void game_light_dim(int dim) { light_dim = dim < 0 ? 0 : dim > 31 ? 31 : dim; }


// The material for one part, its colour rgb (128 = as it is); NULL: back to the character's.
// The PS1 multiplies the light with it (the part's +0x70 goes into its polygons)
void game_light_part(const uint8_t *rgb)
{
    int d = 0, g = 0;
    for (int k = 0; k < 3; k++) {
        int m = rgb ? rgb[k] : 128, a = (lit_diffuse >> 5 * k & 31) * m / 128, b = (lit_glow >> 5 * k & 31) * m / 128;
        d |= (a > 31 ? 31 : a) << 5 * k;
        g |= (b > 31 ? 31 : b) << 5 * k;
    }
    glMaterialf(GL_DIFFUSE, d);
    glMaterialf(GL_EMISSION, g);
}

static void light_leon_part(int bone)
{
    static const uint8_t half[3] = { 64, 64, 64 };
    game_light_part(half);
    int g = 0;
    for (int k = 0; k < 3; k++) {
        int c = (lit_glow >> 5 * k & 31) / 2 + (leon_tint.rgb[bone][k] >> 3);
        g |= (c > 31 ? 31 : c) << 5 * k;
    }
    glMaterialf(GL_EMISSION, g);
}

// To-fu's block turns red as his health goes, and violet while he is poisoned (0x80039174)
static uint8_t tofu_poison; // 0x8009c371
static void light_tofu(void)
{
    int white = player.hp > 0 ? player.hp * 128 / 400 : 0;
    const uint8_t rgb[3] = { 128, (uint8_t)white, (uint8_t)(white + tofu_poison) };
    game_light_part(rgb);
}

static int light_at(const uint8_t *L, int32_t x, int32_t y, int32_t z);

int game_light_character(int32_t x, int32_t y, int32_t z)
{
    const uint8_t *L = die.step >= DIE_PICTURE ? NULL : game_light_record(-1);
    return light_at(L && flash.step ? flash_record(L) : L, x, y, z);
}

static int light_leon(void)
{
    int32_t hip[3];
    leon_hip(hip);
    return game_light_character(hip[0], hip[1], hip[2]);
}

static int light_at(const uint8_t *L, int32_t x, int32_t y, int32_t z)
{
    // whole numbers: up to 22 times a character (enemies/draw.c, light_part_alone)
    int dim = light_dim;
    light_dim = 31;
    glMaterialf(GL_AMBIENT, RGB15(0, 0, 0));
    glMaterialf(GL_SPECULAR, RGB15(0, 0, 0));
    lit_diffuse = RGB15(dim, dim, dim);
    glMaterialf(GL_DIFFUSE, lit_diffuse);
    if (!L) { // the death's own light, or no table: the vertex colour as before
        int c[3] = { 255, 255, 255 };
        if (die.step >= DIE_PICTURE)
            for (int k = 0; k < 3; k++) {
                c[k] = die.ambient + die.light[k];
                if (c[k] > 255)
                    c[k] = 255;
            }
        lit_glow = RGB15(c[0] * dim / 31 >> 3, c[1] * dim / 31 >> 3, c[2] * dim / 31 >> 3);
        glMaterialf(GL_EMISSION, lit_glow);
        return 0;
    }
    int bits = 0;
    glLight(3, 0, 0, 0, 0); // the moth's wings call this again dimmed, with the first call's bits
    for (int i = 0; i < 3; i++) {
        const uint8_t *col = L + 4 + 3 * i;
        const uint8_t *pp = L + 16 + 6 * i;
        if (!(col[0] | col[1] | col[2]))
            continue;
        int32_t p[3], d[3], k = L[0] * dim << 12; // gain * dim * falloff
        for (int c = 0; c < 3; c++)
            p[c] = (int16_t)(pp[2 * c] | pp[2 * c + 1] << 8);
        if (L[1 + i]) { // a direction
            for (int c = 0; c < 3; c++)
                d[c] = p[c] >> 3; // its length does not count; the squares have to fit
        } else {
            int32_t range = (L[34 + 2 * i] | L[35 + 2 * i] << 8) >> 4;
            if (!range)
                continue;
            d[0] = (x - p[0]) >> 4;
            d[1] = (y - p[1]) >> 4;
            d[2] = (z - p[2]) >> 4;
            if (abs(d[0]) >= range || abs(d[2]) >= range)
                continue;
            int32_t dist = (int32_t)sqrt32(d[0] * d[0] + d[2] * d[2]);
            if (dist >= range)
                continue;
            k = L[0] * dim * div32((range - dist) << 12, range);
        }
        int32_t most = abs(d[0]) | abs(d[1]) | abs(d[2]);
        if (!most)
            continue;
        for (; most < 2048; most <<= 1) // close by: its length in whole numbers is too rough
            for (int c = 0; c < 3; c++)
                d[c] *= 2;
        int32_t len = (int32_t)sqrt32(d[0] * d[0] + d[1] * d[1] + d[2] * d[2]);
        if (k > 1 << 23) // times 255 it has to fit
            k = 1 << 23;
        int r = channel5(col[0], k), g = channel5(col[1], k), b = channel5(col[2], k);
        if (!(r | g | b))
            continue;
        for (int c = 0; c < 3; c++)
            d[c] = div32(d[c] * 511, len);
        glLight(i, RGB15(r, g, b), d[0], d[1], d[2]);
        bits |= POLY_FORMAT_LIGHT0 << i;
        // brighter than a light can be (gain 2: 213, 100, 206, 40E, 11C): the rest from light 3, the same way
        if (!(bits & POLY_FORMAT_LIGHT3)) {
            int more[3];
            for (int c = 0; c < 3; c++) {
                int32_t v = (col[c] * k + (1 << 19) - (31 << 20)) >> 20;
                more[c] = v > 31 ? 31 : v < 0 ? 0 : v;
            }
            if (more[0] | more[1] | more[2]) {
                glLight(3, RGB15(more[0], more[1], more[2]), d[0], d[1], d[2]);
                bits |= POLY_FORMAT_LIGHT3;
            }
        }
    }
    lit_glow = RGB15((L[13] * dim + 128) >> 8, (L[14] * dim + 128) >> 8, (L[15] * dim + 128) >> 8);
    glMaterialf(GL_EMISSION, lit_glow);
    return bits;
}

// the vertex colour models are lit with (textures are modulated by it)
static void model_colour(void)
{
    if (die.step < DIE_PICTURE) {
        glColor3b(255, 255, 255);
        return;
    }
    int c[3];
    for (int k = 0; k < 3; k++) {
        c[k] = die.ambient + die.light[k];
        if (c[k] > 255)
            c[k] = 255;
    }
    glColor3b(c[0], c[1], c[2]);
}

// The black bars of the scenes (flag 1:0x1b, 0x8002b8c8): two tiles 320 x 24 over the picture's first
// and last rows, subtracted; the level (0x800d77e5) goes 16 a frame up to 240 and back to 0. Here
// black over them with that alpha. They write their depth, so whatever the hardware sorts behind
// them (it orders translucent polygons by their rows) stays covered.
#define BARS_POLY_ID 61
#define BARS_Z (-4095)              // before the near masks
#define BARS_Y (4096 - 8192 * 24 / 240)
static uint8_t bars_level;

static void bars_draw(void)
{
    static int acc;                 // every frame, also under a message
    acc += GAME_HZ;
    if (acc >= DS_HZ) {
        acc -= DS_HZ;
        if (flag_get(1, 0x1B))
            bars_level += bars_level < 240 ? 16 : 0;
        else
            bars_level -= bars_level >= 16 ? 16 : 0;
    }
    if (!bars_level)
        return;
    glMatrixMode(GL_PROJECTION);
    glPushMatrix();
    glLoadIdentity();
    glMatrixMode(GL_MODELVIEW);
    glPushMatrix();
    glLoadIdentity();
    glBindTexture(0, 0);
    glColor3b(0, 0, 0);
    glPolyFmt(POLY_ALPHA(bars_level >> 3) | POLY_CULL_NONE | POLY_ID(BARS_POLY_ID) | BIT(11)); // 11: its depth
    glBegin(GL_QUADS);
    for (int s = -1; s <= 1; s += 2) {
        glVertex3v16(-4096, s * 4096, BARS_Z);
        glVertex3v16(4096, s * 4096, BARS_Z);
        glVertex3v16(4096, s * BARS_Y, BARS_Z);
        glVertex3v16(-4096, s * BARS_Y, BARS_Z);
    }
    glEnd();
    glPopMatrix(1);
    glMatrixMode(GL_PROJECTION);
    glPopMatrix(1);
    glMatrixMode(GL_MODELVIEW);
}

static void render_frame(void)
{
    const RoomCamera *cam = view_camera();
    setup_projection(cam);
    find_carriers();
    // Translucent polygons blend with the background layer (REG_BLDCNT); the free camera has none
    // behind it, so there they do among themselves and with black. While one skin of Marvin's fades into
    // the other they do both.
    if (die.step >= DIE_ORBIT || enemy_skin_fades())
        glEnable(GL_BLEND);
    else
        glDisable(GL_BLEND);
    glClearColor(0, 0, 0, die.step >= DIE_ORBIT ? 31 : 0);
    bars_draw();
    // Textures are modulated with the vertex colour: white but for the death.
    model_colour();
    // The masks first: the depth test sorts them with the models all the
    // same, and polygon RAM the models fill up can no longer leave them out.
    if (die.step < DIE_ORBIT) {
        glPolyFmt(POLY_ALPHA(31) | POLY_CULL_NONE | POLY_ID(2));
        draw_masks();
    }
    if (die.step >= DIE_PICTURE) {
        died_draw();
        model_colour();
    }
    glPolyFmt(POLY_ALPHA(31) | cull_models | POLY_ID(1) | light_leon());
    draw_player();
    draw_player_mirrored();
    glPolyFmt(POLY_ALPHA(31) | cull_models | POLY_ID(1));
    model_colour();
    draw_objects();
    int fx = effect_count() + roomfx_count();
    enemy_draw(4 * fx, fx);
    model_colour();
    // his shadow, translucent after the bodies like the enemies' (obj+0x16c)
    if (die.step < DIE_ORBIT && scene_pose != SCENE_AWAY && !(player.flags & CHAR_NO_SHADOW) && player.state != ST_FALL && player.state != ST_JUMP &&
        in_view_area(cur_cam, player.x, player.z))
        enemy_player_shadow(player.x, player.y, player.z, player.dir, player.state == ST_DEAD ? player.pool : 0);
    effect_draw(cam->from, cam->to);
    draw_glints(cam);
    draw_bolts();
    roomfx_draw(cam->from, cam->to, cam->screen);
    while (GFX_BUSY)
        ;
    gx_vertices_last = GFX_VERTEX_RAM_USAGE;
    gx_polygons_last = GFX_POLYGON_RAM_USAGE;
    // the writing over the fading blood: in the order drawn, not sorted by their rows
    glFlush(die.step >= DIE_PICTURE ? GL_TRANS_MANUALSORT : 0);
}

static int script_dark;             // 0-16: how dark the scripts' fades have the screen (script_fade_tick)

// Fades the main screen to black (dir = 1) or back (dir = -1), rendering
// every frame so the 3D layer stays valid. A scene that faded out before its
// door (214, 410, 505) stays dark.
static void fade(int dir)
{
    int from = dir > 0 ? script_dark : 0;
    for (int i = 1; i <= FADE_STEPS; i++) {
        int level = from + (16 - from) * i / FADE_STEPS;
        setBrightness(1, dir > 0 ? -level : level - 16);
        render_frame();
        swiWaitForVBlank();
        pan_show();
        music_frame();
        voice_frame();
    }
}

// ---------------------------------------------------------------- game logic
static int point_in_quad(int32_t x, int32_t z, const int16_t *qx, const int16_t *qz)
{
    int sign = 0;
    for (int k = 0; k < 4; k++) {
        int64_t x0 = qx[k], z0 = qz[k], x1 = qx[(k + 1) & 3], z1 = qz[(k + 1) & 3];
        int64_t c = (x1 - x0) * (z - z0) - (z1 - z0) * (x - x0);
        if (c != 0) {
            if (sign == 0)
                sign = c > 0 ? 1 : -1;
            else if ((c > 0) != (sign > 0))
                return 0;
        }
    }
    return 1;
}

static int floor_of(int32_t y)
{
    int f = (-y - FLOOR_HEIGHT / 2) / -FLOOR_HEIGHT;
    return f < 0 ? 0 : f > 31 ? 31 : f;
}

static int body_half(int leons)
{
    int t = player.type;
    return t == PLAYER_SHERRY ? 250 : t == PLAYER_ADA || (t < 10 && (t & 1)) ? 350 : leons;
}

static int player_floor(void) { return floor_of(player.y); }

static int is_slope(const RoomBox *b)
{
    return b->shape == SHAPE_SLOPE || b->shape == SHAPE_STAIRS;
}

// How far a circle of PLAYER_RADIUS at (x, z) reaches into box b (0 = free).
// Shapes as the PS1 tests them (OpenBiohazard2 world/collision.go): 6 = a
// circle of diameter w, 7 / 8 = ellipses filling the box (long axis x / z;
// e.g. the low wall in front of the stairs of room 103, which as a rectangle
// covered the top step). Triangles are still tested as their box.
// The PS1's box shapes (handlers 0x8009f448): 0/9/10/12 a box, 1-4 the
// triangle of the box's corner (x1 z1), (x0 z1), (x1 z0), (x0 z0) with the
// diagonal as hypotenuse, 5 the diamond between the edges' midpoints, 6 a
// circle of diameter w, 7 / 8 a stadium (a box with round ends) along x / z
// (0x8004b598 / 0x8004b7ec). Treating 1-5 as whole boxes made invisible walls
// in their empty halves (room 103's walkway), 7 / 8 as ellipses cut the corners.
// Depth of a circle of PLAYER_RADIUS: radius - signed distance (< 0 inside).
static int32_t box_radius = PLAYER_RADIUS; // the circle's (game_push_out: the enemy's)

// In whole numbers, with the square root and divider units: a step along a wall asks up to 12 times,
// and with soft float one took some 55000 cycles. Coordinates and distances here are in half units (an
// edge's midpoint, half a width); distances have DIST_BITS more bits. Only the main thread uses the units.
#define DIST_BITS 8

static int32_t depth_of(int32_t dist) // dist: signed, half units << DIST_BITS
{
    int32_t d = (box_radius << (DIST_BITS + 1)) - dist;
    return d <= 0 ? 0 : d < 2 << DIST_BITS ? 1 : d >> (DIST_BITS + 1);
}

static int32_t root_of(int64_t square) // the length, << DIST_BITS
{
    return (int32_t)sqrt64(square << (2 * DIST_BITS));
}

// to a line along x or z from a to e, dz (dx) beside it
static int32_t line_distance(int32_t x, int32_t a, int32_t e, int32_t side)
{
    int32_t along = x < a ? a - x : x > e ? x - e : 0;
    return root_of((int64_t)along * along + (int64_t)side * side);
}

// signed distance to a convex polygon
static int32_t polygon_distance(const int32_t (*v)[2], int n, int32_t x, int32_t z)
{
    int64_t cross[4], area = 0;
    int out = 0;
    for (int i = 0; i < n; i++) {
        const int32_t *a = v[i], *b = v[i + 1 < n ? i + 1 : 0];
        cross[i] = (int64_t)(b[0] - a[0]) * (z - a[1]) - (int64_t)(b[1] - a[1]) * (x - a[0]);
        area += cross[i]; // twice the area, its sign the way round
    }
    for (int i = 0; i < n; i++)
        out |= area > 0 ? cross[i] < 0 : cross[i] > 0;
    int32_t least = INT32_MAX;
    for (int i = 0; i < n; i++) {
        const int32_t *a = v[i], *b = v[i + 1 < n ? i + 1 : 0];
        int32_t ex = b[0] - a[0], ez = b[1] - a[1], px = x - a[0], pz = z - a[1], d;
        int64_t len2 = (int64_t)ex * ex + (int64_t)ez * ez, along = (int64_t)px * ex + (int64_t)pz * ez;
        if (!len2)
            continue;
        if (out && along <= 0)
            d = root_of((int64_t)px * px + (int64_t)pz * pz);
        else if (out && along >= len2)
            d = root_of((int64_t)(px - ex) * (px - ex) + (int64_t)(pz - ez) * (pz - ez));
        else
            d = (int32_t)div64((cross[i] < 0 ? -cross[i] : cross[i]) << (2 * DIST_BITS), root_of(len2));
        if (d < least)
            least = d;
    }
    return out ? least : -least;
}

static int32_t penetration(const RoomBox *b, int32_t x, int32_t z)
{
    if (x <= b->x - box_radius || x >= b->x + b->w + box_radius || z <= b->z - box_radius ||
        z >= b->z + b->d + box_radius)
        return 0; // (soft float below: most boxes are far)
    int32_t x0 = b->x * 2, z0 = b->z * 2, x1 = x0 + b->w * 2, z1 = z0 + b->d * 2, hx = x * 2, hz = z * 2;
    switch (b->shape) {
    case 1: case 2: case 3: case 4: {
        static const uint8_t corner[5][2] = { { 0, 0 }, { 1, 1 }, { 0, 1 }, { 1, 0 }, { 0, 0 } };
        int32_t cx = corner[b->shape][0] ? x1 : x0, cz = corner[b->shape][1] ? z1 : z0;
        const int32_t v[3][2] = { { cx, cz }, { cx == x0 ? x1 : x0, cz }, { cx, cz == z0 ? z1 : z0 } };
        return depth_of(polygon_distance(v, 3, hx, hz));
    }
    case 5: {
        int32_t mx = (x0 + x1) / 2, mz = (z0 + z1) / 2;
        const int32_t v[4][2] = { { mx, z0 }, { x1, mz }, { mx, z1 }, { x0, mz } };
        return depth_of(polygon_distance(v, 4, hx, hz));
    }
    case 6: {
        int32_t r = b->w;
        return depth_of(line_distance(hx, x0 + r, x0 + r, hz - (z0 + r)) - (r << DIST_BITS));
    }
    case 7: { // round ends of diameter d at both x ends
        int32_t r = b->d, a = x0 + r, e = x1 - r;
        if (e < a)
            a = e = (x0 + x1) / 2;
        return depth_of(line_distance(hx, a, e, hz - (z0 + r)) - (r << DIST_BITS));
    }
    case 8: {
        int32_t r = b->w, a = z0 + r, e = z1 - r;
        if (e < a)
            a = e = (z0 + z1) / 2;
        return depth_of(line_distance(hz, a, e, hx - (x0 + r)) - (r << DIST_BITS));
    }
    }
    int32_t in_x = x - (b->x - box_radius), out_x = b->x + b->w + box_radius - x;
    int32_t in_z = z - (b->z - box_radius), out_z = b->z + b->d + box_radius - z;
    if (in_x <= 0 || out_x <= 0 || in_z <= 0 || out_z <= 0)
        return 0;
    int32_t d = in_x < out_x ? in_x : out_x;
    if (in_z < d)
        d = in_z;
    if (out_z < d)
        d = out_z;
    return d;
}

// A step is blocked only if it pushes Leon deeper into an obstacle, so he
// can always walk out of one he starts in (door exits lie close to walls).
// mask: BOX_PLAYER for Leon, BOX_ENEMY for the enemies; floors: the floor
// bits a box must all be on to count.
static int wall_under_stairs(const RoomBox *w, int32_t x, int32_t z);

static int blocked_for(uint16_t mask, uint32_t floors, int32_t from_x, int32_t from_z, int32_t x, int32_t z)
{
    for (int i = 0; i < room.header->num_boxes; i++) {
        const RoomBox *b = &room.boxes[i];
        if ((b->floors & floors) != floors || is_slope(b) || !(b->flag & mask))
            continue;
        // only deeper in: whoever stands in a box (a zombie the script left in
        // room 101's window when it closed it again) may walk out and along it
        int32_t depth = penetration(b, x, z);
        if (depth > 0 && depth > penetration(b, from_x, from_z) && !(mask == BOX_PLAYER && wall_under_stairs(b, x, z)))
            return 1;
    }
    return 0;
}

// A wall (flag 0x8000) within r (up to 400) of a point, between its foot (the lowest floor it
// stands on) and its top (type: floors in bits 6-10, tenths above): FUN_8004c348(point, r, 0x8000, 1)
int game_wall_at(int32_t x, int32_t y, int32_t z, int32_t r)
{
    for (int i = 0; i < room.header->num_boxes; i++) {
        const RoomBox *b = &room.boxes[i];
        if (!(b->flag & BOX_PLAYER) || !b->floors || b->shape >= 10)
            continue;
        int32_t foot = FLOOR_HEIGHT * __builtin_ctz(b->floors);
        int32_t top = FLOOR_HEIGHT * (b->type >> 6 & 31) - 100 * (b->type >> 11);
        if (y <= foot && y > top && penetration(b, x, z) > PLAYER_RADIUS - r)
            return 1;
    }
    return 0;
}

// Slopes and stairs rise from the bottom edge (type >> 4) & 3 selects (0: x
// min, 1: x max, 2: z min, 3: z max). A slope (PS1 0x8004ba54) rises one floor
// to the floor (type >> 6) & 31; stairs from the lowest floor they are on to
// that one (0x8004bc44 with 0x8004d728 and 0x8004d770).
static int slope_inside(const RoomBox *b, int32_t x, int32_t z)
{
    return b->w && b->d && x >= b->x && x <= b->x + b->w && z >= b->z && z <= b->z + b->d;
}

static int stairs_low(const RoomBox *b) // the floor they begin on
{
    return b->floors ? __builtin_ctz(b->floors) : 0;
}

// height above the bottom edge at (x, z)
static int32_t slope_rise(const RoomBox *b, int32_t x, int32_t z)
{
    int32_t frac; // 0..4096 from the bottom edge (beyond it outside the box)
    switch ((b->type >> 4) & 3) {
    case 0: frac = (x - b->x) * 4096 / b->w; break;
    case 1: frac = (b->x + b->w - x) * 4096 / b->w; break;
    case 2: frac = (z - b->z) * 4096 / b->d; break;
    default: frac = (b->z + b->d - z) * 4096 / b->d; break;
    }
    int floors = b->shape == SHAPE_SLOPE ? 1 : ((b->type >> 6) & 31) - stairs_low(b);
    return (floors * FLOOR_HEIGHT * frac) >> 12;
}

// Stairs that are there: the scripts turn those of room 111 off while they are folded up
static int is_stairs(const RoomBox *b)
{
    return b->shape == SHAPE_STAIRS && b->flag & BOX_PLAYER && b->floors;
}

// ... and Leon at (x, z) is on them, not on a floor under or over them
static int on_stairs(int i, int32_t x, int32_t z)
{
    const RoomBox *b = &room.boxes[i];
    if (!is_stairs(b) || !slope_inside(b, x, z))
        return 0;
    int32_t off = player.y - (stairs_low(b) * FLOOR_HEIGHT + slope_rise(b, x, z));
    return player.slope == i || (off > FLOOR_HEIGHT / 2 && off < -FLOOR_HEIGHT / 2);
}

// Before one of their ends, within reach of it (the PS1 starts the climb from there by button): 1 the
// lower, 2 the upper, 0 beside them or elsewhere
static int stairs_end(const RoomBox *b, int32_t x, int32_t z, int32_t reach)
{
    int side = (b->type >> 4) & 3;
    int32_t across = side & 2 ? x - b->x : z - b->z, width = side & 2 ? b->w : b->d;
    int32_t along = side & 2 ? z - b->z : x - b->x, length = side & 2 ? b->d : b->w;
    if (across < 0 || across > width)
        return 0;
    if (along < 0 && along >= -reach)
        return side & 1 ? 2 : 1;
    if (along > length && along <= length + reach)
        return side & 1 ? 1 : 2;
    return 0;
}

// Stairs are walls but for their ends, each on its own floor
static int stairs_stop(int32_t from_x, int32_t from_z, int32_t x, int32_t z)
{
    int floor = player_floor();
    for (int i = 0; i < room.header->num_boxes; i++) {
        const RoomBox *b = &room.boxes[i];
        if (!is_stairs(b))
            continue;
        int was = slope_inside(b, from_x, from_z), is = slope_inside(b, x, z);
        if (was && !is && player.slope == i && !stairs_end(b, x, z, INT16_MAX))
            return 1;
        if (!was && is && b->floors >> floor & 1) {
            int end = stairs_end(b, from_x, from_z, INT16_MAX);
            if (!(end == 1 && floor == stairs_low(b)) && !(end == 2 && floor == (b->type >> 6 & 31)))
                return 1;
        }
    }
    return 0;
}

// A wall of the lowest floor that fills the room under the stairs: that of room 111 begins 140 before
// the bottom step and kept him away from it
#define STAIRS_REACH 850
static int wall_under_stairs(const RoomBox *w, int32_t x, int32_t z)
{
    for (int i = 0; i < room.header->num_boxes; i++) {
        const RoomBox *b = &room.boxes[i];
        if (!is_stairs(b))
            continue;
        int low = stairs_low(b);
        if (w->floors >> low & 1 && !(w->floors >> low >> 1 & 1) && player_floor() == low &&
            slope_inside(w, b->x + b->w / 2, b->z + b->d / 2) &&
            (slope_inside(b, x, z) || stairs_end(b, x, z, STAIRS_REACH) == 1))
            return 1;
    }
    return 0;
}

// The floors Leon's collision counts for a step to (x, z): his own, or on
// stairs both floors his height there lies between. The PS1 walks stairs as
// a sequence without room collision; walked freely, a wall of one floor that
// reaches over the steps would stop him (room 103: a floor 2 wall over the
// top steps, going up only - going down he started inside it and walked out).
// The walls beside the stairs are on all their floors and still count.
// The step onto stairs counts as on them: taken as his own floor, the floor 0 box under room 200's
// entrance landing, which reaches over the top steps, stopped him at the
// bottom step whenever a step went from before the stairs to past its edge.
static uint32_t player_floors(int32_t x, int32_t z)
{
    for (int i = 0; i < room.header->num_boxes; i++) {
        const RoomBox *b = &room.boxes[i];
        if (b->shape != SHAPE_STAIRS || !on_stairs(i, x, z))
            continue;
        int32_t h = -(stairs_low(b) * FLOOR_HEIGHT + slope_rise(b, x, z)); // above floor 0
        int lo = h > 0 ? h / -FLOOR_HEIGHT : 0, hi = h > 0 ? (h - FLOOR_HEIGHT - 1) / -FLOOR_HEIGHT : 0;
        return (1u << (lo > 31 ? 31 : lo)) | (1u << (hi > 31 ? 31 : hi));
    }
    return 1u << player_floor();
}

static int blocked(int32_t from_x, int32_t from_z, int32_t x, int32_t z)
{
    box_radius = body_half(PLAYER_RADIUS);
    int b = blocked_for(BOX_PLAYER, player_floors(x, z), from_x, from_z, x, z) || stairs_stop(from_x, from_z, x, z);
    box_radius = PLAYER_RADIUS;
    return b;
}

// Height on slopes and stairs. A slope's bottom is the floor below its top.
static void update_height(void)
{
    for (int i = 0; i < room.header->num_boxes; i++) {
        const RoomBox *b = &room.boxes[i];
        if (!is_slope(b) || !slope_inside(b, player.x, player.z))
            continue;
        if (b->shape == SHAPE_STAIRS && !on_stairs(i, player.x, player.z))
            continue;
        // a slope is set at its own height: only for Leon on one of its floors
        // (room 409 has its ramps four floors up)
        if (b->shape == SHAPE_SLOPE && !(b->floors >> player_floor() & 1))
            continue;
        int32_t rise = slope_rise(b, player.x, player.z);
        if (b->shape == SHAPE_SLOPE)
            player.slope_base = (((b->type >> 6) & 31) - 1) * FLOOR_HEIGHT;
        else
            player.slope_base = stairs_low(b) * FLOOR_HEIGHT;
        player.slope = i;
        player.y = player.slope_base + rise;
        return;
    }
    if (player.slope >= 0) // off them: on a whole floor again
        player.y = player_floor() * FLOOR_HEIGHT;
    player.slope = -1;
}

// What a fall ends on (FUN_8004c348 with 0x8000; pl_move_09 asks every tick, 0x8003bc08):
// the highest top of a box under him, else the ground. The way down from 603's crates is two
// floors; always one, and he stood in the air there, where neither the lift nor a door answers.
static int32_t ground_under(int32_t x, int32_t z, int32_t y)
{
    int32_t ground = 0;
    for (int i = 0; i < room.header->num_boxes; i++) {
        const RoomBox *b = &room.boxes[i];
        if (!(b->flag & BOX_PLAYER) || !b->floors || b->shape == SHAPE_JUMP_DOWN || is_slope(b))
            continue;
        int32_t foot = FLOOR_HEIGHT * __builtin_ctz(b->floors);
        int32_t top = FLOOR_HEIGHT * (b->type >> 6 & 31) - 100 * (b->type >> 11);
        if (foot >= y && top >= y && top < ground && penetration(b, x, z) > 0)
            ground = top;
    }
    return ground;
}

int32_t game_ground(int32_t x, int32_t z, int32_t y) { return ground_under(x, z, y); }

// Camera switching. Zones are given for the room's normal cameras; scripts
// can show another picture for a camera with cut_replace (room 107 shows 6 and
// 7 instead of 0 and 1 later in the story), so zones match on the replaced
// number. About a third of all cameras have no zones at all: cutscene cameras
// that only scripts switch to (cut_chg) and back.
static int camera_has_zones(int cam)
{
    for (int i = 0; i < room.header->num_switches; i++) {
        const RoomSwitch *s = &room.switches[i];
        if (!(s->role & SWITCH_VIEW_AREA) && (s->cam0 == cam || s->cam1 == cam) && s->cam0 != s->cam1)
            return 1;
    }
    return 0;
}

static int zone_camera(void) // where the shown camera's zones lead him (FUN_8002ba94), -1: nowhere
{
    int floor = player_floor();
    for (int i = 0; i < room.header->num_switches; i++) {
        const RoomSwitch *s = &room.switches[i];
        if ((s->role & SWITCH_VIEW_AREA) || !(s->role & SWITCH_ON) || cut_replace(s->cam0) != cur_cam)
            continue;
        if (s->floor != 255 && s->floor != floor)
            continue;
        if (point_in_quad(player.x, player.z, s->x, s->z)) {
            int cam = cut_replace(s->cam1);
            return cam < room.header->num_cameras ? cam : cur_cam;
        }
    }
    return -1;
}

static void check_camera_switch(void)
{
    // the death sequence holds the camera from its first tick on (0x80190240: 0x800c77d4 | 0x140)
    if (!cut_auto_enabled() || die.step != DIE_OFF)
        return;
    int cam = zone_camera();
    if (cam >= 0) {
        if (cam != cur_cam)
            set_camera(cam);
        return;
    }

    // Leon outside the view area of the shown camera (a cutscene camera the
    // unfinished cutscene never switched back from): take a normal camera
    // whose view area he stands in.
    int in_view = 0, other = -1;
    for (int i = 0; i < room.header->num_switches; i++) {
        const RoomSwitch *s = &room.switches[i];
        // a view area's floor byte is not checked (FUN_8002bbbc): room 10C's camera 0 has 31,
        // and taken as a floor it sent the camera back and forth on the stairs
        if (!(s->role & SWITCH_VIEW_AREA))
            continue;
        if (!point_in_quad(player.x, player.z, s->x, s->z))
            continue;
        if (cut_replace(s->cam0) == cur_cam)
            in_view = 1;
        else if (other < 0 && camera_has_zones(s->cam0))
            other = cut_replace(s->cam0);
    }
    if (!in_view && other >= 0 && other < room.header->num_cameras)
        set_camera(other);
}

static void set_anim(int anim)
{
    if (player.anim != anim || player.set != &leon) {
        player.set = &leon;
        player.anim = anim;
        player.key = 0;
    }
}

static void set_special_anim(int anim)
{
    player.set = &rbj;
    player.anim = anim;
    player.key = 0;
}

static Aot *crouch_for;              // the item Leon crouches for
static int entering;               // the room's start: no picture yet, a cut only sets the camera

// Leon at his place in the new room: before its init script runs, as on the PS1 (0x800260fc at a
// door; the room start 0x80046660 calls his routine 0 at 0x80046ad4, the scripts at 0x80046adc)
static void place_player(int32_t x, int32_t y, int32_t z, int16_t dir)
{
    player.x = x;
    player.y = y;
    player.z = z;
    player.dir = dir;
    player.state = ST_IDLE; // 0x80046ad8 clears obj+4: a scene's walk or a climb ends at the door
    memset(&player.plc, 0, sizeof(player.plc));
    player.pushing = 0;
    crouch_for = NULL;
    player.slope = -1;
    player.on_object = -1;
    player.prev_x = x;
    player.prev_z = z;
    player.anim = -1;
    set_anim(ANIM_IDLE);
    pose_anim = -1;
    neck_target = -1;
    neck_scan = 0;
    neck_turn[0] = neck_turn[1] = 0;
    memset(&player_neck, 0, sizeof(player_neck));
}

// The first picture of a room, after its scripts ran (enter_room): theirs, or that of the zone he
// stands in - this one check comes even when a script holds the camera (0x800262a8)
static void first_camera(void)
{
    int cam = zone_camera();
    set_camera(cam >= 0 ? cam : cur_cam);
}

// ---------------------------------------------------------------- terminals
// AOT type 14 (FUN_8004edb0) starts a computer program (0x80036a90): data[0]
// & 3 picks it (0 the main hall's door lock service 0x80037c6c, 1 the
// fingerprint check 0x800384dc), data[2] is the room's camera that shows the
// computer (FUN_80038a60 cuts to it, 0x80038b90 back at the end). A window
// opens on it over 12 frames (FUN_800373c0: (12, 10) + 252 x 139 of the PS1's
// 320 x 240, room sound 6; closing sound 7) and the program types into it a
// character a frame with room sound 0x10 (FUN_80037510): 30 x 12 characters
// of 8 x 10 from (16, 21), "|n" colour n, "]" a new line, "[nnn" waits nnn
// frames, "^nn" goes nn back, below the 12th line it scrolls (FUN_8003781c).
// After a text it waits for a button. The door lock service: the doors'
// state, the Blue Card Key (item 0x35, used up; flag 4:0x46), then it shows
// the doors: camera 9, 60 frames, the lock (room sound 0x12), 60 frames,
// camera 2 the same, back to the screen.
// On the DS the text goes into the background picture (the PS1 draws it as
// sprites): the 8 x 8 font squeezed to 6 columns (x 0.8), on five of the
// picture's least used palette entries. The PS1's colours (CLUT 0x7b40 + n)
// are not looked up: white, green and red.
#define ITEM_BLUE_CARD_KEY 0x35
#define TERM_COLS 30
#define TERM_ROWS 12
#define TERM_OPEN 12                    // frames the window takes to open / close
#define TERM_X(c) (13 + (c) * 32 / 5)   // (16 + 8 c) * 0.8
#define TERM_Y(r) (17 + (r) * 8)        // (21 + 10 r) * 0.8
#define TERM_WIN_X 10                   // (12, 10) + 252 x 139, * 0.8
#define TERM_WIN_Y 8
#define TERM_WIN_W 201
#define TERM_WIN_H 111
#define SND_TERM_OPEN 6
#define SND_TERM_CLOSE 7
#define SND_TERM_KEY 0x10
#define SND_TERM_LOCK 0x12
enum { TS_OPEN, TS_TITLE, TS_STATE, TS_HINT, TS_CARD, TS_ANSWER, TS_CHECK, TS_DOORS, TS_DONE, TS_CLOSE,
       // the fingerprint registry (terminal_rodem_fingerprint 0x800384dc, steps 0x800cbe31)
       TR_TITLE, TR_REGISTRY, TR_ACCESS, TR_ASK, TR_INPUT, TR_WRONG, TR_REGISTER, TR_WAIT, TR_COMPLETE, TR_VALID };
// The name entry (FUN_80036b24, 8 characters): a board of 10 x 3 keys, the
// pad moving over it (FUN_80036e00). Its letters are drawn by the PS1, not
// read here: A-Z, '.', '-', then delete and end.
#define TR_NAME_MAX 8
static const char tr_keys[3][11] = { "ABCDEFGHIJ", "KLMNOPQRST", "UVWXYZ.-<>" };
enum { TC_FILL, TC_FRAME, TC_TEXT };    // palette slots; TC_TEXT + colour 0..2
static const uint16_t term_rgb[5] = { RGB15(0, 0, 13), RGB15(20, 22, 26), RGB15(28, 28, 28), RGB15(8, 30, 8),
                                      RGB15(31, 8, 6) };
static const int term_door_cams[2] = { 9, 2 };
static struct {
    uint8_t active, step, open, done, key, dirty;
    uint8_t program;                    // 0 door lock service, 1 the fingerprint registry
    uint32_t pad;                       // keys pressed since the last frame (the name entry)
    char name[TR_NAME_MAX + 1];
    int key_x, key_y, name_row, name_col;
    int prev_cam, screen_cam;
    char ch[TERM_ROWS][TERM_COLS];
    uint8_t colour[TERM_ROWS][TERM_COLS];
    int col, row, colour_now, delay, blink, wait;
    const char *text, *at;
    uint8_t pal[5];                     // palette entries of term_rgb
} term;
static uint8_t *term_fb;                // the picture with the window, only while a terminal is on
extern const u8 default_font_bin[]; // libnds' 8 x 8 console font (menu.c too)
static int8_t term_drop[128];           // the font column a glyph does without (0 = not worked out)

static void terminal_clear(void)
{
    memset(term.ch, ' ', sizeof(term.ch));
    memset(term.colour, 0, sizeof(term.colour));
    term.col = term.row = term.colour_now = 0;
    term.dirty = 1;
}

// five of the picture's least used palette entries for the window, the
// colours they had go to their nearest other entry
static void terminal_palette(void)
{
    static uint32_t used[256];
    memset(used, 0, sizeof(used));
    for (int i = 0; i < 256 * 192; i++)
        used[bg_ram[i]]++;
    uint8_t pick[256] = { 0 };
    for (int k = 0; k < 5; k++) {
        int best = 1;
        for (int c = 2; c < 256; c++)
            if (!pick[c] && (pick[best] || used[c] < used[best]))
                best = c;
        pick[best] = 1;
        term.pal[k] = (uint8_t)best;
    }
    uint8_t map[256];
    for (int c = 0; c < 256; c++) {
        map[c] = (uint8_t)c;
        if (!pick[c])
            continue;
        int r = BG_PALETTE[c] & 31, g = BG_PALETTE[c] >> 5 & 31, b = BG_PALETTE[c] >> 10 & 31, best = -1, best_d = 0;
        for (int o = 1; o < 256; o++) {
            if (pick[o])
                continue;
            int dr = r - (BG_PALETTE[o] & 31), dg = g - (BG_PALETTE[o] >> 5 & 31), db = b - (BG_PALETTE[o] >> 10 & 31);
            int dist = dr * dr + dg * dg + db * db;
            if (best < 0 || dist < best_d) {
                best = o;
                best_d = dist;
            }
        }
        map[c] = (uint8_t)(best < 0 ? 0 : best);
    }
    for (int i = 0; i < 256 * 192; i++)
        bg_ram[i] = map[bg_ram[i]];
    for (int k = 0; k < 5; k++)
        BG_PALETTE[term.pal[k]] = term_rgb[k];
}

// a glyph of the 8 x 8 font (bit i = column i, column 0 blank) in 6
// columns: without the one whose pixels its neighbours mostly have
static void terminal_glyph(int x, int y, int c, uint8_t colour)
{
    if (c < 33 || c > 126)
        return;
    const uint8_t *g = default_font_bin + c * 8;
    if (!term_drop[c]) {
        int best = 1, best_lost = 99;
        for (int k = 1; k < 8; k++) {
            int lost = 0;
            for (int j = 0; j < 8; j++)
                if ((g[j] >> k & 1) && !(k > 1 && (g[j] >> (k - 1) & 1)) && !(k < 7 && (g[j] >> (k + 1) & 1)))
                    lost++;
            if (lost < best_lost) {
                best = k;
                best_lost = lost;
            }
        }
        term_drop[c] = (int8_t)best;
    }
    for (int j = 0; j < 8; j++)
        for (int i = 1, tx = 0; i < 8; i++) {
            if (i == term_drop[c])
                continue;
            if (g[j] >> i & 1)
                term_fb[(y + j) * 256 + x + tx] = colour;
            tx++;
        }
}

// the screen camera's picture with the window and the text, to the BG
static void terminal_draw(void)
{
    if (!term_fb && !(term_fb = asset_alloc(BG_BYTES)))
        return;
    memcpy(term_fb, bg_ram, 256 * 192);
    // opens from the top left, shrinks toward the bottom right (FUN_800373c0)
    int w = TERM_WIN_W * term.open / TERM_OPEN, h = TERM_WIN_H * term.open / TERM_OPEN;
    int x0 = term.step == TS_CLOSE ? TERM_WIN_X + TERM_WIN_W - w : TERM_WIN_X;
    int y0 = term.step == TS_CLOSE ? TERM_WIN_Y + TERM_WIN_H - h : TERM_WIN_Y;
    for (int y = y0; y < y0 + h; y++)
        for (int x = x0; x < x0 + w; x++)
            term_fb[y * 256 + x] =
                term.pal[(y == y0 || y == y0 + h - 1 || x == x0 || x == x0 + w - 1) ? TC_FRAME : TC_FILL];
    if (term.open == TERM_OPEN && term.step != TS_CLOSE) {
        for (int r = 0; r < TERM_ROWS; r++)
            for (int c = 0; c < TERM_COLS; c++)
                terminal_glyph(TERM_X(c), TERM_Y(r), term.ch[r][c], term.pal[TC_TEXT + term.colour[r][c]]);
        if (term.step == TR_INPUT) // the name so far and the board, the key under the cursor green
            for (int r = 0; r < 3; r++)
                for (int c = 0; c < 10; c++) {
                    int on = r == term.key_y && c == term.key_x;
                    terminal_glyph(TERM_X(5 + 2 * c), TERM_Y(TERM_ROWS - 3 + r), tr_keys[r][c],
                                   term.pal[TC_TEXT + (on ? 1 : 0)]);
                    if (on && (term.blink & 0x10))
                        for (int j = 7; j < 8; j++)
                            memset(term_fb + (TERM_Y(TERM_ROWS - 3 + r) + j) * 256 + TERM_X(5 + 2 * c),
                                   term.pal[TC_TEXT + 1], 6);
                }
        if (term.text && !term.done && (term.blink & 0x10) && term.row < TERM_ROWS && term.col < TERM_COLS)
            for (int j = 6; j < 8; j++) // the cursor
                memset(term_fb + (TERM_Y(term.row) + j) * 256 + TERM_X(term.col), term.pal[TC_TEXT + term.colour_now], 6);
    }
    DC_FlushRange(term_fb, 256 * 192);
    dmaCopy(term_fb, BG_GFX, 256 * 192);
}

static int term_quiet;                  // terminal_print: no key sounds

// types s, a character a frame (FUN_80037510); 1 when all of it is there
static int terminal_type(const char *s)
{
    if (term.text != s) {
        term.text = term.at = s;
        term.done = term.key = 0;
        term.delay = 1;
    }
    if (term.done)
        return 1;
    if (--term.delay > 0)
        return 0;
    term.delay = 1;
    for (;;) {
        char c = *term.at++;
        int shown = 0;
        if (!c) {
            term.at--;
            term.done = 1;
            return 1;
        }
        if (c == '[') { // waits nnn frames
            term.delay = (term.at[0] - '0') * 100 + (term.at[1] - '0') * 10 + (term.at[2] - '0');
            term.at += 3;
            return 0;
        }
        if (c == ']') {
            term.col = 0;
            term.row++;
        } else if (c == '|') {
            term.colour_now = (*term.at++ - '0') % 3;
        } else if (c == '^') {
            term.col -= (term.at[0] - '0') * 10 + (term.at[1] - '0');
            term.at += 2;
            if (term.col < 0)
                term.col = 0;
        } else {
            term.ch[term.row][term.col] = c;
            term.colour[term.row][term.col] = (uint8_t)term.colour_now;
            term.col++;
            shown = 1;
        }
        if (term.col >= TERM_COLS) {
            term.col = 0;
            term.row++;
        }
        if (term.row >= TERM_ROWS) { // scrolls a line up
            memmove(term.ch[0], term.ch[1], sizeof(term.ch[0]) * (TERM_ROWS - 1));
            memmove(term.colour[0], term.colour[1], sizeof(term.colour[0]) * (TERM_ROWS - 1));
            memset(term.ch[TERM_ROWS - 1], ' ', TERM_COLS);
            memset(term.colour[TERM_ROWS - 1], 0, TERM_COLS);
            term.row = TERM_ROWS - 1;
        }
        term.dirty = 1;
        if (shown) {
            if (!term_quiet)
                room_sound(SND_TERM_KEY);
            return 0;
        }
    }
}

// all of s at once (FUN_80037510 with mode 0)
static void terminal_print(const char *s)
{
    term_quiet = 1;
    while (!terminal_type(s))
        term.delay = 1;
    term_quiet = 0;
    term.text = NULL;
}

// a text, then a button
static int terminal_text(const char *s)
{
    return terminal_type(s) && term.key;
}

static void terminal_go(int step)
{
    term.step = (uint8_t)step;
    term.text = NULL;
    term.done = term.key = 0;
    term.wait = 0;
}

static void terminal_screen(void)
{
    set_camera(term.screen_cam);
    terminal_palette();
    term.dirty = 1;
}

static void terminal_start(const Aot *a)
{
    int program = a->data[0] & 3;
    if (program > 1 || a->data[2] >= room.header->num_cameras) {
        game_show_message("The computer does not respond.");
        return;
    }
    memset(&term, 0, sizeof(term));
    term.active = 1;
    term.program = (uint8_t)program;
    term.prev_cam = cur_cam;
    term.screen_cam = a->data[2];
    terminal_clear();
    terminal_screen();
    room_sound(SND_TERM_OPEN);
    terminal_go(TS_OPEN);
}

int game_busy(void) { return term.active; }

// one PS1 frame of the door lock service (terminal_door_lock_service)
static void terminal_tick(void)
{
    term.blink++;
    switch (term.step) {
    case TS_OPEN:
        term.dirty = 1;
        if (++term.open < TERM_OPEN)
            break;
        if (term.program == 0) {
            terminal_go(TS_TITLE);
        } else if (flag_get(1, 0x16)) { // the name was given: now the finger (step 0)
            terminal_print("Register your fingerprint.]");
            terminal_go(TR_WAIT);
        } else {
            terminal_go(TR_TITLE);
        }
        break;
    case TR_TITLE:
        if (terminal_type("UMBRELLA \"RODEM\" SYSTEM]                      Ver 5.0]"))
            terminal_go(TR_REGISTRY);
        break;
    case TR_REGISTRY:
        if (terminal_text("Culture Experiment Room Staff Registry.]]"))
            terminal_go(TR_ACCESS);
        break;
    case TR_ACCESS:
        if (terminal_type("Accessing[020.[020.[020.[020.[020.]]"))
            terminal_go(TR_ASK);
        break;
    case TR_ASK:
        if (terminal_text("Enter your user name.]>")) {
            terminal_go(TR_INPUT);
            term.name[0] = 0;
            term.name_row = term.row;
            term.name_col = term.col;
            term.key_x = term.key_y = 0;
            term.pad = 0;
        }
        break;
    case TR_INPUT: { // pad: the board; A a key, B deletes, START ends
        uint32_t p = term.pad;
        term.pad = 0;
        int moved = 0, len = (int)strlen(term.name);
        if (p & KEY_UP)
            term.key_y = (term.key_y + 2) % 3, moved = 1;
        if (p & KEY_DOWN)
            term.key_y = (term.key_y + 1) % 3, moved = 1;
        if (p & KEY_LEFT)
            term.key_x = (term.key_x + 9) % 10, moved = 1;
        if (p & KEY_RIGHT)
            term.key_x = (term.key_x + 1) % 10, moved = 1;
        if (moved)
            room_sound(SND_TERM_KEY);
        char k = (p & KEY_A) ? tr_keys[term.key_y][term.key_x] : (p & KEY_B) ? '<' : (p & KEY_START) ? '>' : 0;
        if (k == '<' && len > 0) {
            term.name[--len] = 0;
            term.ch[term.name_row][term.name_col + len] = ' ';
        } else if (k && k != '<' && k != '>' && len < TR_NAME_MAX && term.name_col + len < TERM_COLS) {
            term.ch[term.name_row][term.name_col + len] = k;
            term.colour[term.name_row][term.name_col + len] = 0;
            term.name[len++] = k;
            term.name[len] = 0;
            room_sound(SND_TERM_KEY);
        }
        term.dirty = 1;
        if (k == '>') {
            term.row = term.name_row;
            term.col = term.name_col + len;
            terminal_print("]");
            terminal_go(strcmp(term.name, "GUEST") ? TR_WRONG : TR_REGISTER);
        }
        break;
    }
    case TR_WRONG:
        if (terminal_text("|1This name is not in the]researcher data base.|0]"))
            terminal_go(TR_ASK);
        break;
    case TR_REGISTER: // 0x8003885c: the name is known (flag 1:0x16), the room's flag 4:0x5b
        if (terminal_text("Register your fingerprint.")) {
            flag_set(1, 0x16, 1);
            flag_set(4, 0x5B, 1);
            terminal_go(TS_CLOSE);
        }
        break;
    case TR_WAIT:
        if (terminal_type("Please wait[025.[025.[025.[025.[025.]"))
            terminal_go(TR_COMPLETE);
        break;
    case TR_COMPLETE:
        if (terminal_text("Registration complete.]]"))
            terminal_go(TR_VALID);
        break;
    case TR_VALID:
        if (terminal_text("Guest registration is valid]for 24 hours.]")) {
            flag_set(1, 0x16, 0);
            terminal_go(TS_CLOSE);
        }
        break;
    case TS_TITLE:
        if (terminal_text("DOOR LOCK SERVICE]------------------------------"))
            terminal_go(TS_STATE);
        break;
    case TS_STATE:
        if (flag_get(4, 0x46)) {
            if (terminal_text("Hall side doors:      |2RELEASED|0]"))
                terminal_go(TS_CLOSE);
        } else if (terminal_text("Hall side doors:      |2LOCKED|0]")) {
            terminal_go(TS_HINT);
        }
        break;
    case TS_HINT:
        if (terminal_text("]The doors can be unlocked]by a |2CARD KEY|0.]"))
            terminal_go(flag_get(4, 0x46) ? TS_CLOSE : TS_CARD);
        break;
    case TS_CARD: // the PS1 asks on the status screen (FUN_8002f2bc)
        if (inventory_has(ITEM_BLUE_CARD_KEY))
            game_show_message("Will you use the Blue Card Key?\v");
        else
            flag_set(11, 0x1F, 1);
        terminal_go(TS_ANSWER);
        break;
    case TS_ANSWER:
        if (!inventory_has(ITEM_BLUE_CARD_KEY) || flag_get(11, 0x1F)) { // none, or no
            terminal_type("]");
            terminal_go(TS_CLOSE);
            break;
        }
        flag_set(4, 0x46, 1);
        inventory_remove(ITEM_BLUE_CARD_KEY);
        terminal_go(TS_CHECK);
        break;
    case TS_CHECK:
        if (terminal_type("]Checking up ID CARD[025.[025.[025.[025."))
            terminal_go(TS_DOORS);
        break;
    case TS_DOORS: { // 60 frames each: a door, its lock, again
        int shot = term.wait / 120, t = term.wait % 120;
        if (shot < 2 && t == 0)
            set_camera(term_door_cams[shot]);
        if (shot < 2 && t == 60)
            room_sound(SND_TERM_LOCK);
        if (++term.wait >= 240) {
            terminal_screen();
            terminal_go(TS_DONE);
        }
        break;
    }
    case TS_DONE:
        if (terminal_text("]OK!]Hall side doors lock released."))
            terminal_go(TS_CLOSE);
        break;
    case TS_CLOSE:
        if (term.open == TERM_OPEN && !term.wait)
            room_sound(SND_TERM_CLOSE);
        term.wait = 1;
        term.dirty = 1;
        if (term.open-- <= 1) { // closed: back to where Leon is
            term.open = 0;
            term.active = 0;
            asset_free(term_fb);
            term_fb = NULL;
            set_camera(term.prev_cam);
            return;
        }
        break;
    }
    if ((term.dirty || term.text) && term.step != TS_DOORS && cur_cam == term.screen_cam) {
        terminal_draw();
        term.dirty = 0;
    }
}

// ---------------------------------------------------------------- script hooks
void game_show_message(const char *text)
{
    message_text = text;
    menu_message(text);
    // The power panel of 213: messages 1-5 are about its switches (objects 3-7), which stand
    // in camera 6 at 85 + 21.3 k, 143.
    if (cur_stage == 2 && cur_room == 0x13 && cur_cam == 6)
        for (int k = 0; k < 5; k++)
            if (text == room_message(&room, 1 + k))
                menu_message_lever(85 + k * 64 / 3, 143);
}

int game_message_open(void) { return menu_message_open(); }

void game_cut_change(int cam)
{
    if (cam < 0 || cam >= room.header->num_cameras || cam == cur_cam)
        return;
    if (entering) {
        script_camera_changed(cur_cam, cam);
        cur_cam = cam;
    } else {
        set_camera(cam);
    }
}

void game_set_player_pos(int32_t x, int32_t y, int32_t z)
{
    player.x = x;
    player.y = y;
    player.z = z;
    player.slope = -1;
}

void game_set_player_dir(int16_t dir_re2) { player.dir = dir_re2 * 8; }

void game_voice_volume(int v) { voice_volume(v); }
void game_music_scale(int percent) { music_scale(percent); }

void game_voice(int kind, int n)
{
    voice_play(kind == 0 ? cur_stage : 0, n); // kind 1: the common table (VOICE00)
}

int game_cut_shown(void) { return cur_cam; }
int game_voice_playing(void) { return voice_playing(); }

// The facing as a script set it: the PS1 keeps all 16 bits, and room 704 turns him `while it is
// at most 0x1000`. Gone as soon as something else turns him.
static int16_t script_dir;

int game_player_member(int member, int *value)
{
    switch (member) {
    case 0x00: *value = player.flags | 1; return 1;
    case 0x01: *value = player.flags_hi; return 1;
    case 0x0B: *value = player.x; return 1;
    case 0x0C: *value = player.y; return 1;
    case 0x0D: *value = player.z; return 1;
    case 0x0F:
        *value = (player.dir / 8) & 0xFFF;
        if ((script_dir & 0xFFF) == *value)
            *value = script_dir;
        return 1;
    case 0x09: *value = player.zone; return 1;
    case 0x02: // routine 0: 1 control, 2 hurt, 3 dead, 4 the script's, 5 an enemy has him
        *value = player.state == ST_HURT ? 2 : player.state == ST_DEAD ? 3 : player.state == ST_SCRIPT ? 4
               : player.state == ST_GRABBED ? 5 : 1;
        return 1;
    case 0x03: { // routine 1: the state (docs/player-control.md 3)
        static const uint8_t state[] = { [ST_IDLE] = 0, [ST_WALK] = 1, [ST_RUN] = 2, [ST_BACK] = 3, [ST_TURN] = 4,
                                         [ST_AIM] = 5, [ST_FIRE] = 5, [ST_RELOAD] = 5, [ST_PICKUP] = 6,
                                         [ST_PUSH] = 10, [ST_DEAD] = 0 };
        *value = state[player.state];
        return 1;
    }
    case 0x04: *value = player.state == ST_FIRE ? 2 : 0; return 1; // routine 2: the weapon's phase
    case 0x06: *value = player.type; return 1;
    case 0x07: // the weapon in hand and the status bits
        *value = player.status | (inventory_equipped >= 0 ? inventory[inventory_equipped].item : 0);
        return 1;
    case 0x11: *value = player_floor(); return 1;
    case 0x17: case 0x18: case 0x19: case 0x1A: *value = player.member[member - 0x17]; return 1;
    }
    return 0;
}

void game_player_member_set(int member, int value)
{
    switch (member) {
    case 0x0B: player.x = (int16_t)value; break;
    case 0x0C: player.y = (int16_t)value; break;
    case 0x0D: player.z = (int16_t)value; break;
    case 0x0F:
        script_dir = (int16_t)value;
        player.dir = (script_dir * 8) & 32767;
        break;
    // the weapon itself stays (weapon_chg is for that). The floor (0x11) follows from y, which
    // the scripts set with it
    case 0x07: player.status = value & 0xF000; break;
    case 0x00: player.flags = (uint16_t)value; break;
    case 0x01: player.flags_hi = (uint16_t)value; break;
    case 0x2B: player.lock = value & 0x80; break;
    case 0x17: case 0x18: case 0x19: case 0x1A: player.member[member - 0x17] = (int16_t)value; break;
    }
}

// Leon as plc.c moves him: the room's set (mode 0), his own (mode 1, obj+0x108 from the PLD:
// move 6 is how he kneels down, 1 steps back) and his weapon set (mode 2, obj+0x180 from the
// PLW: walking = move 0, standing = move 2: 0x800116bc / 0x800116c8)
static PlcBody player_body(void)
{
    PlcBody b = { .x = player.x, .z = player.z, .dir = player.dir, .set = player.set,
                  .anim = player.anim, .key = player.key, .room_set = rbj.data ? &rbj : NULL,
                  .own_set = &leon, .own_first = 0, .own_first2 = PLW_FIRST, .own_first3 = 0,
                  .walk_anim = PLW_FIRST + 0,
                  .idle_anim = PLW_FIRST + 2, .table = 16 };
    return b;
}

static void player_body_back(const PlcBody *b)
{
    player.x = b->x;
    player.z = b->z;
    player.dir = b->dir;
    player.set = b->set;
    player.anim = b->anim;
    player.key = b->key;
}

int game_plc(int work_type, int index, const uint8_t *ins)
{
    if (work_type == 3 || work_type == 2) // 2: the partner (Ada, Sherry)
        return enemy_plc(work_type == 2 ? PARTNER_SLOT : index, ins);
    if (work_type != 1 || player.state >= ST_GRABBED)
        return 0;
    PlcBody b = player_body();
    plc_command(&player.plc, &b, ins);
    player_body_back(&b);
    if (player.plc.active) {
        player.state = ST_SCRIPT;
    } else if (player.state == ST_SCRIPT) {
        player.state = ST_IDLE; // plc_ret
        set_anim(ANIM_IDLE);
    }
    return 1;
}

static void leon_sound(const void *bank, int sound);
static void leon_step(const void *bank, int sound);
// one game tick of a scripted Leon
static void script_move_tick(void)
{
    PlcBody b = player_body();
    plc_tick(&player.plc, &b);
    player_body_back(&b);
    if (b.footstep)
        leon_step(room_bank, floor_sound());
    update_height();
    check_camera_switch();
}

static void pick_enemy_bank(void);
void game_spawn_enemy(int slot, int type, int flags, int voice, int x, int y, int z, int dir_re2)
{
    enemy_spawn(slot, type, flags, voice, x, y, z, dir_re2);
    pick_enemy_bank(); // loads only when the room's set changes
}

void game_enemy_motion(int slot, int motion, int ctr) { enemy_set_motion(slot, motion, ctr); }
void game_enemy_skin(int slot, int model) { enemy_set_skin(slot, model); }
// cut_be_set (scd_op_61): from the first zone of camera cam, the n-th zone
// on gets byte 0 = on (room 206 turns off the cut to its fireplace's close-up
// after the painting burned; 21 zones in 11 rooms start off)
void game_cut_be_set(int cam, int n, int on)
{
    RoomSwitch *sw = (RoomSwitch *)room.switches;
    for (int i = 0; i < room.header->num_switches; i++)
        if (cut_replace(sw[i].cam0) == cam) { // cut_replace changes the table itself on the PS1
            if (i + n < room.header->num_switches)
                sw[i + n].role = (uint8_t)(on ? sw[i + n].role | SWITCH_ON : sw[i + n].role & ~SWITCH_ON);
            return;
        }
}

void game_enemy_shadow(int slot, int r, int g, int b, int w, int h, int ox, int oz)
{
    enemy_set_shadow(slot, r, g, b, w, h, ox, oz);
}

// A sound at a place in the room as the shown camera hears it (FUN_800581c8):
// the side away from it gets quieter with the angle to the camera's view (the
// table 0x800a0010, down to 18 at the side), both with the distance (steps of
// 250, the table 0x800a0090), and a wall in between (box flags 0x8400, from
// the camera to 1500 above the place) leaves 65 %. The PS1 gives the two
// volumes to the voice; the DS has one and a pan, that halves a middle sound.
// A weapon's gets 10 more (0x80057ecc). clear: no wall dulls it.
static int line_blocked(int32_t x0, int32_t y0, int32_t z0, int32_t x1, int32_t y1, int32_t z1, uint16_t any);
static void sound_at(const void *bank, int sound, int clear, int32_t x, int32_t y, int32_t z)
{
    if (cur_cam < 0 || !room.data) {
        sound_play(bank, sound, 127, 64);
        return;
    }
    const RoomCamera *c = &room.cameras[cur_cam];
    float dx = (float)(x - c->from[0]), dy = (float)(y - c->from[1]), dz = (float)(z - c->from[2]);
    float vx = (float)(c->to[0] - c->from[0]), vz = (float)(c->to[2] - c->from[2]);
    int steps = (int)(sqrtf(dx * dx + dy * dy + dz * dz) / 250.0f);
    if (steps > 127)
        steps = 127;
    float across = dx * vz - dz * vx, along = dx * vx + dz * vz; // > 0: on the right
    int i = (int)(atan2f(fabsf(across), fabsf(along)) * (128.0f / 1.5707964f)), far = 127;
    if (across != 0.0f)
        far = i >= 128 ? 0 : i >= 26 ? 145 - i : 127 - (i * i + 49) / 98;
    int less = steps <= 8 ? 2 * steps : steps < 27 ? 8 + steps : steps < 39 ? 35 + (steps - 27) / 2 : 41 + (steps - 39) / 3;
    int near = 127 - less;
    if (less < far)
        far -= less;
    if (!clear && line_blocked(c->from[0], c->from[1], c->from[2], x, y - 1500, z, 0x8400)) {
        near = near * 65 / 100;
        far = far * 65 / 100;
    }
    if (bank == weapon_bank || bank == partner_bank) {
        near = near < 117 ? near + 10 : 127;
        far = far < 117 ? far + 10 : 127;
    }
    int right = across > 0.0f ? near : far, left = across > 0.0f ? far : near;
    sound_play(bank, sound, (left + right) / 2, left + right ? 128 * right / (left + right) : 64);
}

void game_enemy_sound(int sound, int32_t x, int32_t z)
{
    sound_at(enemy_bank, sound, 0, x, player.y, z);
}

static void leon_sound(const void *bank, int sound) // at Leon
{
    sound_at(bank, sound, 0, player.x, player.y, player.z);
}

static void leon_step(const void *bank, int sound) // every other one by chance a semitone higher (0x80057d94)
{
    leon_sound(bank, SOUND_ECHO | (rand() & 1 ? sound | SOUND_HIGHER : sound));
}

void game_player_voice(int sound)
{
    leon_sound(voice_bank, sound);
}

void game_player_thud(void) // the floor's sound of a fall (its first is a step, then a running one)
{
    leon_sound(room_bank, SOUND_ECHO | (floor_sound() + 2));
}

// FUN_8003cf38: bites under 41 count 1.5 times; at the first drop below 0 by
// at most 14 Leon is left with 0 HP and tears free instead of dying.
int game_player_damage(int damage)
{
    if (damage < 41)
        damage += damage >> 1;
    player.hp -= damage;
    if (player.hp >= 0)
        return 0;
    if (player.hp < -14 || player.saved_once)
        return 2;
    player.hp = 0;
    player.saved_once = 1;
    return 1;
}

// ... with the second argument 1: the hit leaves him 0 HP at least (1: it was enough to)
int game_player_damage_spare(int damage)
{
    if (damage < 41)
        damage += damage >> 1;
    player.hp -= damage;
    if (player.hp >= 0)
        return 0;
    player.hp = 0;
    player.saved_once = 1;
    return 1;
}

void game_player_grabbed(int on)
{
    if (on) {
        player.state = ST_GRABBED;
        player.slope = -1;
    } else {
        player.state = ST_IDLE;
        set_anim(ANIM_IDLE);
    }
}

void game_player_pose(const Model *set, int anim, int key, int32_t x, int32_t z, int16_t dir)
{
    if (player.hp < 0)
        player.state = ST_DEAD;
    player.set = set;
    player.anim = anim;
    player.key = key;
    player.x = x;
    player.z = z;
    player.dir = dir;
    check_camera_switch();
}

// Hit by an enemy without being held (player routine 2, FUN_8003c3b0): the
// PLD hurt animation, 3 from the front (pushed back 200 per tick while the
// animation eases in, 3 ticks), 4 from behind (pushed forward), 5 a light hit
// (0x8003c408 / 0x8003c528). Voice 1 / 2 / 0.
#define PLD_DIE 2
#define PLD_HURT_FRONT 3
#define PLD_HURT_BACK 4
#define PLD_HURT_LIGHT 5
#define PLD_CROUCH 6
void game_player_face(int16_t dir)
{
    if (player.state < ST_SCRIPT)
        player.dir = dir;
}

void game_player_hurt(int kind)
{
    if (player.state >= ST_SCRIPT)
        return;
    static const uint8_t anims[4] = { PLD_HURT_LIGHT, PLD_HURT_FRONT, PLD_HURT_BACK, PLD_HURT_LIGHT };
    static const int16_t push[4] = { 0, -200, 200, 0 };
    player.state = ST_HURT;
    player.slope = -1;
    player.aim_raised = 0;
    player.hurt_angled = 0;
    player.set = &leon;
    player.anim = anims[kind];
    player.key = 0;
    player.hurt_push = push[kind];
    player.hurt_ticks = 3;
    player.down = 0;
    game_player_voice(kind == 2 ? 2 : kind ? 1 : 0); // light: 0, from behind 1 (0x8003c48c)
}

// Held by an enemy that shows his own hurt moves 3 / 4 (0x33's throws, enemies/birkin_b.c)
int game_player_hurt_pose(int back, int key, int32_t x, int32_t z, int16_t dir)
{
    int anim = back ? PLD_HURT_BACK : PLD_HURT_FRONT, count = leon.anims[anim].count;
    game_player_pose(&leon, anim, key < count ? key : count - 1, x, z, dir);
    return count;
}

int game_player_hp(void) { return player.hp; }
void game_player_hp_least(int hp) { if (player.hp < hp) player.hp = hp; }

// Knocked down (player routine 2, 0x8009c428 sub 4 / 5) with the enemy's moves for Leon: kind 0
// thrown back (0x8003c694: moves 2 and 3; only a wall behind him brings him down: 0, then he
// lies), 1 on his face (0x8003c9d0: 5), 2 the same from key 5 at 150 a frame (0x10502). He lies
// (4 backwards) 30 frames, longer when he is weak, each key pressed takes some off; then 1 and
// the crouch backwards.
enum { DOWN_BACK = 1, DOWN_STAGGER, DOWN_WALL, DOWN_FACE, DOWN_LIE, DOWN_RISE, DOWN_CROUCH,
       DOWN_SWAT, DOWN_FLUNG, DOWN_SLID, DOWN_STRUCK, DOWN_STILL, // game_player_swatted
       DOWN_TOSS, DOWN_TOSS_LAND, DOWN_TOSS_WALL, DOWN_TOSS_SIT, DOWN_TOSS_FALL, DOWN_TOSS_UP,
       DOWN_TOSS_CROUCH, // game_player_tossed
       DOWN_FLING, DOWN_FLING_LAND, DOWN_FLING_FACE, DOWN_FLING_UP, // game_player_flung
       DOWN_STRUCK_ROOT }; // game_player_struck
#define SND_DOWN_WALL 0x29      // 0x02290001
#define SND_DOWN_STAGGER 0x2A   // 0x022a0001

static void down_anim(int step, int anim)
{
    player.down = (uint8_t)step;
    player.anim = player.down_first + anim;
    player.key = 0;
}

void game_player_down(const Model *set, int first, int kind)
{
    if (player.state >= ST_SCRIPT)
        return;
    game_player_hurt(kind ? 2 : 1);
    if (first + 5 >= set->header->num_anims)
        return;
    player.set = set;
    player.down_first = (int16_t)first;
    down_anim(kind ? DOWN_FACE : DOWN_BACK, kind ? 5 : 2);
    if (kind == 2)
        player.key = 5;
    player.down_speed = kind == 2 ? 150 : kind ? 400 : -800;
    player.hurt_ticks = kind ? 3 : 4; // the move eases in
}

// enemy_blocks_player, unless a scene lets him walk through them
static int stopped_by_enemy(int32_t from_x, int32_t from_z, int32_t x, int32_t z)
{
    return !(player.flags & (CHAR_NO_BODY | CHAR_STAYS)) && enemy_blocks_player(from_x, from_z, x, z);
}

// Pushed (FUN_800328d4): only the walls stop him
void game_player_shove(int32_t dx, int32_t dz)
{
    if (player.flags & (CHAR_NO_BODY | CHAR_STAYS))
        return;
    if (!blocked(player.x, player.z, player.x + dx, player.z))
        player.x += dx;
    if (!blocked(player.x, player.z, player.x, player.z + dz))
        player.z += dz;
    update_height();
    check_camera_switch();
}

// Struck by a tentacle of the last Birkin (his routine 5, overlay 0x37 0x801056e8), with its
// moves for him: kind 0 from behind (3) and 1 from the front (4) he staggers toward (x, z); 2 far
// from it he flies back facing dir, until a wall (2, then 0); 3 swept off his feet toward
// (x, z) (4 from key 7), 4 once more on the way (5). After 2 to 4 he gets up from the floor.
void game_player_swatted(const Model *set, int first, int kind, int32_t x, int32_t z, int16_t dir)
{
    static const uint8_t steps[5] = { DOWN_SWAT, DOWN_SWAT, DOWN_FLUNG, DOWN_STRUCK, DOWN_STRUCK };
    static const uint8_t anims[5] = { 3, 4, 2, 4, 5 }, keys[5] = { 0, 0, 6, 7, 0 };
    if (player.state >= ST_SCRIPT || kind < 0 || kind > 4)
        return;
    game_player_hurt(kind == 1 || kind == 3 ? 2 : 1); // the voice
    if (first + 5 >= set->header->num_anims)
        return;
    player.set = set;
    player.down_first = (int16_t)first;
    down_anim(steps[kind], anims[kind]);
    player.key = keys[kind];
    player.hurt_ticks = 0;
    player.down_time = 0;
    player.down_speed = kind < 2 ? 800 : 600;
    player.hurt_angle = (int16_t)((int)(atan2f((float)-(z - player.z), (float)(x - player.x)) * 32768.0f / 6.2831853f) & 32767);
    if (kind == 2)
        player.dir = dir;
}

// ... its steps; 1: still in one of them
static int swat_tick(void)
{
    int done = player.key + 1 >= player.set->anims[player.anim].count;
    switch (player.down) {
    case DOWN_SWAT:
    case DOWN_STRUCK:
        if (player.down_speed) {
            int16_t d = player.dir;
            player.dir = player.hurt_angle;
            move_forward(player.down_speed);
            player.dir = d;
            player.down_speed >>= 1;
            check_camera_switch();
        }
        if (player.anim == player.down_first + 5 && (player.key == 3 || player.key == 11))
            game_player_thud();
        if (!done) {
            player.key++;
        } else if (player.down == DOWN_SWAT) {
            player.down = 0;
            player.state = ST_IDLE;
            set_anim(ANIM_IDLE);
        } else {
            down_anim(DOWN_STILL, 3);
            player.down_time = 15;
        }
        return 1;
    case DOWN_FLUNG: { // 800 a frame until the wall
        int32_t x = player.x, z = player.z;
        move_forward(-800);
        if (!blocked(player.x, player.z, player.x - 100, player.z) &&
            !stopped_by_enemy(player.x, player.z, player.x - 100, player.z))
            player.x -= 100;
        check_camera_switch();
        int32_t mz = (800 * sinLerp(player.dir)) >> 12;
        int stopped = abs(player.z - z - mz) > 2 || player.x == x;
        if (!done)
            player.key++;
        if ((++player.down_time > 5 && stopped) || player.down_time > 60) {
            down_anim(DOWN_SLID, 0);
            game_player_voice(2);
            leon_sound(room_bank, SND_DOWN_WALL);
        }
        return 1;
    }
    case DOWN_SLID:
        if (!done)
            player.key++;
        else
            down_anim(DOWN_RISE, 1);
        return 1;
    case DOWN_STILL:
        if (!done)
            player.key++;
        if (--player.down_time < 0)
            down_anim(DOWN_RISE, 1);
        return 1;
    }
    return 0;
}

// Thrown by the second tyrant (his routine 5, overlay 0x2b FUN_80101300), always the way the
// tyrant faces, whom he looks at meanwhile. From the front (0x80104000): moves 3 and 4, on his
// feet again; against a wall 1 and 2 and the crouch backwards. From behind (0x8010442c): on his
// face (6), then 2 and the crouch. Nothing else hits him in it.
static void player_turn(int16_t to, int rate) // RE2 units
{
    int diff = ((to - player.dir + 16384) & 32767) - 16384, step = rate * 8;
    player.dir = (int16_t)((player.dir + (diff > step ? step : diff < -step ? -step : diff)) & 32767);
}

void game_player_tossed(const Model *set, int first, int slot)
{
    int dir;
    if (player.state >= ST_SCRIPT || !enemy_member_get(slot, 0x0F, &dir))
        return;
    dir = (dir * 8) & 32767;
    int behind = ((player.dir - dir + 8192) & 32767) < 16384;
    game_player_hurt(behind ? 2 : 1); // the voice
    if (first + 6 >= set->header->num_anims)
        return;
    player_turn((int16_t)(behind ? dir : (dir + 16384) & 32767), 0x200);
    player.set = set;
    player.down_first = (int16_t)first;
    player.down_by = (int8_t)slot;
    player.hurt_ticks = 0;
    down_anim(behind ? DOWN_TOSS_FALL : DOWN_TOSS, behind ? 6 : 3);
    player.down_time = behind ? 10 : 5;
    player.down_speed = behind ? 300 : 700;
}

static int toss_move(int16_t dir) // 1: a wall stopped him
{
    int32_t x = player.x, z = player.z, v = player.down_speed;
    int16_t d = player.dir;
    if (v <= 0)
        return 0;
    player.dir = dir;
    move_forward(v);
    player.dir = d;
    check_camera_switch();
    return abs(player.x - x) + 2 < abs((v * cosLerp(dir)) >> 12) || abs(player.z - z) + 2 < abs((v * sinLerp(dir)) >> 12);
}

static int toss_keys(int n) // 1 past the last key, which stays
{
    int last = player.set->anims[player.anim].count - 1;
    player.key += n;
    if (player.key <= last)
        return 0;
    player.key = last;
    return 1;
}

static int toss_tick(void)
{
    if (player.down < DOWN_TOSS)
        return 0;
    int v = 0, ex = player.x, ez = player.z;
    enemy_member_get(player.down_by, 0x0F, &v);
    enemy_member_get(player.down_by, 0x0B, &ex);
    enemy_member_get(player.down_by, 0x0D, &ez);
    int16_t dir = (int16_t)((v * 8) & 32767);
    switch (player.down) {
    case DOWN_TOSS: { // 700 a frame, 100 less each
        int wall = toss_move(dir);
        player_turn((int16_t)((int)(atan2f((float)-(ez - player.z), (float)(ex - player.x)) * 32768.0f / 6.2831853f) & 32767), 0x20);
        toss_keys(2);
        player.down_speed -= 100;
        if (wall) {
            down_anim(DOWN_TOSS_WALL, 1);
            game_player_voice(2);
            leon_sound(room_bank, SND_DOWN_WALL);
        } else if (--player.down_time <= 0) {
            down_anim(DOWN_TOSS_LAND, 4);
            player.down_time = 0;
            leon_sound(room_bank, SND_DOWN_STAGGER);
        }
        break;
    }
    case DOWN_TOSS_LAND: {
        toss_move(dir);
        player.down_speed = player.down_speed > 10 ? player.down_speed - 10 : 0;
        int end = toss_keys(2), t = player.down_time++;
        if (t >= 5 && t < 13) // his feet scrape: 0x4550448
            roomfx_spawn(4, 0x55, player.x, player.y - 100, player.z, 0x448 / 64, 0);
        if (end) {
            player.down = 0;
            player.state = ST_IDLE;
            set_anim(ANIM_IDLE);
        }
        break;
    }
    case DOWN_TOSS_WALL:
        if (toss_keys(2)) {
            down_anim(DOWN_TOSS_SIT, 5); // backwards, but its counter ends at once
            player.key = player.set->anims[player.anim].count - 1;
        }
        break;
    case DOWN_TOSS_SIT:
        down_anim(DOWN_TOSS_UP, 2);
        player.down_time = 1;
        break;
    case DOWN_TOSS_FALL: { // 300 a frame, 15 less for 10 frames, then 25
        toss_move(dir);
        player_turn(dir, 0x20);
        player.down_speed -= --player.down_time > 0 ? 15 : 25;
        if (player.down_speed < 0)
            player.down_speed = 0;
        if (toss_keys(1)) {
            down_anim(DOWN_TOSS_UP, 2);
            player.down_time = 2;
        }
        break;
    }
    case DOWN_TOSS_UP: // from the wall a key a frame, else two
        if (toss_keys(player.down_time)) {
            player.set = &leon;
            player.anim = PLD_CROUCH;
            player.key = leon.anims[PLD_CROUCH].count - 1;
            player.down = DOWN_TOSS_CROUCH;
        }
        break;
    case DOWN_TOSS_CROUCH:
        player.key -= 2;
        if (player.key <= 0) {
            player.key = 0;
            player.down = 0;
            player.state = ST_IDLE;
            set_anim(ANIM_IDLE);
        }
        break;
    }
    return 1;
}

static void down_lie(void)
{
    player.down_time = player.hp < 150 ? 60 : 30;
    if (player.hp < 70)
        player.down_time += 50;
    if (player.hp < 30)
        player.down_time += 50;
    if (player.hp == 0)
        player.down_time += 100;
    down_anim(DOWN_LIE, 4);
    player.key = player.set->anims[player.anim].count - 1;
}

// Thrown by the alligator (0x80102f30 / 0x801030ac) or Mr. X (0x8010432c / 0x801044a8), player
// routine 5: from the front he slides back and rights himself, from behind he goes down on his
// face and gets up. He is turned once toward face by up to turn. No set: the room's moves
void game_player_flung(const Model *set, const PlayerFling *f, int behind, int16_t face, int turn)
{
    if (player.state >= ST_SCRIPT)
        return;
    game_player_hurt(behind ? 2 : 1); // the voice
    if (!set && rbj.data)
        set = &rbj;
    if (!set || f->slide >= set->header->num_anims || f->land >= set->header->num_anims)
        return;
    player_turn(face, turn);
    player.set = set;
    player.down_first = 0;
    player.fling = *f;
    player.hurt_ticks = 4; // the move eases in
    player.down_speed = f->speed;
    down_anim(behind ? DOWN_FLING_FACE : DOWN_FLING, f->slide);
}

// The grown G's swipe (0x80105c18): one whole move with its root motion
void game_player_struck(const Model *set, int anim, int voice)
{
    if (player.state >= ST_SCRIPT)
        return;
    game_player_hurt(voice);
    if (anim >= set->header->num_anims)
        return;
    player.set = set;
    player.down_first = 0;
    player.hurt_ticks = 0;
    down_anim(DOWN_STRUCK_ROOT, anim);
}

static int fling_tick(void)
{
    if (player.down < DOWN_FLING)
        return 0;
    int v = player.down_speed;
    if (v) {
        move_forward(v);
        check_camera_switch();
    }
    switch (player.down) {
    case DOWN_FLING:
        player.down_speed += player.fling.ease;
        toss_keys(1);
        if (!--player.hurt_ticks)
            down_anim(DOWN_FLING_LAND, player.fling.land);
        break;
    case DOWN_FLING_LAND:
        player.down_speed = v + player.fling.step > 0 ? 0 : v + player.fling.step;
        if (toss_keys(2)) {
            player.down = 0;
            player.state = ST_IDLE;
            set_anim(ANIM_IDLE);
        }
        break;
    case DOWN_FLING_FACE:
        player.down_speed -= player.hurt_ticks ? player.fling.ease : player.fling.step;
        if (player.hurt_ticks)
            player.hurt_ticks--;
        if (player.down_speed < 0)
            player.down_speed = 0;
        if (toss_keys(1)) {
            down_anim(DOWN_FLING_UP, player.fling.land);
            player.down_speed = 0;
        }
        break;
    case DOWN_FLING_UP:
        if (toss_keys(2)) {
            player.set = &leon;
            player.anim = PLD_CROUCH;
            player.key = leon.anims[PLD_CROUCH].count - 1;
            player.down = DOWN_CROUCH;
        }
        break;
    case DOWN_STRUCK_ROOT: {
        const uint16_t *pool = player.set->anim_pool + player.set->anims[player.anim].first;
        int was = model_frame(player.set, ANIM_FRAME(pool[player.key]))->speed[0];
        if (toss_keys(1)) {
            player.down = 0;
            player.state = ST_IDLE;
            set_anim(ANIM_IDLE);
            break;
        }
        move_forward(model_frame(player.set, ANIM_FRAME(pool[player.key]))->speed[0] - was);
        check_camera_switch();
        break;
    }
    }
    return 1;
}

static void down_tick(void)
{
    if (fling_tick() || toss_tick() || swat_tick())
        return;
    int32_t x = player.x, z = player.z, v = player.down_speed;
    int done = player.key + 1 >= player.set->anims[player.anim].count;
    int hit_wall = 0;
    if (player.down <= DOWN_FACE && player.down != DOWN_WALL && v) {
        move_forward(v);
        int32_t mx = abs(player.x - x), mz = abs(player.z - z);
        hit_wall = mx + 2 < abs((v * cosLerp(player.dir)) >> 12) || mz + 2 < abs((v * sinLerp(player.dir)) >> 12);
        check_camera_switch();
    }
    if (player.hurt_ticks)
        player.hurt_ticks--;
    switch (player.down) {
    case DOWN_BACK:
        player.down_speed += 150;
        if (hit_wall) {
            down_anim(DOWN_WALL, 0);
            leon_sound(room_bank, SND_DOWN_WALL);
            game_player_voice(2);
        } else if (!player.hurt_ticks) {
            down_anim(DOWN_STAGGER, 3);
            leon_sound(room_bank, SND_DOWN_STAGGER);
        } else if (!done) {
            player.key++;
        }
        return;
    case DOWN_STAGGER:
        player.down_speed = player.down_speed + 15 > 0 ? 0 : player.down_speed + 15;
        break;
    case DOWN_FACE:
        player.down_speed -= player.hurt_ticks ? 20 : 50;
        if (player.down_speed < 0)
            player.down_speed = 0;
        break;
    case DOWN_LIE:
        player.key = player.key > 0 ? player.key - 1 : player.set->anims[player.anim].count - 1;
        if (pending_keys & (KEY_UP | KEY_DOWN | KEY_LEFT | KEY_RIGHT | KEY_A | KEY_B | KEY_X | KEY_Y | KEY_L | KEY_R))
            player.down_time -= player.down_face ? 3 : 5;
        if (--player.down_time < 0)
            down_anim(DOWN_RISE, 1);
        return;
    case DOWN_CROUCH:           // the crouch backwards
        if (--player.key <= 0) {
            player.down = 0;
            player.state = ST_IDLE;
            set_anim(ANIM_IDLE);
        }
        return;
    }
    if (!done) {
        player.key++;
        return;
    }
    switch (player.down) {
    case DOWN_STAGGER:
        player.down = 0;
        player.state = ST_IDLE;
        set_anim(ANIM_IDLE);
        break;
    case DOWN_WALL:
    case DOWN_FACE:
        player.down_face = player.down == DOWN_FACE;
        down_lie();
        break;
    case DOWN_RISE:
        player.set = &leon;
        player.anim = PLD_CROUCH;
        player.key = leon.anims[PLD_CROUCH].count - 1;
        player.down = DOWN_CROUCH;
        break;
    }
}

// Killed without being held (player routine 3, 0x8003ccd0): the PLD death
// animation, voice 3; the death sequence (die_tick) starts with ST_DEAD.
void game_player_killed(void)
{
    if (player.state == ST_DEAD || player.state == ST_GRABBED)
        return;
    player.state = ST_DEAD;
    player.set = &leon;
    player.anim = PLD_DIE;
    player.key = 0;
    player.down = 0;
    player.pool = 0;
    game_player_voice(3);
}

// The end of a throw (0x801082bc step 5): on the floor he gets up (the crouch backwards); killed
// (0x80108a30 step 5) his own death from key 85, already lying.
void game_player_thrown(int dead)
{
    player.set = &leon;
    player.down = 0;
    if (dead) {
        player.state = ST_DEAD;
        player.anim = PLD_DIE;
        int last = leon.anims[PLD_DIE].count - 1;
        player.key = last < 85 ? last : 85;
        player.pool = 0;
        return;
    }
    player.state = ST_HURT;
    player.anim = PLD_CROUCH;
    player.key = leon.anims[PLD_CROUCH].count - 1;
    player.down = DOWN_CROUCH;
    player.hurt_ticks = 0;
}

static void hurt_tick(void)
{
    if (player.down) {
        down_tick();
        return;
    }
    if (player.hurt_ticks) {
        player.hurt_ticks--;
        if (player.hurt_angled) {
            int16_t d = player.dir;
            player.dir = player.hurt_angle;
            move_forward(200);
            player.dir = d;
        } else if (player.hurt_push) {
            move_forward(player.hurt_push);
        }
        check_camera_switch();
    }
    if (player.key + 1 >= leon.anims[player.anim].count) {
        player.state = ST_IDLE;
        set_anim(ANIM_IDLE);
        return;
    }
    player.key++;
}

void game_player_died(void)
{
    // the death sequence (die_tick) started when Leon was killed
}

void game_bgm_control(int id, int op, int type, int left, int right)
{
    music_control(id, op, type, left, right);
}

// movie_on (FUN_80031494): the movie table 0x8009a578, field 12 = the STR
// file. Entries 0-2 are the logo and the opening, 15 Claire's opening; 16
// another cut of the ending. The in-game movies are converted at 10 fps
// (tools/build_assets.sh). Afterwards the room picture comes back.
// movie_on numbers. Each movie is named after the room that plays it (ROOM2040
// calls 10: R204L, the licker; 4090 calls 11: R409; 1080 calls 8 and 9: R108L,
// R109). Table 0x8009a578 (32-byte rows, file index into 0x8009146c at +0x18
// of the row before) gives the same order.
static const char *const movie_names[] = {
    [4] = "r10b", [5] = "r200", [6] = "r505", [7] = "r505", [8] = "r108l", [9] = "r109",
    [10] = "r204l", [11] = "r409", [12] = "r700l", [13] = "r703l", [14] = "r704l",
    [15] = "opn2", [17] = "r704l",
};

void game_movie(int n)
{
    if (n < 0 || n >= (int)(sizeof(movie_names) / sizeof(movie_names[0])) || !movie_names[n])
        return;
    movie_play(movie_names[n]);
    movie_end();
    if (cur_cam >= 0)
        show_camera_view(cur_cam);
    setBrightness(1, 0);
    game_tick_acc = 0; // no catching up on the ticks the movie took
}

// sce_item_get (scd_op_76): someone hands Leon an item (Marvin's card key in
// room 202). The PS1 then shows its item screen; with no room here it goes
// into the item box.
// Into the inventory, else the first free slot of the item box; 0 if both are
// full.
static int store_item(int item, int count)
{
    if (inventory_add(item, count))
        return 1;
    for (int i = 0; i < BOX_SLOTS; i++)
        if (!item_box[i].item) {
            item_box[i].item = item;
            item_box[i].count = count;
            return 2;
        }
    return 0;
}

// An item that found no room yet: handed over as soon as there is some
// (pending_item_frame), so a key the story needs is never lost.
static int pending_item, pending_count;

// The inventory of a save from before the large weapons took two slots
static void inventory_repair(void)
{
    InvSlot rest[INV_SLOTS];
    int n = inventory_tidy(rest);
    for (int i = 0; i < BOX_SLOTS && n; i++)
        if (!item_box[i].item)
            item_box[i] = rest[--n];
    if (n) { // the box is full too: as soon as there is room
        pending_item = rest[0].item;
        pending_count = rest[0].count;
    }
}

void game_item_get(int item, int count)
{
    static char text[64];
    int where = store_item(item, count);
    if (where == 1)
        return;
    if (where == 2)
        snprintf(text, sizeof(text), "The %s was put in the item box.", item_name(item));
    else {
        pending_item = item;
        pending_count = count;
        snprintf(text, sizeof(text), "No room for the %s. Make room for it.", item_name(item));
    }
    game_show_message(text);
}

static void pending_item_frame(void)
{
    if (pending_item && store_item(pending_item, pending_count)) {
        static char text[64];
        snprintf(text, sizeof(text), "You took the %s.", item_name(pending_item));
        pending_item = 0;
        if (!menu_message_open())
            game_show_message(text);
    }
}

void game_bgmtbl_set(int stage, int room, int main, int sub)
{
    music_table_set(stage, room, main, sub);
}

// The room scripts' fades (sce_fade_set, 0x80053bd8: three of them, a level
// of 0..0x7fff that moves by the step every frame; table 0x800d76cc). Kind
// 2 takes the colours away (to black, what nearly all rooms use), 1 adds
// them (to white). The DS has one master brightness: the deepest fade shows.
static struct {
    int16_t level, step;
    uint8_t kind;
} script_fades[3];
static uint8_t script_fade_shown;

void game_fade_set(int n, int kind, int step)
{
    if (n < 0 || n >= 3)
        return;
    script_fades[n].kind = kind;
    script_fades[n].step = step;
    if (step > 0)
        script_fades[n].level = 0;
    else if (step < 0)
        script_fades[n].level = (int16_t)(step + 0x8000);
}

void game_fade_adjust(int n, int level)
{
    if (n < 0 || n >= 3)
        return;
    script_fades[n].level = level < 0 ? 0 : level;
    script_fades[n].step = 0;
}

static void script_fade_tick(void)
{
    int most = 0, kind = 2;
    for (int n = 0; n < 3; n++) {
        int level = script_fades[n].level + script_fades[n].step;
        if (level >= 0x7FFF) {
            level = 0x7FFF;
            script_fades[n].step = 0;
        } else if (level <= 0) {
            level = 0;
            script_fades[n].step = 0;
        }
        script_fades[n].level = level;
        if (level > most) {
            most = level;
            kind = script_fades[n].kind;
        }
    }
    int b = (most * 16 + 0x3FFF) / 0x7FFF;
    script_dark = kind == 1 ? 0 : b;
    if (die.step != DIE_OFF)
        return; // the death sequence fades by itself
    if (most || script_fade_shown) {
        setBrightness(1, kind == 1 ? b : -b);
        script_fade_shown = most != 0;
    }
}

// The pad as the PS1's action bits (0x800c5f4c held, 0x800c5f50 new) for
// sce_key_ck / sce_trg_ck
static uint32_t script_pressed;       // keys pressed since the last game tick
static int map_was_shown;             // the upper screen holds the map
int game_keys(int pressed)
{
    uint32_t k = pressed ? script_pressed : keysHeld();
    return ((k & KEY_UP) ? 0x11 : 0) | ((k & KEY_RIGHT) ? 0x02 : 0) | ((k & KEY_DOWN) ? 0x24 : 0) |
           ((k & KEY_LEFT) ? 0x08 : 0) | ((k & KEY_A) ? 0x10C0 : 0) | ((k & KEY_R) ? 0x100 : 0) |
           ((k & KEY_B) ? 0x2200 : 0);
}

// status screen sounds (menu.c): CORE00, as the PS1's bank 4
// USE on the status screen (menu.c): a herb or the spray (counted for the rank)
void game_player_heal(int item, int amount)
{
    int most = game_player_max_hp();
    player.hp = player.hp + amount > most ? most : player.hp + amount;
    if (item == 0x23)
        sprays_used++;
    // the blue herb and its mixes (0x800117f0), plc_heal (item 0)
    if (item == 0 || item == 0x28 || item == 0x2B || item == 0x2D || item == 0x2E)
        player.poison = 0;
}

// Poison: an effect with bit 8 of its byte 30 that hits Leon (the spiders'
// spit, 0x8001fae8) sets 0x800c7a0c = 5400 and the counter 0x800c7a0e = 30.
// While it is set his routine (0x80039294) counts down every frame and at 0
// takes 1 HP - never the last - and starts again at 30; he walks as in
// Caution and the status screen says Poison (0x80064a28). Nothing ends it
// but a blue herb, plc_heal or poison_clr.
void game_player_poison(void)
{
    if (!player.poison)
        player.poison_tick = 30;
    player.poison = 1;
}

int game_player_poisoned(void) { return player.poison; }
void game_player_cure(void) { player.poison = 0; }
void game_partner_hp(int hp) { enemy_partner_hp_set(hp, 0); } // scd_op_89 clears her poison too

static void poison_tick(void)
{
    static uint8_t ticks;
    if (++ticks & 1) { // To-fu's colour
        if (player.poison)
            tofu_poison += tofu_poison < 64;
        else
            tofu_poison -= tofu_poison > 0;
    }
    if (!player.poison || player.state == ST_DEAD)
        return;
    if (player.poison_tick--)
        return;
    player.poison_tick = 30;
    if (player.hp >= 2)
        player.hp--;
}

static void clear_data(int weapons);
static int easy_chosen, scenario_b_chosen, claire_chosen; // below, with NEW GAME
static int claire_there(void);
static uint8_t rounds;          // scenarios B finished (0x800cc77e); kept in the saves
static int extra_type;          // the next new_game_state is an extra mode's: PLAYER_HUNK, PLAYER_TOFU, 0 none
static uint8_t carried[8];      // flags 0x1d:0-0x3f the clear data keeps

// System flag 0:0x0a: the last room faded out (700 after R700L, 703): the
// PS1's main loop runs ENDING.BIN (0x80025ed4, sub-program 5), then the title.
static void run_ending(void)
{
    pan_free(); // bg_ram is what the menus bring back
    if (flag_get(FLAG_EXTRA_MODE)) { // 0x8011a29c
        ending_survivor(bg_ram);
        REG_DISPCNT |= DISPLAY_BG0_ACTIVE | DISPLAY_SPR_ACTIVE;
        bgShow(bg_id);
        start_game();
        return;
    }
    EndingStats st = { .frames = play_frames(), .saves = save_count, .sprays = sprays_used,
                       .claire = flag_get(1, 0), .scenario_b = flag_get(1, 1), .special_weapon = flag_get(1, 8),
                       .easy = flag_get(1, 5), .rounds = rounds, .had_survivor = flag_get(0x1D, 0x13),
                       .had_tofu = flag_get(0x1D, 0x14),
                       .hint = flag_get(0x1D, 0x12) && !flag_get(FLAGS_ITEM_PICKED, 0x9C) }; // the key on Brad (103)
    for (int i = 0; i < INV_SLOTS + BOX_SLOTS; i++) { // 0x8011c0d8
        const InvSlot *s = i < INV_SLOTS ? &inventory[i] : &item_box[i - INV_SLOTS];
        if (s->item == 0x12)
            st.owned |= REWARD_GATLING;
        else if (s->item == 0x0F && s->count == ENDLESS)
            st.owned |= REWARD_SMG;
        else if (s->item == 0x11 && s->count == ENDLESS)
            st.owned |= REWARD_ROCKET;
    }
    int gifts = ending_gifts(&st);
    if (!st.scenario_b && !st.easy && !flag_get(FLAGS_ITEM_PICKED, 0x9C))
        flag_set(0x1D, 0x12, 1);
    if (gifts & GIFT_SURVIVOR)
        flag_set(0x1D, 0x13, 1);
    if (gifts & GIFT_TOFU)
        flag_set(0x1D, 0x14, 1);
    // What the clear data keeps (0x8011c5d0): after A all of flags 0x1d (without Claire's data B is
    // Leon's as well: not his clothes), after B the round and which modes there were
    memset(carried, 0, sizeof(carried));
    for (int i = 0; i < 64; i++)
        if (flag_get(0x1D, i) && (st.scenario_b ? i == 0x13 || i == 0x14 : claire_there() || (i != 5 && i != 6 && i != 0x0F)))
            carried[i >> 3] |= 1 << (i & 7);
    if (st.scenario_b && rounds < 255)
        rounds++;
    easy_chosen = flag_get(0, 0x1A);
    scenario_b_chosen = !st.scenario_b;
    claire_chosen = claire_there() && !st.claire;
    ending_run(&st, bg_ram);
    clear_data(st.easy ? 0 : st.owned | ending_rewards(&st));
    if (gifts) {
        music_pair(0xFF, 0x33);
        easy_chosen = 0;
        scenario_b_chosen = 1; // the modes keep the finished scenario's flags 1:0 and 1:1
        for (int g = GIFT_SURVIVOR; g <= GIFT_HINT; g <<= 1) {
            if (!(gifts & g))
                continue;
            ending_gift(g, bg_ram);
            extra_type = g == GIFT_SURVIVOR ? PLAYER_HUNK : g == GIFT_TOFU ? PLAYER_TOFU : 0;
            if (extra_type)
                clear_data(0);
        }
        extra_type = 0;
        music_stop();
    }
    REG_DISPCNT |= DISPLAY_BG0_ACTIVE | DISPLAY_SPR_ACTIVE; // the title screen keeps what it finds
    bgShow(bg_id);
    start_game();
}

// ... an item where an item AOT allows it (0x80066790): the room's frame
// function finds it in variable 2 on the next frame
void game_item_use(int item)
{
    script_set_var(VAR_ITEM_USED, item);
}

void game_menu_sound(int sound)
{
    if (!title_bank || sound_play_flat(title_bank, sound) < 0)
        sound_play_flat(voice_bank, sound);
}

void game_blood(int kind, int32_t x, int32_t y, int32_t z, int16_t dir, int speed, int32_t floor_y)
{
    effect_blood(kind, x, y, z, dir, speed, floor_y);
}

int game_enemy_member(int slot, int member, int *value)
{
    return enemy_member_get(slot, member, value);
}

void game_enemy_member_set(int slot, int member, int value)
{
    enemy_member_set(slot, member, value);
}

// Does the segment p0-p1 pass through the box lo..hi? (slab test, the shares of the way compared as
// fractions: exact, and no division)
static int segment_hits_box(const int32_t p0[3], const int32_t p1[3], const int32_t lo[3], const int32_t hi[3])
{
    for (int k = 0; k < 3; k++) // most are beside it
        if ((p0[k] < lo[k] && p1[k] < lo[k]) || (p0[k] > hi[k] && p1[k] > hi[k]))
            return 0;
    int32_t in = 0, in_of = 1, out = 1, out_of = 1;
    for (int k = 0; k < 3; k++) {
        int32_t d = p1[k] - p0[k], a = lo[k] - p0[k], b = hi[k] - p0[k];
        if (!d)
            continue; // (between lo and hi: above)
        if (d < 0) {
            int32_t t = -a;
            a = -b;
            b = t;
            d = -d;
        }
        if ((int64_t)a * in_of > (int64_t)in * d)
            in = a, in_of = d;
        if ((int64_t)b * out_of < (int64_t)out * d)
            out = b, out_of = d;
        if ((int64_t)in * out_of > (int64_t)out * in_of)
            return 0;
    }
    return 1;
}

// Line of sight for enemies (0x8004d000): room boxes with flag 0x2000 block
// it, except shapes 1-5 and 13 (table 0x8009f480); the others count as their
// rectangle. A box reaches from its lowest floor up to the height in its type
// field, so low ones like cars do not hide Leon from a zombie's eyes.
// Does box i (with all bits of need in its flag) block the line p0-p1?
static const uint8_t skip_shape[16] = { 0, 1, 1, 1, 1, 1, 0, 0, 0, 0, 0, 0, 0, 1, 0, 0 };
static void box_heights(const RoomBox *b, int32_t *top, int32_t *bottom) // b->floors is not 0
{
    *top = -((b->type >> 11) * 100 + ((b->type >> 6) & 31) * 1800);
    *bottom = 0;
    for (uint32_t f = b->floors; !(f & 1); f >>= 1)
        *bottom += FLOOR_HEIGHT;
}

static int line_hits_box(int i, const int32_t p0[3], const int32_t p1[3])
{
    const RoomBox *b = &room.boxes[i];
    int32_t top, bottom;
    if (skip_shape[b->flag & 15] || !b->floors)
        return 0;
    box_heights(b, &top, &bottom);
    const int32_t lo[3] = { b->x, top, b->z }, hi[3] = { b->x + b->w, bottom, b->z + b->d };
    return segment_hits_box(p0, p1, lo, hi);
}

static int sight_box_hit_flags(int i, const int32_t p0[3], const int32_t p1[3], uint16_t need)
{
    const RoomBox *b = &room.boxes[i];
    return (b->flag & 0x2000) && (b->flag & need) == need && line_hits_box(i, p0, p1);
}

static int sight_box_hit(int i, const int32_t p0[3], const int32_t p1[3])
{
    return sight_box_hit_flags(i, p0, p1, 0);
}

// A box one end stands in does not block (a zombie in room 101's window could
// not be shot).
static int box_holds(const RoomBox *b, int32_t x, int32_t z)
{
    return x >= b->x && x <= b->x + b->w && z >= b->z && z <= b->z + b->d;
}

// What the effects ask about the room (roomfx.h)
int32_t game_effect_floor(int32_t x, int32_t y, int32_t z, int *inside)
{
    int32_t floor = 0, top, bottom;
    *inside = y > 0;
    for (int i = 0; i < room.header->num_boxes; i++) {
        const RoomBox *b = &room.boxes[i];
        if (!(b->flag & 0x2000) || skip_shape[b->flag & 15] || !b->floors || !box_holds(b, x, z))
            continue;
        box_heights(b, &top, &bottom);
        if (y > bottom)
            continue;
        if (top < y)
            *inside = 1;
        else if (top < floor)
            floor = top;
    }
    return floor;
}

// Is the point in the area? One tied to an object or a body has its corners from there (0x8004d954).
static int in_aot(const Aot *a, int32_t x, int32_t z)
{
    int ox = 0, oz = 0, n = a->super & 0x3F;
    if ((a->super & AOT_ON_BODY) == AOT_ON_BODY) {
        if (n == 0)
            ox = player.x, oz = player.z;
        else if (n == 1 || !enemy_member_get(n - 2, 0x0B, &ox) || !enemy_member_get(n - 2, 0x0D, &oz))
            return 0; // (no area of disc 1 is the partner's)
    } else if (a->super & AOT_ON_OBJECT) {
        if (!game_object_member(n, 0x0B, &ox) || !game_object_member(n, 0x0D, &oz))
            return 0;
    }
    return point_in_quad(x - ox, z - oz, a->x, a->z);
}

int32_t game_effect_water(int32_t x, int32_t z)
{
    for (int i = 0; i < NUM_AOTS; i++)
        if (aots[i].active && aots[i].type == SCE_WATER && in_aot(&aots[i], x, z))
            return (int16_t)(aots[i].data[0] | aots[i].data[1] << 8);
    return 0;
}

int game_effect_touches(int32_t x, int32_t y, int32_t z, int radius) // Leon only
{
    int32_t dx = x - player.x, dz = z - player.z, reach = radius + 450;
    return dx > -reach && dx < reach && dz > -reach && dz < reach && dx * dx + dz * dz < reach * reach && y <= player.y &&
           y > player.y - 3000;
}

// a room box with any of these flags between two points
static int line_blocked(int32_t x0, int32_t y0, int32_t z0, int32_t x1, int32_t y1, int32_t z1, uint16_t any)
{
    const int32_t p0[3] = { x0, y0, z0 }, p1[3] = { x1, y1, z1 };
    for (int i = 0; i < room.header->num_boxes; i++)
        if ((room.boxes[i].flag & any) && !box_holds(&room.boxes[i], x0, z0) && !box_holds(&room.boxes[i], x1, z1) &&
            line_hits_box(i, p0, p1))
            return 1;
    return 0;
}

int game_sight_blocked(int32_t x0, int32_t y0, int32_t z0, int32_t x1, int32_t y1, int32_t z1)
{
    const int32_t p0[3] = { x0, y0, z0 }, p1[3] = { x1, y1, z1 };
    for (int i = 0; i < room.header->num_boxes; i++)
        if (!box_holds(&room.boxes[i], x0, z0) && !box_holds(&room.boxes[i], x1, z1) && sight_box_hit(i, p0, p1))
            return 1;
    return 0;
}

// Enemies behind walls. The backgrounds' masks only cover what the PS1
// artists expected in front, and zombies pressing against a wall from the
// other side can stand nearer than a wall's mask (room 102, camera 1: the
// courtyard zombies at the gate, masks at depth 9920, zombies at ~9000).
// Hidden: an enemy the camera would see only through a tall sight-blocking wall
// that also stands between Leon and the enemy (the enemy is on the other side
// of a wall from Leon; many cameras look through the room's outer walls). Only
// solid walls count, that collide with everything (flag 0xFC00): a gate
// that only some objects collide with (room 102 box 0: 0xF400, a chain-link
// fence) is see-through.
#define MAX_SIGHT_BOXES 64
#define SOLID_WALL 0xFC00
#define TALL_WALL 3600      // counters and shelves (1800) never hide a whole person

// A box the room script switches with sca_id_set is a window or a gate, not a
// wall: room 101's shop window (box 11, off while the zombies break in, solid
// again after) left Kendo and the zombies at the glass hidden from Leon's
// side.
// An enemy inside a wall box is not behind it either.
static int stands_in(int i, int32_t x, int32_t z)
{
    const RoomBox *b = &room.boxes[i];
    return x > b->x - 400 && x < b->x + b->w + 400 && z > b->z - 400 && z < b->z + b->d + 400;
}

static int tall_wall(int i)
{
    const RoomBox *b = &room.boxes[i];
    return (b->type >> 11) * 100 + ((b->type >> 6) & 31) * 1800 >= TALL_WALL;
}
int camera_occluded(int32_t x, int32_t y, int32_t z)
{
    if (die.step >= DIE_ORBIT)
        return 0; // the free camera is not where the room's walls were sorted for
    const RoomCamera *c = &room.cameras[cur_cam];
    const int32_t eye[3] = { c->from[0], c->from[1], c->from[2] };
    // the wall must also stand between Leon and the enemy (chest high): many
    // cameras look through the room's outer walls, so the camera's line alone
    // hid Kendo's body in 101 whenever Leon walked away from it
    const int32_t leon[3] = { player.x, player.y - 1000, player.z };
    const int32_t mid[3] = { x, y - 1000, z };
    for (int h = 0; h < 2; h++) { // hidden only if feet and head (2000 up: above 1800-high boxes) are
        const int32_t p[3] = { x, y - (h ? 2000 : 100), z };
        int hit = 0;
        for (int i = 0; i < room.header->num_boxes && i < MAX_SIGHT_BOXES && !hit; i++)
            hit = !(scripted_boxes >> i & 1) && tall_wall(i) && !stands_in(i, x, z) &&
                  !stands_in(i, player.x, player.z) && sight_box_hit_flags(i, eye, p, SOLID_WALL) &&
                  sight_box_hit_flags(i, leon, mid, SOLID_WALL);
        if (!hit)
            return 0;
    }
    return 1;
}

// room collision for enemies (same rule as the player, on the floor of y)
int game_blocked(int32_t from_x, int32_t from_z, int32_t x, int32_t z, int32_t y)
{
    int32_t saved = player.y;
    player.y = y; // player_floor() reads it
    int b = blocked_for(BOX_ENEMY, 1u << player_floor(), from_x, from_z, x, z);
    player.y = saved;
    return b || object_blocks(from_x, from_z, x, z, y);
}

// Puts an enemy's circle out of the boxes that stop enemies (FUN_80048964 with 0x400 and its
// handlers per shape). A box he already stood in (from) is left out: the script put him there
// (room 101's window). Returns the last box touched + 1, 0 = none.
static int push_out(int32_t *x, int32_t *z, int32_t from_x, int32_t from_z, int32_t radius, int32_t y, uint16_t mask)
{
    uint32_t floor = 1u << floor_of(y);
    int touched = 0;
    box_radius = radius;
    for (int i = 0; i < room.header->num_boxes; i++) {
        const RoomBox *b = &room.boxes[i];
        if (!(b->floors & floor) || is_slope(b) || !(b->flag & mask))
            continue;
        int32_t d = penetration(b, *x, *z);
        if (d <= 0 || penetration(b, from_x, from_z) >= radius)
            continue;
        touched = i + 1;
        if (b->shape >= 1 && b->shape <= 8) { // slanted or round: where the depth falls
            int32_t gx = penetration(b, *x - 16, *z) - penetration(b, *x + 16, *z);
            int32_t gz = penetration(b, *x, *z - 16) - penetration(b, *x, *z + 16);
            int32_t len = root_of((int64_t)gx * gx + (int64_t)gz * gz);
            if (len > 0) {
                *x += (int32_t)div64((int64_t)gx * d * (1 << DIST_BITS), len);
                *z += (int32_t)div64((int64_t)gz * d * (1 << DIST_BITS), len);
            }
        } else if (*x - (b->x - radius) == d) {
            *x -= d;
        } else if (b->x + b->w + radius - *x == d) {
            *x += d;
        } else if (*z - (b->z - radius) == d) {
            *z -= d;
        } else {
            *z += d;
        }
    }
    box_radius = PLAYER_RADIUS;
    return touched;
}

int game_push_out(int32_t *x, int32_t *z, int32_t from_x, int32_t from_z, int32_t radius, int32_t y)
{
    return push_out(x, z, from_x, from_z, radius, y, BOX_ENEMY);
}

// may an enemy that game_push_out moved stand at (x, z), though game_blocked says no? Not within
// 100 of a box and not deeper in a room object
int game_enemy_fits(int32_t from_x, int32_t from_z, int32_t x, int32_t z, int32_t y)
{
    uint32_t floor = 1u << floor_of(y);
    int fits = !object_blocks(from_x, from_z, x, z, y);
    box_radius = 100;
    for (int i = 0; i < room.header->num_boxes && fits; i++) {
        const RoomBox *b = &room.boxes[i];
        fits = !(b->floors & floor) || is_slope(b) || !(b->flag & BOX_ENEMY) || !penetration(b, x, z);
    }
    box_radius = PLAYER_RADIUS;
    return fits;
}

// the room's collision boxes (enemies/surface.c: the lickers crawl along their sides)
const RoomBox *game_room_boxes(int *count)
{
    *count = room.data ? room.header->num_boxes : 0;
    return room.boxes;
}

// se_on (scd_op_36, 0x800527a4, FUN_80057364): bank (0 the last door's: its
// sound 1 the door falling shut, 1 the weapon's, 2 the room's, 3 the enemies',
// 4 CORE00: voices and the menu's clicks), sound, 0 = heard the same
// everywhere / else (2: walls do not dull it) at a place: of nothing, Leon, the partner, enemy or object
// n, plus s16 x, y, z.
void game_se_on(const uint8_t *ins)
{
    if (ins[1] >= 5)
        return;
    const void *banks[5] = { door_bank(), weapon_bank, room_bank, enemy_bank, voice_bank };
    if (!banks[ins[1]])
        script_warn(3, ins[1], 0);
    int32_t at[3] = { 0, 0, 0 };
    int kind = ins[4], index = ins[5], dir, placed = ins[3] != 0;
    if (placed && kind == 4 && index < MAX_OBJECTS)
        for (int k = 0; k < 3; k++)
            at[k] = objects[index].pos[k];
    else if (placed && kind >= 1 && kind <= 3)
        placed = character_place(kind == 3 ? index + 2 : kind - 1, at, &dir);
    if (!placed) {
        sound_play_flat(banks[ins[1]], ins[2]);
        return;
    }
    for (int k = 0; k < 3; k++)
        at[k] += (int16_t)(ins[6 + 2 * k] | ins[7 + 2 * k] << 8);
    sound_at(banks[ins[1]], ins[2], ins[3] == 2, at[0], at[1], at[2]);
}

void game_set_box_flag(int box, int flag)
{
    if (box >= 0 && box < room.header->num_boxes) {
        RoomBox *b = (RoomBox *)&room.boxes[box]; // room data lives in RAM
        b->flag = (uint16_t)((b->flag & 0x7F) | (flag & 0xFF80)); // its shape stays (0x80052904): 112's ledges
        if (box < 64)
            scripted_boxes |= 1ull << box;
    }
}

// NitroFS (the game data inside the ROM). calico's nitroFSInit reads the file
// argv[0] names (flashcart menus pass it) or, without argv, the cartridge. With
// a Slot-1 DLDI driver the ARM7 owns the card bus, so the ARM9 cannot read the
// cartridge: melonDS with DLDI passes no argv and fails both ways. Then look for
// the ROM on the SD card itself (start.command copies it there for melonDS):
// re2ds.nds in the root, else any .nds of this build up to two folders down.
static NitroRom sd_rom;
static int nitro_step; // how far nitro_init got, for the error screen

// Reading the ROM file: FAT seeks forward from the current cluster but walks
// the cluster chain from the start to go back, and the movie (picture and
// sound) or the music and a room read from far apart places in turn. So keep
// a few handles and use the one already just before the offset: each stream
// then reads forward through its own handle.
#define SD_HANDLES 3
#define SD_BUFFER 16384
static struct {
    FILE *f;
    u32 pos, used;
} sd_files[SD_HANDLES];
static const char *sd_rom_path;
static u32 sd_clock;

static bool sd_rom_read(void *user, u32 offset, void *buf, u32 size)
{
    (void)user;
    int pick = -1;
    for (int i = 0; i < SD_HANDLES; i++) // the closest one at or before offset
        if (sd_files[i].f && sd_files[i].pos <= offset && (pick < 0 || sd_files[i].pos > sd_files[pick].pos))
            pick = i;
    if (pick < 0) { // none: an unused or the least recently used one
        pick = 0;
        for (int i = 1; i < SD_HANDLES; i++)
            if (!sd_files[i].f || (sd_files[pick].f && sd_files[i].used < sd_files[pick].used))
                pick = i;
        if (!sd_files[pick].f) {
            sd_files[pick].f = fopen(sd_rom_path, "rb");
            if (!sd_files[pick].f)
                return false;
            setvbuf(sd_files[pick].f, NULL, _IOFBF, SD_BUFFER);
            sd_files[pick].pos = 0;
        }
    }
    FILE *f = sd_files[pick].f;
    if (sd_files[pick].pos != offset && fseek(f, offset, SEEK_SET) != 0)
        return false;
    size_t n = fread(buf, 1, size, f);
    sd_files[pick].pos = offset + n;
    sd_files[pick].used = ++sd_clock;
    return n == size;
}

static void sd_rom_close(void *user)
{
    (void)user;
    for (int i = 0; i < SD_HANDLES; i++)
        if (sd_files[i].f) {
            fclose(sd_files[i].f);
            sd_files[i].f = NULL;
        }
}

static const NitroRomIface sd_rom_iface = { sd_rom_read, sd_rom_close };

// Opens path as this very ROM and mounts its NitroFS from it. path must stay
// valid: the reader reopens it for its other handles.
static bool nitro_try(const char *path, bool named)
{
    FILE *f = fopen(path, "rb");
    if (!f)
        return false;
    // only this very build: another one's files lie elsewhere in the ROM
    static uint8_t header[0x160];
    if (fread(header, 1, sizeof(header), f) != sizeof(header) ||
        memcmp(header, g_envAppNdsHeader, sizeof(header)) != 0) {
        fclose(f);
        if (named) // a re2ds.nds of another build, for the error screen
            nitro_step = 4;
        return false;
    }
    setvbuf(f, NULL, _IOFBF, SD_BUFFER);
    sd_files[0].f = f;
    sd_files[0].pos = sizeof(header);
    sd_rom_path = path;
    nitro_step = 2;
    NitroRomParams params = {
        .fat_offset = g_envAppNdsHeader->fat_rom_offset,
        .fat_sz = g_envAppNdsHeader->fat_size,
        .fnt_offset = g_envAppNdsHeader->fnt_rom_offset,
        .fnt_sz = g_envAppNdsHeader->fnt_size,
        .img_offset = 0,
    };
    if (nitroromOpen(&sd_rom, &params, &sd_rom_iface, NULL)) {
        nitro_step = 3;
        return nitroFSMount(&sd_rom);
    }
    sd_rom_close(NULL);
    return false;
}

// Flashcart menus without argv and renamed or filed ROMs (roms/nds/...): look
// at every .nds file in dir and the folders below it, depth levels deep.
static char sd_found[256];

static bool nitro_scan(const char *dir, int depth)
{
    DIR *d = opendir(dir);
    if (!d)
        return false;
    bool ok = false;
    struct dirent *e;
    while (!ok && (e = readdir(d)) != NULL) {
        if (e->d_name[0] == '.')
            continue;
        size_t n = strlen(e->d_name);
        if (e->d_type == DT_DIR) {
            char sub[256];
            if (depth > 0 && snprintf(sub, sizeof(sub), "%s%s/", dir, e->d_name) < (int)sizeof(sub))
                ok = nitro_scan(sub, depth - 1);
        } else if (n > 4 && strcasecmp(e->d_name + n - 4, ".nds") == 0 &&
                   snprintf(sd_found, sizeof(sd_found), "%s%s", dir, e->d_name) < (int)sizeof(sd_found)) {
            ok = nitro_try(sd_found, strcasecmp(e->d_name, "re2ds.nds") == 0);
        }
    }
    closedir(d);
    return ok;
}

static bool nitro_init(void)
{
    static const char *const paths[] = { "fat:/re2ds.nds", "sd:/re2ds.nds" };
    static const char *const roots[] = { "fat:/", "sd:/" };
    nitro_step = 1;
    if (nitroFSInit(NULL)) // also mounts the SD card (fatInitDefault)
        return true;
    for (unsigned i = 0; i < sizeof(paths) / sizeof(paths[0]); i++)
        if (nitro_try(paths[i], true))
            return true;
    for (unsigned i = 0; i < sizeof(roots) / sizeof(roots[0]); i++)
        if (nitro_scan(roots[i], 2))
            return true;
    return false;
}

// The enemy voices of the room pick its enemy sound set; enemies set later
// by the room script (the dogs of 212, ...) may change it.
static int enemy_bank_set = -2;
static void pick_enemy_bank(void)
{
    int set = enemy_sound_set(enemy_pairs);
    if (set == enemy_bank_set)
        return;
    enemy_bank_set = set;
    sound_bank_free(enemy_bank);
    enemy_bank = NULL;
    if (set >= 0) {
        char path[40];
        snprintf(path, sizeof(path), "nitro:/sound/enem%02d.bin", set);
        enemy_bank = sound_bank_load(path);
    }
}

static void player_change(void);

static Aot door_noted; // the door that changes the room at the end of this tick: type 0 = none

// The room's start in the PS1's order (0x800260fc-0x800262bc, the title's 0x801941ec): Leon and the
// camera first (scripts ask for both: 104, 107, 211), then the scripts, init and all threads once
// (script_room_enter), then every enemy its start (0x80046e3c); the picture after that (first_camera),
// and nothing moves until it has faded in (0x800c77d8 |= 0xef000000, 0x800254d0).
static void enter_room(int stage, int id, int32_t x, int32_t y, int32_t z, int16_t dir, int arrival_cam)
{
    player_change();
    view_hidden = 1;
    load_room(stage, id); // enemy_room_reset: no voices yet
    if (!room.data)
        return;
    place_player(x, y, z, dir);
    pick_enemy_bank();
    music_room(stage, id);
    cur_cam = arrival_cam < room.header->num_cameras ? arrival_cam : 0; // as it is: no cut_replace (107)
    script_camera_changed(-1, cur_cam);
    script_stage = stage - 1;
    script_room = id;
    script_set_var(VAR_STAGE, stage - 1);
    script_set_var(VAR_ROOM, id);
    memset(player.member, 0, sizeof(player.member));
    player.flags = player.flags_hi = player.lock = 0;
    memset(script_fades, 0, sizeof(script_fades)); // a fade does not outlast its room
    script_dark = 0;
    door_noted.type = 0;
    pending_keys = 0; // the press that opened the door does nothing behind it
    rocket_reset();
    bolts_reset();
    scene_pose = 0;
    torn_head.on = 0;
    leon_tint.on = 0;
    player.pool = 0;
    game_shake(0, 0);
    slow_motion = 0;
    entering = 1;
    script_room_enter(&room);
    entering = 0;
    enemy_room_start();
    pick_enemy_bank();
    update_pose(); // he stands there in the first picture, not as he went through the door
}

// System flag 0:0x19 (0x800c77b4 bit 0x40): the PS1 sets it at boot
// (FUN_8002a8b8) and its new-game reset (FUN_8002b9f8) keeps it. About 30
// rooms pick their items and enemies by it ("ck 00 19 01"): without it the
// herbs, ammunition and zombies of the other set appear.
static int easy_chosen; // NEW GAME on EASY (difficulty_screen: flag 0:0x1a)
// Disc 1 holds Leon's B scenario as well (flag 1:1). The PS1 starts it only
// from the clear data of Claire's A (disc 2: ENDING.BIN's FUN_8011c1bc sets
// the start - room 104 at -17920, -21722 facing 400); the DS lets NEW GAME
// choose it.
static int scenario_b_chosen;
// Claire's game (disc 2, tools/build_claire.sh): the same start rooms and places (the two TITLE.BIN and
// ENDING.BIN are alike), flag 1:0, player type 1.
static int claire_chosen;
static int claire_there(void) // her disc's data is in the ROM
{
    static int there = -1;
    if (there < 0) {
        FILE *f = fopen("nitro:/claire/model/pl01_tex.bin", "rb");
        there = f != NULL;
        if (f)
            fclose(f);
    }
    return there;
}

static void game_of(int claire) // whose files; before the first of them
{
    if (asset_claire == claire)
        return;
    asset_claire = claire;
    subs_init();
}
#define START_B_ROOM 0x04
#define START_B_X (-17920)
#define START_B_Z (-21722)
#define START_B_DIR (400 * 8)
// ... and the extra modes' (0x8011c290)
#define EXTRA_STAGE 3
#define EXTRA_ROOM 0x04
#define EXTRA_CAM 3
#define EXTRA_X (-7423)
#define EXTRA_Z (-24492)
#define EXTRA_DIR (2048 * 8)

// Leon has his lighter (item 0x2F, a slot of his own) from the start: the last
// entry of his things for a new game (table 0x800a12b4, FUN_80063868). Flag
// 3:0xa2 only puts it back when the status screen opens (0x80063fd8); room 611
// alone sets it, no script asks for it. Here the slot is that flag.
static void system_flags(void)
{
    flag_set(0, 0x19, 1);
    flag_set(3, 0xA2, 1);
}

#define ROOKIE_FILE 0x17 // "Hint files for the rookie mode": EASY, scenario A
#define ROOKIE_FILE_CLAIRE 0x18
// Everything a new game starts with but the room: also the clear data's
static void new_game_state(void)
{
    // rows 22 and 33 of table 0x800a12b4; their G-virus (row entry 10) is special_item's, menu.c
    static const InvSlot hunk[INV_PLAIN] = { { 0x02, 18 }, { 0x07, 5 }, { 0x05, 8 }, { 0x14, 150 },
                                             { 0x15, 15 }, { 0x16, 8 }, { 0x2B, 1 }, { 0x2B, 1 } };
    static const InvSlot tofu[INV_PLAIN] = { { 0x01, 0 }, { 0x26, 1 }, { 0x26, 1 }, { 0x28, 1 } };
    memset(&die, 0, sizeof(die));
    script_state_reset();
    game_of(!extra_type && claire_chosen);
    player.type = (uint8_t)(extra_type ? extra_type : claire_chosen ? PLAYER_CLAIRE : 0);
    rounds = 0;
    memset(&player_stash, 0, sizeof(player_stash));
    system_flags();
    flag_set(0, 0x1a, easy_chosen);
    flag_set(1, 0, game_claire());
    flag_set(1, 1, scenario_b_chosen);
    flag_set(FLAG_EXTRA_MODE, extra_type != 0);
    script_set_var(VAR_PLAYER_TYPE, player.type);
    play_base = 0;
    play_start = tickGetCount();
    sprays_used = 0;
    pending_item = 0;
    music_table_reset(extra_type ? 4 : 2 * scenario_b_chosen + game_claire());
    memset(lock_open, 0, sizeof(lock_open));
    save_count = 0;
    player.state = ST_IDLE;
    player.hp = game_player_max_hp();
    player.saved_once = 0;
    player.poison = 0;
    enemy_partner_hp_set(0, 0); // 0x800cc780: 0 until room 410 (scd_op_89)
    inventory_reset();
    memset(item_box, 0, sizeof(item_box));
    files_found = 0;
    memset(map_seen, 0, sizeof(map_seen));
    // table 0x800a12b4 (FUN_80063868): the handgun, loaded and in hand, and the knife
    inventory[0] = game_claire() ? (InvSlot){ 0x03, 13 } : (InvSlot){ 0x02, 18 };
    inventory[1] = (InvSlot){ 0x01, 0 };
    inventory_equipped = 0;
    if (extra_type == PLAYER_HUNK)
        memcpy(inventory, hunk, sizeof(hunk));
    else if (extra_type == PLAYER_TOFU)
        memcpy(inventory, tofu, sizeof(tofu));
    if (easy_chosen) { // ... and what EASY adds
        flag_set(1, 5, 1);
        inventory[3] = (InvSlot){ 0x14, 120 };
        for (int i = 1; i <= 3; i++)
            item_box[i] = (InvSlot){ 0x23, 1 };
        if (!scenario_b_chosen)
            files_found |= 1u << (game_claire() ? ROOKIE_FILE_CLAIRE : ROOKIE_FILE);
    }
    player.aim_target = -1;
}

// New game, and after Leon died (the PS1 shows "YOU DIED" and goes back to
// the title; here the game simply starts over)
// what follows the enter_room of a game that starts
static void new_game_room(void)
{
    if (!room.data)
        fatal("room/room1000.bin missing");
    first_camera();
    objects_ready = 1;
    upload_objects();
    fade(-1);
}

static void new_game(void)
{
    new_game_state();
    if (extra_type)
        enter_room(EXTRA_STAGE, EXTRA_ROOM, EXTRA_X, 0, EXTRA_Z, EXTRA_DIR, EXTRA_CAM);
    else if (scenario_b_chosen)
        enter_room(START_STAGE, START_B_ROOM, START_B_X, 0, START_B_Z, START_B_DIR, START_CAM);
    else
        enter_room(START_STAGE, START_ROOM, START_X, 0, START_Z, START_DIR, START_CAM);
    new_game_room();
}

// ---------------------------------------------------------------- saving
// A frame while a menu is open on the lower screen
static void choice_frame(void)
{
    if (room.data)
        render_frame();
    swiWaitForVBlank();
    pan_show();
    music_frame();
    voice_frame();
}

// ---------------------------------------------------------------- documents
// The pages of a document (tools/files2ds.py: files/fileNN_P.bin, page 0 the
// title) in place of the room picture: A / right / touch
// next page, left / L back, B / START closes (or A on the last page).
// How many of its pages there are so far (FUN_80065a40: the last page's number)
static int rookie_pages(int k)
{
    static const struct {
        uint8_t array, flag, last;
    } his[] = { { 4, 0x0F, 3 }, { 9, 0x40, 5 }, { 9, 0x3C, 6 }, { 9, 0x4F, 8 }, { 9, 0x5A, 9 },
                { 9, 0x69, 11 }, { 34, 0x2B, 12 }, { 3, 0x24, 14 } },
      hers[] = { { 4, 0x00, 4 }, { 9, 0x40, 6 }, { 9, 0x4F, 9 }, { 34, 0x2B, 10 }, { 3, 0x43, 14 } }; // disc 2: 0x80065a70
    int last = 2, claire = k == ROOKIE_FILE_CLAIRE;
    for (unsigned i = 0; i < (claire ? sizeof(hers) / sizeof(hers[0]) : sizeof(his) / sizeof(his[0])); i++)
        if (flag_get(claire ? hers[i].array : his[i].array, claire ? hers[i].flag : his[i].flag))
            last = claire ? hers[i].last : his[i].last;
    return last + 1;
}

static int file_pages(int k)
{
    static uint8_t *index;
    if (!index)
        index = asset_load("nitro:/files/index.bin", NULL);
    int pages = index && k >= 0 && k < index[0] ? index[1 + k] : 0;
    return (k == ROOKIE_FILE || k == ROOKIE_FILE_CLAIRE) && pages > rookie_pages(k) ? rookie_pages(k) : pages;
}

static void show_file_page(int k, int page)
{
    char path[40];
    snprintf(path, sizeof(path), "nitro:/files/file%02d_%d.bin", k, page);
    BgHeader *bg = asset_load(path, NULL);
    if (!bg || bg->magic != BG_MAGIC) {
        asset_free(bg);
        return;
    }
    decompress(bg + 1, bg_ram, LZ77);
    DC_FlushRange(bg_ram, BG_BYTES);
    swiWaitForVBlank();
    dmaCopy(bg_ram, BG_GFX, BG_BYTES);
    for (int i = 1; i < 256; i++)
        BG_PALETTE[i] = bg->palette[i];
    asset_free(bg);
}

static void show_file(int k)
{
    int pages = file_pages(k);
    if (!pages)
        return;
    uint32_t layers = REG_DISPCNT & (DISPLAY_BG0_ACTIVE | DISPLAY_SPR_ACTIVE);
    REG_DISPCNT &= ~(DISPLAY_BG0_ACTIVE | DISPLAY_SPR_ACTIVE); // no 3D, no message
    int page = 0, shown = -1;
    for (;;) {
        if (page != shown) {
            show_file_page(k, page);
            shown = page;
        }
        scanKeys();
        uint32_t down = keysDown();
        // right only turns the page; on the last one A (or B / START) closes it -
        // turning past the end used to close it as well
        if ((down & (KEY_A | KEY_TOUCH)) && page + 1 >= pages) {
            break;
        } else if ((down & (KEY_A | KEY_RIGHT | KEY_TOUCH)) && page + 1 < pages) {
            page++;
            game_menu_sound(4);
        } else if ((down & (KEY_LEFT | KEY_L)) && page > 0) {
            page--;
            game_menu_sound(4);
        } else if (down & (KEY_B | KEY_START)) {
            break;
        }
        swiWaitForVBlank();
        music_frame();
        voice_frame();
    }
    REG_DISPCNT |= layers;
    if (cur_cam >= 0)
        show_camera_view(cur_cam); // the room picture again
}

// ---------------------------------------------------------------- map
// R on the status screen: the map (menu/maps.bin, tools/map2ds.py). The PS1
// (map screen 0x8006a4a4, drawing 0x800695ec) assembles a page from pieces,
// one per room, cut from MAPS.PIX; rooms it has visited are drawn in another
// colour, the current one blinks with Leon's marker in it. Rooms not visited
// yet show only once the area's map was found: flag array 33, bit per page,
// which the room scripts set where the map lies (room 20B: 2-4, the police
// station). Its colours are made at run time, so these are our own. The PS1
// screen is 320 x 240: everything is drawn at 4/5.
#define FLAGS_MAP_FOUND 33
#define MAP_MAGIC 0x31504D52 // "RMP1"
#define MAP_SCALE(v) ((v) * 4 / 5)

typedef struct {
    uint8_t u, v, w, h;      // rectangle in the page image
    int16_t x, y;            // on the PS1 screen
    int16_t mx, my;          // origin of the player marker (its upper left corner)
    uint8_t visited_flag, cleared_flag, hide[2];
} MapPiece;
typedef struct {
    uint16_t first;
    uint8_t count, found;
    uint32_t offset, size;
} MapPage;

// The page of a room (FUN_80069cbc): stage counted from 0
static int map_page(int stage, int room)
{
    int floor = player_floor();
    switch (stage) {
    case 0:
        if (room == 0x11 || room == 0x17 || (room == 0x12 && floor == 3))
            return 4;
        if (room < 4)
            return 0;
        if (room < 8)
            return 1;
        if (room < 0x16)
            return 3;
        if (room == 0x16)
            return floor == 4 ? 3 : 2;
        return 0;
    case 1:
        if (room == 0x1b)
            return 3;
        return room < 0x11 ? 2 : 5;
    case 2:
        if (room < 2)
            return 5;
        return room != 8 ? 6 : 5;
    case 3:
        if ((room <= 1 && floor > 3) || (room == 3 && floor > 3) || room == 0xb || room == 2 || room == 9)
            return 7;
        return 8;
    case 4:
        if (room <= 2 || room == 8)
            return 9;
        if (room == 3 && flag_get(1, 1) && !flag_get(4, 0x62))
            return 0xb;
        if (room == 5) {
            if (flag_get(4, 0xbe))
                return flag_get(1, 1) ? 0xd : 0x10;
            if (flag_get(4, 0x63))
                return 0xc;
        }
        if (room > 5)
            return room == 9 ? 0xc : 0xb;
        return 10;
    case 5:
        if (room == 1)
            return 0x10;
        if (room == 3 && floor <= 2)
            return 0xe;
        if (room < 5)
            return 0xd;
        if (room == 5)
            return 0xf;
        return room < 0x12 ? 0x10 : 0x11;
    case 6:
        return flag_get(4, 0x89) ? 0x13 : 0x12;
    }
    return 0;
}

// The room's piece on its page (FUN_80069fb4)
static int map_piece(int page, int room)
{
    switch (page) {
    case 0: return room > 0x17 ? room - 0x14 : room;
    case 1: return room - 4;
    case 2: return room == 0x16 ? 0x11 : room;
    case 3: return room == 0x1b ? 0xe : room > 0x11 ? room - 9 : room - 8;
    case 4: return room == 0x17 ? 0 : room - 0x10;
    case 5:
        if (room == 8)
            return 2;
        if (room < 0x19)
            return room < 0x11 ? room : room - 0xe;
        return room - 0x10;
    case 6: return room < 9 ? room - 2 : room - 3;
    case 7: return room == 9 ? 4 : room == 0xb ? 5 : room;
    case 8:
        if (room < 2)
            return room;
        if (room < 6)
            return room - 1;
        if (room < 9)
            return room - 2;
        if (room < 0xb)
            return room - 3;
        return room > 0x10 ? room : room - 4;
    case 9: return room == 8 ? 3 : room;
    case 10: return room - 3;
    case 11: return room != 3 ? room - 5 : 0;
    case 12: return room != 9;
    case 13: case 18: return room;
    case 16:
        if (room == 5)
            return 0xc;
        if (room == 1)
            return 0xb;
        return room != 0x11 ? room - 6 : 2;
    case 17: return room == 0xe ? 6 : room - 0x12;
    case 19: return room != 3;
    }
    return 0;
}

// on entering a room: its piece counts as visited
static void map_mark_room(void)
{
    int page = map_page(cur_stage - 1, cur_room), piece = map_piece(page, cur_room);
    if (page >= 0 && page < MAP_PAGES && piece >= 0 && piece < 32)
        map_seen[page] |= 1u << piece;
}

// The pieces' pixel values are kinds, not shades: 1 the floor, 4 the walls,
// 2 / 3 / 5 stairs and furniture, 8 doors, 14 / 15 highlights. Colours:
// 1-15 the title and the player's marker, 16 + v unvisited, 32 + v visited, 48 + v the
// current room, 64 the marker's outline.
static uint16_t map_colour(int state, int v)
{
    static const uint8_t floor_rgb[3][3] = { { 5, 5, 7 }, { 3, 8, 18 }, { 20, 4, 4 } };
    static const uint8_t wall_rgb[3][3] = { { 15, 15, 17 }, { 18, 24, 31 }, { 31, 18, 18 } };
    const uint8_t *f = floor_rgb[state], *w = wall_rgb[state];
    switch (v) {
    case 1: return RGB15(f[0], f[1], f[2]);
    case 4: return RGB15(w[0], w[1], w[2]);
    case 2: case 3: case 5:
    case 14: // half of the police station's piece 14 (1F), taken for a landing
        return RGB15((f[0] + w[0]) / 2, (f[1] + w[1]) / 2, (f[2] + w[2]) / 2);
    case 8: return RGB15(28, 24, 8);
    case 15: return RGB15(31, 31, 31);
    default: return RGB15(w[0] * v / 16, w[1] * v / 16, w[2] * v / 16);
    }
}

#define MARK_OUTLINE 64
static void map_palette(int blink)
{
    static uint16_t pal[256];
    pal[0] = RGB15(0, 0, 0);
    for (int v = 1; v < 16; v++) {
        int c = v < 5 ? 10 : v * 2 + 1;
        pal[v] = RGB15(c, c, c);
        pal[16 + v] = map_colour(0, v);
        pal[32 + v] = map_colour(1, v);
        pal[48 + v] = blink ? map_colour(1, v) : map_colour(2, v);
    }
    pal[MARK_OUTLINE] = RGB15(0, 0, 0);
    pal[240] = RGB15(31, 31, 31); // the subtitles (menu_subtitle)
    pal[255] = RGB15(0, 0, 0);
    menu_upper(NULL, pal);
}

// The map (the upper screen, always): the current page, redrawn when the room changes. Y shows the
// next page with a visited room.
static struct {
    int page;                   // loaded page, -1 none
    int shown_page;             // page on the screen (Y: another one)
    int stage, room;            // the room the shown page was picked for
    int own;                    // the page the player is on: some rooms have one per floor
    int drawn, here;            // the page on the screen and its blinking piece
    int num, den, up;           // ... its scale and how far it was moved up
    int hint, hint_frame;       // st_map_hint: 1-4 a room to go to blinks instead, 0 none
    uint8_t *img;               // the page image, 256 x 256 (values 0-15)
    uint8_t *screen;            // 256 x 192, what is on the upper screen
    MapPiece pieces[32];
    int count;
    int found;                  // the page's bit in FLAGS_MAP_FOUND
    uint8_t found_bits[MAP_PAGES]; // every page's (pages 7 / 8 have each other's)
    uint8_t found_known;
    uint32_t key;               // what the screen shows (redraw when it changes)
    int frame;
    int off;                    // its buffers were needed for a file (spare_memory): no map in this room
    int moved;                  // ... and lie among the rooms' files since: they go at every door
} mapv = { .page = -1, .shown_page = -1, .drawn = -1 };

// A file does not fit into the heap (assets.c): the map's 112 KB go, the screen keeps the picture
static int spare_memory(void)
{
    if (!mapv.img && !mapv.screen)
        return 0;
    free(mapv.img);
    free(mapv.screen);
    mapv.img = mapv.screen = NULL;
    mapv.page = -1;
    mapv.off = mapv.moved = 1;
    return 1;
}

static void map_buffers(void)
{
    if (!mapv.img)
        mapv.img = malloc(256 * 256);
    if (!mapv.screen)
        mapv.screen = malloc(256 * 192);
}

static void map_door(void)
{
    if (mapv.moved)
        spare_memory();
    mapv.off = 0;
}

static int map_load(int page)
{
    if (page == mapv.page)
        return 1;
    map_buffers();
    // only the page table, the page's pieces and its picture: the whole file
    // (167 KB) was read on every page change, also while a room loads
    static uint8_t head[8 + MAP_PAGES * sizeof(MapPage)];
    FILE *f = fopen("nitro:/menu/maps.bin", "rb");
    if (!mapv.img || !mapv.screen || !f || fread(head, 1, sizeof(head), f) != sizeof(head) ||
        *(const uint32_t *)head != MAP_MAGIC) {
        if (f)
            fclose(f);
        return 0;
    }
    const MapPage *pages = (const MapPage *)(head + 8), *pg = pages + page;
    for (int p = 0; p < MAP_PAGES; p++)
        mapv.found_bits[p] = pages[p].found;
    mapv.found_known = 1;
    int count = pg->count < 32 ? pg->count : 32;
    uint8_t *lz = malloc(pg->size);
    int ok = lz && fseek(f, (long)(sizeof(head) + pg->first * sizeof(MapPiece)), SEEK_SET) == 0 &&
             fread(mapv.pieces, sizeof(MapPiece), (size_t)count, f) == (size_t)count &&
             fseek(f, (long)pg->offset, SEEK_SET) == 0 && fread(lz, 1, pg->size, f) == pg->size;
    fclose(f);
    if (!ok) {
        free(lz);
        return 0;
    }
    DC_FlushRange(lz, pg->size);
    decompress(lz, mapv.img, LZ77);
    free(lz);
    mapv.count = count;
    mapv.found = pg->found;
    mapv.page = page;
    return 1;
}

// Every page keeps clear of the strip under it (menu_hud): it moves up, and what is too high for
// the rest of the screen is drawn smaller than the 4/5 of the others (the scale bar is theirs)
#define MAP_TOP 20
#define MAP_BOTTOM (MENU_SUB_Y - 4)
static int map_text(int x, int y, const char *t) // the PS1's message font; the end's x
{
    for (; *t; t++) {
        int w, h;
        const uint8_t *g = msgtop_glyph((uint8_t)*t, &w, &h);
        if (!g) {
            x += 4;
            continue;
        }
        for (int j = 0; j < h; j++)
            for (int i = 0; i < w; i++) {
                int v = g[j * w + i] & 7;
                if (v && x + i < 256)
                    mapv.screen[(y + j) * 256 + x + i] = (uint8_t)(1 + v * 2); // greys
            }
        x += w + 1;
    }
    return x;
}

// The compass: a dark disc with a ring, the north half of the needle white, N above it. Our own: the
// PS1's lies aslant in 26 x 42 dots, made for a television. Points in quarters of a dot, for smooth edges.
static void map_compass(int cx, int cy)
{
    for (int y = -14; y <= 14; y++)
        for (int x = -14; x <= 14; x++) {
            int disc = 0, ring = 0, arm = 0, light = 0, shade = 0, south = 0;
            for (int k = 0; k < 16; k++) {
                int u = x * 8 + (k & 3) * 2 - 3, v = y * 8 + (k >> 2) * 2 - 3; // eighths
                int au = u < 0 ? -u : u, av = v < 0 ? -v : v, d = u * u + v * v;
                disc += d < 108 * 108;
                ring += d < 108 * 108 && d > 96 * 96;
                if (au * 88 + av * 32 <= 88 * 32) { // the needle, lit from the left
                    if (v > 0)
                        south++;
                    else if (u < 0)
                        light++;
                    else
                        shade++;
                } else {
                    arm += au * 20 + av * 72 <= 20 * 72;
                }
            }
            if (disc < 8)
                continue;
            uint8_t *o = &mapv.screen[(cy + y) * 256 + cx + x];
            if (light + shade >= 6)
                *o = (uint8_t)(light >= shade ? 15 : 10); // greys
            else if (ring | arm | south)
                *o = (uint8_t)(MENU_GROUND + 3 + (ring * 24 + arm * 14 + south * 20) / 16);
            else
                *o = MENU_GROUND + 3;
        }
    int w = 0, h = 0;
    msgtop_glyph('N', &w, &h);
    map_text(cx - w / 2, cy - 26, "N");
}

// A dark line across the top with the place, the floor and the scale, and the compass in a free
// corner. The PS1's picture has the name in large squeezed letters and the compass in the middle.
#define MAP_HEAD 17
static void map_head(int page, int num, int den, int up)
{
    static const char *const place[MAP_PAGES] = {
        "City Area", "City Area", "Police Station", "Police Station", "Police Station", "Police Station",
        "Sewage Disposal", "Sewer", "Sewer", "Vacant Factory", "Vacant Factory", "Vacant Factory",
        "Vacant Factory", "Laboratory", "Laboratory", "Laboratory", "Laboratory", "Laboratory", "Transport", "Train",
    };
    static const char floor[MAP_PAGES][3] = { "", "", "1F", "2F", "3F", "B1", "", "B1", "B2", "B1", "1F", "1F",
                                              "", "B1", "B2", "B3", "B4", "B5", "", "" };
    uint8_t *out = mapv.screen;
    const uint8_t *img = mapv.img;
    for (int y = 0; y < MAP_HEAD; y++)
        for (int x = 0; x < 256; x++)
            out[y * 256 + x] = (uint8_t)(y == MAP_HEAD - 1 ? MENU_GROUND + 31 : menu_ground_dark(x, y));
    map_text(map_text(5, 3, place[page]) + 6, 3, floor[page]);
    for (int y = 1; y < 14; y++) // 0 5 10 15 [m]
        for (int x = 0; x < 84; x++)
            if (img[y * 256 + 128 + x])
                out[(y + 1) * 256 + 168 + x] = img[y * 256 + 128 + x];
    // the compass, 28 x 41: the corner where it hides no room
    static const int16_t corner[4][2] = { { 226, 21 }, { 4, 21 }, { 226, 106 }, { 4, 106 } };
    int at = 0;
    for (int k = 0; k < 4; k++) {
        int hit = 0;
        for (int i = 0; i < mapv.count; i++) {
            const MapPiece *p = &mapv.pieces[i];
            int x = p->x * num / den + 128 - 160 * num / den, y = p->y * num / den - up;
            hit |= x < corner[k][0] + 28 && x + p->w * num / den > corner[k][0] - 2 && y < corner[k][1] + 44 &&
                   y + p->h * num / den > corner[k][1] - 2;
        }
        if (!hit) {
            at = k;
            break;
        }
    }
    map_compass(corner[at][0] + 14, corner[at][1] + 26);
}

static void map_draw(int page, int here)
{
    int top = 240, bottom = 0;
    for (int i = 0; i < mapv.count; i++) {
        const MapPiece *p = &mapv.pieces[i];
        if (p->y < top)
            top = p->y;
        if (p->y + p->h > bottom)
            bottom = p->y + p->h;
    }
    int num = 4, den = 5;
    if (MAP_SCALE(bottom - top) > MAP_BOTTOM - MAP_TOP) {
        num = MAP_BOTTOM - MAP_TOP;
        den = bottom - top;
    }
    int up = bottom * num / den - MAP_BOTTOM;
    if (up < 0)
        up = 0;
    uint8_t *out = mapv.screen;
    const uint8_t *img = mapv.img;
    for (int y = 0; y < 192; y++)
        for (int x = 0; x < 256; x++)
            out[y * 256 + x] = (uint8_t)menu_ground(x, y);
    map_head(page, num, den, up);
    for (int k = 0; k < 2 * mapv.count; k++) { // first the shadows
        int i = k % mapv.count, shadow = k < mapv.count ? 3 : 0;
        const MapPiece *p = &mapv.pieces[i];
        int seen = (map_seen[page] >> i) & 1;
        if (!seen && i != here && ((p->hide[0] & 1) || !flag_get(FLAGS_MAP_FOUND, mapv.found)))
            continue; // not visited, and no map of it yet (or left out in this scenario)
        int base = i == here ? 48 : seen ? 32 : 16;
        int x0 = p->x * num / den + 128 - 160 * num / den + shadow, y0 = p->y * num / den - up + shadow;
        int w = p->w * num / den, h = p->h * num / den;
        for (int dy = 0; dy < h; dy++) {
            int Y = y0 + dy;
            if (Y < 0 || Y >= 192)
                continue;
            const uint8_t *src = img + (p->v + dy * den / num) * 256 + p->u;
            for (int dx = 0; dx < w; dx++) {
                int X = x0 + dx, u = dx * den / num, c = src[u];
                if (num != 4 && u + 1 < p->w && src[u + 1] == 4)
                    c = 4; // smaller than usual: the thin walls stay
                if (num != 4 && dy + 1 < h && src[u + 256] == 4)
                    c = 4;
                if (c && X >= 0 && X < 256)
                    out[Y * 256 + X] = (uint8_t)(shadow ? menu_ground_dark(X, Y) : base + c);
            }
        }
    }
    menu_upper(out, NULL);
    mapv.drawn = page, mapv.here = here;
    mapv.num = num, mapv.den = den, mapv.up = up;
}

// The player's marker: an arrow where he stands, pointing where he looks. The PS1 has one too, 12 x 12 dots
// in eight directions, at ((x + 28000) / 450 + mx, my - (z + 28000) / 450) (0x800696a8). Here it is
// smaller, so that it hides no small room; between the eight it would not be clear where it points. Only its own small square is drawn anew when he moves; what lies under
// it is kept, so it also works while the map's own buffers are lent out (spare_memory).
#define MARK_R 5                // half its square
#define MARK_SIZE (2 * MARK_R + 1)
#define MARK_CENTRE 11          // in half dots: the middle of the PS1's 12 x 12, less what it rounds off
static struct {
    int on, x, y, dir;          // its middle on the screen, its direction in eight steps
    uint8_t under[MARK_SIZE][MARK_SIZE];
} mark;

// its colour at (x, y) from the middle, 0 none: a dart with a dark edge, in sixteenths of a dot
static int mark_dot(int x, int y, int c, int s)
{
    int along = (x * c + y * s) >> 8, side = abs(y * c - x * s) >> 8;
    int edge = ((58 - along) * 100 - side * 236) >> 8; // its sides, from the tip 3.6 dots ahead
    int notch = ((along + 14) * 181 + side * 181) >> 8, back = along + 44;
    int in = edge < notch ? edge : notch;
    if (back < in)
        in = back;
    if (in < -14)
        return 0;
    return in < -4 ? MARK_OUTLINE : in >= 8 ? 15 : 6 + (in + 4) * 9 / 12; // greys
}

// Three rooms (21B, 504, 60E) reach farther than their pieces: then the piece's nearest dot
static void mark_inside(const MapPiece *p, int *px, int *py)
{
    const uint8_t *img = mapv.img + p->v * 256 + p->u;
    int at_x = *px >> 4, at_y = *py >> 4, best = 1 << 30, bx = *px, by = *py;
    for (int j = at_y - 2; j <= at_y + 2; j++)
        for (int i = at_x - 2; i <= at_x + 2; i++)
            if (i >= 0 && i < p->w && j >= 0 && j < p->h && img[j * 256 + i])
                return;
    for (int j = 0; j < p->h; j++) {
        int dy = j * 16 + 8 - *py;
        if (dy * dy >= best)
            continue;
        for (int i = 0; i < p->w; i++) {
            int dx = i * 16 + 8 - *px, d = dx * dx + dy * dy;
            if (d < best && img[j * 256 + i])
                best = d, bx = i * 16 + 8, by = j * 16 + 8;
        }
    }
    *px = bx;
    *py = by;
}

// Where he is on the screen; 0: not on the page that is shown
static int mark_place(int *x, int *y)
{
    int page = map_page(cur_stage - 1, cur_room), piece = map_piece(page, cur_room);
    if (mapv.hint || mapv.drawn != page || mapv.here != piece || piece < 0 || piece >= mapv.count)
        return 0;
    const MapPiece *p = &mapv.pieces[piece];
    // in sixteenths of the piece's dots
    int px = (player.x + 28000) * 16 / 450 + (p->mx - p->x) * 16 + MARK_CENTRE * 8;
    int py = (p->my - p->y) * 16 + MARK_CENTRE * 8 - (player.z + 28000) * 16 / 450;
    if (mapv.img && mapv.page == page)
        mark_inside(p, &px, &py);
    *x = p->x * mapv.num / mapv.den + 128 - 160 * mapv.num / mapv.den + (px * mapv.num / mapv.den >> 4);
    *y = p->y * mapv.num / mapv.den - mapv.up + (py * mapv.num / mapv.den >> 4);
    return 1;
}

static void mark_copy(int x0, int y0, int w, int h, uint8_t *box, int to_screen)
{
    for (int y = 0; y < h; y++) {
        uint16_t *v = menu_upper_at(x0, y0 + y), *b = (uint16_t *)(box + y * w);
        for (int x = 0; x < w / 2; x++)
            if (to_screen)
                v[x] = b[x]; // whole halfwords: video memory takes no bytes
            else
                b[x] = v[x];
    }
}

static void mark_square(uint8_t *box, int w, int x0, int y0, int restore)
{
    int c = cosLerp(mark.dir * 4096) >> 4, s = sinLerp(mark.dir * 4096) >> 4;
    for (int j = 0; j < MARK_SIZE; j++)
        for (int i = 0; i < MARK_SIZE; i++) {
            uint8_t *o = &box[(mark.y - MARK_R + j - y0) * w + mark.x - MARK_R + i - x0];
            if (restore) {
                *o = mark.under[j][i];
                continue;
            }
            mark.under[j][i] = *o;
            int v = mark_dot((i - MARK_R) * 16, (j - MARK_R) * 16, c, s);
            if (v)
                *o = (uint8_t)v;
        }
}

// once per DS frame, after map_live; fresh: the map was drawn anew
static void map_marker(int fresh)
{
    static uint8_t box[(2 * MARK_SIZE + 2) * (2 * MARK_SIZE)] __attribute__((aligned(4)));
    if (fresh)
        mark.on = 0;
    static int32_t was_x, was_z;
    static int was_dir, was_key;
    int dir = ((player.dir + 2048) & 32767) >> 12, key = mapv.drawn << 8 ^ mapv.shown_page << 16 ^ mapv.hint << 24 ^ cur_room;
    if (!fresh && player.x == was_x && player.z == was_z && dir == was_dir && key == was_key)
        return; // nothing has moved
    was_x = player.x, was_z = player.z, was_dir = dir, was_key = key;
    int x = 0, y = 0, on = menu_upper_at(0, 0) && mark_place(&x, &y);
    if (on) { // the whole square stays between the head line and the subtitles
        x = x < MARK_R ? MARK_R : x > 255 - MARK_R ? 255 - MARK_R : x;
        y = y < MAP_HEAD + MARK_R ? MAP_HEAD + MARK_R : y > MENU_SUB_Y - 1 - MARK_R ? MENU_SUB_Y - 1 - MARK_R : y;
    }
    if (on == mark.on && (!on || (x == mark.x && y == mark.y && dir == mark.dir)))
        return;
    if (mark.on && !(on && abs(x - mark.x) <= MARK_SIZE && abs(y - mark.y) < MARK_SIZE)) { // away from there
        int x0 = (mark.x - MARK_R) & ~1, y0 = mark.y - MARK_R;
        mark_copy(x0, y0, MARK_SIZE + 1, MARK_SIZE, box, 0);
        mark_square(box, MARK_SIZE + 1, x0, y0, 1);
        mark_copy(x0, y0, MARK_SIZE + 1, MARK_SIZE, box, 1);
        mark.on = 0;
    }
    if (!on)
        return;
    // the old and the new place in one go: no frame without it
    int ox = mark.on ? mark.x : x, oy = mark.on ? mark.y : y;
    int x0 = ((x < ox ? x : ox) - MARK_R) & ~1, y0 = (y < oy ? y : oy) - MARK_R;
    int w = ((x > ox ? x : ox) + MARK_R + 2 - x0) & ~1, h = (y > oy ? y : oy) + MARK_R + 1 - y0;
    mark_copy(x0, y0, w, h, box, 0);
    if (mark.on)
        mark_square(box, w, x0, y0, 1);
    mark.x = x, mark.y = y, mark.dir = dir, mark.on = 1;
    mark_square(box, w, x0, y0, 0);
    mark_copy(x0, y0, w, h, box, 1);
}

// st_map_hint (rooms 301, 304, 30B and 603): the PS1 opens the status screen on the map of another
// floor, where the room to go to blinks, known or not (0x8006ab98, rooms 0x800a1b6c). The map is
// always there on the DS: it turns to that page for a while; Y or a door ends it.
#define HINT_FRAMES (12 * 60)
#define SND_MAP_HINT 0x2B       // these four rooms have it
static const struct { uint8_t page, room; } map_hints[5] = { { 5, 0x16 }, { 3, 0x1A }, { 5, 0x1A }, { 16, 0x07 }, { 3, 0x08 } };
void game_map_hint(int n)
{
    if (n < 1 || n > 4)
        return;
    mapv.hint = n;
    mapv.hint_frame = 0;
}

// once per DS frame; redraw: the screen was drawn over
// true: the picture was drawn anew
static int map_live(int redraw)
{
    int page = map_page(cur_stage - 1, cur_room);
    if (page < 0 || page >= MAP_PAGES)
        return redraw;
    if (cur_stage != mapv.stage || cur_room != mapv.room || mapv.shown_page < 0) {
        mapv.stage = cur_stage; // a new room: its own page again
        mapv.room = cur_room;
        mapv.shown_page = page;
        mapv.off = 0;
        mapv.hint = 0;
    } else if (page != mapv.own && mapv.shown_page == mapv.own) {
        mapv.shown_page = page; // the stairs of a room with a page per floor
    }
    mapv.own = page;
    if (mapv.hint) {
        if (mapv.hint_frame % 80 == 0 && mapv.hint_frame < 240)
            room_sound(SND_MAP_HINT);
        mapv.shown_page = map_hints[mapv.hint].page;
        if (++mapv.hint_frame > HINT_FRAMES || ((keysDown() & KEY_Y) && !menu_has_focus() && !menu_message_open())) {
            mapv.hint = 0;
            mapv.shown_page = page;
        }
    } else if ((keysDown() & KEY_Y) && !menu_has_focus() && !menu_message_open() && !term.active) {
        // the next page with a visited room or its map found
        for (int k = 1; k < MAP_PAGES; k++) {
            int p = (mapv.shown_page + k) % MAP_PAGES;
            if (map_seen[p] || p == page || (mapv.found_known && flag_get(FLAGS_MAP_FOUND, mapv.found_bits[p]))) {
                mapv.shown_page = p;
                game_menu_sound(4);
                break;
            }
        }
    }
    int show = mapv.shown_page;
    if (mapv.off && !redraw)
        return 0;
    mapv.off = !map_load(show); // no room for it: not every frame again
    if (mapv.off)
        return redraw;
    // the current room blinks, with the player's marker in it (map_marker)
    int here = mapv.hint ? map_piece(show, map_hints[mapv.hint].room) : show == page ? map_piece(page, cur_room) : -1;
    uint32_t key = (uint32_t)show << 26 ^ (uint32_t)(here & 31) << 21 ^ map_seen[show] * 2654435761u ^
                   (uint32_t)flag_get(FLAGS_MAP_FOUND, mapv.found) << 20;
    int fresh = redraw || key != mapv.key;
    if (fresh) {
        map_draw(show, here);
        mapv.key = key;
    }
    if (!(++mapv.frame & 15) || fresh)
        map_palette((mapv.frame >> 4) & 1);
    return fresh;
}

// L on the status screen: the documents found so far
static void open_files(void)
{
    const char *lines[NUM_FILES];
    int which[NUM_FILES], n = 0;
    for (int k = 0; k < NUM_FILES; k++)
        if (files_found & (1u << k)) {
            lines[n] = item_name(FIRST_FILE + k);
            which[n++] = k;
        }
    if (!n) {
        game_show_message("There are no files yet.");
        return;
    }
    for (int c = n - 1; (c = menu_choose("Files\nA: read     B: back", lines, n, c, 1, choice_frame)) >= 0;) // from the last one; B leaves
        show_file(which[c]);
}

static int any_save(void)
{
    if (!save_read(saves))
        return 0;
    for (int i = 0; i < SAVE_SLOTS; i++)
        if (saves[i].used)
            return 1;
    return 0;
}

static int save_claire(const SaveSlot *s) { return claire_type(s->player_type) || s->player_type == PLAYER_SHERRY; }

// the lines of the slot list; empty slots only when saving
static int pick_slot(const char *title, int saving)
{
    static char text[SAVE_SLOTS][40];
    const char *lines[SAVE_SLOTS];
    for (int i = 0; i < SAVE_SLOTS; i++) {
        const SaveSlot *s = &saves[i];
        if (s->used && !s->saves && (s->player_type == PLAYER_HUNK || s->player_type == PLAYER_TOFU)) // entry 17
            snprintf(text[i], sizeof(text[i]), "%2d %s  4TH SURVIVOR", i + 1, s->player_type == PLAYER_HUNK ? "HUNK" : "TOFU");
        else if (s->used && !s->saves) // the clear data (its names in MEM_CARD.BIN, 0x801c2da8 entries 15, 16)
            snprintf(text[i], sizeof(text[i]), "%2d %s  SCENARIO %s", i + 1, save_claire(s) ? "CLAIRE" : "LEON",
                     s->room == START_B_ROOM ? "2ND" : "1ST");
        else if (s->used)
            snprintf(text[i], sizeof(text[i]), save_claire(s) ? "%2d CLAIRE ROOM %d%02X SAVE %u" : "%2d LEON  ROOM %d%02X  SAVE %u",
                     i + 1, s->stage, s->room, (unsigned)s->saves); // at most 28 characters
        else
            snprintf(text[i], sizeof(text[i]), "%2d --- NO DATA ---", i + 1);
        lines[i] = text[i];
    }
    for (;;) {
        int n = menu_choose(title, lines, SAVE_SLOTS, last_slot, 1, choice_frame);
        if (n < 0 || saving || saves[n].used)
            return n;
    }
}

// The game as it is now into a slot
static void save_fill(SaveSlot *s, int stage, int id, int cam)
{
    memset(s, 0, sizeof(*s));
    s->used = 1;
    s->stage = (uint8_t)stage;
    s->room = (uint8_t)id;
    s->cam = (uint8_t)cam;
    s->saves = save_count;
    s->play_frames = play_frames();
    s->sprays = sprays_used;
    s->hp = player.hp;
    s->poison = player.poison;
    s->partner_hp = (int16_t)enemy_partner_hp();
    s->partner_poison = (uint8_t)enemy_partner_poisoned();
    s->player_type = player.type;
    s->stash = player_stash;
    s->x = player.x;
    s->y = player.y;
    s->z = player.z;
    s->dir = player.dir;
    s->saved_once = player.saved_once;
    s->equipped = (int8_t)inventory_equipped;
    memcpy(s->inventory, inventory, sizeof(s->inventory));
    memcpy(s->more, inventory + INV_PLAIN, sizeof(s->more));
    memcpy(s->box, item_box, sizeof(s->box));
    s->files = files_found;
    memcpy(s->map_seen, map_seen, sizeof(s->map_seen));
    memcpy(s->locks, lock_open, sizeof(s->locks));
    script_state_get(s->script);
    s->bgm_saved = music_table_get(s->bgm, sizeof(s->bgm)) > 0;
    s->rounds = rounds;
}

// The clear data (ENDING.BIN step 7, FUN_8011c1bc): the start of the other
// scenario with the special weapons in the item box from its third slot on, to
// be saved without a ribbon, for the other character (after Leon A Claire B, on the PS1 on disc 2);
// without Claire's data it is Leon's other scenario. EASY stays EASY.
// Steps 10 and 13 save one for an extra mode the same way (extra_type).
// Its mark in the slot is that it was never saved at a typewriter (saves 0).
static void clear_data(int weapons)
{
    static const char *const yes_no[] = { "YES", "NO" }, *const again[] = { "OK" };
    if (!save_available())
        return;
    int next_rounds = extra_type ? 0 : rounds; // new_game_state starts anew
    static char other[80];
    snprintf(other, sizeof(other), "Clear data: %s, Scenario %s. Save to which file?", claire_chosen ? "CLAIRE" : "LEON",
             scenario_b_chosen ? "2nd" : "1st");
    const char *title = extra_type == PLAYER_HUNK ? "Clear data: The 4th Survivor. Save to which file?"
                        : extra_type              ? "Clear data: The To-fu Survivor. Save to which file?"
                                                  : other;
    for (;;) {
        save_read(saves);
        int n = pick_slot(title, 1);
        if (n < 0) {
            if (menu_choose("Go on without saving the clear data?", yes_no, 2, 1, 1, choice_frame) == 0)
                break;
            continue;
        }
        new_game_state();
        int box = 2;
        if (weapons & REWARD_SMG)
            item_box[box++] = (InvSlot){ 0x0F, ENDLESS };
        if (weapons & REWARD_ROCKET)
            item_box[box++] = (InvSlot){ 0x11, ENDLESS };
        if (weapons & REWARD_GATLING)
            item_box[box++] = (InvSlot){ 0x12, 1 };
        rounds = (uint8_t)next_rounds;
        for (int i = 0; !extra_type && i < 64; i++)
            flag_set(0x1D, i, carried[i >> 3] >> (i & 7) & 1);
        player.y = 0;
        if (extra_type) {
            player.x = EXTRA_X;
            player.z = EXTRA_Z;
            player.dir = EXTRA_DIR;
            save_fill(&saves[n], EXTRA_STAGE, EXTRA_ROOM, EXTRA_CAM);
        } else {
            player.x = scenario_b_chosen ? START_B_X : START_X;
            player.z = scenario_b_chosen ? START_B_Z : START_Z;
            player.dir = scenario_b_chosen ? START_B_DIR : START_DIR;
            save_fill(&saves[n], START_STAGE, scenario_b_chosen ? START_B_ROOM : START_ROOM, START_CAM);
        }
        last_slot = n;
        if (save_write(saves))
            break;
        menu_choose("The game could not be saved.", again, 1, 0, 1, choice_frame);
    }
}

// a typewriter (AOT type 9): uses up an ink ribbon to save
#define ITEM_INK_RIBBON 0x1E
static void use_typewriter(void)
{
    int ribbon = -1;
    for (int i = 0; i < inventory_slots(); i++)
        if (inventory[i].item == ITEM_INK_RIBBON && inventory[i].count)
            ribbon = i;
    int debug = ribbon < 0 && (keysHeld() & KEY_L); // debug: L + A saves without a ribbon
    if (ribbon < 0 && !debug) {
        game_show_message("It's an old typewriter. If I had an Ink Ribbon, I could save my progress...");
        return;
    }
    static const char *const yes_no[] = { "YES", "NO" };
    if (menu_choose("It's an old typewriter. You can save your progress with this. Will you use the "
                    "Ink Ribbon?", yes_no, 2, 0, 1, choice_frame) != 0)
        return;
    if (!save_available()) {
        game_show_message("There is no SD card: the game cannot be saved. (melonDS: enable DLDI in the emulator settings.)");
        return;
    }
    save_read(saves);
    int n = pick_slot("Save to which file?", 1);
    if (n < 0)
        return;
    save_count++;
    InvSlot before[INV_SLOTS];
    int in_hand = inventory_equipped;
    memcpy(before, inventory, sizeof(before));
    if (ribbon >= 0 && --inventory[ribbon].count == 0) // the ribbon used is gone before the state is kept
        inventory_clear(ribbon);
    save_fill(&saves[n], cur_stage, cur_room, cur_cam);
    last_slot = n;
    if (!save_write(saves)) {
        memcpy(inventory, before, sizeof(before)); // nothing saved: the ribbon is kept
        inventory_equipped = in_hand;
        save_count--;
        game_show_message("The game could not be saved.");
        return;
    }
    game_show_message("Your progress was saved.");
}

static void load_game(int n)
{
    const SaveSlot *s = &saves[n];
    memset(&die, 0, sizeof(die));
    script_state_set(s->script);
    system_flags(); // saves from before it was set
    if (flag_get(0, 0x1A))
        flag_set(1, 5, 1); // the same choice in the PS1's game flags (0x801c201c)
    rounds = s->rounds;
    music_table_reset(flag_get(FLAG_EXTRA_MODE) ? 2 : flag_get(1, 1));
    if (s->bgm_saved) // saves from before version 2 keep the starting table
        music_table_put(s->bgm, sizeof(s->bgm));
    memcpy(lock_open, s->locks, sizeof(lock_open));
    for (int i = 0; i < 0x40; i++) // saves from before the locks were flags too
        if (lock_open[i])
            flag_set(FLAGS_LOCKS, i, 1);
    memcpy(inventory, s->inventory, sizeof(s->inventory));
    memcpy(inventory + INV_PLAIN, s->more, sizeof(s->more)); // empty in saves from before version 9
    memcpy(item_box, s->box, sizeof(item_box));
    files_found = s->files;
    memcpy(map_seen, s->map_seen, sizeof(map_seen));
    inventory_equipped = s->equipped;
    pending_item = 0;
    inventory_repair();
    // Builds before sce_item_get played Marvin's scene (room 202, picked flag
    // 5) without handing over the card key: give it now, unless the hall
    // terminal has had it already (4:0x46).
    int card = inventory_has(ITEM_BLUE_CARD_KEY);
    for (int i = 0; i < BOX_SLOTS; i++)
        card |= item_box[i].item == ITEM_BLUE_CARD_KEY;
    if (flag_get(FLAGS_ITEM_PICKED, 5) && !flag_get(4, 0x46) && !card && !store_item(ITEM_BLUE_CARD_KEY, 1)) {
        pending_item = ITEM_BLUE_CARD_KEY; // no room at all: as soon as there is some
        pending_count = 1;
    }
    save_count = s->saves;
    play_base = s->play_frames;
    play_start = tickGetCount();
    sprays_used = s->sprays;
    last_slot = n;
    player.state = ST_IDLE;
    player.hp = s->hp;
    player.poison = s->poison;
    game_of(save_claire(s));
    player.type = s->player_type; // 0 in saves from before version 8: Leon was played throughout
    player_stash = s->stash;
    enemy_partner_hp_set(s->partner_hp, s->partner_poison);
    player.poison_tick = 30;
    player.saved_once = s->saved_once;
    player.aim_target = -1;
    script_set_var(VAR_ROOM_OLD, 255); // 0x80194114: he came through no door
    enter_room(s->stage, s->room, s->x, s->y, s->z, s->dir, s->cam);
    if (!room.data)
        fatal("the saved room is missing");
    first_camera();
    objects_ready = 1;
    upload_objects();
    fade(-1);
}

// At the start and after Leon died: a new game, or one from re2ds.sav
// The PS1 title screen (tools/title2ds.py: title/press.bin, load.bin, new.bin,
// option.bin) on the lower screen: PRESS ANY BUTTON, then LOAD GAME / NEW GAME /
// OPTION with up / down, A or START to choose. LOAD GAME without saves stays.
static void show_title(const char *name)
{
    char path[32];
    snprintf(path, sizeof(path), "nitro:/title/%s.bin", name);
    BgHeader *bg = asset_load(path, NULL);
    if (!bg || bg->magic != BG_MAGIC) {
        asset_free(bg);
        return;
    }
    decompress(bg + 1, bg_ram, LZ77);
    DC_FlushRange(bg_ram, BG_BYTES);
    swiWaitForVBlank();
    dmaCopy(bg_ram, BG_GFX, BG_BYTES);
    for (int i = 1; i < 256; i++)
        BG_PALETTE[i] = bg->palette[i];
    asset_free(bg);
}

static int skip_movies;               // SELECT held at start: no title movie, no opening

// After NEW GAME the PS1 asks NORMAL / EASY (TITLE.BIN 0x80191084: left /
// right, the choice red). EASY sets 0x800c77b4 bit 0x20 (flag 0:0x1a): the
// enemies other than zombies get less health. 1 = chosen, 0 = B (back).
static int difficulty_screen(void)
{
    int sel = 0, shown = -1;
    for (;;) {
        if (sel != shown) {
            show_title(sel ? "easy" : "normal");
            shown = sel;
        }
        swiWaitForVBlank();
        scanKeys();
        uint32_t down = keysDown();
        if (down & (KEY_LEFT | KEY_RIGHT | KEY_UP | KEY_DOWN)) {
            sel ^= 1;
            game_menu_sound(4);
        } else if (down & (KEY_A | KEY_START)) {
            game_menu_sound(6);
            easy_chosen = sel;
            return 1;
        } else if (down & KEY_B) {
            game_menu_sound(5);
            return 0;
        }
    }
}

static void title_frame(void)
{
    swiWaitForVBlank();
    music_frame();
}

static void title_sounds(int on)
{
    if (on && !title_bank) {
        title_bank = sound_bank_load("nitro:/sound/core11.bin"); // 0x80190118: 17 of table 0x800a0118
    } else if (!on) {
        sound_bank_free(title_bank); // breaks off what still sounds of it
        title_bank = NULL;
    }
}

// LOAD GAME and a new game's start (0x801909b4, 0x80191b98): the announcer, a white flash of 16
// frames, then 252 to black, as long as he speaks. Any button ends it here.
static void title_leave(const char *picture)
{
    uint32_t layers = REG_DISPCNT & (DISPLAY_BG0_ACTIVE | DISPLAY_SPR_ACTIVE);
    if (!title_bank)
        return;
    REG_DISPCNT &= ~(DISPLAY_BG0_ACTIVE | DISPLAY_SPR_ACTIVE);
    show_title(picture);
    sound_play_flat(title_bank, 0);
    for (int i = 0; i < 16 + 252; i++) {
        setBrightness(1, i < 16 ? 16 - i : -(i - 16) * 16 / 252);
        swiWaitForVBlank();
        scanKeys();
        if (i >= 16 && (keysDown() & (KEY_A | KEY_B | KEY_START | KEY_TOUCH)))
            break;
    }
    setBrightness(1, -16);
    REG_DISPCNT |= layers;
}

// PRESS ANY BUTTON, then LOAD GAME / NEW GAME / OPTION (TITLE.BIN 0x80190b80). Returns the line.
enum { TITLE_LOAD, TITLE_NEW, TITLE_OPTION };
static int title_screen(void)
{
    static const char *const pictures[] = { "load", "new", "option" };
    uint32_t layers = REG_DISPCNT & (DISPLAY_BG0_ACTIVE | DISPLAY_SPR_ACTIVE);
    REG_DISPCNT &= ~(DISPLAY_BG0_ACTIVE | DISPLAY_SPR_ACTIVE);
    bgShow(bg_id);
    title_sounds(1);
    show_title("press");
    setBrightness(1, 0);
    setBrightness(2, -16); // no map yet: the upper screen stays black
    menu_upper_clear();
    for (;;) { // PRESS ANY BUTTON
        swiWaitForVBlank();
        scanKeys();
        if (keysDown() & (KEY_A | KEY_B | KEY_START | KEY_X | KEY_Y | KEY_TOUCH))
            break;
    }
    game_menu_sound(6);
    int sel = any_save() ? TITLE_LOAD : TITLE_NEW, shown = -1;
    for (;;) {
        if (sel != shown) {
            show_title(pictures[sel]);
            shown = sel;
        }
        swiWaitForVBlank();
        scanKeys();
        uint32_t down = keysDown();
        if (((down & KEY_UP) && sel > TITLE_LOAD) || ((down & KEY_DOWN) && sel < TITLE_OPTION)) {
            sel += (down & KEY_UP) ? -1 : 1;
            game_menu_sound(4);
        } else if (down & (KEY_A | KEY_START)) {
            if (sel == TITLE_LOAD && !any_save()) {
                game_menu_sound(7); // nothing to load
                continue;
            }
            if (sel != TITLE_LOAD) // that has the announcer (title_leave)
                game_menu_sound(6);
            if (sel == TITLE_OPTION) { // 0x80191660
                int reset = options_run(title_frame);
                if (reset)
                    break;
                continue;
            }
            if (sel == TITLE_NEW && !difficulty_screen()) {
                shown = -1; // back to the menu
                continue;
            }
            break;
        }
    }
    setBrightness(1, -16); // the room fades in as after the movie
    REG_DISPCNT |= layers;
    return sel;
}

// The opening (Leon meets Claire, the tanker crash); B has its own (OPN2NDRL)
static void play_opening(int scenario_b)
{
    if (scenario_b) {
        if (!skip_movies)
            movie_play("opn2r");
    } else if (!skip_movies && !movie_play("opn1")) {
        movie_play("opn2");
    }
    movie_end();
    setBrightness(1, -16);
}

static void play_reset(void);
#ifdef ROOMTEST
// make ROOMTEST=1: a list of rooms with something to try, before the title screen (B goes there)
// and again with L + SELECT. A new game of Leon A, put down before the thing.
static const struct {
    const char *name;
    uint8_t stage, room, cam, item, amount; // item: what it takes
    int16_t x, z, dir;                      // dir: DS units
    uint8_t flags[3][2];                    // set to 1; { 0, 0 } none
    uint8_t floor, more;                    // more: a second item
} room_tests[] = {
    { "20B  Safe (2-2-3-6)", 2, 0x0B, 10, 0, 0, -11800, -13400, 24576, { { 0 } } },
    { "213  Power panel (80)", 2, 0x13, 4, 0, 0, -24200, -12800, 24576, { { 0 } } },
    { "112  Sliding shelves", 1, 0x12, 1, 0, 0, -19800, -25950, 16384, { { 4, 0x17 } } },
    { "208  Clothes (Special Key)", 2, 0x08, 0, 0x53, 1, -21095, -15462, 2992 * 8, { { 0 } } },
    { "214  Machine Gun / Side Pack", 2, 0x14, 2, 0, 0, -14955, -7216, 3072 * 8, { { 0 } } },
    { "115  Shotgun locker", 1, 0x15, 0, 0, 0, -25750, -23000, 16384, { { 4, 0x0F }, { 8, 0x14 }, { 4, 0x21 } } },
    { "201  Drawer (Small Key)", 2, 0x01, 4, 0x1F, 3, -25492, -18379, 24576, { { 0 } } },
    { "113  Drawer (Small Key)", 1, 0x13, 2, 0x1F, 3, -15025, -18487, 8192, { { 0 } } },
    { "10E  Drawer (open: Crank)", 1, 0x0E, 0, 0, 0, -25950, -15000, 8192, { { 0 } } },
    { "111  Stairs", 1, 0x11, 1, 0, 0, -26117, -25100, 24576, { { 4, 0x4A } }, 0 },
    { "116  Stairs", 1, 0x16, 1, 0, 0, -14700, -20553, 16384, { { 0 } }, 1 },
    { "304  Stairs", 3, 0x04, 1, 0, 0, -15900, -18905, 16384, { { 0 } }, 1 },
    { "701  Stairs", 7, 0x01, 2, 0, 0, -19899, -3700, 8192, { { 0 } }, 1 },
    { "603  Jump down (crate)", 6, 0x03, 0, 0, 0, -10500, -3000, 16384, { { 4, 0x6B } }, 3 },
    // the bosses, with a magnum; { 1, 1 }: Leon B
    { "500  Boss: the cable car", 5, 0x00, 0, 5, 100, -19720, -22800, 1200, { { 4, 0x6B } } },
    { "303  Boss: G adult", 3, 0x03, 5, 5, 100, -24972, -13739, 4416, { { 4, 0x37 } }, 3 },
    { "303  Boss: Birkin 1 (B)", 3, 0x03, 5, 5, 100, -24972, -13739, 4416, { { 4, 0x37 }, { 1, 1 } }, 3 },
    { "509  Boss: Birkin 2", 5, 0x09, 5, 5, 100, 13248, -16378, 27840, { { 4, 0x6B } }, 1 },
    { "509  Boss: Birkin 3 (B)", 5, 0x09, 5, 5, 100, 13248, -16378, 27840, { { 4, 0x6B }, { 1, 1 } }, 1 },
    { "617  Boss: Birkin 4 (lift)", 6, 0x17, 0, 5, 100, -13422, -26437, 24576, { { 4, 0x6B } } },
    { "702  Boss: Tyrant (2 plugs)", 7, 0x02, 0, 0x54, 1, -10020, -13773, 16544, { { 4, 0x6B }, { 1, 1 } }, 0, 0x55 },
    { "40A  Boss: alligator", 4, 0x0A, 8, 5, 100, -9093, -857, 16512, { { 4, 0x6B } }, 1 },
    { "613  Boss: moth", 6, 0x13, 0, 5, 100, -26300, -18000, 0, { { 4, 0x6B } } },
    { "60B  Ivys", 6, 0x0B, 4, 5, 100, -6682, -25145, 16192, { { 4, 0x6B } } },
};
#define ROOM_TESTS ((int)(sizeof(room_tests) / sizeof(room_tests[0])))

static int room_test(void) // 1: in a room, 0: to the title
{
    static int last;
    const char *names[ROOM_TESTS];
    for (int i = 0; i < ROOM_TESTS; i++)
        names[i] = room_tests[i].name;
    setBrightness(1, 0);
    setBrightness(2, 0);
    int n = menu_choose("ROOM TEST          B: title\nL + SELECT: back to this list", names, ROOM_TESTS, last,
                        1, choice_frame);
    if (n < 0)
        return 0;
    last = n;
    scenario_b_chosen = claire_chosen = extra_type = easy_chosen = 0;
    new_game_state();
    inventory[2] = (InvSlot){ 0x14, 120 }; // rounds
    inventory[3] = (InvSlot){ 0x23, 1 };   // a First Aid Spray
    if (room_tests[n].item)
        inventory[4] = (InvSlot){ room_tests[n].item, room_tests[n].amount };
    if (room_tests[n].more)
        inventory[5] = (InvSlot){ room_tests[n].more, 1 };
    for (int i = 0; i < 3; i++)
        if (room_tests[n].flags[i][0])
            flag_set(room_tests[n].flags[i][0], room_tests[n].flags[i][1], 1);
    setBrightness(1, -16); // the old picture while it loads; it fades in
    enter_room(room_tests[n].stage, room_tests[n].room, room_tests[n].x, room_tests[n].floor * FLOOR_HEIGHT,
               room_tests[n].z, room_tests[n].dir,
               room_tests[n].cam);
    new_game_room();
    return 1;
}
#endif

static void start_game(void)
{
    bars_level = 0; // 0x8002a6a0
    play_reset();
#ifdef ROOMTEST
    if (room_test())
        return;
#endif
    for (;;) {
        int line = title_screen();
        if (line == TITLE_OPTION) // RESET THE GAME?
            continue;
        if (line == TITLE_NEW) {
            static const char *const who[] = { "LEON", "CLAIRE" };
            static const char *const scenarios[][4] = { { "LEON A", "LEON B", "HUNK (debug)", "TO-FU (debug)" },
                                                        { "CLAIRE A", "CLAIRE B" } };
#ifdef DEBUG_HEAP
            int lines = 4; // the extra modes without having earned them, to test them
#else
            int lines = 2;
#endif
            int n, claire = 0;
            do { // the PS1: which disc is in the drive
                claire = claire_there() ? menu_choose("Who do you want to play?", who, 2, claire, 1, choice_frame) : 0;
                n = claire < 0 ? -1 : menu_choose("Which scenario?", scenarios[claire], claire ? 2 : lines, 0, 1, choice_frame);
            } while (n < 0 && claire >= 0 && claire_there());
            if (n < 0)
                continue;
            claire_chosen = claire;
            scenario_b_chosen = n > 0;
            extra_type = n == 2 ? PLAYER_HUNK : n == 3 ? PLAYER_TOFU : 0;
            if (extra_type)
                easy_chosen = 0; // there are none on EASY
            title_leave(easy_chosen ? "easy" : "normal");
            break;
        }
        title_leave("load");
        int n = pick_slot("Load which file?", 0);
        if (n >= 0) {
            title_sounds(0);
            // a clear data starts with it as well (OPENING.BIN 0x801bf734), but for the extra modes'
            game_of(save_claire(&saves[n]));
            if (!saves[n].saves && saves[n].stage != EXTRA_STAGE)
                play_opening(saves[n].room == START_B_ROOM);
            load_game(n);
            setBrightness(2, 0);
            return;
        }
    }
    title_sounds(0);
    game_of(!extra_type && claire_chosen);
    if (!extra_type)
        play_opening(scenario_b_chosen);
    setBrightness(2, 0);
    new_game();
    extra_type = 0;
}

// RESET THE GAME? YES in the options (0x800c77b4 bit 0x1000): the title screen
static void reset_game(void)
{
    voice_stop();
    music_stop();
    fade(1);
    start_game();
}

// ---------------------------------------------------------------- triggers
#define SND_LOCKED 0x16 // the room bank's sounds of the locks
#define SND_KEY 0x25
#define SND_UNLOCK 0x26
static int key_used;    // the key just used: does he need it any more? (0x8004dec0)
static int key_asking;  // "This key is useless now." is open

// The system messages 12.. of a locked door, by the key it wants (0x8004de58: item - 76)
static const char *locked_text(int key)
{
    switch (key) {
    case 0x59: return "It's locked.\fA spade is etched under\nthe key hole.";
    case 0x5A: return "It's locked.\fA diamond is etched under\nthe key hole.";
    case 0x5B: return "It's locked.\fA heart is etched under\nthe key hole.";
    case 0x5C: return "It's locked.\fA club is etched under\nthe key hole.";
    case 0x5F: return "It's locked.\fThe door is marked\nPower Room.";
    case 0x61: return "The door is opened with a\ncard key.";
    case 0x62: return "It's locked.\fIt's a keyhole for the\n\x01Master Key\x01.";
    }
    return "It's locked.";
}

// After "You have used the ...": a key comes with as many uses as it has doors; with the last
// one gone it can be thrown away.
static void key_step(void)
{
    if (key_asking) {
        if (!flag_get(11, 0x1F)) // yes
            inventory_use_one(key_asking);
        key_asking = 0;
        return;
    }
    for (int i = 0; i < inventory_slots(); i++)
        if (inventory[i].item == key_used) {
            if (inventory[i].count > 1) {
                inventory[i].count--;
            } else {
                key_asking = key_used;
                game_show_message("This key is useless now.\nDiscard?\v");
            }
            break;
        }
    key_used = 0;
}

// The locks are flags 0x1f:n on the PS1 (0x800cc630, n = id & 0x3F; 0x8004dd50), which scripts set
// and ask for as well (304 opens 114's and 20B's doors for the extra modes)
static int lock_opened(int id) { return lock_open[id & 0x7F] || flag_get(FLAGS_LOCKS, id & 0x3F); }
static void lock_set(int id)
{
    lock_open[id & 0x7F] = 1;
    flag_set(FLAGS_LOCKS, id & 0x3F, 1);
}

// A door only notes itself (0x8004de7c), from a script as from Leon: the rest of the frame still
// belongs to this room, the main loop changes it at the start of the next one (0x80025230).
static void use_door(const Aot *a)
{
    int key_id = a->data[15], key_type = a->data[16];

    if (player.on_object >= 0) // 0x8004dce8: not while he stands on an object
        return;
    if (flag_get(1, 0) && enemy_partner_afraid()) { // 0x8004dcfc, system message 8
        game_show_message("I can't leave\nSherry alone.");
        return;
    }
    // key id = 0x80 | lock number (shared by both sides of the door), key type
    // = item that opens it; 0xFE the side a door is unlocked from without one,
    // 0xFF the side it is only locked on (0x8004dcbc).
    if (key_id && !lock_opened(key_id)) {
        if (keysHeld() & KEY_L) {
            lock_set(key_id); // debug: L + A opens every lock
        } else if (key_type == 0xFE) {
            lock_set(key_id);
            room_sound(SND_UNLOCK);
            game_show_message("You unlocked it.");
            return;
        } else if (key_type == 0xFF) {
            room_sound(SND_LOCKED);
            game_show_message("It's locked from\ninside.");
            return;
        } else if (inventory_has(key_type)) {
            static char text[64];
            lock_set(key_id);
            key_used = key_type;
            room_sound(SND_KEY);
            snprintf(text, sizeof(text), "You have used the\n\x01%s\x01.", item_name(key_type));
            game_show_message(text);
            return;
        } else {
            room_sound(SND_LOCKED);
            game_show_message(locked_text(key_type));
            return;
        }
    }
    door_noted = *a;
}

static void change_room(void)
{
    const Aot door = door_noted; // the new room's scripts set AOTs of their own
    const uint8_t *d = door.data;
    int16_t nx = d[0] | d[1] << 8, ny = d[2] | d[3] << 8, nz = d[4] | d[5] << 8;
    int16_t ndir = d[6] | d[7] << 8;
    int stage = d[8] + 1, id = d[9], cam = d[10];
    int door_type = d[12], door_variant = d[13];
    door_noted.type = 0;

    // Door sequence (door.c): the PS1 loads the next room while the door
    // program of the door file plays; here the room
    // is loaded behind a black screen first, then the program runs.
    fade(1);
    // Before the new room's scripts run, as on the PS1 (0x800260a4): the room he leaves, and
    // Leon on the other side (400 and 403 ask for his floor)
    script_set_var(VAR_ROOM_OLD, cur_stage << 8 | cur_room);
    enter_room(stage, id, nx, ny, nz, ndir * 8, cam);
    first_camera();
    // byte 12 = door type; type t loads disc file 0xD7 + t (table 0x80092948),
    // whose sector (table 0x8009146c) is that of DOORtt.DO2 (checked: file
    // 0xD7 starts at LBA 0xBA41 = DOOR00)
    if (door_begin(door_type, door_variant)) {
        int no_leon = !door_texture(); // the new room's enemies fill the texture memory (405, 30B)
        if (no_leon) {
            glDeleteTextures(leon.header->num_pages, leon_tex);
            door_texture();
        }
        bgHide(bg_id);
        while (door_frame()) {
            scanKeys();
            if (keysDown() & KEY_B)
                break; // B skips the door (as on the DS's Resident Evil)
            swiWaitForVBlank();
            music_frame();
            voice_frame();
        }
        door_end();
        if (no_leon)
            upload_leon_textures();
        setBrightness(1, -16);
        bgShow(bg_id);
    }
    objects_ready = 1; // after the door: its texture needs room too
    upload_objects();
    fade(-1);
}

// An item (AOT handler 0x8004e02c): the PS1 opens the status screen as
// "item found" (0x800cd750 = 2) with the item's picture and asks "Will you
// take the <item>?" (the system message at 0x80098bf0, the name in the names'
// colour); taken only on YES, "You can't carry any more items." when the
// slots are full. Data byte 7 bit 0 makes Leon crouch for it first (player
// routine 6, pl_move_06 0x8003afe4: PLD animation 6 down, the question, the
// animation backwards up again; ST_PICKUP). The answer comes in flag 11:0x1F
// when the box closes. With system flag 0:0x19 ink ribbons come as 2.
static Aot *pickup;
static uint8_t crouch_phase;         // 0 down, 1 the question, 2 up
static void item_question(Aot *a);

// The object of an open drawer's item, in sight in every camera or off again (0x8004e95c, 0x8004ec64)
static void drawer_show(const Aot *it, int on)
{
    int n = it->data[6];
    if (n >= MAX_OBJECTS)
        return;
    if (on)
        objects[n].flags |= OBJ_ON | 0x10;
    else
        objects[n].flags &= ~(OBJ_ON | 0x10);
}

// SCE_DRAWER (0x8004e7d4, rooms 10E, 113, 115, 201): three u16: its
// lock (the doors' lock bits, below 0x80), the item AOT inside (at 0, 0), the
// camera that shows the desk. Locked: with the Small Key (item 0x1f,
// FUN_80064ba8(31)) the PS1 asks to use it, else "It's locked."; open: the
// drawer's sound (room sound 0x28), the camera, what is inside comes into
// sight (its object is off until then, OBJ_ATTR_OFF), 30 frames to look at it
// (0x8004ea5c), the item's question; then the camera Leon was in and the
// object off again. The key is used up.
#define ITEM_SMALL_KEY 0x1F
#define SND_DRAWER 0x28
static Aot *drawer_asking;           // "Will you use the Small Key?" is open
static int drawer_cam = -1;          // the camera to go back to after the drawer's item
#define DRAWER_LOOK 30
static int drawer_look;              // ticks until the question
static Aot *drawer_item;             // the item it is about

static void open_drawer(Aot *a);

static void drawer_step(void)
{
    Aot *a = drawer_asking;
    drawer_asking = NULL;
    if (flag_get(11, 0x1F)) // no
        return;
    flag_set(FLAGS_DRAWER, a->data[0], 1);
    if (inventory_has(ITEM_SMALL_KEY)) // Claire's lockpick is not used up
        inventory_use_one(ITEM_SMALL_KEY);
    open_drawer(a);
}

static void open_drawer(Aot *a)
{
    int slot = a->data[2] | a->data[3] << 8, cam = a->data[4] | a->data[5] << 8;
    Aot *it = slot < NUM_AOTS ? &aots[slot] : NULL;
    if (!it || !it->active || it->type != SCE_ITEM ||
        flag_get(flags_item_picked(), it->data[4] | it->data[5] << 8)) {
        game_show_message("There's nothing else in it.");
        return;
    }
    if (!flag_get(FLAGS_DRAWER, a->data[0]) && !flag_get(FLAGS_LOCKS, a->data[0] & 0x3F)) { // 10E's and 115's scripts open theirs
        int key = inventory_has(ITEM_SMALL_KEY);
        if (key || game_claire()) { // she has her lockpick in slot 10 (0x8004e8c0)
            drawer_asking = a;
            game_show_message(key ? "Will you use the\n\x01Small Key\x01?\v" : "Will you use the\n\x01Lockpick\x01?\v");
        } else {
            game_show_message("It's locked.");
        }
        return;
    }
    room_sound(SND_DRAWER);
    if (cam < room.header->num_cameras && cam != cur_cam) {
        drawer_cam = cur_cam;
        set_camera(cam);
    }
    drawer_show(it, 1);
    drawer_item = it;
    drawer_look = DRAWER_LOOK;
}

// While he looks into it everything else stands still
static void drawer_look_tick(void)
{
    if (!--drawer_look)
        item_question(drawer_item);
}

static void pickup_step(void)
{
    Aot *a = pickup;
    pickup = NULL;
    if (drawer_item) {
        drawer_show(drawer_item, 0);
        drawer_item = NULL;
    }
    if (drawer_cam >= 0) { // back from the desk's close-up
        set_camera(drawer_cam);
        drawer_cam = -1;
    }
    if (!a->active || flag_get(11, 0x1F))
        return; // no
    int item = a->data[0] | a->data[1] << 8, amount = a->data[2] | a->data[3] << 8;
    if (!inventory_add(item, amount)) {
        game_show_message(item_large(item) && inventory_free() == 1
                              ? "You need two item\nspaces to obtain\nthis item." // 0x80098c71
                              : "You can't carry any\nmore items.");
        return;
    }
    flag_set(flags_item_picked(), a->data[4] | a->data[5] << 8, 1);
    a->active = 0;
    game_object_hide(a->data[6]);
}

static void item_question(Aot *a)
{
    static char text[96];
    int item = a->data[0] | a->data[1] << 8;
    pickup = a;
    snprintf(text, sizeof(text), "Will you take the\n\x01%s\x01?\v", item_name(item));
    game_show_message(text);
    menu_picture(item);
}

static void trigger(Aot *a)
{
    static char text[96];
    switch (a->type) {
    case SCE_TERMINAL:
        terminal_start(a);
        break;
    case SCE_DOOR:
        use_door(a);
        break;
    case SCE_ITEM: {
        int item = a->data[0] | a->data[1] << 8, amount = a->data[2] | a->data[3] << 8;
        int picked = a->data[4] | a->data[5] << 8;
        if (item >= FIRST_FILE && item < FIRST_FILE + NUM_FILES) {
            // a document: read at once, then kept in the files (L on the status screen)
            files_found |= 1u << (item - FIRST_FILE);
            flag_set(flags_item_picked(), picked, 1);
            a->active = 0;
            game_object_hide(a->data[6]);
            show_file(item - FIRST_FILE);
            snprintf(text, sizeof(text), "You found the %s. (Status screen: L)", item_name(item));
            game_show_message(text);
            break;
        }
        (void)amount;
        if (flag_get(0, 0x19) && item == 0x1E) { // 0x8004e05c
            a->data[2] = 2;
            a->data[3] = 0;
        }
        if ((a->data[7] & 1) && player.state < ST_CLIMB) {
            player.state = ST_PICKUP;
            player.set = &leon;
            player.anim = PLD_CROUCH;
            player.key = 0;
            crouch_for = a;
            crouch_phase = 0;
            break;
        }
        item_question(a);
        break;
    }
    case SCE_MESSAGE: {
        const char *m = room_message(&room, a->data[0]);
        if (m && *m)
            game_show_message(m);
        break;
    }
    case SCE_EVENT: // 0x8004e128: not while flag 2:6 is set
        if (a->data[2] == 0x18 && !flag_get(2, 6)) // gosub
            script_start_event(a->data[3]);
        break;
    case SCE_SAVE:
        use_typewriter();
        break;
    case SCE_ITEMBOX:
        menu_item_box(item_box, BOX_SLOTS, choice_frame);
        break;
    case SCE_STATUS: // 0x8004e794: the status screen, to USE something here
        menu_focus(1);
        break;
    case SCE_DRAWER:
        open_drawer(a);
        break;
    default:
        break;
    }
}

// aot_on (scd_op_47): the AOT's handler, as if Leon had used it. The room changes when all scripts
// had their turn (use_door): 410 and 505 set flags behind a door.
void game_aot_on(int n)
{
    if (n >= 0 && n < NUM_AOTS && aots[n].type)
        trigger(&aots[n]);
}

// The start of a PS1 frame: the noted door, then the scripts - in the new room the second time then.
static void scripts_and_doors(void)
{
    if (door_noted.type)
        change_room();
    script_tick();
    if (door_noted.type) { // a script's: nothing moves any more in this room (0x800c77d8 |= 0xff000000)
        change_room();
        script_tick();
    }
}

// SCE_DAMAGE (0x8004e61c): once per hit lock (obj+0x1d3 & 0x80; here while
// he is hurt) the area takes data[2] HP and hurts him with kind data[0],
// pushed at 200 away from its middle (FUN_80014e4c from the centre, 0x144 =
// 200). Room 100's fires are such areas with 0 damage: they only push.
static void aot_damage(const Aot *a)
{
    if (player.state >= ST_HURT)
        return;
    int damage = a->data[2] | a->data[3] << 8, kind = a->data[0];
    int32_t cx = 0, cz = 0;
    for (int k = 0; k < 4; k++) {
        cx += a->x[k];
        cz += a->z[k];
    }
    cx /= 4;
    cz /= 4;
    player.hp -= damage;
    if (player.hp < 0) {
        game_player_killed();
        return;
    }
    game_player_hurt(kind > 2 ? 0 : kind);
    player.hurt_angled = 1;
    player.hurt_angle = (int16_t)((int)(atan2f((float)-(player.z - cz), (float)(player.x - cx)) * 32768.0f / 6.2831853f) & 32767);
}

// Triggers without AOT_SAT_MANUAL fire when Leon walks into them; manual ones
// need A while Leon faces the area.
// SCE_FLAG_CHG (type 6) works every frame like the PS1's AOT loop
// (0x8004d9c0): SAT 0x40 with Leon in the area sets variable 1 to its
// number, else SAT 0x20 with the point before him in it variable 0; then the
// flag is set. The item AOTs set flag 10:item - what the status screen lets
// him USE there (rooms 108, 10B, 206, 20D, 403 ...).
#define AOT_SAT_HERE 0x40
// scene: a script holds the controls (2:7). The PS1 looks at the areas then as well (0x8004eddc);
// here only at the doors a script walks him into (the lift of 601: event 2).
static void check_aots(uint32_t pressed, int scene)
{
    int floor = player_floor();
    int32_t px = player.x + ((DOOR_REACH * cosLerp(player.dir)) >> 12);
    int32_t pz = player.z - ((DOOR_REACH * sinLerp(player.dir)) >> 12);
    Aot *around = NULL;
    if (!scene)
        near_aot = NULL;
    for (int i = 0; i < NUM_AOTS; i++) {
        Aot *a = &aots[i];
        if (!a->active || !(a->sat & AOT_SAT_PLAYER) || (a->floor != 255 && a->floor != floor))
            continue;
        if (scene && (a->type != SCE_DOOR || (a->sat & AOT_SAT_MANUAL)))
            continue;
        int inside = in_aot(a, player.x, player.z);
        if (a->type && !(a->sat & AOT_SAT_MANUAL) && (a->sat & AOT_SAT_HERE) && inside)
            player.zone = (uint8_t)i;
        if (a->type == SCE_FLAG_CHG || a->type == SCE_WATER || a->type == SCE_DAMAGE) {
            int var = (a->sat & AOT_SAT_HERE) && inside ? VAR_AOT_HERE
                    : (a->sat & AOT_SAT_FRONT) && in_aot(a, px, pz) ? VAR_AOT_FRONT : -1;
            if (var < 0 || ((a->sat & AOT_SAT_MANUAL) && !(pressed & KEY_A)))
                continue;
            script_set_var(var, i);
            if (a->type == SCE_FLAG_CHG)
                flag_set(a->data[0] | a->data[1] << 8, a->data[2] | a->data[3] << 8, a->data[4] | a->data[5] << 8);
            else if (a->type == SCE_WATER)
                player.water = (int16_t)(a->data[0] | a->data[1] << 8);
            else
                aot_damage(a);
            continue;
        }
        if (!(a->sat & AOT_SAT_MANUAL)) {
            int entered = inside && !a->inside;
            a->inside = inside;
            if (entered) {
                trigger(a);
                return;
            }
            continue;
        }
        if (!a->type)
            continue; // switched off by aot_reset (0x8004db88)
        // the PS1 takes the first area that has the point before him (or him, SAT 0x40) in it
        if (((a->sat & AOT_SAT_FRONT) && in_aot(a, px, pz)) || ((a->sat & AOT_SAT_HERE) && inside)) {
            near_aot = a;
            if (pressed & KEY_A) {
                trigger(a);
                return;
            }
        } else if (inside && !around) {
            around = a;
        }
    }
    // DS: he need not face what he stands in, when there is nothing before him
    if (around && !near_aot) {
        near_aot = around;
        if (pressed & KEY_A)
            trigger(around);
    }
}

// ---------------------------------------------------------------- player
static void move_forward(int32_t dist)
{
    int32_t dx = (dist * cosLerp(player.dir)) >> 12;
    int32_t dz = -((dist * sinLerp(player.dir)) >> 12);
    if (!blocked(player.x, player.z, player.x + dx, player.z) &&
        !stopped_by_enemy(player.x, player.z, player.x + dx, player.z))
        player.x += dx;
    if (!blocked(player.x, player.z, player.x, player.z + dz) &&
        !stopped_by_enemy(player.x, player.z, player.x, player.z + dz))
        player.z += dz;
    update_height();
}


// ---------------------------------------------------------------- room objects: collision, pushing
// obj_model_set gives a room object a box (FUN_800349b0: its middle = the
// position + the offset, x and z swapped when it is turned a quarter, obj+0x76
// & 0x400). Every frame FUN_80033b10 (not with flag 2:4):
//   - pushes the enemies out of the boxes (here: game_blocked stops them),
//   - counts the objects Leon's box overlaps on his floor (FUN_80034a78 mode
//     2) and, with exactly one that he faces square on (FUN_80034fd0) and
//     that is OBJ_PUSHABLE, the ticks he walks against it (obj+0x144; only in
//     states 1 and 10). From the 6th on the object is put before him (mode
//     1): if it then touches a room box with flag 0x4000 on its floor
//     (FUN_80048e00), an enemy or another object (FUN_80034dd8) it goes back
//     and the count starts again; else 0x800c77d4 |= 0x2000, which takes
//     Leon from walking into state 10,
//   - a crate (type 2) that reaches a ledge - a box of shape 10 with flag
//     0x4000 - tips over it away from Leon and drops a floor (FUN_80034290),
//   - pushes Leon out of every box (mode 0), by the side he came from.
// Leon's own box: 450 to each side (obj+0x9a), 1800 high.
// State 10 (pl_move_0a 0x8003bf54): he turns to the nearest quarter, leans
// on with PLD move 7, then walks move 8 while up is held and the object
// gives way (room sound 4 on its key 1), and lets go with move 7 backwards
// (room sound 0).
#define CHAR_HALF body_half(450)
#define CHAR_HEIGHT 900
#define BOX_OBJECT 0x4000       // RoomBox.flag: stops the room objects
#define PLD_PUSH_START 7
#define PLD_PUSH 8
#define SND_PUSH 4
#define SND_PUSH_END 0

typedef struct {
    int32_t cx, cy, cz, hx, hy, hz;
} ObjBox;

static int object_box(int n, ObjBox *b)
{
    if (n < 0 || n >= MAX_OBJECTS || !objects[n].placed || !(objects[n].flags & OBJ_ON) ||
        (objects[n].flags & OBJ_NO_BOX))
        return 0;
    int turned = (objects[n].dir[1] & 0x400) != 0;
    b->hx = objects[n].box_half[turned ? 2 : 0];
    b->hz = objects[n].box_half[turned ? 0 : 2];
    b->hy = objects[n].box_half[1];
    b->cx = objects[n].pos[0] + objects[n].box_ofs[turned ? 2 : 0];
    b->cy = objects[n].pos[1] + objects[n].box_ofs[1];
    b->cz = objects[n].pos[2] + objects[n].box_ofs[turned ? 0 : 2];
    return 1;
}

static int32_t iabs32(int32_t v) { return v < 0 ? -v : v; }

// a character's box at (x, y, z) against the object's (FUN_80034a78)
static int object_touches(const ObjBox *b, int32_t x, int32_t y, int32_t z, int32_t half)
{
    int32_t dy = b->cy - (y - CHAR_HEIGHT), ty = CHAR_HEIGHT + b->hy;
    return iabs32(b->cx - x) <= half + b->hx && iabs32(b->cz - z) <= half + b->hz && dy >= -ty && dy < ty;
}

// Stops a step of an enemy or of Leon's partner into an object (the PS1
// pushes them out again): only deeper in counts, as with the room's boxes.
static int object_blocks(int32_t from_x, int32_t from_z, int32_t x, int32_t z, int32_t y)
{
    ObjBox b;
    for (int n = 0; n < MAX_OBJECTS; n++) {
        if (!object_box(n, &b) || !object_touches(&b, x, y, z, PLAYER_RADIUS))
            continue;
        if (!object_touches(&b, from_x, y, from_z, PLAYER_RADIUS))
            return 1;
        int32_t before = iabs32(b.cx - from_x) > iabs32(b.cz - from_z) ? iabs32(b.cx - from_x) : iabs32(b.cz - from_z);
        int32_t now = iabs32(b.cx - x) > iabs32(b.cz - z) ? iabs32(b.cx - x) : iabs32(b.cz - z);
        if (now < before)
            return 1;
    }
    return 0;
}

// FUN_80034fd0: Leon stands at one of its sides and the point 1.2 times his
// half width + 128 before him lies in the object
static int object_faced(int n, const ObjBox *b, int reach, int own)
{
    int32_t fx = player.x + ((reach * cosLerp(player.dir)) >> 12);
    int32_t fz = player.z - ((reach * sinLerp(player.dir)) >> 12);
    int32_t ax = b->hx - 128, az = b->hz - 128;
    int32_t dx = objects[n].pos[0] - player.x, dz = objects[n].pos[2] - player.z;
    if (iabs32(dx) > ax && iabs32(dz) > az)
        return 0;
    int32_t px, pz;
    if (iabs32(dz) < iabs32(dx)) { // at its x side
        px = fx - b->cx;
        pz = player.z - b->cz;
        az += own;
    } else {
        px = player.x - b->cx;
        pz = fz - b->cz;
        ax += own;
    }
    return iabs32(px) <= ax && iabs32(pz) <= az;
}

// FUN_80034a78 mode 0: Leon out of the box, to the side he came from
static void object_push_player(const ObjBox *b)
{
    if (!object_touches(b, player.x, player.y, player.z, CHAR_HALF))
        return;
    int32_t tx = CHAR_HALF + b->hx + 1, tz = CHAR_HALF + b->hz + 1;
    if (iabs32(b->cx - player.prev_x) >= tx)
        player.x = player.x - player.prev_x >= 0 ? b->cx - tx : b->cx + tx;
    else if (iabs32(b->cz - player.prev_z) >= tz)
        player.z = player.z - player.prev_z >= 0 ? b->cz - tz : b->cz + tz;
    else if ((int64_t)iabs32(b->cz - player.z) * tx < (int64_t)iabs32(b->cx - player.x) * tz)
        player.x = b->cx - player.x < 0 ? b->cx + tx : b->cx - tx;
    else
        player.z = b->cz - player.z < 0 ? b->cz + tz : b->cz - tz;
}

// mode 1: the object out of Leon's box, before him
static void object_push_away(int n, const ObjBox *b)
{
    int32_t tx = CHAR_HALF + b->hx + 1, tz = CHAR_HALF + b->hz + 1;
    int32_t cx = b->cx, cz = b->cz;
    if (iabs32(b->cx - player.prev_x) >= tx)
        cx = player.x - player.prev_x >= 0 ? player.x + tx : player.x - tx;
    else if (iabs32(b->cz - player.prev_z) >= tz)
        cz = player.z - player.prev_z >= 0 ? player.z + tz : player.z - tz;
    else if ((int64_t)iabs32(b->cz - player.z) * tx < (int64_t)iabs32(b->cx - player.x) * tz)
        cx = b->cx - player.x >= 0 ? player.x + tx : player.x - tx;
    else
        cz = b->cz - player.z >= 0 ? player.z + tz : player.z - tz;
    objects[n].pos[0] += cx - b->cx;
    objects[n].pos[2] += cz - b->cz;
}

// FUN_80048e00: the room's boxes for objects (flag 0x4000) on its floor that
// its box overlaps: 1 = a wall, 4 = a ledge (shape 10)
static int object_room_hits(int n, const ObjBox *b, int skip)
{
    if (objects[n].flags & OBJ_NO_WALLS)
        return 0;
    uint32_t floor_bit = 1u << object_floor(n);
    int hits = 0;
    for (int i = 0; i < room.header->num_boxes; i++) {
        const RoomBox *r = &room.boxes[i];
        if (!(r->flag & BOX_OBJECT) || (r->flag & skip) || !(r->floors & floor_bit))
            continue;
        if ((uint32_t)(b->cx + b->hx - r->x) >= (uint32_t)(r->w + 2 * b->hx) ||
            (uint32_t)(b->cz + b->hz - r->z) >= (uint32_t)(r->d + 2 * b->hz))
            continue;
        hits |= (r->flag & 15) == SHAPE_JUMP_DOWN ? 4 : 1;
    }
    return hits;
}

// FUN_80034dd8: another object's box in the way
static int object_hits_object(int n, const ObjBox *b)
{
    ObjBox o;
    for (int k = 0; k < MAX_OBJECTS; k++) {
        if (k == n || (objects[n].flags_hi & objects[k].flags_hi & OBJ_HI_APART) || !object_box(k, &o))
            continue;
        int32_t dy = b->cy - o.cy, ty = b->hy + o.hy;
        if (iabs32(b->cx - o.cx) <= b->hx + o.hx && iabs32(b->cz - o.cz) <= b->hz + o.hz && dy > -ty && dy < ty)
            return 1;
    }
    return 0;
}

// FUN_80034290: a crate tips over a ledge and drops to the floor below. It
// slides on at 13, 26, ... a tick, turning a quarter with its turn growing
// by 8, sinks a third of its speed for 12 ticks and then falls (160 more a
// tick); landed it bounces once (30 up and down).
static void object_fall_tick(int n)
{
    int dx = objects[n].fall_dx, dz = objects[n].fall_dz;
    switch (objects[n].fall) {
    case 1:
        objects[n].fall_speed = 13;
        objects[n].fall_accel = 13;
        objects[n].fall_turn = 0;
        objects[n].fall_angle = 0;
        objects[n].fall_y = 0;
        objects[n].fall_t = 0;
        objects[n].fall_ground = objects[n].pos[1] + LEVEL_HEIGHT;
        objects[n].fall = 2;
        // fall through
    case 2: {
        objects[n].pos[0] += objects[n].fall_speed * dx;
        objects[n].pos[2] += objects[n].fall_speed * dz;
        if (objects[n].fall_angle < 1024) {
            int turn = objects[n].fall_turn;
            objects[n].fall_angle += turn;
            if (objects[n].fall_angle > 1024)
                turn += 1024 - objects[n].fall_angle;
            objects[n].tilt[0] -= turn * dz; // about x for a fall along z, about z along x
            objects[n].tilt[1] += turn * dx;
        }
        objects[n].fall_turn += 8;
        objects[n].fall_speed += objects[n].fall_accel;
        if (++objects[n].fall_t < 13) {
            objects[n].pos[1] += objects[n].fall_speed / 3;
            break;
        }
        objects[n].fall_accel = 0;
        objects[n].pos[1] += objects[n].fall_y;
        objects[n].fall_y += 160;
        if (objects[n].pos[1] > objects[n].fall_ground) {
            objects[n].pos[1] = objects[n].fall_ground;
            objects[n].fall = 3;
            leon_sound(room_bank, SOUND_ECHO | (floor_sound() + 1));
        }
        break;
    }
    case 3:
    case 4: {
        int up = objects[n].fall == 3;
        objects[n].pos[1] += up ? -30 : 30;
        objects[n].pos[0] += 20 * dx;
        objects[n].pos[2] += 20 * dz;
        objects[n].fall = up ? 4 : 0;
        break;
    }
    }
}

// The AOTs a room object stands in (FUN_8004eddc runs the AOT loop for every
// object with SAT bit 2): its number goes to the object (member 9) and to
// variable 1, and an event starts - room 10C's statues on their plates.
#define AOT_SAT_OBJECT 0x04
static void objects_aots(void)
{
    for (int n = 0; n < MAX_OBJECTS; n++) {
        if (!objects[n].placed || !(objects[n].flags & OBJ_ON))
            continue;
        int floor = object_floor(n);
        for (int i = 0; i < NUM_AOTS; i++) {
            Aot *a = &aots[i];
            if (!a->active || !a->type || !(a->sat & AOT_SAT_OBJECT) || (a->sat & AOT_SAT_MANUAL) ||
                (a->floor != 255 && a->floor != floor))
                continue;
            if (!(a->sat & AOT_SAT_HERE) || !in_aot(a, objects[n].pos[0], objects[n].pos[2]))
                continue;
            script_set_var(VAR_AOT_HERE, i);
            int entered = objects[n].aot != i;
            objects[n].aot = i;
            // an event once on entry: every tick it filled the script threads (a statue on
            // the wrong plate of 10C) and the second statue's event found none free
            if (a->type == SCE_FLAG_CHG || (a->type == SCE_EVENT && entered))
                trigger(a);
            break; // the PS1 leaves the loop after the first handler
        }
    }
}

// The enemies' AOTs (SAT bit 1): the number of each one's last area goes to its member 9, which
// the room scripts compare: zombies at the gates of rooms 102 and 11D, those of 100 and 104 that
// are moved to where Leon comes along. SCE_FLAG_CHG works for them as for Leon (room 615).
#define AOT_SAT_ENEMY 0x02
static void enemies_aots(void)
{
    uint32_t any = 0;
    for (int i = 0; i < NUM_AOTS && i < 32; i++)
        if (aots[i].active && aots[i].type && (aots[i].sat & AOT_SAT_ENEMY) && (aots[i].sat & AOT_SAT_HERE) &&
            !(aots[i].sat & AOT_SAT_MANUAL))
            any |= 1u << i;
    if (!any)
        return;
    int x, y, z, on;
    for (int n = 0; n < 32; n++) {
        if (!enemy_member_get(n, 0, &on) || !on || !enemy_member_get(n, 0x0B, &x) ||
            !enemy_member_get(n, 0x0C, &y) || !enemy_member_get(n, 0x0D, &z))
            continue;
        int floor = floor_of(y);
        for (int i = 0; i < NUM_AOTS && i < 32; i++) {
            const Aot *a = &aots[i];
            if (!(any & 1u << i) || (a->floor != 255 && a->floor != floor) || !in_aot(a, x, z))
                continue;
            enemy_member_set(n, 9, i);
            if (a->type == SCE_FLAG_CHG)
                flag_set(a->data[0] | a->data[1] << 8, a->data[2] | a->data[3] << 8, a->data[4] | a->data[5] << 8);
        }
    }
}

static void objects_tick(void)
{
    player.pushing = 0;
    if (flag_get(2, 4))
        return;
    for (int n = 0; n < MAX_OBJECTS; n++) // FUN_8003353c, FUN_80033678 case 2
        if (objects[n].placed && objects[n].anim == 0x82 && ++objects[n].tick >= objects[n].hold * objects[n].frames)
            objects[n].tick = 0;
    for (int n = 0; n < MAX_OBJECTS; n++)
        if (objects[n].burst) {
            objects[n].pos[1] -= 10;
            if (++objects[n].burst > OBJ_BURST_TICKS)
                objects[n].flags &= ~OBJ_ON;
        }
    ObjBox b;
    int touched = 0, faced = -1;
    int pfloor = player_floor();
    for (int n = 0; n < MAX_OBJECTS; n++) {
        if (objects[n].type == 2 && objects[n].fall)
            object_fall_tick(n);
        if (!object_box(n, &b))
            continue;
        if (player.state != ST_WALK && player.state != ST_PUSH)
            objects[n].push = 0;
        if (n != player.on_object && object_touches(&b, player.x, player.y, player.z, CHAR_HALF)) {
            touched++;
            if (pfloor == object_floor(n) && object_faced(n, &b, CHAR_HALF * 120 / 100 + 128, CHAR_HALF))
                faced = n;
        }
        // a crate at a ledge
        if (objects[n].type == 2 && !objects[n].fall && (object_room_hits(n, &b, 0x100) & 4)) {
            int32_t dx = objects[n].pos[0] - player.x, dz = objects[n].pos[2] - player.z;
            objects[n].fall_dx = iabs32(dx) < 900 ? 0 : dx < 0 ? -1 : 1; // FUN_800347dc: away from Leon
            objects[n].fall_dz = iabs32(dx) < 900 ? (dz < 0 ? -1 : 1) : 0;
            objects[n].fall = 1;
        }
    }
    if (touched == 1 && faced >= 0 && (objects[faced].flags & OBJ_PUSHABLE) && !objects[faced].fall &&
        object_box(faced, &b)) {
        int n = faced;
        int16_t x0 = objects[n].pos[0], z0 = objects[n].pos[2];
        if (++objects[n].push >= 6) {
            object_push_away(n, &b);
            ObjBox moved;
            object_box(n, &moved);
            if ((object_room_hits(n, &moved, 0) & 1) || object_hits_object(n, &moved) ||
                enemy_in_box(moved.cx, moved.cy, moved.cz, moved.hx, moved.hy, moved.hz)) {
                objects[n].push = 0;
                objects[n].pos[0] = x0;
                objects[n].pos[2] = z0;
            } else {
                player.pushing = 1;
                if (objects[n].push == 6) { // the first time it only tells: he leans on first
                    objects[n].pos[0] = x0;
                    objects[n].pos[2] = z0;
                } else {
                    objects[n].push = 7;
                }
            }
        }
    }
    for (int n = 0; n < MAX_OBJECTS; n++)
        if (n != player.on_object && object_box(n, &b))
            object_push_player(&b);
    // on a crate: its top carries him; he cannot walk off it (FUN_80035ae0)
    if (player.on_object >= 0) {
        if (!object_box(player.on_object, &b) || player.state >= ST_HURT) {
            player.on_object = -1;
        } else if (player.state < ST_CLIMB) {
            int32_t lx = b.hx - CHAR_HALF / 2, lz = b.hz - CHAR_HALF / 2;
            // onto another crate of the same height standing against it
            ObjBox o;
            for (int k = 0; k < MAX_OBJECTS; k++) {
                if (k == player.on_object || !(objects[k].flags & OBJ_CLIMBABLE) || !object_box(k, &o) ||
                    o.cy - o.hy != b.cy - b.hy)
                    continue;
                if (iabs32(player.x - o.cx) <= o.hx - CHAR_HALF / 2 && iabs32(player.z - o.cz) <= o.hz - CHAR_HALF / 2 &&
                    iabs32(o.cx - b.cx) <= o.hx + b.hx + CHAR_HALF && iabs32(o.cz - b.cz) <= o.hz + b.hz + CHAR_HALF) {
                    player.on_object = k;
                    b = o;
                    lx = b.hx - CHAR_HALF / 2;
                    lz = b.hz - CHAR_HALF / 2;
                    break;
                }
            }
            if (player.x < b.cx - lx) player.x = b.cx - lx;
            if (player.x > b.cx + lx) player.x = b.cx + lx;
            if (player.z < b.cz - lz) player.z = b.cz - lz;
            if (player.z > b.cz + lz) player.z = b.cz + lz;
            player.y = b.cy - b.hy;
        }
    }
    player.prev_x = player.x;
    player.prev_z = player.z;
}

// Where object n is in the room, through what it hangs on
static void object_world(int n, int32_t out[3], int depth)
{
    int kind = objects[n].parent & 0xC0, k = objects[n].parent & 0x3F;
    const int32_t local[3] = { objects[n].pos[0], objects[n].pos[1], objects[n].pos[2] };
    int32_t base[3] = { 0, 0, 0 };
    int dir = 0;
    memcpy(out, local, sizeof(local));
    if (object_on_part(n)) {
        int who = kind == 0x40 ? 0 : k;
        if (who == 0)
            leon_point(objects[n].part & 0x7F, local, out);
        else
            enemy_part_point(who == 1 ? PARTNER_SLOT : who - 2, objects[n].part & 0x7F, local, out);
        return;
    }
    if (kind == 0xC0 && k < MAX_OBJECTS && k != n && depth < 4 && objects[k].placed) {
        object_world(k, base, depth + 1);
        dir = (objects[k].dir[1] * 8) & 32767;
    } else if (!(kind == 0x40 || kind == 0x80) || !character_place(kind == 0x40 ? 0 : k, base, &dir)) {
        return;
    }
    int32_t c = cosLerp(dir), s = sinLerp(dir);
    out[0] = base[0] + ((c * local[0] + s * local[2]) >> 12);
    out[1] = base[1] + local[1];
    out[2] = base[2] + ((-s * local[0] + c * local[2]) >> 12);
}

// A point in the frame of object n (its matrix, obj+0x54) in the room: turned
// as object_local_matrix draws it, through what it hangs on
static void object_point(int n, const int32_t local[3], int32_t out[3], int depth)
{
    float p[3] = { (float)local[0], (float)local[1], (float)local[2] };
    for (int k = 2; k >= 0; k--) { // Rx * Ry * Rz
        int i = (k + 1) % 3, j = (k + 2) % 3;
        float a = objects[n].dir[k] * (6.2831853f / 4096.0f), c = cosf(a), s = sinf(a);
        float t = c * p[i] - s * p[j];
        p[j] = s * p[i] + c * p[j];
        p[i] = t;
    }
    int32_t at[3];
    for (int k = 0; k < 3; k++)
        at[k] = objects[n].pos[k] + (int32_t)p[k];
    memcpy(out, at, sizeof(at));
    int kind = objects[n].parent & 0xC0, k = objects[n].parent & 0x3F, who = kind == 0x40 ? 0 : k;
    if (object_on_part(n)) {
        if (who == 0)
            leon_point(objects[n].part & 0x7F, at, out);
        else
            enemy_part_point(who == 1 ? PARTNER_SLOT : who - 2, objects[n].part & 0x7F, at, out);
    } else if (kind == 0xC0) {
        if (k < MAX_OBJECTS && k != n && depth < 4 && objects[k].placed)
            object_point(k, at, out, depth + 1);
    } else if (kind) {
        character_point(who, at, out);
    }
}

int game_object_point(int n, const int32_t local[3], int32_t out[3])
{
    if (n < 0 || n >= MAX_OBJECTS || !objects[n].placed)
        return 0;
    object_point(n, local, out, 0);
    return 1;
}

// Object n hangs on that part of an enemy from now on (slot -1: on nothing), where it is and turned
// as it is (0x801018a8: its matrix in the part's frame)
void game_object_hang(int n, int slot, int part)
{
    static const int32_t axes[4][3] = { { 0, 0, 0 }, { 4096, 0, 0 }, { 0, 4096, 0 }, { 0, 0, 4096 } };
    int32_t o[4][3], f[4][3];
    for (int k = 0; k < 4; k++)
        if (!game_object_point(n, axes[k], o[k]) ||
            (slot >= 0 ? !enemy_part_point(slot, part, axes[k], f[k]) : (memcpy(f[k], axes[k], sizeof(f[k])), 0)))
            return;
    float m[3][3]; // the object's axes in the frame: m[row][axis]
    int32_t at[3];
    for (int r = 0; r < 3; r++) {
        float d = 0;
        for (int a = 0; a < 3; a++) {
            m[r][a] = 0;
            for (int j = 0; j < 3; j++)
                m[r][a] += (float)(f[r + 1][j] - f[0][j]) * (float)(o[a + 1][j] - o[0][j]) / (4096.0f * 4096.0f);
        }
        for (int j = 0; j < 3; j++)
            d += (float)(f[r + 1][j] - f[0][j]) * (float)(o[0][j] - f[0][j]) / 4096.0f;
        at[r] = (int32_t)d;
    }
    // m = Rx * Ry * Rz (object_local_matrix)
    float turn = 4096.0f / 6.2831853f, sy = m[0][2] > 1 ? 1 : m[0][2] < -1 ? -1 : m[0][2];
    objects[n].dir[0] = (int16_t)(atan2f(-m[1][2], m[2][2]) * turn);
    objects[n].dir[1] = (int16_t)(asinf(sy) * turn);
    objects[n].dir[2] = (int16_t)(atan2f(-m[0][1], m[0][0]) * turn);
    objects[n].parent = slot < 0 ? 0 : slot == PARTNER_SLOT ? 0x81 : 0x80 | (slot + 2);
    objects[n].part = slot < 0 ? 0 : 0x80 | part;
    for (int k = 0; k < 3; k++)
        objects[n].pos[k] = at[k];
}

// 0x80052db4: whose frame an effect of the scripts is in (roomfx.c), and
// where a point of it is in the room; 0: the owner is not there
int game_effect_place(int kind, int index, const int32_t local[3], int32_t out[3])
{
    kind &= 0xFF;
    if (kind & 0x80) { // a part of Leon, the partner or an enemy
        int who = kind >> 5 & 3, part = kind & 0x1F;
        if (who == 0)
            leon_point(part, local, out);
        return who == 0 || (who < 3 && enemy_part_point(who == 1 ? PARTNER_SLOT : index, part, local, out));
    }
    if (kind == 4) {
        if (index < 0 || index >= MAX_OBJECTS || !objects[index].placed)
            return 0;
        object_point(index, local, out, 0);
        return 1;
    }
    if (kind >= 1 && kind <= 3)
        return character_point(kind == 3 ? index + 2 : kind - 1, local, out);
    memcpy(out, local, 3 * sizeof(out[0]));
    return kind == 0;
}

// super_set (scd_op_48, 0x80051888): the work object hangs on the room (0),
// Leon (0x40), a character (0x80 | k) or a room object (0xc0 | n) - with
// part & 0x80 on that part of the character - at the place and turn given.
void game_object_super(int n, int parent, int part, const int16_t pos[3], const int16_t dir[3])
{
    if (n < 0 || n >= MAX_OBJECTS)
        return;
    objects[n].parent = parent;
    objects[n].part = part;
    for (int k = 0; k < 3; k++) {
        objects[n].pos[k] = pos[k];
        objects[n].dir[k] = dir[k];
    }
}

// super_reset (scd_op_49, 0x80051c2c): back to the room where it is now, with a new turn
void game_object_super_reset(int n, const int16_t dir[3])
{
    if (n < 0 || n >= MAX_OBJECTS)
        return;
    int32_t at[3];
    object_world(n, at, 0);
    objects[n].parent = objects[n].part = 0;
    for (int k = 0; k < 3; k++) {
        objects[n].pos[k] = (int16_t)at[k];
        objects[n].dir[k] = dir[k];
    }
}

// super_on (scd_op_72, 0x800519fc): the work object is put once at a point in
// the frame of the room (parent 0), Leon (0x40; the PS1's obj+36 matrix at
// 0x800c7818), a character (0x80 | k) or a room object (0xc0 | n) - with
// part & 0x80 in that part's frame (Leon's parts from 0x800c798c, his
// obj+0x198) - and turned to face as the parent does plus the turn given.
// Room 409 puts the thing Leon throws into his hand (part 11); 505, 601, 607,
// 700 and 703 keep the partner at his side every frame. The PS1 turns it by
// the whole matrix (0x800438c8); here only by the parent's facing.
void game_super_on(int work, int index, const uint8_t *ins)
{
    int parent = ins[2], part = ins[3], kind = parent & 0xC0, k = parent & 0x3F;
    int32_t local[3], out[3], base[3] = { 0, 0, 0 };
    int16_t rot[3];
    for (int j = 0; j < 3; j++) {
        local[j] = (int16_t)(ins[4 + 2 * j] | ins[5 + 2 * j] << 8);
        rot[j] = (int16_t)(ins[10 + 2 * j] | ins[11 + 2 * j] << 8);
    }
    int dir = 0, who = kind == 0x40 ? 0 : k;
    memcpy(out, local, sizeof(out));
    if ((kind == 0x40 || kind == 0x80) && (part & 0x80)) {
        if (!character_place(who, base, &dir))
            return;
        if (who == 0)
            leon_point(part & 0x7F, local, out);
        else if (!enemy_part_point(who == 1 ? PARTNER_SLOT : who - 2, part & 0x7F, local, out))
            return;
    } else {
        if (kind == 0xC0) {
            if (k >= MAX_OBJECTS || !objects[k].placed)
                return;
            object_world(k, base, 0);
            dir = (objects[k].dir[1] * 8) & 32767;
        } else if (kind != 0 && !character_place(who, base, &dir)) {
            return;
        }
        int32_t c = cosLerp(dir), s = sinLerp(dir);
        out[0] = base[0] + ((c * local[0] + s * local[2]) >> 12);
        out[1] = base[1] + local[1];
        out[2] = base[2] + ((-s * local[0] + c * local[2]) >> 12);
    }
    int yaw = (dir + rot[1] * 8) & 32767; // DS units
    if (work == 4 && index < MAX_OBJECTS) {
        objects[index].parent = objects[index].part = 0;
        for (int j = 0; j < 3; j++)
            objects[index].pos[j] = (int16_t)out[j];
        objects[index].dir[0] = rot[0];
        objects[index].dir[1] = (int16_t)(yaw / 8);
        objects[index].dir[2] = rot[2];
    } else if (work == 1) {
        player.x = out[0];
        player.y = out[1];
        player.z = out[2];
        player.dir = yaw;
    } else if (work == 2 || work == 3) {
        int slot = work == 2 ? PARTNER_SLOT : index;
        for (int j = 0; j < 3; j++)
            game_enemy_member_set(slot, 0x0B + j, out[j]);
        game_enemy_member_set(slot, 0x0F, yaw / 8);
    }
}

// FUN_80035a2c / FUN_800358c8: a crate before Leon that he can climb
static int object_to_climb(void)
{
    ObjBox b;
    for (int n = 0; n < MAX_OBJECTS; n++)
        if (n != player.on_object && (objects[n].flags & OBJ_CLIMBABLE) && !objects[n].fall && object_box(n, &b) &&
            object_floor(n) == player_floor() && object_faced(n, &b, CHAR_HALF * 135 / 100 + 128, 0))
            return n;
    return -1;
}

// Down from the crate he stands on (FUN_80035148's second half): the place a
// jump ahead (the RBJ jump moves him 1000) must be off the crate, free of
// other objects and of walls on the floor below.
static int crate_jump(void)
{
    ObjBox b, o;
    if (!object_box(player.on_object, &b))
        return 0;
    int dir = ((player.dir + 4096) & ~8191) & 32767;
    int32_t x = player.x + ((1000 * cosLerp(dir)) >> 12), z = player.z - ((1000 * sinLerp(dir)) >> 12);
    if (iabs32(x - b.cx) <= b.hx + CHAR_HALF && iabs32(z - b.cz) <= b.hz + CHAR_HALF)
        return 0;
    int32_t base = b.cy + b.hy;
    for (int k = 0; k < MAX_OBJECTS; k++)
        if (k != player.on_object && object_box(k, &o) && object_touches(&o, x, base, z, CHAR_HALF))
            return 0;
    int floor = base / FLOOR_HEIGHT;
    box_radius = body_half(PLAYER_RADIUS);
    int wall = blocked_for(BOX_PLAYER, 1u << (floor < 0 ? 0 : floor > 31 ? 31 : floor), player.x, player.z, x, z);
    box_radius = PLAYER_RADIUS;
    return !wall;
}

// What he falls on from height y: a room box's top, the ground, or an object (FUN_8004c348's
// first half; its number in *object, else -1), which he stands on then (0x8003bc5c): 603's crate
static int32_t fall_ground(int32_t y, int *object)
{
    int32_t ground = ground_under(player.x, player.z, y);
    *object = -1;
    for (int n = 0; n < MAX_OBJECTS; n++) {
        ObjBox b;
        if (!object_box(n, &b) || b.cy - b.hy < y || b.cy - b.hy > ground ||
            iabs32(player.x - b.cx) >= b.hx + CHAR_HALF || iabs32(player.z - b.cz) >= b.hz + CHAR_HALF)
            continue;
        ground = b.cy - b.hy;
        *object = n;
    }
    return ground;
}

// pl_move_0a, once per game tick
static void push_tick(void)
{
    const ModelAnim *a = &leon.anims[player.anim];
    switch (player.push_step) {
    case 0: // walks on the spot and turns to the nearest quarter
    case 1: {
        player.key = (player.key + 1) % a->count;
        int d = (player.dir >> 3) & 0xFFF;
        d = (d & 0x200) ? d + ((d >> 2) & 0xFF) : d - ((d >> 2) & 0xFF);
        if (!(d & 0x3E0)) {
            d &= 0xFF00;
            player.push_step = 2;
        }
        player.dir = (d << 3) & 32767;
        if (player.push_step == 2) {
            player.set = &leon;
            player.anim = PLD_PUSH_START;
            player.key = 0;
        }
        break;
    }
    case 2:
    case 3: // leans on
        if (player.key + 1 < a->count)
            player.key++;
        else
            player.push_step = 4;
        break;
    case 4:
    case 5: { // pushes while up is held and the object gives way
        if (player.push_step == 4) { // the first step always: it is what moves the object
            player.anim = PLD_PUSH;
            player.key = 0;
            player.push_step = 5;
            player.push_grace = 10;
            a = &leon.anims[player.anim];
        } else if (player.pushing) {
            player.push_grace = 10;
        }
        if (player.push_step == 5 && (!(keysHeld() & KEY_UP) || (!player.pushing && !player.push_grace--))) {
            player.anim = PLD_PUSH_START;
            player.key = leon.anims[PLD_PUSH_START].count - 1;
            player.push_step = 6;
            leon_sound(room_bank, SND_PUSH_END);
            break;
        }
        int prev = player.key;
        player.key = (player.key + 1) % a->count;
        if (player.key == 1)
            leon_sound(room_bank, SND_PUSH);
        int32_t s0 = player.key == 0 ? 0 : model_frame(&leon, ANIM_FRAME(leon.anim_pool[a->first + prev]))->speed[0];
        int32_t s1 = model_frame(&leon, ANIM_FRAME(leon.anim_pool[a->first + player.key]))->speed[0];
        // The move walks 571 in its first 18 keys and stands (or steps back a
        // little) in the last 7: no jump there (the walk's rule for its loop
        // took the whole 568 at once), and the grace covers the still keys.
        move_forward(s1 - s0 > 0 ? s1 - s0 : 0);
        break;
    }
    default: // lets go: the lean backwards
        if (player.key > 0) {
            player.key--;
        } else {
            player.state = ST_IDLE;
            set_anim(ANIM_IDLE);
        }
        break;
    }
}

// every DS frame: state, animation choice and turning
// ---------------------------------------------------------------- weapons
// pl_move_05_aim (docs/player-control.md 5.): R raises the weapon in
// hand (PLW move 9), the auto-aim turns Leon to the nearest enemy he sees
// (rate 0xd8, FUN_8003ed74); up / down aim high / low; A fires (moves 10 /
// 12 / 14, held 11 / 13 / 15). Damage near / mid / far from table 0x8009c470.
enum { PLW_RAISE = 9 };
static const uint8_t plw_fire[3] = { 10, 12, 14 }, plw_hold[3] = { 11, 13, 15 };
// A shot plays its whole animation (phase 2, 0x800403ec); holding A in phase
// 1 fires the next one, so the rate is the animation length (VP70: 23 keys).
// Releasing R lowers the weapon only after keyframe lower_key (table
// 0x8009eed8, 3rd byte & 0x7f).
// Reloading (phase 4, 0x8004237c) plays PLW move 16; its keyframe flags
// (EDD, u32 entry | flags << 12) start a sound of the weapon bank (0x100000,
// number in 0xf0000) and load the magazine (0x400000, FUN_80065780): read from
// PL00W02 / W04.PLW (tools: pld2json.parse_edd).
// Shots: the frame handler (0x8009f0bc[weapon], VP70 0x80040b94) spawns the
// fire at the muzzle on keyframe 1 (effect 1, 138 / 615 / 8 from the hand)
// and the casing on 3 (effect 2, 350 / 40 / -15, thrown at facing + 1300).
// Per weapon from the PS1 data: the reload events of PLW move 16 (EDD flags
// 0x100000 sound, 0x400000 loads), the fire moves' own sound events (the
// shotgun pumps on key 23 / 26 / 26, flag 0x140000: sound 4) and the
// lowering key of table 0x8009eed8 (row item - 1, 3rd byte).
typedef struct {
    uint8_t item;
    uint16_t range;           // 0 = any
    uint16_t damage[3];       // zombie table 0x8009c470: near / middle / far
    uint8_t lower_key;
    uint8_t reload_key[3], reload_sound[3]; // key 0 = no event
    uint8_t load_event;       // which reload event loads
    uint8_t pump_key[3];      // fire move keyframe (straight / up / down) with a sound; 0 = none
    uint8_t pump_sound;
    uint8_t hit_keys;         // fire move keys with a hit check (bit n: key n; 0 = the shot)
} Weapon;
#define SND_NONE 0xFF
static const Weapon weapons[] = {
    { 0x01, 1500, { 3, 0, 0 }, 50, { 0 }, { 0 }, 1, { 0 }, 0, 0x01 },                       // knife
    { 0x02, 0, { 16, 15, 14 }, 8, { 7, 22 }, { 4, 3 }, 1, { 0 }, 0, 0x01 },                  // H&K VP70
    { 0x03, 0, { 16, 15, 14 }, 8, { 7, 22 }, { 4, 3 }, 1, { 0 }, 0, 0x01 },                  // Browning (no move 16 in its PLW)
    { 0x04, 0, { 16, 15, 14 }, 15, { 7, 23 }, { 3, 3 }, 1, { 0 }, 0, 0x01 },                 // custom handgun
    { 0x05, 0, { 900, 900, 900 }, 30, { 7, 22 }, { 4, 3 }, 1, { 0 }, 0, 0x01 },              // magnum
    { 0x06, 0, { 900, 900, 900 }, 50, { 7, 22 }, { 4, 3 }, 1, { 0 }, 0, 0x07 },              // custom magnum
    { 0x07, 0, { 200, 60, 40 }, 30, { 28, 42 }, { 3, 3 }, 0, { 23, 26, 26 }, 4, 0x15 },      // shotgun
    { 0x08, 0, { 300, 80, 60 }, 40, { 27, 42, 56 }, { 3, 3, 3 }, 0, { 0 }, 0, 0x55 },        // custom shotgun
    { 0x09, 0, { 200, 50, 10 }, 26, { 0 }, { 0 }, 0, { 0 }, 0, 0x01 },                         // grenade launcher: explosive,
    { 0x0A, 0, { 80, 50, 10 }, 26, { 0 }, { 0 }, 0, { 0 }, 0, 0x01 },                          // flame and
    { 0x0B, 0, { 80, 50, 10 }, 26, { 0 }, { 0 }, 0, { 0 }, 0, 0x01 },                          // acid rounds
    { 0x0C, 0, { 30, 30, 30 }, 10, { 9, 10, 32 }, { 2, 3, SND_NONE }, 2, { 0 }, 0, 0x01 },     // bow gun
    { 0x0D, 0, { 16, 15, 14 }, 5, { 17, 35 }, { 4, 3 }, 1, { 0 }, 0, 0x01 },                   // Colt S.A.A.
    { 0x0E, 9200, { 60, 60, 60 }, 30, { 29 }, { 3 }, 0, { 0 }, 0, 0x01 },                      // spark shot
    { 0x0F, 0, { 4, 4, 4 }, 0, { 8, 30 }, { 4, 3 }, 1, { 0 }, 0, 0x01 },                      // sub machine gun
    { 0x10, 4000, { 15, 15, 15 }, 0, { 11, 25 }, { 3, 3 }, 1, { 0 }, 0, 0x01 },               // flamethrower
    { 0x11, 0, { 900, 900, 900 }, 90, { 0 }, { 0 }, 0, { 0 }, 0, 0x01 },                       // rocket launcher
    { 0x12, 0, { 8, 8, 8 }, 0, { 0 }, { 0 }, 1, { 0 }, 0, 0x01 },                              // gatling gun
};
// hit_keys: the frame list of the shot shape (table 0x8009ea60 + weapon * 0x18,
// second word; pairs of box set and frames, 0xFF a pause or with 0xFF frames
// the end) as FUN_8003dd8c walks it from the shot's first frame: the shotgun
// checks on frames 1, 3, 5 (00 01 ff 01 00 01 ff 01 00 01 ff 01 00 ff), the
// custom shotgun 1, 3, 5, 7, the custom magnum 1, 2, 3, the others once.
enum { PLW_RELOAD = 16 };
// The sub machine gun and the flamethrower fire as long as A is held (handler
// 0x800442cc, phases 0x8009f148): their PLW has aim 12 / 15 / 18, fire 10 /
// 13 / 16 (looped) and stop 11 / 14 / 17 for straight / up / down (tables
// 0x80010d54 / 60 / 6c), the reload is move 19. The SMG's hit
// check runs every third tick, the flames hit by themselves (lock 5 ticks). Ammunition (FUN_80065594): the SMG takes a round on every third
// keyframe, the flamethrower fuel every tick, but only every 8th call counts.
enum { PLW_AUTO_RELOAD = 19 };
static const uint8_t auto_fire[3] = { 10, 13, 16 }, auto_hold[3] = { 12, 15, 18 }, auto_stop[3] = { 11, 14, 17 };
// The gatling gun (handler 0x8004539c, phase 2 0x800453d8) aims straight only:
// its barrels start (move 10, ARMS sound 0x0B), it fires (11) as long as A is
// held and they run down again (13, sound 0x0C); held at 12. It takes no rounds
// (0x800cc2c8 bit 0x12, set at every new game: endless).
enum { PLW_SPIN_UP = 10, PLW_SPIN_FIRE = 11, PLW_SPIN_DOWN = 13 };
#define GATLING 0x12
#define BOW_GUN 0x0C
#define COLT 0x0D
#define SPARK_SHOT 0x0E
static int is_launcher(int item) { return item >= 0x09 && item <= 0x0B; }
static int is_auto(int item) { return item == 0x0F || item == 0x10 || item == GATLING; }
// The rewards of the ending (item 0x0F, 0x11 with 0xFF rounds): a round taken from it changes nothing
static void take_round(InvSlot *slot)
{
    if (slot->count && slot->count != ENDLESS)
        slot->count--;
}
#define SND_EMPTY 1               // ARMS sound 1: the click (FUN_80057364(0x1010001))
#define HAND_BONE 11
static int leon_weapon = -1;      // item whose model / sound bank are loaded
static int magazine_ticks;        // ticks until the dropped magazine lands, 0 = none

static const Weapon *weapon_in_hand(void)
{
    if (inventory_equipped < 0 || !inventory[inventory_equipped].item)
        return NULL;
    for (unsigned i = 0; i < sizeof(weapons) / sizeof(weapons[0]); i++)
        if (weapons[i].item == inventory[inventory_equipped].item)
            return &weapons[i];
    return NULL;
}

// The weapon's own texture (model/leon_wNN_tex.bin, tools/plw2ds.py): a
// corner of one of Leon's pages and some palette colours, as the PS1 copies
// the PLW's TIM into VRAM.
static void apply_weapon_texture(int item)
{
    char path[40];
    uint32_t size;
    snprintf(path, sizeof(path), "nitro:/model/%s_w%02x_tex.bin", player_model(), item);
    uint16_t *t = asset_load(path, &size);
    if (!t)
        return;
    int page = t[0], x = t[1], y = t[2], w = t[3], h = t[4], first = t[5], n = t[6];
    const uint16_t *colors = t + 8;
    const uint8_t *pix = (const uint8_t *)(colors + n);
    uint8_t *tex = page < leon.header->num_pages ? glGetTexturePointer(leon_tex[page]) : NULL;
    if (tex && size >= 16u + 2 * n + w * h && !(x & 1) && !(w & 1) && x + w <= TEX_PAGE_WIDTH &&
        y + h <= TEX_PAGE_HEIGHT && first + n <= 256) {
        DC_FlushRange(t, size);
        glBindTexture(0, leon_tex[page]);
        game_texture_wait(2 * w * h); // (by the CPU: slower)
        glColorSubTableEXT(0, first, n, 0, 0, colors);
        for (int r = 0; r < h; r++)
            texture_write(tex + (y + r) * TEX_PAGE_WIDTH + x, pix + r * w, w);
    }
    asset_free(t);
}

static int held_loose; // the files of the weapon (or of another player) were loaded between those of a room

// Leon's model follows the weapon in hand (tools/plw2ds.py: PLW moves and hand)
static void update_weapon_model(void)
{
    int item = inventory_equipped >= 0 ? inventory[inventory_equipped].item : 0;
    if (item == leon_weapon)
        return;
    char path[40];
    Model m;
    snprintf(path, sizeof(path), "nitro:/model/%s_w%02x.bin", player_model(), item);
    int tex_item = item;
    if (!model_load(&m, path)) {
        snprintf(path, sizeof(path), "nitro:/model/%s_w00.bin", player_model());
        if (!model_load(&m, path))
            return;
        tex_item = 0;
    }
    asset_free(leon.data);
    leon = m;
    build_hierarchy();
    apply_weapon_texture(tex_item);
    leon_tex_item = tex_item;
    leon_weapon = item;
    magazine_ticks = 0;
    sound_bank_free(weapon_bank);
    snprintf(path, sizeof(path), "nitro:/sound/arms%02x.bin", item);
    weapon_bank = item ? sound_bank_load(path) : NULL;
    held_loose = room.data != NULL;
    if (player.set == &leon && player.anim >= leon.header->num_anims)
        player.anim = ANIM_IDLE;
}

// Everything that hangs on who is played: model, skin, voice. The textures follow with the next
// room's (load_room), so this comes before it.
static void voice_file(int voice)
{
    static int voice_of = -1;
    if (voice_of == voice)
        return;
    char path[32];
    sound_bank_free(voice_bank);
    snprintf(path, sizeof(path), "nitro:/sound/core%02x.bin", voice);
    voice_bank = sound_bank_load(path);
    voice_of = voice;
}

static void player_skin(void)
{
    asset_free(leon_skin);
    leon_skin = NULL;
    if (player.type != PLAYER_ADA && player.type != 10)
        return;
    char path[40];
    uint32_t size = 0;
    snprintf(path, sizeof(path), "nitro:/model/%s_skin.bin", player_model());
    leon_skin = asset_load(path, &size);
    if (leon_skin && !model_skin_ok(&leon, leon_skin, size)) {
        asset_free(leon_skin);
        leon_skin = NULL;
    }
}

// A weapon changed in a room has its files between the room's, and stays there when the room goes: after
// some of them a large file (the sounds of 102's zombies) found no place in one piece. So once the old
// room is gone they are loaded again, before anything of the new one.
static void held_in_place(void)
{
    if (!held_loose)
        return;
    asset_free(leon_skin);
    leon_skin = NULL;
    asset_free(leon.data);
    leon.data = NULL;
    sound_bank_free(weapon_bank);
    weapon_bank = NULL;
    leon_weapon = -1;
    update_weapon_model();
    if (!leon.data)
        fatal("the player's model is missing");
    player_skin();
    held_loose = 0;
}

static void player_files(void)
{
    static int skin_of = -1;
    if (skin_of != player.type) {
        leon_weapon = leon_tex_item = -1;
        update_weapon_model();
        player_skin();
        skin_of = player.type;
        pose_anim = -1;
    }
    int voice = player.type >= PLAYER_HUNK ? player.type : game_claire();
    voice_file(voice);
}

static void player_change(void) // at a door, before the new room
{
    int16_t hp = (int16_t)player.hp;
    int type = script_player_change(player.type, &hp, &player.poison);
    if (type != player.type) {
        inventory_repair(); // Leon's things may have been put aside in an older save
        player.type = (uint8_t)type;
        player.hp = hp;
        player.poison_tick = 30;
        player.aim_target = -1;
    }
    player_files();
}

// A point in the frame of one of Leon's bones, in the world: the pose as
// drawn, M = T(pos) * Ry(dir) * ... * M_parent * T(bone) * Rx * Ry * Rz
static void leon_point(int bone, const int32_t local[3], int32_t out[3])
{
    float p[3] = { (float)local[0], (float)local[1], (float)local[2] };
    for (int b = bone; b >= 0 && b < leon.header->num_bones; b = leon.bones[b].parent) {
        const int32_t *r = pose_rot[b < POSE_MAX_BONES ? b : 0];
        float a, c, s, t;
        a = r[2] * (6.2831853f / 32768.0f), c = cosf(a), s = sinf(a); // Rz
        t = c * p[0] - s * p[1]; p[1] = s * p[0] + c * p[1]; p[0] = t;
        a = r[1] * (6.2831853f / 32768.0f), c = cosf(a), s = sinf(a); // Ry
        t = c * p[0] + s * p[2]; p[2] = -s * p[0] + c * p[2]; p[0] = t;
        a = r[0] * (6.2831853f / 32768.0f), c = cosf(a), s = sinf(a); // Rx
        t = c * p[1] - s * p[2]; p[2] = s * p[1] + c * p[2]; p[1] = t;
        const ModelBone *bn = &leon.bones[b];
        for (int k = 0; k < 3; k++)
            p[k] += leon.bones[b].parent < 0 ? (float)pose_ofs[k] : (float)bn->pos[k];
    }
    float a = player.dir * (6.2831853f / 32768.0f), c = cosf(a), s = sinf(a);
    out[0] = player.x + (int32_t)(c * p[0] + s * p[2]);
    out[1] = player.y + (int32_t)p[1];
    out[2] = player.z + (int32_t)(-s * p[0] + c * p[2]);
}

// keyframe effects of a shot (VP70 frame handler 0x80040b94): on key 1 the
// flash (CORE00 effect 1, 0x01000e00) and fire (effect 3 sub 2 with the next
// palette, 0x030a0e00) at the muzzle, on key 3 smoke (0x03080900) and the
// casing (0x02000700) at the ejection port
// The gun effects at about a third of the PS1's size: at the original's they looked far too big
// on the small screen (asked for after a test)
#define GUN_FX_SIZE 20
// the PS1 size byte (0x0e for the VP70) relative to GUN_FX_SIZE; capped at
// the shotgun's largest flash (0x1d): the byte of 0x01025000 (0x50) may not
// be a size at all
#define GUN_FX(size) (((size) > 0x1D ? 0x1D : (size)) * GUN_FX_SIZE / 0x0E)

// a casing / shell: CORE00 effect 2 from frame first on, thrown out at
// facing + 1300 like FUN_8001b8fc's direction. The effect's frames: 0-7 the
// tumbling handgun casing (frame 8 loops to 0), 9-16 the shotgun shell (17
// loops to 9). Its sub effect table converts badly (all point at frame 22),
// so the frames are named here.
// The bounce sound is in the effect's movement entry: weapon sound 2 for the
// casing (sub 0, 0x0102), 9 for the shell (sub 2, 0x0109). So are the start
// speeds (+0x0c along the throw, +0x0e up): the casing 140 and -50, the shell
// 80 and -20; the entry's start handler (FUN_8001dda8) adds -0 / -10 / -20 up
// and 0..15 sideways at random.
enum { CASING_HANDGUN = 0, CASING_SHELL = 9 };
enum { SND_CASING = 2, SND_SHELL = 9 };
static void throw_casing(int first, int dir_re2, const int32_t p[3])
{
    int16_t dir = player.dir + dir_re2 * 8;
    int shell = first == CASING_SHELL;
    int32_t on = shell ? 80 : 140, up = (shell ? -20 : -50) - (rand() % 3) * 10, side = (rand() & 3) * 5;
    int32_t c = cosLerp(dir), s = sinLerp(dir);
    roomfx_throw(2, first, 0, p[0], p[1], p[2], (c * on + s * side) >> 12, up, (c * side - s * on) >> 12, player.y,
                 4096 * 3 / 10, shell ? SND_SHELL : SND_CASING);
}

// The frame handlers 0x8009f0bc[weapon] as data: on a fire move keyframe,
// FUN_8001b8fc(id << 24 | sub << 16 | size << 8, 0, hand matrix, point).
// Effect 2 is the casing: thrown at facing + dir from the casing frames.
typedef struct {
    uint8_t item, key, id, sub, size;
    int16_t x, y, z;
    int16_t dir;              // casings: direction offset (RE2 units)
} ShotFx;
static const ShotFx shot_fx[] = {
    // VP70 0x80040b94
    { 0x02, 1, 3, 0x0A, 0x0E, 138, 615, 8, 0 }, { 0x02, 1, 1, 0x00, 0x0E, 138, 615, 8, 0 },
    { 0x02, 3, 3, 0x08, 0x0E, 350, 40, -15, 0 }, { 0x02, 3, 2, CASING_HANDGUN, 0, 350, 40, -15, 1300 },
    // Browning 0x80040ca4
    { 0x03, 1, 3, 0x0A, 0x0E, 138, 615, 8, 0 }, { 0x03, 1, 1, 0x00, 0x0E, 138, 615, 8, 0 },
    { 0x03, 3, 3, 0x08, 0x0E, 160, 200, 60, 0 }, { 0x03, 3, 2, CASING_HANDGUN, 0, 160, 200, 60, 1300 },
    // custom handgun 0x80040db4: for each shot of its burst
    { 0x04, 1, 3, 0x0A, 0x0D, 120, 600, -138, 0 }, { 0x04, 1, 1, 0x00, 0x0D, 120, 600, -138, 0 },
    { 0x04, 4, 3, 0x0A, 0x0D, 120, 600, -138, 0 }, { 0x04, 4, 1, 0x00, 0x0D, 120, 600, -138, 0 },
    { 0x04, 7, 3, 0x0A, 0x0D, 120, 600, -138, 0 }, { 0x04, 7, 1, 0x00, 0x0D, 120, 600, -138, 0 },
    { 0x04, 3, 3, 0x08, 0x09, 160, 200, 60, 0 }, { 0x04, 3, 2, CASING_HANDGUN, 0, 160, 200, 60, 1300 },
    { 0x04, 6, 3, 0x08, 0x09, 160, 200, 60, 0 }, { 0x04, 6, 2, CASING_HANDGUN, 0, 160, 200, 60, 1300 },
    { 0x04, 10, 3, 0x08, 0x09, 160, 200, 60, 0 }, { 0x04, 10, 2, CASING_HANDGUN, 0, 160, 200, 60, 1300 },
    // magnum 0x80040ee8
    { 0x05, 1, 3, 0x0A, 0x14, 110, 670, -10, 0 }, { 0x05, 1, 1, 0x00, 0x1D, 110, 670, -10, 0 },
    { 0x05, 4, 3, 0x08, 0x09, 330, 50, 0, 0 }, { 0x05, 4, 2, CASING_HANDGUN, 0, 330, 50, 0, 0x694 },
    // custom magnum 0x80040ff4
    { 0x06, 1, 3, 0x0A, 0x18, 130, 900, -10, 0 }, { 0x06, 1, 1, 0x00, 0x20, 130, 900, -10, 0 },
    { 0x06, 1, 1, 0x02, 0x30, 130, 1100, -10, 0 },
    { 0x06, 4, 3, 0x08, 0x09, 330, 50, 0, 0 }, { 0x06, 4, 2, CASING_HANDGUN, 0, 330, 50, 0, 0x694 },
    // grenade launcher 0x8004154c, 0x80041930, 0x80041a60 (its round: launcher_tick)
    { 0x09, 1, 1, 0x00, 0x20, 120, 1200, 0, 0 },
    { 0x0A, 1, 1, 0x00, 0x20, 120, 1200, 0, 0 }, { 0x0A, 1, 3, 0x08, 0x12, 120, 1200, 0, 0 },
    { 0x0B, 1, 1, 0x00, 0x20, 120, 1200, 0, 0 }, { 0x0B, 1, 3, 0x08, 0x12, 120, 1200, 0, 0 },
    // Colt S.A.A. 0x80041be0 (its two turned ones: colt_effects)
    { 0x0D, 2, 1, 0x00, 0x10, 130, 730, 0, 0 }, { 0x0D, 2, 1, 0x04, 0x10, 130, 280, 0, 0 },
    { 0x0D, 2, 3, 0x0A, 0x0C, 130, 280, 0, 0 }, { 0x0D, 2, 3, 0x0C, 0x10, 130, 830, 0, 0 },
    // rocket launcher 0x80041f28: the flash and the smoke at its mouth, the back blast (the
    // rocket itself, effect 2 sub 5: rocket_launch)
    { 0x11, 1, 1, 0x00, 0x20, 0, 1100, 0, 0 }, { 0x11, 1, 3, 0x0A, 0x1A, 0, 1100, 0, 0 },
    { 0x11, 1, 3, 0x0A, 0x15, 300, -900, 0, 0 },
    // shotgun 0x80041138: the blast along the barrel, the pump
    { 0x07, 1, 1, 0x00, 0x1D, 150, 1300, 0, 0 }, { 0x07, 1, 1, 0x04, 0x10, 150, 1300, 0, 0 },
    { 0x07, 1, 3, 0x0C, 0x18, 150, 1300, 0, 0 }, { 0x07, 1, 3, 0x0E, 0x10, 150, 1800, 0, 0 },
    { 0x07, 1, 1, 0x02, 0x50, 150, 1800, 0, 0 }, { 0x07, 1, 3, 0x0E, 0x1D, 150, 2300, 0, 0 },
    { 0x07, 0x1A, 3, 0x08, 0x0D, 184, 558, -80, 0 }, { 0x07, 0x1A, 2, CASING_SHELL, 0, 184, 558, -80, 1300 },
    { 0x07, 0x1B, 3, 0x08, 0x0D, 184, 538, -80, 0 },
    // custom shotgun 0x80041310
    { 0x08, 1, 1, 0x00, 0x29, 780, 1330, 0, 0 }, { 0x08, 1, 1, 0x04, 0x16, 780, 1330, 0, 0 },
    { 0x08, 1, 1, 0x05, 0x40, 780, 1330, 0, 0 }, { 0x08, 1, 3, 0x0C, 0x16, 780, 1330, 0, 0 },
    { 0x08, 1, 3, 0x0E, 0x0E, 959, 1630, 0, 0 }, { 0x08, 1, 1, 0x04, 0x18, 959, 1630, 0, 0 },
    { 0x08, 1, 3, 0x0E, 0x16, 1253, 2130, 0, 0 }, { 0x08, 1, 1, 0x03, 0x59, 1253, 2130, 0, 0 },
    { 0x08, 1, 1, 0x04, 0x1A, 1253, 2130, 0, 0 }, { 0x08, 1, 3, 0x0E, 0x20, 1606, 2730, 0, 0 },
    { 0x08, 5, 3, 0x08, 0x0D, 184, 558, -80, 0 }, { 0x08, 5, 2, CASING_SHELL, 0, 184, 558, -80, 1300 },
    { 0x08, 6, 3, 0x08, 0x0D, 184, 538, -80, 0 },
};

static void shot_effects(const Weapon *w)
{
    for (unsigned i = 0; i < sizeof(shot_fx) / sizeof(shot_fx[0]); i++) {
        const ShotFx *f = &shot_fx[i];
        if (f->item != w->item || f->key != player.key)
            continue;
        const int32_t local[3] = { f->x, f->y, f->z };
        int32_t p[3];
        if (f->id == 2) {
            leon_point(HAND_BONE, local, p);
            throw_casing(f->sub, f->dir, p);
        } else {
            roomfx_spawn_owned(f->id, f->sub, 0x80 | HAND_BONE, 0, local, GUN_FX(f->size), 0);
        }
    }
}

void game_enemy_effect(int id, int sub, int32_t x, int32_t y, int32_t z, int size, int dir_re2)
{
    roomfx_spawn(id, sub, x, y, z, size, dir_re2);
}

// an enemy's effect that enemies/acid.c moves itself (the spiders' poison in flight)
void game_enemy_effect_at(int handle, int id, int sub, int32_t x, int32_t y, int32_t z, int size, int dir_re2)
{
    roomfx_kill2(handle);
    roomfx_spawn_handle(handle, id, sub, x, y, z, size, dir_re2);
}

void game_enemy_effect_move(int handle, int32_t x, int32_t y, int32_t z) { roomfx_set_pos(handle, x, y, z); }
void game_enemy_effect_end(int handle) { roomfx_kill2(handle); }

// The partner's shot (0x8005e228): the VP70's fire and flash at her muzzle
// (0x030a0e00, 0x01000e00 at 138 / 615 / 8 from her hand). The PS1 plays no
// shot sound for her at all (docs/enemy-others.md section 17); the DS plays
// the VP70's shot, by distance like the enemies' sounds.
void game_partner_shot(int32_t x, int32_t y, int32_t z)
{
    roomfx_spawn(3, 0x0A, x, y, z, GUN_FX(0x0E), 0);
    roomfx_spawn_state(1, 1, 0x00, x, y, z, GUN_FX(0x0E), 0); // 1: it gives no light
    if (!partner_bank)
        partner_bank = sound_bank_load("nitro:/sound/arms02.bin");
    sound_at(partner_bank, 0, 0, x, y, z);
}

// phase 4 (0x8004237c): plays move 16, sounds and loading on its keyframes;
// back to aiming at the end
static int hold_move(const Weapon *w) // (the spark shot is only aimed straight: 0x80044480)
{
    return PLW_FIRST + (w->item == SPARK_SHOT ? auto_hold[0] : (is_auto(w->item) ? auto_hold : plw_hold)[player.aim_posture]);
}

static int reload_move(const Weapon *w) { return PLW_FIRST + (w && is_auto(w->item) ? PLW_AUTO_RELOAD : PLW_RELOAD); }

static void start_reload(void)
{
    player.state = ST_RELOAD;
    player.set = &leon;
    player.anim = reload_move(weapon_in_hand());
    player.key = 0;
}

// The magazine (FUN_8003f050, EDD flag 0x200000 on the first reload event):
// the weapons of table 0x8009efc7 drop it from the hand; it falls (speed 0,
// +20 a frame, FUN_8003f218) and bounces once on the floor with ARMS sound
// 0x0e, the clink. Here the model keeps its magazine; only the clink plays,
// when it would land.
#define SND_MAGAZINE 0x0E
static int drops_magazine(int item) { return (item >= 0x02 && item <= 0x06) || item == 0x0F || item == 0x10; }

static void drop_magazine(void)
{
    static const int32_t at[3] = { 0, 0, 0 };
    int32_t p[3], vy = 0;
    leon_point(HAND_BONE, at, p);
    for (magazine_ticks = 0; p[1] <= player.y && magazine_ticks < 60; magazine_ticks++) {
        vy += 20;
        p[1] += vy;
    }
    if (!magazine_ticks)
        magazine_ticks = 1;
}

// a casing hits the floor (FUN_8002038c, see roomfx.c)
void game_casing_sound(int sound, int32_t x, int32_t y, int32_t z)
{
    sound_at(weapon_bank, sound, 0, x, y, z);
}

static void reload_tick(void)
{
    const Weapon *w = weapon_in_hand();
    if (!w || reload_move(w) >= leon.header->num_anims) { // no move for it: at once
        if (w)
            leon_sound(weapon_bank, w->reload_sound[w->load_event]);
        inventory_reload();
        player.state = ST_AIM;
        return;
    }
    for (int k = 0; k < 3; k++)
        if (w->reload_key[k] && player.key == w->reload_key[k]) {
            if (w->reload_sound[k] != SND_NONE)
                leon_sound(weapon_bank, w->reload_sound[k]);
            if (k == 0 && drops_magazine(w->item))
                drop_magazine();
            if (k == w->load_event)
                inventory_reload();
        }
    const ModelAnim *a = &leon.anims[player.anim];
    if (player.key + 1 < a->count) {
        player.key++;
    } else {
        player.state = ST_AIM;
        player.aim_raised = 1;
        player.anim = hold_move(w);
        player.key = 0;
    }
}

// The rocket launcher (item 0x11, Leon B's last fight). On key 1 of the
// fire move its frame handler (0x80041f28) starts the flash (effect 1,
// size 0x20) and smoke (effect 3 sub 2, 0x1a) 1100 along the barrel, a back
// blast behind (300, -900) and the rocket: core effect 2 sub 5 (frames 18-22,
// two sprites taking turns) along Leon's facing. It flies as fast as the
// effect's own movement, ROCKET_SPEED a tick, in a straight line until it touches an enemy (900 damage, the zombie table), a wall or
// ROCKET_RANGE, and bursts there - the shotgun's blast effects, large.
#define ROCKET_FX 0xF0          // roomfx number of the flying rocket
#define ROCKET_SPEED 768        // CORE00.ESP effect 2 sub 5: -70, 768, 0 along the hand (FUN_8001d070)
#define ROCKET_RANGE 24000
static struct {
    uint8_t active;
    int16_t dir;
    int32_t x, y, z, dy, flown;
    int16_t shown_speed;        // active 2: only to be seen (game_scene_rocket)
} rocket;

static void rocket_reset(void) { rocket.active = 0; }

static void rocket_blast(int32_t x, int32_t y, int32_t z)
{
    roomfx_kill2(ROCKET_FX);
    roomfx_spawn(1, 0x00, x, y, z, GUN_FX(0x1D) * 3, 0);
    roomfx_spawn(3, 0x0C, x, y, z, GUN_FX(0x1D) * 3, 0);
    roomfx_spawn(3, 0x0E, x, y - 500, z, GUN_FX(0x1D) * 2, 0);
    rocket.active = 0;
}

static void rocket_launch(void)
{
    static const int32_t mouth[3] = { 0, 1100, 0 };
    int32_t p[3];
    if (enemy_rocket_fired(player.x, player.z, player.dir))
        return; // the second tyrant: his end begins with the shot
    leon_point(HAND_BONE, mouth, p);
    if (rocket.active)
        rocket_blast(rocket.x, rocket.y, rocket.z);
    rocket.active = 1;
    rocket.dir = player.dir;
    rocket.x = p[0];
    rocket.y = p[1];
    rocket.z = p[2];
    rocket.flown = 0;
    // aimed up or down: it climbs or sinks toward chest height 6000 ahead
    rocket.dy = player.aim_posture == 1 ? -60 : player.aim_posture == 2 ? 60 : 0;
    roomfx_spawn_handle(ROCKET_FX, 2, 5, p[0], p[1], p[2], GUN_FX(0x10), player.dir / 8);
}

// The rocket of the second tyrant's end (0x8010346c): 1 it leaves Leon's hand toward dir (effect 2
// sub 5), 2 the same close by (the room's effect 0x27), 0 it is gone
void game_scene_rocket(int step, int16_t dir)
{
    roomfx_kill2(ROCKET_FX);
    rocket.active = 0;
    if (!step)
        return;
    static const int32_t hand[3] = { 600, 0, 400 };
    int32_t p[3];
    leon_point(HAND_BONE, hand, p);
    rocket.active = 2;
    rocket.dir = dir;
    rocket.x = p[0];
    rocket.y = p[1];
    rocket.z = p[2];
    rocket.shown_speed = step == 2 ? 300 : ROCKET_SPEED; // effect 0x27 sub 2: -30, 300, 0
    roomfx_spawn_handle(ROCKET_FX, step == 2 ? 0x27 : 2, step == 2 ? 0x0A : 0x0D, p[0], p[1], p[2], 0x1000 / 64, dir / 8);
    leon_sound(weapon_bank, 0);
}

void game_scene_blast(void) // sounds 0x10a, 0x20f
{
    leon_sound(weapon_bank, 0x0A);
    leon_sound(room_bank, 0x0F);
}

static void rocket_tick(void)
{
    if (rocket.active == 2) {
        rocket.x += (rocket.shown_speed * cosLerp(rocket.dir)) >> 12;
        rocket.z -= (rocket.shown_speed * sinLerp(rocket.dir)) >> 12;
        roomfx_set_pos(ROCKET_FX, rocket.x, rocket.y, rocket.z);
        return;
    }
    if (!rocket.active)
        return;
    int32_t dx = (ROCKET_SPEED * cosLerp(rocket.dir)) >> 12, dz = -((ROCKET_SPEED * sinLerp(rocket.dir)) >> 12);
    int32_t nx = rocket.x + dx, ny = rocket.y + rocket.dy, nz = rocket.z + dz;
    // 0x8001f0c4: whoever is in its box, all of them; else the first one at the floor below it
    static const int16_t box[3] = { -800, 1600, 800 };
    int inside;
    const int32_t at[3] = { nx, ny, nz }, low[3] = { nx, game_effect_floor(nx, ny, nz, &inside), nz };
    if (enemy_hit_box(at, rocket.dir, box, 0x11, HIT_ALL | HIT_HEIGHT, 0) >= 0 ||
        enemy_hit_box(low, rocket.dir, box, 0x11, HIT_HEIGHT, 0) >= 0) {
        rocket_blast(nx, ny, nz);
        return;
    }
    rocket.flown += ROCKET_SPEED;
    if (rocket.flown > ROCKET_RANGE || game_sight_blocked(rocket.x, ny, rocket.z, nx, ny, nz) ||
        ny > player.y || ny < player.y - 3 * LEVEL_HEIGHT) {
        rocket_blast(rocket.x, rocket.y, rocket.z);
        return;
    }
    rocket.x = nx;
    rocket.y = ny;
    rocket.z = nz;
    roomfx_set_pos(ROCKET_FX, nx, ny, nz);
}

// ---- Claire's weapons ----

// The rest of the Colt's shot: a puff backwards and a flat flash across the barrel
static void colt_effects(void)
{
    static const int32_t drum[3] = { 130, 280, 0 }, mouth[3] = { 130, 910, 0 };
    static const int16_t across[3] = { 0, 0, 1024 };
    roomfx_spawn_owned(1, 0x06, 0x80 | HAND_BONE, 0, drum, GUN_FX(0x10), player.dir / 8 + 2048);
    roomfx_spawn_turned(1, 0x07, 0x80 | HAND_BONE, 0, mouth, GUN_FX(0x30), 0, across);
}

// The grenade launcher (items 9-11, its kinds of rounds). Key 1 of the fire move: the round leaves it
// (0x8004154c; flight and burst: roomfx.c); the explosive one is five small ones at once, lobbed
// when aimed up. Key 8: with nothing left it stays open, else the move goes on: the case out, a new one
// in (EDD events: sounds 0x0E and 3). 1: the move is over.
static int launcher_tick(const Weapon *w)
{
    static const int32_t mouth[3] = { 120, 1200, 0 };
    static const struct { uint8_t falls; int16_t ahead, across; uint8_t row; } small[5] = {
        { 10, 600, 0, 0 }, { 20, 400, 100, 1 }, { 20, 400, -100, 1 }, { 40, 250, 50, 2 }, { 40, 250, -50, 2 } };
    static const int16_t lift[2][3] = { { 0, -120, -240 }, { 250, 200, 150 } }; // 0x80010d24
    static const uint8_t out[3] = { 13, 14, 13 }, in[3] = { 25, 22, 23 };
    int aim = player.aim_posture;
    if (player.key == 1 && w->item == 0x09) {
        for (int k = 0; k < 5; k++) {
            const int16_t speed[3] = { lift[aim == 1][small[k].row], small[k].ahead, small[k].across };
            roomfx_grenade(0x09, 0x80 | HAND_BONE, 0, mouth, 0x0A00 / 64, player.dir / 8, speed, small[k].falls);
        }
    } else if (player.key == 1) {
        static const int16_t speed[3] = { 0, 640, 0 };
        roomfx_grenade(w->item, 0x80 | HAND_BONE, 0, mouth, 0x1000 / 64, player.dir / 8, speed, 10);
    }
    if (player.key == 8 && inventory_equipped >= 0 && !inventory[inventory_equipped].count) {
        player.state = ST_AIM;
        player.anim = hold_move(w);
        player.key = 0;
        return 1;
    }
    if (player.key == out[aim])
        leon_sound(weapon_bank, 0x0E);
    if (player.key == in[aim])
        leon_sound(weapon_bank, 3);
    return 0;
}

// A grenade (roomfx.c), by its boxes: in flight 1000 above and below it, all of them, with the damage
// from near; what the burst reaches gets the one from the middle, but a flame's the one from near.
int game_grenade_hits(int32_t x, int32_t y, int32_t z, int dir_re2, int weapon, int burst)
{
    static const int16_t flight[3] = { -1400, 1400, 1000 }, blast[3] = { -2000, 4000, 2000 }, // 0x8001062c, 0x80010644
        cloud[2][3] = { { -600, 1200, 600 }, { -1200, 2400, 1200 } };                       // 0x80010668
    const int16_t *box = !burst ? flight : weapon == 0x09 ? blast : cloud[burst == 2];
    int from = !burst ? 1000 : 0;
    int to = !burst ? -1000 : weapon == 0x09 ? 900 : weapon == 0x0A && burst == 1 ? -1800 : 1800;
    int flags = HIT_HEIGHT | (!burst ? HIT_ALL : weapon == 0x0A ? 0 : HIT_MIDDLE);
    int16_t dir = (int16_t)(dir_re2 * 8 & 32767);
    const int32_t first[3] = { x, y + from, z }, second[3] = { x, y + to, z };
    if (burst == 3) // (0x8001063c)
        return enemy_hit_box(first, dir, cloud[0], weapon, HIT_HEIGHT | HIT_FAR, player.aim_posture) >= 0;
    int hit = enemy_hit_box(first, dir, box, weapon, flags, player.aim_posture) >= 0;
    hit |= enemy_hit_box(second, dir, box, weapon, flags, player.aim_posture) >= 0;
    return hit;
}

// The bow gun's bolts (0x80042810, 0x80042c60): three at once, the outer two a little apart, 800 a tick.
// Each turns for ten ticks to whoever is nearest ahead of it, the outer ones only within 3000. A wall or
// the floor holds it for 20 ticks, trembling; in an enemy it stays for 75.
#define BOLT_SPEED 800
enum { BOLT_OFF, BOLT_FLIES, BOLT_IN_WALL, BOLT_IN_ENEMY };
typedef struct {
    uint8_t state, turns, ticks, outer;
    int8_t slot, bone;          // in this part of that enemy: at and way in its frame
    int32_t at[3];
    int16_t way[3];             // where it points (4096 = 1)
} Bolt;
static Bolt bolts[6];
static uint8_t bolt_next;

static void bolts_reset(void) { memset(bolts, 0, sizeof(bolts)); }

static void bolts_launch(void)
{
    static const int32_t none[3];
    static const int8_t apart_z[3] = { 0, 100, -100 };
    int32_t hand[3];
    leon_point(HAND_BONE, none, hand);
    for (int k = 0; k < 3; k++) {
        Bolt *b = &bolts[bolt_next];
        bolt_next = (bolt_next + 1) % 6;
        const int32_t from[3] = { 200, 912, apart_z[k] };
        // a turn about the bolt's x by -+100, about its z by +-20 / 30 at random (of 4096)
        float yaw = -apart_z[k] * (6.2831853f / 4096.0f), roll = (rand() & 1 ? 1 : -1) * (k ? 30 : 20) * (6.2831853f / 4096.0f);
        const int32_t ahead[3] = { (int32_t)(-4096 * sinf(roll)), (int32_t)(4096 * cosf(roll) * cosf(yaw)),
                                   (int32_t)(4096 * cosf(roll) * sinf(yaw)) };
        int32_t tip[3];
        leon_point(HAND_BONE, from, b->at);
        leon_point(HAND_BONE, ahead, tip);
        for (int j = 0; j < 3; j++)
            b->way[j] = (int16_t)(tip[j] - hand[j]);
        b->state = BOLT_FLIES;
        b->turns = 10;
        b->outer = k != 0;
    }
}

static int bolt_dir(const Bolt *b)
{
    return (int)(atan2f((float)-b->way[2], (float)b->way[0]) * (32768.0f / 6.2831853f)) & 32767;
}

static int limited(int v, int most) { return v > most ? most : v < -most ? -most : v; }

// at most 64 (of 4096) up or down and 24 round toward a point (0x80042fe4)
static void bolt_turn(Bolt *b, const int32_t to[3])
{
    float dx = (float)(to[0] - b->at[0]), dy = (float)(to[1] - b->at[1]), dz = (float)(to[2] - b->at[2]);
    float flat = sqrtf((float)b->way[0] * b->way[0] + (float)b->way[2] * b->way[2]);
    int dir = bolt_dir(b), pitch = (int)(atan2f((float)b->way[1], flat) * (32768.0f / 6.2831853f));
    int want = (int)(atan2f(-dz, dx) * (32768.0f / 6.2831853f));
    dir += limited(((want - dir + 16384) & 32767) - 16384, 24 * 8);
    pitch += limited((int)(atan2f(dy, sqrtf(dx * dx + dz * dz)) * (32768.0f / 6.2831853f)) - pitch, 64 * 8);
    int32_t on = cosLerp((int16_t)pitch);
    b->way[0] = (int16_t)((on * cosLerp((int16_t)dir)) >> 12);
    b->way[1] = (int16_t)sinLerp((int16_t)pitch);
    b->way[2] = (int16_t)(-((on * sinLerp((int16_t)dir)) >> 12));
}

// ... it sticks in the part of an enemy next to it: its place and way in that part's frame
static void bolt_sticks(Bolt *b, int slot)
{
    static const int32_t none[3];
    int32_t t[3], p[3], at[3] = { 0, 0, 0 };
    int16_t way[3];
    int bone = enemy_near_part(slot, b->at);
    b->state = BOLT_OFF;
    if (bone < 0 || !enemy_part_point(slot, bone, none, t))
        return;
    for (int k = 0; k < 3; k++) { // three quarters of the way to the part's middle
        const int32_t axis[3] = { k == 0 ? 4096 : 0, k == 1 ? 4096 : 0, k == 2 ? 4096 : 0 };
        int32_t w = 0;
        enemy_part_point(slot, bone, axis, p);
        for (int j = 0; j < 3; j++) {
            at[k] += ((p[j] - t[j]) * ((b->at[j] - t[j]) / 4)) >> 12;
            w += (p[j] - t[j]) * b->way[j];
        }
        way[k] = (int16_t)(w >> 12);
    }
    memcpy(b->at, at, sizeof(at));
    memcpy(b->way, way, sizeof(way));
    b->slot = (int8_t)slot;
    b->bone = (int8_t)bone;
    b->ticks = 75;
    b->state = BOLT_IN_ENEMY;
}

static void bolts_tick(void)
{
    static const int16_t box[3] = { -500, 1500, 100 }; // 0x80010d30
    for (int i = 0; i < 6; i++) {
        Bolt *b = &bolts[i];
        if (b->state == BOLT_IN_WALL || b->state == BOLT_IN_ENEMY) {
            if (!--b->ticks)
                b->state = BOLT_OFF;
            continue;
        }
        if (b->state != BOLT_FLIES)
            continue;
        int32_t was[3], to[3];
        memcpy(was, b->at, sizeof(was));
        for (int k = 0; k < 3; k++)
            b->at[k] += (BOLT_SPEED * b->way[k]) >> 12;
        int target = b->turns ? enemy_bolt_target(b->at, (int16_t)bolt_dir(b), b->outer ? 3000 : 10000) : -1;
        if (target >= 0 && enemy_middle(target, to)) {
            bolt_turn(b, to);
            b->turns--;
        }
        int32_t surface = game_effect_water(b->at[0], b->at[2]);
        if (surface && was[1] < surface && b->at[1] >= surface)
            roomfx_spawn(0x1A, 5, b->at[0], surface, b->at[2], (0x418 + (rand() & 0xFF) * 2) / 64, 0);
        int slot = enemy_hit_box(b->at, (int16_t)bolt_dir(b), box, BOW_GUN, 0, player.aim_posture);
        if (slot >= 0) {
            game_casing_sound(0x0F, b->at[0], b->at[1], b->at[2]);
            bolt_sticks(b, slot);
            continue;
        }
        if (abs(b->at[0]) > 30000 || abs(b->at[1]) > 30000 || abs(b->at[2]) > 30000) {
            b->state = BOLT_OFF;
            continue;
        }
        int inside;
        int32_t ground = game_effect_floor(b->at[0], b->at[1], b->at[2], &inside);
        if (inside || ground < b->at[1] || b->at[1] > player.y + LEVEL_HEIGHT) {
            memcpy(b->at, was, sizeof(was));
            for (int step = 0; step < 4; step++) { // up to the wall, in quarters of a tick's way
                for (int k = 0; k < 3; k++)
                    to[k] = b->at[k] + ((BOLT_SPEED / 4 * b->way[k]) >> 12);
                ground = game_effect_floor(to[0], to[1], to[2], &inside);
                if (inside || ground < to[1])
                    break;
                memcpy(b->at, to, sizeof(to));
            }
            for (int k = 0; k < 3; k++) // its point goes in
                b->at[k] += (400 * b->way[k]) >> 12;
            game_casing_sound(0x0A, b->at[0], b->at[1], b->at[2]);
            b->state = BOLT_IN_WALL;
            b->ticks = 20;
        }
    }
}

// A bolt is a square rod in the PLW (its third part: 163 to 534 behind its middle, 41 thick)
static void draw_bolts(void)
{
    for (int i = 0; i < 6; i++) {
        const Bolt *b = &bolts[i];
        if (b->state == BOLT_OFF)
            continue;
        int32_t at[3] = { b->at[0], b->at[1], b->at[2] }, way[3] = { b->way[0], b->way[1], b->way[2] };
        if (b->state == BOLT_IN_ENEMY) {
            int32_t tip[3];
            const int32_t ahead[3] = { at[0] + way[0], at[1] + way[1], at[2] + way[2] };
            if (!enemy_part_point(b->slot, b->bone, ahead, tip) || !enemy_part_point(b->slot, b->bone, b->at, at))
                continue;
            for (int k = 0; k < 3; k++)
                way[k] = tip[k] - at[k];
        }
        if (b->state == BOLT_IN_WALL)
            way[1] += (b->ticks & 1 ? 1 : -1) * b->ticks * 8 * 6;
        float len = sqrtf((float)way[0] * way[0] + (float)way[2] * way[2]);
        // across it, level; and the third one upright to both
        float ax = len > 1 ? -way[2] / len : 1, az = len > 1 ? way[0] / len : 0;
        const float side[2][3] = { { ax, 0, az }, { -way[1] / 4096.0f * az, len / 4096.0f, way[1] / 4096.0f * ax } };
        int16_t c[4][3], back[3];
        for (int k = 0; k < 3; k++) {
            back[k] = (int16_t)(-371 * way[k] / 4096);
            c[0][k] = (int16_t)(41 * side[0][k]);
            c[1][k] = (int16_t)(41 * side[1][k]);
            c[2][k] = -c[0][k];
            c[3][k] = -c[1][k];
        }
        glBindTexture(0, 0);
        glPolyFmt(POLY_ALPHA(31) | POLY_CULL_NONE | POLY_ID(1));
        glPushMatrix();
        glTranslatef32(at[0] - 163 * way[0] / 4096, at[1] - 163 * way[1] / 4096, at[2] - 163 * way[2] / 4096);
        glBegin(GL_QUADS);
        for (int f = 0; f < 4; f++) {
            const int16_t *p = c[f], *q = c[(f + 1) & 3];
            int grey = f & 1 ? 150 : 90;
            glColor3b(grey, grey, grey);
            glVertex3v16(p[0], p[1], p[2]);
            glVertex3v16(q[0], q[1], q[2]);
            glVertex3v16(q[0] + back[0], q[1] + back[1], q[2] + back[2]);
            glVertex3v16(p[0] + back[0], p[1] + back[1], p[2] + back[2]);
        }
        glEnd();
        glPopMatrix(1);
        glColor3b(255, 255, 255);
    }
}

// The spark shot (handler 0x80044b7c, phase 2 0x80044bb8): move 10 is a shot into the air; whoever stands in
// front of it is noted, and on key 4 the long move 11 begins with another round: on its key 1 the lightning
// goes over (effect 6 sub 2, 0x8001e294) and hits all who are at that one's middle.
enum { PLW_SPARK = 10, PLW_SPARK_HITS = 11 };
static const int32_t spark_mouth[3] = { 130, 1720, 0 };
static int spark_target = -1;

static void spark_fire(InvSlot *slot)
{
    spark_target = enemy_in_shot(player.x, player.y, player.z, player.dir, SPARK_SHOT, 0);
    if (spark_target < 0)
        spark_target = enemy_in_shot(player.x, player.y, player.z, player.dir, SPARK_SHOT, AIM_DOWN);
    player.anim = PLW_FIRST + PLW_SPARK;
    take_round(slot);
    leon_sound(weapon_bank, 0);
}

// pieces of 432 along the barrel, each turned at random; drop: how much lower each one starts
static void spark_line(int type, int size, int pieces, int32_t drop, int dir_re2, int lean)
{
    int32_t at[3] = { spark_mouth[0], spark_mouth[1], spark_mouth[2] };
    for (int k = 0; k < pieces; k++) {
        const int near = type == 1; // toward somebody
        const int16_t turn[3] = { (int16_t)(near ? rand() % 30 * 10 - 150 : 0), (int16_t)(rand() % 50 * 40 - 1000),
                                  (int16_t)(near ? 824 + rand() % 20 * 30 + lean + (rand() & 1) * 2048
                                                 : rand() & 1 ? 1024 : 3072) };
        roomfx_spawn_turned(6, type, 0x80 | HAND_BONE, 0, at, size / 64, dir_re2, turn);
        at[0] -= drop;
        at[1] += 432;
    }
}

static void spark_strikes(void)
{
    static const int16_t box[3] = { -200, 400, 200 }; // 0x80010604
    int32_t from[3], to[3];
    leon_point(HAND_BONE, spark_mouth, from);
    leon_sound(weapon_bank, 0x10);
    roomfx_spawn_owned(6, 0x02, 0x80 | HAND_BONE, 0, spark_mouth, 0x1000 / 64, player.dir / 8); // its light
    if (!enemy_middle(spark_target, to))
        return;
    enemy_hit_box(to, player.dir, box, SPARK_SHOT, HIT_ALL | HIT_HEIGHT, 0);
    float dx = (float)(to[0] - from[0]), dy = (float)(to[1] - from[1]), dz = (float)(to[2] - from[2]);
    int pieces = (int)(sqrtf(dx * dx + dy * dy + dz * dz) / 432);
    if (pieces < 1)
        pieces = 1;
    int dir = (int)(atan2f(-dz, dx) * (4096.0f / 6.2831853f)) - player.dir / 8;
    spark_line(1, 0x2600, pieces, (to[1] - from[1]) / pieces, dir, abs(to[1] - from[1]) / 5);
}

static void spark_tick(const Weapon *w)
{
    if (inventory_equipped < 0)
        return;
    static const int32_t flash_at[3] = { 130, 1300, 0 };
    InvSlot *slot = &inventory[inventory_equipped];
    int first = player.anim == PLW_FIRST + PLW_SPARK;
    if (player.key + 1 >= leon.anims[player.anim].count) {
        player.state = ST_AIM;
        player.anim = hold_move(w);
        player.key = 0;
        return;
    }
    player.key++;
    if (first && player.key == 1) {
        roomfx_spawn_owned(1, 0x28, 0x80 | HAND_BONE, 0, flash_at, GUN_FX(0x18), 0);
        if (spark_target < 0) {
            game_flash_light();
            spark_line(4, 0x2000, 19, 0, player.dir / 8, 0);
        }
    }
    if (first && player.key == 4 && spark_target >= 0) {
        player.anim = PLW_FIRST + PLW_SPARK_HITS;
        player.key = 0;
        player.shot = 1;
        take_round(slot);
    } else if (!first && player.key == 1) {
        spark_strikes();
    }
    if (player.water && player.water < player.y && player.key < 6 && (player.key & 1)) // 0x8003f61c: it boils round her
        for (int k = 0; k < 4; k++)
            roomfx_spawn(0x1A, 0, player.x, player.water, player.z, ((k < 2 ? 0x818 : 0xC00) + (rand() & 0xFF) * 4) / 64,
                         player.dir / 8 + k * 1024 - (rand() & 0xFF) * 4);
}

static void fire(void)
{
    const Weapon *w = weapon_in_hand();
    if (!w || inventory_equipped < 0)
        return;
    InvSlot *slot = &inventory[inventory_equipped];
    if (w->item != 0x01 && slot->count == 0)
        return;
    if (w->item == GATLING || slot->count == ENDLESS)
        flag_set(1, 8, 1); // a special weapon was used (FUN_8006541c): 50 points less in the end
    player.state = ST_FIRE;
    player.set = &leon;
    player.key = 0;
    player.shot = w->item != GATLING; // its barrels only start to turn
    if (w->item == GATLING) {
        player.anim = PLW_FIRST + PLW_SPIN_UP;
        player.auto_stop = 0;
        leon_sound(weapon_bank, 0x0B);
        return;
    }
    if (is_auto(w->item)) { // continuous: auto_fire_tick does the rest
        player.anim = PLW_FIRST + auto_fire[player.aim_posture];
        player.auto_stop = 0;
        player.key = -1;
        return;
    }
    if (w->item == SPARK_SHOT) {
        spark_fire(slot);
        return;
    }
    if (w->item != 0x01)
        take_round(slot);
    if (w->item == BOW_GUN) { // three at a time (0x80040a4c)
        take_round(slot);
        take_round(slot);
        bolts_launch();
    }
    player.anim = PLW_FIRST + plw_fire[player.aim_posture];
    leon_sound(weapon_bank, 0);
    if (w->item != 0x11 && w->item != 0x01) // the rocket hits when it gets there (rocket_tick), the knife by knife_tick
        enemy_hit(player.x, player.y, player.z, player.dir, w->range, w->item, w->damage, player.aim_posture);
}

// One tick of continuous fire (phase 2, 0x80044584, frame handlers SMG
// 0x80041d08 / flamethrower 0x80041e4c): the fire move loops while A is held;
// let go or out of ammunition: the stop move, then aiming again.
static void auto_fire_tick(const Weapon *w)
{
    InvSlot *slot = &inventory[inventory_equipped];
    const ModelAnim *a = &leon.anims[player.anim];
    if (player.auto_stop) {
        if (player.key + 1 < a->count) {
            player.key++;
        } else {
            player.state = ST_AIM;
            player.anim = PLW_FIRST + auto_hold[player.aim_posture];
            player.key = 0;
        }
        return;
    }
    if (!player.fire_held || slot->count == 0) {
        player.auto_stop = 1;
        player.anim = PLW_FIRST + auto_stop[player.aim_posture];
        player.key = 0;
        return;
    }
    if (player.anim != PLW_FIRST + auto_fire[player.aim_posture]) { // the aim changed
        player.anim = PLW_FIRST + auto_fire[player.aim_posture];
        player.key = 0;
        if (w->item == 0x10)
            leon_sound(weapon_bank, 0x0D);
    } else {
        player.key = (player.key + 1) % a->count;
    }
    int k = player.key;
    // ammunition
    if (w->item == 0x10 || k % 3 == 0) {
        if (++player.ammo_tick >= 8) {
            player.ammo_tick = 0;
            take_round(slot);
        }
    }
    player.shot = 1;
    // the hit check: every third frame (0x8009ea14: 00 01 ff 02 fe ff); the flames hit by themselves (game_flame_hits)
    if (w->item == 0x0F && k % 3 == 0)
        enemy_hit(player.x, player.y, player.z, player.dir, w->range, w->item, w->damage, player.aim_posture);
    int32_t p[3];
    if (w->item == 0x0F) {
        if (k % 3 == 1) { // a shot: flash and fire at the muzzle
            const int32_t muzzle[3] = { 70, 1000, -60 };
            roomfx_spawn_owned(1, 0x01, 0x80 | HAND_BONE, 0, muzzle, GUN_FX(0x10), 0);
            roomfx_spawn_owned(3, 0x0C, 0x80 | HAND_BONE, 0, muzzle, GUN_FX(0x10), 0);
            leon_sound(weapon_bank, 0);
        }
        if (k % 6 == 1) { // a casing
            const int32_t port[3] = { 170, 280, 80 };
            leon_point(HAND_BONE, port, p);
            throw_casing(CASING_HANDGUN, 0x4B0, p);
        }
    } else {
        if (k % 3 == 1) { // the flame
            const int32_t nozzle[3] = { 150, 1200, 0 };
            roomfx_spawn_owned(3, 0x1D, 0x80 | HAND_BONE, 0, nozzle, GUN_FX(0x12), player.dir / 8); // along the barrel
        }
        if (k == 1)
            leon_sound(weapon_bank, 0);
        if (k == 11)
            leon_sound(weapon_bank, 0x0B);
    }
}

// One tick of the gatling gun (phase 2, 0x800453d8; its frame handler 0x80041fe8)
static void gatling_tick(const Weapon *w)
{
    const int up = PLW_FIRST + PLW_SPIN_UP, loop = PLW_FIRST + PLW_SPIN_FIRE, down = PLW_FIRST + PLW_SPIN_DOWN;
    if (player.anim == down && player.fire_held)
        player.auto_stop = 0;   // A again: the move plays to its end, then it fires
    if (player.anim != loop) {
        if (player.key + 1 < leon.anims[player.anim].count) {
            player.key++;
        } else if (player.anim == up || !player.auto_stop) {
            player.anim = loop;
            player.key = -1;
        } else {
            player.state = ST_AIM;
            player.anim = PLW_FIRST + auto_hold[0];
            player.key = 0;
        }
        if (player.anim != loop)
            return;
    }
    if (!player.fire_held && player.key >= 0) {
        player.anim = down;
        player.key = 0;
        player.auto_stop = 1;
        leon_sound(weapon_bank, 0x0C);
        return;
    }
    player.key = (player.key + 1) % leon.anims[loop].count;
    player.shot = 1;
    // the hit check: two frames of three (0x8009ea70: 00 02 ff 01), with its lock time of two ticks one hit
    if (player.key % 3 == 0)
        enemy_hit(player.x, player.y, player.z, player.dir, w->range, w->item, w->damage, 0);
    if (player.key % 3 == 1) {
        const int32_t muzzle[3] = { -200, 1230, 0 };
        roomfx_spawn_owned(1, 0x00, 0x80 | HAND_BONE, 0, muzzle, GUN_FX(0x10), 0);
        roomfx_spawn_owned(3, 0x0C, 0x80 | HAND_BONE, 0, muzzle, GUN_FX(0x0A), 0);
        leon_sound(weapon_bank, 0);
    }
    if (player.key % 6 == 1) {
        const int32_t smoke[3] = { -200, 400, 0 }, port[3] = { -200, 130, 20 };
        int32_t p[3];
        roomfx_spawn_owned(3, 0x0C, 0x80 | HAND_BONE, 0, smoke, GUN_FX(0x12), 0);
        leon_point(HAND_BONE, port, p);
        throw_casing(CASING_HANDGUN, 0xA00 + rand() % 10 * 0x14, p);
    }
}

// The custom handgun (handler 0x80044ff0, phase 2 0x8004502c) fires a burst: with A held another
// round on keyframes 3 and 6 of its move, otherwise the move goes on from keyframe 10. (Flag 4:0x7e
// would keep it to single shots; a new game clears it and nothing on disc 1 sets it.)
#define CUSTOM_HANDGUN 0x04
static void burst_tick(const Weapon *w)
{
    InvSlot *slot = &inventory[inventory_equipped];
    if (player.key != 3 && player.key != 6)
        return;
    if (!player.fire_held || slot->count == 0 || (player.key == 3 && flag_get(4, 0x7E))) {
        player.key = 10;
        return;
    }
    take_round(slot);
    player.shot = 1;
    leon_sound(weapon_bank, 0);
    enemy_hit(player.x, player.y, player.z, player.dir, w->range, w->item, w->damage, player.aim_posture);
}

// The knife (FUN_8003f7d4): on keys 7-11 of the slash whoever is in a small box at the hand, 200
// lower than it; the weapon's sound 6 when it cuts
static void knife_tick(void)
{
    static const int32_t none[3];
    static const int16_t box[3] = { -200, 1000, 500 };
    int32_t p[3];
    if (player.key < 7 || player.key > 11)
        return;
    leon_point(HAND_BONE, none, p);
    p[1] += 200;
    if (enemy_hit_box(p, player.dir, box, 0x01, HIT_HEIGHT | (player.aim_posture == AIM_DOWN ? HIT_LEVEL : 0),
                      player.aim_posture) >= 0)
        leon_sound(weapon_bank, 6);
}

// One of the flamethrower's flames (0x80022b0c), every tick: whoever is in a box behind its point
int game_flame_hits(int32_t x, int32_t y, int32_t z, int dir_re2)
{
    static const int16_t box[3] = { -1400, 1600, 800 };
    const int32_t at[3] = { x, y, z };
    return enemy_hit_box(at, (int16_t)(dir_re2 * 8 & 32767), box, 0x10, HIT_HEIGHT, player.aim_posture) >= 0;
}

// aiming / firing per DS frame; returns 1 while the weapon is up
static int update_aim(uint32_t held, uint32_t down)
{
    const Weapon *w = weapon_in_hand();
    if (player.state == ST_RELOAD)
        return 1; // the reload plays to its end (phase 4 checks no buttons)
    if (!w || (!(held & KEY_R) && !(player.state == ST_FIRE && player.key <= w->lower_key))) {
        if (player.state == ST_FIRE && w && w->item == GATLING)
            leon_sound(weapon_bank, 0x0C);
        if (player.state == ST_AIM || player.state == ST_FIRE)
            player.state = ST_IDLE;
        return 0;
    }
    if (player.state != ST_AIM && player.state != ST_FIRE) {
        player.state = ST_AIM;
        player.aim_raised = 0;
        player.set = &leon;
        player.anim = PLW_FIRST + PLW_RAISE;
        player.key = 0;
        // the control TYPE A does not turn to anybody (0x800cc2c8 bit 0x1f)
        player.aim_target = settings.aim == AIM_MANUAL ? -1
            : enemy_aim_target(player.x, player.y, player.z, w->range ? w->range * 3 : 0, &player.aim_x, &player.aim_z);
        player.aim_change = 0;
    }
    // the gatling gun and the rocket launcher only straight on (0x80040210; they have no other moves)
    player.aim_posture = w->item == GATLING || w->item == 0x11 || w->item == SPARK_SHOT ? 0 : (held & KEY_UP) ? 1 : (held & KEY_DOWN) ? 2 : 0;
    // TYPE C: L turns to another target, 0xd8 a tick for at most 12 ticks (FUN_800424d0)
    if (settings.aim == AIM_AUTO && (down & KEY_L) && player.state == ST_AIM && player.aim_raised && !player.aim_change) {
        player.aim_target = enemy_aim_change(player.aim_target, player.x, player.y, player.z, player.dir,
                                             &player.aim_x, &player.aim_z);
        if (player.aim_target >= 0)
            player.aim_change = 12 * DS_HZ / GAME_HZ;
    }
    int changing = player.aim_change > 0;
    if (changing)
        player.aim_change--;
    if (player.aim_target >= 0 && (!player.aim_raised || changing)) {
        int want = (int)(atan2f((float)-(player.aim_z - player.z), (float)(player.aim_x - player.x)) *
                         32768.0f / (2.0f * 3.14159265f)) & 32767;
        int diff = ((want - (player.dir & 32767) + 16384) & 32767) - 16384, step = TURN_PER_FRAME(0xD8);
        player.dir += diff > step ? step : diff < -step ? -step : diff;
        if (diff > -0x10 * 8 && diff < 0x10 * 8)
            player.aim_change = 0;
    } else {
        int turn = TURN_PER_FRAME(player.state == ST_FIRE ? (is_auto(w->item) ? 0x20 : 8) : 64);
        if (held & KEY_RIGHT)
            player.dir += turn;
        if (held & KEY_LEFT)
            player.dir -= turn;
    }
    player.fire_held = (held & KEY_A) && (held & KEY_R);
    if (player.state == ST_AIM && player.aim_raised)
        player.anim = hold_move(w), player.key = 0;
    // phase 1 (0x80040128): a loaded weapon fires; an empty one reloads on a
    // new press if there is ammunition, else it clicks
    if ((held & KEY_A) && (held & KEY_R) && player.state == ST_AIM && player.aim_raised && !changing) {
        if (w->item == 0x01 || inventory[inventory_equipped].count > 0)
            fire();
        else if (!(down & KEY_A))
            ;
        else if (inventory_spare_ammo() && !is_launcher(w->item)) // (0x8004035c: that one only by the menu)
            start_reload();
        else
            leon_sound(weapon_bank, SND_EMPTY);
    }
    return 1;
}

static void update_player_frame(uint32_t held, uint32_t down)
{
    if (player.state >= ST_CLIMB)
        return; // special move or the room script in progress: no control
    if (flag_get(2, 7) || die.step != DIE_OFF)
        held = down = 0; // a cutscene runs (the scripts set flag 2:7 around them), or the partner's death
    if (scene_pose)
        held = KEY_R;
    update_weapon_model();
    if (update_aim(held, down))
        return;
    PlayerState st = ST_IDLE;
    if (held & KEY_UP)
        st = (held & KEY_B) ? ST_RUN : ST_WALK;
    else if (held & KEY_DOWN)
        st = ST_BACK;
    else if (held & (KEY_LEFT | KEY_RIGHT))
        st = ST_TURN; // pl_move_04: walks on the spot while turning
    player.state = st;

    int h = health_level();
    int turn = TURN_PER_FRAME(st == ST_RUN ? turn_run[h] : st == ST_BACK ? turn_back[h]
                              : st == ST_WALK ? turn_walk[h] : turn_spot[h]);
    if (held & KEY_RIGHT)
        player.dir += turn;
    if (held & KEY_LEFT)
        player.dir -= turn;

    set_anim(st == ST_RUN ? ANIM_RUN : (st == ST_IDLE ? ANIM_IDLE : ANIM_WALK));
}

// every game tick: next keyframe and its root motion
// Floor sound under Leon (FUN_8004f078): last matching FLR area of his floor.
static int floor_sound(void)
{
    if (player.water) // FUN_8005797c: in water the splashing steps
        return 0x1A;
    int floor = player_floor();
    for (int i = room.header->num_flr - 1; i >= 0; i--) {
        const RoomFloorSound *f = &room.floor_sounds[i];
        if ((f->floor & 0x80) || (f->floor & 0x7F) != floor)
            continue;
        if (player.x >= f->x && player.x <= f->x + f->w && player.z >= f->z && player.z <= f->z + f->d)
            return f->sound;
    }
    return FLOOR_SOUND_DEFAULT;
}

static void step_forward(int32_t dist)
{
    player.x += (dist * cosLerp(player.dir)) >> 12;
    player.z -= (dist * sinLerp(player.dir)) >> 12;
}

// Root motion between two keyframes of the current animation: forward along
// Leon's facing (speed x) and, if asked, up/down (speed y, -Y is up).
static void special_root_motion(int k0, int k1, int with_y)
{
    const Model *m = player.set;
    const ModelAnim *a = &m->anims[player.anim];
    const ModelFrame *f0 = model_frame(m, ANIM_FRAME(m->anim_pool[a->first + k0]));
    const ModelFrame *f1 = model_frame(m, ANIM_FRAME(m->anim_pool[a->first + k1]));
    step_forward(f1->speed[0] - f0->speed[0]);
    if (with_y)
        player.y += f1->speed[1] - f0->speed[1];
}

static void fall_tick(void)
{
    int object;
    int32_t ground = fall_ground(player.y, &object);
    player.y += player.fall_speed * 30;
    player.fall_speed++;
    if (player.y > ground - 300) {
        player.y = ground;
        player.on_object = object;
        player.state = ST_LAND;
        set_special_anim(RBJ_LAND);
        player.key = 4;
        leon_step(room_bank, floor_sound());
    } else { // 0x80033224, on the floor he is falling through
        push_out(&player.x, &player.z, 1 << 24, 1 << 24, body_half(PLAYER_RADIUS), player.y / FLOOR_HEIGHT * FLOOR_HEIGHT,
                 BOX_PLAYER);
    }
    check_camera_switch();
}

// Special moves, one keyframe per game tick like the PS1.
// Climbing (state 8): RBJ climb animation; at frame 29 its root motion moves
// Leon 1000 forward and one level (1800) up onto the box.
// Jumping down (state 9, pl_move_09 0x8003ba78): RBJ jump up to frame 14, then 1000 forward
// and 550 down at once (the fall pose is drawn that much higher) and y += speed * 30 with speed
// starting at 5 and rising by one per tick, until he is less than 300 above what is under him,
// asked anew every tick; the boxes push him out meanwhile. The landing starts on key 4.
static void special_move_tick(void)
{
    const ModelAnim *a = &player.set->anims[player.anim];
    int prev = player.key;
    int last = player.key + 1 >= a->count;
    switch (player.state) {
    case ST_CLIMB:
        if (last) {
            player.state = ST_IDLE;
            set_anim(ANIM_IDLE);
            check_camera_switch();
            break;
        }
        player.key++;
        if (player.type == PLAYER_SHERRY && player.key == 57 && (rand() & 3)) // 0x8003b8c8: she
            player.key = 86; // hangs there and gathers her strength only one time in four
        special_root_motion(prev, player.key, 1);
        break;
    case ST_JUMP:
        if (last || player.key >= (player.type == PLAYER_SHERRY ? JUMP_FALL_KEY_SHERRY : JUMP_FALL_KEY)) {
            int sherry = player.type == PLAYER_SHERRY; // 0x8003bb84
            player.state = ST_FALL;
            player.fall_speed = sherry ? 3 : 5;
            step_forward(sherry ? 600 : 1000);
            player.y += sherry ? 150 : 550;
            set_special_anim(RBJ_FALL);
            fall_tick();
            break;
        }
        player.key++;
        special_root_motion(prev, player.key, 0);
        break;
    case ST_FALL:
        if (!last)
            player.key++;
        fall_tick();
        break;
    case ST_LAND:
        if (last) {
            player.state = ST_IDLE;
            set_anim(ANIM_IDLE);
        } else {
            if (player.key == 6)
                leon_step(room_bank, floor_sound() + 1); // the other foot
            player.key++;
        }
        break;
    case ST_PUSH:
        push_tick();
        check_camera_switch(); // he walks along with the statue or crate: the cuts go on
        break;
    case ST_PICKUP: // pl_move_06
        if (crouch_phase == 0) {
            if (!last) {
                player.key++;
            } else if (crouch_for) {
                crouch_phase = 1;
                item_question(crouch_for);
            } else {
                crouch_phase = 2;
            }
        } else if (crouch_phase == 1) {
            if (!pickup) // answered (pickup_step)
                crouch_phase = 2;
        } else if (player.key > 0) {
            player.key--;
        } else {
            crouch_for = NULL;
            player.state = ST_IDLE;
            set_anim(ANIM_IDLE);
        }
        break;
    default:
        break;
    }
}

// Box of the given shape (9 = climb up, 10 = jump down) right in front of
// Leon on his floor, or NULL.
static const RoomBox *box_in_front(int shape)
{
    uint32_t floor_bit = 1u << player_floor();
    int32_t px = player.x + ((CLIMB_REACH * cosLerp(player.dir)) >> 12);
    int32_t pz = player.z - ((CLIMB_REACH * sinLerp(player.dir)) >> 12);
    for (int i = 0; i < room.header->num_boxes; i++) {
        const RoomBox *b = &room.boxes[i];
        if (b->shape != shape || !(b->floors & floor_bit) || !(b->flag & BOX_PLAYER)) // off: 112's floor before it breaks
            continue;
        if (px >= b->x && px <= b->x + b->w && pz >= b->z && pz <= b->z + b->d)
            return b;
    }
    return NULL;
}

// A pressed with no trigger in reach: climb up or jump down if possible.
static void try_special_move(uint32_t pressed)
{
    if (!(pressed & KEY_A) || player.state >= ST_CLIMB)
        return;
    if (rbj_moves != (player.type == PLAYER_SHERRY ? 2 : 1))
        return; // this room has no climb animations for this character
    const RoomBox *b = box_in_front(SHAPE_CLIMB_UP);
    int crate = b ? -1 : object_to_climb();
    if (crate >= 0) { // FUN_80035148: onto a crate (0x800c79d8 = the object)
        player.dir = ((player.dir + 4096) & ~8191) & 32767;
        player.state = ST_CLIMB;
        player.slope = -1;
        player.on_object = crate;
        set_special_anim(RBJ_CLIMB);
    } else if (!b && player.on_object >= 0) { // ... and down from it, where there is room
        if (crate_jump()) {
            player.dir = ((player.dir + 4096) & ~8191) & 32767;
            player.state = ST_JUMP;
            player.slope = -1;
            player.on_object = -1;
            set_special_anim(RBJ_JUMP);
        }
    } else if (b) {
        // face the box square on (the PS1 turns Leon first, pl_move_08 case 1)
        if (player.x < b->x)
            player.dir = 0;           // +X
        else if (player.x > b->x + b->w)
            player.dir = 16384;       // -X
        else if (player.z < b->z)
            player.dir = 24576;       // +Z
        else
            player.dir = 8192;        // -Z
        player.state = ST_CLIMB;
        player.slope = -1;
        set_special_anim(RBJ_CLIMB);
    } else if (box_in_front(SHAPE_JUMP_DOWN)) {
        player.state = ST_JUMP;
        player.slope = -1;
        set_special_anim(RBJ_JUMP);
    }
}

// To-fu loses crumbs: effect 0x01262000 at a random point of his block
static void tofu_crumb(void)
{
    if (player.type != PLAYER_TOFU)
        return;
    int32_t at[3] = { 256 - 2 * (rand() & 0xFF), -744 - 2 * (rand() & 0xFF), 256 - 2 * (rand() & 0xFF) }, p[3];
    leon_point(0, at, p);
    roomfx_spawn(1, 0x26, p[0], p[1], p[2], 0x2000 / 64, (player.dir / 8 + 2304 - 2 * (rand() & 0xFF)) & 0xFFF);
}

static void update_player_tick(void)
{
    PlayerState st = player.state;
    if (magazine_ticks && !--magazine_ticks)
        leon_sound(weapon_bank, SND_MAGAZINE);
    if (st == ST_DEAD && player.set == &leon) { // killed outside a grab: falls
        if (player.key + 1 < leon.anims[player.anim].count)
            player.key++;
        else if (player.pool < 60)
            player.pool++;
        return;
    }
    if (st >= ST_GRABBED)
        return; // the enemy moves him
    if (st == ST_HURT) {
        hurt_tick();
        return;
    }
    if (st == ST_SCRIPT) {
        script_move_tick();
        return;
    }
    if (st >= ST_CLIMB) {
        special_move_tick();
        return;
    }
    if (st == ST_RELOAD) {
        reload_tick();
        return;
    }
    if (st == ST_FIRE && weapon_in_hand() && weapon_in_hand()->item == SPARK_SHOT) {
        spark_tick(weapon_in_hand());
        return;
    }
    if (st == ST_FIRE && weapon_in_hand() && is_auto(weapon_in_hand()->item)) {
        if (weapon_in_hand()->item == GATLING)
            gatling_tick(weapon_in_hand());
        else
            auto_fire_tick(weapon_in_hand());
        return;
    }
    if (st == ST_AIM || st == ST_FIRE) {
        const ModelAnim *wa = &leon.anims[player.anim];
        if (player.key + 1 < wa->count) {
            player.key++;
            const Weapon *w = st == ST_FIRE ? weapon_in_hand() : NULL;
            if (w && w->item == 0x01 && !(player.key & 7)) // 0x8003fc34
                tofu_crumb();
            if (w && w->item == CUSTOM_HANDGUN)
                burst_tick(w);
            if (w && w->item == 0x01)
                knife_tick();
            if (w && w->item != 0x01) {
                if (player.key < 8 && (w->hit_keys >> player.key & 1)) // the shot shape's later checks
                    enemy_hit(player.x, player.y, player.z, player.dir, w->range, w->item, w->damage,
                              player.aim_posture);
                shot_effects(w);
                if (w->item == 0x11 && player.key == 1)
                    rocket_launch();
                if (w->item == COLT && player.key == 2)
                    colt_effects();
                if (is_launcher(w->item) && launcher_tick(w))
                    return;
                // EDD flag 0x100000 on the fire move: the pump
                if (w->pump_key[player.aim_posture] && player.key == w->pump_key[player.aim_posture])
                    leon_sound(weapon_bank, w->pump_sound);
            }
        }
        else if (st == ST_AIM)
            player.aim_raised = 1;
        else
            player.state = ST_AIM; // shot over: back to holding
        return;
    }
    const ModelAnim *a = &leon.anims[player.anim];
    int prev = player.key;
    if (st == ST_BACK)
        player.key = (player.key + a->count - 1) % a->count;
    else
        player.key = (player.key + 1) % a->count;

    if (st == ST_RUN && (player.key & 7) == 7) // 0x8003a210
        tofu_crumb();

    // footsteps: keyframes flagged 0x4000 (0x2000 = other foot, only picks the
    // PS1 voice); the sound depends on the floor (FUN_8005797c)
    uint16_t entry = leon.anim_pool[a->first + player.key];
    if (st != ST_IDLE && (entry & ANIM_FLAG_STEP)) {
        if (player.type == PLAYER_TOFU) // whatever the floor, from his own voices (0x8005797c)
            leon_step(voice_bank, 11 + (st == ST_RUN ? 1 : 0));
        else
            leon_step(room_bank, floor_sound() + (st == ST_RUN ? 1 : 0));
        // a splash where the water is above his feet (pl_move_01_walk 0x80039cf0:
        // the room's effect 0x1a at each foot, the surface less than 300 above it)
        if (player.water && player.water < player.y + 300)
            roomfx_spawn(0x1A, 0, player.x, player.water, player.z, (0x60C + (rand() & 0xFF) * 4) / 64, player.dir / 8);
    }

    if (st != ST_IDLE && st != ST_TURN) {
        // root motion: cumulative distance along +X between the two keyframes
        int k0 = st == ST_BACK ? player.key : prev;
        int k1 = st == ST_BACK ? prev : player.key;
        int32_t s0 = k1 == 0 ? 0 : model_frame(&leon, ANIM_FRAME(leon.anim_pool[a->first + k0]))->speed[0];
        int32_t s1 = model_frame(&leon, ANIM_FRAME(leon.anim_pool[a->first + k1]))->speed[0];
        int32_t step = s1 - s0;
        if (step < 0)
            step = s1;
        if (player.water && player.water < player.y - 500) // deep water: a third slower (0x80039dac)
            step -= step / 3;
        move_forward(st == ST_BACK ? -step : step);
        check_camera_switch();
    }
}

// ---------------------------------------------------------------- main
// What a game broken off leaves behind (RESET, his death, the ending): questions still open, moves
// half done. The room's own goes in load_room and enter_room, the game's in new_game_state / load_game.
static void play_reset(void)
{
    key_used = key_asking = 0;
    pickup = drawer_asking = drawer_item = crouch_for = NULL;
    drawer_look = 0;
    crouch_phase = 0;
    drawer_cam = -1;
    door_noted.type = 0;
    near_aot = NULL;
    message_text = NULL;
    pending_keys = script_pressed = 0;
    game_tick_acc = 0;
    magazine_ticks = 0;
    slow_motion = 0;
    killer.type = 0;
    map_was_shown = 0;
    tofu_poison = 0;
    player.shot = player.water = player.zone = player.status = 0;
    player.fire_held = player.auto_stop = player.ammo_tick = 0;
    player.down = player.hurt_ticks = player.push_step = 0;
    memset(&player.fling, 0, sizeof(player.fling));
}

int main(void)
{
    lcdMainOnBottom(); // the game below, where the menus can be touched; the map above
    videoSetMode(MODE_5_3D);
    // Default slots only: libnds derives the texture slot from the bank
    // number (A = slot 0, D = slot 3) when it uploads. 512 KB of textures:
    // Leon, the masks, the effects and up to four enemy types at once.
    vramSetBankA(VRAM_A_TEXTURE);
    vramSetBankB(VRAM_B_TEXTURE);
    vramSetBankC(VRAM_C_TEXTURE);
    vramSetBankD(VRAM_D_TEXTURE);
    vramSetBankE(VRAM_E_MAIN_BG);          // the background bitmap
    vramSetBankG(VRAM_G_TEX_PALETTE_SLOT0); // 16 KB: 32 palettes of 256 colours
    // sub screen text on VRAM H (32 KB): font tiles at 0, map at 8 KB
    videoSetModeSub(MODE_0_2D);
    vramSetBankH(VRAM_H_SUB_BG);
    consoleInit(NULL, 0, BgType_Text4bpp, BgSize_T_256x256, 4, 0, false, true);

    if (!nitro_init()) {
        consoleDemoInit();
        iprintf("\x1b[1;1HERROR:\nNitroFS init failed (step %d,\nboot %d)\n\n"
                "Copy this re2ds.nds to the\nSD card (with DLDI in melonDS:\nto its SD folder). Step 4:\nthe re2ds.nds there is\nanother build.\n",
                nitro_step, g_envBootParam->boot_src);
        while (1)
            swiWaitForVBlank();
    }
#if defined(SCRIPT_WARN) || defined(DEBUG_HEAP)
    consoleDebugInit(DebugDevice_NOCASH);
#endif
    save_init(); // re2ds.sav on the SD card; without one the game just cannot save
    settings_read();
    sound_init(); // before options_apply: a sound command without the driver waits forever
    options_apply();
    asset_low = spare_memory;

    bg_id = bgInit(3, BgType_Bmp8, BgSize_B8_256x256, 0, 0);
    bgSetPriority(bg_id, 1);
    bgSetPriority(0, 0);
    // 3D pixels drawn with alpha (effects, shadows, blood pools) blend with
    // the background picture only when it is a second target of the mixer
    REG_BLDCNT = BLEND_DST_BG3;
    BG_PALETTE[0] = 0;

    glInit();
    glEnable(GL_TEXTURE_2D);
    glEnable(GL_ANTIALIAS);
    glClearColor(0, 0, 0, 0); // transparent: the BG3 background shows through
    glClearPolyID(63);
    glClearDepth(GL_MAX_DEPTH);
    glViewport(0, 0, 255, 191);

    if (!model_load(&leon, "nitro:/model/leon.bin")) // until the first weapon's
        fatal("model/leon.bin missing");
    build_hierarchy();
    upload_leon_textures();
    reserve_mask_texture();
    calibrate_culling();
    load_room_index();

    effect_load();
    enemy_shadow_init();
    menu_init();
    subs_init();
    debugtop_init();
    map_buffers(); // for good, so before the first room's files
    roomfx_init();
    enemy_pairs = asset_load("nitro:/sound/enem_pairs.bin", NULL);
    music_table_reset(0); // read before the first room: it stays
    // as the PS1 boots: the title movie (PL0/ZMOVIE/TITLEL.STR: the CAPCOM
    // logo, game scenes, the G eye, the announcer's "Resident Evil 2"), then
    // the title screen; the opening comes with NEW GAME (start_game). START
    // skips a movie; holding SELECT while the game starts leaves the movies
    // out (debugging).
    scanKeys();
    skip_movies = (keysHeld() & KEY_SELECT) != 0;
#ifdef ROOMTEST
    skip_movies = 1;
#endif
    if (!skip_movies)
        movie_play("titlel");
    movie_end();
    setBrightness(1, -16);
    voice_file(0); // the menus before the first room click too
    start_game();

    // pmMainLoop() services calico's power management (lid, reset, ARM7 messages);
    // the devkitPro examples call it every frame before reading input.
    while (pmMainLoop()) {
        scanKeys();
        uint32_t down = keysDown();
        // the status screen pauses play while it has the focus or shows a
        // message; the closing press is not passed on (it would trigger the
        // same AOT again)
        int paused = 0;
#ifdef ROOMTEST
        if ((keysHeld() & KEY_L) && (down & KEY_SELECT) && !menu_has_focus() && !menu_message_open()) {
            reset_game();
            map_was_shown = 0;
            continue;
        }
#endif
        if (menu_has_focus() && !menu_message_open() && ((down & KEY_L) || menu_files_touched(down))) {
            game_menu_sound(6);
            open_files();
            down = 0;
        }
        // no status screen over the death sequence or a terminal, which have the picture to themselves
        uint32_t menu_keys = down;
        if (!menu_has_focus() && !menu_message_open() &&
            (die.step != DIE_OFF || player.state == ST_DEAD || term.active || drawer_look))
            menu_keys &= ~(uint32_t)KEY_START;
        {
            int had_message = menu_message_open();
            paused = menu_frame(menu_keys, player.hp) || had_message;
            if (!menu_message_open())
                message_text = NULL;
            if (paused)
                down = 0;
        }
        // SELECT during play: the options (0x80025058), not while the script holds him
        if (!paused && !menu_has_focus() && (down & KEY_SELECT) && !flag_get(1, 0x19) && !flag_get(2, 7) &&
            die.step == DIE_OFF && player.state != ST_DEAD && !term.active && !pickup && !drawer_asking && !drawer_look) {
            game_menu_sound(6);
            if (options_run(choice_frame))
                reset_game();
            map_was_shown = 0;
            continue;
        }
        if (menu_upper_dirty())
            map_was_shown = 0;
        int map_new = map_live(!map_was_shown);
        map_marker(map_new);
        map_was_shown = 1;
        menu_hud(mapv.off ? NULL : mapv.screen, map_new, player.hp);
        menu_subtitle(voice_key() ? subs_at(voice_key(), voice_ms()) : NULL);
        if (!paused)
            pending_item_frame();
        if (slow_motion)
            slow_motion ^= 1;
        static uint32_t slow_keys; // pressed in the frame left out: they count in the next one
        if (paused) {
            slow_keys = 0;
        } else if (slow_motion & 1) {
            slow_keys = down;
        } else {
            down |= slow_keys;
            slow_keys = 0;
        }
        if (!paused && !(slow_motion & 1)) {
            pending_keys |= down;
            if (!term.active && !drawer_look)
                update_player_frame(keysHeld(), down);
            if (pickup && !menu_message_open())
                pickup_step();
            if (drawer_asking && !menu_message_open())
                drawer_step();
            if ((key_used || key_asking) && !menu_message_open())
                key_step();
            game_tick_acc += GAME_HZ;
            if (term.active && term.done && (down & (KEY_A | KEY_B | KEY_TOUCH)))
                term.key = 1;
            if (term.active)
                term.pad |= down;
            while (term.active && !menu_message_open() && game_tick_acc >= DS_HZ) {
                game_tick_acc -= DS_HZ;
                terminal_tick();
            }
            for (; drawer_look && game_tick_acc >= DS_HZ; game_tick_acc -= DS_HZ)
                drawer_look_tick();
            for (; game_tick_acc >= DS_HZ && !message_text && !term.active && !drawer_look; game_tick_acc -= DS_HZ) {
                update_player_tick();
                rocket_tick();
                bolts_tick();
                poison_tick();
                objects_tick();
                if (player.pushing && player.state == ST_WALK) { // pl_ctrl_01_walk 0x80039b04
                    player.state = ST_PUSH;
                    player.push_step = 0;
                }
                EnemyTarget target = {
                    .x = player.x, .y = player.y, .z = player.z, .dir = player.dir,
                    .noise = (player.shot ? NOISE_SHOT : 0) | (player.state == ST_RUN ? NOISE_RUN
                             : player.state == ST_WALK || player.state == ST_BACK || player.state == ST_TURN
                               ? NOISE_WALK : 0),
                    .pressed = (pending_keys & (KEY_UP | KEY_DOWN | KEY_LEFT | KEY_RIGHT | KEY_A |
                                                KEY_B | KEY_X | KEY_Y | KEY_L | KEY_R)) != 0,
                    .can_grab = player.state < ST_CLIMB && !player.lock,
                    .held = player.state == ST_GRABBED,
                    .hurt = player.state == ST_HURT,
                    .swatted = player.state == ST_HURT && player.down == DOWN_SWAT,
                    .aiming = player.state == ST_AIM || player.state == ST_FIRE || player.state == ST_RELOAD,
                    .dead = player.state == ST_DEAD,
                    .hp = player.hp,
                };
                enemy_tick(&target);
                tremble_tick();
                update_pose();
                update_neck();
                die_tick();
                effect_tick();
                glint_tick++;
                roomfx_tick();
                flash_tick();
                player.shot = 0;
                script_aot_frame_reset();
                player.water = 0;
                if (player.state < ST_HURT && player.state != ST_AIM && player.state != ST_FIRE && player.state != ST_RELOAD &&
                    player.state != ST_PICKUP)
                    check_aots(flag_get(2, 7) ? 0 : pending_keys, flag_get(2, 7));
                enemies_aots();
                objects_aots();
                if (!near_aot && !message_text && !door_noted.type)
                    try_special_move(pending_keys);
                script_pressed = pending_keys;
                pending_keys = 0;
                scripts_and_doors();
                script_fade_tick();
                map_mark_room();
                if (flag_get(0, 0x0A)) {
                    run_ending();
                    break;
                }
            }
        }
        render_frame();
        debugtop_work_done(cur_stage << 8 | cur_room, gx_vertices_last, gx_polygons_last);
        swiWaitForVBlank();
        pan_show();
        debugtop_frame();
        music_frame();
        voice_frame();
        music_duck(voice_playing());
    }
    return 0;
}
