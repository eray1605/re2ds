// re2ds - the messages on the game's (lower) screen, in the PS1's own font
// (menu/font.bin, tools/font2ds.py): white with a shadow along the bottom
// of the picture, item names (\x01 ... \x01) and the chosen answer in green.
#pragma once

void msgtop_init(void);                 // after the main screen's sprites are set up
// The page [s, end) of a message. kind: which answers lie under it, -1 none, 0 YES / NO,
// 1-6 the PS1's others (0x80096394; low nibble of the code 0xFB) as buttons for the pen.
#define MSG_YES_NO 0
#define MSG_DIGITS 2             // 1-6
#define MSG_UP_DOWN 3
void msgtop_show(const char *s, const char *end, int kind, int answer);
int msgtop_answers(int kind);           // how many
int msgtop_cancel(int kind);            // the one that says no, or -1
int msgtop_touched(int x, int y);       // the button there (kinds 1-6), or -1
// The switch in the picture the next questions are about (screen pixels, its middle): it
// gets a frame, and the text keeps clear of it. x < 0: none.
void msgtop_lever(int x, int y);
void msgtop_hide(void);
const uint8_t *msgtop_glyph(int c, int *w, int *h); // shades 0-7, w * h; NULL none
