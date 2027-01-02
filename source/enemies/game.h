// re2ds - what the enemies ask of the game (main.c): the room and its walls, Leon, sounds, effects,
// the light. An enemy's own file knows nothing else of it.
#pragma once

#include <stdint.h>

#include "assets.h"
#include "script.h"
#include "enemy.h"

// ---- walls, sight and ground
int game_blocked(int32_t from_x, int32_t from_z, int32_t x, int32_t z, int32_t y); // as for the player
int game_enemy_fits(int32_t from_x, int32_t from_z, int32_t x, int32_t z, int32_t y);
int game_push_out(int32_t *x, int32_t *z, int32_t from_x, int32_t from_z, int32_t radius, int32_t y); // out of the boxes; the last touched + 1
const RoomBox *game_room_boxes(int *count); // the collision boxes: the lickers crawl along their sides
int game_wall_at(int32_t x, int32_t y, int32_t z, int32_t r); // a wall (flag 0x8000) within r (up to 400) of a point, at its height? (FUN_8004c348)
int game_sight_blocked(int32_t x0, int32_t y0, int32_t z0, int32_t x1, int32_t y1, int32_t z1); // a box that blocks sight lies between
int32_t game_ground(int32_t x, int32_t z, int32_t y); // the top of the box under a point, or 0

// ---- the camera
int camera_view_area(int32_t x, int32_t z); // is the point in the camera's view area?
int camera_sees(int32_t x, int32_t y, int32_t z, int32_t margin); // is it roughly inside the current view?
int camera_occluded(int32_t x, int32_t y, int32_t z); // seen only through a wall (room boxes, not masks)
int game_cut_shown(void);
void game_cut_change(int cam);

// ---- sounds
void game_enemy_sound(int sound, int32_t x, int32_t z);
void game_voice(int kind, int n);
int game_voice_playing(void);
void game_player_voice(int sound);        // CORE00: 0 / 2 grabbed, 3 dies
void game_player_thud(void);              // his body hits the floor (FUN_8005797c, kind 2)
void game_scene_blast(void);              // the sounds of the explosion
void game_se_on(const uint8_t *ins);

// ---- Leon is hurt
int game_player_hp(void);
void game_player_hp_least(int hp);        // raised to hp if below
int game_player_damage(int damage);       // 0 hurt, 1 down to 0 HP once (breaks free), 2 dies
int game_player_damage_spare(int damage); // a hit that never kills: 1 when it takes him down to 0 HP
void game_player_hurt(int kind);          // hit while not held: 0 light, 1 front, 2 from behind, 3 light from behind
int game_player_hurt_pose(int back, int key, int32_t x, int32_t z, int16_t dir); // held: a hurt move; its keys
void game_player_poison(void);            // poisoned: 1 HP less about every second
void game_player_killed(void);            // killed while not held
void game_player_killer(int slot, int type, int later); // this kill has a scene: who did it, ticks until it counts

// ---- Leon is held, thrown, shown in the enemy's moves for him
void game_player_grabbed(int on);
void game_player_pose(const Model *set, int anim, int key, int32_t x, int32_t z, int16_t dir);
void game_player_died(void);              // death animation over
void game_player_thrown(int dead);        // held until now: gets up from the floor, or dies there
void game_player_down(const Model *set, int first, int kind); // knocked down with the enemy's moves (its third set from first): 0 thrown back, 1 on his face, 2 the same from key 5
void game_player_swatted(const Model *set, int first, int kind, int32_t x, int32_t z, int16_t dir);
void game_player_tossed(const Model *set, int first, int slot); // thrown by the second tyrant in slot
void game_player_flung(const Model *set, const PlayerFling *f, int behind, int16_t face, int turn);
void game_player_struck(const Model *set, int anim, int voice); // one whole move of the enemy's for him
void game_player_head_torn(int slot, int bone, int x, int y, int z); // his head goes on with that part
void game_player_part_tint(int part, const uint8_t *rgb); // blood on one part of his, NULL: none
void game_player_scene(int pose);         // the scene of his end: Leon 0 as usual, 1 aims, 2 is not drawn
void game_scene_rocket(int step, int16_t dir); // ... its rocket: 0 gone, 1 fired, 2 close by
void game_player_unseen(int on);          // not drawn, nor his shadow (a scene shows the place from elsewhere)
void game_slow_motion(int on);            // the game at half its speed (0x800d76ca = 4)

// ---- Leon is moved
void game_player_shove(int32_t dx, int32_t dz); // pushed aside by a big body, walls stop him
void game_player_face(int16_t dir);       // turned to dir (DS units), e.g. thrown by the alligator
void game_set_player_pos(int32_t x, int32_t y, int32_t z);
void game_set_player_dir(int16_t dir_re2);
int game_character_head(int k, int32_t out[3]); // 0 Leon, 1 the partner, 2 + slot an enemy

// ---- the room's objects
void game_object_burst(int n);            // its polygons fly apart (0x80034a34)
void game_object_hang(int n, int slot, int part); // object n on the enemy's part (slot -1: the room), where it is
int game_object_point(int n, const int32_t local[3], int32_t out[3]);
int game_object_member(int n, int member, int *value);
void game_object_member_set(int n, int member, int value);

// ---- blood and effects
void game_blood(int kind, int32_t x, int32_t y, int32_t z, int16_t dir, int speed, int32_t floor_y); // a sprite (effect.h kinds), sprayed toward dir (DS units)
void game_enemy_effect(int id, int sub, int32_t x, int32_t y, int32_t z, int size, int dir_re2); // an effect of the core or the room's ESP (FUN_8001b8fc) at a point
void game_enemy_effect_at(int handle, int id, int sub, int32_t x, int32_t y, int32_t z, int size, int dir_re2);
void game_enemy_effect_move(int handle, int32_t x, int32_t y, int32_t z);
void game_enemy_effect_end(int handle);
int game_effect_place(int kind, int index, const int32_t local[3], int32_t out[3]); // a point of Leon's part (0x80 | part)
int32_t game_effect_water(int32_t x, int32_t z); // the water's surface there, 0 = none
int32_t game_effect_floor(int32_t x, int32_t y, int32_t z, int *inside); // the floor under a place (0x8004c348)
void game_partner_shot(int32_t x, int32_t y, int32_t z); // the partner fires: flash and fire at the muzzle, the shot's sound

// ---- drawing
extern int cull_models;                   // POLY_CULL_* that drops faces turned away
int game_light_character(int32_t x, int32_t y, int32_t z); // the room's lights, POLY_FORMAT_LIGHTn bits
void game_light_dim(int dim);             // ... their colours times dim / 31, once
void game_light_part(const uint8_t *rgb); // one part's own colour (128 = as it is), NULL: back
int game_mirror_begin(int32_t x, int32_t y, int32_t z, int poly_id); // 1 = what follows is drawn in the room's mirror
void game_mirror_end(void);
int game_free_object_textures(void);      // room objects give their texture memory up
void game_texture_wait(int bytes);        // until a texture can be loaded unseen
