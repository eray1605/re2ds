"""Keep of Claire's converted files only what differs from Leon's.

A file Leon has and she does not (for a room or a voice clip) becomes an empty one, so that the
game does not take his (source/assets.c).

Usage: python3 -I claire_overlay.py build/ds_claire build/ds nitrofiles/claire
"""
import collections
import os
import re
import shutil
import struct
import sys

PER_GAME = re.compile(r"(room/room\w+|mask/room\w+|sound/room\w+|voice/\w+)\.bin")


def files(root):
    return {os.path.relpath(os.path.join(p, n), root) for p, _, names in os.walk(root) for n in names}


def add_movie_lines(claire, leon):
    """Her subtitles, and Leon's for the movies that are only on his disc's side of the ROM or whose
    sound is in one of his files ("RMV4", tools/str2ds.py)."""
    paths = [os.path.join(d, "subs", "subs.txt") for d in (claire, leon)]
    if not all(os.path.exists(p) for p in paths):
        return
    hers, his = ({b.split("\n", 1)[0]: b for b in open(p).read().split("@") if b} for p in paths)
    for key, block in his.items():
        if key not in hers and not re.match(r"(s\d|c)_\d", key) and not os.path.exists(os.path.join(claire, "movie", key + ".bin")):
            hers[key] = block
    for name in sorted(os.listdir(os.path.join(claire, "movie"))):
        with open(os.path.join(claire, "movie", name), "rb") as f:
            magic, base, _, flags = struct.unpack("<I24x12sHH", f.read(44))
        base, key = base.rstrip(b"\0").decode("ascii", "replace"), os.path.splitext(name)[0]
        if magic == 0x34564D52 and flags & 1 and base in his:
            hers[key] = "\n".join([key] + his[base].split("\n")[1:])
    open(paths[0], "w").write("".join("@" + b.rstrip("\n") + "\n" for b in hers.values()))


def main():
    claire, leon, out = sys.argv[1:4]
    add_movie_lines(claire, leon)
    a, b = files(claire), files(leon)
    shutil.rmtree(out, ignore_errors=True)
    total, kept, same, none = collections.Counter(), collections.Counter(), 0, 0
    for n in sorted(a | b):
        d = os.path.dirname(n)
        if n in a:
            data = open(os.path.join(claire, n), "rb").read()
            if n in b and data == open(os.path.join(leon, n), "rb").read():
                same += 1
                continue
        elif PER_GAME.fullmatch(n) and os.path.basename(n) != "index.bin":
            data = b""
            none += 1
        else:
            continue
        os.makedirs(os.path.join(out, d), exist_ok=True)
        open(os.path.join(out, n), "wb").write(data)
        kept[d] += 1
        total[d] += len(data)
    for d in sorted(kept):
        print(f"{d}: {kept[d]} files, {total[d] / 2**20:.1f} MB")
    print(f"claire: {sum(total.values()) / 2**20:.1f} MB; {same} files the same as Leon's, {none} only his")


if __name__ == "__main__":
    main()
