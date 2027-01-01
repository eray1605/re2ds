"""Convert a PS1 movie (.STR, MDEC video + XA audio) for the DS (source/movie.c).

The STR must be raw 2352-byte sectors (the XA audio sectors are Form 2; the
2048-byte file from the ISO loses them): PL0/ZMOVIE/OPN1STL.STR.raw2352.
ffmpeg decodes it (format psxstr). RE2's movies are 320 x 160 at 15 fps,
stereo XA at 37800 Hz.

Video: scaled to 256 x 128 (shown letterboxed on the upper screen) and cut
into groups of up to GROUP frames that share one palette of 255 colours
(indices 1..255; index 0 is the BG backdrop; ffmpeg palettegen over the group,
light ordered dithering, after a temporal denoise). The first frame of a group is stored whole (a key frame
with the palette), the others only as the 8 x 8 tiles that changed visibly
(tools/rmvdelta.c: a mask of the 512 tiles, then their pixels). Each frame is
LZ77 packed for the BIOS (swiDecompressLZSSWram). The still parts of a
picture are not stored again.
Audio: mono 8-bit PCM at RATE in one block after the frames; the player reads
it ahead of the pictures with a second file handle.

Output movie/<name>.bin:
  u32 "RMV3", u16 width, u16 height, u16 fps, u16 frames, u32 audio rate,
  u32 audio offset, u32 audio samples, u32 largest lz size
  frames[]: u32 lz size | 0x80000000 for a key frame, [key frame: u16
            palette[256]], lz data (padded to 4 bytes)
  s8 audio[samples]

A movie that shares pictures with one of the other disc's ("RMV4", --base): only its own ones are stored,
the rest are groups (or the first part of a group) of the other file, as long as both discs show the same
pictures there. The same sound is not stored either.
  the header as above, "RMV4" (audio offset: in the other file if flag 1 is set)
  char base[12] (its name, without .bin), u16 spans, u16 flags (1: the sound is the base's too)
  spans[]: u32 offset, u16 frames, u16 1 = in the base file; each begins with a key frame

Usage: python3 -I str2ds.py MOVIE.STR.raw2352 out.bin [--fps N] [--base OTHER.STR.raw2352 other.bin]
       (default 15; the in-game movies use 10; other.bin is what this tool made of OTHER.STR)
"""
import collections
import os
import struct
import subprocess
import sys
import tempfile

TOOLS = os.path.dirname(os.path.abspath(__file__))
MAGIC = 0x33564D52  # "RMV3": key frames + tile deltas, 8-bit audio
MAGIC_SHARED = 0x34564D52  # "RMV4": the same with pictures of another file
SHARED_MIN = 8      # fewer frames than this are not worth a span
W, H, FPS = 256, 128, 15
RATE = 22050        # the DS plays it at 16756991 / 760 = 22048.7 Hz
GROUP = 30          # frames sharing a palette (a key frame at least this often)
# tools/rmvdelta.c: what counts as a change worth sending. Looser values save
# more but leave blocks on screen (8 / 56 left a fifth of the tiles visibly
# wrong, tested on the DS); at 2 / 16 none is.
MEAN, BIGGEST = "2", "16"
KEY = 0x80000000
# the PS1's video compression changes still parts of the picture a little from
# frame to frame: smoothed over time they stay the same, and need not be sent
DENOISE = "hqdn3d=0:0:4:4"
PALETTE = ("split[a][b];[a]palettegen=max_colors=255:reserve_transparent=0:stats_mode=full[p];"
           "[b][p]paletteuse=dither=bayer:bayer_scale=5")


def lz77(data, tmp):
    src, dst = os.path.join(tmp, "in"), os.path.join(tmp, "out")
    with open(src, "wb") as f:
        f.write(data)
    subprocess.run([os.path.join(TOOLS, "lz77"), src, dst], check=True)
    return open(dst, "rb").read()


def encode_group(rgb, tmp):
    """One group of RGB frames -> (palette as DS colours, [packets])."""
    pal8 = subprocess.run(
        ["ffmpeg", "-hide_banner", "-loglevel", "error", "-f", "rawvideo", "-pix_fmt", "rgb24",
         "-s", f"{W}x{H}", "-i", "-", "-filter_complex", PALETTE, "-f", "rawvideo", "-pix_fmt", "pal8", "-"],
        input=rgb, check=True, capture_output=True).stdout
    size = W * H + 1024
    count = len(pal8) // size
    remap = bytes(min(i + 1, 255) for i in range(256))  # index 0 is the backdrop
    rgb_pal = bytearray(3)  # entry 0 unused
    ds_pal = [0] * 256
    for i in range(255):
        b, g, r, _ = pal8[W * H + 4 * i:W * H + 4 * i + 4]
        rgb_pal += bytes((r, g, b))
        ds_pal[i + 1] = (r >> 3) | (g >> 3) << 5 | (b >> 3) << 10
    rgb_pal += bytes(3 * 256 - len(rgb_pal))
    frames = b"".join(pal8[k * size:k * size + W * H].translate(remap) for k in range(count))
    out = subprocess.run([os.path.join(TOOLS, "rmvdelta"), str(W), str(H), MEAN, BIGGEST],
                         input=struct.pack("<I", count) + bytes(rgb_pal) + frames,
                         check=True, capture_output=True).stdout
    packets, p = [], 0
    for _ in range(count):
        n = struct.unpack_from("<I", out, p)[0]
        packets.append(lz77(out[p + 4:p + 4 + n], tmp))
        p += 4 + n
    return ds_pal, packets


def hashes(src, *options):
    """One hash for each picture, as decoded."""
    out = subprocess.run(["ffmpeg", "-nostdin", "-hide_banner", "-loglevel", "error", "-f", "psxstr", "-i", src,
                          "-an", *options, "-f", "framemd5", "-"], check=True, capture_output=True, text=True).stdout
    return [line.split()[-1] for line in out.splitlines() if line and line[0] != "#"]


def shown(pictures, picked):
    """The number of the source picture each frame shows (ffmpeg's -r drops some of them)."""
    out, i = [], 0
    for h in picked:
        while pictures[i] != h:
            i += 1
        out.append(i)
    return out


def groups(path):
    """The key frames of a converted movie: [(first frame, frames, offset, largest packet, end)]."""
    data = open(path, "rb").read()
    magic, _, _, fps, frames, _, audio, samples, _ = struct.unpack_from("<IHHHHIIII", data)
    if magic != MAGIC:
        sys.exit(f"{path}: not RMV3")
    out, p = [], 28
    for k in range(frames):
        size = struct.unpack_from("<I", data, p)[0]
        if size & KEY:
            out.append([k, 0, p, 0, 0])
        out[-1][1] += 1
        out[-1][3] = max(out[-1][3], size & ~KEY)
        p += 4 + (size & ~KEY) + (512 if size & KEY else 0)
        out[-1][4] = p
    return out, fps, data[audio:audio + samples], audio


def shared_spans(src, base_src, base_groups, fps):
    """[(first frame here, frames, offset in the base, largest packet)] shown from the base file."""
    every, fewer = ("-fps_mode", "passthrough"), ("-r", str(fps))
    hers, his = hashes(src, *every), hashes(base_src, *every)
    here = shown(hers, hashes(src, *fewer))
    place = {}
    for k, h in enumerate(his):
        place.setdefault(h, k)
    moved = collections.Counter(place[h] - k for k, h in enumerate(hers) if h in place)
    found = []
    for by, many in moved.items(): # his picture k + by is her picture k
        if many < 2 * SHARED_MIN:
            continue
        ok = [k + by < len(his) and k + by >= 0 and his[k + by] == hers[k] for k in here]
        step = round(by * fps / FPS)
        for first, count, offset, largest, end in base_groups:
            start, n = first - step, 0
            while 0 <= start and n < count and start + n < len(ok) and ok[start + n]:
                n += 1
            if n >= min(SHARED_MIN, count):
                found.append((n, start, offset, largest, end if n == count else 0))
    spans, taken = [], set()
    for n, start, offset, largest, end in sorted(found, reverse=True):
        if not taken & set(range(start, start + n)):
            taken |= set(range(start, start + n))
            spans.append((start, n, offset, largest, end))
    joined = []
    for start, n, offset, largest, end in sorted(spans):
        if joined and joined[-1][0] + joined[-1][1] == start and joined[-1][4] == offset: # goes on in the file
            joined[-1] = (joined[-1][0], joined[-1][1] + n, joined[-1][2], max(joined[-1][3], largest), end)
        else:
            joined.append((start, n, offset, largest, end))
    return [span[:4] for span in joined], len(here)


def main():
    src, out = sys.argv[1], sys.argv[2]
    fps = int(sys.argv[sys.argv.index("--fps") + 1]) if "--fps" in sys.argv else FPS
    base = sys.argv[sys.argv.index("--base") + 1:][:2] if "--base" in sys.argv else None
    for tool in ("lz77", "rmvdelta"):
        if not os.path.exists(os.path.join(TOOLS, tool)):
            subprocess.run(["cc", "-O2", "-o", os.path.join(TOOLS, tool), os.path.join(TOOLS, tool + ".c")],
                           check=True)
    audio = subprocess.run(
        ["ffmpeg", "-nostdin", "-hide_banner", "-loglevel", "error", "-f", "psxstr", "-i", src, "-vn",
         "-ac", "1", "-ar", str(RATE), "-f", "s16le", "-"],
        check=True, capture_output=True).stdout
    samples = struct.unpack(f"<{len(audio) // 2}h", audio[:len(audio) // 2 * 2])
    sound = bytes((max(-128, min(127, (v + 128) >> 8)) & 0xFF) for v in samples)
    shared, total = [], None
    if base:
        base_groups, base_fps, base_sound, base_audio = groups(base[1])
        if base_fps != fps:
            sys.exit(f"{base[1]}: {base_fps} frames a second, not {fps}")
        shared, total = shared_spans(src, base[0], base_groups, fps)
    video = subprocess.Popen(
        ["ffmpeg", "-nostdin", "-hide_banner", "-loglevel", "error", "-f", "psxstr", "-i", src, "-an",
         "-vf", f"scale={W}:{H}:flags=lanczos,{DENOISE}", "-r", str(fps), "-f", "rawvideo", "-pix_fmt", "rgb24", "-"],
        stdout=subprocess.PIPE)
    frame = W * H * 3
    body, count, largest = bytearray(), 0, 0
    spans = []  # [offset (its own: in the body), frames, 1 = in the base]
    with tempfile.TemporaryDirectory() as tmp:
        for start, n, offset, big in shared + [(None, 0, 0, 0)]:
            own = len(body), count
            while start is None or count < start: # her own pictures up to there
                rgb = video.stdout.read(frame * (GROUP if start is None else min(GROUP, start - count)))
                if len(rgb) < frame:
                    break
                palette, packets = encode_group(rgb[:len(rgb) // frame * frame], tmp)
                for k, lz in enumerate(packets):
                    lz += bytes(-len(lz) % 4)
                    largest = max(largest, len(lz))
                    body += struct.pack("<I", len(lz) | (KEY if k == 0 else 0))
                    if k == 0:
                        body += struct.pack("<256H", *palette)
                    body += lz
                    count += 1
            if count > own[1]:
                spans.append([own[0], count - own[1], 0])
            if start is not None:
                if count != start or len(video.stdout.read(frame * n)) != frame * n:
                    sys.exit(f"{src}: ends before frame {start + n}")
                spans.append([offset, n, 1])
                largest = max(largest, big)
                count += n
    video.wait()
    if total not in (None, count):
        sys.exit(f"{src}: {count} frames, {total} expected")
    if base:
        same = sound == base_sound
        at = 28 + 16 + 8 * len(spans)
        name = os.path.splitext(os.path.basename(base[1]))[0].encode()
        table = struct.pack("<12sHH", name, len(spans), same) + b"".join(
            struct.pack("<IHH", offset + (0 if other else at), n, other) for offset, n, other in spans)
        where = base_audio if same else at + len(body)
        stored = b"" if same else sound
    else:
        table, where, stored = b"", 28 + len(body), sound
    head = struct.pack("<IHHHHIIII", MAGIC_SHARED if base else MAGIC, W, H, fps, count, RATE, where, len(sound), largest)
    data = head + table + body + stored
    with open(out, "wb") as f:
        f.write(data)
    print(f"{out}: {count} frames ({count / fps:.1f} s), {len(samples) / RATE:.1f} s audio, "
          f"{len(data) / 1e6:.1f} MB" + (f", {sum(n for _, n, o in spans if o)} frames of {base[1]} in "
          f"{sum(o for _, _, o in spans)} spans" + (" and its sound" if same else "") if base else ""))


if __name__ == "__main__":
    main()
