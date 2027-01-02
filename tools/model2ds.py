"""Convert pld2json output to the DS model + texture format (source/formats.h).

- One packed GX display list per (bone, texture page): BEGIN / TEXCOORD /
  (NORMAL) / VTX_16 / END. Vertices stay in bone-local game units (fit VTX_16
  directly). Characters (write_model) carry the PS1's vertex normals, for
  the room lights (source/main.c: game_light_character); room objects and
  doors are drawn unlit and have none.
- PS1 quads are strips (0,1,2,3); the DS draws quads as polygons, so the
  vertex order becomes 0,1,3,2.
- Keyframe angles: 12 bit (4096 = 360 deg) -> DS units (32768 = 360 deg).
- Texture: each 128-pixel-wide page with its own 256-colour palette. PS1 and
  DS share the BGR555 layout.

Usage: python3 -I model2ds.py model.json texture_source.PLD out_prefix
  -> out_prefix.bin, out_prefix_tex.bin
"""
import json
import os
import struct
import sys

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import pld2json  # noqa: E402

MODEL_MAGIC = 0x31444D52  # "RMD1"
CMD_COLOR, CMD_NORMAL, CMD_TEXCOORD, CMD_VTX16 = 0x20, 0x21, 0x22, 0x23
CMD_BEGIN, CMD_END = 0x40, 0x41
CMD_MTX_RESTORE = 0x14
PARAMS = {CMD_MTX_RESTORE: 1, CMD_COLOR: 1, CMD_NORMAL: 1, CMD_TEXCOORD: 1, CMD_VTX16: 2, CMD_BEGIN: 1, CMD_END: 0}
GL_TRIANGLES, GL_QUADS = 0, 1


def pack_gx(commands):
    """commands: list of (cmd, [params]) -> packed FIFO words (glCallList format)."""
    words = []
    for i in range(0, len(commands), 4):
        group = commands[i:i + 4]
        ids = [c for c, _ in group] + [0] * (4 - len(group))
        words.append(ids[0] | ids[1] << 8 | ids[2] << 16 | ids[3] << 24)
        for cmd, params in group:
            assert len(params) == PARAMS[cmd]
            words += params
    return [len(words)] + words


def vtx16(v):
    x, y, z = (int(c) for c in v)
    assert all(-32768 <= c <= 32767 for c in (x, y, z)), v
    return [(y & 0xFFFF) << 16 | (x & 0xFFFF), z & 0xFFFF]


def normal10(n):
    """A PS1 normal (any length) as the GX NORMAL parameter: x, y, z in 1.0.9
    fixed point, 10 bits each. A zero normal points nowhere: no light."""
    x, y, z = (float(c) for c in n)
    length = (x * x + y * y + z * z) ** 0.5
    if length == 0:
        return [0]
    def bits(c):
        return max(-512, min(511, round(c / length * 511))) & 0x3FF
    return [bits(x) | bits(y) << 10 | bits(z) << 20]


def texcoord(u, v):
    return [((v * 16) & 0xFFFF) << 16 | ((u * 16) & 0xFFFF)]


def build_lists(mesh, page, normals=False, order_out=None):
    """mesh["slots"] (optional): per vertex the matrix stack slot it is drawn with (a skin that
    bends over several parts, em2ds.py); order_out collects the vertex of each VTX_16."""
    lists, slots, slot = [], mesh.get("slots"), None
    for prim, size in ((GL_TRIANGLES, 3), (GL_QUADS, 4)):
        cmds = []
        for face in mesh["faces"]:
            if face["page"] != page or len(face["v"]) != size:
                continue
            verts = mesh["tri_vertices"] if face["src"] == "tri" else mesh["quad_vertices"]
            norms = mesh["tri_normals"] if face["src"] == "tri" else mesh["quad_normals"]
            order = (0, 1, 2) if size == 3 else (0, 1, 3, 2)
            for k in order:
                u, v = face["uv"][k]
                if slots and slots[face["v"][k]] != slot:
                    slot = slots[face["v"][k]]
                    cmds.append((CMD_MTX_RESTORE, [slot]))
                if order_out is not None:
                    order_out.append(face["v"][k])
                cmds.append((CMD_TEXCOORD, texcoord(u, v)))
                if normals:
                    n = face["n"][k]
                    cmds.append((CMD_NORMAL, normal10(norms[n] if n < len(norms) else (0, 0, 0))))
                cmds.append((CMD_VTX16, vtx16(verts[face["v"][k]])))
        if cmds:
            lists += [(CMD_BEGIN, [prim])] + cmds + [(CMD_END, [])]
    return pack_gx(lists) if lists else None


def clear_first(colors):
    """The PS1 leaves out texels whose colour is 0x0000, the DS those of colour 0: puts that colour
    there. Returns the palette and the table for the texels."""
    colors, swap = list(colors), bytearray(range(256))
    zeros = [k for k, c in enumerate(colors) if c == 0]
    if zeros and zeros[0] != 0:
        colors[0], colors[zeros[0]] = 0, colors[0]
        swap[0] = zeros[0]
    for k in zeros:
        swap[k] = 0
    return colors, bytes(swap)


def write_model(model, tim, out):
    """model: pld2json-style dict (skeleton with frames, meshes, animations,
    animation_flags, texture.palettes); tim: pld2json.parse_tim_8bpp result."""
    skel = model["skeleton"]
    nb = skel["bones"]
    pages = model["texture"]["palettes"]
    # (first 128 pixel column, columns, palette) of each page
    layout = model["texture"].get("pages") or [(p, 1, p) for p in range(pages)]
    assert len(layout) == pages
    assert all(f["page"] < pages for m in model["meshes"] + model.get("extra_meshes", []) for f in m["faces"])

    parents = [-1] * nb
    for p, kids in enumerate(skel["children"]):
        for k in kids:
            parents[k] = p

    bones = b"".join(struct.pack("<bB3h", parents[b], 0, *skel["rel_pos"][b]) for b in range(nb))

    # list_offsets: offset within lists_blob, or None when the bone has no
    # faces on that page
    lists_blob, list_offsets = bytearray(), []
    # meshes no bone has (extra_meshes) get their lists behind the bones': the engine counts
    # them by where the first list starts (enemies/load.c load_type) and draws them in others' place
    for mesh in model["meshes"][:nb] + model.get("extra_meshes", []):
        for p in range(pages):
            words = build_lists(mesh, p, normals=True, order_out=mesh.get("order"))
            if words is None:
                list_offsets.append(None)
            else:
                list_offsets.append(len(lists_blob))
                lists_blob += struct.pack(f"<{len(words)}I", *words)

    # Every keyframe holds one turn per bone of the model: the engine reads
    # them at a fixed stride (assets.c). An EMR set of its own (sets 1 and 2)
    # may have more or fewer parts than the model's first one; its frames are
    # cut or padded with no turn, else every frame after them was read shifted.
    frames = bytearray()
    for fr in skel["frames"]:
        frames += struct.pack("<6h", *fr["offset"], *fr["speed"])
        rot = (list(fr["rot"]) + [[0, 0, 0]] * nb)[:nb]
        for rx, ry, rz in rot:
            frames += struct.pack("<3h", rx * 8, ry * 8, rz * 8)

    # pool entries: frame index (12 bits) | EDD frame flags bits 0..3 << 12
    # (flag 4 = footstep, 2 = other foot; PS1 tests 0x4000 / 0x2000)
    anims, pool = bytearray(), []
    flags = model.get("animation_flags") or [[0] * len(a) for a in model["animations"]]
    for a, fl in zip(model["animations"], flags):
        anims += struct.pack("<HH", len(pool), len(a))
        pool += [f | (g & 0xF) << 12 for f, g in zip(a, fl)]
    anims += struct.pack(f"<{len(pool)}H", *pool)

    header_size = 28  # sizeof(ModelHeader)
    off_bones = header_size
    off_lists = off_bones + len(bones)
    off_list_data = off_lists + 4 * len(list_offsets)
    off_frames = off_list_data + len(lists_blob)
    off_anims = off_frames + len(frames)
    # file offsets; 0 = no list (real lists always start after the header)
    table = [0 if o is None else off_list_data + o for o in list_offsets]

    header = struct.pack("<IHHHHIIII", MODEL_MAGIC, nb, pages, len(skel["frames"]), len(model["animations"]),
                         off_bones, off_lists, off_frames, off_anims)
    assert len(header) == header_size
    blob = header + bones + struct.pack(f"<{len(table)}I", *table) + lists_blob + frames + anims
    with open(out + ".bin", "wb") as f:
        f.write(blob)

    # texture pages
    pw = tim["width"] // sum(c for _, c, _ in layout)
    tex = bytearray()
    for column, columns, palette in layout:
        colors, swap = clear_first(tim["palettes"][palette])
        tex += struct.pack("<256H", *colors)
        for y in range(tim["height"]):
            row = y * tim["width"] + column * pw
            tex += tim["indices"][row: row + columns * pw].translate(swap)
    with open(out + "_tex.bin", "wb") as f:
        f.write(tex)

    n_lists = sum(1 for t in table if t)
    print(f"{out}.bin: {len(blob)} bytes ({nb} bones, {n_lists} display lists = {len(lists_blob)} bytes, "
          f"{len(skel['frames'])} keyframes, {len(model['animations'])} animations); "
          f"{out}_tex.bin: {len(tex)} bytes ({pages} pages {pw}x{tim['height']})")


def main():
    model = json.load(open(sys.argv[1]))
    pld_path, out = sys.argv[2], sys.argv[3]
    d = open(pld_path, "rb").read()
    dir_off, _ = struct.unpack_from("<II", d, 0)
    off_tim = struct.unpack_from("<4I", d, dir_off)[3]
    write_model(model, pld2json.parse_tim_8bpp(d, off_tim), out)


if __name__ == "__main__":
    main()
