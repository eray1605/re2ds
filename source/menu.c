// re2ds - status screen (see menu.h).
//
// The game and the menus are on the lower screen (the main engine), the map on the upper one (the
// sub engine: BG3, an 8 bpp bitmap in VRAM H + I, exactly 256 x 192). A menu is drawn into a RAM
// copy, in the palette of the PS1 item icons, and sent over the room's picture when it changed
// (game_lower_menu, main.c). Its look is the upper screen's (menu_ground, menu_hud): the ground in
// the condition's colour, the PS1's message font. Who is played, the condition and the weapon in
// hand are up there, so the status screen has the things only.
#include <nds.h>
#include <stdio.h>
#include <string.h>

#include "assets.h"
#include "msgtop.h"
#include "menu.h"
#include "script.h"

#define ITEMS_MAGIC 0x31544952 // "RIT1"
#define ICON_W 40
#define ICON_H 30
#define PICTURES_MAGIC 0x31504952 // "RIP1"

enum { CMD_EQUIP, CMD_USE, CMD_CHECK, CMD_COMBINE, NUM_CMDS };
static const char *const cmd_names[NUM_CMDS] = { "Equip", "Use", "Check", "Combine" };

extern const u8 default_font_bin[];

static uint8_t fb[256 * 192];
static int dirty, bg = -1, debug_mode; // bg: the upper screen's bitmap
static int upper_dirty;                // the map has to be drawn again
static uint32_t last_inv;
static uint8_t *data;
static uint16_t *colours;              // the icons' palette, entries given up for the ground and the text
static uint8_t *icons;
static const uint16_t *name_offs;
static uint8_t *portrait;
static int portrait_w, portrait_h;
static const char *names;
static int num_icons, num_names;
static int focus, sel, row;            // row 0 = slots, 1 = commands
static int cmd_sel;
static const char *message;
static const char *msg_page;    // the page of the message on screen
static const char *msg_rest;    // where the next page starts, NULL: this is the last
static int msg_kind = -1;       // the last page asks: which answers (msgtop.h), -1 none
static int msg_answer;          // 0 yes, 1 no; or the number of the answer
static int lever_x = -1, lever_y, lever_from; // the switch asked about; where the pen took it, -1 not
static char info[96];                  // text box when no message is open
static int combine_from = -1;          // COMBINE picked on this slot: choosing the other
// menu/pictures.bin (tools/itps2ds.py): only the picture shown is read (the
// whole file, 787 KB, took the room a full room's models and sounds needed -
// room 207's zombies went silent, then unseen)
static uint8_t *picture_buf;
static int picture_loaded = -1;
static int num_pictures, picture_w, picture_h;
static int picture;                    // item whose picture covers the slots (0 = none)

// Menu sounds from CORE00 (PS1 bank 4): 4 the cursor, 5 back, 6 select (0x80065d00 the status
// screen's commands, the same in TITLE.BIN, CONFIG.BIN and MEM_CARD.BIN), 7 "no" (0x80066a80),
// 8 the long reload click.
enum { SND_CURSOR = 4, SND_BACK = 5, SND_SELECT = 6, SND_NO = 7, SND_RELOAD = 8 };
void game_menu_sound(int sound);
void game_lower_menu(int on);        // main.c: the lower screen is the menus' / the game's again
void game_player_heal(int item, int amount); // main.c: HP up, to the maximum
int game_player_max_hp(void);                // ... which it is
void game_item_use(int item);        // main.c: USEd at an item AOT (variable 2)

// ------------------------------------------------------------ drawing
#define GROUNDS 32
static uint8_t low_ground[GROUNDS];     // the lower palette's entries for menu_ground's shades
static uint8_t low_white[8], low_dim[8]; // for the font's shades 1-7: white, grey
static uint8_t low_off[8];              // ... what cannot be chosen
#define WHITE_EDGE (-1)

static void fill(int x, int y, int w, int h, int entry)
{
    for (int j = y; j < y + h && j < 192; j++)
        if (j >= 0)
            memset(fb + j * 256 + x, entry, (size_t)w);
    dirty = 1;
}

static void frame(int x, int y, int w, int h, int entry)
{
    fill(x, y, w, 1, entry);
    fill(x, y + h - 1, w, 1, entry);
    fill(x, y, 1, h, entry);
    fill(x + w - 1, y, 1, h, entry);
}

// a box: the ground's shades inside and of its edge (or WHITE_EDGE)
static void panel(int x, int y, int w, int h, int inside, int edge)
{
    fill(x, y, w, h, low_ground[inside]);
    frame(x, y, w, h, edge < 0 ? low_white[7] : low_ground[edge]);
}

// The PS1's message font, scale times as large, with a shadow, into rows of 256; the end's x.
static int font_draw(uint8_t *to, int rows, int x, int y, const char *s, const uint8_t *shade, int shadow, int scale)
{
    for (; *s; s++) {
        int w, h;
        const uint8_t *g = msgtop_glyph((uint8_t)*s, &w, &h);
        for (int pass = 0; g && pass < 2; pass++)
            for (int j = 0; j < h * scale; j++)
                for (int i = 0; i < w * scale; i++) {
                    int v = g[j / scale * w + i / scale], px = x + i + !pass, py = y + j + !pass;
                    if (v && px >= 0 && px < 256 && py >= 0 && py < rows)
                        to[py * 256 + px] = pass ? shade[v & 7] : (uint8_t)shadow;
                }
        x += (g ? w + 1 : 4) * scale;
    }
    return x;
}

static int font_width(const char *s, int len, int scale)
{
    int all = 0, w, h;
    for (int i = 0; i < len && s[i]; i++)
        all += (msgtop_glyph((uint8_t)s[i], &w, &h) ? w + 1 : 4) * scale;
    return all;
}

static int text_width(const char *s) { return font_width(s, 1 << 30, 1); }

static void text(int x, int y, const char *s, const uint8_t *shade)
{
    font_draw(fb, 192, x, y, s, shade, low_ground[0], 1);
    dirty = 1;
}

// lines of up to w dots, broken between words
#define LINE_H 12
static void text_lines(int x, int y, int w, int lines, const char *s, const uint8_t *shade)
{
    while (*s && lines--) {
        int len = 0, fits = 0;
        while (s[len] && s[len] != '\n' && font_width(s, len + 1, 1) <= w) {
            len++;
            if (!s[len] || s[len] == ' ' || s[len] == '\n')
                fits = len;
        }
        char line[64];
        if (fits)
            len = fits;
        if (!len)
            return;
        snprintf(line, sizeof(line), "%.*s", len, s);
        text(x, y, line, shade);
        y += LINE_H;
        s += len;
        while (*s == ' ' || *s == '\n')
            s++;
    }
}

// The whole screen anew: the ground, and across the top a dark line with a title (NULL: without) and the way out
#define HEAD_H 17
static void screen_ground(const char *title, int back)
{
    for (int y = 0; y < 192; y++)
        for (int x = 0; x < 256; x++) {
            int v = !title || y >= HEAD_H ? menu_ground(x, y) : y < HEAD_H - 1 ? menu_ground_dark(x, y) : MENU_GROUND + 31;
            fb[y * 256 + x] = low_ground[v - MENU_GROUND];
        }
    if (title)
        text(5, 3, title, low_white);
    if (back)
        text(251 - text_width("Back"), 3, "Back", low_dim);
    dirty = 1;
}

// The icons' palette has no entry to spare: the nearest colours become one until there are enough
// for the ground and the white of the text. icons and portrait follow, the pictures as they are read.
static uint8_t now_colour[256];
static void free_colours(void)
{
    uint8_t near[256], freed[GROUNDS + 7];
    int far[256], n = 0;
    for (int i = 0; i < 256; i++)
        now_colour[i] = (uint8_t)i, far[i] = -1;
    while (n < (int)sizeof(freed)) {
        int a = -1;
        for (int i = 0; i < 256; i++) {
            if (now_colour[i] != i)
                continue;
            if (far[i] < 0) { // its nearest one is not known (any more)
                far[i] = 1 << 30;
                for (int k = 0; k < 256; k++) {
                    int dr = (colours[i] & 31) - (colours[k] & 31), dg = (colours[i] >> 5 & 31) - (colours[k] >> 5 & 31),
                        db = (colours[i] >> 10 & 31) - (colours[k] >> 10 & 31), d = dr * dr + dg * dg + db * db;
                    if (k != i && now_colour[k] == k && d < far[i])
                        far[i] = d, near[i] = (uint8_t)k;
                }
            }
            if (a < 0 || far[i] < far[a])
                a = i;
        }
        int gone = near[a];
        freed[n++] = (uint8_t)gone;
        for (int i = 0; i < 256; i++) {
            if (now_colour[i] == gone)
                now_colour[i] = (uint8_t)a;
            if (near[i] == gone)
                far[i] = -1;
        }
    }
    for (int k = 0; k < GROUNDS; k++) {
        low_ground[k] = freed[k];
        colours[freed[k]] = RGB15(7 * (k + 1) / 32, 24 * (k + 1) / 32, 14 * (k + 1) / 32); // until menu_hud knows
    }
    for (int k = 1; k < 8; k++) {
        low_white[k] = freed[GROUNDS + k - 1];
        colours[low_white[k]] = RGB15(3 + k * 4, 3 + k * 4, 3 + k * 4);
        low_dim[k] = low_white[(k * 5 + 3) / 7];
        low_off[k] = low_ground[4 + k];
    }
}

// Message control codes kept by tools/rdt2json.py: '\f' a new page (the
// PS1 waits for a button, code 0xFD), '\v' a question (0xFB), a digit after it: which answers (msgtop.h).
// '\x01' switches to and back from the colour of names (the PS1's 0xF9 1 /
// 0xF9 0 around an item's name, 0xF8).
#define MSG_PAGE '\f'
#define MSG_CHOICE '\v'
#define MSG_NAME '\x01'
static int text_end(char c) { return !c || c == MSG_PAGE || c == MSG_CHOICE; }

// Where a message's page ends: lines of up to 30 characters, broken between words
static const char *page_end(const char *s, int lines)
{
    while (!text_end(*s) && lines--) {
        int len = 0, shown = 0, last_space = -1;
        while (!text_end(s[len]) && s[len] != '\n' && shown < 30) {
            if (s[len] == ' ')
                last_space = len;
            shown += s[len] != MSG_NAME;
            len++;
        }
        if (!text_end(s[len]) && s[len] != '\n' && last_space > 0)
            len = last_space;
        s += len;
        while (*s == ' ' || *s == '\n')
            s++;
    }
    return s;
}

static int icon_ground(int c)
{
    int r = colours[c] & 31, g = colours[c] >> 5 & 31, b = colours[c] >> 10 & 31;
    return b >= 4 && r * 3 <= b && g * 3 <= b;
}

// an icon (0 is the empty slot) without its dark blue ground
static void icon(int x, int y, int item)
{
    if (!icons || item < 1 || item >= num_icons)
        return;
    const uint8_t *p = icons + item * ICON_W * ICON_H;
    for (int j = 0; j < ICON_H; j++)
        for (int i = 0; i < ICON_W; i++, p++)
            if (!icon_ground(*p))
                fb[(y + j) * 256 + x + i] = *p;
    dirty = 1;
}

const char *item_name(int item)
{
    if (!names || item < 1 || item > num_names)
        return "";
    return names + name_offs[item - 1];
}

#define LARGE_RIGHT 0x56        // from a large weapon's icon to the one of its right half
static int shows_count(int item) { return item >= 0x02 && item <= 0x1F; } // 0x800a1dec, byte 2 is not 4

// The number at an item (FUN_8006e4d8): with a % where its byte 2 there has bit 7 (exactly the ones with
// 100 at most); the infinity sign for 0xFF, and for the gatling gun, endless in every game (0x800cc2c8)
static const char *count_text(int item, int count)
{
    static char n[8];
    if (count == ENDLESS || item == 0x12)
        return "\xEC";
    snprintf(n, sizeof(n), item_max(item) == 100 ? "%d%%" : "%d", count);
    return n;
}

static int is_weapon(int item) { return item >= 0x01 && item <= 0x13; }

// Leon's own item, in a box of its own (the PS1's slot 10, 0x800cc660): the
// status screen puts the lighter there while flag 3:0xa2 is set (0x80063fd8);
// Claire's is the lockpick (row 1 of table 0x800a12b4); Ada's is the film, Sherry's a picture (table 0x800a139c), Hunk's and To-fu's the G-virus (0x800a12b4)
#define SEL_SPECIAL INV_SLOTS
#define ITEM_LIGHTER 0x2F
#define ITEM_FILM 0x57
#define ITEM_LOCKPICK 0x30
#define ITEM_PICTURE 0x31
#define ITEM_G_VIRUS 0x52
static InvSlot special_slot;

static int special_item(void)
{
    if (game_player_type() == PLAYER_ADA)
        return ITEM_FILM;
    if (game_player_type() == PLAYER_HUNK || game_player_type() == PLAYER_TOFU)
        return ITEM_G_VIRUS;
    if (game_player_type() == PLAYER_SHERRY)
        return ITEM_PICTURE;
    if (game_claire())
        return ITEM_LOCKPICK;
    return flag_get(3, 0xA2) ? ITEM_LIGHTER : 0;
}

static InvSlot *slot_at(int i)
{
    if (i == SEL_SPECIAL) {
        special_slot.item = (uint8_t)special_item();
        special_slot.count = 0;
        return &special_slot;
    }
    return &inventory[i];
}

// two rows: of four, of five with the side pack; Leon's own item under the last column
#define SLOT_H 38
#define SLOTS_Y 22
#define INFO_Y 108
#define CMD_Y 154
#define CMD_H 30
static int slot_w(void) { return inventory_slots() / 2 > 4 ? 48 : 58; }

static void slot_pos(int i, int *x, int *y)
{
    int cols = inventory_slots() / 2, at = i == SEL_SPECIAL ? cols - 1 : i % cols;
    *x = cols > 4 ? 4 + at * 50 : 6 + at * 62;
    *y = i == SEL_SPECIAL ? INFO_Y : SLOTS_Y + (i / cols) * 42;
}

// A slot's box and picture; a large weapon's two halves beside each other are one box, drawn with
// the left one, its picture in the middle.
enum { SLOT_PLAIN, SLOT_AT, SLOT_CHOSEN, SLOT_PICKED }; // the cursor there; its commands open; the first of a pair
static void slot_box(int i, int x, int y, int w, int h, int next_x, int next_y, int state)
{
    static const int8_t inside[] = { 3, 9, 9, 16 }, edge[] = { 13, WHITE_EDGE, 31, 31 };
    const InvSlot *s = slot_at(i);
    int half = i == SEL_SPECIAL ? 0 : inventory_half(i), one = w, count = s->count, top = (h - ICON_H) / 2;
    if (half == 1 && next_y == y)
        w = next_x + one - x;
    panel(x, y, w, h, inside[state], edge[state]);
    if (w > one) {
        icon(x + w / 2 - ICON_W, y + top, s->item);
        icon(x + w / 2, y + top, s->item + LARGE_RIGHT);
    } else if (s->item) {
        icon(x + (w - ICON_W) / 2, y + top, half == 2 ? s->item + LARGE_RIGHT : s->item);
    }
    if (i != SEL_SPECIAL && s->item && inventory_left(i) == inventory_equipped && half != 2) { // in hand
        fill(x + 1, y + 1, 11, 13, low_ground[22]);
        text(x + 2, y + 2, "E", low_white);
    }
    if (half == 2)
        count = inventory[i - 1].count;
    if (shows_count(s->item) && !(half == 1 && w == one)) { // over two rows: with the right half
        const char *n = count_text(s->item, count);
        if (*n == '\xEC') { // not in the message font
            for (int j = 0; j < 8; j++)
                for (int k = 0; k < 16; k++)
                    if (default_font_bin[0xEC * 8 + j] >> (k / 2) & 1)
                        fb[(y + h - 11 + j) * 256 + x + w - 19 + k] = low_white[7];
        } else {
            text(x + w - 2 - text_width(n), y + h - 13, n, low_white);
        }
    }
}

// is this slot drawn with the one on its left?
static int joined(int i, void (*pos)(int, int *, int *))
{
    int x, y, left_y;
    if (i == SEL_SPECIAL || inventory_half(i) != 2)
        return 0;
    pos(i - 1, &x, &left_y);
    pos(i, &x, &y);
    return y == left_y;
}

static void draw_slot(int i)
{
    int x, y, nx = 0, ny = -1, own = inventory_left(i);
    if (joined(i, slot_pos))
        return;
    slot_pos(i, &x, &y);
    if (i + 1 < inventory_slots())
        slot_pos(i + 1, &nx, &ny);
    slot_box(i, x, y, slot_w(), SLOT_H, nx, ny, own == combine_from ? SLOT_PICKED
             : !focus || inventory_left(sel) != own ? SLOT_PLAIN : row == 0 ? SLOT_AT : SLOT_CHOSEN);
}

// large enough for the thumb; those that only buzz for this thing are dark
static void draw_commands(void)
{
    int item = slot_at(sel)->item;
    for (int k = 0; k < NUM_CMDS; k++) {
        int x = 6 + k * 62, at = focus && row == 1 && cmd_sel == k;
        int off = !item || (k == CMD_EQUIP && !is_weapon(item)) || (k == CMD_USE && item < 0x1E);
        panel(x, CMD_Y, 58, CMD_H, at ? 14 : 5, at ? WHITE_EDGE : off ? 10 : 20);
        text(x + (58 - text_width(cmd_names[k])) / 2, CMD_Y + 10, cmd_names[k], off ? low_off : low_white);
    }
}

// the thing's name, or what became of a command
static void draw_info(void)
{
    int x, y, w = 244;
    if (special_item()) {
        slot_pos(SEL_SPECIAL, &x, &y);
        w = x - 4 - 6;
    }
    panel(6, INFO_Y, w, SLOT_H, 2, 13);
    text_lines(12, INFO_Y + (font_width(info, 1 << 30, 1) > w - 12 ? 7 : 13), w - 12, 2, info, low_white);
}

static int last_hp = -9999;

// One heartbeat of the ECG, height (up = positive) at t of 0..period-1:
// baseline, P wave, QRS spike, T wave.
static int ecg_wave(int t)
{
    if (t >= 6 && t < 12)
        return (t < 9 ? t - 6 : 12 - t);          // P: small bump
    if (t == 15)
        return -2;                                 // Q
    if (t >= 16 && t < 19)
        return 4 + (t - 16) * 5;                   // R: steep up
    if (t >= 19 && t < 22)
        return 14 - (t - 19) * 8;                  // down through the line
    if (t == 22)
        return -6;                                 // S
    if (t == 23)
        return -2;
    if (t >= 28 && t < 38)
        return t < 33 ? (t - 28) / 2 + 1 : (38 - t) / 2; // T: wider bump
    return 0;
}

#define ECG_W 88

int game_player_poisoned(void); // main.c

// the PS1's item picture (ITPS.ITP), over the slots
static void draw_picture(void)
{
    if (!picture_buf || picture < 1 || picture >= num_pictures)
        return;
    if (picture_loaded != picture) {
        FILE *f = fopen("nitro:/menu/pictures.bin", "rb");
        long size = (long)picture_w * picture_h;
        int ok = f && fseek(f, 12 + picture * size, SEEK_SET) == 0 && fread(picture_buf, 1, (size_t)size, f) == (size_t)size;
        if (f)
            fclose(f);
        if (!ok)
            return;
        picture_loaded = picture;
        for (long k = 0; k < size; k++)
            picture_buf[k] = now_colour[picture_buf[k]];
    }
    int x = (256 - picture_w) / 2, y = SLOTS_Y + (2 * SLOT_H + 4 - picture_h) / 2;
    panel(x - 3, y - 3, picture_w + 6, picture_h + 6, 0, 26);
    const uint8_t *p = picture_buf;
    for (int j = 0; j < picture_h; j++)
        memcpy(fb + (y + j) * 256 + x, p + j * picture_w, picture_w);
}

static void draw_message(void);

// the way to the documents, in the head line
#define FILES_X 92
#define FILES_W 72
static const char files_name[] = "Files (L)";

int menu_files_touched(uint32_t down)
{
    touchPosition t;
    if (!focus || !(down & KEY_TOUCH))
        return 0;
    touchRead(&t);
    return t.py < HEAD_H && t.px >= FILES_X && t.px < FILES_X + FILES_W;
}

static void redraw(void)
{
    screen_ground("Items", focus && !message);
    if (focus && !message) {
        panel(FILES_X, 0, FILES_W, HEAD_H - 1, 7, 24);
        text(FILES_X + (FILES_W - text_width(files_name)) / 2, 3, files_name, low_white);
    }
    if (!picture_buf || !picture)
        for (int i = 0; i < inventory_slots(); i++)
            draw_slot(i);
    draw_picture();
    if (message) { // it lies along the bottom
        panel(0, INFO_Y, 256, 192 - INFO_Y, 1, 13);
        draw_message();
        return;
    }
    msgtop_hide();
    draw_info();
    if (special_item())
        draw_slot(SEL_SPECIAL);
    draw_commands();
}

static void show_screen(void)
{
    videoSetModeSub(MODE_5_2D);
    vramSetBankH(VRAM_H_SUB_BG);
    vramSetBankI(VRAM_I_SUB_BG_0x06208000);
    bg = bgInitSub(3, BgType_Bmp8, BgSize_B8_256x256, 0, 0);
    menu_upper_clear();
}

// The RAM copy to the lower screen, in the menu's colours
static void flush(void)
{
    if (!dirty)
        return;
    dirty = 0;
    game_lower_menu(1);
    if (data)
        memcpy(BG_PALETTE, colours, 512);
    DC_FlushRange(fb, sizeof(fb));
    dmaCopy(fb, BG_GFX, sizeof(fb));
}

// A menu over the game is done: the room again, unless the status screen is open under it
static void menu_closed(void)
{
    last_hp = -9999;
    if (!focus && !picture)
        game_lower_menu(0);
}

void menu_init(void)
{
    vramSetBankF(VRAM_F_MAIN_SPRITE); // the messages (msgtop.c)
    oamInit(&oamMain, SpriteMapping_1D_32, false);
    msgtop_init();
    uint32_t size;
    data = asset_load("nitro:/menu/items.bin", &size);
    if (data && *(uint32_t *)data == ITEMS_MAGIC) {
        num_icons = *(uint16_t *)(data + 4);
        num_names = *(uint16_t *)(data + 6);
        colours = (uint16_t *)(data + 20);
        icons = data + 20 + 512;
        const uint16_t *p = (const uint16_t *)(icons + num_icons * ICON_W * ICON_H);
        portrait_w = p[0];
        portrait_h = p[1];
        portrait = (uint8_t *)(p + 2);
        name_offs = (const uint16_t *)(portrait + 6 * portrait_w * portrait_h); // Leon's, Ada's, Hunk's, To-fu's, Claire's, Sherry's
        names = (const char *)(name_offs + num_names);
        free_colours();
        for (int k = 0; k < num_icons * ICON_W * ICON_H; k++)
            icons[k] = now_colour[icons[k]];
        for (int k = 0; k < 6 * portrait_w * portrait_h; k++)
            portrait[k] = now_colour[portrait[k]];
    }
    FILE *pf = fopen("nitro:/menu/pictures.bin", "rb");
    uint8_t head[12];
    if (pf && fread(head, 1, sizeof(head), pf) == sizeof(head) && *(uint32_t *)head == PICTURES_MAGIC) {
        num_pictures = *(uint16_t *)(head + 4);
        picture_w = *(uint16_t *)(head + 6);
        picture_h = *(uint16_t *)(head + 8);
        picture_buf = malloc((size_t)picture_w * picture_h);
    }
    if (pf)
        fclose(pf);
    show_screen();
}

void menu_debug(int on)
{
    debug_mode = on;
    if (on) {
        videoSetModeSub(MODE_0_2D);
        vramSetBankH(VRAM_H_SUB_BG);
        consoleInit(NULL, 0, BgType_Text4bpp, BgSize_T_256x256, 4, 0, false, true);
        consoleClear();
    } else {
        show_screen();
    }
}

int menu_debug_on(void) { return debug_mode; }

void menu_message_lever(int x, int y)
{
    lever_x = x, lever_y = y;
    lever_from = -1;
    msgtop_lever(x, y);
    if (message && x >= 0) // comes after the message was drawn
        draw_message();
}

void menu_message(const char *t)
{
    message = t;
    msg_page = t;
    msg_answer = 0;
    menu_message_lever(-1, 0);
    last_hp = -9999; // redraw
    if (t)
        draw_message();
}

// The page of the message: the rest of a page that does not fit (4 lines)
// comes as the next one. A question shows YES / NO under its last page.
static void draw_message(void)
{
    const char *end = page_end(msg_page, 4);
    msg_kind = -1;
    msg_rest = NULL;
    if (*end == MSG_PAGE)
        msg_rest = end + 1;
    else if (*end && *end != MSG_CHOICE)
        msg_rest = end; // did not fit
    else if (*end == MSG_CHOICE) {
        end = page_end(msg_page, 3); // three lines and the answers
        if (*end != MSG_CHOICE) { // three lines now, the rest with the answers next
            msg_rest = end;
            return;
        }
        msg_kind = end[1] >= '1' && end[1] <= '6' ? end[1] - '0' : MSG_YES_NO;
    }
    // The page is sprites over the game's screen, as the PS1 shows it (msgtop.c).
    msgtop_show(msg_page, end, msg_kind, msg_answer);
    if (msg_rest)
        while (*msg_rest == ' ' || *msg_rest == '\n')
            msg_rest++;
}

int menu_message_open(void) { return message != NULL; }

// ---------------------------------------------------------------- choices
#define CHOICE_Y 58                    // first line
#define CHOICE_H 13                    // line height
#define CHOICE_ROWS 10
static int choice_top;                 // the first line shown

static void scroll_bar(int x, int y, int h, int top, int rows, int count)
{
    if (count <= rows)
        return;
    fill(x, y, 2, h, low_ground[8]);
    fill(x, y + h * top / count, 2, h * rows / count, low_ground[31]);
}

static void draw_choice(const char *title, const char *const *lines, int count, int sel)
{
    if (sel < choice_top)
        choice_top = sel;
    if (sel >= choice_top + CHOICE_ROWS)
        choice_top = sel - CHOICE_ROWS + 1;
    screen_ground(NULL, 0);
    panel(4, 4, 248, 46, 1, 31);
    text_lines(12, 10, 232, 3, title, low_white);
    panel(4, CHOICE_Y - 5, 248, CHOICE_ROWS * CHOICE_H + 6, 2, 13);
    for (int i = choice_top; i < count && i < choice_top + CHOICE_ROWS; i++) {
        int y = CHOICE_Y + (i - choice_top) * CHOICE_H;
        if (i == sel)
            fill(6, y - 1, 240, CHOICE_H, low_ground[14]);
        text(12, y, lines[i], i == sel ? low_white : low_dim);
    }
    scroll_bar(248, CHOICE_Y - 2, CHOICE_ROWS * CHOICE_H, choice_top, CHOICE_ROWS, count);
}

int menu_choose(const char *title, const char *const *lines, int count, int start, int can_cancel,
                void (*frame_fn)(void))
{
    int sel = start < 0 || start >= count ? 0 : start, answer = -2;
    choice_top = 0;
    draw_choice(title, lines, count, sel);
    while (answer == -2) {
        scanKeys();
        uint32_t down = keysDown();
        int moved = 0;
        if (down & KEY_UP)
            sel = (sel + count - 1) % count, moved = 1;
        if (down & KEY_DOWN)
            sel = (sel + 1) % count, moved = 1;
        if (down & KEY_TOUCH) {
            touchPosition t;
            touchRead(&t);
            int r = (t.py - CHOICE_Y + 2) / CHOICE_H, i = choice_top + r;
            if (t.py >= CHOICE_Y - 2 && r < CHOICE_ROWS && i < count) {
                sel = i;
                answer = i;
            }
        }
        if (down & KEY_A)
            answer = sel;
        if ((down & KEY_B) && can_cancel)
            answer = -1;
        if (moved)
            game_menu_sound(SND_CURSOR);
        if (answer >= 0)
            game_menu_sound(SND_SELECT);
        else if (answer == -1)
            game_menu_sound(SND_BACK);
        draw_choice(title, lines, count, sel);
        flush();
        frame_fn();
    }
    menu_closed();
    return answer;
}

// ---------------------------------------------------------------- item box
// Left Leon's slots (2 x 4, 2 x 5 with the side pack), right the box as a scrolling list. A picks an
// item (red), A on another slot swaps the two (inventory_exchange: ammunition fills up, the
// slots close up); B drops the pick or closes.
#define BOX_INV_X 4
#define BOX_INV_Y 21
#define BOX_LIST_X 114
#define BOX_LIST_Y 24
#define BOX_ROW_H 13
#define BOX_ROWS 11

// five rows are lower, to end above the item's name
static int box_inv_h(void) { return inventory_slots() > INV_PLAIN ? 31 : 36; }

static void box_inv_pos(int i, int *x, int *y)
{
    *x = BOX_INV_X + (i % 2) * 52;
    *y = BOX_INV_Y + (i / 2) * (box_inv_h() + (inventory_slots() > INV_PLAIN ? 0 : 3));
}

static const char *box_note;             // instead of the item's name

static void draw_item_box(const InvSlot *box, int box_slots, int side, int inv_sel, int box_sel, int top,
                          int pick_side, int pick)
{
    screen_ground("Item Box", 1);
    for (int i = 0; i < inventory_slots(); i++) {
        int x, y, nx = 0, ny = -1, own = inventory_left(i);
        if (joined(i, box_inv_pos))
            continue;
        box_inv_pos(i, &x, &y);
        if (i + 1 < inventory_slots())
            box_inv_pos(i + 1, &nx, &ny);
        slot_box(i, x, y, 48, box_inv_h(), nx, ny, pick_side == 0 && pick == own ? SLOT_PICKED
                 : side == 0 && inventory_left(inv_sel) == own ? SLOT_AT : SLOT_PLAIN);
    }
    const int right = 246;
    panel(BOX_LIST_X - 6, BOX_LIST_Y - 3, 256 - BOX_LIST_X + 2, BOX_ROWS * BOX_ROW_H + 5, 2, 13);
    for (int r = 0; r < BOX_ROWS && top + r < box_slots; r++) {
        int i = top + r, y = BOX_LIST_Y + r * BOX_ROW_H, picked = pick_side == 1 && pick == i;
        if (picked || (side == 1 && box_sel == i))
            fill(BOX_LIST_X - 4, y - 1, right - BOX_LIST_X + 6, BOX_ROW_H, low_ground[picked ? 22 : 13]);
        if (!box[i].item) {
            text(BOX_LIST_X, y, "-", low_off);
            continue;
        }
        const char *n = shows_count(box[i].item) ? count_text(box[i].item, box[i].count) : "";
        if (*n == '\xEC')
            n = "--";
        int len = 0, room = right - BOX_LIST_X - (*n ? text_width(n) + 4 : 0);
        char name[32];
        snprintf(name, sizeof(name), "%s", item_name(box[i].item));
        while (name[len] && font_width(name, len + 1, 1) <= room)
            len++;
        name[len] = 0;
        text(BOX_LIST_X, y, name, low_white);
        text(right - text_width(n), y, n, low_white);
    }
    scroll_bar(right + 4, BOX_LIST_Y, BOX_ROWS * BOX_ROW_H, top, BOX_ROWS, box_slots);
    // the full name of the slot under the cursor
    const InvSlot *cur = side == 0 ? &inventory[inv_sel] : &box[box_sel];
    if (box_note || cur->item)
        text(6, 179, box_note ? box_note : item_name(cur->item), low_white);
}

void menu_item_box(InvSlot *box, int box_slots, void (*frame_fn)(void))
{
    int side = 0, inv_sel = 0, box_sel = 0, top = 0, pick_side = -1, pick = -1, done = 0;
    const int slots = inventory_slots();
    while (!done) {
        scanKeys();
        uint32_t down = keysDown();
        int moved = 0, act = 0;
        if (down)
            box_note = NULL;
        if (down & (KEY_LEFT | KEY_RIGHT)) {
            if (side == 0 && (down & KEY_RIGHT) && inv_sel % 2 == 0 && inventory_half(inv_sel) != 1)
                inv_sel++;
            else if (side == 0 && (down & KEY_RIGHT))
                side = 1;
            else if (side == 1 && (down & KEY_LEFT))
                side = 0;
            else if (side == 0 && (down & KEY_LEFT) && inv_sel % 2 == 1 && inventory_half(inv_sel) != 2)
                inv_sel--;
            moved = 1;
        }
        if (down & KEY_UP) {
            if (side == 0)
                inv_sel = (inv_sel + slots - 2) % slots;
            else
                box_sel = (box_sel + box_slots - 1) % box_slots;
            moved = 1;
        }
        if (down & KEY_DOWN) {
            if (side == 0)
                inv_sel = (inv_sel + 2) % slots;
            else
                box_sel = (box_sel + 1) % box_slots;
            moved = 1;
        }
        if (down & KEY_TOUCH) {
            touchPosition t;
            touchRead(&t);
            if (t.py < HEAD_H)
                down = KEY_B; // "Back"
            for (int i = 0; i < slots; i++) {
                int x, y;
                box_inv_pos(i, &x, &y);
                if (t.px >= x && t.px < x + 48 && t.py >= y && t.py < y + box_inv_h()) {
                    side = 0;
                    inv_sel = i;
                    act = 1;
                }
            }
            int r = (t.py - BOX_LIST_Y) / BOX_ROW_H;
            if (t.px >= BOX_LIST_X - 4 && t.py >= BOX_LIST_Y && r < BOX_ROWS && top + r < box_slots) {
                side = 1;
                box_sel = top + r;
                act = 1;
            }
        }
        if (box_sel < top)
            top = box_sel;
        if (box_sel >= top + BOX_ROWS)
            top = box_sel - BOX_ROWS + 1;
        if (down & KEY_A)
            act = 1;
        if (act) {
            int cur = side == 0 ? inventory_left(inv_sel) : box_sel;
            if (pick < 0) {
                const InvSlot *s = side == 0 ? &inventory[cur] : &box[cur];
                if (s->item) {
                    pick_side = side;
                    pick = cur;
                    game_menu_sound(SND_SELECT);
                } else {
                    game_menu_sound(SND_NO);
                }
            } else if (pick_side == side && pick == cur) {
                pick = pick_side = -1; // the same slot again: drop the pick
                game_menu_sound(SND_BACK);
            } else {
                int ok = 1;
                if (pick_side != side) {
                    ok = inventory_exchange(side == 0 ? cur : pick, &box[side == 0 ? pick : cur]);
                    if (!ok) // 0x80098c71 for a large weapon, 0x80098c1e
                        box_note = item_large(box[side == 0 ? pick : cur].item) ? "You need two item spaces."
                                                                               : "You can't carry any more.";
                } else if (side == 0) { // the large weapons stay in front
                    InvSlot *a = &inventory[pick], *b = &inventory[cur], tmp = *a;
                    ok = b->item && !item_large(a->item) && !item_large(b->item);
                    if (ok) {
                        *a = *b;
                        *b = tmp;
                        inventory_equipped = inventory_equipped == pick ? cur
                                           : inventory_equipped == cur ? pick : inventory_equipped;
                    }
                } else {
                    InvSlot tmp = box[pick];
                    box[pick] = box[cur];
                    box[cur] = tmp;
                }
                pick = pick_side = -1;
                game_menu_sound(ok ? SND_SELECT : SND_NO);
            }
        } else if (down & KEY_B) {
            if (pick >= 0) {
                pick = pick_side = -1;
            } else {
                done = 1;
            }
            game_menu_sound(SND_BACK);
        } else if (moved) {
            game_menu_sound(SND_CURSOR);
        }
        draw_item_box(box, box_slots, side, inv_sel, box_sel, top, pick_side, pick);
        flush();
        frame_fn();
    }
    last_inv = ~0u;
    menu_closed();
}

void menu_overlay(const uint8_t *pixels, const uint16_t *palette)
{
    game_lower_menu(1);
    if (palette)
        memcpy(BG_PALETTE, palette, 512);
    if (pixels) {
        DC_FlushRange(pixels, 256 * 192);
        dmaCopy(pixels, BG_GFX, 256 * 192);
    }
}

void menu_overlay_end(void) { menu_closed(); }

// The strip over the bottom of the map (menu_hud): its colours are entries HUD_PAL.. of the upper
// palette, taken from the menu's as its pictures need them (the map has the ones below, the
// subtitles 240 and 255)
#define HUD_PAL 66
static uint16_t hud_pal[240 - HUD_PAL] __attribute__((aligned(4))); // whole words: palette memory takes no bytes

void menu_upper(const uint8_t *pixels, const uint16_t *palette)
{
    if (debug_mode)
        return;
    if (palette) {
        memcpy(BG_PALETTE_SUB, palette, 512);
        memcpy(BG_PALETTE_SUB + HUD_PAL, hud_pal, sizeof(hud_pal));
    }
    if (pixels) {
        DC_FlushRange(pixels, 256 * 192);
        dmaCopy(pixels, bgGetGfxPtr(bg), 256 * 192);
    }
}

uint16_t *menu_upper_at(int x, int y)
{
    return debug_mode || bg < 0 ? NULL : bgGetGfxPtr(bg) + (y * 256 + x) / 2;
}

void menu_upper_clear(void)
{
    BG_PALETTE_SUB[0] = 0;
    if (bg >= 0)
        dmaFillWords(0, bgGetGfxPtr(bg), 256 * 192);
    upper_dirty = 1;
}

void menu_picture(int item)
{
    picture = item;
    last_hp = -9999;
}

void menu_focus(int on)
{
    focus = on;
    row = 0;
    last_hp = -9999;
}

int menu_has_focus(void) { return focus; }

// ------------------------------------------------------------ subtitles
// A box over the bottom of the upper screen, drawn with palette entries 240 (white) and 255
// (black): the map's palette (main.c) and the movies' blank screen set them.
#define SUB_H 44
#define SUB_WHITE 240
#define SUB_BLACK 255
static uint8_t sub_fb[256 * SUB_H] __attribute__((aligned(32)));
static const char *sub_shown;
static int sub_blank;           // a movie: the upper screen is black but for the subtitles

static void sub_render(const char *s)
{
    memset(sub_fb, SUB_BLACK, sizeof(sub_fb));
    for (int y = 3; *s && y + 8 <= SUB_H; y += 10) {
        int len = 0, last_space = -1;
        while (s[len] && len < 30) {
            if (s[len] == ' ')
                last_space = len;
            len++;
        }
        if (s[len] && last_space > 0)
            len = last_space;
        int x = 8 + (30 - len) * 4; // centred
        for (int k = 0; k < len; k++, x += 8) {
            const u8 *g = default_font_bin + (uint8_t)s[k] * 8;
            for (int j = 0; j < 8; j++)
                for (int i = 0; i < 8; i++)
                    if (g[j] >> i & 1)
                        sub_fb[(y + j) * 256 + x + i] = SUB_WHITE;
        }
        s += len;
        while (*s == ' ')
            s++;
    }
}

void menu_subtitle(const char *t)
{
    if (debug_mode)
        t = NULL;
    if (t != sub_shown) {
        if (t) {
            sub_render(t);
        } else if (bg >= 0) { // gone: the map under it is drawn again
            dmaFillWords(0xFFFFFFFF, (uint8_t *)bgGetGfxPtr(bg) + MENU_SUB_Y * 256, sizeof(sub_fb));
            upper_dirty = 1;
        }
        sub_shown = t;
    }
    if (!t || bg < 0)
        return;
    DC_FlushRange(sub_fb, sizeof(sub_fb));
    dmaCopy(sub_fb, (uint8_t *)bgGetGfxPtr(bg) + MENU_SUB_Y * 256, sizeof(sub_fb));
}

// ------------------------------------------------------------ the upper screen's look
// As in Resident Evil: Deadly Silence the whole screen has the colour of the condition: it beats
// calmly, hard and fast in danger only, and flashes with a hit. The ground is 32 shades (MENU_GROUND) under the
// map; only their palette changes. Under the map a bar: who is played, the condition with its ECG,
// the weapon in hand and what is loaded (the PS1 has them on the status screen only). The bar is
// drawn in the subtitles' buffer: their box covers it while somebody speaks.
#define HUD_H (192 - MENU_HUD_Y)
#define HUD_STATE_X 50
#define HUD_WEAPON_X 146
#define HUD_COLOURS (MENU_GROUND - HUD_PAL) // of hud_pal for the pictures and the text
static uint8_t hud_of[256];     // the menu's colour -> the upper palette's entry, 0 none yet
static int hud_used;            // entries of hud_pal taken

int menu_ground(int x, int y)
{
    int dx = x - 128, dy = (y - 84) * 3 / 2, v = 100 - (dx * dx + dy * dy) / 260; // quarters of a shade
    if (!(x & 15) || !(y & 15))
        v += 14; // the grid
    v = v < 24 ? 24 : v;
    return MENU_GROUND + (v + ((x ^ y) & 1) * 2 + (y & 1)) / 4;
}

int menu_ground_dark(int x, int y) { return MENU_GROUND + (menu_ground(x, y) - MENU_GROUND) / 4; }

// the condition's colour, once a frame: level 0 fine, 1 caution, 2 danger
static void ground_palette(int level, int poison, int hp)
{
    static const uint8_t tint[4][3] = { { 7, 24, 14 }, { 29, 20, 3 }, { 30, 4, 4 }, { 20, 7, 27 } };
    static int beat, last = -1, flash;
    if (last >= 0 && hp < last)
        flash = 24;
    last = hp;
    beat += level == 2 ? 1100 : level ? 400 : 330; // strong in danger only
    if (flash)
        flash--;
    int depth = level == 2 ? 90 : 28;
    int light = 256 - depth + (depth * sinLerp((int16_t)beat) >> 12);
    const uint8_t *t = tint[poison ? 3 : level];
    for (int k = 0; k < 32; k++) {
        int c[3];
        for (int i = 0; i < 3; i++) {
            c[i] = t[i] * light * (k + 1) >> 13;
            c[i] += ((i ? 8 : 31) * (k + 8) / 40 - c[i]) * flash / 24;
            c[i] = c[i] < 0 ? 0 : c[i] > 31 ? 31 : c[i];
        }
        hud_pal[HUD_COLOURS + k] = RGB15(c[0], c[1], c[2]);
    }
    memcpy(BG_PALETTE_SUB + MENU_GROUND, hud_pal + HUD_COLOURS, 64);
}

static int hud_rgb(uint16_t v)
{
    int best = 0, best_d = 1 << 30;
    for (int i = 0; i < hud_used && best_d; i++) {
        int r = (hud_pal[i] & 31) - (v & 31), g = (hud_pal[i] >> 5 & 31) - (v >> 5 & 31),
            b = (hud_pal[i] >> 10 & 31) - (v >> 10 & 31), d = r * r + g * g + b * b;
        if (d < best_d) {
            best_d = d;
            best = i;
        }
    }
    if (best_d && hud_used < HUD_COLOURS) {
        best = hud_used++;
        hud_pal[best] = v;
    }
    return HUD_PAL + best;
}

static int hud_col(int c)
{
    if (!hud_of[c])
        hud_of[c] = (uint8_t)hud_rgb(colours[c] & 0x7FFF);
    return hud_of[c];
}

static uint8_t *hud_at(int x, int y) { return sub_fb + (MENU_HUD_Y - MENU_SUB_Y + y) * 256 + x; }

static void hud_text(int x, int y, const char *s, uint16_t rgb, int scale)
{
    uint8_t shade[8];
    for (int k = 1; k < 8; k++)
        shade[k] = (uint8_t)hud_rgb(RGB15((rgb & 31) * k / 7, (rgb >> 5 & 31) * k / 7, (rgb >> 10 & 31) * k / 7));
    font_draw(hud_at(0, 0), HUD_H, x, y, s, shade, MENU_GROUND, scale);
}

static int hud_text_w(const char *s, int scale) { return font_width(s, 1 << 30, scale); }

// an icon without its dark blue ground
static void hud_icon(int x, int y, int item, int wide)
{
    for (int j = 0; j < (wide ? 22 : ICON_H); j++)
        for (int i = 0; i < (wide ? 60 : ICON_W); i++) {
            int u = wide ? i * 4 / 3 : i, v = wide ? j * 4 / 3 : j; // large: its two halves, as icon_small
            int c = icons[(item + (u >= ICON_W ? LARGE_RIGHT : 0)) * ICON_W * ICON_H + v * ICON_W + u % ICON_W];
            if (!icon_ground(c))
                *hud_at(x + i, y + j) = (uint8_t)hud_col(c);
        }
}

static void hud_weapon(int item, int count)
{
    if (!item || item >= num_icons) {
        hud_text(HUD_WEAPON_X + 34, 13, "-----", RGB15(16, 16, 16), 1);
        return;
    }
    int wide = item_large(item) && item + LARGE_RIGHT < num_icons;
    int knife = item == 0x01, endless = count == ENDLESS || item == 0x12;
    hud_icon(knife ? HUD_WEAPON_X + 34 : HUD_WEAPON_X + (wide ? 2 : 6), wide ? 9 : 5, item, wide);
    if (knife)
        return;
    const char *n = count_text(item, count);
    if (endless) { // the libnds font's sign, three times as large
        for (int j = 0; j < 24; j++)
            for (int i = 0; i < 24; i++)
                if (default_font_bin[0xEC * 8 + j / 3] >> (i / 3) & 1)
                    *hud_at(224 + i, 8 + j) = (uint8_t)hud_rgb(RGB15(31, 31, 31));
        return;
    }
    int scale = hud_text_w(n, 2) <= 252 - HUD_WEAPON_X - (wide ? 62 : 46) ? 2 : 1;
    hud_text(252 - hud_text_w(n, scale), scale == 2 ? 6 : 13, n, count ? RGB15(31, 31, 31) : RGB15(31, 8, 6), scale);
}

void menu_hud(const uint8_t *map, int fresh, int hp)
{
    static uint32_t shown;
    static int phase, picture_of = -1;
    if (sub_blank || debug_mode || bg < 0 || !colours) {
        shown = 0;
        return;
    }
    int level = hp < 21 ? 2 : hp < 101 ? 1 : 0, poison = game_player_poisoned() != 0;
    ground_palette(level, poison, hp);
    if (sub_shown) {
        shown = 0;
        return;
    }
    int who = game_player_type(), slot = inventory_equipped;
    int item = slot >= 0 ? inventory[slot].item : 0, count = item ? inventory[slot].count : 0;
    static const uint16_t tints[4] = { RGB15(14, 31, 16), RGB15(31, 27, 8), RGB15(31, 10, 8), RGB15(27, 16, 31) };
    uint16_t colour = tints[poison ? 3 : level];
    uint32_t key = 1u << 31 | (uint32_t)who << 20 | (uint32_t)level << 18 | (uint32_t)poison << 17 |
                   (uint32_t)(item & 0xFF) << 8 | (count & 0xFF);
    int all = fresh || key != shown;
    static uint8_t trace[2];
    if (all) {
        shown = key;
        if (picture_of != (int)(key & ~0xFFu)) { // other pictures: the colours anew
            picture_of = (int)(key & ~0xFFu);
            memset(hud_of, 0, sizeof(hud_of));
            hud_used = 0;
        }
        if (map)
            memcpy(sub_fb, map + MENU_SUB_Y * 256, sizeof(sub_fb));
        else
            memset(sub_fb, 0, sizeof(sub_fb));
        for (int y = 0; y < HUD_H; y++) // the bar, lit from above
            for (int x = 0; x < 256; x++)
                *hud_at(x, y) = (uint8_t)(MENU_GROUND + (y == 0 ? 31 : y == 1 ? 14 : y < 12 ? 7 - y / 2 : 1));
        for (int y = 5; y < HUD_H - 4; y++) // grooves between the three
            for (int k = 0; k < 2; k++)
                hud_at(k ? HUD_WEAPON_X - 2 : HUD_STATE_X - 3, y)[0] = MENU_GROUND + 14,
                hud_at(k ? HUD_WEAPON_X - 1 : HUD_STATE_X - 2, y)[0] = MENU_GROUND;
        int n = who == PLAYER_ADA ? 1 : who == PLAYER_HUNK ? 2 : who == PLAYER_TOFU ? 3 : who == PLAYER_SHERRY ? 5 : game_claire() ? 4 : 0;
        int h = portrait_h < HUD_H - 4 ? portrait_h : HUD_H - 4;
        for (int y = 0; y < h; y++)
            for (int x = 0; x < portrait_w; x++)
                hud_at(2 + x, 3 + y)[0] = (uint8_t)hud_col(
                    portrait[(n * portrait_h + (portrait_h - h) / 2 + y) * portrait_w + x]);
        hud_text(HUD_STATE_X + 2, 3, poison ? "Poison" : level == 2 ? "Danger" : level ? "Caution" : "Fine", colour, 1);
        hud_weapon(item, count);
        trace[0] = (uint8_t)hud_rgb(colour);
        trace[1] = (uint8_t)hud_rgb(RGB15((colour & 31) / 3, (colour >> 5 & 31) / 3, (colour >> 10 & 31) / 3));
        memcpy(BG_PALETTE_SUB + HUD_PAL, hud_pal, sizeof(hud_pal));
    }
    // the ECG as on the status screen (draw_condition); a flat line for the dead
    int period = level == 2 ? 40 : level ? 48 : 60, cursor = phase % ECG_W, prev = -1;
    for (int y = 18; y < HUD_H; y++)
        for (int i = 0; i < ECG_W; i++)
            hud_at(HUD_STATE_X + 2 + i, y)[0] = MENU_GROUND + ((i & 7) && (y & 7) ? 1 : 4);
    for (int i = 0; i < ECG_W; i++) {
        int ahead = (i - cursor + ECG_W) % ECG_W;
        if (ahead > 0 && ahead < 10) {
            prev = -1;
            continue;
        }
        int y = 32 - (hp < 0 ? 0 : ecg_wave(i % period)), from = prev < 0 ? y : prev;
        for (int k = from < y ? from : y; k <= (from > y ? from : y); k++)
            *hud_at(HUD_STATE_X + 2 + i, k) = trace[(cursor - i + ECG_W) % ECG_W >= 50];
        prev = y;
    }
    phase += level == 2 ? 3 : 2;
    const uint8_t *rows = all ? sub_fb : hud_at(0, 18);
    uint32_t size = (uint32_t)(sub_fb + sizeof(sub_fb) - rows);
    DC_FlushRange(rows, size);
    dmaCopy(rows, (uint8_t *)bgGetGfxPtr(bg) + 256 * 192 - size, size);
}

void menu_subtitle_blank(int on)
{
    sub_blank = on;
    if (on && bg >= 0) {
        dmaFillWords(0xFFFFFFFF, bgGetGfxPtr(bg), 256 * 192);
        BG_PALETTE_SUB[SUB_BLACK] = RGB15(0, 0, 0);
        BG_PALETTE_SUB[SUB_WHITE] = RGB15(31, 31, 31);
    }
    if (!on) {
        menu_subtitle(NULL);
        upper_dirty = 1;
    }
}

int menu_upper_dirty(void)
{
    int d = upper_dirty;
    upper_dirty = 0;
    return d;
}

static void set_info(int slot)
{
    if (slot >= 0 && slot_at(slot)->item)
        snprintf(info, sizeof(info), "%s", item_name(slot_at(slot)->item));
    else
        info[0] = 0;
}

// ---------------------------------------------------------------- combine
// Weapon + its ammunition loads it up to the magazine size; herbs mix.
#define ITEM_GREEN 0x26
#define ITEM_RED 0x27
#define ITEM_BLUE 0x28
static const struct { uint8_t weapon, ammo; } loads[] = { // item_max: how many
    { 0x02, 0x14 }, { 0x03, 0x14 }, { 0x04, 0x14 }, { 0x0D, 0x14 },   // hand guns
    { 0x05, 0x16 }, { 0x06, 0x16 },                                   // magnums
    { 0x07, 0x15 }, { 0x08, 0x15 },                                   // shotguns
    { 0x09, 0x18 }, { 0x0A, 0x19 }, { 0x0B, 0x1A },                   // grenade launcher
    { 0x0C, 0x1D }, { 0x0E, 0x1C }, { 0x0F, 0x1B }, { 0x10, 0x17 },
};
// a weapon + its parts: the custom weapon with a full magazine (0x80066824 case 4; the
// combine table 0x800a1cb8, operation 4: 20 04 04 00, 21 04 06 01, 22 04 08 02)
static const struct { uint8_t weapon, part, result; } upgrades[] = {
    { 0x02, 0x20, 0x04 }, { 0x05, 0x21, 0x06 }, { 0x07, 0x22, 0x08 },
};
// mixed herbs 0x29.. : G+G, G+R, G+B, G+G+G, G+G+B, G+R+B
static const uint8_t mixes[][3] = {
    { ITEM_GREEN, ITEM_GREEN, 0x29 }, { ITEM_GREEN, ITEM_RED, 0x2A }, { ITEM_GREEN, ITEM_BLUE, 0x2B },
    { 0x29, ITEM_GREEN, 0x2C }, { 0x29, ITEM_BLUE, 0x2D }, { 0x2B, ITEM_GREEN, 0x2D },
    { 0x2A, ITEM_BLUE, 0x2E }, { 0x2B, ITEM_RED, 0x2E },
};

// the ammunition slot for the weapon in hand, -1 if none (FUN_80065708)
static int spare_ammo(void)
{
    if (inventory_equipped < 0)
        return -1;
    int weapon = inventory[inventory_equipped].item;
    for (unsigned i = 0; i < sizeof(loads) / sizeof(loads[0]); i++) {
        if (loads[i].weapon != weapon)
            continue;
        for (int s = 0; s < inventory_slots(); s++)
            if (inventory[s].item == loads[i].ammo && inventory[s].count)
                return s;
    }
    return -1;
}

int inventory_spare_ammo(void)
{
    return spare_ammo() >= 0;
}

// FUN_80065780: fills the weapon in hand from its ammunition
void inventory_reload(void)
{
    int s = spare_ammo();
    if (s < 0)
        return;
    InvSlot *w = &inventory[inventory_equipped], *m = &inventory[s];
    int take = item_max(w->item) - w->count;
    if (take > m->count)
        take = m->count;
    if (take <= 0)
        return;
    w->count += take;
    m->count -= take;
    if (!m->count)
        inventory_clear(s);
}

// The first item chosen, then the second (0x80066824): what comes of it is in the first one's slot;
// the caller closes the gap.
static int combine(int a, int b)
{
    if (a == SEL_SPECIAL || b == SEL_SPECIAL) {
        snprintf(info, sizeof(info), "You cannot combine these.");
        return 0;
    }
    InvSlot *x = &inventory[a], *y = &inventory[b];
    if (a == b || !x->item || !y->item)
        return 0;
    for (unsigned i = 0; i < sizeof(loads) / sizeof(loads[0]); i++) {
        InvSlot *w = x->item == loads[i].weapon ? x : y->item == loads[i].weapon ? y : NULL;
        InvSlot *m = w == x ? y : x;
        if (!w || m->item != loads[i].ammo)
            continue;
        int take = item_max(w->item) - w->count;
        if (take <= 0) {
            snprintf(info, sizeof(info), "%s is fully loaded.", item_name(w->item));
            return 0;
        }
        if (take > m->count)
            take = m->count;
        w->count += take;
        m->count -= take;
        if (!m->count)
            m->item = 0;
        snprintf(info, sizeof(info), "%s loaded.", item_name(w->item));
        game_menu_sound(SND_RELOAD);
        return 1;
    }
    // two stacks of the same (table 0x800a1cb8: 14 05 14 ff, 15 05 15 ff ... 1e 05 1e ff): the first is filled up
    if (x->item == y->item && x->item >= 0x14 && x->item <= 0x1E) {
        int most = item_max(x->item), sum = x->count + y->count;
        x->count = (uint8_t)(sum > most ? most : sum);
        y->count = (uint8_t)(sum > most ? sum - most : 0);
        if (!y->count)
            y->item = 0;
        snprintf(info, sizeof(info), "%s combined.", item_name(x->item));
        game_menu_sound(SND_SELECT);
        return 1;
    }
    for (unsigned i = 0; i < sizeof(upgrades) / sizeof(upgrades[0]); i++) {
        if (!((x->item == upgrades[i].weapon && y->item == upgrades[i].part) ||
              (y->item == upgrades[i].weapon && x->item == upgrades[i].part)))
            continue;
        x->item = upgrades[i].result;
        x->count = (uint8_t)item_max(x->item);
        y->item = 0;
        y->count = 0;
        if (inventory_equipped == b) // in hand it stays
            inventory_equipped = a;
        snprintf(info, sizeof(info), "%s made.", item_name(x->item));
        game_menu_sound(SND_RELOAD);
        return 1;
    }
    // the grenade launcher and another kind of rounds change places (operations 7 / 8): the
    // launcher's item is the kind it holds, 15 below its rounds'
    for (int k = 0; k < 2; k++) {
        InvSlot *w = k ? y : x, *m = k ? x : y;
        if (w->item < 0x09 || w->item > 0x0B || m->item < 0x18 || m->item > 0x1A)
            continue;
        InvSlot was = *w;
        w->item = m->item - 15;
        w->count = m->count;
        m->item = was.count ? was.item + 15 : 0;
        m->count = was.count;
        snprintf(info, sizeof(info), "%s loaded.", item_name(w->item));
        game_menu_sound(SND_RELOAD);
        return 1;
    }
    // a chemical makes six grenades into flame or acid rounds (operations 9 / 10)
    for (int k = 0; k < 2; k++) {
        InvSlot *m = k ? y : x, *c = k ? x : y;
        if (m->item != 0x18 || (c->item != 0x24 && c->item != 0x25))
            continue;
        int made = c->item == 0x24 ? 0x19 : 0x1A;
        if (m->count <= 6) {
            m->item = (uint8_t)made;
            c->item = c->count = 0;
        } else {
            m->count -= 6;
            c->item = (uint8_t)made;
            c->count = 6;
        }
        snprintf(info, sizeof(info), "%s made.", item_name(made));
        game_menu_sound(SND_SELECT);
        return 1;
    }
    for (unsigned i = 0; i < sizeof(mixes) / sizeof(mixes[0]); i++) {
        if (!((x->item == mixes[i][0] && y->item == mixes[i][1]) ||
              (y->item == mixes[i][0] && x->item == mixes[i][1])))
            continue;
        x->item = mixes[i][2];
        x->count = 0;
        y->item = 0;
        y->count = 0;
        if (inventory_equipped == b)
            inventory_equipped = -1;
        snprintf(info, sizeof(info), "Mixed the herbs.");
        game_menu_sound(SND_SELECT);
        return 1;
    }
    snprintf(info, sizeof(info), "You cannot combine these.");
    return 0;
}

// USE (status screen 0x800665a4): weapons, ammunition and ribbons (items
// under 30) only buzz; the spray and the herbs heal by a part of the maximum
// (0x800117f0: spray, G+R, G+G+G all, G+G and G+G+B half, G and G+B a
// quarter; blue and its mixes cure poison); anything else only where
// an item AOT set flag 10:item this frame: then it goes to variable 2 and
// the screen closes (0x80066790), else the buzz.
static int heal_part(int item)
{
    switch (item) {
    case 0x23: case 0x2A: case 0x2C: case 0x2E: return 4; // F. Aid Spray, G+R, G+G+G, G+R+B
    case 0x29: case 0x2D: return 2;                        // G+G, G+G+B
    case 0x26: case 0x2B: return 1;                        // Green Herb, G+B
    case 0x28: return 0;                                   // Blue Herb
    }
    return -1;
}

static void use_item(int slot)
{
    InvSlot *s = slot_at(slot);
    int item = s->item, part = heal_part(item);
    info[0] = 0;
    if (item < 0x1E) {
        game_menu_sound(SND_NO);
        return;
    }
    if (part >= 0) {
        game_player_heal(item, game_player_max_hp() * part / 4);
        inventory_clear(slot);
        snprintf(info, sizeof(info), "%s used.", item_name(item));
        game_menu_sound(SND_SELECT);
        return;
    }
    if (!flag_get(FLAGS_ITEM_USABLE, item)) {
        game_menu_sound(SND_NO);
        return;
    }
    game_item_use(item);
    game_menu_sound(SND_SELECT);
    focus = 0;
    combine_from = -1;
}

static void command(int k)
{
    InvSlot *s = slot_at(sel);
    if (!s->item) {
        game_menu_sound(SND_NO);
        return;
    }
    switch (k) {
    case CMD_EQUIP:
        if (is_weapon(s->item)) {
            int own = inventory_left(sel);
            inventory_equipped = inventory_equipped == own ? -1 : own;
            snprintf(info, sizeof(info), inventory_equipped == own ? "%s equipped." : "%s put away.",
                     item_name(s->item));
        } else {
            snprintf(info, sizeof(info), "You cannot equip that.");
            game_menu_sound(SND_NO);
            return;
        }
        break;
    case CMD_USE:
        use_item(sel);
        return;
    case CMD_CHECK:
        snprintf(info, sizeof(info), "%s.", item_name(s->item));
        menu_picture(s->item);
        break;
    case CMD_COMBINE:
        combine_from = inventory_left(sel);
        snprintf(info, sizeof(info), "Combine %s with what?", item_name(s->item));
        break;
    }
    game_menu_sound(SND_SELECT);
}

// second item of a COMBINE chosen
static void combine_with(int slot)
{
    if (!combine(combine_from, inventory_left(slot)))
        game_menu_sound(SND_NO);
    inventory_close_gaps();
    combine_from = -1;
}

static int touched_slot(int tx, int ty)
{
    for (int i = 0; i <= INV_SLOTS; i++) {
        if (i == SEL_SPECIAL ? !special_item() : i >= inventory_slots())
            continue;
        int x, y;
        slot_pos(i, &x, &y);
        if (tx >= x && tx < x + slot_w() && ty >= y && ty < y + SLOT_H)
            return i;
    }
    return -1;
}

// A / B / a touch: the next page or the end; left / right: the answer.
// Returns whether anything changed.
// The message is over. The answer goes to the flags 11:0x1C-0x1F as a number, 0x1F its
// lowest bit (the low nibble of the PS1's message state, 0x8002ff18): 0x1F set = no.
static void message_answered(void)
{
    if (msg_kind >= 0)
        for (int b = 0; b < 4; b++)
            flag_set(11, 0x1F - b, msg_answer >> b & 1);
    message = NULL;
    msgtop_hide();
    picture = 0;
}

// The pen on a question with buttons: the answer, or -1. A switch in the picture can be
// pushed up or down, or tapped on its upper or lower half.
static int message_pen(uint32_t down)
{
    touchPosition t;
    touchRead(&t);
    if (down & KEY_TOUCH) {
        lever_from = lever_x >= 0 && abs(t.px - lever_x) <= 14 && abs(t.py - lever_y) <= 22 ? t.py : -1;
        return msgtop_touched(t.px, t.py);
    }
    if (lever_from < 0)
        return -1;
    if (keysHeld() & KEY_TOUCH) {
        return t.py <= lever_from - 6 ? 0 : t.py >= lever_from + 6 ? 1 : -1;
    }
    int from = lever_from;
    lever_from = -1; // lifted where it was put down
    return from >= lever_y;
}

static int message_input(uint32_t down)
{
    int changed = 0;
    if (msg_kind > MSG_YES_NO) {
        int n = msgtop_answers(msg_kind), pen = message_pen(down), old = msg_answer;
        if (down & KEY_LEFT)
            msg_answer = (msg_answer + n - 1) % n;
        else if (down & KEY_RIGHT)
            msg_answer = (msg_answer + 1) % n;
        else if (msg_kind == MSG_UP_DOWN && (down & (KEY_UP | KEY_DOWN)))
            msg_answer = (down & KEY_DOWN) != 0;
        if (pen >= 0)
            msg_answer = pen;
        else if ((down & KEY_B) && msgtop_cancel(msg_kind) >= 0)
            msg_answer = pen = msgtop_cancel(msg_kind);
        if (pen >= 0 || (down & KEY_A)) {
            game_menu_sound(SND_SELECT);
            message_answered();
            return 1;
        }
        if (msg_answer != old)
            game_menu_sound(SND_CURSOR);
        return msg_answer != old;
    }
    if (msg_kind == MSG_YES_NO && (down & (KEY_LEFT | KEY_RIGHT))) {
        msg_answer ^= 1;
        game_menu_sound(SND_CURSOR);
        changed = 1;
    } else if (down & (KEY_A | KEY_B | KEY_TOUCH)) {
        if (msg_rest && *msg_rest) { // the next page
            msg_page = msg_rest;
        } else {
            if (msg_kind == MSG_YES_NO) {
                if (down & KEY_TOUCH) {
                    touchPosition t;
                    touchRead(&t);
                    msg_answer = t.px >= 128;
                } else if (down & KEY_B) {
                    msg_answer = 1;
                }
                // 0x8002fcfc. The PS1 leaves it out where the text does not ask for it (0x20, 0x40)
                game_menu_sound(msg_answer ? SND_BACK : SND_SELECT);
            }
            message_answered();
        }
        changed = 1;
    }
    return changed;
}

int menu_frame(uint32_t down, int hp)
{
    if (debug_mode)
        return 0;
    int changed = 0;
    if (!focus && !picture) {
        if (message) { // over the game, as on the PS1
            if (message_input(down) && message)
                draw_message();
            return 1;
        }
        // START opens it; 0x80025950, 0x800259dc: not while a script holds the controls (2:7) or
        // the bars of a scene are down (1:0x1b)
        if (!(down & KEY_START) || flag_get(2, 7) || flag_get(1, 0x1B)) {
            game_lower_menu(0); // a script may have closed it (menu_focus)
            return 0;
        }
        focus = 1;
        set_info(sel);
        game_menu_sound(SND_SELECT);
        last_hp = -9999;
        down = 0;
    }
    if (picture && !message && down) { // a CHECK picture stays until the next input
        picture = 0;
        changed = 1;
        down = 0; // it does nothing else
    }
    if (message) {
        changed |= message_input(down);
    } else if (down & KEY_TOUCH) {
        touchPosition t;
        touchRead(&t);
        int s = touched_slot(t.px, t.py);
        if (s >= 0) {
            row = 0;
            sel = s;
            if (combine_from >= 0) {
                combine_with(s);
            } else {
                set_info(sel);
                game_menu_sound(SND_CURSOR);
            }
        } else if (t.py >= CMD_Y - 4 && focus) {
            cmd_sel = (t.px - 6) / 62;
            if (cmd_sel >= 0 && cmd_sel < NUM_CMDS)
                command(cmd_sel);
        } else if (t.py < HEAD_H) {
            focus = 0; // "Back"
            combine_from = -1;
            game_menu_sound(SND_BACK);
        }
        changed = 1;
    } else if (focus) {
        int keep_info = 0;     // a command's answer stays in the text box
        if (down & (KEY_START | KEY_B)) {
            if (combine_from >= 0 && (down & KEY_B))
                combine_from = -1;
            else if (row == 1 && (down & KEY_B))
                row = 0;
            else
                focus = 0, combine_from = -1;
            game_menu_sound(SND_BACK);
        }
        if (down & (KEY_LEFT | KEY_RIGHT | KEY_UP | KEY_DOWN))
            game_menu_sound(SND_CURSOR);
        if (row == 0) {
            // the slots in two rows, Leon's own item's box under
            // the last column: up and down go round the three
            int special = special_item() != 0, slots = inventory_slots(), cols = slots / 2;
            int other = sel < cols ? sel + cols : sel - cols;
            if (sel == SEL_SPECIAL ? !special : sel >= slots)
                sel = other = 0;
            if (sel != SEL_SPECIAL && (down & KEY_LEFT))
                sel = (inventory_left(sel) + slots - 1) % slots;
            if (sel != SEL_SPECIAL && (down & KEY_RIGHT)) // a large weapon is one step
                sel = (sel + (inventory_half(sel) == 1 ? 2 : 1)) % slots;
            if (down & KEY_UP)
                sel = sel == SEL_SPECIAL ? slots - 1 : sel < cols && special ? SEL_SPECIAL : other;
            else if (down & KEY_DOWN)
                sel = sel == SEL_SPECIAL ? cols - 1 : sel >= cols && special ? SEL_SPECIAL : other;
            if ((down & KEY_A) && combine_from >= 0) {
                combine_with(sel);
                keep_info = 1;
            } else if (down & KEY_A) {
                row = 1;
                cmd_sel = 0;
                game_menu_sound(SND_SELECT);
            }
        } else {
            if (down & KEY_LEFT)
                cmd_sel = (cmd_sel + NUM_CMDS - 1) % NUM_CMDS;
            if (down & KEY_RIGHT)
                cmd_sel = (cmd_sel + 1) % NUM_CMDS;
            if (down & KEY_A) {
                command(cmd_sel);
                row = 0;
                keep_info = 1;
            }
        }
        if (down && !keep_info && combine_from < 0)
            set_info(sel);
        if (down)
            changed = 1;
    }
    if (!focus && !picture) { // closed
        game_lower_menu(0);
        return message != NULL;
    }
    // the game changes the inventory too (shots, pickups): redraw then
    uint32_t inv = (inventory_equipped * 31 + special_item()) * 31 + inventory_slots();
    for (int i = 0; i < INV_SLOTS; i++)
        inv = inv * 31 + (inventory[i].item << 16 | inventory[i].count);
    if (inv != last_inv)
        changed = 1, last_inv = inv;
    if (changed || hp != last_hp) {
        redraw();
        last_hp = hp;
    }
    if (hud_pal[HUD_COLOURS + GROUNDS - 1]) // the ground beats with the upper one
        for (int k = 0; k < GROUNDS; k++)
            colours[low_ground[k]] = hud_pal[HUD_COLOURS + k];
    flush();
    for (int k = 0; k < GROUNDS; k++)
        BG_PALETTE[low_ground[k]] = colours[low_ground[k]];
    return 1;
}
