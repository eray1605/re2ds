// re2ds - enemies (see enemy.h).
#include <nds.h>
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "assets.h"
#include "enemy.h"
#include "script.h"
#include "hit_tables.h"
#include "plc.h"
#include "turn.h"

#define MAX_TYPES 4             // models loaded at the same time (texture memory)
#define MAX_PAGES 4
#define ENEMY_RADIUS 400
#define CONTACT_DISTANCE 800    // ENEMY_RADIUS + the player's radius (main.c)
#define MAX_SETS 4

// Zombie behaviour after the PS1 code (zombie overlay of CDEMD0.EMS, linked at
// 0x80100000; docs/enemy-zombie.md). States as in obj+5; only the ones
// that need no attacks yet. One game tick here is one PS1 frame.
#define ST_LURK 0               // stands, shuffles now and then (0x801011fc / 0x8010135c)
#define ST_CHASE 1              // shuffles toward Leon (0x8010167c / 0x801019d0)
#define ST_LUNGE 2              // arms up, faster at Leon (0x80101f0c / 0x80102218)
#define ST_GRAB 3               // grabs and bites (0x8010259c / 0x801025a4)
#define ST_LYING 7              // lies until EF_HOLD goes, then gets up (0x801036b4)
#define ST_RECOIL 10            // reels back from a hit (0x80105b00)
#define ST_EAT 8                // eats (variant 8, or Leon's body)
#define ST_DOWN 5               // knocked down by shots, gets up again
#define ST_DYING 20             // falls dead (death routine 0x80108470), then lies
#define ST_DEAD 21

// Enemy.flags = sce_em_set bytes 4..5 (obj+0x10e): spawn variant | status << 8.
// Room scripts read and write it as member 7.
#define EF_VARIANT 0x003F       // 0/3 lurk, 1/6 chase, 2/4 lying, 5/7 lying as dead, 8 eat
#define EF_HOLD 0x4000          // lying: stay down until the room script clears it
#define EF_OFF 0x8000           // not processed nor drawn until the room script clears it
#define EF_SCRIPTED 0x4000      // starts under the room script's control (lickers: LICK_SCRIPT)
#define LICK_SCRIPT 16          // licker set by a room script: waits for member 0x17 (states 16-18, 22)
                                // (often parked outside the room, e.g. 1020, 1060, 11D0)

// Animations: set 0 holds the gaits, set 1 everything else (emXX_sets.bin)
#define SET_GAIT 0
#define SET_MAIN 1
#define A_STAND 0x00
#define A_GET_UP 0x08           // 0x09 from the other lying pose
#define A_EAT 0x12
#define A_SCRIPT_EAT 0x15       // eats (routine 8 mode 3), gets up from the body (state 8 sub 3)
#define EAT_HOLD 1              // state 8 sub states (0x80103ab0, see eat())
#define EAT_RISE 3
#define EAT_LEON 6
#define A_LIE 0x17              // 0x16 = the other lying pose
#define A_GRAB 0x0B             // grab; + 1 bite (loops), + 2 pushed away
#define SET_PLAYER 2            // set 2 is for Leon's skeleton (the PS1 plays it on him)
#define P_GRAB_FRONT 0          // grabbed from the front; + 1 struggle, + 2 break free
#define P_GRAB_BACK 3           // from behind
#define P_DIE_FRONT 0x0D
#define P_DIE_BACK 0x0F

#define A_FALL 0x01             // + 0 / 1: falls forward / backward (death, knockdown)
#define A_RECOIL 0x04           // reels back (hit from the front); 0x03 forward (from behind)

// Crawlers: zombies on their arms (obj+0x10e & 1). The kind table 0x8010c678
// sends every odd spawn variant to the crawler routine 0x80101178 (rooms 11A,
// 204, 20B, 603), and the shotgun tears zombies into one (0x8010663c).
#define A_CRAWL 0x05            // crawls (0x80102f58)
#define A_CR_HIT 0x06           // hit (0x801077c8), from a random key 0-7
#define A_CR_DIE 0x07           // dies (0x80108954)
#define A_CR_GRAB 0x0E          // grabs Leon's leg; + 1 bites (loops), + 2 lets go
#define CR_GRAB_DISTANCE 1300   // 0x514
#define CR_BITE_KEY 1           // table 0x80100014: key 1, 5 (x1.5: 7 HP)
#define CR_BITE_DAMAGE 5
#define CR_STOMP_KEY 22         // of A_CR_GRAB + 2: Leon's foot on its head (part 8 off)
#define CR_TURN 0x18            // a frame, RE2 units, while it moves on
#define BONE_HEAD 8
#define LEG_BONES 0x00FE        // parts 1-7: the hips and both legs
#define ST_CRAWL 11             // obj+5 0 of the crawler routine
#define ST_CR_HIT 12
#define ST_SPLIT 13             // torn apart by the shotgun, then a crawler
#define ST_CR_LIE 14            // obj+5 2: lies still until Leon comes near
#define ST_SMG 15               // twitches under continuous fire (0x80107e30)
#define ST_TURN 16              // turns round to a noise behind it (state 12, 0x80104548 / 0x80104680)
#define ST_DIVE 17              // throws itself at Leon's legs (state 11, 0x801042d8)
#define ST_HEADLESS 18          // walks on without its head, then falls (0x80109204 sub 3 / 0x80108b2c sub 5)
#define ST_VOMIT 19             // Leon out of reach on another level: vomits (state 14, 0x80104cb4)
#define ST_RATTLE 4             // (below 20: those are the dead) at a wall the room script names: rattles the gate (state 10, 0x801040b8)
#define ST_KNOCKED 6            // run into by one that Leon pushed away (state 9, 0x80103d84)
#define ST_HANG 9               // holds the room's animation 0 until the script calls it (state 15, 0x80104d94)
#define ARM_9 0x20              // obj+0x21a: the arm of parts 9-11 is off, so it does not reach to its side
#define ARM_12 0x40             // ... of parts 12-14
#define ZONE_HP 13              // hits its upper body takes before an arm can come off (obj+0x152)
#define A_TURN 0x19             // turns on the spot (state 12 sub 0); 0x1b steps off
#define A_TURN_STEP 0x1B
#define A_DIVE 0x0A             // the dive (state 11), the room script's lunge too
#define A_VOMIT 0x11            // state 14: effect 10 and sound 5 at key 10
#define VOMIT_KEY 10
#define VOMIT_COOL 60           // obj+0x23e: frames before the next one
#define CR_KICK_KEY 27          // ... Ada's kick
#define SND_KICK 8
#define SND_STOMP 2             // its head under Leon's foot
#define SND_THUD 4              // the upper body hits the floor
#define SND_TEAR 9

// health (zombie init 0x80100674): (rand >> (rand & 3)) & 15 picks one from
// 0x8010c494, or on EASY from 0x8010c4b4; on NORMAL +15 while fewer than 4
// objects are in the room (0x800c77ef, counted as the room activates them)
static const uint8_t hp_table[16] = { 80, 94, 128, 75, 60, 95, 58, 75, 50, 83, 79, 66, 80, 65, 82, 65 };
static const uint8_t hp_table_easy[16] = { 54, 28, 54, 54, 70, 40, 54, 100, 40, 54, 70, 54, 54, 70, 54, 40 };
#define HP_FEW_BONUS 15
#define HP_FEW_OBJECTS 4
// stagger lost per hit, by weapon id (0x8010ca57); at 0 twice it falls over
static const uint8_t stagger_hit[20] = { 0, 9, 15, 15, 35, 0, 0, 0, 0, 0, 0, 0, 20, 0, 0, 0, 0, 0, 0, 0 };

#define GRAB_DISTANCE 1200
#define BITE_KEY 16             // keyframe of the bite (table 0x80100014)
#define BITE_DAMAGE 20          // before the PS1's x1.5 (FUN_8003cf38): 30 HP
#define STRUGGLE 148            // -2 per frame, -5 more per frame with a key pressed

// Enemy sounds (bank 3, sound/enemNN.bin), + 16 for the room's second voice
#define SND_BITE 3
#define SND_MOAN 10             // 10..13
#define MOAN_PAUSE 150          // frames between moans (obj+0x239)

#define EYE_ENEMY (-2768)       // part 8 above the feet (line of sight, 0x80046fb0)
#define EYE_PLAYER (-2507)

// The DS geometry engine takes at most 6144 vertices (and 2048 polygons) per
// frame and silently drops the rest, so enemies would flicker. Enemies are
// drawn nearest first while they fit; Leon and the masks are counted first.
// Each enemy is planned with what it cost when last drawn (measured with the
// GX RAM counters; it changes a little as the enemy turns or nears the screen
// edge, so keep some headroom).
#define VERTEX_LIMIT 5900
#define POLYGON_LIMIT 1980
#define KEEP_BONUS 1500         // drawn last frame: counts as this much nearer

// collision with the room, shared with the player (main.c)
int game_blocked(int32_t from_x, int32_t from_z, int32_t x, int32_t z, int32_t y);
int game_enemy_fits(int32_t from_x, int32_t from_z, int32_t x, int32_t z, int32_t y);
int game_push_out(int32_t *x, int32_t *z, int32_t from_x, int32_t from_z, int32_t radius, int32_t y); // out of the boxes; the last touched + 1
// the room's collision boxes (main.c): the lickers crawl along their sides
const RoomBox *game_room_boxes(int *count);
// does a room box that blocks sight lie between the two points? (main.c)
// a wall (flag 0x8000) within r (up to 400) of a point, at its height? (FUN_8004c348; main.c)
int game_wall_at(int32_t x, int32_t y, int32_t z, int32_t r);
int camera_view_area(int32_t x, int32_t z); // is the point in the camera's view area? (main.c)
int game_sight_blocked(int32_t x0, int32_t y0, int32_t z0, int32_t x1, int32_t y1, int32_t z1);
// sounds and Leon while he is held (main.c)
void game_enemy_sound(int sound, int32_t x, int32_t z);
void game_player_voice(int sound);         // CORE00: 0 / 2 grabbed, 3 dies
void game_player_thud(void);               // his body hits the floor (FUN_8005797c, kind 2)
int game_player_damage(int damage);       // 0 hurt, 1 down to 0 HP once (breaks free), 2 dies
int game_player_damage_spare(int damage); // a hit that never kills: 1 when it takes him down to 0 HP
void game_player_thrown(int dead);        // held until now: gets up from the floor, or dies there
int game_free_object_textures(void);      // main.c: room objects give their texture memory up
void game_player_grabbed(int on);
void game_player_pose(const Model *set, int anim, int key, int32_t x, int32_t z, int16_t dir);
void game_player_died(void);              // death animation over
void game_player_swatted(const Model *set, int first, int kind, int32_t x, int32_t z, int16_t dir);
void game_player_tossed(const Model *set, int first, int slot); // thrown by the second tyrant in slot
void game_player_killer(int slot, int type, int later); // this kill has a scene: who did it, ticks until it counts
void game_player_flung(const Model *set, const PlayerFling *f, int behind, int16_t face, int turn);
void game_player_struck(const Model *set, int anim, int voice); // one whole move of the enemy's for him
void game_player_head_torn(int slot, int bone, int x, int y, int z); // his head goes on with that part
void game_player_part_tint(int part, const uint8_t *rgb); // blood on one part of his, NULL: none
void game_player_scene(int pose);   // the scene of his end: Leon 0 as usual, 1 aims, 2 is not drawn
void game_scene_rocket(int step, int16_t dir); // ... its rocket: 0 gone, 1 fired, 2 close by
int game_cut_shown(void);
void game_slow_motion(int on);     // the game at half its speed (0x800d76ca = 4)
void game_player_unseen(int on);   // Leon is not drawn, nor his shadow (a scene shows the place from elsewhere)
void game_object_hang(int n, int slot, int part); // object n on the enemy's part (slot -1: the room), where it is
int game_object_point(int n, const int32_t local[3], int32_t out[3]);
int game_object_member(int n, int member, int *value);
void game_object_member_set(int n, int member, int value);
void game_se_on(const uint8_t *ins);
void game_cut_change(int cam);
void game_set_player_pos(int32_t x, int32_t y, int32_t z);
void game_set_player_dir(int16_t dir_re2);
uint8_t *game_light_record(int cam); // script.h
void game_voice(int kind, int n);
int game_voice_playing(void);
void game_scene_blast(void);        // ... the sounds of the explosion
void game_player_shove(int32_t dx, int32_t dz); // pushed aside by a big body, walls stop him
void game_player_hurt(int kind);          // hit while not held: 0 light, 1 front, 2 from behind, 3 light from behind
// knocked down with the enemy's moves for Leon (its third set from anim first): 0 thrown back,
// 1 on his face, 2 the same from key 5
void game_player_down(const Model *set, int first, int kind);
int game_player_hurt_pose(int back, int key, int32_t x, int32_t z, int16_t dir); // held: a hurt move; its keys
int game_player_hp(void);
void game_player_hp_least(int hp);        // raised to hp if below
void game_player_face(int16_t dir);       // turned to dir (DS units), e.g. thrown by the alligator
void game_player_poison(void);           // poisoned: 1 HP less about every second
void game_player_killed(void);            // killed while not held
void flag_set(int array, int bit, int value); // script.c
int flag_get(int array, int bit);
// EASY on the title screen (TITLE.BIN sets 0x800c77b4 bit 0x20, flag 0:0x1a):
// the enemy overlays then take their HP from a second, lower table. Zombies
// are the same in both.
static int easy(void) { return flag_get(0, 0x1a); }
// blood sprite (effect.h kinds), sprayed toward dir (DS units)
int game_effect_place(int kind, int index, const int32_t local[3], int32_t out[3]); // a point of Leon's part (0x80 | part)
void game_blood(int kind, int32_t x, int32_t y, int32_t z, int16_t dir, int speed, int32_t floor_y);
// the partner fires: flash and fire at the muzzle, the shot's sound (main.c)
void game_partner_shot(int32_t x, int32_t y, int32_t z);
// main.c: an effect of the core or the room's ESP (FUN_8001b8fc) at a point
void game_enemy_effect(int id, int sub, int32_t x, int32_t y, int32_t z, int size, int dir_re2);
int game_mirror_begin(int32_t x, int32_t y, int32_t z, int poly_id); // main.c: 1 = what follows is drawn in
void game_mirror_end(void);                                          // the room's mirror
void game_light_part(const uint8_t *rgb); // main.c: one part's own colour (128 = as it is), NULL: back
int32_t game_effect_water(int32_t x, int32_t z); // the water's surface there, 0 = none
int32_t game_effect_floor(int32_t x, int32_t y, int32_t z, int *inside); // the floor under a place (0x8004c348)
void game_enemy_effect_at(int handle, int id, int sub, int32_t x, int32_t y, int32_t z, int size, int dir_re2);
void game_enemy_effect_move(int handle, int32_t x, int32_t y, int32_t z);
void game_enemy_effect_end(int handle);

// Turning while chasing from afar (0x8010c748): frames to keep a course, bit
// 15 = turn away from Leon for that long. The zombies weave toward him.
static const uint16_t wander[32] = {
    0x00be, 0x8032, 0x0096, 0x8040, 0x006e, 0x8040, 0x00b4, 0x8034,
    0x008c, 0x8034, 0x0078, 0x803a, 0x0096, 0x804e, 0x008c, 0x8032,
    0x0096, 0x803e, 0x0096, 0x8048, 0x006e, 0x8046, 0x0078, 0x804a,
    0x00b4, 0x8022, 0x006e, 0x8034, 0x00c8, 0x8042, 0x00b4, 0x8042,
};
// gait (set 0 animation) per zombie, picked at random (0x80100004)
static const uint8_t gaits[8] = { 0, 2, 0, 2, 0, 2, 2, 0 };

#define CHEST_LISTS 3           // the torso, the bloody one, the opening
typedef struct {
    int type;                   // 0 = free
    Model model;
    uint8_t *tex_data;
    int tex[MAX_PAGES];
    int pages;
    int drawable;               // textures uploaded
    int vertices, polygons;     // what one instance sends to the GPU
    int extra;                  // meshes behind the bones' own: the zombies' arm stump, torn chest
    int num_sets;
    uint16_t set_start[MAX_SETS]; // first animation of each set
    int8_t first_child[64], next_sibling[64];
    uint8_t *skin;              // emXX_skin.bin: matrices of a mesh that bends over several parts
    uint8_t *morph;             // emXX_morph.bin: a mesh's shapes
    uint16_t *morph_at;         // ... where its corners are in the lists (words of model.data)
    Model leon;                 // emXX_leon.bin: his moves with it (the last Birkin, its tentacles)
    int16_t *chest;             // emXX_chest.bin: the chest that opens (Ben, Irons)
    uint16_t *chest_at[CHEST_LISTS]; // ... where the corners of its lists are
    int16_t chest_shown;        // ... the weight they are drawn with
    int16_t *shapes;            // emXX_shapes.bin: the Birkins' parts that change their shape
    struct ShapePart *shape_parts; // ... SH_PARTS of them
} EnemyType;

// A part between its shapes (FUN_80048298; tools/em2ds.py SHAPES): the weights lie at its record's +12 + 4k
#define SHAPE_MAX 5             // shapes past the first
typedef struct ShapePart {
    const int16_t *rec;         // SP_* and the row of places of each shape past the first
    uint16_t *at;               // where its corners are in the lists
    int16_t w[SHAPE_MAX];       // 4096 = 1
    uint8_t dirty;              // the lists still hold the last ones
} ShapePart;
enum { SH_PARTS, SH_BONES, SH_ROWS, SH_PLACES };
enum { SP_PART, SP_SHAPES, SP_VERTICES, SP_CORNERS, SP_ROWS };

// What the overlays of the Birkins keep once (there is never a second one in a room)
typedef struct {                // an iris: its texture shifted (0x80106804), in texels
    int8_t v, u, to_v, to_u;
    int16_t dv, du, av, au;
} Eye;
static struct {
    Eye eye[2];
    int8_t eye_part[2], eye_page[2]; // -1: none; the page of the part whose faces are the iris
    uint32_t hidden;            // parts not drawn (part flag 0x4000)
    uint32_t scaled;            // parts drawn with a scale of their own (0x400)
    uint32_t hung;              // ... and those hanging as far off as the part they are on is scaled (0x800)
    int16_t scale[29][3];
    uint32_t tinted;            // parts with colours of their own (0x80)
    uint8_t tint[29][3];
    uint8_t breath;             // obj+0x21e: counts 0-63
    uint8_t twitch, twitch_step; // the eye after a hit (obj+0x220 / 0x221)
    int16_t twitch_speed;       // ... (obj+0x222)
    uint8_t spray, spray_n;     // blood that goes right through him (obj+0x227 / 0x228)
    int16_t spray_dir;          // ... away from Leon, RE2 units (obj+0x22a)
    uint8_t burns;              // frames before the flamethrower leaves fire on him again (obj+0x22c)
    int16_t shake;              // a part trembling before the change (obj+0x15a, sign 0x16a)
    int8_t a, b;                // the scene's counts (obj+0x16a / 0x16b)
    int16_t radius;             // G2: his box, growing in the change (obj+0x9a)
    int16_t height;             // the last form: how high his pose stands as he melts (obj+0x1de), 0 = all
    int16_t body;               // all of him larger or smaller (obj+0x176), 0 = whole
    uint8_t step;               // 0x33: the change (obj+7), then breathing in or out (obj+0x22c)
    int16_t w[2];               // ... its weights (obj+0x158 / 0x15a), the breath (obj+0x22e)
    uint8_t look_mode, look, look_wait; // ... how the eye moves (obj+0x228 - 0x22a)
    uint8_t sparks;             // ... frames of the spark shot's sparks left (obj+0x219)
    struct {                    // meshes 17 / 18 in room 219: the embryo in his hand, in Ben's mouth
        uint8_t on, world;      // drawn; no longer on his hand
        int16_t rx, sx, sz;
        int32_t y;
        int32_t r[3][3];
        uint8_t step, wait, flip;
        int8_t way;
        int16_t w;
    } em[2];
} bk;

#define POSE_BONES 32
#define POSE_BLEND_TICKS 7

typedef struct {
    uint8_t active;
    uint8_t drawn;              // drawn last frame (keeps the choice stable)
    int16_t cost_v, cost_p;     // GX vertices / polygons it took when last drawn
    uint8_t was_visible, was_drawn; // diagnostics
    int8_t type;                // index into types[]
    int32_t x, y, z;
    int16_t dir;                // DS units
    int anim, key;
    uint16_t flags;             // EF_*
    uint8_t state, sub;         // ST_*, step within the state
    uint8_t gait;               // set 0 animation it walks with
    uint8_t fast;               // skips every third keyframe (obj+0x21a 0x8000, see fast_step)
    uint8_t bone_page[16];      // texture page + 1 a bone is drawn with, 0 = its own (enemy_set_skin)
    uint8_t skin;               // the sce_em_set byte it came from (obj+0x1cf)
    uint8_t lie_alt;            // lies in the other pose (obj+0x21a bit 2)
    uint8_t sees;               // line of sight to Leon (obj+0x154 bit 0x800)
    uint8_t sight_timer;        // the PS1 checks it every 8 frames
    uint8_t wander_idx, turn_timer, standing;
    int16_t timer, timer2;      // obj+0x158, obj+0x15a
    uint8_t voice, voice_ofs;   // voice kind (sce_em_set byte 7); + 16 for the second kind
    uint8_t moan_pause;
    int16_t hp;                 // obj+0x156
    int8_t stagger;             // obj+0x223
    uint8_t burning;            // on fire (obj+0x10e | 0x80, +0x21a | 0x800; FUN_80106068)
    uint8_t ro_place, ro_clung; // a cockroach's place on Leon + 1; it has clung once (obj+0x226, 0x21e & 2)
    int16_t ro_gain;            // ... how its flight speeds up (obj+0x15a); shot: it was in the air
    int16_t cr_home[2], cr_foot[2]; // a crow's hop: its place before (obj+0x224 / 0x226), its foot from its place
    uint8_t lk_climbed;         // a licker that went up the wall itself (obj+0x22c & 0x80)
    uint8_t lk_push;            // shot off a surface: it flies this wall side's way out + 1, 0 = straight down
    uint8_t flames_out;         // the flames that went out under water (bits)
    uint8_t charred;            // its parts darkened (not by the flamethrower)
    uint8_t flame_set;          // which three parts burn
    uint8_t flame_hits;         // flamethrower hits (obj+0x23a)
    uint8_t burn_tick;          // frames, its HP burns every 8th (obj+0x236)
    uint8_t body_dark;          // a burnt body's colours are this much darker (of 128)
    uint8_t zone;               // the last AOT with SAT 2 it stood in (obj+0x0b, member 9)
    uint8_t lost_arms;          // ARM_9 / ARM_12 (obj+0x21a)
    int8_t zone_upper;          // obj+0x152, -1 = destroyed
    uint8_t stump;              // the upper arm drawn as the model's extra mesh 0: its part, 0 = none
    uint8_t torn;               // the chest drawn as extra mesh 1 (head and arms torn off)
    uint8_t blocked;            // its last step ran into something (obj+0x110 & 1)
    uint8_t state_set;          // anim_set is state 10's: gone with the next own animation
    uint8_t veer, veer_wait;    // the lunge against a wall: ticks turning away, ... until the next (obj+0x16a / 0x15a)
    uint8_t vomit_cool;         // obj+0x23e: state 14 waits until 0
    uint8_t stagger_out;        // reached 0 once (obj+0x222)
    uint8_t flinch;             // the hit's bend: frame + 1 (0x80105378 obj+0x158), 0 = none
    int8_t flinch_dir;          // 1: hit from the front (bends back), -1: from behind (obj+0x15a)
    uint8_t flinch_bend;        // the bend per frame (obj+0x16b)
    int16_t push;               // shotgun impulse along push_dir, -50 per tick (obj+0x144)
    int16_t push_dir;           // DS units
    uint8_t bleed;              // ticks of blood after a heavy hit (obj+0x15a)
    uint8_t fall_back;          // death / knockdown: falls backward
    uint8_t routine;            // obj+4: 1 = own AI, 8 = room script's zombie modes
    uint8_t mode;               // obj+5 in routine 8 (state in routine 1)
    int16_t dest_x, dest_z;     // obj+0x1c4 / 0x1c6 (members 0x14 / 0x15)
    int8_t target;              // obj+0x1da (member 0x1a): object index, 2 + slot
    uint8_t has_goal;
    int16_t goal_x, goal_z;     // where it heads for Leon (obj+0x1c4 / 0x1c6 in routine 1)
    Plc plc;                    // routine 4: the room script moves it (plc.c)
    uint8_t victim;             // a person a zombie got (routine 8 mode 2): falls, then lies
    uint8_t hp_bonus;           // NORMAL: +15 HP at the first tick if the room has few objects
    uint16_t motion, motion_ctr; // sce_em_set: start under script control (obj+0x158 / 0x15a)
    const Model *anim_set;      // e->anim is in this set (the room's), NULL = its own model
    // shown pose: eases into a new animation over POSE_BLEND_TICKS like Leon's
    // (FUN_80028a4c), so a person switching gestures does not snap
    int16_t pose_rot[POSE_BONES][3];
    int16_t pose_ofs[3];
    const Model *pose_set;
    int16_t pose_anim;
    uint8_t pose_blend, pose_valid;
    uint8_t no_blend;           // plc flag 0x40: the next animation starts without easing
    // dogs (dog_tick)
    int32_t floor_y;            // the floor it stands on (y changes in a jump)
    int16_t speed, vspeed;      // forward / vertical speed per tick (obj+0x144 / 0x146)
    int16_t misses;             // ticks running without Leon in front, x10 (obj+0x21a)
    int16_t turned;             // turned so far in a U-turn or a bounce (obj+0x158), DS units
    int16_t circ_x, circ_z;     // offset from Leon it circles toward (obj+0x228 / 0x22a)
    int16_t turn_rate;          // turning while hunting (obj+0x224), RE2 units
    int16_t aggr;               // aggression (obj+0x16a)
    uint8_t cooldown;           // ticks before it turns to Leon again (obj+0x21d)
    uint8_t airborne;           // in a jump (obj+0x219)
    uint8_t hidden;             // not drawn nor hit (obj flag 2: the arms inside the wall)
    uint16_t hide_bones;        // parts not drawn (the arms: the other arm of the model)
    uint16_t script_flags, script_flags_hi; // obj+0 as the room script left it (members 0 / 1): CHAR_*
    uint32_t dark_parts;        // parts its own routine does not show (burst, not out yet)
    uint32_t parts_off;         // parts the room script switched off (parts_set field 2, bit 0)
    uint8_t tint;               // part_tints + 1: its parts have the script's colours, 0 = their own
    Neck neck;                  // plc_neck: the head turned in a scene
    uint8_t hit_lock;           // ticks the shots pass it by after a hit (obj+0x1d3)
    int16_t fall_v;             // torn apart: the upper body's fall (obj+0x15a)
    uint8_t bounces;            // ... and its bounces left (obj+0x16a)
    uint8_t crawl_after;        // a normal death: 1 in 4 lives on as a crawler with 1 HP
    uint8_t split_dead;         // the hit that tore it was deadly: a crawler with 10 HP
    uint8_t following;          // partner: follows Leon (flag 1:3)
    int16_t follow_x, follow_z; // ... the point by him she heads for (FUN_8005bb74)
    uint8_t follow_stuck;       // ... ticks blocked (obj+0x224)
    uint8_t follow_back;        // ... ticks turned about after that
    int16_t follow_back_dir;    // ... the way then (obj+0x220)
    int8_t follow_turn;         // ... stepping aside: +1 / -1 (obj+0x15a)
    uint8_t follow_blocked;     // ... her last step ran into something (obj+0x110 & 1)
    uint8_t follow_mode;        // ... the mode by the enemies she sees (obj+0x10e & 0xf)
    uint8_t follow_mode_timer;  // ... picked again every 16 ticks (0x800a06c3)
    uint8_t follow_kind;        // ... the point: 0 beside Leon, 2 behind him (obj+0x21c & 3)
    uint8_t follow_new;         // ... the mode just changed (obj+0x21c & 0x8000)
    int8_t follow_target;       // ... the enemy she shoots at (obj+0x1b4)
    uint8_t follow_aim;         // ... at it: 0 straight, 1 down, 2 up (obj+0x154: 0x4000 / 0x2000 / 0x8000)
    uint8_t follow_armed;       // ... the last shot hit (obj+0x21c & 0x4000)
    uint8_t follow_cool;        // ... ticks before she raises the gun again (obj+0x22a)
    uint8_t follow_delay;       // ... ticks before she shoots down (obj+0x14e)
    uint8_t follow_hit;         // ... hit: 0-1 struck, 2-3 thrown back / forward (obj+5 of routine 2)
    uint8_t follow_safe;        // ... nothing hits her while she is hit or dying (obj+0x1d3 & 0x80)
    uint8_t follow_health;      // ... 0 fine, 1 caution, 2 danger: her animations (obj+0x151)
    int16_t home_x, home_z, home_dir; // where it was set (the arms: obj+0x21c / 0x220 / 0x218)
    uint16_t kill_flag;         // array << 8 | bit set when it dies (sce_em_set's set flag, obj+0x1ce)
    uint16_t trigger;           // member 0x17 (obj+0x1d4): the room script's signal (the alligator)
    uint16_t answer[3];         // members 0x18-0x1a (obj+0x1d6/8/a): what it tells the script (the
                                // second tyrant: beaten, hurt, Leon far away)
    uint8_t leg;                // the alligator: which stretch of the channel (obj+0x21a)
    uint8_t iv_sub;             // Ivy: the spit's effect sub (obj+0x23e): 1 the short one
    uint8_t iv_hit;             // a vine's lash hit this swing (obj+0x229); G2's claw (anim 12 / 13)
    uint8_t iv_cmd, iv_mask;    // ... what she tells her vines this tick (obj+0x225 / 0x227)
    uint8_t iv_pause;           // ... ticks Leon must stay close before they lash (obj+0x223)
    uint8_t iv_side[2];         // ... ticks before a side lashes again (obj+0x23a / 0x23b)
    uint8_t iv_weapon;          // ... the weapon of the last hit (obj+5 of routines 2 / 3)
    uint8_t iv_half;            // ... her other side is the front now (obj+0x231)
    uint8_t iv_turned;          // ... ticks before she may swap them again (obj+0x232)
    uint8_t iv_bite_wait, iv_spit_wait; // ... pauses of the hold and the spit (obj+0x221 / 0x222)
    uint8_t iv_still;           // ... ticks she has not moved (obj+0x22d)
    uint8_t iv_swiping;         // ... a swipe before its hit: no other one starts (0x800c77f0 & 0x40)
    uint8_t iv_struck;          // ... hit: loses this tick (routine 2)
    uint8_t iv_shots;           // ... smoking bullet holes (obj+0x23c)
    uint8_t iv_clock;
    uint8_t iv_open;            // ... the petals' turns are hers, not the move's (obj+0x21c)
    uint8_t iv_was_open;        // ... kept over the hold (obj+0x224)
    uint8_t iv_petal, iv_petal_by, iv_petal_done; // ... 1 opening, 2 closing (obj+0x22a-0x22c)
    int16_t iv_swell;           // ... how far, 0-0x100 (obj+0x21e)
    int16_t iv_neck, iv_neck_shown; // ... her head's turn after Leon (part 9 + 0x98), RE2 units
    int16_t iv_body;            // ... her body's middle, ahead of her place (obj+0x94)
    int16_t iv_half_hp;         // ... half her health (obj+0x228)
    int16_t iv_pull;            // the hold: his way in (obj+0x15a of Leon)
    uint8_t iv_prey, iv_held;   // ... ticks of his move, ticks held
    uint8_t iv_bites;           // ... spurts left + 1 (obj+0x240)
    uint8_t iv_wilt;            // ... burnt or shot to pieces: her vines darken (obj+0x238)
    uint8_t g2_hold;            // G2: attacks held back in a row (obj+0x228)
    uint8_t g2_second;          // ... this attack's second blow, or its claw has him (obj+0x16b)
    uint8_t g2_again;           // ... the second blow hits a Leon who still reels from the first
    uint8_t g2_guard;           // ... in an attack: hits do not stop him (obj+0x21c & 0x80)
    uint8_t g2_low;             // ... has flinched for falling below 200 HP (obj+0x21c & 4)
    uint8_t g2_points, g2_window; // ... hits before he flinches (0x219), their run down (0x218)
    uint8_t g2_blood;           // ... frames of blood left after a blow (0x16a)
    uint8_t g2_scrape;          // ... frames before the claw scrapes a wall again (0x15a)
    uint8_t g2_heal;            // ... frames to the next HP he heals (0x21b)
    uint8_t g2_held;            // ... Leon on his claw
    uint8_t g2_kill;            // ... Leon's death by his hand: its key + 1
    int16_t ag_back;            // the alligator's way too far before a turn (0x21c / 0x21e)
    uint8_t gl_torn;            // the claw has his head
    uint8_t prey;               // Leon in a killing scene (dog, alligator, claw): its key + 1
    uint8_t ty_fast;            // Mr. X: the long steps (state 2)
    uint8_t ty_box, ty_stuck;   // ... the box he pushed against in the last tick + 1 (0x114), for how long (0x158)
    uint8_t ty_wait[4];         // ... ticks to his next punch, backhand, swing, two-handed blow (0x22a-0x22d)
    int16_t ty_px, ty_pz;       // ... where the striking part was last looked at (0x21c / 0x21e)
    uint16_t g2_time;           // ... frames below 501 HP before he changes anyway (0x224)
    // the licker: its body low (obj+0x22c & 2), after a hit it knows where he is (& 1), how it
    // noticed him last (0x219: 1 lying, 2 with its head up)
    uint8_t lk_low, lk_sure, lk_heard;
    // the dog (dog_tick): out of reach of hits (0x1d3 & 0x80), behind the fence (0x22d), thrown (0x223: 1
    // in the air or sliding, 2 lying; 0x40 / 0x80 hit again), slides no more (0x220), drops left to drip
    // (0x21f), in its leap (0x222), does not bite (0x22c), has bitten (0x21e), torn by the shot, ticks
    // on the spot (0x230), the zone it goes to (0x218)
    uint8_t dg_safe, dg_cage, dg_stage, dg_still, dg_drool, dg_leap, dg_nobite, dg_bite, dg_torn, dg_stuck;
    int8_t dg_zone;
    // the crow (crow_tick)
    uint8_t cr_flags;           // CRF_... (obj+0x22a)
    int8_t cr_wp;               // zone it strays to, -1 none (0x21f)
    uint8_t cr_wp_t;            // ... for so many ticks (0x220)
    uint8_t cr_late;            // ticks it goes on after his death (0x221)
    uint8_t cr_wall, cr_bump;   // the walls that stopped it; ticks along one (0x21d)
    uint8_t cr_touch;           // ticks touching him (0x21e)
    uint8_t cr_lie, cr_death;   // lying: the step; how it dies
    int16_t cr_v;               // up and down at his head (0x224); its tumble (0x228)
    int32_t cr_y, cr_gx, cr_gz; // the height it dives to (0x224); where it wants to go (0x1c4)
    uint8_t cr_count, cr_odd, cr_pool; // lying crow: obj+0x158 (the pauses), obj+0x21a, the pool's ticks (obj+0x15a)
    uint8_t ag_flinch, ag_tick; // ... touched: the step 1-5 (obj+0x224) and its tick (obj+0x158)
    int16_t ag_bend[2];         // ... added to part 6 / 7's z turn, RE2 units (obj+0x22a / 0x228)
    int16_t roll;               // turned about the x axis (the cockroaches on the pipe)
    // the giant moth (moth_tick; obj+0x220..)
    uint8_t sub2;               // the step's own step (obj+7)
    uint8_t mo_wing_hp;         // moth: its wings' health (obj+0x22f, 30): the flamethrower burns them
    uint8_t mo_burning;         // ... they are gone: it falls and burns, out of reach of shots
    uint8_t mo_struck;          // ... the weapon of the last hit while its lock runs (0x23a)
    uint8_t mo_flames;          // ... ticks to the next flame of the flamethrower (0x232)
    uint8_t mo_beat, mo_beat_down; // ... beating over the animation (0x221 & 0x80): ticks left, 255 = goes on
    int16_t mo_beat_at;         // ... their turn (0x21a), RE2 units
    uint8_t mo_stumps;          // ... burnt off: parts 3-6 drawn with meshes 13-16
    uint16_t mo_wing_scale;     // ... shrinking parts 3-6 (part+140, 4095 down to 1024); 0 = not
    uint8_t mo_air, mo_wings, mo_onwall; // off the floor (0x220), may fly (0x221 bit 0), on a wall (0x229)
    uint8_t mo_class;           // flight class / walk count (0x222)
    uint8_t mo_bump, mo_grab, mo_wall_ok; // in flight: rams (0x22b), clings (0x22a), lands on a wall (0x228)
    uint8_t mo_rest, mo_rests;  // goes to rest on a wall (0x227); HP thirds left that do it (0x22d)
    uint8_t mo_cool, mo_quick;  // no clinging (0x22c); the next rest is short (0x243)
    uint8_t mo_rammed, mo_phase; // this flight rammed already (0x16b); the glide's phase (obj+7)
    int8_t mo_turn;             // turn a tick (0x223 / 0x16a / 0x16b)
    uint16_t flat[2];           // melting: its parts' scale, across and up (part+140..144); 0 = not
    uint8_t flat_world;         // ... up in the room (part flag 0x2000), not the part's own way (0x400)
    uint8_t lv_batch;           // larva spawner: larvae left in this batch (obj+0x21d)
    uint8_t em_free, em_spent;  // G embryo: its own AI (variants 2 / 3); bit off its last HP (0x22c)
    int8_t em_burst, em_half;   // ... the speed bursts (obj+0x16a / 0x16b)
    int16_t em_shake;           // ... on Leon: what he still has to shake it off (obj+0x22a)
    int16_t em_ang, em_swing;   // ... its place round him from his facing (obj+0x228), the change a tick (0x15a)
    uint16_t em_scale;          // ... its size (obj+0x176, 4096; 0 = whole): small when laid, or in his throat
    uint8_t em_fade;            // ... a dead one's last ticks (0-31, POLY_ALPHA; 0 = solid)
    uint8_t em_tread;           // ... ticks to Leon's next footstep while he walks with it
    uint8_t em_burnt;           // ... killed by fire or acid: no more effects (obj+0x16b)
    int8_t em_owner;            // ... the G adult that laid it, slot + 1
    int16_t em_was[6];          // ... its facings of the last ticks, [0] the oldest (obj+0x218 ..)
    uint8_t ch_step, ch_open;   // Ben, Irons: routine 8's step + 1; the opening in the chest shows
    uint8_t ch_blood;           // ... bit 0 blood on torso and arms, 1 on the head and the other arm
    uint8_t ch_hand;            // ... Irons' other left hand
    int8_t ch_beat, ch_spurts;  // ... the bulge's rhythm (obj+0x16a), the blood's count (obj+0x158)
    int16_t ch_weight;          // ... the torso between its shapes (4096 = open)
    int16_t lv_x, lv_z;         // ... where they come (obj+0x21e / 0x220)
    int16_t mo_grav, mo_apex, mo_base, mo_target; // gravity (0x158), the glide's turn height (0x23c),
                                // the direction it moves in while spinning (0x158), mode 6's goal
    // on a wall or the ceiling (lickers): SURF_*
    uint8_t surface;
    uint8_t heading;            // quadrant it crawls toward on a wall (obj+0x16a)
    uint8_t down_turned;        // climbing down: the motion goes the other way (obj+0x15a)
    int16_t wall_box;           // the room box it crawls on + 1, 0 = none (obj+0x220; spiders 0x228)
    // spiders: their own turn of the model (roll is obj+0x74)
    int16_t tilt;               // about z (obj+0x78), DS units
    int16_t wall_head;          // on a wall: the head's turn from down, RE2 units (obj+0x226)
    int32_t top_y;              // on a wall: as high as it climbs (obj+0x22c)
    uint8_t climb_wait;         // ticks before it goes onto a wall again (obj+0x232)
    uint8_t sp_lost;            // its legs shot off (obj+0x220)
    uint8_t sp_acid;            // ... those the acid has hit
    int8_t sp_zone;             // rapid fire: until it loses one (obj+0x151)
    uint8_t sp_corpse;          // 1: dead, but another shot opens it (obj+0x224); 2: it cannot (0x239)
    uint8_t sp_fire;            // ticks before the flamethrower's flames show again (obj+0x23d)
    uint8_t sp_step;            // which step sound is next (obj+0x238)
    uint8_t sp_weapon, sp_near; // the last hit: weapon (obj+0x23c), within 3000
    uint8_t sp_float;           // dead in water: 1 falls in, 2 comes up, 3 bobs (obj+0x23e)
    int16_t sp_walk;            // how far part 12, a foot, went in the last tick (0x80111ff4)
    int16_t sp_fx, sp_fz;       // ... where it was
    // the G adult (type 0x28)
    uint8_t body_step;          // a dead zombie's routine 7 (obj+5), 0 none
    uint8_t body_wait;          // its pause (obj+0x16b)
    uint8_t body_count;         // twitches left (obj+0x158)
    uint8_t ga_fight;           // set with a flag: it fights (the flag goes when it dies)
    int8_t ga_meter;            // hits before it staggers (obj+0x220)
    uint8_t ga_busy;            // attacking: hits do not stop it (obj+0x222)
    uint8_t ga_lock;            // no swipe for so many frames (obj+0x21d)
    uint8_t ga_heavy;           // it twitches from acid, the Spark Shot or a rocket
    uint8_t ga_hit;             // this swipe has hit (obj+0x158)
    int16_t ga_behind;          // frames Leon was behind it (obj+0x21a)
    int16_t ga_lay_cd;          // frames before it lays embryos again (obj+0x218)
    int16_t ga_count;           // the state's own count (obj+0x158)
    uint8_t ga_spray;           // hit by a magnum: 1 + its sprays so far (obj+0x223 / 0x224)
    int16_t ga_spray_dir;       // ... away from Leon (obj+0x226), RE2 units
    uint8_t ga_flames;          // ticks to the flamethrower's next flames (obj+0x228)
    uint8_t ga_arm;             // its arm (parts 9-12): 1 torn off, 2 + n part 9 + n grows again (obj+0x21e & 2)
    int16_t ga_grow;            // ... that part's length, 4096 = whole
    uint8_t ga_arm_ticks;       // ... its ticks
    int16_t ga_sac;             // dying: what is left swells to 4096 (its shape's weight)
    int8_t ga_sway[2];          // ... how it stumbles about (obj+0x144 / 0x148)
    int8_t ga_pulse, ga_pulse_wait; // ... in jerks (obj+0x16b / 0x16a)
    // Birkin's first form (type 0x30)
    uint8_t g1_fight;           // set with a flag: he fights
    uint8_t g1_flags;           // G1F_* (obj+0x21c)
    uint8_t g1_meter, g1_decay; // hits before he reels (obj+0x219), its run down (0x218)
    uint8_t g1_second;          // this swing has hit or is the back-hand (obj+0x16b)
    uint8_t g1_wait;            // frames he waits for a Leon who is down (obj+0x15a)
    uint8_t g1_spot;            // where he goes over the railing (obj+0x21b)
    uint8_t g1_kill;            // Leon's death by his hand: its key + 1
    uint8_t g1_bare;            // no pipe yet: the hand is mesh 16
    int16_t g1_slim[2];         // before he grows: his parts' width and height, 0 = whole
    // Birkin in room 509 of Leon B (type 0x33)
    uint8_t gb_fight;           // set with a flag: he fights
    uint8_t gb_cd[2];           // frames before each arm swings again (obj+0x21c / 0x21d)
    uint8_t gb_leap_cd;         // ... before he leaps again (obj+0x22b)
    uint8_t gb_run;             // 2: enraged, he runs (obj+0x218)
    uint8_t gb_firm;            // staggers or roars: hits wear nothing down (obj+0x234)
    int8_t gb_wear_left;        // until he does (obj+0x226)
    uint8_t gb_turn;            // spins round after this swing (obj+0x224)
    uint8_t gb_bump;            // frames stuck at a wall (obj+0x225)
    int8_t gb_way;              // the side he last spun to (obj+0x222)
    uint8_t gb_spins;           // ... times in a row
    uint8_t gb_arm, gb_more;    // the swinging arm; the other one follows
    uint8_t gb_hit;             // this blow has hit
    uint8_t gb_quake;           // frames the picture still shakes
    uint8_t gb_throw;           // Leon thrown (1 / 2) or on the claw (3 / 4)
    uint8_t gb_throw_key;
    uint8_t gb_kill;            // Leon's death on the claw: its key + 1
    int16_t gb_claws;           // the claws' height while they grow, 0 = whole
    int16_t gb_dir, gb_speed;   // RE2 units: where he turns, the turn's step; the leap's speed
    int16_t gb_x, gb_z;         // where he lands
    // Birkin's last form (type 0x34) after its change
    uint8_t gl_mode;            // GL2_* (obj+5)
    uint8_t gl_level;           // the floor level whose walls stop him (obj+0x106)
    uint8_t gl_points, gl_window; // hits before he flinches (obj+0x21d), their run down (0x21c)
    uint8_t gl_leap_cd, gl_hop_cd, gl_throw_cd; // frames before the next one (0x232 / 0x233 / 0x23c)
    uint8_t gl_across;          // jumps from block to block left (0x236)
    uint8_t gl_close;           // frames he walked close to Leon (0x237)
    uint8_t gl_swipes;          // swipes before he throws him again (0x23a)
    uint8_t gl_leaps;           // leaps before he goes up on a block (0x23b)
    uint8_t gl_hop;             // which hop (0x226)
    uint8_t gl_a, gl_b;         // the mode's own (0x16a / 0x16b)
    uint8_t gl_spot;            // the place on a block he jumps to
    uint8_t gl_side;            // the side of the wall he leaps off (0x21f)
    uint8_t gl_blood;           // frames of blood left after a hit
    uint8_t gl_held, gl_held_key, gl_kills; // Leon in his grip: 1-2 held, 3 thrown; it kills him
    uint16_t gl_flags;          // GLF_* (0x21a)
    uint16_t gl_off;            // frames Leon was not in front, or on the block (0x238)
    int16_t gl_vx, gl_vz;       // in the air, along the room's axes (0x144 / 0x148)
    int16_t gl_dx, gl_dz;       // ... how it runs out after a hop (0x158 / 0x15a)
    int16_t gl_grav;            // taken off the gravity (0x224)
    int16_t gl_along;           // along the wall, RE2 units (0x218)
    int16_t gl_radius;          // obj+0x90
    int16_t gl_x, gl_z;         // where the grip started; the wall he turns from
} Enemy;

// The grab: one zombie at a time (PS1 flag 0x80 in 0x800c79c7). Zombie and
// Leon stand at an anchor plus their animation's offset (speed x/y/z), turned
// to the zombie's facing (FUN_80015534 / FUN_80015658), so the two animations
// fit together.
static struct {
    int8_t enemy;               // -1 = none
    uint8_t back;               // grabbed from behind
    uint8_t step;               // Leon: 1 grab, 3 struggle, 4/5 break free, 6/7 dies
    int32_t ax, az;             // anchor
    int16_t dir;                // the zombie's facing when it grabbed
    int anim, key;              // Leon's animation (zombie model, set 2)
    int16_t struggle;
    uint8_t crawler;            // a crawler holds his leg
} grab = { .enemy = -1 };
static uint8_t voice_first, voice_second; // PS1 0x800d0818 / 0x800d0819

static EnemyTarget leon_now;    // Leon as of the last tick
static uint8_t dog_feast;       // ... has him by the throat: they come and look (& 0x40)
static uint8_t dog_alert;       // a dog has jumped at Leon: the others hunt too (0x800c77f0 & 0x20)
static int8_t crow_lock = -1;   // the crow attacking now (0x800c77f0 & 1)
static struct { uint8_t on, step, key; int8_t slot; } crow_hold; // Leon in its hold (crow_hold_tick)
static uint8_t room_started;    // the room's first tick ran (motions applied, HP set)
static int objects;             // 0x800c77ef: the room's objects but the partner
static uint8_t arm_cooldown;    // after a hold no arm grabs for 120 ticks (0x800c77f0)
static uint8_t arm_sound_pause; // the coming-out sound at most every 60 ticks (0x80101498)
static uint8_t em_off;          // the embryo (slot + 1) that jumps off Leon: all do (0x800c77f0 & 1)
static uint8_t moth_clinging;   // a moth holds Leon (0x800c77f0 & 0x20)
static uint8_t ivy_spared;        // an Ivy's blow left Leon with 0 HP (0x800c77f0 & 0x20)
static uint8_t larva_lock = 0xFF; // one spits at a time (0x800c77f0 & 0x10)
static int8_t claw_lock = -1;   // the licker clawing now (0x8010752c)
static int8_t spider_lock = -1; // the spider going between a wall and the ceiling (0x800c77f0 & 0x20)
static EnemyType types[MAX_TYPES];
static Enemy enemies[MAX_ENEMIES];
// The vines on an Ivy's body (type 0x2f, variants 1-8 on the PS1: objects of her own; here
// they take no slot, the room scripts count on those). vines_tick
#define MAX_VINES 8             // two Ivys with four
typedef struct {
    Enemy body;                 // place, pose, animation; body.active: in use
    uint8_t owner;              // her slot (obj+0x1b4)
    uint8_t part;               // the part of hers it grows from (obj+0x10e - 1)
    uint8_t mask;               // its side: 1 or 2 (obj+0x219)
    uint8_t num;                // 0-3 (obj+0x218)
    uint8_t lasher;             // lashes on when she lies dead (obj+0x223)
    uint8_t routine, mode, step, sub; // obj+4..7
    uint8_t cut;                // she burnt: it does not lash on (obj+0x22a)
    uint8_t lashes;             // ... so many times (obj+0x22f)
    uint8_t swung;              // ticks it swung up (obj+0x16a)
    uint8_t ended;              // the lash's animation is through (obj+0x16b)
    uint8_t blend;              // ticks left of the change of pose (obj+0x14e)
    int16_t yaw, base;          // turned from her facing, its rest (obj+0x220 / 0x224), RE2 units
    int16_t bend;               // about z (obj+0x226)
    int16_t count;              // obj+0x158
    int16_t aim;                // obj+0x15a
    int16_t scale;              // obj+0x176, 4096 = whole
    int16_t vx, vy, vz;         // burst off: its flight
} IvyVine;
static IvyVine ivy_vines[MAX_VINES];

// The legs the shotgun leaves standing (0x8010663c): from key 20 parts 1-7
// keep the world matrix they had (obj+0x120 of part 1 points at a copy) while
// the upper body falls. When it crawls off, they move for themselves (legs_tick).
typedef struct {
    uint8_t on;
    uint8_t step, key, timer;   // obj+0x219 (0 = they stand), 0x21d, 0x21f
    int32_t x, y, z;
    int16_t dir;
    int16_t rot[POSE_BONES][3];
    int16_t ofs[3];
} Legs;
static Legs legs[MAX_ENEMIES];

// A part the room script makes drop off (sce_parts_down): the bones in mask,
// in the pose they had, fall from where they were to the floor and lie there.
typedef struct {
    uint8_t on, landed;
    uint32_t mask;
    int32_t x, y, z, drop, fall_v;
    int32_t floor;
    int16_t vx, vz;             // its flight a tick
    uint8_t drop_ticks;         // the G adult's arm: how long it bleeds (part+121)
    uint16_t flat[2];           // melting there (across, up), 4096 = whole; 0 = not
    uint8_t half;               // bounces up at half its speed, not a quarter
    uint8_t grav, bounces, held; // held: ticks in Leon's hands before it falls (tear_arm)
    uint8_t goes;               // gone when it touches the floor the second time (0x800280c4):
                                // all but the G adult's arm, which has a routine of its own
    uint8_t spin;               // ticks left to turn to the facing below (part + 0x7a)
    int16_t to[3];              // RE2 units, in the room (part + 0x3e)
    int16_t dir;
    int16_t rot[POSE_BONES][3];
    int16_t ofs[3];
} Piece;
static Piece pieces[MAX_ENEMIES];

// The colours a room script gives an enemy's parts (parts_set field 0 / 1): 128 = as they are.
// Rooms 106, 112 and 201 fade figures in and out of the dark, 702 shows Ada as a shadow.
#define TINT_PARTS 24
typedef struct { uint8_t slot, rgb[TINT_PARTS][3]; } PartTint;
static PartTint part_tints[4];
static int part_tint_count;
static Piece *drop_parts(Enemy *e, uint16_t mask, int16_t dir, int out, int up, int grav);
static void piece_lies(Piece *pc, const Enemy *e);
static void spider_drop_part(Enemy *e, int part);
static int32_t leon_x, leon_z;  // where he is this tick (tear_arm)

// A part that bursts (part flags 0x4a, moved by 0x800281e4, drawn by 0x8002c86c / 0x8002cbbc):
// it stays turned as it was and flies up by up (faster down by down each tick) and on by out
// (slowing by brake), its triangles going apart along their normals, all in one colour without
// the lights; gone after 30 ticks
#define MAX_BURSTS 12
#define BURST_TICKS 30
typedef struct {
    uint8_t on, slot, part, tick;
    int16_t dir, up, down, out, brake; // part + 0x98, 0x9a, 0x9e, 0x9c, 0xa4
    int16_t scale;
    uint8_t rgb[3];                    // part + 112: 128 = the texture as it is
    int32_t r[3][3], t[3];
} Burst;
static Burst bursts[MAX_BURSTS];
static Burst *burst_part(Enemy *e, int part, int up, int down, int out, int brake, int scale, uint32_t rgb);
static uint16_t part_mask(const Model *m, int part);
static void bursts_tick(void);
int game_light_character(int32_t x, int32_t y, int32_t z); // main.c (below)
void game_light_dim(int dim);

// Shadows (obj+0x16c, FUN_80016254): a flat quad on the floor under the body,
// turned with it, that the PS1 draws subtracting a colour from the picture.
// The character's init makes it (0x80015e20, table shadow_kinds); the room scripts
// change it (kage_set, scd_op_60): colour, HALF the size along / across the facing (the quad
// goes from -w - 2 to w, 0x80016418), offset - room 100's zombies 0xbf 0xbf 0xbf (grey) and
// 400 x 600, the corpses of 113, 119, 301 0x10 0xbf 0xbf (red is left: blood)
// and 800-2000. A zombie that dies gets the blood colour and its shadow grows
// by 5 a frame on both sides for 120 frames (routine 7, 0x8010a380).
typedef struct {
    uint16_t w, h;
    int16_t ox, oz;
    uint8_t rgb[3];
    uint8_t pool;               // frames the blood still spreads
    int8_t part;                // the part it follows (the init's pointer +0x14), SH_BODY = the body's place
    uint8_t dead;               // shadow_dies has been here
} Shadow;
#define SH_BODY -1
static Shadow shadows[MAX_ENEMIES];
#define MAX_STAINS 17           // spiderling_stain: as many as there are small ones
static struct { int32_t x, y, z; int16_t dir; uint8_t on; } stains[MAX_STAINS];
static uint8_t stain_next;
static void init_shadow(const Enemy *e);
static void shadow_dies(const Enemy *e, int i);
static uint8_t vines_burn;      // 0x800c77f0 bit 0x10: the first vine burns, the others follow
#define POOL_FRAMES 120
#define POOL_GROWTH 5
#define LICK_POOL 112
static void init_shadow(const Enemy *e);
static void shadow_dies(const Enemy *e, int i);
static const Model *room_sets[MAX_ENEMIES]; // the room's animations per slot (RBJ masks)

// People (types 0x40 and up: Kendo 0x48, ...) do not fight; the room scripts
// move them, otherwise they stand.
#define FIRST_PERSON_TYPE 0x40
#define TYPE_IRONS 0x40
#define TYPE_BEN 0x44
#define TYPE_BEN2 0x46
static int is_person(const Enemy *e) { return types[e->type].type >= FIRST_PERSON_TYPE; }
static int partner_bitten(const Enemy *src, int damage);
static int partner_hit(int damage, int spare, int move);
static int partner_target(EnemyTarget *her);
static int partner_distance(const Enemy *e);
static uint8_t partner_poison;  // 0x800cc77f bit 0: a spider's spit hit her (0x8001fb68)
static int is_dog(const Enemy *e);
static void dog_enter(Enemy *e, int state);
static int zone_at(int32_t x, int32_t z);
static void bone_point(const Enemy *e, int bone, const int32_t *local, int32_t *x, int32_t *y, int32_t *z);
static void chain_point(const Model *m, const int16_t *rot_all, int max, const int16_t *ofs, int bone,
                        const int32_t *local, int32_t t[3]);
static void dog_spawn(Enemy *e);
static int is_crow(const Enemy *e);
static void crow_spawn(Enemy *e);
static void crow_hold_tick(const EnemyTarget *p);
static int crow_zone(void);
static void crow_goal(Enemy *e, const EnemyTarget *p, int zone);
static int crow_up(const Enemy *e);
static int is_licker(const Enemy *e);
static int is_spiderling(const Enemy *e);
static void licker_spawn(Enemy *e);
static int off_floor(const Enemy *e);
static int is_zombie(const Enemy *e);
static void body_tick(Enemy *e);   // a dead zombie twitching (routine 7)
#define BODY_STILL 7
static void enemy_neck_tick(Enemy *e);
static void update_pose(Enemy *e);
static void turn_to_dir(Enemy *e, int16_t dir, int rate);
static void turned_offset(const Model *m, int anim, int key, int16_t dir, int32_t *x, int32_t *z);
static int is_crawler(const Enemy *e);
static void blood_burst(const Enemy *e, int16_t dir, int32_t up);
static void start_pool(const Enemy *e, int i);
static void crawler_tick(Enemy *e, int i, const EnemyTarget *p, uint32_t d);
static void split_tick(Enemy *e, int i);
static void legs_tick(const Enemy *e, Legs *l);
static void legs_go(const Enemy *e, Legs *l);
static void zombie_flinch(Enemy *e, int i, const EnemyTarget *p, uint32_t d);
static void turn_round(Enemy *e, int32_t px, int32_t pz);
static void zombie_dive(Enemy *e, const EnemyTarget *p);
static void zombie_burn(Enemy *e, int charred);
static void grab_lost(int slot);
static void burn_flames(Enemy *e, int start);
#define FLAMES_2C 2             // flame_set of 603's burning arm
static int burn_drain(Enemy *e);
static void recoil(Enemy *e, int i, const EnemyTarget *p, uint32_t d);
static void smg_tick(Enemy *e, const EnemyTarget *p, uint32_t d);
static void turn_tick(Enemy *e, int i, const EnemyTarget *p, uint32_t d);
static void dive_tick(Enemy *e, int i, const EnemyTarget *p, uint32_t d);
static void headless_tick(Enemy *e, int i, const EnemyTarget *p);
static int zombie_vomits(Enemy *e, int i, const EnemyTarget *p, uint32_t d);
static void vomit_state(Enemy *e);
static void vomit_tick(const EnemyTarget *p);
static int is_spider(const Enemy *e);
static void spider_spawn(Enemy *e);
static int is_tyrant(const Enemy *e);
static void credit_kill(const Enemy *e, int later);
static int turn_once_re2(int from, int to, int step);
static void g2_point(Enemy *e, int part, int along, int32_t out[3]);
extern int script_stage, script_room; // script.h
static int is_arm(const Enemy *e);
static void arm_spawn(Enemy *e);
static int is_moth(const Enemy *e);
static void moth_spawn(Enemy *e);
static int is_larva(const Enemy *e);
static void larva_spawn(Enemy *e);
static int is_ivy(const Enemy *e);
static int is_vine(const Enemy *e);
static void ivy_spawn(Enemy *e);
static void ivy_vines_gone(int slot);
static void ivy_vines_tick(const EnemyTarget *p);
static int is_alligator(const Enemy *e);
static void alligator_spawn(Enemy *e);
static int is_g2(const Enemy *e);
static void g2_spawn(Enemy *e);
static int is_glast(const Enemy *e);
static void glast_spawn(Enemy *e);
static int is_train(const Enemy *e);
static int is_last(const Enemy *e);
static int is_tentacle(const Enemy *e);
static void train_reset(void);
static void sut_reset(void);
static int sut_outside(const Enemy *e); // the second tyrant before he comes in
static void gm_spawn(Enemy *e);
static void gt_spawn(Enemy *e);
static void roach_reset(void);
static int is_roach(const Enemy *e);
static void roach_spawn(Enemy *e);
static int is_actor(const Enemy *e);
static void actor_spawn(Enemy *e);
static int is_g1(const Enemy *e);
static int is_gb(const Enemy *e);
static void gb_spawn(Enemy *e);
static void gb_tick(Enemy *e, int i, const EnemyTarget *p, uint32_t d);
static void gb_shot(Enemy *e, int weapon, int box);
static void gb_looks(Enemy *e, const EnemyTarget *p);
#define TYPE_GB 0x33
#define GB_INTRO 8              // its state 0
static void update_goal_at(Enemy *e, int32_t tx, int32_t tz);
static int shape_get(const Enemy *e, int part, int k);
static void shape_set(Enemy *e, int part, int k, int w);
static void shape_place_all(Enemy *e, int part);
static void shapes_draw(const EnemyType *t);
static void eye_step(Eye *y, int v_low, int v_high, int u_low, int u_high);
static void eye_shift(int u, int v);
static int embryo_free(const Enemy *e);
static int embryo_waits(const Enemy *e);
static void ga_effect(Enemy *e, int part, int id, int sub, int size, int jitter, int up, int dir);
static void ga_spawn(Enemy *e);
int game_character_head(int k, int32_t out[3]); // main.c: 0 Leon's (part 8)
static void embryo_trail(Enemy *e);
static void chest_spawn(Enemy *e);
enum { EC_START, EC_WAIT, EC_WRITHE, EC_BREAK = 5, EC_OUT, EC_FALL = 8, EC_FALLING, EC_CRAWL = 11 };
static void embryo_spawn(Enemy *e);
static void embryo_tick(Enemy *e, int i, const EnemyTarget *p, uint32_t d);
static void embryo_shot(Enemy *e, int weapon);
static int embryo_safe(const Enemy *e);
// machines of the lab the scripts set like enemies (0x3e a column in 60D,
// 0x3f an apparatus in 608 / 611): they only play their animation
#define ST_PROP 30
static int is_prop(const Enemy *e) { int t = types[e->type].type; return t == 0x3e || t == 0x3f; }
static void tyrant_spawn(Enemy *e);

// the set e->anim / e->key refer to
static const Model *anim_model(const Enemy *e) { return e->anim_set ? e->anim_set : &types[e->type].model; }

void enemy_set_room_set(int slot, const Model *set)
{
    if (slot >= 0 && slot < MAX_ENEMIES)
        room_sets[slot] = set;
}

// diagnostics for the debug screen
int enemy_jumps, enemy_jump_max, enemy_toggles; // moves > 200 per tick, largest, draw on/off while visible
int enemy_spawn_calls;
int enemy_last_error;   // 0 ok, 1 model file, 2 model format, 3 no type slot, 4 no anims,
                        // 5 bad slot, 6 texture file, 7 texture memory

static void free_type(EnemyType *t)
{
    for (int p = 0; p < t->pages; p++)
        if (t->tex[p])
            glDeleteTextures(1, &t->tex[p]);
    if (t->model.data)
        asset_free(t->model.data);
    if (t->leon.data)
        asset_free(t->leon.data);
    free(t->tex_data);
    asset_free(t->skin);
    asset_free(t->morph);
    free(t->morph_at);
    asset_free(t->chest);
    for (int k = 0; k < CHEST_LISTS; k++)
        free(t->chest_at[k]);
    for (int k = 0; t->shape_parts && k < t->shapes[SH_PARTS]; k++)
        free(t->shape_parts[k].at);
    free(t->shape_parts);
    asset_free(t->shapes);
    memset(t, 0, sizeof(*t));
}

static void bk_reset(void)
{
    memset(&bk, 0, sizeof(bk));
    bk.eye_part[0] = bk.eye_part[1] = -1;
}

// the spiders' poison in flight (spider_spit, below)
#define MAX_ACID 12             // a spit is four drops
#define ACID_FX 0xE0            // roomfx numbers ACID_FX + k
#define FIRE_FX 0x60            // a burning zombie's flames: FIRE_FX + slot * 3 + k
#define ACID_RADIUS 800
#define ACID_GRAVITY 10
typedef struct {
    uint8_t on;
    int8_t from;                // the spider's slot
    int16_t radius;             // it hits within: 800, the drop from the ceiling 600
    int32_t x, y, z, vx, vy, vz, floor;
} Acid;
static Acid acid[MAX_ACID];

// the zombies' vomit in flight (vomit_tick, below)
#define MAX_VOMIT 8
#define VOMIT_FX 0xD0           // roomfx numbers VOMIT_FX + k
#define VOMIT_SPEED 48
#define VOMIT_GRAVITY 11
#define VOMIT_RADIUS 500
#define VOMIT_DAMAGE 5
#define VOMIT_LIFE 23           // the effect's frames
#define SND_SPLASH 6            // 0x03060001
typedef struct {
    uint8_t on, wave, wait, age;
    int8_t from;                // the zombie's slot
    int16_t dir;                // RE2 units
    int32_t run, drop, vy;      // the way from its head
} Vomit;
static Vomit vomit[MAX_VOMIT];

void enemy_room_reset(void)
{
    memset(pieces, 0, sizeof(pieces));
    memset(bursts, 0, sizeof(bursts));
    part_tint_count = 0;
    for (int i = 0; i < MAX_TYPES; i++)
        if (types[i].type)
            free_type(&types[i]);
    memset(enemies, 0, sizeof(enemies));
    memset(ivy_vines, 0, sizeof(ivy_vines));
    memset(acid, 0, sizeof(acid)); // their sprites go with the room's effects
    memset(vomit, 0, sizeof(vomit));
    memset(legs, 0, sizeof(legs));
    memset(shadows, 0, sizeof(shadows));
    memset(stains, 0, sizeof(stains));
    vines_burn = 0;
    ivy_spared = 0;
    enemy_last_error = 0; // the debug screen shows this room's
    grab.enemy = -1;
    voice_first = voice_second = 0;
    dog_alert = dog_feast = 0;
    crow_lock = -1;
    crow_hold.on = 0;
    claw_lock = -1;
    spider_lock = -1;
    arm_cooldown = arm_sound_pause = moth_clinging = em_off = 0;
    larva_lock = 0xFF;
    room_started = 0;
    sut_reset();
    train_reset();
    bk_reset();
    roach_reset();
}

// Vertices and polygons in all display lists of a model (packed GX lists from
// tools/model2ds.py: BEGIN triangles or quads, TEXCOORD, NORMAL, VTX_16, END).
void model_gx_cost(const Model *m, int *vertices, int *polygons)
{
    int verts = 0, polys4 = 0, lists = m->header->num_bones * m->header->num_pages;
    for (int i = 0; i < lists; i++) {
        if (!m->lists[i])
            continue;
        const uint32_t *w = (const uint32_t *)((const uint8_t *)m->data + m->lists[i]);
        uint32_t n = *w++, k = 0;
        int per_poly = 3;
        while (k < n) {
            uint32_t ids = w[k++];
            for (int c = 0; c < 4; c++) {
                int cmd = (ids >> (8 * c)) & 0xFF;
                if (cmd == 0x23) {
                    verts++;
                    polys4 += per_poly == 3 ? 4 : 3; // 12 / per_poly per vertex
                    k += 2;
                } else if (cmd == 0x40) {
                    per_poly = w[k] == 1 ? 4 : 3;
                    k += 1;
                } else if (cmd == 0x20 || cmd == 0x21 || cmd == 0x22 || cmd == 0x14) {
                    k += 1;
                }
            }
        }
    }
    *vertices = verts;
    *polygons = polys4 / 12;
}

// Where the corners of a mesh are in the model's lists, in their order (the pages' lists one
// after the other): for the shapes of the last Birkin's head and the second tyrant's heart (morph)
#define MORPH_VERTICES 700
static uint16_t *find_corners(const EnemyType *t, int mesh, int corners)
{
    uint16_t *at = malloc(corners * sizeof(*at));
    int n = 0;
    for (int p = 0; at && p < t->pages; p++) {
        uint32_t off = t->model.lists[mesh * t->pages + p];
        if (!off)
            continue;
        const uint32_t *w = (const uint32_t *)((const uint8_t *)t->model.data + off);
        uint32_t base = off / 4 + 1, len = *w++, k = 0;
        while (k < len) {
            uint32_t ids = w[k++];
            for (int c = 0; c < 4; c++) {
                int cmd = (ids >> (8 * c)) & 0xFF;
                if (cmd == 0x23) {
                    if (n < corners && base + k < 65535)
                        at[n] = (uint16_t)(base + k);
                    n++;
                    k += 2;
                } else if (cmd == 0x40 || cmd == 0x20 || cmd == 0x21 || cmd == 0x22 || cmd == 0x14) {
                    k += 1;
                }
            }
        }
    }
    if (n != corners) { // not the file's mesh
        free(at);
        return NULL;
    }
    return at;
}

// emXX_chest.bin (tools/em2ds.py), behind its first numbers: list of the opening, of the other
// left hand, of the 15 parts with blood, shapes, parts, lists
enum { CH_OPEN, CH_HAND, CH_BLOOD, CH_SHAPES = CH_BLOOD + 15, CH_PARTS, CH_RECORDS, CH_DATA };

static void load_chest(EnemyType *t, int type)
{
    char path[64];
    uint32_t size = 0;
    snprintf(path, sizeof(path), "nitro:/model/em%02x_chest.bin", type);
    int16_t *c = asset_load(path, &size);
    int ok = c && size >= CH_DATA * 2 && c[CH_RECORDS] == CHEST_LISTS && c[CH_SHAPES] >= 2 && c[CH_PARTS] >= 0;
    uint32_t at = ok ? CH_DATA + c[CH_PARTS] * (1 + 3 * c[CH_SHAPES]) : 0;
    int lists = t->model.header->num_bones + t->extra;
    for (int k = 0; k < CH_SHAPES && ok; k++)
        ok = c[k] < lists;
    for (int k = 0; k < CHEST_LISTS && ok; k++) {
        ok = (at + 3) * 2 <= size && c[at] >= 0 && c[at] < lists && c[at + 1] > 0 && c[at + 1] <= MORPH_VERTICES && c[at + 2] > 0;
        if (ok)
            ok = (t->chest_at[k] = find_corners(t, c[at], c[at + 2])) != NULL;
        if (ok)
            at += 3 + c[CH_SHAPES] * c[at + 1] * 3 + c[at + 2];
    }
    if (ok && at * 2 == size) {
        t->chest = c;
        return;
    }
    asset_free(c);
    for (int k = 0; k < CHEST_LISTS; k++) {
        free(t->chest_at[k]);
        t->chest_at[k] = NULL;
    }
}

static void gm_find_eyes(const EnemyType *t);

static void load_shapes(EnemyType *t, int type)
{
    char path[64];
    uint32_t size = 0;
    snprintf(path, sizeof(path), "nitro:/model/em%02x_shapes.bin", type);
    int16_t *c = asset_load(path, &size);
    int bones = t->model.header->num_bones, n = c && size >= 2 * SH_PLACES ? c[SH_PARTS] : 0;
    ShapePart *part = n > 0 && n <= 32 && c[SH_BONES] == bones ? calloc(n, sizeof(*part)) : NULL;
    int ok = part != NULL;
    uint32_t at = ok ? SH_PLACES + c[SH_ROWS] * bones * 3 : 0;
    for (int k = 0; k < n && ok; k++) {
        const int16_t *r = c + at;
        ok = (at + SP_ROWS) * 2 <= size && r[SP_PART] >= 0 && r[SP_PART] < bones + t->extra && r[SP_SHAPES] >= 2 &&
             r[SP_SHAPES] <= SHAPE_MAX + 1 && r[SP_VERTICES] > 0 && r[SP_VERTICES] <= MORPH_VERTICES && r[SP_CORNERS] > 0 &&
             (part[k].at = find_corners(t, r[SP_PART], r[SP_CORNERS])) != NULL;
        part[k].rec = r;
        if (ok)
            at += SP_ROWS + r[SP_SHAPES] - 1 + r[SP_SHAPES] * r[SP_VERTICES] * 3 + r[SP_CORNERS];
    }
    if (ok && at * 2 == size) {
        t->shapes = c;
        t->shape_parts = part;
        return;
    }
    for (int k = 0; k < n && part; k++)
        free(part[k].at);
    free(part);
    asset_free(c);
}

static int load_type(int type)
{
    for (int i = 0; i < MAX_TYPES; i++)
        if (types[i].type == type)
            return i;
    int slot = -1;
    for (int i = 0; i < MAX_TYPES && slot < 0; i++)
        if (!types[i].type)
            slot = i;
    if (slot < 0) {
        enemy_last_error = 3;
        return -1;
    }
    EnemyType *t = &types[slot];
    char path[48];
    // where Ada is played, those with other moves to hold her (CDEMD2.EMS, tools/em2ds.py)
    static const uint8_t others[] = { 0x10, 0x12, 0x13, 0x1F, 0x20, 0x26, 0x29 };
    const char *set = game_player_type() == PLAYER_ADA && memchr(others, type, sizeof(others)) ? "_a" : "";
    snprintf(path, sizeof(path), "nitro:/model/em%02x%s.bin", type, set);
    if (!model_load(&t->model, path)) {
        enemy_last_error = t->model.data ? 2 : 1;
        if (t->model.data)
            asset_free(t->model.data);
        t->model.data = NULL;
        return -1;
    }
    t->type = type;
    t->pages = t->model.header->num_pages;
    int n = t->model.header->num_bones;
    memset(t->first_child, -1, sizeof(t->first_child));
    memset(t->next_sibling, -1, sizeof(t->next_sibling));
    for (int b = n - 1; b >= 0; b--) {
        int parent = t->model.bones[b].parent;
        if (parent >= 0 && parent < 64) {
            t->next_sibling[b] = t->first_child[parent];
            t->first_child[parent] = b;
        }
    }

    // display lists past the bones' (tools/model2ds.py): the first list starts right behind the table
    t->extra = 0;
    for (int k = 0; k < n * t->pages; k++)
        if (t->model.lists[k]) {
            t->extra = (int)(t->model.lists[k] - t->model.header->off_lists) / 4 / t->pages - n;
            break;
        }

    model_gx_cost(&t->model, &t->vertices, &t->polygons);

    // animation sets: u8 count, u16 first animation per set (tools/em2ds.py)
    uint32_t sets_size;
    snprintf(path, sizeof(path), "nitro:/model/em%02x%s_sets.bin", type, set);
    uint8_t *sets = asset_load(path, &sets_size);
    if (sets && sets_size >= 1) {
        t->num_sets = sets[0] < MAX_SETS ? sets[0] : MAX_SETS;
        for (int k = 0; k < t->num_sets && 3 + 2 * k <= (int)sets_size; k++)
            t->set_start[k] = sets[1 + 2 * k] | sets[2 + 2 * k] << 8;
    }
    asset_free(sets);

    uint32_t size;
    if (type == 0x36 || type == 0x37 || type == 0x41 || type == 0x43) { // ... Ada
        snprintf(path, sizeof(path), "nitro:/model/em%02x_skin.bin", type);
        t->skin = asset_load(path, &size);
        if (t->skin && !model_skin_ok(&t->model, t->skin, size)) {
            asset_free(t->skin);
            t->skin = NULL;
        }
    }
    if (type == 0x36 || type == 0x2b) { // the last Birkin's head, the second tyrant's heart
        snprintf(path, sizeof(path), "nitro:/model/em%02x_morph.bin", type);
        t->morph = asset_load(path, &size);
        uint16_t h[4] = { 0 };
        if (t->morph && size >= 8)
            memcpy(h, t->morph, sizeof(h));
        if (h[1] == (type == 0x36 ? 5 : 2) && h[2] <= MORPH_VERTICES && size == 8u + h[1] * h[2] * 6u + h[3] * 2u)
            t->morph_at = find_corners(t, h[0], h[3]);
        if (!t->morph_at) {
            asset_free(t->morph);
            t->morph = NULL;
        }
        if (type == 0x36)
            gm_find_eyes(t);
    }
    if (type == TYPE_IRONS || type == TYPE_BEN || type == TYPE_BEN2)
        load_chest(t, type);
    if (type == 0x36 || type == 0x37) { // fewer parts than Leon has
        snprintf(path, sizeof(path), "nitro:/model/em%02x_leon.bin", type);
        if (!model_load(&t->leon, path))
            t->leon.data = NULL;
    }
    if (type == 0x28 || type == 0x30 || type == 0x31 || type == 0x33 || type == 0x34)
        load_shapes(t, type);
    snprintf(path, sizeof(path), "nitro:/model/em%02x_tex.bin", type);
    t->tex_data = asset_load(path, &size);
    uint32_t page_size = 512 + TEX_PAGE_WIDTH * TEX_PAGE_HEIGHT;
    // the last Birkin's first page is 256 wide (tools/em2ds.py TEXTURE_PAGES)
    uint32_t wide = size == page_size * t->pages + TEX_PAGE_WIDTH * TEX_PAGE_HEIGHT ? TEX_PAGE_WIDTH * TEX_PAGE_HEIGHT : 0;
    if (t->tex_data && t->pages <= MAX_PAGES && size == page_size * t->pages + wide) {
        DC_FlushRange(t->tex_data, size);
        for (int attempt = 0; attempt < 2; attempt++) {
            glGenTextures(t->pages, t->tex);
            t->drawable = 1;
            for (int p = 0; p < t->pages && t->drawable; p++) {
                const uint8_t *page = t->tex_data + p * page_size + (p ? wide : 0);
                glBindTexture(0, t->tex[p]);
                int clear = *(const uint16_t *)page ? 0 : GL_TEXTURE_COLOR0_TRANSPARENT; // wings, the embryo's legs
                if (!glTexImage2D(0, 0, GL_RGB256, wide && !p ? TEXTURE_SIZE_256 : TEXTURE_SIZE_128, TEXTURE_SIZE_256, 0,
                                  TEXGEN_TEXCOORD | clear, page + 512))
                    t->drawable = 0; // texture memory full
                else
                    glColorTableEXT(0, 0, 256, 0, 0, (const uint16_t *)page);
            }
            if (t->drawable)
                break;
            glDeleteTextures(t->pages, t->tex); // what fitted, then once more with the objects' room
            if (attempt || !game_free_object_textures()) {
                enemy_last_error = 7;
                break;
            }
        }
    } else {
        enemy_last_error = 6;
    }
    free(t->tex_data); // uploaded: VRAM holds the texture now
    t->tex_data = NULL;
    return slot;
}

static int rnd(void) { return rand() & 0xFF; } // the PS1 generator gives 0..255

static void set_anim(Enemy *e, int set, int n, int key)
{
    const EnemyType *t = &types[e->type];
    int a = (set < t->num_sets ? t->set_start[set] : 0) + n;
    if (a >= t->model.header->num_anims)
        a = 0;
    if (e->state_set) { // the room's set was only for state 10 (rattle_tick)
        e->state_set = 0;
        e->anim_set = NULL;
    }
    e->anim = a;
    int count = t->model.anims[a].count;
    e->key = count ? key % count : 0;
}

// Starts a state (what the PS1 does in step 0 of it).
static void enter_state(Enemy *e, int state)
{
    e->state = state;
    e->sub = 1;
    e->standing = 0;
    switch (state) {
    case ST_LURK:
        set_anim(e, SET_MAIN, A_STAND, rnd() & 0x1F);
        e->timer = rnd() + 150;
        e->timer2 = rnd() + 300;
        break;
    case ST_CHASE:
        set_anim(e, SET_GAIT, e->gait, rnd() & 0x1F);
        e->wander_idx = (rnd() & 0xF) << 1;
        e->timer = (wander[e->wander_idx] & 0x7FFF) + rnd();
        e->turn_timer = (rnd() & 0x1F) + 30;
        e->timer2 = (rnd() >> 3) + 100;
        break;
    case ST_LUNGE:
        set_anim(e, SET_GAIT, e->gait + 4, rnd() & 0x1F); // the arms-up gaits
        e->timer = (rnd() & 0x3F) + 180;
        e->veer_wait = (rnd() & 0x1F) + 45;
        e->veer = 0;
        break;
    case ST_LYING:
        set_anim(e, SET_MAIN, e->lie_alt ? A_LIE - 1 : A_LIE, 0);
        break;
    case ST_EAT:
        set_anim(e, SET_MAIN, A_EAT, 0);
        break;
    }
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
    if (type != 0x34) // the last form has its own only when it drops (0x80104990)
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

    if (is_dog(e)) {
        dog_spawn(e);
        return;
    }
    if (is_crow(e)) {
        crow_spawn(e);
        return;
    }
    if (is_licker(e)) {
        licker_spawn(e);
        return;
    }
    if (is_spider(e)) {
        spider_spawn(e);
        return;
    }
    if (is_tyrant(e)) {
        tyrant_spawn(e);
        return;
    }
    if (is_arm(e)) {
        arm_spawn(e);
        return;
    }
    if (is_moth(e)) {
        moth_spawn(e);
        return;
    }
    if (is_larva(e)) {
        larva_spawn(e);
        return;
    }
    if (is_ivy(e) || is_vine(e)) {
        ivy_spawn(e);
        return;
    }
    if (is_alligator(e)) {
        alligator_spawn(e);
        return;
    }
    if (is_g2(e)) {
        g2_spawn(e);
        return;
    }
    if (is_glast(e)) {
        glast_spawn(e);
        return;
    }
    if (is_last(e)) {
        gm_spawn(e);
        return;
    }
    if (is_tentacle(e)) {
        gt_spawn(e);
        return;
    }
    if (is_roach(e)) {
        roach_spawn(e);
        return;
    }
    if (is_actor(e)) {
        actor_spawn(e);
        return;
    }
    if (is_prop(e)) {
        set_anim(e, SET_GAIT, 0, 0);
        e->state = ST_PROP;      // >= ST_DYING: never aimed at or hit
        return;
    }
    if (is_crawler(e)) { // half the HP; 3 crawls, 1 lies in wait, 5 / 7 lie as dead (HP -1)
        int v = flags & EF_VARIANT;
        e->hp /= 2;
        if (v == 5 || v == 7) {
            e->hp = -1;
            e->hp_bonus = 0;
        }
        if (v == 3) {
            e->state = ST_CRAWL;
            set_anim(e, SET_MAIN, A_CRAWL, rnd() & 0xF);
        } else {
            e->state = ST_CR_LIE;
            set_anim(e, SET_MAIN, A_LIE, 0);
        }
        return;
    }
    // start state by spawn variant (zombie init 0x80100674)
    int state = ST_LURK;
    switch (flags & EF_VARIANT) {
    case 2: e->lie_alt = 1; state = ST_LYING; break;
    case 4: state = ST_LYING; break;
    case 5: e->lie_alt = 1; e->flags |= EF_HOLD; state = ST_LYING; break; // lies as if dead
    case 7: e->flags |= EF_HOLD; state = ST_LYING; break;
    case 1: state = ST_LUNGE; break;
    case 6: state = ST_CHASE; break;
    case 8: state = ST_EAT; break;
    case 10: state = ST_HANG; break;
    }
    enter_state(e, state);
    if (is_person(e))
        set_anim(e, SET_MAIN, 2, 0);
}

// The room's enemy sound set (FUN_8004f1d0): the first pair of voice kinds in
// pairs (u8 count, then (first, second) per set) that matches the room's;
// enemies of the pair's second kind use sound + 16. -1 if none.
int enemy_sound_set(const uint8_t *pairs)
{
    if (!pairs || !voice_first)
        return -1;
    for (int i = 0; i < pairs[0]; i++) {
        int a = pairs[1 + 2 * i], b = pairs[2 + 2 * i];
        int fits = a == voice_first && (!voice_second || voice_second == b);
        int swapped = !fits && b == voice_first && (!voice_second || voice_second == a);
        if (!fits && !swapped)
            continue;
        for (int k = 0; k < MAX_ENEMIES; k++) {
            Enemy *e = &enemies[k];
            e->voice_ofs = (e->voice == voice_first && swapped) ||
                           (e->voice == voice_second && voice_second && !swapped) ? 16 : 0;
        }
        return i;
    }
    return -1;
}

static void sound_at(const Enemy *e, int sound)
{
    game_enemy_sound(sound + e->voice_ofs, e->x, e->z);
}

static void moan(Enemy *e, int sound)
{
    if (e->moan_pause)
        return;
    sound_at(e, sound);
    e->moan_pause = MOAN_PAUSE;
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
    }
    return 0;
}

static void start_script_mode(Enemy *e);

// State 13 (0x80104868), which the scripts of rooms 100, 102, 104, 105, 114 and 11D set: the
// zombie is as new - HP (without the +15), stagger, zones, limbs - and chases Leon (variant 6)
// or lurks. The rooms put it in another place with it when Leon has come round, so that one
// left behind walks at him from the front. All parts are drawn again in their own colours and obj+0
// is as at the start (0x0c000001); the shadow stays the script's (kage_set just before, room 100),
// type 0x1f may get other clothes (0x801049e8), the others keep theirs.
static void zombie_renew(Enemy *e)
{
    Enemy old = *e;
    int slot = (int)(e - enemies);
    Shadow shadow = shadows[slot];
    enemy_spawn(slot, types[old.type].type, old.flags | old.kill_flag << 16, old.voice, old.x, old.y, old.z,
                (int16_t)(old.dir / 8));
    e->hp = hp_table[rnd() & 15];
    e->hp_bonus = 0;
    e->fast = 0;
    e->stagger = (rnd() & 0xF) + 0x10;
    e->trigger = old.trigger;
    e->zone = old.zone;
    memcpy(e->answer, old.answer, sizeof(e->answer));
    e->dest_x = old.dest_x;
    e->dest_z = old.dest_z;
    e->target = old.target;
    if (types[old.type].type == 0x1F)
        enemy_set_skin(slot, old.skin);
    else
        memcpy(e->bone_page, old.bone_page, sizeof(e->bone_page));
    e->skin = old.skin;
    shadow.pool = shadow.dead = 0;
    shadows[slot] = shadow;
    enter_state(e, (e->flags & 0x3F) == 6 ? ST_CHASE : ST_LURK);
}

// Routine 0 of a zombie (0x80100674): it starts anew where it stands. Room 202 makes Marvin one
// so (type 0x1e, flags 0, routine 0); his model has the zombies' moves. What the init does not
// write stays: the parts a script switched off or coloured (parts_set), the members 0x14-0x1a.
static void zombie_start(Enemy *e)
{
    Enemy old = *e;
    int slot = (int)(e - enemies);
    enemy_spawn(slot, types[old.type].type, old.flags | old.kill_flag << 16, old.voice, old.x, old.y,
                old.z, (int16_t)(old.dir / 8));
    enemy_set_skin(slot, old.skin);
    e->parts_off = old.parts_off;
    e->tint = old.tint;
    e->trigger = old.trigger;
    memcpy(e->answer, old.answer, sizeof(e->answer));
    e->dest_x = old.dest_x;
    e->dest_z = old.dest_z;
    e->target = old.target;
    e->zone = old.zone;
    e->script_flags = old.script_flags;
    e->script_flags_hi = old.script_flags_hi;
}

// Another type for a character (obj+8): the model stays, so its kind is relabelled
static void change_type(Enemy *e, int type)
{
    EnemyType *t = &types[e->type];
    if (type > 0 && type <= 0x1F && is_person(e) && t->model.header->num_anims == 56) // the zombies' 3 sets
        t->type = type;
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
                dog_enter(e, value);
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
    case 0x1A: e->target = value; break;
    }
}

int enemy_count(void)
{
    int n = 0;
    for (int i = 0; i < MAX_ENEMIES; i++)
        n += enemies[i].active;
    return n;
}

// exists and takes part (EF_OFF: parked by the room script)
static int present(const Enemy *e) { return e->active && !(e->flags & EF_OFF); }

// The PS1 keeps two bodies apart as upright cylinders (radius obj+0x9a, FUN_800328d4), up to
// three per enemy, a way ahead of it or at a part: whoever moves is put back out of the other.
// Here for the big ones and Leon (450); the rest use CONTACT_DISTANCE (the zombies' 350 + 450).
#define LEON_RADIUS 450
typedef struct {
    int8_t part;                // at this part, -1 = its place + ahead
    int16_t ahead, radius;
} Body;

static int bodies(const Enemy *e, const Body **list); // behind the enemies' code
static void body_at(const Enemy *e, const Body *b, int32_t *x, int32_t *z);
static int step_bodies(const Enemy *e, const Body **list);
static int wall_radius(const Enemy *e);
static int pushed_by_others(const Enemy *e);
static int on_ground(const Enemy *e);
static int on_wall(const Enemy *e);

// Would moving enemy i to (x, z) push it deeper into another enemy?
static int crowded(int i, int32_t x, int32_t z)
{
    const Enemy *e = &enemies[i];
    if (off_floor(e) || (is_moth(e) && e->mo_air) || is_spiderling(e) || // a flying moth passes over the others
        (e->script_flags & (CHAR_NO_BODY | CHAR_STAYS)))
        return 0;
    for (int j = 0; j < MAX_ENEMIES; j++) {
        const Enemy *o = &enemies[j];
        if (j == i || !present(o) || o->state >= ST_DYING || is_person(o) || off_floor(o) || is_spiderling(o) ||
            (o->script_flags & CHAR_NO_BODY))
            continue; // people are the scripts' (Kendo's body in 101 wedged a zombie into the window)
        int64_t ox = o->x - x, oz = o->z - z, cx = o->x - e->x, cz = o->z - e->z;
        int64_t now = ox * ox + oz * oz, before = cx * cx + cz * cz;
        if (now < (int64_t)(4 * ENEMY_RADIUS * ENEMY_RADIUS) && now < before)
            return 1;
    }
    return 0;
}

// Would the player's step from (from_x, from_z) to (x, z) push him deeper
// into an enemy? Same rule as for walls: moving away is always allowed.
int enemy_blocks_player(int32_t from_x, int32_t from_z, int32_t x, int32_t z)
{
    for (int i = 0; i < MAX_ENEMIES; i++) {
        const Enemy *e = &enemies[i];
        if (!present(e) || e->state >= ST_DYING || (is_zombie(e) && e->state == ST_DOWN) || is_arm(e) || is_moth(e) || is_larva(e) || is_vine(e) || is_prop(e) || is_roach(e) || is_tentacle(e) || is_spiderling(e) ||
            (is_licker(e) && e->state == LICK_SCRIPT) || (off_floor(e) && !(is_licker(e) && on_wall(e))) || crow_up(e) || ((is_gb(e) || is_glast(e)) && e->airborne) ||
            sut_outside(e) || (e->script_flags & CHAR_NO_BODY))
            continue;
        int64_t nx = e->x - x, nz = e->z - z, ox = e->x - from_x, oz = e->z - from_z;
        int64_t now = nx * nx + nz * nz, before = ox * ox + oz * oz;
        const Body *b;
        int parts = bodies(e, &b);
        if (!parts && !off_floor(e) && now < (int64_t)CONTACT_DISTANCE * CONTACT_DISTANCE && now < before)
            return 1;
        for (; parts > 0; parts--, b++) {
            int32_t bx, bz;
            body_at(e, b, &bx, &bz);
            nx = bx - x, nz = bz - z, ox = bx - from_x, oz = bz - from_z;
            now = nx * nx + nz * nz, before = ox * ox + oz * oz;
            if (now < (int64_t)(b->radius + LEON_RADIUS) * (b->radius + LEON_RADIUS) && now < before)
                return 1;
        }
    }
    return 0;
}

// an enemy standing in the box (main.c: a pushed object stops at one, FUN_80033b10)
int enemy_in_box(int32_t cx, int32_t cy, int32_t cz, int32_t hx, int32_t hy, int32_t hz)
{
    for (int i = 0; i < MAX_ENEMIES; i++) {
        const Enemy *e = &enemies[i];
        if (!present(e) || e->state >= ST_DYING || is_arm(e) || is_moth(e) || is_larva(e) || is_vine(e) ||
            is_prop(e) || is_roach(e) || is_train(e) || off_floor(e) || ((is_gb(e) || is_glast(e)) && e->airborne))
            continue;
        int32_t dx = e->x - cx, dy = cy - (e->y - 900), dz = e->z - cz;
        if (dx >= -(hx + 450) && dx <= hx + 450 && dz >= -(hz + 450) && dz <= hz + 450 && dy >= -(hy + 900) &&
            dy < hy + 900)
            return 1;
    }
    return 0;
}

static int32_t frame_speed(const Model *m, const ModelAnim *a, int key)
{
    return model_frame(m, ANIM_FRAME(m->anim_pool[a->first + key]))->speed[0];
}

// DS angle (32768 = 360 degrees) from the enemy to (x, z); facing = (cos, -sin)
static int angle_between(int32_t from_x, int32_t from_z, int32_t x, int32_t z)
{
    return (int)(atan2f((float)-(z - from_z), (float)(x - from_x)) * 32768.0f / (2.0f * 3.14159265f)) & 32767;
}

static int angle_to(const Enemy *e, int32_t x, int32_t z) { return angle_between(e->x, e->z, x, z); }

// Turns by at most rate RE2 units (4096 = 360 degrees) toward (x, z), away
// from it if rate < 0 (0x80014ef8).
static void turn_toward(Enemy *e, int32_t x, int32_t z, int rate)
{
    int want = angle_to(e, x, z);
    if (rate < 0) {
        rate = -rate;
        want += 16384;
    }
    int diff = ((want - e->dir + 16384) & 32767) - 16384;
    int step = rate * 8;
    if (diff > step)
        e->dir += step;
    else if (diff < -step)
        e->dir -= step;
    else
        e->dir = want;
    e->dir &= 32767;
}

// Is (x, z) within +-half RE2 units of the facing? (0x80014fb4)
static int in_cone(const Enemy *e, int32_t x, int32_t z, int half)
{
    int diff = ((angle_to(e, x, z) - e->dir + 16384) & 32767) - 16384;
    return abs(diff) < half * 8;
}

// Next keyframe. *forward: root motion along the facing (speed x is the
// distance walked since the first keyframe; gaits 4-7 step back a little in
// places, so it may be negative). Returns 1 on the last keyframe.
static int anim_step(Enemy *e, int32_t *forward)
{
    const Model *m = &types[e->type].model;
    const ModelAnim *a = &m->anims[e->anim];
    if (!a->count)
        return 1;
    int prev = e->key;
    e->key = (e->key + 1) % a->count;
    if (forward)
        *forward = frame_speed(m, a, e->key) - (e->key == 0 ? 0 : frame_speed(m, a, prev));
    return e->key == a->count - 1;
}

static void walk(Enemy *e, int i, int32_t step_len);

// A fast zombie (chase 0x801019d0, lunge 0x80102218) skips a keyframe when
// its key % 3 == 2 (FUN_80029e00). The PS1 takes the root motion as the
// difference to the last frame it read (FUN_8001581c, obj+0x20c), so the
// skipped key's distance comes along: a third faster, the animation too.
static void fast_step(Enemy *e, int i, int moves)
{
    if ((!e->fast && !e->burning) || e->key % 3 != 2)
        return;
    int32_t fwd;
    anim_step(e, &fwd);
    if (moves)
        walk(e, i, fwd);
}

// Puts enemy i, were he at (*x, *z), out of the others' cylinders by the overlap along the line
// between the middles (FUN_800330d8, FUN_800328d4). 1 = it touched one.
static int put_apart(const Enemy *e, int i, int32_t *x, int32_t *z)
{
    const Body *list, *b;
    Body own[3];
    int n = pushed_by_others(e) ? step_bodies(e, &list) : 0, touched = 0;
    if (n > 0) // a copy: a second Ivy's or G2's is written into the same list (bodies)
        memcpy(own, list, n * sizeof(own[0]));
    for (int j = 0; j < MAX_ENEMIES && n > 0; j++) {
        const Enemy *o = &enemies[j];
        int parts = j == i || !present(o) || (o->script_flags & CHAR_NO_BODY) || abs(o->y - e->y) >= 3000 ? 0 : step_bodies(o, &b);
        for (; parts > 0; parts--, b++) {
            int32_t ox, oz, cx, cz;
            body_at(o, b, &ox, &oz);
            for (int k = 0; k < n; k++) {
                int32_t r = b->radius + own[k].radius;
                body_at(e, &own[k], &cx, &cz);
                int32_t dx = cx - e->x + *x - ox, dz = cz - e->z + *z - oz;
                if (dx <= -r || dx >= r || dz <= -r || dz >= r)
                    continue;
                int32_t dist = (int32_t)sqrtf((float)dx * dx + (float)dz * dz), over = r - dist;
                if (over <= 0)
                    continue;
                *x += dx * over / (dist + 1);
                *z += dz * over / (dist + 1);
                touched = 1;
            }
        }
    }
    return touched;
}

// A step of (mx, mz) as the PS1 does it: he goes all the way and is then put out of the others
// (put_apart) and out of the room's boxes (FUN_80033224: his first cylinder's middle with his
// radius for walls, obj+0x90). 1: a box touched (it goes to step_box, obj+0x114), 2: another
// enemy. Never deeper into something than he was: then the step is done by its x and z parts,
// each only where it is free.
static int step_box;            // the last box touched + 1, 0 = none
static uint64_t walked;         // the enemies that took a step in this tick (bits)
static int step_to(Enemy *e, int i, int32_t mx, int32_t mz, int32_t y)
{
    const Body *own;
    int32_t x = e->x + mx, z = e->z + mz, cx, cz;
    int n = step_bodies(e, &own), ahead = n > 0 ? own[0].ahead : 0, free = (e->script_flags & CHAR_NO_WALLS) != 0, wall = free ? 0 : wall_radius(e), touched = put_apart(e, i, &x, &z) ? 2 : 0;
    step_box = 0;
    walked |= 1ull << i;
    if (wall) {
        int32_t ax = (ahead * cosLerp(e->dir)) >> 12, az = -((ahead * sinLerp(e->dir)) >> 12);
        cx = x + ax;
        cz = z + az;
        step_box = game_push_out(&cx, &cz, e->x, e->z, wall, y);
        if (step_box) {
            int32_t dx = cx - ax - x, dz = cz - az - z;
            if (is_zombie(e)) { // out of a window or just up (200, then 500): 60 a tick, not all at once
                dx = dx > 60 ? 60 : dx < -60 ? -60 : dx;
                dz = dz > 60 ? 60 : dz < -60 ? -60 : dz;
            }
            x += dx;
            z += dz;
            touched |= 1;
        }
    }
    // pushed: his middle may come nearer to a wall than game_blocked's 400, but not than 100
    if (free || !game_blocked(e->x, e->z, x, z, y) || (step_box && game_enemy_fits(e->x, e->z, x, z, y))) {
        e->x = x;
        e->z = z;
        return touched;
    }
    if (game_blocked(e->x, e->z, e->x + mx, e->z, y))
        touched |= 1;
    else if (!crowded(i, e->x + mx, e->z))
        e->x += mx;
    if (game_blocked(e->x, e->z, e->x, e->z + mz, y))
        touched |= 1;
    else if (!crowded(i, e->x, e->z + mz))
        e->z += mz;
    return touched;
}

static void stand_aside(Enemy *e, int i)
{
    int32_t x = e->x, z = e->z;
    if (e->routine != 8 && !off_floor(e) && !(is_zombie(e) && e->state == ST_SPLIT) && grab.enemy != i && put_apart(e, i, &x, &z))
        step_to(e, i, 0, 0, is_zombie(e) ? e->y : e->floor_y);
}

static void walk(Enemy *e, int i, int32_t step_len)
{
    int32_t start_x = e->x, start_z = e->z;
    int32_t mx = (step_len * cosLerp(e->dir)) >> 12;
    int32_t mz = -((step_len * sinLerp(e->dir)) >> 12);
    e->blocked = step_to(e, i, mx, mz, e->y) & 1;
    int32_t moved = (int32_t)sqrtf((float)(e->x - start_x) * (e->x - start_x) + (float)(e->z - start_z) * (e->z - start_z));
    if (moved > 200)
        enemy_jumps++;
    if (moved > enemy_jump_max)
        enemy_jump_max = moved;
}

// ---------------------------------------------------------------- surfaces
// Lickers cling to walls and ceilings. The PS1 turns the model by a rotation
// on top of its facing, in world space (FUN_80072938 multiplies the delta in
// before the object's matrix): M = T(pos) * R(surface) * Ry(dir). A wall is a
// side of a room box (obj+0x16b): side s faces out along
// (cos s*90, 0, -sin s*90), i.e. +x, -z, -x, +z (FUN_8004cd24 / FUN_8004c8b8),
// and R turns the model's up (-y) that way. Spawn status bits 8..11 (licker
// init 0x80103158): 1 Rz +90 (side 0), 2 Rz -90 (side 2), 3 Rx -90 (side 3),
// 4 Rx +90 (side 1), 5 Rx 180 + Ry 180 (the ceiling: Rz 180).
#define SURF_FLOOR 0
#define SURF_WALL 1             // + the side 0..3
#define SURF_CEILING 5
#define BOX_CLIMB 0x0200        // RoomBox.flag: lickers crawl on its sides (FUN_801007ac)

static int on_wall(const Enemy *e) { return e->surface >= SURF_WALL && e->surface < SURF_CEILING; }
static int wall_side(const Enemy *e) { return e->surface - SURF_WALL; }

// a model-space vector in the world: R(surface) * Ry(dir) * (x, y, z)
static void surface_vec(const Enemy *e, int32_t x, int32_t y, int32_t z, int32_t out[3])
{
    int32_t c = cosLerp(e->dir), s = sinLerp(e->dir);
    int32_t rx = (c * x + s * z) >> 12, rz = (c * z - s * x) >> 12;
    switch (e->surface) {
    case SURF_WALL + 0: out[0] = -y; out[1] = rx; out[2] = rz; break;
    case SURF_WALL + 1: out[0] = rx; out[1] = -rz; out[2] = y; break;
    case SURF_WALL + 2: out[0] = y; out[1] = -rx; out[2] = rz; break;
    case SURF_WALL + 3: out[0] = rx; out[1] = rz; out[2] = -y; break;
    case SURF_CEILING: out[0] = -rx; out[1] = -y; out[2] = rz; break;
    default: out[0] = rx; out[1] = y; out[2] = rz; break;
    }
}

// R(surface) on the matrix stack, before the turn about y (the spiders
// turn their model themselves: roll and tilt)
static void surface_turn(const Enemy *e)
{
    if (is_spider(e))
        return;
    switch (e->surface) {
    case SURF_WALL + 0: glRotateZi(8192); break;
    case SURF_WALL + 1: glRotateXi(8192); break;
    case SURF_WALL + 2: glRotateZi(-8192); break;
    case SURF_WALL + 3: glRotateXi(-8192); break;
    case SURF_CEILING: glRotateZi(16384); break;
    }
}

// the middle of the body: above the feet, below a ceiling, beside a wall
static int32_t body_y(const Enemy *e, int32_t up)
{
    return e->surface == SURF_CEILING ? e->y + up : on_wall(e) ? e->y : e->y - up;
}

// up on a wall or the ceiling: not in anybody's way on the floor
static int off_floor(const Enemy *e) { return e->surface != SURF_FLOOR; }

// RE2 angle (4096 = 360 degrees) of a world direction (FUN_80014e4c)
static int angle_re2(int32_t x, int32_t z)
{
    return (int)(atan2f((float)-z, (float)x) * 4096.0f / (2.0f * 3.14159265f)) & 4095;
}

// Next keyframe like anim_step, with the root motion on all three axes
// (model space; FUN_8001581c), turned onto the surface by the caller.
static int anim_motion(Enemy *e, int32_t m[3])
{
    const Model *mdl = &types[e->type].model;
    const ModelAnim *a = &mdl->anims[e->anim];
    m[0] = m[1] = m[2] = 0;
    if (!a->count)
        return 1;
    int prev = e->key;
    e->key = (e->key + 1) % a->count;
    const int16_t *now = model_frame(mdl, ANIM_FRAME(mdl->anim_pool[a->first + e->key]))->speed;
    const int16_t *was = model_frame(mdl, ANIM_FRAME(mdl->anim_pool[a->first + prev]))->speed;
    for (int k = 0; k < 3; k++)
        m[k] = now[k] - (e->key == 0 ? 0 : was[k]);
    return e->key == a->count - 1;
}

// root motion on the surface, no room collision (the wall crawl keeps it on
// its box side; FUN_80014d94). turned: along dir + 180 degrees.
static int surface_step(Enemy *e, int turned)
{
    int32_t m[3], w[3];
    int done = anim_motion(e, m);
    if (turned) {
        m[0] = -m[0];
        m[2] = -m[2];
    }
    surface_vec(e, m[0], m[1], m[2], w);
    e->x += w[0];
    e->y += w[1];
    e->z += w[2];
    return done;
}

// the coordinate of side s of a box (FUN_8004cd24)
static int32_t box_face(const RoomBox *b, int side)
{
    switch (side & 3) {
    case 0: return b->x + b->w;
    case 1: return b->z;
    case 2: return b->x;
    default: return b->z + b->d;
    }
}

// the side of the box nearest (x, z): the box cut along its diagonals (FUN_8004c8b8)
static int box_side(const RoomBox *b, int32_t x, int32_t z)
{
    int32_t s = b->w ? (int32_t)((int64_t)b->d * (x - b->x) / b->w) : 0;
    int32_t dz0 = z - b->z, dz1 = z - (b->z + b->d);
    if (s < dz0)
        return -s < dz1 ? 3 : 2;
    return dz1 < -s ? 1 : 0;
}

// does the box hold (x, z) within r on floor level `level`, with a flag of
// mask? (FUN_80048964)
static int box_near(const RoomBox *b, int32_t x, int32_t z, int32_t r, uint32_t level, uint16_t mask)
{
    return (b->flag & mask) && (b->floors & level) && x >= b->x - r && x < b->x + b->w + r &&
           z >= b->z - r && z < b->z + b->d + r;
}

// the floor level bit of a height (obj+0x106)
static uint32_t level_bit(int32_t y)
{
    int level = -y / 1800;
    return 1u << (level < 0 ? 0 : level > 31 ? 31 : level);
}

// What lies 2200 ahead on its wall (FUN_801007ac)? Also notes the quadrant
// it crawls toward and keeps it on the side of its box.
#define WA_ON 0x80000000u       // the wall goes on
#define WA_EDGE 0x40000000u     // it ends: round the corner onto the box's next side
#define WA_STOP 0x20000000u     // a box it cannot crawl on: it gets down
                                // otherwise: the side of a box across its way
static uint32_t wall_ahead(Enemy *e)
{
    int32_t f[3];
    surface_vec(e, 2200, 0, 0, f); // 0x801073c0
    e->heading = ((angle_re2(f[0], f[2]) + 0x100) & 0xC00) >> 10;
    int32_t x = e->x + f[0], z = e->z + f[2];
    uint32_t bit = level_bit(e->y);
    int n;
    const RoomBox *boxes = game_room_boxes(&n);
    int b = 0;
    while (b < n && !box_near(&boxes[b], x, z, 10, bit, BOX_CLIMB))
        b++;
    if (b == n)
        return WA_EDGE;
    uint32_t r = WA_ON;
    for (b = 0; b < n; b++) {
        if (!box_near(&boxes[b], x, z, 10, bit, BOX_CLIMB | BOX_ENEMY))
            continue;
        if (!(boxes[b].flag & BOX_CLIMB)) {
            r |= WA_STOP;
            continue;
        }
        int side = box_side(&boxes[b], x, z);
        if (b + 1 == e->wall_box) {
            if (wall_side(e) & 1)
                e->z = box_face(&boxes[b], wall_side(e));
            else
                e->x = box_face(&boxes[b], wall_side(e));
        } else {
            e->wall_box = b + 1;
            if ((side ^ wall_side(e)) & 1)
                return side;
        }
    }
    return r;
}

// Onto another side after a corner (licker state 7 sub 4 / 6): the whole
// thing turns k quarters about y in world space, so the side and the facing
// both move on by k; then it stands dist on along the new side (0x69d into a
// corner, 0x670 round an edge), on the face of its box.
static void wall_turn(Enemy *e, int k, int dist)
{
    int side = (wall_side(e) + k) & 3;
    int a = ((e->heading + k) & 3) * 8192;
    int n;
    const RoomBox *boxes = game_room_boxes(&n);
    const RoomBox *b = e->wall_box > 0 && e->wall_box <= n ? &boxes[e->wall_box - 1] : NULL;
    if (side & 1) {
        e->x += (dist * cosLerp(a)) >> 12;
        if (b)
            e->z = box_face(b, side);
    } else {
        e->z -= (dist * sinLerp(a)) >> 12;
        if (b)
            e->x = box_face(b, side);
    }
    e->surface = SURF_WALL + side;
    e->dir = (e->dir + k * 8192) & 32767;
}

// Back on the floor, upright (FUN_80019e54 clears the turn; the facing stays)
static void surface_leave(Enemy *e)
{
    e->surface = SURF_FLOOR;
    e->wall_box = 0;
    e->lk_climbed = 0;
}

// noise: what Leon does (PS1 0x800c77f2): NOISE_WALK, NOISE_RUN
static void lurk(Enemy *e, int i, int32_t px, int32_t pz, uint32_t d, int noise)
{
    // decision (0x801011fc): Leon in front - after him; a noise behind -
    // turns round to it (state 12)
    int front90 = in_cone(e, px, pz, 0x400), front70 = in_cone(e, px, pz, 800);
    if (d < 5000 && front90 && e->sees) {
        enter_state(e, ST_CHASE);
        return;
    }
    if (is_zombie(e) && // the stand-ins have neither the animation nor the grab
        ((d < 3000 && !front70 && (noise & 0x15) && e->sees && !(rnd() & 1)) ||
         (d < 2000 && !front90 && e->sees && (noise & 0x17) && (rnd() & 1)))) {
        turn_round(e, px, pz);
        return;
    }
    // movement (0x8010135c)
    int32_t fwd;
    if (e->sub == 2) { // shuffle a little toward Leon
        e->sub = 3;
        set_anim(e, SET_GAIT, e->gait, 0);
        e->timer = rnd() + 150;
    }
    if (e->sub == 3) {
        turn_toward(e, e->has_goal ? e->goal_x : px, e->has_goal ? e->goal_z : pz, 16);
        anim_step(e, &fwd);
        walk(e, i, fwd);
        if (e->timer-- == 1)
            enter_state(e, ST_LURK); // stand again
        if (d < 3000 || (d < 7500 && e->sees))
            enter_state(e, ST_CHASE);
        return;
    }
    anim_step(e, NULL); // standing
    if (e->timer2-- == 0) {
        e->timer2 = rnd() + 300;
        if (rnd() & 1)
            moan(e, SND_MOAN + 1);
    }
    if (e->timer2 == 0 && !(rnd() & 1))
        e->sub = 2;
    if (e->timer == 0) {
        if (d < 7500 && e->sees)
            enter_state(e, ST_CHASE);
    } else {
        e->timer--;
    }
}

// Grab Leon: he must be within +-45 degrees in front (two +-22.5 degree cones
// for the arms, FUN_800150f8), closer than 1200, and nobody else holds him.
// Every zombie grab needs Leon's floor level (obj+0x106, -y / 1800: chase 0x80101884, lunge
// 0x801020cc, crawler 0x80102e88 / 0x80103a34, dive 0x801044ac, turn 0x801045a8, hit
// 0x801058e8). The PS1 takes it from the spawn's byte 6, which is -y / 1800 for every zombie
// of disc 1. (floor_y is not kept for zombies.)
static int same_level(const Enemy *e, const EnemyTarget *p) { return level_bit(e->y) == level_bit(p->y); }
// Within reach of an arm it still has: each covers 45 degrees to its side (FUN_800150f8 at the
// facing +0x100 / -0x100, +-0x100; 0x801018a4 / 0x801018f0)
static int arms_reach(const Enemy *e, const EnemyTarget *p)
{
    int diff = ((angle_to(e, p->x, p->z) - e->dir + 16384) & 32767) - 16384;
    return diff >= 0 ? diff < 0x200 * 8 && !(e->lost_arms & ARM_9)
                     : diff >= -0x200 * 8 && !(e->lost_arms & ARM_12);
}
static int can_grab(const Enemy *e, const EnemyTarget *p, uint32_t d)
{
    return d < GRAB_DISTANCE && grab.enemy < 0 && p->can_grab && same_level(e, p) &&
           arms_reach(e, p);
}

// Types without their own behaviour yet (spiders, the alligator, G, plants,
// ...) run the zombie's, but their models have no grab (set 2 is the
// zombie's animations for Leon): within reach they strike instead, 10 HP
// (x1.5) every 40 ticks.
#define TYPE_ZOMBIE_LAST 0x1F
static int is_zombie(const Enemy *e) { return types[e->type].type <= TYPE_ZOMBIE_LAST; }
static int strike(Enemy *e, const EnemyTarget *p, uint32_t d)
{
    if (is_zombie(e) || d >= GRAB_DISTANCE || !p->can_grab || !in_cone(e, p->x, p->z, 0x200))
        return 0;
    if (e->cooldown) {
        e->cooldown--;
        return 0;
    }
    e->cooldown = 40;
    sound_at(e, SND_BITE);
    game_blood(0, p->x, p->y - 1500, p->z, e->dir, 20, p->y);
    if (game_player_damage(10) == 2)
        game_player_killed();
    else
        game_player_hurt(((p->dir - e->dir + 8192) & 32767) < 16384 ? 2 : 1);
    return 1;
}

// World position of an animation offset (speed x/y/z) of the grab, turned
// like the PS1's RotMatrixY(dir) (x' = c x + s z, z' = -s x + c z).
static void turned_offset(const Model *m, int anim, int key, int16_t dir, int32_t *x, int32_t *z)
{
    const ModelAnim *a = &m->anims[anim];
    const ModelFrame *f = model_frame(m, ANIM_FRAME(m->anim_pool[a->first + key]));
    int32_t c = cosLerp(dir), sn = sinLerp(dir);
    *x = (f->speed[0] * c + f->speed[2] * sn) >> 12;
    *z = (-f->speed[0] * sn + f->speed[2] * c) >> 12;
}

static void grab_place(const Model *m, int anim, int key, int32_t *x, int32_t *z)
{
    turned_offset(m, anim, key, grab.dir, x, z);
    *x += grab.ax;
    *z += grab.az;
}

// Leon's first animation of the grab (zombie set 2): 0 from the front, 3
// from behind; a crawler at his leg 6 / 10 (FUN_8010ae98, table at its
// 0x8010cd50 + 8). + 1 he struggles, + 2 he breaks free.
#define P_CR_STOMP 9            // then he stamps on the crawler's head
static int grab_first(void)
{
    return grab.crawler ? (grab.back ? 10 : 6) : (grab.back ? P_GRAB_BACK : P_GRAB_FRONT);
}

static void start_grab(Enemy *e, int i, const EnemyTarget *p)
{
    const Model *m = &types[e->type].model;
    e->state = ST_GRAB;
    e->sub = 1;
    e->standing = 0;
    e->dir = angle_to(e, p->x, p->z); // turns to Leon at once
    grab.crawler = is_crawler(e);
    set_anim(e, SET_MAIN, grab.crawler ? A_CR_GRAB : A_GRAB, 0);
    grab.enemy = i;
    grab.dir = e->dir;
    // from behind if Leon looks the same way as the zombie (FUN_800152b0)
    grab.back = ((p->dir - e->dir + 8192) & 32767) < 16384;
    // anchor: the zombie's position minus its own animation offset
    grab.ax = grab.az = 0;
    int32_t ox, oz;
    grab_place(m, e->anim, e->key, &ox, &oz);
    grab.ax = e->x - ox;
    grab.az = e->z - oz;
    grab.step = 1;
    grab.anim = types[e->type].set_start[SET_PLAYER] + grab_first();
    grab.key = 0;
    game_player_grabbed(1);
    game_player_voice((rnd() & 1) ? 2 : 0);
    moan(e, (rnd() & 1) ? SND_MOAN : SND_MOAN + 1);
}

// A part's own colours (flag 0x80: +0x98 first, +0x9c second, r in the low byte) as one even tint
static void tint_mix(uint8_t rgb[3], uint32_t first, uint32_t second)
{
    for (int c = 0; c < 3; c++)
        rgb[c] = (uint8_t)((3 * (first >> 8 * c & 255) + (second >> 8 * c & 255)) / 8);
}

static void leon_blood(int part, uint32_t first, uint32_t second)
{
    uint8_t rgb[3];
    tint_mix(rgb, first, second);
    game_player_part_tint(part, rgb);
}

// Leon's side of the grab (FUN_8010a8f8 front / back, FUN_8010b3a4 dying)
static void grab_player(const Enemy *e)
{
    const EnemyType *t = &types[e->type];
    const Model *m = &t->model;
    int base = t->set_start[SET_PLAYER];
    int count = m->anims[grab.anim].count;
    switch (grab.step) {
    case 1: // grabbed
        if (++grab.key >= count) {
            grab.anim = base + grab_first() + 1;
            grab.key = 0;
            grab.step = 3;
        }
        break;
    case 3: // struggles
        grab.key = (grab.key + 1) % count;
        break;
    case 4: // breaks free
        grab.anim = base + grab_first() + 2;
        grab.key = 0;
        grab.step = 5;
        break;
    case 5:
        if (++grab.key >= count) {
            if (grab.crawler) { // free: he stamps on its head, from behind turned round
                grab.anim = base + P_CR_STOMP;
                grab.key = 0;
                grab.back = 0;
                grab.step = 8;
                break;
            }
            grab.enemy = -1;
            game_player_grabbed(0);
            return;
        }
        break;
    case 8:
        if (++grab.key >= count) {
            grab.enemy = -1;
            game_player_grabbed(0);
            return;
        }
        break;
    case 6: // dies
        grab.anim = base + (grab.back ? P_DIE_BACK : P_DIE_FRONT);
        grab.key = 0;
        grab.step = 7;
        game_player_voice(3);
        break;
    case 7:
        if (grab.key + 1 >= count) {
            game_player_died();
            return;
        }
        grab.key++;
        break;
    }
    int32_t x, z;
    grab_place(m, grab.anim, grab.key, &x, &z);
    // front: Leon faces the zombie; from behind he looks the same way
    int16_t pdir = grab.back ? grab.dir : (grab.dir + 16384) & 32767;
    game_player_pose(m, grab.anim, grab.key, x, z, pdir);

    // blood at his neck (part 8): a splash per bite, spurts while he dies
    // (FUN_8001b8fc 0x17d0 / 0xbd0 in FUN_8010a8f8 and FUN_8010b3a4)
    if (grab.step == 3 && grab.key == 15) {
        int16_t dir = pdir + (rnd() * 2 + (grab.back ? 0x800 : 0) - 0x100) * 8;
        game_blood(0, x, e->y - 2200, z, dir, 30, e->y);
        game_blood(2, x, e->y - 2200, z, dir + 0x800, 20, e->y);
    } else if (grab.step == 7 && grab.key >= 41 && grab.key <= 98 && !(grab.key & 1)) {
        int32_t y = e->y - 2200 + (grab.key - 41) * 30;
        game_blood(1, x, y, z, rnd() << 7, 15 + (rnd() & 7), e->y);
    } else if (grab.step == 7 && grab.key >= 100 && grab.key < 105) {
        game_blood(0, x, e->y - 300, z, rnd() << 7, 8, e->y);
        leon_blood(8, 64, 0x202030); // 0x8010b574
        leon_blood(0, 128, 0x101030);
    }
}

// The zombie's side (0x801025a4)
static void tear_arm(Enemy *e);
static void fall(Enemy *e, int dying);

// Leon in the hands of an enemy dies: he is let go first, or main.c would not hear of it
static void held_killed(void)
{
    game_player_grabbed(0);
    game_player_killed();
}

// The zombie that holds Leon is shot down or taken away: he is free, unless his own part (the push,
// the stamp, his death) is under way, which goes on without it (grab_player)
static void grab_lost(int slot)
{
    if (grab.enemy != slot || (grab.step >= 4 && is_zombie(&enemies[slot])))
        return;
    grab.enemy = -1;
    if (game_player_hp() < 0)
        held_killed();
    else
        game_player_grabbed(0);
}

// Down on its back (back) or its face, the fall's animation from key on, its stagger new
static void topple(Enemy *e, int back, int key)
{
    fall(e, 0); // Leon's side of the push goes on (grab_lost)
    e->fall_back = (uint8_t)back;
    set_anim(e, SET_MAIN, A_FALL + back, key);
    e->stagger = (rnd() & 0xF) + 0x10;
    e->stagger_out = 0;
    moan(e, (rnd() & 1) ? SND_MOAN + 2 : SND_MOAN + 3);
}

// The one Leon pushed away (keys 7-24) runs into others on their feet: state 9 for them, back
// if they look the same way as it does, else forward (0x80102d20, 0x800152b0). obj+0x0d is the
// one its box (500 to each side) touches.
#define PUSH_CONTACT 1000
static void knock_others(Enemy *e, int i)
{
    for (int k = 0; k < MAX_ENEMIES; k++) {
        Enemy *o = &enemies[k];
        if (k == i || !present(o) || !is_zombie(o) || is_person(o) || is_crawler(o) || o->hp < 0 || o->routine != 1 ||
            (o->state != ST_LURK && o->state != ST_CHASE && o->state != ST_LUNGE && o->state != ST_EAT &&
             o->state != ST_RECOIL && o->state != ST_TURN && o->state != ST_VOMIT && o->state != ST_RATTLE) ||
            level_bit(o->y) != level_bit(e->y) || abs(o->x - e->x) > PUSH_CONTACT || abs(o->z - e->z) > PUSH_CONTACT)
            continue;
        int back = ((o->dir - e->dir + 8192) & 32767) < 16384, alt = rnd() & 1;
        o->state = ST_KNOCKED;
        o->sub = 1;
        o->standing = 0;
        o->flinch = 0;
        o->fall_back = (uint8_t)back;
        o->push = 400;
        o->push_dir = back ? (o->dir + 16384) & 32767 : o->dir;
        // 3 forward; back 4, or 13 from key 20 on (0x801000d8)
        set_anim(o, SET_MAIN, !back ? A_RECOIL - 1 : alt ? A_GRAB + 2 : A_RECOIL, (rnd() & 3) + (back && alt ? 20 : 0));
        if (rnd() & 1)
            moan(o, SND_MOAN + 2);
        sound_at(e, SND_THUD);
        return;
    }
}

// Shoved 400 a frame, 30 less each; when that is over 7 in 8 fall, the others find their feet
static void knocked_tick(Enemy *e)
{
    if (e->sub == 1) {
        e->push += 20; // push_tick has moved it and taken 50
        if (e->push < 0) {
            e->push = 0;
            e->sub = 2;
            if ((rnd() >> (rnd() & 3)) & 7) {
                topple(e, e->fall_back, e->fall_back * 5 + 10);
                return;
            }
        }
    }
    if (anim_step(e, NULL)) {
        e->push = 0;
        enter_state(e, ST_CHASE);
    }
}

static void grab_zombie(Enemy *e, int i, int pressed)
{
    const Model *m = &types[e->type].model;
    int32_t x, z;
    switch (e->sub) {
    case 1: // grabs
        if (anim_step(e, NULL)) {
            set_anim(e, SET_MAIN, (grab.crawler ? A_CR_GRAB : A_GRAB) + 1, 0);
            grab.struggle = STRUGGLE;
            e->sub = 3;
        }
        break;
    case 3: // bites
        anim_step(e, NULL);
        if (grab.step == 3) {
            grab.struggle -= 2 + (pressed ? 5 : 0);
            if (grab.struggle < 0) {
                e->sub = 4;
                grab.step = 4;
                break;
            }
        }
        if (e->key == (grab.crawler ? CR_BITE_KEY : BITE_KEY)) {
            sound_at(e, SND_BITE);
            // the crawler's bite never kills (0x80102888: the crawler bit as second argument)
            int r = grab.crawler ? game_player_damage_spare(CR_BITE_DAMAGE) : game_player_damage(BITE_DAMAGE);
            if (r == 1) {         // down to 0 HP the first time: he tears free
                e->sub = 4;
                grab.step = 4;
            } else if (r == 2) {  // dead: keeps eating
                e->sub = 9;
                grab.step = 6;
                credit_kill(e, 0);
            }
        }
        break;
    case 4: // pushed away (a crawler: shaken off, and Leon stamps on it)
        set_anim(e, SET_MAIN, (grab.crawler ? A_CR_GRAB : A_GRAB) + 2, 0);
        e->sub = grab.crawler ? 7 : 5;
        break;
    case 7: // 0x801025a4 sub 5 of a crawler: part 8 comes off at key 22, dead at the end
        if (anim_step(e, NULL)) {
            e->hp = -1;
            e->sub = 6;
        } else if (game_player_type() == PLAYER_ADA) { // later, another sound, the head stays (0x80102abc)
            if (e->key == CR_KICK_KEY)
                sound_at(e, SND_KICK);
        } else if (e->key == CR_STOMP_KEY) {
            e->hide_bones |= 1 << BONE_HEAD;
            blood_burst(e, (e->dir + 16384) & 32767, 300);
            sound_at(e, SND_STOMP);
        }
        break;
    case 6: // dead, until Leon's stamp is over
        if (grab.enemy != i) {
            e->state = ST_DEAD;
            start_pool(e, i);
            return;
        }
        break;
    case 5: { // staggers back; from key 7 on it has let go and collides
        int32_t x0, z0;
        turned_offset(m, e->anim, e->key, e->dir, &x0, &z0);
        int done = anim_step(e, NULL);
        if (e->key == 3)
            tear_arm(e);
        if (e->key < 7) {
            grab_place(m, e->anim, e->key, &x, &z);
            e->x = x;
            e->z = z;
        } else {
            turned_offset(m, e->anim, e->key, e->dir, &x, &z);
            // and 30 a frame more, away from him (0x80102c10)
            int32_t dx = x - x0 - ((30 * cosLerp(e->dir)) >> 12), dz = z - z0 + ((30 * sinLerp(e->dir)) >> 12);
            if (!game_blocked(e->x, e->z, e->x + dx, e->z, e->y))
                e->x += dx;
            if (!game_blocked(e->x, e->z, e->x, e->z + dz, e->y))
                e->z += dz;
            if (e->key == 22 && ((rnd() >> (rnd() & 3)) & 15) != 2) { // 15 in 16 go down (0x80102c48)
                topple(e, 1, 20);
                return;
            }
            if (e->key < 25)
                knock_others(e, i);
        }
        if (done) {
            if (grab.enemy == i && grab.step < 4)
                grab.enemy = -1;
            enter_state(e, ST_LURK);
        }
        return;
    }
    case 9: // eats the body
        anim_step(e, NULL);
        break;
    }
    if (e->sub != 5) {
        grab_place(m, e->anim, e->key, &x, &z);
        e->x = x;
        e->z = z;
    }
}

// State 10 (0x801040b8; the chase and the lunge decide it, 0x80101794 / 0x80102024): the room
// script names a wall by member 0x17 - 0x8000 or 0x4000 and its direction - and the zombie has
// run into something. With its gait it turns there, 32 a frame, on the spot, then plays the
// room's animations for it (0 / 1 for 0x8000, 2-5 for 0x4000) for 60-187 frames and goes on
// chasing. Member 0x18 tells the script: 0x4000 at it, 0x8000 on the frames flagged 0x10 in
// the EDD (the DS keeps bits 0-3 only: rattle_keys). In rooms 102 and 11D the script then
// shakes the gate and plays its sound.
static const uint8_t rattle_keys[6][2] = { { 11, 28 }, { 11, 32 }, { 20, 45 }, { 20, 32 }, { 19, 44 }, { 28, 28 } };

static int zombie_rattles(Enemy *e, int i)
{
    if (!is_zombie(e) || !(e->trigger & 0xC000) || !e->blocked || !room_sets[i] ||
        room_sets[i]->header->num_anims < 6)
        return 0;
    e->state = ST_RATTLE;
    e->sub = 1;
    e->flinch = 0;
    e->standing = 0;
    e->timer2 = (e->trigger & 0x4000) ? 2 * ((rnd() & 1) + 1) : 0;
    set_anim(e, SET_GAIT, e->gait, rnd() & 3);
    return 1;
}

static void rattle_tick(Enemy *e, int i)
{
    e->answer[0] |= 0x4000;
    if (e->sub == 1) {
        anim_step(e, NULL);
        int u = (32 + (e->trigger & 0xFFF) - e->dir / 8) & 0xFFF;
        if (u >= 64)
            e->dir = (e->dir + (u > 0x800 ? -32 : 32) * 8) & 32767;
        else
            e->sub = 2;
        return;
    }
    const Model *set = room_sets[i];
    if (!set) {
        enter_state(e, ST_CHASE);
        return;
    }
    if (e->sub == 2)
        e->timer = (rnd() & 0x7F) + 60;
    int count = e->sub == 3 ? set->anims[e->anim].count : 0;
    if (e->sub == 2 || e->key + 1 >= count) {
        e->sub = 3;
        e->anim_set = set;
        e->state_set = 1;
        e->anim = (int16_t)(e->timer2 + (rnd() & 1));
        e->key = rnd() & 7;
    } else {
        e->key++;
    }
    e->answer[0] &= 0x7FFF;
    if (e->key == rattle_keys[e->anim][0] || e->key == rattle_keys[e->anim][1])
        e->answer[0] |= 0x8000;
    if (e->timer-- == 0)
        enter_state(e, ST_CHASE);
}

// State 15 (0x80104d94): the first key of the room's animation 0 until bit 0 of member 0x17,
// then all of it with its root motion, free of the walls; down on the floor it gets up at once
// (state 5 sub 6). Room 112: the zombies that come in from outside.
static int ty_scene_step(Enemy *e, int moves);
static void hang_tick(Enemy *e, int i)
{
    const Model *set = room_sets[i];
    if (e->sub < 2) {
        if (set && e->anim_set != set) {
            e->anim_set = set;
            e->state_set = 1;
            e->anim = 0;
            e->key = 0;
        }
        if (e->trigger & 1)
            e->sub = 2;
        return;
    }
    if (set && !ty_scene_step(e, 1))
        return;
    e->flags &= ~EF_HOLD;
    e->state = ST_DOWN;
    e->sub = 3;
    e->fall_back = 0;
    set_anim(e, SET_MAIN, A_GET_UP, 0);
    moan(e, SND_MOAN + 2);
}

static void chase(Enemy *e, int i, const EnemyTarget *p, uint32_t d)
{
    int32_t px = p->x, pz = p->z;
    int32_t gx = e->has_goal ? e->goal_x : px, gz = e->has_goal ? e->goal_z : pz; // path
    // decision (0x8010167c): grab, or eat Leon's body
    if (strike(e, p, d))
        return;
    if (is_zombie(e) && can_grab(e, p, d)) {
        start_grab(e, i, p);
        return;
    }
    if (p->dead && d < 1000 && in_cone(e, px, pz, 0x200)) {
        enter_state(e, ST_EAT);
        e->sub = EAT_LEON; // 0x60801: state 8, sub 6
        return;
    }
    // a noise behind it: turns round (state 12)
    if (is_zombie(e) && !in_cone(e, px, pz, 0x400) &&
        ((d < 3500 && (p->noise & 0x15) && !(rnd() & 3)) || (d < 2500 && (p->noise & 0x17) && !(rnd() & 1)))) {
        turn_round(e, px, pz);
        return;
    }
    if (zombie_rattles(e, i))
        return;
    if (zombie_vomits(e, i, p, d))
        return;
    // movement (0x801019d0)
    if (e->timer-- == 0) {
        e->wander_idx = (e->wander_idx + 1) & 31;
        e->timer = (wander[e->wander_idx] & 0x7FFF) + (rnd() & 0x1F);
        e->dir = (e->dir + ((rnd() & 1) ? 16 : -16) * 8) & 32767;
    }
    int rate = 8;
    if (d > 5000 && (wander[e->wander_idx] & 0x8000))
        rate = -8;
    turn_toward(e, gx, gz, rate);
    if (e->turn_timer-- == 0) {
        e->turn_timer = (rnd() & 0xF) + 30;
        turn_toward(e, gx, gz, 16);
        if (!(rnd() & 0x1F))
            moan(e, SND_MOAN);
        else if (!(rnd() & 0x1F))
            moan(e, SND_MOAN + 1);
    }
    if (d < 3000)
        turn_toward(e, gx, gz, 16);

    // touching Leon while another zombie holds him: stand instead of
    // walking on the spot
    if (d < CONTACT_DISTANCE) {
        if (!e->standing) {
            set_anim(e, SET_MAIN, A_STAND, 0);
            e->standing = 1;
        }
        anim_step(e, NULL);
        return;
    }
    if (e->standing) {
        set_anim(e, SET_GAIT, e->gait, 0);
        e->standing = 0;
    }
    int32_t fwd;
    anim_step(e, &fwd);
    walk(e, i, fwd);
    if ((e->fast || e->burning) && e->key % 3 == 2)
        turn_toward(e, gx, gz, 8);
    fast_step(e, i, 1);
    if (burn_drain(e))
        return;

    // now and then, or when Leon is close in front or runs: arms up (state 2)
    if (e->timer2-- == 1) {
        e->timer2 = (rnd() >> 3) + 100;
        if (!(rnd() & 3) && d < 5000)
            goto lunge;
    }
    if ((d < 2000 && in_cone(e, px, pz, 0x200) && grab.enemy < 0) ||
        ((p->noise & NOISE_RUN) && d < 2500 && in_cone(e, px, pz, 0x52C)))
        goto lunge;
    return;
lunge:
    enter_state(e, ST_LUNGE);
    if (rnd() & 1)
        moan(e, SND_MOAN + 1);
    else
        moan(e, SND_MOAN);
}

// arms up, toward Leon (0x80102218); back to shuffling after a while
static void lunge(Enemy *e, int i, const EnemyTarget *p, uint32_t d)
{
    if (strike(e, p, d))
        return;
    if (is_zombie(e) && can_grab(e, p, d)) {
        start_grab(e, i, p);
        return;
    }
    // a noise behind it: turns round (0x80101f0c)
    if (is_zombie(e) && d < 3000 && !in_cone(e, p->x, p->z, 0x400) && (p->noise & 0x17) && !(rnd() & 1)) {
        turn_round(e, p->x, p->z);
        return;
    }
    if (zombie_rattles(e, i))
        return;
    if (zombie_vomits(e, i, p, d))
        return;
    // against a wall: every 45-76 such ticks it turns away for 5-12 (0x801022f4)
    int32_t gx = e->has_goal ? e->goal_x : p->x, gz = e->has_goal ? e->goal_z : p->z;
    if (e->veer) {
        e->veer--;
        turn_toward(e, gx, gz, -16);
    } else {
        turn_toward(e, gx, gz, 16);
    }
    if (e->blocked && e->veer_wait-- == 0) {
        e->veer_wait = (rnd() & 0x1F) + 45;
        e->veer = (rnd() & 7) + 5;
    }
    if (d >= CONTACT_DISTANCE) {
        int32_t fwd;
        anim_step(e, &fwd);
        walk(e, i, fwd);
    } else {
        anim_step(e, NULL);
    }
    fast_step(e, i, d >= CONTACT_DISTANCE);
    if (burn_drain(e))
        return;
    if (e->timer-- == 0 || grab.enemy >= 0 ||
        ((d > 5000 || !in_cone(e, p->x, p->z, 0x400)) && e->timer < 120))
        enter_state(e, ST_CHASE);
}

// State 8 (0x80103ab0): sub 1 eats (animation 0x12) as long as the hold
// flag 0x4000 is set; sub 3 plays 0x15 once to its end and then goes after
// Leon (state 1). The room script sets sub 3 for the zombies over Kendo's
// body in room 101 (event 0x11: routine 1, state 8, sub 3, hold cleared).
// Sub 6 / 7 eat the dead Leon and keep turning to him.
static void eat(Enemy *e, const EnemyTarget *p)
{
    switch (e->sub) {
    case EAT_HOLD:
        anim_step(e, NULL);
        if (!(e->flags & EF_HOLD)) {
            e->sub = EAT_RISE;
            set_anim(e, SET_MAIN, A_SCRIPT_EAT, 0);
        }
        break;
    case EAT_RISE:
        if (anim_step(e, NULL))
            enter_state(e, ST_CHASE);
        break;
    default:
        turn_toward(e, p->x, p->z, 0x10);
        anim_step(e, NULL);
        break;
    }
}

static void lying(Enemy *e)
{
    switch (e->sub) {
    case 1: // down until the room script clears the hold flag
        if (!(e->flags & EF_HOLD)) {
            set_anim(e, SET_MAIN, e->lie_alt ? A_GET_UP + 1 : A_GET_UP, rnd() & 0xF);
            e->sub = 3;
            moan(e, (rnd() & 1) ? SND_MOAN + 2 : (rnd() & 1) ? SND_MOAN + 1 : SND_MOAN);
        }
        break;
    case 3: // getting up
        if (anim_step(e, NULL))
            enter_state(e, ST_CHASE);
        break;
    }
}

static void fallen(Enemy *e, int i);
static void push_tick(Enemy *e, int i);

// Routine 8 (zombie 0x80109c3c, modes from table 0x8010cd3c): the room
// script drives the zombie. 0 stands, 1 shuffles toward the destination
// (turn 0x24, gait from set 0), 2 lunges at the target object and holds it,
// 3 eats the target.
#define A_SCRIPT_LUNGE 0x0A
#define A_SCRIPT_HOLD 0x18
#define LUNGE_HOLD_KEY 0x11
// Mode 3 eats (0x80109f9c): animation 0x15, then one of 0x12-0x14 (table
// 0x801000a8) after another, every second one with blood at the mouth
// (effect 0x17b8 at part 8, 200 out) on its keyframes flagged 0x10000 (EDD
// flag bit 4, the same in every zombie model; the DS keeps only bits 0-3).
static const uint8_t eat_anims[8] = { 0x12, 0x13, 0x14, 0x12, 0x13, 0x14, 0x12, 0x13 };
static int eat_bite_key(int anim, int key)
{
    switch (anim) {
    case 0x12: return key == 20 || key == 45;
    case 0x13: return key == 21 || key == 45 || key == 70;
    case 0x14: return key == 12 || key == 22;
    }
    return 0;
}

static void arm_bone(const Enemy *e, int bone, int32_t *x, int32_t *y, int32_t *z);

static void start_script_mode(Enemy *e)
{
    e->sub = 1;
    e->flinch = 0;
    switch (e->mode) {
    case 0: set_anim(e, SET_MAIN, A_STAND, 0); break;
    case 1: set_anim(e, SET_GAIT, e->gait, 0); break;
    case 2: set_anim(e, SET_MAIN, A_SCRIPT_LUNGE, 0); break;
    case 3: set_anim(e, SET_MAIN, A_SCRIPT_EAT, rnd() & 7); break;
    }
}

static void script_mode(Enemy *e, int i)
{
    int32_t step;
    const Enemy *t = e->target >= 2 && e->target - 2 < MAX_ENEMIES ? &enemies[e->target - 2] : NULL;
    switch (e->mode) {
    case 1:
        turn_toward(e, e->dest_x, e->dest_z, 0x24);
        anim_step(e, &step);
        walk(e, i, step);
        break;
    case 2:
        if (t)
            turn_toward(e, t->x, t->z, 0x400);
        anim_step(e, NULL);
        if (e->sub == 1 && e->key == LUNGE_HOLD_KEY) {
            e->sub = 2;
            set_anim(e, SET_MAIN, A_SCRIPT_HOLD, 0);
            // the victim plays the zombie's set 2 (FUN_80015534): here its fall
            Enemy *v = e->target >= 2 && e->target - 2 < MAX_ENEMIES ? &enemies[e->target - 2] : NULL;
            const EnemyType *zt = &types[e->type];
            if (v && v->active && is_person(v) && zt->num_sets > SET_PLAYER) {
                v->plc.active = 0;
                v->victim = 1;
                v->anim_set = &zt->model;
                v->anim = zt->set_start[SET_PLAYER] + P_DIE_FRONT;
                v->key = 0;
            }
        }
        break;
    case 3: {
        if (t)
            turn_toward(e, t->x, t->z, 0x10);
        int done = anim_step(e, NULL);
        int n = e->anim - types[e->type].set_start[SET_MAIN];
        if (e->sub == 3 && eat_bite_key(n, e->key)) {
            int32_t x, y, z;
            arm_bone(e, BONE_HEAD, &x, &y, &z);
            x += (200 * cosLerp(e->dir)) >> 12;
            z -= (200 * sinLerp(e->dir)) >> 12;
            game_blood(0, x, y, z, rnd() << 4, 20, e->y);
        }
        if (done) { // the next mouthful, with blood every second time
            set_anim(e, SET_MAIN, eat_anims[rnd() & 7], 0);
            e->sub = e->sub == 3 ? 1 : 3;
        }
        break;
    }
    default:
        anim_step(e, NULL);
        break;
    }
}

// ---------------------------------------------------------------- dog
// Cerberus (type 0x20; dog overlay of CDEMD0.EMS, linked at 0x80100000,
// states in table 0x80105288; docs/enemy-others.md). Unlike the zombie it
// moves by a speed of its own (obj+0x144, FUN_80014c68), not by the
// animation's root motion. All its animations are in set 0.
#define TYPE_DOG 0x20
#define DOG_IDLE 0              // walks about, sniffs (state 0, 0x80100708 / 0x801004cc)
#define DOG_CIRCLE 1            // walks up beside Leon (0x801007a8)
#define DOG_HUNT 2              // runs at him (0x80100aa4, sub states 0x801052ec)
#define DOG_ATTACK 3            // jumps and bites (0x80101170, sub states 0x8010530c)
#define DOG_HOWL 5              // growls and barks at him (0x80101a78)
#define DOG_BACK 6              // hops back (0x80101b40)
#define DOG_KILL 7              // at his throat (0x80101c80, 0x80101fbc)
#define DOG_STRAY 8             // runs off for a while (0x801020e4)
#define DOG_LOST 9              // he is on another floor (0x80102214)
#define DOG_WATCH 11            // another one has him (0x80102328)
#define DOG_FEED 12             // eats (0x801024a0)
#define DOG_FENCE 13            // room 21A: behind the fence (0x80102744)
#define DOG_THROUGH 14          // ... out through the hole (0x80102ac0)
#define DOG_REAR 15             // ... leaps at the fence (0x80102cec)
#define DOG_HURT 19             // routine 2: thrown back by a hit, gets up (0x801031d8, 0x8010335c, 0x8010347c)
#define D_SNIFF 0x00
#define D_WALK 0x01
#define D_RUN 0x02              // turning: 0x0D left, 0x0C right (0x801054cc)
#define D_RUN_LEFT 0x0D
#define D_RUN_RIGHT 0x0C
#define D_GROWL 0x03
#define D_BARK 0x04
#define D_GET_UP 0x07
#define D_HOP 0x09
#define D_EAT 0x0E
#define D_THROWN 0x11
#define D_DOWN 0x12
#define D_JUMP 0x14
#define D_LAND 0x15
#define D_BOUNCE 0x16
#define DOG_GRAVITY 40
#define DOG_BITE 20             // x1.5 (FUN_8003cf38): 30 HP
#define SND_DOG_HIT 1
#define SND_DOG_JUMP 3
#define SND_DOG_BARK 4
#define SND_DOG_DIE 7
#define SND_DOG_LAND 10
#define SND_DOG_LAND_HARD 11

// health (0x801051d4) + rand & 3
static const uint8_t dog_hp[16] = { 129, 95, 95, 95, 129, 80, 95, 95, 80, 95, 69, 80, 69, 95, 69, 80 };
static const uint8_t dog_hp_easy[16] = { 67, 67, 92, 75, 92, 75, 67, 69, 75, 67, 40, 67, 40, 67, 40, 79 }; // 0x801051f4
// circling: offsets from Leon, x and z picked apart (0x801052cc)
static const int16_t dog_offset[8] = { 1024, 0, -512, 0, -1024, 0, 512, 0 };
// pause before it turns to Leon again after a bite (0x80105244)
static const uint8_t dog_pause[8] = { 7, 31, 15, 15, 15, 15, 7, 31 };
// ticks it runs off or about (0x8010524c)
static const uint8_t dog_rest[8] = { 10, 20, 30, 20, 30, 20, 10, 20 };
// thrown back along Leon's facing plus one of these (0x801053c0), RE2 units
static const int16_t dog_throw[8] = { 0x80, -0xC0, -0x80, 0xC0, -0x100, 0x100, 0x100, -0x100 };

// Whoever kills Leon with a scene of its own is named for the death sequence (0x800c79a8 with
// 0x800c77b4 & 0x100); plain blows are not
static void credit_kill(const Enemy *e, int later)
{
    game_player_killer((int)(e - enemies), types[e->type].type, later);
}

// Leon in the enemy's move n for him, from the point both moves go from (grab.ax / az / dir)
static void victim_pose(const Enemy *e, int n, int key, int16_t dir)
{
    const EnemyType *t = &types[e->type];
    int anim = t->set_start[SET_PLAYER] + n;
    if (t->num_sets <= SET_PLAYER || anim >= t->model.header->num_anims)
        return;
    int count = t->model.anims[anim].count;
    int32_t x, z;
    key = key < count ? key : count - 1;
    grab_place(&t->model, anim, key, &x, &z);
    game_player_pose(&t->model, anim, key, x, z, dir);
}

// The enemy's own move holds the point (FUN_80015534 / FUN_80015658)
static void anchor_set(const Enemy *e)
{
    int32_t ox, oz;
    turned_offset(&types[e->type].model, e->anim, e->key, e->dir, &ox, &oz);
    grab.ax = e->x - ox;
    grab.az = e->z - oz;
    grab.dir = e->dir;
}

static void anchor_follow(Enemy *e)
{
    int32_t ox, oz;
    turned_offset(&types[e->type].model, e->anim, e->key, e->dir, &ox, &oz);
    e->x = grab.ax + ox;
    e->z = grab.az + oz;
}

static int is_dog(const Enemy *e) { return types[e->type].type == TYPE_DOG; }

static void dog_anim(Enemy *e, int anim, int key) { set_anim(e, SET_GAIT, anim, key); }

// keeps the keyframe when only the gait changes (the PS1 writes the
// animation number alone, obj+0x14c)
static void dog_run_anim(Enemy *e, int delta)
{
    int want = delta < 0 ? D_RUN_LEFT : delta > 0 ? D_RUN_RIGHT : D_RUN;
    if (e->anim != types[e->type].set_start[SET_GAIT] + want)
        dog_anim(e, want, e->key);
}

static void dog_speed_up(Enemy *e, int by, int max)
{
    if (e->speed < max && (e->speed += by) > max)
        e->speed = max;
}

static void dog_slow_down(Enemy *e, int by, int min)
{
    if (e->speed > min && (e->speed -= by) < min)
        e->speed = min;
}

// how far to turn toward (x, z), at most rate RE2 units (FUN_80014fb4); DS units
static int turn_delta(const Enemy *e, int32_t x, int32_t z, int rate)
{
    int diff = ((angle_to(e, x, z) - e->dir + 16384) & 32767) - 16384;
    int step = rate * 8;
    return diff > step ? step : diff < -step ? -step : diff;
}

// dist along dir (DS units) against the room's walls; 1 if it got all the way
static int move_dir(Enemy *e, int i, int16_t dir, int32_t dist)
{
    return !step_to(e, i, (dist * cosLerp(dir)) >> 12, -((dist * sinLerp(dir)) >> 12), e->floor_y);
}

// in the air: falls; 1 when it lands
static int dog_fall(Enemy *e)
{
    e->y += e->vspeed;
    e->vspeed += DOG_GRAVITY;
    if (e->vspeed > 0 && e->y >= e->floor_y) {
        e->y = e->floor_y;
        e->airborne = 0;
        return 1;
    }
    return 0;
}

static void dog_enter(Enemy *e, int state)
{
    e->state = state;
    e->sub = 0;
    e->sub2 = 0;
}

static void dog_spawn(Enemy *e)
{
    // start state by spawn variant (init 0x801000f4, table 0x8010527c)
    static const uint8_t start[10] = { DOG_IDLE, DOG_CIRCLE, DOG_HUNT, 4, 10, DOG_FEED, DOG_THROUGH, DOG_FENCE, DOG_REAR, DOG_IDLE };
    int v = e->flags & EF_VARIANT;
    e->hp = (easy() ? dog_hp_easy : dog_hp)[rnd() & 15] + (rnd() & 3);
    e->floor_y = e->y;
    e->dg_zone = -1;
    dog_enter(e, v < 10 ? start[v] : DOG_IDLE);
    if (e->state == 4 || e->state == 10) // asleep (variants 3 and 4): none on the disc
        e->state = DOG_IDLE;
    if (v == 2 || v == 6)
        dog_anim(e, D_RUN, rnd() & 15);
    else if (v == 7 || v == 8)
        dog_anim(e, D_SNIFF, 0);
    else
        dog_anim(e, D_WALK, rnd() & 0x3F);
    if (v == 7 || v == 8) { // behind the fence of room 21A
        e->dg_cage = 1;
        e->aggr = (rnd() & 3) + 1;
        e->sub2 = v == 7;
    }
}

static int same_floor(const Enemy *e, const EnemyTarget *p) { return abs(p->y - e->floor_y) < 1000; }

// Drops from the part while e->dg_drool lasts, one a call (FUN_80104f04, table 0x801054d0): slaver
// (kind 6) or blood
static void dog_drips(Enemy *e, int part, int kind)
{
    static const struct { uint8_t sub; uint16_t fan, size; } fx[4] = {
        { 1, 0, 0x1000 }, { 0, 512, 0x800 }, { 1, 512, 0x800 }, { 2, 512, 0x800 } };
    if (!e->dg_drool)
        return;
    e->dg_drool--;
    if (part >= types[e->type].model.header->num_bones || (part < 16 && (e->hide_bones >> part & 1)))
        return;
    int32_t x, y, z;
    bone_point(e, part, NULL, &x, &y, &z);
    if (kind == 6) {
        game_enemy_effect(0, 0x15, x, y, z, 0x400 / 64, e->dir / 8);
        return;
    }
    int fan = fx[kind].fan;
    game_enemy_effect(kind ? 9 : 0, fx[kind].sub, x, y, z, fx[kind].size / 64,
                      e->dir / 8 + (fan ? (rnd() & (fan * 2 - 1)) - fan : 0));
}

// now and then it slavers for a while (states 0 to 2)
static void dog_slavers(Enemy *e)
{
    if (!e->dg_drool && !(rnd() & 0x3F))
        e->dg_drool = dog_pause[rnd() & 7];
    dog_drips(e, 4, 6);
}

// Leon is on another floor (FUN_801050c8): it gives up
static int dog_lost(Enemy *e, const EnemyTarget *p)
{
    if (same_floor(e, p))
        return 0;
    dog_enter(e, DOG_LOST);
    dog_alert = 0;
    return 1;
}

// by the room's zones to the one it picked (FUN_80046fb0 with a zone); 1 once it is in it
static int dog_to_zone(Enemy *e, const EnemyTarget *p)
{
    crow_goal(e, p, e->dg_zone);
    return e->dg_zone >= 0 && zone_at(e->x, e->z) == e->dg_zone;
}

static void dog_go(Enemy *e, int i, int16_t dir, int32_t dist) { e->blocked = !move_dir(e, i, dir, dist); }

// state 0: straight on at 30 a tick up to a wall, then (1 in 32: sniffs for 90 ticks) toward one of
// the room's zones, turning 16 a tick, until the way is free (0x801004cc). It wakes when Leon comes
// within 4000 on its floor, when it gets to the zone or another dog has leapt; at a shot it hunts.
static void dog_idle(Enemy *e, int i, const EnemyTarget *p, uint32_t d)
{
    int there = 0;
    switch (e->sub) {
    case 0:
        e->sub = 1;
        e->speed = 30;
        e->dg_cage = e->dg_safe = 0;
        break;
    case 1:
        dog_go(e, i, e->dir, e->speed);
        if (e->blocked) {
            e->sub = rnd() & 0x1F ? 3 : 2;
            e->dg_zone = (int8_t)crow_zone();
            if (e->sub == 2) {
                e->timer = 90;
                dog_anim(e, D_SNIFF, 0);
            }
        }
        break;
    case 2:
        if (--e->timer <= 0) {
            e->sub = 3;
            dog_anim(e, D_WALK, 0);
        }
        break;
    case 3:
        there = dog_to_zone(e, p);
        if (e->dg_zone >= 0)
            e->dir = (e->dir + turn_delta(e, e->cr_gx, e->cr_gz, 16)) & 32767;
        else // a room without zones
            e->dir = (e->dir + 16 * 8) & 32767;
        dog_go(e, i, e->dir, e->speed);
        if (!e->blocked)
            e->sub = 1;
        break;
    }
    anim_step(e, NULL);
    dog_slavers(e);
    if (!same_floor(e, p))
        return;
    int near = d < 4000 || there || dog_alert;
    if (near || (p->noise & NOISE_SHOT)) {
        if (e->sub == 2)
            dog_anim(e, D_WALK, 0);
        dog_enter(e, near ? DOG_CIRCLE : DOG_HUNT);
    }
}

// state 1: walks at a point up to 1024 beside Leon, turning 16 a tick. Within
// 3000 its aggression rises by 1 a tick (21 while he runs); with him straight
// ahead (+-11 degrees) and more than 600 away it jumps. Above 64, at a shot or
// when another dog attacked: hunts.
static void dog_circle(Enemy *e, int i, const EnemyTarget *p, uint32_t d)
{
    if (e->sub == 0) {
        e->sub = 1;
        e->speed = 30;
        e->aggr = 0;
        e->dg_cage = e->dg_safe = 0;
        e->circ_x = dog_offset[rnd() & 7];
        e->circ_z = dog_offset[rnd() & 7];
    }
    int32_t gx = e->has_goal ? e->goal_x : p->x + e->circ_x, gz = e->has_goal ? e->goal_z : p->z + e->circ_z;
    e->dir = (e->dir + turn_delta(e, gx, gz, 16)) & 32767;
    dog_go(e, i, e->dir, e->speed);
    int ahead = in_cone(e, p->x, p->z, 0x80);
    if (d < 3000) {
        e->aggr += (p->noise & NOISE_RUN) ? 21 : 1;
        if (ahead && d > 600)
            dog_enter(e, DOG_ATTACK);
    } else {
        if (e->aggr)
            e->aggr--;
        if (ahead && (p->noise & NOISE_RUN))
            e->aggr += 20;
    }
    if (e->aggr > 64 || (p->noise & NOISE_SHOT) || dog_alert) {
        dog_enter(e, DOG_HUNT);
        e->aggr = 0;
    }
    anim_step(e, NULL);
    dog_slavers(e);
    dog_lost(e, p);
}

// Can it jump at Leon now (FUN_80104b6c)? 1 yes; -1 he is not ahead
// (+-22.5 degrees); -2 he is dead, or down to 20 HP and looking away (it would rather have his
// throat, until it has missed too often); -4 he is ahead but cannot be bitten now
// (held, hurt); 0 too far or on another floor.
static int dog_can_attack(const Enemy *e, const EnemyTarget *p, uint32_t d)
{
    if (p->dead)
        return -2;
    if (d >= 4000 || !same_floor(e, p))
        return 0;
    if (!in_cone(e, p->x, p->z, 0x100))
        return -1;
    if (!p->can_grab)
        return -4;
    int behind = ((p->dir - e->dir + 8192) & 32767) < 16384; // FUN_800152b0
    return p->hp > 20 || !behind || e->misses >= 600 ? 1 : -2;
}

// state 2: runs at Leon, faster up to 240 a tick, turning up to 96 a tick (32 to 64 with a second
// dog in the room). Every tick he is not ahead counts 10; past 450 it slows down, turns round
// (180 degrees, drifting on) and runs again (sub 2, 0x80100dd0).
static void dog_hunt(Enemy *e, int i, const EnemyTarget *p, uint32_t d)
{
    static const uint8_t pack[8] = { 0x20, 0x40, 0x30, 0x40, 0x20, 0x40, 0x30, 0x40 }; // 0x801052fc
    int32_t gx = e->has_goal ? e->goal_x : p->x, gz = e->has_goal ? e->goal_z : p->z;
    int delta = 0;
    switch (e->sub) {
    case 0:
        dog_anim(e, D_RUN, 0);
        e->sub = 1;
        e->turn_rate = 0x60;
        e->dg_cage = e->dg_safe = e->dg_nobite = 0;
        for (int k = 0; k < MAX_ENEMIES; k++)
            if (k != i && enemies[k].active && is_dog(&enemies[k])) {
                e->turn_rate = pack[rnd() & 7];
                break;
            }
        break;
    case 1: {
        dog_speed_up(e, 40, 240);
        if (e->cooldown) {
            if (!--e->cooldown || e->blocked)
                e->cooldown = 0;
        } else {
            delta = turn_delta(e, gx, gz, e->turn_rate);
            if (!delta && e->dg_stuck > 15)
                delta = e->turn_rate * 8;
        }
        e->dir = (e->dir + delta) & 32767;
        dog_go(e, i, e->dir, e->speed);
        dog_run_anim(e, delta);
        int r = dog_can_attack(e, p, d), round = r == -4;
        if (r == 1 || r == -2) {
            if (r < 0)
                e->misses += 10;
            dog_enter(e, r == 1 ? DOG_ATTACK : DOG_STRAY);
            break;
        }
        if (r < 0)
            e->misses += 10;
        if (e->misses > 450) {
            if (p->hp > 20)
                e->misses = 0;
            round = 1;
        }
        if (round) {
            e->sub = 2;
            e->timer2 = 1; // slowing down
            e->turned = 0;
        }
        break;
    }
    case 2: // U-turn
        delta = turn_delta(e, gx, gz, 0x60);
        dog_go(e, i, (e->dir - e->turned) & 32767, e->speed); // drifts on
        dog_run_anim(e, delta);
        if (e->timer2 == 1) {
            dog_slow_down(e, 6, 10);
            if (e->speed < 11)
                e->timer2 = 2;
        } else {
            dog_speed_up(e, 6, 240);
        }
        e->turned += delta;
        e->dir = (e->dir + delta) & 32767;
        if (abs(e->turned) > 0x7FF * 8 || delta == 0)
            e->sub = 1;
        break;
    }
    anim_step(e, NULL);
    dog_lost(e, p);
}

// The bite (FUN_80104c84): Leon within 1000 of its head (700 when he is down
// to 20 HP or less) on its floor, while it rises. 1 bit, 2 has him by the throat
static int dog_bites_at(Enemy *e, const EnemyTarget *p, int for_her)
{
    int32_t hx, hy, hz;
    if (e->dg_nobite || e->dg_bite)
        return e->dg_nobite ? 0 : e->dg_bite;
    bone_point(e, 4, NULL, &hx, &hy, &hz);
    float dx = (float)(p->x - hx), dz = (float)(p->z - hz);
    int range = p->hp > 20 ? 1000 : 700;
    if (!p->can_grab || !same_floor(e, p) || dx * dx + dz * dz >= (float)range * range)
        return 0;
    e->misses = 0;
    e->dg_bite = 1;
    game_blood(0, p->x, p->y - 1400, p->z, e->dir, 20, p->y);
    if (p->partner) { // 0x80104d68, then thrown (0x80105050); killed she just falls
        partner_bitten(e, DOG_BITE);
        return 1;
    }
    int behind = ((p->dir - e->dir + 8192) & 32767) < 16384; // FUN_800152b0
    int r = game_player_damage(DOG_BITE);
    if (r != 2) {
        game_player_hurt(behind ? 2 : 1);
    } else if (behind || for_her || types[e->type].num_sets <= SET_PLAYER) {
        game_player_killed();
    } else {
        game_player_grabbed(1);
        e->speed = 0;
        e->dg_safe = 1;
        e->dg_bite = 2;
    }
    return e->dg_bite;
}

// Leon first, then the partner, whoever it goes for (0x80104c84); its throat scene only when it goes
// for him (obj+0x227)
static int dog_bites(Enemy *e, const EnemyTarget *p)
{
    EnemyTarget her;
    int r = dog_bites_at(e, &leon_now, p->partner);
    return r || !partner_target(&her) ? r : dog_bites_at(e, &her, p->partner);
}

// crouches for the leap (FUN_80101304)
static void dog_crouch(Enemy *e, int up)
{
    e->timer = 8;
    e->speed = 65;
    e->vspeed = -up;
    e->dg_bite = e->dg_drool = 0;
    dog_anim(e, D_JUMP, 0);
}

// ... for 8 ticks moving 65 a tick, then it is off: 280 forward; 1 then
static int dog_springs(Enemy *e, int i)
{
    dog_go(e, i, e->dir, e->speed);
    anim_step(e, NULL);
    if (--e->timer)
        return 0;
    e->sub = 1;
    e->sub2 = 0;
    e->speed = 280;
    e->airborne = 1;
    sound_at(e, SND_DOG_JUMP);
    return 1;
}

// in the air (FUN_801013ec): 1 bit, 2 at his throat, -1 past the top of the leap, 0 rises
static int dog_flies(Enemy *e, int i, const EnemyTarget *p)
{
    dog_go(e, i, e->dir, e->speed);
    e->y += e->vspeed;
    e->vspeed += DOG_GRAVITY;
    int bit = dog_bites(e, p);
    if (e->vspeed >= 0 && bit != 1)
        return -1;
    anim_step(e, NULL);
    return bit;
}

static void dog_comes_down(Enemy *e) // past the top without a bite
{
    e->sub = 2;
    e->sub2 = 0;
    dog_anim(e, D_LAND, 0);
}

// comes down, runs on (FUN_801014d8); 1 when done
static int dog_lands(Enemy *e, int i)
{
    if (!e->sub2) {
        dog_go(e, i, e->dir, e->speed);
        if (dog_fall(e)) {
            e->sub2 = 1;
            sound_at(e, SND_DOG_LAND);
        }
        if (e->key != 8)
            anim_step(e, NULL);
        return 0;
    }
    dog_go(e, i, e->dir, e->speed);
    dog_slow_down(e, 64, 240);
    return anim_step(e, NULL);
}

// off Leon or the fence, back first (0x801015e8, 0x80102e50); 1 when done
static int dog_bounces(Enemy *e, int i, int turn, int most)
{
    int done = 0;
    if (!e->sub2) {
        dog_go(e, i, (e->dir + 16384) & 32767, e->speed);
        if (dog_fall(e)) {
            e->sub2 = 1;
            sound_at(e, SND_DOG_LAND);
        }
        if (e->key < 0x11)
            anim_step(e, NULL);
        else
            e->speed = 0;
    } else {
        done = anim_step(e, NULL);
    }
    if (e->turned < most) {
        e->dir = (e->dir + turn * 8) & 32767;
        e->turned += turn;
    }
    return done;
}

// state 3: crouches, then leaps (280 forward, 280 up, gravity 40); bites on the way up. Missed: it
// comes down running and hunts again. Bit: bounces off backward, turning round, and pauses
// before the next run.
static void dog_attack(Enemy *e, int i, const EnemyTarget *p)
{
    switch (e->sub) {
    case 0: // 0x801011d0
        if (!e->sub2) {
            e->sub2 = 1;
            dog_crouch(e, 280);
        }
        if (dog_springs(e, i)) {
            e->dg_leap = 1;
            dog_alert = 1;
        }
        break;
    case 1: { // 0x80101348
        int r = dog_flies(e, i, p);
        if (r == 1) {
            e->sub = 3;
            e->sub2 = 0;
            e->turned = 0;
            e->speed >>= 2;
            e->dg_bite = e->dg_leap = 0;
            e->dg_drool = 4;
            dog_anim(e, D_BOUNCE, 0);
        } else if (r < 0 && e->dg_bite == 2) {
            e->dg_leap = 0;
            dog_enter(e, DOG_KILL);
        } else if (r < 0) {
            dog_comes_down(e);
            e->dg_leap = 0;
            e->misses += 20;
        }
        break;
    }
    case 2: // 0x80101498
        if (dog_lands(e, i)) {
            dog_enter(e, DOG_HUNT);
            e->cooldown = 0;
        }
        break;
    case 3:
        if (dog_bounces(e, i, 0x80, 0x800)) {
            dog_enter(e, DOG_HUNT);
            e->cooldown = dog_pause[rnd() & 7];
        }
        break;
    }
    dog_drips(e, 4, 0);
}

// state 5 (0x80101a78): back on its feet with Leon ahead it growls first
static void dog_howl(Enemy *e)
{
    if (!e->sub) {
        e->sub = 1;
        e->dg_drool = 32;
        dog_anim(e, D_GROWL, 0);
    }
    if (anim_step(e, NULL)) {
        if (e->sub == 2) {
            dog_enter(e, DOG_HUNT);
        } else {
            e->sub = 2;
            dog_anim(e, D_BARK, 0);
            sound_at(e, SND_DOG_BARK);
        }
    }
    dog_drips(e, 4, 6);
}

// state 6 (0x80101b40): ... or it hops back, turning to him
static void dog_hop_back(Enemy *e, int i, const EnemyTarget *p)
{
    if (!e->sub) {
        e->sub = 1;
        e->speed = 50;
        dog_anim(e, D_HOP, 0);
    }
    if (e->key < 15) {
        if (e->key > 7)
            dog_slow_down(e, 32, 30);
        dog_go(e, i, (e->dir + 16384) & 32767, e->speed);
        e->dir = (e->dir + turn_delta(e, p->x, p->z, 0x40)) & 32767;
    }
    if (anim_step(e, NULL))
        dog_enter(e, DOG_HUNT);
}

// state 8 (0x801020e4): runs off to one of the room's zones for 40 to 60 ticks
static void dog_stray(Enemy *e, int i, const EnemyTarget *p)
{
    if (!e->sub) {
        e->sub = 1;
        e->dg_zone = (int8_t)crow_zone();
        e->timer = dog_rest[rnd() & 7] + 30;
        e->misses += 300;
    }
    int delta = 0;
    if (e->dg_zone >= 0) {
        dog_to_zone(e, p);
        delta = turn_delta(e, e->cr_gx, e->cr_gz, e->turn_rate);
    }
    e->dir = (e->dir + delta) & 32767;
    dog_go(e, i, e->dir, e->speed);
    dog_run_anim(e, delta);
    if (--e->timer <= 0) {
        dog_enter(e, DOG_HUNT);
        e->cooldown = 0;
    }
    anim_step(e, NULL);
    dog_lost(e, p);
}

// state 9 (0x80102214): stands for 60 ticks, then walks about
static void dog_gives_up(Enemy *e)
{
    if (!e->sub) {
        e->sub = 1;
        e->timer = 60;
        dog_anim(e, D_SNIFF, 0);
    }
    if (--e->timer <= 0) {
        dog_enter(e, DOG_IDLE);
        dog_anim(e, D_WALK, 0);
    }
    anim_step(e, NULL);
}

// state 11 (0x80102328): another dog has Leon: it walks up and looks on
static void dog_watch(Enemy *e, int i, const EnemyTarget *p, uint32_t d)
{
    if (!e->sub) {
        e->sub = 1;
        e->speed = 30;
        dog_anim(e, D_WALK, rnd() & 0x3F);
    }
    if (e->sub == 1) {
        int32_t gx = e->has_goal ? e->goal_x : p->x, gz = e->has_goal ? e->goal_z : p->z;
        e->dir = (e->dir + turn_delta(e, gx, gz, 16)) & 32767;
        dog_go(e, i, e->dir, e->speed);
        if (d < 2500 && in_cone(e, p->x, p->z, 0x100)) {
            e->sub = 2;
            dog_anim(e, D_SNIFF, 0);
        }
    }
    anim_step(e, NULL);
}

// state 12 (0x801024e0): eats
static void dog_feed(Enemy *e, int i)
{
    int32_t fwd;
    if (!e->sub) {
        e->sub = 1;
        dog_anim(e, D_EAT, rnd() & 0x3F);
    }
    if (e->key == 1 || e->key == 11 || e->key == 33 || e->key == 57) { // EDD flags 0x10000 / 0x20000
        e->dg_drool = 1;
        dog_drips(e, 4, 0);
        if (e->key == 57 && !(rnd() & 3)) {
            e->dg_drool = 1;
            dog_drips(e, 4, (rnd() & 1) + 1);
        }
    }
    anim_step(e, &fwd);
    move_dir(e, i, e->dir, fwd);
}

// state 13 (0x80102744), behind the fence of room 21A: a few turns of standing about, then it runs,
// turning 127 a tick for 10 to 30 ticks and on until it looks at the fence (-x). Seven times in 16
// it leaps at it (state 15), else it runs up to it and stands about again
static void dog_fence(Enemy *e, int i)
{
    static const uint8_t moves[8] = { 0x0B, 0x1A, 0x0B, 0x1A, 0x1A, 0x1A, 0x0B, 0x1A }; // 0x80105330
    int32_t fwd;
    if (!e->sub) { // 0x80102798
        if (!e->sub2) {
            e->sub2 = 1;
            e->aggr = (rnd() & 3) + 1;
            dog_anim(e, moves[rnd() & 7], 0);
        }
        int own = e->anim == types[e->type].set_start[SET_GAIT] + 0x0B ? e->speed : 0;
        int done = anim_step(e, &fwd);
        move_dir(e, i, e->dir, fwd + own);
        if (done && --e->aggr <= 0) {
            e->sub = 1;
            e->sub2 = 0;
        } else if (done) {
            dog_anim(e, moves[rnd() & 7], 0);
        }
        return;
    }
    if (!e->sub2) { // 0x801028fc
        e->sub2 = 1;
        e->speed = 240;
        e->timer = dog_rest[rnd() & 7];
        e->turned = rnd() & 1 ? 127 : -127;
        dog_anim(e, D_RUN, 0);
    }
    if (e->sub2 < 3)
        e->dir = (e->dir + e->turned * 8) & 32767;
    if (e->sub2 == 1 && --e->timer <= 0) {
        e->sub2 = 2;
    } else if (e->sub2 == 2 && e->dir / 8 >= 0x780 && e->dir / 8 <= 0x880) {
        if (0x1B68 >> (rnd() & 15) & 1) {
            dog_enter(e, DOG_REAR);
            e->sub2 = 1;
            return;
        }
        e->sub2 = 3;
        e->turned = 0;
    }
    dog_go(e, i, e->dir, e->speed);
    dog_run_anim(e, e->turned);
    anim_step(e, NULL);
    if (e->sub2 == 3 && e->blocked)
        e->sub = e->sub2 = 0;
}

// State 14 (0x80102ac0): through the hole in the fence, then it hunts. State 15 (0x80102cec): leaps
// at the fence; the room's script shakes it when member 0x17 says so. Both wait for sub2 = 1
// (member 5), which the script sets.
static void dog_at_fence(Enemy *e, int i, const EnemyTarget *p)
{
    int rear = e->state == DOG_REAR;
    switch (e->sub) {
    case 0: // 0x80102b10
        if (!e->sub2) {
            e->airborne = 0;
            e->dg_safe = 1;
            break;
        }
        if (e->sub2 == 1) {
            e->sub2 = 2;
            dog_crouch(e, 320);
        }
        dog_springs(e, i);
        break;
    case 1: { // 0x80102c2c, 0x80102d3c
        e->dg_nobite = 1;
        int r = dog_flies(e, i, p);
        if (r < 0)
            dog_comes_down(e);
        if (rear && e->blocked) {
            e->sub = 3;
            e->sub2 = 0;
            e->turned = 0;
            e->trigger = 1;
            e->speed = -(e->speed >> 1);
            dog_anim(e, D_BOUNCE, 0);
        }
        break;
    }
    case 2: // 0x80102ca0, 0x80102e08
        if (!dog_lands(e, i))
            break;
        e->dg_safe = 0;
        dog_enter(e, rear ? DOG_FENCE : DOG_HUNT);
        e->sub = rear;
        e->cooldown = 0;
        break;
    case 3: // 0x80102e50
        if (dog_bounces(e, i, 0x100, 0x400)) {
            e->dg_safe = 0;
            dog_enter(e, DOG_FENCE);
            e->sub = 1;
        }
        break;
    }
}

// Shot (0x801031d8): thrown back along Leon's facing plus a bit to a side (240 a tick, 10 less
// every tick; half its speed and falling first when hit in the air), lies, gets up
// and growls or hops back. Hit again on the ground it lies down anew and is up at once after that.
static void dog_thrown_start(Enemy *e)
{
    e->state = e->hp < 0 ? ST_DYING : DOG_HURT;
    e->sub = e->airborne ? 1 : 2;
    e->sub2 = 0;
    e->speed = e->airborne ? e->speed >> 1 : 240;
    e->dg_still = 0;
    e->dg_stage = 1;
    dog_anim(e, D_THROWN, 0);
    e->dg_drool = 1;
    dog_drips(e, 0, 0);
}

// parts 2-4 and 7-10 (0x801042d4, table 0x801054a4) are torn off: they burst (bits 0x4a)
static void dog_torn(Enemy *e)
{
    for (int k = 0; k < 16; k++)
        if (0x079C >> k & 1)
            burst_part(e, k, -150, 10, 800, -100, 4096, 0x101040);
    e->hide_bones |= 0x079C;
    e->dg_drool = 18;
    e->dg_torn = 1;
    sound_at(e, SND_TEAR);
}

// near: the weapon's near distance (obj+0x1d2 < 3)
static void dog_shot(Enemy *e, const EnemyTarget *p, int16_t player_dir, int weapon, int near)
{
    int stage = e->dg_stage, fire = weapon == 10 || weapon == 16;
    e->push_dir = (player_dir + dog_throw[rnd() & 7] * 8) & 32767;
    if (e->hp < 0) { // routine 3, by the weapon (0x8010543c)
        int leaping = e->airborne && e->dg_leap;
        dog_thrown_start(e);
        if ((stage & 0x3F) == 2) // it lay already
            e->speed = 0;
        if (weapon == 5 || weapon == 6 || weapon == 17 || (weapon == 9 && near)) { // 0x80104528
            dog_torn(e);
        } else if ((weapon == 7 || weapon == 8) && near && leaping && (rnd() & 5)) { // 0x801041c8
            dog_torn(e); // what is left of it flies on into Leon
            e->speed = 280;
            e->sub = 4;
            if (!p->partner && !p->dead && p->can_grab)
                game_player_hurt(((p->dir - e->dir + 8192) & 32767) < 16384 ? 2 : 1);
        } else {
            sound_at(e, SND_DOG_DIE);
        }
        if (fire && (near || weapon == 16)) // 0x80104608
            e->charred = 1;
        for (int k = 0; fire && k < 6; k++) {
            int32_t x, y, z;
            bone_point(e, rnd() & 15, NULL, &x, &y, &z);
            game_enemy_effect(5, 3, x, y, z, 0x1000 / 64, e->dir / 8);
        }
        return;
    }
    // hits that throw it up (0x80103ec4)
    if ((weapon == 4 || weapon == 15 || weapon == 18) && !e->airborne && !stage) {
        e->airborne = 1;
        e->vspeed = -140;
        e->speed = 240;
    }
    sound_at(e, SND_DOG_HIT);
    if (!stage || e->dg_cage) {
        dog_thrown_start(e);
    } else { // 0x801037e4
        e->dg_stage |= 0x80;
        e->dg_drool = 1;
        dog_drips(e, 0, 0);
        if ((stage & 0x7F) == 1) {
            e->sub = e->airborne ? 1 : 2;
            e->sub2 = 0;
        } else {
            e->sub = 3;
            e->sub2 = 1;
            if (!(stage & 0x40))
                dog_anim(e, D_DOWN, 0);
            e->dg_stage |= 0x40;
            e->dg_still = 1;
        }
    }
    if (fire)
        e->dg_safe = 1;
}

static void dog_thrown(Enemy *e, int i, const EnemyTarget *p, uint32_t d)
{
    int dead = e->state == ST_DYING;
    switch (e->sub) {
    case 1: // falls (0x8010335c)
        dog_go(e, i, e->push_dir, e->speed);
        if (dog_fall(e)) {
            int feet = (0x404 >> (rnd() & 15) & 1) && !(e->dg_stage & 0x80) && !dead && !e->dg_cage;
            sound_at(e, feet ? SND_DOG_LAND : SND_DOG_LAND_HARD);
            e->sub = feet ? 3 : 2;
            e->sub2 = 0;
            e->dg_still = 1;
        }
        if (e->key != 3)
            anim_step(e, NULL);
        break;
    case 2: // slides, lies, gets up (0x8010347c; dead 0x80104094)
        if (!e->dg_still) {
            dog_go(e, i, e->push_dir, e->speed);
            dog_slow_down(e, 10, 0);
        }
        if (!anim_step(e, NULL))
            break;
        if (!e->sub2) {
            e->sub2 = 1;
            e->dg_stage = (e->dg_stage & 0xC0) | 2;
            dog_anim(e, D_DOWN, 0);
        } else if (dead) {
            e->state = ST_DEAD;
        } else if (e->sub2 == 1) {
            e->sub2 = 2;
            dog_anim(e, D_GET_UP, 0);
        } else {
            e->dg_stage = 0;
            e->dg_safe = 0;
            dog_enter(e, e->dg_cage ? DOG_FENCE : in_cone(e, p->x, p->z, 0x200) ? DOG_HOWL : DOG_BACK);
            if (e->dg_cage)
                e->sub = 1;
        }
        break;
    case 3: // on its feet again (0x80103600)
        if (!e->sub2) {
            e->sub2 = 1;
            e->dg_safe = 0;
            dog_anim(e, D_BOUNCE, 15);
        }
        if (anim_step(e, NULL)) {
            e->dg_stage = 0;
            dog_enter(e, DOG_HUNT);
        }
        break;
    case 4: // shot to pieces in its leap (0x80104378)
        if (e->airborne) {
            if (!e->sub2 && d < 1400) {
                e->speed = 0;
                e->sub2 = 1;
            }
            dog_go(e, i, e->dir, e->speed);
            if (dog_fall(e))
                e->sub2 = 0;
            if (e->key != 3)
                anim_step(e, NULL);
        } else {
            dog_go(e, i, e->dir, e->speed);
            if (anim_step(e, NULL)) {
                if (e->sub2)
                    e->state = ST_DEAD;
                e->sub2 = 1;
                e->speed = 0;
                dog_anim(e, D_DOWN, 0);
            }
        }
        break;
    }
    if (e->dg_torn && e->state != ST_DEAD) {
        dog_drips(e, 1, 0);
        dog_drips(e, 1, (rnd() & 1) + 1);
    }
}

// Paws on the floor: the EDD flag 0x40000 of these keyframes plays sound 8
// (em20 entry 0x80100460): walk, run (straight / turning), anim 9, the leap
static const uint8_t dog_steps[][3] = {
    { D_WALK, 5, 39 }, { D_RUN, 1, 15 }, { D_RUN_LEFT, 1, 15 }, { D_RUN_RIGHT, 1, 15 }, { 9, 11, 22 }, { D_JUMP, 2, 2 },
};
#define SND_DOG_STEP 8

static void dog_step_sound(const Enemy *e, int anim, int key)
{
    // and the frames with a sound of their own (flag 0x8000000, FUN_800159c8): its throat scene,
    // eating, about behind the fence
    static const uint8_t voices[][3] = { { 0x17, 45, 5 }, { 0x18, 24, 2 }, { D_EAT, 1, 6 }, { D_EAT, 33, 6 },
        { 0x0B, 6, 0 }, { 0x0B, 35, 0 }, { 0x0B, 48, 0 }, { 0x1A, 15, 12 }, { 0x1A, 28, 0 } };
    int n = anim - types[e->type].set_start[SET_GAIT];
    for (unsigned k = 0; k < sizeof(voices) / sizeof(voices[0]); k++)
        if (voices[k][0] == n && voices[k][1] == key)
            sound_at(e, voices[k][2]);
    for (unsigned k = 0; k < sizeof(dog_steps) / sizeof(dog_steps[0]); k++)
        if (dog_steps[k][0] == n && (key == dog_steps[k][1] || key == dog_steps[k][2])) {
            sound_at(e, SND_DOG_STEP);
            return;
        }
}

// It brings Leon down from the front: both moves go from one point (move 0 of the third set for
// him, 0x17 for it). It stays at his throat for 12 frames, then they fall
static void dog_kill(Enemy *e, int i)
{
    if (e->sub == 0) {
        dog_anim(e, 0x17, 0);
        anchor_set(e);
        e->sub = 1;
        e->timer = 12;
        e->vspeed = 0;
        e->prey = 1;
        credit_kill(e, 12);
    } else if (e->sub == 1) {
        int done = anim_step(e, NULL);
        anchor_follow(e);
        if (done) {
            dog_anim(e, 0x18, 0);
            e->sub = 2;
        } else if (e->key == 98) {
            e->dg_drool = 18;
        }
        e->prey++;
    } else {
        int32_t fwd;
        int done = anim_step(e, &fwd);
        move_dir(e, i, e->dir, fwd);
        if (done && e->sub == 2) {
            dog_anim(e, 0x19, 0);
            e->sub = 3;
        } else if (done && ++e->sub == 5) {
            dog_enter(e, DOG_FEED);
        }
    }
    dog_drips(e, 4, 0);
    if (e->timer) {
        if (!--e->timer)
            dog_feast = 1;
    } else if (e->airborne && dog_fall(e))
        e->vspeed = 0;
    if (e->sub == 1 || e->prey)
        victim_pose(e, 0, e->prey - 1, (e->dir + 16384) & 32767);
}

static void dog_tick(Enemy *e, int i, const EnemyTarget *p, uint32_t d)
{
    int anim = e->anim, key = e->key;
    int32_t x = e->x, z = e->z;
    dog_step_sound(e, anim, key);
    switch (e->state) {
    case DOG_IDLE: dog_idle(e, i, p, d); break;
    case DOG_CIRCLE: dog_circle(e, i, p, d); break;
    case DOG_HUNT: dog_hunt(e, i, p, d); break;
    case DOG_ATTACK: dog_attack(e, i, p); break;
    case DOG_HOWL: dog_howl(e); break;
    case DOG_BACK: dog_hop_back(e, i, p); break;
    case DOG_KILL: dog_kill(e, i); break;
    case DOG_STRAY: dog_stray(e, i, p); break;
    case DOG_LOST: dog_gives_up(e); break;
    case DOG_WATCH: dog_watch(e, i, p, d); break;
    case DOG_FEED: dog_feed(e, i); break;
    case DOG_FENCE: dog_fence(e, i); break;
    case DOG_THROUGH:
    case DOG_REAR: dog_at_fence(e, i, p); break;
    case DOG_HURT:
    case ST_DYING: dog_thrown(e, i, p, d); break;
    default: anim_step(e, NULL); break;
    }
    if (dog_feast && e->state <= DOG_HUNT) // 0x80105108
        dog_enter(e, DOG_WATCH);
    // 16 ticks on the spot and the run turns anyway (obj+0x230)
    e->dg_stuck = e->x != x || e->z != z ? 0 : e->dg_stuck < 255 ? e->dg_stuck + 1 : 255;
}

// ---------------------------------------------------------------- crow
// Crow (type 0x21; overlay of CDEMD0.EMS at 0x8010d000, each state a check - table 0x801118c4 - and
// an action - table 0x80111900; docs/enemy-others.md section 3). They hunt as a flock: one at a time
// (crow_lock) attacks Leon and holds him, and calls the others, who flutter about his head until he
// has shaken it off.
#define TYPE_CROW 0x21
#define CROW_PERCH 0            // sits, wakes when Leon comes near (0x8010d6c0 / 0x8010d7a0)
#define CROW_WAKE 1             // up to 7 ticks (0x8010db9c)
#define CROW_TAKEOFF 2          // (0x8010dc34)
#define CROW_OUT 3              // status 0x40: out through the wall (0x8010dec4)
#define CROW_FLY 4              // flies about (0x8010e0ac / 0x8010e1b0)
#define CROW_CLIMB 5            // (0x8010e2f0 / 0x8010e39c)
#define CROW_SINK 6             // (0x8010e490 / 0x8010e53c)
#define CROW_LAND 7             // (0x8010e630)
#define CROW_SHARP 8            // turns sharply (0x8010e964)
#define CROW_LOOK 9             // on the floor, turns to where it wants to go (0x8010eabc)
#define CROW_WALL 10            // flew into a wall: falls, then up again (0x8010eb80)
#define CROW_STOOP 11           // slowly at him (0x8010ed30 / 0x8010ed98)
#define CROW_BUMP 12            // flew into him, both hurt (0x8010efb0)
#define CROW_DIVE 13            // dives at his head (0x8010f1d0 / 0x8010f244)
#define CROW_ON 14              // at his head, pecks (0x8010f460 / 0x8010f480)
// status 0x4000: routine 4 (0x801104a8, table 0x80111a00) by variant, waiting for the room
// script's member 0x17 (room 109)
#define CROW_HELD 15            // 0 (0x80110520): sits until bit 0, then takes off (state 1)
#define CROW_INTRO 16           // 1 (0x80110608): on bit 1 a fixed flight over the room
#define CROW_BURST 17           // 2 (0x801107c4): unseen until bit 2, then bursts in
#define CROW_LIE 18             // 3 (0x80110958): lies twitching in its blood, shots pass it
#define C_PERCH 0x00
#define C_GLIDE 0x03
#define C_FLAP 0x04
#define C_PECK 0x05
#define C_OUT 0x06
#define C_TAKEOFF 0x07
#define C_LOOK 0x08
#define C_HIT 0x09
#define C_HOP 0x0A
#define C_DOWN 0x0B
#define CROW_PECK 5             // x1.5 (FUN_8003cf38): 7 HP
#define CROW_SHAKE 100          // -1 per tick, -3 more per key pressed (FUN_8001532c)
#define CROW_RADIUS 350         // its body; 100 close to him in the dive (FUN_801116f8)
#define CROW_OVER 250           // it lies this high above the floor
#define SND_CROW_CAW 1
#define SND_CROW_PECK 2
#define SND_CROW_HIT 3
#define SND_CROW_BUMP 4
#define SND_CROW_FLOOR 5
#define SND_CROW_PERCHED 6
// cr_flags (obj+0x22a)
#define CRF_WAKE 0x01           // sitting it takes off when its time is up
#define CRF_CALLED 0x08         // another holds him: there too (with 0x40)
#define CRF_LEAVE 0x10          // he is free: away
#define CRF_LATE 0x80           // they killed him: they circle 120 ticks more

static int is_crow(const Enemy *e) { return types[e->type].type == TYPE_CROW; }
// in the air: Leon passes under it
static int crow_up(const Enemy *e) { return is_crow(e) && e->floor_y - e->y > 2 * CROW_OVER; }

static void crow_anim(Enemy *e, int anim, int key) { set_anim(e, SET_GAIT, anim, key); }

// Leon in its hold (his routine 5: 0x8011170c, 0x80111748): moves 0-2 of its third set, where he
// stands. He fends it off with 0, then 1 over and over until it lets go, then 2.
static void crow_hold_tick(const EnemyTarget *p)
{
    if (!crow_hold.on)
        return;
    const Enemy *e = &enemies[crow_hold.slot];
    if (!present(e) || !is_crow(e)) { // the script took it away
        crow_hold.on = 0;
        game_player_grabbed(0);
        if (game_player_hp() < 0)
            game_player_killed();
        return;
    }
    const EnemyType *t = &types[e->type];
    if (crow_hold.step < 2 && (e->state != CROW_ON || crow_lock != crow_hold.slot)) {
        if (game_player_hp() < 0) {
            crow_hold.on = 0;
            game_player_grabbed(0);
            game_player_killed();
            return;
        }
        crow_hold.step = 2;
        crow_hold.key = 0;
    } else if (++crow_hold.key >= t->model.anims[t->set_start[SET_PLAYER] + crow_hold.step].count) {
        crow_hold.key = 0;
        if (crow_hold.step == 2) {
            crow_hold.on = 0;
            game_player_grabbed(0);
            return;
        }
        crow_hold.step = 1;
    }
    game_player_pose(&t->model, t->set_start[SET_PLAYER] + crow_hold.step, crow_hold.key, p->x, p->z, p->dir);
}

static void crow_hold_start(const Enemy *e, int i, const EnemyTarget *p)
{
    const EnemyType *t = &types[e->type];
    if (t->num_sets <= SET_PLAYER)
        return;
    crow_hold.on = 1;
    crow_hold.step = crow_hold.key = 0;
    crow_hold.slot = (int8_t)i;
    game_player_grabbed(1);
    game_player_pose(&t->model, t->set_start[SET_PLAYER], 0, p->x, p->z, p->dir);
}

// feathers (0x80111644: effect 12 of the room) and blood (0x80111568)
static void crow_feathers(const Enemy *e, int n)
{
    for (; n > 0; n--)
        game_enemy_effect(12, 0, e->x + (int8_t)rnd() * 4, e->y + (int8_t)rnd() * 4, e->z + (int8_t)rnd() * 4,
                          0x800 / 64, rnd() << 4);
}
static void crow_blood(const Enemy *e)
{
    game_enemy_effect(0, 1, e->x + (int8_t)rnd(), e->y + (int8_t)rnd(), e->z + (int8_t)rnd(), 0x2800 / 64, rnd() << 4);
}

static void crow_spawn(Enemy *e)
{
    e->hp = 10;
    e->floor_y = e->y;
    e->cr_wp = -1;
    crow_anim(e, C_PERCH, rnd() % 5);
    dog_enter(e, CROW_PERCH);
    if (e->flags & 0x4000) { // 0x8010d2fc: routine 4, the status bit cleared
        int v = e->flags & 0xF;
        e->flags &= ~0x4000;
        e->cr_flags |= CRF_WAKE;
        dog_enter(e, v == 1 ? CROW_INTRO : v == 2 ? CROW_BURST : v == 3 ? CROW_LIE : CROW_HELD);
        if (v == 2)
            e->hidden = 1;
    }
}

// along dir by dist; the walls that stop it: 1 one across x, 2 one across z
static int crow_go(Enemy *e, int16_t dir, int32_t dist)
{
    int32_t mx = (dist * cosLerp(dir)) >> 12, mz = -((dist * sinLerp(dir)) >> 12);
    int walls = 0;
    if ((e->flags & 0x40) || !game_blocked(e->x, e->z, e->x + mx, e->z, e->floor_y)) // 0x40: obj[0] | 8
        e->x += mx;
    else
        walls |= 1;
    if ((e->flags & 0x40) || !game_blocked(e->x, e->z, e->x, e->z + mz, e->floor_y))
        e->z += mz;
    else
        walls |= 2;
    return walls;
}
// along its facing at its speed, rising / sinking by vspeed (FUN_80014cf0)
static void crow_move(Enemy *e)
{
    e->cr_wall = (uint8_t)crow_go(e, e->dir, e->speed);
    e->y += e->vspeed;
}
static void crow_turn(Enemy *e, int32_t x, int32_t z, int rate)
{
    e->dir = (e->dir + turn_delta(e, x, z, rate)) & 32767;
}
static void crow_gain(Enemy *e, int more)
{
    if (e->speed < 300)
        e->speed += more;
}
// for so many ticks to one of the room's zones instead of Leon (FUN_800471f8)
static void crow_stray(Enemy *e, int ticks)
{
    e->cr_wp_t = (uint8_t)ticks;
    e->cr_wp = (int8_t)crow_zone();
}
// a word to all but the one attacking (0x801114f8)
static void crow_tell(int bits)
{
    for (int k = 0; k < MAX_ENEMIES; k++) {
        Enemy *o = &enemies[k];
        if (!present(o) || !is_crow(o) || k == crow_lock)
            continue;
        o->cr_flags |= bits;
        o->cr_wp_t = 0;
        o->cr_wp = -1;
    }
}

// Against a wall (0x80111060): at full speed head on it falls; after 10 ticks along it, it turns
// away or (1 in 128) lands.
static void crow_at_wall(Enemy *e, int walls)
{
    if (!walls) {
        e->cr_bump = 0;
        return;
    }
    if (!e->cr_bump && e->speed > 230) {
        int a = (e->dir / 8 + ((walls & 1) ? 0x80 : 0x480)) & 0x7FF; // the normal is 0 / 0x800 or 0x400 / 0xc00
        if (a < 0x100)
            dog_enter(e, CROW_WALL);
    }
    if (e->cr_bump > 10)
        dog_enter(e, rnd() & 0x7F ? CROW_SHARP : CROW_LAND);
    if (e->speed > 100)
        e->speed -= 4;
    e->cr_bump++;
}

static int crow_touches(const Enemy *e, const EnemyTarget *p, uint32_t d)
{
    return d < LEON_RADIUS + CROW_RADIUS && e->y > p->y - 3000; // obj+0x0d = 0
}

// Attacks (0x801111bc): called, or the first to have him ahead +-22.5 degrees and in sight, 901 to
// 7199 away. One that touches him at full speed runs into him, or turns away after 10 ticks.
static void crow_attack(Enemy *e, int i, const EnemyTarget *p, uint32_t d)
{
    if (p->dead)
        return;
    if ((e->cr_flags & CRF_CALLED) && e->sees) {
        dog_enter(e, CROW_DIVE);
        e->cooldown = 0;
        e->cr_flags &= ~CRF_CALLED;
    } else if (e->cooldown) {
        e->cooldown--;
    } else if (d >= 901 && d < 7200 && crow_lock < 0 && e->sees && in_cone(e, p->x, p->z, 0x100)) {
        crow_lock = i;
        dog_enter(e, rnd() & 15 ? CROW_DIVE : CROW_STOOP);
    } else if (crow_touches(e, p, d)) {
        if (!e->cr_touch && e->speed > 230 && crow_lock < 0 && p->can_grab && in_cone(e, p->x, p->z, 0x100))
            dog_enter(e, CROW_BUMP);
        if (e->cr_touch > 10) {
            dog_enter(e, CROW_SHARP);
            crow_stray(e, rnd() & 0x7F);
        }
        if (e->speed > 100)
            e->speed -= 4;
        e->cr_touch++;
    } else {
        e->cr_touch = 0;
    }
}
// he is free (0x801113cc): away, no attack for 30 ticks
static void crow_leaves(Enemy *e)
{
    if (!(e->cr_flags & CRF_LEAVE))
        return;
    crow_stray(e, rnd() & 0x9D);
    e->cooldown = 30;
    dog_enter(e, CROW_FLY);
    e->cr_flags &= ~(CRF_LEAVE | CRF_CALLED);
}

// Falls by gravity 20 from where it is, lies stunned up to 15 ticks, gets up. 1 when it is up.
static int crow_tumble(Enemy *e)
{
    switch (e->sub) {
    case 0:
        crow_anim(e, C_HIT, 0);
        e->speed = e->vspeed = 0;
        e->cr_bump = e->cr_touch = 0;
        e->sub = 1;
        // fall through
    case 1:
        if (e->key + 1 < anim_model(e)->anims[e->anim].count)
            e->key++;
        e->vspeed += 20;
        e->y += e->vspeed;
        if (e->y > e->floor_y - CROW_OVER) {
            sound_at(e, SND_CROW_FLOOR);
            e->y = e->floor_y - CROW_OVER;
            crow_anim(e, C_DOWN, 0);
            e->timer = rnd() & 15;
            e->sub = 3;
        }
        return 0;
    case 3:
        if (e->timer-- == 0)
            e->sub = 4;
        return 0;
    default:
        return anim_step(e, NULL);
    }
}

// In the hop its foot (part 11) stays where it is and the body moves (0x80103fac). keep 0:
// only notes where it is now
#define CROW_FOOT 11
static void crow_foot(Enemy *e, int keep)
{
    int32_t x, y, z;
    if (!e->pose_valid)
        return;
    bone_point(e, CROW_FOOT, NULL, &x, &y, &z);
    if (keep) {
        e->x += e->cr_foot[0] - (x - e->x);
        e->z += e->cr_foot[1] - (z - e->z);
        bone_point(e, CROW_FOOT, NULL, &x, &y, &z);
    }
    e->cr_foot[0] = (int16_t)(x - e->x);
    e->cr_foot[1] = (int16_t)(z - e->z);
}

// what it does on its perch (0x8010d7a0): now and then one of its small moves
enum { WAIT = 7, PLAY, BACK, CALL, PEER, PEERED, HOP, HOPPED };
static int crow_hops(const Enemy *e) { return e->state == CROW_PERCH && (e->sub == HOP || e->sub == HOPPED); }
static void crow_idle(Enemy *e)
{
    switch (e->sub) {
    case 0:
        e->timer = rnd() % 100;
        e->sub = WAIT;
        break;
    case 1:
        crow_anim(e, C_PERCH, rnd() % 5);
        e->timer = 5;
        e->sub = CALL;
        break;
    case 2: crow_anim(e, 1, 0); e->sub = PLAY; break;
    case 3: crow_anim(e, 1, 0); e->sub = BACK; break;
    case 4: crow_anim(e, 1, 0); e->sub = PEER; break;
    case 5: crow_anim(e, 2, rnd() % 7); e->sub = PLAY; break;
    case 6: // hops: the move backwards to key 15-19, on from there, then back to its place
        e->cr_home[0] = (int16_t)e->x;
        e->cr_home[1] = (int16_t)e->z;
        crow_foot(e, 0);
        crow_anim(e, C_HOP, 0);
        e->key = anim_model(e)->anims[e->anim].count - 1;
        e->timer = rnd() % 5 + 15;
        e->sub = HOP;
        break;
    case WAIT:
        if (e->timer-- <= 0) {
            int n = rnd() % 7;
            e->sub = n < 6 || !(rnd() & 15) ? n : 0;
        }
        break;
    case CALL:
        if (e->timer-- == 0 && (rnd() & 1))
            sound_at(e, SND_CROW_PERCHED);
        // fall through
    case PLAY:
        if (anim_step(e, NULL))
            e->sub = 0;
        break;
    case HOPPED:
        if (anim_step(e, NULL)) {
            e->sub = 0;
            e->x = e->cr_home[0];
            e->z = e->cr_home[1];
        }
        break;
    case BACK: { // the same move backwards
        int n = anim_model(e)->anims[e->anim].count;
        e->key = e->key ? e->key - 1 : n - 1;
        if (e->key == 0)
            e->sub = 0;
        break;
    }
    case PEER: // the head away, stays so, and back
        if (anim_step(e, NULL)) {
            e->timer = rnd() % 100;
            e->sub = PEERED;
        }
        break;
    case PEERED:
        if (e->timer-- <= 0)
            e->sub = 3;
        break;
    case HOP: {
        int n = anim_model(e)->anims[e->anim].count;
        e->key = e->key ? e->key - 1 : n - 1;
        if (n - 1 - e->key >= e->timer)
            e->sub = HOPPED;
        break;
    }
    }
}

// lands (0x8010e630)
static void crow_land(Enemy *e, const EnemyTarget *p)
{
    int32_t low = e->floor_y - CROW_OVER;
    switch (e->sub) {
    case 0: // down 120 a tick to 300 above it
        crow_anim(e, C_GLIDE, 0);
        e->speed = 50;
        e->vspeed = 120;
        e->cr_bump = 0;
        e->timer = 0;
        e->sub = 1;
        // fall through
    case 1:
        if (e->timer-- <= 0) {
            if (rnd() & 1)
                sound_at(e, SND_CROW_CAW);
            e->timer = 15;
        }
        crow_move(e);
        if (e->y - low > -300)
            e->sub = 2;
        anim_step(e, NULL);
        return;
    case 2: // 15 ticks at 15, 5 more, then down
    case 3:
        if (e->sub == 2) {
            crow_anim(e, C_HOP, 0);
            e->speed = 50;
            e->vspeed = 15;
        }
        if (rnd() & 1)
            sound_at(e, SND_CROW_CAW);
        e->timer = e->sub == 2 ? 15 : 5;
        e->sub2 = e->sub + 1;
        e->sub = 5;
        break;
    case 4:
        e->speed = 10;
        e->vspeed = 0;
        e->timer = 255;
        e->y = low;
        e->sub = 5;
        break;
    case 5:
        break;
    default: // looks round to where it wants to go
        crow_turn(e, e->cr_gx, e->cr_gz, 0x60);
        crow_move(e);
        e->y = low;
        if (anim_step(e, NULL)) {
            if (p->dead && !e->cr_late) {
                dog_enter(e, CROW_PERCH);
            } else {
                e->timer2 = rnd() << 1;
                dog_enter(e, CROW_TAKEOFF);
            }
        }
        return;
    }
    if (--e->timer == 0)
        e->sub = e->sub2;
    crow_move(e);
    if (e->y > low)
        e->y = low;
    if (anim_step(e, NULL)) {
        e->speed = 10;
        e->sub = 6;
        crow_anim(e, C_LOOK, 0);
    }
}

// at his head (0x8010f480). The one attacking holds him and pecks each time it comes down, the
// others only flutter about him.
static void crow_on(Enemy *e, int i, const EnemyTarget *p)
{
    int lead = crow_lock == i, away = 0;
    if (e->sub == 0) {
        if (p->dead || (lead && !p->can_grab)) {
            away = 1;
        } else {
            e->speed = e->vspeed = 0;
            if (lead) {
                crow_tell(CRF_CALLED);
                crow_hold_start(e, i, p);
            }
            e->y = e->cr_y;
            crow_turn(e, p->x, p->z, 0x800);
            crow_anim(e, C_PECK, 0);
            e->turned = CROW_SHAKE;
            e->speed = 300;
            e->sub = 1;
        }
    }
    if (e->sub == 1 && !away) {
        if (lead) {
            game_enemy_effect(0, 1, e->x, e->y + 500, e->z, 0x1000 / 64, e->dir / 8);
            if (!(rnd() & 3))
                crow_feathers(e, 1);
            sound_at(e, SND_CROW_PECK);
            // only a Leon who is at 0 HP already dies of it (obj+0x218, 0x80102480)
            int r = p->hp > 0 ? game_player_damage_spare(CROW_PECK) : game_player_damage(CROW_PECK);
            if (r == 2)
                crow_tell(CRF_LATE);
            away = r != 0;
        } else if (!(rnd() & 7)) {
            crow_feathers(e, 1);
        }
        e->timer = 4;
        e->sub = 2;
    }
    if (!away) {
        anim_step(e, NULL);
        e->turned -= 1 + (p->pressed ? 3 : 0);
        away = e->turned < 0;
    }
    if (away) { // to one of the zones, and the others too
        crow_stray(e, rnd() & 0x7F);
        dog_enter(e, CROW_FLY);
        if (lead)
            crow_tell(CRF_LEAVE);
        return;
    }
    switch (e->sub) {
    case 2: // then up, slowing, for 3-10 ticks
        if (e->timer-- == 0) {
            e->cr_v = 150;
            e->timer = e->timer2 = (rnd() & 7) + 2;
            e->sub = 3;
        }
        break;
    case 3:
        e->y -= e->cr_v;
        e->cr_v -= 15;
        if (e->timer-- == 0)
            e->sub = 4;
        break;
    case 4: // and down again as long
        e->cr_v += 15;
        e->y += e->cr_v;
        if (e->timer2-- == 0) {
            crow_anim(e, C_PECK, 0);
            e->sub = 1;
        }
        break;
    }
}

// lies in its blood (0x80110958, routine 7's 0x80110958 / 0x80110e7c): the pool grows 60 ticks; if
// it twitches, ever rarer. 1 when it lies still.
static int crow_lie(Enemy *e, int i, int twitches)
{
    if (e->cr_lie == 0) { // obj+0x1d3 = 0x80 (enemy_hit skips it)
        crow_anim(e, C_DOWN, 0);
        e->timer = twitches ? (rnd() & 31) + 25 : 11; // obj+0x219, and obj+0x158 the same
        e->cr_count = (uint8_t)e->timer;
        // FUN_80016984(shadow, 0xbfbf10): the blood colour, 400 x 400, growing 10 a
        // tick on both sides for 60 of its waiting ticks
        shadows[i].rgb[0] = 0x10;
        shadows[i].rgb[1] = 0xbf;
        shadows[i].rgb[2] = 0xbf;
        shadows[i].w = shadows[i].h = 400;
        shadows[i].pool = 0;
        e->cr_pool = 60;
        e->cr_lie = 1;
    }
    if (!twitches) {
        if (e->timer) {
            e->timer--;
            anim_step(e, NULL);
        }
        if (!e->cr_pool)
            return 1;
        e->cr_pool--;
        shadows[i].w += 10;
        shadows[i].h += 10;
        return 0;
    }
    if (e->cr_lie == 1) { // waits, then twitches: from key 11 for 6 ticks once the pauses
                          // reach 91, else from key 0 for 12 or key 11 for 7
        if (e->timer-- == 0) {
            int from_start = e->cr_count < 91 && (rnd() & 1);
            crow_anim(e, C_DOWN, from_start ? 0 : 11);
            e->timer = from_start ? 12 : e->cr_count < 91 ? 7 : 6;
            e->cr_lie = 2;
        }
        if (e->cr_pool) {
            e->cr_pool--;
            shadows[i].w += 10;
            shadows[i].h += 10;
        }
    } else if (e->cr_lie == 2) { // the twitch: at half speed once the pauses reach 91
        if (e->cr_count < 91 || !(++e->cr_odd & 1)) {
            if (e->key == 0 && (rnd() & 1) && e->cr_count < 90)
                sound_at(e, SND_CROW_HIT);
            anim_step(e, NULL);
            e->timer--;
        }
        if (e->timer <= 0) { // the next pause 10-25 longer; from 151 on it lies still
            e->cr_count += 10 + (rnd() & 15);
            e->timer = e->cr_count;
            e->cr_lie = e->cr_count < 151 ? 1 : 3;
        }
    }
    return e->cr_lie == 3;
}

// Dies (routine 3, table 0x801119b4 by weapon)
enum { CROW_DROPS, CROW_BURSTS, CROW_PINNED, CROW_BLOWN };
static void crow_dies(Enemy *e, int i)
{
    int32_t low = e->floor_y - CROW_OVER;
    switch (e->sub) {
    case 0: // in the air
        if (e->key + 1 < anim_model(e)->anims[e->anim].count)
            e->key++;
        if (e->cr_death == CROW_DROPS) { // tumbling, feathers behind it (0x8010f900)
            if (e->timer-- == 0)
                crow_feathers(e, 2);
            e->vspeed += 20;
            e->y += e->vspeed;
            crow_go(e, e->push_dir, e->speed);
            if (abs(e->tilt) < 0x800 * 8)
                e->tilt += e->cr_v * 8;
        } else {
            int walls = crow_go(e, e->push_dir, e->speed);
            e->y += e->vspeed;
            e->vspeed += 20;
            if (walls && e->y <= low) {
                if (e->cr_death == CROW_PINNED) { // the bolt nails it to the wall (0x8010ff80)
                    int up = (rnd() & 1) * 0x800 + 0x400;
                    e->tilt = (walls & 1) ? (int16_t)(up * 8) : 0;
                    e->roll = (int16_t)((walls & 1) ? (rnd() << 4) * 8 : up * 8);
                    e->dir = (walls & 1) ? 0 : (int16_t)((rnd() << 4) * 8);
                    crow_anim(e, C_FLAP, 3);
                    e->timer = e->cr_count = (rnd() & 31) + 25;
                    shadows[i].w = shadows[i].h = 0;
                    e->sub = 4;
                } else { // off the wall and down (0x80110248)
                    sound_at(e, SND_CROW_HIT);
                    crow_blood(e);
                    e->push_dir = (e->push_dir + 0x800 * 8) & 32767;
                    e->speed = 20;
                    e->vspeed = 0;
                    e->sub = 3;
                }
                return;
            }
        }
        if (e->y > low) {
            e->y = low;
            e->tilt = 0;
            e->vspeed = 0;
            if (e->cr_death != CROW_PINNED)
                sound_at(e, SND_CROW_FLOOR);
            e->timer = e->cr_death == CROW_DROPS ? 11 : e->cr_death == CROW_PINNED ? 8 : 16;
            if (e->cr_death == CROW_DROPS)
                crow_anim(e, C_DOWN, 0);
            e->sub = 1;
        }
        break;
    case 1: // on the floor: the first flutter, or slides on
        if (e->cr_death == CROW_DROPS) {
            anim_step(e, NULL);
        } else {
            crow_go(e, e->push_dir, e->speed);
            e->speed >>= 1;
        }
        if (e->timer-- == 0)
            e->sub = 2;
        break;
    case 2:
        if (crow_lie(e, i, e->cr_death != CROW_BLOWN))
            e->state = ST_DEAD;
        break;
    case 3:
        e->y += e->vspeed;
        e->vspeed += 20;
        crow_go(e, e->push_dir, e->speed);
        if (e->y > low) {
            sound_at(e, SND_CROW_FLOOR);
            e->y = low;
            e->sub = 2;
        }
        break;
    case 4: // on the wall (0x80110c10) it flaps, ever rarer, ...
        if (e->timer-- == 0) {
            crow_anim(e, C_FLAP, 0);
            e->timer = e->cr_count < 121 ? (rnd() & 7) * 5 + 5 : (rnd() & 1) * 5 + 10;
            e->sub = 5;
        }
        break;
    case 5:
        if (e->cr_count <= 100 || !(++e->cr_odd & 1)) {
            anim_step(e, NULL);
            if (e->cr_count < 100)
                anim_step(e, NULL);
            e->timer--;
        }
        if (e->timer <= 0) {
            e->cr_count += 10 + (rnd() & 15);
            e->timer = e->cr_count;
            e->sub = e->cr_count < 151 ? 4 : 6;
        }
        break;
    case 6: // ... then comes off and drops
        e->y += e->vspeed;
        e->vspeed += 20;
        if (e->y > low) {
            sound_at(e, SND_CROW_FLOOR);
            crow_anim(e, C_DOWN, 0);
            e->y = low;
            e->roll = e->tilt = 0;
            shadows[i].w = shadows[i].h = 400;
            e->timer = 11;
            e->sub = 7;
        }
        break;
    default:
        anim_step(e, NULL);
        if (e->timer-- == 0)
            e->state = ST_DEAD;
        break;
    }
}

// what it decides (table 0x801118c4)
static void crow_checks(Enemy *e, int i, const EnemyTarget *p, uint32_t d, int walls)
{
    int calm = p->dead && !e->cr_late;
    switch (e->state) {
    case CROW_PERCH:
        if (calm && d < 1800)
            break;
        if (d <= 1800 || ((p->noise & NOISE_RUN) && d < 5401) || (p->noise & NOISE_SHOT) ||
            ((e->cr_flags & CRF_WAKE) && e->timer2-- == 0))
            dog_enter(e, CROW_WAKE);
        break;
    case CROW_FLY:
        if (d > 7200)
            dog_enter(e, rnd() & 1 ? CROW_LAND : CROW_SHARP);
        if (!(rnd() & 15)) {
            e->timer2 = rnd() & 63;
            dog_enter(e, e->y <= p->y - 3600 ? CROW_SINK : CROW_CLIMB);
        }
        goto flies;
    case CROW_CLIMB:
    case CROW_SINK:
        if (e->state == CROW_CLIMB ? e->y < p->y - 4800 : e->y > p->y - 1800)
            dog_enter(e, CROW_FLY);
        if (e->timer2-- <= 0)
            dog_enter(e, CROW_FLY);
    flies:
        crow_at_wall(e, walls);
        if (calm) {
            if (d < 1800)
                dog_enter(e, CROW_LAND);
        } else {
            crow_attack(e, i, p, d);
            crow_leaves(e);
        }
        break;
    case CROW_STOOP:
    case CROW_DIVE:
        if (!in_cone(e, p->x, p->z, e->state == CROW_DIVE ? 0xC0 : 0x60) || !e->sees)
            dog_enter(e, CROW_FLY);
        crow_leaves(e);
        break;
    case CROW_SHARP:
    case CROW_BUMP:
    case CROW_ON:
        crow_leaves(e);
        break;
    }
}

// what it does (table 0x80111900)
static void crow_acts(Enemy *e, int i, const EnemyTarget *p, uint32_t d)
{
    switch (e->state) {
    case CROW_PERCH: crow_idle(e); break;
    case CROW_WAKE:
        if (e->sub == 0) {
            e->timer = rnd() & 7;
            e->sub = 1;
        }
        if (e->timer-- <= 0)
            dog_enter(e, (e->flags & 0x40) ? CROW_OUT : CROW_TAKEOFF);
        break;
    case CROW_TAKEOFF:
        if (e->sub == 0) {
            int k = rnd() & 7;
            if (rnd() & 1)
                sound_at(e, SND_CROW_CAW);
            if (!(rnd() & 7))
                crow_feathers(e, 1);
            crow_anim(e, C_TAKEOFF, k);
            e->cr_bump = 0;
            e->speed = (rnd() & 0x1F) + 100;
            e->vspeed = -10;
            e->timer = 9 - k;
            e->sub = 1;
            e->cr_flags |= CRF_WAKE;
        }
        if (--e->timer <= 0) { // climbs in steps (0x8010dc34 cases 1-4)
            static const int16_t climb[4][2] = { { -80, 6 }, { -60, 4 }, { -100, 9 }, { -80, 255 } };
            int s = e->sub - 1 < 4 ? e->sub - 1 : 3;
            e->vspeed = climb[s][0];
            e->timer = climb[s][1];
            if (e->sub == 2 && (rnd() & 1))
                sound_at(e, SND_CROW_CAW);
            if (e->sub == 4 && !(rnd() & 7))
                crow_feathers(e, 1);
            if (e->sub < 5)
                e->sub++;
        }
        // half the ticks to him, half to the point his place minus its own (the PS1's slip)
        if (rnd() & 1)
            crow_turn(e, p->x - e->x, p->z - e->z, 0x20);
        else
            crow_turn(e, p->x, p->z, 0x20);
        crow_move(e);
        crow_gain(e, 1);
        if (anim_step(e, NULL))
            dog_enter(e, CROW_FLY);
        break;
    case CROW_OUT: // 13 ticks straight on, then a body like the others, sinking and turning to him
        if (e->sub == 0) {
            if (rnd() & 1)
                sound_at(e, SND_CROW_CAW);
            crow_anim(e, C_OUT, rnd() & 7);
            e->cr_bump = 0;
            e->speed = (rnd() & 7) + 60;
            e->vspeed = 0;
            e->timer = 12;
            e->cr_flags |= CRF_WAKE;
            e->sub = 1;
        } else if (e->sub == 2) {
            e->flags &= ~0x40;
            e->speed = (rnd() & 7) + 80;
            e->vspeed = 80;
            e->sub = 3;
        }
        crow_turn(e, p->x, p->z, e->sub == 3 ? 0x20 : 0);
        crow_move(e);
        crow_gain(e, 1);
        if (e->sub == 1 && e->timer-- == 0)
            e->sub = 2;
        if (anim_step(e, NULL)) {
            e->flags &= ~0x40;
            dog_enter(e, CROW_FLY);
        }
        break;
    case CROW_FLY:
        if (e->sub == 0) { // glides or flaps for 0..31 ticks
            int flap = !(rnd() & 1);
            crow_anim(e, flap ? C_FLAP : C_GLIDE, 0);
            if (flap && !(rnd() & 7))
                crow_feathers(e, 1);
            e->aggr = flap ? 3 : 2; // speed gain
            e->timer = rnd() & 0x1F;
            e->vspeed = 0;
            e->sub = 1;
        }
        crow_turn(e, e->cr_gx, e->cr_gz, 0x20);
        crow_move(e);
        crow_gain(e, e->aggr);
        anim_step(e, NULL);
        if (e->timer-- == 0)
            e->sub = 0;
        break;
    case CROW_CLIMB:
    case CROW_SINK:
        if (e->sub == 0) {
            crow_anim(e, e->state == CROW_CLIMB ? C_FLAP : C_GLIDE, 0);
            e->vspeed = e->state == CROW_CLIMB ? -40 : 40;
            e->sub = 1;
        }
        crow_turn(e, e->cr_gx, e->cr_gz, 0x20);
        crow_move(e);
        crow_gain(e, e->state == CROW_CLIMB ? 2 : 1);
        anim_step(e, NULL);
        break;
    case CROW_LAND: crow_land(e, p); break;
    case CROW_SHARP:
        if (e->sub == 0) {
            if (!(rnd() & 7))
                crow_feathers(e, 1);
            crow_anim(e, C_FLAP, 0);
            e->timer = rnd() & 0x3F;
            e->cr_bump = 0;
            e->vspeed = 0;
            e->sub = 1;
        }
        crow_turn(e, e->cr_gx, e->cr_gz, 0x60);
        crow_move(e);
        anim_step(e, NULL);
        if (in_cone(e, e->cr_gx, e->cr_gz, 0x60) || e->timer-- == 0)
            dog_enter(e, CROW_FLY);
        break;
    case CROW_LOOK:
        if (e->sub == 0) {
            crow_anim(e, C_LOOK, 0);
            e->sub = 1;
        }
        crow_turn(e, e->cr_gx, e->cr_gz, 0x60);
        if (anim_step(e, NULL)) {
            e->timer2 = rnd() & 15;
            dog_enter(e, CROW_PERCH);
        }
        break;
    case CROW_WALL:
        if (e->sub == 0)
            sound_at(e, SND_CROW_HIT);
        if (crow_tumble(e))
            dog_enter(e, CROW_LOOK);
        break;
    case CROW_BUMP: // no damage, he staggers (his routine 2, sub 0 / 1)
        if (e->sub == 0) {
            game_player_hurt(((p->dir - e->dir + 8192) & 32767) < 16384 ? 3 : 0);
            sound_at(e, SND_CROW_BUMP);
        }
        if (crow_tumble(e)) {
            int ahead = in_cone(e, e->cr_gx, e->cr_gz, 0x400);
            e->timer2 = rnd() & 15;
            dog_enter(e, ahead ? CROW_LOOK : CROW_PERCH);
        }
        break;
    case CROW_STOOP:
        if (e->sub == 0) {
            crow_anim(e, C_FLAP, 0);
            e->cr_y = p->y - 2700;
            e->vspeed = 0;
            sound_at(e, SND_CROW_CAW);
            e->sub = 1;
        }
        crow_turn(e, p->x, p->z, 0x60);
        crow_gain(e, 5);
        anim_step(e, NULL);
        if (abs(e->cr_y - e->y) >= 40)
            e->y += e->cr_y > e->y ? 40 : -40;
        if (!crow_touches(e, p, d)) {
            crow_move(e);
        } else if (abs(e->cr_y - e->y) < 360) {
            if (e->speed < 231 || !p->can_grab) {
                crow_stray(e, rnd() & 0x7F);
                dog_enter(e, CROW_SHARP);
            } else {
                dog_enter(e, CROW_BUMP);
            }
        }
        break;
    case CROW_DIVE: { // to the height of his head, 60 a tick; those called are quicker
        int lead = crow_lock == i;
        if (e->sub == 0) {
            crow_anim(e, C_FLAP, 0);
            e->cr_y = p->y - 2880;
            e->speed = e->vspeed = 0;
            sound_at(e, SND_CROW_CAW);
            e->sub = 1;
        }
        crow_turn(e, p->x, p->z, lead ? 0x60 : 0x180);
        crow_gain(e, lead ? 4 : 12);
        anim_step(e, NULL);
        if (abs(e->cr_y - e->y) > 60)
            e->y += e->cr_y > e->y ? 60 : -60;
        if (d >= 650)
            crow_move(e);
        else if (abs(e->cr_y - e->y) < 100)
            dog_enter(e, CROW_ON);
        break;
    }
    case CROW_ON: crow_on(e, i, p); break;
    }
}

static void crow_tick(Enemy *e, int i, const EnemyTarget *p, uint32_t d)
{
    e->floor_y = p->y; // it lands on Leon's floor
    if (crow_lock >= 0 && !(present(&enemies[crow_lock]) && is_crow(&enemies[crow_lock])))
        crow_lock = -1;
    switch (e->state) {
    case CROW_HELD: // sits until the script sets bit 0 of member 0x17, or Leon shoots once it
                    // listens (member 5 raised by 109's function 14; 0x801105b4)
        anim_step(e, NULL);
        if ((e->trigger & 1) || (e->sub2 && (p->noise & NOISE_SHOT))) {
            e->trigger = 0;
            dog_enter(e, CROW_WAKE);
        }
        return;
    case CROW_INTRO: // on bit 1: flaps up (300 a tick, rising 20) at (-12500, -12852) for 3 ticks,
                     // then at (-3919, -12288) for 60, turning 0x60; then flies about (4)
        if (e->sub == 0) {
            anim_step(e, NULL);
            if (e->trigger & 2) {
                e->trigger = 0;
                crow_anim(e, C_FLAP, 0);
                e->speed = 300;
                e->vspeed = -20;
                e->timer = 3;
                e->sub = 1;
                sound_at(e, 1);
            }
            return;
        }
        turn_toward(e, e->sub == 1 ? -12500 : -3919, e->sub == 1 ? -12852 : -12288, 0x60);
        crow_move(e);
        anim_step(e, NULL);
        if (--e->timer < 0) {
            if (e->sub == 1) {
                sound_at(e, 1);
                e->timer = 60;
                e->sub = 2;
            } else {
                dog_enter(e, CROW_FLY);
            }
        }
        return;
    case CROW_BURST: // unseen until bit 2, then flies straight in at 300 slowing 10 a tick for 6
                     // ticks (through the wall: obj[0] bit 8), then flies about (4)
        if (e->sub == 0) {
            if (e->trigger & 4) {
                e->trigger = 0;
                e->hidden = 0;
                crow_anim(e, C_FLAP, 0);
                e->speed = 300;
                e->vspeed = 0;
                e->timer = 6;
                e->sub = 1;
            }
            return;
        }
        e->x += (e->speed * cosLerp(e->dir)) >> 12;
        e->z -= (e->speed * sinLerp(e->dir)) >> 12;
        e->speed -= 10;
        anim_step(e, NULL);
        if (--e->timer < 0)
            dog_enter(e, CROW_FLY);
        return;
    case CROW_LIE:
        crow_lie(e, i, 1);
        return;
    case ST_DYING:
        crow_dies(e, i);
        return;
    case ST_DEAD:
        return;
    }
    // now and then up to 127 ticks to another zone (0x8010d4e4), not when called
    if (!e->cr_wp_t && !(rnd() & 31))
        crow_stray(e, rnd() & 0x7F);
    int strays;
    if (p->dead) {
        strays = e->cr_late && e->cr_wp_t;
        if (e->cr_late)
            e->cr_late--;
    } else {
        strays = e->cr_wp_t && !(e->cr_flags & CRF_CALLED);
    }
    crow_goal(e, p, strays ? e->cr_wp : -1);
    if (strays && --e->cr_wp_t == 0)
        e->cr_wp = -1;
    int walls = e->cr_wall;
    e->cr_wall = 0;
    crow_checks(e, i, p, d, walls);
    crow_acts(e, i, p, d);
    // 0x8011147c
    if (crow_lock == i && (e->state < CROW_STOOP || e->state > CROW_ON))
        crow_lock = -1;
    if (e->cr_flags & CRF_LATE) {
        e->cr_flags &= ~CRF_LATE;
        e->cr_late = 120;
    }
    // smaller the higher it is (0x8010d26c)
    int over = e->floor_y - e->y;
    shadows[i].w = shadows[i].h = over > CROW_OVER ? 0x57E40 / ((over + 1550) / 2) : 400;
}

// Hit, always dead (0x8010f888: 10 HP, every weapon does 15 or more)
static void crow_shot(Enemy *e, int i, int16_t dir, int weapon)
{
    static const uint8_t deaths[19] = {
        [5] = CROW_BURSTS, [6] = CROW_BURSTS, [7] = CROW_BLOWN, [8] = CROW_BLOWN, [9] = CROW_BURSTS,
        [10] = CROW_BURSTS, [11] = CROW_BURSTS, [12] = CROW_PINNED, [17] = CROW_BURSTS,
    };
    if (crow_lock == i)
        crow_lock = -1;
    dog_enter(e, ST_DYING);
    e->hp = -1; // whatever the weapon did (0x8010f888)
    e->cr_death = weapon >= 0 && weapon < 19 ? deaths[weapon] : CROW_DROPS;
    e->push_dir = dir;
    e->cr_lie = 0;
    e->cr_odd = 0;
    if (e->cr_death == CROW_BURSTS) { // its parts burst or come off (0x8010fc6c)
        static const uint16_t groups[5] = { 0x0006, 0x0038, 0x01C0, 0x0800, 0x1000 };
        uint16_t off = 0;
        for (int k = 0, r = rnd(); k < 5; k++)
            if (!(r >> k & 1))
                off |= groups[k];
        if (off)
            drop_parts(e, off, (int16_t)((dir + rnd() * 4 * 8) & 32767), (rnd() & 0x7F) + 100, 0, 20)->goes = 1;
        e->hide_bones |= 0x1FFF;
        for (int k = 0; k < 3; k++)
            crow_blood(e);
        crow_feathers(e, (rnd() & 3) | 8);
        shadows[i].w = shadows[i].h = 0;
        e->state = ST_DEAD;
        return;
    }
    sound_at(e, SND_CROW_HIT);
    crow_anim(e, C_HIT, 0);
    crow_blood(e);
    if (e->cr_death == CROW_DROPS) {
        crow_feathers(e, (rnd() & 1) | 2);
        e->speed = 100;
        e->vspeed = 0;
        e->cr_v = rnd() & 1 ? 200 : -200;
        e->timer = 3;
    } else if (e->cr_death == CROW_PINNED) {
        crow_feathers(e, (rnd() & 3) + 3);
        e->speed = 200; // half the bolt's; its speed itself is a guess
    } else {
        crow_feathers(e, (rnd() & 3) + 5);
        e->dir = dir;
        e->speed = 600;
    }
}

// ---------------------------------------------------------------- licker
// Licker (types 0x22 and the tougher 0x24; overlay of CDEMD0.EMS at
// 0x80100000, states in table 0x80107488; docs/enemy-others.md). It is blind
// and goes by sound (FUN_80100db0: any step within 3000, running or a shot
// within 9000). Attacks: the claw (state 9), the tongue (state 10) and the
// jump (state 11). Only one licker claws at a time (0x8010752c).
// Spawn status bits 8..11 put it on a wall or the ceiling (see surfaces):
// variant 1 crawls along the walls (state 7), variant 2 hangs from the
// ceiling until it hears him (state 11), variant 3 until the room script's
// signal (state 23).
#define TYPE_LICKER 0x22
#define TYPE_LICKER2 0x24
#define LICK_IDLE 0             // listens (state 0, 0x801017c8)
#define LICK_TURN 2             // turns to the sound (0x801019a4)
#define LICK_DECIDE 1           // picks the next by distance, direction and his health (state 15, 0x80104808)
#define LICK_HEAR 3             // raises its head and listens (state 14, 0x8010281c)
#define LICK_REST 4             // lies down again (0x80101c08)
#define LICK_BACK 5             // crawls away from him backwards (state 6, 0x80101efc)
#define LICK_CRAWL 6            // crawls at him (state 19, 0x8010291c)
#define LICK_RUN 7              // rushes at him (state 20, 0x80102a2c)
#define LICK_PROWL 8            // goes to where it heard him (state 12, 0x8010263c)
#define LICK_CLAW 9             // (state 8, 0x801020bc)
#define LICK_TONGUE 10          // (state 9, 0x801023c4)
#define LICK_JUMP 11            // (state 10, 0x80103cec)
#define LICK_HURT 12            // flinches, pushed back (0x8010574c)
#define LICK_WALL 13            // crawls along the walls (state 7, 0x801039a4)
#define LICK_DOWN 14            // climbs down the wall and steps off (state 13, 0x801044b0)
#define LICK_HANG 17            // on the ceiling until it drops (states 11 / 16 / 17 / 23)
#define LICK_FALL 18            // shot off a wall or the ceiling (hit routine 2, 0x801059a8)
#define LICK_CLIMB 19           // up a wall to the ceiling, then over to him (states 1 / 21)
#define LICK_CLAW_DAMAGE 25     // x1.5: 37 HP
#define LICK_TONGUE_DAMAGE 15   // x1.5: 22 HP
#define SND_LICK_CLAW 5
#define SND_LICK_HIT 7
#define SND_LICK_JUMP 8
#define SND_LICK_JUMP_HIT 10

enum { LA_CRAWL, LA_TURN, LA_IDLE, LA_LISTEN, LA_CROUCH, LA_CLAW, LA_TONGUE, LA_HIT, LA_DIE, LA_DEAD,
       LA_JUMP, LA_AIR, LA_LAND, LA_PROWL, LA_REST, LA_RUN, LA_COUNT };
// animations of type 0x22 and 0x24 (the second lacks some of the first's)
static const uint8_t lick_anims[2][LA_COUNT] = {
    { 1, 2, 3, 4, 6, 7, 21, 22, 28, 11, 31, 32, 33, 0, 5, 30 },
    { 1, 2, 3, 4, 6, 7, 15, 16, 20, 11, 23, 24, 25, 0, 5, 22 },
};
// health (0x80107124)
// HP (0x22: 0x80107124, easy 0x80107144; 0x24: 0x80105860, easy 0x80105840)
static const uint8_t lick_hp[2][2][16] = {
    { { 97, 111, 91, 85, 120, 125, 109, 111, 111, 109, 91, 111, 125, 120, 97, 111 },
      { 75, 75, 80, 80, 85, 79, 72, 100, 90, 85, 92, 107, 99, 111, 100, 110 } },
    { { 90, 90, 95, 95, 100, 94, 87, 115, 105, 100, 107, 122, 114, 126, 115, 125 },
      { 140, 100, 106, 126, 135, 112, 124, 126, 126, 124, 106, 126, 112, 135, 140, 100 } },
};
// the claw's reach by keyframe 17..24 (0x80107382, read one ahead of the key)
static const uint16_t claw_reach[8] = { 3500, 4600, 4500, 4200, 3500, 3000, 2500, 2000 };

static int is_licker(const Enemy *e) { int t = types[e->type].type; return t == TYPE_LICKER || t == TYPE_LICKER2; }
static int lick_kind(const Enemy *e) { return types[e->type].type == TYPE_LICKER2; }
static void lick_anim(Enemy *e, int which, int key) { set_anim(e, SET_GAIT, lick_anims[lick_kind(e)][which], key); }

static void licker_spawn(Enemy *e)
{
    e->hp = lick_hp[lick_kind(e)][easy()][rnd() & 15];
    // later in the story (flag 4:0xa4) they are weaker: 0x22 -10 / easy -20,
    // 0x24 -30 / easy -40 (0x80103278, 0x801030c4)
    static const uint8_t later[2][2] = { { 10, 20 }, { 30, 40 } };
    if (flag_get(4, 0xa4))
        e->hp -= later[lick_kind(e)][easy()];
    e->floor_y = e->y;
    static const uint8_t surfaces[6] = { SURF_FLOOR, SURF_WALL + 0, SURF_WALL + 2, SURF_WALL + 3, SURF_WALL + 1, SURF_CEILING };
    int at = (e->flags >> 8) & 0xF;
    e->surface = at < 6 ? surfaces[at] : SURF_FLOOR;
    lick_anim(e, LA_IDLE, rnd() & 0x3F);
    if (e->flags & EF_SCRIPTED)
        dog_enter(e, LICK_SCRIPT);
    else if (on_wall(e) && !lick_kind(e))
        dog_enter(e, LICK_WALL);
    else
        dog_enter(e, e->surface ? LICK_HANG : LICK_IDLE); // type 0x24 has no wall animations: it drops
}

// Status 0x4000 (start state from 0x801073bc by variant & 3): the licker is
// part of a scene and does nothing until the room script sets member 0x17.
// Variant 2 (room 201: the one passing the window outside on its wall,
// 0x80105114) then crawls along by its animation 0 and stops at the next
// signal; it never comes in. Variant 0 (16, 0x80104d14: on the ceiling) and 1
// (17, 0x80104f74: somewhere above) drop (licker_hang), 3 (22, 0x80105290)
// comes out and hunts.
static void licker_script(Enemy *e)
{
    int crawler = (e->flags & 3) == 2;
    if (e->sub == 0) {
        if (crawler && e->anim != types[e->type].set_start[SET_GAIT])
            set_anim(e, SET_GAIT, 0, 0);
        anim_step(e, NULL);
        if (!e->trigger)
            return;
        e->trigger = 0;
        if (crawler) {
            e->sub = 1;
        } else {
            e->flags &= ~EF_SCRIPTED;
            if (e->surface == SURF_CEILING || (e->flags & 3) == 1) {
                dog_enter(e, LICK_HANG);
                e->trigger = 1; // drops at once
            } else {
                dog_enter(e, LICK_IDLE);
            }
        }
        return;
    }
    if (e->sub == 1) { // outside: no walls to stop it
        surface_step(e, 0);
        if (e->trigger) {
            e->trigger = 0;
            e->sub = 2; // stays where it stopped
        }
    }
}

// touching him (obj+0x0d)
static int licker_touches(const Enemy *e, const EnemyTarget *p)
{
    static const int16_t body[2][2] = { { 672, 592 }, { -96, 384 } }; // as in bodies()
    for (int k = 0; k < 2; k++) {
        int64_t dx = e->x + ((body[k][0] * cosLerp(e->dir)) >> 12) - p->x;
        int64_t dz = e->z - ((body[k][0] * sinLerp(e->dir)) >> 12) - p->z;
        int32_t both = body[k][1] + LEON_RADIUS + 20;
        if (dx * dx + dz * dz < (int64_t)both * both)
            return 1;
    }
    return 0;
}

// heard him? (FUN_80100db0) Lying it hears any noise within 3000, running and shots everywhere.
// With its head up (FUN_80100f00, state 14) any move within 3000 and any noise within 5000.
static int licker_hears(const Enemy *e, const EnemyTarget *p, uint32_t d)
{
    if (p->dead)
        return 0;
    if (e->lk_sure || licker_touches(e, p))
        return 1;
    if (d < (e->state == LICK_HEAR ? 5000 : 3000))
        return (p->noise & (NOISE_WALK | NOISE_RUN | NOISE_SHOT)) != 0;
    return (p->noise & (NOISE_RUN | NOISE_SHOT)) != 0;
}

// After a hit (FUN_801055cc): one he looks at goes for him, else it moves off or decides.
static void licker_after_hit(Enemy *e, const EnemyTarget *p, uint32_t d)
{
    int half = (d < 2500 ? 0x140 : 0x1E0) * 8;
    int faced = ((angle_to(e, p->x, p->z) + 16384 - p->dir + half) & 32767) < 2 * half; // by Leon
    if (faced)
        dog_enter(e, d < 2500 ? LICK_CRAWL : LICK_RUN);
    else
        dog_enter(e, d >= 2500 || (rnd() & 1) ? LICK_PROWL : LICK_DECIDE);
    if (faced && d < 2500)
        e->lk_sure = 1;
}

// What next (state 15: 0x80104808, type 0x24 0x80110ca0): near it backs off or strikes with the
// tongue, in the middle the claw, farther off the leap - rarer when he is under 100 HP.
static int licker_decide(Enemy *e, const EnemyTarget *p, uint32_t d)
{
    int other = lick_kind(e), strong = p->hp >= 100, ready = !e->cooldown;
    if (p->dead)
        return LICK_HEAR;
    if (!other && (e->flags & 0x10) && e->hp < 50 && !(rnd() & 3))
        return LICK_CLIMB;
    int ahead = in_cone(e, p->x, p->z, 0x100) ? 0 : in_cone(e, p->x, p->z, 0x200) ? 1
              : in_cone(e, p->x, p->z, 0x600) ? 2 : 3;
    if (d < 2500) {
        if (ready && !(rnd() & (other && ahead == 0 ? 1 : 3)))
            return LICK_TONGUE;
        return ready && ahead >= 2 ? LICK_TURN : LICK_BACK;
    }
    if (d < 4500) {
        if (ahead >= 2)
            return LICK_TURN;
        if (ahead == 1)
            return ready ? LICK_CLAW : rnd() & 1 ? LICK_BACK : LICK_CRAWL;
        if (!ready)
            return LICK_CRAWL;
        if (other)
            return LICK_CLAW;
        if ((rnd() & 7) <= (strong ? 2 : 1))
            return LICK_JUMP;
        return strong && (rnd() & 2) ? LICK_CRAWL : LICK_CLAW;
    }
    if (d < 6500) {
        if (ahead >= 2)
            return other ? LICK_BACK : LICK_RUN;
        if (ahead == 1) {
            if (!(rnd() & 3))
                return LICK_TURN;
            return other && (rnd() & 1) && p->hp <= 100 ? LICK_JUMP : LICK_CRAWL;
        }
        if (e->lk_sure)
            return LICK_CRAWL;
        if (other)
            return !(rnd() & 2) ? LICK_CRAWL : (rnd() & 7) > 5 ? LICK_CLAW : LICK_JUMP;
        return (rnd() & 7) <= (strong ? 4 : 1) ? LICK_JUMP : LICK_CRAWL;
    }
    if (d >= 10000 && e->lk_heard == 2)
        return LICK_PROWL;
    e->lk_heard = 2;
    if (ahead == 3)
        return LICK_PROWL;
    return (rnd() & 7) <= (strong || other ? 4 : 1) ? LICK_JUMP : LICK_RUN;
}

// On the ceiling (state 11 0x80104250, variant 2: until it hears him; 23
// 0x80102bec, variant 3, and the scene's 16 0x80104d14: until the room
// script's signal, member 0x17). It lets go with 0x12 and falls at +72 a
// tick more each tick (obj+0x146); when 0x12 is over it turns upright 0xa8c
// lower (it hung from its feet), facing the quarter it looked toward
// (+0x100, & 0xc00), and falls on with 0x13, which it plays to the end on the
// floor. The scene's variant 1 (17, 0x80104f74) is not on the ceiling: it
// falls with 0x13 at once and hisses (sound 2) when it lands. Type 0x24 has
// neither animation (its own overlay is not looked at): it turns over at once
// and falls with its jump's.
#define LICK_LET_GO_ANIM 0x12
#define LICK_FALL_ANIM 0x13
#define LICK_GRAVITY 72
#define LICK_HANG_DROP 0xA8C
#define SND_LICK_LAND 2

// upright on the floor's side of where it clung, facing the nearest quarter
static void licker_upright(Enemy *e, int32_t lower)
{
    int32_t f[3];
    surface_vec(e, 2200, 0, 0, f);
    e->dir = (((angle_re2(f[0], f[2]) + 0x100) & 0xC00) * 8) & 32767;
    e->y += lower;
    surface_leave(e);
}

static void licker_hang(Enemy *e, const EnemyTarget *p, uint32_t d)
{
    int own = !lick_kind(e);
    e->floor_y = p->y;
    switch (e->sub) {
    case 0: // up there
        anim_step(e, NULL);
        if (!e->trigger && ((e->flags & 3) == 3 || !licker_hears(e, p, d)))
            break;
        e->trigger = 0;
        e->vspeed = 0;
        if (e->surface == SURF_FLOOR) { // the scene's 17: falls as it is
            e->timer2 = 1; // hisses when it lands
            if (own)
                set_anim(e, SET_GAIT, LICK_FALL_ANIM, 0);
            e->sub = 2;
        } else if (own) {
            set_anim(e, SET_GAIT, LICK_LET_GO_ANIM, 0);
            e->sub = 1;
        } else {
            licker_upright(e, LICK_HANG_DROP);
            lick_anim(e, LA_AIR, 0);
            e->sub = 2;
        }
        break;
    case 1: // lets go (0x12)
        e->vspeed += LICK_GRAVITY;
        e->y += e->vspeed;
        if (anim_step(e, NULL)) {
            licker_upright(e, LICK_HANG_DROP);
            set_anim(e, SET_GAIT, LICK_FALL_ANIM, 0);
            e->sub = 2;
        }
        break;
    case 2: // falls (0x13) until the next step would reach the floor
        e->vspeed += LICK_GRAVITY;
        e->y += e->vspeed;
        if (own || e->key + 1 < types[e->type].model.anims[e->anim].count)
            anim_step(e, NULL);
        if (e->y + e->vspeed + LICK_GRAVITY >= e->floor_y) {
            if (e->timer2)
                sound_at(e, SND_LICK_LAND);
            if (!own)
                lick_anim(e, LA_LAND, 0);
            e->sub = 3;
        }
        break;
    case 3: // on the floor: the animation to its end
        e->y = e->floor_y;
        e->vspeed = 0;
        if (anim_step(e, NULL)) {
            lick_anim(e, LA_IDLE, 3);
            dog_enter(e, LICK_IDLE);
        }
        break;
    }
}

// On a wall (state 7, 0x801039a4): crawls along it (animation 1) while the
// wall goes on 2200 ahead (wall_ahead); into a corner it crawls onto the wall
// across with 0x11, round an edge onto the box's next side with 0x10; a box
// it cannot crawl on, or a sound of him, and it climbs down (state 13).
#define LICK_EDGE_ANIM 0x10     // root (2200, 1648, 0)
#define LICK_CORNER_ANIM 0x11   // root (2200, -1693, 0)
#define LICK_EDGE_ON 0x670
#define LICK_CORNER_ON 0x69D
static void licker_wall(Enemy *e, const EnemyTarget *p, uint32_t d)
{
    e->floor_y = p->y;
    switch (e->sub) {
    case 0:
        lick_anim(e, LA_CRAWL, e->key);
        e->sub = 1;
        // fall through
    case 1: {
        uint32_t r = wall_ahead(e);
        if (licker_hears(e, p, d) || (r & WA_STOP) || ((r & WA_EDGE) && !e->wall_box)) {
            dog_enter(e, LICK_DOWN);
        } else if (r & WA_ON) {
            surface_step(e, 0);
        } else if (r & WA_EDGE) {
            set_anim(e, SET_GAIT, LICK_EDGE_ANIM, 0);
            e->sub = 3;
        } else {
            set_anim(e, SET_GAIT, LICK_CORNER_ANIM, 0);
            e->timer = (int16_t)r; // the side across (obj+0x218)
            e->sub = 2;
        }
        break;
    }
    case 2: // into the corner: on along the side across
        if (anim_step(e, NULL)) {
            wall_turn(e, 2 * e->heading - wall_side(e) - e->timer, LICK_CORNER_ON);
            e->sub = 0;
        }
        break;
    case 3: // round the edge: the box's side it was heading toward
        if (anim_step(e, NULL)) {
            wall_turn(e, e->heading - wall_side(e), LICK_EDGE_ON);
            e->sub = 0;
        }
        break;
    }
}

// Up to the ceiling (state 1, 0x801035c4; state 15 picks it a quarter of
// the time for status bit 0x10 under 50 HP): anim 6, then the nearest box it
// may climb (flag 0x200, its level), at its middle; there (a climbable box
// 2200 ahead, FUN_8010029c) up round the corner with 0x11 (root 2200, -1693)
// onto that side, up the wall to the ceiling (the PS1 asks the room for its
// height; here 5400 above the floor, where 204's / 20E's ceiling lickers
// hang), 0x11 again onto it; over 179 ticks on the way it gives up. Then
// (state 21, 0x801051c8) it crawls along the ceiling to Leon (turn 0x40)
// until within 2500 or after 255 ticks, and waits there to drop (state 11).
#define LICK_CLIMB_ANIM 0x11
static int licker_step(Enemy *e, int i);
#define LICK_CEILING_UP 5400
static void licker_climb(Enemy *e, int i, const EnemyTarget *p, uint32_t d)
{
    int n;
    const RoomBox *boxes = game_room_boxes(&n);
    switch (e->sub) {
    case 0:
        set_anim(e, SET_GAIT, 6, 0);
        e->sub = 1;
        break;
    case 1: { // the nearest climbable box (FUN_8004d79c(0xf, 0x200, -1), FUN_8004c8b8)
        if (!anim_step(e, NULL))
            break;
        uint32_t bit = level_bit(e->y);
        int best = -1;
        int32_t best_d = INT32_MAX;
        for (int b = 0; b < n; b++) {
            if (!(boxes[b].flag & BOX_CLIMB) || !(boxes[b].floors & bit))
                continue;
            int side = box_side(&boxes[b], e->x, e->z);
            int32_t dd = abs((side & 1 ? e->z : e->x) - box_face(&boxes[b], side));
            if (dd < best_d) {
                best_d = dd;
                best = b;
            }
        }
        if (best < 0) {
            dog_enter(e, LICK_IDLE);
            break;
        }
        e->wall_box = best + 1;
        e->goal_x = (int16_t)(boxes[best].x + boxes[best].w / 2);
        e->goal_z = (int16_t)(boxes[best].z + boxes[best].d / 2);
        e->timer = 0;
        lick_anim(e, LA_CRAWL, 0);
        e->sub = 2;
        break;
    }
    case 2: { // to it; a climbable box 2200 ahead: up round the corner
        const RoomBox *b = e->wall_box > 0 && e->wall_box <= n ? &boxes[e->wall_box - 1] : NULL;
        if (!b || ++e->timer > 179) {
            e->wall_box = 0;
            dog_enter(e, LICK_IDLE);
            break;
        }
        turn_toward(e, e->goal_x, e->goal_z, 0x40);
        licker_step(e, i);
        int32_t ax = e->x + ((2200 * cosLerp(e->dir)) >> 12), az = e->z - ((2200 * sinLerp(e->dir)) >> 12);
        if (box_near(b, ax, az, 10, level_bit(e->y), BOX_CLIMB)) {
            e->timer2 = (int16_t)box_side(b, e->x, e->z);
            set_anim(e, SET_GAIT, LICK_CLIMB_ANIM, 0);
            e->sub = 3;
        }
        break;
    }
    case 3: // round the corner onto the side, heading up (FUN_801003ec / FUN_8010066c)
        if (!anim_step(e, NULL))
            break;
        {
            static const int16_t up[4] = { 16384, 24576, 0, 8192 }; // the facing whose forward is -y
            const RoomBox *b = &boxes[e->wall_box - 1];
            int side = e->timer2 & 3;
            if (side & 1)
                e->z = box_face(b, side);
            else
                e->x = box_face(b, side);
            e->surface = SURF_WALL + side;
            e->lk_climbed = 1;
            e->dir = up[side];
            e->y = e->floor_y - 1693;
            lick_anim(e, LA_CRAWL, 0);
            e->sub = 4;
        }
        break;
    case 4: // up the wall
        surface_step(e, 0);
        if (e->y <= e->floor_y - LICK_CEILING_UP + 1693) {
            set_anim(e, SET_GAIT, LICK_CLIMB_ANIM, 0);
            e->sub = 5;
        }
        break;
    case 5: // onto the ceiling, heading into the room (upside down, Rz 180, the model's
            // forward goes along 180 degrees - dir: the facing for a heading A is 180 - A)
        if (!anim_step(e, NULL))
            break;
        e->dir = ((0x800 - wall_side(e) * 0x400) * 8) & 32767;
        e->surface = SURF_CEILING;
        e->y = e->floor_y - LICK_CEILING_UP;
        e->wall_box = 0;
        e->timer = 0;
        lick_anim(e, LA_CRAWL, 0);
        e->sub = 6;
        break;
    default: { // state 21: along the ceiling to him, turning 0x40
        int want = (16384 - angle_to(e, p->x, p->z)) & 32767;
        int diff = ((want - e->dir + 16384) & 32767) - 16384;
        e->dir = (e->dir + (diff > 0x200 ? 0x200 : diff < -0x200 ? -0x200 : diff)) & 32767;
        surface_step(e, 0);
        if (d < 2500 || ++e->timer > 255)
            dog_enter(e, LICK_HANG);
        break;
    }
    }
}

// Down the wall (state 13, 0x801044b0): from higher than 0x903 above the
// floor it crawls down with 0x1b (1338 along the wall a go); then it steps
// off with 0x0c or 0x1a (they lean opposite ways), easing to 0x64f above the
// floor over 22 ticks, and stands 0x64f out from the wall on the floor,
// upright. The PS1 turns the crawl's motion by 0x800 (and takes 0x1a) when
// the wall's side and its heading make the plain one go up; here: whichever
// goes down.
#define LICK_STEP_OFF_ANIM 0x0C
#define LICK_STEP_OFF2_ANIM 0x1A
#define LICK_CLIMB_DOWN_ANIM 0x1B
#define LICK_STEP_HIGH 0x903
#define LICK_STEP_AT 0x64F
static void licker_down(Enemy *e, const EnemyTarget *p, uint32_t d)
{
    e->floor_y = p->y;
    switch (e->sub) {
    case 0: {
        int32_t way[3];
        surface_vec(e, 0, 0, -1000, way);
        e->down_turned = way[1] < 0;
        if (e->y < e->floor_y - LICK_STEP_HIGH) {
            set_anim(e, SET_GAIT, LICK_CLIMB_DOWN_ANIM, 0);
            e->sub = 3;
            break;
        }
        if (e->y > e->floor_y - 0x631 || e->y < e->floor_y - 0x66D) {
            e->timer2 = e->floor_y - (e->y + LICK_STEP_AT);
            e->vspeed = e->timer2 / 22;
        } else {
            e->timer2 = 0;
            e->vspeed = 0;
            e->y = e->floor_y - LICK_STEP_AT;
        }
        set_anim(e, SET_GAIT, e->down_turned ? LICK_STEP_OFF2_ANIM : LICK_STEP_OFF_ANIM, 0);
        e->sub = 1;
        break;
    }
    case 1: // steps off
        if ((uint16_t)(e->timer2 + 20) > 40) {
            e->timer2 -= e->vspeed;
            e->y += e->vspeed;
        }
        if (anim_step(e, NULL)) {
            int a = wall_side(e) * 8192; // out from the wall (0x801001a4)
            e->x += (1615 * cosLerp(a)) >> 12;
            e->z -= (1615 * sinLerp(a)) >> 12;
            e->y = e->floor_y;
            e->vspeed = 0;
            surface_leave(e);
            lick_anim(e, LA_IDLE, 0);
            e->timer = 0;
            e->sub = 2;
        }
        break;
    case 2: // a moment, then after him (state 14)
        anim_step(e, NULL);
        if (++e->timer >= 4)
            dog_enter(e, LICK_HEAR);
        break;
    case 3:
        if (surface_step(e, e->down_turned))
            e->sub = 0;
        break;
    }
}

// Shot on a wall or the ceiling (hit routine 2, 0x801059a8): it falls at +48
// a tick more each tick from the hit on, first still clinging and going on
// through the 4 keys of 0x17 / 0x18 (type 0x24: 0x11 / 0x12) and, till it lies on the floor, 150 a
// tick out from its wall (obj+0x144 / 0x148; from a ceiling toward +x); then upright 0x4f5
// lower, facing away from where it crawled (quarter * 0x400 - 0x800), flat (0x19) to the
// floor; dead, or up with 0x16. One that climbed up itself (0x80106114) stays put for the 6
// keys of 0x22, is set 600 out from its wall and drops straight down.
#define LICK_KNOCK_ANIM 0x17    // + 1 where the wall's side is not before the heading's
#define LICK2_KNOCK_ANIM 0x11
#define LICK_KNOCK2_ANIM 0x22
#define LICK_FLOP_ANIM 0x19
#define LICK_GET_UP_ANIM 0x16
#define LICK_FALL_GRAVITY 48
#define LICK_SHOT_DROP 0x4F5
static void licker_fall(Enemy *e, const EnemyTarget *p, uint32_t d)
{
    int own = !lick_kind(e);
    e->floor_y = p->y;
    if (e->lk_climbed && e->sub == 1)
        ; // holds on
    else if (e->y + e->vspeed + LICK_GRAVITY < e->floor_y) {
        e->vspeed += LICK_FALL_GRAVITY;
        e->y += e->vspeed;
        if (e->lk_push)
            step_to(e, (int)(e - enemies), e->lk_push == 1 ? 150 : e->lk_push == 3 ? -150 : 0,
                    e->lk_push == 2 ? -150 : e->lk_push == 4 ? 150 : 0, e->y);
    } else {
        e->y = e->floor_y;
    }
    switch (e->sub) {
    case 1: // still clinging
        if (anim_step(e, NULL) || e->y >= e->floor_y) {
            e->dir = ((e->heading * 0x400 - 0x800) * 8) & 32767;
            e->y = e->y + LICK_SHOT_DROP < e->floor_y ? e->y + LICK_SHOT_DROP : e->floor_y;
            if (e->lk_climbed && on_wall(e)) {
                int32_t out[3];
                surface_vec(e, 0, -600, 0, out);
                e->x += out[0];
                e->z += out[2];
            }
            surface_leave(e);
            if (own)
                set_anim(e, SET_GAIT, LICK_FLOP_ANIM, 0);
            else
                lick_anim(e, LA_LAND, 0);
            e->sub = 2;
        }
        break;
    case 2: // flat to the floor
        if (e->y < e->floor_y) {
            if (e->key + 1 < types[e->type].model.anims[e->anim].count)
                anim_step(e, NULL);
            break;
        }
        e->vspeed = 0;
        // up there no wall stopped it that stands down here (605): out of it, as if it came from afar
        game_push_out(&e->x, &e->z, 1 << 24, 1 << 24, 500, e->floor_y);
        e->sub = 3;
        break;
    case 3:
        if (!anim_step(e, NULL))
            break;
        if (e->hp < 0) {
            sound_at(e, SND_LICK_JUMP);
            lick_anim(e, LA_DIE, 0);
            e->state = ST_DYING;
            e->sub = 0;
        } else if (own) {
            set_anim(e, SET_GAIT, LICK_GET_UP_ANIM, 0);
            e->sub = 4;
        } else {
            e->sub = 5;
        }
        break;
    case 4:
        if (anim_step(e, NULL))
            e->sub = 5;
        break;
    case 5:
        if (e->hp < 0) { // shot again while it got up
            sound_at(e, SND_LICK_JUMP);
            lick_anim(e, LA_DIE, 0);
            e->state = ST_DYING;
            e->sub = 0;
            break;
        }
        licker_after_hit(e, p, d);
        break;
    }
}

// 2 = it kills him. The claw and the tongue only make him wince (routine 2 sub 0 / 1), the leap
// throws him forward or back (sub 2 / 3).
static int licker_hits(Enemy *e, const EnemyTarget *p, int damage, int leap)
{
    game_blood(0, p->x, p->y - 1500, p->z, e->dir, 25, p->y);
    int r = game_player_damage(damage);
    if (r == 2) {
        game_player_killed();
    } else {
        int behind = ((p->dir - e->dir + 8192) & 32767) < 16384;
        game_player_hurt(leap ? (behind ? 2 : 1) : (behind ? 3 : 0));
    }
    e->cooldown = 40; // obj+0x22e: no claw for a while
    e->timer2 = 1;    // this attack has hit
    return r;
}

// root motion of the crawl / attack animations
static int licker_step(Enemy *e, int i) // 0: something in its way
{
    int32_t fwd;
    anim_step(e, &fwd);
    return move_dir(e, i, e->dir, fwd);
}
static void licker_step_back(Enemy *e, int i) // the same backwards
{
    const Model *m = &types[e->type].model;
    const ModelAnim *a = &m->anims[e->anim];
    int prev = e->key;
    e->key = e->key ? e->key - 1 : a->count - 1;
    if (prev)
        move_dir(e, i, e->dir, frame_speed(m, a, e->key) - frame_speed(m, a, prev));
}
// a wall 1800 ahead (FUN_8010162c)
static int licker_wall_ahead(const Enemy *e)
{
    return game_blocked(e->x, e->z, e->x + ((1800 * cosLerp(e->dir)) >> 12),
                        e->z - ((1800 * sinLerp(e->dir)) >> 12), e->floor_y);
}
// The claw and the leap start with its body raised, the tongue with it low: when it is not, the
// move 6 between the two first (backwards it rises). 1 when it is.
static int licker_poses(Enemy *e, int low)
{
    int n = types[e->type].model.anims[types[e->type].set_start[SET_GAIT] + lick_anims[lick_kind(e)][LA_CROUCH]].count;
    if (e->lk_low == low)
        return 1;
    if (e->sub2 == 0) {
        lick_anim(e, LA_CROUCH, low ? 0 : n - 1);
        e->sub2 = 1;
        return 0;
    }
    e->key = low ? e->key + 1 : e->key - 1;
    if (e->key != (low ? n - 1 : 0))
        return 0;
    e->lk_low = (uint8_t)low;
    return 1;
}

static void licker_tick(Enemy *e, int i, const EnemyTarget *p, uint32_t d)
{
    switch (e->state) {
    case LICK_SCRIPT: licker_script(e); return;
    case LICK_HANG: licker_hang(e, p, d); return;
    case LICK_WALL: licker_wall(e, p, d); return;
    case LICK_DOWN: licker_down(e, p, d); return;
    case LICK_CLIMB: licker_climb(e, i, p, d); return;
    case LICK_FALL: licker_fall(e, p, d); return;
    }
    if (e->cooldown)
        e->cooldown--;
    if (claw_lock >= 0 && (!present(&enemies[claw_lock]) || enemies[claw_lock].state != LICK_CLAW))
        claw_lock = -1;
    if (e->state == LICK_DECIDE) {
        dog_enter(e, licker_decide(e, p, d));
        e->lk_sure = 0;
        if (e->state == LICK_CLIMB)
            return;
    }
    int last = e->key + 1 >= types[e->type].model.anims[e->anim].count;
    switch (e->state) {
    case LICK_IDLE: // lies and listens, then crawls about, along the walls
        if (licker_hears(e, p, d)) {
            e->lk_heard = 1;
            dog_enter(e, LICK_HEAR);
            break;
        }
        if (e->sub == 0) {
            lick_anim(e, LA_IDLE, 0);
            e->lk_low = 1;
            e->sub = 1;
        }
        if (e->sub == 1) {
            if (anim_step(e, NULL)) {
                lick_anim(e, LA_CRAWL, 0);
                e->sub = 2;
            }
            break;
        }
        if (licker_wall_ahead(e))
            e->dir = (e->dir + 12 * 8) & 32767;
        licker_step(e, i);
        if (last && !(rnd() & 3))
            e->sub = 0;
        break;
    case LICK_HEAR:
        if (e->sub == 0) {
            lick_anim(e, LA_LISTEN, 0);
            e->lk_low = 0;
            e->sub = 1;
            e->timer = 0;
        }
        if (anim_step(e, NULL) && ++e->sub == 3) { // twice, then down again
            dog_enter(e, LICK_REST);
            break;
        }
        if (++e->timer > 10 && licker_hears(e, p, d)) {
            e->lk_heard = e->lk_sure ? 1 : 2;
            dog_enter(e, LICK_DECIDE);
        }
        break;
    case LICK_REST:
        if (e->sub == 0) {
            lick_anim(e, LA_REST, 0);
            e->lk_low = 1;
            e->sub = 1;
        }
        if (anim_step(e, NULL))
            dog_enter(e, LICK_IDLE);
        break;
    case LICK_TURN: { // to him, 0x60 a tick, a quarter of the move's way, then 5 ticks
        int32_t fwd;
        if (e->sub == 0) {
            lick_anim(e, LA_TURN, 0);
            e->lk_low = 0;
            e->sub = 1;
            e->timer = 0;
        }
        if (e->sub == 1) {
            e->dir = (e->dir + turn_delta(e, p->x, p->z, 0x60)) & 32767;
            int done = anim_step(e, &fwd);
            move_dir(e, i, e->dir, fwd / 4);
            if (done) {
                lick_anim(e, LA_LISTEN, 0);
                e->sub = 2;
            }
        } else {
            anim_step(e, NULL);
            if (++e->timer >= 5)
                dog_enter(e, LICK_DECIDE);
        }
        break;
    }
    case LICK_BACK: { // the crawl backwards from its last key to key 46
        if (e->sub == 0) {
            lick_anim(e, LA_CRAWL, 0);
            e->lk_low = 1;
            e->sub = 1;
        }
        if (!e->cooldown && d < 2000) {
            dog_enter(e, in_cone(e, p->x, p->z, 0x300) ? LICK_TONGUE : LICK_TURN);
            break;
        }
        licker_step_back(e, i);
        if (d > 4000 && !lick_kind(e)) {
            int strong = p->hp >= 100;
            if ((rnd() & 7) <= (strong ? 2 : 1))
                dog_enter(e, LICK_JUMP);
            else
                dog_enter(e, !strong || (rnd() & 2) ? LICK_RUN : LICK_CLAW);
        }
        if (e->key == 46)
            dog_enter(e, LICK_DECIDE);
        break;
    }
    case LICK_CRAWL: {
        if (e->sub == 0) {
            lick_anim(e, LA_CRAWL, 0);
            e->lk_low = 1;
            e->sub = 1;
        }
        e->dir = (e->dir + turn_delta(e, e->has_goal ? e->goal_x : p->x, e->has_goal ? e->goal_z : p->z,
                                       0x10)) & 32767;
        licker_step(e, i);
        if (d > 4000)
            dog_enter(e, LICK_RUN);
        else if (!e->cooldown && d < 2000)
            dog_enter(e, LICK_TONGUE);
        else if (e->key + 1 >= types[e->type].model.anims[e->anim].count)
            dog_enter(e, LICK_DECIDE);
        break;
    }
    case LICK_RUN: // half the ticks straight at him, half by the way through the zones
        if (e->sub == 0) {
            lick_anim(e, LA_RUN, 0);
            e->lk_low = 1;
            e->sub = 1;
            e->timer = e->misses = 0;
        }
        if (e->misses > 5)
            e->timer++;
        if (e->misses > 20) { // stuck: round what is in its way
            if (licker_wall_ahead(e))
                e->dir = (e->dir + 0x32 * 8) & 32767;
        } else {
            int way = e->has_goal && (e->misses > 5 || !(rnd() & 2));
            e->dir = (e->dir + turn_delta(e, way ? e->goal_x : p->x, way ? e->goal_z : p->z, 0x32)) & 32767;
        }
        e->misses = licker_step(e, i) ? 0 : e->misses + 1;
        if (++e->timer > 179)
            dog_enter(e, LICK_IDLE);
        else if (d < 2200)
            dog_enter(e, LICK_DECIDE);
        break;
    case LICK_PROWL: // stands up, walks to him
        e->dir = (e->dir + turn_delta(e, e->has_goal ? e->goal_x : p->x, e->has_goal ? e->goal_z : p->z,
                                       0x40)) & 32767;
        if (e->sub == 0) {
            lick_anim(e, LA_CROUCH, 5);
            e->lk_low = 1;
            e->sub = 1;
        }
        if (e->sub == 1) {
            if (anim_step(e, NULL)) {
                lick_anim(e, LA_PROWL, 0);
                e->sub = 2;
            }
            break;
        }
        licker_step(e, i);
        if (d < 2500) {
            dog_enter(e, LICK_DECIDE);
        } else if (last && d > 8000) { // lost him
            e->lk_heard = 1;
            dog_enter(e, LICK_IDLE);
        }
        break;
    case LICK_CLAW: // keys 17..24 reach the table's distance, +-22.5 degrees
        if (e->sub == 0) {
            e->dir = (e->dir + turn_delta(e, p->x, p->z, 0x10)) & 32767;
            if (!licker_poses(e, 0))
                break;
            if (claw_lock >= 0) {
                dog_enter(e, LICK_DECIDE);
                break;
            }
            claw_lock = i;
            lick_anim(e, LA_CLAW, 0);
            e->sub = 1;
            e->timer2 = 0;
            last = 0;
        }
        e->dir = (e->dir + turn_delta(e, p->x, p->z, 8)) & 32767;
        licker_step(e, i);
        if (e->key == 17)
            sound_at(e, SND_LICK_CLAW);
        if (!e->timer2 && e->key >= 17 && e->key <= 24 && p->can_grab && in_cone(e, p->x, p->z, 0x100) &&
            d < claw_reach[e->key - 17])
            licker_hits(e, p, LICK_CLAW_DAMAGE, 0);
        if (last) {
            claw_lock = -1;
            dog_enter(e, LICK_DECIDE);
        }
        break;
    case LICK_TONGUE: // keys 1..5: within 2800, +-30 degrees
        if (e->sub == 0) {
            if (!licker_poses(e, 1))
                break;
            lick_anim(e, LA_TONGUE, 0);
            e->sub = 1;
            e->timer2 = 0;
            last = 0;
        }
        e->dir = (e->dir + turn_delta(e, p->x, p->z, 8)) & 32767;
        licker_step(e, i);
        if (!e->timer2 && e->key >= 1 && e->key <= 5 && p->can_grab && d < 2800 && in_cone(e, p->x, p->z, 0x154))
            licker_hits(e, p, LICK_TONGUE_DAMAGE, 0);
        if (last)
            dog_enter(e, LICK_DECIDE);
        break;
    case LICK_JUMP:
        switch (e->sub) {
        case 0: // stands up first
            e->timer2 = 0;
            if (licker_poses(e, 0)) {
                sound_at(e, SND_LICK_JUMP);
                lick_anim(e, LA_JUMP, 0);
                e->sub = 2;
            }
            break;
        case 2: // takes off, turning 6 a tick
            e->dir = (e->dir + turn_delta(e, p->x, p->z, 6)) & 32767;
            if (anim_step(e, NULL)) {
                lick_anim(e, LA_AIR, 0);
                e->speed = 550;
                e->vspeed = -245;
                e->sub = 3;
            }
            break;
        case 3: // in the air: 550 forward (-8 a tick), 245 up (+35 a tick)
            e->dir = (e->dir + turn_delta(e, p->x, p->z, 0x20)) & 32767;
            move_dir(e, i, e->dir, e->speed);
            e->speed = e->speed > 8 ? e->speed - 8 : 0;
            e->y += e->vspeed;
            e->vspeed += 35;
            if (e->key + 1 < types[e->type].model.anims[e->anim].count)
                e->key++;
            // he has to be from 199 to its one side to 711 to the other (0x80103efc)
            if (!e->timer2 && e->key >= 11 && e->key <= 14 && d < 2200 && p->can_grab &&
                ((angle_to(e, p->x, p->z) - e->dir + 199 * 8) & 32767) < 911 * 8) {
                // 80, or 100 if he has more than 110; survives with at least 40
                int damage = p->hp > 110 ? 100 : 80;
                sound_at(e, SND_LICK_JUMP_HIT);
                if (licker_hits(e, p, damage, 1) == 2)
                    credit_kill(e, 0); // the leap, not the claw or the tongue (0x80103f9c)
                else
                    game_player_hp_least(40); // 0x80103f84: also when he was only just spared
            }
            if (e->vspeed > 0 && e->y >= e->floor_y) {
                e->y = e->floor_y;
                lick_anim(e, LA_LAND, 0);
                e->sub = 4;
            }
            break;
        case 4: // slides on, 60 slower a tick
            move_dir(e, i, e->dir, e->speed);
            e->speed = e->speed > 60 ? e->speed - 60 : 0;
            if (anim_step(e, NULL))
                dog_enter(e, LICK_DECIDE);
            break;
        }
        break;
    case LICK_HURT: // pushed along the shot, 6 slower a tick
        move_dir(e, i, e->push_dir, e->speed);
        e->speed = e->speed > 6 ? e->speed - 6 : 0;
        if (e->y < e->floor_y) {
            e->y += 60;
            if (e->y > e->floor_y)
                e->y = e->floor_y;
        }
        if (anim_step(e, NULL))
            licker_after_hit(e, p, d);
        break;
    case ST_DYING:
        if (e->sub == 0) {
            if (anim_step(e, NULL)) {
                lick_anim(e, LA_DEAD, 0);
                e->sub = 1;
            }
        } else if (last) {
            e->state = ST_DEAD;
        } else {
            anim_step(e, NULL);
        }
        if (e->y < e->floor_y) {
            e->y += 60;
            if (e->y > e->floor_y)
                e->y = e->floor_y;
        }
        break;
    default:
        anim_step(e, NULL);
        break;
    }
}

static void licker_shot(Enemy *e, int i, int16_t dir)
{
    if (claw_lock == i)
        claw_lock = -1;
    e->push_dir = dir;
    if (off_floor(e) || e->state == LICK_FALL) { // falls off first, dead or not
        sound_at(e, SND_LICK_HIT);
        if (e->state != LICK_FALL) {
            int side = on_wall(e) ? wall_side(e) : 0;
            e->vspeed = 0;
            e->lk_push = e->lk_climbed ? 0 : side + 1;
            if (e->lk_climbed && !lick_kind(e))
                set_anim(e, SET_GAIT, LICK_KNOCK2_ANIM, 0);
            else
                set_anim(e, SET_GAIT, (lick_kind(e) ? LICK2_KNOCK_ANIM : LICK_KNOCK_ANIM) + (side >= (e->heading ? e->heading : 4)), 0);
            dog_enter(e, LICK_FALL);
            e->sub = 1;
        }
        return;
    }
    if (e->hp < 0) {
        sound_at(e, SND_LICK_JUMP);
        lick_anim(e, LA_DIE, 0);
        e->state = ST_DYING;
        e->sub = 0;
        return;
    }
    if (e->state == LICK_HANG)
        return; // falling: lands first
    sound_at(e, SND_LICK_HIT);
    if (e->state == LICK_JUMP && e->sub == 3)
        return; // in the air it flies on
    lick_anim(e, LA_HIT, 0);
    e->speed = 100;
    dog_enter(e, LICK_HURT);
    e->sub = 1;
}

// ---------------------------------------------------------------- spider
// Giant spider (type 0x25; overlay slot 1 at 0x8010d000, floor states in
// table 0x801132e8; docs/enemy-others.md) and the small ones (0x26). The
// spider moves by its own speed (no root motion). Variants 2..3 put it on
// the ceiling, 4..11 on a wall (init 0x8010d1ec, surface obj+0x222); there it
// has its own states (tables 0x80113334 ceiling, 0x80113364 / 0x80113394
// wall): it walks the ceiling, goes down a wall near Leon, attacks from it
// and climbs back. Shot, it loses legs; dead it falls (spider_shot).
#define TYPE_SPIDER 0x25
#define TYPE_SPIDERLING 0x26
#define SP_IDLE 0               // decides (0x8010d708; the ceiling's 0x8010e36c)
#define SP_WALK 1               // the ceiling: walks at him (0x8010d850 + the wall check 0x8010e4a8)
#define SP_MEET 3               // the ceiling: another spider is on a wall close by (state 11, 0x8010eb4c)
#define SP_WANDER 4             // (0x8010da00)
#define SP_TURN 5               // turns on the spot (0x8010db04)
#define SP_CHARGE 7             // crouches, aims, rushes, bites (0x8010dc64; the ceiling's 0x8010e678 spits)
#define SP_SPIT 8               // spits poison (0x8010df0c)
#define SP_EVADE 9              // jumps aside (0x8010e198)
#define SP_HURT 10              // flinches (0x8010fcd8)
#define SP_TO_WALL 11           // from the ceiling onto a wall (0x8010e920)
#define SP_W_DOWN 12            // on a wall: down to 3500 above him (0x8010ed40 / 0x8010ee94)
#define SP_W_PAUSE 13           // (0x8010ef78)
#define SP_W_WAIT 14            // set on a wall: until he comes (0x8010fb34)
#define SP_W_TURN 15            // the head toward his side (0x8010f050)
#define SP_W_RUSH 16            // along the wall, bites (0x8010f738)
#define SP_W_SPIT 17            // (0x8010f8dc)
#define SP_W_CLIMB 18           // head up, up the wall (0x8010f1ec)
#define SP_TO_CEILING 19        // from a wall onto the ceiling (0x8010f47c)
#define SP_FALL 21              // dying: down from the ceiling (0x80110efc)
#define SP_FALL_WALL 22         // ... off a wall (0x80111244)
#define SP_CURL 23              // ... on the floor (0x80110d10)
#define SP_BITE 20              // x1.5 (FUN_80112974): 30 HP
#define SP_SPIT_DAMAGE 20       // the acid effect 0x1d's hit (handler 32, 0x8001fa94: FUN_80043f94, 20 within 800)
#define SND_SPIDER_BITE 1
#define SND_SPIDER_SPIT 3
#define SND_SPIDER_ACID 4        // a drop on the floor
#define SND_SPIDER_LAND 5
#define SND_SPIDER_SPLASH 6
#define SND_SPIDER_SMALL 7       // a small one bursts
#define SND_SPIDER_WADE 10
#define SP_LEG_PART(r) (3 + 2 * (r)) // a leg is two parts; 1, 2 the jaws
#define SP_FOOT 12
#define SP_ABDOMEN 19
enum { SPA_IDLE, SPA_HURT, SPA_WALK, SPA_SLOW, SPA_CROUCH, SPA_RUSH, SPA_STOP = 7, SPA_EVADE, SPA_SPIT = 11,
       SPA_DIE, SPA_TWITCH, SPA_CLIMB };

// health (0x801131cc) + rand & 3
static const uint8_t spider_hp[16] = { 109, 109, 109, 109, 129, 109, 109, 129, 109, 109, 109, 129, 109, 99, 109, 109 };
static const uint8_t spider_hp_easy[16] = { 79, 89, 99, 79, 49, 89, 79, 69, 89, 69, 89, 89, 99, 69, 49, 79 }; // 0x801061ec
// up a wall: turning by this a tick, at random (0x80113384)
static const int8_t sp_climb_turn[8] = { 64, -64, 64, -64, 32, -64, 64, -32 };

static int is_spider(const Enemy *e) { int t = types[e->type].type; return t == TYPE_SPIDER || t == TYPE_SPIDERLING; }
static int is_spiderling(const Enemy *e) { return types[e->type].type == TYPE_SPIDERLING; }

// The spider turns its own model: M = Rx(obj+0x74) * Ry(facing) * Rz(obj+0x78),
// like the bones. On the ceiling z 0x800: it hangs upside down, so it faces
// and walks along its facing + 0x800 (obj+0x21a) and aims at Leon mirrored
// through itself (FUN_80112114). On a wall (FUN_8010ec88) its head points
// down: an even side turns z 0x400 and the head's turn within the wall
// (obj+0x226) is about x; an odd side turns x by its facing (side * 0x400)
// and the head's turn adds to the facing (FUN_80112284).
static void spider_pose(Enemy *e)
{
    int s = wall_side(e);
    e->roll = e->tilt = 0;
    if (e->surface == SURF_CEILING) {
        e->tilt = 0x800 * 8;
    } else if (on_wall(e) && (s & 1)) {
        e->roll = (int16_t)(s * 0x400 * 8);
        e->dir = ((s * 0x400 + e->wall_head) * 8) & 32767;
    } else if (on_wall(e)) {
        e->roll = (int16_t)(e->wall_head * 8);
        e->tilt = 0x400 * 8;
        e->dir = (s * 0x400 * 8) & 32767;
    }
}

// a model-space vector in the world: Rx(roll) * Ry(dir) * Rz(tilt) * v (FUN_801122e4)
static void spider_vec(const Enemy *e, int32_t x, int32_t y, int32_t z, int32_t out[3])
{
    int32_t c = cosLerp(e->tilt), s = sinLerp(e->tilt);
    int32_t x1 = (c * x - s * y) >> 12, y1 = (s * x + c * y) >> 12;
    c = cosLerp(e->dir), s = sinLerp(e->dir);
    int32_t x2 = (c * x1 + s * z) >> 12, z2 = (c * z - s * x1) >> 12;
    c = cosLerp(e->roll), s = sinLerp(e->roll);
    out[0] = x2;
    out[1] = (c * y1 - s * z2) >> 12;
    out[2] = (s * y1 + c * z2) >> 12;
}

// the water it stands in (FUN_8004ef44, obj+0x10c), 0 = none
static int32_t spider_water(const Enemy *e)
{
    int32_t water = game_effect_water(e->x, e->z);
    return water < e->floor_y ? water : 0;
}

// blood, fire, smoke at one of its parts (FUN_80112660, table 0x8011351c)
enum { SPF_HIT, SPF_BLEED, SPF_SPURT, SPF_RAPID, SPF_FIRE, SPF_FLAME, SPF_SMOKE, SPF_SMOKE2, SPF_SPLASH, SPF_9, SPF_SPARK };
static void spider_effect(const Enemy *e, int part, int kind)
{
    static const struct { uint8_t id, sub; uint16_t size; } fx[11] = {
        { 0, 25, 0x2000 }, { 0, 25, 0x2800 }, { 9, 10, 0x800 }, { 0, 9, 0x1000 }, { 0x85, 3, 0x1400 }, { 0x85, 4, 0x1000 },
        { 0x84, 15, 0xC00 }, { 0x84, 15, 0x1400 }, { 26, 0, 0x1800 }, { 0x86, 0, 0x1000 }, { 0x84, 12, 0x1000 } };
    int32_t t[3], o[3];
    if (!e->pose_valid || part >= types[e->type].model.header->num_bones)
        return;
    chain_point(&types[e->type].model, &e->pose_rot[0][0], POSE_BONES, e->pose_ofs, part, NULL, t);
    spider_vec(e, t[0], t[1], t[2], o);
    if (fx[kind].id & 0x80)
        o[1] -= 100;
    else if (e->surface == SURF_CEILING)
        o[1] += 800;
    else if (on_wall(e))
        o[0] += 400;
    game_enemy_effect(fx[kind].id & 0x7F, fx[kind].sub, e->x + o[0], e->y + o[1], e->z + o[2], fx[kind].size / 64, 0);
}

// ... at up to n of its legs, those that are there
static void spider_flames(const Enemy *e, int n, int kind)
{
    while (n-- > 0) {
        int part = (rnd() & 15) + 3;
        if (e->dark_parts >> part & 1)
            continue;
        if (kind >= 0)
            spider_effect(e, part, kind);
        spider_effect(e, part, SPF_FLAME);
    }
}

// a part of it bursts, away behind it
static void spider_burst_part(Enemy *e, int part, int up, int down, int out, int brake)
{
    Burst *b = burst_part(e, part, up, down, out, brake, 4096, 0x2f2f2f);
    if (b)
        b->dir = (int16_t)((e->dir + 16384) & 32767);
    e->dark_parts |= 1u << part; // gone too when no burst was free
}

// a leg goes, if chance has one that is there and more than two are left (FUN_80112b48)
static void spider_lose_leg(Enemy *e)
{
    if (e->sp_weapon == 14)
        return;
    int r = rnd() & 7, left = 8;
    for (int k = 0; k < 8; k++)
        left -= e->sp_lost >> k & 1;
    if (left < 3 || (e->sp_lost >> r & 1)) {
        spider_effect(e, SP_ABDOMEN, SPF_BLEED);
        return;
    }
    e->sp_lost |= 1 << r;
    for (int k = 0; k < 2; k++)
        spider_burst_part(e, SP_LEG_PART(r) + k, -120, 10, 600, -100);
    spider_effect(e, SP_LEG_PART(r), SPF_BLEED);
}

// The acid (0x80110930): the lower half of a leg drops off (0x801109dc,
// bits 0x1062), the upper one stays, smoking; both are eaten dark
static void spider_acid_leg(Enemy *e)
{
    int r = rnd() & 7, left = 8;
    for (int k = 0; k < 8; k++)
        left -= e->sp_lost >> k & 1;
    if (left >= 3 && !(e->sp_lost >> r & 1)) {
        e->sp_lost |= 1 << r;
        spider_drop_part(e, SP_LEG_PART(r) + 1);
    }
    e->sp_acid |= 1 << r;
    spider_effect(e, SP_LEG_PART(r), SPF_SMOKE2);
}

// n small ones come out of it (FUN_80112c90): only where the room has set one (FUN_8001a8b0
// copies it: room 201), and never more than 17
static void spider_brood(const Enemy *e, int variant, int n)
{
    int32_t x = e->x, y = e->y, z = e->z;
    int small = 0, side = on_wall(e) ? wall_side(e) : -1, water = spider_water(e) != 0;
    for (int k = 0; k < PARTNER_SLOT; k++)
        small += enemies[k].active && is_spiderling(&enemies[k]);
    if (!small || e->sp_weapon == 14)
        return;
    if (n > 17 - small)
        n = 17 - small;
    for (int k = PARTNER_SLOT - 1; k >= 0 && n > 0; k--) { // from the end: the scripts count from 0
        if (enemies[k].active)
            continue;
        int dir = side < 0 ? rnd() * 16 : side * 0x400 - 0x200 + rnd() * 4;
        enemy_spawn(k, TYPE_SPIDERLING, 0x2000 | variant | water, e->voice, x, y, z, (int16_t)(dir & 0xFFF));
        enemies[k].floor_y = e->floor_y;
        n--;
    }
}

// its steps by the animations' marks (0x80112f0c, flag 0x100000), and the spit (FUN_800159c8)
static void spider_steps(Enemy *e)
{
    static const uint8_t keys[16][4] = { { 99, 99, 99, 99 }, { 0, 4, 99, 99 }, { 0, 8, 99, 99 }, { 1, 18, 99, 99 },
        { 99, 99, 99, 99 }, { 1, 3, 99, 99 }, { 3, 7, 99, 99 }, { 3, 8, 12, 13 }, { 99, 99, 99, 99 }, { 99, 99, 99, 99 },
        { 99, 99, 99, 99 }, { 99, 99, 99, 99 }, { 99, 99, 99, 99 }, { 99, 99, 99, 99 }, { 0, 17, 30, 99 }, { 10, 16, 30, 99 } };
    static const uint8_t sounds[3] = { 8, 9, 8 }; // 0x80113560
    if (e->anim == SPA_SPIT && e->key == 5)
        sound_at(e, SND_SPIDER_SPIT);
    for (int k = 0; k < 4 && e->anim < 16; k++)
        if (keys[e->anim][k] == e->key) {
            sound_at(e, spider_water(e) ? SND_SPIDER_WADE : sounds[e->sp_step % 3]);
            e->sp_step = (e->sp_step + 1) % 3;
        }
}

// how far its foot went (0x80111ff4): the steps' length; none without that leg
static void spider_foot(Enemy *e)
{
    int32_t t[3];
    if (!e->pose_valid)
        return;
    chain_point(&types[e->type].model, &e->pose_rot[0][0], POSE_BONES, e->pose_ofs, SP_FOOT, NULL, t);
    int32_t c = cosLerp(e->dir), s = sinLerp(e->dir), x = (c * t[0] + s * t[2]) >> 12, z = (c * t[2] - s * t[0]) >> 12;
    float dx = (float)(x - e->sp_fx), dz = (float)(z - e->sp_fz);
    e->sp_walk = (e->sp_lost & 1 << 4) || (!e->sp_fx && !e->sp_fz) ? 0 : (int16_t)sqrtf(dx * dx + dz * dz);
    e->sp_fx = (int16_t)x;
    e->sp_fz = (int16_t)z;
}

// on a wall: dist along where its head points
static void spider_crawl(Enemy *e, int32_t dist)
{
    int32_t w[3];
    spider_vec(e, dist, 0, 0, w);
    e->x += w[0];
    e->y += w[1];
    e->z += w[2];
}

// where it aims: Leon, or on the ceiling Leon mirrored through it
static void spider_aim(const Enemy *e, const EnemyTarget *p, int32_t *x, int32_t *z)
{
    int up = e->surface != SURF_FLOOR;
    *x = up ? 2 * e->x - p->x : p->x;
    *z = up ? 2 * e->z - p->z : p->z;
}

// 0 within +-rate, else rate to his side (FUN_80112114 / FUN_80014fb4)
static int spider_turn(const Enemy *e, const EnemyTarget *p, int rate)
{
    int32_t x, z;
    spider_aim(e, p, &x, &z);
    int diff = ((angle_to(e, x, z) - e->dir + 16384) & 32767) - 16384;
    return diff >= -rate * 8 && diff < rate * 8 ? 0 : diff > 0 ? rate * 8 : -rate * 8;
}

static int spider_cone(const Enemy *e, const EnemyTarget *p, int half)
{
    int32_t x, z;
    spider_aim(e, p, &x, &z);
    return in_cone(e, x, z, half);
}

// along dir (+ 0x800 on the ceiling) against the walls of its own height
static int spider_move(Enemy *e, int i, int dir, int32_t dist)
{
    int32_t floor_y = e->floor_y;
    if (e->surface == SURF_CEILING) {
        dir += 16384;
        e->floor_y = e->y;
    }
    int moved = move_dir(e, i, (int16_t)(dir & 32767), dist);
    e->floor_y = floor_y;
    return moved;
}

// On a wall: the turn from straight out of the wall (side * 0x400) toward
// Leon, 0 within +-rate, else +-rate (FUN_801125b8 / FUN_80014fb4)
static int spider_wall_aim(const Enemy *e, const EnemyTarget *p, int rate)
{
    int u = (rate + angle_re2(p->x - e->x, p->z - e->z) - wall_side(e) * 0x400) & 0xFFF;
    return u < 2 * rate ? 0 : u > 0x800 ? -rate : rate;
}

// turns the head within the wall (FUN_80112284: side 0 the other way)
static void spider_wall_turn(Enemy *e, int t)
{
    if (wall_side(e) == 0)
        t = -t;
    e->wall_head = (int16_t)((e->wall_head + t) & 0xFFF);
    spider_pose(e);
}

static const RoomBox *spider_box(const Enemy *e)
{
    int n;
    const RoomBox *boxes = game_room_boxes(&n);
    return e->wall_box > 0 && e->wall_box <= n ? &boxes[e->wall_box - 1] : NULL;
}

// within 2500 of the end of side s of its wall box the head's turn `head`
// points to? (FUN_80112390)
static int spider_wall_end(const Enemy *e, int s, int head)
{
    const RoomBox *b = spider_box(e);
    if (!b)
        return 1;
    if (!(s & 1))
        return (head & 0xFFF) == 0x400 ? e->z > box_face(b, 3) - 2500 : e->z < box_face(b, 1) + 2500;
    return ((head - 0x400 + s * 0x400) & 0xFFF) != 0x400 ? e->x > box_face(b, 0) - 2500 : e->x < box_face(b, 2) + 2500;
}

// Leon within 3000 of the wall's plane (FUN_80112454)
static int spider_wall_near(const Enemy *e, const EnemyTarget *p, int side)
{
    const RoomBox *b = spider_box(e);
    if (!b)
        return 0;
    int32_t d = (side & 1 ? p->z : p->x) - box_face(b, side);
    return abs(d) < 3000;
}

// a box with a flag of mask within r on its height's floor level (FUN_80048964)
static int spider_box_near(const Enemy *e, int32_t r, uint16_t mask)
{
    int n;
    const RoomBox *boxes = game_room_boxes(&n);
    for (int b = 0; b < n; b++)
        if (box_near(&boxes[b], e->x, e->z, r, level_bit(e->y), mask))
            return 1;
    return 0;
}

// the wall it faces, of a box with flag 0x400 within 800 (FUN_801121a0):
// its side + 1, 0 = none; the box goes to wall_box
static int spider_find_wall(Enemy *e)
{
    int n;
    const RoomBox *boxes = game_room_boxes(&n);
    int level = -e->y / 1800;
    int want = (((e->dir >> 3) + 0x200) & 0xC00) >> 10;
    for (int b = 0; b < n; b++) {
        if (!box_near(&boxes[b], e->x, e->z, 800, level_bit(e->y), BOX_ENEMY))
            continue;
        if (box_side(&boxes[b], e->x, e->z) == want && (uint32_t)(level < 0 ? 0 : level) <= boxes[b].floors) {
            e->wall_box = b + 1;
            return want + 1;
        }
    }
    return 0;
}

// onto a wall, head down (FUN_8010ec88)
static void spider_on_wall(Enemy *e, int side)
{
    e->surface = SURF_WALL + side;
    e->wall_head = 0;
    spider_pose(e);
    set_anim(e, SET_GAIT, SPA_IDLE, 0);
}

static void spiderling_spawn(Enemy *e);

static void spider_spawn(Enemy *e)
{
    e->floor_y = e->y;
    if (is_spiderling(e)) {
        spiderling_spawn(e);
        return;
    }
    e->hp = (easy() ? spider_hp_easy : spider_hp)[rnd() & 15] + (rnd() & 3);
    e->sp_zone = 6;
    set_anim(e, SET_GAIT, SPA_IDLE, rnd() & 15);
    dog_enter(e, SP_IDLE);
    int v = e->flags & 0xF;
    if (v == 2 || v == 3) {
        e->surface = SURF_CEILING;
        e->top_y = e->y + 1250;
        spider_pose(e);
    } else if (v >= 4 && v <= 11) {
        int side = (v - 4) >> 1;
        int level = (e->flags >> 4) & 0xF;
        e->dir = (side * 0x400 * 8) & 32767;
        e->top_y = level ? level * -1800 + 1250 : -3960;
        spider_find_wall(e);
        spider_on_wall(e, side);
        dog_enter(e, SP_W_WAIT);
    }
}

static void spider_hurts(Enemy *e, const EnemyTarget *p, int damage)
{
    if (p->partner) { // 0x801059ec, then thrown (0x80105e28)
        partner_bitten(e, damage);
        return;
    }
    if (game_player_damage(damage) == 2)
        game_player_killed();
    else
        game_player_hurt(((p->dir - e->dir + 8192) & 32767) < 16384 ? 2 : 1);
}

// its poison reaches him (the spit flies as an effect on the PS1, FUN_80112828)
static void spider_poison(Enemy *e, const EnemyTarget *p)
{
    game_blood(1, p->x, p->y - 1500, p->z, e->dir, 20, p->y);
    spider_hurts(e, p, SP_SPIT_DAMAGE);
    if (p->partner)
        partner_poison = 1; // the effect on her (0x8001fb54): only her animations show it
    else
        game_player_poison(); // the spit's effect has bit 8 of byte 30 (0x8001fae8)
}

// The poison flies (FUN_80112828): effect 0x1d of the room's ESP, palette row 1, from 1000
// ahead of its body (part 0 + (1000, 0, -100) turned by the body or, with bit 0x80, by its
// wall / ceiling rotation). Every moving part of the sub is a drop of its own (handler byte
// 0x20): sub 0 four, sub 1 three, sub 2 (the drop from the ceiling) one; speed along the throw
// and up below; each gains 10 downward a frame. Handler 32 (0x8001fa94) hurts each frame what
// it meets: FUN_80043f94(point, 800, 20) - Leon and the partner, within 800 across and inside
// the body's height, not unhittable - and the effect's poison bit poisons (0x8001fae8); sub 2
// (handler 0x38, 0x80021798) within 600. On the floor (handler 0x34) it ends in smoke. DS: one
// step a game tick, the sprite drawn by roomfx.

static void spider_vec(const Enemy *e, int32_t x, int32_t y, int32_t z, int32_t out[3]);

// effect 0x1d's sub (0 / 1 / 2, as above) | palette row << 3, thrown from (x, y, z) along
// dir_re2; it ends at floor_y
static void acid_throw(Enemy *e, int type, int dir_re2, int32_t x, int32_t y, int32_t z, int32_t floor_y)
{
    static const int16_t speed[8][2] = { { 150, -80 }, { 180, -90 }, { 210, -100 }, { 235, -95 },
                                         { 75, 0 }, { 90, 0 }, { 105, 0 }, { 0, 0 } };
    static const uint8_t first[4] = { 0, 4, 7, 8 };
    int sub = type & 7;
    if (sub > 2)
        sub = 0;
    int32_t c = cosLerp(dir_re2 * 8), s = sinLerp(dir_re2 * 8);
    for (int n = first[sub], k = 0; n < first[sub + 1] && k < MAX_ACID; k++) {
        Acid *a = &acid[k];
        if (a->on)
            continue;
        a->on = 1;
        a->from = (int8_t)(e - enemies);
        a->radius = sub == 2 ? 600 : ACID_RADIUS;
        a->x = x;
        a->y = y;
        a->z = z;
        a->vx = (speed[n][0] * c) >> 12;
        a->vz = -((speed[n][0] * s) >> 12);
        a->vy = speed[n][1];
        a->floor = floor_y;
        game_enemy_effect_at(ACID_FX + k, 0x1d, type, x, y, z, 0, dir_re2);
        n++;
    }
}

// the spiders' (palette row 1)
static void spider_spit(Enemy *e, int sub, int dir_re2, int32_t floor_y)
{
    int32_t o[3];
    spider_vec(e, 1000, -300, -100, o); // part 0 sits about 300 off its surface
    acid_throw(e, sub | 1 << 3, dir_re2, e->x + o[0], e->y + o[1], e->z + o[2], floor_y);
}

// does it meet this body (x, y, z: its feet)?
static int acid_meets(const Acid *a, int32_t x, int32_t y, int32_t z)
{
    float dx = (float)(a->x - x), dz = (float)(a->z - z);
    return a->y <= y && a->y >= y - 1800 && dx * dx + dz * dz < (float)a->radius * a->radius;
}

// Leon, or else the partner, within reach and 4300 in height (FUN_80112a64)
static int spider_bites(Enemy *e, int32_t reach)
{
    EnemyTarget her = leon_now;
    const Enemy *a = &enemies[PARTNER_SLOT];
    her.x = a->x;
    her.y = a->y;
    her.z = a->z;
    her.dir = a->dir;
    her.can_grab = a->active && a->following && !a->follow_safe;
    her.partner = 1;
    for (int k = 0; k < 2; k++) {
        const EnemyTarget *p = k ? &her : &leon_now;
        float dx = (float)(p->x - e->x), dz = (float)(p->z - e->z);
        if (!p->can_grab || abs(p->y - e->y) >= 0x10CC || dx * dx + dz * dz >= (float)reach * reach)
            continue;
        spider_hurts(e, p, SP_BITE);
        sound_at(e, SND_SPIDER_BITE);
        return 1;
    }
    return 0;
}

// What a small one leaves on the floor (0x80100c70): its shadow, now green, stays in the PS1's list
// when the object goes (0x8001adc4) - not of one that dies in the air or in the water.
static void spiderling_stain(const Enemy *e)
{
    stains[stain_next].x = e->x;
    stains[stain_next].y = e->y;
    stains[stain_next].z = e->z;
    stains[stain_next].dir = e->dir;
    stains[stain_next].on = 1;
    stain_next = (stain_next + 1) % MAX_STAINS;
}

// The small ones (0x26, overlay at 0x80100000; states 0x8010107c). Variant 0 is never seen: the
// one the others are copied from. 1 HP; dead they are gone at once.
#define SPL_MOTHER 0
#define SPL_CRAWL 1             // stops and goes on (0x801002f4)
#define SPL_DROP 2              // falls out of the big one (0x80100724)
#define SPL_LEAP 3              // at him (0x8010085c)
#define SPL_SWIM 4              // (0x801009c0)
#define SPL_JITTER 120          // its facing shakes by this (obj+0x21e)

static void spiderling_dies(Enemy *e)
{
    if (!e->airborne)
        sound_at(e, SND_SPIDER_SMALL);
    if (!e->airborne && !spider_water(e))
        spiderling_stain(e);
    game_enemy_effect(0, 25, e->x, e->y, e->z, 0x1000 / 64, e->dir / 8);
    e->active = 0;
}

static void spiderling_spawn(Enemy *e)
{
    static const uint8_t start[8] = { SPL_MOTHER, SPL_MOTHER, SPL_CRAWL, SPL_SWIM, SPL_DROP, SPL_DROP, SPL_MOTHER, SPL_MOTHER };
    int v = e->flags & 7; // 0x80101074
    e->hp = 1;
    e->hit_lock = 6;
    e->cooldown = rnd() & 0x1F;
    e->turned = SPL_JITTER;
    e->speed = v >= 4 ? 200 : 0;
    e->hidden = v == 0;
    set_anim(e, SET_GAIT, 0, 0);
    dog_enter(e, start[v]);
}

// under his foot (0x801003cc): within 500 of one who walks or runs
static int spiderling_trodden(const Enemy *e)
{
    const Enemy *a = &enemies[PARTNER_SLOT];
    int64_t dx = leon_now.x - e->x, dz = leon_now.z - e->z;
    if (dx * dx + dz * dz < 500 * 500 && (leon_now.noise & (NOISE_WALK | NOISE_RUN)) && abs(leon_now.y - e->y) < 900)
        return 1;
    dx = a->x - e->x, dz = a->z - e->z;
    return a->active && a->following && !a->follow_safe && dx * dx + dz * dz < 500 * 500 && abs(a->y - e->y) < 900;
}

static void spiderling_tick(Enemy *e, int i, const EnemyTarget *p, uint32_t d)
{
    int32_t x = e->x, z = e->z;
    if (e->state == SPL_MOTHER)
        return;
    if (e->state != SPL_LEAP)
        anim_step(e, NULL);
    switch (e->state) {
    case SPL_CRAWL:
        if (e->sub == 0) {
            if (e->sub2 == 0) { // 0x801004f8: one time in four it runs from him
                e->sub2 = 1;
                e->timer = (rnd() + 30) & 63;
                e->turn_rate = (0x1111 >> (rnd() & 15)) & 1 ? -64 : 64;
            }
            if (e->timer-- <= 0)
                e->sub = 1, e->sub2 = 0;
        } else { // 0x8010060c
            if (e->sub2 == 0) {
                e->sub2 = 1;
                e->speed = (rnd() & 0x3F) + 90;
                e->timer = rnd() & 0x4E;
            }
            turn_toward(e, p->x, p->z, e->turn_rate);
            e->dir = (e->dir + e->turned * 8) & 32767;
            e->turned = -e->turned;
            if (e->timer-- <= 0)
                e->sub = e->sub2 = 0;
            move_dir(e, i, (int16_t)((e->dir + e->turned * 8) & 32767), e->speed);
            if (spider_water(e)) { // not into water
                e->x = x;
                e->z = z;
            }
        }
        if (e->cooldown)
            e->cooldown--;
        if (d < 2000 && !e->cooldown && p->can_grab && in_cone(e, p->x, p->z, 0x100))
            dog_enter(e, SPL_LEAP);
        if (spiderling_trodden(e))
            spiderling_dies(e);
        break;
    case SPL_DROP:
        if (e->sub == 0) {
            e->sub = 1;
            e->airborne = 1;
            e->vspeed = 40;
        }
        e->hit_lock = 2; // nothing hits it (obj+0x1d3 = 255)
        move_dir(e, i, e->dir, e->speed);
        e->y += e->vspeed;
        e->vspeed = e->vspeed < 800 ? e->vspeed + 40 : 800;
        if (spider_water(e) && e->y > spider_water(e)) {
            e->y = spider_water(e) + 10;
            e->airborne = 0;
            game_enemy_effect(26, 0, e->x, e->y, e->z, 0x400 / 64, e->dir / 8);
            dog_enter(e, SPL_SWIM);
        } else if (e->y >= e->floor_y) {
            e->y = e->floor_y;
            e->airborne = 0;
            dog_enter(e, SPL_CRAWL);
        }
        break;
    case SPL_LEAP:
        if (e->sub == 0) {
            e->sub = 1;
            e->speed = (rnd() & 0x3F) + 90;
            e->vspeed = -300;
            e->airborne = 1;
            e->iv_hit = 0;
        }
        move_dir(e, i, e->dir, e->speed);
        e->y += e->vspeed;
        e->vspeed += 40;
        // 0x80100dc4: 1 HP, once a leap; it bounces off
        if (!e->iv_hit && d < LEON_RADIUS + 10 && p->can_grab && p->y - e->y >= 0 && p->y - e->y < 3000) {
            e->iv_hit = 1;
            if (p->partner)
                partner_bitten(e, 1);
            else {
                game_player_damage_spare(1); // FUN_8003cf38(1, 1): it never kills
                game_player_hurt(((p->dir - e->dir + 8192) & 32767) < 16384 ? 3 : 0);
            }
            game_enemy_effect(0, 1, e->x, e->y, e->z, 0x800 / 64, e->dir / 8);
            e->speed = 90;
            e->dir = (e->dir + 16384) & 32767;
        }
        if (spider_water(e) && e->y > spider_water(e)) {
            e->hp = -1;
            spiderling_dies(e);
        } else if (e->y >= e->floor_y) {
            e->y = e->floor_y;
            e->airborne = 0;
            e->cooldown = (rnd() & 0x1F) + 30;
            dog_enter(e, SPL_CRAWL);
        }
        break;
    case SPL_SWIM: // on the spot, 450 ticks, then it goes under
        if (e->sub == 0) {
            e->sub = 1;
            e->timer = 450;
            e->turn_rate = rnd() & 1 ? 32 : -32;
            e->timer2 = rnd() & 0x1F;
        }
        e->dir = (e->dir + (e->turned + e->turn_rate) * 8) & 32767;
        if (spider_water(e))
            e->y = spider_water(e) + 10;
        e->turned = -e->turned;
        if (!(++e->timer2 & 15)) {
            game_enemy_effect(26, 0, e->x, e->y, e->z, 0x400 / 64, e->dir / 8);
            e->timer2 += rnd() & 7;
        }
        if (d < 2000 && p->can_grab && in_cone(e, p->x, p->z, 0x100))
            dog_enter(e, SPL_LEAP);
        else if (!spider_water(e))
            dog_enter(e, SPL_CRAWL);
        else if (--e->timer <= 0)
            spiderling_dies(e);
        break;
    }
}

// The ceiling's walk (0x8010e4a8) near a wall: by a box with flag 0x200 (a
// stretch the spiders keep off) nothing; by one with flag 0x400 within 800,
// if no spider is going between a wall and the ceiling and its wait is over
// (obj+0x232), onto the wall it faces, when that wall goes on 2500 both ways
// and Leon is within 3000 of it; otherwise it wanders off. Another spider on a
// wall within 2500 (the one the init noted, obj+0x240, FUN_80019ebc) comes
// first: state 11 (SP_MEET).
static void spider_wall_check(Enemy *e, int i, const EnemyTarget *p)
{
    if (spider_box_near(e, 800, BOX_CLIMB) || !spider_box_near(e, 800, BOX_ENEMY))
        return;
    for (int k = 0; k < MAX_ENEMIES; k++) {
        const Enemy *o = &enemies[k];
        if (k == i || !present(o) || !is_spider(o) || is_spiderling(o) || o->state >= ST_DYING || !on_wall(o))
            continue;
        float dx = (float)(o->x - e->x), dz = (float)(o->z - e->z);
        if (dx * dx + dz * dz < 2500.0f * 2500.0f) {
            // its turn, taken once (FUN_80014fb4(other, 0x40)): 0 when the other is within
            // +-0x40 ahead, else 0x40 a tick to its side
            EnemyTarget other = *p;
            other.x = o->x;
            other.z = o->z;
            int t = spider_turn(e, &other, 0x40);
            e->turn_rate = (int16_t)t;
            dog_enter(e, SP_MEET);
            return;
        }
    }
    if (e->climb_wait || spider_lock >= 0) {
        dog_enter(e, SP_WANDER);
        return;
    }
    int side = spider_find_wall(e) - 1;
    if (side < 0 || spider_wall_end(e, side, 0x400) || spider_wall_end(e, side, 0xC00) || !spider_wall_near(e, p, side))
        return;
    spider_lock = (int8_t)i;
    dog_enter(e, SP_TO_WALL);
    e->timer2 = (int16_t)side;
}

// States floor and ceiling share. 1 if it was one of them.
static int spider_common(Enemy *e, int i, const EnemyTarget *p, uint32_t d)
{
    int up = e->surface == SURF_CEILING;
    switch (e->state) {
    case SP_WALK: // 0x8010d850: anim 2, turning 48, its foot's way + 100 a tick (0x80113310)
        if (e->sub == 0) {
            set_anim(e, SET_GAIT, SPA_WALK, 0);
            e->timer = rnd() & 0x2E;
            e->sub = 1;
        }
        e->dir = (e->dir + spider_turn(e, p, 48)) & 32767;
        anim_step(e, NULL);
        spider_move(e, i, e->dir, e->sp_walk + 100);
        if (e->timer-- <= 0 || (!up && d < 1500))
            dog_enter(e, SP_IDLE);
        if (up)
            spider_wall_check(e, i, p);
        return 1;
    case SP_WANDER: // 0x8010da00: anim 3, turning +-0x18 on the spot for up to 63 ticks
        if (e->sub == 0) {
            set_anim(e, SET_GAIT, SPA_SLOW, 0);
            e->timer = (rnd() + 10) & 0x3F;
            e->turned = (rnd() & 1) ? 0x18 * 8 : -0x18 * 8;
            e->sub = 1;
        }
        e->dir = (e->dir + e->turned) & 32767;
        anim_step(e, NULL);
        if (e->timer-- <= 0)
            dog_enter(e, SP_IDLE);
        return 1;
    case SP_TURN: { // 0x8010db04: anim 2, 0x80 a tick, 60..91 ticks at most
        if (e->sub == 0) {
            set_anim(e, SET_GAIT, SPA_WALK, 0);
            e->timer = (rnd() & 0x1F) + 60;
            e->sub = 1;
        }
        int delta = spider_turn(e, p, 0x80);
        e->dir = (e->dir + delta) & 32767;
        anim_step(e, NULL);
        if (e->sub == 2)
            dog_enter(e, SP_IDLE);
        else if (e->timer-- <= 0 || delta == 0)
            e->sub = 2;
        return 1;
    }
    case SP_SPIT: // 0x8010df0c: anim 11, the poison at once: sub obj+0x222 (0 floor, 1 ceiling), along
                  // its facing + obj+0x21a; no turning
        if (e->sub == 0) {
            set_anim(e, SET_GAIT, SPA_SPIT, 0);
            spider_spit(e, up, (e->dir / 8 + (up ? 0x800 : 0)) & 0xFFF, e->floor_y);
            e->sub = 1;
        }
        if (anim_step(e, NULL)) {
            e->cooldown = 15;
            dog_enter(e, SP_IDLE);
        }
        return 1;
    case SP_EVADE: // 0x8010e198: jumps aside at 400..463 (anim 8)
        if (e->sub == 0) {
            set_anim(e, SET_GAIT, SPA_EVADE, 0);
            e->push_dir = (angle_to(e, p->x, p->z) + (rnd() << 3) + ((rnd() & 1) ? 0x800 * 8 : 0) + 0x380 * 8) & 32767;
            e->speed = (rnd() & 0x3F) + 400;
            e->sub = 1;
        }
        e->dir = (e->dir + spider_turn(e, p, 0x60)) & 32767;
        spider_move(e, i, (int16_t)(e->push_dir - (up ? 16384 : 0)), e->speed);
        if (anim_step(e, NULL))
            dog_enter(e, SP_IDLE);
        return 1;
    case SP_HURT: { // 0x8010fcd8: anim 1; near or stabbed it jumps aside, else by chance (0x80113410)
        static const uint8_t next[8] = { SP_WALK, SP_EVADE, SP_WALK, SP_EVADE, SP_WALK, SP_TURN, SP_WALK, SP_TURN };
        if (anim_step(e, NULL))
            dog_enter(e, e->sp_near ? SP_EVADE : next[rnd() & 7]);
        return 1;
    }
    }
    return 0;
}

// up there: the states the floor has not (or has otherwise)
static int spider_ceiling(Enemy *e, int i, const EnemyTarget *p, uint32_t d)
{
    switch (e->state) {
    case SP_IDLE: { // 0x8010e36c
        if (e->sub == 0) {
            set_anim(e, SET_GAIT, SPA_IDLE, 0);
            e->timer = (rnd() + 10) & 0x1F;
            e->sub = 1;
        }
        anim_step(e, NULL);
        int next = -1, facing = !spider_turn(e, p, 0x80), chance = (0x340 >> (rnd() & 15)) & 1;
        if (e->timer-- <= 0)
            next = (rnd() & 1) ? SP_WANDER : SP_WALK;
        if (p->noise & NOISE_SHOT)
            next = (rnd() & 1) ? SP_TURN : SP_EVADE;
        if (!e->cooldown && d > 3000 && d < 7500)
            next = facing && chance ? SP_CHARGE : SP_WALK;
        if (!e->cooldown && d < 3000 && facing)
            next = chance ? SP_SPIT : SP_CHARGE;
        if (next >= 0)
            dog_enter(e, next);
        return 1;
    }
    case SP_MEET: // 0x8010eb4c: anim 2, its turn each tick, walking on, 60 ticks; then decides
        if (e->sub == 0) {
            set_anim(e, SET_GAIT, SPA_WALK, 0);
            e->timer = 60;
            e->sub = 1;
        }
        e->dir = (e->dir + e->turn_rate) & 32767;
        anim_step(e, NULL);
        spider_move(e, i, e->dir, e->sp_walk + 100);
        if (--e->timer <= 0)
            dog_enter(e, SP_IDLE);
        return 1;
    case SP_CHARGE: // 0x8010e678: creeps, aims, rushes along the ceiling dripping poison
        switch (e->sub) {
        case 0:
            set_anim(e, SET_GAIT, SPA_CROUCH, 0);
            e->sub = 1;
            // fall through
        case 1:
            spider_move(e, i, e->dir, 100);
            if (anim_step(e, NULL)) {
                set_anim(e, SET_GAIT, SPA_RUSH, 0);
                e->timer = (rnd() & 0x1F) + 0x2D;
                e->sub = 2;
            }
            break;
        case 2: { // aims (0x40)
            int t = spider_turn(e, p, 0x40);
            e->dir = (e->dir + t) & 32767;
            anim_step(e, NULL);
            if (!t) {
                e->timer = (rnd() & 0x1F) + 10;
                e->timer2 = 1;
                e->sub = 3;
            } else if (e->timer-- <= 0) {
                e->sub = 4;
            }
            break;
        }
        case 3: { // 300 a tick, a drop every 12 ticks
            e->dir = (e->dir + spider_turn(e, p, 0x10)) & 32767;
            int moved = spider_move(e, i, e->dir, 300);
            anim_step(e, NULL);
            if (--e->timer2 <= 0) {
                sound_at(e, SND_SPIDER_SPIT);
                spider_spit(e, 2, e->dir / 8, e->floor_y); // 0x8a: sub 2, it falls straight down
                e->timer2 = 12;
            }
            if (e->timer-- <= 0 || !spider_cone(e, p, 0x200) || !moved)
                e->sub = 4;
            break;
        }
        case 4:
            set_anim(e, SET_GAIT, SPA_STOP, 0);
            e->sub = 5;
            // fall through
        case 5:
            spider_move(e, i, e->dir, 100);
            if (anim_step(e, NULL)) {
                e->cooldown = 60;
                dog_enter(e, SP_IDLE);
            }
            break;
        }
        return 1;
    case SP_TO_WALL: { // 0x8010e920: turns to the wall (0x18 a tick) and goes over its edge (anim 14)
        int want = (e->timer2 * 0x400 * 8) & 32767;
        if (e->sub == 0) {
            set_anim(e, SET_GAIT, SPA_SLOW, 0);
            e->sub = 1;
        }
        if (e->sub == 1) {
            int diff = ((want - e->dir + 16384) & 32767) - 16384;
            if (abs(diff) <= 0x18 * 8) {
                e->dir = want;
                set_anim(e, SET_GAIT, SPA_CLIMB, 0);
                e->sub = 2;
            } else {
                e->dir = (e->dir + (diff > 0 ? 0x18 : -0x18) * 8) & 32767;
            }
            anim_step(e, NULL);
            return 1;
        }
        spider_move(e, i, e->dir, 25);
        if (anim_step(e, NULL)) {
            // 450 on, 1250 down: on the wall (here onto its face), head down
            int side = e->timer2;
            const RoomBox *b = spider_box(e);
            int a = (e->dir + 16384) & 32767;
            e->x += (450 * cosLerp(a)) >> 12;
            e->z -= (450 * sinLerp(a)) >> 12;
            if (b && (side & 1))
                e->z = box_face(b, side);
            else if (b)
                e->x = box_face(b, side);
            e->y += 1250;
            e->top_y = e->y;
            spider_on_wall(e, side);
            if (spider_lock == i)
                spider_lock = -1;
            dog_enter(e, SP_W_DOWN);
        }
        return 1;
    }
    }
    return 0;
}

// on a wall
static void spider_wall(Enemy *e, int i, const EnemyTarget *p, uint32_t d)
{
    switch (e->state) {
    case SP_W_DOWN: // 0x8010ed40 / 0x8010ee94: down to 3500 above him, 100 a tick
        if (e->sub == 0) {
            int32_t dy = p->y - e->y, water = spider_water(e);
            e->timer = dy > 0xDAC ? (dy - 0xDAC) / 100 : 0;
            if (e->timer && water) // not nearer than 2200 to water
                e->timer = water > e->y + 0x898 ? (water - e->y - 0x898) / 100 : 0;
            if (!e->timer) {
                dog_enter(e, SP_W_PAUSE);
                e->sub = 1;
                e->timer = (rnd() & 0xF) + 30;
                anim_step(e, NULL);
                break;
            }
            e->timer += rnd() & 3;
            set_anim(e, SET_GAIT, SPA_WALK, 0);
            e->sub = 1;
        }
        anim_step(e, NULL);
        if (e->timer > 0) {
            spider_crawl(e, 100);
            e->timer--;
        }
        if (e->timer <= 0) {
            dog_enter(e, SP_W_PAUSE);
            e->timer = (rnd() & 0xF) + 0xF;
        }
        break;
    case SP_W_PAUSE: // 0x8010ef78
        if (e->sub == 0) {
            set_anim(e, SET_GAIT, SPA_IDLE, 0);
            e->sub = 1;
        }
        anim_step(e, NULL);
        if (--e->timer <= 0)
            dog_enter(e, d < 3000 && ((0x340 >> (rnd() & 15)) & 1) ? SP_W_SPIT : SP_W_TURN);
        break;
    case SP_W_WAIT: // 0x8010fb34: within 7200, or he is near its wall
        anim_step(e, NULL);
        if (d < 0x1C20 || spider_wall_near(e, p, wall_side(e)))
            dog_enter(e, d < 3000 ? SP_W_SPIT : SP_W_TURN);
        break;
    case SP_W_TURN: // 0x8010f050: the head to his side (+-0x400), 0x20 a tick
        switch (e->sub) {
        case 0: {
            int t = spider_wall_aim(e, p, 0x20);
            if (!t) {
                dog_enter(e, SP_W_SPIT);
                return;
            }
            e->turned = (int16_t)t;
            e->speed = (t > 0) != (wall_side(e) == 0) ? 0x400 : 0xC00; // the head's goal
            e->sub = 1;
        }
            // fall through
        case 1:
            e->timer = (rnd() & 0xF) + 0xF;
            set_anim(e, SET_GAIT, SPA_WALK, e->key);
            e->sub = 2;
            // fall through
        case 2:
            spider_wall_turn(e, e->turned);
            anim_step(e, NULL);
            if (e->wall_head == e->speed) {
                dog_enter(e, SP_W_RUSH);
            } else if (--e->timer <= 0) {
                e->timer = (rnd() & 0xF) + 1;
                set_anim(e, SET_GAIT, SPA_IDLE, 0);
                e->sub = 3;
            }
            break;
        case 3:
            anim_step(e, NULL);
            if (--e->timer <= 0)
                e->sub = 1;
            break;
        }
        break;
    case SP_W_RUSH: // 0x8010f738: 300 a tick along the wall; bites within 2000 (0x10cc in height)
        switch (e->sub) {
        case 0:
            set_anim(e, SET_GAIT, SPA_CROUCH, 0);
            e->sub = 1;
            // fall through
        case 1:
            if (anim_step(e, NULL)) {
                set_anim(e, SET_GAIT, SPA_RUSH, 0);
                e->sub = 2;
            }
            break;
        case 2:
            spider_crawl(e, 300);
            anim_step(e, NULL);
            if (spider_bites(e, 2000)) {
                e->sub = 3;
            } else if (spider_wall_end(e, wall_side(e), e->wall_head)) {
                e->sub = 3;
            }
            if (e->sub == 3)
                set_anim(e, SET_GAIT, SPA_STOP, 0);
            break;
        case 3:
            if (anim_step(e, NULL)) {
                e->timer2 = 0;
                dog_enter(e, SP_W_CLIMB);
            }
            break;
        }
        break;
    case SP_W_SPIT: // 0x8010f8dc: turns the head 0x40 a tick for 16 at most, spits
        switch (e->sub) {
        case 0:
            e->timer = 0x10;
            set_anim(e, SET_GAIT, SPA_HURT, 0);
            e->sub = 1;
            // fall through
        case 1: {
            int t = spider_wall_aim(e, p, 0x40);
            spider_wall_turn(e, t);
            anim_step(e, NULL);
            if (!t || --e->timer <= 0) { // 0x88 / 0x89 (within 3000: sub 1), along FUN_8010fa94's facing
                set_anim(e, SET_GAIT, SPA_SPIT, 0);
                int16_t h = wall_side(e) ? e->wall_head : (int16_t)-e->wall_head;
                spider_spit(e, d < 3000 ? 1 : 0, (wall_side(e) * 0x400 + h - (h >> 2)) & 0xFFF, e->floor_y);
                e->sub = 2;
            }
            break;
        }
        case 2:
            if (anim_step(e, NULL)) {
                e->timer2 = 0;
                dog_enter(e, SP_W_CLIMB);
            }
            break;
        }
        break;
    case SP_W_CLIMB: // 0x8010f1ec: the head up (turning at random; 0x40 after a hit), up to the top
        switch (e->sub) {
        case 0:
            e->turned = e->timer2 ? 0x40 : sp_climb_turn[rnd() & 7];
            e->sub = 1;
            // fall through
        case 1:
            e->timer = e->timer2 ? -1 : (rnd() & 0xF) + 0xF;
            set_anim(e, SET_GAIT, abs(e->turned) == 32 ? SPA_WALK : SPA_HURT, e->key);
            e->sub = 2;
            // fall through
        case 2: {
            int r = abs(e->turned);
            spider_wall_turn(e, e->turned);
            anim_step(e, NULL);
            if (((e->wall_head + r - 0x800) & 0xFFF) <= 2 * r) {
                e->sub = spider_lock < 0 ? 5 : 4;
                set_anim(e, SET_GAIT, SPA_IDLE, 0);
            } else if (e->timer > 0 && --e->timer == 0) {
                e->timer = (rnd() & 0xF) + 0xF;
                set_anim(e, SET_GAIT, SPA_IDLE, 0);
                e->sub = 3;
            }
            break;
        }
        case 3:
            anim_step(e, NULL);
            if (--e->timer <= 0)
                e->sub = 1;
            break;
        case 4: // another is going up or down: waits
            anim_step(e, NULL);
            if (spider_lock < 0)
                e->sub = 5;
            break;
        case 5:
            e->wall_head = 0x800;
            spider_pose(e);
            spider_lock = (int8_t)i;
            set_anim(e, SET_GAIT, SPA_WALK, 0);
            e->sub = 6;
            // fall through
        case 6:
            spider_crawl(e, 100);
            anim_step(e, NULL);
            if (e->y <= e->top_y) {
                e->y = e->top_y;
                dog_enter(e, SP_TO_CEILING);
            }
            break;
        }
        break;
    case SP_TO_CEILING: // 0x8010f47c: over the edge (anim 14, 25 a tick up), then 1225 into the room
        if (e->sub == 0) {
            set_anim(e, SET_GAIT, SPA_IDLE, 0);
            e->sub = 1;
        }
        if (e->sub == 1) { // not while another hangs there within 2500
            for (int k = 0; k < MAX_ENEMIES; k++) {
                const Enemy *o = &enemies[k];
                float dx = (float)(o->x - e->x), dz = (float)(o->z - e->z);
                if (k != i && present(o) && is_spider(o) && o->state < ST_DYING && o->surface == SURF_CEILING &&
                    dx * dx + dz * dz < 2501.0f * 2501.0f) {
                    anim_step(e, NULL);
                    return;
                }
            }
            set_anim(e, SET_GAIT, SPA_CLIMB, 0);
            e->sub = 2;
        }
        e->y -= 25;
        if (anim_step(e, NULL)) {
            e->dir = ((wall_side(e) * 0x400 + 0x800) * 8) & 32767;
            e->surface = SURF_CEILING;
            spider_pose(e);
            e->y = e->top_y - 1250;
            e->wall_box = 0;
            e->climb_wait = 150;
            spider_move(e, i, e->dir, 1225);
            if (spider_lock == i)
                spider_lock = -1;
            dog_enter(e, SP_IDLE);
        }
        break;
    default:
        anim_step(e, NULL);
        break;
    }
}

// The abdomen bursts (0x80111814) and small ones come out
static void spider_burst(Enemy *e)
{
    spider_effect(e, SP_ABDOMEN, SPF_BLEED);
    spider_burst_part(e, SP_ABDOMEN, -240, 15, 0, 0);
    spider_effect(e, SP_ABDOMEN, SPF_BLEED);
    for (int k = 0; k < 4; k++)
        spider_effect(e, SP_ABDOMEN, SPF_SPURT);
    spider_brood(e, 2, (rnd() & 3) + 6);
}

static int spider_heavy(int weapon) { return (weapon >= 5 && weapon <= 9) || weapon == 17; } // magnums, shotguns, rockets
static int spider_fire(int weapon) { return weapon == 9 || weapon == 10 || weapon == 16; }

// on the floor or in the water: the splash (0x80110ff8), and fire goes out (kind 7)
static void spider_lands(Enemy *e)
{
    e->y = e->floor_y;
    e->vspeed = 0;
    e->surface = SURF_FLOOR;
    e->wall_box = 0;
    int32_t water = spider_water(e);
    sound_at(e, water ? SND_SPIDER_SPLASH : SND_SPIDER_LAND);
    if (!water)
        return;
    static const int16_t at[8][2] = { { 0, 0 }, { 250, 500 }, { 250, -500 }, { 500, 1000 }, { 500, -1000 }, { 750, 500 },
                                      { 750, -500 }, { 1000, 0 } }; // 0x801134ac
    for (int k = 0; k < 8; k++)
        game_enemy_effect(26, 0, e->x + at[k][0], water, e->z + at[k][1], 0x2000 / 64, e->dir / 8);
    e->sp_float = 1;
    if (spider_fire(e->sp_weapon))
        spider_effect(e, 0, SPF_SMOKE2);
}

// Dying (routine 3). From the ceiling it drops upright, 40 a tick more each tick (0x80110efc),
// off a wall as it hangs from 480 on (0x80111244) and turns over below; its legs curl up
// (anim 12) and at that move's mark it is dead (routine 7).
static void spider_dying(Enemy *e)
{
    switch (e->state == ST_DYING ? e->sub : 0) {
    case SP_FALL:
        if (e->key < 180)
            anim_step(e, NULL);
        e->y += e->vspeed;
        e->vspeed += 40;
        if (e->y >= e->floor_y) {
            spider_lands(e);
            e->sub = SP_CURL;
        }
        break;
    case SP_FALL_WALL:
        anim_step(e, NULL);
        e->y += e->vspeed;
        e->vspeed += 40;
        if (e->y + 400 >= e->floor_y) {
            int s = wall_side(e);
            int dir = -(e->wall_head + ((s & 1) ? s * 0x400 : 0));
            spider_lands(e);
            spider_pose(e);
            e->dir = (dir * 8) & 32767;
            set_anim(e, SET_GAIT, SPA_DIE, 9);
            e->sub = SP_CURL;
        }
        break;
    case SP_CURL:
        anim_step(e, NULL);
        if (e->key < (e->lie_alt ? 12 : 180))
            break;
        if (!e->lie_alt && !e->sp_corpse) { // 1 HP: another shot opens it
            e->hp = 1;
            e->sp_corpse = 1;
        }
        if (!e->sp_float && spider_water(e))
            e->sp_float = 3;
        e->state = ST_DEAD;
        e->sub = 0;
        break;
    }
}

// Dead (routine 7, 0x80111c7c): every 30..61 ticks it twitches (anim 13). Its blood spreads
// (0x80111d6c); in water it goes under, comes up and bobs (0x80111e9c).
static void spider_dead(Enemy *e, int i)
{
    static const int8_t bob[8] = { 0, 8, 16, 32, 32, 16, 8, 0 }; // 0x80113514
    if (e->sub == 0) {
        if (anim_step(e, NULL)) {
            e->sub = 1;
            e->timer = (rnd() & 0x1F) + 30;
        }
    } else if (--e->timer <= 0) {
        set_anim(e, SET_GAIT, SPA_TWITCH, 0);
        e->sub = 0;
    }
    int32_t water = spider_water(e);
    if (!e->sub2) {
        e->sub2 = 1;
        if (!water) {
            enemy_set_shadow(i, 0xbf, 0x10, 0xbf, shadows[i].w ? shadows[i].w : 800, shadows[i].h ? shadows[i].h : 800, 0, 0);
            shadows[i].pool = 90;
        }
    }
    if (!water || !e->sp_float)
        return;
    if (e->sp_float == 1) {
        e->sp_float = 2;
        e->vspeed = 140;
        e->speed = 0;
    }
    if (e->sp_float == 2) {
        e->speed += e->vspeed;
        e->y = water + e->speed + 70;
        e->vspeed -= 15;
        if (e->vspeed > 0) {
            if (e->y >= e->floor_y) {
                e->y = e->floor_y;
                e->vspeed = 0;
            }
        } else {
            if (e->vspeed < -70)
                e->vspeed = -70;
            if (e->y <= water) {
                e->y = water;
                e->sp_float = 3;
            }
        }
    } else {
        e->y = water + 70 + bob[(e->timer2++ & 63) >> 3];
    }
}

static void spider_tick(Enemy *e, int i, const EnemyTarget *p, uint32_t d)
{
    if (is_spiderling(e)) {
        spiderling_tick(e, i, p, d);
        return;
    }
    if (e->cooldown)
        e->cooldown--;
    if (e->climb_wait)
        e->climb_wait--;
    if (e->sp_fire)
        e->sp_fire--;
    if (e->state == ST_DYING) {
        spider_dying(e);
        return;
    }
    spider_foot(e);
    if (off_floor(e))
        e->floor_y = p->y;
    if (on_wall(e)) {
        spider_wall(e, i, p, d);
        spider_steps(e);
        return;
    }
    if ((e->surface == SURF_CEILING && spider_ceiling(e, i, p, d)) || spider_common(e, i, p, d)) {
        spider_steps(e);
        return;
    }
    switch (e->state) {
    case SP_IDLE: { // 0x8010d708: the later of these wins
        if (e->sub == 0) {
            set_anim(e, SET_GAIT, SPA_IDLE, 0);
            e->timer = (rnd() + 10) & 0x1F;
            e->sub = 1;
        }
        anim_step(e, NULL);
        int next = -1, facing = !spider_turn(e, p, 0x80);
        if (e->timer-- <= 0)
            next = (rnd() & 1) ? SP_WANDER : SP_WALK;
        if (d < 8000 && spider_turn(e, p, 0x400))
            next = SP_TURN;
        if (p->noise & NOISE_SHOT)
            next = (rnd() & 1) ? SP_TURN : SP_EVADE;
        if (!e->cooldown && facing) {
            if (d > 3000 && d < 7500)
                next = SP_CHARGE;
            if (d > 1000 && d < 6000)
                next = (0x340 >> (rnd() & 15)) & 1 ? SP_SPIT : SP_CHARGE;
        }
        if (next >= 0)
            dog_enter(e, next);
        break;
    }
    case SP_CHARGE: // 0x8010dc64
        switch (e->sub) {
        case 0: // crouches (anim 4), creeping on
            set_anim(e, SET_GAIT, SPA_CROUCH, 0);
            e->sub = 1;
            // fall through
        case 1:
            spider_move(e, i, e->dir, 100);
            if (anim_step(e, NULL)) {
                set_anim(e, SET_GAIT, SPA_RUSH, 0);
                e->timer = (rnd() & 0x1F) + 20;
                e->sub = 2;
            }
            break;
        case 2: { // aims (0x40 a tick)
            int delta = spider_turn(e, p, 0x40);
            e->dir = (e->dir + delta) & 32767;
            anim_step(e, NULL);
            if (delta == 0) {
                set_anim(e, SET_GAIT, SPA_RUSH, 0);
                e->timer = (rnd() & 0x1F) + 10;
                e->sub = 3;
            } else if (e->timer-- <= 0) {
                e->sub = 4;
            }
            break;
        }
        case 3: { // rushes at 300, turning 0x10, until it runs into something
            turn_toward(e, p->x, p->z, 0x10);
            int moved = spider_move(e, i, e->dir, 300);
            anim_step(e, NULL);
            if (spider_bites(e, 1500) || e->timer-- <= 0 || !moved || spider_turn(e, p, 0x200))
                e->sub = 4;
            break;
        }
        case 4: // stops (anim 7)
            set_anim(e, SET_GAIT, SPA_STOP, 0);
            e->sub = 5;
            // fall through
        case 5:
            spider_move(e, i, e->dir, 100);
            if (anim_step(e, NULL)) {
                e->cooldown = 15;
                dog_enter(e, SP_IDLE);
            }
            break;
        }
        break;
    default:
        anim_step(e, NULL);
        break;
    }
    spider_steps(e);
}

// Shot dead (table 0x80113440). The heavy weapons burst it (0x80111454); burnt it is dark
// (0x801119e0), like after acid (0x80111b0c) and the spark shot (0x80111be0).
static void spider_dies(Enemy *e, int weapon)
{
    int fire = spider_water(e) ? SPF_FLAME : SPF_FIRE;
    if (spider_lock == e - enemies)
        spider_lock = -1;
    if (e->sp_corpse == 1) { // lay dead already: it bursts open (0x801113c4, 0x8011177c)
        e->sp_corpse = 2;
        if (spider_heavy(weapon))
            spider_burst(e);
        else {
            spider_brood(e, 2, (rnd() & 3) + 1);
            spider_effect(e, 0, SPF_HIT);
        }
        set_anim(e, SET_GAIT, SPA_TWITCH, 0);
        e->sub = 0;
        return;
    }
    if (spider_fire(weapon)) {
        spider_effect(e, 0, fire);
        spider_flames(e, weapon == 9 ? 3 : 4, fire);
        if (weapon != 9)
            e->body_dark = 81; // 0x202f2f of 0x808080
    } else if (weapon == 11) {
        e->body_dark = 90; // 0x101f3f
        spider_effect(e, SP_ABDOMEN, SPF_SMOKE2);
        spider_effect(e, 0, SPF_SMOKE);
        spider_effect(e, 1, SPF_SMOKE);
        e->sp_corpse = 2;
    } else if (weapon == 14) {
        e->body_dark = 65; // 0x3f3f3f
        spider_effect(e, SP_ABDOMEN, SPF_SPARK);
        spider_effect(e, 0, SPF_SPARK);
    }
    if (spider_heavy(weapon))
        spider_burst(e);
    else if (weapon != 1)
        spider_effect(e, 0, SPF_HIT);
    e->state = ST_DYING;
    e->sub2 = 0;
    e->lie_alt = 0;
    if (on_wall(e)) {
        e->vspeed = 480;
        set_anim(e, SET_GAIT, SPA_HURT, 0);
        e->sub = SP_FALL_WALL;
    } else if (e->surface == SURF_CEILING) {
        e->surface = SURF_FLOOR;
        spider_pose(e);
        e->y += 800;
        e->vspeed = 40;
        set_anim(e, SET_GAIT, SPA_DIE, 9);
        e->sub = SP_FALL;
    } else {
        e->lie_alt = spider_heavy(weapon); // dead at once (key 12)
        set_anim(e, SET_GAIT, SPA_DIE, 0);
        e->sub = SP_CURL;
    }
}

// Shot (routine 2, table 0x801133b0 by weapon). It flinches (0x8010fcd8), on a wall it goes up
// (0x8010feb0), between wall and ceiling it goes on (obj+0x236). Rapid fire (0x80110690) and the
// heavy weapons (0x8010ff60) take a leg; hit by those on wall or ceiling, a spider of an odd
// variant loses one or two small ones (an even one would fall: 0x80110134, 0x80110494 - no
// room of disc 1 has such a one, not ported). The flamethrower (0x80110afc) stops nothing.
static void spider_shot(Enemy *e, int weapon, int box)
{
    if (is_spiderling(e)) {
        spiderling_dies(e);
        return;
    }
    static const uint8_t rapid_parts[4] = { 0, 1, 2, SP_ABDOMEN };
    int between = e->state == SP_TO_WALL || e->state == SP_W_CLIMB || e->state == SP_TO_CEILING;
    int heavy = spider_heavy(weapon) || weapon == 14;
    e->sp_weapon = (uint8_t)weapon;
    e->sp_near = weapon == 1 || box == 0 || heavy;
    if (e->hp < 0) {
        spider_dies(e, weapon);
        return;
    }
    if (weapon == 16) {
        if (!e->sp_fire) {
            spider_flames(e, 5, -1);
            e->sp_fire = 30;
        }
        return;
    }
    if (heavy) {
        if (weapon == 14)
            spider_effect(e, 0, SPF_SPARK);
        spider_lose_leg(e);
        if (off_floor(e) && !between && (e->flags & 1))
            spider_brood(e, 4, (rnd() & 1) + 1);
        if (weapon == 9)
            spider_flames(e, 2 - box, -1);
    } else {
        if (weapon == 4 || weapon == 15 || weapon == 18) {
            spider_effect(e, rapid_parts[rnd() & 3], SPF_RAPID);
            int leg = rnd() & 7;
            if (!(e->sp_lost >> leg & 1))
                spider_effect(e, SP_LEG_PART(leg), SPF_RAPID);
            if ((e->sp_zone -= 2 - box) < 0) {
                spider_lose_leg(e);
                e->sp_zone = 6;
            }
        } else if (weapon == 10) {
            spider_flames(e, 5, -1);
        } else if (weapon == 11) {
            spider_acid_leg(e);
        }
        if (weapon != 1)
            spider_effect(e, on_wall(e) ? 1 : 0, SPF_HIT);
    }
    if (between)
        return;
    if (on_wall(e)) {
        e->timer2 = 1;
        dog_enter(e, SP_W_CLIMB);
        return;
    }
    set_anim(e, SET_GAIT, SPA_HURT, 0);
    dog_enter(e, SP_HURT);
    e->sub = 1;
}

// ---------------------------------------------------------------- Mr. X
// The Tyrant (type 0x2a; overlay of CDEMD0.EMS at 0x80100000, states in
// table 0x80104cb4; docs/enemy-others.md). 20000+ HP: shots only slow him
// down. He walks at Leon (turning 0x30 a tick) whenever he is closer than
// 5500 and, in reach and facing him, swipes or punches: three attacks
// (states 25 / 26 / 27: keys, range and damage below). The animation numbers
// are those of the state routines; a spawn with the hold status (0x4000)
// stands until the room script clears it.
#define TYPE_TYRANT 0x2a
#define TY_STAND 0
#define TY_WALK 1
#define TY_ATTACK 3
#define TY_PAUSE 4
#define TY_FLINCH 5             // routine 2 kinds 0 / 1 (0x80103fbc / 0x80104078): moves 4 / 5, 9
#define TY_RISE 6               // ... kind 3's end: move 11
#define TY_DOWN 23              // ... kind 3 (0x801040e8): move 10, then he lies (>= ST_DYING: never hit)
#define TY_BREAK_IN 7           // held variant 6 (state 15, 0x8010372c): through the wall with move 16
#define TY_SCENE 8              // held variant 4 (state 13, 0x80103050): room 604's scene
#define TY_WALK_ANIM 1
#define TY_FAST_ANIM 8
#define TY_STAND_ANIM 0
#define TY_LIFE 20000           // what a shot cannot take: under it he goes down (0x80103ec8)

#define TY_FINISH 9             // mode 16 (0x80103844): the end of a Leon he has punched down
// His attacks by mode (0x80104d00), chosen in ty_decide. sweep: the hit is the sector the part has
// swept since the last tick (FUN_801003dc), else its distance (FUN_801002c0). Mode 7 (move 15) is
// never entered
#define TY_PUNCHES 0
#define TY_BACKHAND 1
#define TY_SWING 2
#define TY_BOTH 3
static const struct { uint8_t anim, part, key0, key1; uint16_t range; uint8_t damage, turn, sweep, throws; } ty_attack[5] = {
    { 2, 12, 56, 59, 850, 50, 4, 0, 1 },      // 3, 0x8010204c: both fists; it ends him
    { 6, 12, 5, 14, 600, 20, 8, 1, 1 },       // 4, 0x801022cc: a punch
    { 7, 15, 5, 14, 600, 20, 8, 1, 1 },       // 5, 0x80102444: ... with the other hand
    { 12, 12, 47, 50, 550, 40, 8, 0, 0 },     // 6, 0x801025b0: the swing
    { 3, 12, 21, 25, 750, 30, 24, 0, 1 },     // 8, 0x801029d4: the backhand, running up
};

static int is_tyrant(const Enemy *e) { return types[e->type].type == TYPE_TYRANT; }

// His moves are those of the second set: the init swaps the first two (0x80101354), but not for
// variant 7. The first holds one walk only
static void ty_anim(Enemy *e, int n, int key)
{
    set_anim(e, (e->flags & 0x0F) == 7 ? SET_GAIT : SET_MAIN, n, key);
}

// What he can take beyond 20000 (tables 0x80104660 / 0x80104674, EASY): by the class of the spawn
// (status 0x300), and some rooms have their own - with a class
static int ty_life(Enemy *e)
{
    static const uint16_t life[2][10] = { { 250, 450, 300, 300, 220, 300, 400, 300, 400, 350 },
                                          { 180, 340, 220, 240, 175, 240, 310, 240, 310, 300 } };
    static const struct { uint16_t room; uint8_t cls; } rooms[7] = {
        { 0x117, 1 }, { 0x10D, 1 }, { 0x507, 1 }, { 0x109, 1 }, { 0x20D, 1 }, { 0x20C, 2 }, { 0x602, 2 } };
    int id = (script_stage + 1) << 8 | script_room;
    for (int k = 0; k < 7; k++)
        if (rooms[k].room == id) {
            e->flags = (e->flags & ~0x300) | rooms[k].cls << 8;
            return TY_LIFE + life[easy() != 0][3 + k];
        }
    int cls = e->flags >> 8 & 3;
    return cls ? TY_LIFE + life[easy() != 0][cls - 1] : 20250;
}

static void tyrant_spawn(Enemy *e)
{
    e->hp = ty_life(e);
    e->floor_y = e->y;
    memset(e->ty_wait, 0, sizeof(e->ty_wait));
    e->ty_fast = 0;
    e->ty_box = e->ty_stuck = 0;
    e->ty_px = e->ty_pz = 0;
    ty_anim(e, TY_STAND_ANIM, 0);
    dog_enter(e, TY_STAND);
}

// A shot (routine 2, FUN_80103eb8): under 20000 HP he goes down (kind 3);
// else he flinches with move 4 or 5 - or 9 with status 0x20 - turning to
// Leon, unless a draw (FUN_80100630, taken as 1 in 4 here) lets it pass.
static void tyrant_shot(Enemy *e)
{
    if (e->state >= ST_DYING || e->state == TY_RISE || e->state == TY_FINISH)
        return;
    if (e->hp < TY_LIFE) {
        // down counts as beaten (FUN_800188ac): his set flag - room 10D drops an item on it
        if (e->kill_flag) {
            flag_set(e->kill_flag >> 8, e->kill_flag & 0xFF, 1);
            e->kill_flag = 0;
        }
        dog_enter(e, TY_DOWN);
        ty_anim(e, 10, 0);
        e->trigger = 0;
        return;
    }
    if (e->state == TY_FLINCH || !(rnd() & 3))
        return;
    dog_enter(e, TY_FLINCH);
    ty_anim(e, 4 + (rnd() & 1), 0);
}

// One keyframe of the room's animation (or his own) with its root motion,
// free of the room's walls (obj[0] | 8 in the scene); 1 on the last key.
static int ty_scene_step(Enemy *e, int moves)
{
    const Model *m = anim_model(e);
    const ModelAnim *a = &m->anims[e->anim];
    if (!a->count)
        return 1;
    int prev = e->key;
    e->key = (e->key + 1) % a->count;
    if (moves) {
        int32_t fwd = frame_speed(m, a, e->key) - (e->key == 0 ? 0 : frame_speed(m, a, prev));
        e->x += (fwd * cosLerp(e->dir)) >> 12;
        e->z -= (fwd * sinLerp(e->dir)) >> 12;
    }
    return e->key == a->count - 1;
}

static void ty_room_anim(Enemy *e, int i, int n, int key)
{
    e->anim_set = room_sets[i];
    e->anim = n < e->anim_set->header->num_anims ? n : 0;
    int count = e->anim_set->anims[e->anim].count;
    e->key = count ? key % count : 0;
}

static void ty_own_anim(Enemy *e, int n)
{
    if (e->anim_set || e->anim != types[e->type].set_start[SET_MAIN] + n) { // variant 4: swapped
        e->anim_set = NULL;
        ty_anim(e, n, 0);
    }
}

// Room 604 (held, variant 4; state 13 0x80103050, steps table 0x8010009c):
// the script drives him with member 0x17 = 1 ... 8. He waits above the room
// (y -25000), drops with his own move 14 from key 51 (1000 a frame down
// to -18000) and lands; 2 / 3 his own moves 1 and 9; 4 room move 1; 5 turns
// round with room move 1, then his own move 8; 6 room move 2; 7 room move 3;
// 8 turns round, room move 4, then room move 0. All free of the room's walls.
static void tyrant_scene(Enemy *e, int i)
{
    int t = e->trigger;
    switch (e->sub) {
    case 0:
        e->y = -25000;
        e->trigger = 0;
        e->sub = 1;
        break;
    case 1:
        if (t != 1)
            break;
        e->y = -24000;
        ty_own_anim(e, 14); // his own set: steps 1-3 call FUN_800289d4 with the routine's set
        {
            int count = anim_model(e)->anims[e->anim].count;
            e->key = count ? 51 % count : 0;
        }
        e->sub = 2;
        // fall through
    case 2:
        ty_scene_step(e, 0);
        e->y += 1000;
        if (e->y >= -18000) {
            e->y = -18000;
            e->sub = 3;
        }
        break;
    case 3:
        if (ty_scene_step(e, 0))
            e->sub = 4;
        break;
    case 4:
        if (t == 2)
            e->sub = 5;
        break;
    case 5:
        ty_own_anim(e, 1);
        ty_scene_step(e, 0);
        if (t == 3) {
            ty_own_anim(e, 9);
            e->sub = 6;
        }
        break;
    case 6:
        if (ty_scene_step(e, 0))
            e->sub = 7;
        break;
    case 7:
        if (t == 4) {
            ty_room_anim(e, i, 1, 0);
            e->sub = 8;
        }
        break;
    case 8:
        if (ty_scene_step(e, 1))
            e->sub = 9;
        break;
    case 9:
        if (t == 5) {
            e->dir = (e->dir + 16384) & 32767;
            ty_room_anim(e, i, 1, 0);
            e->sub = 10;
        }
        break;
    case 10:
        if (e->anim_set && ty_scene_step(e, 1))
            ty_own_anim(e, 8);
        else if (!e->anim_set)
            ty_scene_step(e, 0);
        if (t == 6) {
            ty_room_anim(e, i, 2, 0);
            e->sub = 11;
        }
        break;
    case 11:
        ty_scene_step(e, 1);
        if (t == 7) {
            ty_room_anim(e, i, 3, 0);
            e->sub = 12;
        }
        break;
    case 12:
        if (ty_scene_step(e, 1))
            e->sub = 13;
        break;
    case 13:
        if (t == 8) {
            e->dir = (e->dir + 16384) & 32767;
            ty_room_anim(e, i, 4, 0);
            e->sub = 14;
        }
        break;
    case 14:
        if (ty_scene_step(e, 1)) {
            ty_room_anim(e, i, 0, 0);
            e->sub = 15;
        }
        break;
    case 15:
        if (ty_scene_step(e, 1))
            e->sub = 16;
        break;
    default: // the scene is over: the script takes it from here
        break;
    }
}

// What he does next (FUN_8010197c), looked at on every step
static void ty_decide(Enemy *e, const EnemyTarget *p, uint32_t d)
{
    if (p->dead || p->hp < 0 || !p->can_grab)
        return;
    int a = (((angle_to(e, p->x, p->z) - e->dir + 16384) & 32767) - 16384) / 8, off = abs(a), attack = -1;
    if (off < 0x2AA && d < 2000 && p->hp < 71) { // a wall behind Leon
        int dir = angle_to(e, p->x, p->z);
        if (game_wall_at(p->x + ((700 * cosLerp(dir)) >> 12), p->y, p->z - ((700 * sinLerp(dir)) >> 12), 0))
            attack = 3;
    }
    if (attack < 0 && p->hp < 51 && !e->ty_wait[TY_BOTH] && off < 0x2AA && d < 2200)
        attack = 0;
    if (attack < 0 && e->ty_wait[TY_PUNCHES] && !e->ty_wait[TY_SWING] && off < 0x2AA && d < 2200)
        attack = 3;
    if (attack < 0 && !e->ty_wait[TY_PUNCHES] && d < (p->hp < 41 ? 2000 : 2200)) {
        if (p->hp < 41 ? off < 500 : off < 800 && (off > 35 || d < 1600))
            attack = a > 0 ? 1 : 2;
        else
            e->dir = (e->dir + turn_delta(e, p->x, p->z, 0x20)) & 32767;
    }
    if (attack < 0 && !e->ty_wait[TY_BACKHAND] && (e->flags & 0x300) != 0x100 && !e->ty_fast && p->hp >= 81 &&
        (rnd() & 0x1F) == 8 && d - 3201 <= 498 && off < 200)
        attack = 4;
    if (attack < 0)
        return;
    e->aggr = (uint8_t)attack;
    dog_enter(e, TY_ATTACK);
}

// The blow lands (once an attack)
static int ty_reaches(Enemy *e, const EnemyTarget *p, uint32_t d, int part, int *behind)
{
    const typeof(ty_attack[0]) *a = &ty_attack[e->aggr];
    int32_t at[3];
    int px = e->ty_px, pz = e->ty_pz;
    g2_point(e, part, 0, at);
    e->ty_px = (int16_t)at[0];
    e->ty_pz = (int16_t)at[2];
    if (e->timer2 || e->key < a->key0 || e->key > a->key1 || !p->can_grab || p->dead)
        return 0;
    if (!a->sweep) {
        int64_t dx = p->x - at[0], dz = p->z - at[2];
        if (dx * dx + dz * dz > (int64_t)a->range * a->range)
            return 0;
    } else {
        float nx = (float)(at[0] - e->x), nz = (float)(at[2] - e->z), ox = (float)(px - e->x), oz = (float)(pz - e->z);
        if (d >= (uint32_t)(sqrtf(nx * nx + nz * nz) + sqrtf(ox * ox + oz * oz) + 2 * 400 + 500) / 2)
            return 0;
        int from = angle_to(e, px, pz) / 8, to = angle_to(e, at[0], at[2]) / 8, span = (to - from) & 0xFFF;
        if (span > 0x7FF) {
            from = to;
            span = 0x1000 - span;
        }
        int in = (angle_to(e, p->x, p->z) / 8 - (from - a->range)) & 0xFFF;
        if (!in || in >= span + 2 * a->range)
            return 0;
    }
    e->timer2 = 1;
    // the side the hand comes from (FUN_80100784)
    int from = (int)(atan2f((float)-(p->z - pz), (float)(p->x - px)) * 32768.0f / (2.0f * 3.14159265f));
    *behind = ((from - p->dir + 8192) & 32767) < 16384;
    return 1;
}

// Leon's side of the end (0x80103c18): he sinks down, is struck, lies
static struct { int32_t x, z; int16_t dir; uint8_t step, anim, key, ticks, half; } ty_end;

static void ty_leon_tick(Enemy *e)
{
    const EnemyType *t = &types[e->type];
    int same = ((e->dir - ty_end.dir + 8192) & 32767) < 16384;
    int to = angle_re2(e->x - ty_end.x, e->z - ty_end.z) + (same ? 0x800 : 0);
    int first = t->set_start[SET_PLAYER], count;
#define TY_END_KEYS(n) (t->model.anims[first + (n)].count)
    switch (ty_end.step) {
    case 0:
        game_player_voice(1 + same);
        ty_end.anim = 3;
        ty_end.key = 0;
        ty_end.step = 1;
        break;
    case 1: // from key 6 on at half speed
        ty_end.dir = (int16_t)(turn_once_re2(ty_end.dir / 8, to & 0xFFF, 0x40) * 8);
        ty_end.half ^= 1;
        if ((ty_end.key < 6 || ty_end.half) && ty_end.key + 1 < TY_END_KEYS(3))
            ty_end.key++;
        if (ty_end.key >= 26) {
            game_player_voice(1 + same);
            ty_end.anim = 0;
            ty_end.key = 16;
            ty_end.step = 2;
        }
        break;
    case 2:
        ty_end.dir = (int16_t)(turn_once_re2(ty_end.dir / 8, to & 0xFFF, 0x10) * 8);
        if (ty_end.key + 1 < TY_END_KEYS(0))
            ty_end.key++;
        else
            ty_end.step = 3;
        break;
    case 3:
        if (++ty_end.ticks >= 36) {
            game_player_voice(1 + same);
            ty_end.anim = 5;
            ty_end.key = 0;
            ty_end.step = 4;
        }
        break;
    case 4:
        count = TY_END_KEYS(5);
        if (ty_end.key < 12 && ty_end.key + 1 < count)
            ty_end.key++;
        break;
    }
#undef TY_END_KEYS
    game_player_pose(&t->model, first + ty_end.anim, ty_end.key, ty_end.x, ty_end.z, ty_end.dir);
}

static void ty_draw_near(Enemy *e, int ahead, int aside, int step)
{
    int32_t c = cosLerp(e->dir), sn = sinLerp(e->dir);
    int32_t dx = e->x + ((ahead * c + aside * sn) >> 12) - ty_end.x, dz = e->z + ((aside * c - ahead * sn) >> 12) - ty_end.z;
    float far = sqrtf((float)dx * dx + (float)dz * dz);
    if (far > step) {
        dx = (int32_t)(dx * step / far);
        dz = (int32_t)(dz * step / far);
    }
    ty_end.x += dx;
    ty_end.z += dz;
}

static void ty_finish(Enemy *e, const EnemyTarget *p)
{
    int same = ((e->dir - ty_end.dir + 8192) & 32767) < 16384;
    int ahead = same ? 1600 : 2000, aside = same ? 300 : 270;
    if (e->sub == 0) {
        memset(&ty_end, 0, sizeof(ty_end));
        ty_end.x = p->x;
        ty_end.z = p->z;
        ty_end.dir = p->dir;
        e->timer = 0;
        e->sub = 1;
    }
    int to = (angle_re2(ty_end.x - e->x, ty_end.z - e->z) + 0x60) & 0xFFF;
    if (e->sub == 1) {
        anim_step(e, NULL);
        ty_draw_near(e, ahead, aside, 300);
        e->dir = (int16_t)(turn_once_re2(e->dir / 8, to, 0x30) * 8);
        if (++e->timer > 6) {
            ty_anim(e, 12, 9);
            e->sub = 2;
        }
    } else if (e->sub == 2) {
        anim_step(e, NULL);
        ty_draw_near(e, ahead, aside, 250);
        if (e->key == 50) {
            int32_t at[3];
            g2_point(e, 12, 0, at);
            game_blood(0, at[0], at[1], at[2], e->dir, 40, p->y);
        }
        if (e->key == 63) {
            ty_anim(e, 13, 0);
            e->sub = 3;
        }
    } else {
        e->dir = (int16_t)(turn_once_re2(e->dir / 8, to, 0x30) * 8);
        anim_step(e, NULL);
        if (e->key == 149)
            e->key = 116;
    }
    ty_leon_tick(e);
}

// A key of his move with its way, against the room's walls
static int ty_step(Enemy *e, int i, uint32_t d)
{
    int32_t fwd;
    int done = anim_step(e, &fwd);
    if (fwd < 0)
        move_dir(e, i, (e->dir + 16384) & 32767, -fwd);
    else if (d > 900)
        move_dir(e, i, e->dir, fwd);
    return done;
}

// Walking into the side of a box (facing within 80 of it) counts; once it did 16 ticks on end
// the count stays, from 61 on he turns 32 a tick more, away from the box's middle
// (FUN_8010110c), until 93, with the long steps for one tick.
static void ty_turn(Enemy *e, int32_t gx, int32_t gz)
{
    int count;
    const RoomBox *b = game_room_boxes(&count);
    if (e->ty_box && e->ty_box <= count) {
        b += e->ty_box - 1;
        int into = (box_side(b, e->x, e->z) * 0x400 + 0x800) * 8;
        int off = ((into - e->dir + 16384) & 32767) - 16384;
        if (off >= -80 * 8 && off < 80 * 8)
            e->ty_stuck++;
        else if (e->ty_stuck < 16)
            e->ty_stuck = 0;
    }
    e->dir = (e->dir + turn_delta(e, gx, gz, e->ty_fast ? 0x20 : 0x30)) & 32767;
    if (e->ty_stuck < 61 || !e->ty_box || e->ty_box > count)
        return;
    if (e->ty_stuck >= (e->ty_fast ? 49 : 93))
        e->ty_stuck = 0;
    int off = ((angle_to(e, b->x + b->w / 2, b->z + b->d / 2) - e->dir + 16384) & 32767) - 16384;
    e->dir = (e->dir + (off > 0 ? -32 * 8 : 32 * 8)) & 32767;
}

static void tyrant_tick(Enemy *e, int i, const EnemyTarget *p, uint32_t d)
{
    int32_t fwd;
    int far = d >= ((e->flags & 0x300) == 0x100 ? 0x1965 : 0x157D);
    for (int k = 0; k < 4; k++)
        if (e->ty_wait[k])
            e->ty_wait[k]--;
    switch (e->state) {
    case TY_STAND:
        anim_step(e, NULL);
        // Held (status 0x4000), the PS1 starts him in state 9 + variant (table 0x80104c90).
        // Variant 6 (rooms 20C, 20D) waits for member 0x17 = 1 from the script, then
        // breaks in through the wall; the others (604's scene: variant 4, steps 1-8) are
        // left standing until the script clears the hold (member 7).
        if ((e->flags & EF_HOLD) && (e->flags & 0x0F) == 4 && room_sets[i]) {
            dog_enter(e, TY_SCENE);
            e->sub = 0;
            tyrant_scene(e, i);
            break;
        }
        if ((e->flags & EF_HOLD) && (e->flags & 0x0F) == 6 && e->trigger == 1) {
            e->trigger = 0;
            dog_enter(e, TY_BREAK_IN);
            ty_anim(e, 16, 0);
            break;
        }
        if (!(e->flags & EF_HOLD) && !p->dead && same_floor(e, p))
            dog_enter(e, TY_WALK);
        break;
    case TY_SCENE:
        if (!(e->flags & EF_HOLD)) { // the script let him go (member 7)
            e->anim_set = NULL;
            ty_anim(e, TY_STAND_ANIM, 0);
            dog_enter(e, TY_STAND);
            break;
        }
        tyrant_scene(e, i);
        break;
    case TY_BREAK_IN: { // no room collision on the way (obj[0] | 8), then he walks free
        int done = anim_step(e, &fwd);
        e->x += (fwd * cosLerp(e->dir)) >> 12;
        e->z -= (fwd * sinLerp(e->dir)) >> 12;
        if (done) {
            e->flags &= ~EF_HOLD;
            dog_enter(e, TY_WALK);
        }
        break;
    }
    case TY_WALK: // modes 1 and 2 (0x80101d6c, 0x80101ee4): from afar with long steps until he is close
        if (e->ty_fast ? d < 0xED7 : far) {
            e->ty_fast ^= 1;
            e->sub = 0;
        }
        if (e->sub == 0) {
            ty_anim(e, e->ty_fast ? TY_FAST_ANIM : TY_WALK_ANIM, 0);
            e->sub = 1;
            e->ty_stuck = 0;
        }
        if (p->dead || (e->flags & EF_HOLD)) {
            ty_anim(e, TY_STAND_ANIM, 0);
            dog_enter(e, TY_STAND);
            break;
        }
        ty_turn(e, e->has_goal ? e->goal_x : p->x, e->has_goal ? e->goal_z : p->z);
        step_box = 0;
        ty_step(e, i, d);
        e->ty_box = (uint8_t)step_box;
        ty_decide(e, p, d);
        break;
    case TY_ATTACK: {
        const typeof(ty_attack[0]) *a = &ty_attack[e->aggr];
        if (e->sub == 0) {
            ty_anim(e, a->anim, 0);
            e->sub = 1;
            e->timer2 = 0;
            if (e->aggr == 4)
                e->ty_wait[TY_BACKHAND] = 200;
        }
        if (e->aggr == 0 && e->key > 0 && e->key < 52 && (d > 0x1068 || !in_cone(e, p->x, p->z, 0x352))) {
            e->ty_wait[TY_BOTH] = 30; // he got away: not again so soon
            dog_enter(e, TY_WALK);
            break;
        }
        int done = ty_step(e, i, d), behind = 0;
        e->dir = (e->dir + turn_delta(e, p->x, p->z, a->turn)) & 32767;
        if (ty_reaches(e, p, d, a->part, &behind)) {
            int32_t y = p->y - 1500;
            const EnemyType *t = &types[e->type];
            int first = t->set_start[SET_PLAYER];
            sound_at(e, 2);
            game_blood(0, e->ty_px, y, e->ty_pz, e->dir, 25, p->y);
            // 0x8010432c from the front: thrown back; 0x801044a8 from behind: on his face
            const PlayerFling f[2] = { { (int16_t)(first + 2), (int16_t)(first + 3), -600, 112, 15 },
                                       { (int16_t)(first + 4), (int16_t)(first + 1), 500, 30, 60 } };
            if (game_player_damage(a->damage) == 2) {
                if (e->aggr == 0 && t->num_sets > SET_PLAYER) {
                    credit_kill(e, 0);
                    game_player_grabbed(1);
                    dog_enter(e, TY_FINISH);
                    ty_finish(e, p);
                    break;
                }
                game_player_killed();
            } else if (a->throws && t->num_sets > SET_PLAYER) {
                game_player_flung(&t->model, &f[behind], behind, behind ? e->dir : (e->dir + 16384) & 32767, 0x200);
            } else {
                game_player_hurt(((p->dir - e->dir + 8192) & 32767) < 16384 ? 2 : 1);
            }
        }
        if (done) {
            if (e->aggr == 1 || e->aggr == 2)
                e->ty_wait[TY_PUNCHES] = 35;
            else if (e->aggr == 3)
                e->ty_wait[TY_SWING] = 50;
            dog_enter(e, TY_WALK);
        }
        break;
    }
    case TY_FINISH:
        ty_finish(e, p);
        break;
    case TY_FLINCH:
        e->dir = (e->dir + turn_delta(e, p->x, p->z, 8)) & 32767;
        if (ty_step(e, i, d))
            dog_enter(e, TY_WALK);
        break;
    case TY_DOWN: { // falls, then lies until the room script wakes him (member 0x17, obj+0x1d4)
        const ModelAnim *a = &anim_model(e)->anims[e->anim];
        if (e->key + 1 < a->count)
            anim_step(e, NULL);
        else if (e->trigger) {
            e->trigger = 0;
            e->hp = ty_life(e);
            dog_enter(e, TY_RISE);
            ty_anim(e, 11, 0);
        }
        break;
    }
    case TY_RISE:
        if (anim_step(e, NULL))
            dog_enter(e, TY_WALK);
        break;
    default:
        anim_step(e, NULL);
        break;
    }
}

// ---------------------------------------------------------------- arms
// The zombie arms through the boarded windows (type 0x2d, overlay at
// 0x80100000; docs/enemy-others.md section 7). One model holds a left and a
// right arm (parts 1-7 and 8-14); spawn variant bit 0 picks one, the other
// is never drawn. An arm waits inside the wall, comes out when Leon passes,
// waves, reaches for him and holds him a while, then pulls back for good.
// It does no damage; any hit sends it back.
#define TYPE_ARM 0x2d
#define ARM_HIDDEN 10           // mode 0 (0x8010050c / 0x80100674)
#define ARM_WAVE 11             // mode 1 (0x801007a8 / 0x80100830)
#define ARM_REACH 12            // mode 3 (0x801009a0 / 0x80100a90)
#define ARM_HOLD 13             // mode 4 (0x80100b68), Leon's side 0x801011fc
#define ARM_RETRACT 14          // mode 5 (0x80100d34)
#define ARM_JOIN 15             // mode 6 (0x80100e40): holds on with another arm
#define ARM_GONE 22             // mode 7: nothing more (>= ST_DYING: never hit)
#define ARM_HAND0 3             // hand part of each arm (0x8010138a + variant * 7)
#define ARM_SET_PLAYER 2        // Leon held (0), let go (1)


static int is_arm(const Enemy *e) { return types[e->type].type == TYPE_ARM; }

// World position of a part's joint from the shown pose (M = M_parent *
// T(pos) * Rx * Ry * Rz, then the enemy's turn about y like glRotateYi).

static void arm_bone(const Enemy *e, int bone, int32_t *x, int32_t *y, int32_t *z)
{
    bone_point(e, bone, NULL, x, y, z);
}

// The joint of bone (or a point in its own frame) relative to the character's
// place, unturned: the skeleton of m in the pose rot (bone b's turn at
// rot[3 b], bones beyond max use bone 0's) with the root at ofs.
static void chain_point(const Model *m, const int16_t *rot_all, int max, const int16_t *ofs, int bone,
                        const int32_t *local, int32_t t[3])
{
    // fixed point (4096 = 1): the ARM9 has no FPU
    int chain[16], n = 0;
    for (int b = bone; b >= 0 && n < 16; b = m->bones[b].parent)
        chain[n++] = b;
    int32_t r[3][3] = { { 4096, 0, 0 }, { 0, 4096, 0 }, { 0, 0, 4096 } };
    t[0] = t[1] = t[2] = 0;
    for (int c = n - 1; c >= 0; c--) {
        int b = chain[c];
        int32_t p[3];
        for (int j = 0; j < 3; j++)
            p[j] = m->bones[b].parent < 0 ? ofs[j] : m->bones[b].pos[j];
        for (int j = 0; j < 3; j++)
            t[j] += (r[j][0] * p[0] + r[j][1] * p[1] + r[j][2] * p[2]) >> 12;
        if (c == 0 && !local)
            break; // the joint itself: its own turn does not move it
        const int16_t *rot = rot_all + 3 * (b < max ? b : 0);
        int32_t cx = cosLerp(rot[0]), sx = sinLerp(rot[0]), cy = cosLerp(rot[1]), sy = sinLerp(rot[1]);
        int32_t cz = cosLerp(rot[2]), sz = sinLerp(rot[2]);
        // Rx * Ry * Rz
        int32_t q[3][3] = {
            { (cy * cz) >> 12, (-cy * sz) >> 12, sy },
            { (cx * sz + ((sx * sy) >> 12) * cz) >> 12, (cx * cz - ((sx * sy) >> 12) * sz) >> 12, (-sx * cy) >> 12 },
            { (sx * sz - ((cx * sy) >> 12) * cz) >> 12, (sx * cz + ((cx * sy) >> 12) * sz) >> 12, (cx * cy) >> 12 },
        };
        int32_t nr[3][3];
        for (int i = 0; i < 3; i++)
            for (int j = 0; j < 3; j++)
                nr[i][j] = (r[i][0] * q[0][j] + r[i][1] * q[1][j] + r[i][2] * q[2][j]) >> 12;
        memcpy(r, nr, sizeof(r));
        if (c == 0)
            for (int j = 0; j < 3; j++)
                t[j] += (r[j][0] * local[0] + r[j][1] * local[1] + r[j][2] * local[2]) >> 12;
    }
}

// ... or a point in the part's own frame (local, as the PS1's part matrices)
static void bone_point(const Enemy *e, int bone, const int32_t *local, int32_t *x, int32_t *y, int32_t *z)
{
    int32_t t[3];
    int16_t bent[POSE_BONES][3];
    const int16_t *rot = &e->pose_rot[0][0];
    if ((e->ag_bend[0] || e->ag_bend[1]) && is_alligator(e)) { // as draw_bone
        memcpy(bent, e->pose_rot, sizeof(bent));
        bent[6][2] = (bent[6][2] + e->ag_bend[0] * 8) & 32767;
        bent[7][2] = (bent[7][2] + e->ag_bend[1] * 8) & 32767;
        rot = &bent[0][0];
    }
    chain_point(&types[e->type].model, rot, POSE_BONES, e->pose_ofs, bone, local, t);
    if (e->tilt && (is_vine(e) || is_moth(e))) { // Ivy's own, the moth on a wall: bent about z first
        int32_t ct = cosLerp(e->tilt), st = sinLerp(e->tilt), x0 = t[0];
        t[0] = (ct * x0 - st * t[1]) >> 12;
        t[1] = (st * x0 + ct * t[1]) >> 12;
    }
    int32_t cd = cosLerp(e->dir), sd = sinLerp(e->dir);
    int32_t wx = (cd * t[0] + sd * t[2]) >> 12, wy = t[1], wz = (-sd * t[0] + cd * t[2]) >> 12;
    if (e->roll && !e->surface) { // drawn turned about x after its facing (glRotateXi first)
        int32_t cr = cosLerp(e->roll), sr = sinLerp(e->roll), y0 = wy;
        wy = (cr * y0 - sr * wz) >> 12;
        wz = (sr * y0 + cr * wz) >> 12;
    }
    *x = e->x + wx;
    *y = e->y + wy;
    *z = e->z + wz;
}

static void arm_hand(const Enemy *e, int32_t *x, int32_t *y, int32_t *z)
{
    if (!e->pose_valid) {
        *x = e->x;
        *y = e->y - 1200;
        *z = e->z;
        return;
    }
    arm_bone(e, ARM_HAND0 + (e->flags & 1) * 7, x, y, z);
}

static uint32_t arm_hand_dist(const Enemy *e, const EnemyTarget *p)
{
    int32_t x, y, z;
    arm_hand(e, &x, &y, &z);
    float dx = (float)(p->x - x), dz = (float)(p->z - z);
    return (uint32_t)sqrtf(dx * dx + dz * dz);
}

static void arm_spawn(Enemy *e)
{
    e->hp = 250;
    e->floor_y = e->y;
    e->home_x = (int16_t)e->x;  // in the window
    e->home_z = (int16_t)e->z;
    e->home_dir = e->dir;
    e->timer = rnd() & 15;
    // the other arm's parts are never drawn (0x801000f8)
    e->hide_bones = (e->flags & 1) ? 0x00FE : 0x7F00;
    e->hidden = 1;
    set_anim(e, SET_GAIT, 0, 0);
    dog_enter(e, ARM_HIDDEN);
}

static void arm_retract(Enemy *e)
{
    dog_enter(e, ARM_RETRACT);
}

static void arm_shot(Enemy *e)
{
    if (e->state == ARM_RETRACT || e->state >= ARM_GONE || e->state == ARM_HOLD)
        return;
    sound_at(e, (rnd() & 1) ? 2 : 3);
    e->hp = 250;
    arm_retract(e);
}

static void arm_home(Enemy *e)
{
    e->x = e->home_x;
    e->z = e->home_z;
    e->hidden = 0;
    if (!arm_sound_pause) {
        sound_at(e, 4);
        arm_sound_pause = 60;
    }
    dog_enter(e, ARM_WAVE);
}

// Leon's side of the hold (0x801011fc): he turns to the arm (round if it got
// him from behind), plays set 2's animation 0 until let go, then 1.
static void arm_player(const Enemy *e)
{
    const EnemyType *t = &types[e->type];
    const Model *m = &t->model;
    int base = t->num_sets > ARM_SET_PLAYER ? t->set_start[ARM_SET_PLAYER] : 0;
    if (grab.step == 5) {
        if (++grab.key >= m->anims[grab.anim].count) {
            grab.enemy = -1;
            game_player_grabbed(0);
            return;
        }
    } else {
        grab.anim = base;
        grab.key = (grab.key + 1) % (m->anims[base].count ? m->anims[base].count : 1);
    }
    game_player_pose(m, grab.anim, grab.key, grab.ax, grab.az, grab.dir);
}

static void arm_tick(Enemy *e, int i, const EnemyTarget *p, uint32_t d)
{
    int16_t home_dir = e->home_dir;
    switch (e->state) {
    case ARM_HIDDEN:
        // check (0x8010050c): Leon near and in front
        if (e->sub > 1 && d < 2500 && in_cone(e, p->x, p->z, 0x400)) {
            arm_home(e);
            break;
        }
        if (e->sub == 2 && d < 3000 && in_cone(e, p->x, p->z, 0x2f8)) {
            e->sub = 3;
            e->hidden = 0;
            set_anim(e, SET_GAIT, 0, 0);
            break;
        }
        switch (e->sub) {
        case 0: // inside the wall, 400 back
            set_anim(e, SET_GAIT, 0, 0);
            e->sub = 1;
            e->x = e->home_x;
            e->z = e->home_z;
            e->x -= (400 * cosLerp(e->dir)) >> 12;
            e->z += (400 * sinLerp(e->dir)) >> 12;
            break;
        case 1:
            if (e->timer-- == 0)
                e->sub = 2;
            break;
        case 3: // slides out
            if (anim_step(e, NULL)) {
                arm_home(e);
            } else if (e->key <= 10) {
                e->x += (50 * cosLerp(e->dir)) >> 12;
                e->z -= (50 * sinLerp(e->dir)) >> 12;
            }
            break;
        }
        break;
    case ARM_WAVE:
        if (e->sub && !p->dead && p->can_grab && arm_hand_dist(e, p) < 900) {
            dog_enter(e, ARM_REACH);
            break;
        }
        if (e->sub == 0) {
            set_anim(e, SET_GAIT, 1 + (rnd() & 1), 0);
            e->timer = (rnd() & 0x1F) + 0x3C;
            e->sub = 1;
            if (rnd() & 1)
                sound_at(e, (rnd() & 1) ? 0 : 1);
        }
        {
            int dd = ((e->dir + turn_delta(e, p->x, p->z, 0x20) - home_dir + 16384) & 32767) - 16384;
            if (dd > 0x180 * 8)
                dd = 0x180 * 8;
            if (dd < -0x180 * 8)
                dd = -0x180 * 8;
            e->dir = (home_dir + dd) & 32767;
        }
        anim_step(e, NULL);
        if (e->timer-- == 0)
            arm_retract(e);
        break;
    case ARM_REACH:
        if (e->sub && e->key > 4 && !arm_cooldown && !p->dead && p->can_grab && arm_hand_dist(e, p) < 600) {
            dog_enter(e, ARM_HOLD);
            break;
        }
        if (e->sub && e->key > 4 && grab.enemy >= 0 && is_arm(&enemies[grab.enemy]) && arm_hand_dist(e, p) < 600) {
            dog_enter(e, ARM_JOIN);
            break;
        }
        if (e->sub == 0) {
            set_anim(e, SET_GAIT, 3, 0);
            e->sub = 1;
        }
        turn_toward(e, p->x, p->z, 0x30);
        if (anim_step(e, NULL))
            arm_retract(e);
        break;
    case ARM_HOLD:
        if (e->sub == 0) {
            set_anim(e, SET_GAIT, 5, 0);
            e->sub = 1;
            e->timer2 = 0x96;
            grab.enemy = i;
            grab.step = 1;
            grab.key = 0;
            grab.ax = p->x;
            grab.az = p->z;
            // Leon faces the arm; got from behind (FUN_800152b0) he looks away
            int to_arm = (int)(atan2f((float)-(e->home_z - p->z), (float)(e->home_x - p->x)) * 32768.0f /
                               (2.0f * 3.14159265f)) & 32767;
            int behind = ((p->dir - to_arm + 8192) & 32767) >= 16384;
            grab.dir = behind ? (to_arm + 16384) & 32767 : to_arm;
            game_player_grabbed(1);
            game_player_voice((rnd() & 1) ? 2 : 0);
        }
        if (e->sub == 1) {
            if (e->key == 0)
                sound_at(e, (rnd() & 1) ? 5 : 7);
            anim_step(e, NULL);
            e->timer2 -= 1 + (p->pressed ? 2 : 0);
            if (e->timer2 < 0) {
                e->sub = 2;
                grab.step = 5;
                grab.key = 0;
                grab.anim = types[e->type].set_start[ARM_SET_PLAYER] + 1;
            }
        } else if (e->sub == 2) {
            arm_cooldown = 120;
            arm_retract(e);
        }
        break;
    case ARM_JOIN:
        if (e->sub == 0) {
            set_anim(e, SET_GAIT, 5, 0);
            e->sub = 1;
        }
        anim_step(e, NULL);
        if (grab.enemy < 0 || !is_arm(&enemies[grab.enemy]) || grab.step == 5)
            dog_enter(e, ARM_WAVE);
        break;
    case ARM_RETRACT:
        if (e->sub == 0) {
            set_anim(e, SET_GAIT, 4, 0);
            e->sub = 1;
            sound_at(e, 6);
        }
        if (anim_step(e, NULL)) {
            e->hidden = 1;
            e->timer = (rnd() & 0x1F) + 0x1E;
            dog_enter(e, ARM_GONE);
            break;
        }
        e->x -= (30 * cosLerp(e->dir)) >> 12;
        e->z += (30 * sinLerp(e->dir)) >> 12;
        break;
    default:
        break;
    }
    if (grab.enemy == i)
        arm_player(e);
}

// ---------------------------------------------------------------- moth
// The giant moth (type 0x3a, room 613; overlay 0x80100000, docs/enemy-
// others.md section 8). Mostly on the floor: it rests, crawls at Leon,
// turns about, and takes off in arcs (vertical speed and gravity per flight
// class, y += vertical speed a tick: FUN_80014cf0), ramming Leon on the way
// (20 HP) or clinging to him (3 HP every 4 ticks until he shakes it off).
// Hurt to two thirds and to one third it flies off to rest on a wall; it
// also dusts spores from above. Variant 0x10 starts on the wall and waits for
// the room script (member 0x17) or a hit. Magnums, shotguns and the bowgun
// knock it out of the air. States as its AI modes (obj+5 of routine 1,
// table 0x80104a5c) + 1.
#define TYPE_MOTH 0x3a
enum {
    MO_IDLE = 1,                // mode 0 (0x801004a0): rests 30-61 ticks (20 after a hit)
    MO_DECIDE,                  // mode 1 (0x80100558)
    MO_HOP,                     // mode 2 (0x80100738): take off, arc, land, wait
    MO_CLING,                   // mode 3 (0x80100c50): onto Leon, holds, lets go
    MO_TURN,                    // mode 4 (0x8010117c): turns to Leon, wobbling
    MO_WALK,                    // mode 5 (0x801014d8): walks at Leon for half the way
    MO_AWAY,                    // mode 6 (0x80101674): turns about towards a wall
    MO_WALL,                    // mode 7 (0x80101808): lands on a wall, rests, leaves
    MO_SPORE,                   // mode 8 (0x80101b9c): rises, flutters, dusts spores
    MO_CRAWL,                   // mode 9 (0x80101e04): crawls at Leon (no wings, or far)
    MO_PERCH,                   // mode 10 (0x801020f0): variant 0x10 on the wall
    MO_GLIDE,                   // mode 11 (0x80102220): take off, long glide, land
    MO_FLEE,                    // mode 12 (0x801026fc): walks off for 450 ticks
    MO_BURN,                    // routine 2, the flamethrower's step 2 (0x80103060): the wings burn off
    MO_FALL,                    // routine 2, magnums / shotguns / bowgun (0x80102b14): knocked down
};
#define MO_HEIGHT 0x30F         // flying height over the floor
#define MO_REACH 0x73A          // FUN_80104448: within 1850 ...
#define MO_CONE 0x180           // ... and +-0x180 of its facing
#define MO_RAM_DAMAGE 20        // FUN_801044f4 (FUN_8003cf38(20) / FUN_8006139c(20))
// flight class (obj+0x222, table 0x80104ab0): forward speed, the vertical
// speed the take-off ends below, gravity
static const int16_t mo_flight[4][3] = { { 500, -140, 10 }, { 360, -340, 30 }, { 180, -320, 40 }, { 10, -200, 40 } };

static int is_moth(const Enemy *e) { return types[e->type].type == TYPE_MOTH; }

// Its effects (table 0x80104c44: id, sub, size) from the middle of a part towards Leon
// (0x8010468c) ...
static const struct { uint8_t id, sub; uint16_t size; } mo_fx[14] = {
    { 0, 0x19, 0x2000 }, { 0, 0x19, 0x2800 }, { 0, 1, 0x1800 }, { 5, 4, 0x1000 }, { 5, 1, 0x1000 }, { 0x20, 0, 0x2800 },
    { 0x21, 0, 0x2000 }, { 5, 4, 0x1800 }, { 4, 0x0F, 0x1000 }, { 4, 0x0F, 0x1800 }, { 6, 0, 0x1000 }, { 4, 0x0C, 0x2000 },
    { 0, 9, 0x2800 }, { 5, 1, 0x1800 } };
#define MO_FX_FLOOR 6           // the dust its wings stir up, on the floor
static void moth_effect(Enemy *e, int part, int kind)
{
    int32_t x, y, z;
    if (!e->pose_valid)
        update_pose(e);
    bone_point(e, part, NULL, &x, &y, &z);
    game_enemy_effect(mo_fx[kind].id, mo_fx[kind].sub, x, y, z, mo_fx[kind].size / 64, angle_to(e, leon_x, leon_z) / 8);
}

// ... or from one of 18 points along its facing (0x801047b8, table 0x80104c98: part, x, y, z)
static void moth_effect_at(Enemy *e, int kind, int at)
{
    static const int16_t points[18][4] = {
        { 3, 0, 0, 0 }, { 3, -200, 0, -1400 }, { 3, 400, 0, -800 }, { 4, 0, 0, -500 }, { 5, 0, 0, 0 }, { 5, 200, 0, 1300 },
        { 5, -300, 0, 900 }, { 6, 0, 0, 400 }, { 3, -600, -200, -1300 }, { 3, 500, -100, -1400 }, { 5, 700, -300, 1500 },
        { 5, -400, -200, 1600 }, { 0, 0, -300, 0 }, { 0, 0, -290, 0 }, { 0, -500, -300, 600 }, { 0, -750, 50, -450 },
        { 0, -900, -50, 200 }, { 0, -1000, 300, -700 } };
    const int16_t *q = points[at];
    const int32_t local[3] = { q[1], q[2], q[3] };
    int32_t x, y, z;
    if (!e->pose_valid)
        update_pose(e);
    if (kind == MO_FX_FLOOR) { // under the part, the point turned with its body only (0x801048d4)
        bone_point(e, q[0], NULL, &x, &y, &z);
        x += (q[1] * cosLerp(e->dir) + q[3] * sinLerp(e->dir)) >> 12;
        z += (-q[1] * sinLerp(e->dir) + q[3] * cosLerp(e->dir)) >> 12;
        y = e->floor_y;
    } else {
        bone_point(e, q[0], local, &x, &y, &z);
    }
    game_enemy_effect(mo_fx[kind].id, mo_fx[kind].sub, x, y, z, mo_fx[kind].size / 64, e->dir / 8);
}

static void moth_dust(Enemy *e) // 0x801008ac: taking off, landing, rising to dust its spores
{
    static const uint8_t at[6] = { 1, 8, 3, 10, 6, 7 };
    for (int k = 0; k < 6; k++)
        moth_effect_at(e, MO_FX_FLOOR, at[k]);
}

static const uint8_t mo_hit_fx[20] = { 0, 0, 0, 0, 0, 1, 1, 1, 1, 3, 3, 9, 1, 1, 11, 0, 3, 3, 0, 3 }; // 0x80104b6b
static void moth_light_fx(Enemy *e, int weapon) // 0x80102850: in the middle or 300 over it (0x80104b7f)
{
    if ((0x2A3FC >> weapon & 1) && !e->mo_onwall)
        moth_effect_at(e, mo_hit_fx[weapon], 12);
    else
        moth_effect(e, 0, mo_hit_fx[weapon]);
}

// Its wings beat over the animation (0x801040c0: 0x8010416c 12 ticks after a hit on the floor,
// 0x8010420c while they burn): from -256 up to 768 and back, 512 a tick (0x80104324)
static void moth_beat(Enemy *e, int ticks)
{
    e->mo_beat = (uint8_t)ticks;
    e->mo_beat_at = -256;
    e->mo_beat_down = 0;
}

static void moth_beat_tick(Enemy *e)
{
    if (!e->mo_beat)
        return;
    if (e->mo_beat != 255)
        e->mo_beat--;
    e->mo_beat_at += e->mo_beat_down ? -512 : 512;
    if (e->mo_beat_at >= 768 || e->mo_beat_at <= -256) {
        e->mo_beat_at = e->mo_beat_down ? -256 : 768;
        e->mo_beat_down ^= 1;
    }
    e->pose_valid = 0;
}

static void moth_beat_pose(Enemy *e) // parts 3 and 4, mirrored 5 and 6 (0x8010400c)
{
    for (int k = 3; k < 7; k++) {
        e->pose_rot[k][0] = (int16_t)((k < 5 ? -e->mo_beat_at : e->mo_beat_at) * 8 & 32767);
        e->pose_rot[k][1] = 0;
    }
}

static void moth_spawn(Enemy *e)
{
    e->hp = easy() ? 200 : 250;  // 0x801001ac
    e->floor_y = e->y < -1800 ? 0 : e->y;
    e->mo_wings = 1;            // obj+0x221 bit 0
    e->mo_wing_hp = 30;         // obj+0x22f (0x80100358)
    e->mo_rests = 2;            // obj+0x22d
    if (e->flags & 0x10) {
        e->mo_onwall = 1;
        e->mo_air = 1;
        set_anim(e, SET_GAIT, 8, 0);
        dog_enter(e, MO_PERCH);
    } else {
        e->y = e->floor_y;
        set_anim(e, SET_GAIT, 0, 0);
        dog_enter(e, MO_IDLE);
    }
}

// x, z, forward speed and vertical speed along its facing + off (FUN_80014cf0)
static void moth_fly(Enemy *e, int i, int16_t off)
{
    move_dir(e, i, (int16_t)((e->dir + off) & 32767), e->speed);
    e->y += e->vspeed;
}

// Within reach of Leon, in its cone, he alive and not held (FUN_80104448)
static int moth_reaches(const Enemy *e, const EnemyTarget *p, uint32_t d)
{
    return d < MO_REACH && in_cone(e, p->x, p->z, MO_CONE) && !p->dead && p->can_grab && grab.enemy < 0;
}

// Two thirds and one third of its HP send it off to rest (0x801029dc); a
// hit on the wall too
static void moth_hurt_check(Enemy *e)
{
    if (e->mo_onwall)
        e->mo_rest = 1;
    int max = easy() ? 200 : 250;
    if (e->mo_rests && !e->mo_rest && e->mo_wings && e->hp < e->mo_rests * max / 3) {
        e->mo_rest = 1;
        e->mo_rests--;
    }
}

// ... and flies off then (0x801006f4)
static int moth_to_rest(Enemy *e)
{
    if (!(e->flags & 1) && e->mo_rest && e->mo_wings) {
        dog_enter(e, MO_AWAY);
        return 1;
    }
    return 0;
}

static void moth_cling_start(Enemy *e)
{
    dog_enter(e, MO_CLING);
}

// The ram on the way (FUN_801044f4): Leon, else the partner, thrown back
// (FUN_80104614: routine 2, state 2 + side); once a flight
static void moth_ram(Enemy *e, const EnemyTarget *p, uint32_t d)
{
    if (e->mo_rammed || !e->mo_bump)
        return;
    e->dir = (e->dir + turn_delta(e, p->x, p->z, 4)) & 32767;
    EnemyTarget her;
    if (!moth_reaches(e, p, d)) { // not Leon: the partner (0x80104590)
        if (!partner_target(&her) || !moth_reaches(e, &her, (uint32_t)partner_distance(e)))
            return;
        p = &her;
    }
    sound_at(e, 4);
    if (p->partner) {
        partner_bitten(e, MO_RAM_DAMAGE);
    } else if (game_player_damage(MO_RAM_DAMAGE) == 2) {
        game_player_killed();
    } else {
        game_player_hurt(((p->dir - e->dir + 8192) & 32767) < 16384 ? 2 : 1);
    }
    e->mo_rammed = 1;
    e->dir = (e->dir + ((rnd() & 1) ? 0x80 : -0x80) * 8) & 32767;
}

// mid-air: a wall when it may rest (mode 7), Leon when it may cling (mode 3),
// while it moves up or down slowly (|vertical speed| < 2 x gravity)
static int moth_air_checks(Enemy *e, const EnemyTarget *p, uint32_t d, int blocked)
{
    if (abs(e->vspeed) >= 2 * e->mo_grav)
        return 0;
    if (e->mo_wall_ok && blocked) {
        dog_enter(e, MO_WALL);
        return 1;
    }
    if (e->mo_grab && moth_reaches(e, p, d)) {
        moth_cling_start(e);
        return 1;
    }
    return 0;
}

// take-off (0x801007b0): rising faster and faster until the class's speed
static void moth_takeoff(Enemy *e)
{
    int c = e->mo_class < 4 ? e->mo_class : 3;
    if (e->sub2 == 0) {
        e->sub2 = 1;
        e->vspeed = -20;
        e->speed = 0;
        e->mo_grav = mo_flight[c][2];
        e->mo_air = 1;
        e->mo_rammed = 0;
        set_anim(e, SET_GAIT, 1, 0);
        moth_dust(e);
    }
    e->vspeed -= 20;
    e->y += -0x36 + (e->vspeed >> 4);
    if (e->vspeed < mo_flight[c][1]) {
        e->sub = 1;
        e->sub2 = 0;
        e->speed = mo_flight[c][0];
        set_anim(e, SET_GAIT, 4, 0);
    }
}

// the landing (0x80100ae4): onto the floor, a small bounce, slowing down
static void moth_landing(Enemy *e, int i)
{
    if (e->sub2 == 0) {
        e->sub2 = 1;
        set_anim(e, SET_GAIT, 0, 0);
        e->y = e->floor_y;
        e->vspeed = -80;
        moth_dust(e);
        sound_at(e, 7);
    }
    moth_fly(e, i, 0);
    e->speed -= 10;
    if (e->speed < 11)
        e->speed = 5;
    e->vspeed += 30;
    if (e->vspeed > 0 && e->y >= e->floor_y) {
        e->y = e->floor_y;
        e->sub = 3;
        e->sub2 = 0;
        e->mo_air = 0;
        sound_at(e, 7);
    }
}

// after it: 15-30 ticks, then decides again (crawls when Leon is dead)
static void moth_landed(Enemy *e, const EnemyTarget *p)
{
    if (e->sub2 == 0) {
        e->sub2 = 1;
        e->timer = (rnd() & 15) + 15;
    }
    if (--e->timer <= 0)
        dog_enter(e, p->dead ? MO_CRAWL : MO_DECIDE);
    else
        moth_to_rest(e);
}

// the arc of mode 2 (0x8010092c): gravity all the way; lands within its
// flying height over the floor on the way down
static void moth_arc(Enemy *e, int i, const EnemyTarget *p, uint32_t d)
{
    moth_ram(e, p, d);
    e->vspeed += e->mo_grav;
    int32_t x0 = e->x, z0 = e->z;
    moth_fly(e, i, 0);
    int blocked = e->speed > 8 && abs(e->x - x0) + abs(e->z - z0) < e->speed / 2;
    if (e->vspeed < 0 || e->y + MO_HEIGHT < e->floor_y) {
        moth_air_checks(e, p, d, blocked);
    } else {
        e->sub = 2;
        e->sub2 = 0;
    }
}

// the glide of mode 11 (0x80102298): up until it stops rising, down to half
// that height, there gravity turns about (it levels out), then holds; lands
// within 0xc3 of the floor
static void moth_glide(Enemy *e, int i, const EnemyTarget *p, uint32_t d)
{
    moth_ram(e, p, d);
    e->vspeed += e->mo_grav;
    int32_t x0 = e->x, z0 = e->z;
    moth_fly(e, i, 0);
    int blocked = e->speed > 8 && abs(e->x - x0) + abs(e->z - z0) < e->speed / 2;
    switch (e->mo_phase) {
    case 0:
        if (e->vspeed >= 0) {
            e->mo_phase = 1;
            e->mo_apex = (int16_t)((e->y - e->floor_y) >> 1);
        }
        break;
    case 1:
        if (e->y >= e->mo_apex) {
            e->mo_phase = 2;
            e->mo_grav = (int16_t)-e->mo_grav;
        }
        break;
    case 2:
        if (e->floor_y <= e->y + 0xC3) {
            e->sub = 2;
            e->sub2 = 0;
            return;
        }
        if (e->vspeed <= e->mo_grav) {
            e->mo_phase = 3;
            e->vspeed = (int16_t)abs(e->mo_grav);
            e->mo_grav = 0;
        }
        break;
    default:
        if (e->floor_y <= e->y + 0xC3) {
            e->sub = 2;
            e->sub2 = 0;
            return;
        }
        break;
    }
    if (e->mo_phase < 2)
        moth_air_checks(e, p, d, blocked);
}

// the walk at Leon (FUN_801013ec): the zone path, turning by the mode's
// rate (away when he is dead); 75 a tick, 50 with wings (the PS1 halves it
// on some keys and wobbles the model; not here)
static void moth_walk_on(Enemy *e, int i, const EnemyTarget *p)
{
    int32_t gx = e->has_goal ? e->goal_x : p->x, gz = e->has_goal ? e->goal_z : p->z;
    int t = turn_delta(e, gx, gz, e->mo_turn);
    e->dir = (e->dir + (p->dead ? -t : t)) & 32767;
    anim_step(e, NULL);
    move_dir(e, i, e->dir, e->mo_wings ? 50 : 75);
}

// its wobble about x (obj+0x74) while it turns, walks, turns away and crawls: table
// 0x80104ad0 by a tick counter (RE2 units); 0 in the other modes
static const int8_t mo_wobble[8] = { 0, 12, 24, 12, 0, -12, -24, -12 };
#define MO_WALL_PITCH (-0x400 * 8) // obj+0x78 on a wall (0x801018f4, 0x8010218c): anim 8

static void moth_tick(Enemy *e, int i, const EnemyTarget *p, uint32_t d)
{
    e->roll = 0;
    moth_beat_tick(e);
    if (!e->hit_lock)
        e->mo_struck = 0;
    if (e->mo_flames)
        e->mo_flames--;
    if (e->mo_burning)
        e->hit_lock = 2; // out of reach of shots (obj+0x1d3 | 0x80)
    if (e->iv_shots && !(rnd() & 3)) { // struck by the Spark Shot it smokes (obj+0x233)
        e->iv_shots--;
        moth_effect_at(e, 10, rnd() & 3);
        moth_effect_at(e, 10, (rnd() & 3) | 4);
    } else if (e->iv_shots) {
        e->iv_shots--;
        moth_effect(e, rnd() % 3, 10);
    }
    if (e->mo_cool)
        e->mo_cool--;
    if (moth_clinging && grab.enemy != i) // another one holds Leon (0x800c77f0 & 0x20)
        e->mo_cool = 60;
    switch (e->state) {
    case MO_IDLE:
        if (e->sub == 0) {
            e->sub = 1;
            e->timer = e->mo_quick ? 20 : (rnd() & 0x1F) + 30;
            e->mo_quick = 0;
            set_anim(e, SET_GAIT, 0, 0);
        }
        anim_step(e, NULL);
        if (--e->timer <= 0)
            dog_enter(e, MO_DECIDE);
        break;
    case MO_DECIDE: { // 0x80100558: far - walk or turn (tables 0x80104a90), crawl without wings;
                      // within 6000 and no cooldown: turn, or spores one time in eight (0x80104a98)
        int r = rnd() & 7;
        if (d > 6000 || e->mo_cool) { // class 0 over 10000, else 1; it rams on the way
            e->mo_class = d > 10000 ? 0 : 1;
            dog_enter(e, !e->mo_wings ? MO_CRAWL : (r & 1) ? MO_TURN : MO_WALK);
            e->mo_bump = 1;
            e->mo_grab = 0;
        } else {                      // class 2; it clings
            e->mo_class = 2;
            dog_enter(e, e->mo_wings && r == 0 ? MO_SPORE : MO_TURN);
            e->mo_bump = 0;
            e->mo_grab = 1;
        }
        anim_step(e, NULL);
        moth_to_rest(e);
        break;
    }
    case MO_HOP: // 0x80100738: steps 0 take-off, 1 arc, 2 landing, 3 wait
        anim_step(e, NULL);
        if (e->sub == 0)
            moth_takeoff(e);
        else if (e->sub == 1)
            moth_arc(e, i, p, d);
        else if (e->sub == 2)
            moth_landing(e, i);
        else
            moth_landed(e, p);
        break;
    case MO_GLIDE: // 0x80102220 / table 0x80104b10
        anim_step(e, NULL);
        if (e->sub == 0) {
            moth_takeoff(e);
            e->mo_phase = 0;
        } else if (e->sub == 1) {
            moth_glide(e, i, p, d);
        } else if (e->sub == 2) {
            moth_landing(e, i);
        } else {
            moth_landed(e, p);
        }
        break;
    case MO_TURN: { // 0x8010117c: turns 0x30 a tick (away when Leon is dead) for up to 60 ticks,
                    // wobbling in bouts of 15-30; then the glide, or crawls without wings
        int t = turn_delta(e, p->x, p->z, 0x30);
        if (e->sub == 0) {
            e->sub = 1;
            e->timer2 = 60;
            e->timer = (rnd() & 15) + 15;
            set_anim(e, SET_GAIT, 3, 0);
        }
        e->dir = (e->dir + (p->dead ? -t : t)) & 32767;
        e->roll = (int16_t)(mo_wobble[e->timer & 7] * 8); // obj+0x158 & 7
        anim_step(e, NULL);
        if (--e->timer <= 0) {
            e->timer = (rnd() & 15) + 15;
            set_anim(e, SET_GAIT, e->anim == types[e->type].set_start[SET_GAIT] + 3 ? 0 : 3, 0);
        }
        if (--e->timer2 <= 0 || t == 0)
            dog_enter(e, e->mo_wings && !p->dead ? MO_GLIDE : MO_CRAWL);
        else if (!e->mo_wings && !e->mo_cool && moth_reaches(e, p, d))
            moth_cling_start(e);
        else
            moth_to_rest(e);
        break;
    }
    case MO_WALK: // 0x801014d8: half the way at 50 a tick, then the glide; the class goes up
                  // (far: decides again over 10000 / 6000; class 1 within: clings, no ram)
        if (e->sub == 0) {
            e->sub = 1;
            set_anim(e, SET_GAIT, 2, 0);
            e->timer = (int16_t)((d >> 1) / 50);
            e->mo_turn = 0x10;
        }
        e->roll = (int16_t)(mo_wobble[(e->timer >> 1) & 7] * 8); // (obj+0x158 & 0xe) / 2
        moth_walk_on(e, i, p);
        if (--e->timer <= 0) {
            int next = MO_GLIDE;
            if (e->mo_class == 0 && d > 10000) {
                next = MO_DECIDE;
            } else if (e->mo_class == 1) {
                if (d > 6000) {
                    next = MO_DECIDE;
                } else {
                    e->mo_bump = 0;
                    e->mo_grab = 1;
                }
            }
            e->mo_class++;
            dog_enter(e, next);
        } else {
            moth_to_rest(e);
        }
        break;
    case MO_AWAY: // 0x80101674: turns about to the nearer quarter of the way away from Leon,
                  // 0x30 a tick (0xd0 the other way round), then glides off and may rest on a wall
        if (e->sub == 0) {
            e->sub = 1;
            int a = (angle_to(e, p->x, p->z) / 8 + 0x800) & 0xFFF;
            int want = (a & 0xC00) + (a & 0x200) * 2;
            int diff = ((want - e->dir / 8) & 0xFFF);
            e->mo_turn = diff < 0x800 ? 0x30 : -0x30;
            e->timer2 = (int16_t)(diff < 0x800 ? diff : 0x1000 - diff);
            e->mo_target = (int16_t)want;
            set_anim(e, SET_GAIT, 3, 0);
        }
        e->dir = (e->dir + e->mo_turn * 8) & 32767;
        e->roll = (int16_t)(mo_wobble[(e->timer2 / 0x30) & 7] * 8); // its tick count (obj+0x16b)
        anim_step(e, NULL);
        e->timer2 -= 0x30;
        if (e->timer2 <= 0) {
            e->dir = (int16_t)((e->mo_target * 8) & 32767);
            e->mo_wall_ok = 1;
            e->mo_class = 1;
            dog_enter(e, MO_GLIDE);
        }
        break;
    case MO_WALL: // 0x80101808: lands on the wall (anim 5), rests 135-165 ticks or until hit,
                  // then leaves it backwards, spinning, and falls to the floor
    case MO_PERCH: // 0x801020f0: variant 0x10 - waits for the room script (member 0x17) or a hit
        if (e->sub == 0) {
            e->sub = 1;
            e->mo_onwall = 1;
            e->mo_rest = 0;
            set_anim(e, SET_GAIT, e->state == MO_WALL ? 5 : 8, 0);
            if (e->state == MO_PERCH)
                e->tilt = MO_WALL_PITCH;
            e->timer = (int16_t)((int8_t[]){ 0, 15, 0, -15, 0, 15, 0, -15 }[rnd() & 7] + 150);
            break;
        }
        if (e->sub == 1) {
            int done = anim_step(e, NULL);
            if (e->state == MO_WALL && done && e->anim != types[e->type].set_start[SET_GAIT] + 8) {
                set_anim(e, SET_GAIT, 8, 0);
                e->tilt = (int16_t)(e->tilt + MO_WALL_PITCH);
            }
            if (e->mo_rest || e->mo_burning || (e->state == MO_WALL ? --e->timer <= 0 : (e->trigger != 0))) {
                e->sub = 2;
                e->speed = -70;
                e->vspeed = 0;
                e->mo_base = e->dir;
                e->mo_turn = (rnd() & 1) ? 0x40 : (int8_t)0xC0;
                set_anim(e, SET_GAIT, 4, 0);
            }
            break;
        }
        anim_step(e, NULL);
        if (e->mo_burning) // 0x80103244
            moth_effect_at(e, 3, rnd() & 7);
        e->dir = (e->dir + e->mo_turn * 8) & 32767;
        e->tilt = e->tilt < -128 * 8 ? (int16_t)(e->tilt + 128 * 8) : 0; // back 128 a tick (0x80101a58)
        if (e->vspeed < 500)
            e->vspeed += 10;
        move_dir(e, i, (int16_t)((e->mo_base + 16384) & 32767), 70);
        e->y += e->vspeed;
        if (e->y + MO_HEIGHT >= e->floor_y) {
            e->y = e->floor_y;
            sound_at(e, 7);
            e->tilt = 0;
            e->mo_air = e->mo_onwall = e->mo_wall_ok = e->mo_rest = e->mo_burning = 0;
            dog_enter(e, MO_IDLE);
        }
        break;
    case MO_SPORE: // 0x80101b9c: up 0x6f a tick to its flying height, six bouts of 15 ticks
                   // fluttering 8 up / down (sound 5), spores below; down again
        if (e->sub == 0) {
            e->sub = 1;
            e->mo_air = 1;
            e->timer2 = 6;
            e->timer = 15;
            e->mo_turn = -8;
            e->mo_phase = 0;
            set_anim(e, SET_GAIT, 4, 0);
            moth_dust(e);
        }
        anim_step(e, NULL);
        if (e->sub == 1) {
            if (e->mo_phase == 0) {
                e->y -= 0x6F;
                if (e->y <= e->floor_y - MO_HEIGHT)
                    e->mo_phase = 1;
            } else {
                e->y += e->mo_turn;
                if (e->timer == 15 || e->timer == 7)
                    sound_at(e, 5);
                if (--e->timer <= 0) {
                    e->timer = 15;
                    e->mo_turn = (int8_t)-e->mo_turn;
                    if (--e->timer2 <= 0) {
                        e->sub = 2;
                        set_anim(e, SET_GAIT, 0, 0);
                    }
                }
            }
            if (e->timer2 < 6) { // spores: room effect 0x20 (entry 5 of 0x80104c44, FUN_801048d4)
                int32_t ox = 0x400 - (rnd() << 4), oz = (rnd() << 4) - 0x600; // in its frame
                int32_t c = cosLerp(e->dir), s = sinLerp(e->dir);
                game_enemy_effect(0x20, 0, e->x + ((ox * c + oz * s) >> 12), e->y - ((rnd() & 0x1F) * 8 + 0x32),
                             e->z + ((-ox * s + oz * c) >> 12), 0x2800 / 64, e->dir / 8);
            }
        } else {
            if (e->y < e->floor_y)
                e->y += 0x6F;
            if (e->y >= e->floor_y && anim_step(e, NULL)) {
                e->y = e->floor_y;
                e->mo_air = 0;
                dog_enter(e, MO_DECIDE);
            }
        }
        break;
    case MO_CRAWL: { // 0x80101e04: the zone path at Leon, 0x18 a tick, 75 (37 on slow keys) for
                     // its distance / 75 ticks, pausing; then turns (mode 4). Clings when close.
        if (e->sub == 0) {
            e->sub = 1;
            set_anim(e, SET_GAIT, 3, 0);
            e->timer = (int16_t)(d / 75);
            e->timer2 = (rnd() & 15) + 0x1F;
            e->mo_turn = 0x18;
        }
        if (e->sub == 1) {
            int32_t gx = e->has_goal ? e->goal_x : p->x, gz = e->has_goal ? e->goal_z : p->z;
            e->dir = (e->dir + turn_delta(e, gx, gz, 0x18)) & 32767;
            e->roll = (int16_t)(mo_wobble[(e->timer >> 1) & 7] * 8); // (obj+0x158 & 0xe) / 2
            anim_step(e, NULL);
            move_dir(e, i, e->dir, 75);
            if (--e->timer2 <= 0) {
                e->sub = 2;
                e->timer2 = (rnd() & 0x1F) + 15;
                set_anim(e, SET_GAIT, 0, 0);
            }
            if (--e->timer <= 0) {
                dog_enter(e, MO_TURN);
                break;
            }
        } else {
            anim_step(e, NULL);
            if (--e->timer2 <= 0 || d < 3000) {
                e->sub = 1;
                e->timer2 = (rnd() & 0x1F) + 15;
                set_anim(e, SET_GAIT, 3, 0);
            }
        }
        if (!e->mo_cool && !moth_clinging && moth_reaches(e, p, d))
            moth_cling_start(e);
        break;
    }
    case MO_FLEE: // 0x801026fc: walks off (50 a tick) for 450 ticks or until Leon is within 1700
        if (e->sub == 0) {
            e->sub = 1;
            e->timer = 450;
            e->mo_turn = 0x10;
            set_anim(e, SET_GAIT, 2, 0);
        }
        moth_walk_on(e, i, p);
        if (--e->timer <= 0 || d < 1700)
            dog_enter(e, MO_DECIDE);
        else
            moth_to_rest(e);
        break;
    case MO_CLING: // 0x80100c8c / 0x80100d8c / 0x80100f84
        if (e->sub == 0) { // onto him: (distance - 1000, 500 from behind) in 26 ticks
            int behind = ((p->dir - e->dir + 8192) & 32767) < 16384;
            e->sub = 1;
            e->timer = 26;
            e->speed = (int16_t)(((int)d - (behind ? 500 : 1000)) / 26);
            set_anim(e, SET_GAIT, 9, 0);
            moth_clinging = 1;
            grab.enemy = i;
            grab.step = 1;
            grab.key = 0;
            grab.ax = p->x;
            grab.az = p->z;
            grab.dir = (angle_to(e, p->x, p->z) + 16384) & 32767; // Leon faces the moth
            game_player_grabbed(1);
            game_player_voice((rnd() & 1) ? 2 : 0);
        }
        if (e->sub == 1) {
            move_dir(e, i, e->dir, e->speed);
            turn_toward(e, p->x, p->z, 0x18);
            if (!e->mo_wings)
                e->y -= 0x37;
            if (anim_step(e, NULL) || --e->timer <= 0) {
                set_anim(e, SET_GAIT, 10, 0);
                e->sub = 2;
                e->timer = 20;      // shaken off: -1 a key
                e->timer2 = 20;     // its hold: -3 a bite
                e->misses = 0;
            }
        } else if (e->sub == 2) {
            e->timer -= p->pressed ? 1 : 0;
            if (e->timer <= 0 || e->timer2 < 1) {
                e->sub = 3;
                e->sub2 = 0;
                break;
            }
            anim_step(e, NULL);
            if (!(rnd() & 7)) // blood at its forelegs (0x80104aec)
                moth_effect(e, (0x6 >> (rnd() & 3) & 1) ? 9 : 12, 2);
            e->y += (++e->misses & 2) ? 0x20 : -0x20;
            if ((e->misses & 3) == 0) {
                e->timer2 -= 3;
                if (game_player_damage(3) == 2) {
                    grab.step = 6;
                    e->sub = 3;
                    e->sub2 = 0;
                }
            }
        } else { // lets go: backwards 100, falling ever faster, spinning, onto the floor
            if (e->sub2 == 0) {
                e->sub2 = 1;
                e->speed = 100;
                e->vspeed = 40;
                e->mo_base = e->dir;
                set_anim(e, SET_GAIT, 4, 0);
                if (grab.enemy == i) {
                    grab.enemy = -1;
                    if (grab.step == 6)
                        held_killed();
                    else
                        game_player_grabbed(0);
                }
            }
            if (e->sub2 == 1) {
                if (e->vspeed < 500)
                    e->vspeed += 40;
                e->dir = (e->dir + 0x80 * 8) & 32767;
                move_dir(e, i, (int16_t)((e->mo_base + 16384) & 32767), e->speed);
                e->y += e->vspeed;
                anim_step(e, NULL);
                if (e->y + MO_HEIGHT >= e->floor_y) {
                    e->y = e->floor_y;
                    e->mo_air = 0;
                    moth_clinging = 0;
                    sound_at(e, 7);
                    if (e->mo_wings) {
                        e->mo_cool = 120;
                        dog_enter(e, MO_DECIDE);
                    } else {
                        e->sub2 = 2;
                        e->timer = 30;
                        set_anim(e, SET_GAIT, 0, 0);
                    }
                }
            } else if (--e->timer <= 0) {
                e->mo_cool = 60;
                dog_enter(e, MO_DECIDE);
            }
        }
        break;
    case MO_FALL: // 0x80102c3c: knocked out of the air - turned away from Leon, the arc down with
                  // gravity 40 (0x8010092c), landing, a pause (table 0x80104b94)
        anim_step(e, NULL);
        if (e->sub == 0) {
            e->sub = 1;
            e->speed = 0;
            if (e->vspeed < 0)
                e->vspeed = 40;
            e->mo_grav = 40;
            e->mo_bump = e->mo_grab = e->mo_wall_ok = 0;
            turn_toward(e, p->x, p->z, -0x100);
            set_anim(e, SET_GAIT, 4, 0);
        }
        if (e->sub == 1) {
            e->vspeed += e->mo_grav;
            e->y += e->vspeed;
            if (e->mo_burning) // 0x80103020
                moth_effect_at(e, 3, rnd() & 7);
            if (e->vspeed >= 0 && e->y + MO_HEIGHT >= e->floor_y) {
                if (e->mo_burning) {
                    dog_enter(e, MO_BURN);
                    break;
                }
                e->sub = 2;
                e->sub2 = 0;
            }
        } else if (e->sub == 2) {
            moth_landing(e, i);
        } else {
            moth_landed(e, p);
        }
        break;
    case MO_BURN: // the wings beat and shrink, 128 a tick from 4095, flames every other tick
                  // (0x801040c0); under 1025 only the stumps are left, at full size, and it goes on
        if (e->sub == 0) {
            e->sub = 1;
            e->y = e->floor_y;
            e->mo_air = 0;
            e->mo_wing_scale = 4095;
            moth_beat(e, 255);
            set_anim(e, SET_GAIT, 0, 0);
        }
        anim_step(e, NULL);
        if (e->mo_wing_scale) {
            e->mo_wing_scale -= 128;
            if (e->mo_wing_scale & 128)
                moth_effect_at(e, 3, rnd() & 7);
            if (e->mo_wing_scale >= 1025)
                break;
            e->mo_wing_scale = 0;
            e->mo_stumps = 1;
            break;
        }
        e->mo_wings = e->mo_burning = e->mo_beat = 0;
        dog_enter(e, MO_DECIDE);
        break;
    case ST_DYING: // routine 3 (0x801036d0): sound 6; in the air the arc down first, then
                   // animation 7 on the floor (0x801037e4) and it stays (routine 7)
        if (e->sub == 0) {
            e->sub = e->mo_air ? 1 : 2;
            sound_at(e, 6);
            if (e->sub == 1) {
                if (e->vspeed < 0)
                    e->vspeed = 40;
                e->speed = 0;
                turn_toward(e, p->x, p->z, -0x100);
                set_anim(e, SET_GAIT, 4, 0);
            }
        }
        if (e->sub == 1) {
            anim_step(e, NULL);
            e->vspeed += 40;
            e->y += e->vspeed;
            if (e->vspeed >= 0 && e->y + MO_HEIGHT >= e->floor_y)
                e->sub = 2;
            break;
        }
        if (e->sub == 2) {
            e->sub = 3;
            e->y = e->floor_y;
            e->mo_air = 0;
            set_anim(e, SET_GAIT, 7, 0);
        }
        if (anim_step(e, NULL)) {
            e->state = ST_DEAD;
            shadows[i].rgb[0] = shadows[i].rgb[2] = 0xAF; // 0x80103e14
            shadows[i].rgb[1] = 0x4F;
            shadows[i].pool = 90;
        }
        break;
    default:
        anim_step(e, NULL);
        break;
    }
    if (grab.enemy == i && e->state == MO_CLING) {
        const EnemyType *t = &types[e->type];
        int base = t->num_sets > 2 ? t->set_start[2] : 0;
        int n = t->model.anims[base].count ? t->model.anims[base].count : 1;
        grab.key = (grab.key + 1) % n;
        game_player_pose(&t->model, base, grab.key, grab.ax, grab.az, grab.dir);
    }
}

// A hit (routine 2, table 0x80104b1c by the weapon: obj+5 = Leon's weapon
// id, the partner's shot 3). Knife, handguns, the Colt, the SMG: sound 3, it
// goes on (0x80102850). Magnums, shotguns, the bowgun (0x80102a80): in the
// air knocked down (MO_FALL), on the floor a short rest. Every hit may send it
// off to rest (moth_hurt_check); one on the wall makes it leave.
static void moth_shot(Enemy *e, int i, int16_t dir, int weapon, int near)
{
    (void)dir;
    int fx = mo_hit_fx[weapon = weapon < 20 ? weapon : 0];
    if (e->hp < 0) {
        grab_lost(i);
        if (e->state == MO_CLING)
            moth_clinging = 0;
        e->roll = e->tilt = 0; // 0x80103644: straightened
        e->mo_beat = e->mo_burning = 0;
        switch (weapon) { // table 0x80104bcc
        case 5: case 6: case 7: case 8: case 9: case 0x11: case 0x13: // 0x8010384c
            if (weapon == 9)
                moth_effect(e, 0, 4);
            moth_effect(e, 2, 1);
            if (weapon == 9 && !near)
                break;
            if (weapon >= 9) { // all of it 40 20 50
                e->body_dark = 64;
                moth_effect(e, 0, 13);
            }
            burst_part(e, 2, -20, 2, 0, 0, 3072, 0x101010); // its hind part
            for (int k = 14; k < 18; k++) {
                moth_effect_at(e, 1, k);
                moth_effect_at(e, 12, k);
            }
            break;
        case 0x0A: case 0x10: // 0x80103a38: burnt
            for (int k = 0; k < 4 && e->mo_wings; k++) {
                moth_effect_at(e, 4, rnd() & 7);
                moth_effect_at(e, 3, rnd() & 7);
            }
            for (int k = 12; k < 16; k++)
                moth_effect_at(e, 4, k);
            e->body_dark = 64;
            break;
        case 0x0B: // 0x80103b2c: acid
            for (int k = 0; k < 4; k++)
                moth_effect_at(e, 8 + k / 2, (rnd() & 3) | (k & 1) << 2);
            e->body_dark = 64;
            break;
        case 0x0E: // 0x80103cf0
            moth_effect(e, 2, 11);
            e->iv_shots = 45;
            e->body_dark = 64;
            break;
        }
        moth_effect(e, 0, fx); // 0x801036d0
        dog_enter(e, ST_DYING);
        return;
    }
    if (weapon != e->mo_struck) // not again while the flamethrower or the SMG stays on it (obj+0x23b)
        sound_at(e, 3);
    e->mo_struck = (uint8_t)weapon;
    moth_hurt_check(e);
    // hit table 0x80104b1c by weapon (item id): 5-8 and 12 knock it down (0x80102a80); so do
    // the rocket launcher (0x11) and the grenade rounds (9) after an effect (0x80102d84), and
    // the acid rounds (11, 0x80103284). The flamethrower (0x10, 0x801033e4 / 0x80103478):
    // 6 off its wings' health (obj+0x22f, 30) a hit, a light hit (0x80102850) while they
    // last; at 0 it is knocked down and burns on the floor (0x80103060), where the wings burn
    // off (obj+0x221 = 0). The flame rounds (10) are Claire's and not ported.
    int burnt = 0;
    if (weapon == 0x10) {
        e->mo_wing_hp = e->mo_wing_hp > 6 ? e->mo_wing_hp - 6 : 0;
        burnt = e->mo_wings && !e->mo_wing_hp;
        if (!burnt && !e->mo_flames) {
            moth_effect_at(e, 3, rnd() & 7);
            e->mo_flames = 15;
        }
    }
    int heavy = (weapon >= 5 && weapon <= 9) || weapon == 11 || weapon == 12 || weapon == 14 || weapon == 0x11 || weapon == 0x13;
    if (!heavy && !burnt) {
        if (weapon == 0x0F || weapon == 0x12) // 0x80102d20
            moth_effect(e, rnd() & 1, 0);
        moth_light_fx(e, weapon);
        return;
    }
    if (weapon == 9 || weapon == 0x11 || weapon == 0x13) {
        moth_effect(e, 0, 7);
    } else if (weapon == 11) {
        moth_effect_at(e, 8, rnd() & 3);
        moth_effect_at(e, 8, (rnd() & 3) | 4);
    } else if (weapon == 14) {
        e->iv_shots = 20;
    }
    if (e->state == MO_CLING || e->mo_burning)
        return;
    if (burnt) {
        e->mo_burning = 1;
        if (!e->mo_onwall)
            dog_enter(e, e->mo_air ? MO_FALL : MO_BURN);
    } else if (e->mo_onwall) {
        moth_light_fx(e, weapon);
    } else if (!e->mo_air) {
        moth_beat(e, 12);
        e->mo_quick = 1;
        e->mo_cool = 0;
        dog_enter(e, MO_IDLE);
    } else {
        moth_effect(e, 0, fx);
        if (e->state != MO_FALL)
            dog_enter(e, MO_FALL);
    }
}

// ---------------------------------------------------------------- larvae
// The moth's larvae (type 0x3b; overlay 0x80100000). Spawn variant & 15
// picks the mode (table 0x80101418): 0 crawls at Leon and spits, 1 drops from
// the ceiling, 2 / 7 release more larvae (when the room script sets member
// 0x17, room 614), 3-6 sit on walls, 8 crawls in circles (room 613). 1 HP:
// any hit kills; it shrinks away (0x80100ebc).
#define TYPE_LARVA 0x3b
#define LV_CRAWL 10             // mode 0 (0x80100504)
#define LV_SPIT 11              // mode 0 step 1 (0x8010073c)
#define LV_DROP 12              // mode 1 (0x8010088c)
#define LV_SIT 13               // modes 3-6
#define LV_CIRCLE 14            // mode 5 (0x80100cfc)
#define LV_SPAWNER 15           // mode 2 (0x801009a8): batches at Leon, again and again
#define LV_SPAWNER5 16          // mode 4 (0x80100e20): five at its place per signal
// the spit (effect 0x2b) has no hit: its parts run effect handler 2 only, which hurts nobody


static int is_larva(const Enemy *e) { return types[e->type].type == TYPE_LARVA; }

static void larva_spawn(Enemy *e)
{
    static const uint8_t modes[16] = { 0, 1, 2, 3, 3, 3, 3, 4, 5, 0, 0, 0, 0, 0, 0, 0 };
    e->hp = 1;
    e->floor_y = e->y;
    e->timer2 = (int16_t)((rnd() & 0xF) << 8);
    set_anim(e, SET_GAIT, 0, rnd() & 15);
    switch (modes[e->flags & 15]) {
    case 0: dog_enter(e, LV_CRAWL); break;
    case 1: dog_enter(e, LV_DROP); break;
    case 2: e->hidden = 1; dog_enter(e, LV_SPAWNER); break;
    case 4: e->hidden = 1; dog_enter(e, LV_SPAWNER5); break;
    case 3: dog_enter(e, LV_SIT); break;
    default: dog_enter(e, LV_CIRCLE); break;
    }
}

// one more larva (FUN_80101308): variant 0x6001 (drops from the ceiling) at
// (x, the spawner's height, z), while the room has fewer than 24 larvae (20
// with one moth, 13 with two: 0x80101424 by FUN_80019ebc's count of 0x3a)
static int larva_release(const Enemy *e, int32_t x, int32_t z)
{
    static const uint8_t limit[3] = { 24, 20, 13 };
    int larvae = 0, moths = 0, slot = -1;
    for (int k = 0; k < PARTNER_SLOT; k++) {
        const Enemy *o = &enemies[k];
        if (!o->active) {
            if (slot < 0)
                slot = k;
            continue;
        }
        int t = types[o->type].type;
        if (t == TYPE_LARVA && o->state < ST_DYING && !o->hidden)
            larvae++;
        else if (t == TYPE_MOTH && o->state < ST_DYING)
            moths++;
    }
    if (slot < 0 || larvae >= limit[moths < 2 ? moths : 2])
        return 0;
    enemy_spawn(slot, TYPE_LARVA, 0x6001, e->voice, x, e->y, z, (int16_t)(rnd() << 4));
    return 1;
}

// The spawners (invisible), waiting for the room script's member 0x17.
// Mode 2 (0x801009f8): then 269-300 ticks (10 more a tick while Leon walks,
// 15 while he runs); at 0 or with Leon dead, one time in two a batch of two
// (five one time in four) at his place. Mode 4 (0x80100e70): five at its own
// place, the member cleared. A batch (0x80100b50): one a tick within +-112 of
// the place, after some a pause of 1-2 ticks (0x8010144c).
static void larva_spawner(Enemy *e, const EnemyTarget *p)
{
    static const uint8_t pause[8] = { 0, 2, 0, 0, 0, 1, 2, 0 };
    if (e->sub == 0) { // waiting
        if (e->state == LV_SPAWNER5) {
            if (e->trigger) {
                e->trigger = 0;
                e->lv_batch = 5;
                e->lv_x = (int16_t)e->x;
                e->lv_z = (int16_t)e->z;
                e->sub = 1;
                e->timer = 0;
            }
            return;
        }
        if (e->sub2 == 0) {
            e->sub2 = 1;
            e->timer = 300 - (rnd() & 0x1F);
        }
        if (!e->trigger)
            return;
        e->timer -= (p->noise & NOISE_RUN) ? 15 : (p->noise & NOISE_WALK) ? 10 : 0;
        if (--e->timer <= 0 || p->dead) {
            if ((0x5335 >> (rnd() & 15)) & 1) {
                e->lv_batch = ((0x990 >> (rnd() & 15)) & 1) ? 5 : 2;
                e->lv_x = (int16_t)p->x;
                e->lv_z = (int16_t)p->z;
                e->sub = 1;
            }
            e->timer = 0;
        }
        return;
    }
    if (e->timer > 0) { // the pause between two
        e->timer--;
        return;
    }
    while (e->lv_batch) {
        e->lv_batch--;
        if (!larva_release(e, e->lv_x + ((rnd() & 15) - 7) * 16, e->lv_z + ((rnd() & 15) - 7) * 16))
            break;
        e->timer = pause[rnd() & 7];
        if (e->timer)
            return;
    }
    e->lv_batch = 0;
    e->sub = 0;
    e->sub2 = 0;
}

static void larva_tick(Enemy *e, int i, const EnemyTarget *p, uint32_t d)
{
    switch (e->state) {
    case LV_CRAWL: // 2 a tick, turns 2 toward Leon every 4 ticks
        if (e->sub == 0) {
            e->sub = 1;
            e->turned = rnd() & 7;
        }
        if (e->cooldown)
            e->cooldown--;
        if (--e->turned <= 0) {
            int t = turn_delta(e, p->x, p->z, 2);
            e->dir = (e->dir + (e->cooldown ? -t : t)) & 32767;
            e->turned = 4;
        }
        move_dir(e, i, e->dir, 2);
        anim_step(e, NULL);
        if (!e->cooldown && larva_lock == 0xFF && in_cone(e, p->x, p->z, 0x100) && d < 1800 &&
            (0x27e4 >> (rnd() & 15) & 1) && !p->dead) {
            larva_lock = (uint8_t)i;
            e->cooldown = 90;
            dog_enter(e, LV_SPIT);
        }
        break;
    case LV_SPIT:
        if (e->sub == 0) {
            set_anim(e, SET_GAIT, 1, 0);
            e->timer = 30;
            e->sub = 1;
        }
        anim_step(e, NULL);
        if (e->sub == 1 && --e->timer <= 0) {
            set_anim(e, SET_GAIT, 0, 0);
            if (!e->pose_valid)
                update_pose(e);
            int32_t x, y, z;
            bone_point(e, 2, NULL, &x, &y, &z);
            game_enemy_effect(0x2B, 0, x, y, z, 0x1000 / 64, e->dir / 8);
            sound_at(e, 0);
            e->sub = 2;
        } else if (e->sub == 2) {
            if (larva_lock == i)
                larva_lock = 0xFF;
            dog_enter(e, LV_CRAWL);
            e->sub = 1;
        }
        break;
    case LV_DROP: // falls, 40 more a tick up to 600
        if (e->sub == 0) {
            e->vspeed = 0x28;
            e->sub = 1;
        }
        if (e->vspeed < 600)
            e->vspeed += 0x28;
        e->y += e->vspeed;
        if (e->y >= 0 && e->floor_y < 0) {
            e->y = 0;
            e->floor_y = 0;
        }
        if (e->y >= e->floor_y && e->vspeed > 0x28) {
            e->y = e->floor_y;
            sound_at(e, 1);
            dog_enter(e, LV_CRAWL);
        }
        anim_step(e, NULL);
        break;
    case LV_CIRCLE: // turns 2 a tick one way, 2048 ticks, then the other
        if (e->sub == 0) {
            e->turn_rate = (rnd() & 1) ? 2 : -2;
            e->timer2 = 0x1000;
            e->sub = 1;
        }
        e->dir = (e->dir + e->turn_rate * 8) & 32767;
        move_dir(e, i, e->dir, 2);
        anim_step(e, NULL);
        e->timer2 -= 2;
        if (e->timer2 < 0) {
            e->turn_rate = -e->turn_rate;
            e->timer2 = 0x1000;
        }
        break;
    case ST_DYING: // 0x80100ebc: flattens 0x200 a tick in its growing pool; a while on (0x80101473
                   // by the weapon: timer) both shrink away, 128 a tick (0x8010104c)
        if (e->sub == 0) {
            e->flat[1] -= 0x200;
            shadows[i].w += 16;
            shadows[i].h += 32;
            if (e->flat[1] < 256) {
                e->flat[1] = 256;
                e->sub = 1;
            }
        } else if (e->timer > 0) {
            e->timer--;
        } else {
            e->flat[0] = e->flat[0] > 129 ? e->flat[0] - 128 : 1;
            shadows[i].h = shadows[i].h > 4 ? shadows[i].h - 4 : 0;
            shadows[i].w = shadows[i].w > 12 ? shadows[i].w - 12 : 0;
            if (!shadows[i].w) {
                shadows[i].w = shadows[i].h = 0;
                e->hidden = 1;
                e->state = ST_DEAD;
            }
        }
        break;
    case LV_SPAWNER:
    case LV_SPAWNER5:
        larva_spawner(e, p);
        break;
    default:
        anim_step(e, NULL);
        break;
    }
}

static void larva_shot(Enemy *e, int i, int weapon)
{
    // its effect (0x80101488: id, sub, size) by the weapon (0x8010145f), else 0, and how long it
    // lies flat (0x80101473)
    static const uint8_t lies[20] = { 0, 1, 1, 1, 1, 1, 1, 1, 1, 5, 15, 5, 45, 1, 15, 1, 15, 1, 1, 1 };
    int32_t x, y, z;
    if (weapon < 0 || weapon >= 20)
        weapon = 0;
    if (!e->pose_valid)
        update_pose(e);
    bone_point(e, 0, NULL, &x, &y, &z);
    int dir = angle_to(e, leon_x, leon_z) / 8;
    if (weapon == 0x0A || weapon == 0x10)
        game_enemy_effect(5, 4, x, y, z, 0x1000 / 64, dir);
    else if (weapon == 0x0B)
        game_enemy_effect(4, 0x0F, x, y, z, 0x0C00 / 64, dir);
    else
        game_enemy_effect(0, 9, x, y, z, 0x1800 / 64, dir);
    set_anim(e, SET_GAIT, 0, 0);
    e->flat[0] = e->flat[1] = 4096;
    e->body_dark = 64; // the PS1 mixes its corners with 00 40 00 and 10 10 10 (0x80028844)
    e->timer = lies[weapon];
    shadows[i].rgb[0] = shadows[i].rgb[2] = 0xAF;
    shadows[i].rgb[1] = 0x4F;
    if (larva_lock == i)
        larva_lock = 0xFF;
    e->hp = -1;
    sound_at(e, 2);
    dog_enter(e, ST_DYING);
}

// ---------------------------------------------------------------- plants
// Ivy (type 0x2e; the purple one 0x39 is the same but for its colours and its acid's; overlay
// 0x80100000, docs/enemy-others.md section 11). It wakes when Leon is within 10000 and walks at
// him turning 6 a tick. It has two fronts, each with 13 animations of its own (iv_half): with
// Leon at its back it leans over instead of turning round. It swipes (15), spits acid (20, the
// effect's hit), holds Leon over its mouth (20 twice) and bites the head off one without health.
// The vines on it are separate objects (type 0x2f) it makes itself: ivy_vines below, 5 a lash.
// The room's own 0x2f objects are room_vine_tick's.
#define TYPE_IVY 0x2e
#define TYPE_IVY2 0x39
#define TYPE_VINE 0x2f
#define IV_WAIT 10              // mode 0 (0x801007e4)
#define IV_WALK 11              // mode 1 (0x801009d8)
#define IV_TURN 12              // mode 2 (0x80101188): her back becomes her front
#define IV_AWAY 13              // mode 3 (0x80101464): stuck, turns off
#define IV_SWIPE 14             // mode 4 (0x80101590)
#define IV_SPIT 15              // mode 5 (0x801019b4)
#define IV_KILL 16              // mode 6 (0x80101d18): a Leon with 0 HP loses his head
#define IV_PLANTED 17           // mode 11 (0x80102f64, steps 0x801056c0): variant 7 among the plants
#define IV_GRAB 18              // mode 10 (0x80102958): holds him and spits in his face
#define IV_OPEN 19              // mode 7 (0x80102348): the petals open for good
#define IV_SWAY 10              // the room's vines (0x2f)
#define IV_BURN 11              // ... routine 3 state 10 (0x80101a54): burns away
#define IV_SWIPE_DAMAGE 15      // obj+0x21d of mode 4 (0x8010161c), its hit test 0x80104a90 (x1.5 on Leon)
#define IV_NECK_BONE 9          // follows Leon (obj+0x1c1)
#define IV_MOUTH_BONE 11        // the spit's part (obj+0x198 + 0x7ac = part 11's matrix)
#define IV_BITE_DAMAGE 20       // the grab's bite (0x80102d6c: FUN_8003cf38(20))
#define IV_SET_PLAYER 2         // Leon held: 0, 1, 2 with Ivy's 8, 9, 10; 3, 4 let go

static int is_ivy(const Enemy *e) { int t = types[e->type].type; return t == TYPE_IVY || t == TYPE_IVY2; }
static int is_vine(const Enemy *e) { return types[e->type].type == TYPE_VINE; }
static void ivy_anim(Enemy *e, int n) { set_anim(e, SET_GAIT, e->iv_half * 13 + n, 0); }

// Her init (0x80100158) makes four vines, three with variant bit 0x10: which of the eight
// places on her body (0x801055b8: her part, the side), by a random row (0x801055f8). One of
// them (rand & 3; with three there may be none) lashes on when she is down.
static void ivy_vines_gone(int slot)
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

static void ivy_vines_make(const Enemy *e)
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
        dog_enter(e, IV_SWAY);
        return;
    }
    e->hp = hp[easy()][rnd() & 15] + (rnd() & 3);
    if (flag_get(4, 0xa4))
        e->hp -= easy() ? 20 : 50;
    e->iv_half_hp = e->hp / 2;
    e->iv_body = 800;
    ivy_anim(e, 0);
    // 0x80105638 by the variant's low digit: 1 walks at once, 7 is planted, the others wait
    dog_enter(e, (e->flags & 15) == 1 ? IV_WALK : IV_WAIT);
    if ((e->flags & EF_VARIANT) == 7) {
        ivy_anim(e, 12);
        dog_enter(e, IV_PLANTED);
    }
    e->iv_pause = 90;
    ivy_vines_make(e);
}

// 0x80101f64 / 0x80101dbc: a vine's parts 1 and 2 within 700 (x and z, FUN_80015174) of
// Leon on its floor (obj+0x106), him not unhittable: FUN_8003cf38(damage, 1), hurt from the
// front or behind (0x80101fdc, FUN_800152b0) or killed (0x80102000), sound 0. (The partner,
// tested after him while she follows, is left out.)
static int vine_hit(Enemy *e, const EnemyTarget *p, int damage);
static int vine_hit_her(Enemy *e, const EnemyTarget *p, int damage) // Leon not: the partner (0x80101f64)
{
    EnemyTarget her;
    return !p->partner && partner_target(&her) ? vine_hit(e, &her, damage) : 0;
}

static int vine_hit(Enemy *e, const EnemyTarget *p, int damage)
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

// ---- Ivy's own vines (0x801003c0, 0x80102268, 0x801022a4 of overlay 0x2f)
// What she tells them (obj+0x225): the mode + 1; 0x40: of routine 2 (she falls); 0x80: only
// the one with this number, otherwise those of these sides
static void ivy_command(Enemy *e, int cmd, int mask)
{
    e->iv_cmd = (uint8_t)cmd;
    e->iv_mask = (uint8_t)mask;
}

// Her death by the weapon (routine 3, table 0x80105718)
static void ivy_death_command(Enemy *e)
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
static void ivy_vines_choice(Enemy *e, const EnemyTarget *p, uint32_t d)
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

static void ivy_vines_tick(const EnemyTarget *p)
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
static void room_vine_tick(Enemy *e, const EnemyTarget *p, uint32_t d)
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
            dog_enter(e, IV_BURN);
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

static void ivy_petal_pose(Enemy *e) // over the move's own turns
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
    dog_enter(e, IV_OPEN);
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
        dog_enter(e, IV_TURN); // at her back
    if (p->dead) {
        dog_enter(e, IV_WAIT);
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
            dog_enter(e, IV_KILL);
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
            dog_enter(e, IV_GRAB);
            return;
        }
    }
    if (abs(ivy_off(e, e->x, e->z, p->x, p->z, ivy_neck_anim(e))) >= 0x100 * 8)
        return;
    if (d <= 4000) { // never at a running Leon
        if (!e->cooldown && !swiping && p->can_grab && !(p->noise & NOISE_RUN))
            dog_enter(e, IV_SWIPE);
    } else if (d <= 9000 && !e->iv_spit_wait) {
        e->iv_sub = 0;
        dog_enter(e, IV_SPIT);
    }
}

// The swipe's hit (0x80104c18): one of four parts of her arms near him
static int ivy_swipe_hit(Enemy *e, const EnemyTarget *p);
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
    dog_enter(e, IV_WALK);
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
            dog_enter(e, IV_WALK);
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
                dog_enter(e, IV_KILL);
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
                dog_enter(e, IV_WAIT);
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
            dog_enter(e, IV_WALK);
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
            dog_enter(e, IV_WALK);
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
            dog_enter(e, IV_WALK);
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
                    dog_enter(e, IV_AWAY);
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
            dog_enter(e, IV_WALK);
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
            dog_enter(e, IV_WALK);
            // with Leon running (routine 1 state 2) 6 times in 16 at once the short spit
            if (!ivy_opens(e) && (p->noise & NOISE_RUN) && (0xBD0 >> (rnd() & 15) & 1)) {
                e->iv_sub = 1;
                dog_enter(e, IV_SPIT);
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
                dog_enter(e, IV_WALK);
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
            dog_enter(e, IV_WALK);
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
        dog_enter(e, ST_DYING);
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

// ---------------------------------------------------------------- alligator
// The alligator of the sewer (type 0x23, room 40A; overlay 0x80100000, docs/
// enemy-others.md section 12). A chase along a fixed course: it surfaces when
// the room script sets member 0x17 (obj+0x1d4), crawls down the channel by its
// animation's root motion, turns at x < -0x45d5 and again at z > -0x1c9b and
// eats Leon at the end. 25240 HP. The way out is the gas cylinder: once Leon
// has dropped it (flags 5:00 / 5:01, room script function 10) the alligator
// bites on it just after the first turn and crawls on with it in its jaws; a
// shot then blows it up (hit type 1, 0x801020ec): it sets flag 5:0x1e, which
// the room script waits for.
// Hurt by more than 240, past the second turn it gives up and swims away
// (types 2 / 3).
#define TYPE_ALLIGATOR 0x23
#define ALG_WAIT 10             // mode 0 (0x801007d8)
#define ALG_CRAWL 11            // modes 1 / 2 (0x80100938, 0x80100bf4, 0x80100cb0)
#define ALG_TURN 12             // mode 3 (0x80100d04)
#define ALG_END 13              // mode 7 (0x80101200): reached the end
#define ALG_FLINCH 15           // hit type 4 (0x80102b44)
#define ALG_AWAY 16             // hit types 2 / 3 (0x8010262c / 0x80102898)
#define ALG_HP 25000
#define ALG_CYLINDER 1          // the room object that is the gas cylinder (0x800c8118)
// its box (obj+0x9a, 600 to each side) and Leon's (PLAYER_RADIUS) meet
#define ALG_TOUCH (600 + 400)

static int is_alligator(const Enemy *e) { return types[e->type].type == TYPE_ALLIGATOR; }

static int alligator_touches(const Enemy *e, const EnemyTarget *p)
{
    return !p->dead && p->can_grab && abs(p->x - e->x) < ALG_TOUCH && abs(p->z - e->z) < ALG_TOUCH &&
           abs(p->y - e->y) < 1800;
}

// what its scenes need (there is only one)
static struct {
    uint8_t bite, bite_t;       // obj+0x226, 0x15a: 1-6 it snaps at the cylinder, 7 has it
    uint8_t shake;              // ticks the picture still trembles (obj+0x227, 0x16a)
    uint8_t flinch_wait;        // obj+0x22e: until a hit can stop it again
    uint8_t fx, hold, loops;    // the explosion's tick (0x231); until the cylinder is gone (0x16b), away: hit in
                                // the turn; lunges away
    int8_t cut;                 // the camera to go back to, -1 none (obj+0x218 & 0x40)
    int16_t v, acc, to;         // the explosion pushes it (0x144, 0x80111714), turns it (0x80111710)
    int16_t light;              // obj+0x176: its colours, 4096 = as they are
} alg;

// FUN_80101b80 / FUN_80101c48: the step t of n of a move by a, eased in (a t^2 / n^2) or
// out; what to add this tick
static int ease_in_step(int n, int t, int a) { return a * t * t / (n * n) - a * (t - 1) * (t - 1) / (n * n); }
static int ease_out_step(int n, int t, int a) { return ease_in_step(n, n - t + 1, a); }

// Touched on the way (FUN_801012d0, from modes 1, 2, 3 and 7): Leon runs into it (his
// collision flag 0x800c7802) while not held, not unhittable, and it holds nothing but the
// cylinder: obj+0x224 = 1. FUN_8010135c, every tick, then bends its body: part 6's z turn
// by +40 and part 7's by -200 over 8 ticks (steps 2 / 3, eased in and out), back over 6
// (steps 4 / 5). In steps 4 / 5 a Leon still touching it is thrown (FUN_8010154c): hit from
// the front or behind (player routine 5, state 2 / 3), 60 HP (30 once it is hurt,
// obj+0x218 bit 0x20), blood on him (0x80103c04), and the lunge waits 70 ticks again
// (obj+0x238). Not ported: the PS1 also turns him to the channel's axis (FUN_8001503c).
static void alligator_touch_start(Enemy *e, const EnemyTarget *p)
{
    if (!e->ag_flinch && alligator_touches(e, p))
        e->ag_flinch = 1;
}

// FUN_8001503c(obj, to, step): one turn of obj+0x76 toward to by step (RE2 units), onto it
// when it is that close
static int turn_once_re2(int from, int to, int step)
{
    int diff = (to - from + step) & 0xFFF;
    if (diff < 2 * step)
        return to;
    return (diff <= 0x800 ? from + step : from - step) & 0xFFF;
}

// A key of its move with all of its way (FUN_80019c2c): the turns carry it sideways too, no wall
// is asked. 1 at the end
static int alligator_step(Enemy *e)
{
    const Model *m = &types[e->type].model;
    int32_t ox, oz, x, z;
    int was = e->key;
    if (anim_step(e, NULL))
        return 1;
    turned_offset(m, e->anim, was, e->dir, &ox, &oz);
    turned_offset(m, e->anim, e->key, e->dir, &x, &z);
    e->x += x - ox;
    e->z += z - oz;
    return 0;
}

static void alligator_throw(Enemy *e, const EnemyTarget *p)
{
    if (!alligator_touches(e, p))
        return;
    // FUN_8010154c: player routine 5, state 2 or 3 (FUN_800152b0: facing the way it faces,
    // from behind), turned 0x600 toward the channel's axis by where it is
    int behind = ((p->dir - e->dir + 8192) & 32767) < 16384;
    int axis = e->z >= -8999 ? (behind ? 0 : 0x800) : e->x >= -15599 ? (behind ? 0x800 : 0)
               : (behind ? 0xC00 : 0x400);
    int16_t face = (int16_t)(turn_once_re2((p->dir / 8) & 0xFFF, axis, 0x600) * 8);
    game_player_face(face);
    game_blood(0, p->x, p->y - 800, p->z, e->dir, 20, p->y);
    // thrown with the room's moves: 0x80102f30 from the front, 0x801030ac from behind
    static const PlayerFling flung[2] = { { 18, 19, -800, 150, 15 }, { 20, 17, 800, 120, 120 } };
    if (game_player_damage(e->hp < ALG_HP ? 30 : 60) == 2)
        game_player_killed();
    else
        game_player_flung(NULL, &flung[behind], behind, face, 0x800);
    e->timer = 70;
}

static void alligator_flinch_tick(Enemy *e, const EnemyTarget *p)
{
    static const int8_t steps[4] = {4, 4, 3, 3};
    static const int8_t by[4][2] = {{20, -100}, {20, -100}, {-20, 100}, {-20, 100}};
    if (!e->ag_flinch)
        return;
    if (e->ag_flinch == 1) {
        e->ag_tick = 0;
        e->ag_flinch = 2;
    }
    int k = e->ag_flinch - 2, t = ++e->ag_tick, n = steps[k];
    for (int j = 0; j < 2; j++)
        e->ag_bend[j] += (int16_t)(k & 1 ? ease_out_step(n, t, by[k][j]) : ease_in_step(n, t, by[k][j]));
    if (t == n) {
        e->ag_tick = 0;
        e->ag_flinch = e->ag_flinch == 5 ? 0 : e->ag_flinch + 1;
        if (!e->ag_flinch && !alg.bite)
            e->ag_bend[0] = e->ag_bend[1] = 0;
    }
    if (k >= 2)
        alligator_throw(e, p);
}

// 0x80101798, every tick: it snaps at the hanging cylinder - part 6 and 7 bend, the
// cylinder is pushed along before it and hangs on part 6 from step 3 on, sliding into place
static int32_t nearer(int32_t v, int32_t to, int step) // FUN_80019adc
{
    return v < to ? (v + step < to ? v + step : to) : (v - step > to ? v - step : to);
}

static void cylinder_slide(int member, int to, int step)
{
    int v;
    if (game_object_member(ALG_CYLINDER, member, &v))
        game_object_member_set(ALG_CYLINDER, member, nearer((int16_t)v, to, step));
}

static void alligator_bite_tick(Enemy *e)
{
    static const struct { uint8_t ticks, out; int16_t by[2]; uint8_t dx, dy; } steps[6] = {
        { 13, 0, { 240, -320 }, 0, 0 },    { 6, 0, { -140, -60 }, 70, 0 }, { 6, 1, { -140, -60 }, 145, 25 },
        { 7, 0, { 75, 100 }, 100, 55 },    { 7, 1, { 75, 100 }, 0, 0 },    { 0, 0, { 0, 0 }, 100, 30 },
    };
    if (!alg.bite)
        return;
    if (alg.bite == 1) {
        flag_set(5, 0x1D, 1);
        alg.bite_t = 0;
        alg.bite = 2;
    }
    int k = alg.bite - 2, n = steps[k].ticks, t = alg.bite_t++;
    if (n)
        for (int j = 0; j < 2; j++) { // their first tick (t = 0): nothing, or all of it
            int by = steps[k].by[j];
            e->ag_bend[j] += (int16_t)(steps[k].out ? (t ? ease_out_step(n, t, by) : by) : t ? ease_in_step(n, t, by) : 0);
        }
    if (k == 0) {
        int z;
        if (game_object_member(ALG_CYLINDER, 0x0D, &z) && (int16_t)z - e->z < 8100)
            game_object_member_set(ALG_CYLINDER, 0x0D, e->z + 8100);
    } else {
        if (steps[k].dx)
            cylinder_slide(0x0B, 1750, steps[k].dx);
        if (steps[k].dy)
            cylinder_slide(0x0C, -210, steps[k].dy);
    }
    if (n && alg.bite_t == n) {
        alg.bite_t = 0;
        alg.bite++;
        if (k == 0) {
            update_pose(e);
            game_object_hang(ALG_CYLINDER, (int)(e - enemies), 6);
        }
    }
}

// 0x80101d18: strongly for 7 ticks, weakly for 10
static void alligator_shake_tick(void)
{
    if (!alg.shake)
        return;
    alg.shake--;
    flag_set(1, 0x1D, alg.shake > 10);
    flag_set(1, 0x1C, alg.shake > 0 && alg.shake <= 10);
}

// The camera stays where the scene puts it (1:0x17), black bars (1:0x1b)
static void alligator_scene(int on)
{
    flag_set(1, 0x17, on);
    flag_set(1, 0x1B, on);
}

static void room_sound_at(const Enemy *e, int sound) // the room bank's
{
    const int x = e->x, y = e->y, z = e->z;
    const uint8_t ins[12] = { 0x36, 2, (uint8_t)sound, 1, 0, 0, (uint8_t)x, (uint8_t)(x >> 8), (uint8_t)y, (uint8_t)(y >> 8),
                              (uint8_t)z, (uint8_t)(z >> 8) };
    game_se_on(ins);
}

// 0x80103d38: blood and scraps from the head for eight ticks
static void alligator_scraps(const Enemy *e)
{
    static const struct { uint8_t part, id, sub, sx, sy, sz; int16_t x, z; int16_t size; } fx[5] = {
        { 6, 0x26, 3, 2, 2, 4, 300, 200, 0x2000 / 64 }, { 7, 0, 6, 4, 2, 2, 300, 200, 0x4000 / 64 },
        { 7, 0, 3, 4, 2, 2, 300, 200, 0x4000 / 64 },    { 6, 8, 2, 2, 2, 4, 300, 200, 0x4000 / 64 },
        { 6, 8, 2, 2, 2, 4, 300, 200, 0x4000 / 64 },
    };
    for (int k = alg.fx == 1 ? 0 : 1; k < 5; k++) {
        int32_t at[3], local[3] = { (int8_t)rnd() * fx[k].sx + fx[k].x, (int8_t)rnd() * fx[k].sy,
                                    (int8_t)rnd() * fx[k].sz + fx[k].z };
        bone_point(e, fx[k].part, local, &at[0], &at[1], &at[2]);
        game_enemy_effect(fx[k].id, fx[k].sub, at[0], at[1], at[2], fx[k].size, k ? ((int8_t)rnd() * 16) & 0xFFF : 0);
    }
}

// Hit type 1 (0x801020ec): a shot at the cylinder in its jaws. In slow motion - from cameras 6 / 13
// and far enough down the channel seen from camera 5 - the cylinder bursts, the head's part 7 flies
// off, and it is pushed on and turned to its place while move 9 plays. It stays there.
static void alligator_blast(Enemy *e, const EnemyTarget *p)
{
    if (e->sub == 0) {
        static const int16_t at[6][3] = { { 0, -2800, 0 }, { 300, -2100, 0 }, { 0, -700, 0 },
                                          { 0, 0, 300 },   { 0, -1400, -200 }, { -500, -400, 8 } };
        int cut = game_cut_shown(), dir = (e->dir / 8) & 0xFFF, was = e->anim, key = e->key;
        sound_at(e, 4);
        if (e->kill_flag) { // FUN_800188ac
            flag_set(e->kill_flag >> 8, e->kill_flag & 0xFF, 1);
            e->kill_flag = 0;
        }
        flag_set(1, 0x17, 1);
        alg.cut = -1;
        if ((cut == 6 || cut == 13) && e->z < -13300) {
            alg.cut = (int8_t)cut;
            game_player_unseen(1);
            game_cut_change(5);
        }
        e->ag_flinch = alg.bite = 0;
        e->ag_bend[0] = e->ag_bend[1] = 0;
        alg.light = 3678;
        game_object_hang(ALG_CYLINDER, -1, 0);
        for (int k = 0; k < 6; k++) { // 0x80103240
            const int32_t local[3] = { at[k][0], at[k][1], at[k][2] };
            int32_t q[3];
            if (game_object_point(ALG_CYLINDER, local, q))
                game_enemy_effect(3, 0x0F, q[0], q[1], q[2], (k == 0 || k == 3 || k == 4 ? 0x2000 : 0x3000) / 64, 0);
        }
        // part 7 flies away from Leon and apart (0x8010419c, 0x80103534)
        int32_t hx, hy, hz;
        bone_point(e, 7, (const int32_t[3]){ 0, 0, 0 }, &hx, &hy, &hz);
        int off = (angle_between(hx, hz, p->x, p->z) / 8 + 2048) & 0xFFF;
        const uint8_t bomb[16] = { 0x7A, 0, 7, 0x38, 0x20, 0x20, (uint8_t)off, (uint8_t)(off >> 8), 700 & 0xFF, 700 >> 8, 0, 0,
                                   (uint8_t)-500, (uint8_t)(-500 >> 8), 70, 0 };
        enemy_part_bomb((int)(e - enemies), bomb);
        room_sound_at(e, 0x0F);
        game_slow_motion(1);
        alg.to = (int16_t)(dir + 160);
        if (dir == 3072) {
            if (e->z > -3000)
                e->z = -3000;
            if (was == 2 || was == 3)
                dir += key * 512 / 150 + (was == 3 ? 512 : 0);
            e->dir = (dir * 8) & 32767;
        }
        if (e->x >= -23294)
            e->z -= 1000;
        alg.v = -500;
        alg.acc = 40;
        alg.hold = 9;
        alg.fx = 0;
        alg.shake = 18;
        set_anim(e, SET_GAIT, 9, 0);
        e->sub = 1;
    }
    if (alg.fx < 8) {
        alg.fx++;
        alligator_scraps(e);
    }
    if (e->sub > 1)
        return;
    int end = alligator_step(e);
    if (end && alg.cut >= 0) {
        game_cut_change(alg.cut);
        game_player_unseen(0);
        alg.cut = -1;
    }
    if (e->key == 31)
        alg.shake = 18;
    if (alg.hold)
        alg.hold--;
    else
        game_object_member_set(ALG_CYLINDER, 0, 0);
    alg.v += alg.acc;
    if (alg.acc)
        alg.acc -= 2;
    e->x -= (alg.v * cosLerp(e->dir)) >> 12; // FUN_80014c68, half a turn round
    e->z += (alg.v * sinLerp(e->dir)) >> 12;
    if (alg.to == 3232)
        e->x = nearer(e->x, -25800, 200);
    else
        e->z = nearer(e->z, 600, 200);
    e->dir = (int16_t)(turn_once_re2((e->dir / 8) & 0xFFF, alg.to & 0xFFF, 75) * 8);
    alg.light = alg.light - 20 > 3478 ? alg.light - 20 : 3478;
    if (end) {
        flag_set(5, 0x1E, 1);
        flag_set(1, 0x17, 0);
        flag_set(1, 0x1C, 0);
        flag_set(1, 0x1D, 0);
        alg.shake = 0;
        game_slow_motion(0);
        e->flags |= EF_HOLD;
        e->state = ST_DEAD;
    }
}

// Hit type 2 (0x8010262c; scenario B: 3, 0x80102898): hurt enough past the second turn it gives up,
// shown from camera 9 (B: 7, or 14 in its place) without Leon, then camera 8 again. Camera 9 makes
// the room script's function 11 change the cameras of the channel (cut_replace).
static void alligator_away(Enemy *e)
{
    int b = flag_get(1, 1);
    switch (e->sub) {
    case 0:
        alligator_scene(1);
        flag_set(2, 7, 1);
        if (b && e->kill_flag) {
            flag_set(e->kill_flag >> 8, e->kill_flag & 0xFF, 1);
            e->kill_flag = 0;
        }
        e->ag_flinch = 0;
        e->ag_bend[0] = e->ag_bend[1] = 0;
        alg.loops = 0;
        e->sub = 1;
        break;
    case 1:
        game_player_unseen(1);
        game_cut_change(!b ? 9 : flag_get(0x1D, 0x10) ? 14 : 7);
        if (alg.hold) { // hit in the turn itself (obj+0x225)
            e->x = -20125;
            e->z = -904;
            e->dir = b ? 0 : (int16_t)(3072 * 8);
        } else if (!b) {
            e->dir = (e->dir - 1024 * 8) & 32767;
        }
        set_anim(e, SET_GAIT, b ? 8 : 7, 0);
        e->sub = 2;
        // fall through
    case 2:
        if (b)
            e->z = nearer(e->z, 0, 20);
        if (!alligator_step(e))
            break;
        if (!b) {
            room_sound_at(e, 0x0E);
            set_anim(e, SET_GAIT, 1, 0);
            e->sub = 3;
            break;
        }
        e->sub = 4;
        // fall through
    case 3:
        if (e->sub == 3) {
            if (!alligator_step(e))
                break;
            e->key = 0; // the next one goes on from here
            if (++alg.loops < 5)
                break;
        }
        game_cut_change(8);
        alligator_scene(0);
        flag_set(2, 7, 0);
        game_player_unseen(0);
        if (!b)
            set_anim(e, SET_GAIT, 8, 0);
        e->flags |= EF_HOLD;
        e->state = ST_DEAD;
        break;
    }
}

static void alligator_spawn(Enemy *e)
{
    memset(&alg, 0, sizeof(alg));
    e->hp = ALG_HP + 240;       // 0x80104442 (easy 0x80104440: also 240)
    e->floor_y = e->y;
    e->hidden = 1;              // under water until the script calls it
    set_anim(e, SET_GAIT, 0, 0);
    dog_enter(e, ALG_WAIT);
}

static void alligator_tick(Enemy *e, int i, const EnemyTarget *p, uint32_t d)
{
    int32_t fwd;
    (void)i;
    if (e->cooldown)
        e->cooldown--;
    if (e->state == ALG_CRAWL || e->state == ALG_TURN || e->state == ALG_END)
        alligator_touch_start(e, p);
    alligator_flinch_tick(e, p);
    alligator_bite_tick(e);
    alligator_shake_tick();
    if (alg.flinch_wait)
        alg.flinch_wait--;
    switch (e->state) {
    case ALG_WAIT: // 0x801007d8: surfaces (anim 6), turns (anim 3, +0x400); cameras 0 and 1 show it
        if (e->sub == 0) {
            if (!e->trigger)
                break;
            e->hidden = 0;
            alligator_scene(1);
            set_anim(e, SET_GAIT, 6, 0);
            e->sub = 1;
        } else if (e->sub == 1) {
            if (e->key == 70)
                game_cut_change(0);
            if (alligator_step(e)) {
                game_cut_change(1);
                e->z = -0x52DC;     // into the channel's lane
                set_anim(e, SET_GAIT, 3, 0);
                e->sub = 2;
            }
        } else if (alligator_step(e)) {
            e->dir = (e->dir + 0x400 * 8) & 32767;
            e->timer = 110;     // obj+0x238
            alligator_scene(0);
            e->leg = 0;
            dog_enter(e, ALG_CRAWL);
        }
        break;
    case ALG_CRAWL:
        if (e->sub == 0 || anim_step(e, &fwd)) {
            // anim 1 is the quick lunge, anim 0 the crawl (modes 2 / 1)
            set_anim(e, SET_GAIT, d > 5000 && !e->timer && (!alg.bite || alg.bite == 7) ? 1 : 0, 0);
            e->sub = 1;
            fwd = 0;
        }
        if (e->timer)
            e->timer--;
        if (fwd > 0) {
            e->x += (fwd * cosLerp(e->dir)) >> 12;
            e->z -= (fwd * sinLerp(e->dir)) >> 12;
        }
        if (e->leg == 0 && e->x < -0x45d5) {
            e->leg = 1;
            e->ag_back = (int16_t)(-0x45d5 - e->x);
            dog_enter(e, ALG_TURN);
        } else if (e->leg == 1 && e->z > -0x1c9b) {
            e->leg = 2;
            e->ag_back = (int16_t)(e->z + 0x1c9b);
            dog_enter(e, ALG_TURN);
        } else if (e->leg == 1 && flag_get(5, 0) && !alg.bite) { // 0x80100a8c: the cylinder hangs before it
            int z;
            if (game_object_member(ALG_CYLINDER, 0x0D, &z) && (int16_t)z - e->z >= 8601 && (int16_t)z - e->z < 9000) {
                alg.bite = 1;
                if (e->anim == 1)
                    set_anim(e, SET_GAIT, 0, 0);
            }
        }
        break;
    case ALG_TURN: // anim 2 then 3, a quarter turn; what it went too far is taken back, 6 a tick
        if (e->ag_back > 0) {
            if (e->leg == 1)
                e->x += 6;
            else
                e->z -= 6;
            e->ag_back -= 6;
        }
        if (e->sub == 0) {
            sound_at(e, 4);
            set_anim(e, SET_GAIT, 2, 0);
            e->sub = 1;
        } else if (e->sub == 1) {
            if (alligator_step(e)) {
                set_anim(e, SET_GAIT, 3, 0);
                e->sub = 2;
            }
        } else if (alligator_step(e)) {
            e->dir = (e->dir + 0x400 * 8) & 32767;
            dog_enter(e, e->leg == 2 ? ALG_END : ALG_CRAWL);
        }
        break;
    case ALG_END: // 0x80101200: anim 0 to key 0x42, then it has him (mode 4)
        if (e->sub == 0) {
            set_anim(e, SET_GAIT, 0, 0);
            e->sub = 1;
        }
        if (e->sub == 1) {
            alligator_step(e);
            if (e->key <= 0x42)
                break;
            e->ag_flinch = 0; // mode 4 (0x80101024)
            e->ag_bend[0] = e->ag_bend[1] = 0;
            e->sub = 2;
            if (p->dead)
                break;
            // 0x80100f2c: both are put in their places before another camera
            sound_at(e, 1);
            game_player_damage(500);
            game_player_grabbed(1);
            flag_set(1, 0x17, 1);
            game_cut_change(flag_get(1, 1) && flag_get(0x1D, 0x10) ? 14 : 7);
            game_object_member_set(ALG_CYLINDER, 0, 0);
            e->x = -0x5A26;
            game_set_player_pos(e->x + 0x2993, p->y, -0x393);
            set_anim(e, SET_GAIT, 4, 0);
            e->sub = 3;
        } else if (e->sub == 2) {
            anim_step(e, NULL);
        } else if (e->sub == 3) {
            alligator_step(e);
            if (e->key == 13) {
                anchor_set(e);
                game_set_player_pos(p->x, e->y, p->z); // in its jaws: his move goes from its height
                credit_kill(e, 0);
                set_anim(e, SET_GAIT, 5, 0);
                e->prey = 1;
                e->sub = 4;
            }
        } else { // it eats him: moves 5 and - for him - 1 of the third set
            if (anim_step(e, NULL) && e->sub == 4) {
                set_anim(e, SET_GAIT, 11, 0);
                e->sub = 5;
            }
            anchor_follow(e);
            if (e->prey == 4)
                game_player_voice(2);
            victim_pose(e, 1, e->prey - 1, e->dir);
            if (e->prey < 255)
                e->prey++;
        }
        break;
    case ALG_FLINCH:
        if (e->sub == 0) {
            set_anim(e, SET_GAIT, 10, 0);
            sound_at(e, 0);
            e->sub = 1;
        }
        if (anim_step(e, NULL))
            dog_enter(e, ALG_CRAWL);
        break;
    case ALG_AWAY:
        alligator_away(e);
        break;
    case ST_DYING:
        alligator_blast(e, p);
        break;
    default:
        anim_step(e, NULL);
        break;
    }
}

// FUN_80101e40: what a hit does
static void alligator_shot(Enemy *e)
{
    if (e->state == ALG_WAIT || e->state >= ST_DYING || e->state == ALG_AWAY)
        return;
    if (alg.bite == 7) { // type 1: the cylinder goes up
        e->hp = -1;
        dog_enter(e, ST_DYING);
        return;
    }
    // types 2 / 3: only past the second turn (obj+0x218 bit 0x10, set from key
    // 0x71 of that turn and at the end), in camera 8
    int turning = e->state == ALG_TURN && e->sub == 2; // obj+0x225
    if (e->hp < ALG_HP && game_cut_shown() == 8 &&
        (e->state == ALG_END || (turning && e->leg == 2 && e->key > 0x71))) {
        alg.hold = (uint8_t)turning;
        dog_enter(e, ALG_AWAY);
        return;
    }
    if (e->state == ALG_CRAWL && !alg.flinch_wait && !(rnd() & 3)) { // type 4, one time in four
        alg.flinch_wait = 120 + (rnd() & 0x3F);
        dog_enter(e, ALG_FLINCH);
    } else
        sound_at(e, 5);
}

// the animation backwards (FUN_8001581c / FUN_800289d4 with 0x10000): *back = how far it goes back
static int anim_back(Enemy *e, int32_t *back)
{
    const Model *m = &types[e->type].model;
    const ModelAnim *a = &m->anims[e->anim];
    if (!a->count)
        return 1;
    int prev = e->key;
    e->key = (prev + a->count - 1) % a->count;
    *back = prev ? frame_speed(m, a, prev) - frame_speed(m, a, e->key) : 0;
    return e->key == 0;
}

// ---------------------------------------------------------------- Birkin's forms
// What types 0x30, 0x31, 0x33 and 0x34 share: shapes, the eye, what a weapon leaves on them.
// How chest and shoulders (parts 1 and 2) of G1 and G2 go as he breathes (0x801074cc), by bk.breath
static const int8_t bk_breaths[64] = {
    12, 23, 35, 43, 51, 60, 66, 71, 75, 79, 82, 86, 89, 92, 94, 96, 97, 98, 99, 100, 99, 98, 97, 96, 94, 92, 89, 87, 85, 83, 80, 78,
    75, 72, 68, 65, 62, 58, 54, 49, 44, 39, 34, 29, 24, 19, 13, 7, 0, -6, -15, -11, -26, -30, -32, -34, -35, -35, -34, -31, -25, -20, -10, 0,
};

static void bk_look(int v, int u) // where the first eye is to look
{
    bk.eye[0].to_v = (int8_t)v;
    bk.eye[0].to_u = (int8_t)u;
}

// an effect at a point of a part (FUN_8001b8fc with the part's matrix; dir in RE2 units)
static void bk_effect(const Enemy *e, int id, int sub, int size, int dir, int part, int x, int y, int z)
{
    int32_t at[3] = { x, y, z }, o[3];
    bone_point(e, part, at, &o[0], &o[1], &o[2]);
    game_enemy_effect(id, sub, o[0], o[1], o[2], size / 64, dir);
}

// a part's own colours (part flag 0x80, +0x98 / +0x9c, r in the low byte): two of the corners of
// every face in the first, one half the second (0x80028844) - here the whole part, evenly
static void bk_tint(int part, uint32_t first, uint32_t second)
{
    tint_mix(bk.tint[part], first, second);
    bk.tinted |= 1u << part;
}

static void shape_down(Enemy *e, int part, int k, int step)
{
    int w = shape_get(e, part, k) - step;
    shape_set(e, part, k, w < 0 ? 0 : w);
}

// The eye on his shoulder after a hit: it swells and looks somewhere, then back (0x80106dc0)
static void bk_twitch(Enemy *e, int k)
{
    if (!bk.twitch)
        return;
    int w = shape_get(e, 4, k);
    if (!bk.twitch_step) {
        w += 1024;
        if (w > 4096) {
            w = 4096;
            bk.twitch_step = 1;
            bk.twitch_speed = 0;
            bk_look(14 - rnd() % 28, 14 - rnd() % 28);
        }
    } else {
        w -= bk.twitch_speed;
        bk.twitch_speed += 100;
        if (w < 0) {
            w = 0;
            bk.twitch = bk.twitch_step = 0;
            bk_look(0, 0);
        }
    }
    shape_set(e, 4, k, w);
}

// After a shotgun's or magnum's hit the blood goes on through him for three frames, eight
// pieces a frame away from Leon and 100 farther each (0x801054a0)
static void bk_spray(const Enemy *e, int part)
{
    if (!bk.spray)
        return;
    int c = cosLerp((bk.spray_dir * 8) & 32767), s = sinLerp((bk.spray_dir * 8) & 32767);
    int32_t x0, y0, z0;
    bone_point(e, part, NULL, &x0, &y0, &z0);
    int32_t from = -(int8_t)bk.spray_n * 100;
    x0 = e->x + ((from * c) >> 12);
    z0 = e->z - ((from * s) >> 12);
    for (int k = 0; k < 8; k++) {
        int32_t x = x0 - ((100 * k * c) >> 12), z = z0 + ((100 * k * s) >> 12);
        int sub = 1, size = 1628 - rnd() - bk.spray_n * (k == 7 ? 30 : 36);
        if (k & 1) {
            x += 128 - rnd();
            z += 128 - rnd();
            sub = 1 - (rnd() & 1);
        }
        game_enemy_effect(0, sub, x, y0 + 200, z, size / 64, bk.spray_dir);
        if (k == 1 && bk.spray_n == 1) {
            game_enemy_effect(0, 2, x, y0 + 200, z, 0x17D0 / 64, (bk.spray_dir + 2048) & 4095);
            game_enemy_effect(0, 2, x, y0 + 200, z, 0xC18 / 64, (bk.spray_dir + 2048) & 4095);
        }
        bk.spray_n++;
    }
    if (bk.spray_n > 17)
        bk.spray = 0;
}

// What burns, smokes or sparks on him after a hit: by weapon, at these parts (0x80104cf0-0x801051d0
// of G1, 0x801056d8-0x80105c34 of G2, 0x801057d4-0x80105e7c of the last form)
enum { FX_FIRE, FX_SMOKE, FX_SPARK };
typedef struct {
    uint8_t type, weapon, part, fx;
    uint16_t size;
} WeaponMark;
static const WeaponMark weapon_marks[] = {
    { 0x30, 9, 2, FX_FIRE, 4096 }, { 0x30, 9, 0, FX_FIRE, 5096 }, { 0x30, 9, 15, FX_FIRE, 2096 },
    { 0x30, 9, 2, FX_SMOKE, 4096 }, { 0x30, 9, 0, FX_SMOKE, 2096 }, { 0x30, 9, 15, FX_SMOKE, 1096 },
    { 0x30, 10, 2, FX_FIRE, 6096 }, { 0x30, 10, 0, FX_FIRE, 8096 }, { 0x30, 10, 5, FX_FIRE, 4096 }, { 0x30, 10, 15, FX_FIRE, 4096 },
    { 0x30, 11, 2, FX_SMOKE, 6096 }, { 0x30, 11, 0, FX_SMOKE, 8096 }, { 0x30, 11, 5, FX_SMOKE, 4096 }, { 0x30, 11, 15, FX_SMOKE, 4096 },
    { 0x30, 11, 10, FX_SMOKE, 6096 }, { 0x30, 11, 3, FX_SMOKE, 4096 }, { 0x30, 11, 3, FX_SMOKE, 4096 }, { 0x30, 11, 7, FX_SMOKE, 4096 },
    { 0x30, 17, 2, FX_FIRE, 15096 }, { 0x30, 17, 0, FX_FIRE, 10096 }, { 0x30, 17, 1, FX_FIRE, 8096 }, { 0x30, 17, 3, FX_FIRE, 8096 },
    { 0x30, 17, 5, FX_FIRE, 8096 }, { 0x30, 17, 8, FX_FIRE, 8096 }, { 0x30, 17, 2, FX_SMOKE, 6096 }, { 0x30, 17, 0, FX_SMOKE, 6096 },
    { 0x30, 14, 2, FX_SPARK, 6096 }, { 0x30, 14, 2, FX_SPARK, 6096 }, { 0x30, 14, 0, FX_SPARK, 7096 }, { 0x30, 14, 1, FX_SPARK, 7096 },
    { 0x30, 14, 13, FX_SPARK, 5096 }, { 0x30, 14, 7, FX_SPARK, 5096 }, { 0x30, 14, 4, FX_SPARK, 5096 },
    { 0x30, 14, 1, FX_SMOKE, 4096 }, { 0x30, 14, 10, FX_SMOKE, 4096 }, { 0x30, 14, 4, FX_SMOKE, 4096 },
    { 0x31, 9, 2, FX_FIRE, 6096 }, { 0x31, 9, 0, FX_FIRE, 7096 }, { 0x31, 9, 15, FX_FIRE, 4096 }, { 0x31, 9, 4, FX_FIRE, 4096 },
    { 0x31, 9, 2, FX_SMOKE, 4096 }, { 0x31, 9, 0, FX_SMOKE, 2096 }, { 0x31, 9, 15, FX_SMOKE, 1096 }, { 0x31, 9, 4, FX_SMOKE, 1096 },
    { 0x31, 10, 2, FX_FIRE, 15096 }, { 0x31, 10, 0, FX_FIRE, 10096 }, { 0x31, 10, 5, FX_FIRE, 4096 }, { 0x31, 10, 15, FX_FIRE, 8096 },
    { 0x31, 10, 13, FX_FIRE, 6096 }, { 0x31, 10, 10, FX_FIRE, 4096 }, { 0x31, 10, 3, FX_SMOKE, 6096 },
    { 0x31, 11, 2, FX_SMOKE, 6096 }, { 0x31, 11, 0, FX_SMOKE, 8096 }, { 0x31, 11, 5, FX_SMOKE, 4096 }, { 0x31, 11, 15, FX_SMOKE, 4096 },
    { 0x31, 11, 4, FX_SMOKE, 4096 }, { 0x31, 11, 10, FX_SMOKE, 4096 },
    { 0x31, 17, 2, FX_FIRE, 15096 }, { 0x31, 17, 0, FX_FIRE, 10096 }, { 0x31, 17, 1, FX_FIRE, 8096 }, { 0x31, 17, 3, FX_FIRE, 8096 },
    { 0x31, 17, 5, FX_FIRE, 8096 }, { 0x31, 17, 10, FX_FIRE, 8096 }, { 0x31, 17, 2, FX_SMOKE, 6096 }, { 0x31, 17, 0, FX_SMOKE, 6096 },
    { 0x31, 14, 2, FX_SPARK, 6096 }, { 0x31, 14, 2, FX_SPARK, 6096 }, { 0x31, 14, 0, FX_SPARK, 7096 }, { 0x31, 14, 1, FX_SPARK, 7096 },
    { 0x31, 14, 12, FX_SPARK, 5096 }, { 0x31, 14, 13, FX_SPARK, 5096 }, { 0x31, 14, 10, FX_SPARK, 5096 }, { 0x31, 14, 4, FX_SPARK, 5096 },
    { 0x31, 14, 16, FX_SPARK, 5096 }, { 0x31, 14, 1, FX_SMOKE, 4096 }, { 0x31, 14, 12, FX_SMOKE, 4096 }, { 0x31, 14, 4, FX_SMOKE, 4096 },
    { 0x34, 9, 10, FX_FIRE, 6096 }, { 0x34, 9, 0, FX_FIRE, 7096 }, { 0x34, 9, 15, FX_FIRE, 4096 }, { 0x34, 9, 5, FX_FIRE, 4096 },
    { 0x34, 9, 2, FX_SMOKE, 4096 }, { 0x34, 9, 0, FX_SMOKE, 2096 }, { 0x34, 9, 15, FX_SMOKE, 1096 }, { 0x34, 9, 4, FX_SMOKE, 1096 },
    { 0x34, 10, 10, FX_FIRE, 6096 }, { 0x34, 10, 0, FX_FIRE, 8096 }, { 0x34, 10, 5, FX_FIRE, 4096 }, { 0x34, 10, 1, FX_FIRE, 4096 },
    { 0x34, 10, 15, FX_FIRE, 4096 }, { 0x34, 10, 12, FX_FIRE, 4096 },
    { 0x34, 11, 10, FX_SMOKE, 6096 }, { 0x34, 11, 0, FX_SMOKE, 8096 }, { 0x34, 11, 5, FX_SMOKE, 4096 }, { 0x34, 11, 26, FX_SMOKE, 4096 },
    { 0x34, 11, 16, FX_SMOKE, 4096 }, { 0x34, 11, 1, FX_SMOKE, 4096 },
    { 0x34, 17, 10, FX_FIRE, 18096 }, { 0x34, 17, 0, FX_FIRE, 15096 }, { 0x34, 17, 15, FX_FIRE, 9096 }, { 0x34, 17, 5, FX_FIRE, 10096 },
    { 0x34, 17, 1, FX_FIRE, 10096 }, { 0x34, 17, 11, FX_FIRE, 10096 }, { 0x34, 17, 26, FX_FIRE, 15096 }, { 0x34, 17, 23, FX_FIRE, 10096 },
    { 0x34, 17, 20, FX_FIRE, 10096 }, { 0x34, 17, 2, FX_SMOKE, 8096 }, { 0x34, 17, 0, FX_SMOKE, 8096 }, { 0x34, 17, 15, FX_SMOKE, 8096 },
    { 0x34, 17, 4, FX_SMOKE, 8096 }, { 0x34, 17, 26, FX_SMOKE, 8096 },
    { 0x34, 14, 26, FX_SPARK, 6096 }, { 0x34, 14, 26, FX_SPARK, 6096 }, { 0x34, 14, 0, FX_SPARK, 7096 }, { 0x34, 14, 1, FX_SPARK, 7096 },
    { 0x34, 14, 12, FX_SPARK, 5096 }, { 0x34, 14, 13, FX_SPARK, 5096 }, { 0x34, 14, 10, FX_SPARK, 5096 }, { 0x34, 14, 4, FX_SPARK, 5096 },
    { 0x34, 14, 16, FX_SPARK, 5096 }, { 0x34, 14, 1, FX_SMOKE, 4096 }, { 0x34, 14, 12, FX_SMOKE, 4096 }, { 0x34, 14, 4, FX_SMOKE, 4096 },
};

static void bk_marks(Enemy *e, int weapon, int box)
{
    int type = types[e->type].type, first = 1;
    if ((weapon == 5 || weapon == 6) && !bk.spray) { // 0x80104a2c
        bk.spray = 1;
        bk.spray_n = 0;
        bk.spray_dir = (int16_t)(angle_to(e, leon_x, leon_z) / 8);
    }
    if (weapon == 16) { // the flamethrower: as a flame round, not again for 45 frames
        if (bk.burns || type == 0x34)
            return;
        bk.burns = 45;
        weapon = 10;
    } else if (weapon != 14 && box != 0) { // the grenades only from near
        return;
    }
    if (!e->pose_valid)
        update_pose(e);
    for (unsigned k = 0; k < sizeof(weapon_marks) / sizeof(weapon_marks[0]); k++) {
        const WeaponMark *m = &weapon_marks[k];
        if (m->type != type || m->weapon != weapon)
            continue;
        if (m->fx == FX_SPARK) {
            int x = 128 - rnd(), y = (first ? -472 : 128) - rnd(), z = 128 - rnd();
            bk_effect(e, 6, 0, m->size + rnd() * 8, e->dir / 8, m->part, x, y, z);
        } else {
            bk_effect(e, m->fx == FX_FIRE ? 5 : 4, m->fx == FX_FIRE ? 4 : 0xF, m->size + rnd() * 4, e->dir / 8, m->part, 0, 0, 0);
        }
        first = 0;
    }
}

// ---------------------------------------------------------------- Birkin G2
// William Birkin, second form (type 0x31; room 509, overlay at 0x80100000,
// docs/enemy-others.md section 13). 700 HP (easy 600). Variant 0 is the fight,
// 2 / 3 are the puppets of the scenes (5000 HP, room 500). The room script
// runs his entrance through member 0x17 (obj+0x1d4): bit 1 starts it, he sets
// bit 2 when he has landed, bit 4 starts the fight. Mode 1 (0x80100c4c)
// chooses by distance and facing: close (< 1500, +-0x400) mode 5, a lunge at
// 2500..3400 (mode 2, 0x80101178: 20 HP), a swipe within 2500 (mode 4,
// 0x80101b78: 15 HP; at low health the grab that kills, 500), a sweep when
// Leon runs (mode 8, 0x80104884: 30 HP). Below 100 HP he changes (mode 6,
// 0x80102d48) and goes on in his second manner (variant 1, tables 0x80107af4 /
// 0x80107b10): gait anim 2, one claw (0x80102a08) for modes 2 and 4.
#define TYPE_G2 0x31
#define G2_ENTER 10             // mode 7 (0x80103aa0)
#define G2_WALK 11              // mode 1 (0x80100f64)
#define G2_LUNGE 12             // mode 2
#define G2_SWIPE 13             // mode 4
#define G2_PATH 14              // mode 5 (0x80102878): too close, backs off for 40 ticks
#define G2_SWEEP 15             // mode 8
#define G2_FLINCH 16
#define G2_PUPPET 17            // variants 2 / 3: the scripts move him
#define G2_CHANGE 18            // mode 6 (0x80102d48): into the second manner
#define G2_CLAW 19              // variant 1's modes 2 / 4 (0x80102a08)
#define G2_HOLD 9               // mode 3 (0x801019d4): holds back from a Leon in danger (under ST_DYING)

#define G2_ARM_PARTS 0x1F0u     // parts 4-8: all the cable car and the lift ever show of him
#define G2F_GROWN 1             // bk.step: chest and shoulders are swollen, he breathes with them (obj+0x21c & 0x20)

static int is_g2(const Enemy *e) { return types[e->type].type == TYPE_G2; }
static int g2_variant(const Enemy *e) { return e->flags & 0xFFF & EF_VARIANT; }
// the claw through the roof of the cable car: it can be shot
static int g2_claw_out(const Enemy *e) { return g2_variant(e) == 2 && e->sub >= 1 && e->sub <= 5; }

static void g2_scale(int part, int x, int y, int z) // a part's own scale (flag 0x400), 4096 = off
{
    bk.scale[part][0] = (int16_t)x;
    bk.scale[part][1] = (int16_t)y;
    bk.scale[part][2] = (int16_t)z;
    if (y >= 4096)
        bk.scaled &= ~(1u << part);
    else
        bk.scaled |= 1u << part;
}

static void g2_spawn(Enemy *e)
{
    e->hp = easy() ? 600 : 700;
    e->floor_y = e->y;
    e->g2_time = 2000;
    e->g2_heal = 5;
    bk_reset();
    bk.radius = 900;
    bk.eye_part[0] = 4;
    bk.eye_page[0] = 2;
    shape_set(e, 2, 1, 4096); // the shoulders as they are before the entrance, the eye shut
    shape_set(e, 4, 1, 4096);
    int v = g2_variant(e);
    if (v == 2 || v == 3) {
        e->hp = 5000;
        shadows[e - enemies].w = 0; // off (0x8010087c, 0x80100920)
        bk.hidden = ~0u;
        set_anim(e, SET_GAIT, 0, 0);
        dog_enter(e, G2_PUPPET);
        return;
    }
    g2_scale(3, 4096, 512, 4096); // the claws and the head still to grow
    for (int part = 6; part <= 8; part++)
        g2_scale(part, 2048, 512, 2048);
    bk.hidden = 1u << 3;
    set_anim(e, SET_GAIT, 0x13, 0);
    dog_enter(e, G2_ENTER);
}

#define G2_CLAW_PART 6          // the claw (FUN_801078a0)
#define G2_HAND_PART 11         // the other hand (FUN_8010794c)

static void g2_walk(Enemy *e, int cooldown) // back to mode 1
{
    e->cooldown = (uint8_t)cooldown;
    dog_enter(e, G2_WALK);
    e->sub = 1;
    set_anim(e, SET_GAIT, e->aggr ? 2 : 1, 0);
}

static void g2_point(Enemy *e, int part, int along, int32_t out[3])
{
    const int32_t at[3] = { 0, along, 0 };
    if (!e->pose_valid)
        update_pose(e);
    bone_point(e, part < types[e->type].model.header->num_bones ? part : 0, at, &out[0], &out[1], &out[2]);
}

// Leon within r (x and z, FUN_800151d4) of a point along the part
static int g2_near(Enemy *e, const EnemyTarget *p, int part, int along, int32_t r)
{
    int32_t at[3];
    g2_point(e, part, along, at);
    int64_t dx = p->x - at[0], dz = p->z - at[2];
    return dx * dx + dz * dz < (int64_t)r * r;
}

// The claw is bloody once it has hit Leon (0x801050f4)
static void g2_claw_blood(void)
{
    for (int part = 6; part <= 8; part++)
        bk_tint(part, 64, 48);
}

// A blow of the claw: it never kills (FUN_8003cf38's second argument 1). kind 1 / 2: the hurt
// from the front / behind
static void g2_strike(Enemy *e, const EnemyTarget *p, int damage, int kind, int sound, int blood)
{
    g2_claw_blood();
    sound_at(e, sound);
    game_blood(0, p->x, p->y - 1400, p->z, e->dir, 30, p->y);
    e->g2_blood = (uint8_t)blood;
    e->g2_again = 0;
    game_player_damage_spare(damage);
    game_player_hurt(kind);
}

// The claw's tip scrapes along a wall (FUN_8004c348): sound 7 and sparks, every 7 frames
static void g2_wall(Enemy *e)
{
    int32_t at[3];
    if (e->g2_scrape)
        return;
    g2_point(e, G2_CLAW_PART, 1000, at);
    if (!game_wall_at(at[0], at[1], at[2], 400))
        return;
    e->g2_scrape = 7;
    sound_at(e, 7);
    for (int k = 0; k < 2; k++)
        game_enemy_effect(1, 6, at[0] - (int)(rnd() & 0x7F) + 0x40, at[1] - (int)(rnd() & 0xFF) + 0x80,
                          at[2] - (int)(rnd() & 0x7F) + 0x40, 0x1FA0 / 64, e->dir / 8);
}

// Leon run through (0x80106e58): the move of the third set, from the same point as his killer's
static void g2_victim_tick(Enemy *e)
{
    const EnemyType *t = &types[e->type];
    int anim = t->set_start[2];
    if (!e->g2_kill || anim >= t->model.header->num_anims)
        return;
    int key = e->g2_kill - 1, count = t->model.anims[anim].count;
    int32_t x, z;
    grab_place(&t->model, anim, key < count ? key : count - 1, &x, &z);
    if (key >= 7 && key < count && !(key & 3))
        game_blood(1, x, e->floor_y - 1400, z, (int16_t)(rnd() << 7), 20, e->floor_y);
    if (key == 10) {
        game_player_voice(3);
        leon_blood(8, 48, 0x101030); // 0x80106f04
        leon_blood(0, 96, 0x101030);
    }
    if (key == 89 || key == 98)
        game_player_thud();
    game_player_pose(&t->model, anim, key < count ? key : count - 1, x, z, (grab.dir + 16384) & 32767);
    if (key < count)
        e->g2_kill++;
}

// Anim 9 from key 1, at key 10 over into 11 with the blow on its keys 0-13 (modes 4 and 8)
static int g2_swing(Enemy *e, int i, const EnemyTarget *p, int damage)
{
    int32_t fwd;
    int done = anim_step(e, &fwd), anim = e->anim - types[e->type].set_start[SET_GAIT];
    if (fwd > 0)
        move_dir(e, i, e->dir, fwd);
    if (done)
        return 1;
    if (anim == 11 && e->key <= 13) {
        e->g2_guard = 1;
        e->dir = (e->dir + turn_delta(e, p->x, p->z, 0x20)) & 32767;
        if (p->can_grab && !p->dead &&
            (g2_near(e, p, G2_CLAW_PART, 0, 800) || g2_near(e, p, G2_CLAW_PART, 500, 800)))
            g2_strike(e, p, damage, 1, 4, 5);
        g2_wall(e);
    }
    if (anim == 9 && e->key >= 10) {
        set_anim(e, SET_GAIT, 11, 0);
        e->g2_second = 1;
    }
    return 0;
}

// Mode 7 (0x80103aa0): the script's bit 1 starts it. He stands without a head (anim 0x13, its
// end), the new one grows (0x14, 0x15), the eye on his arm opens and looks (0x16 held), the claws
// grow (0x16); then he sets bit 2. On bit 4 he leaps down roaring (anim 0x0f) and fights.
static void g2_claw_grow(Enemy *e, int part, int from)
{
    int n = (e->key - from) * 32;
    if (n <= 0 || !(bk.scaled >> part & 1))
        return;
    int x = bk.scale[part][0] + n, y = bk.scale[part][1] + n;
    g2_scale(part, x > 4096 ? 4096 : x, y, x > 4096 ? 4096 : x);
    if (e->key & 1)
        bk_effect(e, 0, 0x14, rnd() * 8 + 2048, 0, part, -100, 100, 0);
}

static void g2_enter(Enemy *e, int i)
{
    int w1 = shape_get(e, 2, 1), w2 = shape_get(e, 2, 2), key = e->key, odd = key & 1 ? 1 : -1;
    if (!e->pose_valid)
        update_pose(e);
    if (e->sub < 8) { // chest and belly breathe
        int s = 4096 - bk_breaths[bk.breath];
        for (int part = 0; part <= 2; part++)
            g2_scale(part, s, s, s);
    }
    switch (e->sub) {
    case 0:
        if (e->trigger & 1)
            e->sub = 2;
        break;
    case 2: // the shoulders heave
        w2 = key >= 6 && key <= 34 ? (key - 10) * 8 : key >= 36 && key <= 59 ? -(key - 35) * 4
             : key >= 61 && key <= 74 ? (key - 60) * 8 : key >= 76 ? -(key - 75) * 2 : 0;
        w2 += odd * 60;
        shape_set(e, 2, 1, w1 - w2);
        shape_set(e, 2, 2, shape_get(e, 2, 2) + w2);
        if (anim_step(e, NULL)) {
            e->sub = 3;
            e->timer2 = 0;
            bk.b = 0;
            set_anim(e, SET_GAIT, 0x14, 0);
        }
        break;
    case 3: // ... and burst: the head
        anim_step(e, NULL);
        if (e->timer2 > 30 && !bk.b) {
            w1 -= (e->timer2 - 30) * 4;
            w2 += (e->timer2 - 30) * 4;
            if (w2 > 4096) {
                w2 = 4096;
                w1 = 0;
                bk.b = 1;
            }
        }
        if (bk.b == 1) {
            w2 -= 128;
            if (w2 < 0) {
                w2 = 0;
                bk.b = 2;
            }
        }
        shape_set(e, 2, 1, w1 + odd * 120);
        shape_set(e, 2, 2, w2 - odd * 120);
        if (e->timer2 == 41)
            bk_effect(e, 0, 3, 0x1FA0, e->dir / 8, 3, 0, 0, 0);
        if (e->timer2 >= 46) {
            bk.hidden = 0;
            g2_scale(3, 4096, bk.scale[3][1] + (e->timer2 - 45) * 2, 4096);
            if (!(bk.scaled >> 3 & 1)) {
                shape_set(e, 2, 1, 0);
                shape_set(e, 2, 2, 0);
                e->sub = 4;
                set_anim(e, SET_GAIT, 0x15, 0);
            }
        }
        e->timer2++;
        break;
    case 4:
        if (anim_step(e, NULL)) {
            e->sub = 5;
            e->timer2 = 0;
            set_anim(e, SET_GAIT, 0x16, 0);
        }
        break;
    case 5: // the eye
        if (e->timer2 == 20)
            bk_look(-15, 0);
        else if (e->timer2 == 30)
            bk_look(-15, 8);
        shape_down(e, 4, 1, e->timer2 * 16);
        if (++e->timer2 > 45) {
            bk_look(0, 0);
            e->sub = 6;
        }
        break;
    case 6: // the claws, one after the other
        g2_claw_grow(e, 8, 15);
        g2_claw_grow(e, 6, 20);
        g2_claw_grow(e, 7, 40);
        if (anim_step(e, NULL)) {
            e->trigger |= 2;
            e->sub = 7;
            e->timer2 = 0;
            set_anim(e, SET_GAIT, 0, 0);
        }
        break;
    case 7:
        if (e->timer2 > 30)
            anim_step(e, NULL);
        else
            e->timer2++;
        if (e->trigger & 4) {
            sound_at(e, 9);
            e->sub = 8;
            e->timer2 = 0;
            bk.scaled = bk.hidden = 0;
            set_anim(e, SET_GAIT, 0x0f, 0);
        }
        break;
    case 8: // the leap
    case 9: {
        int done = e->sub == 9 && anim_step(e, NULL);
        e->y += e->timer2++ * 30;
        if (e->sub == 8 && e->y >= e->floor_y - 1999)
            e->sub = 9;
        else if (e->sub == 9 && e->y >= e->floor_y - 399)
            e->y = e->floor_y;
        if (e->sub == 8 || e->key < 12)
            move_dir(e, i, e->dir, 200);
        if (done) {
            e->y = e->floor_y;
            e->cooldown = 10;
            dog_enter(e, G2_WALK);
        }
        break;
    }
    }
}

// What grows in mode 6 (0x80102d48): from key 21 the chest, from 61 the shoulders, his box all the
// time; blood out of both
static void g2_grow(Enemy *e)
{
    int key = e->key, past = key < 61 ? 0 : key > 91 ? 31 : key - 60;
    if (!e->pose_valid)
        update_pose(e);
    if (key == 30 || key == 35 || key == 50)
        bk_effect(e, 0, 0, 5072, e->dir / 8, 3, 300, 0, 0);
    if (key >= 6 && key <= 24)
        for (int sub = 0; sub < 2; sub++)
            bk_effect(e, 0, sub, sub ? 0x17B8 : 6072, rnd() * 16, 2, 400, -44 - rnd() * 2, 128 - rnd());
    if (key >= 21 && key <= 61 && !(key & 3)) {
        int x = 364 - (rnd() & 0x7F);
        bk_effect(e, 0, 0, 5072, e->dir / 8, 2, x, 200, 364 - (rnd() & 0x7F));
        bk_effect(e, 0, 0, 5072, e->dir / 8, 2, x, 200, -236 - (rnd() & 0x7F));
    }
    if (key == 15)
        bk_tint(2, 0x101030, 0x101020);
    if (key == 40)
        bk_tint(1, 0x101040, 0x101020);
    if (bk.radius < 1100)
        bk.radius += 5;
    shape_set(e, 2, 1, past * 128);
    shape_set(e, 2, 2, past * 64 - (key & 1) * 128);
    if (key >= 21 && !(bk.step & G2F_GROWN)) {
        int w = shape_get(e, 1, 1) + 64;
        shape_set(e, 1, 1, w > 4096 ? 4096 : w);
        if (w > 4096)
            bk.step |= G2F_GROWN;
    }
}

static void g2_looks(Enemy *e) // 0x80100284: the end of every frame
{
    if (!types[e->type].shapes)
        return;
    if (!e->pose_valid)
        update_pose(e);
    bk.breath = (bk.breath + 1) & 63;
    if (bk.burns)
        bk.burns--;
    if (bk.step & G2F_GROWN) {
        int s = bk.breath & 1 ? -128 : 128;
        shape_set(e, 1, 1, 4096 - bk_breaths[bk.breath] * 16);
        if (e->state != G2_CHANGE) {
            shape_set(e, 2, 1, shape_get(e, 2, 1) - s);
            shape_set(e, 2, 2, shape_get(e, 2, 2) + s);
        }
        if (bk.breath & 16)
            bk_look(15 - rnd() % 30, 15 - rnd() % 30);
    }
    bk_spray(e, 2);
    eye_step(&bk.eye[0], -17, 20, -17, 20);
    bk_twitch(e, 1);
}

// Variant 2, on the roof of the cable car (room 500; modes 0 / 1: 0x80103244, 0x801033a0). The
// script's 0x10 + n lets his claw through at place n: anim 0x10 down, 0x12 groping, 0x11 away
// again. A hit drives it out.
static void g2_roof_blow(Enemy *e, const EnemyTarget *p, int32_t r, int second)
{
    int n = e->anim - types[e->type].set_start[SET_GAIT], key = e->key;
    int hits = n == 0x10 ? key >= 9 && key <= 11 : (key >= 15 && key <= 19) || (key >= 43 && key <= 52); // frame flags 0x30000
    if (!hits || !p->can_grab || p->dead || !g2_near(e, p, G2_CLAW_PART, 0, r))
        return;
    sound_at(e, 2);
    int dead = game_player_damage(5) == 2;
    if (game_player_damage(second) == 2 || dead)
        game_player_killed();
    else
        game_player_hurt(1);
    g2_claw_blood();
    e->g2_blood = 5;
}

static void g2_roof(Enemy *e, const EnemyTarget *p)
{
    static const int16_t places[6][2] = { { -25056, -22878 }, { -20574, -23130 }, { -16020, -23040 },
                                          { -25020, -25344 }, { -22014, -25200 }, { -15948, -25596 } }; // 0x80107b3c
    switch (e->sub) {
    case 0:
        if (!(e->trigger & 0x10) || (e->trigger & 0xF) > 5)
            break;
        e->x = places[e->trigger & 0xF][0];
        e->z = places[e->trigger & 0xF][1];
        set_anim(e, SET_GAIT, 0x10, 0);
        sound_at(e, 3);
        e->sub = 1;
        break;
    case 1:
    case 2: { // his back to Leon
        int down = e->sub == 1;
        if (down || (e->key >= 21 && e->key <= 33)) {
            e->dir = (e->dir + 16384) & 32767;
            e->dir = (e->dir + turn_delta(e, p->x, p->z, down ? 128 : 8) + 16384) & 32767;
        }
        int done = anim_step(e, NULL);
        if (down && e->key == 4)
            bk.hidden = ~G2_ARM_PARTS;
        if (down && e->key >= 5 && e->key <= 9)
            e->y += 300;
        if (down && e->key == 8)
            sound_at(e, 1);
        g2_roof_blow(e, p, down ? 800 : 500, down ? 5 : 2);
        if (done) {
            e->sub = down ? 2 : 4;
            set_anim(e, SET_GAIT, down ? 0x12 : 0x11, 0);
            e->timer = 5;
        }
        break;
    }
    case 4: // out again
        if (e->timer) {
            e->timer--;
            e->y -= 300;
        }
        if (anim_step(e, NULL) && !e->timer) {
            e->trigger &= ~0x10;
            bk.hidden = ~0u;
            e->dir = (int16_t)(rnd() * 128);
            e->sub = 0;
        }
        break;
    }
}

// Variant 3, the lift (room 505; mode 9, 0x80104e0c): on bit 1 the arm reaches in with the
// room's moves 0 and 1 and draws back
static int g2_room_step(Enemy *e)
{
    if (!e->anim_set)
        return 1;
    if (e->key < e->anim_set->anims[e->anim].count - 1)
        e->key++;
    return e->key >= e->anim_set->anims[e->anim].count - 1;
}

static void g2_lift(Enemy *e, int i)
{
    const Model *set = room_sets[i];
    if (!set || set->header->num_anims < 2)
        return;
    int done;
    switch (e->sub) {
    case 0:
        e->anim_set = set;
        e->anim = e->key = 0;
        bk.a = 0;
        e->timer2 = 0; // his speed (obj+0x144)
        if (e->trigger & 1)
            e->sub = 1;
        break;
    case 1:
        if (e->key == 17)
            bk.hidden &= ~(1u << 4);
        if (e->key == 14)
            bk.hidden &= ~(1u << 5);
        if (e->key == 11)
            bk.hidden &= ~(7u << 6);
        done = g2_room_step(e);
        move_dir(e, i, e->dir, e->timer2);
        if (e->key >= 11)
            e->timer2 += 70;
        if (done) {
            e->sub = 2;
            e->timer = 10;
            e->anim = 1;
            e->key = 0;
        }
        break;
    case 2: // shaking
        if (e->timer-- == 0) {
            e->sub = 3;
            e->timer2 = 0;
        }
        e->x += 16 - (rnd() & 31);
        e->z += 16 - (rnd() & 31);
        break;
    case 3:
        done = g2_room_step(e);
        move_dir(e, i, e->dir, e->timer2);
        e->timer2 -= 4;
        if (e->key == 25)
            bk.hidden |= 1u << 4;
        if (e->key == 30)
            bk.hidden |= 1u << 5;
        if (done) {
            bk.hidden |= 7u << 6;
            e->sub = 0;
        }
        break;
    }
}

static void g2_tick(Enemy *e, int i, const EnemyTarget *p, uint32_t d)
{
    int32_t fwd;
    g2_victim_tick(e);
    if (e->g2_held && e->state != G2_SWIPE) { // stopped with Leon on his claw
        e->g2_held = 0;
        game_player_grabbed(0);
    }
    if (e->cooldown)
        e->cooldown--;
    if (e->g2_scrape)
        e->g2_scrape--;
    if (e->g2_window && --e->g2_window == 0 && e->g2_points && --e->g2_points)
        e->g2_window = 16; // a point less every 16 frames
    if (e->state != G2_PUPPET && e->state != G2_ENTER && e->state != G2_CHANGE && e->g2_time) {
        if (e->hp <= 500)
            e->g2_time--;
        if (e->g2_heal)
            e->g2_heal--;
        else {
            e->g2_heal = 7;
            if (!easy() && !e->aggr && e->hp > 0 && e->hp < 500)
                e->hp++; // he heals: one every 8 frames
        }
    }
    if (e->g2_blood) {
        int32_t at[3];
        e->g2_blood--;
        g2_point(e, G2_CLAW_PART, 1000, at);
        game_blood(e->g2_blood & 1, at[0], at[1], at[2], e->dir, 15, e->floor_y);
    }
    switch (e->state) {
    case G2_PUPPET:
        if (g2_variant(e) == 2)
            g2_roof(e, p);
        else
            g2_lift(e, i);
        break;
    case G2_ENTER:
        g2_enter(e, i);
        break;
    case G2_WALK: {
        if (e->sub == 0) {
            set_anim(e, SET_GAIT, e->aggr ? 2 : 1, 0);
            e->sub = 1;
            break;
        }
        int delta = turn_delta(e, p->x, p->z, in_cone(e, p->x, p->z, 0x338) ? 0x20 : 0x30);
        e->dir = (e->dir + delta) & 32767;
        if (anim_step(e, &fwd) && (rnd() & 1))
            sound_at(e, 13);
        if (fwd > 0)
            move_dir(e, i, e->dir, fwd);
        if (e->aggr) { // variant 1's check (0x80100e8c)
            if (d < 1500 && in_cone(e, p->x, p->z, 0x400))
                dog_enter(e, G2_PATH);
            else if (!p->dead && p->can_grab && !e->cooldown && d < 3000 && in_cone(e, p->x, p->z, 0x270))
                dog_enter(e, G2_CLAW);
            break;
        }
        // 0x80100c4c, later ones over earlier ones: below 100 HP the change; close by
        // (< 1500, +-0x400) mode 5; the lunge 2501-3399 (+-0x400, no cooldown), the swipe
        // within 2500 (+-0x4c8, cooldown under 10), the sweep within 3400 while the
        // cooldown runs (+-0x270, Leon running, 1 in 4) - none with Leon held
        if (e->hp < 100 || !e->g2_time) {
            e->aggr = 1;
            dog_enter(e, G2_CHANGE);
            break;
        }
        if (d < 1500 && in_cone(e, p->x, p->z, 0x400)) {
            dog_enter(e, G2_PATH);
            break;
        }
        if (p->dead || !p->can_grab)
            break;
        int next = -1;
        if (!e->cooldown && d > 2500 && d < 3400 && in_cone(e, p->x, p->z, 0x400))
            next = G2_LUNGE;
        if (d < 2500 && in_cone(e, p->x, p->z, 0x4c8) && e->cooldown < 10)
            next = G2_SWIPE;
        if (e->cooldown && d < 3400 && (p->noise & 4) && in_cone(e, p->x, p->z, 0x270) && !(rnd() & 3))
            next = G2_SWEEP;
        // Leon below 60 HP: an attack chosen is held back (mode 3) two times, the third goes
        if (next >= 0 && p->hp > 0 && p->hp < 60) {
            if (++e->g2_hold < 3)
                next = G2_HOLD;
            else
                e->g2_hold = 0;
        }
        if (next >= 0)
            dog_enter(e, next);
        break;
    }
    case G2_HOLD: // anim 0x17 (blend 0x0f: turns 32 a tick to Leon while it lasts); at its end
                  // within 3400 the lunge (mode 2) or, 1 in 4, a feint: anim 6 to key 18, then
                  // mode 1 (cooldown 15); farther mode 1 (15). Its check (0x8010186c): below 100
                  // the change; from key 11, Leon coming at it (his speed obj+0x144 > 0 facing it,
                  // or < 0 backing into it - here: nearer than a tick ago) within 1500 and
                  // +-0x400: the swipe; outside +-0x400 or 5001 away: from key 26 mode 1 (10)
        if (e->sub == 0) {
            set_anim(e, SET_GAIT, 0x17, 0);
            e->timer = 15;
            e->timer2 = (int16_t)(d < 32767 ? d : 32767);
            e->sub = 1;
        }
        if (e->hp < 100 || !e->g2_time) {
            e->aggr = 1;
            dog_enter(e, G2_CHANGE);
            break;
        }
        {
            int near = in_cone(e, p->x, p->z, 0x400), coming = (int)d < e->timer2;
            e->timer2 = (int16_t)(d < 32767 ? d : 32767);
            if (e->sub == 1) {
                if (e->timer > 0) {
                    e->timer--;
                    e->dir = (e->dir + turn_delta(e, p->x, p->z, 32)) & 32767;
                }
                int done = anim_step(e, &fwd);
                if (fwd > 0)
                    move_dir(e, i, e->dir, fwd);
                if (p->can_grab && !p->dead && e->key >= 11 && near && d < 1500 && coming) {
                    e->g2_hold = 0;
                    dog_enter(e, G2_SWIPE);
                    break;
                }
                if ((!near || d > 5000) && e->key >= 26) {
                    e->cooldown = 10;
                    dog_enter(e, G2_WALK);
                    e->sub = 1;
                    set_anim(e, SET_GAIT, 1, 0);
                    break;
                }
                if (done) {
                    if (d < 3400 && (rnd() & 3)) {
                        dog_enter(e, G2_LUNGE);
                    } else if (d < 3400) {
                        set_anim(e, SET_GAIT, 6, 0);
                        e->sub = 3;
                    } else {
                        e->cooldown = 15;
                        dog_enter(e, G2_WALK);
                        e->sub = 1;
                        set_anim(e, SET_GAIT, 1, 0);
                    }
                }
            } else { // the feint
                anim_step(e, &fwd);
                if (fwd > 0)
                    move_dir(e, i, e->dir, fwd);
                if (e->key == 18) {
                    e->cooldown = 15;
                    dog_enter(e, G2_WALK);
                    e->sub = 1;
                    set_anim(e, SET_GAIT, 1, 0);
                }
            }
        }
        break;
    case G2_PATH: // anim 1 (2 in variant 1) backwards (FUN_8001581c with 1, FUN_800289d4 with
                  // 0x10080) for 40 ticks (obj+0x158), turning 32 a tick to Leon,
                  // half speed for 11 ticks (obj+0x14e, the blend counter from 0x1f, >= 21);
                  // its check (0x80102818): +-0x400 and 2501 or more away:
                  // mode 1; at the end mode 1, but within 3000 and +-0x400 mode 2 or 4 (rand &
                  // 1; with Leon at 0 HP 4) - variant 1 the claw for both
        if (e->sub == 0) {
            set_anim(e, SET_GAIT, e->aggr ? 2 : 1, 0);
            e->timer = 40;
            e->sub = 1;
        }
        e->dir = (e->dir + turn_delta(e, p->x, p->z, 32)) & 32767;
        anim_back(e, &fwd);
        if (e->timer >= 30) // obj+0x14e, the blend from the last pose (31 down), still >= 21
            fwd /= 2;
        if (fwd > 0)
            move_dir(e, i, (e->dir + 16384) & 32767, fwd);
        if (in_cone(e, p->x, p->z, 0x400) && d > 2500) {
            dog_enter(e, G2_WALK);
            e->sub = 1;
            break;
        }
        if (--e->timer < 0) {
            int next = G2_WALK;
            if (!p->dead && p->can_grab && d < 3000 && in_cone(e, p->x, p->z, 0x400))
                next = e->aggr ? G2_CLAW : (rnd() & 1) || p->hp <= 0 ? G2_SWIPE : G2_LUNGE;
            dog_enter(e, next);
            if (next == G2_WALK)
                e->sub = 1;
        }
        break;
    case G2_CHANGE: // anim 0x0e, sound 12, HP held (9000 while it plays); he grows and bleeds
                    // (g2_grow); then mode 1 with his HP back (at most 100) and the cooldown 10
        if (e->sub == 0) {
            set_anim(e, SET_GAIT, 0x0e, 0);
            sound_at(e, 12);
            e->timer2 = (int16_t)e->hp;
            e->sub = 1;
            if (!e->pose_valid)
                update_pose(e);
            bk_effect(e, 0, 0, 5072, e->dir / 8, 3, 400, 100, 0);
        }
        e->hp = 9000;
        g2_grow(e);
        {
            int done = anim_step(e, &fwd);
            if (fwd > 0)
                move_dir(e, i, e->dir, fwd);
            if (done) {
                e->hp = e->timer2 > 100 ? 100 : e->timer2;
                e->cooldown = 10;
                dog_enter(e, G2_WALK);
                e->sub = 1;
                set_anim(e, SET_GAIT, 2, 0);
            }
        }
        break;
    case G2_CLAW: { // anim 12 or 13, turning 8 a tick to Leon (16 more on the hit keys: frame
                    // flag 0x10000, 27-34 / 26-43); there part 6 or 500 along it within 800
                    // (x and z, FUN_800151d4), once: FUN_8003cf38(5) twice, sound 6, blood;
                    // at the end mode 1, cooldown 20
        static const uint8_t hit_keys[2][2] = { { 27, 34 }, { 26, 43 } };
        if (e->sub == 0) {
            e->iv_hit = (uint8_t)(rnd() & 1);
            set_anim(e, SET_GAIT, 12 + e->iv_hit, 0);
            e->g2_guard = 0;
            e->sub = 1;
        }
        e->dir = (e->dir + turn_delta(e, p->x, p->z, 8)) & 32767;
        int done = anim_step(e, &fwd);
        if (fwd > 0)
            move_dir(e, i, e->dir, fwd);
        const uint8_t *k = hit_keys[e->iv_hit & 1];
        if (e->key >= k[0] && e->key <= k[1]) {
            e->g2_guard = 1;
            e->dir = (e->dir + turn_delta(e, p->x, p->z, 16)) & 32767;
            if (e->sub == 1 && p->can_grab && !p->dead) {
                static const int32_t at[2][3] = { { 0, 0, 0 }, { 0, 500, 0 } };
                if (!e->pose_valid)
                    update_pose(e);
                for (int n = 0; n < 2 && e->sub == 1; n++) {
                    int32_t hx, hy, hz;
                    bone_point(e, 6 < types[e->type].model.header->num_bones ? 6 : 0, at[n], &hx, &hy, &hz);
                    int64_t dx = p->x - hx, dz = p->z - hz;
                    if (dx * dx + dz * dz < 800 * 800) {
                        e->sub = 2;
                        sound_at(e, 6);
                        game_blood(0, p->x, p->y - 1400, p->z, e->dir, 30, p->y);
                        g2_claw_blood();
                        int r = game_player_damage(5);
                        if (r != 2)
                            r = game_player_damage(5);
                        if (r == 2)
                            game_player_killed();
                        else
                            game_player_hurt(((p->dir - e->dir + 8192) & 32767) < 16384 ? 2 : 1);
                    }
                }
            }
        }
        if (done) {
            e->cooldown = 20;
            dog_enter(e, G2_WALK);
            e->sub = 1;
            set_anim(e, SET_GAIT, 2, 0);
        }
        break;
    }
    case G2_LUNGE: { // 0x80101178: anim 6 (from key 15 while Leon has more than 60 HP), the blow on
                     // keys 27-34; Leon within 3000 at key 40: anim 7, a second one on 11-21, which
                     // gets him even while he reels
        if (e->sub == 0) {
            set_anim(e, SET_GAIT, 6, p->hp > 60 ? 15 : 0);
            e->timer = 15;
            e->g2_second = e->g2_again = e->g2_guard = 0;
            e->sub = 1;
        }
        int done = anim_step(e, &fwd);
        if (e->timer > 0) { // half as far while the pose blends in (obj+0x14e)
            e->timer--;
            fwd /= 2;
        }
        if (fwd > 0)
            move_dir(e, i, e->dir, fwd);
        if (done) {
            g2_walk(e, 20);
            break;
        }
        if (!e->g2_second && e->key >= 6 && e->key <= 18) {
            e->dir = (e->dir + turn_delta(e, p->x, p->z, 8)) & 32767;
            if (d > 3800 || !in_cone(e, p->x, p->z, 0x590)) {
                g2_walk(e, 10);
                break;
            }
        }
        if (!e->g2_second && e->key == 40 && d < 3000) {
            set_anim(e, SET_GAIT, 7, 0);
            e->timer = 15;
            e->g2_second = 1;
            e->g2_again = !p->can_grab && p->hp > 0;
        }
        if (e->g2_second ? e->key >= 11 && e->key <= 21 : e->key >= 27 && e->key <= 34) {
            e->g2_guard = 1;
            e->dir = (e->dir + turn_delta(e, p->x, p->z, 0x20)) & 32767;
            if (e->g2_second && !in_cone(e, p->x, p->z, 0x400))
                e->dir = (e->dir + 0x80 * 8) & 32767;
            if ((p->can_grab || e->g2_again) && !p->dead &&
                (g2_near(e, p, G2_CLAW_PART, -300, 1200) || g2_near(e, p, G2_CLAW_PART, 400, 1200))) {
                // from the side it swings to; the second one from the other side
                int behind = ((p->dir - (angle_to(e, p->x, p->z) - 8192) + 8192) & 32767) < 16384;
                g2_strike(e, p, 20, 1 + (behind ^ e->g2_second), 3, 6);
            }
            g2_wall(e);
        }
        break;
    }
    case G2_SWIPE: // 0x80101b78: the hand seizes Leon (anim 5) and drags him along; weak, he is run
                   // through, else let go and struck
        switch (e->sub) {
        case 0:
            set_anim(e, SET_GAIT, 5, 0);
            e->dir = (e->dir + turn_delta(e, p->x, p->z, 0x20)) & 32767;
            e->g2_second = 0;
            e->sub = 1;
            // fall through
        case 1: {
            int done = anim_step(e, &fwd);
            if (fwd > 0)
                move_dir(e, i, e->dir, fwd);
            if (!done && e->key >= 5 && e->key <= 20) {
                if (!e->g2_second) {
                    e->dir = (e->dir + turn_delta(e, p->x, p->z, 0x80)) & 32767;
                    if (p->can_grab && !p->dead && g2_near(e, p, G2_HAND_PART, 0, 800)) {
                        e->g2_second = e->g2_held = 1;
                        grab.dir = p->dir;
                        game_player_grabbed(1);
                        game_player_voice(0);
                        sound_at(e, 8);
                    }
                }
                if (e->g2_held) {
                    int32_t at[3], x = p->x, z = p->z;
                    int diff = ((angle_to(e, x, z) + 16384 - grab.dir + 16384) & 32767) - 16384;
                    g2_point(e, G2_HAND_PART, 0, at);
                    if (!game_blocked(x, z, at[0], z, p->y))
                        x = at[0];
                    if (!game_blocked(x, z, x, at[2], p->y))
                        z = at[2];
                    grab.dir = (int16_t)((grab.dir + (diff > 2048 ? 2048 : diff < -2048 ? -2048 : diff)) & 32767);
                    if (types[e->type].set_start[2] < types[e->type].model.header->num_anims)
                        game_player_pose(&types[e->type].model, types[e->type].set_start[2], 0, x, z, grab.dir);
                    if (!(e->key & 3))
                        game_blood(0, x, p->y - 1400, z, e->dir, 15, p->y);
                }
                break;
            }
            if (e->g2_held) {
                e->g2_held = 0;
                game_player_grabbed(0);
            }
            if (e->g2_second)
                e->dir = (e->dir + turn_delta(e, p->x, p->z, 0x40)) & 32767;
            if (!done)
                break;
            if (!e->g2_second || p->dead)
                g2_walk(e, 15);
            else if (p->hp <= 20)
                e->sub = 2;
            else if (((rnd() >> (rnd() & 3)) & 3) == 0)
                dog_enter(e, G2_LUNGE);
            else
                e->sub = 5;
            break;
        }
        case 2: { // both moves go from one point (FUN_80015534)
            int32_t ox, oz;
            e->dir = (int16_t)angle_to(e, p->x, p->z);
            set_anim(e, SET_GAIT, 9, 0);
            turned_offset(&types[e->type].model, e->anim, 0, e->dir, &ox, &oz);
            grab.ax = e->x - ox;
            grab.az = e->z - oz;
            grab.dir = e->dir;
            g2_claw_blood();
            game_player_damage(500);
            credit_kill(e, 0);
            game_player_grabbed(1);
            e->g2_kill = 1;
            e->sub = 3;
            break;
        }
        case 3: {
            int32_t ox, oz, at[3];
            if (anim_step(e, NULL)) {
                set_anim(e, SET_GAIT, 0x17, 0);
                e->sub = 4;
                break;
            }
            turned_offset(&types[e->type].model, e->anim, e->key, e->dir, &ox, &oz);
            e->x = grab.ax + ox;
            e->z = grab.az + oz;
            if (e->key == 6)
                sound_at(e, 5);
            if (e->key >= 7 && !(e->key & 3)) {
                g2_point(e, G2_CLAW_PART, 0, at);
                game_blood(1, at[0], at[1], at[2], e->dir, 20, e->floor_y);
            }
            break;
        }
        case 4: // Leon is dead
            anim_step(e, NULL);
            break;
        case 5:
            set_anim(e, SET_GAIT, 9, 1);
            e->dir = (e->dir + turn_delta(e, p->x, p->z, 0x20)) & 32767;
            e->g2_second = 0;
            e->sub = 6;
            // fall through
        default:
            if (g2_swing(e, i, p, 15))
                g2_walk(e, e->g2_second ? (rnd() & 7) + 10 : 30);
            break;
        }
        break;
    case G2_SWEEP: // 0x80104884: the blow alone, 30
        if (e->sub == 0) {
            set_anim(e, SET_GAIT, 9, 1);
            e->g2_second = e->g2_guard = 0;
            e->sub = 1;
        }
        if (!e->g2_second)
            e->dir = (e->dir + turn_delta(e, p->x, p->z, 0x20)) & 32767;
        if (g2_swing(e, i, p, 30))
            g2_walk(e, 10);
        break;
    case G2_FLINCH: // 0x801065f4: up to key 15
        if (e->sub == 0) {
            set_anim(e, SET_GAIT, ((p->dir - e->dir + 8192) & 32767) < 16384 ? 3 : 4, 0);
            sound_at(e, 9);
            e->g2_hold++;
            e->sub = 1;
        }
        anim_step(e, &fwd); // from behind forward, else back
        if (fwd)
            move_dir(e, i, e->dir, fwd);
        if (e->key >= 15)
            g2_walk(e, e->cooldown);
        break;
    case ST_DYING:
        if (e->sub == 0) {
            set_anim(e, SET_GAIT, 10, 0);
            sound_at(e, 8);
            e->sub = 1;
        }
        if (anim_step(e, NULL))
            e->state = ST_DEAD;
        break;
    default:
        anim_step(e, NULL);
        break;
    }
}

// Each weapon wears him down (points 0x80107b5b by its number, 0x8010516c); at 12 he flinches -
// not in the middle of an attack - and once for falling below 200 HP
static void g2_shot(Enemy *e, int weapon, int box)
{
    static const uint8_t points[19] = { 3, 1, 4, 4, 3, 10, 20, 6, 10, 8, 20, 8, 3, 2, 20, 1, 0, 20, 2 };
    if (e->state == G2_PUPPET && e->sub == 2) { // away with it (obj+0x1d3)
        e->sub = 4;
        e->timer = 5;
        set_anim(e, SET_GAIT, 0x11, 0);
    }
    if (e->state == G2_PUPPET || e->state == G2_ENTER)
        return;
    bk_marks(e, weapon, box);
    bk.twitch = 1;
    if (e->state == G2_CHANGE) { // HP 9000 while it plays: nothing happens
        e->hp = 9000;
        return;
    }
    if (e->hp < 0) {
        if (e->aggr) {
            dog_enter(e, ST_DYING);
            return;
        }
        e->hp = 10; // he has to change first (0x80106758, obj+0x21c & 0x100)
    }
    if (weapon != 1)
        sound_at(e, 2);
    if (!e->g2_low && e->hp < 200) {
        e->g2_points = 50;
        e->g2_low = 1;
    }
    if (e->state == G2_FLINCH)
        return;
    e->g2_points += weapon >= 0 && weapon < 19 ? points[weapon] : 0;
    if (!e->g2_window)
        e->g2_window = 16;
    if (e->g2_points < 12 || e->state == G2_SWIPE ||
        ((e->state == G2_LUNGE || e->state == G2_SWEEP || e->state == G2_CLAW) && e->g2_guard))
        return;
    e->g2_points = e->g2_window = 0;
    dog_enter(e, G2_FLINCH);
}

// ---------------------------------------------------------------- the last G
// Birkin's last form in the lab (type 0x34, room 617; overlay 0x64f800 of
// CDEMD0.EMS, docs/enemy-others.md section 14). 1000 HP (easy 900). It waits
// (mode 13, anim 0x17) until the script sets member 0x17 bit 1, drops from
// above, lands (anims 0x19, 9) and fights: it walks at Leon (anim 2) and
// claws (mode 2: anim 3 or 4, 15 HP). Below 700 HP it changes (mode 0: anims
// 0x0b, 0x0c, 0x0a, 700 HP again, easy 500), reports bit 2 to the script
// (which plays a scene and answers with 0x10) and fights on. When it dies
// (0x801072e8, anim 0x11) it reports bit 4: the script's ending.
#define TYPE_GLAST 0x34
#define GL_WAIT 10              // mode 13 (0x80104910)
#define GL_DROP 11
#define GL_WALK 12              // mode 1 (0x80101670)
#define GL_CLAW 13              // mode 2 (0x80101874)
#define GL_CHANGE 14            // mode 0 (0x80100bd4)
#define GL_FLINCH 15            // routine 2 of the first form (0x80106958)
#define GL_PATH 16              // mode 8 (0x80103ecc): 40 ticks along the zone path at Leon
#define GL_SECOND 17            // after the change: gl_mode

static int is_glast(const Enemy *e) { return types[e->type].type == TYPE_GLAST; }

static void glast_spawn(Enemy *e)
{
    e->hp = easy() ? 900 : 1000;
    e->floor_y = 0;             // the floor of 617 (the script sets y -0x2328 before the drop)
    e->aggr = 0;                // obj+0x10e: 1 after the change
    bk_reset();
    bk.eye_part[0] = 16;
    bk.eye_page[0] = 2;
    bk.eye_part[1] = 10;
    bk.eye_page[1] = 2;
    for (int part = 0; part < 27; part++) // the second shape of all parts is the first form
        shape_set(e, part, 1, 4096);
    shape_place_all(e, 0);
    set_anim(e, SET_GAIT, 0x17, 0);
    dog_enter(e, GL_WAIT);
}

static void glast_walk(Enemy *e)
{
    set_anim(e, SET_GAIT, 2, 0);
    dog_enter(e, GL_WALK);
    e->sub = 1;
}

static int glast_claw_near(Enemy *e, const EnemyTarget *p)
{
    static const int32_t at[2][3] = { { 0, 0, 0 }, { 0, 600, 0 } };
    if (!e->pose_valid)
        update_pose(e);
    for (int n = 0; n < 2; n++) {
        int32_t x, y, z;
        bone_point(e, e->iv_hit ? 14 : 18, at[n], &x, &y, &z);
        int64_t dx = p->x - x, dz = p->z - z, r = n ? 1500 : 1700;
        if (dx * dx + dz * dz < r * r)
            return 1;
    }
    return 0;
}

// ---- after the change (obj+0x10e bit 0): he walks, charges, leaps at Leon and onto the two
// blocks of machinery (3600 high), hops aside, swipes, and throws him. Modes 3-17: checks
// 0x8010aaa4.., actions 0x8010aaec..; the counters run in the frame loop (0x80100134).
#define GL2_WALK 3              // 0x80102644, check 0x801021a4
#define GL2_CHARGE 4            // 0x80102830
#define GL2_LEAP 5              // 0x80102ee8
#define GL2_LAND 6              // 0x801037a0
#define GL2_WALL 7              // 0x801038d4
#define GL2_STAND 10            // 0x801040bc
#define GL2_HOP 11              // 0x80104190
#define GL2_CROUCH 12           // 0x80104714
#define GL2_SWIPE 14            // 0x80104b1c
#define GL2_THROW 15            // 0x80104eb8
#define GL2_CLIMB 16            // 0x801052c0
#define GL2_ACROSS 17           // ... from one block to the other
// obj+0x21a
#define GLF_WINDOW 0x001        // the hits of the last frames are counted (gl_points)
#define GLF_HIT 0x002           // this attack has hit
#define GLF_JUMP 0x004
#define GLF_CLUNG 0x008         // this leap has been off a wall already
#define GLF_FALL 0x010
#define GLF_LEDGE 0x020         // up on a block
#define GLF_AIR 0x080           // hits do not stop him, he dies when he has landed
#define GL_LEDGE_Y (-3600)      // 0xf1f0
#define GL_CLAW_PART 10         // part + 0x700

static const int16_t gl_ledge[8][2] = { // 0x8010a970: four places on each block
    { -18000, -11000 }, { -18000, -14500 }, { -18000, -18000 }, { -18000, -21300 },
    { -9000, -11000 }, { -9000, -14500 }, { -9000, -18000 }, { -9000, -21300 },
};
static const int16_t gl_floor_at[16][2] = { // 0x8010a998: eight round each block
    { -21800, -7400 }, { -21800, -16200 }, { -21800, -25100 }, { -18000, -25200 },
    { -13200, -25200 }, { -13200, -16100 }, { -13200, -7300 }, { -17900, -7300 },
    { -13800, -7300 }, { -13900, -16200 }, { -13900, -25400 }, { -9200, -25400 },
    { -5100, -25400 }, { -5100, -16700 }, { -5100, -7200 }, { -9100, -7200 },
};
static struct {
    uint8_t count, list[4];     // the places on a block in front of him (0x8010a990 / 994)
    uint8_t near;               // the place on the floor nearest to Leon (0x8010a9d8)
} gl_spots;

static void gl_mode(Enemy *e, int mode)
{
    e->gl_mode = (uint8_t)mode;
    e->sub = 0;
}

static void gl_hop(Enemy *e, int kind)
{
    gl_mode(e, GL2_HOP);
    e->gl_hop = (uint8_t)kind;
}

static void gl_turn(Enemy *e, int32_t x, int32_t z, int rate)
{
    e->dir = (int16_t)((e->dir + turn_delta(e, x, z, rate)) & 32767);
}

static void gl_look(Enemy *e, const EnemyTarget *p) // FUN_8010a728
{
    int side = rnd() >> (rnd() & 3) & 1;
    if (e->x < -15000)
        side = 0;
    if (e->x > -11800)
        side = 1;
    int block = (e->gl_flags & GLF_LEDGE ? side ^ 1 : side) * 4;
    gl_spots.count = 0;
    for (int k = block; k < block + 4; k++)
        if (in_cone(e, gl_ledge[k][0], gl_ledge[k][1], 0x270))
            gl_spots.list[gl_spots.count++] = (uint8_t)k;
    int64_t best = INT64_MAX;
    for (int k = side * 8; k < side * 8 + 8; k++) {
        int64_t dx = p->x - gl_floor_at[k][0], dz = p->z - gl_floor_at[k][1];
        if (dx * dx + dz * dz < best) {
            best = dx * dx + dz * dz;
            gl_spots.near = (uint8_t)k;
        }
    }
}

// the floor under him (obj+0x1c2, FUN_8004c348): the top of a block his body is over
static int32_t gl_floor(const Enemy *e, int32_t r)
{
    int n;
    const RoomBox *b = game_room_boxes(&n);
    int32_t body = e->y + (e->pose_valid ? e->pose_ofs[1] : -2200), floor = 0;
    for (; n > 0; n--, b++) {
        int32_t top = -1800 * (b->type >> 6 & 31) - 100 * (b->type >> 11);
        if (b->shape < 10 && body <= top && top < floor && box_near(b, e->x, e->z, r, ~0u, BOX_ENEMY))
            floor = top;
    }
    return floor;
}

static int32_t gl_depth(const RoomBox *b, int32_t x, int32_t z, int32_t r)
{
    int32_t a = x - (b->x - r), c = b->x + b->w + r - x, d = z - (b->z - r), f = b->z + b->d + r - z;
    a = a < c ? a : c;
    d = d < f ? d : f;
    return a < d ? a : d;
}

// a wall of his level in the way, with his own radius (obj+0x90)? On a block the rails round it
// (flag 0x200) stop him too, but not in a jump
static int gl_wall(const Enemy *e, int32_t x, int32_t z)
{
    int n;
    const RoomBox *b = game_room_boxes(&n);
    uint16_t mask = BOX_ENEMY | ((e->gl_flags & GLF_LEDGE) && !(e->gl_flags & GLF_AIR) ? 0x200 : 0);
    for (; n > 0; n--, b++)
        if (b->shape < 10 && box_near(b, x, z, e->gl_radius, 1u << e->gl_level, mask) &&
            gl_depth(b, x, z, e->gl_radius) > gl_depth(b, e->x, e->z, e->gl_radius))
            return 1;
    return 0;
}

static void gl_move(Enemy *e, int32_t vx, int32_t vz)
{
    e->blocked = 0;
    if (gl_wall(e, e->x + vx, e->z))
        e->blocked = 1;
    else
        e->x += vx;
    if (gl_wall(e, e->x, e->z + vz))
        e->blocked = 1;
    else
        e->z += vz;
}

static void gl_forward(Enemy *e, int32_t speed) // FUN_80014c68
{
    gl_move(e, (speed * cosLerp(e->dir)) >> 12, -((speed * sinLerp(e->dir)) >> 12));
}

static void gl_aim(Enemy *e, int dir, int32_t speed) // FUN_8010a144: the flight's speed along dir (DS units)
{
    e->gl_vx = (int16_t)((speed * cosLerp(dir & 32767)) >> 12);
    e->gl_vz = (int16_t)(-((speed * sinLerp(dir & 32767)) >> 12));
}

static void gl_drop(Enemy *e, int gravity)
{
    e->y += e->vspeed;
    e->vspeed = (int16_t)(e->vspeed + gravity - e->gl_grav);
    e->gl_grav += 2;
}

static int32_t gl_dist(const Enemy *e, int32_t x, int32_t z)
{
    float dx = (float)(x - e->x), dz = (float)(z - e->z);
    return (int32_t)sqrtf(dx * dx + dz * dz);
}

// the claw reaches Leon (FUN_800151d4): the point ahead along part 10 within r, and nothing
// has him yet (0x800c79c7)
static int gl_reach(Enemy *e, const EnemyTarget *p, int32_t ahead, int64_t r)
{
    if (p->dead || !p->can_grab)
        return 0;
    if (!e->pose_valid)
        update_pose(e);
    const int32_t at[3] = { ahead, 0, 0 };
    int32_t x, y, z;
    bone_point(e, GL_CLAW_PART, at, &x, &y, &z);
    int64_t dx = p->x - x, dz = p->z - z;
    return dx * dx + dz * dz < r * r;
}

// quarter: the swipe comes from the side (his angle - 0x400)
static void gl_blow(Enemy *e, const EnemyTarget *p, int damage, int deadly, int light, int quarter, int sound)
{
    int from = angle_to(e, p->x, p->z) - (quarter ? 8192 : 0);
    int behind = ((p->dir - from + 8192) & 32767) < 16384;
    e->gl_blood = 6;
    sound_at(e, sound);
    if (!deadly)
        game_player_damage_spare(damage);
    else if (game_player_damage(damage) == 2) {
        game_player_killed();
        return;
    }
    game_player_hurt(light ? 0 : 1 + behind);
}

// The first form's claw kills him (0x80108650): move 0 of the third set, on its own from where he
// stands. The one arm (part 18) takes his head along, the other opens his body
static void glast_torn_start(Enemy *e, const EnemyTarget *p)
{
    const EnemyType *t = &types[e->type];
    if (t->num_sets <= SET_PLAYER || t->set_start[SET_PLAYER] >= t->model.header->num_anims) {
        game_player_killed();
        return;
    }
    game_player_killer((int)(e - enemies), 0x134, 0); // the first form: no wait
    game_player_grabbed(1);
    grab.ax = p->x;
    grab.az = p->z;
    grab.dir = p->dir;
    e->prey = 1;
    e->gl_torn = !e->iv_hit;
    if (e->gl_torn)
        game_player_head_torn((int)(e - enemies), 18, 0, 600, 300);
    leon_blood(e->gl_torn ? 0 : 1, 64, 48);
    for (int k = 0; k < 3; k++)
        game_blood(k & 1, p->x, p->y - (e->gl_torn ? 2600 : 1400), p->z, (p->dir + k * 16384) & 32767, 30, p->y);
}

static void glast_torn_tick(Enemy *e, const EnemyTarget *p)
{
    if (!e->prey)
        return;
    int key = e->prey - 1;
    if (key < 60 && (key & 1)) {
        game_blood(rnd() & 1, p->x, p->y - (e->gl_torn ? 2200 : 1400), p->z, p->dir, 25, p->y);
        if (e->gl_torn) {
            static const int32_t at[3] = { 0, 600, 300 };
            int32_t x, y, z;
            bone_point(e, 18, at, &x, &y, &z);
            game_blood(rnd() & 1, x, y, z, 0, 15, p->y);
        }
    }
    victim_pose(e, 0, key, grab.dir);
    if (e->prey < 255)
        e->prey++;
}

static void gl_landed(Enemy *e, int32_t floor)
{
    e->y = floor;
    e->vspeed = 0;
    gl_mode(e, GL2_LAND);
}

// 0x801021a4: later cases override earlier ones, as in the original
static void gl_check(Enemy *e, const EnemyTarget *p, uint32_t d)
{
    int mode = GL2_WALK, hop = 0;
    int near = in_cone(e, p->x, p->z, 0x338), ahead = in_cone(e, p->x, p->z, 0x2c8);
    if (e->gl_flags & GLF_LEDGE) {
        e->gl_off++;
        if (gl_spots.count >= 3) {
            mode = GL2_ACROSS;
            e->gl_off = 0;
            if (e->gl_across)
                e->gl_across--;
        }
        if (!e->gl_across && ahead) {
            mode = GL2_LEAP;
            e->gl_off = 0;
            if (d > 8000 || !(rnd() & 3)) {
                mode = GL2_HOP;
                hop = 5;
            }
        }
        if (e->gl_off > 150) {
            mode = GL2_LEAP;
            if (d > 8000) {
                mode = GL2_HOP;
                hop = 5;
            }
            if (gl_spots.count) {
                mode = GL2_ACROSS;
                e->gl_off = 0;
                if (e->gl_across)
                    e->gl_across--;
            }
        }
    } else {
        if (!p->dead && p->can_grab) {
            if (near && d < 3300 && !e->cooldown) {
                mode = GL2_SWIPE;
                if (e->gl_swipes)
                    e->gl_swipes--;
            }
            if (!e->gl_throw_cd && in_cone(e, p->x, p->z, 0x100) && d < 3800 && (!e->gl_swipes || p->hp < 30)) {
                gl_mode(e, GL2_THROW);
                e->gl_swipes = (uint8_t)(3 + (rnd() & 3));
                return;
            }
        }
        if (!near)
            e->gl_off++;
        if ((gl_spots.count > 2 && !near && !e->gl_leap_cd) ||
            (gl_spots.count && !in_cone(e, p->x, p->z, 0x5f4) && e->gl_leap_cd < 45 && e->gl_off > 100)) {
            mode = GL2_CLIMB;
            e->gl_across = (uint8_t)(1 + (rnd() & 1));
        }
        if (ahead && d > 3000 && !e->gl_leap_cd && e->sees) {
            mode = p->aiming ? GL2_CROUCH : GL2_LEAP; // Leon aims (player state 5): he waits first
            e->gl_leaps++;
        }
        if (e->gl_leaps > 4 && gl_spots.count) {
            mode = GL2_CLIMB;
            e->gl_across = (uint8_t)(1 + (rnd() & 3));
        }
        if (e->gl_off > 200) {
            mode = e->sees ? GL2_LEAP : GL2_CHARGE;
            if ((rnd() & 3) && gl_spots.count) {
                mode = GL2_CLIMB;
                e->gl_across = (uint8_t)(1 + (rnd() & 1));
            }
        }
        if (d > 8000 && !e->gl_leap_cd && !e->sees)
            mode = GL2_CHARGE;
        if (near && d < 2500 && (p->dead || p->hp < 0))
            mode = GL2_STAND;
    }
    if (mode == GL2_HOP)
        gl_hop(e, hop);
    else if (mode != GL2_WALK)
        gl_mode(e, mode);
}

// Leon in his grip, then thrown (0x801082bc, killed 0x80108a30): moves 1 and 2 of the third set
static void gl_leon_tick(Enemy *e, const EnemyTarget *p)
{
    const EnemyType *t = &types[e->type];
    int anim = t->set_start[2] + (e->gl_held < 3 ? 1 : 2);
    if (!e->gl_held)
        return;
    if (anim >= t->model.header->num_anims) {
        game_player_thrown(e->gl_kills);
        e->gl_held = 0;
        return;
    }
    const ModelAnim *a = &t->model.anims[anim];
    int32_t x = p->x, z = p->z;
    int16_t dir = p->dir;
    int key = e->gl_held_key;
    if (e->gl_held == 1) {      // drawn to his place in the move
        int want = (grab.dir + 16384) & 32767, diff = ((want - dir + 16384) & 32767) - 16384;
        x += (grab.ax - x) / 2;
        z += (grab.az - z) / 2;
        dir = (int16_t)((dir + (diff > 2048 ? 2048 : diff < -2048 ? -2048 : diff)) & 32767);
        if (key + 1 >= 8) {
            e->gl_held = 2;
            dir = (int16_t)want;
            game_player_voice(1);
        }
    } else if (e->gl_held == 2) {
        grab_place(&t->model, anim, key, &x, &z);
        dir = (grab.dir + 16384) & 32767;
        if (e->gl_kills && key == 30) { // 0x80108bcc
            static const uint8_t parts[7] = { 0, 1, 2, 5, 8, 9, 12 };
            for (int k = 0; k < 7; k++)
                leon_blood(parts[k], 48, 0x202020);
        }
        if (key + 1 >= a->count) {
            e->gl_held = 3;
            e->gl_held_key = 0;
            grab.ax = x;
            grab.az = z;
            grab.dir = (int16_t)((dir + (e->gl_kills ? 100 : 300) * 8) & 32767);
            game_player_pose(&t->model, anim, key, x, z, dir);
            return;
        }
    } else {                    // thrown on his back, half as far again as the move goes
        int32_t fwd = frame_speed(&t->model, a, key) - (key ? frame_speed(&t->model, a, key - 1) : 0);
        fwd += fwd >> 1;
        dir = grab.dir;
        x = grab.ax - ((fwd * cosLerp(dir)) >> 12);
        z = grab.az + ((fwd * sinLerp(dir)) >> 12);
        if (game_blocked(grab.ax, grab.az, x, grab.az, p->y))
            x = grab.ax;
        if (game_blocked(x, grab.az, x, z, p->y))
            z = grab.az;
        grab.ax = x;
        grab.az = z;
        if (key < 10)
            game_blood(key & 1, x, p->y - 1500, z, (int16_t)(rnd() << 7), 20, p->y);
        if (key == 3)
            game_player_voice(2);
        if (key + 1 >= a->count || (e->gl_kills && key >= 35)) {
            game_player_pose(&t->model, anim, key, x, z, dir);
            game_player_thrown(e->gl_kills);
            e->gl_held = 0;
            return;
        }
    }
    e->gl_held_key++;
    game_player_pose(&t->model, anim, key, x, z, dir);
}

static void gl_throw_tick(Enemy *e, const EnemyTarget *p)
{
    const Model *m = &types[e->type].model;
    if (e->sub == 0) {
        int32_t ox, oz;
        set_anim(e, SET_GAIT, 0x1b, 0);
        e->dir = (int16_t)angle_to(e, p->x, p->z);
        turned_offset(m, e->anim, 0, e->dir, &ox, &oz);
        e->gl_x = (int16_t)(e->x - ox);
        e->gl_z = (int16_t)(e->z - oz);
        grab.ax = e->gl_x;
        grab.az = e->gl_z;
        grab.dir = e->dir;
        game_player_grabbed(1);
        e->gl_held = 1;
        e->gl_held_key = 0;
        e->gl_kills = game_player_damage(p->hp > 170 ? p->hp - 100 : 70) == 2;
        if (e->gl_kills)
            credit_kill(e, 0);
        e->sub = 1;
    }
    int done = anim_step(e, NULL);
    int32_t ox, oz;
    turned_offset(m, e->anim, e->key, e->dir, &ox, &oz);
    e->x = e->gl_x + ox;
    e->z = e->gl_z + oz;
    if (e->key >= 8) {
        const int32_t at[3] = { 0x86c - 2 * rnd(), 0x100 - 2 * rnd(), 0x100 - 2 * rnd() };
        int32_t x, y, z;
        bone_point(e, GL_CLAW_PART, at, &x, &y, &z);
        game_blood(e->key & 1, x, y, z, e->dir, 15, e->floor_y);
    }
    if (done) {
        gl_mode(e, GL2_WALK);
        e->gl_throw_cd = 150;
        e->cooldown = e->gl_leap_cd = e->gl_kills ? 250 : 150;
    }
}

// the leap's place by Leon (FUN_8010a574): 1500 short of him; from a block, when that is in a
// wall, one of the places round him (0x8010a94c)
static void gl_leap_at(Enemy *e, const EnemyTarget *p, int32_t *x, int32_t *z)
{
    static const int16_t round[9][2] = { { 0, 0 }, { 700, 700 }, { 700, -700 }, { -700, 700 }, { -700, 700 },
                                         { 1400, 1400 }, { 1400, -1400 }, { -1400, 1400 }, { -1400, -1400 } };
    int back = (angle_to(e, p->x, p->z) + 16384) & 32767;
    *x = p->x + ((1500 * cosLerp(back)) >> 12);
    *z = p->z - ((1500 * sinLerp(back)) >> 12);
    if (!(e->gl_flags & GLF_LEDGE))
        return;
    int n;
    const RoomBox *b = game_room_boxes(&n);
    for (int k = 0; k < 10; k++) {
        int hit = 0;
        for (int i = 0; i < n && !hit; i++)
            hit = b[i].shape < 10 && box_near(&b[i], *x, *z, 1400, 1, 0x500);
        if (!hit || k == 9)
            break;
        *x = p->x + round[k][0];
        *z = p->z + round[k][1];
    }
}

// in the air in modes 5 and 16: the end of the jump, then up (anim 13) and down (14)
static void gl_rise(Enemy *e, const EnemyTarget *p, int faster)
{
    if (e->sub == 3) {
        set_anim(e, SET_GAIT, 0x0d, 0);
        e->sub = 4;
    }
    gl_turn(e, p->x, p->z, 0x20);
    if (e->gl_flags & GLF_FALL)
        gl_turn(e, p->x, p->z, faster);
    gl_drop(e, 120);
    if (e->vspeed > 0 && !(e->gl_flags & GLF_FALL)) {
        e->gl_flags |= GLF_FALL;
        set_anim(e, SET_GAIT, 0x0e, 0);
    }
}

static void gl_leap_tick(Enemy *e, const EnemyTarget *p)
{
    int32_t fwd, floor;
    switch (e->sub) {
    case 0:
        set_anim(e, SET_GAIT, 6, 0);
        e->sub = 1;
        e->gl_grav = 0;
        e->gl_off = 0;
        e->gl_vx = e->gl_vz = 0;
        e->gl_flags &= ~GLF_HIT;
        if (rnd() & 1)
            e->gl_flags |= GLF_JUMP;
        // fall through
    case 1:
        gl_turn(e, p->x, p->z, 0x10);
        anim_step(e, &fwd);
        // (the original adds the move's way along the room's x here, whichever way he faces)
        e->gl_vx = (int16_t)fwd;
        e->gl_vz = 0;
        if (e->key == 0x13) {
            int32_t x, z;
            gl_leap_at(e, p, &x, &z);
            int32_t dist = gl_dist(e, x, z), speed = dist >> 4;
            if (speed < 400 && (rnd() & 1))
                speed = 400;
            if (speed > 600)
                speed = 600;
            if ((e->x < -20900 || e->x > -6200 || e->z < -24500 || e->z > -7700) && !(rnd() & 3)) {
                speed += 300;   // by the edge of the room now and then past him
                turn_toward(e, x, z, -0x40);
            }
            if (e->gl_flags & GLF_LEDGE)
                speed = dist / 21;
            e->vspeed = -900;
            gl_aim(e, angle_to(e, x, z), speed);
            e->gl_flags |= GLF_JUMP | GLF_AIR;
            gl_turn(e, x, z, 0x20);
            sound_at(e, 2);
            e->sub = 2;
        }
        if (e->key > 15 && e->y > -1500 && gl_reach(e, p, 1400, 1500))
            gl_blow(e, p, 15, 0, 1, 0, 7);
        break;
    case 2:
        gl_drop(e, 120);
        e->sub = 3;
        break;
    default:
        gl_rise(e, p, 0x80);
        floor = gl_floor(e, 0);
        if (e->y > floor)
            gl_landed(e, floor);
        if (!(e->gl_flags & GLF_CLUNG) && e->y < -3200 && !in_cone(e, p->x, p->z, 0x40)) {
            int n;
            const RoomBox *b = game_room_boxes(&n);
            for (; n > 0; n--, b++)
                if (b->shape < 10 && box_near(b, e->x, e->z, 1700, 1u << e->gl_level, 0x1100)) {
                    int side = box_side(b, e->x, e->z), along = side & 1 ? 0 : 0x400; // 0x80108e48
                    if (((along - e->dir / 8 + 0x400) & 4095) >= 0x800)
                        along |= 0x800;
                    gl_mode(e, GL2_WALL);
                    e->gl_flags |= GLF_CLUNG;
                    e->gl_side = (uint8_t)side;
                    e->gl_along = (int16_t)along;
                    break;
                }
        }
        if ((e->gl_flags & GLF_FALL) && e->y > -2000 && gl_reach(e, p, 1000, 2000)) {
            e->gl_flags |= GLF_HIT;
            gl_blow(e, p, 30, 1, 0, 0, 7);
        }
        if (!gl_floor(e, 1400) || e->y > GL_LEDGE_Y)
            e->gl_level = 0;
        break;
    }
    gl_move(e, e->gl_vx, e->gl_vz);
}

static void gl_wall_tick(Enemy *e, const EnemyTarget *p) // runs along the wall and off it
{
    static const int16_t mirrored[4] = { 3072, 0, 1024, 2048 }; // 0x8010ab6c
    if (e->sub == 2) {
        gl_turn(e, p->x, p->z, 0x20);
        gl_drop(e, 120);
        int32_t floor = gl_floor(e, 0);
        if (e->y > -1500 && gl_reach(e, p, 1000, 2000)) {
            e->gl_flags |= GLF_HIT;
            gl_blow(e, p, 30, 1, 0, 0, 6);
        }
        if (e->y > floor)
            gl_landed(e, floor);
        gl_move(e, e->gl_vx, e->gl_vz);
        return;
    }
    if (e->sub == 0) {
        e->gl_b = e->gl_along == mirrored[e->gl_side & 3];
        set_anim(e, SET_GAIT, e->gl_b ? 0x10 : 7, 0);
        e->gl_vx = 400;
        e->gl_vz = 0;
        e->gl_level = 0;
        e->sub = 1;
    }
    if (e->key < 15) {
        turn_to_dir(e, (int16_t)(e->gl_along * 8), 0x80);
        gl_forward(e, e->gl_vx);
        e->gl_vx = e->gl_vx > 40 ? e->gl_vx - 40 : 0;
    }
    if (e->key >= 14 && e->key < 22)
        e->y += 20 + (rnd() & 127);
    if (e->key > 21) {
        int turn = turn_delta(e, p->x, p->z, 0x80);
        if (e->gl_b ? turn > 0 : turn < 0)
            e->dir = (int16_t)((e->dir + turn) & 32767);
        e->gl_vx += 100;
    }
    if (anim_step(e, NULL)) {
        set_anim(e, SET_GAIT, 0x0e, 0);
        e->vspeed = 100;
        e->gl_flags &= ~GLF_FALL;
        e->sub = 2;
    }
}

static void gl_hop_tick(Enemy *e, const EnemyTarget *p, int32_t gx, int32_t gz)
{
    int32_t floor;
    switch (e->sub) {
    case 0:
        set_anim(e, SET_GAIT, 0x13, 0);
        e->gl_grav = 0;
        e->gl_flags |= GLF_JUMP;
        e->sub = 1;
        // fall through
    case 1: {
        anim_step(e, NULL);
        if (e->key != 0x12)
            return;
        sound_at(e, 2);
        int dir = angle_to(e, p->x, p->z), speed = 550, bit = rnd() >> (rnd() & 3) & 1;
        e->vspeed = -400;
        switch (e->gl_hop) {
        case 1: dir += (0x200 - bit * 0x400) * 8; break;
        case 2: dir += (0x400 - bit * 0x800) * 8; break;
        case 3: dir += (0xa00 - bit * 0x400) * 8; break;
        case 4: dir += 0x800 * 8; break;
        case 5: { // from a block to the floor, a way off from Leon
            int k = ((gl_spots.near + rnd() % 3 + 3) & 7) | (gl_spots.near & 8);
            speed = gl_dist(e, gl_floor_at[k][0], gl_floor_at[k][1]) / 5;
            dir = angle_to(e, gl_floor_at[k][0], gl_floor_at[k][1]);
            e->vspeed = -600;
            break;
        }
        }
        gl_aim(e, dir, speed);
        e->gl_dx = (int16_t)(-e->gl_vx / 5);
        e->gl_dz = (int16_t)(-e->gl_vz / 5);
        gl_turn(e, gx, gz, 0x80);
        e->gl_flags |= GLF_AIR;
        e->sub = 2;
        return;
    }
    case 2:
        if (anim_step(e, NULL)) {
            e->key = anim_model(e)->anims[e->anim].count - 1;
            e->sub = 3;
        }
        // fall through
    case 3:
        gl_turn(e, p->x, p->z, 0x100);
        gl_drop(e, 140);
        floor = gl_floor(e, 0);
        if (e->y > floor) {
            e->y = floor;
            e->vspeed = 0;
            set_anim(e, SET_GAIT, 0x14, 6);
            e->gl_flags &= ~(GLF_JUMP | GLF_AIR);
            sound_at(e, floor ? 4 : 3);
            e->sub = 4;
        }
        if (!gl_floor(e, 1400) || e->y > GL_LEDGE_Y) {
            e->gl_level = 0;
            e->gl_flags &= ~GLF_LEDGE;
        }
        break;
    default:
        e->gl_vx += e->gl_dx;
        if ((e->gl_vx < 0) == (e->gl_dx < 0))
            e->gl_vx = 0;
        e->gl_vz += e->gl_dz;
        if ((e->gl_vz < 0) == (e->gl_dz < 0))
            e->gl_vz = 0;
        if (anim_step(e, NULL)) {
            gl_mode(e, e->gl_hop == 5 ? GL2_CHARGE : GL2_WALK);
            e->gl_hop_cd = 60;
            e->cooldown = 0;
        }
        break;
    }
    gl_move(e, e->gl_vx, e->gl_vz);
}

static void gl_climb_tick(Enemy *e, const EnemyTarget *p) // onto a block, or from one to the other
{
    if (e->sub == 0) {
        if (!gl_spots.count) {  // (chosen in this tick's check, so there is one)
            gl_mode(e, GL2_WALK);
            return;
        }
        e->gl_spot = gl_spots.list[rnd() % gl_spots.count];
    }
    int32_t x = gl_ledge[e->gl_spot][0], z = gl_ledge[e->gl_spot][1], floor;
    switch (e->sub) {
    case 0:
        set_anim(e, SET_GAIT, 6, 0);
        e->gl_grav = 0;
        e->gl_b = 0;
        e->gl_leaps = 0;
        e->gl_off = 0;
        e->gl_flags &= ~GLF_HIT;
        e->sub = 1;
        // fall through
    case 1:
        gl_turn(e, x, z, 0x10);
        anim_step(e, NULL);
        if (e->key == 0x13) {
            int across = e->gl_mode == GL2_ACROSS;
            e->vspeed = across ? -800 : -1100;
            e->gl_b = across ? 16 : 18; // frames to the place
            e->gl_flags |= GLF_JUMP | GLF_AIR;
            gl_turn(e, x, z, 0x20);
            sound_at(e, 2);
            e->sub = 2;
        }
        break;
    case 2:
        gl_turn(e, x, z, 0x40);
        gl_drop(e, 120);
        e->sub = 3;
        break;
    default:
        gl_rise(e, p, 0x20);
        floor = gl_floor(e, 0);
        if (e->y < -3800)
            e->gl_level = 2;
        if (e->y > floor)
            gl_landed(e, floor);
        else if (e->y > GL_LEDGE_Y)
            e->gl_level = 0;
        break;
    }
    if (e->gl_b) {
        int32_t step = gl_dist(e, x, z) / e->gl_b--;
        gl_aim(e, angle_to(e, x, z), step);
        e->x += e->gl_vx;
        e->z += e->gl_vz;
    }
}

static void gl_charge_tick(Enemy *e, const EnemyTarget *p, uint32_t d, int32_t gx, int32_t gz)
{
    int32_t fwd;
    if (e->sub == 0) {
        set_anim(e, SET_GAIT, 0, 0);
        e->gl_a = 0;            // 0x80 the end is near (after so many moves more), 0x40 a hit slows him
        e->timer = 0;           // frames at a wall
        e->gl_b = 0;            // ... turning from it
        e->gl_flags &= ~GLF_HIT;
        gl_turn(e, gx, gz, 0x40);
        if (rnd() & 1)
            sound_at(e, 10);
        e->sub = 1;
    }
    if (!(e->gl_flags & GLF_HIT)) {
        if (e->gl_b) {
            e->gl_b--;
            turn_toward(e, e->gl_x, e->gl_z, -0x20);
        } else {
            gl_turn(e, gx, gz, 0x40);
        }
    }
    int done = anim_step(e, &fwd);
    int32_t third = fwd / 3;
    if (!in_cone(e, gx, gz, 0x200) || (e->gl_a & 0x40))
        fwd -= third;
    if (!in_cone(e, gx, gz, 0x400) || (e->gl_a & 0x40))
        fwd -= third;
    if (done && (e->gl_a & 0x80)) {
        if (!(e->gl_a & 15)) {
            if (rnd() & 1)
                gl_hop(e, 4);
            else
                gl_mode(e, GL2_WALK);
            e->gl_leap_cd = 90;
            if (e->gl_a & 0x40)
                e->cooldown = p->hp < 30 ? 0 : 30;
        }
        e->gl_a--;
    }
    fwd += 10;
    if (!e->blocked) {
        e->timer = 0;
    } else if (++e->timer > 90) {
        int n;
        const RoomBox *b = game_room_boxes(&n);
        for (; n > 0; n--, b++)
            if (b->shape < 10 && box_near(b, e->x, e->z, 1700, 1, 0x500)) {
                e->gl_b = 4;
                e->gl_x = (int16_t)(b->x + b->w / 2);
                e->gl_z = (int16_t)(b->z + b->d / 2);
                break;
            }
    }
    if (fwd > 200 && !(e->gl_a & 0x40) && gl_reach(e, p, 1400, 1500)) {
        e->gl_flags |= GLF_HIT;
        gl_blow(e, p, 20, 0, 0, 0, 7);
        turn_toward(e, p->x, p->z, -0x80);
    }
    if (d < 4500 && !(e->gl_a & 0x80))
        e->gl_a = 0x81;
    gl_forward(e, fwd);
    if (e->gl_blood)
        turn_toward(e, p->x, p->z, -0x10);
}

static void glast_second(Enemy *e, const EnemyTarget *p, uint32_t d)
{
    int32_t fwd, gx = e->has_goal ? e->goal_x : p->x, gz = e->has_goal ? e->goal_z : p->z;
    int done;
    if (e->gl_leap_cd)
        e->gl_leap_cd--;
    if (e->gl_hop_cd)
        e->gl_hop_cd--;
    if (e->gl_throw_cd)
        e->gl_throw_cd--;
    if (e->gl_radius < 1400)    // 500 when he lands on a block, then growing back
        e->gl_radius += 10;
    if (e->hp < 0 && !(e->gl_flags & GLF_AIR) && !e->gl_held) {
        e->airborne = 0;
        e->floor_y = e->y;
        dog_enter(e, ST_DYING);
        return;
    }
    gl_look(e, p);
    if (e->gl_mode == GL2_WALK)
        gl_check(e, p, d);
    switch (e->gl_mode) {
    case GL2_WALK:
        if (e->sub == 0) {
            set_anim(e, SET_GAIT, 5, 0);
            sound_at(e, 0);
            e->sub = 1;
        }
        done = anim_step(e, &fwd);
        if (fwd > 20)
            gl_turn(e, gx, gz, 4);
        if (fwd > 30)
            gl_turn(e, gx, gz, 8);
        if (e->gl_flags & GLF_LEDGE)
            gl_turn(e, gx, gz, 16);
        else if (d < 3500 && ++e->gl_close > 150 && e->gl_swipes > 1) { // too long at him: away
            gl_hop(e, 4);
            e->gl_close = 0;
        }
        if (done)
            sound_at(e, 0x0b);
        gl_forward(e, fwd);
        break;
    case GL2_CHARGE: gl_charge_tick(e, p, d, gx, gz); break;
    case GL2_LEAP: gl_leap_tick(e, p); break;
    case GL2_LAND:
        if (e->sub == 0) {
            set_anim(e, SET_GAIT, 0x0f, 2);
            e->gl_flags &= ~(GLF_JUMP | GLF_CLUNG | GLF_FALL | GLF_LEDGE | GLF_AIR);
            if (e->y == GL_LEDGE_Y) {
                e->gl_flags |= GLF_LEDGE;
                e->gl_level = 2;
                e->gl_radius = 500;
                sound_at(e, 4);
            } else {
                e->gl_level = 0;
                sound_at(e, 3);
            }
            e->sub = 1;
        }
        if (anim_step(e, NULL)) {
            e->gl_leap_cd = 90;
            gl_mode(e, (e->gl_flags & GLF_HIT) && !(rnd() & 3) ? GL2_STAND : GL2_WALK);
        }
        break;
    case GL2_WALL: gl_wall_tick(e, p); break;
    case GL2_STAND:
        if (e->sub == 0) {
            set_anim(e, SET_GAIT, 0x12, 0);
            e->sub = 1;
        }
        done = anim_step(e, &fwd);
        if (done)
            gl_mode(e, p->dead || p->hp < 0 ? GL2_STAND : GL2_WALK);
        gl_forward(e, fwd);
        break;
    case GL2_HOP: gl_hop_tick(e, p, gx, gz); break;
    case GL2_CROUCH: // Leon aims at him: he ducks for 30 frames, then leaps from there
        if (e->sub == 0) {
            set_anim(e, SET_GAIT, 0x15, 0);
            e->gl_flags &= ~GLF_HIT;
            e->sub = 1;
        }
        if (e->sub == 3) {
            set_anim(e, SET_GAIT, 6, 8);
            e->gl_grav = 0;
            gl_turn(e, p->x, p->z, 0x10);
            e->gl_flags |= GLF_AIR;
            sound_at(e, 2);
            gl_mode(e, GL2_LEAP);
            e->sub = 1;
            break;
        }
        done = anim_step(e, &fwd);
        gl_forward(e, fwd);
        if (e->sub == 1) {
            if (done) {
                set_anim(e, SET_GAIT, 0x16, 0);
                e->timer = 30;
                e->sub = 2;
            }
        } else if (e->timer-- == 0) {
            e->sub = 3;
            if (!in_cone(e, p->x, p->z, 0x400))
                gl_hop(e, 4);
        }
        break;
    case GL2_SWIPE:
        if (e->sub == 0) {
            set_anim(e, SET_GAIT, 0x1a, 0);
            e->gl_b = 0;
            e->sub = 1;
        }
        done = anim_step(e, &fwd);
        if (e->key >= 16 && e->key <= 30) { // frame flag 0x10000
            gl_turn(e, p->x, p->z, 0x10);
            if (gl_reach(e, p, 1400, 1500))
                gl_blow(e, p, 20, 1, 0, 1, 6);
        }
        if (done) {             // (the original never sets the hit bit here, it is an earlier leap's)
            gl_mode(e, GL2_WALK);
            e->cooldown = 15;
            if (e->gl_flags & GLF_HIT) {
                e->cooldown = (uint8_t)(15 + (rnd() & 15));
                e->gl_leap_cd = 90;
                if ((rnd() & 1) && d < 3600 && e->gl_swipes > 1)
                    gl_hop(e, 3 + (rnd() & 1));
            }
        }
        gl_forward(e, fwd);
        break;
    case GL2_THROW: gl_throw_tick(e, p); break;
    default: gl_climb_tick(e, p); break;
    }
    if (e->gl_blood) {          // blood at the claw and at Leon for six frames
        const int32_t at[3] = { 1900, 0x100 - 2 * rnd(), 0x100 - 2 * rnd() };
        int32_t x, y, z;
        e->gl_blood--;
        bone_point(e, GL_CLAW_PART, at, &x, &y, &z);
        game_blood(e->gl_blood & 1, x, y, z, e->dir, 20, e->floor_y);
        game_blood(e->gl_blood & 1, p->x, p->y - 1500, p->z, (int16_t)(rnd() << 7), 15, p->y);
    }
    e->floor_y = gl_floor(e, 0);
    e->airborne = (e->gl_flags & GLF_AIR) || e->y < -1800; // out of everybody's way
}

// ---- how he looks (docs/enemy-others.md 14). The first form is the second shape of every part;
// the chest, part 10, has four more, which move by moods (obj+0x228, table 0x8010aba8)
#define GL_CHEST 10
enum { GLC_BREATHES = 0, GLC_GAPES = 3, GLC_OPENS, GLC_SHUTS, GLC_CHEWS };
#define GLB_CHANGED 1           // bk.step: the second form's shape (obj+0x10e bit 0)

static void gl_chest_mood(int mood)
{
    bk.look_mode = (uint8_t)mood;
    bk.look = 0;
}

// The jaws: shape bk.a (3 or 4) against the other. bk.w[0] = how far (obj+0x22c), w[1] = the speed (0x22a)
static void gl_chest(Enemy *e)
{
    static const int16_t far[32] = { // 0x8010abcc
        812, 1900, 63, 900, 1500, 963, 100, 697, 1320, 1597, 32, 530, 1435, 349, 130, 59,
        456, 1912, 756, 692, 1287, 1592, 896, 1400, 30, 478, 597, 960, 687, 1364, 974, 43,
    };
    int one = bk.a, other = 7 - bk.a, w = shape_get(e, GL_CHEST, one), v = shape_get(e, GL_CHEST, other);
    if (bk.look_mode != GLC_BREATHES)
        shape_set(e, GL_CHEST, 2, shape_get(e, GL_CHEST, 2) / 2);
    switch (bk.look_mode) {
    case GLC_BREATHES: // 0x801091c8
        if (bk.look == 0) {
            bk.look = 1;
            bk.breath = 0;
        }
        if (bk.look == 1) {
            shape_set(e, GL_CHEST, 2, shape_get(e, GL_CHEST, 2) / 2);
            shape_set(e, GL_CHEST, 3, shape_get(e, GL_CHEST, 3) / 2);
        }
        shape_set(e, GL_CHEST, bk.look == 1 ? 4 : bk.look, bk_breaths[bk.breath] * 16); // 2: shape 2, 3: shape 3
        if (bk.breath == 63)
            bk.look = bk.look == 3 ? 1 : bk.look + 1;
        bk.breath = (bk.breath + 1) & 63;
        return;
    case GLC_GAPES: // 0x801098a8
        if (bk.look == 0) {
            bk.look = 1;
            bk.w[1] = 8;
        }
        if (bk.look == 1) {
            w = w - bk.w[1] < -824 ? -824 : w - bk.w[1];
            v = v - bk.w[1] < 0 ? 0 : v - bk.w[1];
            if (bk.w[1] < 4096)
                bk.w[1] *= 2;
            if (w == -824 && !v) {
                bk.look = 2;
                bk.w[1] = 0;
            }
        } else {
            w += bk.w[1]++;
            if (w > 0) {
                w = 0;
                gl_chest_mood(GLC_BREATHES);
            }
        }
        break;
    case GLC_OPENS: // 0x80109a80
        if (bk.look == 0) {
            bk.look = 1;
            bk.w[1] = 0;
            bk.w[0] = far[rnd() & 31] + 2048;
            one = bk.a = 3 + (rnd() >> (rnd() & 3) & 1);
            other = 7 - one;
            w = shape_get(e, GL_CHEST, one);
            v = shape_get(e, GL_CHEST, other);
        }
        w += bk.w[1];
        bk.w[1] += 8;
        v += bk.w[1] / 3;
        if (v > 4096 - bk.w[0])
            v = 4096 - bk.w[0];
        if (w > bk.w[0]) {
            w = bk.w[0];
            gl_chest_mood(GLC_CHEWS);
        }
        break;
    case GLC_SHUTS: // 0x80109c24
        if (bk.look == 0) {
            bk.look = 1;
            bk.w[1] = 0;
        }
        w = w < bk.w[1] ? 0 : w - bk.w[1];
        v = v < bk.w[1] ? 0 : v - bk.w[1];
        bk.w[1] += 2;
        if (!w && !v)
            gl_chest_mood(GLC_BREATHES);
        break;
    case GLC_CHEWS: { // 0x80109d68: from one to the other and back
        if (bk.look == 0) {
            bk.look = 1;
            bk.b = 0;           // slowing down (obj+0x22f)
            bk.w[1] = 0;
            bk.w[0] = rnd() / 2 + 128;
        }
        int to = bk.look == 1 ? 1 : -1, brake = to > 0 ? 8 : 4;
        w -= to * bk.w[1];
        v += to * bk.w[1];
        if (bk.b) {
            bk.w[1] -= brake;
            if (bk.w[1] < 0) {
                bk.w[0] = to > 0 ? v - rnd() / 2 - 312 : v + rnd() / 2 + 376;
                bk.look = to > 0 ? 2 : 1;
                bk.w[1] = 0;
                bk.b = 0;
            }
        } else {
            bk.w[1] += brake / 2;
            if (bk.w[1] > 256)
                bk.w[1] = 256;
            if (to > 0 ? v > bk.w[0] : v < bk.w[0])
                bk.b = 1;
        }
        break;
    }
    }
    shape_set(e, GL_CHEST, one, w);
    shape_set(e, GL_CHEST, other, v);
}

static void gl_changed(void)
{
    if (bk.step & GLB_CHANGED)
        return;
    bk.step |= GLB_CHANGED;
    bk.hidden |= 1u << 26;
    bk.a = 3;
    gl_chest_mood(GLC_OPENS);
}

static void gl_bleed(Enemy *e, int part, int size) // blood or its drops from a part, any way
{
    bk_effect(e, 0, rnd() & 1, size + rnd() * 4, rnd() * 16, part, 0, 0, 0);
}

// Step 3 of the change (0x80100ce8): the chest swells and shrinks, in the last second the part under it too
static void gl_quiver(Enemy *e)
{
    int t = e->timer, sign = t & 1 ? -1 : 1, w = bk.shake + bk_breaths[bk.breath] * 3;
    if (!e->pose_valid)
        update_pose(e);
    if (t < 80) {
        w += (rnd() & 63) * sign;
        if (!(t & 1)) {
            gl_bleed(e, 11, 2096);
            gl_bleed(e, 15, 2096);
        }
    }
    if (t < 30) {
        if (!(t & 1)) {
            gl_bleed(e, 11, 4096);
            gl_bleed(e, 15, 4096);
        }
        w += (rnd() & 63) * sign;
        bk.breath = (bk.breath + 1) & 63;
        shape_set(e, 26, 1, bk.shake + bk_breaths[bk.breath] * 3);
        bk.shake -= 48;
    }
    shape_set(e, GL_CHEST, 1, w);
    bk.breath = (bk.breath + 1) & 63;
}

// Step 5 (0x80100f98): all parts go over to the second form, the shadow with them
static void gl_burst(Enemy *e)
{
    Shadow *s = &shadows[e - enemies];
    if (!e->pose_valid)
        update_pose(e);
    s->w = s->w + 100 > 2300 ? 2300 : s->w + 100;
    s->h = s->h < 1310 ? 1300 : s->h - 10;
    for (int part = 0; part < 26; part++)
        if (part != GL_CHEST && shape_get(e, part, 1))
            shape_down(e, part, 1, 64);
    int sign = bk.b ? -1 : 1;
    if (e->key && !(bk.step & GLB_CHANGED)) {
        int w = shape_get(e, GL_CHEST, 1) - bk.shake + rnd() * sign;
        if (w < 0) {
            w = 0;
            gl_changed();
        }
        shape_set(e, GL_CHEST, 1, w);
        shape_down(e, 26, 1, bk.shake);
        w = (rnd() & 63) * sign;
        shape_set(e, GL_CHEST, 1, shape_get(e, GL_CHEST, 1) + w);
        shape_set(e, 26, 1, shape_get(e, 26, 1) + w);
    }
    bk.shake += 2;
    bk.b = !bk.b;
    if (e->key == 120)
        gl_chest_mood(GLC_GAPES);
    if (e->key == 140)
        gl_chest_mood(GLC_OPENS);
    if ((e->key & 1) && e->key < 45) {
        gl_bleed(e, 11, 4096);
        gl_bleed(e, 15, 3096);
        gl_bleed(e, 16, 4096);
    }
}

// His death (0x801072e8): blood, the chest swells (shape 5), then the limbs shrink away under it
// and the shadow turns to blood
static void gl_melt(Enemy *e)
{
    static const uint8_t limbs[8] = { 0, 9, 5, 6, 7, 1, 2, 3 };
    static const int16_t heave[8] = { 31, 40, 22, -20, -30, 10, 22, 0 };
    if (!types[e->type].shapes)
        return;
    if (!e->pose_valid)
        update_pose(e);
    int w = shape_get(e, GL_CHEST, 5);
    if (e->sub == 1) {
        int key = e->key;
        if ((key >= 11 && key <= 89) || (key > 90 && !(key & 3)))
            for (int k = 0; k < 2; k++)
                bk_effect(e, 0, rnd() & 1, (key > 90 ? 4096 + rnd() * 8 : 5096 + rnd() * 4) - k * 2000, rnd() * 16, GL_CHEST,
                          925 - rnd() * 2, 125 - rnd() * 2, 125 - rnd() * 2);
        if (key == 50)
            bk_tint(GL_CHEST, 48, 0x202020);
        if (key > 60) {
            w += 4;
            bk.height = (int16_t)((bk.height ? bk.height : 4096) - 4 < 2048 ? 2048 : (bk.height ? bk.height : 4096) - 4);
        }
        shape_set(e, GL_CHEST, 5, w > 2048 ? 2048 : w);
        shape_place_all(e, GL_CHEST); // it draws all the others in (FUN_800485d0)
        return;
    }
    Shadow *s = &shadows[e - enemies]; // to the colour of blood (0x80107cec)
    s->rgb[0] = s->rgb[0] > 0x10 ? s->rgb[0] - 1 : 0x10;
    s->rgb[1] = s->rgb[2] = s->rgb[1] < 0xBF ? s->rgb[1] + 1 : 0xBF;
    int size = bk.scaled & 1 ? bk.scale[0][0] : 4096;
    if (size > 128)
        size -= 8;
    for (int k = 0; k < 8; k++) {
        bk.scaled |= 1u << limbs[k];
        for (int c = 0; c < 3; c++)
            bk.scale[limbs[k]][c] = (int16_t)size;
    }
    if (!(bk.shake++ & 7))
        for (int k = 0; k < 2; k++)
            bk_effect(e, 0, rnd() & 1, 4096 + rnd() * 8, rnd() * 16, GL_CHEST, (k ? 325 : 925) - rnd() * 2, 125 - rnd() * 2,
                      125 - rnd() * 2);
    w += 2;
    if (bk.twitch) {            // obj+0x16b: rests before it heaves again, by obj+0x16a
        bk.twitch--;
    } else {
        w += heave[bk.look_wait] * 2;
        if (++bk.look_wait > 7) {
            bk.look_wait = 0;
            bk.twitch = (uint8_t)((rnd() & 31) + 10);
        }
    }
    if (bk.height < 4096)       // the pose rises again
        bk.height += 16;
    shape_set(e, GL_CHEST, 5, w);
    shape_place_all(e, GL_CHEST);
}

static void gl_looks(Enemy *e) // the end of every frame (0x801002d0)
{
    if (!types[e->type].shapes || e->state == ST_DEAD)
        return;
    if (!e->pose_valid)
        update_pose(e);
    if (e->aggr) { // the higher he is, the smaller his shadow
        Shadow *s = &shadows[e - enemies];
        int32_t y = e->y < -9000 ? -9000 : e->y;
        s->w = (uint16_t)(y * 23 / 100 + 2300);
        s->h = (uint16_t)(y * 13 / 100 + 1300);
    }
    bk_spray(e, 9);
    if (bk.step & GLB_CHANGED)
        gl_chest(e);
    if (!(e->key & 31))
        for (int k = 0; k < 2; k++) {
            bk.eye[k].to_v = (int8_t)(15 - rnd() % 30);
            bk.eye[k].to_u = (int8_t)(15 - rnd() % 30);
        }
    eye_step(&bk.eye[0], -17, 18, -12, 15);
    eye_step(&bk.eye[1], -17, 18, -12, 15);
}

static void glast_tick(Enemy *e, int i, const EnemyTarget *p, uint32_t d)
{
    int32_t fwd;
    if (e->cooldown)
        e->cooldown--;
    if ((e->gl_flags & GLF_WINDOW) && e->gl_window-- == 0) { // a point less every 16 frames
        if (e->gl_points)
            e->gl_points--;
        e->gl_window = 15;
        if (!e->gl_points)
            e->gl_flags &= ~GLF_WINDOW;
    }
    gl_leon_tick(e, p);
    glast_torn_tick(e, p);
    switch (e->state) {
    case GL_WAIT:
        anim_step(e, NULL);
        if (e->trigger & 1) {
            e->vspeed = 0;
            init_shadow(e);
            dog_enter(e, GL_DROP);
        }
        break;
    case GL_DROP: // falls (speed + 30 a tick), lands: anims 0x19 and 9
        if (e->sub == 0) {
            e->vspeed += 0x1e;
            e->y += e->vspeed;
            if (e->y >= e->floor_y) {
                e->y = e->floor_y;
                set_anim(e, SET_GAIT, 0x19, 0);
                sound_at(e, 0);
                e->sub = 1;
            }
        } else if (anim_step(e, NULL)) {
            if (e->sub == 1) {
                set_anim(e, SET_GAIT, 9, 0);
                e->sub = 2;
            } else {
                e->cooldown = 30;   // obj+0x21e
                glast_walk(e);
            }
        }
        break;
    case GL_WALK: {
        int delta = turn_delta(e, p->x, p->z, in_cone(e, p->x, p->z, 0x338) ? 0x10 : 0x20);
        e->dir = (e->dir + delta) & 32767;
        anim_step(e, &fwd);
        if (fwd > 0)
            move_dir(e, i, e->dir, fwd);
        // check 0x8010157c
        if (!e->aggr && e->hp < 700) {
            dog_enter(e, GL_CHANGE);
            break;
        }
        if (p->dead || !p->can_grab)
            break;
        if (!e->cooldown && d < 4000 && in_cone(e, p->x, p->z, 0x200))
            dog_enter(e, GL_CLAW);
        else if (d < 2000 && in_cone(e, p->x, p->z, 0x400))
            dog_enter(e, GL_PATH);
        break;
    }
    case GL_PATH: { // anim 2 (0x1f0002) for 40 ticks (obj+0x158), turning 32 a tick to the next
                    // point of the zone path at Leon (obj+0x1c4 / 0x1c6, FUN_80046fb0 - Leon
                    // himself outside the zones), 64 when off by more than 824; at half speed
                    // for its first 11 ticks (obj+0x14e, the blend counter from 0x1f, >= 21).
                    // Its check (0x80103df4): below 700 the change;
                    // 2501-3999 away, within +-0x200 and no cooldown the claw
        if (e->sub == 0) {
            set_anim(e, SET_GAIT, 2, 0);
            e->timer = 40;
            e->sub = 1;
        }
        int32_t gx = e->has_goal ? e->goal_x : p->x, gz = e->has_goal ? e->goal_z : p->z;
        e->dir = (e->dir + turn_delta(e, gx, gz, 32)) & 32767;
        if (!in_cone(e, gx, gz, 824))
            e->dir = (e->dir + turn_delta(e, gx, gz, 32)) & 32767;
        anim_step(e, &fwd);
        if (e->timer >= 30) // obj+0x14e, the blend from the last pose (31 down), still >= 21
            fwd /= 2;
        if (fwd > 0)
            move_dir(e, i, e->dir, fwd);
        if (!e->aggr && e->hp < 700) {
            dog_enter(e, GL_CHANGE);
            break;
        }
        if (!p->dead && p->can_grab && !e->cooldown && d > 2500 && d < 4000 && in_cone(e, p->x, p->z, 0x200)) {
            dog_enter(e, GL_CLAW);
            break;
        }
        if (--e->timer < 0)
            glast_walk(e);
        break;
    }
    case GL_CLAW: { // 0x80101874: anim 3 or 4 (always 4 within 2500). On the hit keys (frame flag
                    // 0x10000) he turns 128 a tick; the claw - part 18 / 14 - hits within 1700, or
                    // 1500 of the point 600 along it. The other arm follows once (0x8010ab68: at key
                    // 30 / 19, from key 7 / 20) while Leon is within 4000 and +-0x200, and may hit
                    // him again. After a hit anim 9 first (steps 2 / 3)
        static const uint8_t hit_keys[2][2] = { { 26, 30 }, { 14, 17 } }, other[2][2] = { { 30, 7 }, { 19, 20 } };
        if (e->sub == 0) {
            e->iv_hit = d < 2500 ? 1 : rnd() & 1;
            set_anim(e, SET_GAIT, 3 + e->iv_hit, 0);
            e->dir = (e->dir + turn_delta(e, p->x, p->z, 0x20)) & 32767;
            e->sub = 1;
            e->sub2 = 0;        // 1 = the other arm's turn, 2 = this arm has hit
            sound_at(e, 0);
        }
        if (e->sub == 4)        // Leon is dead: he stands there
            break;
        int done = anim_step(e, &fwd);
        if (e->sub == 3) {
            if (done && p->dead) {
                e->sub = 4;
            } else if (done || (e->key >= 26 && (!in_cone(e, p->x, p->z, 824) || d > 5000))) {
                e->cooldown = done ? 10 : 5;
                glast_walk(e);
            }
            break;
        }
        if (fwd > 0)
            move_dir(e, i, e->dir, fwd);
        if (!(e->sub2 & 1) && !p->dead && e->key == other[e->iv_hit][0] && d < 4000 && in_cone(e, p->x, p->z, 0x200)) {
            int key = other[e->iv_hit][1];
            e->iv_hit ^= 1;
            e->sub2 = 1;
            set_anim(e, SET_GAIT, 3 + e->iv_hit, key);
            e->dir = (e->dir + turn_delta(e, p->x, p->z, 0x20)) & 32767;
        }
        if (e->key >= hit_keys[e->iv_hit][0] && e->key <= hit_keys[e->iv_hit][1]) {
            e->dir = (e->dir + turn_delta(e, p->x, p->z, 128)) & 32767;
            if (!(e->sub2 & 2) && !p->dead && (p->can_grab || ((e->sub2 & 1) && p->hurt)) && glast_claw_near(e, p)) {
                e->sub = 2;     // obj+0x21a bit 1: he has hit
                bk_tint(e->iv_hit ? 14 : 19, 64, 48); // 0x80105780: the claw stays bloody
                e->sub2 |= 2;
                sound_at(e, 3);
                game_blood(0, p->x, p->y - 1400, p->z, e->dir, 30, p->y);
                // the side he is struck from picks the move, mirrored for the other arm
                int side = ((p->dir - e->dir - turn_delta(e, p->x, p->z, 2048) + 16384) & 32767) < 16384;
                if (game_player_damage(15) == 2)
                    glast_torn_start(e, p);
                else
                    game_player_hurt(1 + (side ^ e->iv_hit));
            }
        }
        if (done && (e->sub == 2 || p->dead)) {
            set_anim(e, SET_GAIT, 9, 0);
            e->sub = 3;
        } else if (done) {
            e->cooldown = 10;
            glast_walk(e);
        }
        break;
    }
    case GL_CHANGE: // anims 0x0b, 0x0c, then 0x0a; reports bit 2 and 8, waits for 0x10
        if (e->sub == 0) {
            set_anim(e, SET_GAIT, 0x0b, 0);
            e->hp = easy() ? 500 : 700;
            e->trigger |= 2;
            sound_at(e, 0x0b);
            e->sub = 1;
        } else if (e->sub == 1) {
            if (anim_step(e, NULL)) {
                e->sub = 2;
                e->timer = 150;
                bk.shake = 4096;
            }
        } else if (e->sub == 2) { // stands and quivers
            gl_quiver(e);
            if (e->timer-- == 0) {
                set_anim(e, SET_GAIT, 0x0c, 0);
                bk.shake = 0;
                e->sub = 3;
            }
        } else if (e->sub == 3) {
            int done = anim_step(e, NULL);
            gl_burst(e);
            if (done) {
                set_anim(e, SET_GAIT, 0x0a, 0);
                e->aggr = 1;
                gl_changed();
                shape_set(e, GL_CHEST, 1, 0);
                shape_set(e, 26, 1, 0);
                e->sub = 4;
            }
        } else if (e->sub == 4) {
            if (anim_step(e, NULL)) {
                e->trigger |= 8;
                set_anim(e, SET_GAIT, 5, 0);
                e->sub = 5;
            }
        } else {
            if (anim_step(e, &fwd))
                sound_at(e, 0x0b);
            if (fwd > 0)
                move_dir(e, i, e->dir, fwd);
            if (e->trigger & 0x10) { // 0x801014c4
                e->cooldown = 90;
                e->gl_throw_cd = 90;
                e->gl_radius = 1350;
                e->gl_flags = 0;
                gl_chest_mood(GLC_SHUTS);
                dog_enter(e, GL_SECOND);
                gl_mode(e, GL2_WALK);
            }
        }
        break;
    case GL_SECOND: glast_second(e, p, d); break;
    case GL_FLINCH: // 0x80106dc8: anim 8 from key 5
        if (e->sub == 0) {
            set_anim(e, SET_GAIT, 8, 5);
            e->sub = 1;
        }
        if (anim_step(e, NULL))
            glast_walk(e);
        break;
    case ST_DYING: // anim 0x11, bit 4 for the script, then it melts (anim 0x1c)
        if (e->sub == 0) {
            set_anim(e, SET_GAIT, 0x11, 0);
            sound_at(e, 0x0d);
            e->trigger |= 4;
            e->sub = 1;
        } else if (e->sub == 1) {
            int done = anim_step(e, NULL);
            gl_melt(e);
            if (done) {
                set_anim(e, SET_GAIT, 0x1c, 0);
                e->sub = 2;
                bk.look_wait = 0;
                bk.twitch = (uint8_t)((rnd() & 31) + 10);
                bk.shake = 0;
            }
        } else {
            anim_step(e, NULL);
            gl_melt(e);
            if (!types[e->type].shapes || shape_get(e, GL_CHEST, 5) > 5096)
                e->state = ST_DEAD;
        }
        break;
    default:
        anim_step(e, NULL);
        break;
    }
}

// What a hit does. First form (0x80106958): points by the weapon (0x8010ab73) that run down
// again; at twelve he flinches. Second form (0x80106e5c): one hit in four on the floor makes him
// hop aside (one in four of these back) or, one in four again, leap; a charge ends.
static void glast_shot(Enemy *e, int weapon, int box)
{
    static const uint8_t points[19] = { 8, 1, 3, 3, 3, 10, 15, 5, 8, 10, 8, 8, 3, 2, 20, 2, 2, 20, 4 };
    if (e->state == GL_WAIT || e->state == GL_DROP || e->state == GL_CHANGE)
        return;
    bk_marks(e, weapon, box);
    if (e->aggr && (e->gl_flags & GLF_AIR))
        return;                 // dead or not, he lands first
    if (weapon != 1 && weapon != 0x10 && weapon != 0x0c)
        sound_at(e, e->aggr ? 0x0d : 2);
    if (!e->aggr && e->state == GL_FLINCH)
        return;
    e->gl_points += weapon >= 0 && weapon < 19 ? points[weapon] : 3;
    if (!(e->gl_flags & GLF_WINDOW)) {
        e->gl_flags |= GLF_WINDOW;
        e->gl_window = 15;
    }
    if (!e->aggr) {
        if (e->gl_points >= 12) {
            e->gl_points = 0;
            e->gl_flags &= ~GLF_WINDOW;
            dog_enter(e, GL_FLINCH);
        }
        return;
    }
    e->gl_off += 20;
    if (e->gl_mode == GL2_CHARGE) {
        e->gl_a = 0xc0;
        sound_at(e, 0x0b);
    }
    if (!e->gl_hop_cd && e->y == 0 && !(rnd() & 3) && !(e->gl_flags & GLF_JUMP)) {
        gl_hop(e, rnd() & 3 ? 1 : 4);
        if (!(rnd() & 3))
            gl_mode(e, GL2_LEAP);
    }
}

// ---------------------------------------------------------------- cockroaches
// The cockroaches of the sewer pipe (type 0x29, room 40B: 24 of them; overlay
// docs/enemy-others.md section 15). They crawl on the inside of the round
// pipe - the overlay has its axis built in: along x at z -0x6270, y -0x708,
// radius 0x708 - and from its upper half jump at Leon (mode 2, 0x8010088c),
// cling to a place on one of his parts (mode 3, 90 + rand / 16 ticks, faster
// while he struggles) and fall off (mode 4). That holds him (his routine 5,
// 0x801016b4) but takes no health; when many have clung for long, one more
// kills him at once. Any hit kills one, and so does his foot.
#define TYPE_ROACH 0x29
#define RO_IDLE 10              // mode 0 (0x8010051c)
#define RO_CRAWL 11             // mode 1 (0x80100608)
#define RO_JUMP 12              // mode 2
#define RO_CLING 13             // mode 3 (0x80100e58)
#define RO_FALL 14              // mode 4 (0x8010105c)
#define RO_PIPE_Z (-0x6270)
#define RO_PIPE_Y (-0x708)
#define RO_PIPE_R 0x708
#define RO_WINGS (1 << 2 | 1 << 3) // parts 2 and 3: only seen in the air and on a dead one

// where they cling (0x80101b54): Leon's part, the place on it, how it is turned there
static const int16_t roach_place[32][7] = {
    { 8, 245, -306, 10, 0, 2048, -1024 }, { 8, 97, -316, -106, 9017, -546, -4165 },
    { 8, -43, -253, 50, 7998, -41, -4835 }, { 1, 150, -569, -102, 460, 2000, 3426 },
    { 1, 207, -169, 90, 3906, 2160, 2976 }, { 1, 134, -168, -194, 3546, 2160, 2846 },
    { 1, 182, 0, -40, 284, 2286, 3036 }, { 2, 125, 353, 90, 143, 1460, 3046 },
    { 3, 60, 279, -30, 29, 2100, 3044 }, { 5, 120, 256, 80, 269, 1580, 2882 },
    { 6, 47, 136, -100, 69, 2522, 3052 }, { 9, -23, 230, -116, 3515, 3416, 2876 },
    { 10, 80, -30, -50, 285, 3356, 3486 }, { 11, -30, -30, -50, 133, 3576, 3197 },
    { 12, -14, -20, -70, 0, 2866, 190 }, { 13, 19, -4, 40, 1280, 1126, 1876 },
    { 13, 82, 206, 37, 1849, 36, 960 }, { 0, -208, -674, 65, 2319, 1842, 1139 },
    { 0, -202, -314, -74, 1769, 1842, 999 }, { 1, -177, -14, 162, 2689, 1842, 959 },
    { 2, 163, -14, -58, 3992, 3468, 3095 }, { 3, -180, -194, -8, 4, 162, 2945 },
    { 4, -1, -354, -23, 64, 3678, 3088 }, { 6, -213, -354, 47, 3851, 4058, 3049 },
    { 7, -23, -354, 47, 226, 4058, 3039 }, { 10, 33, -354, 47, 4031, 4058, 3379 },
    { 13, -34, -214, 35, 55, 4058, 3119 }, { 1, -153, -214, -237, 405, 3378, 3409 },
    { 1, 8, -214, 226, 545, 798, 2529 }, { 8, 245, -306, 10, 0, 2048, -1024 },
    { 8, 97, -316, -106, 9017, -546, -4165 }, { 8, -43, -253, 50, 7998, -41, -4835 },
};

static struct {
    uint32_t taken;             // places in use (0x80101d14)
    uint16_t count;             // ticks of all on him together while more than two are (0x80101d20)
    uint8_t on;                 // how many cling to him (0x80101d18)
    uint8_t killed;             // they have killed him: all go for him and stay (0x80101d1c)
    uint8_t holds;              // he is held, plays set 2: move and key
    uint8_t move, key;
} roach;

static int is_roach(const Enemy *e) { return types[e->type].type == TYPE_ROACH; }

// put on the pipe at its angle (obj+0x218: 0 = its side to +z, 0x400 the top, 0xc00 the bottom)
static void roach_on_pipe(Enemy *e)
{
    int a = e->turned & 4095;
    e->z = RO_PIPE_Z + ((RO_PIPE_R * cosLerp(a * 8)) >> 12);
    e->y = RO_PIPE_Y - ((RO_PIPE_R * sinLerp(a * 8)) >> 12);
    e->roll = (int16_t)(((a - 0xC00) * 8) & 32767); // upright at the bottom
    e->tilt = 0;
}

// ... at the angle of its place (0x8010180c)
static void roach_to_pipe(Enemy *e)
{
    int dz = e->z - RO_PIPE_Z, dy = e->y - RO_PIPE_Y;
    e->turned = (int16_t)((int)(atan2f((float)-dy, (float)dz) * 2048.0f / 3.14159265f) & 4095);
    roach_on_pipe(e);
}

static void roach_reset(void) { memset(&roach, 0, sizeof(roach)); }

static void roach_spawn(Enemy *e)
{
    e->hp = 10;
    e->floor_y = 0;
    e->dir = rnd() << 7;
    e->hide_bones = RO_WINGS;
    roach_to_pipe(e);
    set_anim(e, SET_GAIT, 1, 0);
    dog_enter(e, RO_IDLE);
}

static void roach_leaves(Enemy *e) // its place on him is free again
{
    if (e->ro_place)
        roach.taken &= ~(1u << (e->ro_place - 1));
    e->ro_place = 0;
}

// off him; the last one lets him go
static void roach_off(void)
{
    if (roach.on && --roach.on == 0 && roach.holds) {
        roach.holds = 0;
        game_player_grabbed(0);
    }
}

// the place on Leon it flies to
static void roach_goal(const Enemy *e, int32_t at[3])
{
    const int16_t *r = roach_place[(e->ro_place - 1) & 31];
    const int32_t local[3] = { r[1], r[2], r[3] };
    game_effect_place(0x80 | r[0], 0, local, at);
}

static void roach_fly(Enemy *e, const EnemyTarget *p)
{
    int32_t at[3];
    switch (e->sub) {
    case 0: { // takes a free place, spreads its wings
        sound_at(e, 3);
        int n = rnd() >> 3;
        for (int k = 0; k < 32 && (roach.taken >> n & 1); k++)
            n = k < 31 ? rnd() >> 3 : 0;
        while (n < 31 && (roach.taken >> n & 1))
            n++;
        roach.taken |= 1u << n;
        e->ro_place = (uint8_t)(n + 1);
        e->hide_bones = 0;
        e->timer = e->timer2 = 0;
        e->speed = e->vspeed = e->ro_gain = 0;
        set_anim(e, SET_GAIT, 2, 0);
        e->sub = 1;
        break;
    }
    case 1:
        if (anim_step(e, NULL)) { // upright, faces him, and off
            e->roll = e->tilt = 0;
            e->dir = angle_to(e, p->x, p->z);
            set_anim(e, SET_GAIT, 3, 0);
            e->sub = 2;
        }
        break;
    default: {
        anim_step(e, NULL);
        if (++e->timer2 == 16) {
            e->timer2 = 0;
            sound_at(e, 3);
        }
        float dz = (float)(RO_PIPE_Z - e->z), dy = (float)(RO_PIPE_Y - e->y), r = sqrtf(dz * dz + dy * dy);
        if (r > RO_PIPE_R) { // at the wall: slides along it, or stays there when its time is up
            if (e->ro_clung || e->timer >= 90) {
                e->ro_clung = 0;
                e->hide_bones = RO_WINGS;
                roach_leaves(e);
                roach_to_pipe(e);
                set_anim(e, SET_GAIT, 1, 0);
                dog_enter(e, RO_IDLE);
                break;
            }
            e->z = RO_PIPE_Z - (int32_t)(dz * RO_PIPE_R / r);
            e->y = RO_PIPE_Y - (int32_t)(dy * RO_PIPE_R / r);
            e->vspeed = 0;
        }
        if (e->timer < 90)
            e->timer++;
        roach_goal(e, at);
        int64_t gx = e->x - at[0], gz = e->z - at[2];
        if (gx * gx + gz * gz < 200 * 200 && abs(e->y - at[1]) < 200) {
            e->ro_clung = 1;
            roach.on++;
            if (p->can_grab || roach.holds) {
                const EnemyType *t = &types[e->type];
                if (!roach.holds)
                    game_player_grabbed(1);
                roach.holds = 1;
                roach.move = roach.key = 0;
                game_player_voice(1); // 0x4000001
                if (t->num_sets > SET_PLAYER)
                    game_player_pose(&t->model, t->set_start[SET_PLAYER], 0, p->x, p->z, p->dir);
                if (roach.count > 225 && !roach.killed) {
                    roach.killed = 1;
                    roach.holds = 0;
                    game_player_damage(500);
                    held_killed();
                }
            }
            dog_enter(e, RO_CLING);
            break;
        }
        if (!e->ro_clung && e->timer < 90) {
            int diff = ((angle_to(e, at[0], at[2]) - e->dir + 16384) & 32767) - 16384;
            e->dir = (e->dir + (diff > 64 * 8 ? 64 * 8 : diff < -64 * 8 ? -64 * 8 : diff)) & 32767;
            int v = at[1] - (e->y + e->vspeed);
            e->vspeed = (int16_t)(v > 100 ? 100 : v < -100 ? -100 : v);
        } else {
            e->vspeed++; // has lost him: down
        }
        e->y += e->vspeed;
        if (e->speed < 200)
            e->speed += e->ro_gain++;
        e->x += (e->speed * cosLerp(e->dir)) >> 12;
        e->z -= (e->speed * sinLerp(e->dir)) >> 12;
        break;
    }
    }
}

// falls (0x8010105c, 0x801013f8): 1 when it is down
static int roach_drops(Enemy *e)
{
    e->timer += 2;
    e->vspeed += e->timer;
    e->y += e->vspeed;
    if (e->y < 0)
        return 0;
    e->y = 0;
    return 1;
}

static void roach_tick(Enemy *e, int i, const EnemyTarget *p, uint32_t d)
{
    (void)i;
    if (e->state <= RO_JUMP) {
        if (e->x > -0x1C84)
            e->x = -0x1C84;
        if (e->x < -0x6978)
            e->x = -0x6978;
        if (d < 0x226 && p->y - 32 < e->y && (p->noise & (NOISE_WALK | NOISE_RUN)) && !p->dead) {
            roach_leaves(e); // under his foot (0x8010018c)
            e->hp = -1;
            dog_enter(e, ST_DYING);
            e->sub = 4;
        } else if (roach.killed && e->state != RO_JUMP) {
            dog_enter(e, RO_JUMP);
        }
    }
    switch (e->state) {
    case RO_IDLE: // anim 1, then 0 and 1 in turn a few times, then crawls
        if (anim_step(e, NULL)) {
            if (rnd() & 2)
                set_anim(e, SET_GAIT, !e->anim, 0);
            else
                dog_enter(e, RO_CRAWL);
        }
        break;
    case RO_CRAWL: // speed up to 140, heading turns 0x20 toward a random aim
        if (e->sub == 0) {
            e->speed = 0;
            e->sub = 1;
        }
        if (e->sub == 1) {
            if ((rnd() & 3) == 0) { // a new decision
                if (e->y < RO_PIPE_Y && (rnd() & 3) == 0) {
                    dog_enter(e, RO_JUMP);
                    break;
                }
                set_anim(e, SET_GAIT, 1, 0);
                dog_enter(e, RO_IDLE);
                break;
            }
            if ((rnd() & 3) == 2)
                sound_at(e, 0);
            e->goal_x = (int16_t)(e->dir - 0x400 * 8 + (rnd() << 6));
            e->sub = 2;
        }
        if (e->speed < 0x8c)
            e->speed += 0x14;
        int diff = ((e->goal_x - e->dir + 16384) & 32767) - 16384;
        if (diff > 0x20 * 8) diff = 0x20 * 8;
        if (diff < -0x20 * 8) diff = -0x20 * 8;
        if (diff == 0)
            e->sub = 1;
        e->dir = (e->dir + diff) & 32767;
        // along the axis (x) and round it (the angle, 0x64000 / 0x113fa0 per unit)
        e->x += (e->speed * cosLerp(e->dir)) >> 12;
        int side = -((e->speed * sinLerp(e->dir)) >> 12);
        e->turned = (int16_t)((e->turned + side * 0x64000 / 0x113fa0) & 4095);
        roach_on_pipe(e);
        break;
    case RO_JUMP:
        roach_fly(e, p);
        break;
    case RO_CLING: // on him: drawn with his part (enemy_draw_clinging); keys shorten it 8 a tick
        if (e->sub == 0) {
            sound_at(e, 3);
            set_anim(e, SET_GAIT, 2, 0);
            e->timer = (rnd() >> 4) + 90;
            e->sub = 1;
        }
        e->x = p->x;
        e->y = p->y - 1100;
        e->z = p->z;
        anim_step(e, NULL);
        e->timer -= p->pressed ? 8 : 1;
        if (e->timer < 0 && !roach.killed) {
            int32_t at[3];
            roach_goal(e, at);
            e->x = at[0], e->y = at[1], e->z = at[2];
            roach_off();
            dog_enter(e, RO_FALL);
        }
        if (roach.on > 2)
            roach.count++;
        break;
    case RO_FALL: // drops off, away from him
        if (e->sub == 0) {
            e->goal_x = angle_between(p->x, p->z, e->x, e->z);
            e->dir = 0;
            e->roll = e->tilt = 0;
            e->vspeed = 20;
            e->timer = 0;
            e->sub = 1;
        }
        e->x += (50 * cosLerp(e->goal_x)) >> 12;
        e->z -= (50 * sinLerp(e->goal_x)) >> 12;
        e->tilt = (e->tilt - 16 * 8) & 32767;
        if (roach_drops(e)) {
            sound_at(e, 1);
            roach_leaves(e);
            e->hide_bones = RO_WINGS;
            roach_to_pipe(e);
            set_anim(e, SET_GAIT, 1, 0);
            dog_enter(e, RO_IDLE);
        }
        break;
    case ST_DYING:
        switch (e->sub) {
        case 0: // shot (0x801013f8): falls, on its back, slides to the bottom
            e->timer = 0;
            e->vspeed = 50;
            e->sub = 1;
            // fall through
        case 1:
            if (e->ro_gain)
                e->tilt = (e->tilt - 16 * 8) & 32767;
            else
                e->roll = (e->roll + 16 * 8) & 32767;
            if (roach_drops(e)) {
                e->hide_bones = 0;
                set_anim(e, SET_GAIT, 4, 0);
                e->sub = 2;
            }
            break;
        case 2:
            if (anim_step(e, NULL))
                e->sub = 3;
            break;
        case 3: {
            int32_t z = e->z;
            e->y += 20;
            roach_to_pipe(e);
            if (e->z == z)
                e->state = ST_DEAD;
            break;
        }
        default: // trodden on (0x801015b0): stays at key 0
            sound_at(e, 2);
            game_blood(1, e->x, e->y, e->z, e->dir, 10, 0);
            e->hide_bones = 0;
            set_anim(e, SET_GAIT, 4, 0);
            e->state = ST_DEAD;
            break;
        }
        break;
    default:
        break;
    }
}

// once a tick for all: the count starts again with less than three on him (0x80100214); his move
static void roach_swarm_tick(const EnemyTarget *p)
{
    if (roach.on < 3)
        roach.count = 0;
    if (!roach.holds)
        return;
    for (int i = 0; i < MAX_ENEMIES; i++) {
        const EnemyType *t = &types[enemies[i].type];
        if (!present(&enemies[i]) || !is_roach(&enemies[i]) || t->num_sets <= SET_PLAYER)
            continue;
        if (++roach.key >= t->model.anims[t->set_start[SET_PLAYER] + roach.move].count) {
            roach.key = 0;
            roach.move = 1;
        }
        game_player_pose(&t->model, t->set_start[SET_PLAYER] + roach.move, roach.key, p->x, p->z, p->dir);
        return;
    }
}

// any hit kills it (routine 2 is its death too)
static void roach_shot(Enemy *e)
{
    e->ro_gain = e->state == RO_JUMP || e->state == RO_FALL;
    roach_leaves(e);
    dog_enter(e, ST_DYING);
}

// ---------------------------------------------------------------- scene actors
// The G forms and the second tyrant (types 0x27, 0x28, 0x2b, 0x2c, 0x30, 0x33;
// docs/enemy-others.md sections 16, 18 and 19). In the scenes the room scripts move
// them with plc_* (that works for every enemy); between the commands, without a
// set flag (sce_em_set byte 9 = 0xff: 301, 219, 603), they play their idle
// animation and nothing else (ACT_STAND). The fights have their own code: em_*,
// ga_*, sut_*, g1_*, gb_*.
#define ACT_STAND 14            // an actor of a scene

#define TYPE_G_ADULT 0x28
#define TYPE_G_EMBRYO 0x27
#define TYPE_CLAW_ARM 0x2c        // the burning clawed arm of 603's scene (Leon B); its overlay is 500 bytes

static const struct ActorType {
    uint8_t type;
    int16_t hp, hp_easy;        // from the overlay's init (sh 0x156; EASY: 0x800c77b4 & 0x20)
    int8_t idle;                // animation of set 0
} actor_types[] = {
    // the G adult 600 / EASY 450 (0x80100520), G1 500 / 400 (0x801004ac), G2 900 / 750
    // (0x801002f8): the DS had taken the EASY numbers for all
    { 0x27, 1, 1, 0 },          // G embryo
    { 0x28, 600, 450, 0 },      // G adult
    { 0x2b, 10000, 10000, 5 },  // the second tyrant (actor_spawn)
    { 0x2c, 1, 1, 0 },          // the burning arm
    { 0x30, 500, 400, 0 },      // G1
    { 0x33, 900, 750, 0 },      // G2 (B)
};

static const struct ActorType *actor_of(const Enemy *e)
{
    for (unsigned k = 0; k < sizeof(actor_types) / sizeof(actor_types[0]); k++)
        if (actor_types[k].type == types[e->type].type)
            return &actor_types[k];
    return NULL;
}

static int is_actor(const Enemy *e) { return actor_of(e) != NULL; }

// The second tyrant of 702 (type 0x2b; overlay 0x911, init 0x80101b20,
// main 0x8010187c): 20000 + 200 HP (EASY 250, 0x80104b40 / 0x80104b42). Every frame
// member 0x1a = Leon farther than 2800 while he walks (0x80101d80), 0x19 = 1 once under
// 20000 (0x80101ac4), and the HP never go under 10000 (0x80101adc): only
// the rocket kills him (enemy_rocket_fired, sut_scene). Only flag 2:2 stops him, not a scene's 2:7.
//
// His states (routine 1, table 0x80104b54):
//   8 comes in (0x80102df4): stands in move 10's first key until member 0x17 = 1, its first 16
//     keys, the rest at 2, then holds, goes back through it; at 3 the fight begins.
//   1 walks (0x80101d44): move 1, turning 32 a frame to Leon. After 220 frames without a hit
//     (obj+0x234), facing him (300) and more than 3500 away: 4. Within reach (2300, 1 in 64 2600;
//     1900 when Leon is under 81 HP): 3 with Leon at 40 or less; facing him (400) 2 or 3, 2 only
//     straight on (140). Out of reach, 6500 - 7500 away and facing him: 4 too.
//   2 swing (0x80101fd4): move 2, hit with part 10 on keys 14-19 (200 + 500 around it,
//     FUN_80100790); a pause of 30 after a hit. At its key 20 with Leon hit, alive, in front
//     (-149..299) and within 1800: 5.
//   3 both hands (0x8010226c): move 4, parts 10 and 16 on keys 15-19: throws Leon
//     (FUN_80101300, main.c game_player_tossed). Broken off when he is out of reach, or at key 30
//     without a hit. If it kills him: 7, then 2 and 5 with the dead Leon.
//   4 charge (0x80102584): move 8, part 10 on keys 27-33 (400), throws him; nothing stops it. From
//     within 7 m (700 to a side) he strikes at once.
//   5 stab (0x801027d0): move 9, part 10 on keys 6-10, at key 15 back to 1 (pause 30). A dead Leon
//     is pulled onto the claw and lifted: from key 41 move 3 with Leon's move 0 of set 2.
//   6 stands (0x80102b68), turning away from the dead Leon 8 a frame.
//   7 draws the dead Leon in front of him (0x80102c04).
// Damage (0x80100bf8: FUN_8003cf38(n, 0), x1.5): the swing 15, both hands 25, the
// charge 30, the stab 10; sound 5 with each.
#define TYPE_SUPER_TYRANT 0x2b
#define TYPE_G1 0x30
static void g1_spawn(Enemy *e);
static int is_super_tyrant(const Enemy *e) { return types[e->type].type == TYPE_SUPER_TYRANT && e->kill_flag; }

enum { SUT_ENTER = 10, SUT_STAND, SUT_DRAW, SUT_REACT, SUT_WALK = 15, SUT_SWING, SUT_BOTH, SUT_CHARGE, SUT_STAB };
#define SUT_PIECES 15
#define SUT_FLAMES 14
#define SUT_FX 0x90             // roomfx numbers 0x90-0x9d
typedef struct {
    int32_t r[3][3], x, y, z;   // the part as it was, where it is
    int16_t angle, speed, vy, t;
    int16_t roll, start, spin, accel; // about the part's z axis (RE2 units)
    uint8_t side, gone;
} SutPiece;
static struct {
    int anim, key;              // obj+0x14c / 0x14d: the key counter is the next one to be shown
    int bearing;                // Leon's a tick ago (RE2 units)
    int32_t prev[2][2];         // the hit part's last place (obj+0x22c / 0x22e)
    int pause, timer;           // obj+0x22a / 0x234
    uint8_t hit, guard, kill, light; // obj+0x158; 0x21c & 1, & 8; 0x236
    uint32_t lot[2][2];         // FUN_80100e1c's counters: 1 in 4, 1 in 3
    uint8_t beat;               // the heart: 0x21e, 0x80104bb8, the shape's weight
    int8_t beat_n;
    int16_t weight, shown;
    // Leon, killed by both hands
    int8_t corpse;              // 1 reels, 2 on the claw
    uint8_t corpse_back;
    int corpse_key;
    int32_t cx, cz, tx, tz;
    int16_t cdir;
    // the end
    uint8_t scene, step, burst, dark, lit; // lit: his flames burn
    uint8_t red;                // his claw, once Leon hangs on it
    int t, cut;
    int32_t ex, ez, lx, ly, lz;
    int16_t ldir;
    SutPiece piece[SUT_PIECES];
} sut;

static void sut_scene(Enemy *e, const EnemyTarget *p);

static void sut_reset(void) { memset(&sut, 0, sizeof(sut)); }
static int sut_outside(const Enemy *e) { return is_super_tyrant(e) && e->state == SUT_ENTER; }

static void sut_enter(Enemy *e, int state)
{
    dog_enter(e, state);
    sut.anim = -1;
    sut.key = 0;
    sut.hit = 0;
    sut.guard = 0;
}

static void sut_spawn(Enemy *e)
{
    memset(&sut, 0, sizeof(sut));
    sut.shown = -1;
    sut_enter(e, SUT_ENTER);
    set_anim(e, SET_GAIT, 10, 0);
}

static void sut_at(const Enemy *e, int32_t ahead, int32_t side, int32_t *x, int32_t *z) // (x, z) turned to his facing
{
    int32_t c = cosLerp(e->dir), s = sinLerp(e->dir);
    *x = e->x + ((ahead * c + side * s) >> 12);
    *z = e->z + ((-ahead * s + side * c) >> 12);
}

// FUN_80019c2c (moving) / FUN_80019b3c: shows the counter's key, steps on by the way between the
// keys, forward and sideways; 1 past the last key, which moves him no more (the counter starts over)
static int sut_play(Enemy *e, int i, int anim, int moving, int back)
{
    const Model *m = &types[e->type].model;
    const ModelAnim *a = &m->anims[anim];
    if (sut.anim != anim) {
        sut.anim = anim;
        sut.key = 0;
    }
    if (anim >= m->header->num_anims || !a->count)
        return 1;
    int k = sut.key < a->count ? sut.key : a->count - 1;
    set_anim(e, SET_GAIT, anim, back ? a->count - 1 - k : k);
    if (++sut.key >= a->count) {
        sut.key = 0;
        return 1;
    }
    if (moving) {
        const int16_t *now = model_frame(m, ANIM_FRAME(m->anim_pool[a->first + k]))->speed;
        const int16_t *was = k ? model_frame(m, ANIM_FRAME(m->anim_pool[a->first + k - 1]))->speed : NULL;
        int32_t x, z;
        sut_at(e, now[0] - (was ? was[0] : 0), now[2] - (was ? was[2] : 0), &x, &z);
        if (e->state == SUT_ENTER) { // the walls do not hold him yet
            e->x = x;
            e->z = z;
        } else {
            if (!game_blocked(e->x, e->z, x, e->z, e->y) && !crowded(i, x, e->z))
                e->x = x;
            if (!game_blocked(e->x, e->z, e->x, z, e->y) && !crowded(i, e->x, z))
                e->z = z;
        }
    }
    return 0;
}

// FUN_80100790: the sector the part swept since the last call: Leon nearer the body than the mean
// of the two reaches + (500 + his half width obj+0x9a) / 2, and his bearing from the body within
// the angle between the two places (the short way) widened by range on each side. Once a move.
#define SUT_LEON_HALF 400       // Leon's obj+0x9a (PLAYER_RADIUS in main.c)
static int sut_reaches(Enemy *e, const EnemyTarget *p, uint32_t d, int part, int key0, int key1, int range, int half)
{
    int32_t x, y, z, *prev = sut.prev[part == 16];
    bone_point(e, part, NULL, &x, &y, &z);
    int32_t px = prev[0], pz = prev[1];
    prev[0] = x;
    prev[1] = z;
    if (sut.key < key0 || sut.key > key1 || sut.hit)
        return 0;
    if (!sut.corpse && !p->can_grab && !(e->state == SUT_STAB && p->hurt)) // the stab follows the swing's hit
        return 0;
    float r_now = sqrtf((float)(x - e->x) * (x - e->x) + (float)(z - e->z) * (z - e->z));
    float r_was = sqrtf((float)(px - e->x) * (px - e->x) + (float)(pz - e->z) * (pz - e->z));
    if ((float)d >= (r_now + r_was + 500 + SUT_LEON_HALF * half) / 2)
        return 0;
    int a0 = angle_re2(px - e->x, pz - e->z), a1 = angle_re2(x - e->x, z - e->z);
    if (a1 < a0) {
        int t = a0;
        a0 = a1;
        a1 = t;
    }
    int width = (a1 - a0) & 0xFFF;
    if (width >= 2048) { // the short way round
        a0 = a1 - 4096;
        width = 4096 - width;
    }
    a0 -= range;
    width += 2 * range;
    int v = (angle_re2(p->x - e->x, p->z - e->z) - a0) & 0xFFF;
    if (v <= 0 || v >= width)
        return 0;
    game_blood(0, p->x, y, p->z, e->dir, 25, p->y);
    sound_at(e, 5);
    sut.hit = 1;
    return 1;
}

static int sut_behind(const Enemy *e, int16_t dir) { return ((dir - e->dir + 8192) & 32767) < 16384; }

static void sut_corpse_hurt(const Enemy *e, const EnemyTarget *p)
{
    sut.corpse = 1;
    sut.corpse_back = (uint8_t)sut_behind(e, p->dir);
    sut.corpse_key = 0;
}

static int sut_draw_to(int32_t x, int32_t z, int step) // the dead Leon (FUN_800199dc); 1 there
{
    float dx = (float)(x - sut.cx), dz = (float)(z - sut.cz), dist = sqrtf(dx * dx + dz * dz);
    if (dist <= step) {
        sut.cx = x;
        sut.cz = z;
        return 1;
    }
    sut.cx += (int32_t)(dx * step / dist);
    sut.cz += (int32_t)(dz * step / dist);
    return 0;
}

static void sut_turn_corpse(const Enemy *e, int rate)
{
    int to = (int)(atan2f((float)-(e->z - sut.cz), (float)(e->x - sut.cx)) * 32768.0f / (2.0f * 3.14159265f));
    int diff = ((to - sut.cdir + 16384) & 32767) - 16384, step = rate * 8;
    sut.cdir = (int16_t)((sut.cdir + (diff > step ? step : diff < -step ? -step : diff)) & 32767);
}

static void sut_corpse_tick(Enemy *e)
{
    const EnemyType *t = &types[e->type];
    int anim = t->set_start[2];
    if (sut.corpse == 2 && t->num_sets > 2 && anim < t->model.header->num_anims) {
        int last = t->model.anims[anim].count - 1, key = sut.corpse_key < last ? sut.corpse_key : last;
        grab_place(&t->model, anim, key, &sut.cx, &sut.cz);
        if (key < 0x50 && !(key & 3)) {
            int32_t x, y, z;
            bone_point(e, 10, NULL, &x, &y, &z);
            game_blood(0, x, y, z, (int16_t)(rnd() << 7), 20, e->y);
        }
        game_player_pose(&t->model, anim, key, sut.cx, sut.cz, sut.cdir);
        if (sut.corpse_key < 0x6C)
            sut.corpse_key++;
        return;
    }
    game_player_hurt_pose(sut.corpse_back, sut.corpse_key++, sut.cx, sut.cz, sut.cdir);
}

static int sut_throw(Enemy *e, int i, const EnemyTarget *p, int damage) // 1: it killed him
{
    if (game_player_damage(damage) == 2)
        return 1;
    game_player_tossed(&types[e->type].model, types[e->type].set_start[2], i);
    (void)p;
    return 0;
}

static void sut_stab(Enemy *e, int i, const EnemyTarget *p, uint32_t d)
{
    const Model *m = &types[e->type].model;
    if (e->sub == 0) {
        sut_at(e, 900, -180, &sut.tx, &sut.tz);
        e->sub = 1;
    }
    if (e->sub == 1) {
        if (sut_reaches(e, p, d, 10, 6, 10, 200, 1)) {
            if (sut.kill)
                sut_corpse_hurt(e, p);
            else if (game_player_damage(10) == 2)
                game_player_killed();
            else
                game_player_hurt(sut_behind(e, p->dir) ? 2 : 1);
        }
        if (sut.key == 15 && !sut.kill) {
            sut_enter(e, SUT_WALK);
            sut.pause = 30;
            return;
        }
        sut_play(e, i, 9, 1, 0);
        e->dir = (e->dir + turn_delta(e, p->x, p->z, 0x20)) & 32767;
        if (!sut.kill)
            return;
        sut_draw_to(sut.tx, sut.tz, 200);
        if (sut.key == 41) {
            sut.anim = 3;
            sut.key = 10;
            e->sub = 2;
        }
        return;
    }
    int32_t ox, oz;
    if (sut.key == 11) { // both moves go from one point (FUN_80015534)
        turned_offset(m, 3, 11, e->dir, &ox, &oz);
        grab.ax = e->x - ox;
        grab.az = e->z - oz;
        grab.dir = e->dir;
        sut.corpse = 2;
        sut.red = 1;
        sut.corpse_key = 0;
        sut.cdir = (int16_t)((e->dir + 16384) & 32767);
    }
    int32_t was[3], now[3];
    int first = sut.key == 10;
    if (first)
        bone_point(e, 10, NULL, &was[0], &was[1], &was[2]);
    if (sut_play(e, i, 3, 0, 0)) {
        sut_enter(e, SUT_STAND);
        return;
    }
    if (first) { // FUN_80100b08: the claw stays where it was, he goes with it
        e->no_blend = 1;
        update_pose(e);
        bone_point(e, 10, NULL, &now[0], &now[1], &now[2]);
        e->x += was[0] - now[0];
        e->z += was[2] - now[2];
        return;
    }
    turned_offset(m, 3, e->key, e->dir, &ox, &oz);
    e->x = grab.ax + ox;
    e->z = grab.az + oz;
}

static void sut_fight(Enemy *e, int i, const EnemyTarget *p, uint32_t d)
{
    int a = (((angle_to(e, p->x, p->z) - e->dir + 16384) & 32767) - 16384) / 8; // RE2 units
    switch (e->state) {
    case SUT_ENTER:
        if (e->sub == 0) {
            sut_play(e, i, 10, 0, 0);
            e->sub = 1;
        }
        if (e->sub == 1) {
            if (e->trigger == 1) {
                sut.key = 1;
                sut.light = 1;
                e->sub = 2;
            }
            break;
        }
        if (e->sub == 2) {
            if (sut.key < 16)
                sut_play(e, i, 10, 1, 0);
            else if (e->trigger == 2)
                e->sub = 3;
            break;
        }
        if (e->sub == 3) {
            if (sut_play(e, i, 10, 1, 0)) {
                e->sub = 4;
                e->timer = 0;
            }
        } else if (e->sub == 4) {
            if (++e->timer >= 6)
                e->sub = 5;
        } else {
            sut_play(e, i, 10, 0, 1);
        }
        if (e->trigger == 3)
            sut_enter(e, SUT_WALK);
        break;
    case SUT_WALK: {
        int next = 0;
        e->answer[2] = d > 2800;
        if (p->dead || p->hp < 0) {
            sut_enter(e, SUT_STAND);
            break;
        }
        if (sut.timer > 220 && abs(a) < 300 && d > 3500) {
            next = SUT_CHARGE;
            sut.timer = 0;
        } else if (!sut.pause && !p->held) {
            uint32_t reach = (rnd() & 0x3F) == 1 ? 2600 : 2300;
            if (p->hp < 81)
                reach = 1900;
            if (d < reach && p->hp <= 40) {
                next = SUT_BOTH;
            } else if (d < reach && abs(a) < 400) {
                next = (a <= sut.bearing || (rnd() & 3) > 2) && a < 140 && (rnd() & 3) < 3 ? SUT_SWING : SUT_BOTH;
            } else {
                uint32_t near = (rnd() & 0x3F) == 0x17 ? 5500 : 6500;
                if (d > near && d < 7500 && abs(a) < 300)
                    next = SUT_CHARGE;
                else
                    e->dir = (e->dir + turn_delta(e, p->x, p->z, 0x20)) & 32767;
            }
        }
        sut_play(e, i, 1, 1, 0);
        e->dir = (e->dir + turn_delta(e, p->x, p->z, 0x20)) & 32767;
        sut.bearing = (int8_t)a;
        if (next)
            sut_enter(e, next);
        break;
    }
    case SUT_SWING: {
        if (sut_reaches(e, p, d, 10, 14, 19, 200, 1)) {
            sut.pause = 30;
            if (sut.kill) {
                sut_corpse_hurt(e, p);
            } else {
                sut.timer = 0;
                if (game_player_damage(15) == 2)
                    game_player_killed();
                else
                    game_player_hurt(sut_behind(e, p->dir) ? 2 : 1);
            }
        }
        int end = sut_play(e, i, 2, 1, 0), front = a >= -149 && a < 300 && d < 1800;
        e->dir = (e->dir + turn_delta(e, p->x, p->z, 0x10)) & 32767;
        if (sut.kill && sut.hit && front) {
            int32_t x, z;
            sut_turn_corpse(e, 0x80);
            sut_at(e, 100, 200, &x, &z);
            sut_draw_to(x, z, 150);
        }
        if (sut.key == 20 && (sut.kill || (sut.hit && !p->dead && p->hp >= 0 && front)))
            sut_enter(e, SUT_STAB);
        else if (end)
            sut_enter(e, SUT_WALK);
        break;
    }
    case SUT_BOTH: {
        // both calls run, each with its own last place
        int hit = sut_reaches(e, p, d, 10, 15, 19, 170, 3);
        hit |= sut_reaches(e, p, d, 16, 15, 19, 170, 3);
        if (hit) {
            sut.timer = 0;
            sut.pause = 48;
            if (sut_throw(e, i, p, 25)) {
                game_player_voice(3);
                sut_corpse_hurt(e, p);
                sut.cx = p->x;
                sut.cz = p->z;
                sut.cdir = p->dir;
                sut_enter(e, SUT_DRAW);
                sut.kill = 1;
                credit_kill(e, 0);
                break;
            }
        }
        if (p->hp >= 81 && sut.key >= 10 && sut.key <= 12 && d >= 2901) {
            sut_enter(e, SUT_WALK);
            break;
        }
        if (sut.key == 30 && !sut.hit) {
            e->dir = (e->dir + turn_delta(e, p->x, p->z, 0x20)) & 32767;
            sut_enter(e, SUT_WALK);
            break;
        }
        int end = sut_play(e, i, 4, 1, 0);
        e->dir = (e->dir + turn_delta(e, p->x, p->z, 8)) & 32767;
        if (end)
            sut_enter(e, SUT_WALK);
        break;
    }
    case SUT_CHARGE: {
        if (e->sub == 0) {
            sut.guard = 1; // 0x21c & 1: no hit stops him
            e->sub = 1;
        }
        if (sut.key < 27 && sut.anim == 8 && abs(a) > 700) { // Leon beside him: strikes at once
            sut.key = 27;
            e->no_blend = 1;
            sut.guard = 0;
        }
        if (sut.key >= 0x16 && sut.key <= 0x19)
            for (int k = 9; k <= 11; k++) {
                int32_t x, y, z;
                bone_point(e, k, NULL, &x, &y, &z);
                game_enemy_effect(1, 6, x, y, z, 0x800 / 64, 0);
            }
        int end = sut_play(e, i, 8, 1, 0);
        if (sut_reaches(e, p, d, 10, 27, 33, 400, 2)) {
            sut.timer = 0;
            if (sut_throw(e, i, p, 30))
                game_player_killed();
        }
        e->dir = (e->dir + turn_delta(e, p->x, p->z, sut.key < 20 ? 0x40 : 0x10)) & 32767;
        if (end)
            sut_enter(e, SUT_WALK);
        break;
    }
    case SUT_STAB:
        sut_stab(e, i, p, d);
        break;
    case SUT_DRAW: {
        int32_t x, z;
        if (e->sub < 2) {
            if (e->sub == 0) {
                e->sub = 1;
                e->timer = 0;
            }
            if (++e->timer == 7) {
                e->timer = 0;
                e->sub = 2;
            }
            if (!sut.t) {
                sut_at(e, 2000, 0, &x, &z);
                sut.t = sut_draw_to(x, z, 400);
            }
            sut_turn_corpse(e, 0x100);
            e->dir = (e->dir + turn_delta(e, sut.cx, sut.cz, 0x100)) & 32767;
        } else if (++e->timer == 15) {
            sut.t = 0;
            sut_enter(e, SUT_SWING);
            break;
        }
        sut.key = 0;
        sut_play(e, i, 2, 0, 0);
        break;
    }
    case SUT_REACT: // e->aggr: the move, 5 from behind, 6 / 7 from the front
        if (e->aggr != 5)
            e->dir = (e->dir + turn_delta(e, p->x, p->z, 8)) & 32767;
        if (sut_play(e, i, e->aggr, 1, 0))
            sut_enter(e, SUT_WALK);
        break;
    default: // SUT_STAND: turns away from Leon (0x80102b68: the angle is Leon's to him)
        if (p->hp < 0) {
            int to = (int)(atan2f((float)-(e->z - p->z), (float)(e->x - p->x)) * 32768.0f / (2.0f * 3.14159265f));
            int diff = ((to - e->dir + 16384) & 32767) - 16384;
            e->dir = (int16_t)((e->dir + (diff > 64 ? 64 : diff < -64 ? -64 : diff)) & 32767);
        }
        break;
    }
}

// 0x80102f90: what a hit does by the weapon (obj+0x21f = its item): nothing, or a chance to break
// off what he does. Its counters pick one hit in every block of n (FUN_80100e1c).
static void sut_shot(Enemy *e, int weapon, int from_behind)
{
    static const uint8_t lots[0x13] = { 0, 4, 0, 0, 0, 4, 4, 3, 3, 3, 0, 3, 0, 4, 3, 0, 4, 0, 4 };
    if (e->state < SUT_REACT || e->state > SUT_STAB || sut.kill)
        return;
    sut.timer = 0;
    int n = weapon > 0 && weapon < (int)sizeof(lots) ? lots[weapon] : 0;
    if (!n)
        return;
    uint32_t *lot = sut.lot[n == 3];
    if (lot[0] > 0x20 || !--lot[0]) {
        lot[0] = (uint32_t)n;
        lot[1] = 0x80000000u >> ((rnd() & 0xFF) % n);
    }
    int drawn = lot[1] >> 31;
    lot[1] <<= 1;
    if (!drawn || sut.guard)
        return;
    sut_enter(e, SUT_REACT);
    e->aggr = from_behind ? 5 : 6 + (rnd() & 1);
}

// The flames on him (init, FUN_8010e4dc): core effect 5 sub 3, held by his parts
static const struct { uint16_t size; uint8_t part; int16_t at[3]; } sut_flames[SUT_FLAMES] = {
    { 0x3000, 5, { -350, -300, 0 } },   { 0x1C81, 4, { 390, -200, 400 } },   { 0x13E9, 5, { 300, -100, -70 } },
    { 0x1C1D, 4, { 100, 0, 0 } },       { 0x15A9, 13, { 600, -200, -250 } }, { 0x25BD, 5, { -300, -200, -200 } },
    { 0x1D5B, 5, { -300, -100, 330 } }, { 0x14E2, 5, { -150, 300, 280 } },   { 0x173A, 6, { 0, 300, -300 } },
    { 0x173A, 12, { 300, 600, 0 } },    { 0x1866, 13, { -70, 800, -200 } },  { 0x18CA, 13, { 0, 0, 0 } },
    { 0x17F9, 8, { -400, -300, 0 } },   { 0x17F9, 8, { 240, 240, 250 } },
};

static void sut_flames_tick(Enemy *e)
{
    if (sut.burst || e->y > 5000 || !e->pose_valid) // still parked under the room
        return;
    for (int k = 0; k < SUT_FLAMES; k++) {
        int32_t at[3] = { sut_flames[k].at[0], sut_flames[k].at[1], sut_flames[k].at[2] }, x, y, z;
        bone_point(e, sut_flames[k].part, at, &x, &y, &z);
        if (!sut.lit)
            game_enemy_effect_at(SUT_FX + k, 5, 3, x, y, z, sut_flames[k].size / 64, 0);
        else
            game_enemy_effect_move(SUT_FX + k, x, y, z);
    }
    sut.lit = 1;
}

// FUN_801017e8: the third light of the shown cut stands 4500 over him, orange
static void sut_light(const Enemy *e)
{
    uint8_t *l = game_light_record(-1);
    if (!l)
        return;
    int16_t at[3] = { (int16_t)e->x, (int16_t)(e->y - 4500), (int16_t)e->z };
    uint16_t range = 7000;
    l[3] = 0;
    l[10] = 0xAA;
    l[11] = 0x46;
    l[12] = 0;
    memcpy(l + 0x1C, at, sizeof(at));
    memcpy(l + 0x26, &range, sizeof(range));
}

static void sut_heart(void) // FUN_80100c30: 40 frames a beat
{
    int n;
    switch (sut.beat) {
    case 0:
        sut.beat = 1;
        sut.beat_n = 0; // fall through
    case 1:
    case 3:
        n = sut.beat_n++;
        n = n * n * 0x800 / 100;
        sut.weight = (int16_t)(sut.beat == 1 ? n : 0x1000 - n);
        if (sut.beat_n == 10)
            sut.beat++;
        break;
    default:
        n = --sut.beat_n;
        n = n * n * 0x800 / 100;
        sut.weight = (int16_t)(sut.beat == 2 ? 0x1000 - n : n);
        if (!sut.beat_n)
            sut.beat = sut.beat == 2 ? 3 : 1;
        break;
    }
}

static void sut_tick(Enemy *e, int i, const EnemyTarget *p, uint32_t d)
{
    if (flag_get(2, 2))
        return;
    e->floor_y = e->y;
    e->answer[2] = 0;
    if (sut.scene) {
        sut_scene(e, p);
    } else {
        sut_fight(e, i, p, d);
        if (sut.corpse)
            sut_corpse_tick(e);
        sut_heart();
    }
    if (sut.light)
        sut_light(e);
    sut_flames_tick(e);
    if (e->hp < 20000)
        e->answer[1] = 1;
    if (e->hp < 10000)
        e->hp = 10000;
    if (sut.pause)
        sut.pause--;
    sut.timer++;
}

// Leon fires the rocket launcher (0x8010187c): it hits whenever he faces the tyrant within 300,
// at any range, and the end begins with the shot
int enemy_rocket_fired(int32_t x, int32_t z, int16_t dir)
{
    for (int i = 0; i < MAX_ENEMIES; i++) {
        Enemy *e = &enemies[i];
        if (!present(e) || !is_super_tyrant(e) || sut.scene || sut.kill || e->state == SUT_ENTER || e->state >= ST_DYING)
            continue;
        int to = (int)(atan2f((float)-(e->z - z), (float)(e->x - x)) * 32768.0f / (2.0f * 3.14159265f));
        if (abs(((to - dir + 16384) & 32767) - 16384) >= 300 * 8)
            continue;
        sut.scene = 1;
        sut.step = 0;
        e->state = ST_DYING; // never aimed at again
        return 1;
    }
    return 0;
}

// ---------------------------------------------------------------- Ben and the embryo (301)
// Room 301, Leon A, event 4: the embryo in Ben (type 0x27 variant 1) waits unseen until bit 0 of
// its member 0x17 is set (function 27). Then Ben gets routine 8 (0x80063184): the room's move 0
// for him, 175 keys, while his chest beats and bulges (the shapes in his model) and blood comes;
// from key 40 / 50 on his clothes and his head are bloody, from key 51 the chest tears open, and
// at key 70 the embryo comes out of it. Room 300 has Irons (0x40) dead, his chest open (flag
// 0x200); 301 shows Ben so once it is over. Irons' own scene (0x8006284c) is Claire's.
static void chest_blood(const Enemy *e, int sub, int size, int x, int y, int z, int turn)
{
    const int32_t local[3] = { x, y, z };
    int32_t p[3];
    bone_point(e, 0, local, &p[0], &p[1], &p[2]);
    game_enemy_effect(0, sub, p[0], p[1], p[2], size / 64, (e->dir / 8 + turn) & 0xFFF);
}

static void chest_spawn(Enemy *e)
{
    int type = types[e->type].type;
    if (type != TYPE_IRONS && type != TYPE_BEN && type != TYPE_BEN2)
        return;
    if (e->flags & 0x200) { // 0x8005905c / 0x80059474
        e->ch_weight = 4096;
        e->ch_open = 1;
        e->ch_blood = 3;
    }
    if (type == TYPE_IRONS)
        e->ch_hand = (e->flags & 0x800) != 0;
    else if (e->flags & 0x100) // 0x8005a844
        e->ch_blood = 3;
}

#define CHEST_DONE 3
static void chest_tick(Enemy *e, int i)
{
    if (e->ch_step == CHEST_DONE)
        return;
    if (e->ch_step == 1) {
        e->ch_step = 2;
        e->anim_set = room_sets[i];
        e->state_set = 1;
        e->anim = 0;
        e->key = 0;
        update_pose(e);
        e->ch_open = 1;
        e->ch_weight = 512;
        e->ch_beat = 5;
        chest_blood(e, 0, 6000, 200, -400, -200, 0);
        chest_blood(e, 0, 6000, 150, -350, -200, 0x800);
    } else if (e->key + 1 < anim_model(e)->anims[e->anim].count) {
        e->key++;
    } else {
        e->ch_step = CHEST_DONE;
        return;
    }
    if (e->key < 42) {
        if (!(e->key & 3)) {
            int n = e->ch_spurts++;
            chest_blood(e, 1, 0xBB8, 200, 30 * n - 400, 15 * n - 200, 0);
            chest_blood(e, 0, 5000, 100, 25 * n - 350, 15 * n - 200, 0x800);
        }
        e->ch_weight += e->ch_beat >= 4 ? 200 : -80;
        if (e->ch_beat-- == 0)
            e->ch_beat = 5;
    }
    if (e->key == 40)
        e->ch_blood |= 1;
    if (e->key == 50)
        e->ch_blood |= 2;
    if (e->key >= 51)
        e->ch_weight = e->ch_weight + 200 > 4096 ? 4096 : e->ch_weight + 200;
    if (e->key >= 36 && e->key < 55 && !(e->key & 3))
        chest_blood(e, 2, 0x1770, 0, 0, 0, 0);
    if (e->key == 70 && embryo_waits(&enemies[1]))
        enemies[1].sub = EC_BREAK;
}

static int embryo_waits(const Enemy *e)
{
    return e->active && types[e->type].type == TYPE_G_EMBRYO && (e->flags & EF_VARIANT) == 1;
}

// to a point of Ben's torso, facing as he does
static void embryo_at_ben(Enemy *e, int x, int y, int z)
{
    const Enemy *ben = &enemies[0];
    const int32_t local[3] = { x, y, z };
    if (ben->active && ben->pose_valid)
        bone_point(ben, 0, local, &e->x, &e->y, &e->z);
    e->dir = ben->dir;
}

static void embryo_blood(const Enemy *e, int sub, int size)
{
    game_enemy_effect(0, sub, e->x, e->y - 87, e->z, size / 64, e->dir / 8);
}

// The embryo's state 3 (0x80100c98, steps 0x8010000c); e->sub is the step. While it writhes in
// Ben's chest only its last five parts are seen.
static void embryo_scene(Enemy *e, int i)
{
    static const uint8_t writhe[8] = { 4, 4, 5, 4, 5, 5, 4, 5 };
    switch (e->sub) {
    case EC_START:
        set_anim(e, SET_GAIT, 4, 0);
        e->sub = EC_WAIT;
        e->timer = 5;
        /* fallthrough */
    case EC_WAIT:
        anim_step(e, NULL);
        if (!(e->trigger & 1) || !enemies[0].active || !types[enemies[0].type].chest || !room_sets[0])
            break;
        enemies[0].plc.active = 0;
        enemies[0].ch_step = 1;
        enemies[0].ch_spurts = 0;
        e->hidden = 0;
        e->hide_bones = 0x1F;
        e->sub = EC_WRITHE;
        break;
    case EC_WRITHE:
        anim_step(e, NULL);
        embryo_at_ben(e, 0, -400, -200);
        if (e->timer-- == 0) {
            set_anim(e, SET_GAIT, writhe[rnd() & 7], 0);
            e->timer = (rnd() & 7) + 8;
            embryo_blood(e, 1, 0x7D0);
        }
        break;
    case EC_BREAK: // out of the chest by the move's own way, 60 keys
        set_anim(e, SET_GAIT, 6, 0);
        e->no_blend = 1;
        e->hide_bones = 0;
        e->sub = EC_OUT;
        embryo_at_ben(e, 100, 0, -100);
        embryo_blood(e, 2, 0xFA0);
        break;
    case EC_OUT: {
        int last = anim_step(e, NULL);
        const Model *m = anim_model(e);
        const ModelFrame *f = model_frame(m, ANIM_FRAME(m->anim_pool[m->anims[e->anim].first + e->key]));
        embryo_at_ben(e, 100 + f->speed[0], f->speed[1], -100);
        if (last)
            e->sub = EC_FALL;
        break;
    }
    case EC_FALL:
        set_anim(e, SET_GAIT, 3, 0);
        e->sub = EC_FALLING;
        e->vspeed = 100;
        e->timer = 0;
        embryo_blood(e, 1, 0xFA0);
        embryo_blood(e, 0, 5000);
        /* fallthrough */
    case EC_FALLING:
        anim_step(e, NULL);
        move_dir(e, i, e->dir, 300);
        e->y += e->vspeed;
        e->vspeed += 15 * e->timer++;
        if (e->y >= e->floor_y) {
            e->y = e->floor_y;
            e->sub = EC_CRAWL;
            set_anim(e, SET_GAIT, 0, 0);
            e->speed = 80;
            e->em_burst = 0;
        }
        break;
    case EC_CRAWL: // away to the point in its members 0x17 / 0x18
        turn_toward(e, (int16_t)e->trigger, (int16_t)e->answer[0], 0x10);
        if (e->speed < 60)
            e->speed = 60;
        if (e->speed > 150)
            e->speed -= 30;
        if (e->em_burst-- == 0) {
            e->em_burst = 10;
            e->em_half = 5;
        }
        e->speed += e->em_burst > e->em_half ? e->em_burst * 4 : -40;
        anim_step(e, NULL);
        move_dir(e, i, e->em_was[0], e->speed); // it follows its head
        break;
    }
}

static void embryo_trail(Enemy *e) // 0x8010015c: at the end of every tick
{
    memmove(e->em_was, e->em_was + 1, sizeof(e->em_was) - sizeof(e->em_was[0]));
    e->em_was[5] = e->dir;
}

static void actor_spawn(Enemy *e)
{
    const struct ActorType *a = actor_of(e);
    int hp = easy() ? a->hp_easy : a->hp;
    e->hp = hp < 0 ? 32767 : hp;
    e->hp_bonus = 0;            // the zombies' +15 is theirs
    e->ga_fight = types[e->type].type == TYPE_G_ADULT && e->kill_flag;
    e->ga_meter = 6;            // the G adult's (0x80100504)
    e->ga_lay_cd = 10;
    if (types[e->type].type == TYPE_SUPER_TYRANT) // 0x80101b84: EASY 0x80104b40 (250), else 0x80104b42 (200)
        e->hp = 20000 + (easy() ? 250 : 200);
    e->floor_y = e->y;
    set_anim(e, SET_GAIT, a->idle, rnd() & 7);
    // the free embryos (variant 3 of 303's script, 2 laid by the G adult) have their own
    int v = e->flags & EF_VARIANT;
    if (types[e->type].type == TYPE_G_EMBRYO && (v == 2 || v == 3)) {
        embryo_spawn(e);
        return;
    }
    if (types[e->type].type == TYPE_G_EMBRYO && v < 2)
        e->hidden = 1; // 0 only brings the model for the G adult's (303), 1 waits in Ben
    if (types[e->type].type == TYPE_CLAW_ARM) { // 0x80100064
        set_anim(e, SET_GAIT, 0, 0);
        e->burning = 1;
        e->flame_set = FLAMES_2C;
        burn_flames(e, 1);
    }
    // a part of a scene never acts on its own, nor do the embryo's variants 0 and 1: 303's
    // unseen one (set flag 0x63) stays in state 0, which is empty (0x80100664, 0x8010066c)
    e->state = ACT_STAND;
    if (e->ga_fight)
        ga_spawn(e);
    if (is_super_tyrant(e))
        sut_spawn(e);
    if (types[e->type].type == TYPE_G1)
        g1_spawn(e);
    if (types[e->type].type == TYPE_GB)
        gb_spawn(e);
}

// ---------------------------------------------------------------- G embryo
// The free G embryos (type 0x27, CDEMD0.EMS sector 0x78a; routines 0x80103570:
// init 0x801001cc, 1 0x801005c0 - decisions 0x80103590, actions 0x801035b0 by
// obj+5 -, 3 death 0x80102b90). Variant 3 (room 303's script) crawls about
// with 2-3 HP; variant 2 is laid by the G adult (1-2 HP) and lies stunned
// first. They hop at Leon, jump onto him and climb to his head to bite (10),
// and he steps on them when he walks or runs within 400 of one. Variant 0 only
// brings the model for the G adult's and is never seen, 1 comes out of Ben
// (embryo_scene).
enum {
    EM_WANDER = 1,              // state 1 (0x80100674 / 0x801006d4)
    EM_HOP,                     // state 2 (0x80100af4)
    EM_LATCH = 4,               // state 4 (0x80101348, steps 0x80100044)
    EM_BACK,                    // state 5 (0x80102010)
    EM_EMERGE,                  // state 6 (0x8010231c): laid
    EM_LURK,                    // state 7 (0x80102848)
};
#define EM_TREAD 15             // ticks from one footstep of his walk to the next
#define EM_SQUASH 400           // Leon steps on it within this (0x800c77f2 & 6: walks / runs)

static int is_embryo(const Enemy *e) { return types[e->type].type == TYPE_G_EMBRYO; }
static int embryo_free(const Enemy *e) { return is_embryo(e) && e->em_free; }

static void embryo_spawn(Enemy *e)
{
    int v = e->flags & EF_VARIANT;
    e->em_free = 1;
    for (int k = 0; k < 6; k++)
        e->em_was[k] = e->dir;
    e->hp_bonus = 0;
    e->floor_y = e->y;
    e->speed = 80;
    if (v == 2) {
        e->hp = (rnd() & 1) + 1;
        e->dark_parts = 0x3F2;  // parts 1 and 4-9 are not out yet (0x80100400)
        e->em_scale = 2048;
        dog_enter(e, EM_EMERGE);
    } else {
        e->hp = (rnd() & 1) + 2;
        dog_enter(e, EM_WANDER);
    }
    set_anim(e, SET_GAIT, 0, rnd() & 7);
}

// out of reach (obj+0x1d3 | 0x80): in the G adult's hold until it is on the floor, and on Leon
static int embryo_safe(const Enemy *e)
{
    return embryo_free(e) && ((e->state == EM_EMERGE && e->sub < 4) || (e->state == EM_LATCH && e->sub != 10));
}

// Stepped on, or shot: routine 3 (0x80102bcc) - move 9, blood, flames or acid by the weapon,
// sliding to a stop, then it melts away. Stepped on (0x80100720): more blood, at once from step 1
static void embryo_die(Enemy *e, int squashed, int weapon)
{
    if (grab.enemy == (int)(e - enemies) && grab.step < 2)
        grab.step = 2; // Leon rights himself
    e->hp = -1;
    set_anim(e, SET_GAIT, 9, rnd() & 7);
    dog_enter(e, ST_DYING);
    e->sub = 1;
    e->timer = 0;
    e->em_burnt = 0;
    if (squashed) {
        e->speed = 0;
        for (int k = 0; k < 3; k++)
            game_enemy_effect(0, 8, e->x, e->y, e->z, (k ? 0x17D0 : 0x1FA0) / 64, rnd() * 16);
        return;
    }
    ga_effect(e, 0, 0, 8, 0x17D0, 0, 0, -(e->dir / 8));
    int fire = weapon == 9 || weapon == 10 || weapon == 16 || weapon == 17;
    if (fire || weapon == 11 || weapon == 14) {
        game_enemy_effect(fire ? 5 : 4, fire ? 4 : 0xF, e->x, e->y, e->z, (3096 + rnd() * 4) / 64, e->dir / 8);
        e->em_burnt = 1;
    }
    if (weapon == 12)
        e->speed = 0;
    sound_at(e, 3);
}

static int embryo_squashed(Enemy *e, const EnemyTarget *p, uint32_t d)
{
    if (d < EM_SQUASH && (p->noise & (NOISE_WALK | NOISE_RUN))) {
        embryo_die(e, 1, 0);
        return 1;
    }
    return 0;
}

// its speed this tick along its facing (FUN_80014c68)
static void embryo_move(Enemy *e, int i)
{
    move_dir(e, i, e->dir, e->speed);
}

// Laid (state 6, 0x8010231c): 91 ticks it comes out at the G adult's part 4, small and writhing,
// falls, and lies stunned 120-151 ticks, growing to its size
static void embryo_laid(Enemy *e, const EnemyTarget *p, uint32_t d)
{
    if (e->sub == 0) {
        e->sub = 1;
        set_anim(e, SET_GAIT, 12, 0);
        e->timer = 90;
        e->timer2 = 30;
        sound_at(e, 7);
    }
    if (e->sub == 1) {
        const Enemy *g = &enemies[e->em_owner ? e->em_owner - 1 : 0];
        if (e->timer == 60)
            e->dark_parts &= ~2u;
        if (e->em_owner && present(g) && types[g->type].type == TYPE_G_ADULT && g->pose_valid) {
            const int32_t at[3] = { e->timer2, e->timer2 / 5 + 60, 64 - (rnd() & 0x7F) };
            bone_point(g, 4, at, &e->x, &e->y, &e->z);
        }
        anim_step(e, NULL);
        e->timer2 += 5;
        if (e->timer-- == 0) {
            e->sub = 3;
            e->vspeed = 0;
            e->dark_parts = 0;
            sound_at(e, 7);
        }
        return;
    }
    if (e->sub == 3) {
        anim_step(e, NULL);
        e->y += e->vspeed;
        e->vspeed += 30;
        if (e->y > e->floor_y) {
            e->y = e->floor_y;
            e->sub = 5;
            set_anim(e, SET_GAIT, 11, 0);
            e->timer = (rnd() & 0x1F) + 120;
            e->em_swing = 1;
            sound_at(e, 5);
        }
        return;
    }
    if (e->em_scale) {
        e->em_scale += 18 + e->em_swing * 30;
        e->em_swing = -e->em_swing;
        if (e->em_scale > 4096)
            e->em_scale = 4096;
    }
    if (e->timer == 60)
        set_anim(e, SET_GAIT, 9, 0);
    if ((e->timer & 0x3F) && !(rnd() & 0x1F))
        sound_at(e, 5);
    e->x += 16 - (rnd() & 0x1F);
    e->z += 16 - (rnd() & 0x1F);
    e->dir = (e->dir + (128 - (int)rnd()) * 8) & 32767;
    if (e->timer < 64 && e->body_dark < 26) // its parts' colour: 0xc0 less 1 a tick from 90 on, to 0x66
        e->body_dark++;
    anim_step(e, NULL);
    if (embryo_squashed(e, p, d))
        return;
    if (e->timer-- == 0) {
        e->speed = 80;
        e->em_scale = 0;
        dog_enter(e, EM_WANDER);
    }
}

// Dead (0x80102d40): slides to a stop, then every part melts down to the floor in 103 ticks, its
// shadow turning into a pool; 31 ticks on (routine 7, 0x80102ffc) what is left fades in 80
static void embryo_melt(Enemy *e, int i)
{
    int slot = (int)(e - enemies);
    Shadow *s = &shadows[slot];
    if (e->sub == 1) {
        anim_step(e, NULL);
        embryo_move(e, i);
        e->speed -= e->timer * 20;
        e->timer++;
        if (e->speed < 0) {
            e->speed = 0;
            e->sub = 2;
            e->timer = rnd() & 7;
            e->flat[0] = e->flat[1] = 4096;
            e->flat_world = 1;
        }
    } else if (e->sub == 2) {
        if (e->timer == 30 || e->timer == 60) // moves 10, 11 from the key it is at
            set_anim(e, SET_GAIT, e->timer == 30 ? 10 : 11, e->key);
        if (!(++e->timer & 31) && !e->em_burnt) {
            const int32_t at[3] = { 64 + rnd() / 2, 200, 64 - rnd() / 2 };
            int32_t x, y, z;
            bone_point(e, 0, at, &x, &y, &z);
            game_enemy_effect(0, 8, x, y, z, 0x5F4 / 64, rnd() * 16);
        }
        e->flat[0] += 10;
        if (s->w && s->rgb[1] > 0x20) {
            s->rgb[0] += 3;
            s->rgb[1] -= 4;
            s->rgb[2] += 3;
            s->w += 10;
            s->h += 10;
        }
        anim_step(e, NULL);
        if (e->flat[1] <= 40) {
            e->flat[1] = 1;
            e->sub = 3;
            e->timer = 0;
        } else {
            e->flat[1] -= 40;
        }
    } else {
        if (++e->timer >= 31) {
            e->em_fade = (uint8_t)(1 + (111 - e->timer) * 30 / 80);
        }
        if (s->rgb[1])
            s->rgb[1]--;
        if (s->rgb[0] > 1) {
            s->rgb[0] -= 2;
            s->rgb[2] -= 2;
        }
        if (e->timer >= 111) {
            e->hidden = 1;
            e->state = ST_DEAD;
            s->w = s->h = 0;
            if (e->em_owner) // no script knows it: the slot is free for the next (0x8001adc4)
                e->active = 0;
        }
    }
    if (e->y < e->floor_y)
        e->y = e->y + 100 > e->floor_y ? e->floor_y : e->y + 100;
}

static int embryo_has_leon(void) { return grab.enemy >= 0 && is_embryo(&enemies[grab.enemy]) && grab.step < 4; }

// Leon's routine 5 from step on, with this one's moves (0x800c77f8 = 5, 0x800c79a8)
static void embryo_seize(Enemy *e, const EnemyTarget *p, int step)
{
    int had = embryo_has_leon();
    if (!had && !p->can_grab && step < 4)
        return; // something else has him
    grab.enemy = (int)(e - enemies);
    grab.step = step;
    if (had)
        return;
    grab.key = 0;
    grab.anim = 0;
    grab.ax = p->x;
    grab.az = p->z;
    grab.dir = p->dir;
    game_player_grabbed(1);
}

static void embryo_leon_move(int n)
{
    grab.anim = n;
    grab.key = 0;
}

// Leon's side (0x80103258, steps 0x801000b4 by his obj+6): 0/1 struggles, 2/3 rights himself, 4-7 it
// goes down his throat (his trunk, then his head go dark), 8/9 he falls dead
static void embryo_leon(Enemy *e)
{
    const EnemyType *t = &types[e->type];
    int first = t->num_sets > 2 ? t->set_start[2] : 0, step = grab.step, turn = 0;
    int32_t head[3];
    if (first + 4 >= t->model.header->num_anims)
        return;
    game_character_head(0, head);
    switch (grab.step) {
    case 0: embryo_leon_move(0); game_player_voice(0); break;
    case 2: embryo_leon_move(4); break;
    case 4: embryo_leon_move(1); leon_blood(0, 64, 0x101010); break;
    case 6: embryo_leon_move(2); leon_blood(8, 64, 0x101010); break;
    case 8:
        embryo_leon_move(3);
        game_enemy_effect(0, 2, head[0], head[1], head[2], 0x13E8 / 64, grab.dir / 8);
        game_enemy_effect(0, 2, head[0], head[1], head[2], 0x1000 / 64, (grab.dir / 8 + 2048) & 0xFFF);
        break;
    default: turn = 1; break;
    }
    if (!turn)
        grab.step = step + 1;
    const Model *m = &t->model;
    const ModelAnim *a = &m->anims[first + grab.anim];
    if (turn) {
        int last = grab.key + 1 >= a->count, prev = grab.key;
        if (last && step == 3) {
            grab.enemy = -1;
            game_player_grabbed(0);
            return;
        }
        if (!last || step < 9)
            grab.key = last ? 0 : grab.key + 1;
        if (step == 9 && !last) {
            int32_t fwd = frame_speed(m, a, grab.key) - frame_speed(m, a, prev);
            grab.ax += (fwd * cosLerp(grab.dir)) >> 12;
            grab.az -= (fwd * sinLerp(grab.dir)) >> 12;
            if (grab.key < 15 && !(grab.key & 1))
                game_enemy_effect(0, 0, head[0], head[1], head[2], (1024 + rnd() * 8) / 64, grab.dir / 8);
            if (grab.key == 5 || grab.key == 45 || grab.key == 48)
                game_enemy_effect(0, 2, head[0], head[1], head[2], 0x1000 / 64, grab.dir / 8);
        }
    }
    game_player_pose(m, first + grab.anim, grab.key, grab.ax, grab.az, grab.dir);
}

// round a point at a radius (FUN_80102ae8), em_ang from Leon's facing
static void embryo_round(Enemy *e, const EnemyTarget *p, int32_t x, int32_t z, int radius)
{
    int16_t a = (int16_t)((p->dir + e->em_ang * 8) & 32767);
    e->x = x + ((radius * cosLerp(a)) >> 12);
    e->z = z - ((radius * sinLerp(a)) >> 12);
    turn_toward(e, p->x, p->z, 0x400);
}

static void embryo_drip(const Enemy *e, int sub, int size, int dir) // at its part 3
{
    static const int32_t at[3] = { 100, 200, 0 };
    int32_t x, y, z;
    bone_point(e, 3, at, &x, &y, &z);
    game_enemy_effect(0, sub, x, y, z, size / 64, (e->dir / 8 + dir) & 0xFFF);
}

static void embryo_drops(const Enemy *e, int sub, int size)
{
    embryo_drip(e, sub, size + rnd() * 2, 2560 - (int)rnd() * 4);
}

// On Leon (state 4, 0x80101348, steps 0x80100044 by obj+6): 0-2 up to his hip while he still walks
// about, 3 swings round him 60-91 ticks, 4/5 he is held (his routine 5), 6 up to his head, 7/8 bites:
// 10 HP and one of its own, 9/10 jumps off, and all the others with it. Until the bite he shakes it
// off: 390-453, less 16 a tick for a key, 48 a footstep. Killed: 11-14 it goes down his throat
static void embryo_on_leon(Enemy *e, int i, const EnemyTarget *p)
{
    static const uint8_t noise[4] = { 0, 8, 10, 11 }; // 0x8010003c
    const EnemyType *t = &types[e->type];
    int32_t head[3];
    game_character_head(0, head);
    if (em_off && !(enemies[em_off - 1].state == EM_LATCH && enemies[em_off - 1].sub == 10))
        em_off = 0;
    if (e->sub < 9 && (em_off || p->dead))
        e->sub = 9;
    int shake = 0;
    switch (e->sub) {
    case 0:
        e->sub = 1;
        set_anim(e, SET_GAIT, 7, 0);
        e->em_ang = (int16_t)(((angle_between(p->x, p->z, e->x, e->z) - p->dir) & 32767) / 8);
        e->em_swing = 64 - (rnd() & 1) * 128;
        e->em_shake = (int16_t)((rnd() & 0x3F) + 390);
        e->em_spent = 0;
        /* fallthrough */
    case 1: {
        anim_step(e, NULL);
        embryo_round(e, p, p->x, p->z, 300);
        e->em_ang += e->em_swing;
        e->y -= 150;
        const ModelAnim *a = &t->model.anims[t->num_sets > 2 ? t->set_start[2] : 0]; // his hip as he stands
        int32_t hip = p->y + model_frame(&t->model, ANIM_FRAME(t->model.anim_pool[a->first]))->offset[1];
        if (abs(hip - (e->y - 300)) < 300)
            e->sub = 2;
        break;
    }
    case 2:
        e->sub = 3;
        e->timer = (rnd() & 0x1F) + 60;
        e->em_swing = 4;
        e->em_burst = 7;
        e->em_half = 8;
        /* fallthrough */
    case 3:
        anim_step(e, NULL);
        embryo_round(e, p, p->x, p->z, 300);
        if (e->timer-- == 0)
            e->sub = 4;
        e->y -= 3;
        e->em_ang += e->em_swing;
        e->em_swing += e->em_half;
        if (e->em_burst-- == 0) {
            e->em_burst = 15;
            e->em_half = -e->em_half;
        }
        shake = 1;
        break;
    case 4:
        e->sub = 5;
        e->timer = (rnd() & 0xF) + 15;
        if (rnd() & 1)
            sound_at(e, 1);
        e->em_half = 0;
        /* fallthrough */
    case 5:
        anim_step(e, NULL);
        if (e->timer >= 0 && e->timer-- == 0) {
            embryo_seize(e, p, 0);
            e->em_half = 5;
        }
        if (e->em_half && --e->em_half == 0)
            e->sub = 6;
        embryo_round(e, p, p->x, p->z, 300);
        shake = 1;
        break;
    case 6: { // to 0x200 beside his face
        int off = (832 - e->em_ang) & 0xFFF;
        if (off < 640)
            e->em_ang = 512;
        else
            e->em_ang += off <= 2048 ? 320 : -320;
        e->y -= 200;
        if (abs(head[1] - e->y) < 200 || e->y < head[1])
            e->sub = 7;
        embryo_round(e, p, p->x, p->z, 300);
        shake = 1;
        break;
    }
    case 7:
        set_anim(e, SET_GAIT, 8, 0);
        e->sub = 8;
        e->timer = (rnd() & 0xF) + 45;
        if (--e->hp < 0)
            e->em_spent = 1;
        if (game_player_damage(10) == 2) {
            e->sub = 11;
            credit_kill(e, 0);
            break;
        }
        /* fallthrough */
    case 8:
        anim_step(e, NULL);
        embryo_round(e, p, head[0], head[2], 350);
        if (e->timer-- == 0) {
            e->sub = 9;
            e->dir = (e->dir + 16384) & 32767;
        }
        if (!(e->timer & 3) && e->timer > 10)
            embryo_drops(e, 1, 1524);
        if (!(e->timer & 7))
            sound_at(e, noise[rnd() & 3]);
        break;
    case 9:
        e->sub = 10;
        e->vspeed = e->em_spent ? 300 : 100;
        e->speed = e->em_spent ? 200 : 120;
        e->timer = 0;
        set_anim(e, SET_GAIT, 3, 0);
        e->dir = (int16_t)((e->em_spent ? p->dir - (rnd() * 2 + 256) * 8 : e->dir + (2304 - (int)rnd() * 2) * 8) & 32767);
        if (!p->dead)
            embryo_seize(e, p, 2);
        em_off = (uint8_t)(i + 1);
        break;
    case 10:
        if (e->key == 1 && em_off == i + 1)
            em_off = 0;
        anim_step(e, NULL);
        embryo_move(e, i);
        e->y += e->vspeed;
        e->vspeed += e->timer++ * 15;
        if (e->y > e->floor_y) {
            e->y = e->floor_y;
            if (e->em_spent)
                embryo_die(e, 0, 0);
            else
                dog_enter(e, EM_WANDER);
        }
        break;
    case 11:
        set_anim(e, SET_GAIT, 15, 0);
        e->sub = 12;
        e->timer = 120;
        e->em_swing = 250;
        embryo_seize(e, p, 4);
        e->y -= 100;
        e->dark_parts = 0xC;
        e->em_scale = 4096;
        /* fallthrough */
    case 12: // head first, ever smaller
        e->em_scale -= 15;
        anim_step(e, NULL);
        embryo_round(e, p, head[0], head[2], e->em_swing);
        if (e->timer-- == 0)
            e->sub = 13;
        if (!(e->timer & 3)) {
            embryo_drops(e, 1, 3524);
            embryo_drops(e, 1, 1524);
            embryo_drops(e, 1, 1524);
            if (e->timer < 30)
                embryo_drops(e, 3, 2524);
        }
        if (!(e->timer & 7))
            sound_at(e, noise[rnd() & 3]);
        if (e->timer == 60) {
            grab.step = 6;
            e->dark_parts |= 2;
            sound_at(e, 4);
        }
        if (e->timer < 60) {
            e->em_swing -= 2;
            e->y += 5;
        }
        if (e->timer == 5) {
            embryo_drip(e, 1, 0x1F40, 2048);
            e->dark_parts = ~0u;
            sound_at(e, 4);
        }
        break;
    case 13:
        grab.step = 8;
        e->sub = 14;
        break;
    }
    if (!(p->noise & NOISE_WALK))
        e->em_tread = 0;
    else if (!e->em_tread--)
        e->em_tread = EM_TREAD - 1;
    if (shake) {
        // 0x800c77f2 & 2 is there when he starts to walk and when a foot comes down (0x80039ce0)
        int tread = (p->noise & NOISE_WALK) && e->em_tread == EM_TREAD - 1;
        e->em_shake -= ((p->pressed ? 1 : 0) + (tread ? 3 : 0)) * 16;
        if (e->em_shake < 0) {
            e->sub = 9;
            e->dir = (e->dir + 16384) & 32767;
        }
    }
}

static void embryo_tick(Enemy *e, int i, const EnemyTarget *p, uint32_t d)
{
    switch (e->state) {
    case EM_WANDER: // speed in bursts (30..120), steering by the zone path, now and then at Leon;
                    // Leon within 3000 and +-0x80: hops (2); after 20-51 ticks one time in two
                    // it stops (5), or lurks (7)
        if (embryo_squashed(e, p, d))
            break;
        if (d < 3000 && in_cone(e, p->x, p->z, 0x80) && !p->dead) {
            dog_enter(e, EM_HOP);
            break;
        }
        if (e->sub == 0) {
            e->sub = 1;
            set_anim(e, SET_GAIT, 0, 0);
            e->timer = (rnd() & 0x1F) + 20;
            e->em_burst = 0;
            e->turned = 0;
        }
        e->speed -= 10;
        if (e->speed < 30)
            e->speed = 30;
        if (e->speed > 120)
            e->speed -= 30;
        if (e->em_burst-- <= 0) {
            int n = (rnd() & 15) + 10;
            e->em_burst = n;
            e->em_half = n >> 1;
        }
        e->speed += e->em_half < e->em_burst ? e->em_burst * 3 : -20;
        {
            int32_t gx = e->has_goal ? e->goal_x : p->x, gz = e->has_goal ? e->goal_z : p->z;
            int side = turn_delta(e, gx, gz, 0x10);
            if ((rnd() & 3) == 0 && (rnd() & 1)) // now and then a little away from Leon
                turn_toward(e, p->x, p->z, -0x20);
            // the turn builds up: 4 more a tick (12 while it still turns the other way), and
            // it stays when the way is ahead (obj+0x15a): it squirms in curves
            if (side > 0) {
                e->turned += 4;
                if (e->turned < -0x40)
                    e->turned += 8;
            } else if (side < 0) {
                e->turned -= 4;
                if (e->turned > 0x40)
                    e->turned -= 8;
            }
            if (e->turned > 0x100)
                e->turned = 0x100;
            if (e->turned < -0x100)
                e->turned = -0x100;
            e->dir = (e->dir + e->turned * 8) & 32767;
        }
        anim_step(e, NULL);
        move_dir(e, i, e->em_was[0], e->speed); // it follows its head: where it faced 6 ticks ago
        if (--e->timer <= 0) {
            e->timer = (rnd() & 0x1F) + 20;
            if (rnd() & 1)
                dog_enter(e, (rnd() & 1) ? EM_LURK : EM_BACK);
        }
        break;
    case EM_HOP: // at Leon: up at -180, 200 faster (300 at most), turning 0x28; gravity 15 more each
                 // tick; within 700 of a free Leon: onto him (4); landed: 1, or 7 half the time
        if (e->sub == 0) {
            e->sub = 1;
            set_anim(e, SET_GAIT, 2, 0);
            e->vspeed = -180;
            e->speed = e->speed + 200 > 300 ? 300 : e->speed + 200;
            e->timer = 0;
            e->sub2 = 0;
        }
        turn_toward(e, p->x, p->z, 0x28);
        anim_step(e, NULL);
        embryo_move(e, i);
        e->y += e->vspeed;
        e->vspeed += e->timer * 15;
        e->timer++;
        if (e->vspeed > 0 && !e->sub2) {
            e->sub2 = 1;
            set_anim(e, SET_GAIT, 3, 0);
        }
        if (d < 700 && !p->dead && (p->can_grab || embryo_has_leon())) { // several may sit on him
            dog_enter(e, EM_LATCH);
            break;
        }
        if (e->y > e->floor_y) {
            e->y = e->floor_y;
            e->speed -= 150;
            dog_enter(e, (rnd() & 1) ? EM_LURK : EM_WANDER);
        }
        break;
    case EM_BACK: // turns to Leon (0x100) slowing down, watches him 30-61 ticks (turning 0x80 when
                  // he is out of +-0x200), then crawls on (1) or backs off: turning away, faster
        if (embryo_squashed(e, p, d))
            break;
        if (e->sub == 0) {
            e->sub = 1;
            set_anim(e, SET_GAIT, 1, 0);
            e->timer = 0;
        }
        anim_step(e, NULL);
        if (e->sub == 1) {
            turn_toward(e, p->x, p->z, 0x100);
            embryo_move(e, i);
            e->speed -= e->timer * 2;
            e->timer++;
            if (e->speed < 0) {
                e->sub = 2;
                e->speed = 0;
                e->timer = (rnd() & 0x1F) + 30;
                e->em_burst = 0;
            }
        } else if (e->sub == 2) {
            if (!in_cone(e, p->x, p->z, 0x200))
                e->em_burst = 1;
            if (in_cone(e, p->x, p->z, 0x20))
                e->em_burst = 0;
            if (e->em_burst)
                turn_toward(e, p->x, p->z, 0x80);
            if (e->timer-- == 0) {
                if (rnd() & 1) {
                    dog_enter(e, EM_WANDER);
                } else {
                    e->sub = 3;
                    set_anim(e, SET_GAIT, 0, 0);
                }
            }
        } else {
            embryo_move(e, i);
            turn_toward(e, p->x, p->z, -8);
            e->speed += 10;
            if (e->speed > 100) {
                e->speed = 100;
                dog_enter(e, EM_WANDER);
            }
        }
        break;
    case EM_LURK: // slows down turning 0x40 to Leon, waits 60-91 ticks; Leon within 2500: lunges
                  // (anim 13 by its root motion), then crawls on at 100 (80 when he stayed away)
        if (embryo_squashed(e, p, d))
            break;
        if (e->sub == 0) {
            e->sub = 1;
            set_anim(e, SET_GAIT, 0, 0);
            e->timer = 0;
        }
        if (e->sub == 1) {
            turn_toward(e, p->x, p->z, 0x40);
            anim_step(e, NULL);
            embryo_move(e, i);
            e->speed -= e->timer * 5;
            e->timer++;
            if (e->speed < 0) {
                e->speed = 0;
                e->sub = 2;
                e->timer = (rnd() & 0x1F) + 60;
            }
        } else if (e->sub == 2) {
            if (d < 2500 && !p->dead) {
                e->sub = 3;
                set_anim(e, SET_GAIT, 13, 0);
                turn_toward(e, p->x, p->z, 0x100);
                break;
            }
            anim_step(e, NULL);
            if (e->timer-- == 0) {
                e->speed = 80;
                dog_enter(e, EM_WANDER);
            }
        } else {
            int32_t fwd;
            int done = anim_step(e, &fwd);
            walk(e, i, fwd);
            if (done) {
                e->speed = 100;
                dog_enter(e, EM_WANDER);
            }
        }
        break;
    case EM_EMERGE:
        embryo_laid(e, p, d);
        break;
    case EM_LATCH:
        embryo_on_leon(e, i, p);
        break;
    case ST_DYING:
        embryo_melt(e, i);
        break;
    default:
        anim_step(e, NULL);
        break;
    }
    if (grab.enemy == i)
        embryo_leon(e);
}

// any hit: HP 1-3 against the weapons' damage (routine 2 does nothing; routine 3)
static void embryo_shot(Enemy *e, int weapon)
{
    if (e->hp < 0 && e->state < ST_DYING)
        embryo_die(e, 0, weapon);
}

// ---------------------------------------------------------------- G adult
// The G adult of room 303 (type 0x28, CDEMD0.EMS sector 0x7c3 at 0x80100000;
// init 0x80100504, routine 1 0x80100b0c: mode obj+0x10e - 0 its fight, 1 the
// scenes' -, states obj+5 by decisions 0x8010635c and actions 0x80106384).
// HP 600 (EASY 450). Its state 1 (0x80100d5c / 0x80100f7c) walks the zone path
// to Leon in its move 1, turning 16 (8 when slow) a frame, and decides:
//  - Leon outside +-1224 of its facing for more than 60 frames (counted while
//    outside +-1024) within 6000: state 2, its move 8, a turn about;
//  - the way 2000 ahead free, fewer than five embryos and no pause: state 6;
//  - Leon within +-824: under 3500 (no swipe pause, Leon free) state 3, under
//    2000 state 9.
// State 3 (0x80101200), move 4: turns to Leon at 8 on keys 6-29 (more than
// 4500 away or outside +-1224: back to 1, 15 frames without a swipe), keeps
// its facing + 512 on him (4 a frame, 32 on keys 54-75) and hits on keys 54-75
// when part 12 is within 800 of him or part 10 within 1000: 30 (x1.5) and a
// hurt reaction, sound 6, blood at part 12. At the end it faces 1024 further.
// State 6 (0x80101770), move 5 for 120 frames: lays an embryo (0x8001a8b0 type
// 0x27, variant 2) at part 4 at once, at frame 100 another and at 90 one more
// half the time; then 300 + rand frames without laying (half as long with
// fewer than four out), and Leon within 4000: state 3.
// State 9 (0x801030dc): backs off (move 1 backward, 10 a frame) for 130-161
// frames; then state 3 as from state 1, 2 when Leon is behind it, or 1 beyond
// 3500. States 2, 3, 6 cannot be stopped by a hit (obj+0x222).
// Hits (routine 2, 0x80103d34): the weapon's points (table 0x80106634, second byte) come
// off a count of 6 (never under 1); at 1 with Leon within +-450 of its facing
// - 574 it is 0 and it reels (0x80104220): move 2, then move 9 for 180 frames
// stumbling about, moves 11 and 3; an arm comes off, melts and grows again (0x80104600).
// Any other hit: it twitches (table 0x801063ac: move 6; acid, Spark Shot and rocket 0x80104f5c,
// move 10 after it). Dying in its turn (state 2) it lives on at 0 HP; dead: move 7, then it
// melts in moves 14 - 16 and leaves embryos (0x801052a8).
#define GA_GROW 10              // state 8
#define GA_WALK 15
#define GA_TURN 16
#define GA_SWIPE 17
#define GA_LAY 18
#define GA_BACK 19
#define GA_REEL 13
#define GA_TWITCH 12
#define GA_SAC 1                // the part that is left of it
#define GA_ARM 9                // the arm that comes off: this part and the three after it
enum { GAG_BODY = 1, GAG_16Y = 2, GAG_16X = 4, GAG_18Y = 8, GAG_BREATH = 0x20 }; // bk.step, what has grown: obj+0x21e
static void ga_shape(Enemy *e);
static const uint8_t ga_weapon_points[19] = { 0, 3, 1, 1, 1, 3, 3, 2, 2, 0, 0, 0, 0, 1, 0, 0, 0, 0, 0 };
static int ga_weapon, ga_low;   // the weapon of the hit g_adult_shot is told of; from near at its legs
static int32_t ga_leon_x, ga_leon_z; // Leon at the last tick (a hit comes between ticks)

static int is_g_adult(const Enemy *e) { return types[e->type].type == TYPE_G_ADULT && e->ga_fight; }

static int embryos_out(void)
{
    int n = 0;
    for (int k = 0; k < MAX_ENEMIES; k++)
        if (enemies[k].active && types[enemies[k].type].type == TYPE_G_EMBRYO && enemies[k].state < ST_DYING &&
            !enemies[k].hidden)
            n++;
    return n;
}

static Enemy *ga_embryo(const Enemy *e, int variant, int32_t x, int32_t z, int16_t dir_re2) // FUN_8001a8b0
{
    for (int k = 0; k < PARTNER_SLOT; k++)
        if (!enemies[k].active) {
            enemy_spawn(k, TYPE_G_EMBRYO, variant, 0, x, e->floor_y, z, dir_re2);
            enemies[k].em_owner = (int8_t)(e - enemies + 1);
            return &enemies[k];
        }
    return NULL;
}

static void ga_lay_one(const Enemy *e, int16_t dir_re2)
{
    int32_t x, y, z;
    bone_point(e, 4, NULL, &x, &y, &z);
    Enemy *o = ga_embryo(e, 2, x, z, dir_re2);
    if (o)
        o->y = y; // its floor stays the adult's
}

// An effect at a part, off by up to jitter each way (and up), turned dir from its facing
static void ga_effect(Enemy *e, int part, int id, int sub, int size, int jitter, int up, int dir)
{
    int32_t x, y, z, at[3] = { 0, -up, 0 };
    for (int k = 0; k < 3 && jitter; k++)
        at[k] += jitter - (int)rnd() * jitter / 128;
    if (!e->pose_valid)
        update_pose(e);
    bone_point(e, part, at, &x, &y, &z);
    game_enemy_effect(id, sub, x, y, z, size / 64, (e->dir / 8 + dir) & 0xFFF);
}

typedef struct { uint8_t part, fire; uint16_t size; } GaFx; // fire: effect 5:4, else the acid's 4:0xf
static void ga_effects(Enemy *e, const GaFx *f, int n)
{
    for (; n--; f++)
        ga_effect(e, f->part, f->fire ? 5 : 4, f->fire ? 4 : 0x0F, f->size + rnd() * 4, 0, 0, 0);
}
static const GaFx ga_acid[4] = { { 2, 0, 6096 }, { 0, 0, 8096 }, { 5, 0, 4096 }, { 16, 0, 4096 } }; // 0x801032e0

static void ga_smoke(Enemy *e) // 0x801036c4: the Spark Shot
{
    static const struct { uint8_t part, up; uint16_t size; } at[7] = { { 0, 1, 6096 }, { 0, 0, 6096 }, { 1, 1, 7096 },
        { 1, 0, 7096 }, { 9, 0, 5096 }, { 5, 0, 5096 }, { 3, 0, 5096 } };
    for (int k = 0; k < 7; k++)
        ga_effect(e, at[k].part, 6, 0, at[k].size + rnd() * 8, 128, at[k].up ? 1000 : 0, 0);
}

static void ga_weapon_fx(Enemy *e, int weapon) // 0x80104050 and, dead, 0x801053b0
{
    static const GaFx fire[4] = { { 2, 1, 8096 }, { 0, 1, 8096 }, { 5, 1, 6096 }, { 16, 1, 6096 } }; // 0x8010320c
    static const GaFx grenade[6] = { { 2, 1, 8096 }, { 0, 1, 5096 }, { 16, 1, 4096 }, { 2, 0, 4096 }, { 0, 0, 4096 },
                                     { 13, 0, 3096 } }; // 0x801033b4
    static const GaFx rocket[11] = { { 2, 1, 13096 }, { 0, 1, 15960 }, { 16, 1, 13096 }, { 10, 1, 10096 }, { 3, 1, 6096 },
                                     { 9, 1, 10096 }, { 5, 1, 10096 }, { 2, 0, 6096 }, { 0, 0, 6096 }, { 13, 0, 6096 },
                                     { 9, 0, 6096 } }; // 0x801034d8
    if (weapon == 0x09)
        ga_effects(e, grenade, 6);
    else if (weapon == 0x11)
        ga_effects(e, rocket, 11);
    else if (weapon == 0x0A || (weapon == 0x10 && !e->ga_flames))
        ga_effects(e, fire, 4);
    else if (weapon == 0x0B)
        ga_effects(e, ga_acid, 4);
    else if (weapon == 0x0E) {
        ga_smoke(e);
        ga_effects(e, ga_acid, 2);
    }
    if (weapon == 0x10 && !e->ga_flames)
        e->ga_flames = 45;
    if ((weapon == 5 || weapon == 6) && !e->ga_spray) {
        e->ga_spray = 1;
        e->ga_spray_dir = (int16_t)(angle_to(e, leon_x, leon_z) / 8);
    }
}

// The magnums' blood out behind it (0x80103988): 16 sprays in 4 ticks, 200 apart, smaller and smaller
static void ga_spray_tick(Enemy *e)
{
    int32_t x, y, z;
    if (!e->ga_spray)
        return;
    if (!e->pose_valid)
        update_pose(e);
    bone_point(e, 0, NULL, &x, &y, &z);
    for (int k = 0; k < 4; k++) {
        int n = e->ga_spray - 1, out = -200 - 200 * n;
        int32_t ex = e->x + ((out * cosLerp(e->ga_spray_dir * 8)) >> 12), ez = e->z - ((out * sinLerp(e->ga_spray_dir * 8)) >> 12);
        if (k & 1) {
            ex -= (int)rnd() - 128;
            ez -= (int)rnd() - 128;
        }
        game_enemy_effect(0, k & 1 ? 9 - (rnd() & 1) : 9, ex, y, ez, (4224 - (int)rnd() - 160 * n) / 64, e->ga_spray_dir);
        if (n == 1)
            game_enemy_effect(0, 0x0A, ex, y, ez, 0x1000 / 64, (e->ga_spray_dir + 2048) & 0xFFF);
        e->ga_spray++;
    }
    if (e->ga_spray > 16)
        e->ga_spray = 0;
}

// The arm that came off (0x80104600): it falls, bounces four times, melts into the floor; when
// it has reeled long enough a new one grows, part after part.
static void ga_arm_tick(Enemy *e, int i)
{
    Piece *pc = &pieces[i];
    if (e->ga_arm == 1 && pc->on) {
        if (!pc->landed) {
            if (pc->drop_ticks < 90 && !(++pc->drop_ticks & 3)) {
                int32_t x, y, z;
                bone_point(e, GA_ARM, NULL, &x, &y, &z);
                ga_effect(e, GA_ARM, 0, 8, 4096 + rnd() * 8, 64, 0, -1024); // the stump ...
                game_enemy_effect(0, 8, pc->x + x - e->x, y + pc->drop, pc->z + z - e->z, (4096 + rnd() * 8) / 64, 0);
            }
            return;
        }
        if (!pc->flat[0])
            pc->flat[0] = pc->flat[1] = 4096;
        pc->flat[0] += 20;
        pc->flat[1] -= 40;
        pc->drop += 2;
        if (pc->flat[1] < 40)
            pc->on = 0;
    }
    if (e->ga_arm < 2)
        return;
    if (!(++e->ga_arm_ticks & 3)) {
        ga_effect(e, GA_ARM, 0, 8, 3096 + rnd() * 8, 128, 0, -1024);
        ga_effect(e, GA_ARM, 0, 0x11, 2096 + rnd() * 8, 128, 0, -1024);
    }
    e->ga_grow += e->ga_arm_ticks & 1 ? 360 : 120;
    if (e->ga_grow > 4096) {
        e->hide_bones &= (uint16_t)~(1u << (7 + e->ga_arm));
        e->ga_grow = 1;
        if (++e->ga_arm == 6)
            e->ga_arm = 0;
        if (e->ga_arm == 0)
            e->ga_grow = 0;
    }
    if (e->ga_arm)
        e->hide_bones &= (uint16_t)~(1u << (7 + e->ga_arm));
}

static void ga_enter(Enemy *e, int state, int anim)
{
    dog_enter(e, state);
    set_anim(e, SET_GAIT, anim, 0);
}

// The init (0x80100504): variant 1 walks at once; 0 lies as the sac the embryo has become, the
// other parts drawn into it (part + 0x8c, flags 0x400 / 0x800), and grows when the script says so.
static void ga_scale(int first, int last, int x, int y, int z)
{
    for (int part = first; part <= last; part++) {
        bk.scale[part][0] = (int16_t)x;
        bk.scale[part][1] = (int16_t)y;
        bk.scale[part][2] = (int16_t)z;
        bk.scaled |= 1u << part;
    }
}

static void ga_whole(uint32_t parts) // their flags 0xc00 go
{
    bk.scaled &= ~parts;
    bk.hung &= ~parts;
}

static void ga_spawn(Enemy *e)
{
    bk_reset();
    e->floor_y = (e->y - 900) / 1800 * 1800; // the scene has it hang above the floor for the picture
    if ((e->flags & 0xFFF) == 1) {
        bk.step = GAG_BREATH;
        ga_enter(e, GA_WALK, 1);
        return;
    }
    e->flags |= EF_HOLD;
    bk.w[0] = 4096;
    ga_scale(2, 3, 0, 4096, 4096);
    ga_scale(4, 4, 512, 4096, 4096);
    ga_scale(9, 15, 4096, 0, 4096);
    ga_scale(16, 17, 1024, 3072, 1024);
    ga_scale(18, 22, 2048, 3072, 2048);
    bk.hung = 0x7EDC18;         // 3, 4, 10-12, 14, 15, 17-22
    bk.hidden = 0xE010;         // 4, 13-15 for now
    bk.tinted = 0x3FE14;        // 2, 4, 9-17
    for (int part = 0; part < 18; part++) {
        bk.tint[part][0] = bk.tint[part][2] = 0x60;
        bk.tint[part][1] = 0x80;
    }
    ga_enter(e, GA_GROW, 12);
    ga_shape(e);
}

// The body (part 1, FUN_80048298 / FUN_800485d0): shape 1 the sac it grows out of, 2 what is left of
// it dead. From its birth on it breathes (0x801002a8, table 0x80106308).
static void ga_shape(Enemy *e)
{
    static const int8_t breath[64] = { 12, 23, 35, 43, 51, 60, 66, 71, 75, 79, 82, 86, 89, 92, 94, 96, 97, 98, 99, 100, 99, 98,
        97, 96, 94, 92, 89, 87, 85, 83, 80, 78, 75, 72, 68, 65, 62, 58, 54, 49, 44, 39, 34, 29, 24, 19, 13, 7, 0, -6, -15, -11,
        -26, -30, -32, -34, -35, -35, -34, -31, -25, -20, -10, 0 };
    int w = bk.w[0];
    if (bk.step & GAG_BREATH)
        w -= breath[bk.breath++ & 63] * 5;
    shape_set(e, GA_SAC, 1, w);
    shape_set(e, GA_SAC, 2, e->ga_sac < 0 ? 0 : e->ga_sac);
    shape_place_all(e, GA_SAC);
}

static void ga_own_colour(int first, int last) // a step back from 60 80 60
{
    for (int part = first; part <= last; part++)
        if (bk.tinted >> part & 1) {
            bk.tint[part][2] = ++bk.tint[part][0];
            if (bk.tint[part][0] >= 0x80)
                bk.tinted &= ~(1u << part);
        }
}

// Blood at a part, sub 8 or (any) one of 8 and 0x10; at NULL: up to 64 off each way
static void ga_drip(Enemy *e, int part, int any, int size, const int32_t *at)
{
    int32_t x, y, z, near[3];
    for (int k = 0; k < 3 && !at; k++)
        near[k] = 64 - (rnd() & 0x7F);
    bone_point(e, part, at ? at : near, &x, &y, &z);
    game_enemy_effect(0, any && (rnd() & 1) ? 0x10 : 8, x, y, z, size / 64, rnd() << 4);
}

static void ga_drip_body(Enemy *e, int sub, int size)
{
    int32_t x, y, z, at[3] = { 1012 - (int)rnd() * 4, -200, 512 - (int)rnd() * 4 };
    bone_point(e, GA_SAC, at, &x, &y, &z);
    game_enemy_effect(0, sub, x, y, z, size / 64, rnd() << 4);
}

// State 8 (0x80101c10): twitches five times when the script sets member 0x17, then its sac shrinks to
// the body in beats and the limbs grow out of it with them, legs and neck last
static void ga_grow_tick(Enemy *e)
{
    static const int8_t pulse[32] = { 5, 14, 26, 37, 44, 48, 50, 48, 45, 40, 33, 26, 19, 14, 7, 0, -5, -10, -15, -19, -23, -26,
        -28, -30, -29, -27, -23, -19, -16, -11, -6, -1 }; // 0x80100004
    int16_t (*sc)[3] = bk.scale;
    switch (e->sub) {
    case 0:                     // 0x80101d04
        e->ga_count = 0;
        bk.b = (rnd() & 7) + 7;
        bk.a = 5;
        if (e->trigger & 1)
            e->sub = 1;
        break;
    case 1:
        if (bk.b-- == 0) {
            e->sub = 2;
            sound_at(e, 8);
        }
        break;
    case 2:
        if (anim_step(e, NULL)) {
            e->sub = 1;
            bk.b = (rnd() & 7) + 7;
            if (bk.a-- == 0) {
                e->sub = 3;
                bk.b = 120;
                bk.a = 0;
                sound_at(e, 9);
            }
        }
        break;
    case 3:                     // the blend held at 48 of 64: it only trembles
        anim_step(e, NULL);
        e->pose_blend = 6;
        e->ga_count++;
        if (bk.b-- == 0) {
            set_anim(e, SET_GAIT, 13, 0);
            e->sub = 4;
            e->timer = 63;
        }
        break;
    case 4:                     // gets up, eased in over 63 ticks
        e->sub += anim_step(e, NULL);
        e->pose_blend = (uint8_t)((e->timer + 7) / 8);
        if (e->timer)
            e->timer--;
        e->ga_count++;
        break;
    default:                    // 0x80101fac
        bk.w[0] = 0;
        bk.scaled = bk.hung = bk.hidden = bk.tinted = 0;
        e->flags &= ~EF_HOLD;
        ga_enter(e, GA_WALK, 1);
        return;
    }
    int n = e->ga_count, odd = n & 1;
    if (!e->pose_valid)
        update_pose(e);
    if (n >= 2 && n < 15) {
        ga_drip_body(e, 8, 6096 + rnd() * 8);
        ga_drip_body(e, 0x10, 6096 + rnd() * 8);
    }
    if (n < 2)
        return;
    if (!(bk.step & GAG_BODY)) {
        bk.w[0] -= pulse[bk.a] * 3;
        bk.a = (bk.a + 1) & 31;
        if (bk.w[0] < 0) {
            bk.w[0] = 0;
            bk.step |= GAG_BODY | GAG_BREATH;
        }
        if (!(bk.a & 1))
            ga_drip_body(e, rnd() & 1 ? 0x10 : 8, 3096 + rnd() * 8);
    }
    int beat = pulse[bk.a] * 3, often = bk.a < 15 || !(n & 7); // the count stands once the body has its shape
    if (n >= 231) {             // the head: 2, 3, 4
        if (sc[4][0] < 4096) {
            sc[4][0] += odd ? 90 : -10;
            ga_own_colour(2, 2);
            ga_own_colour(4, 4);
        } else {
            ga_whole(1u << 4);
        }
    }
    if (n >= 161) {
        bk.hidden &= ~(1u << 4);
        if (sc[2][0] < 4096) {
            const int32_t under[3] = { 64 - (rnd() & 0x7F), 64, 64 - (rnd() & 0x7F) }, over[3] = { under[0], -64, under[2] };
            sc[2][0] += odd ? 80 : 10;
            sc[3][0] += odd ? 80 : 10;
            ga_drip(e, 2, 0, 4096 + rnd() * 4, under);
            ga_drip(e, 2, 1, 3096 + rnd() * 4, over);
        } else {
            ga_whole(3u << 2);
            if (!(n & 7))
                ga_drip(e, 2, 1, 3096 + rnd() * 4, NULL);
        }
    }
    if (n >= 101) {             // the arm with the claw: 9-12
        if (sc[9][1] < 4096) {
            for (int part = 9; part < 13; part++)
                sc[part][1] += beat;
        } else {
            ga_whole(0xFu << 9);
            ga_own_colour(9, 12);
        }
        if (often)
            ga_drip(e, 9, 0, 2096 + rnd() * 8, NULL);
    }
    if (n >= 61) {              // a leg: 13-15
        bk.hidden &= ~(7u << 13);
        if (sc[13][1] < 4096) {
            for (int part = 13; part < 16; part++)
                sc[part][1] += odd ? 100 : 20;
        } else {
            ga_whole(7u << 13);
            ga_own_colour(13, 15);
        }
    }
    if (sc[16][1] < 4096 && !(bk.step & GAG_16Y)) { // the other: 16, 17 and what hangs on them, 18-22
        sc[16][1] += beat;
        sc[17][1] += beat;
        ga_drip(e, 16, 1, 3096 + rnd() * 8, NULL);
    } else {
        bk.step |= GAG_16Y;
        sc[16][1] = sc[17][1] = 4096;
        if (n >= 201)
            ga_own_colour(16, 17);
    }
    if (sc[16][0] < 4096 && !(bk.step & GAG_16X)) {
        for (int part = 16; part < 18; part++) {
            sc[part][0] += beat;
            sc[part][2] += beat;
        }
    } else {
        bk.step |= GAG_16X;
        sc[16][0] = sc[16][2] = sc[17][0] = sc[17][2] = 4096;
        ga_whole(3u << 16);
    }
    if (sc[18][1] < 4096 && !(bk.step & GAG_18Y)) {
        for (int part = 18; part < 23; part++)
            sc[part][1] += beat;
    } else {
        bk.step |= GAG_18Y;
        for (int part = 18; part < 23; part++)
            sc[part][1] = 4096;
        ga_whole(0x1Fu << 18);
    }
    for (int part = 18; part < 23; part++) {
        int by = !odd ? 10 : part == 18 ? 30 : 20;
        sc[part][0] = (int16_t)(sc[part][0] + by < 4096 ? sc[part][0] + by : 4096);
        sc[part][2] = sc[part][0];
    }
}

// turns its facing + off (RE2 units) toward Leon by up to rate
static void ga_aim(Enemy *e, const EnemyTarget *p, int off, int rate)
{
    Enemy v = *e;
    v.dir = (e->dir + off * 8) & 32767;
    e->dir = (e->dir + turn_delta(&v, p->x, p->z, rate)) & 32767;
}

static int ga_part_near(const Enemy *e, const EnemyTarget *p, int part, int range)
{
    int32_t x, y, z;
    bone_point(e, part, NULL, &x, &y, &z);
    int64_t dx = p->x - x, dz = p->z - z;
    return dx * dx + dz * dz < (int64_t)range * range;
}

static void ga_decide(Enemy *e, const EnemyTarget *p, uint32_t d, int from_back)
{
    int front = in_cone(e, p->x, p->z, 824);
    if (!in_cone(e, p->x, p->z, 1024))
        e->ga_behind += from_back ? 2 : 1;
    if (!in_cone(e, p->x, p->z, from_back ? 1524 : 1224) && d < (from_back ? 5000u : 6000u) &&
        e->ga_behind > (from_back ? 90 : 60)) {
        ga_enter(e, GA_TURN, 8);
        return;
    }
    if (!from_back && !e->ga_lay_cd && embryos_out() < 5) {
        int32_t ax = e->x + ((2000 * cosLerp(e->dir)) >> 12), az = e->z - ((2000 * sinLerp(e->dir)) >> 12);
        if (!game_blocked(e->x, e->z, ax, az, e->floor_y)) {
            ga_enter(e, GA_LAY, 5);
            return;
        }
    }
    if (!front) {
        if (from_back && d > 3500)
            ga_enter(e, GA_WALK, 1);
        return;
    }
    if (d < 3500 && p->can_grab && !e->ga_lock && (!from_back || e->ga_count < 30)) {
        ga_enter(e, GA_SWIPE, 4);
        return;
    }
    if (from_back && d > 3500)
        ga_enter(e, GA_WALK, 1);
    else if (!from_back && d < 2000)
        ga_enter(e, GA_BACK, 1);
}

static void g_adult_tick(Enemy *e, int i, const EnemyTarget *p, uint32_t d)
{
    int32_t fwd = 0;
    if (e->state == GA_GROW) {
        ga_grow_tick(e);
        return;
    }
    ga_leon_x = p->x;
    ga_leon_z = p->z;
    if (e->ga_lay_cd)
        e->ga_lay_cd--;
    if (e->ga_lock)
        e->ga_lock--;
    if (e->ga_busy)
        e->ga_busy--;
    if (e->ga_flames)
        e->ga_flames--;
    ga_spray_tick(e);
    ga_arm_tick(e, i);
    switch (e->state) {
    case GA_WALK: {
        anim_step(e, &fwd);
        int rate = fwd >= 16 ? 16 : fwd >= 11 ? 8 : 0;
        if (rate)
            e->dir = (e->dir + turn_delta(e, e->has_goal ? e->goal_x : p->x, e->has_goal ? e->goal_z : p->z, rate)) &
                     32767;
        if (fwd > 0)
            move_dir(e, i, e->dir, fwd);
        if (!p->dead)
            ga_decide(e, p, d, 0);
        break;
    }
    case GA_TURN: // turns away from Leon, then about
        e->ga_busy = 2;
        if (e->sub == 0) {
            e->sub = 1;
            e->ga_behind = 0;
        }
        e->dir = (e->dir + turn_delta(e, p->x, p->z, -32)) & 32767;
        if (anim_step(e, &fwd)) {
            e->dir = (e->dir + 2048 * 8) & 32767;
            ga_enter(e, GA_WALK, 1);
        } else if (fwd > 0) {
            move_dir(e, i, e->dir, fwd);
        }
        break;
    case GA_SWIPE: {
        e->ga_busy = 2;
        e->ga_lock = 15;
        if (e->sub == 0) {
            e->sub = 1;
            e->ga_hit = 0;
            sound_at(e, 3);
        }
        int done = anim_step(e, &fwd);
        if (fwd > 0)
            move_dir(e, i, e->dir, fwd);
        if (done) {
            e->dir = (e->dir + 1024 * 8) & 32767;
            e->dir = (e->dir + turn_delta(e, p->x, p->z, 16)) & 32767;
            ga_enter(e, GA_WALK, 1);
            break;
        }
        if (e->key >= 6 && e->key < 30) {
            e->dir = (e->dir + turn_delta(e, p->x, p->z, 8)) & 32767;
            if (d > 4500 || !in_cone(e, p->x, p->z, 1224)) {
                ga_enter(e, GA_WALK, 1);
                e->ga_lock = 15;
                break;
            }
        }
        if (e->ga_hit > 1) // Leon's blood drips off its claw (0x80101574)
            ga_effect(e, 12, 0, 1, 2072 + (--e->ga_hit - 1) * 200, 0, 0, 0);
        int window = e->key >= 54 && e->key < 76;
        ga_aim(e, p, 512, window ? 32 : 4);
        if (window && !e->ga_hit && p->can_grab && (ga_part_near(e, p, 12, 800) || ga_part_near(e, p, 10, 1000))) {
            e->ga_hit = 5;
            sound_at(e, 6);
            game_blood(0, p->x, p->y - 1400, p->z, e->dir, 30, p->y);
            // 0x80105bdc: one of two whole moves, by the side of him it stands on
            int side = ((angle_to(e, p->x, p->z) + 16384 - p->dir) & 32767) < 16384;
            const EnemyType *t = &types[e->type];
            if (game_player_damage(30) == 2)
                game_player_killed();
            else if (t->num_sets > SET_PLAYER)
                game_player_struck(&t->model, t->set_start[SET_PLAYER] + side, side);
            else
                game_player_hurt(1);
        }
        break;
    }
    case GA_LAY: {
        e->ga_busy = 2;
        if (e->sub == 0) {
            e->sub = 1;
            e->ga_count = 120;
            ga_lay_one(e, (int16_t)(e->dir / 8 - ((int)rnd() - 128)));
        }
        anim_step(e, NULL);
        if (embryos_out() < 5) {
            if (e->ga_count == 100)
                ga_lay_one(e, (int16_t)(e->dir / 8 - (int)rnd() + 2176));
            else if (e->ga_count == 90 && (rnd() & 1))
                ga_lay_one(e, (int16_t)(e->dir / 8 - (int)rnd() + 1152));
        }
        if (e->ga_count < 60 && !(e->ga_count & 15)) { // 0x80101a40: smoke
            int32_t x, y, z, at[3] = { 128 - (int)rnd(), 0, 128 - (int)rnd() };
            bone_point(e, 4, at, &x, &y, &z);
            game_enemy_effect(0, 0x15, x, y, z, 0x1000 / 64, e->dir / 8);
        }
        if (e->ga_count-- <= 0) {
            int cd = (int)rnd() + 300;
            e->ga_lay_cd = embryos_out() < 4 ? cd / 2 : cd;
            if (d < 4000 && p->can_grab)
                ga_enter(e, GA_SWIPE, 4);
            else
                ga_enter(e, GA_WALK, 1);
        }
        break;
    }
    case GA_BACK: { // its walk backward, 10 a frame
        if (e->sub == 0) {
            e->sub = 1;
            e->ga_count = 130 + (rnd() & 31);
        }
        const ModelAnim *a = &anim_model(e)->anims[e->anim];
        if (a->count)
            e->key = (e->key + a->count - 1) % a->count;
        move_dir(e, i, (e->dir + 16384) & 32767, 10);
        if (e->ga_count-- <= 0) {
            ga_enter(e, GA_WALK, 1);
            break;
        }
        if (!p->dead)
            ga_decide(e, p, d, 1);
        break;
    }
    case GA_REEL: // 0x80104220
        e->ga_busy = 82;
        if (e->sub == 0) { // its move 2, then 9 for 180 frames
            e->sub = 1;
            if (!e->ga_arm) {
                Piece *pc = drop_parts(e, part_mask(&types[e->type].model, GA_ARM), 0, 0, -100, 30);
                pc->half = 1;
                pc->bounces = 4;
                e->ga_arm = 1;
            }
        }
        if (e->sub == 1) {
            int done = anim_step(e, &fwd);
            move_dir(e, i, e->dir, fwd);
            if (done) {
                set_anim(e, SET_GAIT, 9, 0);
                e->sub = 2;
                e->ga_count = 180;
                e->timer = 0;
            }
            break;
        }
        if (e->sub > 2) { // moves 11 and 3, then on
            if (anim_step(e, NULL)) {
                if (e->sub == 3) {
                    set_anim(e, SET_GAIT, 3, 0);
                    e->sub = 4;
                } else {
                    e->ga_meter = 6;
                    ga_enter(e, GA_WALK, 1);
                }
            }
            break;
        }
        anim_step(e, NULL);
        if (e->timer-- == 0) { // stumbling about, another way every one or two ticks
            e->timer = 1 + (rnd() & 1);
            e->dir = (e->dir + (32 - (int)(rnd() & 63)) * 8) & 32767;
            e->ga_sway[0] = 16 - (int)(rnd() & 31);
            e->ga_sway[1] = 16 - (int)(rnd() & 31);
        }
        move_dir(e, i, 0, e->ga_sway[0]);
        move_dir(e, i, 24576, e->ga_sway[1]);
        if (!(e->ga_count & 3)) // the stump bleeds
            ga_effect(e, GA_ARM, 0, 9, 4096 + rnd() * 8, 64, 0, -1024);
        if (e->ga_count-- <= 0) {
            set_anim(e, SET_GAIT, 11, 0);
            e->sub = 3;
            if (e->ga_arm == 1) {
                pieces[i].on = 0;
                e->ga_arm = 2;
                e->ga_grow = 1;
                e->ga_arm_ticks = 0;
            }
        }
        break;
    case GA_TWITCH: // 0x80104d90, and 0x80104f5c
        e->ga_busy = 2;
        if (ga_weapon == 0x0E && e->sub == 0 && e->ga_heavy && !(e->key & 3))
            ga_smoke(e);
        if (e->sub == 0) {
            int done = anim_step(e, &fwd);
            move_dir(e, i, e->dir, fwd);
            if (!done)
                break;
            if (e->ga_heavy) {
                static const GaFx after[4] = { { 9, 0, 6096 }, { 13, 0, 8096 }, { 3, 0, 4096 }, { 1, 0, 4096 } };
                ga_effects(e, after, 4);
                if (ga_weapon == 0x0E) {
                    ga_smoke(e);
                    ga_effects(e, ga_acid, 2);
                }
                set_anim(e, SET_GAIT, 10, 0);
                e->sub = 1;
                break;
            }
        } else {
            int done = anim_step(e, &fwd);
            move_dir(e, i, e->dir, fwd);
            if (!done)
                break;
        }
        ga_enter(e, GA_WALK, 1);
        break;
    case ST_DYING: { // 0x801052a8
        static const int8_t pulse[8] = { 31, 40, 22, -20, -30, 10, 22, 0 }; // 0x8010009c
        Shadow *sh = &shadows[i];
        if (e->sub == 0) {
            set_anim(e, SET_GAIT, 7, e->ga_grow || e->ga_arm ? 50 : 0);
            sound_at(e, 2);
            e->sub = 1;
        }
        if (e->sub == 3) { // 0x80105ab4
            if (e->ga_pulse_wait-- <= 0) {
                e->ga_pulse_wait = (rnd() & 63) + 16;
                e->ga_pulse = 0;
            } else if (e->ga_pulse >= 0) {
                e->ga_sac = 4096 + pulse[e->ga_pulse] * 3;
                e->ga_pulse = e->ga_pulse < 7 ? e->ga_pulse + 1 : -1;
            }
            if (e->ga_count-- <= 0)
                e->state = ST_DEAD;
            break;
        }
        int done = anim_step(e, &fwd);
        if (e->sub == 1) {
            move_dir(e, i, e->dir, fwd);
            if (done) {
                set_anim(e, SET_GAIT, 14, 0);
                sound_at(e, 12);
                e->sub = 2;
                e->ga_count = 0;
                e->ga_sac = 0;
                e->ga_pulse = -1;
                e->ga_pulse_wait = (rnd() & 31) + 8;
                e->flat[0] = e->flat[1] = 4096;
                e->flat_world = 1;
            }
            break;
        }
        if (e->ga_count == 60 || e->ga_count == 120)
            set_anim(e, SET_GAIT, e->ga_count == 60 ? 15 : 16, 0);
        if (e->flat[1] > 20) {
            e->flat[1] -= 7;
            e->flat[0] -= 4;
        }
        if (sh->w && sh->rgb[1] > 0x10) { // its shadow turns into its blood
            sh->w += 5;
            sh->h += 5;
            sh->rgb[0]++;
            sh->rgb[1]--;
            sh->rgb[2]++;
        }
        e->ga_sac += 10;
        if (e->ga_pulse_wait-- <= 0) {
            e->ga_pulse_wait = (rnd() & 31) + 12;
            e->ga_pulse = 0;
        } else if (e->ga_pulse >= 0) {
            e->ga_sac -= pulse[e->ga_pulse] * 2;
            e->ga_pulse = e->ga_pulse < 7 ? e->ga_pulse + 1 : -1;
        }
        if (e->ga_count % 3 == 0) {
            int32_t x, y, z, at[3] = { 1024 - (int)rnd() * 8, -200, 1024 - (int)rnd() * 8 };
            bone_point(e, 1, at, &x, &y, &z);
            game_enemy_effect(0, 9, x, y, z, (2096 + rnd() * 8) / 64, rnd() * 16);
        }
        e->ga_count++;
        if (e->ga_sac > 4096) { // gone, and embryos crawl out, up to four with those about (0x80105a00)
            for (int n = 4 - embryos_out(); n > 0; n--)
                ga_embryo(e, 3, e->x, e->z, (int16_t)(rnd() << 4));
            e->ga_sac = 4096;
            e->dark_parts = ~(1u << GA_SAC); // one part stays, a sac that beats for 500 ticks more
            e->ga_count = 500;
            e->ga_pulse = 0;
            e->sub = 3;
        }
        break;
    }
    default:
        anim_step(e, NULL);
        break;
    }
}

static void g_adult_shot(Enemy *e)
{
    int w = ga_weapon > 0 && ga_weapon < 19 ? ga_weapon : 2;
    if (e->hp < 0) {
        if (e->state == GA_TURN) { // 0x8010525c: not while it turns about
            e->hp = 0;
            return;
        }
        ga_weapon_fx(e, w);
        e->ga_grow = 0; // an arm that was off stays off
        if (e->ga_arm > 1)
            e->hide_bones |= part_mask(&types[e->type].model, GA_ARM);
        dog_enter(e, ST_DYING);
        return;
    }
    sound_at(e, 5);
    if (w != 0x10) { // its blood, 800 before part 1 towards Leon (0x80103e04)
        // the first byte of 0x80106634; from 4 on a second splash
        static const uint8_t force[19] = { 0, 2, 2, 2, 2, 10, 15, 4, 6, 16, 16, 20, 6, 2, 16, 1, 4, 20, 2 };
        int32_t x, y, z;
        int a = angle_to(e, leon_x, leon_z), out = ga_low ? 500 : 800;
        if (!e->pose_valid)
            update_pose(e);
        bone_point(e, 1, NULL, &x, &y, &z);
        x += (out * cosLerp(a)) >> 12;
        z -= (out * sinLerp(a)) >> 12;
        y += ga_low ? 200 : 128 - (int)rnd();
        game_enemy_effect(0, 9, x, y, z, (8096 + rnd() * 8) / 64, a / 8);
        if (force[w] >= 4)
            game_enemy_effect(0, 8, x, y + 64 - (rnd() & 63), z, (8096 + rnd() * 8) / 64, a / 8);
        if (!(rnd() & 3)) {
            game_enemy_effect(0, 0x10, x, y, z, 0x17D0 / 64, a / 8);
            game_enemy_effect(0x1F, 8, x, y, z, 0x17D0 / 64, (a / 8 - (int)rnd() * 4 + 512) & 0xFFF);
        }
    }
    if (e->state != GA_REEL && e->ga_meter) {
        e->ga_meter -= ga_weapon_points[w];
        if (e->ga_meter <= 0)
            e->ga_meter = 1;
        Enemy v = *e;
        v.dir = (e->dir - 574 * 8) & 32767;
        if (e->ga_meter == 1 && in_cone(&v, ga_leon_x, ga_leon_z, 450))
            e->ga_meter = 0;
    }
    ga_weapon_fx(e, w);
    if (e->state == GA_TWITCH && e->ga_meter == 0)
        e->ga_meter = 1; // it goes on twitching (0x80104190)
    if (e->ga_busy || e->state == GA_REEL)
        return;
    if (e->ga_meter == 0) {
        ga_enter(e, GA_REEL, 2);
    } else {
        ga_enter(e, GA_TWITCH, 6);
        e->ga_busy = 2;
        e->ga_heavy = w == 0x0B || w == 0x0E || w == 0x11;
        if (w == 0x11)
            ga_effects(e, ga_acid, 4);
    }
}

// ---------------------------------------------------------------- Birkin G1
// William Birkin with the pipe, first form (type 0x30; room 303 of Leon B, overlay CDEMD0.EMS
// 0x54f000 at 0x80100000, docs/enemy-others.md section 18). 500 HP (easy 400). Set with a flag he
// fights; the scenes' ones (219, no flag) stay actors. States obj+5: a check (table 0x8010744c)
// and a move (0x80107484):
//   variant 0: 10 (0x80102bc8) the change, started by the script through member 0x17
//   1 walk, 2 swing, 3 chop, 4 the blow that kills a Leon who is down, 5 backs off, 6 the pipe
//   stuck in a wall, 7 the quick swing, 8 roars (then he is in a rage until he hits), 9 flees
// Hits fill a meter (obj+0x219): at 12 he reels, then roars. From under 200 HP on he is in a rage
// for good and nothing stops him. Dead he reels, swings once more and flees over the railing.
#define G1_LAST 8               // routine 3 (0x80105e10): reels, gets up, one last swing
#define G1_REEL 9               // routine 2 (0x80104be0)
#define G1_WALK 11
#define G1_SWING 12
#define G1_CHOP 13
#define G1_FINISH 14
#define G1_BACK 15
#define G1_STUCK 16
#define G1_QUICK 17
#define G1_ROAR 18
#define G1_FLEE 19
#define G1_CHANGE 10
#define G1_IMPLANT 4            // room 219, Leon A (variant 2): the embryo from his hand into Ben
#define G1_VISIT 6              // ... Leon B (variant 4)
// obj+0x21c
#define G1F_RAGE 1
#define G1F_METER 2             // the meter runs down
#define G1F_LOW 4               // was under 200 HP
#define G1F_DEAD 0x10
#define G1F_PIPE 0x20           // had the pipe in a wall: the next swing is the quick one
#define G1_HAND 6
// what a hit adds to the meter, by weapon (0x8010752f + weapon)
static const uint8_t g1_points[19] = { 0, 1, 4, 4, 4, 10, 20, 6, 7, 10, 10, 20, 6, 4, 20, 1, 0, 20, 2 };
// where he goes over the railing in room 303 (0x801073dc) and, by area (0x80107400: x, z, width,
// depth), the way he faces for it (0x801074c0, RE2 units)
static const int16_t g1_exit[5][2] = {
    { -25000, -25400 }, { -12200, -25300 }, { -17800, -19700 }, { -23600, -14500 }, { -12300, -14500 },
};
static const struct { int16_t x, z, w, d, dir; } g1_edge[5] = {
    { -25500, -26500, 4100, 2700, 3072 }, { -14100, -26600, 3000, 2500, 3072 }, { -19200, -21400, 2700, 3800, 0 },
    { -25300, -15600, 3900, 2400, 1024 }, { -14500, -15600, 3400, 2700, 1024 },
};

static int is_g1(const Enemy *e) { return types[e->type].type == TYPE_G1 && e->g1_fight; }
static int g1_scene(const Enemy *e) { return types[e->type].type == TYPE_G1 && (e->state == G1_IMPLANT || e->state == G1_VISIT); }

static void g1_breathe(Enemy *e, int base)
{
    for (int part = 1; part <= 2; part++)
        shape_set(e, part, 1, base - bk_breaths[bk.breath] * 5);
}

static void g1_spawn(Enemy *e)
{
    int v = e->flags & 0xFFF;
    bk_reset();
    bk.eye_part[0] = 4;
    bk.eye_page[0] = 2;
    // but for variants 1 and 3 he is still slimmer and has no pipe yet: the parts but the right
    // arm's drawn at 0xc28 / 0xeb8 / 0xc28 of 0x1000, the hand with mesh 16
    if (v != 1 && v != 3) {
        e->g1_slim[0] = 0xC28;
        e->g1_slim[1] = 0xEB8;
        e->g1_bare = 1;
        shape_set(e, 1, 1, 4096); // still a man's chest and arm
        shape_set(e, 2, 1, 4096);
        shape_set(e, 4, 1, 4096);
        shape_set(e, 4, 2, 0);
        shape_place_all(e, 4);
        shape_set(e, 5, 1, 4096);
    }
    if (!e->kill_flag) {
        if (v == 2 || v == 4) {
            dog_enter(e, v == 2 ? G1_IMPLANT : G1_VISIT);
            set_anim(e, SET_GAIT, v == 2 ? 20 : 1, 0);
            e->no_blend = 1;
        }
        return;
    }
    e->g1_fight = 1;
    if (v == 1) {
        dog_enter(e, G1_WALK);
        set_anim(e, SET_GAIT, 1, 0);
    } else {
        dog_enter(e, G1_CHANGE);
        set_anim(e, SET_GAIT, 14, 0);
    }
}

static void g1_enter(Enemy *e, int state) { dog_enter(e, state); }

static int g1_turn(const Enemy *e, int dir_re2, int rate)
{
    int diff = ((dir_re2 * 8 - e->dir + 16384) & 32767) - 16384, step = rate * 8;
    return diff > step ? step : diff < -step ? -step : diff;
}

// backs off, turning 32 a tick to Leon; half as fast while the pose eases in (obj+0x14e >= 21)
static void g1_back_off(Enemy *e, int i, const EnemyTarget *p, int slow)
{
    int32_t back;
    e->dir = (e->dir + turn_delta(e, p->x, p->z, 32)) & 32767;
    anim_back(e, &back);
    if (e->timer2 < 11)
        back /= 2;
    if (slow)
        back /= 2;
    if (e->timer2 < 127)
        e->timer2++;
    if (back > 0)
        move_dir(e, i, (e->dir + 16384) & 32767, back);
}

// Leon within range (x and z) of the pipe: n1 or n2 along it from the hand (part 6, FUN_800151d4)
static int g1_pipe_near(Enemy *e, const EnemyTarget *p, int n1, int n2, int range)
{
    if (!e->pose_valid)
        update_pose(e);
    for (int k = 0; k < 2; k++) {
        int32_t at[3] = { k ? n2 : n1, 387, 0 }, x, y, z;
        bone_point(e, G1_HAND, at, &x, &y, &z);
        int64_t dx = p->x - x, dz = p->z - z;
        if (dx * dx + dz * dz < (int64_t)range * range)
            return 1;
    }
    return 0;
}

// the pipe in a wall (r around the point along it):
// sparks (effect 0x1061fa0, four of them)
static int g1_pipe_wall(Enemy *e, int along, int r)
{
    int32_t at[3] = { along, along ? 387 : 0, 0 }, x, y, z;
    if (!e->pose_valid)
        update_pose(e);
    bone_point(e, G1_HAND, at, &x, &y, &z);
    if (!game_wall_at(x, y + (along ? 150 : 0), z, r))
        return 0;
    for (int k = 0; k < 4; k++)
        game_enemy_effect(1, 6, x - (int)(rnd() & 0x7F) + 0x40, y - (int)(rnd() & 0xFF) + 0x80,
                          z - (int)(rnd() & 0x7F) + 0x40, 0x1FA0 / 64, e->dir / 8);
    g1_enter(e, G1_STUCK);
    e->cooldown = 30;
    return 1;
}

// A swing hits Leon: he flies the way the pipe goes (to one side of the line between them, the
// back-hand e->g1_second to the other): on his face when he looks that way, else he is turned
// against it and thrown on his back (0x801015f0, 0x801061d8)
static void g1_swing_hit(Enemy *e, const EnemyTarget *p, int quick)
{
    int a = angle_to(e, p->x, p->z) + (e->g1_second ? 8192 : -8192);
    int same = ((p->dir - a + 8192) & 32767) < 16384, first = types[e->type].set_start[2];
    const Model *set = &types[e->type].model;
    sound_at(e, 6);
    game_blood(0, p->x, p->y - 1400, p->z, (int16_t)(a & 32767), 30, p->y);
    e->g1_flags &= ~G1F_RAGE;
    game_player_damage_spare(30); // only the last blow at a Leon who is down kills (G1_FINISH)
    if (same) {
        game_player_down(set, first, 1);
    } else if (quick && !e->g1_second) {
        game_player_down(set, first, 2); // on his face, already falling
    } else {
        game_player_face((int16_t)((a + 16384) & 32767));
        game_player_down(set, first, 0);
    }
}

static void g1_swing_aim(Enemy *e, const EnemyTarget *p, int rate)
{
    e->dir = (e->dir + turn_delta(e, p->x, p->z, rate)) & 32767;
    if (e->g1_second && !in_cone(e, p->x, p->z, 0x400))
        e->dir = (e->dir + 0x80 * 8) & 32767;
}

// keys with the frame flags 0x10000 / 0x20000 (the pipe hits)
static int g1_hit_key(const Enemy *e)
{
    int a = e->anim - types[e->type].set_start[SET_GAIT], k = e->key;
    return a == 2 ? k >= 28 && k <= 36 : a == 4 ? k >= 32 && k <= 39 : a == 6 ? k >= 42 && k <= 45
         : a == 8 ? k >= 11 && k <= 22 : a == 11 ? k >= 23 && k <= 26 : 0;
}

static void g1_check(Enemy *e, const EnemyTarget *p, uint32_t d) // 0x80100ef8, the later ones win
{
    int next = -1, near = in_cone(e, p->x, p->z, 0x338);
    if (near && d < 1500) {
        next = G1_BACK;
        if (e->cooldown < 10 && (rnd() & 1))
            next = G1_CHOP;
    }
    if (!e->cooldown && p->can_grab) {
        if (near && d > 1800 && d < 3000) {
            next = G1_SWING;
            if ((e->g1_flags & G1F_RAGE) && (rnd() & 3))
                next = G1_QUICK;
            if (e->g1_flags & G1F_PIPE)
                next = G1_QUICK;
        }
        if (in_cone(e, p->x, p->z, 0x270) && d > 1800 && d < 2500 && !(rnd() & 3))
            next = G1_QUICK;
        if (near && d < 1800)
            next = G1_CHOP;
    }
    if (!p->can_grab && d < 3000)
        next = G1_FINISH;
    if (next >= 0)
        g1_enter(e, next);
}

// Leon cut down (his routine 6, 0x80106630): move 7 of the third set on him, blood for 10 frames
static void g1_victim_tick(Enemy *e)
{
    const EnemyType *t = &types[e->type];
    int anim = t->set_start[2] + 7;
    if (!e->g1_kill || anim >= t->model.header->num_anims)
        return;
    int key = e->g1_kill - 1, count = t->model.anims[anim].count;
    if (key < 10)
        game_blood(1, grab.ax, e->floor_y - 1400 + key * 60, grab.az, (int16_t)(rnd() << 7), 20, e->floor_y);
    if (key == 5) {
        leon_blood(8, 64, 0x202030);
        leon_blood(0, 128, 0x101030);
    }
    game_player_pose(&t->model, anim, key < count ? key : count - 1, grab.ax, grab.az, grab.dir);
    if (key < count)
        e->g1_kill++;
}

static void g1_tremble(Enemy *e, int more) // part 2 to and fro, by obj+0x15a
{
    shape_set(e, 2, 1, shape_get(e, 2, 1) + bk.shake * bk.a);
    bk.shake += more;
    bk.a = -bk.a;
}

static void g1_looks(Enemy *e) // 0x80100330: the end of every frame
{
    if (!types[e->type].shapes)
        return;
    if (!e->pose_valid)
        update_pose(e);
    bk.breath = (bk.breath + 1) & 63;
    if (bk.burns)
        bk.burns--;
    bk_spray(e, 2);
    eye_step(&bk.eye[0], -17, 20, -17, 20);
    bk_twitch(e, 2);
}

static void g1_scene_tick(Enemy *e, int i);

static void g1_tick(Enemy *e, int i, const EnemyTarget *p, uint32_t d)
{
    int32_t fwd = 0;
    int rage = e->g1_flags & G1F_RAGE;
    g1_victim_tick(e);
    if (e->cooldown)
        e->cooldown--;
    if ((e->g1_flags & G1F_METER) && e->g1_decay-- == 0) { // 1 off every 16 frames
        if (e->g1_meter)
            e->g1_meter--;
        e->g1_decay = 15;
        if (!e->g1_meter)
            e->g1_flags &= ~G1F_METER;
    }
    if (e->g1_flags & G1F_LOW)
        e->g1_flags |= G1F_RAGE;
    switch (e->state) {
    case G1_CHANGE: // 0x80102bc8
        if (e->sub < 4)
            g1_breathe(e, 4096);
        switch (e->sub) {
        case 0: // waits for the script
            anim_step(e, NULL);
            if (e->trigger & 1) {
                e->sub = 1;
                e->timer = 120;
            }
            break;
        case 1:
            anim_step(e, &fwd);
            if (fwd > 0)
                move_dir(e, i, e->dir, fwd);
            if (e->timer-- <= 0) {
                e->sub = 2;
                set_anim(e, SET_GAIT, 18, 0);
            }
            break;
        case 2: { // tears the pipe off (in his hand from key 118 on)
            int done = anim_step(e, &fwd);
            if (fwd > 0)
                move_dir(e, i, e->dir, fwd);
            if (e->key >= 118)
                e->g1_bare = 0;
            if (done) {
                e->sub = 3;
                e->timer = 90;
                bk.shake = 5;
                bk.a = 1;
            }
            break;
        }
        case 3:
            if (e->timer-- <= 0) {
                e->sub = 4;
                set_anim(e, SET_GAIT, 15, 0);
            }
            if (e->timer < 40) // the shoulder starts to tremble
                g1_tremble(e, 5);
            break;
        case 4: { // grows
            if (e->g1_slim[0]) {
                e->g1_slim[0] += 30;
                e->g1_slim[1] += 10;
                if (e->g1_slim[0] > 0x1000)
                    e->g1_slim[0] = 0;
            }
            int done = anim_step(e, &fwd);
            if (fwd > 0)
                move_dir(e, i, e->dir, fwd);
            if (e->key == 15) { // blood where the shoulder bursts
                static const int16_t burst[5][3] = { { 0, 0, 0x1000 }, { 1, -200, 0x1000 }, { 0, -400, 0xC18 }, { 0, -600, 0x830 }, { 1, 200, 0x830 } };
                for (int k = 0; k < 5; k++)
                    bk_effect(e, 0, burst[k][0], burst[k][2], e->dir / 8, 2, 100, burst[k][1], -200);
            }
            if (e->key >= 21) { // chest, shoulder and arm to their new shape, the eye on it still shut
                shape_down(e, 1, 1, 200);
                shape_down(e, 2, 1, 200);
                int arm = shape_get(e, 4, 1) - 200;
                shape_set(e, 4, 2, arm < 0 ? 4096 : shape_get(e, 4, 2) + 200);
                shape_set(e, 4, 1, arm < 0 ? 0 : arm);
            }
            g1_tremble(e, 0);
            shape_down(e, 5, 1, 100);
            shape_place_all(e, 5);
            if (done) {
                bk.b = 10;
                bk.breath = 0;
                e->sub = 5;
                e->timer = 90;
                set_anim(e, SET_GAIT, 19, 0);
            }
            break;
        }
        case 5:
            if (e->timer-- <= 0) {
                e->sub = 6;
                bk_look(0, 0);
            }
            g1_breathe(e, 0);
            if (bk.shake > 0)
                g1_tremble(e, -10);
            if (e->timer < 70) { // the eye opens, looks one way and the other
                shape_down(e, 4, 2, bk.b * 10);
                bk.b++;
            }
            if (e->timer == 40)
                bk_look(-10, 14);
            else if (e->timer == 10)
                bk_look(-10, -14);
            break;
        default: { // his move 19 to key 50, then from the start to the end
            int done = anim_step(e, NULL);
            if (e->sub == 6 && e->key == 50) {
                e->sub = 7;
                set_anim(e, SET_GAIT, 19, 0);
            } else if (e->sub == 7 && done) {
                g1_enter(e, G1_WALK);
            }
            break;
        }
        }
        break;
    case G1_WALK: { // 0x801010c0
        if (e->sub == 0) {
            set_anim(e, SET_GAIT, rage ? 12 : 1, 0);
            e->sub = 1;
            e->timer = 16; // the pose eases in: half speed
        }
        int32_t gx = e->has_goal ? e->goal_x : p->x, gz = e->has_goal ? e->goal_z : p->z;
        e->dir = (e->dir + turn_delta(e, gx, gz, 16)) & 32767;
        if (!in_cone(e, gx, gz, 0x338))
            e->dir = (e->dir + turn_delta(e, gx, gz, 32)) & 32767;
        int done = anim_step(e, &fwd);
        if (e->timer) {
            e->timer--;
            fwd /= 2;
        }
        if (!camera_view_area(e->x, e->z)) // out of the picture he is faster
            fwd += 40;
        if (fwd > 0)
            move_dir(e, i, e->dir, fwd);
        if (done && !(rnd() & 3))
            sound_at(e, 7);
        if (!p->dead)
            g1_check(e, p, d);
        break;
    }
    case G1_SWING:
    case G1_QUICK: { // 0x80101238: move 4 (11 the quick one; in a rage from key 33 / 17), then the back-hand 8
        int quick = e->state == G1_QUICK;
        if (e->sub == 0) {
            set_anim(e, SET_GAIT, quick ? 11 : 4, rage ? (quick ? 17 : 33) : 0);
            if (rage)
                sound_at(e, 3);
            if (quick)
                e->g1_flags &= ~G1F_PIPE;
            e->g1_second = 0;
            e->timer = rage ? 3 : 15;
            e->timer2 = 0;
            e->sub = 1;
        }
        int done = anim_step(e, &fwd);
        if (e->timer) {
            e->timer--;
            fwd /= 2;
        }
        if (fwd > 0)
            move_dir(e, i, e->dir, fwd);
        if (done) {
            e->cooldown = (uint8_t)(e->timer2 + 30);
            g1_enter(e, G1_WALK);
            break;
        }
        if (!e->g1_second && e->key > 5 && e->key < (quick ? 20 : 30)) { // Leon got away: gives up
            e->dir = (e->dir + turn_delta(e, p->x, p->z, 32)) & 32767;
            if (d > 3800 || !in_cone(e, p->x, p->z, 0x52C)) {
                e->cooldown = 10;
                g1_enter(e, (rnd() & 3) ? G1_WALK : G1_ROAR);
                break;
            }
        }
        // missed: the back-hand; after a hit one time in four (never after the quick one's)
        if (e->anim == types[e->type].set_start[SET_GAIT] + (quick ? 11 : 4) && e->key == (quick ? 30 : 46) &&
            (!e->g1_second || (!quick && !(rnd() & 3)))) {
            set_anim(e, SET_GAIT, 8, 0);
            e->g1_second = 1;
            break;
        }
        if (!g1_hit_key(e))
            break;
        g1_swing_aim(e, p, 32);
        if (p->can_grab && !p->dead && g1_pipe_near(e, p, 500, 1100, 900)) {
            g1_swing_hit(e, p, quick);
            e->g1_second = 1;
            e->timer2 = 15;
        }
        g1_pipe_wall(e, 800, 400);
        break;
    }
    case G1_CHOP: { // 0x801019f0: move 2 (in a rage from key 10)
        if (e->sub == 0) {
            set_anim(e, SET_GAIT, 2, rage ? 10 : 0);
            e->sub = 1;
        }
        e->dir = (e->dir + turn_delta(e, p->x, p->z, 8)) & 32767;
        int done = anim_step(e, &fwd);
        if (fwd > 0)
            move_dir(e, i, e->dir, fwd);
        if (g1_hit_key(e)) {
            e->dir = (e->dir + turn_delta(e, p->x, p->z, 16)) & 32767;
            if (p->can_grab && !p->dead && g1_pipe_near(e, p, 500, 1000, 800)) {
                sound_at(e, 6);
                game_blood(0, p->x, p->y - 1400, p->z, e->dir, 30, p->y);
                e->g1_flags &= ~G1F_RAGE;
                game_player_damage_spare(20);
                game_player_down(&types[e->type].model, types[e->type].set_start[2], 2);
            }
        }
        if (done) {
            e->cooldown = 15;
            g1_enter(e, G1_WALK);
        }
        break;
    }
    case G1_BACK: // 0x801023e8 / 0x80102484: too close, 60 frames back
        if (e->sub == 0) {
            set_anim(e, SET_GAIT, rage ? 12 : 1, 0);
            e->timer = 60;
            e->timer2 = 0;
            e->sub = 1;
        }
        g1_back_off(e, i, p, 0);
        if (e->timer-- <= 0 || (d > 2500 && in_cone(e, p->x, p->z, 0x400)))
            g1_enter(e, G1_WALK);
        break;
    case G1_FINISH: // 0x80101c54
        switch (e->sub) {
        case 0: // backs off to the right distance while Leon is down: 60-90 frames to get away
            set_anim(e, SET_GAIT, rage ? 12 : 1, 0);
            e->timer = 60;
            e->g1_wait = 90;
            e->timer2 = 0;
            e->g1_second = 0;
            e->sub = 1;
            // fall through
        case 1: {
            g1_back_off(e, i, p, d > 2400);
            int in_reach = d > 2000 && d < 3300 && in_cone(e, p->x, p->z, 0x100);
            if (e->timer)
                e->timer--;
            if (in_reach) {
                if (!e->timer)
                    e->sub = 2;
                e->g1_second = 1;
            }
            if (e->g1_wait-- == 0) {
                if (e->g1_second)
                    e->sub = 2;
                else
                    g1_enter(e, (rnd() & 1) ? G1_WALK : G1_ROAR);
                e->cooldown = 10;
            }
            break;
        }
        case 2:
            set_anim(e, SET_GAIT, 6, rage ? 10 : 0);
            e->g1_second = 0;
            e->sub = 3;
            // fall through
        case 3: { // the blow (move 6)
            int done = anim_step(e, &fwd);
            if (fwd > 0)
                move_dir(e, i, e->dir, fwd);
            if (g1_hit_key(e)) {
                if (e->key == 42 && g1_pipe_wall(e, 0, 200))
                    break;
                // the flag that Leon is down is not asked: it gets him all the same
                if (!e->g1_second && !p->dead && p->hp >= 0 && g1_pipe_near(e, p, 300, 1100, 600)) {
                    game_player_damage(500);
                    credit_kill(e, 0);
                    game_player_grabbed(1);
                    game_player_voice(3);
                    sound_at(e, 1);
                    grab.ax = p->x;
                    grab.az = p->z;
                    grab.dir = p->dir;
                    e->g1_kill = 1;
                    e->g1_second = 1;
                    e->g1_flags &= ~G1F_RAGE;
                }
            }
            if (done) {
                e->sub = 4;
                if (!e->g1_second) {
                    e->cooldown = 10;
                    g1_enter(e, (rnd() & 1) ? G1_WALK : G1_ROAR);
                }
            }
            break;
        }
        case 4: // Leon is dead: back 60 frames, once more, then he walks away
            set_anim(e, SET_GAIT, 1, 0);
            e->timer = 60;
            e->timer2 = 0;
            e->sub = 5;
            // fall through
        case 5:
            g1_back_off(e, i, p, 0);
            if (e->timer-- <= 0) {
                e->sub = 7;
                set_anim(e, SET_GAIT, 6, 0);
            }
            break;
        case 7:
            if (e->key == 43) {
                sound_at(e, 1);
                game_blood(0, grab.ax, e->floor_y - 200, grab.az, e->dir, 20, e->floor_y);
            }
            if (anim_step(e, NULL)) {
                e->sub = 9;
                set_anim(e, SET_GAIT, 19, 0);
            }
            break;
        case 9:
            if (anim_step(e, NULL)) {
                e->sub = 11;
                set_anim(e, SET_GAIT, 1, 0);
            }
            break;
        default:
            e->dir = (e->dir + turn_delta(e, p->x, p->z, -32)) & 32767;
            anim_step(e, &fwd);
            if (fwd > 0)
                move_dir(e, i, e->dir, fwd);
            break;
        }
        break;
    case G1_STUCK: // 0x801025b0
        if (e->sub == 0) {
            set_anim(e, SET_GAIT, 7, 0);
            e->g1_flags |= G1F_PIPE;
            e->sub = 1;
        }
        e->dir = (e->dir + turn_delta(e, p->x, p->z, 16)) & 32767;
        if (anim_step(e, NULL)) {
            e->cooldown = 40;
            g1_enter(e, (rnd() & 1) ? G1_WALK : G1_ROAR);
            if (!(rnd() & 1) && p->can_grab && in_cone(e, p->x, p->z, 0x100)) {
                g1_enter(e, G1_FINISH); // the deadly blow at once
                e->sub = 2;
            }
        }
        break;
    case G1_ROAR: // 0x80102700
        if (e->sub == 0) {
            set_anim(e, SET_GAIT, 17, 0);
            e->dir = (e->dir + turn_delta(e, p->x, p->z, 64)) & 32767;
            e->g1_flags |= G1F_RAGE;
            e->sub = 1;
        }
        if (anim_step(e, NULL)) {
            e->cooldown = 10;
            e->g1_flags |= G1F_RAGE;
            g1_enter(e, G1_WALK);
        }
        break;
    case G1_REEL:
    case G1_LAST:
        if (e->sub == 0) { // hit from behind move 9, else 10
            int behind = ((p->dir - e->dir + 8192) & 32767) < 16384;
            set_anim(e, SET_GAIT, behind ? 9 : 10, 0);
            e->sub = 1;
            if (e->state == G1_LAST) {
                e->g1_flags |= G1F_RAGE | G1F_DEAD;
                if (e->kill_flag) {
                    flag_set(e->kill_flag >> 8, e->kill_flag & 0xFF, 1);
                    e->kill_flag = 0;
                }
            }
        }
        if (e->state == G1_LAST)
            e->hp = 0;
        if (e->sub == 1) {
            e->hit_lock = 2; // out of reach of shots
            int done = anim_step(e, &fwd);
            if (fwd)
                move_dir(e, i, fwd > 0 ? e->dir : (e->dir + 16384) & 32767, abs(fwd));
            if (!done)
                break;
            if (e->state == G1_REEL) {
                sound_at(e, 7);
                g1_enter(e, G1_ROAR);
                break;
            }
            set_anim(e, SET_GAIT, 17, 0);
            e->sub = 2;
        } else if (e->sub == 2) {
            e->dir = (e->dir + turn_delta(e, p->x, p->z, 16)) & 32767;
            if (anim_step(e, NULL)) {
                set_anim(e, SET_GAIT, 4, 33);
                sound_at(e, 3);
                e->g1_second = 0;
                e->sub = 3;
            }
        } else {
            int done = anim_step(e, &fwd);
            if (fwd > 0)
                move_dir(e, i, e->dir, fwd);
            if (!e->g1_second && e->key == 46) {
                set_anim(e, SET_GAIT, 8, 0);
                e->g1_second = 1;
            } else if (done) {
                g1_enter(e, G1_FLEE);
            } else if (g1_hit_key(e)) {
                g1_swing_aim(e, p, 16);
                if (p->can_grab && !p->dead && g1_pipe_near(e, p, 500, 1100, 900))
                    g1_swing_hit(e, p, 0);
            }
        }
        break;
    case G1_FLEE: { // 0x801027f8
        if (e->sub == 0) { // the nearest of the places
            int64_t best = INT64_MAX;
            for (int k = 0; k < 5; k++) {
                int64_t dx = e->x - g1_exit[k][0], dz = e->z - g1_exit[k][1];
                if (dx * dx + dz * dz < best) {
                    best = dx * dx + dz * dz;
                    e->g1_spot = (uint8_t)k;
                }
            }
            set_anim(e, SET_GAIT, 14, 0);
            e->sub = 1;
            e->sight_timer = 7;
        }
        if (e->sub >= 3) { // over the railing and down (move 16): nothing holds him
            e->hp = -1;
            e->hit_lock = 2;
            int done = anim_step(e, &fwd);
            e->x += (fwd * cosLerp(e->dir)) >> 12;
            e->z -= (fwd * sinLerp(e->dir)) >> 12;
            if (done) {
                e->hidden = 1;
                e->state = ST_DEAD;
            }
            break;
        }
        e->hp = 0;
        int32_t gx = g1_exit[e->g1_spot][0], gz = g1_exit[e->g1_spot][1];
        if (e->sight_timer == 7) // after the one to Leon
            update_goal_at(e, gx, gz);
        if (e->has_goal) {
            gx = e->goal_x;
            gz = e->goal_z;
        }
        if (e->sub == 1) {
            for (int k = 4; k >= 0; k--)
                if (e->x >= g1_edge[k].x && e->x < g1_edge[k].x + g1_edge[k].w && e->z >= g1_edge[k].z &&
                    e->z < g1_edge[k].z + g1_edge[k].d) {
                    e->sub = 2;
                    e->timer = g1_edge[k].dir;
                }
        }
        if (e->sub == 1)
            e->dir = (e->dir + turn_delta(e, gx, gz, 16)) & 32767;
        else
            e->dir = (e->dir + g1_turn(e, e->timer, 32)) & 32767;
        anim_step(e, &fwd);
        int moved = fwd <= 0 || move_dir(e, i, e->dir, fwd);
        if (e->sub == 2 && !moved && abs(g1_turn(e, e->timer, 2048)) < 16 * 8) { // at the railing
            set_anim(e, SET_GAIT, 16, 0);
            e->sub = 3;
        }
        break;
    }
    default:
        anim_step(e, NULL);
        break;
    }
}

static void g1_shot(Enemy *e, int weapon, int box)
{
    bk_marks(e, weapon, box);
    bk.twitch = 1;
    bk.twitch_step = 0;
    if (weapon != 1 && weapon != 16)
        sound_at(e, 8);
    if (e->g1_flags & G1F_DEAD) {
        e->hp = 0;
        return;
    }
    if (e->hp < 0) {
        g1_enter(e, G1_LAST);
        return;
    }
    if (!(e->g1_flags & G1F_LOW) && e->hp < 200) {
        e->g1_meter = 50;
        e->g1_flags |= G1F_LOW;
    }
    if (e->state == G1_REEL)
        return;
    if (!(e->g1_flags & G1F_RAGE)) {
        int n = weapon > 0 && weapon < 19 ? g1_points[weapon] : 0;
        if (weapon == 9) // the grenade: half of it farther off
            n = box == 0 ? n : n / 2;
        e->g1_meter += n;
        if (!(e->g1_flags & G1F_METER)) {
            e->g1_flags |= G1F_METER;
            e->g1_decay = 15;
        }
    }
    if (e->g1_meter < 12)
        return;
    e->g1_meter = 0;
    e->g1_flags &= ~G1F_METER;
    g1_enter(e, G1_REEL);
}

static void actor_tick(Enemy *e, int i, const EnemyTarget *p, uint32_t d)
{
    if (is_g1(e)) { // a scene has him but for the change it starts itself
        if (!flag_get(2, 7) || e->state == G1_CHANGE || e->state == G1_FLEE)
            g1_tick(e, i, p, d);
        g1_looks(e);
        return;
    }
    if (g1_scene(e)) {
        g1_scene_tick(e, i);
        g1_looks(e);
        return;
    }
    if (is_gb(e)) {
        gb_tick(e, i, p, d);
        gb_looks(e, p);
        return;
    }
    if (is_g_adult(e)) {
        if (flag_get(2, 2) || e->plc.active) // 0x80100144; its scene (event 16, 2:7) does not stop it
            return;
        g_adult_tick(e, i, p, d);
        ga_shape(e);
        return;
    }
    if (is_super_tyrant(e)) {
        sut_tick(e, i, p, d);
        return;
    }
    if (types[e->type].type == TYPE_CLAW_ARM) { // 0x801000d0: still until the script's member 0x17,
        if (!e->sub && e->trigger)              // its one move, and still again
            e->sub = 1;
        if (e->sub == 1 && anim_step(e, NULL))
            e->sub = 2;
        return;
    }
    if (embryo_waits(e)) {
        embryo_scene(e, i);
        embryo_trail(e);
        return;
    }
    anim_step(e, NULL);
}

// ---------------------------------------------------------------- pose
// The pose to draw this tick: the animation's keyframe, eased in over
// POSE_BLEND_TICKS after the animation changed (shown = new + (shown - new)
// * left / 8, as FUN_80028a4c does for every character).
static void update_pose(Enemy *e)
{
    if (is_train(e))
        return; // gm_play
    const Model *fm = anim_model(e);
    const ModelAnim *a = &fm->anims[e->anim];
    if (!a->count)
        return;
    int key = e->key < a->count ? e->key : a->count - 1;
    int frame = ANIM_FRAME(fm->anim_pool[a->first + key]);
    const ModelFrame *f = model_frame(fm, frame);
    const int16_t *rot = model_frame_rot(fm, frame);
    int bones = types[e->type].model.header->num_bones;
    if (fm->header->num_bones < bones)
        bones = fm->header->num_bones;
    if (bones > POSE_BONES)
        bones = POSE_BONES;
    if (!e->pose_valid || e->no_blend)
        e->pose_blend = 0;
    else if (fm != e->pose_set || e->anim != e->pose_anim)
        e->pose_blend = is_spider(e) && e->state < ST_DYING ? 3 : POSE_BLEND_TICKS;
    e->no_blend = 0;
    e->pose_set = fm;
    e->pose_anim = e->anim;
    e->pose_valid = 1;
    int plant = is_ivy(e) && bones > 13;
    if (plant && e->iv_neck_shown) // blend from the move's own turn
        e->pose_rot[IV_NECK_BONE][1] = (int16_t)((e->pose_rot[IV_NECK_BONE][1] - e->iv_neck_shown * 8) & 32767);
    int w = is_spider(e) && e->state < ST_DYING ? e->pose_blend * 2 : e->pose_blend; // spiders: 3/4, 2/4, 1/4
    for (int b = 0; b < bones; b++)
        for (int k = 0; k < 3; k++) {
            int32_t to = rot[b * 3 + k] & 32767;
            int32_t d = ((e->pose_rot[b][k] - to + 16384) & 32767) - 16384;
            e->pose_rot[b][k] = (int16_t)((to + d * w / 8) & 32767);
        }
    for (int k = 0; k < 3; k++) {
        int low = k != 1 ? 0 : e->g1_slim[1] == 0xEB8 ? 0xEB8 : is_glast(e) ? bk.height : 0; // obj+0x1de
        int32_t to = low ? f->offset[k] * low >> 12 : f->offset[k];
        e->pose_ofs[k] = (int16_t)(to + (e->pose_ofs[k] - to) * w / 8);
    }
    if (plant)
        ivy_petal_pose(e);
    if (e->mo_beat && is_moth(e))
        moth_beat_pose(e);
    if (e->pose_blend)
        e->pose_blend--;
}

// ---------------------------------------------------------------- plc
// The character as plc.c sees it: the room's set for mode 0, its own model
// for the rest. Zombies walk with their gait (set 0) and stand with set 1's
// first animation; people (Kendo) walk with set 0's first and stand with set
// 1's third (0x800116bc / 0x800116c8: walk 0, stand 2 of those sets).
static PlcBody enemy_body(const Enemy *e, int slot)
{
    const EnemyType *t = &types[e->type];
    int set0 = t->num_sets > 0 ? t->set_start[0] : 0, set1 = t->num_sets > 1 ? t->set_start[1] : set0;
    int set2 = t->num_sets > 2 ? t->set_start[2] : set1;
    PlcBody b = { .x = e->x, .z = e->z, .dir = e->dir, .set = anim_model(e), .anim = e->anim,
                  .key = e->key, .room_set = room_sets[slot], .own_set = &t->model, .own_first = set0,
                  .own_first2 = set1, .own_first3 = set2,
                  .walk_anim = set0 + (is_person(e) ? 0 : e->gait),
                  .idle_anim = is_person(e) ? set1 + 2 : set1 + A_STAND,
                  .table = t->type >= FIRST_PERSON_TYPE ? t->type - FIRST_PERSON_TYPE : 16 };
    if (b.idle_anim >= t->model.header->num_anims)
        b.idle_anim = 0;
    return b;
}

static void enemy_body_back(Enemy *e, const PlcBody *b)
{
    e->x = b->x;
    e->z = b->z;
    e->dir = b->dir;
    e->anim_set = b->set == &types[e->type].model ? NULL : b->set;
    e->anim = b->anim;
    e->key = b->key;
    e->no_blend |= b->no_blend;
}

int enemy_plc(int slot, const uint8_t *ins)
{
    if (slot < 0 || slot >= MAX_ENEMIES || !enemies[slot].active)
        return 0;
    Enemy *e = &enemies[slot];
    PlcBody b = enemy_body(e, slot);
    int was = e->plc.active;
    plc_command(&e->plc, &b, ins);
    enemy_body_back(e, &b);
    if (was && !e->plc.active) { // plc_ret: back to its own routine
        e->anim_set = NULL;
        e->following = 0; // the partner starts her follow states afresh
        if (is_person(e))
            set_anim(e, SET_MAIN, 2, 0);
        else
            enter_state(e, e->state);
    }
    return 1;
}

// Where bone stands in the keyframe the character shows (anim / key of its
// set, not eased), relative to its place, turned by its facing: x and z.
static void key_bone_point(const Enemy *e, int bone, int32_t out[2])
{
    const Model *fm = anim_model(e);
    const Model *m = &types[e->type].model;
    out[0] = out[1] = 0;
    if (e->anim >= fm->header->num_anims || bone >= m->header->num_bones)
        return;
    const ModelAnim *a = &fm->anims[e->anim];
    if (!a->count)
        return;
    int key = e->key < a->count ? e->key : a->count - 1;
    int frame = ANIM_FRAME(fm->anim_pool[a->first + key]);
    int32_t t[3];
    chain_point(m, model_frame_rot(fm, frame), fm->header->num_bones, model_frame(fm, frame)->offset, bone, NULL, t);
    int32_t cd = cosLerp(e->dir), sd = sinLerp(e->dir);
    out[0] = (cd * t[0] + sd * t[2]) >> 12;
    out[1] = (-sd * t[0] + cd * t[2]) >> 12;
}

// plc flags 1 / 2 (0x80015ba0, after each tick of routine 4): a foot (PS1
// part 4, or part 7 for 2: the end of the bone chains 0-1-2-3-4 and
// 0-1-5-6-7) stays where it stood, the body moves by its slide instead; room
// 114's zombie steps forward so, setting the foot it stands on by turns.
#define PLC_FOOT_A 4
#define PLC_FOOT_B 7

static void plc_step(Enemy *e, int slot)
{
    int lock = e->plc.active ? e->plc.flags & 3 : 0;
    int32_t before[2][2], bx = e->x, bz = e->z;
    for (int k = 0; k < 2; k++)
        if (lock >> k & 1)
            key_bone_point(e, k ? PLC_FOOT_B : PLC_FOOT_A, before[k]);
    PlcBody b = enemy_body(e, slot);
    plc_tick(&e->plc, &b);
    enemy_body_back(e, &b);
    for (int k = 0; k < 2; k++)
        if (lock >> k & 1) {
            int32_t after[2];
            key_bone_point(e, k ? PLC_FOOT_B : PLC_FOOT_A, after);
            // the foot where it stood before the tick (bx, bz: the body then)
            e->x = bx + before[k][0] - after[0];
            e->z = bz + before[k][1] - after[1];
        }
}

// ---------------------------------------------------------------- path zones
// The room's zones (tools/blk2ds.py): rectangles with a neighbour mask.
typedef struct {
    int16_t x0, z0, x1, z1;
    uint16_t unknown, next;
} Zone;
static const Zone *zones;
static int zone_count;

void enemy_set_zones(const void *data)
{
    zones = data ? (const Zone *)((const uint8_t *)data + 4) : NULL;
    zone_count = data ? *(const uint16_t *)data : 0;
}

// FUN_80047260: the last zone holding (x, z), -1 if none
static int zone_at(int32_t x, int32_t z)
{
    for (int n = zone_count - 1; n >= 0; n--) {
        const Zone *b = &zones[n];
        if ((uint16_t)(x - b->x0) < (uint16_t)(b->x1 - b->x0) &&
            (uint16_t)(z - b->z0) < (uint16_t)(b->z1 - b->z0))
            return n;
    }
    return -1;
}

// The middle of the edge zones a and b share, and its ends. across = 1 when
// the edge runs along z (it is crossed in x).
typedef struct {
    int32_t x, z, x1, z1, x2, z2;
    int across;
} Portal;

static Portal portal(int a, int b)
{
    const Zone *p = &zones[a], *q = &zones[b];
    Portal r;
    if (p->z0 == q->z1 || p->z1 == q->z0) {
        r.z = r.z1 = r.z2 = p->z1 == q->z0 ? p->z1 : p->z0;
        r.x1 = p->x0 > q->x0 ? p->x0 : q->x0;
        r.x2 = p->x1 < q->x1 ? p->x1 : q->x1;
        r.x = (r.x1 + r.x2) / 2;
        r.across = 0;
    } else {
        r.x = r.x1 = r.x2 = p->x1 == q->x0 ? q->x0 : p->x0;
        r.z1 = p->z0 > q->z0 ? p->z0 : q->z0;
        r.z2 = p->z1 < q->z1 ? p->z1 : q->z1;
        r.z = (r.z1 + r.z2) / 2;
        r.across = 1;
    }
    return r;
}

static int32_t idist8(int32_t dx, int32_t dz) // sqrt of (dx/8)^2 + (dz/8)^2
{
    dx >>= 3;
    dz >>= 3;
    return (int32_t)sqrtf((float)dx * dx + (float)dz * dz);
}

// FUN_80047308: depth-first over the zone graph from zone a to zone b, every
// simple path; cost = city-block lengths between the edge middles, the last
// two legs as straight lines / 8 (as the PS1 adds them). Heads for the first
// edge of the cheapest path, or straight for the point after it when the
// line to that passes through the edge (its ends pulled in by 800).
static void path_goal(Enemy *e, int a, int b, int32_t tx, int32_t tz)
{
    struct { int zone; uint16_t left; int32_t x, z, cost; Portal first; } st[16];
    int depth = 0, best_cost = 0x7FFFFFFF, found = 0;
    Portal best_first = { 0 };
    int32_t best_next_x = tx, best_next_z = tz;
    st[0].zone = a;
    st[0].left = zones[a].next & ~(1u << a);
    st[0].x = e->x;
    st[0].z = e->z;
    st[0].cost = 0;
    uint16_t visited = 1u << a;
    while (depth >= 0) {
        if (!st[depth].left) {
            visited &= ~(1u << st[depth].zone);
            depth--;
            continue;
        }
        int n = __builtin_ctz(st[depth].left);
        st[depth].left &= ~(1u << n);
        if (n >= zone_count || (visited & (1u << n)))
            continue;
        Portal pt = portal(st[depth].zone, n);
        if (n == b) {
            int32_t cost = st[depth].cost + idist8(st[depth].x - pt.x, st[depth].z - pt.z) +
                           idist8(tx - pt.x, tz - pt.z);
            if (cost < best_cost) {
                best_cost = cost;
                found = 1;
                best_first = depth ? st[1].first : pt;
                best_next_x = depth == 0 ? tx : depth == 1 ? pt.x : st[2].x;
                best_next_z = depth == 0 ? tz : depth == 1 ? pt.z : st[2].z;
            }
            continue;
        }
        if (depth + 1 >= 16)
            continue;
        depth++;
        st[depth].zone = n;
        st[depth].left = zones[n].next & ~visited;
        st[depth].x = pt.x;
        st[depth].z = pt.z;
        st[depth].first = depth == 1 ? pt : st[depth - 1].first;
        st[depth].cost = st[depth - 1].cost + abs(st[depth - 1].x - pt.x) + abs(st[depth - 1].z - pt.z);
        visited |= 1u << n;
    }
    if (!found)
        return;
    // approaching an edge at a flat angle: first a point 800 short of it
    Portal f = best_first;
    int32_t gx = f.x, gz = f.z, sx = 0, sz = 0;
    if (!f.across) {
        int32_t dz = gz - e->z;
        if (dz == 0 || abs((gx - e->x) * 4096 / dz) > 10000)
            gz += dz < 0 ? 800 : -800;
        sx = 800;
    } else {
        int32_t dx = gx - e->x;
        if (dx == 0 || abs((gz - e->z) * 4096 / dx) > 10000)
            gx += dx < 0 ? 800 : -800;
        sz = 800;
    }
    // the line to the point after the edge passes between its ends: go there
    int32_t vx = best_next_x - e->x, vz = best_next_z - e->z;
    int64_t c1 = (int64_t)(f.z1 - e->z + sz) * vx - (int64_t)(f.x1 - e->x + sx) * vz;
    int64_t c2 = (int64_t)(f.z2 - e->z - sz) * vx - (int64_t)(f.x2 - e->x - sx) * vz;
    if ((c1 < 0) != (c2 < 0)) {
        gx = best_next_x;
        gz = best_next_z;
    }
    e->goal_x = gx;
    e->goal_z = gz;
    e->has_goal = 1;
}

// FUN_80046fb0 (every 8 frames): the target itself if the enemy may go
// straight (status 0x1000, no zones, same zone), else the next edge on the way.
static void update_goal_at(Enemy *e, int32_t tx, int32_t tz)
{
    if ((e->flags & 0x1000) || !zone_count) {
        e->has_goal = 0;
        return;
    }
    if (e->flags & EF_HOLD)
        return;
    int a = zone_at(e->x, e->z), b = zone_at(tx, tz);
    if (a < 0 || b < 0)
        return; // keeps the last goal
    if (a == b) {
        e->has_goal = 0;
        return;
    }
    path_goal(e, a, b, tx, tz);
}

// a zone of the room at random (FUN_800471f8), -1 without any
static int crow_zone(void) { return zone_count ? rnd() % zone_count : -1; }
// where a crow wants to go: Leon, or the middle of a zone; by way of the zones between
static void crow_goal(Enemy *e, const EnemyTarget *p, int zone)
{
    int32_t x = p->x, z = p->z;
    int from = zone_at(e->x, e->z), to = zone_at(x, z);
    if (zone >= 0 && zone < zone_count) {
        x = (zones[zone].x0 + zones[zone].x1) / 2;
        z = (zones[zone].z0 + zones[zone].z1) / 2;
        to = zone;
    } else if ((from < 0 || to < 0) && zone_count && !(e->flags & 0x1000)) {
        if (!e->cr_gx && !e->cr_gz)
            e->cr_gx = x, e->cr_gz = z;
        return; // keeps the last one
    }
    if (from != to && from >= 0 && to >= 0 && !(e->flags & 0x1000)) {
        e->has_goal = 0;
        path_goal(e, from, to, x, z);
        if (!e->has_goal)
            return;
        x = e->goal_x;
        z = e->goal_z;
    }
    e->cr_gx = x;
    e->cr_gz = z;
}

// ---------------------------------------------------------------- Birkin, room 509 of Leon B
// The other scenario's Birkin (type 0x33, room 509 with flag 1:1; overlay CDEMD0.EMS 0x5f3000
// at 0x80100000, docs/enemy-others.md section 19). 900 HP (easy 750). Routines 0x80106388, the
// fight's states obj+5 at 0x801063a8:
//   0 the change (script: member 0x17 = 1, 2, 3; he answers with member 0x18 = 1), 1 stands,
//   2 walks, 3 spins to Leon, 4 swings one arm and maybe the other, 5 a chain of blows (after
//   his roar), 6 seizes a Leon under 20 HP, 7 leaps onto the ledge and down by him, 8 staggers,
//   9 roars (then he comes running)
// Hits do not stop him but wear down obj+0x226 (40): above 600 HP he staggers, below he roars.
#define GB_STAND 9
#define GB_WALK 10
#define GB_SPIN 11
#define GB_SWING 12
#define GB_CHAIN 13
#define GB_SEIZE 14
#define GB_LEAP 15
#define GB_STAGGER 16
#define GB_ROAR 17
#define GB_GRAVITY 80
#define GB_CLAW_FIRST 20        // parts 20-22: they grow at the end of the change
#define GB_CLAW_LAST 22
static const int32_t gb_ledge[3] = { 5000, -6000, -16600 };
// by weapon - 1: what a hit takes off obj+0x226, above and below 600 HP (0x8010655c, 0x80106570)
static const uint8_t gb_wear[2][18] = {
    { 10, 10, 10, 10, 20, 10, 10, 10, 10, 40, 10, 10, 10, 20, 4, 4, 40, 4 },
    { 10, 10, 10, 10, 20, 10, 20, 40, 20, 40, 40, 10, 10, 40, 10, 20, 40, 4 },
};
// by the room's zone (0x80106344, 0x80106410): the way out of it (RE2 angle), the zone whose
// middle he lands in when Leon is there
static const int16_t gb_way[11] = { 0x800, 0xA00, 0xC00, 0, 0x600, 0x400, 0xC00, 0xC00, 0x400, 0x400, 0xC00 };
static const uint8_t gb_land[11] = { 0, 2, 2, 10, 5, 5, 6, 10, 8, 8, 10 };
// [his zone] bit Leon's zone: near enough, he does not leap (0x8010641c; under 450 HP 0x80106495)
static const uint16_t gb_near[2][11] = {
    { 0x013, 0x007, 0x4CE, 0x488, 0x333, 0x330, 0x4CE, 0x4CE, 0x330, 0x330, 0x4CE },
    { 0x013, 0x007, 0x046, 0x488, 0x031, 0x130, 0x4C4, 0x4C8, 0x320, 0x300, 0x4C8 },
};
// the blows' points (0x80106330): part, range
static const struct { uint8_t part; int16_t range; } gb_reach[5] = {
    { 13, 1700 }, { 19, 1500 }, { 6, 800 }, { 9, 1200 }, { 6, 1200 },
};
// the frames' sounds (flags 0x8000000, FUN_800159c8): animation, key, sound
static const uint8_t gb_sounds[][3] = {
    { 1, 0, 0 }, { 1, 26, 0 }, { 2, 0, 0 }, { 2, 34, 0 }, { 3, 1, 0 }, { 3, 26, 0 }, { 7, 25, 1 }, { 8, 11, 1 },
    { 9, 13, 1 }, { 9, 23, 1 }, { 9, 33, 1 }, { 9, 44, 1 }, { 10, 35, 0 }, { 10, 56, 0 }, { 11, 69, 11 },
    { 11, 119, 3 }, { 14, 1, 8 },
};

static int is_gb(const Enemy *e) { return types[e->type].type == TYPE_GB && e->gb_fight; }

// the parts with a shape for before the change (0x80106380)
static const uint8_t gb_grown[8] = { 2, 3, 6, 9, 10, 17, 18, 19 };

static void gb_spawn(Enemy *e)
{
    int v = e->flags & EF_VARIANT;
    bk_reset();
    bk.eye_part[0] = 11;
    bk.eye_page[0] = 2;
    if (!e->kill_flag || v > 1)
        return;                 // variant 2 is a scene's (0x801049dc)
    e->gb_fight = 1;
    e->gb_wear_left = 40;
    if (v == 1) {               // changed already
        dog_enter(e, GB_STAND);
        return;
    }
    dog_enter(e, GB_INTRO);
    set_anim(e, SET_GAIT, 10, 0);
    e->gb_claws = 1; // not there yet
    for (unsigned k = 0; k < sizeof(gb_grown); k++)
        shape_set(e, gb_grown[k], 1, 4095);
    shape_set(e, 11, 1, 4095);
    bk.body = 3480;
    bk.step = 3;
}

// one key on, with its sound and root motion; 1 at the end, *free_way = 0 at a wall (standing
// still there too)
static int gb_step(Enemy *e, int i, int *free_way)
{
    int32_t fwd = 0;
    int done = anim_step(e, &fwd), a = e->anim - types[e->type].set_start[SET_GAIT];
    for (unsigned k = 0; k < sizeof(gb_sounds) / sizeof(gb_sounds[0]); k++)
        if (gb_sounds[k][0] == a && gb_sounds[k][1] == e->key)
            sound_at(e, gb_sounds[k][2]);
    if (fwd)
        e->blocked = !move_dir(e, i, fwd > 0 ? e->dir : (e->dir + 16384) & 32767, abs(fwd));
    if (free_way)
        *free_way = !e->blocked;
    return done;
}

// turns step to e->gb_dir (FUN_80104308); 1 when it faces there
static int gb_face(Enemy *e, int step)
{
    int diff = ((e->gb_dir * 8 - e->dir + 16384) & 32767) - 16384;
    if (abs(diff) < step * 8)
        return 1;
    e->dir = (e->dir + (diff > 0 ? step : -step) * 8) & 32767;
    return 0;
}

static int gb_same_way(const Enemy *e, const EnemyTarget *p) // FUN_800152b0
{
    return ((p->dir - e->dir + 8192) & 32767) < 16384;
}

// does blow n reach Leon? (FUN_80105b9c) A chain's next blow gets a Leon still held by the last.
static int gb_reaches(Enemy *e, const EnemyTarget *p, int n)
{
    static const int32_t zero[3];
    int32_t x, y, z;
    if (p->dead || !(p->can_grab || e->gb_throw))
        return 0;
    if (!e->pose_valid)
        update_pose(e);
    bone_point(e, gb_reach[n].part, zero, &x, &y, &z);
    int64_t dx = p->x - x, dz = p->z - z;
    return dx * dx + dz * dz < (int64_t)gb_reach[n].range * gb_reach[n].range && abs(e->y - y) < 0xCE4;
}

// Leon's routine 5 while he is thrown (0x80104fa4: kind 0 / 1) or carried by the claw (0x801050d4:
// 2 / 3): his own hurt moves 3 / 4
static void gb_throw_leon(Enemy *e, const EnemyTarget *p, int kind)
{
    if (!e->gb_throw) {
        game_player_grabbed(1);
        grab.ax = p->x;
        grab.az = p->z;
        grab.dir = p->dir;
    }
    e->gb_throw = (uint8_t)(kind + 1);
    e->gb_throw_key = 0;
    game_player_voice((kind & 1) + 1);
}

static void gb_let_go(Enemy *e)
{
    if (e->gb_throw)
        game_player_grabbed(0);
    e->gb_throw = 0;
}

static void gb_leon_tick(Enemy *e, const EnemyTarget *p)
{
    const EnemyType *t = &types[e->type];
    if (e->gb_kill) { // cut in two by the claw (0x80105208): move 6 of the third set, his root motion
        int anim = t->set_start[2] + 6;
        if (anim >= t->model.header->num_anims)
            return;
        const ModelAnim *a = &t->model.anims[anim];
        int key = e->gb_kill - 1;
        if (key + 1 < a->count) {
            int32_t fwd = frame_speed(&t->model, a, key + 1) - frame_speed(&t->model, a, key);
            grab.ax += (fwd * cosLerp((grab.dir + 16384) & 32767)) >> 12;
            grab.az -= (fwd * sinLerp((grab.dir + 16384) & 32767)) >> 12;
            e->gb_kill++;
        }
        if (key == 120) { // frame flag 0x10000: his head is off (0x801052f0), blood on the trunk
            game_player_head_torn(100, 0, 0, 0, 0);
            leon_blood(0, 64, 0x101020);
            leon_blood(9, 64, 0x101020);
            leon_blood(13, 64, 0x101020);
        }
        if (key >= 120 && key <= 131)
            game_blood(key & 1, grab.ax, e->floor_y - 1500, grab.az, (int16_t)(rnd() << 7), 20, e->floor_y);
        game_player_pose(&t->model, anim, key, grab.ax, grab.az, grab.dir);
        return;
    }
    if (!e->gb_throw)
        return;
    int kind = e->gb_throw - 1, count = game_player_hurt_pose(kind & 1, e->gb_throw_key, grab.ax, grab.az, grab.dir);
    if (kind < 2) { // flung 600 a frame, 90 less each: along the room's x, whatever way he faces
        int32_t v = 600 - 90 * e->gb_throw_key;
        int32_t x = grab.ax + (v > 0 ? (kind ? v : -v) : 0);
        if (!game_blocked(grab.ax, grab.az, x, grab.az, p->y))
            grab.ax = x;
    } else if (e->state == GB_CHAIN && e->anim == t->set_start[SET_GAIT] + 9) {
        int part = e->key == 14 || e->key == 15 ? 9 : e->key >= 27 && e->key <= 29 ? 6 : 0;
        if (part) { // he hangs on the claw
            static const int32_t zero[3];
            int32_t x, y, z;
            bone_point(e, part, zero, &x, &y, &z);
            if (!game_blocked(grab.ax, grab.az, x, z, p->y)) {
                grab.ax = x;
                grab.az = z;
            }
        }
    }
    if (++e->gb_throw_key >= count)
        gb_let_go(e);
}

static void gb_blow(Enemy *e, const EnemyTarget *p, int damage, int kind, int sound)
{
    sound_at(e, sound);
    game_blood(0, p->x, p->y - 1400, p->z, e->dir, 30, p->y);
    if (game_player_damage(damage) == 2) {
        gb_let_go(e);
        game_player_killed();
    } else if (kind < 4) {
        gb_throw_leon(e, p, kind);
    } else {
        gb_let_go(e);
        game_player_down(&types[e->type].model, types[e->type].set_start[2], kind - 4);
    }
}

static void gb_walk(Enemy *e, const EnemyTarget *p) // back to state 2; Leon dead: 1 (FUN_80101cd8)
{
    dog_enter(e, p->dead || p->hp < 0 ? GB_STAND : GB_WALK);
}

static void gb_spin_check(Enemy *e, const EnemyTarget *p, uint32_t d) // FUN_8010165c
{
    if (d < 4500 && !p->dead && !in_cone(e, p->x, p->z, 0x400) && ((0x1558 >> (rnd() & 15) & 1) || e->gb_turn))
        dog_enter(e, GB_SPIN);
}

static void gb_leap_check(Enemy *e, const EnemyTarget *p) // FUN_801032b8
{
    int a = zone_at(e->x, e->z), b = zone_at(p->x, p->z);
    if (p->dead || e->gb_leap_cd || a < 0 || b < 0 || a > 10 || b > 10)
        return;
    if (!(gb_near[e->hp < (easy() ? 375 : 450)][a] >> b & 1) && (0x1A0 >> (rnd() & 15) & 1))
        dog_enter(e, GB_LEAP);
}

static int gb_side(const Enemy *e, const EnemyTarget *p) { return turn_delta(e, p->x, p->z, 64) < 0; }

static void gb_attack_check(Enemy *e, const EnemyTarget *p, uint32_t d) // FUN_801012dc
{
    int near = in_cone(e, p->x, p->z, 0x300);
    if (p->dead || p->hp < 0)
        return;
    if (p->hp < 20 && !gb_same_way(e, p)) {
        if (!e->gb_cd[0] && near && d < 3500)
            dog_enter(e, GB_SEIZE);
    } else if (e->gb_run) {
        if (!e->gb_cd[0] && near && d < 3000)
            dog_enter(e, GB_CHAIN);
    } else if (e->gb_cd[0] && e->gb_cd[1]) {
        e->gb_cd[rnd() & 1] = 0;
        sound_at(e, 10);
    } else {
        int side = gb_side(e, p);
        if (!e->gb_cd[side] && near && d < (side ? 3000u : 4000u))
            dog_enter(e, GB_SWING);
    }
}

static void gb_quake(Enemy *e, int flag, int ticks) // FUN_80106288: flags 1:0x1c / 1:0x1d
{
    flag_set(1, flag, 1);
    e->gb_quake = (uint8_t)ticks;
}

// off the ground at key 10 of his move 13: to (x, z) in n ticks, up at vy
static void gb_jump(Enemy *e, int32_t x, int32_t z, int n, int vy)
{
    float dx = (float)(x - e->x), dz = (float)(z - e->z);
    e->gb_x = (int16_t)x;
    e->gb_z = (int16_t)z;
    e->gb_speed = (int16_t)(sqrtf(dx * dx + dz * dz) / n);
    e->gb_dir = (int16_t)angle_re2(x - e->x, z - e->z);
    e->vspeed = vy;
    set_anim(e, SET_GAIT, 13, 0);
    e->timer = 0;
}

static void gb_fly(Enemy *e, int16_t dir, int gravity)
{
    e->x += (e->gb_speed * cosLerp(dir)) >> 12;
    e->z -= (e->gb_speed * sinLerp(dir)) >> 12;
    e->y += e->vspeed;
    e->vspeed += gravity;
    if (!e->timer && anim_step(e, NULL)) { // the move once, then its last pose
        e->key = anim_model(e)->anims[e->anim].count - 1;
        e->timer = 1;
    }
}

static void gb_shape(Enemy *e, int part, int w) { shape_set(e, part, 1, w); }

// The change (0x80100820): arm by arm, trembling, then the trunk; the eye opens; at last he
// swells for a moment. The steps end at the keys the move's flags name.
static void gb_change(Enemy *e, int still)
{
    int odd = ++bk.a & 1;
    if (bk.step >= 7 && bk.step <= 10) { // the small arms with it
        bk.w[0] = bk.w[0] > 512 ? bk.w[0] - 512 : 0;
        gb_shape(e, 9, bk.w[0]);
        gb_shape(e, 6, bk.w[0]);
    }
    switch (bk.step) {
    case 3:
        gb_shape(e, 10, odd ? 4095 : 3840);
        gb_shape(e, 17, odd ? 4095 : 3840);
        if (e->sub == 4 && e->key >= 23) {
            bk.step = 4;
            bk.w[0] = 4095;
        }
        break;
    case 4:
        bk.w[0] = bk.w[0] > 384 ? bk.w[0] - 384 : 0;
        gb_shape(e, 17, bk.w[0]);
        gb_shape(e, 10, odd ? 4095 : 3584);
        if (e->key >= 49) {
            bk.step = 5;
            bk.w[0] = 4095;
        }
        break;
    case 5:
        bk.w[0] = bk.w[0] > 256 ? bk.w[0] - 256 : 0;
        gb_shape(e, 10, bk.w[0]);
        if (e->key >= 84) {
            bk.step = 6;
            bk.w[0] = bk.w[1] = 4095;
        }
        break;
    case 6: {
        static const uint8_t part[5] = { 9, 6, 2, 3, 18 };
        if (!still)
            break;
        for (int k = 0; k < 5; k++)
            gb_shape(e, part[k], odd ? 4095 : 3328);
        bk.w[1] -= 256;
        gb_shape(e, 11, bk.w[1] < 0 ? 0 : bk.w[1]);
        if (bk.w[1] < 0) {
            bk.step = 7;
            bk.w[0] = bk.w[1] = 4095;
        }
        break;
    }
    case 7:
        bk.body += odd ? 30 : -30;
        bk.w[1] = bk.w[1] > 1024 ? bk.w[1] - 1024 : 0;
        gb_shape(e, 2, bk.w[1]);
        gb_shape(e, 3, bk.w[1]);
        gb_shape(e, 18, bk.w[1]);
        gb_shape(e, 19, bk.w[1]);
        if (!bk.w[1])
            bk.step = 8;
        break;
    case 8:
        bk.body += odd ? 30 : -30;
        if (e->key >= 105)
            bk.step = 9;
        break;
    case 9:
        bk.body += 500;
        if (bk.body >= 4480) {
            bk.body = 4607;
            bk.step = 10;
        }
        break;
    default:
        bk.body = bk.body > 4100 ? bk.body - 5 : 4095;
        break;
    }
}

// The end of every frame (0x80100170): the eye goes up and down and to the side Leon is on
// (0x80105410), the chest heaves (0x80105794); sparks and the blood through him
static void gb_looks(Enemy *e, const EnemyTarget *p)
{
    static const uint8_t burn[8] = { 23, 25, 26, 27, 2, 4, 17, 11 }; // 0x80106374
    if (!types[e->type].shapes)
        return;
    if (!e->pose_valid)
        update_pose(e);
    if (bk.sparks) {
        bk.sparks--;
        for (int k = 0; k < 2; k++)
            bk_effect(e, 6, 0, 0x1000, e->dir / 8, burn[rnd() & 7], 300, 0, 0);
    }
    if (bk.burns)
        bk.burns--;
    bk_spray(e, 9);
    Eye *y = &bk.eye[0];
    int u = y->to_u;
    if (bk.look_mode == 2) { // hit: it shuts and opens again (0x801055f8)
        bk.look_wait += bk.look ? -1 : 1;
        if (bk.look_wait >= 8)
            bk.look = 1;
        shape_set(e, 11, 1, bk.look_wait * 512);
        if (!bk.look_wait)
            bk.look_mode = bk.look = 0;
    } else if (bk.look_mode == 1) { // here and there (0x8010554c)
        if (bk.look_wait) {
            bk.look_wait--;
        } else {
            int step = (rnd() & 15) - 7, r = rnd(), v = y->to_v + (r & 1 ? step : 0);
            y->to_v = (int8_t)(v > 15 ? 15 : v < -15 ? -15 : v);
            u += r & 2 ? step : 0;
            bk.look_wait = rnd() & 7;
        }
    } else if (bk.look == 0) {
        y->to_v = -15;
        bk.look = 1;
    } else if (bk.look == 1) {
        y->to_v += rnd() & 3;
        if (y->to_v >= 16) {
            y->to_v = 15;
            bk.look = 2;
        }
    } else if (bk.look == 2) {
        y->to_v -= rnd() & 3;
        if (y->to_v < -15) {
            y->to_v = -15;
            bk.look = 3;
            bk.look_wait = (rnd() & 3) * 30 + 1;
        }
    } else if (--bk.look_wait == 0) {
        bk.look = 1;
    }
    if (!bk.look_mode)
        u += turn_delta(e, p->x, p->z, 1) > 0 ? 2 : -2;
    y->to_u = (int8_t)(u > 15 ? 15 : u < -15 ? -15 : u);
    eye_step(y, -17, 20, -17, 20);
    if (e->state == GB_INTRO)
        return;
    if (bk.step == 1) {
        bk.w[0] -= 2048;
        if (bk.w[0] < 0)
            bk.w[0] = bk.step = 0;
    } else {
        bk.w[0] += 512;
        if (bk.w[0] > 10240) {
            bk.w[0] = 10240;
            bk.step = 1;
        }
    }
    shape_set(e, 2, 2, bk.w[0] < 4096 ? 0 : bk.w[0] - 4096);
    shape_set(e, 2, 3, bk.w[0] < 4096 ? 4096 - bk.w[0] : 0);
}

static void gb_intro(Enemy *e, int i)
{
    switch (e->sub) {
    case 0:
        if (e->trigger == 1)
            e->sub = 1;
        break;
    case 1: // walks in
        gb_step(e, i, NULL);
        if (e->trigger == 2)
            e->sub = 2;
        break;
    case 2:
        if (e->trigger == 3) {
            e->sub = 3;
            e->timer = 31;
            bk.look_mode = 1;
            bk.look_wait = 0;
            set_anim(e, SET_GAIT, 5, 0);
        }
        break;
    case 3: // eases into the pose
        gb_change(e, 0);
        if (--e->timer == 0)
            e->sub = 4;
        break;
    case 4: // his body changes shape; at key 85 still for 16
        gb_change(e, e->key == 85 && e->timer < 16);
        if (e->key == 85 && e->timer < 16) {
            e->timer++;
            if (e->timer & 1) {
                int32_t x, y, z;
                static const int32_t zero[3];
                if (!e->pose_valid)
                    update_pose(e);
                bone_point(e, 2 + (e->timer >> 1 & 1), zero, &x, &y, &z);
                game_blood(1, x, y, z, (int16_t)(rnd() << 7), 15, e->floor_y);
            }
            break;
        }
        if (gb_step(e, i, NULL)) {
            e->sub = 5;
            set_anim(e, SET_GAIT, 6, 0);
            sound_at(e, 11);
        }
        break;
    case 5: // roars, the claws come out
        e->gb_claws = e->gb_claws + 0x100 > 0xFFF ? 0 : e->gb_claws + 0x100;
        if (anim_step(e, NULL)) {
            e->key = anim_model(e)->anims[e->anim].count - 1;
            e->gb_claws = 0;
            e->sub = 6;
            e->timer = 30;
        }
        break;
    default:
        if (--e->timer <= 0) {
            e->answer[0] = 1; // the script waits for it
            e->floor_y = 0;
            for (unsigned k = 0; k < sizeof(gb_grown); k++)
                gb_shape(e, gb_grown[k], 0);
            bk.body = bk.step = 0; // breathes from here on
            bk.look_mode = bk.look = 0;
            bk.w[0] = 0;
            dog_enter(e, GB_STAND);
        }
        break;
    }
}

// dead he runs to the shaft's wall, climbs the rail and leaps up out of the picture (0x80104384)
static void gb_die(Enemy *e, int i)
{
    int ok = 1;
    e->hit_lock = 2;
    switch (e->sub) {
    case 0: {
        int zone = zone_at(e->x, e->z);
        e->y = e->floor_y; // shot out of a leap he cannot be
        e->airborne = 0;
        e->gb_dir = zone >= 0 && zone <= 10 ? gb_way[zone] : e->dir / 8;
        set_anim(e, SET_GAIT, 4, 0);
        sound_at(e, 10);
        e->sub = 1;
        break;
    }
    case 1:
        if (gb_step(e, i, NULL)) {
            set_anim(e, SET_GAIT, 2, 0);
            e->timer = 0;
            e->sub = 2;
        }
        break;
    case 2:
        gb_face(e, 16);
        gb_step(e, i, &ok);
        // at the wall; the DS gives up looking for one after 10 s
        if ((!ok && abs(((e->gb_dir * 8 - e->dir + 16384) & 32767) - 16384) < 0x400 * 8) || ++e->timer > 300) {
            set_anim(e, SET_GAIT, 17, 0);
            sound_at(e, 12);
            e->sub = 3;
        }
        break;
    case 3:
        gb_face(e, 24);
        gb_step(e, i, NULL);
        if (e->key == 31) {
            set_anim(e, SET_GAIT, 18, 0);
            e->timer = 2;
            e->sub = 4;
        }
        break;
    case 4:
        anim_step(e, NULL);
        if (e->key == 21 && --e->timer == 0) {
            set_anim(e, SET_GAIT, 19, 0);
            e->sub = 5;
        }
        break;
    case 5:
        anim_step(e, NULL);
        if (e->key == 12) {
            e->gb_speed = 220;
            e->vspeed = -1000;
            e->timer = 0;
            e->sub = 6;
        }
        break;
    case 6: {
        int slant = (e->gb_dir & 0x3FF) != 0, top = e->floor_y - (slant ? 1500 : 1600);
        gb_fly(e, e->dir, 160);
        if (e->vspeed > 0 && e->y > top) {
            e->y = top;
            set_anim(e, SET_GAIT, 15, 0);
            sound_at(e, slant ? 9 : 8);
            e->sub = 7;
        }
        break;
    }
    case 7:
        if (anim_step(e, NULL)) {
            set_anim(e, SET_GAIT, 20, 0);
            sound_at(e, 6);
            e->vspeed = -900;
            e->timer = 0;
            e->sub = 8;
        }
        break;
    case 8:
        gb_fly(e, e->dir, 160);
        if (e->vspeed >= 0) {
            sound_at(e, 14);
            e->sub = 9;
        }
        break;
    case 9:
        if (e->timer || anim_step(e, NULL)) {
            e->key = anim_model(e)->anims[e->anim].count - 1;
            e->sub = 10;
        }
        break;
    default:
        e->y -= 180;
        if (e->y < e->floor_y - 13000) {
            e->hidden = 1;
            e->state = ST_DEAD;
        }
        break;
    }
}

static void gb_tick(Enemy *e, int i, const EnemyTarget *p, uint32_t d)
{
    int ok, count;
    if (flag_get(2, 7) && e->state != GB_INTRO && e->state != ST_DYING)
        return; // a scene has him
    if (e->gb_quake && --e->gb_quake == 0) {
        flag_set(1, 0x1C, 0);
        flag_set(1, 0x1D, 0);
    }
    gb_leon_tick(e, p);
    if (e->gb_cd[0])
        e->gb_cd[0]--;
    if (e->gb_cd[1])
        e->gb_cd[1]--;
    if (e->gb_leap_cd)
        e->gb_leap_cd--;
    switch (e->state) {
    case GB_INTRO:
        gb_intro(e, i);
        break;
    case ST_DYING:
        gb_die(e, i);
        break;
    case GB_STAND: // 0x80101004
        if (e->sub == 0) {
            set_anim(e, SET_GAIT, 0, 0);
            e->timer = 60;
            sound_at(e, 10);
            e->sub = 1;
        }
        anim_step(e, NULL);
        if (e->timer-- <= 1 && !p->dead)
            dog_enter(e, GB_WALK);
        break;
    case GB_WALK: { // 0x801010b8: move 1, after the roar 3
        if (e->sub == 0) {
            set_anim(e, SET_GAIT, e->gb_run + 1, 0);
            e->gb_turn = 0;
            e->gb_bump = 0;
            e->sub = 1;
        }
        int32_t gx = e->has_goal ? e->goal_x : p->x, gz = e->has_goal ? e->goal_z : p->z, ox = e->x, oz = e->z;
        if (e->sub == 1) {
            if (!p->dead)
                e->dir = (e->dir + turn_delta(e, gx, gz, d > 5000 ? 32 : 24)) & 32767;
            if (e->gb_bump > 20) { // stuck at a wall: out of the zone the set way
                int zone = zone_at(e->x, e->z);
                e->gb_dir = zone >= 0 && zone <= 10 ? gb_way[zone] : e->dir / 8;
                e->timer = 45;
                e->sub = 2;
            }
        } else if (gb_face(e, 16) || --e->timer <= 0) {
            e->sub = 1;
            e->gb_bump = 0;
        }
        gb_step(e, i, &ok);
        e->gb_bump = !ok && abs(e->x - ox) < 12 && abs(e->z - oz) < 12 ? e->gb_bump + 1 : 0;
        gb_attack_check(e, p, d);
        gb_spin_check(e, p, d);
        gb_leap_check(e, p);
        break;
    }
    case GB_SPIN: { // 0x801014a0: 64 a frame, up to 32; the third time the same way round the other
        if (e->sub == 0) {
            set_anim(e, SET_GAIT, e->gb_run + 1, 0);
            e->gb_dir = (int16_t)(turn_delta(e, p->x, p->z, 64) / 8);
            int8_t way = e->gb_dir > 0 ? 1 : -1;
            if (e->gb_way == way && ++e->gb_spins > 2) {
                e->gb_spins = 0;
                e->gb_dir = -e->gb_dir;
            }
            e->gb_way = way;
            e->timer = 32;
            e->gb_turn = 0;
            e->sub = 1;
        }
        e->dir = (e->dir + e->gb_dir * 8) & 32767;
        if (--e->timer <= 0 || in_cone(e, p->x, p->z, 64) || !e->gb_dir) {
            dog_enter(e, GB_WALK);
            gb_attack_check(e, p, d);
            gb_leap_check(e, p);
        }
        anim_step(e, NULL); // twice as fast, on the spot
        anim_step(e, NULL);
        break;
    }
    case GB_SWING: { // 0x801017ac / 0x801018a4: move 7 or 8 by the side Leon is on
        if (e->sub == 0) {
            if (!e->timer2) {
                e->gb_arm = (uint8_t)gb_side(e, p);
                e->gb_more = 0x5A0 >> (rnd() & 15) & 1;
            }
            set_anim(e, SET_GAIT, 7 + e->gb_arm, 0);
            e->gb_hit = 0;
            e->gb_spins = 0;
            e->sub = 1;
            gb_step(e, i, NULL);
            break;
        }
        int done = gb_step(e, i, NULL), arm = e->gb_arm, k = e->key;
        if (done) {
            e->timer2 = 0;
            if (!e->gb_turn)
                e->gb_cd[arm] = (uint8_t)(e->gb_hit + 10 + (rnd() & 7));
            gb_walk(e, p);
            if (e->state == GB_WALK)
                gb_spin_check(e, p, d);
            e->gb_turn = 0;
            e->gb_leap_cd = (uint8_t)(e->gb_hit * 4 + 60);
            break;
        }
        if (!e->timer2 && e->gb_more && k >= (arm ? 18 : 31)) { // the other arm right after it
            if (in_cone(e, p->x, p->z, 0x440) || (0x5A0 >> (rnd() & 15) & 1)) {
                e->dir = (e->dir + turn_delta(e, p->x, p->z, 64)) & 32767;
                e->sub = 0;
                e->gb_arm ^= 1;
            } else {
                e->gb_turn = 1; // spins at the end instead
            }
            e->timer2 = 1;
            if (!e->sub)
                break;
        }
        if (!e->gb_hit && k >= (arm ? 14 : 25) && k <= (arm ? 17 : 31) && gb_reaches(e, p, arm)) {
            gb_blow(e, p, 20, gb_same_way(e, p), 3);
            e->gb_hit = 15;
        }
        break;
    }
    case GB_CHAIN: // 0x80101d44...
        if (e->sub == 0) {
            set_anim(e, SET_GAIT, 9, 0);
            e->gb_dir = (int16_t)(turn_delta(e, p->x, p->z, 32) / 8);
            e->gb_spins = 0;
            e->gb_hit = 0;
            e->sub = 1;
            break;
        }
        if (e->sub == 1) { // up to key 16: seizes him (part 9 within 1200) or gives up
            gb_step(e, i, NULL);
            e->dir = (e->dir + e->gb_dir * 8) & 32767;
            if ((e->key == 14 || e->key == 15) && gb_reaches(e, p, 3)) {
                gb_blow(e, p, 10, 2 + gb_same_way(e, p), 13);
                e->gb_hit = 4;
                e->sub = 2;
            } else if (e->key == 16) {
                set_anim(e, SET_GAIT, 12, 0);
                e->sub = 4;
            }
        } else if (e->sub == 2) { // the blows of the frame flags 3, 2, 1
            int k, n;
            count = gb_step(e, i, NULL);
            k = e->key;
            n = k >= 26 && k <= 28 ? 3 : k >= 34 && k <= 36 ? 2 : k >= 45 && k <= 49 ? 1 : 0;
            if (!count && n && n != e->gb_hit && gb_reaches(e, p, n - 1)) {
                if (n == 1)
                    gb_blow(e, p, 20, 4 + gb_same_way(e, p), 3);
                else
                    gb_blow(e, p, n == 3 ? 10 : 20, 2 + gb_same_way(e, p), n == 3 ? 13 : 3);
                e->gb_hit = (uint8_t)n;
            }
            if (count) { // roars
                set_anim(e, SET_GAIT, 6, 0);
                sound_at(e, 11);
                e->sub = 3;
            }
        } else if (e->sub == 3) {
            if (gb_step(e, i, NULL)) {
                set_anim(e, SET_GAIT, 0, 0);
                e->timer = 31;
                e->sub = 5;
            }
        } else if (e->sub == 4) { // missed
            if (gb_step(e, i, NULL)) {
                e->gb_run = 0;
                e->gb_cd[0] = 30;
                sound_at(e, 10);
                dog_enter(e, GB_WALK);
            }
        } else {
            anim_step(e, NULL);
            if (--e->timer <= 0) {
                e->gb_run = 0;
                e->gb_cd[0] = 60;
                gb_walk(e, p);
            }
        }
        break;
    case GB_SEIZE: // 0x801022b4
        switch (e->sub) {
        case 0:
            set_anim(e, SET_GAIT, 6, 0);
            e->sub = 1;
            break;
        case 1:
            gb_step(e, i, NULL);
            if (e->key == 27) {
                e->gb_dir = in_cone(e, p->x, p->z, 64) ? 0 : (int16_t)(turn_delta(e, p->x, p->z, 16) / 8);
                set_anim(e, SET_GAIT, 11, 0);
                e->sub = 2;
            }
            break;
        case 2:
            e->dir = (e->dir + e->gb_dir * 8) & 32767;
            gb_step(e, i, NULL);
            if (e->key >= 21 && e->key <= 29 && gb_reaches(e, p, 4)) {
                if (p->hp < 20 && !gb_same_way(e, p)) { // through him (0x80102608)
                    gb_let_go(e);
                    game_player_damage(500);
                    credit_kill(e, 0);
                    game_player_grabbed(1);
                    grab.ax = p->x;
                    grab.az = p->z;
                    grab.dir = (e->dir + 16384) & 32767;
                    e->gb_kill = (uint8_t)(e->key + 1);
                    bk.look_mode = 1;
                    sound_at(e, 4);
                    e->sub = 4;
                    break;
                }
                sound_at(e, 13);
                game_blood(0, p->x, p->y - 1400, p->z, e->dir, 30, p->y);
                if (game_player_damage(10) == 2)
                    game_player_killed();
                else
                    game_player_hurt(gb_same_way(e, p) ? 2 : 1);
            }
            if (e->key == 30) {
                set_anim(e, SET_GAIT, 12, 0);
                e->sub = 3;
            }
            break;
        case 3:
            if (gb_step(e, i, NULL)) {
                e->gb_run = 0;
                e->gb_cd[0] = 60;
                sound_at(e, 10);
                gb_walk(e, p);
            }
            break;
        case 4: // Leon on the claw to the end of the move
            if (gb_step(e, i, NULL)) {
                set_anim(e, SET_GAIT, 6, 0);
                sound_at(e, 10);
                e->sub = 5;
            }
            break;
        case 5:
            if (gb_step(e, i, NULL)) {
                set_anim(e, SET_GAIT, 0, 0);
                e->sub = 6;
            }
            break;
        default:
            anim_step(e, NULL);
            break;
        }
        break;
    case GB_LEAP:
        switch (e->sub) {
        case 0: // 0x80102a3c: up to the ledge
            gb_jump(e, gb_ledge[0], gb_ledge[2], 17, -1354);
            e->gb_spins = 0;
            e->sub = 1;
            break;
        case 1:
        case 4:
            if (e->sub == 1)
                gb_face(e, 128);
            anim_step(e, NULL);
            if (e->key == 10) {
                sound_at(e, 6);
                e->airborne = 1;
                e->sub++;
            }
            break;
        case 2:
            gb_fly(e, e->dir, GB_GRAVITY);
            if (e->vspeed >= 0 && e->y > e->floor_y + gb_ledge[1] - 1) {
                e->x = gb_ledge[0];
                e->y = e->floor_y + gb_ledge[1];
                e->z = gb_ledge[2];
                e->vspeed = 0;
                sound_at(e, 7);
                gb_quake(e, 0x1C, 7);
                set_anim(e, SET_GAIT, 1, 0);
                float dx = (float)(p->x - e->x), dz = (float)(p->z - e->z);
                e->timer = (int16_t)(sqrtf(dx * dx + dz * dz) / 16);
                e->sub = 3;
            }
            break;
        case 3: { // 0x80102c9c: steps about up there, the longer the farther Leon is
            int32_t fwd = 0;
            anim_step(e, &fwd);
            e->timer -= (int16_t)abs(fwd);
            if (e->timer < 0) { // 0x80102db4: down into the zone by Leon
                int zone = zone_at(p->x, p->z);
                const Zone *z = &zones[zone >= 0 && zone <= 10 && gb_land[zone] < zone_count ? gb_land[zone] : 0];
                if (zone_count)
                    gb_jump(e, (z->x0 + z->x1) / 2, (z->z0 + z->z1) / 2, 22, -852);
                else
                    gb_jump(e, p->x, p->z, 22, -852);
                e->dir = e->gb_dir * 8 & 32767;
                e->sub = 4;
            }
            break;
        }
        case 5:
            gb_fly(e, (int16_t)(e->gb_dir * 8 & 32767), GB_GRAVITY);
            if (e->vspeed > 851 && e->gb_speed) { // over the place: straight down, facing Leon
                e->gb_speed = 0;
                e->dir = (int16_t)angle_to(e, p->x, p->z);
            }
            if (e->y + 200 >= e->floor_y) {
                e->x = e->gb_x;
                e->y = e->floor_y;
                e->z = e->gb_z;
                e->vspeed = 0;
                e->airborne = 0;
                set_anim(e, SET_GAIT, 14, 0);
                e->sub = 6;
            }
            break;
        default:
            count = gb_step(e, i, NULL);
            if (e->key == 1)
                gb_quake(e, 0x1D, 7);
            if (count) {
                e->gb_leap_cd = 60 + ((0x57EA >> (rnd() & 15) & 1) ? 60 : 0);
                gb_walk(e, p);
            }
            break;
        }
        break;
    case GB_STAGGER: // 0x80103350
        if (e->sub == 0) {
            set_anim(e, SET_GAIT, 4, 0);
            sound_at(e, 10);
            e->sub = 1;
            break;
        }
        count = gb_step(e, i, NULL);
        if (e->sub == 1 && e->key == 16) { // Leon is far off: leaps at once
            int a = zone_at(e->x, e->z), b = zone_at(p->x, p->z);
            if (a >= 0 && b >= 0 && a <= 10 && b <= 10 && !(gb_near[1][a] >> b & 1)) {
                e->gb_firm = 0;
                dog_enter(e, GB_LEAP);
                break;
            }
            e->sub = 2;
        }
        if (count) {
            e->gb_firm = 0;
            dog_enter(e, GB_WALK);
        }
        break;
    case GB_ROAR: // 0x801034cc: from now on he runs, until his chain of blows is over
        if (e->sub == 0) {
            e->gb_run = 2;
            set_anim(e, SET_GAIT, 6, 0);
            sound_at(e, 11);
            e->sub = 1;
            break;
        }
        if (gb_step(e, i, NULL)) {
            e->gb_firm = 0;
            dog_enter(e, GB_WALK);
        }
        break;
    default:
        anim_step(e, NULL);
        break;
    }
}

// What the weapons leave on him (0x80106510): fire, smoke and sparks at parts by chance
static void gb_marks(Enemy *e, int weapon, int box)
{
    static const uint8_t part[8] = { 23, 25, 26, 27, 2, 4, 17, 11 };
    bk_marks(e, weapon == 5 || weapon == 6 ? weapon : 0, box);
    if (!e->pose_valid)
        update_pose(e);
    if (weapon == 9 || weapon == 10 || weapon == 16 || weapon == 17) {
        if (weapon == 16 && bk.burns)
            return;
        if (weapon == 16)
            bk.burns = 30;
        for (int k = weapon == 10 || weapon == 16 ? 6 : 3; k; k--)
            bk_effect(e, 5, 4, 0x1800, e->dir / 8, part[rnd() & 7], 300, 0, 0);
    } else if (weapon == 11) {
        for (int k = 0; k < 4; k++)
            bk_effect(e, 4, 0xF, 0x1800, e->dir / 8, part[rnd() & 7], 300, 0, 0);
    } else if (weapon == 14) {
        bk.sparks = 45;
        for (int k = 0; k < 3; k++)
            bk_effect(e, 4, k < 2 ? 0xF : 0xC, k < 2 ? 0x1000 : 0x1800, e->dir / 8, 2 + (rnd() & 1), 300, 0, 0);
    }
}

static void gb_shot(Enemy *e, int weapon, int box)
{
    gb_marks(e, weapon, box);
    bk.look_mode = 2;
    bk.look = bk.look_wait = 0;
    if (weapon != 16)
        sound_at(e, 2);
    if (e->hp < 0) {
        gb_let_go(e);
        dog_enter(e, ST_DYING);
        return;
    }
    // not while Leon is nearly dead, he leaps or is staggering already
    if (weapon < 1 || weapon > 18 || e->gb_firm || e->airborne || game_player_hp() < 20)
        return;
    int low = e->hp < (easy() ? 500 : 600);
    e->gb_wear_left -= gb_wear[low][weapon - 1];
    if (e->gb_wear_left > 0)
        return;
    e->gb_wear_left = 40;
    if (low && e->gb_run)
        return;
    e->gb_turn = 0;
    e->gb_firm = 1;
    e->timer2 = 0;
    dog_enter(e, low ? GB_ROAR : GB_STAGGER);
}

static void update_goal(Enemy *e, const EnemyTarget *p) { update_goal_at(e, p->x, p->z); }

// ---------------------------------------------------------------- bodies
static Body gm_bodies[2] = { { -1, -2000, 6000 }, { -1, 0x898, 1300 } }; // the last Birkin (gm_tick moves the second)
static int bodies(const Enemy *e, const Body **list)
{
    static Body ivy[] = { { -1, 0, 700 } }; // where it is changes: iv_body
    static Body g2[] = { { -1, 0, 900 } };  // grows in his change: bk.radius
    static const Body g1[] = { { -1, 0, 800 } }, gb[] = { { -1, 0, 1100 } }, tyrant[] = { { -1, 0, 700 } },
        super_tyrant[] = { { -1, 0, 1000 } }, spider[] = { { -1, 0, 1000 } },
        g_adult[] = { { -1, 0, 1300 }, { 3, 0, 800 }, { 18, 0, 800 } },
        last[] = { { -1, 400, 1400 }, { 26, 0, 1000 } },
        alligator[] = { { -1, 3000, 600 }, { -1, 450, 1450 }, { -1, 1900, 950 } },
        licker[] = { { -1, 672, 592 }, { -1, -96, 384 } }, // on the floor (0x80101054)
        licker_up[] = { { -1, 672, 384 }, { -1, -96, 384 }, { -1, 1024, 896 } }; // on a wall (0x801010d0)
    *list = NULL;
    if (is_licker(e) && on_wall(e) && e->state < ST_DYING && e->state != LICK_SCRIPT && e->y > leon_now.y - 3600) {
        *list = licker_up; // low enough to reach whoever stands on the floor (half heights 600 / 1500)
        return 3;
    }
    if (e->state >= ST_DYING || off_floor(e) || e->airborne || e->hidden)
        return 0;
    switch (types[e->type].type) {
    case TYPE_G1: *list = g1; return is_g1(e) && e->state != G1_CHANGE && e->state != G1_FLEE;
    case TYPE_GB: *list = gb; return is_gb(e) && e->state != GB_INTRO;
    case TYPE_TYRANT: *list = tyrant; return e->state != TY_SCENE && e->state != TY_BREAK_IN;
    case TYPE_SUPER_TYRANT: *list = super_tyrant; return is_super_tyrant(e) && !sut_outside(e);
    case TYPE_SPIDER: *list = spider; return 1;
    case TYPE_IVY:
    case TYPE_IVY2: ivy[0].ahead = e->iv_body; *list = ivy; return 1;
    case TYPE_G2: g2[0].radius = bk.radius; *list = g2; return e->state != G2_PUPPET && e->state != G2_ENTER;
    case TYPE_G_ADULT: *list = g_adult; return is_g_adult(e) ? 3 : 0;
    case TYPE_GLAST: *list = last; return e->state != GL_WAIT && e->state != GL_DROP ? 2 : 0;
    case TYPE_ALLIGATOR: *list = alligator; return 3;
    case TYPE_LICKER:
    case TYPE_LICKER2: *list = licker; return e->state != LICK_SCRIPT ? 2 : 0;
    case 0x36: *list = gm_bodies; return 2;
    }
    return 0;
}

static void body_at(const Enemy *e, const Body *b, int32_t *x, int32_t *z)
{
    int32_t y;
    *x = e->x + ((b->ahead * cosLerp(e->dir)) >> 12);
    *z = e->z - ((b->ahead * sinLerp(e->dir)) >> 12);
    if (off_floor(e)) { // a licker's on its wall
        int32_t v[3];
        surface_vec(e, b->ahead, 0, 0, v);
        *x = e->x + v[0];
        *z = e->z + v[2];
    }
    if (b->part >= 0 && e->pose_valid)
        bone_point(e, b->part, NULL, x, &y, z);
}

// The cylinders the enemies keep each other away with (obj+0x84.., per type from its init): the
// ones Leon meets (bodies) and those of the rest. A radius of 0 (dogs) still keeps the others'.
static int step_bodies(const Enemy *e, const Body **list)
{
    static const Body zombie[] = { { -1, 0, 500 } }, low[] = { { -1, 0, 200 } }, dog[] = { { -1, 500, 0 } },
        crow[] = { { -1, 0, 350 } }, moth[] = { { -1, 0, 800 } }, larva[] = { { -1, 0, 100 } };
    int n = bodies(e, list);
    if (n || is_person(e) || e->state >= ST_DYING || off_floor(e) || e->airborne || e->hidden)
        return n;
    if (is_zombie(e)) {
        *list = on_ground(e) ? low : zombie;
        return 1;
    }
    switch (types[e->type].type) {
    case TYPE_DOG: *list = dog; return 1;
    case TYPE_CROW: *list = crow; return !crow_up(e);
    case TYPE_MOTH: *list = moth; return !e->mo_air;
    case TYPE_LARVA: *list = larva; return 1;
    }
    return 0;
}

// All that go through the list of the others (FUN_800330d8, or their own loop over
// FUN_800328d4: lickers, the G adult). Not the alligator (status 4), the G adult's embryos, the
// last form, the train.
static int pushed_by_others(const Enemy *e)
{
    if (e->script_flags & (CHAR_NO_BODY | CHAR_STAYS))
        return 0;
    int t = types[e->type].type;
    return !is_person(e) && !is_prop(e) && t != TYPE_ALLIGATOR && t != TYPE_G_EMBRYO && t != TYPE_GLAST && t != 0x36 &&
           t != 0x37;
}

// its radius for the walls (obj+0x90), 0 = the old test alone (game_blocked)
static int wall_radius(const Enemy *e)
{
    if (is_zombie(e))
        return on_ground(e) ? 200 : 500;
    if (e->airborne || off_floor(e))
        return 0;
    switch (types[e->type].type) {
    case TYPE_DOG: return 600;
    case TYPE_SPIDER: return 800;
    case TYPE_TYRANT: return 700;
    case TYPE_G1: return 800;
    case TYPE_G2: return 900;
    case TYPE_GB: return 1200;
    case TYPE_SUPER_TYRANT: return 1000;
    case TYPE_MOTH: return e->mo_air ? 0 : 800;
    case TYPE_LARVA:
    case TYPE_G_EMBRYO: return 200;
    case TYPE_G_ADULT: return 1300;
    }
    return 0; // lickers: 1000 on the PS1, but round their part 1; here that stuck them in the halls of 605 / 616
}

static void push_out(Enemy *e, const EnemyTarget *p)
{
    const Body *b;
    int n = bodies(e, &b);
    // the alligator has status bit 4: nobody moves it
    if (is_alligator(e) || is_train(e) || e->g1_kill || e->gb_kill || e->gb_throw || abs(e->y - p->y) > 3000 ||
        embryo_safe(e))
        return;
    for (; n > 0; n--, b++) {
        int32_t x, z;
        body_at(e, b, &x, &z);
        float dx = (float)(x - p->x), dz = (float)(z - p->z), dist = sqrtf(dx * dx + dz * dz);
        float over = b->radius + LEON_RADIUS - dist;
        if (over <= 0)
            continue;
        int32_t mx = (int32_t)(dx * over / (dist + 1)), mz = (int32_t)(dz * over / (dist + 1));
        if (off_floor(e)) { // a licker keeps to its wall: Leon gives way
            game_player_shove(-mx, -mz);
            continue;
        }
        if (!game_blocked(e->x, e->z, e->x + mx, e->z, e->floor_y))
            e->x += mx;
        if (!game_blocked(e->x, e->z, e->x, e->z + mz, e->floor_y))
            e->z += mz;
    }
}

// ---------------------------------------------------------------- the last Birkin
// Room 704, the train (docs/enemy-others.md section 21): a body (type 0x36, overlay at
// 0x80100000, enemy 0) that fills the carriage and creeps toward Leon along +x, and four
// tentacles (0x37, enemies 1-4) that hang at its head part and take its commands. The body's
// state is obj+5, its head's own machine obj+0x218 / 0x219 (four shapes blended over the
// mesh); a tentacle's command is obj+5 too, written by the body (FUN_80104c94).
// Both have skins that bend over several parts (tools/em2ds.py SKINS, gm_draw).
#define TYPE_LAST 0x36
#define TYPE_TENTACLE 0x37
#define GM_WAIT 10              // obj+5 0 (0x8010096c)
#define GM_ADVANCE 11           // 1 (0x80100d1c)
#define GM_ENTER 12             // 2 (0x8010111c): the scene
#define GM_BACK 13              // 3 (0x8010181c)
#define GM_KILL 14              // 4 (0x80101ab4): bites Leon to death
#define GM_FLINCH 15            // routine 2 (0x80102adc)
#define GMF_WINDOW 1            // obj+0x226: hits are counted
#define GMF_FIRM 2              // ... on the way: no flinch, no death yet
#define GMF_DEAD 4              // ... shot dead on the way
#define GMF_REST 8
#define GM_HEAD 2               // the part its head is drawn with, the tentacles hang on
#define GM_MOUTH 4
#define GM_FRONT 3500           // its face, ahead of its place
#define GM_SKIN_SLOT 16         // tools/em2ds.py SKIN_SLOT
#define SKIN_MATRICES 14
#define SKIN_BONES 16
enum { SH_SWAY, SH_LIFT, SH_FLAT, SH_SNAP }; // the shapes 1-4 (+0xc, +0x10, +0x14, +0x18)

static struct {
    uint8_t flags, window, points; // GMF_*; the hits' window (0x221) and sum (0x222)
    uint8_t quake, pause;       // 0x225 frames the picture shakes; 0x229 until the head snaps again
    uint8_t busy;               // 0x228 bits 4-7: a tentacle is striking
    uint8_t a, b;               // 0x16a / 0x16b
    int16_t t1, t2;             // 0x158 / 0x15a
    uint8_t head, hsub, hb;     // 0x218 / 0x219 / 0x21b
    int8_t hc;                  // 0x220
    int16_t ht, hv;             // 0x21c / 0x21e
    int16_t w[4];               // the shapes' weights (4096 = 1)
    int16_t box;                // 0xb4: the mouth's cylinder, ahead of its place
    int16_t start_y;            // 0x80105904
    int16_t speed;              // 0x144 this tick
    int16_t look;               // part 1's turn toward Leon (RE2 units)
    uint8_t looks;              // obj+0x1c0 bit 0 is clear
    uint8_t hit;                // Leon was hit in this tick already
    uint8_t shaking;            // it has set 1:0x1c / 1:0x1d
    int16_t victim;             // Leon in its mouth: his move's key + 1
    int16_t vx, vz;             // ... where he is
    int16_t shown[4];           // the weights the mesh in memory has
    uint8_t shown_ok;
} gm;

// The irises of its two eyes: only some faces of the head's third page turn (lists 0x80105340 /
// 0x80105350), so their texture places are written anew in the list, as they are read from it here
#define GM_IRIS_CORNERS 75
static struct {
    int n;                      // GM_IRIS_CORNERS, or it was not found as it should be
    uint16_t at[GM_IRIS_CORNERS]; // words of model.data
    uint8_t eye[GM_IRIS_CORNERS];
    int8_t v[2], u[2];          // as the list has them
} gm_iris;

static void gm_find_eyes(const EnemyType *t)
{
    static const uint8_t params[4] = { 1, 1, 1, 2 }; // 0x20-0x23: colour, normal, texture, vertex
    const uint32_t *words = (const uint32_t *)t->model.data;
    uint32_t off = t->pages > 2 ? t->model.lists[GM_HEAD * t->pages + 2] : 0, place = 0;
    memset(&gm_iris, 0, sizeof(gm_iris));
    if (!off)
        return;
    const uint32_t *w = words + off / 4, *end = w + 1 + w[0];
    for (w++; w < end;)
        for (uint32_t cmds = *w++; cmds; cmds >>= 8) {
            int cmd = cmds & 255;
            if (cmd == 0x22)
                place = (uint32_t)(w - words);
            // the faces of the two lists are all those with this corner of the page
            if (cmd == 0x23 && (words[place] & 0xFFFF) >= 64 * 16 && words[place] >> 16 >= 190 * 16) {
                if (gm_iris.n == GM_IRIS_CORNERS || place > 0xFFFF) {
                    gm_iris.n = 0;
                    return;
                }
                gm_iris.at[gm_iris.n] = (uint16_t)place;
                gm_iris.eye[gm_iris.n++] = (int16_t)w[1] < 0;
            }
            w += cmd == 0x40 ? 1 : cmd >= 0x20 && cmd <= 0x23 ? params[cmd - 0x20] : 0;
        }
}

static void gm_eyes_draw(const EnemyType *t)
{
    uint32_t *words = (uint32_t *)t->model.data;
    if (gm_iris.n != GM_IRIS_CORNERS)
        return;
    int du[2], dv[2], moved = 0;
    for (int k = 0; k < 2; k++) {
        du[k] = bk.eye[k].u - gm_iris.u[k];
        dv[k] = bk.eye[k].v - gm_iris.v[k];
        moved |= du[k] | dv[k];
        gm_iris.u[k] = bk.eye[k].u;
        gm_iris.v[k] = bk.eye[k].v;
    }
    if (!moved)
        return;
    for (int c = 0; c < GM_IRIS_CORNERS; c++) {
        int k = gm_iris.eye[c];
        words[gm_iris.at[c]] += (uint32_t)(du[k] * 16 + dv[k] * 0x100000);
    }
    uint32_t from = gm_iris.at[0], to = gm_iris.at[GM_IRIS_CORNERS - 1] + 1u;
    DC_FlushRange(words + from, (to - from) * 4);
}

static void gm_eyes(const Enemy *e) // 0x801001a0: each looks somewhere else every 16 keys, 0x80104de8
{
    for (int k = 0; k < 2; k++) {
        Eye *y = &bk.eye[k];
        if (gm.flags & GMF_REST) {
            y->to_v = y->to_u = 0;
        } else if ((e->key & 15) == 7 * k) {
            y->to_v = (int8_t)(15 - rnd() % 30);
            y->to_u = (int8_t)(15 - rnd() % 30);
        }
        eye_step(y, -15, 15, -15, 15);
    }
}

typedef struct {
    uint8_t cmd, sub, mode;     // obj+5 / 6; obj+0x219: 0 at the head, 1 free, 2 near it
    uint8_t a, b;
    int16_t t1, t2;
    int16_t roll, yaw, tilt;    // obj+0x74 / 76 / 78 (RE2 units)
    int16_t sc[4], sy, sz;      // the parts' x scale, part 0's y and z
    int16_t anchor, len;        // 0x21a / 0x21c
    uint8_t own;                // 0x220 bit 0: parts 1-3 keep their scale
    uint8_t across;             // part 0 flag 0x2000: scaled along the room's axes
    uint8_t touch;              // its outer half touches Leon (0x220 bits 1 / 2)
    uint8_t quake;              // 0x222
    uint8_t dark;               // of 128
} Tentacle;
static Tentacle gt[4];

static int is_last(const Enemy *e) { return types[e->type].type == TYPE_LAST; }
static int is_tentacle(const Enemy *e) { return types[e->type].type == TYPE_TENTACLE; }
static int is_train(const Enemy *e) { return is_last(e) || is_tentacle(e); }

static void train_reset(void)
{
    memset(&gm, 0, sizeof(gm));
    memset(gt, 0, sizeof(gt));
    gm_bodies[1].ahead = 0x898;
}

static Enemy *gm_body(void) { return enemies[0].active && is_last(&enemies[0]) ? &enemies[0] : NULL; }

static int rnd_mask(int n) // the overlays' ((r & 0xff) >> (r & 3)) & n
{
    int r = rnd(), s = rnd() & 3;
    return (r >> s) & n;
}

static void gm_word(Enemy *e, int anim, int key, int blend) // obj+0x14c
{
    set_anim(e, SET_GAIT, anim, key);
    e->pose_blend = (uint8_t)blend;
}

// FUN_800289d4: shows the keyframe, eased from the pose shown (its share weight * the blend
// counter / 4096), and goes on; 1 at the animation's end
static int gm_play(Enemy *e, int weight)
{
    const Model *m = &types[e->type].model;
    const ModelAnim *a = &m->anims[e->anim];
    if (!a->count)
        return 1;
    int frame = ANIM_FRAME(m->anim_pool[a->first + e->key]), bones = m->header->num_bones;
    const ModelFrame *f = model_frame(m, frame);
    const int16_t *rot = model_frame_rot(m, frame);
    int w = e->pose_valid ? weight * e->pose_blend : 0;
    if (w > 4096)
        w = 4096;
    for (int b = 0; b < bones && b < POSE_BONES; b++)
        for (int k = 0; k < 3; k++) {
            int to = rot[b * 3 + k] & 32767, d = ((e->pose_rot[b][k] - to + 16384) & 32767) - 16384;
            e->pose_rot[b][k] = (int16_t)((to + d * w / 4096) & 32767);
        }
    for (int k = 0; k < 3; k++)
        e->pose_ofs[k] = (int16_t)(f->offset[k] + (e->pose_ofs[k] - f->offset[k]) * w / 4096);
    e->pose_valid = 1;
    if (e->pose_blend)
        e->pose_blend--;
    if (++e->key < a->count)
        return 0;
    e->key = 0;
    return 1;
}

static int gm_motion(const Enemy *e) // FUN_8001581c: the way of the keyframe about to be shown
{
    const Model *m = &types[e->type].model;
    const ModelAnim *a = &m->anims[e->anim];
    return e->key ? frame_speed(m, a, e->key) - frame_speed(m, a, e->key - 1) : 0;
}

static void gm_go(Enemy *e, int v) // FUN_80014c68: nothing stops it but its own limits
{
    gm.speed = (int16_t)v;
    e->x += (v * cosLerp(e->dir)) >> 12;
    e->z -= (v * sinLerp(e->dir)) >> 12;
}

static void gm_to(Enemy *e, int state)
{
    e->state = (uint8_t)state;
    e->sub = 0;
}

// blood at a point of a part, spread at random by up to n
static void gm_bleed(Enemy *e, int part, int px, int py, int pz, int n, int amount)
{
    int32_t at[3], local[3] = { px, py, pz };
    for (int k = 0; k < 3 && n; k++)
        local[k] += n - 2 * n * rnd() / 256;
    bone_point(e, part, local, &at[0], &at[1], &at[2]);
    game_blood(rnd() & 1, at[0], at[1], at[2], (int16_t)(rnd() << 7), amount, 0);
}

// ---- the tentacles' parts
typedef struct {
    int32_t r[3][3], t[3];
} GmMtx;

static void gm_turn(int32_t r[3][3], int rx, int ry, int rz) // r * Rx * Ry * Rz (DS units)
{
    int32_t cx = cosLerp(rx), sx = sinLerp(rx), cy = cosLerp(ry), sy = sinLerp(ry), cz = cosLerp(rz), sz = sinLerp(rz);
    int32_t q[3][3] = {
        { (cy * cz) >> 12, (-cy * sz) >> 12, sy },
        { (cx * sz + ((sx * sy) >> 12) * cz) >> 12, (cx * cz - ((sx * sy) >> 12) * sz) >> 12, (-sx * cy) >> 12 },
        { (sx * sz - ((cx * sy) >> 12) * cz) >> 12, (sx * cz + ((cx * sy) >> 12) * sz) >> 12, (cx * cy) >> 12 },
    };
    for (int i = 0; i < 3; i++) {
        int32_t a = r[i][0], b = r[i][1], c = r[i][2];
        for (int j = 0; j < 3; j++)
            r[i][j] = (a * q[0][j] + b * q[1][j] + c * q[2][j]) >> 12;
    }
}

static void gm_apply(const GmMtx *m, const int32_t v[3], int32_t out[3])
{
    int32_t x = v[0], y = v[1], z = v[2];
    for (int i = 0; i < 3; i++)
        out[i] = m->t[i] + ((m->r[i][0] * x + m->r[i][1] * y + m->r[i][2] * z) >> 12);
}

static const GmMtx gm_one = { { { 4096, 0, 0 }, { 0, 4096, 0 }, { 0, 0, 4096 } }, { 0, 0, 0 } };

// where a part is, turned as enemy_draw and draw_bone do
static GmMtx part_matrix(const Enemy *e, int part)
{
    const Model *m = &types[e->type].model;
    GmMtx w = gm_one;
    int chain[16], n = 0;
    gm_turn(w.r, e->roll, e->dir, e->tilt);
    w.t[0] = e->x;
    w.t[1] = e->y;
    w.t[2] = e->z;
    for (int c = part; c >= 0 && n < 16; c = m->bones[c].parent)
        chain[n++] = c;
    while (n--) {
        int c = chain[n];
        int32_t at[3], to[3];
        for (int k = 0; k < 3; k++)
            at[k] = m->bones[c].parent < 0 ? e->pose_ofs[k] : m->bones[c].pos[k];
        gm_apply(&w, at, to);
        memcpy(w.t, to, sizeof(to));
        gm_turn(w.r, e->pose_rot[c][0], e->pose_rot[c][1], e->pose_rot[c][2]);
    }
    return w;
}

// FUN_80104ac4: part 0 in the room and parts 0-3 in part 0's frame. A part's place is
// stretched with the part it hangs on, part 1's not while the tentacle is scaled across.
static void gt_parts(const Enemy *e, const Tentacle *g, GmMtx *base, GmMtx rel[4])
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

static void gt_point(const Enemy *e, const Tentacle *g, int part, int along, int32_t out[3])
{
    GmMtx base, rel[4];
    int32_t at[3] = { along, 0, 0 };
    gt_parts(e, g, &base, rel);
    gm_apply(&rel[part], at, at);
    gm_apply(&base, at, out);
}

static int gt_id(const Enemy *e) { return (int)(e - enemies) - 1; }

static void gt_send(int id, int word) // FUN_80104c94: routine | command << 8 | sub << 16
{
    if (!enemies[1 + id].active || !is_tentacle(&enemies[1 + id]))
        return;
    gt[id].cmd = (uint8_t)(word >> 8);
    gt[id].sub = (uint8_t)(word >> 16);
}

static void gt_send_all(int word) // FUN_80104c54
{
    for (int k = 0; k < 4; k++)
        gt_send(k, word);
}

static int gt_free(uint8_t list[4])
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

// ---- the body
static void gt_order(int d) // a free tentacle strikes, by the pattern gm.a (0x801053c8)
{
    static const uint16_t orders[8][2] = { { 0x301, 0x301 }, { 0xD01, 0xD01 }, { 0x301, 0x301 }, { 0xD01, 0x301 },
                                           { 0xD01, 0x301 }, { 0xD01, 0xD01 }, { 0xD01, 0xD01 }, { 0x301, 0xD01 } };
    uint8_t list[4];
    int n = gt_free(list);
    if (!n)
        return;
    if (d < 7000)
        gm.a = 0;
    int id = list[rnd() % n];
    gt_send(id, orders[gm.a & 7][rnd_mask(1)]);
}

static void gt_die_one(void)
{
    uint8_t list[4];
    int n = gt_free(list);
    if (n)
        gt_send(list[rnd() % n], 0xE01);
}

// Leon has no health left and stands before it: it bites him to death
static int gm_kills(Enemy *e, const EnemyTarget *p)
{
    if (!p->can_grab || p->dead || p->hp >= 1 || (gm.flags & GMF_DEAD) || gm.hit || e->hp < 0)
        return 0;
    gm.hit = 1;
    gm_to(e, GM_KILL);
    game_player_damage(500);
    gm.head = 4;
    gm.hsub = 0;
    return 1;
}

static void gm_die(Enemy *e)
{
    e->hp = -1;
    gm.quake = 0xF0;
    gm.flags &= ~(GMF_FIRM | GMF_WINDOW);
    gm_word(e, 6, 0, 0x1F);
    e->state = ST_DYING;
    e->sub = 1;
    e->trigger |= 2; // the room script goes on (704 function 7)
    sound_at(e, 10);
    for (int k = 0; k < 7; k++)
        gm_bleed(e, k, 0, 0, 0, 0, 20);
    gm.head = 5;
    gm.hsub = 0;
    gm.b = 0;
    sound_at(e, 13);
}

static void gm_dying(Enemy *e)
{
    static const int16_t path[4][3] = { { 1903, -1046, -2310 }, { 1703, -2646, -750 }, { 2393, -546, 1410 }, { 1443, -2266, 1410 } };
    ModelBone *head = (ModelBone *)&types[e->type].model.bones[GM_HEAD];
    switch (e->sub) {
    case 1:
        if (gm_play(e, 0x80)) {
            gm_word(e, 7, 0, 0x1F);
            e->sub = 2;
            gm.t1 = 250;
        }
        if (gm.b >> 4 < 3) { // blood along its face
            const int16_t *from = path[gm.b >> 4], *to = path[(gm.b >> 4) + 1];
            int s = gm.b & 15;
            gm_bleed(e, GM_HEAD, from[0] + (to[0] - from[0]) / 16 * s, from[1] + (to[1] - from[1]) / 16 * s,
                     from[2] + (to[2] - from[2]) / 16 * s, 0, 20);
            gm.b++;
        }
        if (e->key == 60)
            gm.b = 0;
        if (!(e->key & 3))
            gt_die_one();
        break;
    case 2:
        if (gm_play(e, 0x80))
            gm_word(e, rnd() & 3 ? 6 : 8, 0, 0x1F);
        if (gm.t1-- == 0) {
            e->sub = 3;
            gm.flags |= GMF_REST;
            gm_word(e, 10, 0, 0x1F);
            gm.t1 = 0;
        }
        if (!(e->key & 3))
            gt_die_one();
        break;
    case 3: // sinks down and turns dark
        if (!(gm.t1 & 1) && gm_play(e, 0x80))
            e->sub = 4;
        // fall through
    case 4: {
        if ((++gm.t1 & 1) && e->body_dark < 0x50)
            e->body_dark++;
        int w = gm.w[SH_FLAT];
        gm.w[SH_FLAT] = (int16_t)(w + (w > 0xC00 ? 4 : w > 0x800 ? 8 : w > 0x400 ? 12 : 16));
        if (gm.w[SH_FLAT] > 0x1000)
            e->sub = 5;
        int down = gm.w[SH_FLAT] * 0xB86 / 4096;
        head->pos[1] = (int16_t)(4500 - down);
        e->y = down;
        break;
    }
    case 5:
        if (gm.hsub >= 5)
            e->state = ST_DEAD;
        break;
    }
}

static void gm_entrance(Enemy *e) // state 2: the scene of function 6
{
    static const uint8_t order[4] = { 0, 2, 1, 3 };
    switch (e->sub) {
    case 0:
        gm_word(e, 1, 0, 0x1F);
        memset(gm.w, 0, sizeof(gm.w));
        if (!(e->trigger & 1))
            return;
        e->sub = 1;
        e->x = -9000;
        e->z = -23400;
        gm.t1 = 0;
        e->hidden = 0;
        gm.start_y = e->pose_ofs[1];
        gm.head = 3;
        gm.hsub = 0;
        sound_at(e, 10);
        break;
    case 1: {
        int t = ++gm.t1, id = t == 10 ? 0 : t == 0x1E ? 2 : t == 0x28 ? 3 : -1;
        if (id >= 0) {
            gt[id].sub = 1;
            gt[id].sc[0] = 0;
        }
        if (t == 0x28)
            sound_at(e, 9);
        if (t != 0x5A)
            return;
        e->sub = 2;
        for (int k = 0; k < 4; k++)
            gt[k].sub = 6;
        sound_at(e, 11);
        sound_at(e, 10);
        break;
    }
    case 2: {
        int v = gm_motion(e);
        e->sub += gm_play(e, 0x80);
        gm_go(e, v);
        gm.w[SH_LIFT] = (int16_t)(((e->pose_ofs[1] - gm.start_y) * 0x113F) >> 11);
        break;
    }
    case 3:
        gm.t1 = 0;
        e->sub = 4;
        gm_word(e, 3, 0, 0x1F);
        sound_at(e, 9);
        // fall through
    case 4:
        gm_play(e, 0x80);
        if (gm.t1 == 0x1E) {
            for (int k = 0; k < 4; k++)
                gt[k].sub = 8;
            sound_at(e, 0);
        }
        if (++gm.t1 != 0x5A)
            return;
        e->sub = 5;
        gm.t1 = 0;
        sound_at(e, 10);
        break;
    case 5: {
        static const uint8_t at[4] = { 0x14, 0x28, 0x2D, 0x38 };
        gm_play(e, 0x80);
        for (int k = 0; k < 4; k++)
            if (gm.t1 == at[k]) {
                gt_send(k, 0x901);
                sound_at(e, 0);
            }
        if (++gm.t1 != 0x6E)
            return;
        e->sub = 6;
        gm.t1 = 0;
        gm_word(e, 4, 0, 0x1F);
        for (int k = 0; k < 4; k++)
            gt[k].sub = 7;
        sound_at(e, 11);
        break;
    }
    case 6: {
        int v = gm_motion(e);
        e->sub += gm_play(e, 0x80);
        gm_go(e, v);
        gm.w[SH_LIFT] = (int16_t)(((e->pose_ofs[1] - gm.start_y) * 0x227E) >> 12);
        break;
    }
    case 7:
        gm.w[SH_LIFT] = 0;
        gm_word(e, 2, 0, 0x1F);
        e->sub = 8;
        for (int k = 0; k < 4; k++)
            gt[k].sub = 9;
        sound_at(e, 10);
        // fall through
    case 8:
        e->sub += gm_play(e, 0x80);
        break;
    case 9:
        gm_word(e, 0, 0, 0x1F);
        e->sub = 10;
        gm.t1 = 0;
        sound_at(e, 9);
        // fall through
    case 10: {
        static const uint8_t at[4] = { 0x14, 0x23, 0x28, 0x32 };
        gm_play(e, 0x80);
        for (int k = 0; k < 4; k++)
            if (gm.t1 == at[k]) {
                gt_send(order[k], 0xA01);
                sound_at(e, 0);
            }
        if (++gm.t1 == 0x6E)
            e->sub = 11;
        break;
    }
    case 11:
        gm_word(e, 2, 0, 0x1F);
        e->sub = 12;
        gt_send(0, 0x40A01);
        gt_send(2, 0x40A01);
        sound_at(e, 10);
        // fall through
    case 12:
        e->sub += gm_play(e, 0x80);
        break;
    case 13:
        gm_word(e, 0, 0, 0x1F);
        e->sub = 14;
        gm.head = gm.hsub = 0;
        gm.t1 = 0x3C;
        sound_at(e, 9);
        gt_send_all(0x601);
        // fall through
    case 14:
        gm_play(e, 0x80);
        if (gm.t1-- != 0)
            return;
        gm_to(e, GM_ADVANCE);
        gm.looks = 1;
        sound_at(e, 10);
        sound_at(e, 9);
        break;
    }
}

static void gm_advance(Enemy *e) // state 1: pulls itself forward by the four
{
    static const uint8_t order[4][4] = { { 0, 2, 1, 3 }, { 1, 2, 3, 0 }, { 3, 0, 2, 1 }, { 3, 1, 2, 0 } };
    gm.flags |= GMF_FIRM;
    if (e->sub == 0) {
        gm_word(e, 5, 0, 0x1F);
        e->sub = 1;
        gt_send_all(0xB01);
        sound_at(e, 10);
        gm.b = (uint8_t)rnd_mask(3);
    }
    const uint8_t *o = order[gm.b & 3];
    if (e->sub == 1) {
        switch (e->key) {
        case 0: gt_send(o[0], 0xB01); break;
        case 7: gt_send(o[1], 0xB01); break;
        case 10: gt_send(o[2], 0xB01); break;
        case 15: gt_send(o[3], 0xB01); break;
        case 55:
            gt_send(o[0], 0x70B01);
            gt_send(o[2], 0x70B01);
            sound_at(e, 9);
            break;
        case 61:
            gt_send(o[1], 0x70B01);
            gt_send(o[3], 0x70B01);
            break;
        case 90: sound_at(e, 11); break;
        }
        int v = gm_motion(e);
        v += v >> 1;
        e->sub += gm_play(e, 0x80);
        if (e->x < 12000)
            gm_go(e, v);
        else
            gm.speed = (int16_t)v;
        return;
    }
    if (e->sub == 2) {
        gm_word(e, 2, 0, 0x1F);
        e->sub = 3;
        sound_at(e, 10);
    }
    gm_play(e, 0x80);
    if (e->key == 25) {
        gt_send(o[0], 0x90B01);
        gt_send(o[2], 0x90B01);
        sound_at(e, 9);
    }
    if (e->key == 15) {
        gt_send(o[1], 0x90B01);
        gt_send(o[3], 0x90B01);
    }
    if (e->key == 85) {
        gm_to(e, GM_WAIT);
        gm.flags &= ~GMF_FIRM;
    }
}

static void gm_wait(Enemy *e, int d) // state 0: the tentacles strike
{
    if (e->sub == 0) {
        uint8_t list[4];
        gm_word(e, 0, 0, 0x1F);
        e->sub = 1;
        gm.t1 = (int16_t)(0x78 + (rnd() & 0x1F));
        gm.b = 0;
        if (e->x < 8000 || d > 11000) {
            if (gt_free(list) == 4) {
                gm_to(e, GM_ADVANCE);
                return;
            }
            gm.b = 1;
            gm.t1 = 10;
        }
        gm.a = d < 7000 ? 0 : (uint8_t)rnd_mask(7);
    }
    if (gm_play(e, 0x80) && (rnd() & 3))
        sound_at(e, 9);
    if (!(gm.t1 & 15) && !(gm.b & 1))
        gt_order(d);
    if (gm.t1 && --gm.t1)
        return;
    gm.b |= 1;
    if (gm.busy >> 4 & ~gm.busy & 15)
        return;
    int next = GM_BACK;
    if ((rnd() & 3) && e->x < 10000)
        next = GM_ADVANCE;
    if (d > 10000)
        next = GM_ADVANCE;
    if (e->x > 9000 && !(rnd() & 1))
        next = GM_BACK;
    if (e->x < 7000 && !(rnd() & 1))
        next = GM_ADVANCE;
    gm_to(e, next);
}

static void gm_back(Enemy *e, int d) // state 3
{
    gm.flags |= GMF_FIRM;
    if (e->sub == 0) {
        gm_word(e, 2, 0, 0x1F);
        e->sub = 1;
        gm.t1 = gm.t2 = 0;
        gm.b = 0;
        sound_at(e, 11);
        gm.a = (uint8_t)rnd_mask(7);
    }
    if (gm.b == 0 && ++gm.t1 == 0x32) {
        gm.b = 1;
        sound_at(e, 11);
    }
    if (gm.b == 1 && gm.t1-- == 1) {
        gm.b = 2;
        sound_at(e, 10);
    }
    gm.speed = gm.t1;
    if (e->x > 4000)
        e->x -= gm.t1;
    if (gm_play(e, 0x80)) {
        gm_to(e, GM_WAIT);
        gm.flags &= ~GMF_FIRM;
    }
    if (!(gm.t2++ & 0x1F))
        gt_order(d);
}

// Leon in its mouth (0x80103780): drawn to the point both moves start from, then along with it
static void gm_victim_tick(Enemy *e)
{
    const EnemyType *t = &types[e->type];
    const Model *m = &t->leon;
    if (gm.victim <= 0 || !m->data)
        return;
    int anim = 0, key = gm.victim - 1, count = m->anims[anim].count;
    int16_t to = (int16_t)((grab.dir + 16384) & 32767);
    int32_t x, z;
    grab_place(m, anim, key < count ? key : count - 1, &x, &z);
    if (key <= 8) {
        gm.vx += (x - gm.vx) >> 1;
        gm.vz += (z - gm.vz) >> 1;
        x = gm.vx;
        z = gm.vz;
        int diff = ((to - grab.anim + 16384) & 32767) - 16384;
        grab.anim = (grab.anim + (diff > 0x800 ? 0x800 : diff < -0x800 ? -0x800 : diff)) & 32767;
        if (key == 0 || key == 8)
            game_player_voice(1);
    } else {
        grab.anim = to;
    }
    game_player_pose(m, anim, key < count ? key : count - 1, x, z, (int16_t)grab.anim);
    if (key < count)
        gm.victim++;
}

static void gm_bite(Enemy *e, const EnemyTarget *p) // state 4
{
    int32_t ox, oz;
    if (e->sub == 0) {
        gm_word(e, 9, 0, 7);
        e->sub = 1;
        turned_offset(&types[e->type].model, e->anim, 0, e->dir, &ox, &oz);
        grab.ax = e->x - ox;
        grab.az = e->z - oz;
        grab.dir = e->dir;
        grab.anim = p->dir; // here: the way he faces
        gm.vx = (int16_t)p->x;
        gm.vz = (int16_t)p->z;
        gm.victim = 1;
        game_player_grabbed(1);
        sound_at(e, 6);
    }
    if (e->sub == 1) {
        if (e->key == 10)
            sound_at(e, 7);
        if (e->key >= 16 && e->key < 16 + 14)
            gm_bleed(e, GM_MOUTH, 0, 0, 0, 256, 20);
        turned_offset(&types[e->type].model, e->anim, e->key, e->dir, &ox, &oz);
        e->x = grab.ax + ox;
        e->z = grab.az + oz;
        if (gm_play(e, 0x200))
            e->sub = 2;
        return;
    }
    if (e->sub == 2) {
        gm_word(e, 2, 0, 7);
        e->sub = 3;
        sound_at(e, 10);
        gm.t2 = 0x96;
    }
    gm_play(e, 0x200);
    if (gm.t2 && --gm.t2)
        return;
    if (gm.w[SH_SWAY] < 6000 && gm.head == 4)
        gm.head = gm.hsub = 0;
}

// ---- its head
// To and fro between two shapes: up to more than high, then under low, faster and faster up to
// a limit and slowing past the end
static void gm_swing(int high, int low)
{
    int16_t *s = &gm.w[SH_SWAY];
    int up = gm.hsub == 1, step = up ? 6 : 8, top = up ? 0xA2 : 0xC0;
    if (up)
        gm.w[SH_SNAP] >>= 1;
    *s += up ? gm.hv : -gm.hv;
    if (gm.hv < top && !gm.hb) {
        gm.hv += step;
        if (gm.hv >= top) {
            gm.hb = 1;
            gm.hv = (int16_t)top;
        }
    }
    if (up ? *s > high : *s < low) {
        gm.hv -= step;
        if (gm.hv < 0) {
            gm.hsub = up ? 2 : 1;
            gm.hv = up ? 8 : 6;
            gm.hb = 0;
        }
    }
}

static int gm_mouth_near(const Enemy *e, const EnemyTarget *p, int32_t r)
{
    int64_t dx = p->x - (e->x + gm.box + 900), dz = p->z - e->z;
    return dx * dx + dz * dz < (int64_t)r * r;
}

static void gm_snap(Enemy *e, const EnemyTarget *p) // mode 1: the head darts at him
{
    switch (gm.hsub) {
    case 0:
        gm.hsub = 1;
        gm.ht = gm.hv = 0;
        gm.hb = 0;
        // fall through
    case 1:
        gm.w[SH_SNAP] >>= 1;
        gm.w[SH_SWAY] -= gm.ht;
        if (gm.w[SH_SWAY] < -0xFD0)
            gm.hsub = 2;
        gm.w[SH_SNAP] += gm.ht >> 1;
        gm.ht += 0x20;
        break;
    case 2:
        gm.w[SH_SWAY] += gm.ht;
        if (gm.w[SH_SWAY] > 0)
            gm.w[SH_SWAY] = 0;
        gm.w[SH_SNAP] += gm.ht;
        if (gm.w[SH_SNAP] > 0x15C4) {
            gm.hsub = 3;
            gm.hv = 15;
            sound_at(e, 6);
        }
        e->x += gm.ht >> 3;
        if (e->x > 12000)
            e->x -= gm.ht >> 3;
        if (gm.ht >> 3 > 10)
            gm.quake = 4;
        gm.box += 500;
        if (gm.box > 0xE74)
            gm.box = 0xE74;
        if (gm_mouth_near(e, p, 1500) && !p->dead && !gm.hit &&
            (p->can_grab || (!gm.hb && p->hp >= 0 && p->hurt && p->swatted))) {
            gm.hit = 1;
            game_player_damage_spare(40);
            game_player_hurt(2);
            gm.hb = 10;
            sound_at(e, 14);
        }
        gm.ht += 0x100;
        break;
    case 3:
        if (gm.hv-- == 0)
            gm.hsub = 4;
        gm.w[SH_SNAP] += 0x40 - (gm.hv & 1) * 0x100;
        break;
    case 4:
        gm.w[SH_SNAP] -= gm_mouth_near(e, p, 3000) ? 0x60 : 0x40;
        if (gm.w[SH_SNAP] < 0) {
            gm.w[SH_SNAP] = 0;
            gm.head = gm.hsub = 0;
            gm.pause = 5;
        }
        gm.box -= 15;
        if (gm.box < 0x898)
            gm.box = 0x898;
        break;
    }
    if (gm.hb) {
        gm.hb--;
        gm_bleed(e, GM_MOUTH, 1200, 0x138, 0x100, 128, 30);
        gm_bleed(e, GM_MOUTH, 1400, 0x138, 0x100, 128, 30);
        game_blood(rnd() & 1, p->x, p->y - 1400, p->z, (int16_t)(rnd() << 7), 20, p->y);
    }
}

static void gm_head_tick(Enemy *e, const EnemyTarget *p, uint32_t d)
{
    // how far the head sways to its first shape in the entrance (0x80105828)
    static const int16_t gape[110] = {
        -15, -30, -50, -70, -60, -30, 0, 31, 64, 99, 136, 175, 215, 257, 301, 341, 384, 414, 440, 460, 467, 473,
        478, 482, 478, 490, 483, 497, 488, 503, 492, 506, 493, 508, 493, 509, 494, 511, 496, 512, 497, 511, 497, 511,
        496, 510, 495, 510, 495, 509, 494, 508, 493, 507, 492, 506, 491, 505, 490, 504, 489, 503, 488, 502, 487, 500,
        485, 473, 461, 449, 437, 425, 410, 400, 390, 380, 370, 358, 344, 330, 315, 300, 285, 270, 256, 240, 222, 202,
        183, 168, 150, 135, 110, 95, 80, 65, 50, 38, 20, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0 };
    int16_t *sway = &gm.w[SH_SWAY];
    switch (gm.head) {
    case 0: // sways, looks for a chance
        if (gm.hsub == 0) {
            gm.hsub = 1;
            gm.hv = 6;
            gm.hb = 0;
        }
        gm_swing(8000, -0x224);
        if (d < 6000 && !gm.pause && in_cone(e, p->x, p->z, 0x80) && p->can_grab && !p->dead && !gm.hit &&
            !(gm.flags & GMF_DEAD) && e->state != ST_DYING) {
            if (!gm_kills(e, p)) {
                gm.head = 1;
                gm.hsub = 0;
            }
        }
        break;
    case 1:
        gm_snap(e, p);
        break;
    case 3: // the entrance
        switch (gm.hsub) {
        case 0:
            gm.hsub = 1;
            gm.hv = 6;
            gm.hb = 0;
            // fall through
        case 1:
            gm_swing(0x2134, -0x418);
            break;
        case 2:
            gm_swing(0x2134, -0x418);
            if (*sway >= 1 && *sway <= 0x7FF)
                gm.hsub = 6;
            break;
        case 6:
            gm.hc = 0;
            gm.hsub = 7;
            // fall through
        case 7:
            *sway = (int16_t)(8000 - 0x18 * gape[gm.hc]);
            if (++gm.hc == 110)
                gm.hsub = 6;
            break;
        }
        break;
    case 4: // chews on Leon
        switch (gm.hsub) {
        case 0:
            gm.hsub = 1;
            gm.ht = gm.hv = 0;
            // fall through
        case 1:
            if (gm.w[SH_SNAP]) {
                gm.w[SH_SNAP] >>= 1;
                gm.ht = 0x400;
            }
            *sway -= gm.ht;
            if (*sway < -4048)
                gm.hsub = 2;
            gm.ht += 32;
            break;
        case 2:
            *sway += gm.ht;
            if (*sway <= 10000)
                break;
            gm.hsub = 3;
            gm.hb = (uint8_t)(64 + (rnd() & 63));
            gm.ht = 0;
            gm.hv = (int16_t)(rnd() + 2 * rnd() + 4 * rnd() + 8 * rnd() + 16 * rnd());
            sound_at(e, rnd() & 1 ? 6 : 14);
            gm_bleed(e, GM_MOUTH, 0, 0, 0, 256, 20);
            gm_bleed(e, GM_MOUTH, 0, 0, 0, 256, 20);
            break;
        case 3:
            *sway -= gm.ht;
            if (*sway < gm.hv) {
                gm.hsub = 2;
                gm.ht = (int16_t)(0x800 + rnd() * 4);
            }
            gm.ht += gm.hb;
            break;
        }
        break;
    case 5: // dies
        switch (gm.hsub) {
        case 0:
            gm.hsub = 1;
            gm.ht = gm.hv = 0;
            // fall through
        case 1:
            gm.w[SH_SNAP] >>= 1;
            *sway -= gm.ht;
            if (*sway < -4048)
                gm.hsub = 2;
            gm.ht += 32;
            break;
        case 2:
            *sway += 32 + rnd() * 4 * (gm.hv & 1 ? -1 : 1);
            if (*sway > 8000)
                *sway = 8000;
            if (*sway < -5000)
                *sway = -5000;
            if (++gm.hv > 300)
                gm.hsub = 3;
            if (gm.hv & 1)
                gm_bleed(e, GM_MOUTH, 0, 0, 0, 128, gm.hv > 250 ? 10 : 20);
            break;
        case 3:
            *sway += 64;
            if (*sway > 12000)
                gm.hsub = 4;
            break;
        case 4:
            *sway -= 128;
            if (*sway < 0)
                gm.hsub = 5;
            break;
        }
        break;
    }
}

// its upper part turns after Leon (FUN_8001797c: 8 a frame, +-0xd4)
static void gm_look(Enemy *e, const EnemyTarget *p)
{
    int32_t at[3];
    int want = 0;
    if (gm.looks && e->state != ST_DYING) {
        bone_point(e, 1, NULL, &at[0], &at[1], &at[2]);
        int to = (int)(atan2f((float)-(p->z - at[2]), (float)(p->x - at[0])) * 4096.0f / 6.2831853f);
        want = ((to - e->dir / 8 - e->pose_rot[1][1] / 8 + 2048) & 0xFFF) - 2048;
        want = want > 0xD4 ? 0xD4 : want < -0xD4 ? -0xD4 : want;
    }
    int step = want - gm.look;
    gm.look += step > 8 ? 8 : step < -8 ? -8 : step;
}

static void gm_shake(void) // FUN_80104cac: the picture, by the body's way and what strikes the carriage
{
    int weak = gm.quake || gm.speed > 20;
    if (gm.quake)
        gm.quake--;
    for (int k = 0; k < 4; k++)
        weak |= gt[k].quake;
    int strong = gm.speed > 120;
    if (!weak && !strong && !gm.shaking)
        return;
    gm.shaking = weak || strong;
    flag_set(1, 0x1C, weak != 0);
    flag_set(1, 0x1D, strong);
}

static void gm_push_leon(Enemy *e, const EnemyTarget *p) // its two cylinders: he gives way
{
    const Body *b;
    int n = bodies(e, &b);
    if (p->held || p->dead || flag_get(2, 7))
        return;
    for (; n > 0; n--, b++) {
        int32_t x, z;
        body_at(e, b, &x, &z);
        float dx = (float)(p->x - x), dz = (float)(p->z - z), dist = sqrtf(dx * dx + dz * dz);
        float over = b->radius + LEON_RADIUS - dist;
        if (over > 0) {
            game_player_shove((int32_t)(dx * over / (dist + 1)), (int32_t)(dz * over / (dist + 1)));
            return;
        }
    }
}

static void gm_flinch(Enemy *e) // 0x80102adc
{
    gm.flags |= GMF_FIRM;
    if (e->sub == 0) {
        gm_word(e, 8, 0, 0x1F);
        e->sub = 1;
        sound_at(e, 12);
    }
    if (e->key == 15)
        sound_at(e, 9);
    int v = gm_motion(e);
    if (gm_play(e, 0x80)) {
        gm_to(e, GM_WAIT);
        gm.flags &= ~GMF_FIRM;
    }
    gm_go(e, v);
}

static void gm_tick(Enemy *e, const EnemyTarget *p, uint32_t d)
{
    gm.speed = 0;
    gm.hit = 0;
    if ((gm.flags & GMF_WINDOW) && gm.window-- == 0) { // a point less every 16 frames
        if (gm.points)
            gm.points--;
        gm.window = 15;
        if (!gm.points)
            gm.flags &= ~GMF_WINDOW;
    }
    if (e->state != ST_DYING && e->state != GM_FLINCH && (gm.flags & (GMF_FIRM | GMF_DEAD)) == GMF_DEAD)
        gm_die(e);
    if (e->state == GM_WAIT && e->x > 9000 && d < 6000 && in_cone(e, p->x, p->z, 0x80))
        gm_kills(e, p);
    switch (e->state) {
    case GM_WAIT: gm_wait(e, (int)d); break;
    case GM_ADVANCE: gm_advance(e); break;
    case GM_ENTER: gm_entrance(e); break;
    case GM_BACK: gm_back(e, (int)d); break;
    case GM_KILL: gm_bite(e, p); break;
    case GM_FLINCH: gm_flinch(e); break;
    case ST_DYING: gm_dying(e); break;
    }
    gm_victim_tick(e);
    if (gm.pause)
        gm.pause--;
    if ((gm.flags & (GMF_FIRM | GMF_DEAD)) == (GMF_FIRM | GMF_DEAD)) { // shot dead on the way
        if (!(e->key & 7)) {
            gm_bleed(e, 0, 0, 0, 0, 128, 15);
            gm_bleed(e, GM_MOUTH, 0, 0, 0, 128, 15);
            gm_bleed(e, 5, 0, 0, 0, 128, 15);
        } else if ((e->key & 7) == 4) {
            gm_bleed(e, 6, 0, 0, 0, 128, 15);
            gm_bleed(e, 1, 1200, 400, 0, 128, 15);
        }
    }
    gm_eyes(e);
    gm_shake();
    gm_head_tick(e, p, d);
    gm_look(e, p);
    gm_bodies[1].ahead = gm.box;
    gm_push_leon(e, p);
}

static void gm_spawn(Enemy *e)
{
    memset(&gm, 0, sizeof(gm));
    bk_reset();
    ((ModelBone *)&types[e->type].model.bones[GM_HEAD])->pos[1] = 4500;
    e->hp = easy() ? 400 : 600;
    e->dir = 0; // whatever the script says
    e->hidden = 1;
    gm.box = 0x898;
    gm_word(e, 0, 0, 0);
    gm_play(e, 0x100);
    gm_to(e, GM_ENTER);
}

// Effects of the grenades and of fire on its front: x, y, z from its head part
static void gm_burst(const Enemy *e, int id, int sub, int size, int part, int x, int y, int z)
{
    int32_t at[3], local[3] = { x, y, z };
    bone_point(e, part, local, &at[0], &at[1], &at[2]);
    game_enemy_effect(id, sub, at[0], at[1], at[2], size / 64, e->dir / 8);
}

// Hit (0x801025c8, dying 0x80102be8). Its front is a wall 0xc6f before its place: the blood
// comes out where Leon's line meets it.
static void gm_shot(Enemy *e, int weapon, int32_t lx, int32_t lz, int16_t dir)
{
    static const uint8_t points[21] = { 0, 5, 5, 5, 5, 14, 20, 14, 20, 14, 14, 14, 5, 5, 20, 1, 1, 20, 1, 0, 0 }; // 0x80105407
    int32_t c = cosLerp(dir), s = -sinLerp(dir), z = e->z, x = e->x + 0xC6F, y = -1400;
    if (c < -0x40) {
        z = lz + s * (x - lx) / c;
        z = z > -0x5014 ? -0x5014 : z < -26000 ? -26000 : z;
        if (weapon != 0x10 && !(weapon >= 9 && weapon <= 12)) {
            if (weapon == 1)
                z = lz;
            game_blood(rnd() & 1, x, y, z, dir + 16384, 20, 0);
            game_blood(rnd() & 1, x + 500, y, z - rnd() + 128, dir + 16384, 15, 0);
            if (z >= -23999 && z < -23999 + 0x5DB) { // into its mouth
                int16_t back = (int16_t)((dir + 16384) & 32767);
                game_blood(0, e->x + gm.box + 500, y, e->z, back, 25, 0);
                game_blood(1, e->x + gm.box + 500, y, e->z, back, 25, 0);
                if (weapon != 1)
                    sound_at(e, 8);
            }
        }
    }
    int32_t head[3];
    bone_point(e, GM_HEAD, NULL, &head[0], &head[1], &head[2]);
    int dx = (int)(x - head[0]), dy = (int)(y - head[1]), dz = (int)(z - head[2]);
    if (weapon == 9 || weapon == 0x11) { // 0x80102228
        gm_burst(e, 5, 4, 0x2710, GM_HEAD, dx, dy, dz);
        gm_burst(e, 4, 0xF, 0x1000 + rnd() * 4, GM_HEAD, dx, dy, dz);
    } else if (weapon == 10) { // 0x80101da8
        static const int16_t by[4] = { -812, -1224, 812, 1224 };
        gm_burst(e, 5, 4, 0x2710, GM_HEAD, dx, dy, dz);
        gm_burst(e, 4, 0xF, 0x1000 + rnd() * 4, GM_HEAD, dx, dy, dz);
        gm_burst(e, 5, 4, 0x2710, GM_HEAD, dx + 800, dy, dz);
        for (int k = 0; k < 4; k++)
            gm_burst(e, 5, 4, (k & 1 ? 4000 : 8000) + rnd() * 4, GM_HEAD, dx, dy + 256 - 2 * rnd(), dz + by[k]);
    } else if (weapon == 11) { // 0x80101ffc
        static const int16_t by[4] = { 0, -612, 612, 0 };
        for (int k = 0; k < 4; k++)
            gm_burst(e, 4, 0xF, (k == 3 ? 6000 : 8000) + rnd() * 4, GM_HEAD, dx + (k ? 0 : 800), dy + 256 - 2 * rnd(), dz + by[k]);
    } else if (weapon == 14) { // 0x801022dc
        static const int16_t at[4][3] = { { 4241, 2356, 256 }, { 4241, 3756, 1296 }, { 3441, 2856, -1104 }, { 1741, 756, 196 } };
        for (int k = 0; k < 4; k++)
            gm_burst(e, 6, 0, 0x2838 + rnd() * 4, 0, at[k][0] - 2 * rnd(), at[k][1] - 2 * rnd(), at[k][2] - 2 * rnd());
        gm_burst(e, 4, 0xF, 6000 + rnd() * 4, 0, at[0][0] - 256, at[0][1] - 256, 0);
    }
    if (e->hp < 0) {
        gm.quake = 0xF0;
        if (gm.flags & GMF_FIRM) { // it dies when the move is over
            e->hp = 0;
            gm.flags |= GMF_DEAD;
        } else {
            gm_die(e);
        }
        return;
    }
    int n = weapon >= 0 && weapon < 21 ? points[weapon] : 0;
    if (n > 10)
        gm.quake = 7;
    if ((gm.flags & GMF_FIRM) || e->state == GM_ENTER || e->state == GM_KILL)
        return;
    gm.points += (uint8_t)n;
    if (!(gm.flags & GMF_WINDOW)) {
        gm.flags |= GMF_WINDOW;
        gm.window = 15;
    }
    if (gm.points < 15)
        return;
    gm.points = gm.window = 0;
    gm.flags = (uint8_t)((gm.flags & ~GMF_WINDOW) | GMF_FIRM);
    gm_to(e, GM_FLINCH);
}

// ---- drawing
// The skins' matrices go into the matrix stack from slot 16 on, the mesh's list restores the
// one of each corner (tools/em2ds.py: part A and B, A's weight, the rest offset of each).
static void gm_skin(const uint8_t *skin, const GmMtx *rel)
{
    int n = skin[0] | skin[1] << 8;
    for (int k = 0; k < n; k++) {
        const uint8_t *r = skin + 2 + 16 * k;
        const GmMtx *a = &rel[r[0]], *b = &rel[r[1]];
        int16_t v[7];
        memcpy(v, r + 2, sizeof(v));
        int32_t oa[3] = { v[1], v[2], v[3] }, ob[3] = { v[4], v[5], v[6] }, ta[3], tb[3], w = v[0];
        gm_apply(a, oa, ta);
        gm_apply(b, ob, tb);
        m4x3 m;
        for (int row = 0; row < 3; row++) {
            for (int col = 0; col < 3; col++)
                m.m[3 * col + row] = (a->r[row][col] * w + b->r[row][col] * (4096 - w)) >> 12;
            m.m[9 + row] = (ta[row] * w + tb[row] * (4096 - w)) >> 12;
        }
        glPushMatrix();
        glMultMatrix4x3(&m);
        glStoreMatrix(GM_SKIN_SLOT + k);
        glPopMatrix(1);
    }
}

// Ada's trunk (FUN_800189bc; Leon's clothes 0x0A: FUN_80018d6c), for the display list of mesh 0: the
// parts' places from the pose, in the frame the character is drawn in. The head is not in it.
void model_skin(const Model *m, const uint8_t *skin, const int32_t (*rot)[3], const int32_t ofs[3])
{
    GmMtx rel[SKIN_BONES];
    for (int b = 0; b < m->header->num_bones && b < SKIN_BONES; b++) {
        const ModelBone *bone = &m->bones[b];
        rel[b] = gm_one;
        if (bone->parent >= 0 && bone->parent < b) {
            int32_t at[3] = { bone->pos[0], bone->pos[1], bone->pos[2] };
            rel[b] = rel[bone->parent];
            gm_apply(&rel[bone->parent], at, rel[b].t);
        } else {
            memcpy(rel[b].t, ofs, sizeof(rel[b].t));
        }
        gm_turn(rel[b].r, rot[b][0], rot[b][1], rot[b][2]);
    }
    gm_skin(skin, rel);
}

// is it a skin model_skin can draw, of size bytes?
int model_skin_ok(const Model *m, const uint8_t *skin, uint32_t size)
{
    int n = size >= 2 ? skin[0] | skin[1] << 8 : 0;
    if (n < 1 || n > SKIN_MATRICES || size != 2u + 16 * n)
        return 0;
    for (int k = 0; k < n; k++)
        for (int p = 0; p < 2; p++)
            if (skin[2 + 16 * k + p] >= SKIN_BONES || skin[2 + 16 * k + p] >= m->header->num_bones)
                return 0;
    return 1;
}

static void gm_turn_gl(const int32_t r[3][3]) // the current matrix times r
{
    m4x3 m;
    for (int row = 0; row < 3; row++) {
        for (int col = 0; col < 3; col++)
            m.m[3 * col + row] = r[row][col];
        m.m[9 + row] = 0;
    }
    glMultMatrix4x3(&m);
}

static void gm_lists(const EnemyType *t, int mesh)
{
    const Model *m = &t->model;
    for (int p = 0; p < t->pages; p++) {
        uint32_t off = m->lists[mesh * t->pages + p];
        if (!off)
            continue;
        glBindTexture(0, t->tex[p]);
        glCallList((const u32 *)((const uint8_t *)m->data + off));
    }
}

// A mesh between its shapes (FUN_80048738; weights 4096 = 1): its corners in the lists are
// written anew
static void morph_lists(const EnemyType *t, const int16_t *shape, int shapes, int n, int corners, const uint16_t *at_words,
                        const int16_t *weight)
{
    const uint16_t *which = (const uint16_t *)(shape + shapes * n * 3);
    static int16_t v[MORPH_VERTICES][3];
    for (int k = 0; k < n; k++)
        for (int c = 0; c < 3; c++) {
            int32_t at = shape[k * 3 + c];
            for (int s = 0; s < shapes - 1; s++)
                if (weight[s])
                    at = (at * (4095 - weight[s]) + shape[((s + 1) * n + k) * 3 + c] * weight[s]) >> 12;
            v[k][c] = (int16_t)at;
        }
    uint32_t *words = (uint32_t *)t->model.data;
    for (int k = 0; k < corners; k++) {
        const int16_t *q = v[which[k]];
        words[at_words[k]] = (uint16_t)q[0] | (uint32_t)(uint16_t)q[1] << 16;
        words[at_words[k] + 1] = (uint16_t)q[2];
    }
    uint32_t from = at_words[0], to = at_words[corners - 1] + 2u;
    DC_FlushRange(words + from, (to - from) * 4);
}

static void morph(const EnemyType *t, const int16_t *weight)
{
    uint16_t h[4];
    memcpy(h, t->morph, sizeof(h));
    morph_lists(t, (const int16_t *)(t->morph + 8), h[1], h[2], h[3], t->morph_at, weight);
}

// Ben's or Irons' torso between closed (0) and torn open (4096, the last shape), and what hangs
// on it: the head and the arms
static void chest_shape(EnemyType *t, int16_t weight)
{
    if (!t->chest || t->chest_shown == weight)
        return;
    t->chest_shown = weight;
    const int16_t *c = t->chest;
    int shapes = c[CH_SHAPES];
    int16_t w[8] = { 0 };
    if (shapes > 8)
        return;
    w[shapes - 2] = weight;
    const int16_t *q = c + CH_DATA;
    for (int k = 0; k < c[CH_PARTS]; k++, q += 1 + 3 * shapes) {
        ModelBone *b = (ModelBone *)&t->model.bones[q[0]]; // the asset lies in main memory
        if (q[0] < t->model.header->num_bones)
            for (int i = 0; i < 3; i++)
                b->pos[i] = (int16_t)(weight ? (q[1 + i] * (4095 - weight) + q[1 + 3 * (shapes - 1) + i] * weight) >> 12 : q[1 + i]);
    }
    for (int k = 0; k < CHEST_LISTS; k++) {
        morph_lists(t, q + 3, shapes, q[1], q[2], t->chest_at[k], w);
        q += 3 + shapes * q[1] * 3 + q[2];
    }
}

static ShapePart *shape_part(const Enemy *e, int part)
{
    const EnemyType *t = &types[e->type];
    for (int k = 0; t->shape_parts && k < t->shapes[SH_PARTS]; k++)
        if (t->shape_parts[k].rec[SP_PART] == part)
            return &t->shape_parts[k];
    return NULL;
}

// where the shapes of a part put the bones from first on: all of them (FUN_800485d0, all 1) or
// those that hang on it
static void shape_places(Enemy *e, const ShapePart *p, int all)
{
    const EnemyType *t = &types[e->type];
    int bones = t->shapes[SH_BONES], part = p->rec[SP_PART];
    const int16_t *rest = t->shapes + SH_PLACES;
    for (int b = 1; b < bones; b++) {
        if (!all && t->model.bones[b].parent != part)
            continue;
        ModelBone *bone = (ModelBone *)&t->model.bones[b]; // the asset lies in main memory
        for (int c = 0; c < 3; c++) {
            int32_t at = rest[b * 3 + c];
            for (int k = 0; k < p->rec[SP_SHAPES] - 1; k++)
                if (p->w[k])
                    at = (at * (4095 - p->w[k]) + rest[(p->rec[SP_ROWS + k] * bones + b) * 3 + c] * p->w[k]) >> 12;
            bone->pos[c] = (int16_t)at;
        }
    }
}

// the weight of shape k (1: the first past the rest) of a part, 4096 = 1
static int shape_get(const Enemy *e, int part, int k)
{
    const ShapePart *p = shape_part(e, part);
    return p && k < p->rec[SP_SHAPES] ? p->w[k - 1] : 0;
}

static void shape_set(Enemy *e, int part, int k, int w)
{
    ShapePart *p = shape_part(e, part);
    if (!p || k >= p->rec[SP_SHAPES])
        return;
    p->w[k - 1] = (int16_t)w;
    p->dirty = 1;
    shape_places(e, p, 0);
}

static void shape_place_all(Enemy *e, int part)
{
    const ShapePart *p = shape_part(e, part);
    if (p)
        shape_places(e, p, 1);
}

static void shapes_draw(const EnemyType *t)
{
    for (int k = 0; t->shape_parts && k < t->shapes[SH_PARTS]; k++) {
        ShapePart *p = &t->shape_parts[k];
        if (!p->dirty)
            continue;
        p->dirty = 0;
        morph_lists(t, p->rec + SP_ROWS + p->rec[SP_SHAPES] - 1, p->rec[SP_SHAPES], p->rec[SP_VERTICES], p->rec[SP_CORNERS],
                    p->at, p->w);
    }
}

// An iris goes to its place (to_v, to_u) like on a spring: 1 a frame faster, two thirds of the
// speed when it has passed it (0x80106804, 0x8010a250, 0x80104de8)
static void eye_axis(int8_t *at, int to, int16_t *speed, int16_t *push, int low, int high)
{
    int was = *push;
    if (to < *at)
        *push = -1;
    if (*at < to)
        *push = 1;
    if (*push == -was)
        *speed = *speed * 2 / 3;
    if (*at == to && abs(*speed) < 3)
        *push = *speed = 0;
    *speed += *push;
    int v = (int8_t)(*at + *speed);
    *at = (int8_t)(v > high ? high : v < low ? low : v);
}

static void eye_step(Eye *y, int v_low, int v_high, int u_low, int u_high)
{
    eye_axis(&y->v, y->to_v, &y->dv, &y->av, v_low, v_high);
    eye_axis(&y->u, y->to_u, &y->du, &y->au, u_low, u_high);
}

// The light of game_light_character (main.c) halved for one part, a colour added; NULL: whole again
static void part_light(const uint8_t *tint)
{
    const uint8_t *l = game_light_record(-1);
    if (!l)
        return;
    int c[3], full = tint ? 15 : 31;
    for (int k = 0; k < 3; k++)
        c[k] = ((l[13 + k] >> (tint != NULL)) + (tint ? tint[k] : 0)) >> 3;
    glMaterialf(GL_DIFFUSE, RGB15(full, full, full));
    glMaterialf(GL_EMISSION, RGB15(c[0], c[1], c[2]));
}

// A part drawn in a colour of its own (part + 0x70, 128 = as it is) in the room's light. NULL: back
static void part_colour(const uint8_t *rgb)
{
    const uint8_t *l = game_light_record(-1);
    int full[3], c[3];
    if (!l || !rgb) {
        part_light(NULL);
        return;
    }
    for (int k = 0; k < 3; k++) {
        full[k] = rgb[k] > 127 ? 31 : rgb[k] >> 2;
        c[k] = l[13 + k] * rgb[k] >> 10;
        c[k] = c[k] > 31 ? 31 : c[k];
    }
    glMaterialf(GL_DIFFUSE, RGB15(full[0], full[1], full[2]));
    glMaterialf(GL_EMISSION, RGB15(c[0], c[1], c[2]));
}

static void eye_shift(int u, int v) // the texture coordinates of what is drawn next, in texels
{
    glMatrixMode(GL_TEXTURE);
    glLoadIdentity();
    if (u || v)
        glTranslatef32(u * 65536, v * 65536, 0);
    glMatrixMode(GL_MODELVIEW);
}

static void gm_shape(const EnemyType *t) // the head's
{
    if (!t->morph || (gm.shown_ok && !memcmp(gm.shown, gm.w, sizeof(gm.w))))
        return;
    morph(t, gm.w);
    memcpy(gm.shown, gm.w, sizeof(gm.w));
    gm.shown_ok = 1;
}

static void gm_draw(const EnemyType *t, const Enemy *e)
{
    const Model *m = &t->model;
    GmMtx base = gm_one, rel[4];
    if (!t->skin || (is_tentacle(e) && gt[gt_id(e) & 3].sc[0] <= 0)) // drawn in: nothing of it to see
        return;
    glPushMatrix();
    if (is_tentacle(e)) {
        const Tentacle *g = &gt[gt_id(e) & 3];
        gt_parts(e, g, &base, rel);
        glTranslatef32(base.t[0], base.t[1], base.t[2]);
        if (g->across) // squeezed along the room's axes, else along its first part (FUN_800195cc)
            glScalef32(g->sc[0], g->sy, g->sz);
        gm_turn_gl(base.r);
        if (!g->across)
            glScalef32(g->sc[0], g->sy, g->sz);
        gm_skin(t->skin, rel);
        gm_lists(t, 0);
    } else {
        gm_turn(base.r, 0, e->dir, 0);
        base.t[0] = e->x;
        base.t[1] = e->y;
        base.t[2] = e->z;
        int32_t ofs[3] = { e->pose_ofs[0], e->pose_ofs[1], e->pose_ofs[2] }, at[3];
        gm_apply(&base, ofs, at);
        gm_turn(base.r, e->pose_rot[0][0], e->pose_rot[0][1], e->pose_rot[0][2]);
        for (int k = 0; k < 4; k++) {
            rel[k] = gm_one;
            for (int c = 0; c < 3 && k; c++)
                rel[k].t[c] = m->bones[k].pos[c];
        }
        gm_turn(rel[1].r, e->pose_rot[1][0], (e->pose_rot[1][1] + gm.look * 8) & 32767, e->pose_rot[1][2]);
        gm_shape(t);
        gm_eyes_draw(t);
        if (e->body_dark)       // dying: to 48, 48, 64 of 128 (0x801034f4)
            part_colour((const uint8_t[3]){ 128 - e->body_dark, 128 - e->body_dark, e->body_dark > 64 ? 64 : 128 - e->body_dark });
        glTranslatef32(at[0], at[1], at[2]);
        gm_turn_gl(base.r);
        gm_skin(t->skin, rel);
        for (int k = 2; k < 4; k++) {
            glPushMatrix();
            glTranslatef32(rel[k].t[0], rel[k].t[1], rel[k].t[2]);
            gm_lists(t, k);
            glPopMatrix(1);
        }
        glPushMatrix();
        gm_lists(t, 0);
        glPopMatrix(1);
        if (e->body_dark)
            part_light(NULL);
    }
    glPopMatrix(1);
}

// ---------------------------------------------------------------- the second tyrant's end
// Routine 3 (0x8010346c): he stands at (-14547, -14636), Leon aims from (-19025, -20861) in cut
// 11 while the script's function 15 speaks (member 0x18 = 1, back 3); the rocket leaves his hand
// (not to be seen himself) 10000, 5000 and 3000 in front of him in cuts 8, 9 and 10; he bursts, 15
// of his parts fly off; when the voice has ended Leon and the pieces are back where the shot fell
// and the flag of his death is set. The polygons of the other parts fly apart (sut_fly).
#define SUT_X -14547
#define SUT_Z -14636
static const uint8_t sut_parts[SUT_PIECES] = { 1, 2, 4, 6, 8, 9, 10, 11, 12, 14, 15, 16, 17, 18, 19 };
#define SUT_SMOKES(part) ((part) != 8 && (part) < 15 && ((part) < 9 || (part) > 11)) // 0x8010465a

static void sut_part(const Enemy *e, int part, GmMtx *out)
{
    const Model *m = &types[e->type].model;
    int chain[16], n = 0;
    for (int b = part; b >= 0 && n < 16; b = m->bones[b].parent)
        chain[n++] = b;
    *out = gm_one;
    gm_turn(out->r, 0, e->dir, 0);
    out->t[0] = e->x;
    out->t[1] = e->y;
    out->t[2] = e->z;
    while (n--) {
        int b = chain[n];
        int32_t at[3], to[3];
        for (int c = 0; c < 3; c++)
            at[c] = m->bones[b].parent < 0 ? e->pose_ofs[c] : m->bones[b].pos[c];
        gm_apply(out, at, to);
        memcpy(out->t, to, sizeof(to));
        gm_turn(out->r, e->pose_rot[b][0], e->pose_rot[b][1], e->pose_rot[b][2]);
    }
}

// Room 219. Member 0x17 leads him; the parts not in the picture are left out.
#define G1_ARM_PARTS (0xFFFFu & ~(7u << 4 | 63u << 10))
static void g1_embryo_drop(Enemy *e, int32_t y) // out of his hand (0x801038e0): turned 600 / 0 / 1024
{
    GmMtx m = gm_one;
    gm_turn(m.r, 600 * 8, 0, 1024 * 8);
    memcpy(bk.em[0].r, m.r, sizeof(m.r));
    bk.em[0].world = 1;
    bk.em[0].y = y;
}

static void g1_mouth_tick(const Enemy *e) // 0x80103dd0: what still shows of it in Ben's mouth
{
    if (!bk.em[1].step)
        return;
    int32_t at[3] = { 246 + 16, -251 + 112, 0 }, o[3];
    if (bk.em[1].step == 1) {
        bk.em[1].on = bk.em[1].step = 2;
        bk.em[1].w = 4096;
        bk.em[1].way = 1;
        bk.em[1].flip = (rnd() & 3) + 1;
        bk.em[1].wait = 30;
        bk.em[1].sx = 4096;
    }
    if (bk.em[1].step == 2) {
        if (bk.em[1].wait-- == 0) {
            bk.em[1].step = 3;
            bk.em[1].wait = 60;
        }
    } else if (bk.em[1].step == 3) {
        bk.em[1].sx -= 20;
        if (bk.em[1].wait-- == 0)
            bk.em[1].step = 4;
    } else {
        bk.em[1].sx -= 512;
        if (bk.em[1].sx < 0) {
            bk.em[1].step = bk.em[1].on = 0;
            return;
        }
    }
    shape_set((Enemy *)e, 18, 1, 4096 - bk.em[1].w);
    shape_set((Enemy *)e, 18, 2, bk.em[1].w);
    bk.em[1].w += bk.em[1].way * 1024;
    for (int k = 0; k < 3; k++) { // it wriggles; blood each time it turns
        if (k == 0 ? bk.em[1].flip-- != 0 : k == 1 ? bk.em[1].w >= 0 : bk.em[1].w <= 4096)
            continue;
        bk.em[1].way = k == 0 ? -bk.em[1].way : k == 1 ? 1 : -1;
        bk.em[1].flip = (rnd() & 3) + 1;
        if (k)
            bk.em[1].w += bk.em[1].way * 1024;
        if (enemy_part_point(0, BONE_HEAD, at, o))
            game_enemy_effect(0, 0x14, o[0], o[1], o[2], (rnd() + 3548) / 64, 0);
    }
}

static void g1_eye_opens(Enemy *e, int shut) // as the script wants it: +10 faster each frame
{
    int8_t *n = shut ? &bk.a : &bk.b;
    int w = shape_get(e, 4, 2) + (shut ? *n * 10 : -*n * 10);
    if (*n < 90)
        ++*n;
    shape_set(e, 4, 2, w < 0 ? 0 : w > 4096 ? 4096 : w);
}

static void g1_scene_tick(Enemy *e, int i)
{
    int32_t fwd = 0;
    int bits = e->trigger, implant = e->state == G1_IMPLANT;
    if (!types[e->type].shapes) {
        anim_step(e, NULL);
        return;
    }
    if (implant) switch (e->sub) { // 0x801034d0
    case 0: // the hand over Ben
        bk.hidden = G1_ARM_PARTS;
        bk.em[0].on = 1;
        bk.em[0].rx = -200;
        bk.em[0].sx = 4096;
        bk.em[0].sz = 0;
        shape_set(e, 4, 1, 0);
        shape_set(e, 4, 2, 4096);
        e->sub = 1;
        /* fallthrough */
    case 1:
        if (bits & 1) {
            e->sub = 2;
            bk.b = 1;
        }
        break;
    case 2: { // the embryo grows out of it
        int done = anim_step(e, NULL);
        bk.em[0].sz += 409;
        shape_set(e, 17, 1, 4096 - bk.b * 4096);
        shape_set(e, 17, 2, bk.b * 4096);
        bk.b ^= 1;
        if (done)
            e->sub = 3;
        break;
    }
    case 3:
        shape_set(e, 17, 1, shape_get(e, 17, 1) - 128);
        e->sub = 5;
        break;
    case 5:
        shape_set(e, 17, 1, shape_get(e, 17, 1) + 256);
        bk.em[0].sz -= 20;
        e->sub = 6;
        e->timer = 30;
        e->timer2 = 0;
        bk.em[1].step = 1;
        break;
    case 6:
        shape_set(e, 17, 2, shape_get(e, 17, 2) + 256);
        bk.em[0].rx += e->timer2;
        e->timer2 += e->timer < 5 ? -3 : 3;
        if (e->timer-- == 0) {
            GmMtx m;
            sut_part(e, G1_HAND, &m);
            int32_t at[3] = { 12, 134, 30 }, to[3];
            gm_apply(&m, at, to);
            g1_embryo_drop(e, to[1]);
            e->sub = 7;
            e->timer = 30;
            bk.a = 3;
            set_anim(e, SET_GAIT, 0, 0);
        }
        break;
    case 7: { // falls to the floor, turning, and bounces
        anim_step(e, NULL);
        GmMtx m = gm_one, r;
        gm_turn(m.r, e->timer2 * 8, 0, 0);
        for (int a = 0; a < 3; a++)
            for (int b = 0; b < 3; b++)
                r.r[a][b] = (m.r[a][0] * bk.em[0].r[0][b] + m.r[a][1] * bk.em[0].r[1][b] + m.r[a][2] * bk.em[0].r[2][b]) >> 12;
        memcpy(bk.em[0].r, r.r, sizeof(r.r));
        e->timer2 -= 2;
        bk.em[0].y += e->timer;
        e->timer += 9;
        if (bk.em[0].y > 0) {
            bk.em[0].y = 0;
            e->timer = -(e->timer >> 3);
            if (bk.a-- == 0) {
                e->sub = 8;
                e->timer = 8;
                set_anim(e, SET_GAIT, 1, 0);
                bk.a = bk.b = 0;
            }
            shape_set(e, 17, 2, shape_get(e, 17, 2) - 256);
        }
        shape_set(e, 17, 2, shape_get(e, 17, 2) - 256);
        move_dir(e, i, (e->dir + 16384) & 32767, 20);
        break;
    }
    default: // it lies there and writhes, he comes to
        shape_set(e, 17, 2, shape_get(e, 17, 2) + (e->sub == 8 ? 64 : -64));
        if (e->timer-- == 0) {
            e->sub ^= 1;
            e->timer = 8;
        }
        if (bits & 2)
            g1_eye_opens(e, 0);
        if (bits & 4) {
            anim_step(e, &fwd);
            if (fwd > 0)
                move_dir(e, i, e->dir, fwd);
        }
        break;
    } else { // 0x801042d4
        static const uint8_t bit[7] = { 1, 2, 0, 0, 4, 0x10, 0 };
        int done = 0;
        if (e->sub == 0) {
            bk.hidden = G1_ARM_PARTS;
            shape_set(e, 4, 1, 0);
            shape_set(e, 4, 2, 4096);
        } else if (e->sub == 3 && e->anim_set) { // the room's own move
            const ModelAnim *a = &e->anim_set->anims[0];
            e->key++;
            fwd = frame_speed(e->anim_set, a, e->key) - frame_speed(e->anim_set, a, e->key - 1);
            done = e->key >= a->count - 1;
            if (fwd > 0)
                move_dir(e, i, e->dir, fwd);
        } else if (e->sub < 6 && e->sub != 4) {
            done = anim_step(e, &fwd);
            if (fwd > 0)
                move_dir(e, i, e->dir, fwd);
        }
        if (e->sub < 6 && bit[e->sub])
            done = (bits & bit[e->sub]) != 0;
        if (done) {
            e->sub++;
            if (e->sub == 2 || e->sub == 6) {
                set_anim(e, SET_GAIT, 0, 0);
                if (room_sets[i] && room_sets[i]->header->num_anims > 0 && room_sets[i]->anims[0].count > 1) {
                    e->anim_set = room_sets[i];
                    e->anim = 0;
                }
                if (e->sub == 2)
                    e->sub = 3;
            } else if (e->sub == 4) {
                e->anim_set = NULL;
                set_anim(e, SET_GAIT, 1, 0);
            }
        }
        if (bits & 8)
            g1_eye_opens(e, 0);
    }
    if (bits & 0x20)
        bk_look(-10, 14);
    if (bits & 0x40)
        bk_look(-10, -14);
    if (bits & 0x80)
        bk_look(0, 0);
    if (bits & 0x100)
        g1_eye_opens(e, 1);
    if (implant)
        g1_mouth_tick(e);
    g1_breathe(e, 4096);
}

static void g1_embryo_draw(const EnemyType *t, const Enemy *e) // meshes 17 and 18
{
    for (int k = 0; k < 2; k++) {
        const Enemy *o = k ? &enemies[0] : e;
        if (!bk.em[k].on || (k && (!o->active || !o->pose_valid)) || t->extra < 3)
            continue;
        GmMtx m;
        int32_t at[3] = { k ? 246 : 12, k ? -251 : 134, k ? 0 : 30 };
        if (k == 0 && bk.em[0].world) {
            memcpy(m.r, bk.em[0].r, sizeof(m.r));
            m.t[0] = -20922;
            m.t[1] = bk.em[0].y;
            m.t[2] = -25020;
        } else {
            int32_t to[3];
            sut_part(o, k ? BONE_HEAD : G1_HAND, &m);
            gm_apply(&m, at, to);
            memcpy(m.t, to, sizeof(to));
            gm_turn(m.r, (k ? 0 : bk.em[0].rx * 8) & 32767, 0, 0);
        }
        glPushMatrix();
        glTranslatef32(m.t[0], m.t[1], m.t[2]);
        gm_turn_gl(m.r);
        glScalef32(bk.em[k].sx, 4096, k ? 4096 : bk.em[k].sz);
        gm_lists(t, 17 + k);
        glPopMatrix(1);
    }
}

static void sut_burst(Enemy *e) // 0x80100108
{
    for (int k = 0; k < SUT_PIECES; k++) {
        SutPiece *q = &sut.piece[k];
        GmMtx m;
        memset(q, 0, sizeof(*q));
        sut_part(e, sut_parts[k], &m);
        memcpy(q->r, m.r, sizeof(q->r));
        q->x = m.t[0];
        q->y = m.t[1];
        q->z = m.t[2];
        q->start = (int16_t)angle_re2(m.r[0][0], m.r[0][1]); // the turn about its own z axis
        q->roll = q->start;
        q->side = ((q->roll - 0x400) & 0xFFFF) < 0x800;
        q->angle = (int16_t)((rnd() & 0xFF) << 4);
        q->speed = 200 + (int8_t)rnd() / 2;
        q->vy = -200 + (int8_t)rnd();
        q->spin = (int16_t)((int8_t)rnd() * 2);
    }
    shadows[e - enemies].w = 0;
    sut.burst = 1;
}

static void sut_pieces_tick(const Enemy *e) // 0x8010024c
{
    for (int k = 0; k < SUT_PIECES; k++) {
        SutPiece *q = &sut.piece[k];
        q->t++;
        q->vy += q->t * q->t * 98 / 20 - (q->t - 1) * (q->t - 1) * 98 / 20;
        if (q->y >= 0) {
            q->speed /= 20;
            q->vy = -(q->vy / 28);
            q->y = 0;
            q->t = 0;
            q->accel = q->roll < 0x400 || (q->roll > 0x800 && q->roll < 0xC00) ? 10 : -10; // falls over
        }
        q->roll = (q->roll + q->spin) & 0xFFF;
        q->spin += q->accel;
        int side = ((q->roll - 0x400) & 0xFFFF) < 0x800;
        if (!q->accel)
            q->side = side;
        else if (side != q->side)
            q->spin = -(q->spin / 20);
        if (q->spin < 10 && (abs(q->roll - 0x400) < 10 || abs(q->roll - 0xC00) < 10))
            q->spin = q->accel = 0;
        int dir = (e->dir + q->angle * 8) & 32767;
        q->x += (q->speed * cosLerp(dir)) >> 12;
        q->z -= (q->speed * sinLerp(dir)) >> 12;
        q->y += q->vy;
    }
}

static void sut_leon_ahead(Enemy *e, int32_t ahead) // FUN_801016cc
{
    int32_t x, z;
    sut_at(e, ahead, 0, &x, &z);
    game_set_player_pos(x, 200, z);
    sut.ldir = (int16_t)((angle_re2(e->x - x, e->z - z) - 0x32) & 0xFFF); // RE2 units here
    game_set_player_dir(sut.ldir);
}

static void sut_scene(Enemy *e, const EnemyTarget *p)
{
    static const struct { int8_t cut; int16_t ahead; uint8_t ticks; } shots[3] = { { 8, 10000, 40 }, { 9, 5000, 32 }, { 10, 3000, 10 } };
    switch (sut.step) {
    case 0:
        sut.ex = e->x;
        sut.ez = e->z;
        e->x = SUT_X;
        e->z = SUT_Z;
        e->dir = 0x598 * 8;
        set_anim(e, SET_GAIT, 5, 10);
        e->no_blend = 1;
        sut.lx = p->x;
        sut.ly = p->y;
        sut.lz = p->z;
        sut.cdir = p->dir;
        sut.cut = game_cut_shown();
        game_set_player_pos(-19025, 200, -20861);
        game_set_player_dir(0x151);
        game_player_scene(1);
        flag_set(2, 7, 1);
        flag_set(2, 0, 1);
        flag_set(1, 0x17, 1);
        flag_set(1, 0x1B, 1);
        game_cut_change(11);
        e->answer[0] = 1;
        sut.step = 1;
        break;
    case 1:
        if (e->answer[0] == 2)
            flag_set(2, 0, 0);
        if (e->answer[0] != 3)
            break;
        flag_set(2, 0, 1);
        game_player_scene(2);
        sut.step = 2; // fall through
    case 2:
    case 3:
    case 4:
    case 5:
    case 6:
    case 7: { // 2, 4, 6: the cut; 3, 5, 7: the rocket flies
        int k = (sut.step - 2) / 2;
        if (!(sut.step & 1)) {
            game_scene_rocket(0, 0);
            game_cut_change(shots[k].cut);
            sut_leon_ahead(e, shots[k].ahead);
            sut.t = 0;
            sut.step++;
        }
        if (sut.t == 1)
            game_scene_rocket(k == 2 ? 2 : 1, (int16_t)(sut.ldir * 8));
        if (++sut.t == shots[k].ticks)
            sut.step++;
        break;
    }
    case 8:
        game_scene_rocket(0, 0);
        flag_set(1, 0x1D, 1);
        game_enemy_effect(3, 0x1F, e->x, -1800, e->z, 0x5000 / 64, 0);
        game_scene_blast();
        for (int k = 0; k < SUT_FLAMES; k++)
            game_enemy_effect_end(SUT_FX + k);
        game_voice(0, 3);
        sut_burst(e);
        sut.t = 0;
        sut.step = 9;
        break;
    case 9:
        sut_pieces_tick(e);
        if (sut.t++ < 14)
            game_enemy_effect(3, 0x1F, e->x + (int8_t)rnd() * 20, -2500 + (int8_t)rnd() * 20, e->z + (int8_t)rnd() * 20,
                              0x5000 / 64, 0);
        if (sut.t == 16) {
            flag_set(1, 0x1D, 0);
            for (int k = 0; k < SUT_PIECES; k++)
                if (SUT_SMOKES(sut_parts[k]))
                    game_enemy_effect(4, 0x0E, sut.piece[k].x, sut.piece[k].y, sut.piece[k].z, 0x2000 / 64, (rnd() & 0xFF) << 4);
        }
        if (sut.t < 40 || game_voice_playing()) // 40: should the voice be missing
            break;
        if (e->kill_flag)
            flag_set(e->kill_flag >> 8, e->kill_flag & 0xFF, 1);
        game_set_player_pos(sut.lx, 0, sut.lz);
        game_set_player_dir(sut.cdir / 8);
        sut.light = 0;
        sut.step = 10;
        break;
    case 10:
        if (e->answer[0] != 4)
            break;
        for (int k = 0; k < SUT_PIECES; k++) { // where he was when the shot fell; none in a wall
            SutPiece *q = &sut.piece[k];
            q->x += sut.ex - SUT_X;
            q->z += sut.ez - SUT_Z;
            for (int s = 0; s < 5; s++) // within 0x400
                q->gone |= game_wall_at(q->x + (s == 1 ? 624 : s == 2 ? -624 : 0), 0, q->z + (s == 3 ? 624 : s == 4 ? -624 : 0),
                                        400) != 0;
        }
        sut.dark = 1;
        e->x = sut.ex;
        e->z = sut.ez;
        game_cut_change(sut.cut);
        flag_set(1, 0x17, 0);
        flag_set(1, 0x1B, 0);
        flag_set(2, 7, 0);
        flag_set(2, 0, 0);
        game_player_scene(0);
        e->kill_flag = 0; // over: nothing moves here any more
        e->state = ST_DEAD;
        break;
    }
}

// The polygons of a part fly off along the normal of their first corner, all in one dark red
// (part flag 0x40, 0x8002c868 / 0x8002cbe8; set by 0x8010158c); way: 0x800960e8 for the tick
static void sut_fly(const EnemyType *t, int part, int way)
{
    static const uint8_t params[4] = { 1, 1, 1, 2 }; // 0x20-0x23: colour, normal, texture, vertex
    const Model *m = &t->model;
    for (int p = 0; p < t->pages; p++) {
        uint32_t off = m->lists[part * t->pages + p];
        if (!off)
            continue;
        const uint32_t *w = (const uint32_t *)((const uint8_t *)m->data + off);
        const uint32_t *end = w + 1 + w[0];
        int corners = 3, corner = 0, by[3] = { 0, 0, 0 };
        glBindTexture(0, t->tex[p]);
        for (w++; w < end;) {
            uint32_t cmds = *w++;
            for (; cmds; cmds >>= 8) {
                int cmd = cmds & 255;
                if (cmd == 0x40) {
                    corners = *w & 1 ? 4 : 3;
                    corner = 0;
                    glBegin((int)*w++);
                    glNormal(0);        // the colour is the same for all
                } else if (cmd == 0x41) {
                    glEnd();
                } else if (cmd == 0x21 && corner == 0) {
                    for (int c = 0; c < 3; c++)
                        by[c] = ((int32_t)(*w << (22 - 10 * c)) >> 22) * 4096 / 511 >> 10;
                } else if (cmd == 0x22) {
                    glTexCoord2t16((int16_t)*w, (int16_t)(*w >> 16));
                } else if (cmd == 0x23) {
                    glVertex3v16((int16_t)((int16_t)w[0] + by[0] * way), (int16_t)((int16_t)(w[0] >> 16) + by[1] * way),
                                 (int16_t)((int16_t)w[1] + by[2] * way));
                    corner = corner + 1 == corners ? 0 : corner + 1;
                }
                if (cmd >= 0x20 && cmd <= 0x23)
                    w += params[cmd - 0x20];
            }
        }
    }
}

static void sut_draw(const EnemyType *t, const Enemy *e)
{
    static const uint8_t burst[6] = { 0, 3, 5, 7, 13, 20 };
    static const int16_t ways[16] = { 180, 354, 522, 684, 840, 990, 1134, 1272, 1404, 1530, 1650, 1764, 1872, 1974, 2070, 2160 };
    if (sut.step == 9 && sut.t < 16) {  // gone when the smoke comes (0x80103c0c)
        if (game_light_record(-1)) {    // or part_light would not set it back
            glMaterialf(GL_DIFFUSE, 0);
            glMaterialf(GL_EMISSION, RGB15(0x38 >> 2, 0x20 >> 2, 0x20 >> 2));
        }
        for (int k = 0; k < 6; k++) {
            GmMtx at;
            sut_part(e, burst[k], &at);
            glPushMatrix();
            glTranslatef32(at.t[0], at.t[1] - 10 * sut.t, at.t[2]);
            gm_turn_gl(at.r);
            sut_fly(t, burst[k], ways[sut.t]);
            glPopMatrix(1);
        }
        part_light(NULL);
    }
    for (int k = 0; k < SUT_PIECES; k++) {
        const SutPiece *q = &sut.piece[k];
        if (q->gone)
            continue;
        int32_t r[3][3];
        memcpy(r, q->r, sizeof(r));
        gm_turn(r, 0, 0, ((q->roll - q->start) & 0xFFF) * 8);
        glPushMatrix();
        glTranslatef32(q->x, q->y, q->z);
        gm_turn_gl(r);
        gm_lists(t, sut_parts[k]);
        glPopMatrix(1);
    }
}

// ---------------------------------------------------------------- partner
// The partner following Leon while flag 1:3 is set (0x800c77d4 & 0x10000000;
// room 304 sets it as Ada comes along): the people's routine 1 (0x8005bdac ->
// FUN_8005be50). Every tick she heads for a point by Leon (FUN_8005bb74, table
// 0x800a0674: 1000 from him at his facing +-1300, the nearer one; 800 at 1920,
// behind him, while enemies threaten; Leon himself when it lies outside the
// room's zones), by the zone paths like a zombie. States as obj+5: 0 stands
// (set 1 animation 2), 1 walks (0) from 3000 away, 2 runs (1) from 5000 back
// to walking under 3000, stopping under 300 to turn to Leon's facing (11; his
// back while she is behind him); 3 steps aside when he walks at her within
// 1000 or runs at her within 4000 (2000 while she walks): walks on turning
// 0x80 a tick away to the side she stands on of his facing until she faces
// his way; 4 turns to him when she has been bumping into things or close by
// him for 60 ticks; 12 turns to her way first; 5 shoots. Blocked for 60 ticks
// she turns about for 30 (running 15). See docs/enemy-others.md section 17.
enum { PT_STAND, PT_WALK, PT_RUN, PT_ASIDE, PT_FACE, PT_ATTACK, PT_ALIGN = 11, PT_TURN = 12, PT_SPIN = 13,
       PT_HIT = 16, PT_DIE, PT_GONE }; // the people's routines 2, 3 and 7 (below ST_DYING / ST_DEAD)
#define PA_DIE 2                // of set 0: falls dead (0x800609f0)
#define PA_THROWN 3             // ... thrown back (+1 forward, 0x800608a8)
#define PA_STRUCK 5             // ... struck (0x800607a8)
#define PA_WALK 0
#define PA_RUN 1
#define PA_STAND 2
#define PA_RAISE 9              // the gun up; backwards: down (0x8005debc, 0x8005e44c)
#define FOLLOW_FLAG_ARRAY 1
#define FOLLOW_FLAG 3
enum { PS_RAISE, PS_AIM, PS_FIRE, PS_LOWER }; // state 5's steps (obj+6, tables 0x800a09b8 / 0x800a09d0)
static const uint8_t pa_aim[3] = { 11, 15, 13 }, pa_fire[3] = { 10, 14, 12 }; // straight / down / up (0x800115ec / 0x800115f8)
enum { PAIM_STRAIGHT, PAIM_DOWN, PAIM_UP };
static const uint16_t partner_damage[3] = { 16, 15, 14 }; // the zombies' row (every type has its own)
#define PARTNER_WEAPON 0x03 // 0x8005e228: row 2 of the enemy's table, the Browning's; its values are the VP70's
// the point by Leon per kind (obj+0x21c & 3) and the kind per mode (0x800a06b8)
static const int16_t follow_points[3][3] = { { 1000, 1300, -1300 }, { 0, 0, 0 }, { 800, 1920, 1920 } };
static const uint8_t mode_kind[11] = { 0, 0, 0, 2, 2, 0, 0, 2, 2, 2, 2 };

static int alive(const Enemy *e);
static int on_ground(const Enemy *e);
static int on_wall(const Enemy *e);

// the three nearest enemies she sees (FUN_80060d18, every tick): alive, not
// held by a script, not lying as if dead, in sight from her head
static int seen[3], seen_n;
static uint32_t seen_d[3];

static void partner_look(const Enemy *e)
{
    seen_n = 0;
    for (int j = 0; j < MAX_ENEMIES; j++) {
        const Enemy *o = &enemies[j];
        if (o == e || !alive(o) || o->hp < 0 || (o->flags & EF_HOLD) || o->plc.active)
            continue;
        if (game_sight_blocked(e->x, e->y + EYE_ENEMY, e->z, o->x, o->y + EYE_ENEMY, o->z))
            continue;
        float dx = (float)(o->x - e->x), dz = (float)(o->z - e->z);
        uint32_t dd = (uint32_t)sqrtf(dx * dx + dz * dz);
        int k = seen_n < 3 ? seen_n++ : 3;
        while (k > 0 && seen_d[k - 1] > dd) {
            if (k < 3) {
                seen[k] = seen[k - 1];
                seen_d[k] = seen_d[k - 1];
            }
            k--;
        }
        if (k < 3) {
            seen[k] = j;
            seen_d[k] = dd;
        }
    }
}

// Leon faces the point (FUN_80014fb4(Leon, x, z, 0x400) == 0)
static int leon_cone(const EnemyTarget *p, int32_t x, int32_t z, int half)
{
    int a = (int)(atan2f((float)-(z - p->z), (float)(x - p->x)) * 32768.0f / 6.2831853f) & 32767;
    return abs(((a - p->dir + 16384) & 32767) - 16384) < half * 8;
}

// FUN_80061090(obj, 3000), every 16 ticks: 0 no enemy seen; seen but none
// within 3000: 2 / 4 Leon faces it or not, with more 6 / 8 / 10 he faces all
// / none / some; within 3000: 1 / 3 she faces it or not, with more 5 / 7 / 9
static int partner_mode(const Enemy *e, const EnemyTarget *p)
{
    unsigned low = 0, high = 0, near = 0;
    for (int k = 0; k < seen_n; k++) {
        const Enemy *o = &enemies[seen[k]];
        if (seen_d[k] < 3000) {
            high |= in_cone(e, o->x, o->z, 0x400) ? 0x10000 : 0x20000;
            near++;
        }
        low |= leon_cone(p, o->x, o->z, 0x400) ? 1 : 2;
    }
    if (!seen_n)
        return 0;
    if (!high)
        return seen_n < 2 ? low * 2 : low * 2 + 4;
    return near > 1 ? (high >> 15) + 3 : (high >> 15) - 1;
}

// her animations by health (fine / caution / danger): stand 0x800115d4, walk
// (also turning to Leon) 0x800115dc, run 0x800115e4, stepping aside 0x800115e8
static const uint8_t pa_stand[3] = { PA_STAND, 5, 8 }, pa_walk[3] = { PA_WALK, 3, 6 },
                     pa_run[3] = { PA_RUN, 4, 7 }, pa_aside[3] = { PA_WALK, 9, 9 };

static void partner_enter(Enemy *e, int state)
{
    e->state = state;
    e->sub = 1;
    e->timer = 60;              // obj+0x158
    e->timer2 = 0;              // obj+0x16a
    if (state == PT_STAND) {    // 0x8005c950 step 0: HP x 4096 / 200 (her maximum, obj+0x162)
        int level = e->hp * 4096 / 200;
        e->follow_health = level < 800 ? 2 : level < 2000 || partner_poison ? 1 : 0;
    }
    int h = e->follow_health < 3 ? e->follow_health : 0;
    set_anim(e, SET_MAIN, state == PT_STAND ? pa_stand[h] : state == PT_RUN ? pa_run[h]
                        : state == PT_ASIDE || state == PT_TURN ? pa_aside[h] : pa_walk[h], 0);
}

// 0x501: she raises the gun at the enemy (0x8005debc step 0)
static void partner_attack_on(Enemy *e, int target, int aim)
{
    e->state = PT_ATTACK;
    e->sub = PS_RAISE;
    e->follow_target = (int8_t)target;
    e->follow_aim = (uint8_t)aim;
    e->follow_armed = 1;
    set_anim(e, SET_MAIN, PA_RAISE, 0);
}

// The reactions go by the nearest one's class (0x800a0954 by type: 1 the
// spiders, 2 the small ones, 0 the rest; tables 0x800a0994 Leon fires,
// 0x800a09a0 standing, 0x800a09ac walking). The small spiders' do nothing.
static int react_class(void)
{
    int t = types[enemies[seen[0]].type].type;
    return t == TYPE_SPIDER ? 1 : t == TYPE_SPIDERLING ? 2 : 0;
}

// a spider's: by its height over her (dy = its y - hers, -Y up) within -4999
// .. 1999 she aims at it: up under -2000, down from -499 on, else straight
static int partner_spider_aim(const Enemy *e, const Enemy *o)
{
    int32_t dy = o->y - e->y;
    if (dy < -4999 || dy >= 2000)
        return -1;
    return dy < -2000 ? PAIM_UP : dy >= -499 ? PAIM_DOWN : PAIM_STRAIGHT;
}

// ... at enemy j, if it is alive and not held by its status 0x2000
static int react_spider_at(Enemy *e, int j, int held_too)
{
    const Enemy *o = &enemies[j];
    int aim = partner_spider_aim(e, o);
    if (o->hp < 0 || (!held_too && (o->flags & 0x2000)) || aim < 0)
        return 0;
    partner_attack_on(e, j, aim);
    return 1;
}

// Mode 10's pick when Leon fires (FUN_8006120c): of the ones she sees the
// last (the farthest) within +-0x400 of her facing, else the last of all.
// One down or held (status 0x2000; for a spider only down) gives way to
// FUN_80061318: the last other one she sees that does not hold Leon, else
// the one holding him. -1 none.
static int partner_pick(const Enemy *e, int held_counts)
{
    int ahead = -1, other = -1;
    for (int k = 0; k < seen_n; k++) {
        const Enemy *o = &enemies[seen[k]];
        if (in_cone(e, o->x, o->z, 0x400))
            ahead = seen[k];
        else
            other = seen[k];
    }
    int t = ahead >= 0 ? ahead : other;
    if (t < 0 || (enemies[t].hp >= 0 && !(held_counts && (enemies[t].flags & 0x2000))))
        return t;
    int alt = -1, holder = 0;
    for (int k = 0; k < seen_n; k++) {
        if (seen[k] == grab.enemy)
            holder = 1;
        else if (seen[k] != t)
            alt = seen[k];
    }
    return alt >= 0 ? alt : holder ? grab.enemy : -1;
}

// the zombies': standing she shoots the nearest standing one; one crawling
// she shoots down at, but a standing one within 3000 behind it comes first
// (0x8005c608). The spiders' (0x8005c7ec): the nearest, or the second within
// 2000.
static void react_stand(Enemy *e)
{
    int c = react_class();
    if (c) {
        if (c == 1 && !react_spider_at(e, seen[0], 0) && seen_n > 1 && seen_d[1] < 2000)
            react_spider_at(e, seen[1], 0);
        return;
    }
    const Enemy *o = &enemies[seen[0]];
    if (!on_ground(o)) {
        partner_attack_on(e, seen[0], 0);
        return;
    }
    if (is_crawler(o))
        partner_attack_on(e, seen[0], 1);
    if (seen_n > 1 && !on_ground(&enemies[seen[1]]) && seen_d[1] < 3000)
        partner_attack_on(e, seen[1], 0);
}

// ... when Leon fires (0x8005c4fc, modes 0 and the even ones; a spider's
// 0x8005c6e4: when the nearest is within 1500): the nearest, in mode 10 her
// pick (partner_pick)
static void react_fire(Enemy *e)
{
    int c = react_class();
    int t = e->follow_mode == 10 ? partner_pick(e, c == 0) : seen[0];
    if (t < 0 || c == 2)
        return;
    if (c == 1) {
        if (seen_d[0] < 1500)
            react_spider_at(e, t, 1);
        return;
    }
    const Enemy *o = &enemies[t];
    if (o->hp < 0)
        return;
    if (!on_ground(o))
        partner_attack_on(e, t, 0);
    else if (is_crawler(o))
        partner_attack_on(e, t, 1);
}

// ... walking (0x8005cd94): the nearest standing within 2500, or crawling
// (a spider's, 0x8005ce54: the nearest within 2500)
static void react_walk(Enemy *e)
{
    int c = react_class();
    if (c) {
        if (c == 1 && seen_d[0] < 2500)
            react_spider_at(e, seen[0], 0);
        return;
    }
    const Enemy *o = &enemies[seen[0]];
    if (!on_ground(o) && seen_d[0] < 2500)
        partner_attack_on(e, seen[0], 0);
    else if (is_crawler(o))
        partner_attack_on(e, seen[0], 1);
}

static void turn_to_dir(Enemy *e, int16_t dir, int rate)
{
    int diff = ((dir - e->dir + 16384) & 32767) - 16384, max = rate * 8;
    e->dir = (int16_t)((e->dir + (diff > max ? max : diff < -max ? -max : diff)) & 32767);
}

static int facing_like(const Enemy *e, int16_t dir, int half)
{
    return abs(((dir - e->dir + 16384) & 32767) - 16384) < half * 8;
}

// the way from Leon to her
static int from_leon(const Enemy *e, const EnemyTarget *p)
{
    return (int)(atan2f((float)-(e->z - p->z), (float)(e->x - p->x)) * 32768.0f / 6.2831853f) & 32767;
}

// Leon does not face away from her (FUN_800152d0 == 0)
static int leon_faces(const Enemy *e, const EnemyTarget *p)
{
    return abs(((from_leon(e, p) - p->dir + 16384) & 32767) - 16384) <= 0x400 * 8;
}

// 0x8005da48 step 0: the side of Leon's facing she stands on (FUN_80014fb4)
static void partner_aside(Enemy *e, const EnemyTarget *p)
{
    partner_enter(e, PT_ASIDE);
    int rel = (from_leon(e, p) - p->dir) & 32767;
    e->follow_turn = rel > 16384 && rel < 32768 - 8 ? -1 : 1;
}

static void partner_point(Enemy *e, const EnemyTarget *p)
{
    const int16_t *pt = follow_points[e->follow_kind < 3 ? e->follow_kind : 0];
    int64_t best = INT64_MAX;
    for (int k = 0; k < 2; k++) {
        int16_t a = (int16_t)(p->dir + pt[1 + k] * 8);
        int32_t x = p->x + ((pt[0] * cosLerp(a)) >> 12), z = p->z - ((pt[0] * sinLerp(a)) >> 12);
        int64_t dx = x - e->x, dz = z - e->z;
        if (dx * dx + dz * dz < best) {
            best = dx * dx + dz * dz;
            e->follow_x = (int16_t)x;
            e->follow_z = (int16_t)z;
        }
    }
    if (zone_count && zone_at(e->follow_x, e->follow_z) < 0) {
        e->follow_x = (int16_t)p->x;
        e->follow_z = (int16_t)p->z;
    }
}

// State 5 (0x8005dddc / 0x8005de18): up (animation 9, turning to the enemy
// at 0xd8), aim (11 / 15 down) up to 30 ticks, fire (10 / 14) while her shots
// hit and it stands - or crawls, while it is near - down again (9 backwards
// from key 1), then 30 ticks before she raises it again.
static void partner_lower(Enemy *e)
{
    e->sub = PS_LOWER;
    set_anim(e, SET_MAIN, PA_RAISE, 0);
    int count = anim_model(e)->anims[e->anim].count;
    e->key = count > 1 ? count - 2 : 0;
}

static void partner_fire(Enemy *e)
{
    e->sub = PS_FIRE;
    set_anim(e, SET_MAIN, pa_fire[e->follow_aim], 0);
    int32_t x, y, z;
    static const int32_t muzzle[3] = { 138, 615, 8 }; // from the hand, part 11 (0x8005e228)
    if (e->pose_valid) {
        bone_point(e, 11, muzzle, &x, &y, &z);
    } else {
        x = e->x + ((600 * cosLerp(e->dir)) >> 12);
        y = e->y - 1400;
        z = e->z - ((600 * sinLerp(e->dir)) >> 12);
    }
    game_partner_shot(x, y, z);
    static const uint8_t aims[3] = { AIM_STRAIGHT, AIM_DOWN, AIM_UP };
    e->follow_armed = enemy_hit(e->x, e->y, e->z, e->dir, 0, PARTNER_WEAPON, partner_damage,
                                aims[e->follow_aim < 3 ? e->follow_aim : 0]) >= 0;
}

static void partner_attack(Enemy *e)
{
    const Enemy *t = e->follow_target >= 0 && e->follow_target < MAX_ENEMIES ? &enemies[e->follow_target] : NULL;
    if (e->follow_delay)
        e->follow_delay--;
    switch (e->sub) {
    case PS_RAISE:
        if (t)
            turn_toward(e, t->x, t->z, 0xd8);
        if (anim_step(e, NULL)) {
            e->sub = PS_AIM;
            e->timer = 0;
            e->follow_delay = 7;
        }
        break;
    case PS_AIM: // 0x8005e0c4 then 0x8005e154; the zombies' check 0x8005dfdc
        if (!e->follow_armed) {
            partner_lower(e);
            break;
        }
        if (!e->follow_aim || !e->follow_delay) {
            if (!t || !alive(t) || t->hp < 0 || t->hit_lock) {
                partner_lower(e);
                break;
            }
            if (!on_ground(t) || ((e->follow_mode & 1) && e->follow_aim)) {
                partner_fire(e);
                break;
            }
            partner_lower(e);
            break;
        }
        if (!e->timer) {
            set_anim(e, SET_MAIN, pa_aim[e->follow_aim], 0);
            e->timer = 30;
        }
        anim_step(e, NULL);
        if (--e->timer <= 0)
            partner_lower(e);
        break;
    case PS_FIRE: // 0x8005e228
        if (anim_step(e, NULL)) {
            e->sub = PS_AIM;
            e->timer = 0;
        }
        break;
    default: // 0x8005e44c
        if (e->key > 0) {
            e->key--;
        } else {
            partner_enter(e, PT_STAND);
            e->follow_cool = 30;
        }
        break;
    }
}

// The partner's health. 0x800cc780 keeps it while she is away (people's init
// 0x80059404 and splc_ret give it to her object as she follows Leon again); a
// new game starts it at 0 (BSS) and room 410's scd_op_89 sets 200, so before
// that a single bite kills her, as on the PS1.
static int16_t partner_hp_kept;
static uint8_t partner_dead;    // 0x800c77b4 & 0x04000000 from her death on (main.c: the death sequence)

void enemy_partner_hp_set(int hp, int poison)
{
    partner_hp_kept = (int16_t)hp;
    partner_poison = (uint8_t)poison;
    partner_dead = 0;
    Enemy *a = &enemies[PARTNER_SLOT];
    if (a->active && a->following)
        a->hp = (int16_t)hp;
}

int enemy_partner_hp(void) { return partner_hp_kept; }
int enemy_partner_poisoned(void) { return partner_poison; }
int enemy_partner_died(void) { return partner_dead; }

// FUN_8006139c (mode 0) and the bite's own reaction after it (the spiders'
// 0x80105e28, the dogs' 0x80105050): the damage comes off her HP and the kept
// HP; under 0 she dies (routine 3), else she is thrown (routine 2, state 2 +
// 1 when the enemy faces her way, FUN_800152b0). Nothing hits her again until
// she is up (obj+0x1d3 & 0x80). 2 = she died.
static int partner_bitten(const Enemy *src, int damage)
{
    return partner_hit(damage, 0, 2 + (((enemies[PARTNER_SLOT].dir - src->dir + 8192) & 32767) < 16384));
}

// ... move: 0 / 1 staggers, 2 / 3 thrown back / forward; spare (mode 1): it leaves her 0 HP
static int partner_hit(int damage, int spare, int move)
{
    Enemy *a = &enemies[PARTNER_SLOT];
    if (!a->active || !a->following || a->follow_safe)
        return 0;
    a->hp = (int16_t)(a->hp - damage);
    partner_hp_kept = (int16_t)(partner_hp_kept - damage);
    if (spare && a->hp < 0)
        a->hp = partner_hp_kept = 0;
    a->follow_safe = 1;
    a->sub = 0;
    if (a->hp < 0) {
        a->state = PT_DIE;
        return 2;
    }
    a->state = PT_HIT;
    a->follow_hit = (uint8_t)move;
    return 0;
}

static int partner_distance(const Enemy *e)
{
    float dx = (float)(enemies[PARTNER_SLOT].x - e->x), dz = (float)(enemies[PARTNER_SLOT].z - e->z);
    return (int)sqrtf(dx * dx + dz * dz);
}

// The partner as a target; 0: she is not along, or nothing hits her now
static int partner_target(EnemyTarget *her)
{
    const Enemy *a = &enemies[PARTNER_SLOT];
    if (!a->active || !a->following || a->follow_safe || a->state >= PT_DIE || !flag_get(FOLLOW_FLAG_ARRAY, FOLLOW_FLAG))
        return 0;
    *her = leon_now;
    her->x = a->x;
    her->y = a->y;
    her->z = a->z;
    her->dir = a->dir;
    her->hp = a->hp;
    her->pressed = her->dead = 0;
    her->can_grab = her->partner = 1;
    return 1;
}

// Routine 2 (0x80059b60 by state): 0-1 struck (set 0 animation 5), 2-3 thrown
// back / forward (3 / 4, 200 a tick while the animation blends in, 3 ticks),
// her sound 0; at the end she follows again from state 0. Routine 3
// (0x800609f0): falls dead (2), sound 3, the death bit; then 7, nothing.
static void partner_hurt_tick(Enemy *e, int i)
{
    switch (e->state) {
    case PT_HIT:
        if (e->sub == 0) {
            e->sub = 1;
            if (e->follow_hit < 2) {
                set_anim(e, SET_GAIT, PA_STRUCK, 0);
                e->timer = 0;
            } else {
                set_anim(e, SET_GAIT, PA_THROWN + (e->follow_hit & 1), 0);
                e->speed = (e->follow_hit & 1) * 400 - 200;
                e->timer = 3;
            }
            sound_at(e, 0);
        }
        if (e->timer) {
            e->timer--;
            move_dir(e, i, e->dir, e->speed);
        }
        if (anim_step(e, NULL)) {
            e->follow_safe = 0;
            partner_enter(e, PT_STAND);
        }
        break;
    case PT_DIE:
        if (e->sub == 0) {
            e->sub = 1;
            set_anim(e, SET_GAIT, PA_DIE, 0);
            sound_at(e, 3);
            partner_dead = 1;
            seen_n = 0;
        }
        if (anim_step(e, NULL))
            e->state = PT_GONE;
        break;
    default: // routine 7: she lies there
        break;
    }
}

// The one a spider or a dog goes for: the partner while she follows Leon when
// it is the nearest enemy she sees (FUN_80060d18 marks it in obj+0x1f4's top
// bits) and nearer her than him (the spiders' 0x80105ea0 -> obj+0x237); a dog
// that is her nearest always, and her second when nearer her and she has 21
// HP or more (0x80105130 -> obj+0x227). Else Leon. d becomes the distance.
static const EnemyTarget *enemy_target(int i, const EnemyTarget *p, uint32_t *d, EnemyTarget *buf, int dog)
{
    const Enemy *a = &enemies[PARTNER_SLOT];
    if (!a->active || !a->following || a->state >= PT_DIE || !flag_get(FOLLOW_FLAG_ARRAY, FOLLOW_FLAG))
        return p;
    int k = 0;
    while (k < seen_n && seen[k] != i)
        k++;
    if (k >= seen_n)
        return p;
    int nearer = seen_d[k] < *d;
    if (!(k == 0 && (dog || nearer)) && !(dog && k == 1 && nearer && a->hp >= 21))
        return p;
    *buf = *p;
    buf->x = a->x;
    buf->y = a->y;
    buf->z = a->z;
    buf->dir = a->dir;
    buf->pressed = 0;
    buf->can_grab = !a->follow_safe;
    buf->dead = 0;
    buf->hp = a->hp;
    buf->partner = 1;
    *d = seen_d[k];
    return buf;
}

static void partner_follow(Enemy *e, int i, const EnemyTarget *p, uint32_t d)
{
    if (!e->following) {
        e->following = 1;
        e->hp = partner_hp_kept;
        e->follow_safe = 0;
        e->follow_health = 0;   // obj+0x151 = 0 (0x80059454); her first stand works it out
        e->anim_set = NULL; // her own animations, not the room's
        e->follow_mode = e->follow_kind = e->follow_new = 0;
        e->follow_mode_timer = 0;
        e->follow_cool = 0;
        e->follow_target = -1;
        partner_enter(e, PT_STAND);
    }
    if (e->state >= PT_HIT) {
        partner_hurt_tick(e, i);
        return;
    }
    partner_look(e);
    if (e->follow_mode_timer-- == 0) { // FUN_8005be50
        e->follow_mode_timer = 15;
        int mode = partner_mode(e, p);
        e->follow_new = 0;
        if (mode != e->follow_mode) {
            e->follow_kind = mode_kind[mode];
            e->follow_new = 1;
        }
        e->follow_mode = (uint8_t)mode;
    }
    if (e->follow_cool)
        e->follow_cool--;
    int mode = e->follow_mode, odd = mode & 1;
    partner_point(e, p);
    float gx = (float)(e->follow_x - e->x), gz = (float)(e->follow_z - e->z);
    uint32_t dist = (uint32_t)sqrtf(gx * gx + gz * gz); // obj+0x21e
    int32_t wx = e->has_goal ? e->goal_x : e->follow_x, wz = e->has_goal ? e->goal_z : e->follow_z;
    int walking = (p->noise & NOISE_WALK) != 0, running = (p->noise & NOISE_RUN) != 0;
    const Enemy *near = seen_n ? &enemies[seen[0]] : NULL;
    int32_t fwd;
    switch (e->state) {
    case PT_STAND: // 0x8005c950; with an enemy near 0x8005cbc0
        anim_step(e, NULL);
        if (odd) {
            if (near && !e->follow_cool)
                react_stand(e);
            if (dist > 3000)
                partner_enter(e, in_cone(e, wx, wz, 0x400) ? PT_WALK : PT_TURN);
            break;
        }
        if (near && (p->noise & NOISE_SHOT) && !e->follow_cool)
            react_fire(e);
        if (e->follow_new || (mode == 10 && dist > 500) || dist > 3000)
            partner_enter(e, in_cone(e, wx, wz, 0x400) ? PT_WALK : PT_TURN);
        else if (leon_faces(e, p) && in_cone(e, p->x, p->z, 0x200) && ((running && d < 4000) || (walking && d < 1000)))
            partner_aside(e, p);
        break;
    case PT_TURN: // 0x8005f2bc (modes 1-10: 0x8005f1a0) / 0x8005db18: the way lies behind her
        // (stand: not within +-0x400): she walks on in her step-aside animation
        // turning away from it at 0x30 - in modes 1-10 to the x of an enemy
        // within 1500 (its x, her own z) - then turns on the spot (13) when
        // she was at it 30 ticks with the point by Leon over 1000 away, he
        // runs with it over 700 away, or after 60; under 200: 11
        if (e->timer)
            e->timer--;
        if (dist < 200) {
            partner_enter(e, PT_ALIGN);
            break;
        }
        if ((e->timer < 30 && dist > 1000) || (dist > 700 && running) || !e->timer) {
            partner_enter(e, PT_SPIN);
            break;
        }
        if (mode && near && seen_d[0] < 1500 && !e->follow_blocked)
            turn_toward(e, near->x, e->z, 0x30);
        else
            turn_toward(e, wx, wz, -0x30);
        anim_step(e, &fwd);
        {
            int32_t x0 = e->x, z0 = e->z;
            walk(e, i, fwd);
            e->follow_blocked = (uint8_t)(fwd > 8 && abs(e->x - x0) + abs(e->z - z0) < fwd / 2);
        }
        break;
    case PT_SPIN: // 0x8005f394 / 0x8005dcf8: on the spot to the point by Leon at 0xa0, then walks
        anim_step(e, NULL);
        if (in_cone(e, e->follow_x, e->follow_z, 0x50))
            partner_enter(e, PT_WALK);
        else
            turn_toward(e, e->follow_x, e->follow_z, 0xa0);
        break;
    case PT_WALK: // 0x8005d1e4 / 0x8005d3bc (enemies: 0x8005cf14), running 0x8005d768 / 0x8005d8ec
    case PT_RUN: { // (0x8005d590)
        int run = e->state == PT_RUN;
        // 0x8005d060: hurt (her health column) she reacts to the nearest at
        // any distance, else to one under 2000 and nearer her than Leon
        if (mode && near && !run && !e->follow_back && !e->follow_cool &&
            (e->follow_health || (seen_d[0] < 2000 && seen_d[0] < d)))
            react_walk(e);
        if (e->state == PT_ATTACK)
            break;
        anim_step(e, &fwd);
        if (e->follow_back) {
            turn_to_dir(e, e->follow_back_dir, mode && run ? 0x50 : 0x28);
            e->follow_back--;
        } else if (mode && near && !e->follow_blocked &&
                   seen_d[0] < (run ? 2000u : 1500u) && in_cone(e, near->x, near->z, run ? 0x400 : 0x4b0)) {
            turn_toward(e, near->x, near->z, run ? -0x38 : -0x28); // keeps away from it
        } else {
            turn_toward(e, wx, wz, run ? 0x38 : 0x28);
        }
        int32_t x0 = e->x, z0 = e->z;
        walk(e, i, fwd);
        int blocked = fwd > 8 && abs(e->x - x0) + abs(e->z - z0) < fwd / 2; // obj+0x110 & 1
        e->follow_blocked = (uint8_t)blocked;
        if (!blocked) {
            e->follow_stuck = 0;
        } else if (!e->follow_back && ++e->follow_stuck > 60) { // turns about
            e->follow_stuck = 0;
            e->follow_back = run ? 15 : 30;
            e->follow_back_dir = (int16_t)((e->dir + (0x880 - (rnd() & 1) * 0x100) * 8) & 32767);
        }
        if (run) {
            if (dist < 3000)
                partner_enter(e, PT_WALK);
            break;
        }
        if (dist < 300) {
            partner_enter(e, PT_ALIGN);
            break;
        }
        if (dist > 5000) {
            partner_enter(e, PT_RUN);
        } else if (dist < 2000 && running && leon_faces(e, p)) {
            partner_aside(e, p);
        } else if (!mode && ((dist < 1500 && blocked) || d < 1500)) {
            if (--e->timer <= 0)
                partner_enter(e, PT_FACE);
        } else {
            e->timer = 60;
        }
        break;
    }
    case PT_ASIDE: // 0x8005da48 / 0x8005db18: walks on turning till she faces Leon's way
        if ((facing_like(e, p->dir, 0x200) && e->timer2 > 5) || e->timer2 > 120) {
            partner_enter(e, PT_STAND);
            break;
        }
        e->dir = (int16_t)((e->dir + e->follow_turn * (e->timer2 ? 0x80 : 0x60) * 8) & 32767);
        anim_step(e, &fwd);
        walk(e, i, fwd);
        e->timer2++;
        break;
    case PT_FACE: // 0x8005dc90: on the spot to Leon
        anim_step(e, NULL);
        if (in_cone(e, p->x, p->z, 0x50))
            partner_enter(e, PT_STAND);
        else
            turn_toward(e, p->x, p->z, 0x50);
        break;
    case PT_ATTACK:
        partner_attack(e);
        break;
    case PT_ALIGN: { // 0x8005f0d0: on the spot to Leon's facing; behind him to his back (0x8005f130)
        int16_t want = (int16_t)((p->dir + (e->follow_kind == 2 ? 16384 : 0)) & 32767);
        anim_step(e, NULL);
        if (facing_like(e, want, 0x50))
            partner_enter(e, PT_STAND);
        else
            turn_to_dir(e, want, 0xa0);
        break;
    }
    default:
        partner_enter(e, PT_STAND);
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

static int16_t ins16(const uint8_t *p) { return (int16_t)(p[0] | p[1] << 8); }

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
static uint16_t part_mask(const Model *m, int part)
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
static Piece *drop_parts(Enemy *e, uint16_t mask, int16_t dir, int out, int up, int grav)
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
static void piece_lies(Piece *pc, const Enemy *e)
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
static void spider_drop_part(Enemy *e, int part)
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

// Hits from the side with the upper body destroyed (0x801051c8): the forearm and the hand on
// that side fly off (sound 9; 200 up, 10 back, 50 faster down a frame), blood at both ends,
// half the time the upper arm becomes a stump (mesh 15; type 0x1e has none). From then on it
// does not grab to that side. One arm only.
static void shoot_arm(Enemy *e, int side12)
{
    int arm = side12 ? 12 : 9;
    const EnemyType *t = &types[e->type];
    if (arm + 2 >= t->model.header->num_bones)
        return;
    sound_at(e, SND_TEAR);
    e->lost_arms |= side12 ? ARM_12 : ARM_9;
    if (rnd() & 1 && t->type != 0x1E && t->extra > 0)
        e->stump = (uint8_t)arm;
    piece_lies(drop_parts(e, part_mask(&t->model, arm + 1), (e->dir + 16384) & 32767, 10, 200, 50), e);
    for (int k = 0; k < 2; k++) {
        int32_t x, y, z;
        bone_point(e, arm + k, NULL, &x, &y, &z);
        game_blood(0, x, y, z, (int16_t)(rnd() * 128 & 32767), 30, e->y);
    }
}

// Leon pushing it away, 1 in 16 (0x80102948): he tears an arm out (0x8010c138). It stays in his
// hands, half way to him, for 60 frames, bleeding every 4th, then falls. The PS1 notes the
// other arm as lost (0x40 for part 9, 0x20 for part 12), so that is kept.
static void tear_arm(Enemy *e)
{
    int s = rnd();
    if (!is_zombie(e) || is_crawler(e) || e->lost_arms || ((s >> (rnd() & 3)) & 15))
        return;
    int side12 = (rnd() & 2) != 0, arm = side12 ? 12 : 9;
    const Model *m = &types[e->type].model;
    if (arm + 2 >= m->header->num_bones)
        return;
    int32_t x, y, z;
    e->lost_arms = side12 ? ARM_9 : ARM_12;
    Piece *pc = drop_parts(e, part_mask(m, arm), 0, 0, 20, 30);
    bone_point(e, arm, NULL, &x, &y, &z);
    pc->x += (leon_x - x) / 2;
    pc->z += (leon_z - z) / 2;
    pc->y += 200;
    pc->held = 60;
    pc->goes = 1; // 0x8010c418
    sound_at(e, SND_TEAR);
    game_blood(0, x, y, z, e->dir, 20, e->y);
}

// a dropped part falls until its lowest joint is near the floor
static void pieces_tick(void)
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

// the spiders' poison in flight (spider_spit)
static void acid_tick(const EnemyTarget *p)
{
    int struck = 0; // one drop hurts him, the others pass (obj+0x1d3 & 0x80)
    for (int k = 0; k < MAX_ACID; k++) {
        Acid *a = &acid[k];
        if (!a->on)
            continue;
        a->x += a->vx;
        a->y += a->vy;
        a->z += a->vz;
        a->vy += ACID_GRAVITY;
        Enemy *e = &enemies[a->from];
        const Enemy *pt = &enemies[PARTNER_SLOT];
        int hit = 0;
        if (!struck && !p->dead && p->can_grab && acid_meets(a, p->x, p->y, p->z)) {
            spider_poison(e, p);
            hit = struck = 1;
        } else if (pt->active && pt->following && pt->state < PT_DIE && !pt->follow_safe &&
                   acid_meets(a, pt->x, pt->y, pt->z)) {
            EnemyTarget her = *p;
            her.x = pt->x;
            her.y = pt->y;
            her.z = pt->z;
            her.dir = pt->dir;
            her.partner = 1;
            spider_poison(e, &her);
            hit = 1;
        }
        if (hit || a->y >= a->floor) {
            a->on = 0;
            game_enemy_effect_end(ACID_FX + k);
            if (!hit) { // 0x34: smoke (0x030f), its sound
                game_enemy_effect(3, 0x0F, a->x, a->floor, a->z, 0, 0);
                game_enemy_sound(SND_SPIDER_ACID, a->x, a->z);
            }
        } else {
            game_enemy_effect_move(ACID_FX + k, a->x, a->y, a->z);
        }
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
    crow_hold_tick(p);
    if (arm_cooldown)
        arm_cooldown--;
    if (arm_sound_pause)
        arm_sound_pause--;
    roach_swarm_tick(p);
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
        if (shadows[i].pool) {
            shadows[i].pool--;
            int by_8 = is_spider(e) || is_dog(e) || is_ivy(e);
            shadows[i].w += is_moth(e) ? 10 : by_8 ? 8 : is_licker(e) ? 4 : POOL_GROWTH;
            shadows[i].h += is_moth(e) ? 14 : by_8 ? 8 : is_licker(e) ? 4 : POOL_GROWTH;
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
        if (e->state == ST_DEAD) {
            shadow_dies(e, i);
            if (e->body_step && e->body_step != BODY_STILL && is_zombie(e))
                body_tick(e);
            if (is_spider(e))
                spider_dead(e, i);
            // status 0x80 (burnt): its colours go down 1 of 128 every 4 frames until the
            // chest's is 0x10 (0x8010a74c)
            if ((e->burning || (e->flags & 0x80)) && is_zombie(e) && e->body_dark < (e->charred ? 0x30 : 0x70) &&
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
        if (is_person(e) && e->ch_step) {
            chest_tick(e, i);
            continue;
        }
        if (is_person(e)) { // the partner follows Leon; no script of Leon's gives another one routine 1
            if (i == PARTNER_SLOT && flag_get(FOLLOW_FLAG_ARRAY, FOLLOW_FLAG)) {
                partner_follow(e, i, p, d);
            } else if (i == PARTNER_SLOT && e->following && e->state >= PT_DIE) {
                partner_hurt_tick(e, i); // dead she stays so
            } else {
                if (i == PARTNER_SLOT)
                    seen_n = 0;
                if (e->following) {
                    e->following = 0;
                    e->follow_safe = 0;
                    set_anim(e, SET_MAIN, PA_STAND, 0);
                }
                anim_step(e, NULL);
            }
            continue;
        }
        if (e->routine == 8) {
            script_mode(e, i);
            continue;
        }
        if (is_dog(e)) {
            EnemyTarget pt;
            const EnemyTarget *t = enemy_target(i, p, &d, &pt, 1);
            dog_tick(e, i, t, d);
            continue;
        }
        if (is_crow(e)) {
            crow_tick(e, i, p, d);
            continue;
        }
        if (is_licker(e)) {
            licker_tick(e, i, p, d);
            continue;
        }
        if (is_spider(e)) {
            EnemyTarget pt;
            const EnemyTarget *t = enemy_target(i, p, &d, &pt, 0);
            spider_tick(e, i, t, d);
            continue;
        }
        if (is_tyrant(e)) {
            tyrant_tick(e, i, p, d);
            continue;
        }
        if (is_arm(e)) {
            arm_tick(e, i, p, d);
            continue;
        }
        if (is_moth(e)) {
            moth_tick(e, i, p, d);
            continue;
        }
        if (is_larva(e)) {
            larva_tick(e, i, p, d);
            continue;
        }
        if (is_ivy(e) || is_vine(e)) {
            ivy_tick(e, i, p, d);
            continue;
        }
        if (is_alligator(e)) {
            alligator_tick(e, i, p, d);
            continue;
        }
        if (is_g2(e)) {
            g2_tick(e, i, p, d);
            g2_looks(e);
            continue;
        }
        if (is_glast(e)) {
            glast_tick(e, i, p, d);
            gl_looks(e);
            continue;
        }
        if (is_last(e)) {
            gm_tick(e, p, d);
            continue;
        }
        if (is_tentacle(e)) {
            gt_tick(e, i, p, d);
            continue;
        }
        if (is_roach(e)) {
            roach_tick(e, i, p, d);
            continue;
        }
        if (embryo_free(e)) {
            embryo_tick(e, i, p, d);
            embryo_trail(e);
            continue;
        }
        if (is_actor(e)) {
            actor_tick(e, i, p, d);
            continue;
        }
        if (is_prop(e)) {
            anim_step(e, NULL);
            continue;
        }
        if (is_crawler(e)) {
            crawler_tick(e, i, p, d);
            continue;
        }
        if (e->state != ST_SPLIT)
            e->floor_y = e->y;
        if (e->vomit_cool) // 0x80100480
            e->vomit_cool--;
        if (e->flinch) { // the hit: bends while it goes on
            zombie_flinch(e, i, p, d);
            continue;
        }
        switch (e->state) {
        case ST_SPLIT: split_tick(e, i); break;
        case ST_DYING:
        case ST_DOWN: fallen(e, i); break;
        case ST_LURK: lurk(e, i, p->x, p->z, d, p->noise); break;
        case ST_CHASE: chase(e, i, p, d); break;
        case ST_LUNGE: lunge(e, i, p, d); break;
        case ST_GRAB: grab_zombie(e, i, p->pressed); break;
        case ST_LYING: lying(e); break;
        case ST_RECOIL: recoil(e, i, p, d); break;
        case ST_SMG: smg_tick(e, p, d); break;
        case ST_TURN: turn_tick(e, i, p, d); break;
        case ST_DIVE: dive_tick(e, i, p, d); break;
        case ST_HEADLESS: headless_tick(e, i, p); break;
        case ST_VOMIT: vomit_state(e); break;
        case ST_RATTLE: rattle_tick(e, i); break;
        case ST_HANG: hang_tick(e, i); break;
        case ST_KNOCKED: knocked_tick(e); break;
        case ST_EAT: eat(e, p); break;
        default: anim_step(e, NULL); break;
        }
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

int enemy_grabbing(void) { return grab.enemy >= 0; }

static int alive(const Enemy *e)
{
    if (is_spider(e) && e->state == ST_DEAD)
        return present(e) && e->sp_corpse == 1 && e->hp >= 0; // its body can be shot open
    return present(e) && e->state < ST_DYING && !is_person(e) && !e->hidden && !is_tentacle(e) &&
           !(is_last(e) && (e->state == GM_ENTER || (gm.flags & GMF_DEAD))) &&
           !(is_crawler(e) && e->hp < 0) &&               // lies as if dead (HP -1)
           !(is_zombie(e) && (e->state == ST_SPLIT || e->state == ST_DIVE || e->state == ST_HEADLESS)) && // obj+0x1d3 | 0x80
           !(is_actor(e) && !is_g1(e) && !is_gb(e) && e->state == ACT_STAND) && !g1_scene(e) && // a part of a scene: never aimed at
           !(is_g1(e) && e->state == G1_CHANGE) && !(is_g_adult(e) && e->state == GA_GROW) && // 0x4000
           !(is_g2(e) && (e->state == G2_ENTER || e->state == G2_CHANGE || (e->state == G2_PUPPET && !g2_claw_out(e)))) &&
           !(is_gb(e) && (e->state == GB_INTRO || e->airborne)) &&
           !(is_licker(e) && e->state == LICK_SCRIPT) && !(is_dog(e) && e->dg_safe) && !embryo_safe(e);
}

// A zombie on the ground (status obj+0x10e bit 0x2000: set when it is
// knocked down or spawns lying, cleared when it gets up) is a target only
// if no standing one is in sight.
static int on_ground(const Enemy *e)
{
    if (is_spider(e)) // status 0x4000000 alone
        return is_spiderling(e) ? !e->airborne : e->state == ST_DEAD;
    return is_zombie(e) && (e->state == ST_DOWN || e->state == ST_LYING || is_crawler(e));
}

// Nearest living enemy Leon can see within range (0 = any), for the
// auto-aim when he raises a weapon (FUN_8003ed74): standing ones first, those
// on the ground only if there is none. -1 if none.
int enemy_aim_target(int32_t x, int32_t y, int32_t z, int range, int32_t *tx, int32_t *tz)
{
    int best = -1, low = -1;
    int64_t best_d = 0, low_d = 0;
    for (int i = 0; i < MAX_ENEMIES; i++) {
        const Enemy *e = &enemies[i];
        if (!alive(e))
            continue;
        int32_t fx = is_last(e) ? e->x + GM_FRONT : e->x; // as big as the carriage: its front counts
        int64_t dx = fx - x, dz = e->z - z, d = dx * dx + dz * dz;
        if (range && d > (int64_t)range * range)
            continue;
        if (game_sight_blocked(x, y + EYE_PLAYER, z, fx, e->y + EYE_ENEMY, e->z))
            continue;
        if (on_ground(e)) {
            if (low < 0 || d < low_d) {
                low = i;
                low_d = d;
            }
        } else if (best < 0 || d < best_d) {
            best = i;
            best_d = d;
        }
    }
    if (best < 0)
        best = low;
    if (best >= 0) {
        *tx = enemies[best].x;
        *tz = enemies[best].z;
    }
    return best;
}

// The control TYPE C's left shoulder button (FUN_800425a8): from the target on through the objects
// and round, the last one before it that lives, stands within +-0x400 of his facing and is in
// sight; there may be only the target itself. -1 if none.
int enemy_aim_change(int from, int32_t x, int32_t y, int32_t z, int16_t dir, int32_t *tx, int32_t *tz)
{
    int found = -1, start = from < 0 ? MAX_ENEMIES - 1 : from;
    for (int k = 1; k <= MAX_ENEMIES; k++) {
        int i = (start + k) % MAX_ENEMIES;
        const Enemy *e = &enemies[i];
        if (!alive(e) || (i == from && found >= 0))
            continue;
        int32_t fx = is_last(e) ? e->x + GM_FRONT : e->x;
        if (((0x400 + angle_re2(fx - x, e->z - z) - (dir >> 3)) & 0xFFF) >= 0x800 ||
            game_sight_blocked(x, y + EYE_PLAYER, z, fx, e->y + EYE_ENEMY, e->z))
            continue;
        found = i;
        *tx = e->x;
        *tz = e->z;
    }
    return found;
}

// Leon's head (FUN_8003a9e8, every 45 ticks): of the objects not held by
// a script (status 0xc000), the nearest standing one within range whose
// position is within +-cone of his facing and in sight from his head; else
// the nearest lying one (status 0x2000) at any distance. He looks at the
// part obj+0x1c1 of it: the head (part 8) of people, zombies and lickers,
// here the root of the others.
static int look_bone(const Enemy *e)
{
    int bone = is_zombie(e) || is_person(e) || is_licker(e) ? 8 : 0;
    return bone < types[e->type].model.header->num_bones ? bone : 0;
}

int enemy_look_point(int slot, int32_t *x, int32_t *y, int32_t *z)
{
    if (slot < 0 || slot >= MAX_ENEMIES)
        return 0;
    Enemy *e = &enemies[slot];
    if (!present(e) || e->hidden)
        return 0;
    if (off_floor(e)) {
        *x = e->x;
        *y = body_y(e, 900);
        *z = e->z;
        return 1;
    }
    if (!e->pose_valid)
        update_pose(e);
    arm_bone(e, look_bone(e), x, y, z);
    return 1;
}

int enemy_look_target(int32_t x, int32_t y, int32_t z, int16_t dir, int range, int cone)
{
    int best = -1, lying = -1;
    int64_t best_d = (int64_t)range * range, lying_d = INT64_MAX;
    for (int i = 0; i < MAX_ENEMIES; i++) {
        const Enemy *e = &enemies[i];
        if (!present(e) || e->hidden || is_tentacle(e) || (e->flags & 0x4000))
            continue;
        int64_t dx = e->x - x, dz = e->z - z, d = dx * dx + dz * dz;
        int down = e->state >= ST_DYING || on_ground(e);
        if (d >= (down ? lying_d : best_d))
            continue;
        if (((cone + angle_re2((int32_t)dx, (int32_t)dz) - (dir >> 3)) & 0xFFF) >= 2 * cone)
            continue; // FUN_80014fb4
        int32_t hx, hy, hz;
        if (!enemy_look_point(i, &hx, &hy, &hz) || game_sight_blocked(x, y, z, hx, hy, hz))
            continue;
        if (down) {
            lying = i;
            lying_d = d;
        } else {
            best = i;
            best_d = d;
        }
    }
    return best >= 0 ? best : lying;
}

static void fall(Enemy *e, int dying)
{
    e->fall_back = rnd() & 1;
    e->routine = 1; // shot down: leaves the room script's control
    e->state = dying ? ST_DYING : ST_DOWN;
    e->sub = 1;
    e->standing = 0;
    e->flinch = 0;
    e->timer = rnd() / 2 + 60; // knocked down: lies this long
    set_anim(e, SET_MAIN, A_FALL + e->fall_back, 0);
    grab_lost((int)(e - enemies));
}

// the shotgun's impulse: pushed along push_dir, 50 less every tick
static void push_tick(Enemy *e, int i)
{
    int32_t mx = (e->push * cosLerp(e->push_dir)) >> 12, mz = -((e->push * sinLerp(e->push_dir)) >> 12);
    if (!game_blocked(e->x, e->z, e->x + mx, e->z, e->y) && !crowded(i, e->x + mx, e->z))
        e->x += mx;
    if (!game_blocked(e->x, e->z, e->x, e->z + mz, e->y) && !crowded(i, e->x, e->z + mz))
        e->z += mz;
    e->push -= 50;
}

// a burst of blood where the shell hits (0x80109550: two big ones, then 1-4
// spatters fanned around the shot direction)
static void blood_burst(const Enemy *e, int16_t dir, int32_t up)
{
    int n = 3 + (rnd() & 3);
    for (int k = 0; k < n; k++)
        game_blood(0, e->x, e->y - up - (rnd() & 0x3FF), e->z, dir + (rnd() & 0x1FFF) - 0x1000,
                   20 + (rnd() & 31), e->y);
}

// Hit from behind (obj+0x1d0 & 0x20): the shot goes the way the zombie faces.
static int shot_from_behind(const Enemy *e, int16_t dir)
{
    return abs(((dir - e->dir + 16384) & 32767) - 16384) < 8192;
}

// The normal hit (0x80105378): the zombie goes on in its gait (switching to
// it, 15 frames of blending) at half its speed, turning 0x10 a frame to its
// goal, while its upper body bends - part 0 turned by -a about z, part 1
// (the hips, with the legs) back by +a: a = frame * bend * 8 for frames
// 0..3, then 16..0 * bend over 17 frames; bend 0x18 (weapon 0x10: 2), its
// sign 1 from the front (back), -1 from behind (forward). From the 5th
// frame it may grab Leon (within 0x514 in front). Then (sub 3) it lunges or
// chases (each half the time). Each hit starts it again.
static void zombie_flinch_start(Enemy *e, int behind, int bend)
{
    // shot at: comes for Leon. The PS1's hit (routine 2) overwrites the state, so a turn
    // or the vomiting is over too
    if (e->state == ST_LURK || e->state == ST_EAT || e->state == ST_TURN || e->state == ST_VOMIT ||
        e->state == ST_RATTLE || e->state == ST_HANG || e->state == ST_KNOCKED)
        enter_state(e, ST_CHASE);
    if (!e->anim_set && e->anim != types[e->type].set_start[SET_GAIT] + e->gait)
        set_anim(e, SET_GAIT, e->gait, rnd() & 0x1F);
    e->flinch = 1;
    e->flinch_dir = behind ? -1 : 1;
    e->flinch_bend = (uint8_t)bend;
}

// the bend of the upper body now, RE2 units (+ = back)
static int flinch_bend(const Enemy *e)
{
    if (!e->flinch || !is_zombie(e))
        return 0;
    int n = e->flinch - 1;
    return (n < 4 ? n * e->flinch_bend * 8 : (20 - n) * e->flinch_bend) * e->flinch_dir;
}

static void zombie_flinch(Enemy *e, int i, const EnemyTarget *p, uint32_t d)
{
    int32_t fwd;
    turn_toward(e, e->has_goal ? e->goal_x : p->x, e->has_goal ? e->goal_z : p->z, 0x10);
    anim_step(e, &fwd);
    walk(e, i, fwd / 2);
    if (e->flinch > 4 && e->state != ST_GRAB && is_zombie(e) && can_grab(e, p, d)) {
        e->flinch = 0;
        start_grab(e, i, p);
        return;
    }
    if (++e->flinch > 21) { // sub 3 (0x801059ac)
        e->flinch = 0;
        if (e->state != ST_CHASE && e->state != ST_LUNGE)
            return;
        if (is_zombie(e) && in_cone(e, p->x, p->z, 0x200) && d < 4000 && grab.enemy < 0 && !(rnd() & 15))
            zombie_dive(e, p);
        else if (is_zombie(e) && !in_cone(e, p->x, p->z, 0x400) && (rnd() & 1))
            turn_round(e, p->x, p->z);
        else
            enter_state(e, (rnd() & 1) ? ST_LUNGE : ST_CHASE);
    }
}

// Reels back (0x80105b00; out of stagger, or the shotgun from middle
// distance): set 1 animation 4 shoved 450 back (the PS1 in one frame; here
// 200 + 150 + 100 + 50 over four), from behind animation 3 forward; then it
// comes on again.
static void zombie_recoil(Enemy *e, int behind)
{
    e->flinch = 0;
    e->state = ST_RECOIL;
    e->sub = 1;
    e->standing = 0;
    set_anim(e, SET_MAIN, behind ? A_RECOIL - 1 : A_RECOIL, 0);
    if (!behind) {
        e->push_dir = (e->dir + 16384) & 32767;
        e->push = 200;
    }
}

// The hit table (0x8010c764 + weapon * 36 + hit zone obj+0x1d2 * 4) gives the sub machine
// gun (15) and the gatling (18) their own reaction (0x80107e30) instead of the bend: set 1
// animation 28, 29 or 30 (0x80100124[rand & 7]: 29 28 30 28 28 29 28 30, blend 7), blood at
// the chest or the hips (effect 7000 / 6096), a groan (sound 12) at most every 150 frames,
// pushed once away from Leon by 20-83 and 64 - (rand & 127) aside, its facing jittered by as
// much and turned 16 to him; at the end chase or lunge, 1 in 8 the dive (state 11) when it
// faces him (+-0x200) within 5000 and he is free
static void zombie_smg(Enemy *e, int i, int16_t dir, int32_t lx, int32_t lz)
{
    static const uint8_t anims[8] = { 29, 28, 30, 28, 28, 29, 28, 30 };
    e->flinch = 0;
    e->state = ST_SMG;
    e->sub = 1;
    set_anim(e, SET_MAIN, anims[rnd() & 7], 0);
    game_blood(0, e->x, e->y - ((rnd() % 3) ? 1500 : 900), e->z, dir, 10, e->y);
    if (!e->moan_pause) {
        sound_at(e, SND_MOAN + 2);
        e->moan_pause = MOAN_PAUSE;
    }
    move_dir(e, i, dir, 20 + (rnd() & 63));
    int aside = 64 - (rnd() & 127);
    move_dir(e, i, (int16_t)((dir + (aside < 0 ? -8192 : 8192)) & 32767), aside < 0 ? -aside : aside);
    e->dir = (e->dir + (64 - (rnd() & 127)) * 8) & 32767;
    turn_toward(e, lx, lz, 16);
}

static void smg_tick(Enemy *e, const EnemyTarget *p, uint32_t d)
{
    if (!anim_step(e, NULL))
        return;
    if (in_cone(e, p->x, p->z, 0x200) && d < 5000 && grab.enemy < 0 && !(rnd() & 7))
        zombie_dive(e, p);
    else
        enter_state(e, (rnd() & 1) ? ST_LUNGE : ST_CHASE);
}

// at its end (0x80105f74): 1 in 4 the dive when it faces him (+-0x200) within 4000 and he
// is free; else, he behind it (outside +-900) within 3000, 1 in 2 it turns round; else chase
// or lunge
static void recoil(Enemy *e, int i, const EnemyTarget *p, uint32_t d)
{
    int32_t fwd;
    int done = anim_step(e, &fwd);
    walk(e, i, fwd);
    if (!done)
        return;
    if (is_zombie(e) && in_cone(e, p->x, p->z, 0x200) && d < 4000 && grab.enemy < 0 && !(rnd() & 3))
        zombie_dive(e, p);
    else if (is_zombie(e) && d < 3000 && !in_cone(e, p->x, p->z, 900) && (rnd() & 1))
        turn_round(e, p->x, p->z);
    else
        enter_state(e, (rnd() & 1) ? ST_LUNGE : ST_CHASE);
}

// The turn toward (x, z) the PS1's FUN_80014fb4 gives: 0 within +-rate, else +-rate (DS units)
static int cone_step(const Enemy *e, int32_t x, int32_t z, int rate)
{
    int u = (rate + angle_to(e, x, z) / 8 - e->dir / 8) & 0xFFF;
    return (u < 2 * rate ? 0 : u > 0x800 ? -rate : rate) * 8;
}

// State 12 (0x80104680), a noise behind it: animation 0x19 (blend 7), turned 32 to Leon and
// then 190 a frame his way (FUN_80014fb4 taken once) until he is within +-320 or the
// animation ends, a groan (10); then 0x1b, turning 32 a frame with its root motion, back to
// the chase at its end or key 25. In its first 11 keys it grabs him within 1300 (the arm
// cones, 0x80104548).
static void turn_round(Enemy *e, int32_t px, int32_t pz)
{
    e->flinch = 0;
    e->state = ST_TURN;
    e->sub = 1;
    e->standing = 0;
    set_anim(e, SET_MAIN, A_TURN, 0);
    turn_toward(e, px, pz, 32);
    e->timer = cone_step(e, px, pz, 190);
    moan(e, SND_MOAN);
}

static void turn_tick(Enemy *e, int i, const EnemyTarget *p, uint32_t d)
{
    int32_t fwd;
    if (e->sub == 1) {
        if (in_cone(e, p->x, p->z, 320))
            e->timer = 0, e->sub = 2;
        e->dir = (e->dir + e->timer) & 32767;
        if (anim_step(e, NULL))
            e->sub = 2;
        return;
    }
    if (e->sub == 2) {
        set_anim(e, SET_MAIN, A_TURN_STEP, 0);
        e->sub = 3;
    } else if (d < CR_GRAB_DISTANCE && e->key < 11 && grab.enemy < 0 && p->can_grab &&
               same_level(e, p) && arms_reach(e, p)) {
        start_grab(e, i, p);
        return;
    }
    turn_toward(e, p->x, p->z, 32);
    int done = anim_step(e, &fwd);
    walk(e, i, fwd);
    if (done || e->key == 25)
        enter_state(e, ST_CHASE);
}

// State 11 (0x801042d8): it throws itself at Leon's legs - animation 0xa (blend 15), turned
// 128 to its goal, a groan (10 / 11); out of reach of shots and the auto-aim's last choice
// (obj+0x1d3 | 0x80, +0x10e | 0x2000). Its root motion is read every other frame (the
// distance since the last read, two keys), a quarter of that in between; it turns 16 a frame to its goal up to key 18. From then on, Leon within
// +-0x100 and 1800 on its floor and free, it becomes a crawler holding his leg (variant 1,
// crawler state 1); at the end it lies (state 5 sub 2) and gets up, stagger 16-31.
static void zombie_dive(Enemy *e, const EnemyTarget *p)
{
    e->flinch = 0;
    e->state = ST_DIVE;
    e->sub = 1;
    e->standing = 0;
    e->timer = 0;
    e->speed = e->vspeed = 0;
    e->stagger_out = 0;
    set_anim(e, SET_MAIN, A_DIVE, 0);
    turn_toward(e, e->has_goal ? e->goal_x : p->x, e->has_goal ? e->goal_z : p->z, 128);
    moan(e, (rnd() & 1) ? SND_MOAN : SND_MOAN + 1);
}

// Headless (0x80109204 sub 4, 0x80108b2c sub 6): on with its gait, turning 8 a frame to its
// goal, for 30-93 frames (the shotgun's 15-46); then it falls forward (set 1 animation 1)
// and lies dead
static void headless_tick(Enemy *e, int i, const EnemyTarget *p)
{
    int32_t fwd;
    turn_toward(e, e->has_goal ? e->goal_x : p->x, e->has_goal ? e->goal_z : p->z, 8);
    anim_step(e, &fwd);
    walk(e, i, fwd);
    if (e->timer-- == 0) {
        fall(e, 1);
        e->fall_back = 0;
        set_anim(e, SET_MAIN, A_FALL, 0);
    }
}

// State 14 (0x80104cb4; the chase and the lunge decide it, 0x80101700 / 0x80101f90): it
// vomits. At Leon within 2000 and within 45 degrees in front, on another floor level
// (obj+0x106), nobody holding him; or at the partner, when it is one of the three nearest
// she sees (obj+0x1f4, 0x80060d18), within 2000 and +-0x100 of its facing. obj+0x23e must be
// 0. It stands and plays animation 0x11; at key 10 the room's effect 10 (0x0a001000) leaves
// its head (part matrix + 0x5a8 = 72 + 8 * 172), sound 5. At the end back to lurking,
// obj+0x23e = 60. (Player kind 15 needs no other level: Leon never is that.)
static int zombie_vomits(Enemy *e, int i, const EnemyTarget *p, uint32_t d)
{
    if (!is_zombie(e) || e->vomit_cool)
        return 0;
    int at_her = 0;
    const Enemy *her = &enemies[PARTNER_SLOT];
    for (int k = 0; k < seen_n; k++)
        at_her |= seen[k] == i && seen_d[k] < 2000 && in_cone(e, her->x, her->z, 0x100);
    if (!at_her && (d >= 2000 || same_level(e, p) || grab.enemy >= 0 || !in_cone(e, p->x, p->z, 0x200)))
        return 0;
    enter_state(e, ST_VOMIT);
    e->speed = 0;
    set_anim(e, SET_MAIN, A_VOMIT, 0);
    return 1;
}

// is (x, y, z) in the body standing at (bx, by, bz)? *over: above or below it at all
static int vomit_meets(int32_t x, int32_t y, int32_t z, int32_t bx, int32_t by, int32_t bz, int *over)
{
    float dx = (float)(x - bx), dz = (float)(z - bz);
    int near = dx * dx + dz * dz < (float)VOMIT_RADIUS * VOMIT_RADIUS;
    if (over)
        *over = near;
    return near && y <= by && y >= by - 1800;
}

static void vomit_start(Enemy *e, int wave, int dir_re2)
{
    int k = 0;
    while (k < MAX_VOMIT && vomit[k].on)
        k++;
    if (k == MAX_VOMIT)
        return;
    Vomit *v = &vomit[k];
    memset(v, 0, sizeof(*v));
    v->on = 1;
    v->from = (int8_t)(e - enemies);
    v->wave = (uint8_t)wave;
    v->wait = wave ? 4 : 5; // acts at count 4; the copies start at 1 (0x8001fa60)
    v->dir = (int16_t)dir_re2;
    v->vy = 0;
    static const int32_t head[3] = { 0, 0, 0 };
    int32_t x, y, z;
    bone_point(e, BONE_HEAD, head, &x, &y, &z);
    game_enemy_effect_at(VOMIT_FX + k, 10, 0, x, y, z, 0x1000 / 64, dir_re2);
}

// The vomit in flight: 48 a frame along the throw, 11 a frame faster down, from the head it
// goes on following (effect flag 0x800). Handler 31 (0x8001f97c) waits 4 frames and sends
// the next wave, four in all; from then on handler 53 (0x800214c0) hurts Leon or the partner
// within 500 and inside the body's height (FUN_80043f94(point, 500, 5): 5, x1.5 for Leon,
// the light reaction, sound 6; it flies on, but he cannot be hit again while he reels). On
// the floor handler 51 (0x80021374): sound 6 and the splash 0x030f1400. Its frames last 23.
static void vomit_tick(const EnemyTarget *p)
{
    for (int k = 0; k < MAX_VOMIT; k++) {
        Vomit *v = &vomit[k];
        if (!v->on)
            continue;
        Enemy *e = &enemies[v->from];
        if (!present(e) || ++v->age > VOMIT_LIFE) {
            v->on = 0;
            game_enemy_effect_end(VOMIT_FX + k);
            continue;
        }
        v->run += VOMIT_SPEED;
        v->drop += v->vy;
        v->vy += VOMIT_GRAVITY;
        static const int32_t head[3] = { 0, 0, 0 };
        int32_t x, y, z;
        bone_point(e, BONE_HEAD, head, &x, &y, &z);
        x += (v->run * cosLerp(v->dir * 8)) >> 12;
        z -= (v->run * sinLerp(v->dir * 8)) >> 12;
        y += v->drop;
        game_enemy_effect_move(VOMIT_FX + k, x, y, z);
        if (v->wait) {
            if (--v->wait == 0 && v->wave < 3)
                vomit_start(e, v->wave + 1, v->dir);
            continue;
        }
        Enemy *her = &enemies[PARTNER_SLOT];
        int under_leon = 0;
        if (vomit_meets(x, y, z, p->x, p->y, p->z, &under_leon) && !p->dead && p->can_grab) {
            sound_at(e, SND_SPLASH);
            if (game_player_damage(VOMIT_DAMAGE) == 2)
                game_player_killed();
            else
                game_player_hurt(0);
        } else if (her->active && her->following && her->state < PT_DIE && !her->follow_safe &&
                   vomit_meets(x, y, z, her->x, her->y, her->z, NULL)) {
            sound_at(e, SND_SPLASH);
            partner_bitten(e, VOMIT_DAMAGE);
        } else {
            // the floor under it (FUN_8004c348): the zombie's, or Leon's when he is below
            int32_t floor = under_leon && p->y > e->y ? p->y : e->y;
            if (y >= floor) {
                sound_at(e, SND_SPLASH);
                game_enemy_effect(3, 0x0F, x, floor, z, 0x1400 / 64, 0);
                v->on = 0;
                game_enemy_effect_end(VOMIT_FX + k);
            }
        }
    }
}

static void vomit_state(Enemy *e)
{
    if (e->key == VOMIT_KEY && e->pose_valid) {
        vomit_start(e, 0, e->dir / 8);
        sound_at(e, 5);
    }
    if (anim_step(e, NULL)) {
        enter_state(e, ST_LURK);
        e->vomit_cool = VOMIT_COOL;
    }
}

static void dive_tick(Enemy *e, int i, const EnemyTarget *p, uint32_t d)
{
    int32_t fwd;
    int done = anim_step(e, &fwd);
    e->vspeed += fwd; // the root motion since the last frame read (FUN_8001581c, obj+0x20c)
    if (++e->timer & 1) {
        e->speed = e->vspeed;
        e->vspeed = 0;
    } else {
        e->speed /= 4;
    }
    walk(e, i, e->speed);
    if (e->key < 18) {
        turn_toward(e, e->has_goal ? e->goal_x : p->x, e->has_goal ? e->goal_z : p->z, 16);
    } else if (in_cone(e, p->x, p->z, 0x100) && d < 1800 && grab.enemy < 0 && p->can_grab && same_level(e, p)) {
        e->flags = (e->flags & ~EF_VARIANT) | 1; // a crawler from now on
        start_grab(e, i, p);
        return;
    }
    if (done) {
        e->state = ST_DOWN;
        e->sub = 2;
        e->fall_back = 0;
        e->timer = rnd() / 2 + 60;
        e->stagger = (rnd() & 0xF) + 0x10;
    }
}

// FUN_80106068: it burns. Three flames (core effect 5 sub 3, looping) follow its parts, by
// rand & 1: the chest (size 10000, 200 up its part), the head (5000) and the hips (5096, 200
// up); or the chest, the hips (5000, 200 up) and a leg (part 6, 5096, 200 down) - a part
// shot off has none. Not for the flamethrower: its parts darken to 0x40-0x70 of 0x80 (one
// dimming here). Burning, it walks as fast as the fast zombies (status 0x80: FUN_80029e00
// skips a key) and loses 1 HP every 8 frames, turning 64 or -64 (burn_drain).
#define CHARRED_DIM 20          // about 0x50 / 0x80 of its colours
static const struct { uint8_t bone; int16_t up; uint8_t size; } flame_parts[3][3] = {
    { { 0, 200, 10000 / 64 }, { BONE_HEAD, 0, 5000 / 64 }, { 3, 200, 5096 / 64 } },
    { { 0, 0, 10000 / 64 }, { 3, 200, 5000 / 64 }, { 6, -200, 5096 / 64 } },
    // 603's burning arm (type 0x2c, 0x8010014c): sub 1; the third sits 100 behind its part
    { { 0, 0, 0x1600 / 64 }, { 1, 500, 0x1600 / 64 }, { 2, 0, 0x1200 / 64 } },
};

static void burn_flames(Enemy *e, int start)
{
    int i = (int)(e - enemies);
    if (!e->pose_valid)
        update_pose(e);
    if (start)
        e->flames_out = 0;
    for (int k = 0; k < 3; k++) {
        int bone = flame_parts[e->flame_set][k].bone;
        int handle = FIRE_FX + i * 3 + k;
        if (bone >= types[e->type].model.header->num_bones || (k && (e->hide_bones >> bone & 1)) || (!start && (e->flames_out >> k & 1))) {
            game_enemy_effect_end(handle);
            continue;
        }
        int own = e->flame_set == FLAMES_2C;
        const int32_t local[3] = { 0, flame_parts[e->flame_set][k].up, own && k == 2 ? -100 : 0 };
        int32_t x, y, z;
        bone_point(e, bone, local, &x, &y, &z);
        int32_t water = game_effect_water(x, z);
        if (water && water < y) { // handler 25 (0x8001f3ec): this flame is out; the zombie stays charred and goes on losing HP
            e->flames_out |= 1 << k;
            game_enemy_effect_end(handle);
        } else if (start)
            game_enemy_effect_at(handle, 5, own ? 1 : 3, x, y, z, flame_parts[e->flame_set][k].size, e->dir / 8);
        else
            game_enemy_effect_move(handle, x, y, z);
    }
}

static void zombie_burn(Enemy *e, int charred)
{
    if (e->burning)
        return;
    e->burning = 1;
    e->charred = charred;
    e->flame_set = rnd() & 1;
    burn_flames(e, 1);
}

// the chase and the lunge (0x80101d50 / 0x80102440): 1 if it burnt to death
static int burn_drain(Enemy *e)
{
    if (!e->burning || (++e->burn_tick & 7))
        return 0;
    int s = rnd();
    s = (s >> (rnd() & 3)) & 1;
    e->dir = (e->dir + (64 - s * 128) * 8) & 32767;
    if (--e->hp >= 0)
        return 0;
    fall(e, 1); // routine 3 with the flame round's death (0x80108470)
    sound_at(e, (rnd() & 1) ? SND_MOAN + 3 : SND_MOAN + 1);
    return 1;
}

// ---------------------------------------------------------------- crawlers
static int is_crawler(const Enemy *e) { return is_zombie(e) && !is_person(e) && (e->flags & 1); }

static void crawl_on(Enemy *e)
{
    e->state = ST_CRAWL;
    e->sub = 1;
    set_anim(e, SET_MAIN, A_CRAWL, rnd() & 0xF);
}

// the hit (0x801077c8): animation 6 from a random key 0-7, a groan; then on
static void crawler_hit(Enemy *e)
{
    e->state = ST_CR_HIT;
    e->sub = 1;
    set_anim(e, SET_MAIN, A_CR_HIT, rnd() & 7);
    if (!e->moan_pause) {
        sound_at(e, SND_MOAN + 2);
        e->moan_pause = MOAN_PAUSE;
    }
}

// death (0x80108954): animation 7, blood, a groan (0xb / 0xd)
static void crawler_die(Enemy *e, int i)
{
    e->state = ST_DYING;
    e->sub = 1;
    e->routine = 1;
    set_anim(e, SET_MAIN, A_CR_DIE, 0);
    game_blood(0, e->x, e->y - 300, e->z, e->dir, 20, e->y);
    sound_at(e, (rnd() & 1) ? SND_MOAN + 3 : SND_MOAN + 1);
    grab_lost(i);
}

// Leon's leg within 1300 and +-45 degrees in front (its two arm cones of
// 0x80102e14 / 0x801039a4), nobody else holding him
static int crawler_can_grab(const Enemy *e, const EnemyTarget *p, uint32_t d)
{
    return d < CR_GRAB_DISTANCE && grab.enemy < 0 && p->can_grab && same_level(e, p) &&
           (e->state == ST_CR_LIE ? in_cone(e, p->x, p->z, 0x200) : arms_reach(e, p)); // lying: 0x801039a4
}

// The crawler routine 0x80101178: crawls at Leon (0x80102f58: animation 5,
// turning CR_TURN a frame toward its goal while its motion is over 20),
// grabs his leg, or lies still until he comes near (0x801039a4).
static void crawler_tick(Enemy *e, int i, const EnemyTarget *p, uint32_t d)
{
    int32_t fwd;
    switch (e->state) {
    case ST_GRAB:
        grab_zombie(e, i, p->pressed);
        return;
    case ST_DYING:
        fallen(e, i);
        return;
    case ST_CR_HIT:
        if (anim_step(e, NULL))
            crawl_on(e);
        return;
    case ST_CR_LIE:
        if (crawler_can_grab(e, p, d))
            start_grab(e, i, p);
        return;
    }
    if (e->state != ST_CRAWL)
        crawl_on(e);
    if (crawler_can_grab(e, p, d)) {
        start_grab(e, i, p);
        return;
    }
    anim_step(e, &fwd);
    if (fwd > 20)
        turn_toward(e, e->has_goal ? e->goal_x : p->x, e->has_goal ? e->goal_z : p->z, CR_TURN);
    walk(e, i, fwd);
}

// Torn in two by the shotgun (0x8010663c): it reels back (set 1 animation 4,
// from behind 3) with blood, a groan and sound 9.
static void zombie_split(Enemy *e, int i, int16_t dir)
{
    e->flinch = 0;
    e->state = ST_SPLIT;
    e->sub = 1;
    e->standing = 0;
    e->routine = 1;
    e->split_dead = e->hp < 0;
    e->floor_y = e->y;
    set_anim(e, SET_MAIN, shot_from_behind(e, dir) ? A_RECOIL - 1 : A_RECOIL, 0);
    blood_burst(e, dir, 1900);
    sound_at(e, (rnd() & 1) ? SND_MOAN + 2 : SND_MOAN + 3);
    sound_at(e, SND_TEAR);
    grab_lost(i);
}

// The legs shot away (0x80107378: the shotguns aimed down, the magnums' killing hit there): it
// falls on its face (set 1 animation 1); half the time a shin with its foot bursts (parts 3, 4;
// the PS1 lets the part rise 30 frames, dark red, then drops it), then half the time the whole
// other leg (5-7). At the end it is a crawler, with 10 HP if the hit was deadly - or dead, 1 in
// 4 of those that lost a leg.
#define SPLIT_LEGS 10
static void body_start(Enemy *e);

// variant 1 from now on: crawls on, or lies still until Leon comes near (crawler states 0 / 2)
static void become_crawler(Enemy *e, int crawls)
{
    e->flags = (e->flags & ~EF_VARIANT) | 1;
    if (crawls) {
        crawl_on(e);
        return;
    }
    e->state = ST_CR_LIE;
    e->sub = 1;
    set_anim(e, SET_MAIN, A_LIE, 0);
}

static void zombie_legs(Enemy *e, int i, int16_t dir)
{
    e->flinch = 0;
    e->state = ST_SPLIT;
    e->sub = SPLIT_LEGS;
    e->standing = 0;
    e->routine = 1;
    e->split_dead = e->hp < 0;
    e->floor_y = e->y;
    set_anim(e, SET_MAIN, A_FALL, rnd() & 7);
    if (rnd() & 1) {
        e->hide_bones |= 1 << 3 | 1 << 4;
        sound_at(e, SND_STOMP);
        if (rnd() & 1) {
            e->hide_bones |= 1 << 5 | 1 << 6 | 1 << 7;
            blood_burst(e, (int16_t)(rnd() * 128), 300);
        }
    }
    blood_burst(e, dir, 300);
    if (e->kill_flag) { // counts as killed even if it lives on (FUN_800188ac)
        flag_set(e->kill_flag >> 8, e->kill_flag & 0xFF, 1);
        e->kill_flag = 0;
    }
    moan(e, SND_MOAN + 2);
    grab_lost(i);
}

// At key 20 it comes apart: the legs (parts 1-7) stay as they stand, the
// upper body falls - 10 a frame and 5 more each (55 after key 34), back up
// at 1/8 when its root is 200 above the floor, twice (sound 4) - and at the
// end of the animation crawls on: kind 0x2001, HP 10 if the hit was deadly.
static void split_tick(Enemy *e, int i)
{
    int32_t fwd;
    int done = anim_step(e, &fwd);
    if (e->sub == SPLIT_LEGS) {
        walk(e, i, fwd);
        if (!done)
            return;
        if (e->split_dead && !(rnd() & 3) && (e->hide_bones & LEG_BONES)) {
            e->state = ST_DEAD;
            start_pool(e, i);
            body_start(e);
            return;
        }
        if (e->split_dead)
            e->hp = 10;
        become_crawler(e, rnd() & 1);
        return;
    }
    Legs *l = &legs[i];
    if (!l->on) {
        walk(e, i, fwd);
        if (e->key >= 20) {
            l->on = 1;
            l->step = 0;
            l->x = e->x;
            l->y = e->y;
            l->z = e->z;
            l->dir = e->dir;
            if (!e->pose_valid)
                update_pose(e); // the pose of this very key, not the last one drawn
            memcpy(l->rot, e->pose_rot, sizeof(l->rot));
            memcpy(l->ofs, e->pose_ofs, sizeof(l->ofs));
            // Stood on the floor: the reel at key 20 has the body thrown back and the
            // feet off the ground, and the legs hung in the air. Their lower ankle
            // (parts 4 and 7) goes where it is standing: 224 above the floor.
            {
                int32_t ax, ay, az, low = INT32_MIN;
                static const int feet[2] = { 4, 7 };
                for (int f = 0; f < 2; f++) {
                    bone_point(e, feet[f], NULL, &ax, &ay, &az);
                    if (ay > low)
                        low = ay;
                }
                if (low != INT32_MIN)
                    l->y += (e->floor_y - 224) - low;
            }
            e->hide_bones |= LEG_BONES;
            e->fall_v = 10;
            e->bounces = 2;
            game_blood(0, e->x, e->y - 1100, e->z, e->dir, 30, e->y);
            sound_at(e, SND_TEAR);
        }
    } else if (e->bounces) {
        e->y += e->fall_v;
        e->fall_v += e->key > 34 ? 55 : 5;
        if (e->y + e->pose_ofs[1] > e->floor_y - 200) {
            e->fall_v = -(e->fall_v >> 3);
            e->y = e->floor_y - 300 - e->pose_ofs[1];
            e->bounces--;
            sound_at(e, SND_THUD);
        }
    }
    if (done) {
        e->flags = (e->flags & ~EF_VARIANT) | 1;
        e->y = e->floor_y;
        if (e->split_dead)
            e->hp = 10;
        if (l->on)
            legs_go(e, l);
        crawl_on(e);
    }
}

// The legs without their body (0x8010b668, obj+0x21a & 1): they walk on 10-17 a frame for 11-42 frames
// in the zombie's gait, fall on (30 a frame) and lie, half of them twitching with pauses. They have a
// shadow of their own (0x8010b764), 500 x 700, that turns to blood when they lie.
enum { LEGS_WALK = 1, LEGS_TRIP, LEGS_FALL, LEGS_DOWN, LEGS_TWITCH, LEGS_PAUSE, LEGS_REST, LEGS_STILL };

static void legs_go(const Enemy *e, Legs *l)
{
    int32_t at[3], c = cosLerp(l->dir), s = sinLerp(l->dir);
    chain_point(&types[e->type].model, &l->rot[0][0], POSE_BONES, l->ofs, 1, NULL, at);
    l->x += (c * at[0] + s * at[2]) >> 12; // from where the hips are
    l->z += (-s * at[0] + c * at[2]) >> 12;
    l->y = e->floor_y;
    l->dir = e->dir;
    l->step = LEGS_WALK;
    l->key = 0;
    l->timer = (rnd() & 31) + 10;
}

// 0x80029248 with the parts 0x7e: 1-6 go 7/8 of the way to the key each frame, foot 7 is left out
// and moves with the crawler. Returns 1 at the animation's end.
static int legs_pose(const Enemy *e, Legs *l, int set, int anim)
{
    const EnemyType *t = &types[e->type];
    const Model *m = &t->model;
    int n = (set < t->num_sets ? t->set_start[set] : 0) + anim;
    if (n >= m->header->num_anims || !m->anims[n].count)
        return 1;
    const ModelAnim *a = &m->anims[n];
    if (l->key >= a->count)
        l->key = 0;
    int frame = ANIM_FRAME(m->anim_pool[a->first + l->key]);
    const int16_t *rot = model_frame_rot(m, frame);
    int down = l->step >= LEGS_DOWN; // the hips stay as they fell (part 1's flag 0x40)
    for (int k = 0; k < 3; k++) {
        if (!down) {
            l->rot[0][k] = rot[k] & 32767;
            l->ofs[k] = k == 1 ? model_frame(m, frame)->offset[1] : 0;
        }
        for (int b = down ? 2 : 1; b < 7; b++) {
            int32_t to = rot[b * 3 + k] & 32767;
            int32_t d = ((l->rot[b][k] - to + 16384) & 32767) - 16384;
            l->rot[b][k] = (int16_t)((to + d / 8) & 32767);
        }
        l->rot[7][k] = e->pose_rot[7][k];
    }
    if (l->step == LEGS_REST || l->step == LEGS_STILL)
        return 0;
    l->key++;
    if (l->key < a->count)
        return 0;
    l->key = 0;
    return 1;
}

static void legs_tick(const Enemy *e, Legs *l)
{
    int len = 0;
    switch (l->step) {
    case LEGS_WALK:
        legs_pose(e, l, SET_GAIT, e->gait);
        len = 10 + (rnd() & 7);
        if (l->timer-- == 0)
            l->step = LEGS_TRIP;
        break;
    case LEGS_TRIP:
        l->key = 0;
        l->step = LEGS_FALL; // fall through
    case LEGS_FALL:
        if (legs_pose(e, l, SET_MAIN, A_FALL))
            l->step = LEGS_DOWN;
        len = 30;
        break;
    case LEGS_DOWN:
        l->key = 0;
        l->step = LEGS_TWITCH;
        if (rnd() & 1) {
            l->step = LEGS_STILL;
            break;
        } // fall through
    case LEGS_TWITCH:
        if (legs_pose(e, l, SET_MAIN, A_LIE - 1))
            l->step = LEGS_PAUSE;
        break;
    case LEGS_PAUSE:
        l->timer = (rnd() & 31) + 60;
        l->step = LEGS_REST;
        if (!(rnd() & 15)) {
            l->step = LEGS_STILL;
            break;
        } // fall through
    case LEGS_REST:
        legs_pose(e, l, SET_MAIN, A_LIE - 1);
        if (l->timer-- == 0)
            l->step = LEGS_TWITCH;
        break;
    case LEGS_STILL:
        legs_pose(e, l, SET_MAIN, A_LIE - 1);
        break;
    }
    l->x += cosLerp(l->dir) * len >> 12;
    l->z -= sinLerp(l->dir) * len >> 12;
}

static void draw_bone(const EnemyType *t, const Enemy *e, int bone);

// The shadow the init of a type gives (0x80015e20 / 0x80015edc): 0x808080, half the size along
// and across, how far before the part it follows. Those not in here have none: 0 x 0 for 0x23,
// 0x29, 0x37, 0x3e and 0x3f; 0x2c, 0x2d and the vines 0x2f hide theirs (obj+0 0x400).
static void init_shadow(const Enemy *e)
{
    static const struct { uint8_t type; int8_t part; uint16_t w, h; int16_t ox; } kinds[] = {
        { 0x20, SH_BODY, 1200, 600, 0 },   // 0x801001e4
        { 0x21, SH_BODY, 200, 200, 0 },    // 0x80100418
        { 0x22, 2, 1100, 850, 250 },       // 0x80103500
        { 0x24, 2, 1100, 850, 250 },       // 0x801033d8
        { 0x25, SH_BODY, 800, 800, 0 },    // 0x80100330
        { 0x26, SH_BODY, 200, 200, 0 },    // 0x80100254
        { 0x27, 0, 400, 300, 0 },          // 0x801002d8
        { 0x28, SH_BODY, 1300, 1300, 0 },  // 0x801006fc
        { 0x2a, SH_BODY, 550, 750, 0 },    // 0x801018bc
        { 0x2b, SH_BODY, 550, 750, 0 },    // 0x80101c48
        { 0x2e, 10, 2200, 1000, -400 },    // 0x80100618
        { 0x30, 0, 800, 700, 0 },          // 0x8010060c
        { 0x31, 0, 900, 800, 0 },          // 0x801006a8
        { 0x33, SH_BODY, 1600, 1600, 0 },  // 0x8010033c
        { 0x34, 0, 1500, 1800, 0 },        // 0x80100868
        { 0x36, 0, 4000, 4000, 0 },        // 0x80100618
        { 0x39, 10, 2200, 1000, -400 },    // 0x80100618
        { 0x3a, SH_BODY, 2000, 1400, 0 },  // 0x80100284
        { 0x3b, SH_BODY, 500, 200, 0 },    // 0x80100148
        { 0x4a, 0, 0, 0, 0 },              // Marvin: his init takes it away again (0x80059754)
        { 0x45, 0, 370, 460, 0 },          // the people (0x80058f5c, tables 0x80011340 / 0x80011378):
        { 0x4f, 0, 370, 460, 0 },          // the girl
    };
    int slot = (int)(e - enemies), type = types[e->type].type;
    int part = 0, w = 0, h = 0, ox = 0, oz = 0;
    if (type <= TYPE_ZOMBIE_LAST) {        // 0x80100bc0
        w = 400;
        h = 600;
    } else if (type >= FIRST_PERSON_TYPE) { // men, women (odd)
        w = type & 1 ? 420 : 500;
        h = type & 1 ? 520 : 600;
        if (type == 0x4d)
            w = 500, h = 600;
    }
    for (unsigned k = 0; k < sizeof(kinds) / sizeof(kinds[0]); k++)
        if (kinds[k].type == type) {
            part = kinds[k].part;
            w = kinds[k].w;
            h = kinds[k].h;
            ox = kinds[k].ox;
        }
    if (is_ivy(e) && (e->flags & 0xFF0F) == 6) { // 0x801005b8
        part = SH_BODY;
        w = 900;
        h = 1800;
        ox = 0;
        oz = -700;
    }
    enemy_set_shadow(slot, 0x80, 0x80, 0x80, w, h, ox, oz);
    shadows[slot].part = (int8_t)part;
    shadows[slot].dead = 0;
}

// Routine 7 begins: the dog's (0x801048c0) and Ivy's (0x8010489c) turn into a pool that grows
// for 90 ticks, a licker's for 112 (0x80100bc4). The others have their own.
static void shadow_dies(const Enemy *e, int i)
{
    if (shadows[i].dead)
        return;
    shadows[i].dead = 1;
    if (is_dog(e) || is_ivy(e)) {
        shadows[i].rgb[0] = is_dog(e) ? 0x10 : 0x6F;
        shadows[i].rgb[1] = shadows[i].rgb[2] = is_dog(e) ? 0xBF : 0x3F;
        shadows[i].pool = 90;
    } else if (is_licker(e)) {
        shadows[i].pool = LICK_POOL;
    }
}

void enemy_set_shadow(int slot, int r, int g, int b, int w, int h, int ox, int oz)
{
    if (slot == 0xFF)
        slot = PARTNER_SLOT;
    if (slot < 0 || slot >= MAX_ENEMIES)
        return;
    Shadow *s = &shadows[slot];
    s->rgb[0] = (uint8_t)r;
    s->rgb[1] = (uint8_t)g;
    s->rgb[2] = (uint8_t)b;
    s->w = (uint16_t)w;
    s->h = (uint16_t)h;
    s->ox = (int16_t)ox;
    s->oz = (int16_t)oz;
}

// dead: the blood colour, spreading from the shadow's size
static void start_pool(const Enemy *e, int i)
{
    if (!is_zombie(e) || is_person(e))
        return;
    shadows[i].rgb[0] = 0x10;
    shadows[i].rgb[1] = 0xbf;
    shadows[i].rgb[2] = 0xbf;
    shadows[i].pool = POOL_FRAMES;
}

// A soft disc as in Leon's texture (PL00.PLD, page 2 from (98, 225), 28 x 30): full inside 0.6 of
// the quad's half, down to 0 at 0.9 (A5I3: the alpha)
// in VRAM before the enemies' textures come and go.
#define SHADOW_TEX 32
static int shadow_tex = -1;
void enemy_shadow_init(void)
{
    static uint8_t texels[SHADOW_TEX * SHADOW_TEX];
    for (int y = 0; y < SHADOW_TEX; y++)
        for (int x = 0; x < SHADOW_TEX; x++) {
            float dx = (x + 0.5f) * 2 / SHADOW_TEX - 1, dy = (y + 0.5f) * 2 / SHADOW_TEX - 1;
            float r = sqrtf(dx * dx + dy * dy);
            int a = r >= 0.9f ? 0 : r <= 0.6f ? 31 : (int)(31 * (0.9f - r) / 0.3f);
            texels[y * SHADOW_TEX + x] = (uint8_t)(a << 3);
        }
    static const uint16_t palette[8] = { 0x7FFF, 0x7FFF, 0x7FFF, 0x7FFF, 0x7FFF, 0x7FFF, 0x7FFF, 0x7FFF };
    DC_FlushRange(texels, sizeof(texels));
    glGenTextures(1, &shadow_tex);
    glBindTexture(0, shadow_tex);
    if (!glTexImage2D(0, 0, GL_RGB8_A5, TEXTURE_SIZE_32, TEXTURE_SIZE_32, 0, TEXGEN_TEXCOORD, texels)) {
        shadow_tex = -1;
        return;
    }
    glColorTableEXT(0, 0, 8, 0, 0, palette);
}

// The shadow under the part it follows, at the floor under that (obj+0x1c2 = 0x8004c348, each
// frame). The DS has no subtractive blending: a translucent quad of
// what the subtraction leaves - dark red when it takes mostly green and blue
// (blood), else black - as opaque as the most it takes.
static void shadow_quad(int32_t x, int32_t y, int32_t z, int16_t dir, int w, int h, const uint8_t rgb[3]);

static void draw_shadow(const Enemy *e, const Shadow *s)
{
    int w = s->w, h = s->h, inside;
    int32_t at[3] = { 0, 0, 0 };
    if (is_spider(e) && (on_wall(e) || spider_water(e))) // 0x80104d6c, 0x80100260
        return;
    if (s->part == 0) {
        at[0] = e->pose_ofs[0];
        at[2] = e->pose_ofs[2];
    } else if (s->part > 0 && s->part < types[e->type].model.header->num_bones && e->pose_valid) {
        chain_point(&types[e->type].model, &e->pose_rot[0][0], POSE_BONES, e->pose_ofs, s->part, NULL, at);
    }
    int32_t c = cosLerp(e->dir), sn = sinLerp(e->dir), o[3];
    surface_vec(e, at[0], at[1], at[2], o);
    int32_t x = e->x + o[0], y = e->y, z = e->z + o[2];
    int kind = types[e->type].type;
    if (off_floor(e) || ((kind == TYPE_G_EMBRYO || kind == TYPE_GB) && e->y != e->floor_y)) // it climbs on Leon, he leaps
        y = game_effect_floor(x, e->y, z, &inside);
    else if (is_dog(e) || is_crow(e) || is_licker(e) || is_spider(e) || is_moth(e) || is_larva(e) || (is_glast(e) && e->airborne))
        y = e->floor_y; // in the air too
    if (is_licker(e) && !s->dead) { // the higher he is, the smaller it is (0x80100c40)
        int32_t near = 9000 - (y - (e->y + o[1]));
        near = near < 0 ? 0 : near;
        w = w * near / 9000;
        h = h * near / 9000;
    }
    shadow_quad(x + ((s->ox * c + s->oz * sn) >> 12), y, z + ((-s->ox * sn + s->oz * c) >> 12), e->dir, w, h, s->rgb);
}

// Leon's (main.c; 0x80039378: 0x808080, men 500 x 600, women (1, 3 .. 9 and Ada) 420 x 520, Sherry
// 370 x 460); work 1 of the opcode would change it, no room of disc 1 does. pool: ticks it has
// spread, dead (0x8003ce98)
void enemy_player_shadow(int32_t x, int32_t y, int32_t z, int16_t dir, int pool)
{
    static const uint8_t grey[3] = { 0x80, 0x80, 0x80 }, blood[3] = { 0x10, 0xbf, 0xbf };
    int type = game_player_type();
    int w = type == PLAYER_SHERRY ? 370 : type == PLAYER_ADA || (type < 10 && (type & 1)) ? 420 : 500;
    if (shadow_tex >= 0)
        shadow_quad(x, y, z, dir, w + 8 * pool, (w == 370 ? 460 : w + 100) + 8 * pool, pool ? blood : grey);
}

static void shadow_quad(int32_t x, int32_t y, int32_t z, int16_t dir, int w, int h, const uint8_t rgb[3])
{
    int16_t hw = (int16_t)w, hh = (int16_t)h; // half its size
    int most = rgb[0] > rgb[1] ? rgb[0] : rgb[1];
    if (rgb[2] > most)
        most = rgb[2];
    int alpha = most * 31 / 255;
    if (alpha < 1)
        return;
    int blood = rgb[1] > rgb[0] + 0x40, green = rgb[0] > rgb[1] + 0x40; // green: the moth's
    glPolyFmt(POLY_ALPHA(alpha) | POLY_CULL_NONE | POLY_ID(60));
    glBindTexture(0, shadow_tex);
    glColor3b(blood ? 96 : 0, blood ? 4 : green ? 33 : 0, blood ? 4 : 0);
    glPushMatrix();
    glTranslatef32(x, y - 4, z);
    glRotateYi(dir);
    glBegin(GL_QUADS);
    glTexCoord2t16(0, 0);
    glVertex3v16(-hw, 0, -hh);
    glTexCoord2t16(inttot16(SHADOW_TEX), 0);
    glVertex3v16(hw, 0, -hh);
    glTexCoord2t16(inttot16(SHADOW_TEX), inttot16(SHADOW_TEX));
    glVertex3v16(hw, 0, hh);
    glTexCoord2t16(0, inttot16(SHADOW_TEX));
    glVertex3v16(-hw, 0, hh);
    glEnd();
    glPopMatrix(1);
    glColor3b(255, 255, 255);
}

// The colour of a part (+0x70, 128 = as it is) while they melt. The embryo (0x80102ecc) loses a red and
// blue a tick to 0x20, 31 ticks on (0x801030ec) all of it goes; the G adult's parts 0, 1 and 3
// (0x8010581c) one in three ticks, to 40 60 40: both turn green.
static int melt_colour(const EnemyType *t, const Enemy *e, int part, uint8_t rgb[3])
{
    int c = 128 - e->body_dark, rb, g = c;
    if (t->type == TYPE_G_EMBRYO) {
        int n = (4096 - e->flat[1]) / 40, late = e->sub == 3 && e->timer >= 31 ? e->timer - 30 : 0;
        rb = c - n > 0x20 ? c - n : 0x20;
        if (late) {
            rb = 0x10 - late;
            g = c - 0x30 - late;
        }
    } else if (t->type == TYPE_G_ADULT && (part < 2 || part == 3)) {
        int n = e->sub == 3 ? 64 : e->ga_count / 3 + 1;
        rb = c - (n < 64 ? n : 64);
        g = c - (n < 32 ? n : 32);
    } else {
        return 0;
    }
    rgb[0] = rgb[2] = (uint8_t)(rb < 0 ? 0 : rb);
    rgb[1] = (uint8_t)(g < 0 ? 0 : g);
    return 1;
}

// Melting (part flag 0x2000, 0x80026e0c): each part keeps its place and is scaled along the
// room's axes: wider, and flat on the floor.
static void draw_flat(const EnemyType *t, const Enemy *e)
{
    for (int b = 0; b < t->model.header->num_bones && b < POSE_BONES; b++) {
        if ((b < 16 && (e->hide_bones >> b & 1)) || (e->dark_parts >> b & 1))
            continue;
        GmMtx w = part_matrix(e, b);
        glPushMatrix();
        glTranslatef32(w.t[0], w.t[1], w.t[2]);
        if (!(b == GA_SAC && t->type == TYPE_G_ADULT)) // that one swells instead
            glScalef32(e->flat[0], e->flat[1], e->flat[0]);
        gm_turn_gl(w.r);
        uint8_t rgb[3];
        int own = melt_colour(t, e, b, rgb);
        if (own)
            game_light_part(rgb);
        gm_lists(t, b);
        if (own)
            game_light_part(NULL);
        glPopMatrix(1);
    }
}

// a dropped part: its bones alone, in the pose it fell in, lower by its drop
static void draw_piece(const EnemyType *t, const Enemy *e, const Piece *pc)
{
    Enemy g = *e;
    memcpy(g.pose_rot, pc->rot, sizeof(pc->rot));
    memcpy(g.pose_ofs, pc->ofs, sizeof(pc->ofs));
    g.hide_bones = (uint16_t)~pc->mask;
    g.stump = 0;
    g.dark_parts = ~pc->mask; // the parts from 16 on too: the grown G embryo has 23
    g.parts_off = 0;
    g.flinch = 0;
    g.ga_grow = 0;
    memset(&g.neck, 0, sizeof(g.neck));
    if (pc->flat[0]) {
        memcpy(g.flat, pc->flat, sizeof(g.flat));
        g.x = pc->x;
        g.y = pc->y + pc->drop;
        g.z = pc->z;
        g.dir = pc->dir;
        g.roll = g.tilt = 0;
        draw_flat(t, &g);
        return;
    }
    glPushMatrix();
    glTranslatef32(pc->x, pc->y + pc->drop, pc->z);
    glRotateYi(pc->dir);
    for (int b = 0; b < t->model.header->num_bones; b++)
        if (t->model.bones[b].parent < 0)
            draw_bone(t, &g, b);
    glPopMatrix(1);
}

// The legs left standing: the zombie's model in their pose from key 20,
// all but parts 1-7 left out.
static void draw_legs(const EnemyType *t, const Enemy *e, const Legs *l)
{
    Enemy g = *e;
    memcpy(g.pose_rot, l->rot, sizeof(l->rot));
    memcpy(g.pose_ofs, l->ofs, sizeof(l->ofs));
    g.hide_bones = (uint16_t)~LEG_BONES;
    g.flinch = 0;
    glPushMatrix();
    glTranslatef32(l->x, l->y, l->z);
    glRotateYi(l->dir);
    for (int b = 0; b < t->model.header->num_bones; b++)
        if (t->model.bones[b].parent < 0)
            draw_bone(t, &g, b);
    glPopMatrix(1);
}

// What a weapon does to this enemy (hit_tables.h: damage by distance, the hit lock). The
// shotguns check three / four times a shot, the custom magnum three (main.c): each check takes
// the nearest one not locked, so they hit up to three or four in a row.
static const WeaponHit *weapon_hit(const Enemy *e, int weapon)
{
    int type = types[e->type].type;
    if (weapon < 1 || weapon > HIT_WEAPONS || type < 0x10 || type >= 0x40)
        return NULL;
    return &hit_tables[type - 0x10][weapon - 1];
}

// What the hit checks read of an enemy by its type, from 0x20 on; the first row is the zombies'
// (the init of each overlay). zones: obj+0 bits 26-28, what of it can be hit: 1 the legs, 2 the
// body, 4 what is out of reach from below. near: how much farther a box from near reaches for it
// (obj+0x1ee). Its first cylinder: ahead (obj+0x94), radius (0x9a), y and half height (0x98, 0x9e).
typedef struct { int16_t zones, near, ahead, radius, up, half; } HitBody;
static const HitBody hit_bodies[1 + 0x1c] = {
    { 3, 500, 0, 500, -1500, 1500 },
    [1 + 0x00] = { 3, 600, 500, 0, -1000, 1000 },       // dog
    [1 + 0x01] = { 2, 300, 0, 350, -350, 530 },         // crow
    [1 + 0x02] = { 3, 700, 672, 592, 0, 600 },          // lickers (on a wall: hit_body)
    [1 + 0x04] = { 3, 700, 672, 592, 0, 600 },
    [1 + 0x03] = { 7, 1100, 3000, 600, 0, 2000 },       // alligator
    [1 + 0x05] = { 3, 800, 0, 1000, -1400, 1400 },      // spider
    [1 + 0x06] = { 1, 20, 0, 10, -10, 10 },             // its young
    [1 + 0x07] = { 1, 300, 0, 200, -200, 200 },         // G embryo
    [1 + 0x08] = { 3, 800, 0, 1300, -1500, 1500 },      // G adult
    [1 + 0x09] = { 7, 800, 0, 1, 0, 100 },              // cockroach
    [1 + 0x0a] = { 7, 800, 0, 700, -1700, 1700 },       // tyrant
    [1 + 0x0b] = { 7, 800, 0, 1000, -1800, 1800 },      // second tyrant
    [1 + 0x0d] = { 3, 800, 0, 800, 0, 500 },            // arm
    [1 + 0x0e] = { 3, 800, 800, 700, -1500, 1500 },     // Ivy
    [1 + 0x0f] = { 6, 1200, 0, 500, -500, 500 },        // vine
    [1 + 0x10] = { 3, 500, 0, 800, -1500, 1500 },       // G1
    [1 + 0x11] = { 3, 800, 0, 900, -1500, 1500 },       // G2
    [1 + 0x13] = { 7, 900, 0, 1100, -2000, 2000 },      // Birkin in 509
    [1 + 0x14] = { 7, 800, 400, 1400, -2000, 2000 },    // the last form (1100 before its change)
    [1 + 0x16] = { 3, 5700, -2000, 6000, -1500, 1500 }, // the last Birkin
    [1 + 0x19] = { 3, 800, 800, 700, -1500, 1500 },     // Ivy
    [1 + 0x1a] = { 3, 900, 0, 800, -800, 1000 },        // moth
    [1 + 0x1b] = { 2, 400, 0, 100, 0, 200 },            // larva
};

// ... now, for a shooter at height y; with the middle of its cylinder (obj+0x84 / 0x8c)
static HitBody hit_body(const Enemy *e, int32_t y, int32_t *x, int32_t *z)
{
    int type = types[e->type].type;
    HitBody h = hit_bodies[type >= 0x20 && type < 0x3c && hit_bodies[1 + type - 0x20].zones ? 1 + type - 0x20 : 0];
    if (is_zombie(e)) {
        if (on_ground(e))
            h = (HitBody){ 1, 500, 0, 200, -350, 350 };
    } else if (is_dog(e)) { // 0x80110f1c
        if (e->dg_stage)
            h.zones = 1, h.up = -500, h.half = 500;
        else if (e->dg_leap)
            h.zones = 6;
    } else if (is_licker(e)) { // by obj+0x232 (0x8010e4e8)
        if (on_wall(e))
            h = (HitBody){ 6, 484, 672, 384, -200, 600 };
        else if (e->surface == SURF_CEILING)
            h.zones = 4;
        else if (e->state == LICK_HANG && e->sub == 2)
            h.zones = 0;        // lets itself fall
        else if (e->lk_low && e->state != LICK_HURT && e->state != LICK_FALL && e->state != LICK_JUMP)
            h.zones = 1;        // low on the floor: only aimed down
    } else if (is_spider(e)) {  // 0x80113108
        int32_t over = y - e->y;
        if (e->state == ST_DEAD)
            h.zones = 1;
        else if (is_spiderling(e))
            h.zones = e->airborne ? 3 : 1;
        else if (e->surface == SURF_CEILING)
            h.zones = 4, h.up = 0;
        else if (on_wall(e))
            h.zones = over > 4200 ? 4 : over < 2100 ? 7 : 6;
    } else if (is_ivy(e)) {
        h.ahead = e->iv_body;
    } else if (is_g2(e)) {
        h.radius = bk.radius;
    } else if (is_moth(e)) {    // 0x8010d140
        if (e->mo_air || e->mo_onwall)
            h.zones = 6;
    } else if (is_larva(e)) {   // 0x8010d398
        if (e->y > y - 3600)
            h.zones |= 1;
    }
    const Body b = { -1, h.ahead, h.radius };
    body_at(e, &b, x, z);
    return h;
}

// not to be hit now, whatever the shot (obj+0x1d3, the status bits 0xc000)
static int hit_spared(const Enemy *e)
{
    return !alive(e) || e->hit_lock ||
           (is_crow(e) && ((e->flags & 0x40) || e->state == CROW_LIE)) || // status 0x40 or lying (variant 3)
           (is_roach(e) && e->state == RO_CLING); // on Leon: its place is that on his part (obj+0x38)
}

// The boxes of a shot: from, length and half width, near / middle / far (0x8009ea60 + weapon * 0x18
// + aim * 8; the PS1 keeps lengths and widths as quarters). No row: what the weapon fires hits by itself.
typedef struct { int16_t from, length, half; } ShotBox;
static const ShotBox shot_boxes[][3][3] = { // aimed straight, up, down
    { { { 200, 4000, 1500 }, { 4200, 4000, 2000 }, { 8200, 30000, 2500 } },     // handguns, sub machine gun
      { { 100, 4000, 1500 }, { 4100, 4000, 2000 }, { 8200, 10000, 2500 } },
      { { 100, 4000, 1500 }, { 4100, 4000, 2000 }, { 8100, 10000, 2500 } } },
    { { { 200, 4000, 500 }, { 4200, 4000, 600 }, { 7200, 30000, 700 } },        // magnums
      { { 100, 4000, 500 }, { 4100, 4000, 600 }, { 8100, 10000, 700 } },
      { { 100, 4000, 500 }, { 4100, 4000, 600 }, { 8100, 10000, 700 } } },
    { { { 200, 4000, 2500 }, { 4200, 4000, 3500 }, { 8200, 30000, 4500 } },     // shotgun
      { { 100, 3000, 2000 }, { 3100, 6000, 3000 }, { 9100, 10000, 4000 } },
      { { 100, 4000, 2000 }, { 4100, 4000, 3000 }, { 8100, 10000, 4000 } } },
    { { { 200, 4000, 2500 }, { 4200, 4000, 4000 }, { 8200, 30000, 5000 } },     // custom shotgun
      { { 100, 3000, 2000 }, { 3100, 4000, 3500 }, { 7100, 10000, 4500 } },
      { { 100, 4000, 2000 }, { 4100, 4000, 3500 }, { 8100, 10000, 4500 } } },
    { { { 200, 9000, 2000 } }, { { 200, 9000, 2000 } }, { { 200, 9000, 2000 } } }, // spark shot
    { { { 200, 30000, 2000 }, { 200, 30000, 2000 }, { 200, 30000, 2000 } } },   // gatling gun: straight only
};
#define SHOT_GATLING 5
static const int8_t shot_kind[HIT_WEAPONS + 1] = { -1, -1, 0, 0, 0, 1, 1, 2, 3, -1, -1, -1, -1, 0, 4, 0, -1, -1, SHOT_GATLING };

// The zone (0 legs, 1 body, 2 above) a box of the shot meets at a height dy against the shooter's
// (FUN_8003e750 and the masks 0x8009ef14), -1 none, -2 it passes above or below. pair: the
// weapon's heights aimed 0 up, 1 straight, 2 down; the farther boxes lie a third of them higher
// or lower each (shift).
static int shot_zone(const int16_t w[6], int pair, int shift, int dy, int zones)
{
    static const uint8_t masks[2][9] = { { 4, 2, 1, 2, 1, 4, 1, 2, 4 }, { 4, 2, 0, 2, 0, 0, 1, 2, 0 } };
    int a = w[2 * pair], b = w[2 * pair + 1], third = (a - b) / 3;
    a += shift * third;
    b += shift * third;
    if (dy < a || dy > b)
        return -2;
    const uint8_t *m = masks[pair == 1] + (dy < b + 2 * third ? 6 : dy < b + third ? 3 : 0);
    for (int k = 0; k < 3; k++)
        if (m[k] & zones)
            return m[k] >> 1;
    return -1;
}

static int enemy_struck(int best, int box, int zone, int weapon, int32_t x, int32_t z, int16_t dir, int aim);

// A shot (FUN_8003dd8c) by whoever stands at x, y, z facing dir: of the enemies he sees whose
// middle is in one of its boxes, at a height the weapon hits that type at, the nearest one. A
// box counts over the ones before it, also when what it meets there cannot be hit. Returns the
// enemy hit or -1. The weapon's row says what it does (weapon_hit; damage[3] and range are only
// for one without).
int enemy_hit(int32_t x, int32_t y, int32_t z, int16_t dir, int range, int weapon, const uint16_t damage[3], int aim)
{
    (void)range, (void)damage;
    int best = -1, best_box = 0, best_zone = 0, kind = weapon >= 1 && weapon <= HIT_WEAPONS ? shot_kind[weapon] : -1;
    int64_t best_d = 0;
    if (kind < 0)
        return -1;
    int32_t c = cosLerp(dir), s = sinLerp(dir);
    for (int i = 0; i < MAX_ENEMIES; i++) {
        const Enemy *e = &enemies[i];
        const WeaponHit *wh = hit_spared(e) ? NULL : weapon_hit(e, weapon);
        if (!wh)
            continue;
        int32_t tx, tz;
        HitBody h = hit_body(e, y, &tx, &tz);
        // a zombie on the ground: aimed level or up only one well below him (0x80100380)
        if (is_licker(e) && h.zones == 1 && (weapon == 7 || weapon == 8))
            h.zones = 3; // a low one: not under a shotgun's shot (0x8010e56c)
        if (!h.zones || (is_zombie(e) && on_ground(e) && weapon != 0x0E && weapon != 0x12 &&
                         ((aim == AIM_UP && e->y > y - 1500) || (aim == AIM_STRAIGHT && e->y > y - 1000))))
            continue;
        int32_t dx = tx - x, dz = tz - z;
        int32_t along = (int32_t)(((int64_t)dx * c - (int64_t)dz * s) >> 12);
        int32_t across = abs((int32_t)(((int64_t)dx * s + (int64_t)dz * c) >> 12));
        int box = 0, zone = -1;
        for (int k = 0; k < 3; k++) {
            const ShotBox *b = &shot_boxes[kind][aim][k];
            if (!b->length || along < b->from || along > b->from + b->length + (k ? 0 : h.near) ||
                across > b->half + h.radius)
                continue;
            static const uint8_t pairs[3] = { 1, 0, 2 }, spins[3] = { 1, 2, 0 }; // by aim; the gatling gun's three boxes
            int pair = kind == SHOT_GATLING ? spins[k] : pairs[aim];
            int met = shot_zone(hit_windows[wh->window], pair, kind == SHOT_GATLING ? 0 : pair == 0 ? k : pair == 2 ? -k : 0,
                                e->y - y, h.zones);
            if (met == -2)
                continue;
            box = k;
            zone = met;
        }
        int64_t d = (int64_t)dx * dx + (int64_t)dz * dz;
        if (zone < 0 || (best >= 0 && d >= best_d))
            continue;
        if (is_last(e)) // as big as the carriage: its front is in sight
            tx = e->x + GM_FRONT, tz = e->z;
        if (game_sight_blocked(x, y + EYE_PLAYER, z, tx, e->y + EYE_ENEMY, tz))
            continue;
        best = i;
        best_d = d;
        best_box = box;
        best_zone = zone;
    }
    return best < 0 ? -1 : enemy_struck(best, best_box, best_zone, weapon, x, z, dir, aim);
}

// What hits by a box of its own (FUN_800439f0): the knife, the flames, the rocket. box: from,
// length, half width along dir at the point at. The first enemy whose cylinder it meets, HIT_ALL:
// every one, by the damage from near; HIT_HEIGHT: its legs when it meets it low, HIT_LEVEL: its
// legs when it stands on Leon's floor. Returns the (last) one hit or -1.
int enemy_hit_box(const int32_t at[3], int16_t dir, const int16_t box[3], int weapon, int flags, int aim)
{
    int hit = -1;
    int32_t c = cosLerp(dir), s = sinLerp(dir);
    for (int i = 0; i < MAX_ENEMIES; i++) {
        const Enemy *e = &enemies[i];
        if (hit_spared(e) || !weapon_hit(e, weapon))
            continue;
        int32_t tx, tz;
        HitBody h = hit_body(e, leon_now.y, &tx, &tz);
        int32_t dx = tx - at[0], dz = tz - at[2];
        int32_t along = (int32_t)(((int64_t)dx * c - (int64_t)dz * s) >> 12);
        int32_t across = abs((int32_t)(((int64_t)dx * s + (int64_t)dz * c) >> 12));
        if (abs(at[1] - (e->y + h.up)) > h.half + 100 || along < box[0] || along > box[0] + box[1] + h.near ||
            across > box[2] + h.near)
            continue;
        int zone = 1;
        if (flags & HIT_HEIGHT) {
            if (e->y + h.up / 2 < at[1])
                zone = 0;
            if ((h.zones & 4) && at[1] < e->y + h.up / 2 * 3)
                zone = 2;
        }
        if ((flags & HIT_LEVEL) && abs(e->y - leon_now.y) < 1800)
            zone = 0;
        hit = enemy_struck(i, 0, zone, weapon, at[0], at[2], dir, aim);
        if (!(flags & HIT_ALL))
            break;
    }
    return hit;
}

// ... what it does to the enemy best. box: 0 near, 1 middle, 2 far; zone: 0 the legs, 1 the body, 2 above
// (obj+0x1d2 = 3 * box + zone); the shot came from x, z toward dir
static int enemy_struck(int best, int box, int zone, int weapon, int32_t x, int32_t z, int16_t dir, int aim)
{
    Enemy *e = &enemies[best];
    const WeaponHit *wh = weapon_hit(e, weapon);
    const uint16_t *damage = wh->damage;
    e->hit_lock = wh->lock;
    if (is_crow(e)) { // 10 HP, every weapon does 15 or more
        e->hp -= damage[box];
        game_blood(0, e->x, e->y - 200, e->z, dir, 15, e->floor_y);
        crow_shot(e, best, dir, weapon);
        return best;
    }
    if (is_arm(e)) { // any hit sends it back into the wall (0x80100f30, 0x80100fc0)
        int32_t hx, hy, hz;
        arm_hand(e, &hx, &hy, &hz);
        game_blood(0, hx, hy, hz, dir, 15, e->y);
        arm_shot(e);
        return best;
    }
    if (is_moth(e)) {
        e->hp -= damage[box];
        game_blood(1, e->x, e->y, e->z, dir, 20, e->floor_y);
        moth_shot(e, best, dir, weapon, box == 0);
        return best;
    }
    if (embryo_free(e)) {
        e->hp -= damage[box];
        game_blood(0, e->x, e->y - 100, e->z, dir, 10, e->floor_y);
        embryo_shot(e, weapon);
        return best;
    }
    if (is_actor(e)) {
        if (is_super_tyrant(e) && weapon == 0x11) // enemy_rocket_fired, or nothing
            return best;
        if (e->hp < 32767)
            e->hp -= damage[box];
        game_blood(0, e->x, e->y - 1200, e->z, dir, 20, e->floor_y);
        if (is_super_tyrant(e)) {
            sut_shot(e, weapon, shot_from_behind(e, dir));
            return best;
        }
        if (is_g1(e)) {
            g1_shot(e, weapon, box);
            return best;
        }
        if (is_gb(e)) {
            gb_shot(e, weapon, box);
            return best;
        }
        ga_weapon = weapon;
        ga_low = zone == 0 && box == 0; // obj+0x1d2 = 0
        if (is_g_adult(e))
            g_adult_shot(e);
        return best;
    }
    if (is_last(e)) {
        e->hp -= damage[box];
        gm_shot(e, weapon, x, z, dir);
        return best;
    }
    if (is_roach(e)) {
        e->hp -= damage[box];
        game_blood(1, e->x, e->y, e->z, dir, 10, 0);
        roach_shot(e);
        return best;
    }
    if (is_glast(e)) {
        if (e->state == GL_SECOND && (e->gl_mode == GL2_THROW || e->gl_held))
            return best;        // obj+0x1d3 & 0x80: nothing hits him while he has Leon
        if (e->state != GL_WAIT && e->state != GL_DROP && e->state != GL_CHANGE) {
            e->hp -= damage[box];
            if (e->hp < 0 && !e->aggr)
                e->hp = 1; // the first form cannot die: it changes at 700
        }
        game_blood(0, e->x, e->y - 1200, e->z, dir, 20, e->floor_y);
        glast_shot(e, weapon, box);
        return best;
    }
    if (is_g2(e)) {
        if (e->state != G2_PUPPET && e->state != G2_ENTER)
            e->hp -= damage[box];
        game_blood(0, e->x, e->y - 1600, e->z, dir, 20, e->floor_y);
        g2_shot(e, weapon, box);
        return best;
    }
    if (is_alligator(e)) {
        e->hp -= damage[box];
        game_blood(0, e->x, e->y - 500, e->z, dir, 20, e->floor_y);
        alligator_shot(e);
        return best;
    }
    if (is_ivy(e) || is_vine(e)) {
        if (e->hp < 30000)
            e->hp -= damage[box];
        if (is_vine(e))
            game_blood(1, e->x, e->y, e->z, dir, 15, e->floor_y);
        ivy_shot(e, best, weapon, zone == 0, box == 0);
        return best;
    }
    if (is_larva(e)) {
        game_blood(1, e->x, e->y - 100, e->z, dir, 10, e->floor_y);
        larva_shot(e, best, weapon);
        return best;
    }
    if (is_tyrant(e)) {
        e->hp -= damage[box];
        game_blood(0, e->x, e->y - 1800, e->z, dir, 20, e->floor_y);
        tyrant_shot(e);
        return best;
    }
    if (is_spider(e)) {
        e->hp -= damage[box];
        spider_shot(e, weapon, box);
        return best;
    }
    if (is_licker(e)) {
        e->hp -= damage[box];
        game_blood(0, e->x, body_y(e, 900), e->z, dir, 20, e->floor_y);
        licker_shot(e, best, dir);
        return best;
    }
    if (is_dog(e)) {
        e->hp -= damage[box];
        game_blood(0, e->x, e->y - 700, e->z, dir, 20, e->floor_y);
        if (weapon >= 5 && weapon <= 8 && box < 2)
            game_blood(0, e->x, e->y - 600, e->z, dir + 0x800, 30, e->floor_y);
        dog_shot(e, &leon_now, dir, weapon, box == 0);
        return best;
    }
    if (is_crawler(e)) {
        e->hp -= damage[box];
        game_blood(0, e->x, e->y - 300, e->z, dir, 20, e->y);
        if (e->hp < 0)
            crawler_die(e, best);
        else if (e->state != ST_GRAB)
            crawler_hit(e);
        return best;
    }
    e->hp -= damage[box];
    game_blood(0, e->x, e->y - 2300, e->z, dir, 20, e->y);
    // fire: the flamethrower (0x10) sets it alight from its 10th hit (+0x23a, the flinch
    // 0x80105378 and on the ground 0x80104e80), the grenade launcher's flame round (10) lying,
    // in the upper body (the recoil 0x80105b00) or when it kills (0x80108470)
    if (is_zombie(e) && !is_person(e)) {
        if (weapon == 0x10) {
            if (e->flame_hits >= 9)
                zombie_burn(e, 0);
            if (e->flame_hits < 255)
                e->flame_hits++;
        } else if (weapon == 0x0A && (e->state == ST_LYING || e->state == ST_DOWN || e->hp < 0 || box == 0)) {
            zombie_burn(e, 1);
        }
    }
    int shotgun = weapon == 7 || weapon == 8;
    if (shotgun) // the shotgun's spread: a burst of blood, not the handgun's splash
        blood_burst(e, dir, box == 0 ? 1600 : 1400);
    // Head bursts: the shotgun aimed up from near (0x80108b2c: head and arms)
    // and the magnums' killing hit (0x80109204) take the head off (part 8): it
    // dies, half the time (rand & 1) after walking on headless (headless_tick).
    int standing = e->state != ST_LYING && e->state != ST_DOWN && e->state != ST_GRAB;
    if (is_zombie(e) && !is_person(e) && !is_crawler(e) && standing && zone == 0 &&
        (shotgun || ((weapon == 5 || weapon == 6) && e->hp < 0))) {
        zombie_legs(e, best, dir);
        return best;
    }
    if (!is_person(e) && standing &&
        ((shotgun && aim == AIM_UP && box == 0) || ((weapon == 5 || weapon == 6) && e->hp < 0))) {
        e->hide_bones |= 1 << BONE_HEAD;
        if (shotgun) { // 0x80108b2c: the arm of parts 9-11 too, half the time the other (12-14)
            uint16_t off = (e->lost_arms & ARM_9) ? 0 : 0x0E00;
            if (!(e->lost_arms & ARM_12) && !(rnd() & 1))
                off |= 0x7000;
            e->hide_bones |= (e->lost_arms & ARM_9) ? 0x0E00 : 0; // its rest just goes
            off &= ~e->hide_bones;
            if (off)
                piece_lies(drop_parts(e, off, dir, 100, 0, 30), e); // 0x80108d9c, 0x80108e58
            e->stump = 0;
            e->torn = 1; // the chest is mesh 16 now
        }
        if (e->hp >= 0)
            e->hp = -1;
        blood_burst(e, dir, 1900);
        blood_burst(e, (dir + 0x2000) & 32767, 2000);
        sound_at(e, SND_TEAR);
        if (rnd() & 1) { // walks on with its gait (blend 15), out of reach of shots (obj+0x1d3 | 0x80)
            e->state = ST_HEADLESS;
            e->sub = 1;
            e->flinch = 0;
            e->standing = 0;
            e->routine = 1;
            e->timer = shotgun ? (rnd() & 0x1F) + 15 : (rnd() & 0x3F) + 30;
            set_anim(e, SET_GAIT, e->gait, 0);
            grab_lost(best);
            return best;
        }
        e->push_dir = dir;
        e->push = shotgun ? 300 : 0;
        fall(e, 1);
        return best;
    }
    // the arms (0x801051c8): on its feet, alive and not out of stagger, the upper body's zone
    // used up (the legs have their own), hit from the side
    if (is_zombie(e) && !is_person(e) && zone == 1) {
        static const uint8_t handgun[3] = { 4, 2, 0 }, other[3] = { 2, 1, 0 };
        e->zone_upper -= ((weapon >= 1 && weapon <= 4) || weapon == 13 ? handgun : other)[box];
        if (e->zone_upper < 0)
            e->zone_upper = -1;
        // from where he stands, not where he aims (0x8003e630)
        int from = (int)(atan2f((float)-(e->z - z), (float)(e->x - x)) * 32768.0f / 6.2831853f);
        int side = ((from - e->dir + 16384) & 32767) - 16384;
        if (e->zone_upper < 0 && e->hp >= 0 && standing && e->stagger > 0 && !e->lost_arms &&
            abs(side) >= 0x200 * 8 && abs(side) < 0x600 * 8)
            shoot_arm(e, side > 0);
    }
    // The shotgun (zombie tables 0x8010c764 / 0x8010ca48, weapons 7 and 8,
    // upper body): near it throws the zombie over (0x8010663c; the PS1 then
    // often uses "thrown backward" 0x80109550 - impulse 400, -50 per tick,
    // a burst of blood, sound 0xb / 0xd - and crawlers / head bursts, which
    // need parts this port does not have yet: thrown backward always).
    // Middle distance: the heavy recoil 0x80105b00 (impulse 450, bleeding for
    // 10 ticks, sound 0xc / 0xd) when it survives; far: the normal hit.
    // The magnums kill with every hit; the PS1 bursts the head then
    // (0x80109204, part 8 flies off, which this port does not have yet):
    // the burst of blood and the fall
    if ((weapon == 5 || weapon == 6) && !is_person(e) && e->hp < 0) {
        blood_burst(e, dir, 1900);
        fall(e, 1);
        sound_at(e, (rnd() & 1) ? SND_MOAN + 3 : SND_MOAN + 1);
        return best;
    }
    if ((weapon == 7 || weapon == 8) && !is_person(e) && box < 2) {
        e->push_dir = dir;
        if (box == 0) {
            // 0x8010663c, the upper body from near: one on its feet that lives
            // is torn in two, a dead one a quarter of the time, else it is
            // thrown back (0x80109550). Aimed up the PS1 tears off the head
            // and arms instead (0x80108b2c), aimed down the legs (zombie_legs)
            if (aim == AIM_STRAIGHT && e->state != ST_LYING && e->state != ST_DOWN && e->state != ST_GRAB &&
                (e->hp >= 0 || !(rnd() & 3))) {
                zombie_split(e, best, dir);
                return best;
            }
            blood_burst(e, dir, 1900);
            e->push = 400;
            fall(e, e->hp < 0);
            sound_at(e, (rnd() & 1) ? SND_MOAN + 3 : SND_MOAN + 1);
            return best;
        }
        if (e->hp >= 0 && e->state != ST_LYING && e->state != ST_DOWN && e->state != ST_GRAB) {
            e->bleed = 10;
            if (!e->moan_pause) {
                sound_at(e, (rnd() & 1) ? SND_MOAN + 2 : SND_MOAN + 3);
                e->moan_pause = MOAN_PAUSE;
            }
            zombie_recoil(e, shot_from_behind(e, dir));
            return best;
        }
    }
    if (e->hp < 0) { // dies (0x80108470)
        int down = !standing;
        fall(e, 1);
        e->crawl_after = !down && is_zombie(e) && !is_person(e) && !is_crawler(e);
        sound_at(e, (rnd() & 1) ? SND_MOAN + 3 : SND_MOAN + 1);
        return best;
    }
    if (e->state == ST_LYING || e->state == ST_DOWN || e->state == ST_GRAB)
        return best;
    // the hit (0x80105378): a groan, and it bends (zombie_flinch); each costs
    // stagger (obj+0x223, table 0x8010ca57 by weapon), which comes back while
    // it has more than 80 HP. A hit while out of stagger (the dispatcher
    // 0x80104e80): the first time it reels back (0x80105b00), the next time
    // (or a stab) it falls
    if (!e->moan_pause) {
        sound_at(e, (rnd() & 1) ? SND_MOAN + 1 : SND_MOAN + 2);
        e->moan_pause = MOAN_PAUSE;
    }
    if (weapon == 0x0A && box == 0 && e->state != ST_RECOIL) { // the flame round's table: 0x80105b00
        zombie_recoil(e, shot_from_behind(e, dir));
        return best;
    }
    if (e->stagger <= 0) {
        if (e->stagger_out || weapon == 1) {
            e->stagger = (rnd() & 0xF) + 0x10;
            e->stagger_out = 0;
            fall(e, 0);
        } else {
            e->stagger_out = 1;
            zombie_recoil(e, shot_from_behind(e, dir));
        }
        return best;
    }
    if (weapon > 0 && weapon < 20)
        e->stagger -= stagger_hit[weapon];
    if (e->stagger <= 0 && e->hp > 80)
        e->stagger = (rnd() & 0xF) + 0x10;
    if ((weapon == 0x0F || weapon == 0x12) && is_zombie(e) && !is_person(e) && !is_crawler(e) && e->state != ST_RECOIL)
        zombie_smg(e, best, dir, x, z);
    else if (e->state != ST_RECOIL && e->state != ST_SMG)
        zombie_flinch_start(e, shot_from_behind(e, dir), weapon == 0x10 ? 2 : 0x18);
    return best;
}

// A zombie that fell dead goes to routine 7 (0x8010a380, states 0x8010019c):
// it lies in pose 0x17 (0x16 fallen backward) and one in three twitches -
// the pose's ten keys again, 40 times after 1-16 frames, then 30 times after
// 60-123 frames, then it lies still (the others lie still at once).
static void body_start(Enemy *e)
{
    set_anim(e, SET_MAIN, e->fall_back ? A_LIE - 1 : A_LIE, 0);
    e->body_count = 40;
    e->body_step = rnd() % 3 == 0 ? 1 : BODY_STILL;
}

static void body_tick(Enemy *e)
{
    switch (e->body_step) {
    case 1: // the twitch
    case 5:
        if (anim_step(e, NULL))
            e->body_step++;
        break;
    case 2: // 0x8010a54c
        e->body_wait = (rnd() & 15) + 1;
        e->body_step = 3;
        if (e->body_count-- == 0) {
            e->body_step = 4;
            e->body_count = 30;
        }
        break;
    case 3:
        if (e->body_wait-- == 0)
            e->body_step = 1;
        break;
    case 4:
        if (e->body_wait-- == 0)
            e->body_step = 5;
        break;
    case 6: // 0x8010a5fc
        e->body_wait = (rnd() & 63) + 60;
        e->body_step = 4;
        if (e->body_count-- == 0)
            e->body_step = BODY_STILL;
        break;
    }
}

// falling (dead or knocked down), lying, getting up
static void fallen(Enemy *e, int i)
{
    int32_t fwd;
    if (e->sub == 1) { // falls with the animation's motion
        int done = anim_step(e, &fwd);
        walk(e, i, fwd);
        if (done) {
            // on its face, 1 in 4 is not dead yet: a crawler with 1 HP, 7 in 8 of them lie in wait (0x80108858)
            if (e->state == ST_DYING && e->crawl_after && !e->fall_back && !(rnd() & 3)) {
                e->crawl_after = 0;
                e->hp = 1;
                become_crawler(e, !(rnd() & 7));
                return;
            }
            if (e->state == ST_DYING) {
                e->state = ST_DEAD;
                start_pool(e, i);
                body_start(e);
                return;
            }
            e->sub = 2;
        }
        return;
    }
    if (e->state != ST_DOWN)
        return;
    if (e->sub == 2) {
        if (e->timer-- > 0)
            return;
        set_anim(e, SET_MAIN, e->fall_back ? A_GET_UP + 1 : A_GET_UP, 0);
        e->sub = 3;
        moan(e, SND_MOAN + 2);
    } else if (anim_step(e, NULL)) {
        enter_state(e, ST_CHASE);
    }
}

// the moth's burnt wings: meshes 13-16 (em2ds.py keeps them as roots of their own), drawn
// in place of parts 3-6 once they are burnt off (0x80103060)
#define MO_STUMP_FIRST 13
#define MO_STUMP_FOR 3

// in the ITCM (4 KB of its 32): up to 360 parts a frame, in the 8 KB cache it and what it calls push
// each other out
ITCM_CODE static void draw_bone(const EnemyType *t, const Enemy *e, int bone)
{
    const Model *m = &t->model;
    const ModelBone *b = &m->bones[bone];
    if (b->parent < 0 && bone >= MO_STUMP_FIRST && is_moth(e))
        return;
    const int16_t *rot = e->pose_rot[bone < POSE_BONES ? bone : 0];
    glPushMatrix();
    if (b->parent < 0)
        glTranslatef32(e->pose_ofs[0], e->pose_ofs[1], e->pose_ofs[2]);
    else if (t->shapes && bone < 29 && (bk.hung >> bone & 1)) // 0x80026a18
        glTranslatef32(b->pos[0] * bk.scale[b->parent][0] >> 12, b->pos[1] * bk.scale[b->parent][1] >> 12,
                       b->pos[2] * bk.scale[b->parent][2] >> 12);
    else
        glTranslatef32(b->pos[0], b->pos[1], b->pos[2]);
    int bend = bone < 2 ? flinch_bend(e) : 0; // the hit: part 0 after its turn, part 1 before
    if (bone == 1 && bend)
        glRotateZi(bend * 8);
    int turn_y = rot[1], turn_z = rot[2];
    if (bone == BONE_HEAD && (e->neck.turn[0] || e->neck.turn[1]) && is_person(e)) {
        turn_y += e->neck.turn[0] * 8;
        turn_z += e->neck.turn[1] * 8;
    } else if ((bone == 6 || bone == 7) && is_alligator(e) && e->ag_bend[bone - 6]) {
        turn_z += e->ag_bend[bone - 6] * 8; // touched: its body bends (obj+0x22a / 0x228, 0x80100378)
    }
    model_turn(rot[0], turn_y, turn_z);
    if (bone == 0 && bend)
        glRotateZi(-bend * 8);
    int mesh = bone, wing = is_moth(e) && bone >= MO_STUMP_FOR && bone < MO_STUMP_FOR + 4;
    if (e->stump && bone == e->stump && t->extra > 0)
        mesh = m->header->num_bones; // the arm's stump
    if (e->torn && bone == 0 && t->extra > 1)
        mesh = m->header->num_bones + 1;
    if (wing && e->mo_stumps && MO_STUMP_FIRST + bone - MO_STUMP_FOR < m->header->num_bones)
        mesh = MO_STUMP_FIRST + bone - MO_STUMP_FOR;
    if (e->g1_bare && bone == G1_HAND && t->extra > 0)
        mesh = m->header->num_bones;
    if (t->chest && bone < 15) {
        if (t->chest[CH_BLOOD + bone] >= 0 && (e->ch_blood & (bone == BONE_HEAD || bone > 11 ? 2 : 1)))
            mesh = t->chest[CH_BLOOD + bone];
        else if (bone == 11 && e->ch_hand && t->chest[CH_HAND] >= 0)
            mesh = t->chest[CH_HAND];
    }
    int slim = e->g1_slim[0] && !(bone >= 1 && bone <= 6 && bone != 3); // all but the arm with the pipe
    int claw = e->gb_claws && bone >= GB_CLAW_FIRST && bone <= GB_CLAW_LAST;
    int own = t->shapes && bone < 29 && (bk.scaled >> bone & 1);
    int scaled = (wing && e->mo_wing_scale) || slim || claw || own || e->flat[0];
    int eye = !t->shapes ? -1 : bone == bk.eye_part[0] ? 0 : bone == bk.eye_part[1] ? 1 : -1;
    if (e->ga_grow && bone == 7 + e->ga_arm) // its arm grows again (0x80104bac)
        claw = 1;
    scaled |= claw;
    int skin = t->skin && bone == 0; // its list goes from matrix to matrix
    if (skin)
        glPushMatrix();
    if (own) {
        glPushMatrix();
        glScalef32(bk.scale[bone][0], bk.scale[bone][1], bk.scale[bone][2]);
    } else if (claw) {
        glPushMatrix();
        glScalef32(4096, e->ga_grow ? e->ga_grow : e->gb_claws, 4096);
    } else if (e->flat[0]) {
        glPushMatrix();
        glScalef32(e->flat[0], e->flat[1], e->flat[0]);
    } else if (slim) {
        glPushMatrix();
        glScalef32(e->g1_slim[0], e->g1_slim[1], e->g1_slim[0]);
    } else if (scaled) { // its own mesh only, not the parts below
        glPushMatrix();
        glScalef32(e->mo_wing_scale, e->mo_wing_scale, e->mo_wing_scale);
    }
    if (wing && e->mo_burning) { // dark while they burn (0x1f of 128, 0x80104bb4)
        game_light_dim(31 * 0x1F / 128);
        game_light_character(e->x, e->y, e->z);
    }
    const uint8_t *scene = e->tint && bone < TINT_PARTS ? part_tints[e->tint - 1].rgb[bone] : NULL;
    if (scene)
        game_light_part(scene);
    int tint = t->shapes && bone < 29 && (bk.tinted >> bone & 1);
    int acid = e->sp_acid && !e->charred && !e->body_dark && bone >= SP_LEG_PART(0) && bone < SP_LEG_PART(8) &&
               (e->sp_acid >> ((bone - SP_LEG_PART(0)) / 2) & 1) && is_spider(e);
    int red = sut.red && bone >= 8 && bone <= 11 && is_super_tyrant(e);
    if (tint && t->type == TYPE_G_ADULT)
        part_colour(bk.tint[bone]);
    else if (tint)
        part_light(bk.tint[bone]);
    if (acid) // the lower half, the upper one
        part_colour(bone & 1 ? (const uint8_t[3]){ 0x4f, 0x2f, 0x10 } : (const uint8_t[3]){ 0x3f, 0x1f, 0x10 });
    if (red)
        part_colour((const uint8_t[3]){ 208, 80, 80 }); // 0x80102a7c
    for (int p = 0; p < t->pages && !(bone < 16 && (e->hide_bones >> bone & 1)) && !(bone < 32 && ((e->dark_parts | e->parts_off) >> bone & 1)) &&
                    !(t->shapes && bone < 32 && (bk.hidden >> bone & 1));
         p++) {
        uint32_t off = m->lists[mesh * t->pages + p];
        if (off) {
            int page = bone < 16 && e->bone_page[bone] && e->bone_page[bone] <= t->pages ? e->bone_page[bone] - 1 : p;
            glBindTexture(0, t->tex[page]);
            int look = eye >= 0 && p == bk.eye_page[eye];
            if (look)
                eye_shift(bk.eye[eye].u, bk.eye[eye].v);
            glCallList((const u32 *)((const uint8_t *)m->data + off));
            if (look)
                eye_shift(0, 0);
        }
    }
    if (wing && e->mo_burning)
        game_light_character(e->x, e->y, e->z);
    if (scene)
        game_light_part(NULL);
    if (tint || red || acid)
        part_light(NULL);
    if (bone == 0 && e->ch_open && t->chest) // moves with the torso (0x800588bc / 0x800589d0)
        gm_lists(t, t->chest[CH_OPEN]);
    if (scaled || skin)
        glPopMatrix(1);
    int slot = (int)(e - enemies); // what the part carries (main.c; the legs' copy carries nothing)
    if (slot >= 0 && slot < MAX_ENEMIES)
        game_draw_attached(slot == PARTNER_SLOT ? 1 : slot + 2, bone);
    for (int c = t->first_child[bone]; c >= 0; c = t->next_sibling[c])
        draw_bone(t, e, c);
    glPopMatrix(1);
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

// ---------------------------------------------------------------- plc_neck
// Modes (table 0x800111e0) as obj+0x1c0 bits, always with 0x80: 0 -> 0x12
// (the head as the animation has it), 1 -> 0x04 (looks at a point, or with
// p[1] = 0x8000 at character p[0]), 2 -> 0x08 (p[1] / p[2]: a fixed turn from
// the facing and up / down), 3 -> 0x2a (nods p[0] times), 4 -> 0x58 (shakes
// its head p[0] times), 5 -> 0x04 at a character (p[0] 1 Leon, 2 the partner,
// else enemy p[1]), 6 -> 0 (looks about on its own again). Bit 1: no turn at
// all. Speeds: bytes 8 / 9 (else 0x60 a frame); clamps 0x200 / 0x138.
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

int game_character_head(int k, int32_t out[3]); // main.c: 0 Leon, 1 the partner, 2 + slot an enemy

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
static void enemy_neck_tick(Enemy *e)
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

// where a point of a part is in the room (main.c: a carried object let go, super_reset)
int enemy_part_point(int slot, int bone, const int32_t local[3], int32_t out[3])
{
    if (slot == 0xFF)
        slot = PARTNER_SLOT;
    if (slot < 0 || slot >= MAX_ENEMIES || !present(&enemies[slot]))
        return 0;
    const Enemy *e = &enemies[slot];
    if (bone < 0 || bone >= types[e->type].model.header->num_bones)
        return 0;
    bone_point(e, bone, local, &out[0], &out[1], &out[2]);
    return 1;
}

// Is the point roughly inside the current view? (camera from main.c)
int camera_sees(int32_t x, int32_t y, int32_t z, int32_t margin);
// main.c: seen by the camera only through a wall (room boxes, not masks)
int camera_occluded(int32_t x, int32_t y, int32_t z);
// main.c: (x, z) inside the view area of the shown camera
extern int cull_models;  // main.c: POLY_CULL_* that drops faces turned away
int game_light_character(int32_t x, int32_t y, int32_t z); // main.c: the room lights, POLY_FORMAT_LIGHTn bits
void game_light_dim(int dim);             // ... its colours times dim / 31, once

// Ivy's vines, right after her
static void ivy_vines_draw(int slot, int poly_id, int reserve_vertices, int reserve_polygons)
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
        glPolyFmt(POLY_ALPHA(31) | cull_models | POLY_ID(poly_id) | game_light_character(o->x, o->y, o->z));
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

// ---- bursting parts (Burst, above)
static Burst *burst_part(Enemy *e, int part, int up, int down, int out, int brake, int scale, uint32_t rgb)
{
    const Model *m = &types[e->type].model;
    Burst *b = bursts;
    while (b < bursts + MAX_BURSTS && b->on)
        b++;
    if (b == bursts + MAX_BURSTS || part >= m->header->num_bones || part >= 32 || (e->dark_parts >> part & 1))
        return NULL;
    if (!e->pose_valid)
        update_pose(e);
    memset(b, 0, sizeof(*b));
    b->on = 1;
    b->slot = (uint8_t)(e - enemies);
    b->part = (uint8_t)part;
    b->dir = e->dir;
    b->up = (int16_t)up;
    b->down = (int16_t)down;
    b->out = (int16_t)out;
    b->brake = (int16_t)brake;
    b->scale = (int16_t)scale;
    for (int k = 0; k < 3; k++)
        b->rgb[k] = (uint8_t)(rgb >> (8 * k));
    GmMtx w = part_matrix(e, part);
    memcpy(b->r, w.r, sizeof(b->r));
    memcpy(b->t, w.t, sizeof(b->t));
    e->dark_parts |= 1u << part; // no more on the body
    return b;
}

static void bursts_tick(void) // 0x800281e4
{
    for (Burst *b = bursts; b < bursts + MAX_BURSTS; b++) {
        if (!b->on)
            continue;
        if (++b->tick >= BURST_TICKS || !enemies[b->slot].active) {
            b->on = 0;
            continue;
        }
        b->up += b->down;
        b->t[1] += b->up;
        b->out += b->brake;
        if (b->out < 0)
            b->out = 0;
        b->t[0] += (b->out * cosLerp(b->dir)) >> 12;
        b->t[2] -= (b->out * sinLerp(b->dir)) >> 12;
    }
}

// its triangles, each (a quarter of the normal of its first corner, whole numbers) x table
// 0x800960ac away from its place
static void burst_lists(const EnemyType *t, int mesh, int far)
{
    const Model *m = &t->model;
    for (int p = 0; p < t->pages; p++) {
        uint32_t off = m->lists[mesh * t->pages + p];
        if (!off)
            continue;
        const uint32_t *w = (const uint32_t *)((const uint8_t *)m->data + off);
        uint32_t len = *w++, k = 0, normal = 0;
        int corners = 3, corner = 0, d[3] = { 0, 0, 0 };
        glBindTexture(0, t->tex[p]);
        while (k < len) {
            uint32_t ids = w[k++];
            for (int c = 0; c < 4; c++) {
                int cmd = (ids >> (8 * c)) & 0xFF;
                if (cmd == 0x40) {
                    corners = w[k] == 1 ? 4 : 3;
                    corner = 0;
                    glBegin(w[k++]);
                } else if (cmd == 0x21) {
                    normal = w[k++];
                } else if (cmd == 0x22) {
                    glTexCoord2t16(w[k] & 0xFFFF, w[k] >> 16);
                    k++;
                } else if (cmd == 0x23) {
                    for (int q = 0; q < 3 && corner == 0; q++)
                        d[q] = ((int32_t)(normal << (22 - 10 * q)) >> 29) * far;
                    glVertex3v16((int16_t)(w[k] + d[0]), (int16_t)((w[k] >> 16) + d[1]), (int16_t)(w[k + 1] + d[2]));
                    k += 2;
                    corner = corner + 1 < corners ? corner + 1 : 0;
                } else if (cmd == 0x20 || cmd == 0x14) {
                    k++;
                }
            }
        }
        glEnd();
    }
}

static void bursts_draw(const Enemy *e, int slot, int poly_id, int reserve_vertices, int reserve_polygons)
{
    static const int16_t far[BURST_TICKS] = { 30, 59, 87, 114, 140, 165, 189, 212, 234, 255, 275, 294, 312, 329, 345,
                                              360, 374, 387, 399, 410, 420, 429, 437, 444, 450, 455, 459, 462, 464, 465 };
    for (const Burst *b = bursts; b < bursts + MAX_BURSTS; b++) {
        if (!b->on || b->slot != slot)
            continue;
        while (GFX_BUSY)
            ;
        if (GFX_VERTEX_RAM_USAGE + 360 + reserve_vertices > VERTEX_LIMIT || GFX_POLYGON_RAM_USAGE + 120 + reserve_polygons > POLYGON_LIMIT)
            break;
        glPolyFmt(POLY_ALPHA(31) | POLY_CULL_NONE | POLY_ID(poly_id));
        glColor3b(b->rgb[0] < 128 ? b->rgb[0] * 2 : 255, b->rgb[1] < 128 ? b->rgb[1] * 2 : 255,
                  b->rgb[2] < 128 ? b->rgb[2] * 2 : 255);
        glPushMatrix();
        glTranslatef32(b->t[0], b->t[1], b->t[2]);
        gm_turn_gl(b->r);
        if (b->scale != 4096)
            glScalef32(b->scale, b->scale, b->scale);
        burst_lists(&types[e->type], b->part, far[b->tick]);
        glPopMatrix(1);
        glColor3b(255, 255, 255);
    }
}

// The enemies a second time in the room's mirror (0x8002df9c; room 20E's lickers), if there is
// room for them: also one beside the picture, as long as it stands in the view area
static void draw_mirrored(int reserve_vertices, int reserve_polygons)
{
    for (int i = 0; i < MAX_ENEMIES; i++) {
        Enemy *e = &enemies[i];
        const EnemyType *t = &types[e->type];
        if (!present(e) || e->hidden || (e->script_flags_hi & CHAR_HI_HIDDEN) || !t->drawable || t->skin || is_train(e))
            continue;
        while (GFX_BUSY)
            ;
        if (GFX_VERTEX_RAM_USAGE + (e->cost_v ? e->cost_v : t->vertices) + reserve_vertices > VERTEX_LIMIT ||
            GFX_POLYGON_RAM_USAGE + (e->cost_p ? e->cost_p : t->polygons) + reserve_polygons > POLYGON_LIMIT ||
            !game_mirror_begin(e->x, e->y, e->z, 3 + i))
            continue;
        if (!e->pose_valid)
            update_pose(e);
        glTranslatef32(e->x, e->y, e->z);
        if (e->roll)
            glRotateXi(e->roll);
        surface_turn(e);
        glRotateYi(e->dir);
        if (e->tilt)
            glRotateZi(e->tilt);
        for (int b = 0; b < t->model.header->num_bones; b++)
            if (t->model.bones[b].parent < 0)
                draw_bone(t, e, b);
        game_mirror_end();
    }
}

// The cockroaches on Leon's part bone, in its matrix (main.c draw_bone; 0x80100e58: obj+0x80)
void enemy_draw_clinging(int bone)
{
    if (!roach.on)
        return;
    for (int i = 0; i < MAX_ENEMIES; i++) {
        const Enemy *e = &enemies[i];
        const EnemyType *t = &types[e->type];
        if (!present(e) || !is_roach(e) || e->state != RO_CLING || !e->ro_place || !e->pose_valid || !t->drawable)
            continue;
        const int16_t *r = roach_place[e->ro_place - 1];
        if (r[0] != bone)
            continue;
        glPushMatrix();
        glTranslatef32(r[1], r[2], r[3]);
        glRotateXi((r[4] * 8) & 32767);
        glRotateYi((r[5] * 8) & 32767);
        glRotateZi((r[6] * 8) & 32767);
        for (int b = 0; b < t->model.header->num_bones; b++)
            if (t->model.bones[b].parent < 0)
                draw_bone(t, e, b);
        glPopMatrix(1);
    }
}

void enemy_draw(int reserve_vertices, int reserve_polygons)
{
    // nearest first: simple selection on the distance to the camera
    int order[MAX_ENEMIES], n = 0;
    int32_t dist[MAX_ENEMIES];
    for (int i = 0; i < MAX_ENEMIES; i++) {
        const Enemy *e = &enemies[i];
        if (!present(e) || e->hidden || (e->script_flags_hi & CHAR_HI_HIDDEN) || !types[e->type].drawable ||
            !anim_model(e)->anims[e->anim].count || (is_roach(e) && e->state == RO_CLING))
            continue;
        if (is_train(e)) { // bigger than the view; the body first, then its tentacles
            int j = n++;
            for (; j > 0; j--) {
                order[j] = order[j - 1];
                dist[j] = dist[j - 1];
            }
            int at = is_last(e) ? 0 : n > 1 && is_last(&enemies[order[1]]) ? 1 : 0;
            if (at)
                order[0] = order[1];
            order[at] = i;
            dist[0] = dist[at] = -0x10000 + i;
            continue;
        }
        int32_t d = camera_sees(e->x, body_y(e, 900), e->z, 1200);
        // the PS1 tests only the view area; the walls are this port's (masks
        // at fixed depths) - not for what the room script shows, room 201's
        // licker passing the window outside
        if (d >= 0 && (!camera_view_area(e->x, e->z) ||
                       (!(is_licker(e) && e->state == LICK_SCRIPT) && camera_occluded(e->x, e->y, e->z))))
            d = -1;
        if (d < 0) {
            enemies[i].drawn = 0;
            enemies[i].was_visible = 0;
            continue; // off screen
        }
        if (e->drawn)
            d -= KEEP_BONUS;
        int j = n++;
        while (j > 0 && dist[j - 1] > d) {
            order[j] = order[j - 1];
            dist[j] = dist[j - 1];
            j--;
        }
        order[j] = i;
        dist[j] = d;
    }
    for (int k = 0; k < n; k++) {
        Enemy *e = &enemies[order[k]];
        const EnemyType *t = &types[e->type];
        e->drawn = 0;
        // never drawn yet: all faces, or about 60 % with culling
        int est_v = e->cost_v, est_p = e->cost_p;
        if (!est_v) {
            est_v = cull_models == POLY_CULL_NONE ? t->vertices : t->vertices * 3 / 5;
            est_p = cull_models == POLY_CULL_NONE ? t->polygons : t->polygons * 3 / 5;
        }
        while (GFX_BUSY)
            ; // the counters are exact once the geometry engine is idle
        int v0 = GFX_VERTEX_RAM_USAGE, p0 = GFX_POLYGON_RAM_USAGE;
        if (v0 + est_v + reserve_vertices > VERTEX_LIMIT || p0 + est_p + reserve_polygons > POLYGON_LIMIT)
            continue; // a cheaper one further back may still fit
        if (!e->pose_valid)
            update_pose(e);
        if (is_vine(e) && e->state == IV_BURN) // its parts darken 1 a frame (0x80102048): 128 to 0
            game_light_dim(e->timer2 > 0 ? e->timer2 * 31 / 4096 : 0);
        else if (types[e->type].type == TYPE_SUPER_TYRANT && sut.dark)
            game_light_dim(15); // 0x40 of 128
        else if (is_alligator(e) && alg.light)
            game_light_dim(alg.light * 31 / 4096);
        else if (e->charred || (e->body_dark && !is_last(e) && !e->flat_world)) // their own: gm_draw, draw_flat
            game_light_dim((e->charred ? CHARRED_DIM : 31) - e->body_dark * 31 / 128);
        glPolyFmt(POLY_ALPHA(e->em_fade ? e->em_fade : 31) | cull_models | POLY_ID(3 + order[k]) |
                  game_light_character(e->x, e->y, e->z));
        if (is_train(e)) {
            gm_draw(t, e);
        } else if (types[e->type].type == TYPE_SUPER_TYRANT && sut.burst) {
            sut_draw(t, e);
        } else if (e->flat[0] && e->flat_world) {
            if (t->type == TYPE_G_ADULT)
                shapes_draw(t);
            glPushMatrix();
            if (e->em_scale) { // an embryo killed before it had its size
                glTranslatef32(e->x, e->y, e->z);
                glScalef32(e->em_scale, e->em_scale, e->em_scale);
                glTranslatef32(-e->x, -e->y, -e->z);
            }
            draw_flat(t, e);
            glPopMatrix(1);
        } else {
            if (types[e->type].type == TYPE_SUPER_TYRANT && t->morph && sut.shown != sut.weight) {
                morph(t, &sut.weight); // his heart beats
                sut.shown = sut.weight;
            }
            glPushMatrix();
            glTranslatef32(e->x, e->y, e->z);
            if (e->roll)
                glRotateXi(e->roll);
            surface_turn(e);
            glRotateYi(e->dir);
            if (e->tilt)
                glRotateZi(e->tilt);
            if (e->em_scale)
                glScalef32(e->em_scale, e->em_scale, e->em_scale);
            if (t->skin) {
                int32_t rot[SKIN_BONES][3];
                const int32_t ofs[3] = { e->pose_ofs[0], e->pose_ofs[1], e->pose_ofs[2] };
                for (int b = 0; b < SKIN_BONES; b++)
                    for (int c = 0; c < 3; c++)
                        rot[b][c] = e->pose_rot[b][c];
                model_skin(&t->model, t->skin, rot, ofs);
            }
            chest_shape(&types[e->type], e->ch_weight);
            shapes_draw(t);
            if (t->shapes && bk.body)
                glScalef32(bk.body, bk.body, bk.body);
            for (int b = 0; b < t->model.header->num_bones; b++)
                if (t->model.bones[b].parent < 0)
                    draw_bone(t, e, b);
            glPopMatrix(1);
            if (e->state == G1_IMPLANT && g1_scene(e))
                g1_embryo_draw(t, e);
        }
        if (legs[order[k]].on)
            draw_legs(t, e, &legs[order[k]]);
        if (pieces[order[k]].on)
            draw_piece(t, e, &pieces[order[k]]);
        bursts_draw(e, order[k], 3 + order[k], reserve_vertices, reserve_polygons);
        while (GFX_BUSY)
            ;
        e->cost_v = GFX_VERTEX_RAM_USAGE - v0;
        e->cost_p = GFX_POLYGON_RAM_USAGE - p0;
        e->drawn = 1;
        if (is_ivy(e))
            ivy_vines_draw(order[k], 3 + order[k], reserve_vertices, reserve_polygons);
    }
    draw_mirrored(reserve_vertices, reserve_polygons);
    if (shadow_tex >= 0) // translucent: the DS draws them after the bodies
        for (int k = 0; k < n; k++) {
            const Shadow *s = &shadows[order[k]];
            if (enemies[order[k]].drawn && s->w && s->h && !(enemies[order[k]].script_flags & CHAR_NO_SHADOW))
                draw_shadow(&enemies[order[k]], s);
            const Legs *l = &legs[order[k]]; // 0x8010b764
            static const uint8_t grey[3] = { 0x80, 0x80, 0x80 }, blood[3] = { 0x10, 0xbf, 0xbf };
            if (enemies[order[k]].drawn && l->on && l->step && !(enemies[order[k]].script_flags & CHAR_NO_SHADOW))
                shadow_quad(l->x, l->y, l->z, l->dir, 500, 700, l->step >= LEGS_TWITCH ? blood : grey);
        }
    for (int k = 0; shadow_tex >= 0 && k < MAX_STAINS; k++) {
        static const uint8_t green[3] = { 0xbf, 0x10, 0xbf };
        if (stains[k].on)
            shadow_quad(stains[k].x, stains[k].y, stains[k].z, stains[k].dir, 200, 200, green);
    }
    for (int k = 0; k < n; k++) {
        Enemy *e = &enemies[order[k]];
        if (e->was_visible && e->was_drawn != e->drawn)
            enemy_toggles++;
        e->was_visible = 1;
        e->was_drawn = e->drawn;
    }
}

#ifndef ARM9
// host tests: positions and step per tick
void enemy_debug_print(int tick)
{
    for (int i = 0; i < MAX_ENEMIES; i++) {
        const Enemy *e = &enemies[i];
        if (e->active)
            printf("t%d e%d st %d/%d anim %d/%d key %d pos %d %d y %d surf %d dir %d hp %d bend %d verts %d shadow %dx%d %02x%02x%02x%s",
                   tick, i, e->state, e->sub, e->anim, anim_model(e)->anims[e->anim].count, e->key, (int)e->x, (int)e->z,
                   (int)e->y, e->surface, e->dir, e->hp, flinch_bend(e), types[e->type].vertices, shadows[i].w, shadows[i].h,
                   shadows[i].rgb[0], shadows[i].rgb[1], shadows[i].rgb[2], e->anim_set ? " (room set)" : "");
            if (e->state == GL_SECOND && is_glast(e))
                printf(" mode %d/%d flags %x level %d off %d", e->gl_mode, e->sub, e->gl_flags, e->gl_level, e->gl_off);
            if (e->active && is_last(e))
                printf(" head %d/%d w %d %d %d %d flags %x points %d busy %x box %d", gm.head, gm.hsub, gm.w[0], gm.w[1],
                       gm.w[2], gm.w[3], gm.flags, gm.points, gm.busy, gm.box);
            if (e->active && is_tentacle(e)) {
                const Tentacle *g = &gt[gt_id(e) & 3];
                int32_t tip[3];
                gt_point(e, g, 3, 0x5DC, tip);
                printf(" cmd %x/%d mode %d ext %d touch %d tip %d %d %d", g->cmd, g->sub, g->mode, g->sc[0], g->touch, (int)tip[0],
                       (int)tip[1], (int)tip[2]);
            }
            if (e->roll || e->tilt)
                printf(" roll %d tilt %d", e->roll, e->tilt);
            printf("\n");
            for (int k = 0; k < MAX_VINES && e->active; k++) {
                const IvyVine *v = &ivy_vines[k];
                if (v->body.active && v->owner == i)
                    printf("t%d e%d vine %d part %d side %d r%d mode %d/%d.%d anim %d key %d at %d %d %d yaw %d bend %d hit %d%s\n",
                           tick, i, v->num, v->part, v->mask, v->routine, v->mode, v->step, v->sub, v->body.anim, v->body.key,
                           (int)v->body.x, (int)v->body.y, (int)v->body.z, v->yaw, v->bend, v->body.iv_hit,
                           v->lasher == 1 ? " lasher" : "");
            }
    }
}
#endif
