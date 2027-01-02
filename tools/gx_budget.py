"""Vertices and polygons: the worst picture of every room of disc 1 against what the DS holds.

A frame is Leon, the camera's masks, the objects in its view area, the effects and the enemies of the
worst arrival (room_spawns.py; the partner is one of them), counted from the converted files as the
hardware does: a face turned away from the camera is culled and takes nothing (cull_models), a quad
is 4 vertices, a triangle 3. How many faces of a model look at the camera is the most over 16
directions around it at three heights, in its bind pose; an object is seen from where the camera is.

Two pictures per room: `placed`, who stands in the camera's view area where the script puts them, and
`all`, everybody of that arrival in one view (they walk, so this is the upper end). enemy_draw stops
at VERTEX_LIMIT / POLYGON_LIMIT, nearest first: the farthest are missing when `all` is above it.

Usage: python3 -I tools/gx_budget.py [--all] [ROOM ...]
"""
import argparse
import functools
import math
import os
import re
import struct
import sys

HERE = os.path.dirname(os.path.abspath(__file__))
sys.path.insert(0, HERE)
import room_spawns  # noqa: E402
from heap_rooms import CHESTS, SOURCE, content  # noqa: E402

EFFECTS = 24            # quads at once: blood, smoke, a fire (a guess; at most 96 + 4)
SHADOW = 4              # vertices, one polygon each
WEAPONS = range(0x13)
SIZES = {0x14: 1, 0x20: 1, 0x21: 1, 0x22: 1, 0x23: 2, 0x40: 1}
source = open(os.path.join(SOURCE, "enemies", "draw.h")).read()
VERTEX_LIMIT, POLYGON_LIMIT = (int(re.search(r"#define %s (\d+)" % n, source)[1]) for n in ("VERTEX_LIMIT", "POLYGON_LIMIT"))
VIEWS = [(math.cos(a) * math.cos(h), math.sin(h), math.sin(a) * math.cos(h))
         for h in (0, 0.35, 0.8) for a in (k * math.pi / 8 for k in range(16))]


def faces(d, at):
    """a packed display list: [(corners, normal into the model)]"""
    n, = struct.unpack_from("<I", d, at)
    w = struct.unpack_from("<%dI" % n, d, at + 4)
    out, k, per, v = [], 0, 3, []
    while k < n:
        ids = w[k]
        k += 1
        for c in range(4):
            cmd = ids >> 8 * c & 0xFF
            if cmd == 0x40:
                per, v = 4 if w[k] == 1 else 3, []
            elif cmd == 0x23:
                v.append(struct.unpack("<3h", struct.pack("<2I", w[k], w[k + 1])[:6]))
                if len(v) == per:
                    a, b = [v[1][i] - v[0][i] for i in range(3)], [v[2][i] - v[0][i] for i in range(3)]
                    out.append((per, (a[1] * b[2] - a[2] * b[1], a[2] * b[0] - a[0] * b[2], a[0] * b[1] - a[1] * b[0])))
                    v = []
            k += SIZES.get(cmd, 0)
    return out


def most_seen(all_faces):
    best = (0, 0)
    for x, y, z in VIEWS:       # the way the camera looks
        seen = [n for n, f in all_faces if f[0] * x + f[1] * y + f[2] * z > 0]
        best = max(best, (sum(seen), len(seen)))
    return best


@functools.lru_cache(None)
def model(path):
    """(vertices, polygons) of a character"""
    d = content(path)
    if not d:
        return 0, 0
    _, bones, pages, _, _, off_bones, off_lists = struct.unpack_from("<IHHHHII", d)
    lists = struct.unpack_from("<%dI" % (bones * pages), d, off_lists)
    return most_seen([f for at in lists if at for f in faces(d, at)])


@functools.lru_cache(None)
def objects(room):
    d = content("room/room%s0_obj.bin" % room)
    if len(d) < 8:
        return []
    count, textures = struct.unpack_from("<HH", d, 4)
    lists = [struct.unpack_from("<I", d, 8 + 8 * textures + 8 * n + 4)[0] for n in range(count)]
    return [faces(d, at) if at else [] for at in lists]


def object_seen(all_faces, camera, at, turn):
    """what the camera sees of an object at (x, y, z), turned by the PS1 angle"""
    if not in_picture(camera, at, 2000):
        return 0, 0
    d = [at[k] - camera[k] for k in range(3)]
    c, s = math.cos(turn * math.pi / 2048), math.sin(turn * math.pi / 2048)
    x, y, z = c * d[0] - s * d[2], d[1], s * d[0] + c * d[2]    # in the object's own frame
    seen = [n for n, f in all_faces if f[0] * x + f[1] * y + f[2] * z > 0]
    return sum(seen), len(seen)


def in_picture(camera, at, margin):
    """within margin of what a 320 x 240 picture at the distance camera[6] shows"""
    f = [camera[3 + k] - camera[k] for k in range(3)]
    n = math.sqrt(sum(v * v for v in f)) or 1
    f = [v / n for v in f]
    flat = math.hypot(f[0], f[2]) or 1e-9
    r = (f[2] / flat, 0, -f[0] / flat)
    u = (f[1] * r[2], f[2] * r[0] - f[0] * r[2], -f[1] * r[0])
    d = [at[k] - camera[k] for k in range(3)]
    ahead, side, up = (sum(a * b for a, b in zip(d, v)) for v in (f, r, u))
    return ahead > -margin and abs(side) - margin < max(ahead, 0) * 160 / camera[6] and \
        abs(up) - margin < max(ahead, 0) * 120 / camera[6]


def water_tiles():
    c = open(os.path.join(SOURCE, "main.c")).read()
    shapes = re.findall(r"\{ (\d+), (\d+), (\w+) \}", c[c.index("water_shapes[15] = {"):c.index("static const uint16_t water_rows")])
    rows = re.findall(r"\{ (0x[^}]+) \}", c[c.index("water_rows[2][10] = {"):c.index("#define OBJ_POLY_ID")])
    many = [sum(bin(int(v, 16)).count("1") for v in r.split(",") if v.strip()) for r in rows]
    return [int(h) * bin(int(r, 0)).count("1") if int(r, 0) else many[i != 0] for i, (_, h, r) in enumerate(shapes)]


WATER = water_tiles()


def cameras(room):
    """the view area (or None), the masks and (eye, look at, distance of the picture) of each camera"""
    d, out = room.data, []
    for cam in range(room.cameras):
        area = None
        for i in range(d[7]):
            at = 60 + 28 * room.cameras + 20 * i
            if d[at] == cam:
                area = struct.unpack_from("<8h", d, at + 4)
                break
        packed = content("mask/room%s_cam%02d.bin" % (room.name, cam))
        camera = struct.unpack_from("<6iH", d, 60 + 28 * cam)
        out.append((area, struct.unpack_from("<H", unpack(packed), 4)[0] if packed else 0, camera))
    return out


def unpack(d):
    """the first 8 bytes of an LZ77 file"""
    out, k = bytearray(), 4
    while len(out) < 8:
        flags = d[k]
        k += 1
        for b in range(8):
            if flags >> (7 - b) & 1:
                n, back = (d[k] >> 4) + 3, ((d[k] & 15) << 8 | d[k + 1]) + 1
                k += 2
                for _ in range(n):
                    out.append(out[-back])
            else:
                out.append(d[k])
                k += 1
    return bytes(out)


def inside(area, x, z):
    """in_view_area"""
    if not area:
        return True
    xs, zs = area[:4], area[4:]
    ax, az = x - xs[0], z - zs[0]
    x1, z1, x2, z2, x3, z3 = xs[1] - xs[0], zs[1] - zs[0], xs[2] - xs[0], zs[2] - zs[0], xs[3] - xs[0], zs[3] - zs[0]
    return x1 * az <= z1 * ax and x3 * az >= z3 * ax and (z1 - z2) * (ax - x2) <= (x1 - x2) * (az - z2) and \
        (x3 - x2) * (az - z2) <= (z3 - z2) * (ax - x2)


def placed_objects(room):
    """{number: [((x, y, z), turn, flags, type, shape, on something)]} over all the scripts"""
    out = {}
    for b in (room.init, room.main):
        for code, start in b:
            for _, op, ins in room_spawns.instructions(code, start):
                if op == 45 and ins[1] != 255:
                    out.setdefault(ins[1], set()).add((tuple(room_spawns.s16(ins, k) for k in (14, 16, 18)), room_spawns.s16(ins, 22),
                                                       room_spawns.u16(ins, 10), ins[2], ins[8], ins[7]))
    return out


def add(*costs):
    return tuple(sum(c) for c in zip(*costs))


def room_costs(room):
    leon = max(model("model/leon_w%02x.bin" % w) for w in WEAPONS)
    costs, placed = objects(room.name), placed_objects(room)
    visits, _ = room_spawns.visits(room)
    best = None
    for cam, (area, masks, camera) in enumerate(cameras(room)):
        things = (0, 0)
        for n, places in placed.items():
            if n >= len(costs):
                continue
            most = (0, 0)
            for at, turn, flags, kind, shape, on in places:
                if kind == 1 and shape < len(WATER):
                    most = max(most, (4 * WATER[shape], WATER[shape]))
                elif on:                                        # wherever it is held
                    most = max(most, most_seen(costs[n]))
                elif kind == 1 or flags & 0x10 or inside(area, at[0], at[2]):
                    most = max(most, object_seen(costs[n], camera, at, turn))
            things = add(things, most)
        fixed = add(leon, (4 * masks, masks), things, (4 * EFFECTS, EFFECTS), (SHADOW, 1))
        for arrival, later in visits.items():
            for spawns in [arrival] + [arrival | frozenset(s) for s in ([later] if later else [])]:
                who = [(add(model("model/em%02x.bin" % s.type), (SHADOW, 1)), s) for s in spawns]
                everybody = add(fixed, *[c for c, _ in who])
                here = add(fixed, *[c for c, s in who
                                    if inside(area, s.x, s.z) and in_picture(camera, (s.x, s.y - 900, s.z), 1200)])
                key = (max(everybody[0] / VERTEX_LIMIT, everybody[1] / POLYGON_LIMIT), here)
                if best is None or key > best[0]:
                    best = key, cam, leon, (4 * masks, masks), things, who, here, everybody
    return best


def main():
    p = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    p.add_argument("--all", action="store_true", help="every room, not the 15 fullest")
    p.add_argument("rooms", nargs="*")
    a = p.parse_args()
    rows = sorted(((room_costs(r), r.name) for r in room_spawns.rooms([n.lower() for n in a.rooms])),
                  key=lambda r: -r[0][0][0])
    print("limits of enemy_draw: %d vertices, %d polygons (the DS: 6144, 2048)" % (VERTEX_LIMIT, POLYGON_LIMIT))
    print("room cam |  all: v    p | placed: v    p | Leon v  masks  objects | enemies (vertices each)")
    for (key, cam, leon, masks, things, who, here, everybody), name in rows if a.all or a.rooms else rows[:15]:
        kinds = {}
        for c, s in who:
            label = "%02x%s" % (s.type, "p" if s.slot == room_spawns.PARTNER else "")
            kinds.setdefault((label, c[0]), []).append(s)
        over = "  OVER" if everybody[0] > VERTEX_LIMIT or everybody[1] > POLYGON_LIMIT else ""
        print("%s  %3d | %6d %5d | %6d %6d | %5d  %5d  %6d  | %s%s" % (
            name, cam, *everybody, *here, leon[0], masks[0], things[0],
            ", ".join("%dx %s (%d)" % (len(v), *k) for k, v in sorted(kinds.items())), over))


if __name__ == "__main__":
    main()
