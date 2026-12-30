// re2ds - save games (see save.h).
//
// File: u32 "RSV1", u16 version, u16 slot count, u32 slot size, then the
// slots as SaveSlot. Written whole every time (about 30 KB), first as
// re2ds.tmp: only when that reads back right does it take the old file's
// place, so that a power loss at any moment leaves one whole file.
#include <fat.h>
#include <stddef.h>
#include <nds.h>
#include <stdio.h>
#include <string.h>

#include "save.h"

#define SAVE_MAGIC 0x31565352  // "RSV1"
#define SAVE_VERSION 10
// version 1 slots ended before bgm_saved (padded to the struct's 4-byte alignment)
#define SLOT_V1_SIZE ((offsetof(SaveSlot, bgm_saved) + 3) & ~(size_t)3)

typedef struct {
    uint32_t magic;
    uint16_t version, slots;
    uint32_t slot_size;
} SaveHeader;

// The DSi's SD card is "sd:", a flashcart's (DLDI) "fat:"
static const char *const paths[] = { "sd:/re2ds.sav", "fat:/re2ds.sav" };
static const char *const new_paths[] = { "sd:/re2ds.tmp", "fat:/re2ds.tmp" };
static int mounted, path = -1;

static int exists(const char *name)
{
    FILE *f = fopen(name, "rb");
    if (f)
        fclose(f);
    return f != NULL;
}

int save_init(void)
{
    mounted = fatInitDefault();
    if (!mounted)
        return 0;
    // the first device we can write to
    for (unsigned i = 0; i < sizeof(paths) / sizeof(paths[0]); i++) {
        if (exists(paths[i]) || exists(new_paths[i])) {
            path = i;
            return 1;
        }
    }
    for (unsigned i = 0; i < sizeof(paths) / sizeof(paths[0]); i++) {
        FILE *f = fopen(paths[i], "ab");
        if (f) {
            fclose(f);
            remove(paths[i]); // created only to see that it works
            path = i;
            return 1;
        }
    }
    return 0;
}

int save_available(void) { return mounted && path >= 0; }

static int read_file(const char *name, SaveSlot slots[SAVE_SLOTS])
{
    memset(slots, 0, sizeof(SaveSlot) * SAVE_SLOTS);
    FILE *f = fopen(name, "rb");
    if (!f)
        return 0;
    SaveHeader h;
    int ok = fread(&h, sizeof(h), 1, f) == 1 && h.magic == SAVE_MAGIC && h.slots == SAVE_SLOTS;
    // Every version appends fields: an older slot is read into the start of
    // the new one, the rest stays 0 (version 1: no music table, version 2:
    // no documents).
    if (ok && h.version >= 1 && h.version <= SAVE_VERSION && h.slot_size >= SLOT_V1_SIZE &&
        h.slot_size <= sizeof(SaveSlot)) {
        memset(slots, 0, sizeof(SaveSlot) * SAVE_SLOTS);
        for (int i = 0; i < SAVE_SLOTS && ok; i++) {
            ok = fread(&slots[i], h.slot_size, 1, f) == 1;
            if (h.version < 2)
                slots[i].bgm_saved = 0; // was padding: the starting music table
            if (h.version < 6)
                slots[i].poison = 0;    // was padding too
            // the partner's HP was not kept: room 410 (scd_op_89) has set 200 by
            // stage 4; before it is 0 as in a new game
            if (h.version < 7)
                slots[i].partner_hp = slots[i].used && slots[i].stage >= 4 ? 200 : 0;
            if (h.version < 9)
                memset(slots[i].stash.more, 0, sizeof(slots[i].stash.more)); // version 8's padding
            if (h.version < 10)
                slots[i].rounds = 0;    // may have been padding too
        }
    } else {
        ok = 0;
    }
    fclose(f);
    if (!ok)
        memset(slots, 0, sizeof(SaveSlot) * SAVE_SLOTS);
    return ok;
}

int save_read(SaveSlot slots[SAVE_SLOTS])
{
    memset(slots, 0, sizeof(SaveSlot) * SAVE_SLOTS);
    // the new file alone: the power went between the last two steps of save_write
    return save_available() && (read_file(paths[path], slots) || read_file(new_paths[path], slots));
}

static int write_file(const char *name, const SaveHeader *h, const SaveSlot slots[SAVE_SLOTS])
{
    FILE *f = fopen(name, "wb");
    if (!f)
        return 0;
    int ok = fwrite(h, sizeof(*h), 1, f) == 1 && fwrite(slots, sizeof(SaveSlot), SAVE_SLOTS, f) == SAVE_SLOTS;
    return fclose(f) == 0 && ok;
}

// Is on the card what was written?
static int same_file(const char *name, const SaveHeader *h, const SaveSlot slots[SAVE_SLOTS])
{
    uint8_t part[512];
    const uint8_t *want = (const uint8_t *)slots;
    size_t left = sizeof(SaveSlot) * SAVE_SLOTS;
    FILE *f = fopen(name, "rb");
    if (!f)
        return 0;
    int ok = fread(part, sizeof(*h), 1, f) == 1 && !memcmp(part, h, sizeof(*h));
    while (ok && left) {
        size_t n = left < sizeof(part) ? left : sizeof(part);
        ok = fread(part, 1, n, f) == n && !memcmp(part, want, n);
        want += n;
        left -= n;
    }
    fclose(f);
    return ok;
}

int save_write(const SaveSlot slots[SAVE_SLOTS])
{
    if (!save_available())
        return 0;
    const char *file = paths[path], *next = new_paths[path];
    // the only whole file is the new one of last time: it must not be written over
    if (!exists(file) && exists(next) && rename(next, file) != 0)
        return 0;
    SaveHeader h = { SAVE_MAGIC, SAVE_VERSION, SAVE_SLOTS, sizeof(SaveSlot) };
    if (!write_file(next, &h, slots) || !same_file(next, &h, slots)) {
        remove(next);
        return 0;
    }
    remove(file); // FAT does not rename onto an existing file
    return rename(next, file) == 0 || exists(next);
}

// ------------------------------------------------------------ the settings
#define SETTINGS_MAGIC 0x31464352 // "RCF1": u32, then Settings as it is, then the sum of its bytes
static const char *const cfg_paths[] = { "sd:/re2ds.cfg", "fat:/re2ds.cfg" };
static const char *const cfg_new_paths[] = { "sd:/re2ds.cft", "fat:/re2ds.cft" };

typedef struct {
    uint32_t magic;
    Settings s;
    uint32_t sum;
} SettingsFile;

// The PS1 starts with TYPE A (manual aim); this port has always aimed by itself, so that is the
// default here.
Settings settings = { 100, 100, 0, AIM_AUTO };

static uint32_t settings_sum(const Settings *s)
{
    uint32_t sum = 0x5A;
    for (unsigned i = 0; i < sizeof(*s); i++)
        sum += ((const uint8_t *)s)[i];
    return sum;
}

static int settings_file(const char *name, Settings *out)
{
    SettingsFile c;
    FILE *f = fopen(name, "rb");
    if (!f)
        return 0;
    int ok = fread(&c, sizeof(c), 1, f) == 1 && c.magic == SETTINGS_MAGIC && c.sum == settings_sum(&c.s) &&
             c.s.bgm <= 100 && c.s.se <= 100 && c.s.mono <= 1 && c.s.aim <= AIM_AUTO;
    fclose(f);
    if (ok)
        *out = c.s;
    return ok;
}

int settings_read(void)
{
    return save_available() &&
           (settings_file(cfg_paths[path], &settings) || settings_file(cfg_new_paths[path], &settings));
}

int settings_write(void)
{
    if (!save_available())
        return 0;
    const char *file = cfg_paths[path], *next = cfg_new_paths[path];
    Settings back;
    if (settings_file(file, &back)) {
        if (!memcmp(&back, &settings, sizeof(back)))
            return 1; // nothing new
    } else if (settings_file(next, &back)) { // the only whole one: it must not be written over
        remove(file);
        if (rename(next, file) != 0)
            return 0;
    }
    SettingsFile c = { SETTINGS_MAGIC, settings, settings_sum(&settings) };
    FILE *f = fopen(next, "wb");
    if (!f)
        return 0;
    int ok = fwrite(&c, sizeof(c), 1, f) == 1;
    if (fclose(f) != 0 || !ok || !settings_file(next, &back) || memcmp(&back, &settings, sizeof(back))) {
        remove(next);
        return 0;
    }
    remove(file);
    return rename(next, file) == 0 || exists(next);
}
