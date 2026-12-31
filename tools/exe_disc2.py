"""Claire's program (SLES_109.72) with its data tables where Leon's (SLES_009.72) has them.

Both discs hold the same program; from 0x80092700 on, disc 2 has everything 104 bytes earlier. The
tools know the addresses of disc 1, so 104 bytes are put in there. Pointers are not changed: only for
the tables that hold none (models, skins, voices).

Usage: python3 -I exe_disc2.py SLES_109.72 out.bin
"""
import sys

BASE = 0x80010000 - 0x800
SHIFT_AT, SHIFT = 0x80092700, 104


def main():
    d = open(sys.argv[1], "rb").read()
    at = SHIFT_AT - SHIFT - BASE
    open(sys.argv[2], "wb").write(d[:at] + bytes(SHIFT) + d[at:])


if __name__ == "__main__":
    main()
