// re2ds - what all the enemies' files share: an enemy and its type, the room's enemies, and what a
// kind of enemy has to offer (EnemyKind).
#pragma once

#include <nds.h>
#include <stdint.h>
#include <stdlib.h>

#include "assets.h"
#include "enemy.h"
#include "plc.h"
#include "script.h"

#define MAX_TYPES 4             // models loaded at the same time (texture memory)
#define MAX_PAGES 4
#define MAX_SETS 4

#define ST_DYING 20             // falls dead (death routine 0x80108470), then lies
#define ST_DEAD 21

// Enemy.flags = sce_em_set bytes 4..5 (obj+0x10e): spawn variant | status << 8.
// Room scripts read and write it as member 7.
#define EF_VARIANT 0x003F       // 0/3 lurk, 1/6 chase, 2/4 lying, 5/7 lying as dead, 8 eat
#define EF_HOLD 0x4000          // lying: stay down until the room script clears it
#define EF_OFF 0x8000           // not processed nor drawn until the room script clears it
#define EF_SCRIPTED 0x4000      // starts under the room script's control (lickers: LICK_SCRIPT)

// Animations: set 0 holds the gaits, set 1 everything else (emXX_sets.bin)
#define SET_GAIT 0
#define SET_MAIN 1
#define SET_PLAYER 2            // set 2 is for Leon's skeleton (the PS1 plays it on him)

#define BONE_HEAD 8

#define EYE_ENEMY (-2768)       // part 8 above the feet (line of sight, 0x80046fb0)
#define EYE_PLAYER (-2507)

#define CHEST_LISTS 3           // the torso, the bloody one, the opening
typedef struct {
    int type;                   // 0 = free
    const struct EnemyKind *kind; // what it does (kinds.c)
    Model model;
    uint8_t *tex_data;
    int tex[MAX_PAGES];
    int pages;
    int drawable;               // textures uploaded
    int vertices, polygons;     // what one instance sends to the GPU
    int extra;                  // meshes behind the bones' own: the zombies' arm stump, torn chest
    int turns;                  // Marvin's model (0x4a): they are his parts as a zombie's (turn_mesh)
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

#define POSE_BONES 32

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
    uint8_t burning;            // on fire (obj+0x10e | 0x80, +0x21a | 0x800; FUN_80106068); 2: only the flames (a grenade)
    uint8_t acid;               // an acid round's (obj+0x21a | 0x1800; FUN_80106250)
    uint16_t melted;            // parts that melt or have (part flag 0x10)
    uint8_t melt_ticks, melt_gain; // ... till they drop off (part+0x9e), how much further they run a tick (+0x9c)
    int16_t drip;               // ... how far they run down (part+0x98)
    int32_t drip_floor;         // ... not below this
    uint8_t ro_late;            // a cockroach: ticks to its late splash (obj+0x228)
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
    uint8_t follow_afraid;      // ... Sherry, left behind (obj+0x21c & 0x2000)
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
    uint8_t armed;              // the hand with a gun in it (status 0x800)
    uint8_t zombified;          // Marvin's skin on its way to a zombie's, 0-TURN_TICKS of 128
    uint8_t person_new;         // its init is still to come (0x80058bcc)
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

// One hit of a weapon on an enemy
typedef struct {
    int weapon;
    int box;                    // 0 near, 1 middle, 2 far
    int zone;                   // 0 the legs, 1 the body, 2 above (obj+0x1d2 = 3 * box + zone)
    int damage;                 // ... by weapon and box
    int aim;                    // AIM_*
    int32_t x, z;               // where it came from
    int16_t dir;                // where it goes
} Hit;

// The PS1 keeps two bodies apart as upright cylinders (radius obj+0x9a, FUN_800328d4), up to
// three per enemy, a way ahead of it or at a part: whoever moves is put back out of the other.
// Here for the big ones and Leon (450); the rest use CONTACT_DISTANCE (the zombies' 350 + 450).
typedef struct {
    int8_t part;                // at this part, -1 = its place + ahead
    int16_t ahead, radius, side; // side: to its right
} Body;

// What one kind of enemy does by itself: a new one is a file with an EnemyKind and a line in kinds.c (docs/HANDOFF.md
// 4.3 has the tables by type it needs too). enemy.c, hit.c, draw.c, shadow.c and load.c still ask for some types.
typedef struct EnemyKind {
    void (*reset)(void);        // a new room: what the kind keeps besides its enemies. NULL: nothing
    void (*begin)(const EnemyTarget *p); // once a tick, before the enemies. NULL: nothing
    void (*spawn)(Enemy *e);    // what sce_em_set gives all is there already (enemy_spawn)
    void (*tick)(Enemy *e, int i, const EnemyTarget *p, uint32_t d); // d: the distance to Leon
    void (*struck)(Enemy *e, int i, const Hit *h);
    int (*spared)(const Enemy *e); // alive, but nothing to aim at now. NULL: never
    int (*bodies)(const Enemy *e, const Body **list); // its cylinders, how many. NULL: none, Leon keeps CONTACT_DISTANCE
    int (*step_bodies)(const Enemy *e, const Body **list); // ... for the other enemies alone, where bodies gives none
    int16_t wall;               // its radius for the walls (obj+0x90), 0: the old test alone (game_blocked)
    uint8_t unmoved;            // the others do not push it out of the way
    uint8_t no_body;            // Leon and what he pushes go through it
    uint8_t blood_w, blood_h;   // what its shadow grows by a tick as it turns to blood, 0: POOL_GROWTH
} EnemyKind;

extern EnemyTarget leon_now;   // Leon as of the last tick
extern EnemyType types[MAX_TYPES];
extern Enemy enemies[MAX_ENEMIES];
extern int32_t leon_x, leon_z;   // where he is this tick (tear_arm)
extern const Model *room_sets[MAX_ENEMIES];   // the room's animations per slot (RBJ masks)

void new_state(Enemy *e, int state);
int rnd_mask(int n);

// EASY on the title screen (TITLE.BIN sets 0x800c77b4 bit 0x20, flag 0:0x1a):
// the enemy overlays then take their HP from a second, lower table. Zombies
// are the same in both.
static inline int easy(void) { return flag_get(0, 0x1a); }

// the set e->anim / e->key refer to
static inline const Model *anim_model(const Enemy *e) { return e->anim_set ? e->anim_set : &types[e->type].model; }
static inline const EnemyKind *kind_of(const Enemy *e) { return types[e->type].kind; }
static inline int rnd(void) { return rand() & 0xFF; } // the PS1 generator gives 0..255

// exists and takes part (EF_OFF: parked by the room script)
static inline int present(const Enemy *e) { return e->active && !(e->flags & EF_OFF); }
static inline int16_t ins16(const uint8_t *p) { return (int16_t)(p[0] | p[1] << 8); }
