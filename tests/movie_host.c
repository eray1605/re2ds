// Host test: a converted movie (tools/str2ds.py) against the disc's. Unpacks every frame as source/movie.c
// does, "RMV4" with the other movie's file, and compares it with the picture of the PS1's file.
// Build: cc -O2 tests/movie_host.c -o build/movie_host -lm
// Run:   ffmpeg -f psxstr -i X.STR.raw2352 -an -vf scale=256:128:flags=lanczos -r 10 -f rawvideo
//        -pix_fmt rgb24 - | ./build/movie_host her.bin [folder of the other movie]
#include <math.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define W 256
#define H 128
#define TILES (W / 8 * H / 8)

static uint8_t picture[W * H], packet[1 << 20], unpacked[1 << 17], want[W * H * 3];
static uint16_t palette[256];

static uint32_t unlz(const uint8_t *in, uint32_t size) // the BIOS' LZ77; 0 = broken
{
    uint32_t len = in[1] | in[2] << 8 | in[3] << 16, o = 0, p = 4;
    if (in[0] != 0x10 || len > sizeof(unpacked))
        return 0;
    while (o < len) {
        int flags = in[p++];
        for (int b = 7; b >= 0 && o < len; b--) {
            if (p > size)
                return 0;
            if (!(flags >> b & 1)) {
                unpacked[o++] = in[p++];
                continue;
            }
            uint32_t n = (in[p] >> 4) + 3, back = ((in[p] & 15) << 8 | in[p + 1]) + 1;
            p += 2;
            if (back > o)
                return 0;
            while (n-- && o < len) {
                unpacked[o] = unpacked[o - back];
                o++;
            }
        }
    }
    return len;
}

int main(int argc, char **argv)
{
    struct { uint32_t magic; uint16_t w, h, fps, frames; uint32_t rate, audio, samples, max_lz; } h;
    struct { char base[12]; uint16_t spans, flags; } shared = { "", 0, 0 };
    struct { uint32_t offset; uint16_t frames, in_base; } spans[256];
    FILE *own = fopen(argv[1], "rb"), *base = NULL, *from = own;
    if (argc < 2 || !own || fread(&h, 28, 1, own) != 1 || (h.magic != 0x33564D52 && h.magic != 0x34564D52))
        return printf("%s: not a movie\n", argv[1]), 1;
    if (h.magic == 0x34564D52) {
        char path[256];
        if (fread(&shared, 16, 1, own) != 1 || shared.spans > 256 || fread(spans, 8, shared.spans, own) != shared.spans)
            return printf("%s: spans\n", argv[1]), 1;
        snprintf(path, sizeof(path), "%s/%.11s.bin", argc > 2 ? argv[2] : "nitrofiles/movie", shared.base);
        if (!(base = fopen(path, "rb")))
            return printf("%s: missing\n", path), 1;
    }
    int span = 0, left = 0, errors = 0, borrowed = 0, bad = 0;
    double sum = 0, worst = 0;
    int worst_at = 0;
    for (int k = 0; k < h.frames; k++) {
        int fresh = 0;
        if (shared.spans && !left) {
            if (span >= shared.spans)
                return printf("%s: out of spans at %d\n", argv[1], k), 1;
            from = spans[span].in_base ? base : own;
            fseek(from, spans[span].offset, SEEK_SET);
            left = spans[span++].frames;
            fresh = 1;
        }
        left--;
        borrowed += from == base && base;
        uint32_t size = 0;
        if (fread(&size, 4, 1, from) != 1)
            return printf("%s: ends at %d\n", argv[1], k), 1;
        int key = size >> 31;
        size &= 0x7FFFFFFF;
        if ((fresh || !k) && !key)
            errors++, printf("%s: frame %d starts a span without a key\n", argv[1], k);
        if (size > h.max_lz || size > sizeof(packet) || (key && fread(palette, 2, 256, from) != 256) ||
            fread(packet, 1, size, from) != size)
            return printf("%s: frame %d has %u bytes (at most %u)\n", argv[1], k, size, h.max_lz), 1;
        uint32_t len = unlz(packet, size);
        if (key) {
            if (len != W * H)
                return printf("%s: key %d broken\n", argv[1], k), 1;
            memcpy(picture, unpacked, W * H);
        } else {
            const uint8_t *tile = unpacked + TILES / 8;
            for (int t = 0; t < TILES; t++)
                if (unpacked[t >> 3] >> (t & 7) & 1)
                    for (int y = 0; y < 8; y++, tile += 8)
                        memcpy(picture + (t / 32 * 8 + y) * W + t % 32 * 8, tile, 8);
            if (len != (uint32_t)(tile - unpacked))
                return printf("%s: delta %d broken\n", argv[1], k), 1;
        }
        if (fread(want, 1, sizeof(want), stdin) != sizeof(want))
            return printf("%s: the disc's ends at %d of %d\n", argv[1], k, h.frames), 1;
        double d = 0;
        for (int i = 0; i < W * H; i++) {
            uint16_t c = palette[picture[i]];
            for (int j = 0; j < 3; j++)
                d += abs((c >> 5 * j & 31) * 255 / 31 - want[3 * i + j]);
        }
        d /= W * H * 3;
        sum += d;
        bad += d > 8;
        if (d > worst)
            worst = d, worst_at = k;
    }
    if (shared.spans && (left || span != shared.spans))
        errors++, printf("%s: %d frames, %d spans left over\n", argv[1], left, shared.spans - span);
    FILE *a = shared.flags & 1 ? base : own;
    fseek(a, 0, SEEK_END);
    if (ftell(a) != (long)(h.audio + h.samples))
        errors++, printf("%s: sound ends at %u, the file at %ld\n", argv[1], h.audio + h.samples, ftell(a));
    printf("%s: %d frames, %d of %s; mean difference %.2f, worst %.2f at %d, %d over 8; %d errors\n", argv[1], h.frames,
           borrowed, shared.base, sum / h.frames, worst, worst_at, bad, errors);
    return errors != 0;
}
