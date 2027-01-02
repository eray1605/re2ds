// re2ds - an enemy's part that flies apart into its polygons (0x800281e4).
#include <nds.h>
#include <stdint.h>
#include <string.h>

#include "bursts.h"
#include "assets.h"
#include "draw.h"
#include "pose.h"
#include "shapes.h"
#include "state.h"

#define BURST_TICKS 30

Burst bursts[MAX_BURSTS];

// ---- bursting parts (Burst, above)
Burst *burst_part(Enemy *e, int part, int up, int down, int out, int brake, int scale, uint32_t rgb)
{
    const Model *m = &types[e->type].model;
    Burst *b = bursts;
    while (b < bursts + MAX_BURSTS && b->on)
        b++;
    if (b == bursts + MAX_BURSTS || part >= m->header->num_bones || part >= 32 || (e->dark_parts >> part & 1))
        return NULL;
    if (!e->pose_valid)
        update_pose(e);
    memset(b, 0, sizeof(*b));
    b->on = 1;
    b->slot = (uint8_t)(e - enemies);
    b->part = (uint8_t)part;
    b->dir = e->dir;
    b->up = (int16_t)up;
    b->down = (int16_t)down;
    b->out = (int16_t)out;
    b->brake = (int16_t)brake;
    b->scale = (int16_t)scale;
    for (int k = 0; k < 3; k++)
        b->rgb[k] = (uint8_t)(rgb >> (8 * k));
    GmMtx w = part_matrix(e, part);
    memcpy(b->r, w.r, sizeof(b->r));
    memcpy(b->t, w.t, sizeof(b->t));
    e->dark_parts |= 1u << part; // no more on the body
    return b;
}

void bursts_reset(void) { memset(bursts, 0, sizeof(bursts)); }

void bursts_tick(void) // 0x800281e4
{
    for (Burst *b = bursts; b < bursts + MAX_BURSTS; b++) {
        if (!b->on)
            continue;
        if (++b->tick >= BURST_TICKS || !enemies[b->slot].active) {
            b->on = 0;
            continue;
        }
        b->up += b->down;
        b->t[1] += b->up;
        b->out += b->brake;
        if (b->out < 0)
            b->out = 0;
        b->t[0] += (b->out * cosLerp(b->dir)) >> 12;
        b->t[2] -= (b->out * sinLerp(b->dir)) >> 12;
    }
}

// its triangles, each (a quarter of the normal of its first corner, whole numbers) x table
// 0x800960ac away from its place
static void burst_lists(const EnemyType *t, int mesh, int far)
{
    const Model *m = &t->model;
    for (int p = 0; p < t->pages; p++) {
        uint32_t off = m->lists[mesh * t->pages + p];
        if (!off)
            continue;
        const uint32_t *w = (const uint32_t *)((const uint8_t *)m->data + off);
        uint32_t len = *w++, k = 0, normal = 0;
        int corners = 3, corner = 0, d[3] = { 0, 0, 0 };
        glBindTexture(0, t->tex[p]);
        while (k < len) {
            uint32_t ids = w[k++];
            for (int c = 0; c < 4; c++) {
                int cmd = (ids >> (8 * c)) & 0xFF;
                if (cmd == 0x40) {
                    corners = w[k] == 1 ? 4 : 3;
                    corner = 0;
                    glBegin(w[k++]);
                } else if (cmd == 0x21) {
                    normal = w[k++];
                } else if (cmd == 0x22) {
                    glTexCoord2t16(w[k] & 0xFFFF, w[k] >> 16);
                    k++;
                } else if (cmd == 0x23) {
                    for (int q = 0; q < 3 && corner == 0; q++)
                        d[q] = ((int32_t)(normal << (22 - 10 * q)) >> 29) * far;
                    glVertex3v16((int16_t)(w[k] + d[0]), (int16_t)((w[k] >> 16) + d[1]), (int16_t)(w[k + 1] + d[2]));
                    k += 2;
                    corner = corner + 1 < corners ? corner + 1 : 0;
                } else if (cmd == 0x20 || cmd == 0x14) {
                    k++;
                }
            }
        }
        glEnd();
    }
}

void bursts_draw(const Enemy *e, int slot, int poly_id, int reserve_vertices, int reserve_polygons)
{
    static const int16_t far[BURST_TICKS] = { 30, 59, 87, 114, 140, 165, 189, 212, 234, 255, 275, 294, 312, 329, 345,
                                              360, 374, 387, 399, 410, 420, 429, 437, 444, 450, 455, 459, 462, 464, 465 };
    for (const Burst *b = bursts; b < bursts + MAX_BURSTS; b++) {
        if (!b->on || b->slot != slot)
            continue;
        while (GFX_BUSY)
            ;
        if (GFX_VERTEX_RAM_USAGE + 360 + reserve_vertices > VERTEX_LIMIT || GFX_POLYGON_RAM_USAGE + 120 + reserve_polygons > POLYGON_LIMIT)
            break;
        glPolyFmt(POLY_ALPHA(31) | POLY_CULL_NONE | POLY_ID(poly_id));
        glColor3b(b->rgb[0] < 128 ? b->rgb[0] * 2 : 255, b->rgb[1] < 128 ? b->rgb[1] * 2 : 255,
                  b->rgb[2] < 128 ? b->rgb[2] * 2 : 255);
        glPushMatrix();
        glTranslatef32(b->t[0], b->t[1], b->t[2]);
        gm_turn_gl(b->r);
        if (b->scale != 4096)
            glScalef32(b->scale, b->scale, b->scale);
        burst_lists(&types[e->type], b->part, far[b->tick]);
        glPopMatrix(1);
        glColor3b(255, 255, 255);
    }
}
