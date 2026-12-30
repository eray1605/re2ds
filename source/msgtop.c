// re2ds - the messages on the game's (lower) screen (see msgtop.h). Eight 64 x 32
// sprites (16 colours, VRAM F, OAM 2-9) cover the bottom 256 x 64 of the
// picture; the text is drawn into a 4 bpp buffer and copied as tiles.
#include <nds.h>
#include <string.h>

#include "assets.h"
#include "msgtop.h"

#define BUF_W 256
#define BUF_H 64
#define FIRST_OAM 2
#define SPRITES 8
#define PALETTE 1                // sprite palette slot
#define LEFT 8
#define WRAP 248
#define LINE_GAP 2
#define HIGHLIGHT 7              // + shade: the green colours
#define SHADOW 15

static const uint8_t *font;
static int font_h, font_n;
static const uint8_t *glyph_at[128];
static uint8_t glyph_w[128];
static u16 *gfx[SPRITES];
static uint8_t buf[BUF_H][BUF_W];     // one colour index a pixel
static int shown;

// the PS1's answers (count, words: 0x80096394, 0x8009a374)
#define MAX_ANSWERS 6
static const struct { int8_t n, cancel; const char *words[MAX_ANSWERS]; } answers[] = {
    { 2, 1, { "YES", "NO" } },
    { 3, 2, { "Left", "Right", "No" } },            // the shelf of 112
    { 6, -1, { "1", "2", "3", "4", "5", "6" } },    // the safe of 20B
    { 2, -1, { "Up", "Down" } },                    // the switches of 213
    { 3, 2, { "Left", "Right", "Cancel" } },        // the clothes of 208
    { 3, 1, { "Yes", "No", "Original" } },
    { 2, -1, { "Machine Gun", "Side Pack" } },      // the locker of 214
};
#define KINDS ((int)(sizeof(answers) / sizeof(answers[0])))
static struct { int16_t x, y, w, h; } button[MAX_ANSWERS]; // in buf
static int buttons;
static int lever_x = -1, lever_y;
#define LEVER_W 18
#define LEVER_H 26
#define TOP (192 - BUF_H)        // buf's place on the screen

int msgtop_answers(int kind) { return kind >= 0 && kind < KINDS ? answers[kind].n : 0; }
int msgtop_cancel(int kind) { return kind >= 0 && kind < KINDS ? answers[kind].cancel : -1; }
void msgtop_lever(int x, int y) { lever_x = x, lever_y = y; }

int msgtop_touched(int x, int y)
{
    for (int k = 0; k < buttons; k++)
        if (x >= button[k].x && x < button[k].x + button[k].w && y - TOP >= button[k].y &&
            y - TOP < button[k].y + button[k].h)
            return k;
    return -1;
}

void msgtop_init(void)
{
    font = asset_load("nitro:/menu/font.bin", NULL);
    if (!font || memcmp(font, "RFN1", 4)) {
        asset_free((void *)font);
        font = NULL;
        return;
    }
    font_h = font[4];
    font_n = font[5];
    const uint8_t *p = font + 6;
    for (int i = 0; i < font_n; i++) {
        int c = p[0], w = p[1];
        if (c < 128) {
            glyph_at[c] = p + 2;
            glyph_w[c] = w;
        }
        p += 2 + w * font_h;
    }
    for (int s = 0; s < SPRITES; s++)
        gfx[s] = oamAllocateGfx(&oamMain, SpriteSize_64x32, SpriteColorFormat_16Color);
    // shades 1-7 dark to white, 8-14 the same in green, 15 the shadow
    for (int k = 1; k <= 7; k++) {
        int v = 2 + (k - 1) * 29 / 6;
        SPRITE_PALETTE[PALETTE * 16 + k] = RGB15(v, v, v);
        SPRITE_PALETTE[PALETTE * 16 + HIGHLIGHT + k] = RGB15(v / 3, v, v / 3);
    }
    SPRITE_PALETTE[PALETTE * 16 + SHADOW] = RGB15(0, 0, 0);
}

const uint8_t *msgtop_glyph(int c, int *w, int *h)
{
    if (!font || c <= 0 || c >= 128 || !glyph_at[c])
        return NULL;
    *w = glyph_w[c];
    *h = font_h;
    return glyph_at[c];
}

static int char_width(int c)
{
    return c > 0 && c < 128 && glyph_at[c] ? glyph_w[c] + 1 : 0;
}

static void put(int c, int x, int y, int hl)
{
    if (c <= 0 || c >= 128 || !glyph_at[c])
        return;
    const uint8_t *g = glyph_at[c];
    int w = glyph_w[c];
    for (int pass = 0; pass < 2; pass++) // the shadow first, one pixel down and right
        for (int j = 0; j < font_h; j++)
            for (int i = 0; i < w; i++) {
                int v = g[j * w + i];
                int px = x + i + (pass ? 0 : 1), py = y + j + (pass ? 0 : 1);
                if (!v || px < 0 || px >= BUF_W || py < 0 || py >= BUF_H)
                    continue;
                buf[py][px] = pass ? (hl ? HIGHLIGHT + v : v) : SHADOW;
            }
}

// the width of the word starting at s (to a space, a new line or the end)
static int word_width(const char *s, const char *end)
{
    int w = 0;
    for (; s < end && *s != ' ' && *s != '\n'; s++)
        w += char_width((unsigned char)*s);
    return w;
}

static void upload(void)
{
    // 64 x 32 sprites, 1D: 8 x 4 tiles of 8 x 8, 32 bytes each
    static u32 tiles[64 * 32 / 8];
    for (int s = 0; s < SPRITES; s++) {
        int sx = (s % 4) * 64, sy = (s / 4) * 32;
        u32 *t = tiles;
        for (int ty = 0; ty < 4; ty++)
            for (int tx = 0; tx < 8; tx++)
                for (int y = 0; y < 8; y++) {
                    const uint8_t *row = &buf[sy + ty * 8 + y][sx + tx * 8];
                    u32 v = 0;
                    for (int x = 0; x < 8; x++)
                        v |= (u32)(row[x] & 15) << (4 * x);
                    *t++ = v;
                }
        DC_FlushRange(tiles, sizeof(tiles));
        dmaCopy(tiles, gfx[s], sizeof(tiles));
    }
}

// the width of a laid-out line, without the trailing spaces
static int line_width(const char *s, const char *e)
{
    while (e > s && e[-1] == ' ')
        e--;
    int w = 0;
    for (; s < e; s++) {
        int c = (unsigned char)*s;
        if (c >= 0x20)
            w += char_width(c) ? char_width(c) : 4;
    }
    return w;
}

#define MAX_LINES 8

static void box(int x, int y, int w, int h, int c, int fill)
{
    for (int j = y; j < y + h; j++)
        for (int i = x; i < x + w; i++) {
            int edge = j < y + 2 || j >= y + h - 2 || i < x + 2 || i >= x + w - 2;
            if (i >= 0 && i < BUF_W && j >= 0 && j < BUF_H && (edge || fill))
                buf[j][i] = edge ? c : SHADOW;
        }
}

// where the buttons of a kind go: along the bottom, or beside the switch
static void place_buttons(int kind)
{
    int n = answers[kind].n, h = kind == MSG_DIGITS ? 38 : 26, w[MAX_ANSWERS], all = 0;
    int gap = n > 3 ? 4 : 8;
    for (int k = 0; k < n; k++) {
        int t = 0;
        for (const char *c = answers[kind].words[k]; *c; c++)
            t += char_width((unsigned char)*c) ? char_width((unsigned char)*c) : 4;
        w[k] = n > 3 ? 38 : t + 16 < 56 ? 56 : t + 16;
        all += w[k] + (k ? gap : 0);
    }
    int x = (BUF_W - all) / 2;
    for (int k = 0; k < n; k++) {
        button[k].x = x, button[k].y = BUF_H - h, button[k].w = w[k], button[k].h = h;
        x += w[k] + gap;
    }
    if (lever_x >= 0 && n == 2)
        for (int k = 0; k < 2; k++)
            button[k].x = k ? BUF_W - 4 - w[k] : 4, button[k].y = 1;
    buttons = n;
}

void msgtop_show(const char *s, const char *end, int kind, int answer)
{
    if (!font || !s)
        return;
    int choice = kind == MSG_YES_NO, lever = kind > 0 && lever_x >= 0;
    buttons = 0;
    if (kind > 0 && kind < KINDS)
        place_buttons(kind);
    memset(buf, 0, sizeof(buf));
    // lay out the lines first (new lines and word wrap), then draw each one
    // centred, as the PS1 centres its message lines
    const char *ls[MAX_LINES], *le[MAX_LINES];
    int n = 0, w = 0;
    ls[0] = s;
    for (const char *p = s; p < end && *p && n < MAX_LINES; p++) {
        int c = (unsigned char)*p;
        if (c == '\n') {
            le[n++] = p;
            if (n < MAX_LINES)
                ls[n] = p + 1;
            w = 0;
            continue;
        }
        if (c < 0x20)
            continue;
        if (c != ' ' && (p == s || p[-1] == ' ') && w > 0 && w + word_width(p, end) > WRAP - LEFT) {
            le[n++] = p;
            if (n >= MAX_LINES)
                break;
            ls[n] = p;
            w = 0;
        }
        w += char_width(c) ? char_width(c) : 4;
    }
    if (n < MAX_LINES) {
        const char *e = ls[n];
        while (e < end && *e)
            e++;
        le[n++] = e;
    }
    int foot = buttons && !lever ? button[0].h + 2 : 0; // under the text
    int line_h = font_h + LINE_GAP, room = (BUF_H - foot) / line_h;
    while (buttons && n > 1 && !line_width(ls[n - 1], le[n - 1])) // the PS1's empty lines before the answers
        n--;
    if (n + choice > room)
        n = room - choice;
    int y = BUF_H - foot - (n + choice) * line_h, hl = 0;
    for (int k = 0; k < n; k++, y += line_h) {
        int x = (BUF_W - line_width(ls[k], le[k])) / 2;
        for (const char *p = ls[k]; p < le[k]; p++) {
            int c = (unsigned char)*p;
            if (c == 0x01) {
                hl = !hl;
                continue;
            }
            if (c < 0x20)
                continue;
            put(c, x, y, hl);
            x += char_width(c) ? char_width(c) : 4;
        }
    }
    if (choice) {
        int yy = BUF_H - line_h;
        for (int k = 0; k < 2; k++) {
            int xx = k ? 168 : 64;
            for (const char *w = answers[MSG_YES_NO].words[k]; *w; w++) {
                put((unsigned char)*w, xx, yy, answer == k);
                xx += char_width((unsigned char)*w);
            }
        }
    }
    for (int k = 0; k < buttons; k++) {
        const char *t = answers[kind].words[k], *e = t + strlen(t);
        box(button[k].x, button[k].y, button[k].w, button[k].h, answer == k ? HIGHLIGHT + 7 : 4, 1);
        int xx = button[k].x + (button[k].w - line_width(t, e)) / 2, yy = button[k].y + (button[k].h - font_h) / 2;
        for (; t < e; t++) {
            put((unsigned char)*t, xx, yy, answer == k);
            xx += char_width((unsigned char)*t) ? char_width((unsigned char)*t) : 4;
        }
    }
    if (lever)
        box(lever_x - LEVER_W / 2, lever_y - TOP - LEVER_H / 2, LEVER_W, LEVER_H, HIGHLIGHT + 7, 0);
    upload();
    for (int k = 0; k < SPRITES; k++)
        oamSet(&oamMain, FIRST_OAM + k, (k % 4) * 64, 192 - BUF_H + (k / 4) * 32, 0, PALETTE, SpriteSize_64x32,
               SpriteColorFormat_16Color, gfx[k], -1, false, false, false, false, false);
    oamUpdate(&oamMain);
    shown = 1;
}

void msgtop_hide(void)
{
    if (!shown)
        return;
    for (int k = 0; k < SPRITES; k++)
        oamSetHidden(&oamMain, FIRST_OAM + k, true);
    oamUpdate(&oamMain);
    shown = 0;
}
