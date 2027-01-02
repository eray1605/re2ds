// re2ds - the enemies' shadows and the pools of blood they turn into.
#include <math.h>
#include <nds.h>
#include <stdint.h>
#include <string.h>

#include "shadow.h"
#include "enemy.h"
#include "game.h"
#include "kinds.h"
#include "licker.h"
#include "pose.h"
#include "script.h"
#include "spider.h"
#include "state.h"
#include "surface.h"

#define SH_BODY -1
Shadow shadows[MAX_ENEMIES];

// The shadow the init of a type gives (0x80015e20 / 0x80015edc): 0x808080, half the size along
// and across, how far before the part it follows. Those not in here have none: 0 x 0 for 0x23,
// 0x29, 0x37, 0x3e and 0x3f; 0x2c, 0x2d and the vines 0x2f hide theirs (obj+0 0x400).
void init_shadow(const Enemy *e)
{
    static const struct { uint8_t type; int8_t part; uint16_t w, h; int16_t ox; } kinds[] = {
        { 0x20, SH_BODY, 1200, 600, 0 },   // 0x801001e4
        { 0x21, SH_BODY, 200, 200, 0 },    // 0x80100418
        { 0x22, 2, 1100, 850, 250 },       // 0x80103500
        { 0x24, 2, 1100, 850, 250 },       // 0x801033d8
        { 0x25, SH_BODY, 800, 800, 0 },    // 0x80100330
        { 0x26, SH_BODY, 200, 200, 0 },    // 0x80100254
        { 0x27, 0, 400, 300, 0 },          // 0x801002d8
        { 0x28, SH_BODY, 1300, 1300, 0 },  // 0x801006fc
        { 0x2a, SH_BODY, 550, 750, 0 },    // 0x801018bc
        { 0x2b, SH_BODY, 550, 750, 0 },    // 0x80101c48
        { 0x2e, 10, 2200, 1000, -400 },    // 0x80100618
        { 0x30, 0, 800, 700, 0 },          // 0x8010060c
        { 0x31, 0, 900, 800, 0 },          // 0x801006a8
        { 0x33, SH_BODY, 1600, 1600, 0 },  // 0x8010033c
        { 0x34, 0, 1500, 1800, 0 },        // 0x80100868
        { 0x36, 0, 4000, 4000, 0 },        // 0x80100618
        { 0x39, 10, 2200, 1000, -400 },    // 0x80100618
        { 0x3a, SH_BODY, 2000, 1400, 0 },  // 0x80100284
        { 0x3b, SH_BODY, 500, 200, 0 },    // 0x80100148
        { 0x4a, 0, 0, 0, 0 },              // Marvin: his init takes it away again (0x80059754)
        { 0x45, 0, 370, 460, 0 },          // the people (0x80058f5c, tables 0x80011340 / 0x80011378):
        { 0x4f, 0, 370, 460, 0 },          // the girl
    };
    int slot = (int)(e - enemies), type = types[e->type].type;
    int part = 0, w = 0, h = 0, ox = 0, oz = 0;
    if (type <= TYPE_ZOMBIE_LAST) {        // 0x80100bc0
        w = 400;
        h = 600;
    } else if (type >= FIRST_PERSON_TYPE) { // men, women (odd)
        w = type & 1 ? 420 : 500;
        h = type & 1 ? 520 : 600;
        if (type == 0x4d)
            w = 500, h = 600;
    }
    for (unsigned k = 0; k < sizeof(kinds) / sizeof(kinds[0]); k++)
        if (kinds[k].type == type) {
            part = kinds[k].part;
            w = kinds[k].w;
            h = kinds[k].h;
            ox = kinds[k].ox;
        }
    if (is_ivy(e) && (e->flags & 0xFF0F) == 6) { // 0x801005b8
        part = SH_BODY;
        w = 900;
        h = 1800;
        ox = 0;
        oz = -700;
    }
    enemy_set_shadow(slot, 0x80, 0x80, 0x80, w, h, ox, oz);
    shadows[slot].part = (int8_t)part;
    shadows[slot].dead = 0;
}

// Routine 7 begins: the dog's (0x801048c0) and Ivy's (0x8010489c) turn into a pool that grows
// for 90 ticks, a licker's for 112 (0x80100bc4). The others have their own.
void shadow_dies(const Enemy *e, int i)
{
    if (shadows[i].dead)
        return;
    shadows[i].dead = 1;
    if (is_dog(e) || is_ivy(e)) {
        shadows[i].rgb[0] = is_dog(e) ? 0x10 : 0x6F;
        shadows[i].rgb[1] = shadows[i].rgb[2] = is_dog(e) ? 0xBF : 0x3F;
        shadows[i].pool = 90;
    } else if (is_licker(e)) {
        shadows[i].pool = LICK_POOL;
    }
}

void enemy_set_shadow(int slot, int r, int g, int b, int w, int h, int ox, int oz)
{
    if (slot == 0xFF)
        slot = PARTNER_SLOT;
    if (slot < 0 || slot >= MAX_ENEMIES)
        return;
    Shadow *s = &shadows[slot];
    s->rgb[0] = (uint8_t)r;
    s->rgb[1] = (uint8_t)g;
    s->rgb[2] = (uint8_t)b;
    s->w = (uint16_t)w;
    s->h = (uint16_t)h;
    s->ox = (int16_t)ox;
    s->oz = (int16_t)oz;
}

// dead: the blood colour, spreading from the shadow's size
void start_pool(const Enemy *e, int i)
{
    if (!is_zombie(e) || is_person(e))
        return;
    shadows[i].rgb[0] = 0x10;
    shadows[i].rgb[1] = 0xbf;
    shadows[i].rgb[2] = 0xbf;
    shadows[i].pool = POOL_FRAMES;
}

// A soft disc as in Leon's texture (PL00.PLD, page 2 from (98, 225), 28 x 30): full inside 0.6 of
// the quad's half, down to 0 at 0.9 (A5I3: the alpha)
// in VRAM before the enemies' textures come and go.
#define SHADOW_TEX 32
int shadow_tex = -1;
void enemy_shadow_init(void)
{
    static uint8_t texels[SHADOW_TEX * SHADOW_TEX];
    for (int y = 0; y < SHADOW_TEX; y++)
        for (int x = 0; x < SHADOW_TEX; x++) {
            float dx = (x + 0.5f) * 2 / SHADOW_TEX - 1, dy = (y + 0.5f) * 2 / SHADOW_TEX - 1;
            float r = sqrtf(dx * dx + dy * dy);
            int a = r >= 0.9f ? 0 : r <= 0.6f ? 31 : (int)(31 * (0.9f - r) / 0.3f);
            texels[y * SHADOW_TEX + x] = (uint8_t)(a << 3);
        }
    static const uint16_t palette[8] = { 0x7FFF, 0x7FFF, 0x7FFF, 0x7FFF, 0x7FFF, 0x7FFF, 0x7FFF, 0x7FFF };
    DC_FlushRange(texels, sizeof(texels));
    glGenTextures(1, &shadow_tex);
    glBindTexture(0, shadow_tex);
    if (!glTexImage2D(0, 0, GL_RGB8_A5, TEXTURE_SIZE_32, TEXTURE_SIZE_32, 0, TEXGEN_TEXCOORD, texels)) {
        shadow_tex = -1;
        return;
    }
    glColorTableEXT(0, 0, 8, 0, 0, palette);
}

void shadows_reset(void) { memset(shadows, 0, sizeof(shadows)); }

void draw_shadow(const Enemy *e, const Shadow *s)
{
    int w = s->w, h = s->h, inside;
    int32_t at[3] = { 0, 0, 0 };
    if (is_spider(e) && (on_wall(e) || spider_water(e))) // 0x80104d6c, 0x80100260
        return;
    if (s->part == 0) {
        at[0] = e->pose_ofs[0];
        at[2] = e->pose_ofs[2];
    } else if (s->part > 0 && s->part < types[e->type].model.header->num_bones && e->pose_valid) {
        chain_point(&types[e->type].model, &e->pose_rot[0][0], POSE_BONES, e->pose_ofs, s->part, NULL, at);
    }
    int32_t c = cosLerp(e->dir), sn = sinLerp(e->dir), o[3];
    surface_vec(e, at[0], at[1], at[2], o);
    int32_t x = e->x + o[0], y = e->y, z = e->z + o[2];
    int kind = types[e->type].type;
    if (off_floor(e) || ((kind == TYPE_G_EMBRYO || kind == TYPE_GB) && e->y != e->floor_y)) // it climbs on Leon, he leaps
        y = game_effect_floor(x, e->y, z, &inside);
    else if (is_dog(e) || is_crow(e) || is_licker(e) || is_spider(e) || is_moth(e) || is_larva(e) || (is_glast(e) && e->airborne))
        y = e->floor_y; // in the air too
    if (is_licker(e) && !s->dead) { // the higher he is, the smaller it is (0x80100c40)
        int32_t near = 9000 - (y - (e->y + o[1]));
        near = near < 0 ? 0 : near;
        w = w * near / 9000;
        h = h * near / 9000;
    }
    shadow_quad(x + ((s->ox * c + s->oz * sn) >> 12), y, z + ((-s->ox * sn + s->oz * c) >> 12), e->dir, w, h, s->rgb);
}

// Leon's (main.c; 0x80039378: 0x808080, men 500 x 600, women (1, 3 .. 9 and Ada) 420 x 520, Sherry
// 370 x 460); work 1 of the opcode would change it, no room of disc 1 does. pool: ticks it has
// spread, dead (0x8003ce98)
void enemy_player_shadow(int32_t x, int32_t y, int32_t z, int16_t dir, int pool)
{
    static const uint8_t grey[3] = { 0x80, 0x80, 0x80 }, blood[3] = { 0x10, 0xbf, 0xbf };
    int type = game_player_type();
    int w = type == PLAYER_SHERRY ? 370 : type == PLAYER_ADA || (type < 10 && (type & 1)) ? 420 : 500;
    if (shadow_tex >= 0)
        shadow_quad(x, y, z, dir, w + 8 * pool, (w == 370 ? 460 : w + 100) + 8 * pool, pool ? blood : grey);
}

void shadow_quad(int32_t x, int32_t y, int32_t z, int16_t dir, int w, int h, const uint8_t rgb[3])
{
    int16_t hw = (int16_t)w, hh = (int16_t)h; // half its size
    int most = rgb[0] > rgb[1] ? rgb[0] : rgb[1];
    if (rgb[2] > most)
        most = rgb[2];
    int alpha = most * 31 / 255;
    if (alpha < 1)
        return;
    int blood = rgb[1] > rgb[0] + 0x40, green = rgb[0] > rgb[1] + 0x40; // green: the moth's
    glPolyFmt(POLY_ALPHA(alpha) | POLY_CULL_NONE | POLY_ID(60));
    glBindTexture(0, shadow_tex);
    glColor3b(blood ? 96 : 0, blood ? 4 : green ? 33 : 0, blood ? 4 : 0);
    glPushMatrix();
    glTranslatef32(x, y - 4, z);
    glRotateYi(dir);
    glBegin(GL_QUADS);
    glTexCoord2t16(0, 0);
    glVertex3v16(-hw, 0, -hh);
    glTexCoord2t16(inttot16(SHADOW_TEX), 0);
    glVertex3v16(hw, 0, -hh);
    glTexCoord2t16(inttot16(SHADOW_TEX), inttot16(SHADOW_TEX));
    glVertex3v16(hw, 0, hh);
    glTexCoord2t16(0, inttot16(SHADOW_TEX));
    glVertex3v16(-hw, 0, hh);
    glEnd();
    glPopMatrix(1);
    glColor3b(255, 255, 255);
}
