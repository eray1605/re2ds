// Host test of source/options.c: a script of buttons and touches goes through the options menu;
// what it sets is checked, and the pages are written as pictures.
//   cc -O1 -g -fsanitize=undefined -Itests/stubs -Isource tests/options_host.c -o build/options_host
//   ./build/options_host [out_dir]
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

// the DS around it
#include <nds.h>
enum { KEY_A = 1, KEY_B = 2, KEY_SELECT = 4, KEY_START = 8, KEY_RIGHT = 16, KEY_LEFT = 32, KEY_UP = 64, KEY_DOWN = 128,
       KEY_R = 256, KEY_L = 512, KEY_X = 1024, KEY_Y = 2048, KEY_TOUCH = 4096 };
typedef struct { int px, py; } touchPosition;
enum { LZ77 };
static uint32_t now, before;
static touchPosition pen;
static int frame;
static void next_input(void);
static void scanKeys(void) { before = now; next_input(); }
static uint32_t keysDown(void) { return now & ~before; }
static uint32_t keysHeld(void) { return now; }
static void touchRead(touchPosition *t) { *t = pen; }
static void decompress(const void *in, void *out, int type)
{
    const uint8_t *p = in;
    uint8_t *o = out;
    uint32_t size = (uint32_t)(p[1] | p[2] << 8 | p[3] << 16), n = 0;
    (void)type;
    p += 4;
    while (n < size) {
        int flags = *p++;
        for (int b = 0; b < 8 && n < size; b++, flags <<= 1) {
            if (flags & 0x80) {
                int len = (p[0] >> 4) + 3, dist = ((p[0] & 15) << 8 | p[1]) + 1;
                p += 2;
                while (len--)
                    o[n] = o[n - dist], n++;
            } else {
                o[n++] = *p++;
            }
        }
    }
}
#include "../source/options.c"

static long loaded;                 // blocks of asset_load not freed again
static int no_memory;
void *asset_load(const char *path, uint32_t *size)
{
    char real[128];
    snprintf(real, sizeof(real), "nitrofiles/%s", path + 7);
    FILE *f = no_memory ? NULL : fopen(real, "rb");
    if (!f)
        return NULL;
    fseek(f, 0, SEEK_END);
    long n = ftell(f);
    rewind(f);
    void *p = malloc((size_t)n);
    if (fread(p, 1, (size_t)n, f) != (size_t)n)
        abort();
    fclose(f);
    if (size)
        *size = (uint32_t)n;
    loaded++;
    return p;
}
void asset_free(void *p) { loaded -= p != NULL; free(p); }
Settings settings = { 100, 100, 0, AIM_AUTO };
static int written, ended, sounds[9], bgm_set, se_set, mono_set;
int settings_write(void) { written++; return 1; }
void music_settings(int v, int m) { bgm_set = v; mono_set = m; }
void sound_settings(int v, int m) { se_set = v; (void)m; }
void game_menu_sound(int n) { sounds[n]++; }
void menu_overlay_end(void) { ended++; }

static const uint8_t *shown;
static uint16_t shown_pal[256];
void menu_overlay(const uint8_t *pixels, const uint16_t *pal) { shown = pixels; memcpy(shown_pal, pal, 512); }
static const char *out_dir;
static void picture(const char *name)
{
    char path[256];
    if (!out_dir)
        return;
    snprintf(path, sizeof(path), "%s/%s.ppm", out_dir, name);
    FILE *f = fopen(path, "wb");
    fprintf(f, "P6\n256 192\n255\n");
    for (int i = 0; i < 256 * 192; i++) {
        int c = shown_pal[shown[i]];
        fputc((c & 31) * 255 / 31, f);
        fputc((c >> 5 & 31) * 255 / 31, f);
        fputc((c >> 10 & 31) * 255 / 31, f);
    }
    fclose(f);
}

typedef struct {
    int frames;                     // held so long, then as long released
    uint32_t keys;
    int x, y;
    const char *shot;               // picture before it
} Step;
static const Step *steps;
static int at_frame;
static void next_input(void)
{
    if (!steps->frames) {
        puts("the script ended in the menu");
        exit(1);
    }
    if (at_frame == 0 && steps->shot)
        picture(steps->shot);
    now = at_frame < steps->frames ? steps->keys : 0;
    pen = (touchPosition){ steps->x, steps->y };
    if (++at_frame >= steps->frames + 2) {
        at_frame = 0;
        steps++;
    }
}
static void frame_fn(void) { frame++; }

static int bad;
#define CHECK(c) do { if (!(c)) { printf("line %d: %s\n", __LINE__, #c); bad++; } } while (0)
static int run(const Step *s)
{
    steps = s;
    at_frame = 0;
    now = before = KEY_SELECT;      // still held from opening
    int r = options_run(frame_fn);
    CHECK(loaded == 0);
    return r;
}

int main(int argc, char **argv)
{
    out_dir = argc > 1 ? argv[1] : NULL;
    // the types: cancel keeps the old one, confirm the new
    static const Step type_b[] = { { 1, 0, 0, 0, "main" }, { 1, KEY_A }, { 1, KEY_LEFT, 0, 0, "auto" }, { 1, KEY_B },
                                   { 1, KEY_SELECT }, { 0 } };
    CHECK(run(type_b) == 0 && settings.aim == AIM_AUTO && written == 1 && ended == 1);
    static const Step type_a[] = { { 1, KEY_A }, { 1, KEY_RIGHT }, { 1, KEY_DOWN, 0, 0, "manual" }, { 1, KEY_A }, { 1, KEY_B },
                                   { 0 } };
    CHECK(run(type_a) == 0 && settings.aim == AIM_MANUAL);
    // the volume: one press 1; held: 1 + 14 frames, then every 5, the first ten by 1, then by 10
    static const Step sound[] = { { 1, KEY_DOWN }, { 1, KEY_A }, { 1, KEY_DOWN, 0, 0, "sound" }, { 1, KEY_LEFT },
                                  { 14 + 5 * 10 + 1, KEY_LEFT }, { 1, KEY_DOWN, 0, 0, "volume" }, { 300, KEY_LEFT }, { 1, KEY_UP },
                                  { 1, KEY_UP }, { 1, KEY_RIGHT, 0, 0, "off" }, { 1, KEY_B }, { 1, KEY_SELECT, 0, 0, "mono" }, { 0 } };
    run(sound);
    CHECK(settings.se == 0 && se_set == 0 && settings.mono == 1 && mono_set == 1);
    CHECK(settings.bgm == 100 - 1 - 10 - 20 && bgm_set == settings.bgm);
    // by touch: BGM up, STEREO, EXIT, MONITOR ADJUST, EXIT
    static const Step touch[] = { { 1, KEY_TOUCH, 40, AT(105) }, { 1, KEY_TOUCH, AT(255), AT(113) }, { 1, KEY_TOUCH, 40, AT(88) },
                                  { 1, KEY_TOUCH, 40, AT(172) }, { 1, KEY_TOUCH, 40, AT(125) }, { 1, KEY_TOUCH, 40, 100, "monitor" },
                                  { 1, KEY_TOUCH, 40, AT(172) }, { 0 } };
    int bgm = settings.bgm;
    run(touch);
    CHECK(settings.bgm == bgm + 1 && settings.mono == 0);
    // RESET: NO first; YES comes back as 1
    static const Step no[] = { { 1, KEY_UP }, { 1, KEY_DOWN }, { 1, KEY_DOWN }, { 1, KEY_DOWN }, { 1, KEY_A }, { 1, KEY_A, 0, 0, "reset" },
                               { 1, KEY_DOWN }, { 1, KEY_A }, { 0 } };
    CHECK(run(no) == 0);
    static const Step yes[] = { { 1, KEY_DOWN }, { 1, KEY_DOWN }, { 1, KEY_DOWN }, { 1, KEY_A }, { 1, KEY_LEFT }, { 1, KEY_A }, { 0 } };
    CHECK(run(yes) == 1);
    no_memory = 1;
    int n = written;
    CHECK(run(yes) == 0 && written == n);
    printf("%d frames, %d wrong\n", frame, bad);
    return bad != 0;
}
