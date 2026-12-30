// Host test of source/ending.c: the rank's points and the rewards, and a whole ending with START
// pressed; the results and the reward screen are written as pictures.
//   cc -O1 -g -fsanitize=undefined -Itests/stubs -Isource tests/ending_host.c -o build/ending_host
//   ./build/ending_host [out_dir]
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include <nds.h>
enum { KEY_A = 1, KEY_START = 8 };
enum { LZ77, DISPLAY_BG0_ACTIVE = 1, DISPLAY_SPR_ACTIVE = 2 };
static uint32_t REG_DISPCNT, down;
static uint16_t BG_PALETTE[256];
static uint8_t BG_GFX[256 * 192];
static int press_every, ticks, brightness;
static void scanKeys(void) { down = press_every && ++ticks % press_every == 0 ? KEY_START : 0; }
static uint32_t keysDown(void) { return down; }
#define swiWaitForVBlank() ((void)0)
#define DC_FlushRange(p, n) ((void)0)
#define dmaCopy(from, to, n) memcpy(to, from, n)
#define setBrightness(screens, b) ((void)((screens) & 1 ? (brightness = (b)) : 0))
static void decompress(const void *in, void *out, int type)
{
    const uint8_t *p = in;
    uint8_t *o = out;
    uint32_t size = (uint32_t)(p[1] | p[2] << 8 | p[3] << 16), n = 0;
    (void)type;
    p += 4;
    while (n < size) {
        int flags = *p++;
        for (int b = 0; b < 8 && n < size; b++, flags <<= 1) {
            if (flags & 0x80) {
                int len = (p[0] >> 4) + 3, dist = ((p[0] & 15) << 8 | p[1]) + 1;
                p += 2;
                while (len--)
                    o[n] = o[n - dist], n++;
            } else {
                o[n++] = *p++;
            }
        }
    }
}
#include "../source/ending.c"

static long loaded;
static const char *out_dir;
static int pictures;
static void picture(void)
{
    char path[256];
    snprintf(path, sizeof(path), "%s/end%d.ppm", out_dir, pictures++);
    FILE *f = fopen(path, "wb");
    fprintf(f, "P6\n256 192\n255\n");
    for (int i = 0; i < 256 * 192; i++) {
        uint16_t c = BG_PALETTE[BG_GFX[i]];
        uint8_t rgb[3] = { (c & 31) << 3, (c >> 5 & 31) << 3, (c >> 10 & 31) << 3 };
        fwrite(rgb, 1, 3, f);
    }
    fclose(f);
}
void *asset_load(const char *path, uint32_t *size)
{
    char real[128];
    snprintf(real, sizeof(real), "nitrofiles/%s", path + 7);
    FILE *f = fopen(real, "rb");
    if (!f)
        return NULL;
    fseek(f, 0, SEEK_END);
    long n = ftell(f);
    rewind(f);
    void *p = malloc((size_t)n);
    if (fread(p, 1, (size_t)n, f) != (size_t)n)
        exit(2);
    fclose(f);
    if (size)
        *size = (uint32_t)n;
    loaded++;
    return p;
}
void asset_free(void *p)
{
    if (p)
        loaded--;
    free(p);
}
int movie_play(const char *name) { (void)name; return 1; }
void movie_end(void) {}
static int last_brightness;
void music_frame(void)
{
    if (out_dir && brightness < last_brightness && last_brightness == 0) // a picture just before it fades out
        picture();
    last_brightness = brightness;
}
void music_pair(int main, int sub) { (void)main; (void)sub; }
void music_control(int id, int op, int type, int left, int right)
{
    (void)id; (void)op; (void)type; (void)left; (void)right;
}

static int wrong;
#define CHECK(x) do { if (!(x)) { printf("line %d: %s\n", __LINE__, #x); wrong++; } } while (0)

int main(int argc, char **argv)
{
    static uint8_t work[256 * 192];
    EndingStats best = { .frames = 540000, .scenario_b = 1 };
    CHECK(ending_rank(&best, NULL, NULL, NULL) == 0);
    CHECK(ending_rewards(&best) == (REWARD_SMG | REWARD_ROCKET | REWARD_GATLING));
    EndingStats st = best;
    st.scenario_b = 0;
    CHECK(ending_rewards(&st) == REWARD_ROCKET);    // A gives only this one
    st = best, st.easy = 1;
    CHECK(ending_rewards(&st) == 0);
    st = best, st.owned = REWARD_ROCKET;
    CHECK(ending_rewards(&st) == (REWARD_SMG | REWARD_GATLING));
    st = best, st.frames++;                         // a frame over 2.5 hours
    CHECK(ending_rewards(&st) == (REWARD_SMG | REWARD_GATLING));
    st = best, st.saves = 1, st.sprays = 1;         // 280 points
    CHECK(ending_rank(&st, NULL, NULL, NULL) == 0 && ending_rewards(&st) == REWARD_ROCKET);
    st = best, st.special_weapon = 1;               // 250: rank B still earns
    CHECK(ending_rank(&st, NULL, NULL, NULL) == 1 && ending_rewards(&st) == 7);
    st = best, st.saves = 20, st.sprays = 1;        // 185: rank C
    CHECK(ending_rank(&st, NULL, NULL, NULL) == 2 && ending_rewards(&st) == 0);

    // the extra modes: rank A once, then after two more rounds B; not on EASY, not in A
    CHECK(ending_gifts(&best) == GIFT_SURVIVOR);
    st = best, st.scenario_b = 0;
    CHECK(ending_gifts(&st) == 0);
    st = best, st.easy = 1, st.hint = 1;
    CHECK(ending_gifts(&st) == 0);
    st = best, st.special_weapon = 1, st.rounds = 5, st.hint = 1; // rank B
    CHECK(ending_gifts(&st) == GIFT_HINT);
    st.had_survivor = 1;
    CHECK(ending_gifts(&st) == (GIFT_TOFU | GIFT_HINT));
    st.rounds = 1;
    CHECK(ending_gifts(&st) == GIFT_HINT);
    st.rounds = 2, st.had_tofu = 1, st.hint = 0;
    CHECK(ending_gifts(&st) == 0);

    if (argc > 1)
        out_dir = argv[1];
    ending_run(&best, work);                        // nobody presses anything
    press_every = 50;
    st = best, st.scenario_b = 0;
    ending_run(&st, work);
    st.saves = 20, st.sprays = 6;                   // no reward: no screen
    ending_run(&st, work);
    press_every = 0;
    for (int g = GIFT_SURVIVOR; g <= GIFT_HINT; g <<= 1)
        ending_gift(g, work);
    ending_survivor(work);
    CHECK(loaded == 0);
    printf("%d wrong\n", wrong);
    return wrong != 0;
}
