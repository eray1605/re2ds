// Host test of source/save.c: the power goes at every step of a save, and the
// slots must still be the old ones or the new ones, never lost.
//   cc -O1 -g -fsanitize=undefined -Itests/stubs -Isource tests/save_host.c -o build/save_host
//   mkdir -p build/save_test && (cd build/save_test && ../save_host)
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <sys/wait.h>
#include <unistd.h>

static int steps_left = -1; // file operations until the power goes, -1 never
static int step(void)
{
    if (steps_left == 0)
        _exit(9); // stdio's buffers are lost too
    if (steps_left > 0)
        steps_left--;
    return 0;
}
static size_t cut_fwrite(const void *p, size_t size, size_t n, FILE *f)
{
    if (steps_left == 0) { // half of it reaches the card
        fwrite(p, 1, size * n / 2, f);
        fflush(f);
    }
    step();
    return fwrite(p, size, n, f);
}
static FILE *cut_fopen(const char *name, const char *mode) { step(); return fopen(name, mode); }
static int cut_fclose(FILE *f) { step(); return fclose(f); }
static int cut_remove(const char *name) { step(); return remove(name); }
static int cut_rename(const char *a, const char *b) // as on FAT: not onto a file
{
    step();
    return access(b, F_OK) == 0 ? -1 : rename(a, b);
}
#define fwrite cut_fwrite
#define fopen cut_fopen
#define fclose cut_fclose
#define remove cut_remove
#define rename cut_rename
#include "../source/save.c"

static SaveSlot slots[SAVE_SLOTS], back[SAVE_SLOTS];
static void fill(int n)
{
    memset(slots, 0, sizeof(slots));
    for (int i = 0; i < SAVE_SLOTS; i++) {
        slots[i].used = 1;
        slots[i].stage = 1;
        slots[i].hp = n;
    }
}

int main(void)
{
    int bad = 0, cuts = 0, now = 1;
    mkdir("sd:", 0755);
    (remove)("sd:/re2ds.sav");
    (remove)("sd:/re2ds.tmp");
    if (!save_init() || save_read(slots))
        return puts("a new card: wrong"), 1;
    fill(now);
    if (!save_write(slots) || !save_read(back) || memcmp(slots, back, sizeof(slots)))
        return puts("a plain save: wrong"), 1;
    for (int cut = 0;; cut++) {
        int next = now + 1, status;
        fflush(stdout);
        pid_t pid = fork();
        if (!pid) {
            fill(next);
            steps_left = cut;
            _exit(save_write(slots) ? 0 : 1);
        }
        waitpid(pid, &status, 0);
        if (!save_init() || !save_read(back) || (back[0].hp != now && back[0].hp != next) ||
            back[SAVE_SLOTS - 1].hp != back[0].hp) {
            printf("cut at step %d: hp %d, wanted %d or %d\n", cut, back[0].hp, now, next);
            bad++;
        }
        now = back[0].hp; // ... and the next save starts from what the cut left
        if (WEXITSTATUS(status) == 0)
            break;
        cuts++;
    }
    fill(500);
    if (!save_write(slots) || !save_read(back) || memcmp(slots, back, sizeof(slots)))
        bad++;
    // a file of version 7: its slots end before who is played, that reads as Leon with an empty stash
    fill(77);
    slots[3].partner_hp = 120;
    slots[3].partner_poison = 1;
    enum { V7_SIZE = (offsetof(SaveSlot, player_type) + 3) & ~3 };
    SaveHeader old = { SAVE_MAGIC, 7, SAVE_SLOTS, V7_SIZE };
    FILE *f = fopen("sd:/re2ds.sav", "wb");
    fwrite(&old, sizeof(old), 1, f);
    for (int i = 0; i < SAVE_SLOTS; i++)
        fwrite(&slots[i], V7_SIZE, 1, f);
    fclose(f);
    (remove)("sd:/re2ds.tmp");
    if (!save_read(back) || memcmp(slots, back, sizeof(slots)) || back[3].partner_hp != 120) {
        puts("a file of version 7: wrong");
        bad++;
    }
    // ... of version 8: without the side pack's slots, what stood in its padding is not one of them
    fill(78);
    slots[5].player_type = 0x0E;
    slots[5].stash.items[7].item = 0x15;
    slots[5].stash.equipped = 2;
    slots[5].stash.hp = 66;
    enum { V8_END = offsetof(SaveSlot, stash) + offsetof(PlayerStash, more), V8_SIZE = (V8_END + 3) & ~3 };
    old.version = 8;
    old.slot_size = V8_SIZE;
    f = fopen("sd:/re2ds.sav", "wb");
    fwrite(&old, sizeof(old), 1, f);
    for (int i = 0; i < SAVE_SLOTS; i++) {
        uint8_t raw[V8_SIZE];
        memset(raw, 0xFF, sizeof(raw));
        memcpy(raw, &slots[i], V8_END);
        fwrite(raw, V8_SIZE, 1, f);
    }
    fclose(f);
    (remove)("sd:/re2ds.tmp");
    if (!save_read(back) || memcmp(slots, back, sizeof(slots)) || back[5].stash.hp != 66) {
        puts("a file of version 8: wrong");
        bad++;
    }
    // ... of version 9: no rounds, whatever its padding held
    fill(79);
    slots[7].more[1].item = 0x16;
    enum { V9_END = offsetof(SaveSlot, rounds), V9_SIZE = (V9_END + 3) & ~3 };
    old.version = 9;
    old.slot_size = V9_SIZE;
    f = fopen("sd:/re2ds.sav", "wb");
    fwrite(&old, sizeof(old), 1, f);
    for (int i = 0; i < SAVE_SLOTS; i++) {
        uint8_t raw[V9_SIZE];
        memset(raw, 0xFF, sizeof(raw));
        memcpy(raw, &slots[i], V9_END);
        fwrite(raw, V9_SIZE, 1, f);
    }
    fclose(f);
    (remove)("sd:/re2ds.tmp");
    if (!save_read(back) || back[0].rounds || back[11].rounds || back[7].more[1].item != 0x16 || back[7].hp != 79) {
        puts("a file of version 9: wrong");
        bad++;
    }
    slots[7].rounds = 2;
    if (!save_write(slots) || !save_read(back) || back[7].rounds != 2 || back[6].rounds)
        puts("the rounds: wrong"), bad++;
    // the settings: the power goes at every step; the old ones or the new ones must be there
    (remove)("sd:/re2ds.cfg");
    (remove)("sd:/re2ds.cft");
    if (settings_read() || settings.bgm != 100 || settings.se != 100 || settings.mono || settings.aim != AIM_AUTO) {
        puts("settings: no file, not the defaults");
        bad++;
    }
    settings = (Settings){ 100, 90, 1, AIM_MANUAL };
    if (!settings_write()) {
        puts("settings: not written");
        bad++;
    }
    int at = 100;
    for (int cut = 0;; cut++) {
        int want = at == 0 ? 100 : at - 1;
        pid_t pid = fork();
        if (pid == 0) {
            settings.bgm = (uint8_t)want;
            steps_left = cut;
            int ok = settings_write();
            _exit(ok ? 0 : 1);
        }
        int st;
        waitpid(pid, &st, 0);
        settings = (Settings){ 1, 1, 0, 0 };
        if (!settings_read() || (settings.bgm != at && settings.bgm != want) || settings.se != 90 || !settings.mono ||
            settings.aim != AIM_MANUAL) {
            printf("settings: cut %d: lost\n", cut);
            bad++;
        }
        at = settings.bgm;
        cuts++;
        if (WIFEXITED(st) && WEXITSTATUS(st) == 0)
            break;
        if (cut > 100) {
            puts("settings: never written");
            bad++;
            break;
        }
    }
    f = fopen("sd:/re2ds.cfg", "r+b"); // a damaged file: what was set stays
    fputc('X', f);
    fclose(f);
    (remove)("sd:/re2ds.cft");
    settings.bgm = 33;
    if (settings_read() || settings.bgm != 33) {
        puts("settings: a damaged file was taken");
        bad++;
    }
    printf("%d power cuts, %d wrong\n", cuts, bad);
    return bad != 0;
}
