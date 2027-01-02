"""Convert the enemy / character models of PL0/PLD/CDEMD0.EMS for the DS.

The executable's table at 0x8009328c (read from SLES_009.72) holds four
(sector, size) entries per enemy type t >= 0x10: two link variants of the
type's code overlay, the texture (TIM, 8 bpp, 2 palettes = 2 pages) and the
model (EMD). Zombies 0x10-0x1F share one code block but have their own model.

EMD: u32 directory offset, u32 count; the directory lists section offsets.
The last section is the mesh (MD1); before it come (EDD, EMR) pairs from
section 1 on: animation lists and keyframes. The first EMR carries the
skeleton, later ones only keyframes (like a PLW).

Output per type (model/emXX.bin, model/emXX_tex.bin like Leon's) plus
model/emXX_sets.bin: u8 set count, then u16 first animation per set (the
animations of all sets are stored one after another).

The last Birkin (0x36, its tentacles 0x37) has a skin over several parts and a head
that changes its shape:
- emXX_skin.bin: u16 count of matrices, then per matrix (16 bytes) u8 part A, u8 part B,
  s16 weight of A (4096 = 1), s16 offset A[3], s16 offset B[3]; the display list of
  mesh 0 restores matrix k from stack slot SKIN_SLOT + k (enemies/shapes.c draws them there).
  Ada (0x41, 0x43) has one as well: her trunk bends into the thighs and the upper arms.
- emXX_chest.bin, the chests the embryo breaks out of (0x40, 0x44, 0x46; CHESTS): all 16 bits. The
  list of the opening (a mesh past the skeleton, moved with part 0), of the other left hand (-1: none),
  of each of the 15 parts with blood on it (-1: none); shapes S, parts B, records R; B times a part
  and its place per shape; R times a list, vertices V, corners C, S * V * 3 coordinates, C vertices.
- emXX_morph.bin: u16 mesh, u16 shapes, u16 vertices, u16 corners; s16 x, y, z of every vertex
  per shape; u16 vertex of every corner in the order of the mesh's display lists.
- emXX_shapes.bin, the G adult and the Birkins that change parts (0x28, 0x30, 0x31, 0x33, 0x34; SHAPES), all 16
  bits: parts N, bones B, rows R of places; R * B * 3 places of the bones; then per part: its number,
  shapes S (the first is the rest), vertices V, corners C, the row of places of each shape but the
  first, S * V * 3 coordinates, C vertices. The weights are the engine's (enemies/shapes.c shape_set).

- emXX_leon.bin (0x36, 0x37; PLAYER_ALONE): Leon's moves with it, all 15 parts, no mesh.

CDEMD2.EMS holds the enemies again for the parts played as Ada (FUN_8001a460, table 0x800947a4):
the zombies, the dog and two more differ in the moves with which they hold the player. With --ada
only the types whose model is another one are written, as model/emXX_a*.bin.

Claire's enemies (disc 2) are in CDEMD1.EMS, table 0x80093cb0 there: --claire, with the executable of
tools/exe_disc2.py (which moves it to 0x80093d18).

Usage: python3 -I em2ds.py SLES_009.72 CDEMD0.EMS out_dir [--ada CDEMD2.EMS | --claire]
"""
import os
import struct
import sys

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import model2ds  # noqa: E402
import pld2json  # noqa: E402

TABLE = 0x8009328C
TABLE_ADA = 0x800947A4
TABLE_CLAIRE = 0x80093D18
POINTERS_OFF = 0            # exe_disc2.py moves the tables, not the pointers in them
EXE_BASE = 0x80010000 - 0x800   # PS-X EXE: RAM 0x80010000 at file offset 0x800
SECTOR = 2048
FIRST_TYPE, LAST_TYPE = 0x10, 0x5F
# Types whose MD1 holds more meshes than the skeleton has parts: the extra ones become
# root bones of their own (not drawn, no turns) that the engine draws in place of others.
# The moth (0x3a): meshes 13-16 are its burnt wings, copied into parts 3-6 by 0x80103060.
EXTRA_MESHES = {0x3A}
# The zombies (0x10-0x1F): mesh 15 is an arm shot off (0x80105264), 16 the chest without head
# and arms (0x80108f00). They only get display lists, no bones (that would lengthen every frame).
# Birkin's first form (0x30): mesh 16 is his hand without the pipe (0x80100434 swaps it in).
# The people (inits 0x80059294, 0x8005923c, 0x800595dc, 0x800596d8): mesh 15 is the right hand with a
# gun in it (status 0x800), of Sherry (0x45, 0x4F) her pendant; Ada's 16 hangs at her hip. Marvin (0x4A):
# 15, 17-22 are parts as a zombie's, 23 the hand with the gun (enemies/draw.c, turn_mesh).
EXTRA_LISTS = [*range(0x10, 0x20), 0x30, 0x41, 0x42, 0x43, 0x45, 0x47, 0x49, 0x4A, 0x4F]
# The last Birkin's parts past its skeleton of two, as its init sets them (0x801003cc): parent, place.
# Part 2 is the head.
EXTRA_PARTS = {0x36: [(0, 1800, 4500, 0), (0, 800, 500, 0), (2, 1698, -1398, 0), (2, 1432, -2691, 1023),
                      (2, 1430, -2284, -2078)]}
# The skin tables in the type's overlay (FUN_80018f24 / FUN_800190f0; loaded at 0x80100000)
SKINS = {0x36: [0x572C, 0x5798], 0x37: [0x5774, 0x57FC, 0x5874]}
# Ada's are in the executable (FUN_80018920), for the player's model too (plw2ds.py); so is the
# one of Leon's other clothes 0x0A
SKINS_ADA = [0x80092D80, 0x80092E14, 0x80092EA8, 0x80092F70, 0x80092FF0]
SKINS_EXE = {0x41: SKINS_ADA, 0x43: SKINS_ADA}
SKINS_0A = [0x80093254]
SKIN_ONLY = {0x37}      # its other parts are not drawn (part flag 0x4000)
SKIN_SLOT = 16          # matrix stack slots 16-30 (enemies/train.h)
# fewer parts than Leon, for whom their third set is: empty ones keep his turns ...
PLAYER_PARTS = {0x21: 15, 0x26: 15, 0x27: 15, 0x29: 15, 0x2c: 15}
PLAYER_ALONE = {0x36, 0x37}     # ... or, with over a thousand keyframes of their own, a model without a mesh for his
MORPH = {0x2b: 5, 0x36: 2} # the mesh whose shapes EMD section 0 holds (FUN_80048298): a heart, a head
SHAPES = {0x28, 0x30, 0x31, 0x33, 0x34} # ... shapes of one part (the G adult's body) or several, with the bones' places
# The people whose chest opens (routine 8 in the executable, 0x8006284c / 0x80063184): the mesh of
# the opening, the other left hand (part 11, flag 0x800), the parts whose texture goes to page 2 as
# they bleed, and the head's faces that do: (list of face numbers, its address, u, v added)
BEN = {"open": 15, "hand": None, "blood": [0, 9, 12], "head": [
    ("tri", 0x8001172C, 0, 0x85), ("quad", 0x80011748, 0, 0x85), ("tri", 0x80011750, 80, 0),
    ("quad", 0x80011754, 80, 0), ("tri", 0x8001175C, 0x44, 0x38), ("quad", 0x80011768, 0x44, 0x38)]}
IRONS = {"open": 16, "hand": 15, "blood": [0, 9, 10, 12, 13], "head": [
    ("tri", 0x800113B0, -6, 0xC0), ("quad", 0x800113D4, -6, 0xC0),
    ("tri", 0x80011548, 0, 0x2F), ("quad", 0x800113EC, 0, 0x2F)]}
CHESTS = {0x40: IRONS, 0x44: BEN, 0x46: BEN}
OVERLAY_BASE = 0x80100000
# Textures that are not one 128 pixel page per palette: (page, width in pages, palette). The last
# Birkin's has four pages and three palettes; faces of page 0 reach over into page 1.
TEXTURE_PAGES = {0x36: [(0, 2, 0), (2, 1, 1), (3, 1, 2)]}


def model_table(exe, table=None):
    out, table = {}, table or TABLE
    for t in range(FIRST_TYPE, LAST_TYPE + 1):
        o = table - EXE_BASE + 32 * (t - FIRST_TYPE)
        if o + 32 > len(exe):
            break
        tim_sec, tim_size, emd_sec, emd_size = struct.unpack_from("<4I", exe, o + 16)
        if tim_size and emd_size:
            out[t] = (tim_sec * SECTOR, emd_sec * SECTOR)
    return out


def overlay(exe, ems, t):
    """The type's code as linked for 0x80100000 (the second of the two variants)."""
    sec, size = struct.unpack_from("<2I", exe, TABLE - EXE_BASE + 32 * (t - FIRST_TYPE) + 8)
    return ems[sec * SECTOR: sec * SECTOR + size]


def skin(code, tables, mesh, base=OVERLAY_BASE):
    """Sets mesh["slots"]; returns the matrices (part A, part B, weight, offset A, offset B).
    tables: offsets in code, which is loaded at base. A later table wins (Ada's hips)."""
    matrices, slots = [], [None] * len(mesh["tri_vertices"])
    for tab in tables:
        a, b, count = struct.unpack_from("<BBH", code, tab)
        ofs_a = struct.unpack_from("<3h", code, tab + 20)
        ofs_b = struct.unpack_from("<3h", code, tab + 44)
        at = struct.unpack_from("<I", code, tab + 52)[0] - base
        for k in range(count):
            vertex, weight = struct.unpack_from("<2H", code, at + 4 * k)
            m = (a, b, weight, ofs_a, ofs_b)
            if m not in matrices:
                matrices.append(m)
            slots[vertex] = SKIN_SLOT + matrices.index(m)
    used = {v for f in mesh["faces"] for v in f["v"]}
    assert all(slots[v] is not None for v in used) and SKIN_SLOT + len(matrices) <= 31
    mesh["slots"] = slots
    return matrices


def skin_exe(exe, tables, mesh):
    return skin(exe, [t - EXE_BASE for t in tables], mesh, EXE_BASE - POINTERS_OFF)


def write_skin(prefix, matrices):
    with open(prefix + "_skin.bin", "wb") as f:
        f.write(struct.pack("<H", len(matrices)))
        for a, b, weight, ofs_a, ofs_b in matrices:
            f.write(struct.pack("<BBh3h3h", a, b, weight, *ofs_a, *ofs_b))


def model_data(ems, emd_off):
    """A model's bytes as far as they can be compared: its sections up to the directory."""
    dir_off, count = struct.unpack_from("<II", ems, emd_off)
    return ems[emd_off: emd_off + dir_off + 4 * count]


def shapes(ems, emd_off, vertices):
    """EMD section 0, second record: u32 offset, u32 stride, u16 shapes past the first."""
    dir_off = struct.unpack_from("<I", ems, emd_off)[0]
    sec = emd_off + struct.unpack_from("<I", ems, emd_off + dir_off)[0]
    base, stride, more = struct.unpack_from("<IIH", ems, sec + 12)
    out = [[struct.unpack_from("<3h", ems, sec + base + k * stride + 6 * v) for v in range(vertices)]
           for k in range(more + 1)]
    return out


def part_shapes(ems, emd_off, meshes, bones):
    """EMD section 0 (FUN_80048298): u32 mask of parts, u32 offset and u32 stride of the bones' places,
    then per part u32 offset, u32 stride, u32 shapes past the first, and for each of those u16
    weight, u16 its row of places. Returns (rows of places, [(part, rows, shapes)])."""
    dir_off = struct.unpack_from("<I", ems, emd_off)[0]
    sec = emd_off + struct.unpack_from("<I", ems, emd_off + dir_off)[0]
    mask, places, row = struct.unpack_from("<3I", ems, sec)
    at, parts = sec + 12, []
    for part in range(32):
        if mask >> part & 1:
            base, stride, more = struct.unpack_from("<3I", ems, at)
            rows = [struct.unpack_from("<H", ems, at + 14 + 4 * k)[0] for k in range(more)]
            at += 12 + 4 * more
            parts.append((part, rows, [[struct.unpack_from("<3h", ems, sec + base + k * stride + 6 * v)
                                        for v in range(len(meshes[part]["tri_vertices"]))] for k in range(more + 1)]))
    assert at == sec + places, "section 0"
    table = [[struct.unpack_from("<3h", ems, sec + places + k * row + 6 * b) for b in range(bones)]
             for k in range(1 + max(max(rows) for _, rows, _ in parts))]
    return table, parts


def write_shapes(prefix, table, parts, meshes):
    out = [len(parts), len(table[0]), len(table)]
    out += [c for row in table for place in row for c in place]
    for part, rows, forms in parts:
        out += [part, len(forms), len(forms[0]), len(meshes[part]["order"]), *rows]
        out += [c for form in forms for v in form for c in v]
        out += meshes[part]["order"]
    with open(prefix + "_shapes.bin", "wb") as f:
        f.write(struct.pack(f"<{len(out)}h", *out))


def chest(exe, meshes, c):
    """The extra display lists of CHESTS and their numbers: (meshes, open, hand, blood per part)."""
    lists, blood = [meshes[c["open"]]], [-1] * 15
    hand = -1
    if c["hand"] is not None:
        hand = 15 + len(lists)
        lists.append(meshes[c["hand"]])
    for part in c["blood"]:
        blood[part] = 15 + len(lists)
        lists.append(dict(meshes[part], faces=[dict(f, page=2) for f in meshes[part]["faces"]]))
    faces = {src: [dict(f) for f in meshes[8]["faces"] if f["src"] == src] for src in ("tri", "quad")}
    for src, table, du, dv in c["head"]:
        at = table - EXE_BASE
        for k in exe[at + 1: at + 1 + exe[at]]:
            f = faces[src][k]
            f["page"] = 2
            f["uv"] = [[(u + du) & 255, (v + dv) & 255] for u, v in f["uv"]]
    blood[8] = 15 + len(lists)
    lists.append(dict(meshes[8], faces=faces["tri"] + faces["quad"]))
    return lists, 15, hand, blood


def write_chest(prefix, ems, emd_off, meshes, lists, opening, hand, blood):
    """EMD section 0 (FUN_80048298): u32, offset of the parts' places, bytes per shape of them, then
    per mesh (the torso, the opening) u32 offset, u32 stride, u32 shapes past the first, and for
    each of those u16 weight, u16 its row of places."""
    sec = emd_off + struct.unpack_from("<I", ems, emd_off + struct.unpack_from("<I", ems, emd_off)[0])[0]
    places, row = struct.unpack_from("<2I", ems, sec + 4)
    more = struct.unpack_from("<I", ems, sec + 20)[0]
    rows = [0] + [struct.unpack_from("<H", ems, sec + 24 + 4 * k + 2)[0] for k in range(more)]
    forms = []
    for m in range(2):
        base, stride, n = struct.unpack_from("<3I", ems, sec + 12 + m * (12 + 4 * more))
        assert n == more
        forms.append([[struct.unpack_from("<3h", ems, sec + base + k * stride + 6 * v) for v in range(stride // 6)]
                      for k in range(more + 1)])
    parts = [8, 9, 12]          # what hangs on the torso and moves with its shape
    out = [opening, hand, *blood, more + 1, len(parts), 3]
    for b in parts:
        out.append(b)
        for k in rows:
            out += struct.unpack_from("<3h", ems, sec + places + k * row + 6 * b)
    for number, mesh, form in ((0, meshes[0], forms[0]), (blood[0], lists[blood[0] - 15], forms[0]),
                               (opening, lists[0], forms[1])):
        assert [tuple(v) for v in mesh["tri_vertices"]] == form[0], prefix
        out += [number, len(form[0]), len(mesh["order"])]
        for shape in form:
            for v in shape:
                out += v
        out += mesh["order"]
    with open(prefix + "_chest.bin", "wb") as f:
        f.write(struct.pack(f"<{len(out)}h", *out))


def convert(ems, tim_off, emd_off, extra_meshes=False, extra_lists=False, extra_parts=None,
            player_parts=0):
    dir_off, count = struct.unpack_from("<II", ems, emd_off)
    secs = [emd_off + o for o in struct.unpack_from(f"<{count}I", ems, emd_off + dir_off)]
    meshes = pld2json.parse_md1(ems, secs[-1])
    skeleton, frames, anims, flags, set_starts = None, [], [], [], []
    for k in range(1, len(secs) - 2, 2):
        edd = pld2json.parse_edd(ems, secs[k])
        used = max((f for a in edd for f, _ in a), default=-1) + 1
        emr = pld2json.parse_emr(ems, secs[k + 1], used)
        if skeleton is None:
            skeleton = emr
        base = len(frames)
        frames += emr["frames"]
        set_starts.append(len(anims))
        anims += [[base + f for f, _ in a] for a in edd]
        flags += [[fl for _, fl in a] for a in edd]
    tim = pld2json.parse_tim_8bpp(ems, tim_off)
    nb = skeleton["bones"]
    if extra_meshes and len(meshes) > nb:
        extra = len(meshes) - nb
        skeleton = dict(skeleton, bones=nb + extra,
                        rel_pos=list(skeleton["rel_pos"]) + [[0, 0, 0]] * extra,
                        children=list(skeleton["children"]) + [[] for _ in range(extra)])
        nb += extra
    if player_parts > nb:
        empty = player_parts - nb
        skeleton = dict(skeleton, bones=player_parts, rel_pos=list(skeleton["rel_pos"]) + [[0, 0, 0]] * empty,
                        children=[list(skeleton["children"][0]) + list(range(nb, player_parts))] +
                        list(skeleton["children"][1:]) + [[] for _ in range(empty)])
        meshes = meshes[:nb] + [dict(meshes[0], faces=[]) for _ in range(empty)]
        nb = player_parts
    if extra_parts:
        at = nb
        nb += len(extra_parts)
        children = [list(c) for c in skeleton["children"]] + [[] for _ in extra_parts]
        for k, part in enumerate(extra_parts):
            children[part[0]].append(at + k)
        skeleton = dict(skeleton, bones=nb, children=children,
                        rel_pos=list(skeleton["rel_pos"]) + [list(part[1:]) for part in extra_parts])
    model = {
        "skeleton": dict(skeleton, frames=frames),
        "meshes": meshes[:nb],
        "extra_meshes": meshes[nb:] if extra_lists else [],
        "animations": anims,
        "animation_flags": flags,
        "texture": {"palettes": len(tim["palettes"])},
    }
    return model, tim, set_starts


def main():
    global TABLE, POINTERS_OFF
    if "--claire" in sys.argv:
        TABLE, POINTERS_OFF = TABLE_CLAIRE, 104
    exe = open(sys.argv[1], "rb").read()
    ems = open(sys.argv[2], "rb").read()
    out_dir = sys.argv[3]
    os.makedirs(out_dir, exist_ok=True)
    for t, (tim_off, emd_off) in sorted(model_table(exe).items()):
        if emd_off >= len(ems):
            continue
        try:
            model, tim, sets = convert(ems, tim_off, emd_off, t in EXTRA_MESHES, t in EXTRA_LISTS or t in CHESTS, EXTRA_PARTS.get(t),
                                       PLAYER_PARTS.get(t, 0))
        except Exception as e:  # noqa: BLE001 - report and keep going
            print(f"em{t:02x}: skipped ({e})")
            continue
        prefix = os.path.join(out_dir, f"em{t:02x}")
        meshes = model["meshes"]
        if t in SKINS:
            write_skin(prefix, skin(overlay(exe, ems, t), SKINS[t], meshes[0]))
        if t in SKINS_EXE:
            write_skin(prefix, skin_exe(exe, SKINS_EXE[t], meshes[0]))
        if t in SKIN_ONLY:
            for mesh in meshes[1:]:
                mesh["faces"] = []
        if t in TEXTURE_PAGES:
            model["texture"]["pages"] = TEXTURE_PAGES[t]
            number = {page: k for k, (page, _, _) in enumerate(TEXTURE_PAGES[t])}
            for mesh in meshes:
                for face in mesh["faces"]:
                    face["page"] = number[face["page"]]
        if t in MORPH:
            meshes[MORPH[t]]["order"] = []
        if t in CHESTS:
            opened = chest(exe, meshes + model["extra_meshes"], CHESTS[t])
            model["extra_meshes"] = opened[0]
            for mesh in (meshes[0], opened[0][0], opened[0][opened[3][0] - 15]):
                mesh["order"] = []
        if t in SHAPES:
            shaped = part_shapes(ems, emd_off, meshes + model["extra_meshes"], len(meshes))
            for part, _, _ in shaped[1]:
                (meshes + model["extra_meshes"])[part]["order"] = []
        model2ds.write_model(model, tim, prefix)
        if t in SHAPES:
            write_shapes(prefix, *shaped, meshes + model["extra_meshes"])
        if t in CHESTS:
            write_chest(prefix, ems, emd_off, meshes, *opened)
        if t in MORPH:
            mesh = meshes[MORPH[t]]
            forms = shapes(ems, emd_off, len(mesh["tri_vertices"]))
            # the PS1 writes the first shape into the mesh (0x80048298)
            assert sum(tuple(a) == tuple(b) for a, b in zip(mesh["tri_vertices"], forms[0])) * 2 > len(forms[0])
            with open(prefix + "_morph.bin", "wb") as f:
                f.write(struct.pack("<4H", MORPH[t], len(forms), len(forms[0]), len(mesh["order"])))
                for form in forms:
                    for v in form:
                        f.write(struct.pack("<3h", *v))
                f.write(struct.pack(f"<{len(mesh['order'])}H", *mesh["order"]))
        write_sets(prefix, sets)
        if t in PLAYER_ALONE:
            write_player(prefix, ems, emd_off, tim)
    if "--ada" in sys.argv:
        ada(exe, ems, open(sys.argv[sys.argv.index("--ada") + 1], "rb").read(), out_dir)


def write_player(prefix, ems, emd_off, tim):
    """emXX_leon.bin: only the third set, with all of his 15 parts."""
    dir_off, count = struct.unpack_from("<II", ems, emd_off)
    secs = [emd_off + o for o in struct.unpack_from(f"<{count}I", ems, emd_off + dir_off)]
    edd = pld2json.parse_edd(ems, secs[5])
    emr = pld2json.parse_emr(ems, secs[6], max(f for a in edd for f, _ in a) + 1)
    nb = emr["bones"]
    model2ds.write_model({
        "skeleton": dict(emr, rel_pos=[[0, 0, 0]] * nb, children=[list(range(1, nb))] + [[]] * (nb - 1)),
        "meshes": [{"tri_vertices": [], "tri_normals": [], "quad_vertices": [], "quad_normals": [], "faces": []}] * nb,
        "animations": [[f for f, _ in a] for a in edd],
        "animation_flags": [[fl for _, fl in a] for a in edd],
        "texture": {"palettes": len(tim["palettes"])},
    }, tim, prefix + "_leon")
    os.remove(prefix + "_leon_tex.bin")


def write_sets(prefix, sets):
    with open(prefix + "_sets.bin", "wb") as f:
        f.write(struct.pack(f"<B{len(sets)}H", len(sets), *sets))


def ada(exe, ems, ems2, out_dir):
    usual = model_table(exe)
    for t, (tim_off, emd_off) in sorted(model_table(exe, TABLE_ADA).items()):
        if t not in usual or emd_off >= len(ems2) or t in SKINS or t in MORPH or t in SKINS_EXE:
            continue
        if model_data(ems, usual[t][1]) == model_data(ems2, emd_off):
            continue
        model, tim, sets = convert(ems2, tim_off, emd_off, t in EXTRA_MESHES, t in EXTRA_LISTS, EXTRA_PARTS.get(t),
                                   PLAYER_PARTS.get(t, 0))
        prefix = os.path.join(out_dir, f"em{t:02x}_a")
        model2ds.write_model(model, tim, prefix)
        os.remove(prefix + "_tex.bin") # the same picture as without _a
        write_sets(prefix, sets)
        print(f"em{t:02x}_a")


if __name__ == "__main__":
    main()
