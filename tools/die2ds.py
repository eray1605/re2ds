"""The "YOU DIED" picture and its sound for the DS (died.c, main.c's death sequence).

COMMON/DATA/DIEDnn.DIE (00 Leon, 0C Hunk, 0D To-fu) starts with a TIM, 8 bpp, 256 x 192, one
palette: rows 0-63 are the writing, 64-191 a splash of blood (DIEDEMO.BIN draws the first as a
rippling grid, the second three times). Behind it lies a sound bank as in the .EDH / .VB files: a
table of 16 words, the VAB header, and 0xC68 after the table the samples. Its one sound is that of
the blood.

Output die/diedNN.bin: u32 magic, u16 palette[256], LZ77 packed 48 KB: the blood, 256 x 128 of
palette indices (0 = transparent), then the writing, 256 x 64 as A5I3 (alpha = its brightness, for
the PS1 adds it to the picture; the colours are entries 248-255 of the palette). Both as bright as
the PS1 draws them at most: it multiplies the texels by up to 200 / 128 and 250 / 128.
Next to it diedNN_snd.bin, a sound bank (vab2ds.py).

Usage: python3 -I die2ds.py DIED00.DIE out.bin
"""
import os
import struct
import subprocess
import sys
import tempfile

HERE = os.path.dirname(os.path.abspath(__file__))
sys.path.insert(0, HERE)
from bg2ds import lz77, lz77_decompress  # noqa: E402

DIED_MAGIC = 0x31454944  # "DIE1"
W, H, TEXT_H = 256, 192, 64
HUES = 248  # the first of the writing's 8 palette entries
SAMPLES = 0xC68  # from the sound table to the samples (0x80190FBC)


def rgb(c):
    return c & 31, c >> 5 & 31, c >> 10 & 31


def bgr(c):
    return c[0] | c[1] << 5 | c[2] << 10


def writing(pixels, palette):
    """A5I3 texels and their 8 colours, each at full brightness."""
    looks = {}
    for i in set(pixels):
        c = rgb(palette[i])
        top = max(c)
        looks[i] = (0, None) if not palette[i] or not top else (
            min(31, top * 250 // 128), tuple(round(v * 31 / top) for v in c))
    weight = {}
    for i in pixels:
        a, hue = looks[i]
        if hue:
            weight[hue] = weight.get(hue, 0) + a
    hues = sorted(weight, key=weight.get, reverse=True)[:1]
    while len(hues) < min(8, len(weight)):  # the one that is worst off gets its own
        hues.append(max(weight, key=lambda h: weight[h] * min(sum((x - y) ** 2 for x, y in zip(h, k)) for k in hues)))
    near = {h: min(range(len(hues)), key=lambda k: sum((x - y) ** 2 for x, y in zip(h, hues[k]))) for h in weight}
    return (bytes(near[looks[i][1]] | looks[i][0] << 3 if looks[i][0] else 0 for i in pixels),
            [bgr(h) for h in hues] + [0] * (8 - len(hues)))


def blood(pixels, palette):
    """Palette indices below HUES, 0 = transparent, and their colours."""
    out, index = [0], {}
    for i in sorted(set(pixels)):
        c = tuple(min(31, v * 200 // 128) for v in rgb(palette[i]))
        if not palette[i]:
            index[i] = 0
        elif bgr(c) in out[1:]:
            index[i] = out.index(bgr(c), 1)
        else:
            index[i] = len(out)
            out.append(bgr(c))
    assert len(out) <= HUES, len(out)
    return bytes(index[i] for i in pixels), out + [0] * (HUES - len(out))


def main():
    d = open(sys.argv[1], "rb").read()
    magic, flags = struct.unpack_from("<II", d, 0)
    assert magic == 0x10 and flags == 9, "expected an 8 bpp TIM with palette"
    clut_len = struct.unpack_from("<I", d, 8)[0]
    palette = struct.unpack_from("<256H", d, 20)
    p = 8 + clut_len
    size, _, _, iw, ih = struct.unpack_from("<IHHHH", d, p)
    assert (iw * 2, ih) == (W, H), (iw * 2, ih)
    pixels = d[p + 12:p + 12 + W * H]
    text, hues = writing(pixels[:W * TEXT_H], palette)
    splash, colours = blood(pixels[W * TEXT_H:], palette)
    raw = splash + text
    packed = lz77(raw)
    assert lz77_decompress(packed) == raw
    with open(sys.argv[2], "wb") as f:
        f.write(struct.pack("<I256H", DIED_MAGIC, *colours, *hues) + packed)

    table = p + size
    assert d[table + 64:table + 68] == b"pBAV", "no sound bank"
    with tempfile.TemporaryDirectory() as tmp:
        for name, part in (("s.edh", d[table:table + SAMPLES]), ("s.vb", d[table + SAMPLES:])):
            with open(os.path.join(tmp, name), "wb") as f:
                f.write(part)
        subprocess.run([sys.executable, "-I", os.path.join(HERE, "vab2ds.py"), os.path.join(tmp, "s.edh"),
                        sys.argv[2][:-4] + "_snd.bin", "--vb", os.path.join(tmp, "s.vb")], check=True)


if __name__ == "__main__":
    main()
