// Host test: room scripts + the enemies with the real model files.
// Build: cc -Itests/stubs -Isource tests/enemy_host.c source/script.c source/enemy.c source/enemies/*.c source/plc.c -o build/enemy_host -lm
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "assets.h"
#include "enemy.h"
#include "script.h"
void setBrightness(int screen, int level) { (void)screen; (void)level; }
static FILE *host_fopen(const char *path, const char *mode)
{
    const char *p = strstr(path, "nitro:/");
    char real[256];
    snprintf(real, sizeof(real), "nitrofiles/%s", p ? p + 7 : path);
    FILE *f = fopen(real, mode);
    if (!f)
        printf("  asset missing: %s\n", real);
    return f;
}
#define fopen host_fopen
#include "../source/assets.c"
#undef fopen
// walls as in main.c (blocked / penetration), with the room's boxes
static Room host_room;
static int32_t pen_r = 400;
static int32_t pen(const RoomBox *b, int32_t x, int32_t z)
{
    const int32_t r = pen_r;
    if (b->shape >= 6 && b->shape <= 8) { // a circle, a bar with round ends
        float h = (b->shape == 7 ? b->d : b->w) * 0.5f, ax = b->x + h, az = b->z + h, bx = b->x + b->w - h, bz = b->z + b->d - h;
        float cx = x < ax ? ax : x > bx ? bx : x, cz = z < az ? az : z > bz ? bz : z;
        if (b->shape == 6) cx = ax, cz = az;
        float d = h + r - sqrtf((x - cx) * (x - cx) + (z - cz) * (z - cz));
        return d > 0 ? (int32_t)d + 1 : 0;
    }
    int32_t ix = x - (b->x - r), ox = b->x + b->w + r - x, iz = z - (b->z - r), oz = b->z + b->d + r - z;
    if (ix <= 0 || ox <= 0 || iz <= 0 || oz <= 0) return 0;
    int32_t d = ix < ox ? ix : ox;
    if (iz < d) d = iz;
    if (oz < d) d = oz;
    return d;
}
int game_wall_at(int32_t x, int32_t y, int32_t z, int32_t r)
{
    for (int i = 0; host_room.data && i < host_room.header->num_boxes; i++) {
        const RoomBox *b = &host_room.boxes[i];
        if (!(b->flag & 0x8000) || !b->floors || b->shape >= 10) continue;
        int32_t foot = -1800 * __builtin_ctz(b->floors), top = -1800 * (b->type >> 6 & 31) - 100 * (b->type >> 11);
        if (y <= foot && y > top && pen(b, x, z) > 400 - r) return 1;
    }
    return 0;
}
int game_blocked(int32_t fx, int32_t fz, int32_t x, int32_t z, int32_t y)
{
    if (!host_room.data || !getenv("WALLS")) return 0;
    for (int i = 0; i < host_room.header->num_boxes; i++) {
        const RoomBox *b = &host_room.boxes[i];
        if (!(b->floors >> (y < 0 ? -y / 1800 : 0) & 1) || b->shape == 11 || b->shape == 12 || !(b->flag & 0x0400)) continue;
        int32_t d = pen(b, x, z);
        if (d > 0 && d > pen(b, fx, fz)) return 1;
    }
    return 0;
}
int game_push_out(int32_t *x, int32_t *z, int32_t from_x, int32_t from_z, int32_t radius, int32_t y) // main.c's
{
    int touched = 0;
    if (!host_room.data || !getenv("WALLS")) return 0;
    pen_r = radius;
    for (int i = 0; i < host_room.header->num_boxes; i++) {
        const RoomBox *b = &host_room.boxes[i];
        if (!(b->floors >> (y < 0 ? -y / 1800 : 0) & 1) || b->shape == 11 || b->shape == 12 || !(b->flag & 0x0400)) continue;
        int32_t d = pen(b, *x, *z);
        if (d <= 0 || pen(b, from_x, from_z) >= radius) continue;
        touched = i + 1;
        if (b->shape >= 1 && b->shape <= 8) {
            float gx = pen(b, *x - 16, *z) - pen(b, *x + 16, *z), gz = pen(b, *x, *z - 16) - pen(b, *x, *z + 16), len = sqrtf(gx * gx + gz * gz);
            if (len > 0) *x += (int32_t)(gx * d / len), *z += (int32_t)(gz * d / len);
        } else if (*x - (b->x - radius) == d) *x -= d;
        else if (b->x + b->w + radius - *x == d) *x += d;
        else if (*z - (b->z - radius) == d) *z -= d;
        else *z += d;
    }
    pen_r = 400;
    return touched;
}
int game_enemy_fits(int32_t from_x, int32_t from_z, int32_t x, int32_t z, int32_t y) // main.c's, no objects
{
    int fits = 1;
    (void)from_x; (void)from_z;
    pen_r = 100;
    for (int i = 0; host_room.data && getenv("WALLS") && i < host_room.header->num_boxes; i++) {
        const RoomBox *b = &host_room.boxes[i];
        if ((b->floors >> (y < 0 ? -y / 1800 : 0) & 1) && b->shape != 11 && b->shape != 12 && (b->flag & 0x0400) && pen(b, x, z) > 0) fits = 0;
    }
    pen_r = 400;
    return fits;
}
const RoomBox *game_room_boxes(int *n) { *n = host_room.data ? host_room.header->num_boxes : 0; return host_room.boxes; }
int camera_sees(int32_t x, int32_t y, int32_t z, int32_t m) { (void)x; (void)y; (void)z; (void)m; return 1; }
int camera_occluded(int32_t x, int32_t y, int32_t z) { (void)x; (void)y; (void)z; return 0; }
int camera_view_area(int32_t x, int32_t z) { (void)x; (void)z; return 1; }
int cull_models = 0; // POLY_CULL_NONE in the stubs
void game_aot_on(int n) { (void)n; }
int game_busy(void) { return 0; }
void game_show_message(const char *t) { (void)t; }
int game_message_open(void) { return 0; }
void game_background_scroll(int n) { (void)n; }
static int cut_shown = 1;
void game_cut_change(int c) { cut_shown = c; if (getenv("TRACE_CUTS")) printf("  cut %d\n", c); }
void game_set_player_pos(int32_t x, int32_t y, int32_t z) { (void)x; (void)y; (void)z; }
void game_set_player_dir(int16_t d) { (void)d; }
void game_set_box_flag(int b, int f) { if (host_room.data && b >= 0 && b < host_room.header->num_boxes) ((RoomBox *)host_room.boxes)[b].flag = f; printf("  box %d flag %04x\n", b, f & 0xFFFF); }
void game_bgm_control(int i, int o, int t, int l, int r) { (void)t; (void)l; (void)r; printf("  bgm control %d op %d\n", i, o); }
void game_bgmtbl_set(int s, int r, int m, int u) { (void)s; (void)r; (void)m; (void)u; }
void game_object_super(int n, int p, int pt, const int16_t pos[3], const int16_t dir[3]) { (void)n; (void)p; (void)pt; (void)pos; (void)dir; }
void game_object_super_reset(int n, const int16_t dir[3]) { (void)n; (void)dir; }
void game_draw_attached(int who, int bone) { (void)who; (void)bone; }
void game_shake(int x, int y) { (void)x; (void)y; }
void game_lines_begin(void) { }
void game_line(int row, int x) { (void)row; (void)x; }
void game_lines_end(void) { }
int game_player_poisoned(void) { return 0; }
int game_player_type(void) { return getenv("PLAYED") ? atoi(getenv("PLAYED")) : 0; } // 14 Ada
void game_player_cure(void) {}
void game_player_poison(void) {}
void game_espr_on2(const uint8_t *ins, int d) { (void)ins; (void)d; }
void game_espr_kill2(int h) { (void)h; }
void game_enemy_part_set(int s, int p, int f, int v) { enemy_part_set(s, p, f, v); }
int game_free_object_textures(void) { return 0; }
void game_texture_wait(int bytes) { (void)bytes; }
void game_neck_set(int w, int i, const uint8_t *ins) { if (w == 2) enemy_neck_set(0xFF, ins); else if (w == 3) enemy_neck_set(i, ins); }
static int32_t head_px, head_py, head_pz; // about where Leon's head is
int game_character_head(int k, int32_t out[3]) { if (k >= 1) return enemy_head_point(k == 1 ? 0xFF : k - 2, out); out[0] = head_px; out[1] = head_py - 2200; out[2] = head_pz; return 1; }
int game_light_character(int32_t x, int32_t y, int32_t z) { (void)x; (void)y; (void)z; return 0; }
void game_light_dim(int dim) { (void)dim; }
void game_light_part(const uint8_t *rgb) { (void)rgb; }
int game_mirror_begin(int32_t x, int32_t y, int32_t z, int id) { (void)x; (void)y; (void)z; (void)id; return 0; }
void game_mirror_end(void) {}
uint8_t *game_light_record(int cam) { (void)cam; return NULL; }
void game_super_on(int work, int index, const uint8_t *ins) { (void)work; (void)index; (void)ins; }
void game_voice_volume(int v) { (void)v; }
void game_enemy_part_fx(int s, const uint8_t *i, int d) { if (d) enemy_part_down(s, i); else enemy_part_bomb(s, i); }
void game_music_scale(int p) { (void)p; }
void game_espr_task(int k, int i) { (void)k; (void)i; }
void game_mirror_set(const uint8_t *ins) { (void)ins; }
void game_partner_hp(int hp) { (void)hp; }
void game_map_hint(int n) { (void)n; }
void game_enemy_effect(int id, int sub, int32_t x, int32_t y, int32_t z, int size, int dir_re2) { (void)id; (void)sub; (void)x; (void)y; (void)z; (void)size; (void)dir_re2; if (getenv("TRACE")) printf("  effect %#x\n", id); }
void game_enemy_effect_at(int handle, int id, int sub, int32_t x, int32_t y, int32_t z, int size, int dir_re2) { (void)handle; (void)size; (void)dir_re2; if (getenv("TRACE")) printf("  effect %#x sub %#x flies from %d %d %d\n", id, sub, (int)x, (int)y, (int)z); }
void game_enemy_effect_move(int handle, int32_t x, int32_t y, int32_t z) { (void)handle; if (getenv("ACID")) printf("  acid %d at %d %d %d\n", handle, (int)x, (int)y, (int)z); }
void game_enemy_effect_end(int handle) { (void)handle; if (getenv("TRACE")) printf("  effect %d ends\n", handle); }
int game_keys(int pressed) { (void)pressed; return 0; }
void game_fade_set(int n, int k, int s) { (void)n; (void)k; (void)s; }
void game_fade_adjust(int n, int l) { (void)n; (void)l; }
void game_player_heal(int i, int a) { (void)i; (void)a; }
void game_item_get(int item, int count) { printf("  item get %02x x%d\n", item, count); }
void game_movie(int n) { (void)n; }
void game_se_on(const uint8_t *ins) { if (getenv("TRACE_SOUNDS")) printf("  sound bank %d %#x\n", ins[1], ins[2]); }
void game_spawn_enemy(int s, int t, int v, int voice, int x, int y, int z, int d)
{
    printf("  spawn slot %d type %02x flags %04x voice %d at %d %d %d dir %d\n", s, t, v, voice, x, y, z, d);
    enemy_spawn(s, t, v, voice, x, y, z, d);
}
void game_enemy_motion(int s, int m, int c) { enemy_set_motion(s, m, c); }
void game_enemy_skin(int s, int m) { enemy_set_skin(s, m); }
void game_cut_be_set(int c, int n, int on) { (void)c; (void)n; (void)on; }
void game_enemy_shadow(int s, int r, int g, int b, int w, int h, int ox, int oz) { enemy_set_shadow(s, r, g, b, w, h, ox, oz); }
// Leon for the grab test: stands still at PX, 0
static int host_hp = 200, host_held, host_dead;
static int host_swatted;
static int host_hurt; // HURT=ticks: after a hit Leon cannot be hit or held for so long
static int32_t host_px, host_pz;
int game_effect_place(int kind, int index, const int32_t l[3], int32_t out[3]) { (void)kind; (void)index; out[0] = host_px + l[0]; out[1] = l[1] - 1100; out[2] = host_pz + l[2]; return 1; } // no pose here
void game_enemy_sound(int sound, int32_t x, int32_t z) { (void)x; (void)z; if (getenv("TRACE")) printf("  enemy sound %d\n", sound); }
void game_player_thud(void) { printf("  thud\n"); }
void game_player_voice(int sound) { if (getenv("TRACE")) printf("  voice %d\n", sound); }
// SPARE: main.c's rules - the first drop below 0 by at most 14 leaves him 0 HP, and he is dead once posed without any
static int host_spared;
int game_player_damage(int dmg)
{
    if (dmg < 41)
        dmg += dmg >> 1;
    host_hp -= dmg;
    printf("  bite: hp %d\n", host_hp);
    if (getenv("SPARE") && host_hp < 0 && host_hp >= -14 && !host_spared) {
        host_spared = 1;
        host_hp = 0;
        return 1;
    }
    return host_hp < 0 ? 2 : 0;
}
int game_player_damage_spare(int dmg) { if (dmg < 41) dmg += dmg >> 1; int low = host_hp < dmg; host_hp = low ? 0 : host_hp - dmg; printf("  spared: hp %d\n", host_hp); return low; }
void game_player_thrown(int dead) { host_held = 0; host_dead |= dead; printf("  thrown, %s\n", dead ? "dead" : "gets up"); }
void game_player_grabbed(int on) { host_held = on; printf("  grabbed %d\n", on); }
void game_player_pose(const Model *m, int a, int k, int32_t x, int32_t z, int16_t d) { (void)m; (void)d; host_px = x; host_pz = z; if (getenv("SPARE") && host_hp < 0) host_dead = 1; if (getenv("TRACE")) printf("  leon anim %d key %d at %d %d\n", a, k, (int)x, (int)z); }
void game_player_died(void) { host_dead = 1; printf("  died\n"); }
void game_player_hurt(int kind) { printf("  hurt %d\n", kind); if (getenv("HURT")) host_hurt = atoi(getenv("HURT")); }
void game_player_down(const Model *set, int first, int kind) { (void)set; (void)first; printf("  knocked down %d\n", kind); if (getenv("HURT")) host_hurt = atoi(getenv("HURT")); }
void game_player_tossed(const Model *set, int first, int slot) { (void)set; (void)first; printf("  tossed by %d\n", slot); if (getenv("HURT")) host_hurt = atoi(getenv("HURT")); }
void game_player_killer(int slot, int type, int later) { printf("  killer: slot %d type %x, %d later\n", slot, type, later); }
void game_player_flung(const Model *set, const PlayerFling *f, int behind, int16_t face, int turn) { (void)set; (void)face; (void)turn; printf("  flung %s: moves %d %d\n", behind ? "on his face" : "back", f->slide, f->land); if (getenv("HURT")) host_hurt = atoi(getenv("HURT")); }
void game_player_struck(const Model *set, int anim, int voice) { (void)set; printf("  struck: move %d voice %d\n", anim, voice); if (getenv("HURT")) host_hurt = atoi(getenv("HURT")); }
void game_player_head_torn(int slot, int bone, int x, int y, int z) { (void)x; (void)y; (void)z; printf("  head torn by slot %d part %d\n", slot, bone); }
void game_player_part_tint(int part, const uint8_t *rgb) { printf("  leon part %d tint %02x%02x%02x\n", part, rgb[0], rgb[1], rgb[2]); }
void game_player_scene(int pose) { printf("  scene pose %d\n", pose); }
void game_scene_rocket(int step, int16_t dir) { printf("  scene rocket %d dir %d\n", step, dir); }
void game_scene_blast(void) { printf("  scene blast\n"); }
void game_slow_motion(int on) { if (getenv("TRACE")) printf("  slow motion %d\n", on); }
void game_player_unseen(int on) { if (getenv("TRACE")) printf("  Leon %s\n", on ? "not drawn" : "drawn"); }
int game_object_point(int n, const int32_t l[3], int32_t o[3]) { (void)n; (void)l; (void)o; return 0; }
int32_t game_ground(int32_t x, int32_t z, int32_t y) // EDGE=x: a box a floor high ends there
{
    (void)z;
    return getenv("EDGE") && x < atoi(getenv("EDGE")) && y <= -1800 ? -1800 : 0;
}
void game_object_burst(int n) { if (getenv("TRACE")) printf("  object %d bursts\n", n); }
void game_object_hang(int n, int slot, int part) { if (getenv("TRACE")) printf("  object %d on slot %d part %d\n", n, slot, part); }
int game_cut_shown(void) { return getenv("CUT") ? atoi(getenv("CUT")) : cut_shown; } // CUT: as if that camera were shown
void game_player_swatted(const Model *set, int first, int kind, int32_t x, int32_t z, int16_t dir) { (void)set; (void)first; (void)x; (void)z; (void)dir; host_swatted = kind < 2; printf("  swatted %d\n", kind); if (getenv("HURT")) host_hurt = atoi(getenv("HURT")); }
void game_player_shove(int32_t dx, int32_t dz) { if (getenv("SHOVE")) { if (!game_blocked(host_px, host_pz, host_px + dx, host_pz, 0)) host_px += dx; if (!game_blocked(host_px, host_pz, host_px, host_pz + dz, 0)) host_pz += dz; } if (getenv("TRACE")) printf("  shoved %d %d\n", (int)dx, (int)dz); }
int game_player_hurt_pose(int back, int key, int32_t x, int32_t z, int16_t dir) { (void)dir; host_px = x; host_pz = z; if (host_hp < 0) host_dead = host_held = 1; if (getenv("TRACE")) printf("  leon hurt %d key %d at %d %d\n", back, key, (int)x, (int)z); return back ? 25 : 30; }
int game_player_hp(void) { return getenv("LIVEHP") ? host_hp : getenv("PHP") ? atoi(getenv("PHP")) : 200; }
void game_player_hp_least(int hp) { if (host_hp < hp) host_hp = hp; }
void game_player_face(int16_t dir) { if (getenv("TRACE")) printf("  leon faces %d\n", dir); }
void game_player_killed(void) // main.c does not listen while something holds him
{
    if (host_held) {
        printf("  killed: ignored, he is held\n");
        return;
    }
    host_dead = 1;
    printf("  killed\n");
}
void game_blood(int k, int32_t x, int32_t y, int32_t z, int16_t d, int sp, int32_t f) { (void)x; (void)z; (void)d; (void)sp; (void)f; if (getenv("TRACE")) printf("  blood %d at y %d\n", k, (int)y); }
void game_partner_shot(int32_t x, int32_t y, int32_t z) { if (getenv("TRACE")) printf("  partner shot at %d %d %d\n", (int)x, (int)y, (int)z); }
int game_enemy_member(int s, int m, int *v) { return enemy_member_get(s, m, v); }
static int leon_zone;
int game_player_member(int m, int *v) { *v = leon_zone; return m == 9; }
void game_player_member_set(int m, int v) { (void)m; (void)v; }
void game_voice(int k, int n) { (void)k; (void)n; }
int game_voice_playing(void) { return 0; }
// room objects: position and facing for the scripts (member 0x0B-0x0D, 0x0F)
static int16_t host_obj[32][4];
void game_object_set(const uint8_t *ins)
{
    if (ins[1] >= 32)
        return;
    for (int k = 0; k < 3; k++)
        host_obj[ins[1]][k] = (int16_t)(ins[14 + 2 * k] | ins[15 + 2 * k] << 8);
    host_obj[ins[1]][3] = (int16_t)(ins[22] | ins[23] << 8);
}
void game_object_hide(int model) { (void)model; }
void game_espr_on(const uint8_t *ins) { (void)ins; }
void game_espr3d_on(const uint8_t *ins) { (void)ins; }
void game_espr_kill(int id, int type, int kind, int index) { (void)id; (void)type; (void)kind; (void)index; }
void game_floor_sound_set(int n, int on) { (void)n; (void)on; }
int game_object_member(int n, int m, int *v)
{
    if (n >= 32 || !((m >= 0x0B && m <= 0x0D) || m == 0x0F))
        return 0;
    *v = host_obj[n][m == 0x0F ? 3 : m - 0x0B];
    return 1;
}
void game_object_member_set(int n, int m, int v)
{
    if (n < 32 && ((m >= 0x0B && m <= 0x0D) || m == 0x0F))
        host_obj[n][m == 0x0F ? 3 : m - 0x0B] = (int16_t)v;
}
int game_plc(int w, int i, const uint8_t *ins) { return w == 3 ? enemy_plc(i, ins) : 1; }
void game_enemy_member_set(int s, int m, int v) { printf("  member_set enemy %d member %d = %04x\n", s, m, v & 0xFFFF); enemy_member_set(s, m, v); }
int game_sight_blocked(int32_t a, int32_t b, int32_t c, int32_t d, int32_t e, int32_t f) { (void)a; (void)b; (void)c; (void)d; (void)e; (void)f; return 0; }
static int in_quad(int32_t x, int32_t z, const int16_t *qx, const int16_t *qz)
{
    int pos = 0, neg = 0;
    for (int k = 0; k < 4; k++) {
        int64_t c = (int64_t)(qx[(k + 1) & 3] - qx[k]) * (z - qz[k]) - (int64_t)(qz[(k + 1) & 3] - qz[k]) * (x - qx[k]);
        pos |= c > 0;
        neg |= c < 0;
    }
    return !(pos && neg);
}
int32_t game_effect_floor(int32_t x, int32_t y, int32_t z, int *inside) { (void)x; (void)z; *inside = y > 0; return 0; }
int32_t game_effect_water(int32_t x, int32_t z) // main.c's; WATER=y: everywhere
{
    if (getenv("WATER"))
        return atoi(getenv("WATER"));
    for (int i = 0; i < NUM_AOTS; i++)
        if (aots[i].active && aots[i].type == SCE_WATER && in_quad(x, z, aots[i].x, aots[i].z))
            return (int16_t)(aots[i].data[0] | aots[i].data[1] << 8);
    return 0;
}
static int leon_zone;
// main.c enemies_aots / check_aots: member 9, the last area an enemy (SAT 2) or Leon (SAT 1) is in
static void zones(int32_t px, int32_t pz)
{
    for (int i = 0; i < NUM_AOTS; i++) {
        const Aot *a = &aots[i];
        int x, y, z, on, old;
        if (!a->active || !a->type || !(a->sat & 0x40) || (a->sat & AOT_SAT_MANUAL))
            continue;
        if ((a->sat & 1) && in_quad(px, pz, a->x, a->z))
            leon_zone = i;
        for (int n = 0; n < 32 && (a->sat & 2); n++)
            if (enemy_member_get(n, 0, &on) && on && enemy_member_get(n, 0x0B, &x) && enemy_member_get(n, 0x0C, &y) &&
                enemy_member_get(n, 0x0D, &z) && enemy_member_get(n, 9, &old) &&
                (a->floor == 255 || a->floor == (y > 0 ? 0 : (-y + 900) / 1800)) && in_quad(x, z, a->x, a->z)) {
                if (old != i && getenv("TRACE")) printf("  zone enemy %d: %d\n", n, i);
                enemy_member_set(n, 9, i);
            }
    }
}
// INWALL: how long and how deep each enemy's middle is in a box, and how near two came
static void in_wall(int t)
{
    static int ticks[MAX_ENEMIES], deep[MAX_ENEMIES], first[MAX_ENEMIES], seen[MAX_ENEMIES], near = 1 << 30, way[MAX_ENEMIES], ox[MAX_ENEMIES], oz[MAX_ENEMIES];
    if (t < 0) {
        for (int i = 0; i < MAX_ENEMIES; i++)
            if (seen[i])
                printf("inwall e%d ticks %d of %d deepest %d first t%d way %d\n", i, ticks[i], seen[i], deep[i], first[i], way[i]);
        printf("inwall nearest %d\n", near == 1 << 30 ? -1 : near);
        return;
    }
    int x[MAX_ENEMIES], z[MAX_ENEMIES], on[MAX_ENEMIES];
    for (int i = 0; i < MAX_ENEMIES; i++) {
        on[i] = enemy_member_get(i, 0x0B, &x[i]) && enemy_member_get(i, 0x0D, &z[i]);
        if (!on[i])
            continue;
        int y = 0, d = 0;
        enemy_member_get(i, 0x0C, &y);
        if (seen[i])
            way[i] += abs(x[i] - ox[i]) + abs(z[i] - oz[i]);
        ox[i] = x[i], oz[i] = z[i];
        seen[i]++;
        pen_r = 1;
        for (int k = 0; host_room.data && k < host_room.header->num_boxes; k++) {
            const RoomBox *b = &host_room.boxes[k];
            if (!(b->floors >> (y < 0 ? -y / 1800 : 0) & 1) || b->shape == 11 || b->shape == 12 || !(b->flag & 0x0400)) continue;
            int q = pen(b, x[i], z[i]);
            d = q > d ? q : d;
        }
        pen_r = 400;
        if (d > 1) {
            if (!ticks[i]++) first[i] = t;
            deep[i] = d > deep[i] ? d : deep[i];
        }
        for (int j = 0; j < i; j++)
            if (on[j]) {
                int n = (int)sqrtf((float)(x[i] - x[j]) * (x[i] - x[j]) + (float)(z[i] - z[j]) * (z[i] - z[j]));
                near = n < near ? n : near;
            }
    }
}

int main(int argc, char **argv)
{
    Room room;
    if (!room_load(&room, argc > 1 ? argv[1] : "nitro:/room/room1000.bin")) { printf("room load failed\n"); return 1; }
    static Model room_sets[4]; // the room's animations per enemy slot (main.c: rbj_enemy)
    for (int i = 0; i < 4 && argc > 1 && strlen(argv[1]) < 200; i++) {
        char path[256];
        snprintf(path, sizeof(path), "%.*s_rbj_e%d.bin", (int)strlen(argv[1]) - 4, argv[1], i);
        if (model_load(&room_sets[i], path))
            enemy_set_room_set(i, &room_sets[i]);
    }
    host_room = room;
    const char *room_name = argc > 1 ? strstr(argv[1], "/room/room") : NULL; // as main.c's enter_room
    if (room_name && strlen(room_name) > 13) {
        char id[3] = { room_name[11], room_name[12], 0 };
        script_stage = room_name[10] - '1';
        script_room = (int)strtol(id, NULL, 16);
    }
    enemy_room_reset();
    if (getenv("PARTNER_HP")) // the partner's kept health (0 at a new game, 200 from room 410)
        enemy_partner_hp_set(atoi(getenv("PARTNER_HP")), 0);
    if (getenv("ZONES")) // e.g. room/room1020_blk.bin
        enemy_set_zones(asset_load(getenv("ZONES"), NULL));
    if (getenv("PREFLAGS")) { // as FLAGS, but before the room's script starts (room 704: 4:0x89)
        char buf[256];
        snprintf(buf, sizeof(buf), "%s", getenv("PREFLAGS"));
        for (char *q = strtok(buf, ","); q; q = strtok(NULL, ",")) {
            char *bit = strchr(q, ':');
            if (bit)
                flag_set((int)strtol(q, NULL, 0), (int)strtol(bit + 1, NULL, 0), 1);
        }
    }
    script_room_enter(&room);
    if (getenv("ENTRY")) { // the enemies as the first picture shows them (tick -1), before any tick
        enemy_room_start();
        enemy_debug_print(-1);
    }
    if (getenv("FLAGS")) { // array:bit,... e.g. 1:3 (the partner follows)
        char buf[256], *save = NULL;
        snprintf(buf, sizeof(buf), "%s", getenv("FLAGS"));
        for (char *it = strtok_r(buf, ",", &save); it; it = strtok_r(NULL, ",", &save)) {
            int array, bit;
            if (sscanf(it, "%i:%i", &array, &bit) == 2)
                flag_set(array, bit, 1);
        }
    }
    if (getenv("SPAWN")) { // slot:type:flags:x:y:z:dir,... (dir in RE2 units), e.g. 0:0x22:0x0101:-27000:-3000:-12400:1024
        char buf[256], *save = NULL;
        snprintf(buf, sizeof(buf), "%s", getenv("SPAWN"));
        for (char *it = strtok_r(buf, ",", &save); it; it = strtok_r(NULL, ",", &save)) {
            int slot, type, flags, x, y, z, dir;
            if (sscanf(it, "%i:%i:%i:%i:%i:%i:%i", &slot, &type, &flags, &x, &y, &z, &dir) == 7)
                enemy_spawn(slot, type, flags, 0, x, y, z, (int16_t)dir);
        }
    }
    if (getenv("PLACE")) { // PLACE=k: Leon at the k-th free spot 2500-9000 from the first enemy (WALLS=1)
        unsigned seed = 12345u + 7919u * (unsigned)atoi(getenv("PLACE"));
        int ex = 0, ez = 0, found = 0;
        for (int i = 0; i < MAX_ENEMIES && !found; i++)
            found = enemy_member_get(i, 0x0B, &ex) && enemy_member_get(i, 0x0D, &ez);
        for (int n = 0; found && n < 4000; n++) {
            seed = seed * 1103515245u + 12345u;
            int px = ex + (int)(seed >> 8 & 0x3fff) - 0x2000;
            seed = seed * 1103515245u + 12345u;
            int pz = ez + (int)(seed >> 8 & 0x3fff) - 0x2000;
            int64_t d = (int64_t)(px - ex) * (px - ex) + (int64_t)(pz - ez) * (pz - ez);
            int hit = 0;
            for (int k = 0; k < host_room.header->num_boxes; k++)
                hit |= (host_room.boxes[k].flag & 0x0400) && host_room.boxes[k].shape < 11 && pen(&host_room.boxes[k], px, pz) > 0;
            if (hit || d < 2500 * 2500 || d > 9000 * 9000)
                continue;
            char v[16];
            snprintf(v, sizeof(v), "%d", px);
            setenv("PX", v, 1);
            snprintf(v, sizeof(v), "%d", pz);
            setenv("PZ", v, 1);
            break;
        }
    }
    int ticks = getenv("TICKS") ? atoi(getenv("TICKS")) : 100;
    if (getenv("HOSTHP")) // Leon's real HP (PHP is only what the enemies see)
        host_hp = atoi(getenv("HOSTHP"));
    int noise_at = getenv("NOISE_AT") ? atoi(getenv("NOISE_AT")) : 0; // NOISE only from this tick on
    // PMOVE=from:to:vx:vz - Leon walks vx / vz a tick in those ticks (facing that way)
    int move_from = 0, move_to = 0, move_vx = 0, move_vz = 0, moved_x = 0, moved_z = 0;
    if (getenv("PMOVE"))
        sscanf(getenv("PMOVE"), "%i:%i:%i:%i", &move_from, &move_to, &move_vx, &move_vz);
    for (int t = 0; t < ticks; t++) {
        if (t >= move_from && t < move_to) {
            moved_x += move_vx;
            moved_z += move_vz;
            host_px += move_vx;
            host_pz += move_vz;
        }
        if (t == 0) {
            host_px = getenv("PX") ? atoi(getenv("PX")) : 5899;
            host_pz = getenv("PZ") ? atoi(getenv("PZ")) : 0;
        }
        int own = host_held || getenv("SHOVE"); // SHOVE: he stays where a body pushed him
        int before = enemy_spawn_calls;
        if (getenv("MEMBERS")) { // tick:slot:member:value,... e.g. 5:0:0x17:1
            char buf[256], *save = NULL;
            snprintf(buf, sizeof(buf), "%s", getenv("MEMBERS"));
            for (char *it = strtok_r(buf, ",", &save); it; it = strtok_r(NULL, ",", &save)) {
                int at, slot, member, value;
                if (sscanf(it, "%i:%i:%i:%i", &at, &slot, &member, &value) == 4 && at == t)
                    enemy_member_set(slot, member, value);
            }
        }
        if (getenv("CAM") && t == 1) // the current camera (variable 0x1A)
            script_set_var(0x1A, atoi(getenv("CAM")));
        if (getenv("EVENT") && t == 5) // e.g. EVENT=3: the room's event function 3
            script_start_event((int)strtol(getenv("EVENT"), NULL, 0));
        if (getenv("USE")) { // tick:item[:aot] - the item USEd (variable 2), at that AOT (variable 0)
            int at = -1, item = 0, aot = -1;
            if (sscanf(getenv("USE"), "%i:%i:%i", &at, &item, &aot) >= 2 && at == t) {
                script_set_var(VAR_ITEM_USED, item);
                if (aot >= 0)
                    script_set_var(VAR_AOT_FRONT, aot);
                printf("t%d used item %#x\n", t, item);
            }
        }
        script_tick();
        EnemyTarget p = { .x = own ? host_px : (getenv("PX") ? atoi(getenv("PX")) : 5899) + moved_x,
                          .z = own ? host_pz : (getenv("PZ") ? atoi(getenv("PZ")) : 0) + moved_z,
                          .dir = move_vx || move_vz ? (int16_t)((int)(atan2f((float)-move_vz, (float)move_vx) * 32768.0f / 6.2831853f) & 32767)
                                                    : (int16_t)(getenv("PDIR") ? atoi(getenv("PDIR")) : 0), .y = getenv("PY") ? atoi(getenv("PY")) : 0, .hp = getenv("LIVEHP") ? host_hp : getenv("PHP") ? atoi(getenv("PHP")) : 200, .noise = getenv("NOISE") && t >= noise_at ? atoi(getenv("NOISE")) : 0, .held = host_held, .hurt = host_hurt > 0, .swatted = host_hurt > 0 && host_swatted, .aiming = getenv("AIMING") != NULL, .can_grab = !host_held && !host_dead && !host_hurt,
                          .pressed = getenv("MASH") && (t & 1), .dead = host_dead };
        if (!host_held) { // where a grab finds him
            host_px = p.x;
            host_pz = p.z;
        }
        if (host_hurt)
            host_hurt--;
        if (getenv("ROCKET") && t == atoi(getenv("ROCKET"))) { // Leon fires the rocket launcher at the second tyrant
            int x = 0, z = 0;
            enemy_member_get(0, 0x0B, &x);
            enemy_member_get(0, 0x0D, &z);
            printf("t%d rocket: %d\n", t, enemy_rocket_fired(p.x, p.z, (int16_t)((int)(atan2f((float)-(z - p.z), (float)(x - p.x)) * 32768.0f / 6.2831853f) & 32767)));
        }
        head_px = p.x, head_py = p.y, head_pz = p.z;
        enemy_tick(&p);
        zones(p.x, p.z);
        // Leon shoots the nearest zombie; MULTI: the shotgun's later checks 2 and 4 ticks on
        if (getenv("SHOOT") && (!getenv("SHOOT_UNTIL") || t < atoi(getenv("SHOOT_UNTIL"))) && // SHOOT_UNTIL: last tick
            (t % 15 == 0 || (getenv("MULTI") && (t % 15 == 2 || t % 15 == 4))) && !host_held) {
            int32_t tx, tz;
            int target = enemy_aim_target(p.x, 0, p.z, 0, &tx, &tz);
            if (target >= 0) {
                int16_t dir = (int16_t)((int)(atan2f((float)-(tz - p.z), (float)(tx - p.x)) * 32768.0f / 6.2831853f) & 32767);
                // WEAPON: 2 the VP70, 7 / 8 the shotguns; AIM: 0 straight, 1 up, 2 down (default)
                int weapon = getenv("WEAPON") ? atoi(getenv("WEAPON")) : 2;
                static const uint16_t vp70[3] = { 16, 15, 14 }, shotgun[3] = { 200, 60, 40 }, custom[3] = { 300, 80, 60 };
                const uint16_t *dmg = weapon == 7 ? shotgun : weapon == 8 ? custom : vp70;
                static uint16_t fixed[3];
                if (getenv("DMG")) { // only for a weapon without a row in hit_tables.h
                    fixed[0] = fixed[1] = fixed[2] = (uint16_t)atoi(getenv("DMG"));
                    dmg = fixed;
                }
                int aim = getenv("AIM") ? atoi(getenv("AIM")) : AIM_DOWN, hit;
                if (weapon == 1 || (weapon >= 9 && weapon <= 11) || weapon == 16 || weapon == 17) { // these hit by a box of their own (main.c)
                    static const int16_t boxes[3][3] = { { -200, 1000, 500 }, { -1400, 1600, 800 }, { -800, 1600, 800 } };
                    // the hand 700 ahead of him, a flame, a round of the launcher or the rocket at the enemy
                    const int32_t at[3] = { weapon == 1 ? p.x + (int32_t)(700 * cosf(dir * 6.2831853f / 32768.0f)) : tx, aim == AIM_DOWN ? -300 : -1200,
                                            weapon == 1 ? p.z - (int32_t)(700 * sinf(dir * 6.2831853f / 32768.0f)) : tz };
                    hit = enemy_hit_box(at, dir, boxes[weapon == 1 ? 0 : weapon == 16 ? 1 : 2], weapon,
                                        HIT_HEIGHT | (weapon == 17 ? HIT_ALL : weapon == 1 && aim == AIM_DOWN ? HIT_LEVEL : 0), aim);
                } else {
                    hit = enemy_hit(p.x, 0, p.z, dir, 0, weapon, dmg, aim);
                }
                printf("t%d shot -> %d\n", t, hit);
            }
        }
        if (getenv("LOOK") && t % 45 == 0) { // what Leon's head turns to (facing LOOK, DS units)
            int32_t hx, hy, hz;
            int look = enemy_look_target(p.x, p.y - 2507, p.z, (int16_t)atoi(getenv("LOOK")), 7000, 0x5DC);
            if (look >= 0 && enemy_look_point(look, &hx, &hy, &hz))
                printf("t%d look -> %d at %d %d %d\n", t, look, (int)hx, (int)hy, (int)hz);
            else
                printf("t%d look -> none\n", t);
        }
        if (enemy_spawn_calls != before) printf("tick %d: %d spawn calls total, %d active\n", t, enemy_spawn_calls, enemy_count());
        if (getenv("INWALL")) // INWALL=1: ticks each enemy's middle is in a box (WALLS=1), nearest two enemies
            in_wall(t);
        if (getenv("TRACE")) enemy_debug_print(t);
    }
    if (getenv("INWALL"))
        in_wall(-1);
    printf("enemies active: %d, automatic cuts %s\n", enemy_count(), cut_auto_enabled() ? "on" : "off");
    return 0;
}
