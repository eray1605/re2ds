// Host test: a room's scripts with Leon and the enemies as the scripts move
// them (plc.c), without graphics. Starts an event function and logs what
// happens: plc commands, messages, camera cuts, positions.
// Build: cc -Itests/stubs -Isource tests/cutscene_host.c source/script.c source/enemy.c source/enemies/*.c source/plc.c -o build/cutscene_host -lm
// Run:   ./build/cutscene_host nitro:/room/room1010.bin 0x16 [ticks]
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "assets.h"
#include "enemy.h"
#include "plc.h"
#include "script.h"
void setBrightness(int screen, int level) { (void)screen; (void)level; }
static FILE *host_fopen(const char *path, const char *mode)
{
    const char *p = strstr(path, "nitro:/");
    char real[256];
    snprintf(real, sizeof(real), "nitrofiles/%s", p ? p + 7 : path);
    return fopen(real, mode);
}
#define fopen host_fopen
#include "../source/assets.c"
#undef fopen

static int tick;
static Room room;
static Model leon, rbj, rbj_e[MAX_ENEMIES];
static struct {
    int32_t x, y, z;
    int16_t dir;
    const Model *set;
    int anim, key;
    Plc plc;
} pl;

#define PLW_FIRST 10
static PlcBody body(void)
{
    PlcBody b = { .x = pl.x, .z = pl.z, .dir = pl.dir, .set = pl.set, .anim = pl.anim, .key = pl.key,
                  .room_set = rbj.data ? &rbj : NULL, .own_set = &leon, .own_first = 0, .own_first2 = PLW_FIRST,
                  .walk_anim = PLW_FIRST, .idle_anim = PLW_FIRST + 2, .table = 16 };
    return b;
}
static void back(const PlcBody *b)
{
    pl.x = b->x; pl.z = b->z; pl.dir = b->dir; pl.set = b->set; pl.anim = b->anim; pl.key = b->key;
}

int game_push_out(int32_t *x, int32_t *z, int32_t from_x, int32_t from_z, int32_t radius, int32_t y) { (void)x; (void)z; (void)from_x; (void)from_z; (void)radius; (void)y; return 0; }
int game_enemy_fits(int32_t a, int32_t b, int32_t c, int32_t d, int32_t y) { (void)a; (void)b; (void)c; (void)d; (void)y; return 1; }
int game_blocked(int32_t a, int32_t b, int32_t c, int32_t d, int32_t y) { (void)a; (void)b; (void)c; (void)d; (void)y; return 0; }
const RoomBox *game_room_boxes(int *n) { *n = 0; return NULL; }
int camera_sees(int32_t x, int32_t y, int32_t z, int32_t m) { (void)x; (void)y; (void)z; (void)m; return 1; }
int camera_occluded(int32_t x, int32_t y, int32_t z) { (void)x; (void)y; (void)z; return 0; }
int game_wall_at(int32_t x, int32_t y, int32_t z, int32_t r) { (void)x; (void)y; (void)z; (void)r; return 0; }
int camera_view_area(int32_t x, int32_t z) { (void)x; (void)z; return 1; }
int cull_models = 0;
void game_aot_on(int n) { (void)n; }
int game_busy(void) { return 0; }
void game_show_message(const char *t) { printf("t%d  MESSAGE: %.60s\n", tick, t); }
int game_message_open(void) { return 0; }
void game_background_scroll(int n) { printf("t%d  scroll %d\n", tick, n); }
static int cut_shown = 1;
void game_cut_change(int c) { cut_shown = c; printf("t%d  cut %d\n", tick, c); }
void game_set_player_pos(int32_t x, int32_t y, int32_t z) { pl.x = x; pl.y = y; pl.z = z; printf("t%d  leon pos %d %d %d\n", tick, (int)x, (int)y, (int)z); }
void game_set_player_dir(int16_t d) { pl.dir = d * 8; }
void game_set_box_flag(int b, int f) { printf("t%d  box %d flag %04x\n", tick, b, f & 0xFFFF); }
void game_bgm_control(int i, int o, int t, int l, int r) { (void)i; (void)o; (void)t; (void)l; (void)r; }
void game_bgmtbl_set(int s, int r, int m, int u) { (void)s; (void)r; (void)m; (void)u; }
void game_object_super(int n, int p, int pt, const int16_t pos[3], const int16_t dir[3]) { (void)n; (void)p; (void)pt; (void)pos; (void)dir; }
void game_object_super_reset(int n, const int16_t dir[3]) { (void)n; (void)dir; }
void game_draw_attached(int who, int bone) { (void)who; (void)bone; }
int game_effect_place(int kind, int index, const int32_t l[3], int32_t out[3]) { (void)kind; (void)index; memcpy(out, l, 3 * sizeof(int32_t)); return 1; }
void game_shake(int x, int y) { (void)x; (void)y; }
void game_lines_begin(void) { }
void game_line(int row, int x) { if (getenv("TRACE_LINES")) printf("t%d  line %d by %d\n", tick, row, x); }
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
int game_character_head(int k, int32_t out[3]) { if (k >= 1) return enemy_head_point(k == 1 ? 0xFF : k - 2, out); out[0] = out[1] = out[2] = 0; return 1; }
int game_light_character(int32_t x, int32_t y, int32_t z) { (void)x; (void)y; (void)z; return 0; }
void game_light_dim(int dim) { (void)dim; }
void game_light_part(const uint8_t *rgb) { (void)rgb; }
int game_mirror_begin(int32_t x, int32_t y, int32_t z, int id) { (void)x; (void)y; (void)z; (void)id; return 0; }
void game_mirror_end(void) {}
uint8_t *game_light_record(int cam) { (void)cam; return NULL; }
void game_super_on(int work, int index, const uint8_t *ins) { (void)work; (void)index; (void)ins; }
void game_voice_volume(int v) { (void)v; }
void game_enemy_part_fx(int s, const uint8_t *i, int d) { printf("  part %d of %d %s\n", i[d ? 1 : 2], s, d ? "drops" : "bursts"); if (d) enemy_part_down(s, i); else enemy_part_bomb(s, i); }
void game_music_scale(int p) { (void)p; }
void game_espr_task(int k, int i) { (void)k; (void)i; }
void game_mirror_set(const uint8_t *ins) { (void)ins; }
void game_partner_hp(int hp) { (void)hp; }
void game_map_hint(int n) { (void)n; }
void game_enemy_effect(int id, int sub, int32_t x, int32_t y, int32_t z, int size, int dir_re2) { (void)id; (void)sub; (void)x; (void)y; (void)z; (void)size; (void)dir_re2; if (getenv("TRACE")) printf("  effect %#x\n", id); }
void game_enemy_effect_at(int handle, int id, int sub, int32_t x, int32_t y, int32_t z, int size, int dir_re2) { (void)handle; (void)sub; (void)size; (void)dir_re2; if (getenv("TRACE")) printf("  effect %#x flies from %d %d %d\n", id, (int)x, (int)y, (int)z); }
void game_enemy_effect_move(int handle, int32_t x, int32_t y, int32_t z) { (void)handle; (void)x; (void)y; (void)z; }
void game_enemy_effect_end(int handle) { (void)handle; if (getenv("TRACE")) printf("  effect %d ends\n", handle); }
int game_keys(int pressed) { (void)pressed; return 0; }
void game_fade_set(int n, int k, int s) { (void)n; (void)k; (void)s; }
void game_fade_adjust(int n, int l) { (void)n; (void)l; }
void game_player_heal(int i, int a) { (void)i; (void)a; }
void game_item_get(int item, int count) { printf("  item get %02x x%d\n", item, count); }
void game_movie(int n) { (void)n; }
void game_se_on(const uint8_t *ins) { printf("t%d  sound bank %d #%d at %d\n", tick, ins[1], ins[2], ins[3] ? ins[4] : -1); }
void game_spawn_enemy(int s, int t, int v, int voice, int x, int y, int z, int d)
{
    printf("t%d  spawn slot %d type %02x flags %04x at %d %d\n", tick, s, t, v, x, z);
    enemy_spawn(s, t, v, voice, x, y, z, d);
}
void game_enemy_motion(int s, int m, int c) { enemy_set_motion(s, m, c); }
void game_enemy_skin(int s, int m) { enemy_set_skin(s, m); }
void game_cut_be_set(int c, int n, int on) { (void)c; (void)n; (void)on; }
void game_enemy_shadow(int s, int r, int g, int b, int w, int h, int ox, int oz) { enemy_set_shadow(s, r, g, b, w, h, ox, oz); }
void game_enemy_sound(int sound, int32_t x, int32_t z) { (void)sound; (void)x; (void)z; }
void game_player_thud(void) {}
void game_player_voice(int sound) { (void)sound; }
int game_player_damage(int dmg) { (void)dmg; return 0; }
int game_player_damage_spare(int dmg) { (void)dmg; return 0; }
void game_player_thrown(int dead) { (void)dead; }
void game_player_grabbed(int on) { (void)on; }
void game_player_pose(const Model *m, int a, int k, int32_t x, int32_t z, int16_t d) { (void)m; (void)a; (void)k; (void)x; (void)z; (void)d; }
void game_player_died(void) {}
void game_player_hurt(int kind) { (void)kind; }
void game_player_down(const Model *set, int first, int kind) { (void)set; (void)first; (void)kind; }
void game_player_tossed(const Model *set, int first, int slot) { (void)set; (void)first; printf("t%d  tossed by %d\n", tick, slot); }
void game_player_killer(int slot, int type, int later) { (void)slot; (void)type; (void)later; }
void game_player_flung(const Model *set, const PlayerFling *f, int behind, int16_t face, int turn) { (void)set; (void)f; (void)behind; (void)face; (void)turn; }
void game_player_struck(const Model *set, int anim, int voice) { (void)set; (void)anim; (void)voice; }
void game_player_head_torn(int slot, int bone, int x, int y, int z) { (void)slot; (void)bone; (void)x; (void)y; (void)z; }
void game_player_part_tint(int part, const uint8_t *rgb) { (void)part; (void)rgb; }
void game_player_scene(int pose) { printf("t%d  scene pose %d\n", tick, pose); }
void game_scene_rocket(int step, int16_t dir) { printf("t%d  scene rocket %d dir %d\n", tick, step, dir); }
void game_scene_blast(void) { printf("t%d  scene blast\n", tick); }
void game_slow_motion(int on) { if (getenv("TRACE")) printf("  slow motion %d\n", on); }
void game_player_unseen(int on) { if (getenv("TRACE")) printf("  Leon %s\n", on ? "not drawn" : "drawn"); }
int game_object_point(int n, const int32_t l[3], int32_t o[3]) { (void)n; (void)l; (void)o; return 0; }
int32_t game_ground(int32_t x, int32_t z, int32_t y) { (void)x, (void)z, (void)y; return 0; }
void game_object_burst(int n) { if (getenv("TRACE")) printf("  object %d bursts\n", n); }
void game_object_hang(int n, int slot, int part) { if (getenv("TRACE")) printf("  object %d on slot %d part %d\n", n, slot, part); }
int game_cut_shown(void) { return cut_shown; }
void game_player_swatted(const Model *set, int first, int kind, int32_t x, int32_t z, int16_t dir) { (void)set; (void)first; (void)kind; (void)x; (void)z; (void)dir; }
void game_player_shove(int32_t dx, int32_t dz) { (void)dx; (void)dz; }
int game_player_hurt_pose(int back, int key, int32_t x, int32_t z, int16_t dir) { (void)back; (void)key; (void)x; (void)z; (void)dir; return 30; }
int game_player_hp(void) { return 200; }
void game_player_hp_least(int hp) { (void)hp; }
void game_player_face(int16_t dir) { (void)dir; }
void game_player_killed(void) {}
int32_t game_effect_floor(int32_t x, int32_t y, int32_t z, int *inside) { (void)x; (void)z; *inside = y > 0; return 0; }
int32_t game_effect_water(int32_t x, int32_t z) { (void)x; (void)z; return 0; }
void game_blood(int k, int32_t x, int32_t y, int32_t z, int16_t d, int sp, int32_t f) { (void)k; (void)x; (void)y; (void)z; (void)d; (void)sp; (void)f; }
void game_partner_shot(int32_t x, int32_t y, int32_t z) { (void)x; (void)y; (void)z; }
int game_sight_blocked(int32_t a, int32_t b, int32_t c, int32_t d, int32_t e, int32_t f) { (void)a; (void)b; (void)c; (void)d; (void)e; (void)f; return 0; }
int game_enemy_member(int s, int m, int *v) { return enemy_member_get(s, m, v); }
void game_enemy_member_set(int s, int m, int v) { if (getenv("TRACE_MEMBERS")) printf("  member_set enemy %d member %#x = %d\n", s, m, v); enemy_member_set(s, m, v); }
static int16_t script_dir; // as main.c: all 16 bits
int game_player_member(int m, int *v)
{
    switch (m) { // MEMBERS_OLD=1: as before, only the position
    case 0x02: *v = pl.plc.active ? 4 : 1; return !getenv("MEMBERS_OLD");
    case 0x03: case 0x04: *v = 0; return !getenv("MEMBERS_OLD");
    case 0x06: *v = script_get_var(VAR_PLAYER_TYPE); return !getenv("MEMBERS_OLD");
    case 0x07: *v = 2; return !getenv("MEMBERS_OLD");
    case 0x11: *v = (900 - pl.y) / 1800; return !getenv("MEMBERS_OLD");
    case 0x0B: *v = pl.x; return 1; case 0x0C: *v = pl.y; return !getenv("MEMBERS_OLD"); case 0x0D: *v = pl.z; return 1; case 0x0F: *v = (pl.dir / 8) & 0xFFF; if ((script_dir & 0xFFF) == *v) *v = script_dir; return 1; }
    return 0;
}
void game_player_member_set(int m, int v) { if (m == 0x0F) { script_dir = (int16_t)v; pl.dir = (script_dir * 8) & 32767; } }
static int voice_left;
void game_voice(int k, int n) { printf("t%d  VOICE %d.%d\n", tick, k, n); voice_left = 60; }
int game_voice_playing(void) { return voice_left > 0; }
void game_object_set(const uint8_t *ins) { (void)ins; }
void game_object_hide(int model) { (void)model; }
// an effect with an owner (roomfx.c: scripted_on): is the owner there?
static void owner_check(const uint8_t *ins)
{
    static const int32_t zero[3] = { 0, 0, 0 };
    int kind = ins[4], index = ins[5], who = kind >> 5 & 3, value = 0, there = 1;
    int32_t p[3] = { 0, 0, 0 };
    if (!kind)
        return;
    if (kind & 0x80)
        there = who == 0 || enemy_part_point(who == 1 ? PARTNER_SLOT : index, kind & 0x1F, zero, p);
    else if (kind == 2 || kind == 3)
        there = game_enemy_member(kind == 2 ? PARTNER_SLOT : index, 0, &value) && value;
    printf("t%d  effect %02x sub %02x at owner %02x/%d: %s (%d %d %d)\n", tick, ins[2], ins[3], kind, index,
           there ? "there" : "MISSING", p[0], p[1], p[2]);
}
void game_espr_on(const uint8_t *ins) { owner_check(ins); }
void game_espr3d_on(const uint8_t *ins) { owner_check(ins); }
void game_espr_kill(int id, int type, int kind, int index) { (void)id; (void)type; (void)kind; (void)index; }
void game_floor_sound_set(int n, int on) { (void)n; (void)on; }
static int16_t obj_pos[32][3], obj_dir[32];
int game_object_member(int n, int m, int *v)
{
    if (n >= 32) return 0;
    if (m >= 0x0B && m <= 0x0D) { *v = obj_pos[n][m - 0x0B]; return 1; }
    if (m == 0x0F) { *v = obj_dir[n]; return 1; }
    return 0;
}
void game_object_member_set(int n, int m, int v)
{
    if (n >= 32) return;
    if (m >= 0x0B && m <= 0x0D) obj_pos[n][m - 0x0B] = (int16_t)v;
    if (m == 0x0F) { obj_dir[n] = (int16_t)v; printf("t%d  object %d dir %d\n", tick, n, obj_dir[n]); }
}
int game_plc(int w, int i, const uint8_t *ins)
{
    printf("t%d  plc %02x work %d.%d  %02x %02x %02x\n", tick, ins[0], w, i, ins[1], ins[2], ins[3]);
    if (w == 3 || w == 2)
        return enemy_plc(w == 2 ? PARTNER_SLOT : i, ins);
    if (w != 1)
        return 0;
    PlcBody b = body();
    plc_command(&pl.plc, &b, ins);
    back(&b);
    return 1;
}

int main(int argc, char **argv)
{
    setvbuf(stdout, NULL, _IONBF, 0);
    if (argc < 3 || !room_load(&room, argv[1])) { printf("usage / room load failed\n"); return 1; }
    model_load(&leon, "nitro:/model/leon_w02.bin");
    char path[64];
    strcpy(path, argv[1]);
    char *dot = strstr(path, ".bin");
    if (dot) {
        strcpy(dot, "_rbj.bin");
        model_load(&rbj, path);
        for (int i = 0; i < MAX_ENEMIES; i++) {
            if (i == PARTNER_SLOT)
                snprintf(dot, 20, "_rbj_p.bin");
            else
                snprintf(dot, 20, "_rbj_e%d.bin", i);
            if (model_load(&rbj_e[i], path))
                enemy_set_room_set(i, &rbj_e[i]);
        }
    }
    pl.set = &leon;
    pl.anim = PLW_FIRST + 2;
    enemy_room_reset();
    for (int i = 0; i < MAX_ENEMIES; i++)
        if (rbj_e[i].data)
            enemy_set_room_set(i, &rbj_e[i]);
    if (getenv("PREFLAG")) { // before the room's script starts, e.g. PREFLAG=4:89,1:3 (room 704)
        int a, b;
        for (const char *f = getenv("PREFLAG"); f; f = strchr(f, ',') ? strchr(f, ',') + 1 : NULL)
            if (sscanf(f, "%d:%x", &a, &b) == 2)
                flag_set(a, b, 1);
    }
    const char *name = strstr(argv[1], "/room/room"); // as main.c's enter_room: the enemies' set flags go by it
    if (name && name[10] >= '1' && name[10] <= '7')
        script_stage = name[10] - '1';
    if (name) {
        char id[3] = { name[11], name[12], 0 };
        script_room = (int)strtol(id, NULL, 16);
    }
    // e.g. FROM=0x404 CUT=8 (through a door of 404, camera 8), PLAYER=14 (as Ada), SCENARIO=1 (B),
    // PY; an event of -1 starts none: what happens at the door
    if (getenv("FROM"))
        script_set_var(VAR_ROOM_OLD, (int)strtol(getenv("FROM"), NULL, 0));
    if (getenv("PLAYER"))
        script_set_var(VAR_PLAYER_TYPE, atoi(getenv("PLAYER")));
    if (getenv("SCENARIO"))
        flag_set(1, 1, atoi(getenv("SCENARIO")));
    script_set_var(VAR_STAGE, script_stage);
    script_set_var(VAR_ROOM, script_room);
    script_camera_changed(-1, getenv("CUT") ? atoi(getenv("CUT")) : 0);
    if (getenv("PY"))
        pl.y = atoi(getenv("PY"));
    script_room_enter(&room);
    enemy_room_start();
    if (getenv("PX")) // where Leon stands at the start
        pl.x = atoi(getenv("PX"));
    if (getenv("PZ"))
        pl.z = atoi(getenv("PZ"));
    int ticks = argc > 3 ? atoi(argv[3]) : 2000;
    for (tick = 0; tick < ticks; tick++) {
        if (tick == 20 && strtol(argv[2], NULL, 0) >= 0)
            script_start_event((int)strtol(argv[2], NULL, 0));
        if (getenv("FLAG") && tick == atoi(getenv("FLAG_TICK") ? getenv("FLAG_TICK") : "20")) { // e.g. FLAG=5:0
            int a, b;
            if (sscanf(getenv("FLAG"), "%d:%x", &a, &b) == 2)
                flag_set(a, b, 1);
        }
        if (voice_left) voice_left--;
        script_tick();
        PlcBody b = body();
        plc_tick(&pl.plc, &b);
        back(&b);
        EnemyTarget p = { .x = pl.x, .z = pl.z, .can_grab = 0 };
        if (getenv("ROCKET") && tick == atoi(getenv("ROCKET"))) { // Leon fires the rocket launcher at the second tyrant
            int x = 0, z = 0;
            enemy_member_get(0, 0x0B, &x);
            enemy_member_get(0, 0x0D, &z);
            printf("t%d  rocket: %d\n", tick, enemy_rocket_fired(pl.x, pl.z, (int16_t)((int)(atan2f((float)-(z - pl.z), (float)(x - pl.x)) * 32768.0f / 6.2831853f) & 32767)));
        }
        enemy_tick(&p);
        if (getenv("SHOOT") && tick > 20 && tick % 15 == 0) { // Leon shoots the nearest enemy
            int32_t tx, tz;
            int target = enemy_aim_target(pl.x, 0, pl.z, 0, &tx, &tz);
            if (target >= 0) {
                int16_t dir = (int16_t)((int)(atan2f((float)-(tz - pl.z), (float)(tx - pl.x)) * 32768.0f / 6.2831853f) & 32767);
                static const uint16_t dmg[3] = { 16, 15, 14 };
                printf("t%d  shot -> %d\n", tick, enemy_hit(pl.x, 0, pl.z, dir, 0, 2, dmg, AIM_DOWN));
            }
        }
        if (tick % 50 == 0) {
            printf("t%d  leon %d %d dir %d %s anim %d key %d | threads %d\n", tick, (int)pl.x, (int)pl.z,
                   pl.dir & 32767, pl.set == &rbj ? "room" : "own", pl.anim, pl.key, script_threads_running);
            for (int i = 0; i < MAX_ENEMIES; i++) {
                int x, z, r, f = 0;
                enemy_member_get(i, 7, &f);
                if (enemy_member_get(i, 0x0B, &x) && enemy_member_get(i, 0x0D, &z) && enemy_member_get(i, 2, &r))
                    printf("        enemy %d at %d %d routine %d flags %04x\n", i, x, z, r, f & 0xFFFF);
            }
            if (getenv("TRACE")) // state, animation and its frame count
                enemy_debug_print(tick);
        }
        if (tick > 40 && !script_threads_running)
            break;
    }
    int partner = -1, count = 0;
    for (int i = 0; i < MAX_ENEMIES; i++) {
        int r;
        if (!enemy_member_get(i, 2, &r))
            continue;
        if (i == PARTNER_SLOT)
            partner = r;
        else
            count++;
    }
    for (int i = 0; getenv("AOTS") && i < NUM_AOTS; i++) // the areas left at the end, e.g. for the extra modes' way
        if (aots[i].active) {
            const uint8_t *d = aots[i].data;
            printf("aot %d type %d sat %02x at %d %d", i, aots[i].type, aots[i].sat, aots[i].x[0], aots[i].z[0]);
            if (aots[i].type == SCE_DOOR)
                printf("  door to %d%02X cam %d key %02x / %02x", d[8] + 1, d[9], d[10], d[15], d[16]);
            else
                for (int k = 0; k < 6; k++)
                    printf(" %02x", d[k]);
            printf("\n");
        }
    printf("DOOR scene %d partner %d enemies %d threads %d automatic cuts %d\n", flag_get(2, 7), partner, count, script_threads_running, cut_auto_enabled());
    printf("end at tick %d, flags 5:1e %d 7:00 %d 5:20 %d 5:21 %d 4:1a %d 4:1b %d 6:1c %d 4:07 %d\n", tick, flag_get(5, 0x1e), flag_get(7, 0), flag_get(5, 0x20), flag_get(5, 0x21),
           flag_get(4, 0x1a), flag_get(4, 0x1b), flag_get(6, 0x1c), flag_get(4, 0x07));
    return 0;
}
