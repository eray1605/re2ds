// Runs every effect of a room (or of CORE00.ESP) on the host: does each sub
// effect start, move, end, and stay inside its data?
//   cc -O1 -g -fsanitize=undefined -Itests/stubs -Isource tests/roomfx_host.c -o build/roomfx_host -lm
//   ./build/roomfx_host 1000 [effect sub [ticks]]     effect, sub in hex; TRACE lists each part
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#define GL_RGB16 3
#define GL_TEXTURE_COLOR0_TRANSPARENT 0
#define glAssignColorTable(a, b) ((void)(a), (void)(b))
#include "../source/roomfx.c"

void *asset_load(const char *path, uint32_t *size)
{
    char real[256];
    snprintf(real, sizeof(real), "nitrofiles/%s", strchr(path, ':') + 2);
    FILE *f = fopen(real, "rb");
    if (!f)
        return NULL;
    fseek(f, 0, SEEK_END);
    long n = ftell(f);
    rewind(f);
    void *p = malloc(n);
    if (fread(p, 1, n, f) != (size_t)n)
        n = 0;
    fclose(f);
    if (size)
        *size = (uint32_t)n;
    return p;
}
void asset_free(void *p) { free(p); }
static int sounds;
void game_casing_sound(int sound, int32_t x, int32_t y, int32_t z) { (void)sound; (void)x; (void)y; (void)z; sounds++; }
int game_blocked(int32_t a, int32_t b, int32_t c, int32_t d, int32_t e) { (void)a; (void)b; (void)c; (void)d; (void)e; return 0; }
int flag_get(int array, int bit) { (void)array; (void)bit; return 1; }
int32_t game_effect_water(int32_t x, int32_t z) { (void)x; (void)z; return 0; }
int32_t game_effect_floor(int32_t x, int32_t y, int32_t z, int *inside) { (void)x; (void)z; *inside = y > 0; return 0; }
void game_flash_light(void) { }
void game_texture_wait(int bytes) { (void)bytes; }
int game_flame_hits(int32_t x, int32_t y, int32_t z, int dir) { (void)x; (void)y; (void)z; (void)dir; return 0; }
int game_grenade_hits(int32_t x, int32_t y, int32_t z, int dir, int weapon, int burst) { (void)x; (void)y; (void)z; (void)dir; (void)weapon; (void)burst; return 0; }
int game_effect_touches(int32_t x, int32_t y, int32_t z, int r) { (void)x; (void)y; (void)z; (void)r; return 0; }
// owner kind 4: something that walks along x and is turned by 90 degrees
static int now;
int game_effect_place(int kind, int index, const int32_t l[3], int32_t out[3])
{
    (void)index;
    out[0] = kind ? 1000 + now * 10 + l[2] : l[0];
    out[1] = l[1];
    out[2] = kind ? -l[0] : l[2];
    return 1;
}

static int run_one(int id, int sub, int kind, int ticks, int trace)
{
    const uint8_t ins[24] = { 0, 0, (uint8_t)id, (uint8_t)sub, (uint8_t)kind, 0, 0, 0x10, 0, 0, 0xD0, 0xF8 }; // size 0x1000, y -1840
    memset(inst, 0, sizeof(inst));
    now = 0;
    roomfx_on(ins);
    int most = 0, last = 0, low = -99999, far = 0, quads = 0;
    for (now = 1; now <= ticks; now++) {
        roomfx_tick();
        roomfx_draw((int32_t[3]){ 0, -2000, 9000 }, (int32_t[3]){ 0, -1000, 0 }, 208);
        int alive = 0, seen = 0;
        for (int i = MAX_INSTANCES - 1; i >= 0; i--) {
            const Instance *n = &inst[i];
            alive += n->active;
            if (!shown(n))
                continue;
            seen++;
            low = n->y > low ? n->y : low;
            far = abs(n->x) + abs(n->z) > far ? abs(n->x) + abs(n->z) : far;
            if (trace)
                printf("t%d #%d %02x/%x frame %d at %d %d %d size %d x %d,%d flags %04x a%02x b%02x\n", now, i, n->id, n->type,
                       n->frame, (int)n->x, (int)n->y, (int)n->z, n->size, n->rec.sx, n->rec.sy, n->flags, n->rec.a, n->rec.b);
        }
        most = seen > most ? seen : most;
        quads = roomfx_count() > quads ? roomfx_count() : quads;
        if (alive)
            last = now;
        else
            break;
    }
    printf("%02x/%d %s most %2d quads %3d %s %4d lowest %d farthest %d\n", id, sub, kind ? "owned" : "world", most, quads,
           last == ticks ? "runs on" : "ends at", last, low, far);
    return 0;
}

int main(int argc, char **argv)
{
    int room = argc > 1 ? (int)strtol(argv[1], NULL, 16) : 0x1000;
    roomfx_load(room >> 12, room >> 4 & 0xFF);
    if (argc > 3)
        return run_one((int)strtol(argv[2], NULL, 16), (int)strtol(argv[3], NULL, 16), getenv("OWNED") ? 4 : 0,
                       argc > 4 ? atoi(argv[4]) : 60, getenv("TRACE") != NULL);
    int all = 0, ids[2 * MAX_EFFECTS][2];
    for (int i = 0; i < 2 * MAX_EFFECTS; i++)
        if (effects[i].e && (i < num_effects || (i >= MAX_EFFECTS && getenv("CORE"))))
            ids[all][0] = effects[i].e->id, ids[all++][1] = effects[i].e->subs;
    for (int i = 0; i < all; i++) {
        roomfx_load(room >> 12, room >> 4 & 0xFF); // each with the whole texture memory
        for (int s = 0; s < ids[i][1]; s++)
            for (int k = 0; k < 2; k++)
                run_one(ids[i][0], s, k * 4, 1500, 0);
    }
    return 0;
}
