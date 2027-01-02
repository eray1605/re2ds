// re2ds - the status screen on the lower DS screen, in place of the game: condition, the weapon in
// hand, Leon's 8 item slots with the PS1 icons (menu/items.bin), commands
// and the text box for messages. Touch or buttons; play pauses while it has
// the focus.
#pragma once

#include <stdint.h>

#include "script.h" // InvSlot

void menu_init(void);
const char *item_name(int item);     // "" if unknown
// once per DS frame. hp: Leon's health. Returns 1 while the menu has the
// focus (the game is paused then).
int menu_frame(uint32_t down, int hp);
void menu_focus(int on);
int menu_has_focus(void);
int menu_files_touched(uint32_t down); // the button for the documents on the status screen
// messages (room texts, items) in the text box; A / B / touch closes them
void menu_message(const char *text);
// the question is about a switch in the picture, its middle there: the pen moves it (x < 0: none)
void menu_message_lever(int x, int y);
int menu_message_open(void);
// A choice over the whole lower screen (yes / no, save slots): up / down and
// A or touch pick a line, B cancels if allowed (-1). Runs until answered,
// calling frame_fn once per DS frame (it waits for the vblank; music and voices go on).
int menu_choose(const char *title, const char *const *lines, int count, int start, int can_cancel,
                void (*frame_fn)(void));
// The item box: Leon's slots and box[box_slots]; A picks an item, A on
// another slot swaps them, B closes. Runs like menu_choose.
void menu_item_box(InvSlot *box, int box_slots, void (*frame_fn)(void));
// show the item's picture (as on the PS1 when picking it up) until the
// message closes or, without a message, until the next input
void menu_picture(int item);
// another picture on the lower screen in place of the game (the options): 256 x 192, 8 bpp; either
// may be NULL to keep it; menu_overlay_end brings back what was there
void menu_overlay(const uint8_t *pixels, const uint16_t *palette);
void menu_overlay_end(void);
// The upper screen is the map's (main.c), always
void menu_upper(const uint8_t *pixels, const uint16_t *palette);
uint16_t *menu_upper_at(int x, int y); // two dots of it (x even), NULL: not ours now
void menu_upper_clear(void);
// 1 once after the upper screen was drawn over: the map has to be drawn again
int menu_upper_dirty(void);
// The strip under the map: who, the condition, the weapon. map: the 256 x 192 picture under it or
// NULL; fresh: that was drawn anew. Every frame, before menu_subtitle.
#define MENU_HUD_Y 152
#define MENU_SUB_Y 148 // the subtitles' box; the strip copies the map again from here on
#define MENU_GROUND 208         // the upper palette's 32 shades of the ground, in the condition's colour
int menu_ground(int x, int y);  // the ground's shade there
int menu_ground_dark(int x, int y); // ... behind writing, and as a shadow
void menu_hud(const uint8_t *map, int fresh, int hp);
// ammunition for the weapon in hand in the inventory; load it (the reload)
int inventory_spare_ammo(void);
void inventory_reload(void);
// subtitles (subs.h) in a box at the bottom of the upper screen; call once per
// DS frame after the screen was drawn, NULL when there is no line
void menu_subtitle(const char *text);
// movies: the upper screen black, for the subtitles alone (0: back to normal)
void menu_subtitle_blank(int on);
// debug mode: the upper screen shows the text console instead
void menu_debug(int on);
int menu_debug_on(void);
