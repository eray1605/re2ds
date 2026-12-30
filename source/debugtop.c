// re2ds - debug figures over the game's screen (see debugtop.h): four 64 x 32 sprites (16 colours,
// VRAM F, OAM 10-13) across its top, drawn with libnds' 8 x 8 console font.
#ifdef DEBUG_HEAP
#include <nds.h>
#include <stdio.h>
#include <string.h>

#include "assets.h"
#include "debugtop.h"

#define FIRST_OAM 10
#define SPRITES 4
#define PALETTE 2               // sprite palette slot
#define COLS 32
#define ROWS 4
#define REDRAW 20               // frames

extern const u8 default_font_bin[];
static u16 *gfx[SPRITES];
static char text[ROWS][COLS + 1];
static int frame, room_now = -1;
static int worst_vertices, worst_polygons; // of the room
static u64 last;                // the last vblank
static u32 work, worst_work, longest;   // ticks: drawing and game, and the whole pass

void debugtop_init(void)
{
    for (int s = 0; s < SPRITES; s++)
        gfx[s] = oamAllocateGfx(&oamMain, SpriteSize_64x32, SpriteColorFormat_16Color);
    SPRITE_PALETTE[PALETTE * 16 + 1] = RGB15(31, 31, 0);
    SPRITE_PALETTE[PALETTE * 16 + 2] = RGB15(0, 0, 0);
    last = tickGetCount();
}

static void upload(void)
{
    static u32 tiles[SPRITES][32 * 8];
    for (int r = 0; r < ROWS; r++)
        for (int c = 0; c < COLS; c++) {
            u32 *t = &tiles[c / 8][(r * 8 + c % 8) * 8];
            int ch = text[r][c] & 0x7F;
            const u8 *g = default_font_bin + ch * 8;
            for (int y = 0; y < 8; y++) {
                t[y] = 0;
                for (int x = 0; x < 8 && ch > ' '; x++)
                    t[y] |= (g[y] >> x & 1 ? 1u : 2u) << (4 * x);
            }
        }
    DC_FlushRange(tiles, sizeof(tiles));
    for (int s = 0; s < SPRITES; s++) {
        dmaCopy(tiles[s], gfx[s], sizeof(tiles[s]));
        oamSet(&oamMain, FIRST_OAM + s, s * 64, 0, 0, PALETTE, SpriteSize_64x32, SpriteColorFormat_16Color, gfx[s],
               -1, false, false, false, false, false);
    }
    oamUpdate(&oamMain);
}

static u32 tenths(u32 ticks) { return (u32)((u64)ticks * 10000 / TICK_FREQ); } // of a millisecond

static void row(int r, const char *s)
{
    snprintf(text[r], sizeof(text[r]), "%-32.32s", s);
}

void debugtop_work_done(int room, int vertices, int polygons)
{
    if (room != room_now) {
        room_now = room;
        worst_vertices = worst_polygons = 0;
        worst_work = longest = 0;
        last = tickGetCount();  // not the time the room took to load
        return;
    }
    if (vertices > worst_vertices)
        worst_vertices = vertices;
    if (polygons > worst_polygons)
        worst_polygons = polygons;
    work = (u32)(tickGetCount() - last);
    if (work > worst_work)
        worst_work = work;
    if (frame % REDRAW)
        return;
    char s[64];
    uint32_t block, left = heap_free(&block);
    snprintf(s, sizeof(s), "%03X free %lu block %lu low %lu", room, (unsigned long)left >> 10, (unsigned long)block >> 10,
             (unsigned long)heap_low >> 10);
    row(0, s);
    snprintf(s, sizeof(s), "v%4d p%4d most v%4d p%4d", vertices, polygons, worst_vertices, worst_polygons);
    row(1, s);
    snprintf(s, sizeof(s), "ms %lu.%lu most %lu.%lu pass %lu", tenths(work) / 10, tenths(work) % 10,
             tenths(worst_work) / 10, tenths(worst_work) % 10, tenths(longest) / 10);
    row(2, s);
    row(3, asset_failed);
}

void debugtop_frame(void)
{
    u64 now = tickGetCount();
    if ((u32)(now - last) > longest)
        longest = (u32)(now - last);
    if (frame++ % REDRAW == 0)
        upload();
    last = tickGetCount();
}
#else
typedef int debugtop_none; // (not an empty file)
#endif
