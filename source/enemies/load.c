// re2ds - an enemy's model, animation sets and textures from the disc.
#include <nds.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "load.h"
#include "assets.h"
#include "birkin_g1.h"
#include "game.h"
#include "kinds.h"
#include "script.h"
#include "shapes.h"
#include "state.h"
#include "train.h"

void free_type(EnemyType *t)
{
    for (int p = 0; p < t->pages; p++)
        if (t->tex[p])
            glDeleteTextures(1, &t->tex[p]);
    if (t->model.data)
        asset_free(t->model.data);
    if (t->leon.data)
        asset_free(t->leon.data);
    free(t->tex_data);
    asset_free(t->skin);
    asset_free(t->morph);
    free(t->morph_at);
    asset_free(t->chest);
    for (int k = 0; k < CHEST_LISTS; k++)
        free(t->chest_at[k]);
    for (int k = 0; t->shape_parts && k < t->shapes[SH_PARTS]; k++)
        free(t->shape_parts[k].at);
    free(t->shape_parts);
    asset_free(t->shapes);
    memset(t, 0, sizeof(*t));
}

// Vertices and polygons in all display lists of a model (packed GX lists from
// tools/model2ds.py: BEGIN triangles or quads, TEXCOORD, NORMAL, VTX_16, END).
void model_gx_cost(const Model *m, int *vertices, int *polygons)
{
    int verts = 0, polys4 = 0, lists = m->header->num_bones * m->header->num_pages;
    for (int i = 0; i < lists; i++) {
        if (!m->lists[i])
            continue;
        const uint32_t *w = (const uint32_t *)((const uint8_t *)m->data + m->lists[i]);
        uint32_t n = *w++, k = 0;
        int per_poly = 3;
        while (k < n) {
            uint32_t ids = w[k++];
            for (int c = 0; c < 4; c++) {
                int cmd = (ids >> (8 * c)) & 0xFF;
                if (cmd == 0x23) {
                    verts++;
                    polys4 += per_poly == 3 ? 4 : 3; // 12 / per_poly per vertex
                    k += 2;
                } else if (cmd == 0x40) {
                    per_poly = w[k] == 1 ? 4 : 3;
                    k += 1;
                } else if (cmd == 0x20 || cmd == 0x21 || cmd == 0x22 || cmd == 0x14) {
                    k += 1;
                }
            }
        }
    }
    *vertices = verts;
    *polygons = polys4 / 12;
}

static uint16_t *find_corners(const EnemyType *t, int mesh, int corners)
{
    uint16_t *at = malloc(corners * sizeof(*at));
    int n = 0;
    for (int p = 0; at && p < t->pages; p++) {
        uint32_t off = t->model.lists[mesh * t->pages + p];
        if (!off)
            continue;
        const uint32_t *w = (const uint32_t *)((const uint8_t *)t->model.data + off);
        uint32_t base = off / 4 + 1, len = *w++, k = 0;
        while (k < len) {
            uint32_t ids = w[k++];
            for (int c = 0; c < 4; c++) {
                int cmd = (ids >> (8 * c)) & 0xFF;
                if (cmd == 0x23) {
                    if (n < corners && base + k < 65535)
                        at[n] = (uint16_t)(base + k);
                    n++;
                    k += 2;
                } else if (cmd == 0x40 || cmd == 0x20 || cmd == 0x21 || cmd == 0x22 || cmd == 0x14) {
                    k += 1;
                }
            }
        }
    }
    if (n != corners) { // not the file's mesh
        free(at);
        return NULL;
    }
    return at;
}

static void load_chest(EnemyType *t, int type)
{
    char path[64];
    uint32_t size = 0;
    snprintf(path, sizeof(path), "nitro:/model/em%02x_chest.bin", type);
    int16_t *c = asset_load(path, &size);
    int ok = c && size >= CH_DATA * 2 && c[CH_RECORDS] == CHEST_LISTS && c[CH_SHAPES] >= 2 && c[CH_PARTS] >= 0;
    uint32_t at = ok ? CH_DATA + c[CH_PARTS] * (1 + 3 * c[CH_SHAPES]) : 0;
    int lists = t->model.header->num_bones + t->extra;
    for (int k = 0; k < CH_SHAPES && ok; k++)
        ok = c[k] < lists;
    for (int k = 0; k < CHEST_LISTS && ok; k++) {
        ok = (at + 3) * 2 <= size && c[at] >= 0 && c[at] < lists && c[at + 1] > 0 && c[at + 1] <= MORPH_VERTICES && c[at + 2] > 0;
        if (ok)
            ok = (t->chest_at[k] = find_corners(t, c[at], c[at + 2])) != NULL;
        if (ok)
            at += 3 + c[CH_SHAPES] * c[at + 1] * 3 + c[at + 2];
    }
    if (ok && at * 2 == size) {
        t->chest = c;
        return;
    }
    asset_free(c);
    for (int k = 0; k < CHEST_LISTS; k++) {
        free(t->chest_at[k]);
        t->chest_at[k] = NULL;
    }
}

static void load_shapes(EnemyType *t, int type)
{
    char path[64];
    uint32_t size = 0;
    snprintf(path, sizeof(path), "nitro:/model/em%02x_shapes.bin", type);
    int16_t *c = asset_load(path, &size);
    int bones = t->model.header->num_bones, n = c && size >= 2 * SH_PLACES ? c[SH_PARTS] : 0;
    ShapePart *part = n > 0 && n <= 32 && c[SH_BONES] == bones ? calloc(n, sizeof(*part)) : NULL;
    int ok = part != NULL;
    uint32_t at = ok ? SH_PLACES + c[SH_ROWS] * bones * 3 : 0;
    for (int k = 0; k < n && ok; k++) {
        const int16_t *r = c + at;
        ok = (at + SP_ROWS) * 2 <= size && r[SP_PART] >= 0 && r[SP_PART] < bones + t->extra && r[SP_SHAPES] >= 2 &&
             r[SP_SHAPES] <= SHAPE_MAX + 1 && r[SP_VERTICES] > 0 && r[SP_VERTICES] <= MORPH_VERTICES && r[SP_CORNERS] > 0 &&
             (part[k].at = find_corners(t, r[SP_PART], r[SP_CORNERS])) != NULL;
        part[k].rec = r;
        if (ok)
            at += SP_ROWS + r[SP_SHAPES] - 1 + r[SP_SHAPES] * r[SP_VERTICES] * 3 + r[SP_CORNERS];
    }
    if (ok && at * 2 == size) {
        t->shapes = c;
        t->shape_parts = part;
        return;
    }
    for (int k = 0; k < n && part; k++)
        free(part[k].at);
    free(part);
    asset_free(c);
}

int load_type(int type)
{
    for (int i = 0; i < MAX_TYPES; i++)
        if (types[i].type == type)
            return i;
    int slot = -1;
    for (int i = 0; i < MAX_TYPES && slot < 0; i++)
        if (!types[i].type)
            slot = i;
    if (slot < 0) {
        enemy_last_error = 3;
        return -1;
    }
    EnemyType *t = &types[slot];
    char path[48];
    // where Ada is played, those with other moves to hold her (CDEMD2.EMS, tools/em2ds.py)
    static const uint8_t others[] = { 0x10, 0x12, 0x13, 0x1F, 0x20, 0x26, 0x29 };
    const char *set = game_player_type() == PLAYER_ADA && memchr(others, type, sizeof(others)) ? "_a" : "";
    snprintf(path, sizeof(path), "nitro:/model/em%02x%s.bin", type, set);
    if (!model_load(&t->model, path)) {
        enemy_last_error = t->model.data ? 2 : 1;
        if (t->model.data)
            asset_free(t->model.data);
        t->model.data = NULL;
        return -1;
    }
    t->type = type;
    t->kind = enemy_kind_of(type);
    t->pages = t->model.header->num_pages;
    t->turns = type == TYPE_MARVIN;
    int n = t->model.header->num_bones;
    memset(t->first_child, -1, sizeof(t->first_child));
    memset(t->next_sibling, -1, sizeof(t->next_sibling));
    for (int b = n - 1; b >= 0; b--) {
        int parent = t->model.bones[b].parent;
        if (parent >= 0 && parent < 64) {
            t->next_sibling[b] = t->first_child[parent];
            t->first_child[parent] = b;
        }
    }

    // display lists past the bones' (tools/model2ds.py): the first list starts right behind the table
    t->extra = 0;
    for (int k = 0; k < n * t->pages; k++)
        if (t->model.lists[k]) {
            t->extra = (int)(t->model.lists[k] - t->model.header->off_lists) / 4 / t->pages - n;
            break;
        }

    model_gx_cost(&t->model, &t->vertices, &t->polygons);

    // animation sets: u8 count, u16 first animation per set (tools/em2ds.py)
    uint32_t sets_size;
    snprintf(path, sizeof(path), "nitro:/model/em%02x%s_sets.bin", type, set);
    uint8_t *sets = asset_load(path, &sets_size);
    if (sets && sets_size >= 1) {
        t->num_sets = sets[0] < MAX_SETS ? sets[0] : MAX_SETS;
        for (int k = 0; k < t->num_sets && 3 + 2 * k <= (int)sets_size; k++)
            t->set_start[k] = sets[1 + 2 * k] | sets[2 + 2 * k] << 8;
    }
    asset_free(sets);

    uint32_t size;
    if (type == TYPE_LAST || type == TYPE_TENTACLE || type == TYPE_ADA || type == TYPE_ADA2) { // ... Ada
        snprintf(path, sizeof(path), "nitro:/model/em%02x_skin.bin", type);
        t->skin = asset_load(path, &size);
        if (t->skin && !model_skin_ok(&t->model, t->skin, size)) {
            asset_free(t->skin);
            t->skin = NULL;
        }
    }
    if (type == TYPE_LAST || type == TYPE_SUPER_TYRANT) { // the last Birkin's head, the second tyrant's heart
        snprintf(path, sizeof(path), "nitro:/model/em%02x_morph.bin", type);
        t->morph = asset_load(path, &size);
        uint16_t h[4] = { 0 };
        if (t->morph && size >= 8)
            memcpy(h, t->morph, sizeof(h));
        if (h[1] == (type == TYPE_LAST ? 5 : 2) && h[2] <= MORPH_VERTICES && size == 8u + h[1] * h[2] * 6u + h[3] * 2u)
            t->morph_at = find_corners(t, h[0], h[3]);
        if (!t->morph_at) {
            asset_free(t->morph);
            t->morph = NULL;
        }
        if (type == TYPE_LAST)
            gm_find_eyes(t);
    }
    if (type == TYPE_IRONS || type == TYPE_BEN || type == TYPE_BEN2)
        load_chest(t, type);
    if (type == TYPE_G1)
        g1_find_face(t);
    if (type == TYPE_LAST || type == TYPE_TENTACLE) { // fewer parts than Leon has
        snprintf(path, sizeof(path), "nitro:/model/em%02x_leon.bin", type);
        if (!model_load(&t->leon, path))
            t->leon.data = NULL;
    }
    if (type == TYPE_G_ADULT || type == TYPE_G1 || type == TYPE_G2 || type == TYPE_GB || type == TYPE_GLAST)
        load_shapes(t, type);
    snprintf(path, sizeof(path), "nitro:/model/em%02x_tex.bin", type);
    t->tex_data = asset_load(path, &size);
    uint32_t page_size = 512 + TEX_PAGE_WIDTH * TEX_PAGE_HEIGHT;
    // the last Birkin's first page is 256 wide (tools/em2ds.py TEXTURE_PAGES)
    uint32_t wide = size == page_size * t->pages + TEX_PAGE_WIDTH * TEX_PAGE_HEIGHT ? TEX_PAGE_WIDTH * TEX_PAGE_HEIGHT : 0;
    if (t->tex_data && t->pages <= MAX_PAGES && size == page_size * t->pages + wide) {
        DC_FlushRange(t->tex_data, size);
        for (int attempt = 0; attempt < 2; attempt++) {
            glGenTextures(t->pages, t->tex);
            t->drawable = 1;
            for (int p = 0; p < t->pages && t->drawable; p++) {
                const uint8_t *page = t->tex_data + p * page_size + (p ? wide : 0);
                glBindTexture(0, t->tex[p]);
                int clear = *(const uint16_t *)page ? 0 : GL_TEXTURE_COLOR0_TRANSPARENT; // wings, the embryo's legs
                game_texture_wait(page_size);
                if (!glTexImage2D(0, 0, GL_RGB256, wide && !p ? TEXTURE_SIZE_256 : TEXTURE_SIZE_128, TEXTURE_SIZE_256, 0,
                                  TEXGEN_TEXCOORD | clear, page + 512))
                    t->drawable = 0; // texture memory full
                else
                    glColorTableEXT(0, 0, 256, 0, 0, (const uint16_t *)page);
            }
            if (t->drawable)
                break;
            glDeleteTextures(t->pages, t->tex); // what fitted, then once more with the objects' room
            if (attempt || !game_free_object_textures()) {
                enemy_last_error = 7;
                break;
            }
        }
    } else {
        enemy_last_error = 6;
    }
    free(t->tex_data); // uploaded: VRAM holds the texture now
    t->tex_data = NULL;
    return slot;
}
