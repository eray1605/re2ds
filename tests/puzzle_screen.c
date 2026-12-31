// The message part of the lower screen for tests/puzzle_host.c: the real menu.c and
// msgtop.c over a stand-in for the DS's sprites, with a pen and a pad.
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <nds.h>

typedef uint8_t u8;
typedef uint16_t u16;
enum { KEY_A = 1, KEY_B = 2, KEY_SELECT = 4, KEY_START = 8, KEY_RIGHT = 16, KEY_LEFT = 32, KEY_UP = 64, KEY_DOWN = 128,
       KEY_R = 256, KEY_L = 512, KEY_X = 1024, KEY_Y = 2048, KEY_TOUCH = 4096 };
typedef struct { int px, py; } touchPosition;
static uint32_t keys_now;
static touchPosition pen;
static uint32_t keysHeld(void) { return keys_now; }
static uint32_t keysDown(void) { return 0; }
static void scanKeys(void) { }
static void touchRead(touchPosition *t) { *t = pen; }

static uint16_t PAL[256], PALS[256], SPAL[256];
static uint8_t SCR[256 * 192 + 64] __attribute__((aligned(4))), SCRL[256 * 192 + 64] __attribute__((aligned(4)));
#define BG_PALETTE PAL
#define BG_PALETTE_SUB PALS
#define SPRITE_PALETTE SPAL
#define BG_GFX SCRL
#define dmaCopy(a, b, n) memcpy(b, a, n)
#define dmaFillWords(v, d, n) memset(d, (int)((v) & 255), n)
#define bgGetGfxPtr(b) SCR
#define videoSetModeSub(x) ((void)0)
#define vramSetBankH(x) ((void)0)
#define vramSetBankI(x) ((void)0)
#define vramSetBankF(x) ((void)0)
#define oamInit(...) ((void)0)
#define bgInitSub(...) 3
#define consoleInit(...) ((void)0)
#define consoleClear() ((void)0)
#define swiWaitForVBlank() ((void)0)
static uint16_t obj_vram[8][1024];
static int obj_used, oamMain;
#define oamAllocateGfx(o, s, c) obj_vram[obj_used++]
#define oamSet(...) ((void)0)
#define oamSetHidden(...) ((void)0)
#define oamUpdate(o) ((void)(o))
const u8 default_font_bin[2048];

static FILE *nitro(const char *path, const char *mode)
{
    char b[256];
    snprintf(b, sizeof(b), "nitrofiles%s", path + 6);
    return fopen(b, mode);
}
#define fopen nitro
#include "../source/menu.c"
#undef fopen
// names both files use
#define shown msg_shown
#define lever_x msg_lever_x
#define lever_y msg_lever_y
#include "../source/msgtop.c"

void *asset_load(const char *path, uint32_t *size)
{
    FILE *f = nitro(path, "rb");
    if (!f)
        return NULL;
    fseek(f, 0, SEEK_END);
    long n = ftell(f);
    rewind(f);
    void *d = malloc(n);
    if (fread(d, 1, n, f) != (size_t)n)
        n = 0;
    fclose(f);
    if (size)
        *size = (uint32_t)n;
    return d;
}
void asset_free(void *p) { free(p); }
void game_menu_sound(int s) { (void)s; }
void game_lower_menu(int o) { (void)o; }
int game_player_max_hp(void) { return 200; }
void game_item_use(int i) { (void)i; }
int game_player_type(void) { return 0; }
int game_claire(void) { return 0; }

void screen_init(void)
{
    menu_init();
}

// one frame with these keys and the pen there (x < 0: lifted)
void screen_frame(uint32_t keys, int x, int y)
{
    uint32_t before = keys_now;
    keys_now = keys | (x >= 0 ? KEY_TOUCH : 0);
    pen = (touchPosition){ x < 0 ? 0 : x, x < 0 ? 0 : y };
    menu_frame(keys_now & ~before, 200);
}

int screen_button(int k, int *x, int *y) // the middle of a button
{
    if (k >= buttons)
        return 0;
    *x = button[k].x + button[k].w / 2;
    *y = TOP + button[k].y + button[k].h / 2;
    return 1;
}

// the picture (a P6 of 320 x 240, or none) with the message over it
void screen_shot(const char *background, const char *name)
{
    static uint8_t bg[320 * 240 * 3];
    memset(bg, 40, sizeof(bg));
    FILE *f = fopen(background, "rb");
    int w = 320, h = 240;
    if (f) {
        if (fscanf(f, "P6 %d %d %*d", &w, &h) != 2 || w != 320 || h != 240 || fgetc(f) == EOF ||
            fread(bg, 1, sizeof(bg), f) != sizeof(bg))
            memset(bg, 40, sizeof(bg));
        fclose(f);
    }
    f = fopen(name, "wb");
    fprintf(f, "P6\n256 192\n255\n");
    for (int y = 0; y < 192; y++)
        for (int x = 0; x < 256; x++) {
            int c = y >= TOP && message ? buf[y - TOP][x] : 0, v = SPAL[PALETTE * 16 + c];
            const uint8_t *p = bg + (y * 5 / 4 * 320 + x * 5 / 4) * 3;
            for (int i = 0; i < 3; i++)
                fputc(c ? (v >> 5 * i & 31) * 255 / 31 : p[i], f);
        }
    fclose(f);
}

// for tests/combine_host.c
int menu_test_combine(int a, int b)
{
    int did = combine(a, b);
    inventory_close_gaps();
    return did;
}
