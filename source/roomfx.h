// re2ds - the room's effect sprites (fires, smoke, sparks) that the scripts
// start with sce_espr_on and stop with sce_espr_kill; room/<rdt>_esp.bin
// from tools/resp2ds.py.
//
// As on the PS1 (FUN_8001b8fc, FUN_8001ccec) every part of a sub effect is an
// instance that runs a small program from the disc: 24-byte records with two
// handlers, scale, speed and acceleration (docs/engine-notes.md, section 5).
#pragma once

#include <stdint.h>

void roomfx_init(void);                  // the common effects, once at the start
void roomfx_load(int stage, int room);   // frees the previous room's
void roomfx_unload(void);                // ... only that
// ins = the 16-byte sce_espr_on instruction
void roomfx_on(const uint8_t *ins);
void roomfx_3d_on(const uint8_t *ins); // sce_espr3d_on
// effect id (the room's, else CORE00.ESP's), sub effect | palette row << 3,
// size: 64 = 1 (the PS1's parameter / 64; 0 also means 1)
void roomfx_spawn(int id, int type, int32_t x, int32_t y, int32_t z, int size, int dir_re2);
// ... that starts with this state (+0x1b)
void roomfx_spawn_state(int state, int id, int type, int32_t x, int32_t y, int32_t z, int size, int dir_re2);
// the same at a place in an owner's frame (kinds: sce_espr_on, 0x80 | part = that part of Leon)
void roomfx_spawn_owned(int id, int type, int kind, int index, const int32_t local[3], int size, int dir_re2);
// ... a flat quad with its own angles in that frame (FUN_8001bc10)
void roomfx_spawn_turned(int id, int type, int kind, int index, const int32_t local[3], int size, int dir_re2,
                         const int16_t turn[3]);
// a grenade (core effect 2 sub 4) out of the hand: weapon 9 explosive, 0x0A flame, 0x0B acid; its speed and
// how it falls in the hand's frame
void roomfx_grenade(int weapon, int kind, int index, const int32_t local[3], int size, int dir_re2,
                    const int16_t speed[3], int falls);
// main.c: whom it meets in flight (burst 0), as it bursts right there (1) or at a wall or the floor (2);
// 3: one of a flame grenade's fires on the floor
int game_grenade_hits(int32_t x, int32_t y, int32_t z, int dir_re2, int weapon, int burst);
void roomfx_on2(const uint8_t *ins, int is_3d);   // sce_espr_on2 / sce_espr3d_on2: byte 1 = its number
void roomfx_kill2(int handle);                    // sce_espr_kill2
// an instance the engine moves itself (the rocket): spawned with a number, placed by it
void roomfx_spawn_handle(int handle, int id, int type, int32_t x, int32_t y, int32_t z, int size, int dir_re2);
void roomfx_set_pos(int handle, int32_t x, int32_t y, int32_t z);
// a sprite thrown from (x, y, z) with a speed per tick, falling until floor_y,
// where it lies a moment; plays the effect's frames from first (casings).
// Its first floor contact calls game_casing_sound(sound).
void roomfx_throw(int id, int first, int row, int32_t x, int32_t y, int32_t z, int32_t vx, int32_t vy, int32_t vz,
                  int32_t floor_y, int scale, int sound);
// main.c: a thrown sprite (casing) hits the floor or a wall there: weapon bank sound
void game_casing_sound(int sound, int32_t x, int32_t y, int32_t z);
// room collision (main.c): a casing turns round at a wall
int game_blocked(int32_t from_x, int32_t from_z, int32_t x, int32_t z, int32_t y);
void roomfx_kill(int id, int type, int kind, int index); // sce_espr_kill: this owner's
// main.c: a point in the frame of an effect's owner (0x80052db4) in the room; 0: not there
int game_effect_place(int kind, int index, const int32_t local[3], int32_t out[3]);
// main.c: the surface of the water there, 0 none (FUN_8004ef44); the highest ground not above the
// point and whether it is inside something solid (FUN_8004c348); is somebody that near (FUN_80032d04)
int32_t game_effect_water(int32_t x, int32_t z);
int32_t game_effect_floor(int32_t x, int32_t y, int32_t z, int *inside);
int game_effect_touches(int32_t x, int32_t y, int32_t z, int radius);
void game_flash_light(void); // a shot, a flame or an explosion lights up who is there (0x80026310)
int game_flame_hits(int32_t x, int32_t y, int32_t z, int dir_re2); // the flamethrower's flame hit somebody
void roomfx_kill_owner(int kind, int index); // sce_espr_task: an owner's effects (kind 6: all)
void roomfx_tick(void);                  // once per game tick
int roomfx_count(void);                  // sprites alive (one quad each)
void roomfx_draw(const int32_t cam_from[3], const int32_t cam_to[3], int screen); // screen: the camera's distance
