// re2ds - the way to Leon through the room's zones.
#include <math.h>
#include <nds.h>
#include <stdint.h>
#include <stdlib.h>

#include "path.h"
#include "enemy.h"
#include "state.h"

const Zone *zones;
int zone_count;

void enemy_set_zones(const void *data)
{
    zones = data ? (const Zone *)((const uint8_t *)data + 4) : NULL;
    zone_count = data ? *(const uint16_t *)data : 0;
}

// FUN_80047260: the last zone holding (x, z), -1 if none
int zone_at(int32_t x, int32_t z)
{
    for (int n = zone_count - 1; n >= 0; n--) {
        const Zone *b = &zones[n];
        if ((uint16_t)(x - b->x0) < (uint16_t)(b->x1 - b->x0) &&
            (uint16_t)(z - b->z0) < (uint16_t)(b->z1 - b->z0))
            return n;
    }
    return -1;
}

// The middle of the edge zones a and b share, and its ends. across = 1 when
// the edge runs along z (it is crossed in x).
typedef struct {
    int32_t x, z, x1, z1, x2, z2;
    int across;
} Portal;

static Portal portal(int a, int b)
{
    const Zone *p = &zones[a], *q = &zones[b];
    Portal r;
    if (p->z0 == q->z1 || p->z1 == q->z0) {
        r.z = r.z1 = r.z2 = p->z1 == q->z0 ? p->z1 : p->z0;
        r.x1 = p->x0 > q->x0 ? p->x0 : q->x0;
        r.x2 = p->x1 < q->x1 ? p->x1 : q->x1;
        r.x = (r.x1 + r.x2) / 2;
        r.across = 0;
    } else {
        r.x = r.x1 = r.x2 = p->x1 == q->x0 ? q->x0 : p->x0;
        r.z1 = p->z0 > q->z0 ? p->z0 : q->z0;
        r.z2 = p->z1 < q->z1 ? p->z1 : q->z1;
        r.z = (r.z1 + r.z2) / 2;
        r.across = 1;
    }
    return r;
}

static int32_t idist8(int32_t dx, int32_t dz) // sqrt of (dx/8)^2 + (dz/8)^2
{
    dx >>= 3;
    dz >>= 3;
    return (int32_t)sqrtf((float)dx * dx + (float)dz * dz);
}

// FUN_80047308: depth-first over the zone graph from zone a to zone b, every
// simple path; cost = city-block lengths between the edge middles, the last
// two legs as straight lines / 8 (as the PS1 adds them). Heads for the first
// edge of the cheapest path, or straight for the point after it when the
// line to that passes through the edge (its ends pulled in by 800).
static void path_goal(Enemy *e, int a, int b, int32_t tx, int32_t tz)
{
    struct { int zone; uint16_t left; int32_t x, z, cost; Portal first; } st[16];
    int depth = 0, best_cost = 0x7FFFFFFF, found = 0;
    Portal best_first = { 0 };
    int32_t best_next_x = tx, best_next_z = tz;
    st[0].zone = a;
    st[0].left = zones[a].next & ~(1u << a);
    st[0].x = e->x;
    st[0].z = e->z;
    st[0].cost = 0;
    uint16_t visited = 1u << a;
    while (depth >= 0) {
        if (!st[depth].left) {
            visited &= ~(1u << st[depth].zone);
            depth--;
            continue;
        }
        int n = __builtin_ctz(st[depth].left);
        st[depth].left &= ~(1u << n);
        if (n >= zone_count || (visited & (1u << n)))
            continue;
        Portal pt = portal(st[depth].zone, n);
        if (n == b) {
            int32_t cost = st[depth].cost + idist8(st[depth].x - pt.x, st[depth].z - pt.z) +
                           idist8(tx - pt.x, tz - pt.z);
            if (cost < best_cost) {
                best_cost = cost;
                found = 1;
                best_first = depth ? st[1].first : pt;
                best_next_x = depth == 0 ? tx : depth == 1 ? pt.x : st[2].x;
                best_next_z = depth == 0 ? tz : depth == 1 ? pt.z : st[2].z;
            }
            continue;
        }
        if (depth + 1 >= 16)
            continue;
        depth++;
        st[depth].zone = n;
        st[depth].left = zones[n].next & ~visited;
        st[depth].x = pt.x;
        st[depth].z = pt.z;
        st[depth].first = depth == 1 ? pt : st[depth - 1].first;
        st[depth].cost = st[depth - 1].cost + abs(st[depth - 1].x - pt.x) + abs(st[depth - 1].z - pt.z);
        visited |= 1u << n;
    }
    if (!found)
        return;
    // approaching an edge at a flat angle: first a point 800 short of it
    Portal f = best_first;
    int32_t gx = f.x, gz = f.z, sx = 0, sz = 0;
    if (!f.across) {
        int32_t dz = gz - e->z;
        if (dz == 0 || abs((gx - e->x) * 4096 / dz) > 10000)
            gz += dz < 0 ? 800 : -800;
        sx = 800;
    } else {
        int32_t dx = gx - e->x;
        if (dx == 0 || abs((gz - e->z) * 4096 / dx) > 10000)
            gx += dx < 0 ? 800 : -800;
        sz = 800;
    }
    // the line to the point after the edge passes between its ends: go there
    int32_t vx = best_next_x - e->x, vz = best_next_z - e->z;
    int64_t c1 = (int64_t)(f.z1 - e->z + sz) * vx - (int64_t)(f.x1 - e->x + sx) * vz;
    int64_t c2 = (int64_t)(f.z2 - e->z - sz) * vx - (int64_t)(f.x2 - e->x - sx) * vz;
    if ((c1 < 0) != (c2 < 0)) {
        gx = best_next_x;
        gz = best_next_z;
    }
    e->goal_x = gx;
    e->goal_z = gz;
    e->has_goal = 1;
}

// FUN_80046fb0 (every 8 frames): the target itself if the enemy may go
// straight (status 0x1000, no zones, same zone), else the next edge on the way.
void update_goal_at(Enemy *e, int32_t tx, int32_t tz)
{
    if ((e->flags & 0x1000) || !zone_count) {
        e->has_goal = 0;
        return;
    }
    if (e->flags & EF_HOLD)
        return;
    int a = zone_at(e->x, e->z), b = zone_at(tx, tz);
    if (a < 0 || b < 0)
        return; // keeps the last goal
    if (a == b) {
        e->has_goal = 0;
        return;
    }
    path_goal(e, a, b, tx, tz);
}

// where a crow wants to go: Leon, or the middle of a zone; by way of the zones between
void crow_goal(Enemy *e, const EnemyTarget *p, int zone)
{
    int32_t x = p->x, z = p->z;
    int from = zone_at(e->x, e->z), to = zone_at(x, z);
    if (zone >= 0 && zone < zone_count) {
        x = (zones[zone].x0 + zones[zone].x1) / 2;
        z = (zones[zone].z0 + zones[zone].z1) / 2;
        to = zone;
    } else if ((from < 0 || to < 0) && zone_count && !(e->flags & 0x1000)) {
        if (!e->cr_gx && !e->cr_gz)
            e->cr_gx = x, e->cr_gz = z;
        return; // keeps the last one
    }
    if (from != to && from >= 0 && to >= 0 && !(e->flags & 0x1000)) {
        e->has_goal = 0;
        path_goal(e, from, to, x, z);
        if (!e->has_goal)
            return;
        x = e->goal_x;
        z = e->goal_z;
    }
    e->cr_gx = x;
    e->cr_gz = z;
}
