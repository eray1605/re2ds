"""Convert decoded backgrounds (bss2ppm output, 320x240) to DS bitmaps.

Each camera becomes a 256x192 8 bpp image with its own 256-colour palette,
LZ77-compressed for the DS BIOS (see source/formats.h, BgHeader). ffmpeg
scales (Lanczos) and quantises to 255 colours with error diffusion; index 0
stays unused because it is transparent on an 8 bpp bitmap background.
A PNG preview of the DS image is written next to each file when asked.

Rooms 200 and 216 pan one camera upwards (sce_scr_move): the picture above it lies in the RDT
(offset 15, 320x240 raw BGR555). Both are scaled and quantised as one, so they share a palette and
the seam does not show; the upper one becomes <name>_up.bin, the LZ77 stream alone.

Usage: python3 -I bg2ds.py in_prefix out_dir [--rdt ROOMxxx0.RDT] [preview_dir]
       (reads in_prefix_camNN.ppm, needs tools/lz77)
"""
import glob
import os
import struct
import subprocess
import sys
import tempfile

TOOLS = os.path.dirname(os.path.abspath(__file__))
sys.path.insert(0, TOOLS)
from imgio import write_png  # noqa: E402

W, H = 256, 192
BG_MAGIC = 0x31474252  # "RBG1"
BG_MAGIC_UP = 0x32474252  # "RBG2": with a picture above
PAN_CAMS = {"room200_cam11", "room216_cam08"}
FILTER = ("scale=%d:%d:flags=lanczos,split[a][b];"
          "[a]palettegen=max_colors=255:reserve_transparent=0:stats_mode=full[p];"
          "[b][p]paletteuse=dither=sierra2_4a")


def quantise(src, height=H):
    """Return (palette as 256 BGR555 words, indices 1..255)."""
    raw = subprocess.run(
        ["ffmpeg", "-hide_banner", "-loglevel", "error", "-i", src, "-filter_complex", FILTER % (W, height),
         "-f", "rawvideo", "-pix_fmt", "pal8", "-"],
        check=True, capture_output=True).stdout
    assert len(raw) == W * height + 1024, f"unexpected size {len(raw)}"
    indices = raw[:W * height].translate(bytes(min(i + 1, 255) for i in range(256)))
    palette = [0] * 256
    for i in range(255):
        b, g, r, _ = raw[W * height + 4 * i:W * height + 4 * i + 4]
        palette[i + 1] = (r >> 3) | (g >> 3) << 5 | (b >> 3) << 10
    return palette, indices


def lz77(data):
    with tempfile.TemporaryDirectory() as tmp:
        src, dst = os.path.join(tmp, "in"), os.path.join(tmp, "out")
        with open(src, "wb") as f:
            f.write(data)
        subprocess.run([os.path.join(TOOLS, "lz77"), src, dst], check=True)
        return open(dst, "rb").read()


def lz77_decompress(blob):
    """Reference decoder, used to check every file."""
    size = struct.unpack_from("<I", blob)[0] >> 8
    out, pos = bytearray(), 4
    while len(out) < size:
        flags = blob[pos]
        pos += 1
        for bit in range(8):
            if len(out) >= size:
                break
            if flags & (0x80 >> bit):
                length = (blob[pos] >> 4) + 3
                dist = ((blob[pos] & 0xF) << 8 | blob[pos + 1]) + 1
                pos += 2
                for _ in range(length):
                    out.append(out[-dist])
            else:
                out.append(blob[pos])
                pos += 1
    return bytes(out)


def to_rgb(palette, indices):
    rgb = bytearray(W * H * 3)
    for i, v in enumerate(indices):
        c = palette[v]
        rgb[i * 3] = (c & 31) * 255 // 31
        rgb[i * 3 + 1] = ((c >> 5) & 31) * 255 // 31
        rgb[i * 3 + 2] = ((c >> 10) & 31) * 255 // 31
    return rgb


def picture_above(rdt):
    """The RDT's extra picture as RGB rows."""
    with open(rdt, "rb") as f:
        data = f.read()
    offset = struct.unpack_from("<I", data, 8 + 4 * 15)[0]
    rgb = bytearray()
    for c in struct.unpack_from("<76800H", data, offset):
        rgb += bytes((v << 3 | v >> 2) for v in (c & 31, c >> 5 & 31, c >> 10 & 31))
    return bytes(rgb)


def quantise_pan(src, rdt):
    """The camera's picture with the one above: (palette, lower indices, upper indices)."""
    with open(src, "rb") as f:
        lower = f.read()[-320 * 240 * 3:]
    with tempfile.TemporaryDirectory() as tmp:
        tall = os.path.join(tmp, "tall.ppm")
        with open(tall, "wb") as f:
            f.write(b"P6\n320 480\n255\n" + picture_above(rdt) + lower)
        palette, indices = quantise(tall, 2 * H)
    return palette, indices[W * H:], indices[:W * H]


def main():
    args = sys.argv[1:]
    rdt = None
    if "--rdt" in args:
        i = args.index("--rdt")
        rdt = args[i + 1]
        del args[i:i + 2]
    prefix, out_dir = args[0], args[1]
    preview_dir = args[2] if len(args) > 2 else None
    os.makedirs(out_dir, exist_ok=True)
    if preview_dir:
        os.makedirs(preview_dir, exist_ok=True)
    total = 0
    for src in sorted(glob.glob(prefix + "_cam*.ppm")):
        name = os.path.basename(src)[:-4]
        magic = BG_MAGIC
        if rdt and name in PAN_CAMS:
            magic = BG_MAGIC_UP
            palette, indices, upper = quantise_pan(src, rdt)
            packed = lz77(upper)
            assert lz77_decompress(packed) == upper, f"{name}: LZ77 round trip failed"
            with open(os.path.join(out_dir, name + "_up.bin"), "wb") as f:
                f.write(packed)
            total += len(packed)
        else:
            palette, indices = quantise(src)
        packed = lz77(indices)
        assert lz77_decompress(packed) == indices, f"{name}: LZ77 round trip failed"
        blob = struct.pack("<I256H", magic, *palette) + packed
        with open(os.path.join(out_dir, name + ".bin"), "wb") as f:
            f.write(blob)
        if preview_dir:
            write_png(os.path.join(preview_dir, name + ".png"), W, H, to_rgb(palette, indices))
        total += len(blob)
    print(f"{prefix}: {total // 1024} KB")


if __name__ == "__main__":
    main()
