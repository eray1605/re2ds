"""The options menu's pictures for the DS (source/options.c).

COMMON/BIN/CONFIG.BIN (sub-program 3 of the table 0x8009a4d4, loaded at 0x801bf218) draws from
COMMON/DATA/CONFIG.TIM (8 bpp, 256 x 256; its own palette for the texts, a second one for the
pictures appended after the TIM): glyphs at 0x801c2610 (4 bytes: u, v, w, h), strings of glyph
numbers at 0x801c29d8 (0xFF ends one) and a table of 85 things on the screen at 0x801c2730 (8
bytes: flags, page, layer, string, x, y): pages 0-4 the menus (options.c), page 5 the logo behind
them, 6 / 7 the running strips above and below. The pages BUTTON CONFIG. and MONITOR ADJUST have
a picture of their own (PADDU.TIM, COLOR.TIM: raw 320 x 240, 16 bpp) in place of logo and strips.

The PS1 pad of PADDU.TIM is taken out here and a DS drawn, the picture's own boxes named after
the DS's buttons; its texts are set in the menu's font.

Output (out_dir), everything at 4/5 (320 x 240 -> 256 x 192):
  config.bin        u32 "ROP1", u16 palette[256], u16 count, then per picture u16 w, u16 h and
                    w * h bytes: the logo, the upper and the lower strip (one round of each), the
                    lit and the plain arrow left and right (palette entries PICTURE_FIRST on),
                    then the texts of TEXTS (0 transparent, 1..LEVELS the brightness)
  config_manual.bin, config_auto.bin (BUTTON CONFIG., TYPE A and C), config_color.bin
                    backgrounds (formats.h, BgHeader + LZ77) that leave the entries below
                    PICTURE_FIRST to the texts
Usage: python3 -I config2ds.py CONFIG.BIN DATA_DIR out_dir [preview_dir]
"""
import os
import struct
import subprocess
import sys
import tempfile

TOOLS = os.path.dirname(os.path.abspath(__file__))
sys.path.insert(0, TOOLS)
from bg2ds import BG_MAGIC, lz77  # noqa: E402
from imgio import write_png  # noqa: E402

BASE = 0x801BF218
GLYPHS, THINGS, STRINGS = 0x801C2610, 0x801C2730, 0x801C29D8
CONFIG_MAGIC = 0x31504F52  # "ROP1"
LEVELS, PICTURE_FIRST = 12, 64  # options.c has the same: five colours of texts x LEVELS
LOGO_FIRST = 192  # the strips' entries below it, the logo's and arrows' from it: they fade apart
SW, SH, W, H = 320, 240, 256, 192
# glyph numbers: A-I, K-P, R-Y (no J, Q, Z), then the digits, . ? and the space
LETTERS = {c: i for i, c in enumerate("ABCDEFGHIKLMNOPRSTUVWXY")}
LETTERS.update({str(d): 23 + d for d in range(10)})
LETTERS.update({"J": 34, ".": 33, "?": 37, " ": 55, "/": 35})
ARROWS = ((43, 45), (44, 46))  # lit, plain: left, right (the right one is the left one mirrored)
# the texts in the order of options.c (T_*)
TEXTS = ["OPTION", "BUTTON CONFIG.", "SOUND", "MONITOR ADJUST", "RESET", "EXIT", "TYPE A", "TYPE C",
         "STEREO", "MONAURAL", "BGM.VOL", "SE.VOL", "OFF", "RESET THE GAME?", "YES", "/", "NO"] + [str(d) for d in range(10)]


def rgb555(c):
    return ((c & 31) * 255 // 31, (c >> 5 & 31) * 255 // 31, (c >> 10 & 31) * 255 // 31)


class Config:
    def __init__(self, program, data_dir):
        self.program = open(program, "rb").read()
        tim = open(os.path.join(data_dir, "CONFIG.TIM"), "rb").read()
        clen = struct.unpack_from("<I", tim, 8)[0]
        pixels = 8 + clen + 12
        self.palettes = (struct.unpack_from("<256H", tim, 20), struct.unpack_from("<256H", tim, pixels + 0x10000))
        self.pixels = tim[pixels:pixels + 0x10000]
        self.strings, one = [], []
        for v in self.program[STRINGS - BASE:]:
            if v != 0xFF:
                one.append(v)
                continue
            self.strings.append(one)
            one = []
            if len(self.strings) == 55:
                break
        self.things = [struct.unpack_from("<BBBBhh", self.program, THINGS - BASE + 8 * k) for k in range(85)]

    def glyph(self, n):
        return self.program[GLYPHS - BASE + 4 * n:GLYPHS - BASE + 4 * n + 4]

    def draw(self, put, glyphs, x, y, palette):
        """glyphs from (x, y): put(x, y, rgb) for what is not transparent; returns the end's x."""
        for g in glyphs:
            u, v, w, h = self.glyph(g)
            mirrored = g in (45, 46)
            for j in range(h):
                for i in range(w):
                    c = self.palettes[palette][self.pixels[(v + j) * 256 + u + i]]
                    if c:
                        put(x + (w - 1 - i if mirrored else i), y + j, rgb555(c))
            x += w
        return x


def canvas(w, h, colour=(0, 0, 0)):
    return [[colour] * w for _ in range(h)]


def on(img):
    def put(x, y, c):
        if 0 <= y < len(img) and 0 <= x < len(img[0]):
            img[y][x] = c
    return put


def shrink(img, nw, nh):
    """Smaller by averaging the area each new pixel covers."""
    h, w = len(img), len(img[0])

    def spans(n, m):
        out = []
        for k in range(m):
            a, b = k * n / m, (k + 1) * n / m
            out.append([(i, min(b, i + 1) - max(a, i)) for i in range(int(a), min(n, int(b - 1e-9) + 1))])
        return out
    xs, ys = spans(w, nw), spans(h, nh)
    area = w * h / (nw * nh)
    return [[tuple(int(sum(img[j][i][k] * fx * fy for j, fy in sy for i, fx in sx) / area) for k in range(3))
             for sx in xs] for sy in ys]


def text(cfg, s):
    glyphs = [LETTERS[c] for c in s]
    w = sum(cfg.glyph(g)[2] for g in glyphs)
    img = canvas(w, 14)
    cfg.draw(on(img), glyphs, 0, 0, 0)
    small = shrink(img, max(1, (w * 4 + 4) // 5), 11)
    return [[min(LEVELS, (max(c) * LEVELS + 100) // 255) for c in row] for row in small]


def quantise(rows, colours):
    """(colours as BGR555, indices 0..) of a picture, dithered."""
    h, w = len(rows), len(rows[0])
    with tempfile.TemporaryDirectory() as tmp:
        src = os.path.join(tmp, "in.ppm")
        with open(src, "wb") as f:
            f.write(b"P6\n%d %d\n255\n" % (w, h) + b"".join(bytes(c) for row in rows for c in row))
        raw = subprocess.run(
            ["ffmpeg", "-hide_banner", "-loglevel", "error", "-i", src, "-filter_complex",
             f"split[a][b];[a]palettegen=max_colors={colours}:reserve_transparent=0:stats_mode=full[p];"
             "[b][p]paletteuse=dither=sierra2_4a", "-f", "rawvideo", "-pix_fmt", "pal8", "-"],
            check=True, capture_output=True).stdout
    assert len(raw) == w * h + 1024, f"unexpected size {len(raw)}"
    palette = []
    for i in range(colours):
        b, g, r, _ = raw[w * h + 4 * i:w * h + 4 * i + 4]
        palette.append((r >> 3) | (g >> 3) << 5 | (b >> 3) << 10)
    return palette, bytes(min(v, colours - 1) for v in raw[:w * h])


def pad_picture(cfg, raw, auto):
    """PADDU.TIM with a DS in place of the pad; auto: TYPE C, which aims by itself."""
    img = [list(raw[y]) for y in range(SH)]
    put = on(img)
    box = [row[163:237] for row in raw[136:154]]         # an empty one
    aim = [row[119:203] for row in raw[88:106]]          # the red one, for MANUAL / AUTO
    keep = {(x, y): raw[y][x] for y0, y1, x0, x1 in ((116, 134, 45, 119), (136, 154, 8, 82), (136, 154, 83, 157),
                                                     (156, 174, 45, 119), (88, 106, 216, 290))
            for y in range(y0, y1) for x in range(x0, x1)}  # the pad's directions, AIM
    for y in range(60, 180):
        for x in range(SW):
            put(x, y, (0, 0, 0))

    def body(x0, y0, x1, y1, c):
        for y in range(y0, y1):
            for x in range(x0, x1):
                edge = min(x - x0, x1 - 1 - x) + min(y - y0, y1 - 1 - y)
                if edge < 5:
                    continue
                side = min(x - x0, x1 - 1 - x, y - y0, y1 - 1 - y) < 2
                put(x, y, tuple(v * 3 // 2 if side else v for v in c))
    body(84, 62, 236, 117, (38, 38, 42))
    body(84, 119, 236, 178, (38, 38, 42))
    body(124, 67, 196, 87, (10, 10, 16))
    body(124, 108, 196, 114, (10, 10, 16))
    body(120, 156, 200, 174, (10, 10, 16))

    def stamp(what, x, y):
        for j, row in enumerate(what):
            for i, c in enumerate(row):
                put(x + i, y + j, c)
    for (x, y), c in keep.items():
        put(x, y, c)
    for x, y in ((30, 68), (216, 68), (201, 116), (163, 136), (238, 136), (201, 156)):
        stamp(box, x, y)
    stamp([row[30:104] for row in raw[88:106]] if auto else box, 30, 88)  # CHANGE
    stamp(aim, 119, 88)

    def label(s, x, y, w):  # in the middle of w
        glyphs = [LETTERS[c] for c in s]
        cfg.draw(put, glyphs, x + (w - sum(cfg.glyph(g)[2] for g in glyphs)) // 2, y, 0)
    label("OPTION", 30, 70, 74)
    label("STATUS", 216, 70, 74)
    label("AUTO" if auto else "MANUAL", 119, 90, 84)
    cfg.draw(put, [48], 202, 117, 0)   # NO USE
    if not auto:
        cfg.draw(put, [48], 31, 89, 0)
    label("MAP", 163, 138, 74)
    cfg.draw(put, [41], 239, 137, 0)   # OK/ATTACK
    cfg.draw(put, [47], 202, 157, 0)   # CANCEL/RUN

    def name(s, x, y, right=False):  # a button's own name, small
        glyphs = [LETTERS[c] for c in s]
        big = canvas(sum(cfg.glyph(g)[2] for g in glyphs), 14)
        cfg.draw(on(big), glyphs, 0, 0, 0)
        small = shrink(big, len(big[0]) * 5 // 8, 10)
        for j, row in enumerate(small):
            for i, c in enumerate(row):
                if max(c) > 40:
                    put(x - (len(row) if right else 0) + i, y + j, c)
    name("SELECT", 106, 72)
    name("START", 214, 72, True)
    name("L", 107, 92)
    name("R", 213, 92, True)
    name("X", 199, 120, True)
    name("Y", 163, 125)
    name("A", 312, 125, True)
    name("B", 199, 160, True)
    # R1 is R: the 1 out of the two lower boxes
    for x0 in (100, 248):
        for y in range(211, 220):
            for x in range(x0, x0 + 6):
                put(x, y, raw[y][x0 - 34 + (x - x0) % 3])
    return img


def main():
    program, data_dir, out_dir = sys.argv[1:4]
    preview = sys.argv[4] if len(sys.argv) > 4 else None
    os.makedirs(out_dir, exist_ok=True)
    cfg = Config(program, data_dir)

    # logo and strips are drawn at 0x60 of 0x80
    def dim(img):
        return [[tuple(v * 3 // 4 for v in c) for c in row] for row in img]
    logo = canvas(256, 96)
    strips = {6: canvas(240, 46), 7: canvas(240, 46)}
    for _, page, _, string, x, y in cfg.things:
        if page == 5:
            cfg.draw(on(logo), cfg.strings[string], x - 32, y - 72, 1)
        elif page in strips:
            put = on(strips[page])
            for shift in (0, 240):
                cfg.draw(put, cfg.strings[string], x + shift, y - (191 if page == 7 else 0), 1)
    pictures = [shrink(dim(logo), 205, 77), shrink(dim(strips[6]), 192, 37), shrink(dim(strips[7]), 192, 37)]
    for left, right in ARROWS:
        for g in (left, right):
            img = canvas(14, 14)
            cfg.draw(on(img), [g], 0, 0, 0)
            pictures.append(shrink(img, 11, 11))
    palette, indexed = [0] * 256, {}
    for first, end, members in ((PICTURE_FIRST, LOGO_FIRST, (1, 2)), (LOGO_FIRST, 256, (0, 3, 4, 5, 6))):
        width = max(len(pictures[k][0]) for k in members)
        tall = [row + [(0, 0, 0)] * (width - len(row)) for k in members for row in pictures[k]]
        palette[first:end], indices = quantise(tall, end - first)
        at = 0
        for k in members:
            rows = pictures[k]
            indexed[k] = b"".join(bytes(0 if max(c) < 4 else first + v for c, v in
                                        zip(row, indices[(at + j) * width:])) for j, row in enumerate(rows))
            at += len(rows)
    out = bytearray(struct.pack("<I256H", CONFIG_MAGIC, *palette))
    out += struct.pack("<H", len(pictures) + len(TEXTS))
    for k, img in enumerate(pictures):
        out += struct.pack("<HH", len(img[0]), len(img)) + indexed[k]
    for s in TEXTS:
        img = text(cfg, s)
        out += struct.pack("<HH", len(img[0]), len(img))
        out += b"".join(bytes(row) for row in img)
    open(os.path.join(out_dir, "config.bin"), "wb").write(out)

    for name, source in (("manual", "PADDU.TIM"), ("auto", "PADDU.TIM"), ("color", "COLOR.TIM")):
        d = open(os.path.join(data_dir, source), "rb").read()
        px = [rgb555(c) for c in struct.unpack_from(f"<{SW * SH}H", d)]
        raw = [px[y * SW:(y + 1) * SW] for y in range(SH)]
        img = shrink(raw if name == "color" else pad_picture(cfg, raw, name == "auto"), W, H)
        pal, idx = quantise(img, 256 - PICTURE_FIRST)
        idx = bytes(PICTURE_FIRST + v for v in idx)
        with open(os.path.join(out_dir, f"config_{name}.bin"), "wb") as f:
            f.write(struct.pack("<I256H", BG_MAGIC, *([0] * PICTURE_FIRST + pal)) + lz77(idx))
        if preview:
            os.makedirs(preview, exist_ok=True)
            write_png(os.path.join(preview, f"config_{name}.png"), W, H, b"".join(bytes(c) for r in img for c in r))
    print(f"{out_dir}: config.bin ({len(out)} bytes, {len(pictures)} pictures, {len(TEXTS)} texts), "
          "config_manual.bin, config_auto.bin, config_color.bin")


if __name__ == "__main__":
    main()
