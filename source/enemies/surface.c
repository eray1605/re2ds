// re2ds - walls and ceilings as ground: the lickers and the spiders walk on them.
#include <nds.h>
#include <stdint.h>

#include "surface.h"
#include "anim.h"
#include "assets.h"
#include "game.h"
#include "kinds.h"
#include "move.h"
#include "state.h"

// a model-space vector in the world: R(surface) * Ry(dir) * (x, y, z)
void surface_vec(const Enemy *e, int32_t x, int32_t y, int32_t z, int32_t out[3])
{
    int32_t c = cosLerp(e->dir), s = sinLerp(e->dir);
    int32_t rx = (c * x + s * z) >> 12, rz = (c * z - s * x) >> 12;
    switch (e->surface) {
    case SURF_WALL + 0: out[0] = -y; out[1] = rx; out[2] = rz; break;
    case SURF_WALL + 1: out[0] = rx; out[1] = -rz; out[2] = y; break;
    case SURF_WALL + 2: out[0] = y; out[1] = -rx; out[2] = rz; break;
    case SURF_WALL + 3: out[0] = rx; out[1] = rz; out[2] = -y; break;
    case SURF_CEILING: out[0] = -rx; out[1] = -y; out[2] = rz; break;
    default: out[0] = rx; out[1] = y; out[2] = rz; break;
    }
}

// R(surface) on the matrix stack, before the turn about y (the spiders
// turn their model themselves: roll and tilt)
void surface_turn(const Enemy *e)
{
    if (is_spider(e))
        return;
    switch (e->surface) {
    case SURF_WALL + 0: glRotateZi(8192); break;
    case SURF_WALL + 1: glRotateXi(8192); break;
    case SURF_WALL + 2: glRotateZi(-8192); break;
    case SURF_WALL + 3: glRotateXi(-8192); break;
    case SURF_CEILING: glRotateZi(16384); break;
    }
}

// The room's light for an enemy: from where its part 0 is (FUN_80026598: part + 0x5c)
int light_body(const Enemy *e)
{
    int32_t o[3] = { 0, 0, 0 }, c = cosLerp(e->dir), s = sinLerp(e->dir);
    if (e->pose_valid) {
        o[0] = (c * e->pose_ofs[0] + s * e->pose_ofs[2]) >> 12;
        o[1] = e->pose_ofs[1];
        o[2] = (-s * e->pose_ofs[0] + c * e->pose_ofs[2]) >> 12;
    }
    int32_t x = o[0], y = o[1], z = o[2];
    if (!is_spider(e)) // as surface_turn
        switch (e->surface) {
        case SURF_WALL + 0: x = -o[1], y = o[0]; break;
        case SURF_WALL + 1: y = -o[2], z = o[1]; break;
        case SURF_WALL + 2: x = o[1], y = -o[0]; break;
        case SURF_WALL + 3: y = o[2], z = -o[1]; break;
        case SURF_CEILING: x = -o[0], y = -o[1]; break;
        }
    return game_light_character(e->x + x, e->y + y, e->z + z);
}

// the middle of the body: above the feet, below a ceiling, beside a wall
int32_t body_y(const Enemy *e, int32_t up)
{
    return e->surface == SURF_CEILING ? e->y + up : on_wall(e) ? e->y : e->y - up;
}

// root motion on the surface, no room collision (the wall crawl keeps it on
// its box side; FUN_80014d94). turned: along dir + 180 degrees.
int surface_step(Enemy *e, int turned)
{
    int32_t m[3], w[3];
    int done = anim_motion(e, m);
    if (turned) {
        m[0] = -m[0];
        m[2] = -m[2];
    }
    surface_vec(e, m[0], m[1], m[2], w);
    e->x += w[0];
    e->y += w[1];
    e->z += w[2];
    return done;
}

// the coordinate of side s of a box (FUN_8004cd24)
int32_t box_face(const RoomBox *b, int side)
{
    switch (side & 3) {
    case 0: return b->x + b->w;
    case 1: return b->z;
    case 2: return b->x;
    default: return b->z + b->d;
    }
}

// the side of the box nearest (x, z): the box cut along its diagonals (FUN_8004c8b8)
int box_side(const RoomBox *b, int32_t x, int32_t z)
{
    int32_t s = b->w ? (int32_t)((int64_t)b->d * (x - b->x) / b->w) : 0;
    int32_t dz0 = z - b->z, dz1 = z - (b->z + b->d);
    if (s < dz0)
        return -s < dz1 ? 3 : 2;
    return dz1 < -s ? 1 : 0;
}

// does the box hold (x, z) within r on floor level `level`, with a flag of
// mask? (FUN_80048964)
int box_near(const RoomBox *b, int32_t x, int32_t z, int32_t r, uint32_t level, uint16_t mask)
{
    return (b->flag & mask) && (b->floors & level) && x >= b->x - r && x < b->x + b->w + r &&
           z >= b->z - r && z < b->z + b->d + r;
}

// the floor level bit of a height (obj+0x106)
uint32_t level_bit(int32_t y)
{
    int level = -y / 1800;
    return 1u << (level < 0 ? 0 : level > 31 ? 31 : level);
}

uint32_t wall_ahead(Enemy *e)
{
    int32_t f[3];
    surface_vec(e, 2200, 0, 0, f); // 0x801073c0
    e->heading = ((angle_re2(f[0], f[2]) + 0x100) & 0xC00) >> 10;
    int32_t x = e->x + f[0], z = e->z + f[2];
    uint32_t bit = level_bit(e->y);
    int n;
    const RoomBox *boxes = game_room_boxes(&n);
    int b = 0;
    while (b < n && !box_near(&boxes[b], x, z, 10, bit, BOX_CLIMB))
        b++;
    if (b == n)
        return WA_EDGE;
    uint32_t r = WA_ON;
    for (b = 0; b < n; b++) {
        if (!box_near(&boxes[b], x, z, 10, bit, BOX_CLIMB | BOX_ENEMY))
            continue;
        if (!(boxes[b].flag & BOX_CLIMB)) {
            r |= WA_STOP;
            continue;
        }
        int side = box_side(&boxes[b], x, z);
        if (b + 1 == e->wall_box) {
            if (wall_side(e) & 1)
                e->z = box_face(&boxes[b], wall_side(e));
            else
                e->x = box_face(&boxes[b], wall_side(e));
        } else {
            e->wall_box = b + 1;
            if ((side ^ wall_side(e)) & 1)
                return side;
        }
    }
    return r;
}

// Onto another side after a corner (licker state 7 sub 4 / 6): the whole
// thing turns k quarters about y in world space, so the side and the facing
// both move on by k; then it stands dist on along the new side (0x69d into a
// corner, 0x670 round an edge), on the face of its box.
void wall_turn(Enemy *e, int k, int dist)
{
    int side = (wall_side(e) + k) & 3;
    int a = ((e->heading + k) & 3) * 8192;
    int n;
    const RoomBox *boxes = game_room_boxes(&n);
    const RoomBox *b = e->wall_box > 0 && e->wall_box <= n ? &boxes[e->wall_box - 1] : NULL;
    if (side & 1) {
        e->x += (dist * cosLerp(a)) >> 12;
        if (b)
            e->z = box_face(b, side);
    } else {
        e->z -= (dist * sinLerp(a)) >> 12;
        if (b)
            e->x = box_face(b, side);
    }
    e->surface = SURF_WALL + side;
    e->dir = (e->dir + k * 8192) & 32767;
}

// Back on the floor, upright (FUN_80019e54 clears the turn; the facing stays)
void surface_leave(Enemy *e)
{
    e->surface = SURF_FLOOR;
    e->wall_box = 0;
    e->lk_climbed = 0;
}
