// re2ds - the enemies are drawn.
#include <nds.h>
#include <stdint.h>
#include <string.h>

#include "draw.h"
#include "acid.h"
#include "alligator.h"
#include "assets.h"
#include "birkin.h"
#include "birkin_b.h"
#include "birkin_g1.h"
#include "birkin_g2.h"
#include "burning.h"
#include "bursts.h"
#include "enemy.h"
#include "g_adult.h"
#include "game.h"
#include "ivy.h"
#include "ivy_vines.h"
#include "kinds.h"
#include "legs.h"
#include "licker.h"
#include "person.h"
#include "pieces.h"
#include "pose.h"
#include "roach.h"
#include "script.h"
#include "shadow.h"
#include "shapes.h"
#include "spider.h"
#include "spiderling.h"
#include "state.h"
#include "super_tyrant.h"
#include "surface.h"
#include "train.h"
#include "turn.h"
#include "zombie_hit.h"

#define KEEP_BONUS 1500         // drawn last frame: counts as this much nearer

// The colour of a part (+0x70, 128 = as it is) while they melt. The embryo (0x80102ecc) loses a red and
// blue a tick to 0x20, 31 ticks on (0x801030ec) all of it goes; the G adult's parts 0, 1 and 3
// (0x8010581c) one in three ticks, to 40 60 40: both turn green.
static int melt_colour(const EnemyType *t, const Enemy *e, int part, uint8_t rgb[3])
{
    int c = 128 - e->body_dark, rb, g = c;
    if (t->type == TYPE_G_EMBRYO) {
        int n = (4096 - e->flat[1]) / 40, late = e->sub == 3 && e->timer >= 31 ? e->timer - 30 : 0;
        rb = c - n > 0x20 ? c - n : 0x20;
        if (late) {
            rb = 0x10 - late;
            g = c - 0x30 - late;
        }
    } else if (t->type == TYPE_G_ADULT && (part < 2 || part == 3)) {
        int n = e->sub == 3 ? 64 : e->ga_count / 3 + 1;
        rb = c - (n < 64 ? n : 64);
        g = c - (n < 32 ? n : 32);
    } else {
        return 0;
    }
    rgb[0] = rgb[2] = (uint8_t)(rb < 0 ? 0 : rb);
    rgb[1] = (uint8_t)(g < 0 ? 0 : g);
    return 1;
}

// Melting (part flag 0x2000, 0x80026e0c): each part keeps its place and is scaled along the
// room's axes: wider, and flat on the floor.
static void draw_flat(const EnemyType *t, const Enemy *e)
{
    for (int b = 0; b < t->model.header->num_bones && b < POSE_BONES; b++) {
        if ((b < 16 && (e->hide_bones >> b & 1)) || (e->dark_parts >> b & 1))
            continue;
        GmMtx w = part_matrix(e, b);
        glPushMatrix();
        glTranslatef32(w.t[0], w.t[1], w.t[2]);
        if (!(b == GA_SAC && t->type == TYPE_G_ADULT)) // that one swells instead
            glScalef32(e->flat[0], e->flat[1], e->flat[0]);
        gm_turn_gl(w.r);
        uint8_t rgb[3];
        int own = melt_colour(t, e, b, rgb);
        if (own)
            game_light_part(rgb);
        gm_lists(t, b);
        if (own)
            game_light_part(NULL);
        glPopMatrix(1);
    }
}

// a dropped part: its bones alone, in the pose it fell in, lower by its drop
static void draw_piece(const EnemyType *t, const Enemy *e, const Piece *pc)
{
    Enemy g = *e;
    memcpy(g.pose_rot, pc->rot, sizeof(pc->rot));
    memcpy(g.pose_ofs, pc->ofs, sizeof(pc->ofs));
    g.hide_bones = (uint16_t)~pc->mask;
    g.stump = 0;
    g.dark_parts = ~pc->mask; // the parts from 16 on too: the grown G embryo has 23
    g.parts_off = 0;
    g.flinch = 0;
    g.ga_grow = 0;
    memset(&g.neck, 0, sizeof(g.neck));
    if (g.melted & pc->mask) { // where it is, for melt_list
        g.x = pc->x;
        g.y = pc->y + pc->drop;
        g.z = pc->z;
        g.dir = pc->dir;
        g.drip_floor = pc->floor;
    }
    if (pc->flat[0]) {
        memcpy(g.flat, pc->flat, sizeof(g.flat));
        g.x = pc->x;
        g.y = pc->y + pc->drop;
        g.z = pc->z;
        g.dir = pc->dir;
        g.roll = g.tilt = 0;
        draw_flat(t, &g);
        return;
    }
    glPushMatrix();
    glTranslatef32(pc->x, pc->y + pc->drop, pc->z);
    glRotateYi(pc->dir);
    for (int b = 0; b < t->model.header->num_bones; b++)
        if (t->model.bones[b].parent < 0)
            draw_bone(t, &g, b);
    glPopMatrix(1);
}

// Parts with flag 0x1000 are lit where each of them is, not where part 0 is (0x80026c04: the part's
// own +0x5c): all of the alligator's (0x801005a4) and the legs left standing (0x80106cf8).
static struct {
    const Enemy *e;             // whose parts are drawn so now
    uint32_t parts, format;     // glPolyFmt without its lights
    int dim;
    int32_t at[POSE_BONES][3];  // where each part is
} apart;

// e's parts are lit one by one from now on, until apart.e is NULL. The places as bone_point has them,
// all in one pass: a part comes after the one it hangs on.
static void lit_apart(const EnemyType *t, const Enemy *e, uint32_t parts, uint32_t format, int dim)
{
    static int32_t turn[POSE_BONES][3][3];
    static const int32_t none[3][3] = { { 4096, 0, 0 }, { 0, 4096, 0 }, { 0, 0, 4096 } };
    const Model *m = &t->model;
    int bones = m->header->num_bones, bend = is_alligator(e);
    int32_t c = cosLerp(e->dir), s = sinLerp(e->dir);
    if (bones > POSE_BONES)
        return;
    for (int b = 0; b < bones; b++) {
        const ModelBone *bone = &m->bones[b];
        int32_t (*r)[3] = turn[b], (*up)[3] = bone->parent < 0 ? (int32_t (*)[3])none : turn[bone->parent];
        int32_t p[3] = { bone->pos[0], bone->pos[1], bone->pos[2] }, *at = apart.at[b];
        if (bone->parent < 0)
            for (int k = 0; k < 3; k++)
                p[k] = e->pose_ofs[k];
        for (int k = 0; k < 3; k++)
            at[k] = ((up[k][0] * p[0] + up[k][1] * p[1] + up[k][2] * p[2]) >> 12) +
                    (bone->parent < 0 ? 0 : apart.at[bone->parent][k]);
        int16_t rot[3] = { e->pose_rot[b][0], e->pose_rot[b][1], e->pose_rot[b][2] };
        if (bend && (b == 6 || b == 7))
            rot[2] = (rot[2] + e->ag_bend[b - 6] * 8) & 32767; // as draw_bone
        bone_turn(up, rot, r);
    }
    for (int b = 0; b < bones; b++) {
        int32_t x = apart.at[b][0], z = apart.at[b][2];
        apart.at[b][0] = e->x + ((c * x + s * z) >> 12);
        apart.at[b][1] += e->y;
        apart.at[b][2] = e->z + ((-s * x + c * z) >> 12);
    }
    apart.e = e;
    apart.parts = parts;
    apart.format = format;
    apart.dim = dim;
}

// The legs left standing: the zombie's model in their pose from key 20,
// all but parts 1-7 left out.
static void draw_legs(const EnemyType *t, const Enemy *e, const Legs *l, uint32_t format, int dim)
{
    Enemy g = *e;
    memcpy(g.pose_rot, l->rot, sizeof(l->rot));
    memcpy(g.pose_ofs, l->ofs, sizeof(l->ofs));
    g.hide_bones = (uint16_t)~LEG_BONES;
    g.flinch = 0;
    g.x = l->x;
    g.y = l->y;
    g.z = l->z;
    g.dir = l->dir;
    g.roll = g.tilt = 0;
    lit_apart(t, &g, LEG_BONES, format, dim);
    glPushMatrix();
    glTranslatef32(l->x, l->y, l->z);
    glRotateYi(l->dir);
    for (int b = 0; b < t->model.header->num_bones; b++)
        if (t->model.bones[b].parent < 0)
            draw_bone(t, &g, b);
    apart.e = NULL;
    glPopMatrix(1);
}

// A light set while a part's matrix is current: its direction goes through the current matrix, so the
// camera's, kept here for the enemies' drawing, stands in for that long. (Skins use slots 16 on.)
#define CAMERA_SLOT 30
static int light_from_camera(const Enemy *e, const int32_t *at)
{
    glPushMatrix();
    glRestoreMatrix(CAMERA_SLOT);
    int bits = at ? game_light_character(at[0], at[1], at[2]) : light_body(e);
    glPopMatrix(1);
    return bits;
}

static void light_part_alone(const Enemy *e, int bone)
{
    game_light_dim(apart.dim);
    glPolyFmt(apart.format | light_from_camera(e, apart.at[bone]));
}

// the moth's burnt wings: meshes 13-16 (em2ds.py keeps them as roots of their own), drawn
// in place of parts 3-6 once they are burnt off (0x80103060)
#define MO_STUMP_FIRST 13
#define MO_STUMP_FOR 3

// What Ada and Sherry wear at part 0 once the story is that far: Ada's part 16 at her hip
// (0x80059294; flag 3:0x50), Sherry's 15, her pendant (0x800595dc; flag 4:0xff)
static void draw_worn(const EnemyType *t, const Enemy *e)
{
    int ada = t->type == TYPE_ADA || t->type == TYPE_ADA2;
    if (t->extra <= ada || !(ada ? flag_get(3, 0x50) : is_girl(e) && flag_get(4, 0xFF)))
        return;
    glPushMatrix();
    if (ada)
        glTranslatef32(66, -654, 0);
    else
        glTranslatef32(8, -429, 0);
    gm_lists(t, t->model.header->num_bones + ada);
    glPopMatrix(1);
}

#define POLY_DEPTH_EQUAL (1 << 14) // drawn where the depth is the same
// Is a skin half way to another one? (main.c blends the polygons with each other then)
int enemy_skin_fades(void)
{
    for (int i = 0; i < MAX_ENEMIES; i++)
        if (present(&enemies[i]) && types[enemies[i].type].turns && enemies[i].zombified &&
            enemies[i].zombified < TURN_TICKS)
            return 1;
    return 0;
}

static uint32_t turn_format;    // glPolyFmt of the one drawn now, without its lights (turn_over)

// the parts' colours after an acid round (0x80106250, part + 0x70)
static const uint8_t *acid_colour(int bone)
{
    static const uint8_t rgb[3][3] = { { 0x40, 0x40, 0x1E }, { 0x50, 0x50, 0x28 }, { 0x60, 0x60, 0x32 } };
    return bone == 0 || bone == 1 || bone == BONE_HEAD ? rgb[0] : bone == 2 || bone == 5 ? rgb[1] :
           bone == 9 || bone == 12 ? rgb[2] : NULL;
}

// A melting part's display list (0x8002cf24 / 0x8002d294): each polygon's first corner lower by drip
// in the room, but not below the floor
static void melt_list(const uint32_t *w, GmMtx at, int drip, int32_t floor)
{
    uint32_t len = *w++, k = 0;
    int corners = 3, corner = 0;
    while (k < len) {
        uint32_t ids = w[k++];
        for (int c = 0; c < 4; c++) {
            int cmd = (ids >> (8 * c)) & 0xFF;
            if (cmd == 0x40) {
                corners = w[k] == 1 ? 4 : 3;
                corner = 0;
                glBegin(w[k++]);
            } else if (cmd == 0x21) {
                glNormal(w[k++]);
            } else if (cmd == 0x22) {
                glTexCoord2t16(w[k] & 0xFFFF, w[k] >> 16);
                k++;
            } else if (cmd == 0x23) {
                int32_t v[3] = { (int16_t)w[k], (int16_t)(w[k] >> 16), (int16_t)w[k + 1] };
                if (corner == 0) {
                    int32_t y = at.t[1] + ((at.r[1][0] * v[0] + at.r[1][1] * v[1] + at.r[1][2] * v[2]) >> 12);
                    int32_t d = y + drip > floor ? floor - y : drip;
                    for (int q = 0; q < 3; q++)
                        v[q] += (at.r[1][q] * d) >> 12;
                }
                glVertex3v16((int16_t)v[0], (int16_t)v[1], (int16_t)v[2]);
                k += 2;
                corner = corner + 1 < corners ? corner + 1 : 0;
            } else if (cmd == 0x20 || cmd == 0x14) {
                k++;
            }
        }
    }
    glEnd();
}

// Marvin (0x4a, room 202) turns into a zombie before the player's eyes: his meshes 15 and 17-22 are parts
// 8-14 once more with a zombie's skin (table 0x800a03f8), 16 the torn chest of all zombies, 23 the hand with the gun.
static int turn_mesh(const EnemyType *t, int bone)
{
    static const uint8_t mesh[7] = { 2, 5, 6, 7, 3, 0, 4 }; // parts 8-14, from mesh 15 on
    return t->extra > TURN_GUN && bone >= 8 && bone < 15 ? t->model.header->num_bones + mesh[bone - 8] : -1;
}

// The PS1 adds the two skins up, one getting darker as the other gets brighter (0x80059d0c); here the
// second lies over the first and gets denser: the same sum, and of the same corners, so the depth is equal.
// Not of the hand with the gun: from half way on that one lies over the zombie's and fades, as there.
static void turn_over(const EnemyType *t, const Enemy *e, int mesh, int share, int same_corners)
{
    int alpha = share * 31 / 128;
    if (alpha < 1 || !turn_format)
        return;
    glPolyFmt((turn_format & ~POLY_ALPHA(31)) | POLY_ALPHA(alpha) | (same_corners ? POLY_DEPTH_EQUAL : 0) |
              light_from_camera(e, NULL));
    gm_lists(t, mesh);
    glPolyFmt(turn_format | light_from_camera(e, NULL));
}

// in the ITCM (7.6 KB of its 32): up to 360 parts a frame, in the 8 KB cache it and what it calls push
// each other out
ITCM_CODE void draw_bone(const EnemyType *t, const Enemy *e, int bone)
{
    const Model *m = &t->model;
    const ModelBone *b = &m->bones[bone];
    if (b->parent < 0 && bone >= MO_STUMP_FIRST && is_moth(e))
        return;
    const int16_t *rot = e->pose_rot[bone < POSE_BONES ? bone : 0];
    glPushMatrix();
    if (b->parent < 0)
        glTranslatef32(e->pose_ofs[0], e->pose_ofs[1], e->pose_ofs[2]);
    else if (t->shapes && bone < 29 && (bk.hung >> bone & 1)) // 0x80026a18
        glTranslatef32(b->pos[0] * bk.scale[b->parent][0] >> 12, b->pos[1] * bk.scale[b->parent][1] >> 12,
                       b->pos[2] * bk.scale[b->parent][2] >> 12);
    else
        glTranslatef32(b->pos[0], b->pos[1], b->pos[2]);
    int bend = bone < 2 ? flinch_bend(e) : 0; // the hit: part 0 after its turn, part 1 before
    if (bone == 1 && bend)
        glRotateZi(bend * 8);
    int turn_y = rot[1], turn_z = rot[2];
    if (bone == BONE_HEAD && (e->neck.turn[0] || e->neck.turn[1]) && is_person(e)) {
        turn_y += e->neck.turn[0] * 8;
        turn_z += e->neck.turn[1] * 8;
    } else if ((bone == 6 || bone == 7) && is_alligator(e) && e->ag_bend[bone - 6]) {
        turn_z += e->ag_bend[bone - 6] * 8; // touched: its body bends (obj+0x22a / 0x228, 0x80100378)
    }
    model_turn(rot[0], turn_y, turn_z);
    if (bone == 0 && bend)
        glRotateZi(-bend * 8);
    int melts = bone < 16 && (e->melted >> bone & 1);
    int mesh = bone, wing = is_moth(e) && bone >= MO_STUMP_FOR && bone < MO_STUMP_FOR + 4;
    if (e->stump && bone == e->stump && t->extra > 0)
        mesh = m->header->num_bones; // the arm's stump
    if (e->torn && bone == 0 && t->extra > 1)
        mesh = m->header->num_bones + 1;
    if (wing && e->mo_stumps && MO_STUMP_FIRST + bone - MO_STUMP_FOR < m->header->num_bones)
        mesh = MO_STUMP_FIRST + bone - MO_STUMP_FOR;
    if (e->g1_bare && bone == G1_HAND && t->extra > 0)
        mesh = m->header->num_bones;
    if (t->chest && bone < 15) {
        if (t->chest[CH_BLOOD + bone] >= 0 && (e->ch_blood & (bone == BONE_HEAD || bone > 11 ? 2 : 1)))
            mesh = t->chest[CH_BLOOD + bone];
        else if (bone == 11 && e->ch_hand && t->chest[CH_HAND] >= 0)
            mesh = t->chest[CH_HAND];
    }
    if (bone == 11 && e->armed && t->extra > 0)
        mesh = m->header->num_bones + (t->turns ? TURN_GUN : 0);
    int over = t->turns && e->zombified && e->zombified != TURN_START ? turn_mesh(t, bone) : -1; // his part as a zombie's
    if (over >= 0 && e->zombified >= TURN_TICKS) {
        mesh = over;
        over = -1;
    }
    int gun = bone == 11 && e->armed, share = e->zombified;
    if (over >= 0 && gun && share >= 64) {
        int hand = mesh;
        mesh = over;
        over = hand;
        share = 128 - share;
    }
    int slim = e->g1_slim[0] && !(bone >= 1 && bone <= 6 && bone != 3); // all but the arm with the pipe
    int claw = e->gb_claws && bone >= GB_CLAW_FIRST && bone <= GB_CLAW_LAST;
    int own = t->shapes && bone < 29 && (bk.scaled >> bone & 1);
    int scaled = (wing && e->mo_wing_scale) || slim || claw || own || e->flat[0];
    int eye = !t->shapes ? -1 : bone == bk.eye_part[0] ? 0 : bone == bk.eye_part[1] ? 1 : -1;
    if (e->ga_grow && bone == 7 + e->ga_arm) // its arm grows again (0x80104bac)
        claw = 1;
    scaled |= claw;
    int skin = t->skin && bone == 0; // its list goes from matrix to matrix
    if (skin)
        glPushMatrix();
    if (own) {
        glPushMatrix();
        glScalef32(bk.scale[bone][0], bk.scale[bone][1], bk.scale[bone][2]);
    } else if (claw) {
        glPushMatrix();
        glScalef32(4096, e->ga_grow ? e->ga_grow : e->gb_claws, 4096);
    } else if (e->flat[0]) {
        glPushMatrix();
        glScalef32(e->flat[0], e->flat[1], e->flat[0]);
    } else if (slim) {
        glPushMatrix();
        glScalef32(e->g1_slim[0], e->g1_slim[1], e->g1_slim[0]);
    } else if (scaled) { // its own mesh only, not the parts below
        glPushMatrix();
        glScalef32(e->mo_wing_scale, e->mo_wing_scale, e->mo_wing_scale);
    }
    if (wing && e->mo_burning) { // dark while they burn (0x1f of 128, 0x80104bb4)
        game_light_dim(31 * 0x1F / 128);
        light_from_camera(e, NULL);
    }
    if (apart.e == e && (apart.parts >> bone & 1))
        light_part_alone(e, bone);
    const uint8_t *scene = e->tint && bone < TINT_PARTS ? part_tints[e->tint - 1].rgb[bone] : NULL;
    if (scene)
        game_light_part(scene);
    int tint = t->shapes && bone < 29 && (bk.tinted >> bone & 1);
    int acid = e->sp_acid && !e->charred && !e->body_dark && bone >= SP_LEG_PART(0) && bone < SP_LEG_PART(8) &&
               (e->sp_acid >> ((bone - SP_LEG_PART(0)) / 2) & 1) && is_spider(e);
    int red = sut.red && bone >= 8 && bone <= 11 && is_super_tyrant(e);
    if (tint && (t->type == TYPE_G_ADULT || (e->state == G2_PUPPET && t->type == TYPE_G2 && (bone == 4 || bone == 5))))
        part_colour(bk.tint[bone]);
    else if (tint)
        part_light(bk.tint[bone]);
    if (acid) // the lower half, the upper one
        part_colour(bone & 1 ? (const uint8_t[3]){ 0x4f, 0x2f, 0x10 } : (const uint8_t[3]){ 0x3f, 0x1f, 0x10 });
    if (red)
        part_colour((const uint8_t[3]){ 208, 80, 80 }); // 0x80102a7c
    int eaten = e->acid && !e->charred && (melts || acid_colour(bone));
    if (eaten)
        part_colour(melts ? acid_colour(0) : acid_colour(bone));
    for (int p = 0; p < t->pages && !(bone < 16 && (e->hide_bones >> bone & 1)) && !(bone < 32 && ((e->dark_parts | e->parts_off) >> bone & 1)) &&
                    !(t->shapes && bone < 32 && (bk.hidden >> bone & 1));
         p++) {
        uint32_t off = m->lists[mesh * t->pages + p];
        if (off) {
            int page = bone < 16 && e->bone_page[bone] && e->bone_page[bone] <= t->pages ? e->bone_page[bone] - 1 : p;
            glBindTexture(0, t->tex[page]);
            int look = eye >= 0 && p == bk.eye_page[eye];
            if (look)
                eye_shift(bk.eye[eye].u, bk.eye[eye].v);
            if (melts)
                melt_list((const uint32_t *)((const uint8_t *)m->data + off), part_matrix(e, bone), e->drip, e->drip_floor);
            else
                glCallList((const u32 *)((const uint8_t *)m->data + off));
            if (look)
                eye_shift(0, 0);
        }
    }
    if (over >= 0 && !((e->hide_bones | e->dark_parts | e->parts_off) >> bone & 1))
        turn_over(t, e, over, share, !gun);
    if (wing && e->mo_burning)
        light_from_camera(e, NULL);
    if (scene)
        game_light_part(NULL);
    if (tint || red || acid || eaten)
        part_light(NULL);
    if (bone == 0 && e->ch_open && t->chest) // moves with the torso (0x800588bc / 0x800589d0)
        gm_lists(t, t->chest[CH_OPEN]);
    if (scaled || skin)
        glPopMatrix(1);
    if (bone == 0 && t->type >= TYPE_ADA && t->type <= TYPE_SHERRY2)
        draw_worn(t, e);
    int slot = (int)(e - enemies); // what the part carries (main.c; the legs' copy carries nothing)
    if (slot >= 0 && slot < MAX_ENEMIES)
        game_draw_attached(slot == PARTNER_SLOT ? 1 : slot + 2, bone);
    for (int c = t->first_child[bone]; c >= 0; c = t->next_sibling[c])
        draw_bone(t, e, c);
    glPopMatrix(1);
}

// The enemies a second time in the room's mirror (0x8002df9c; room 20E's lickers), if there is
// room for them: also one beside the picture, as long as it stands in the view area
static void draw_mirrored(int reserve_vertices, int reserve_polygons)
{
    for (int i = 0; i < MAX_ENEMIES; i++) {
        Enemy *e = &enemies[i];
        const EnemyType *t = &types[e->type];
        if (!present(e) || e->hidden || (e->script_flags_hi & CHAR_HI_HIDDEN) || !t->drawable || t->skin || is_train(e))
            continue;
        while (GFX_BUSY)
            ;
        if (GFX_VERTEX_RAM_USAGE + (e->cost_v ? e->cost_v : t->vertices) + reserve_vertices > VERTEX_LIMIT ||
            GFX_POLYGON_RAM_USAGE + (e->cost_p ? e->cost_p : t->polygons) + reserve_polygons > POLYGON_LIMIT ||
            !game_mirror_begin(e->x, e->y + (e->pose_valid ? e->pose_ofs[1] : 0), e->z, 3 + i))
            continue;
        if (!e->pose_valid)
            update_pose(e);
        glTranslatef32(e->x, e->y, e->z);
        if (e->roll)
            glRotateXi(e->roll);
        surface_turn(e);
        glRotateYi(e->dir);
        if (e->tilt)
            glRotateZi(e->tilt);
        for (int b = 0; b < t->model.header->num_bones; b++)
            if (t->model.bones[b].parent < 0)
                draw_bone(t, e, b);
        game_mirror_end();
    }
}

// The cockroaches on Leon's part bone, in its matrix (main.c draw_bone; 0x80100e58: obj+0x80)
void enemy_draw_clinging(int bone)
{
    if (!roach.on)
        return;
    for (int i = 0; i < MAX_ENEMIES; i++) {
        const Enemy *e = &enemies[i];
        const EnemyType *t = &types[e->type];
        if (!present(e) || !is_roach(e) || e->state != RO_CLING || !e->ro_place || !e->pose_valid || !t->drawable)
            continue;
        const int16_t *r = roach_place[e->ro_place - 1];
        if (r[0] != bone)
            continue;
        glPushMatrix();
        glTranslatef32(r[1], r[2], r[3]);
        glRotateXi((r[4] * 8) & 32767);
        glRotateYi((r[5] * 8) & 32767);
        glRotateZi((r[6] * 8) & 32767);
        for (int b = 0; b < t->model.header->num_bones; b++)
            if (t->model.bones[b].parent < 0)
                draw_bone(t, e, b);
        glPopMatrix(1);
    }
}

void enemy_draw(int reserve_vertices, int reserve_polygons)
{
    // nearest first: simple selection on the distance to the camera
    int order[MAX_ENEMIES], n = 0;
    int32_t dist[MAX_ENEMIES];
    for (int i = 0; i < MAX_ENEMIES; i++) {
        const Enemy *e = &enemies[i];
        if (!present(e) || e->hidden || (e->script_flags_hi & CHAR_HI_HIDDEN) || !types[e->type].drawable ||
            !anim_model(e)->anims[e->anim].count || (is_roach(e) && e->state == RO_CLING))
            continue;
        if (is_train(e)) { // bigger than the view; the body first, then its tentacles
            int j = n++;
            for (; j > 0; j--) {
                order[j] = order[j - 1];
                dist[j] = dist[j - 1];
            }
            int at = is_last(e) ? 0 : n > 1 && is_last(&enemies[order[1]]) ? 1 : 0;
            if (at)
                order[0] = order[1];
            order[at] = i;
            dist[0] = dist[at] = -0x10000 + i;
            continue;
        }
        int32_t d = camera_sees(e->x, body_y(e, 900), e->z, 1200);
        // the PS1 tests only the view area; the walls are this port's (masks
        // at fixed depths) - not for what the room script shows, room 201's
        // licker passing the window outside
        if (d >= 0 && (!camera_view_area(e->x, e->z) ||
                       (!(is_licker(e) && e->state == LICK_SCRIPT) && camera_occluded(e->x, e->y, e->z))))
            d = -1;
        if (d < 0) {
            enemies[i].drawn = 0;
            enemies[i].was_visible = 0;
            continue; // off screen
        }
        if (e->drawn)
            d -= KEEP_BONUS;
        int j = n++;
        while (j > 0 && dist[j - 1] > d) {
            order[j] = order[j - 1];
            dist[j] = dist[j - 1];
            j--;
        }
        order[j] = i;
        dist[j] = d;
    }
    for (int k = 0; k < n; k++) {
        Enemy *e = &enemies[order[k]];
        const EnemyType *t = &types[e->type];
        e->drawn = 0;
        // never drawn yet: all faces, or about 60 % with culling
        int est_v = e->cost_v, est_p = e->cost_p;
        if (!est_v) {
            est_v = cull_models == POLY_CULL_NONE ? t->vertices : t->vertices * 3 / 5;
            est_p = cull_models == POLY_CULL_NONE ? t->polygons : t->polygons * 3 / 5;
        }
        while (GFX_BUSY)
            ; // the counters are exact once the geometry engine is idle
        int v0 = GFX_VERTEX_RAM_USAGE, p0 = GFX_POLYGON_RAM_USAGE;
        if (v0 + est_v + reserve_vertices > VERTEX_LIMIT || p0 + est_p + reserve_polygons > POLYGON_LIMIT)
            continue; // a cheaper one further back may still fit
        if (!e->pose_valid)
            update_pose(e);
        glStoreMatrix(CAMERA_SLOT);
        int dim = 31;
        if (is_vine(e) && e->state == IV_BURN) // its parts darken 1 a frame (0x80102048): 128 to 0
            dim = e->timer2 > 0 ? e->timer2 * 31 / 4096 : 0;
        else if (types[e->type].type == TYPE_SUPER_TYRANT && sut.dark)
            dim = 15; // 0x40 of 128
        else if (is_alligator(e) && alg.light)
            dim = alg.light * 31 / 4096;
        else if (e->charred || (e->body_dark && !is_last(e) && !e->flat_world)) // their own: gm_draw, draw_flat
            dim = (e->charred ? CHARRED_DIM : 31) - e->body_dark * 31 / 128;
        game_light_dim(dim);
        turn_format = POLY_ALPHA(e->em_fade ? e->em_fade : 31) | cull_models | POLY_ID(3 + order[k]);
        glPolyFmt(turn_format | light_body(e));
        if (is_train(e)) {
            gm_draw(t, e);
        } else if (types[e->type].type == TYPE_SUPER_TYRANT && sut.burst) {
            sut_draw(t, e);
        } else if (e->flat[0] && e->flat_world) {
            if (t->type == TYPE_G_ADULT)
                shapes_draw(t);
            glPushMatrix();
            if (e->em_scale) { // an embryo killed before it had its size
                glTranslatef32(e->x, e->y, e->z);
                glScalef32(e->em_scale, e->em_scale, e->em_scale);
                glTranslatef32(-e->x, -e->y, -e->z);
            }
            draw_flat(t, e);
            glPopMatrix(1);
        } else {
            if (types[e->type].type == TYPE_SUPER_TYRANT && t->morph && sut.shown != sut.weight) {
                morph(t, &sut.weight); // his heart beats
                sut.shown = sut.weight;
            }
            glPushMatrix();
            glTranslatef32(e->x, e->y, e->z);
            if (e->roll)
                glRotateXi(e->roll);
            surface_turn(e);
            glRotateYi(e->dir);
            if (e->tilt)
                glRotateZi(e->tilt);
            if (e->em_scale)
                glScalef32(e->em_scale, e->em_scale, e->em_scale);
            if (t->skin) {
                int32_t rot[SKIN_BONES][3];
                const int32_t ofs[3] = { e->pose_ofs[0], e->pose_ofs[1], e->pose_ofs[2] };
                for (int b = 0; b < SKIN_BONES; b++)
                    for (int c = 0; c < 3; c++)
                        rot[b][c] = e->pose_rot[b][c];
                model_skin(&t->model, t->skin, rot, ofs);
            }
            chest_shape(&types[e->type], e->ch_weight);
            shapes_draw(t);
            if (t->shapes && bk.body)
                glScalef32(bk.body, bk.body, bk.body);
            if (is_alligator(e))
                lit_apart(t, e, ~0u, POLY_ALPHA(31) | cull_models | POLY_ID(3 + order[k]), dim);
            for (int b = 0; b < t->model.header->num_bones; b++)
                if (t->model.bones[b].parent < 0)
                    draw_bone(t, e, b);
            apart.e = NULL;
            glPopMatrix(1);
            if (e->state == G1_IMPLANT && g1_scene(e))
                g1_embryo_draw(t, e);
        }
        if (legs[order[k]].on)
            draw_legs(t, e, &legs[order[k]], POLY_ALPHA(31) | cull_models | POLY_ID(3 + order[k]), dim);
        if (pieces[order[k]].on) {
            const Piece *pc = &pieces[order[k]]; // lit where it is, by itself (part flag 0x1000, 0x80026c04)
            glPolyFmt(POLY_ALPHA(31) | cull_models | POLY_ID(3 + order[k]) | game_light_character(pc->x, pc->y + pc->drop, pc->z));
            draw_piece(t, e, pc);
        }
        bursts_draw(e, order[k], 3 + order[k], reserve_vertices, reserve_polygons);
        while (GFX_BUSY)
            ;
        e->cost_v = GFX_VERTEX_RAM_USAGE - v0;
        e->cost_p = GFX_POLYGON_RAM_USAGE - p0;
        e->drawn = 1;
        if (is_ivy(e))
            ivy_vines_draw(order[k], 3 + order[k], reserve_vertices, reserve_polygons);
    }
    draw_mirrored(reserve_vertices, reserve_polygons);
    if (shadow_tex >= 0) // translucent: the DS draws them after the bodies
        for (int k = 0; k < n; k++) {
            const Shadow *s = &shadows[order[k]];
            if (enemies[order[k]].drawn && s->w && s->h && !(enemies[order[k]].script_flags & CHAR_NO_SHADOW))
                draw_shadow(&enemies[order[k]], s);
            const Legs *l = &legs[order[k]]; // 0x8010b764
            static const uint8_t grey[3] = { 0x80, 0x80, 0x80 }, blood[3] = { 0x10, 0xbf, 0xbf };
            if (enemies[order[k]].drawn && l->on && l->step && !(enemies[order[k]].script_flags & CHAR_NO_SHADOW))
                shadow_quad(l->x, l->y, l->z, l->dir, 500, 700, l->step >= LEGS_TWITCH ? blood : grey);
        }
    for (int k = 0; shadow_tex >= 0 && k < MAX_STAINS; k++) {
        static const uint8_t green[3] = { 0xbf, 0x10, 0xbf };
        if (stains[k].on)
            shadow_quad(stains[k].x, stains[k].y, stains[k].z, stains[k].dir, 200, 200, green);
    }
    for (int k = 0; k < n; k++) {
        Enemy *e = &enemies[order[k]];
        if (e->was_visible && e->was_drawn != e->drawn)
            enemy_toggles++;
        e->was_visible = 1;
        e->was_drawn = e->drawn;
    }
}
