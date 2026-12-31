// re2ds - the options menu: CONFIG.BIN, sub-program 3 of the table 0x8009a4d4, loaded at
// 0x801bf218 (entry 0x801bf278). Its pages (0x801c2b06; functions at 0x801c2ae0) and what they do:
//   0 OPTION 0x801bfb90: up / down without a wrap, confirm opens, cancel leaves
//   1 BUTTON CONFIG. 0x801bffb4: left / right the type, down EXIT; confirm keeps it (0x800d77e6),
//     cancel does not
//   2 SOUND 0x801c08d4: STEREO | MONAURAL, BGM.VOL, SE.VOL (0-100, by 1, held on by 10; 0 = OFF)
//   3 MONITOR ADJUST 0x801c17f4: a picture
//   4 RESET 0x801c1884: YES raises 0x800c77b4 bit 0x1000, back to the title; NO first
// SELECT leaves from anywhere (in play it opened it, 0x80025058; the title has a line for it).
// Everything is the PS1's 320 x 240 at 4/5 (tools/config2ds.py).
//
// Its three control types: A and B aim by hand (0x800cc2c8 bit 0x1f), B has the cancel on the run
// button as well - where the DS has it anyway. C aims by itself, and the left shoulder button
// changes the target. So the DS offers A and C.
#include <nds.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "assets.h"
#include "menu.h"
#include "music.h"
#include "options.h"
#include "save.h"
#include "script.h"
#include "sound.h"

void game_menu_sound(int sound); // main.c

#define OPTIONS_MAGIC 0x31504F52 // "ROP1"
#define LEVELS 12                // brightness steps of a text's colour
#define PICTURE_FIRST 64         // palette: below the texts, then the strips, from LOGO_FIRST the logo
#define LOGO_FIRST 192
#define AT(v) ((v) * 4 / 5)      // from the PS1's screen
#define STRIP_ROUND 192          // width of a strip's pattern
#define REPEAT_FIRST 14          // FUN_80036a78(0xf00c, 0x40c): 12 frames, then every 4, at 50 Hz
#define REPEAT_NEXT 5
#define FADE_OPEN 6              // 0x7fff / 0x1800 frames at 50 Hz, between pages 0x7fff / 0xc00
#define FADE_PAGE 13
#define PULSE 38                 // the chosen line: white to half and back in 32 frames each

// the order of tools/config2ds.py
enum { P_LOGO, P_TOP, P_BOTTOM, P_LEFT_LIT, P_RIGHT_LIT, P_LEFT, P_RIGHT, T_FIRST };
enum { T_OPTION = T_FIRST, T_BUTTON, T_SOUND, T_MONITOR, T_RESET, T_EXIT, T_TYPE_A, T_TYPE_C, T_STEREO, T_MONO,
       T_BGM, T_SE, T_OFF, T_ASK, T_YES, T_SLASH, T_NO, T_DIGITS, NUM_PICTURES = T_DIGITS + 10 };
enum { C_LINE, C_VALUE, C_CHOSEN, C_NUMBER, C_WHITE, NUM_COLOURS };
enum { PAGE_MAIN, PAGE_BUTTON, PAGE_SOUND, PAGE_MONITOR, PAGE_RESET, PAGE_LEAVE };
enum { ROW_BUTTON, ROW_SOUND, ROW_MONITOR, ROW_RESET, ROW_EXIT };
enum { SOUND_OUTPUT, SOUND_BGM, SOUND_SE, SOUND_EXIT };
enum { RESET_NO, RESET_YES, RESET_EXIT };

typedef struct {
    uint16_t w, h;
    const uint8_t *pixels;
} Picture;

static struct {
    uint8_t *data;              // config.bin
    uint8_t *screen;            // 256 x 192
    Picture pictures[NUM_PICTURES];
    uint16_t palette[256];      // as it is now, before a fade
    int page, sel[PAGE_LEAVE];
    int aim;                    // the type shown on the button page, not kept yet
    int shift, pulse;           // the strips, the chosen line
    int hold;                   // direction: frames held
    int steps;                  // volume: repeats in one go (0x801c2afc)
    int lit;                    // the arrow pressed: -1 left, 1 right
} op;

void options_apply(void)
{
    music_settings(settings.bgm, settings.mono);
    sound_settings(settings.se, settings.mono);
}

static int load(void)
{
    uint32_t size;
    op.data = asset_load("nitro:/menu/config.bin", &size);
    op.screen = aligned_alloc(32, 256 * 192);
    if (!op.data || !op.screen || size < 518 || *(const uint32_t *)op.data != OPTIONS_MAGIC)
        return 0;
    const uint8_t *p = op.data + 518, *end = op.data + size;
    if ((op.data[516] | op.data[517] << 8) != NUM_PICTURES)
        return 0;
    for (int k = 0; k < NUM_PICTURES; k++) {
        if (end - p < 4)
            return 0;
        Picture *q = &op.pictures[k];
        q->w = (uint16_t)(p[0] | p[1] << 8);
        q->h = (uint16_t)(p[2] | p[3] << 8);
        q->pixels = p + 4;
        if (end - q->pixels < q->w * q->h)
            return 0;
        p = q->pixels + q->w * q->h;
    }
    return 1;
}

static void unload(void)
{
    asset_free(op.data);
    free(op.screen);
    op.data = op.screen = NULL;
}

// ---------------------------------------------------------------- drawing
// base: 0 a picture (its own entries), else added to a text's levels
static void draw(int k, int x, int y, int base)
{
    const Picture *p = &op.pictures[k];
    for (int j = 0; j < p->h; j++) {
        if (y + j < 0 || y + j >= 192)
            continue;
        const uint8_t *in = p->pixels + j * p->w;
        uint8_t *out = op.screen + (y + j) * 256;
        for (int i = 0; i < p->w; i++)
            if (in[i] && x + i >= 0 && x + i < 256)
                out[x + i] = (uint8_t)(in[i] + base);
    }
}

static void text(int k, int x, int y, int colour) { draw(k, AT(x), AT(y), colour * LEVELS); }
static int line(int row) { return op.sel[op.page] == row ? C_CHOSEN : C_LINE; }

static void number(int v, int y)
{
    if (!v) {
        text(T_OFF, 207, y, C_NUMBER);
        return;
    }
    text(T_DIGITS + v % 10, 237, y, C_NUMBER); // 0x801c2498
    if (v >= 10)
        text(T_DIGITS + v / 10 % 10, 223, y, C_NUMBER);
    if (v >= 100)
        text(T_DIGITS + 1, 209, y, C_NUMBER);
}

static void arrows(int left, int right, int y, int active)
{
    draw(active && op.lit < 0 ? P_LEFT_LIT : P_LEFT, AT(left), AT(y), 0);
    draw(active && op.lit > 0 ? P_RIGHT_LIT : P_RIGHT, AT(right), AT(y), 0);
}

static void strips(void)
{
    for (int k = 0; k < 2; k++) {
        const Picture *p = &op.pictures[k ? P_BOTTOM : P_TOP];
        int from = k ? op.shift : STRIP_ROUND - op.shift; // the upper one runs to the right
        for (int j = 0; j < p->h; j++) {
            int y = (k ? AT(191) : 0) + j;
            if (y >= 192)
                break;
            for (int x = 0; x < 256; x++)
                op.screen[y * 256 + x] = p->pixels[j * p->w + (from + x) % STRIP_ROUND];
        }
    }
}

// The pages with a picture: into op.screen, its palette above the texts'. Files small enough
// (24 KB) to be read again at every change of the type.
static void backdrop(const char *name)
{
    char path[40];
    snprintf(path, sizeof(path), "nitro:/menu/config_%s.bin", name);
    BgHeader *bg = asset_load(path, NULL);
    if (bg && bg->magic == BG_MAGIC) {
        decompress(bg + 1, op.screen, LZ77);
        memcpy(op.palette + PICTURE_FIRST, bg->palette + PICTURE_FIRST, 2 * (256 - PICTURE_FIRST));
    }
    asset_free(bg);
}

static void draw_page(void)
{
    memset(op.screen, 0, 256 * 192);
    if (op.page == PAGE_BUTTON) {
        backdrop(op.aim == AIM_AUTO ? "auto" : "manual");
        int leaving = op.sel[PAGE_BUTTON];
        text(op.aim == AIM_AUTO ? T_TYPE_C : T_TYPE_A, 195, 20, leaving ? C_VALUE : C_CHOSEN);
        text(T_EXIT, 209, 37, leaving ? C_CHOSEN : C_LINE);
        arrows(181, 270, 20, 1);
        return;
    }
    if (op.page == PAGE_MONITOR) {
        backdrop("color");
        text(T_MONITOR, 75, 38, C_WHITE);
        text(T_EXIT, 250, 202, C_CHOSEN);
        return;
    }
    memcpy(op.palette + PICTURE_FIRST, op.data + 4 + 2 * PICTURE_FIRST, 2 * (256 - PICTURE_FIRST));
    draw(P_LOGO, AT(32), AT(72), 0);
    strips();
    if (op.page == PAGE_MAIN) {
        text(T_OPTION, 125, 51, C_WHITE);
        text(T_BUTTON, 37, 80, line(ROW_BUTTON));
        text(settings.aim == AIM_AUTO ? T_TYPE_C : T_TYPE_A, 206, 80, C_VALUE);
        text(T_SOUND, 37, 100, line(ROW_SOUND));
        text(settings.mono ? T_MONO : T_STEREO, settings.mono ? 176 : 210, 100, C_VALUE);
        text(T_MONITOR, 37, 120, line(ROW_MONITOR));
        text(T_RESET, 37, 140, line(ROW_RESET));
        text(T_EXIT, 37, 167, line(ROW_EXIT));
    } else if (op.page == PAGE_SOUND) {
        int sel = op.sel[PAGE_SOUND];
        text(T_SOUND, 128, 51, C_WHITE);
        text(T_STEREO, 37, 83, settings.mono ? C_LINE : sel == SOUND_OUTPUT ? C_CHOSEN : C_WHITE);
        text(T_MONO, 176, 83, !settings.mono ? C_LINE : sel == SOUND_OUTPUT ? C_CHOSEN : C_WHITE);
        text(T_BGM, 37, 108, line(SOUND_BGM));
        text(T_SE, 37, 131, line(SOUND_SE));
        arrows(192, 248, 108, sel == SOUND_BGM);
        arrows(192, 248, 131, sel == SOUND_SE);
        number(settings.bgm, 108);
        number(settings.se, 131);
        text(T_EXIT, 37, 167, line(SOUND_EXIT));
    } else {
        text(T_RESET, 131, 51, C_WHITE);
        text(T_ASK, 72, 94, C_WHITE);
        text(T_YES, 111, 122, line(RESET_YES));
        text(T_SLASH, 154, 122, C_WHITE);
        text(T_NO, 180, 122, line(RESET_NO));
        text(T_EXIT, 138, 167, line(RESET_EXIT));
    }
}

// The texts' colours: the PS1 tints them 707070a0-like and lets half of what is behind through
// (over black: half as bright); the chosen line is white, going down to half and up again.
static void text_colours(void)
{
    static const uint8_t rgb[NUM_COLOURS][3] = { { 14, 14, 16 }, { 11, 11, 16 }, { 31, 31, 31 },
                                                 { 11, 20, 11 }, { 31, 31, 31 } };
    int p = op.pulse < PULSE ? op.pulse : 2 * PULSE - op.pulse, bright = 32 - 16 * p / PULSE;
    for (int c = 0; c < NUM_COLOURS; c++)
        for (int l = 1; l <= LEVELS; l++) {
            int v[3];
            for (int k = 0; k < 3; k++)
                v[k] = rgb[c][k] * l / LEVELS * (c == C_CHOSEN ? bright : 32) / 32;
            op.palette[c * LEVELS + l] = (uint16_t)(v[0] | v[1] << 5 | v[2] << 10);
        }
}

// Everything to the screen, just after the vblank; level 0 black .. 16. keep: the strips stay lit.
static void show(int level, int keep)
{
    static uint16_t pal[256];
    text_colours();
    for (int i = 0; i < 256; i++) {
        int c = op.palette[i], l = keep && i >= PICTURE_FIRST && i < LOGO_FIRST ? 16 : level;
        pal[i] = (uint16_t)(((c & 31) * l >> 4) | ((c >> 5 & 31) * l >> 4) << 5 | ((c >> 10 & 31) * l >> 4) << 10);
    }
    menu_overlay(op.screen, pal);
}

static int has_strips(int page) { return page == PAGE_MAIN || page == PAGE_SOUND || page == PAGE_RESET; }

// a frame's running strips and pulse; 1 PS1 pixel every other of its frames
static void run_on(void)
{
    static int frames;
    op.pulse = (op.pulse + 1) % (2 * PULSE);
    if (++frames >= 3) {
        frames = 0;
        op.shift = (op.shift + 1) % STRIP_ROUND;
        if (has_strips(op.page))
            strips();
    }
}

static void fade(int in, int frames, int keep, void (*frame_fn)(void))
{
    for (int k = 1; k <= frames; k++) {
        frame_fn();
        show((in ? k : frames - k) * 16 / frames, keep);
        run_on();
    }
}

// ---------------------------------------------------------------- input
static void volume(uint8_t *v, int dir)
{
    int step = op.steps >= 10 ? 10 : 1, n = *v + dir * step;
    op.steps++;
    if (n >= 0 && n <= 100)
        game_menu_sound(4);
    *v = (uint8_t)(n < 0 ? 0 : n > 100 ? 100 : n);
    options_apply();
}

static void move(int to)
{
    if (to != op.sel[op.page]) {
        op.sel[op.page] = to;
        game_menu_sound(4);
    }
}

// keys: the direction buttons (repeating), A, B, SELECT. Returns the page to show. Sounds: 4 moves,
// 6 opens or says yes, 5 every way back (also A on BUTTON CONFIG. and MONITOR).
static int input(uint32_t keys, int *reset)
{
    int *sel = &op.sel[op.page], left = (keys & KEY_LEFT) != 0, right = (keys & KEY_RIGHT) != 0;
    int side = right - left;
    if (keys & KEY_SELECT) { // FUN_801bfb0c
        game_menu_sound(5);
        return PAGE_LEAVE;
    }
    if (keys & KEY_B) {
        game_menu_sound(5);
        return op.page == PAGE_MAIN ? PAGE_LEAVE : PAGE_MAIN;
    }
    switch (op.page) {
    case PAGE_MAIN:
        if (keys & KEY_A) {
            game_menu_sound(*sel == ROW_EXIT ? 5 : 6);
            if (*sel == ROW_EXIT)
                return PAGE_LEAVE;
            int page = PAGE_BUTTON + *sel;
            op.aim = settings.aim;
            op.sel[page] = 0;
            return page;
        }
        if ((keys & KEY_UP) && *sel > 0)
            move(*sel - 1);
        else if ((keys & KEY_DOWN) && *sel < ROW_EXIT)
            move(*sel + 1);
        break;
    case PAGE_BUTTON:
        if (keys & KEY_A) {
            settings.aim = (uint8_t)op.aim;
            game_menu_sound(5);
            return PAGE_MAIN;
        }
        if (keys & (KEY_UP | KEY_DOWN))
            move((keys & KEY_DOWN) != 0);
        else if (side && !*sel) {
            op.aim = op.aim == AIM_AUTO ? AIM_MANUAL : AIM_AUTO;
            game_menu_sound(4);
        }
        break;
    case PAGE_SOUND:
        if ((keys & KEY_A) && *sel == SOUND_EXIT) {
            game_menu_sound(5);
            return PAGE_MAIN;
        }
        if ((keys & KEY_UP) && *sel > 0) {
            move(*sel - 1);
        } else if ((keys & KEY_DOWN) && *sel < SOUND_EXIT) {
            move(*sel + 1);
        } else if (side && *sel == SOUND_OUTPUT) {
            settings.mono ^= 1;
            options_apply();
            game_menu_sound(4);
        } else if (side && *sel != SOUND_EXIT) {
            volume(*sel == SOUND_BGM ? &settings.bgm : &settings.se, side);
        }
        break;
    case PAGE_MONITOR:
        if (keys & KEY_A) {
            game_menu_sound(5);
            return PAGE_MAIN;
        }
        break;
    case PAGE_RESET:
        if (keys & KEY_A) {
            *reset = *sel == RESET_YES;
            game_menu_sound(*reset ? 6 : 5);
            return *reset ? PAGE_LEAVE : PAGE_MAIN;
        }
        if (keys & KEY_DOWN)
            move(RESET_EXIT);
        else if ((keys & KEY_UP) && *sel == RESET_EXIT)
            move(RESET_NO);
        else if (side && *sel != RESET_EXIT)
            move(left ? RESET_YES : RESET_NO);
        break;
    }
    return op.page;
}

// A touch as the buttons it stands for: on a line the cursor goes there and it is chosen, on the
// values left and right. first: just touched (the values repeat while it is held).
static uint32_t touched(int x, int y, int first)
{
    int row = -1;
    switch (op.page) {
    case PAGE_MAIN:
        row = y >= AT(76) && y < AT(156) ? (y - AT(76)) / AT(20) : y >= AT(160) && y < AT(185) ? ROW_EXIT : -1;
        break;
    case PAGE_BUTTON:
        if (first && y < AT(35) && x >= AT(170)) {
            op.sel[PAGE_BUTTON] = 0;
            return x < AT(232) ? KEY_LEFT : KEY_RIGHT;
        }
        row = y >= AT(35) && y < AT(56) && x >= AT(170) ? 1 : -1;
        break;
    case PAGE_SOUND:
        row = y >= AT(76) && y < AT(102) ? SOUND_OUTPUT : y >= AT(102) && y < AT(126) ? SOUND_BGM
              : y >= AT(126) && y < AT(150) ? SOUND_SE : y >= AT(160) && y < AT(185) ? SOUND_EXIT : -1;
        if (row == SOUND_BGM || row == SOUND_SE) {
            if (first)
                move(row);
            return row != op.sel[PAGE_SOUND] || x < AT(180) ? 0 : x < AT(230) ? KEY_LEFT : KEY_RIGHT;
        }
        if (row == SOUND_OUTPUT) {
            if (!first)
                return 0;
            move(row);
            return settings.mono == (x >= AT(150)) ? 0 : KEY_RIGHT;
        }
        break;
    case PAGE_MONITOR:
        return first ? KEY_A : 0;
    case PAGE_RESET:
        row = y >= AT(115) && y < AT(140) ? (x < AT(158) ? RESET_YES : RESET_NO)
              : y >= AT(160) && y < AT(185) ? RESET_EXIT : -1;
        break;
    }
    if (!first || row < 0)
        return 0;
    op.sel[op.page] = row;
    return KEY_A;
}

int options_run(void (*frame_fn)(void))
{
    const uint32_t pad = KEY_UP | KEY_DOWN | KEY_LEFT | KEY_RIGHT;
    memset(&op, 0, sizeof(op));
    if (!load()) { // no memory left just now
        unload();
        game_menu_sound(7);
        return 0;
    }
    memcpy(op.palette, op.data + 4, sizeof(op.palette));
    int reset = 0;
    draw_page();
    fade(1, FADE_OPEN, 0, frame_fn);
    for (;;) {
        frame_fn();
        show(16, 0);
        run_on();
        scanKeys();
        uint32_t down = keysDown(), held = keysHeld(), keys = down & (KEY_A | KEY_B | KEY_SELECT);
        // the directions and a touch repeat
        int moving = (held & (pad | KEY_TOUCH)) != 0;
        if (!moving) {
            op.steps = 0;
            op.hold = 0;
        } else if (down & (pad | KEY_TOUCH)) {
            op.steps = 0;
            op.hold = REPEAT_FIRST;
        } else if (--op.hold > 0) {
            moving = 0;
        } else {
            op.hold = REPEAT_NEXT;
        }
        if (moving) {
            keys |= held & pad;
            if (held & KEY_TOUCH) {
                touchPosition t;
                touchRead(&t);
                keys |= touched(t.px, t.py, (down & KEY_TOUCH) != 0);
            }
        }
        int lit = (keys & KEY_LEFT) ? -1 : (keys & KEY_RIGHT) ? 1 : op.hold ? op.lit : 0;
        int redraw = moving || lit != op.lit;
        op.lit = lit;
        int page = keys ? input(keys, &reset) : op.page;
        if (page != op.page) {
            int keep = page != PAGE_LEAVE && has_strips(page) && has_strips(op.page);
            int frames = page == PAGE_LEAVE ? FADE_OPEN : FADE_PAGE;
            fade(0, frames, keep, frame_fn);
            if (page == PAGE_LEAVE)
                break;
            op.page = page;
            op.pulse = op.lit = op.steps = 0;
            draw_page();
            fade(1, frames, keep, frame_fn);
        } else if (redraw) {
            op.pulse = 0;
            draw_page();
        }
    }
    unload();
    settings_write();
    menu_overlay_end();
    return reset;
}
