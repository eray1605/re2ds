// re2ds - loading converted data from NitroFS
#include <malloc.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include <nds/arm9/decompress.h>

#include "assets.h"

int (*asset_low)(void);

#ifdef DEBUG_HEAP
#include <unistd.h>
char asset_failed[48];
uint32_t heap_low = 0xFFFFFFFF;

extern char *fake_heap_end; // calico's: where the heap must stop
uint32_t heap_free(uint32_t *largest)
{
    uint32_t top = (uint32_t)(fake_heap_end - (char *)sbrk(0)); // what malloc has not asked for yet
    if (largest) { // no call tells: halved until one fits
        uint32_t lo = 0, hi = top + mallinfo().fordblks;
        while (hi - lo > 1024) {
            uint32_t mid = (lo + hi) / 2;
            void *volatile p = malloc(mid); // volatile: else the compiler drops the pair and takes it as given
            free(p);
            if (p)
                lo = mid;
            else
                hi = mid;
        }
        *largest = lo;
    }
    return top + mallinfo().fordblks;
}

static void asset_error(const char *path, const char *what, long size)
{
    uint32_t largest, left = heap_free(&largest);
    snprintf(asset_failed, sizeof(asset_failed), "%s", path + (strncmp(path, "nitro:/", 7) ? 0 : 7));
    fprintf(stderr, "asset %s: %s (%ld bytes; heap %lu free, largest block %lu)\n", path, what, size,
            (unsigned long)left, (unsigned long)largest);
}

// Files that not every room, view or model has
static void asset_missing(const char *path)
{
    static const char *const optional[] = { "_rbj", "_blk", "_obj", "_esp", "_lit", "_skin", "/mask/", "/bg/", "_tex.bin", "/sound/room" };
    for (unsigned i = 0; i < sizeof(optional) / sizeof(optional[0]); i++)
        if (strstr(path, optional[i]))
            return;
    fprintf(stderr, "asset %s: no such file\n", path);
}
#else
#define asset_error(path, what, size) ((void)0)
#define asset_missing(path) ((void)0)
#endif

void *asset_alloc(uint32_t size)
{
    void *data = aligned_alloc(32, (size + 31) & ~31u);
    // newlib asks for the whole size again above its last free piece instead of for what that lacks:
    // 617's sounds (196 KB) did not fit with 110 KB and 184 KB side by side. Without that piece they do.
    if (!data && malloc_trim(0))
        data = aligned_alloc(32, (size + 31) & ~31u);
    if (!data && asset_low && asset_low()) {
        malloc_trim(0);
        data = aligned_alloc(32, (size + 31) & ~31u);
    }
#ifdef DEBUG_HEAP
    uint32_t left = heap_free(NULL);
    heap_low = left < heap_low ? left : heap_low;
#endif
    return data;
}

int asset_claire;

FILE *asset_open(const char *path)
{
    if (asset_claire && !strncmp(path, "nitro:/", 7)) {
        char hers[80];
        snprintf(hers, sizeof(hers), "nitro:/claire/%s", path + 7);
        FILE *f = fopen(hers, "rb");
        if (f) {
            fseek(f, 0, SEEK_END);
            long size = ftell(f);
            fseek(f, 0, SEEK_SET);
            if (size > 0)
                return f;
            fclose(f);
            return NULL;
        }
    }
    return fopen(path, "rb");
}

void *asset_load(const char *path, uint32_t *size_out)
{
    FILE *f = asset_open(path);
    if (!f) {
        asset_missing(path);
        return NULL;
    }
    fseek(f, 0, SEEK_END);
    long size = ftell(f);
    fseek(f, 0, SEEK_SET);
    void *data = asset_alloc((uint32_t)size);
    if (!data)
        asset_error(path, "no memory", size);
    if (data && fread(data, 1, size, f) != (size_t)size) {
        asset_error(path, "read error", size);
        free(data);
        data = NULL;
    }
    fclose(f);
    if (size_out)
        *size_out = (uint32_t)size;
    return data;
}

void asset_free(void *data)
{
    free(data);
}

int room_load(Room *room, const char *path)
{
    room->data = asset_load(path, NULL);
    if (!room->data)
        return 0;
    const uint8_t *p = room->data;
    room->header = (const RoomHeader *)p;
    if (room->header->magic != ROOM_MAGIC || room->header->version != ROOM_VERSION) {
        free(room->data);
        room->data = NULL;
        return 0;
    }
    p += sizeof(RoomHeader);
    room->cameras = (const RoomCamera *)p;
    p += sizeof(RoomCamera) * room->header->num_cameras;
    room->switches = (const RoomSwitch *)p;
    p += sizeof(RoomSwitch) * room->header->num_switches;
    room->boxes = (const RoomBox *)p;
    p += sizeof(RoomBox) * room->header->num_boxes;
    room->doors = (const RoomDoor *)p;
    const uint8_t *base = room->data;
    room->init_script = room->header->size_init ? base + room->header->off_init : NULL;
    room->exec_script = room->header->size_exec ? base + room->header->off_exec : NULL;
    room->floor_sounds = (const RoomFloorSound *)(base + room->header->off_flr);
    return 1;
}

const char *room_message(const Room *room, int n)
{
    if (n < 0 || n >= room->header->num_msgs)
        return NULL;
    const uint8_t *msgs = (const uint8_t *)room->data + room->header->off_msgs;
    return (const char *)msgs + (msgs[2 * n] | msgs[2 * n + 1] << 8);
}

int model_load(Model *model, const char *path)
{
    model->data = asset_load(path, &model->size);
    if (!model->data)
        return 0;
    const uint8_t *base = model->data;
    model->header = (const ModelHeader *)base;
    if (model->header->magic != MODEL_MAGIC)
        return 0;
    model->bones = (const ModelBone *)(base + model->header->off_bones);
    model->lists = (const uint32_t *)(base + model->header->off_lists);
    model->anims = (const ModelAnim *)(base + model->header->off_anims);
    model->anim_pool = (const uint16_t *)(model->anims + model->header->num_anims);
    model->frame_size = sizeof(ModelFrame) + 6 * model->header->num_bones;
    return 1;
}

int masks_load(Masks *masks, const char *path)
{
    uint8_t *packed = asset_load(path, NULL);
    if (!packed)
        return 0;
    // BIOS LZ77 header: type 0x10, unpacked size in the upper 24 bits
    uint32_t size = (packed[1] | packed[2] << 8 | packed[3] << 16);
    masks->data = asset_alloc(size);
    if (!masks->data) {
        asset_error(path, "no memory for the unpacked masks", (long)size);
        free(packed);
        return 0;
    }
    decompress(packed, masks->data, LZ77);
    free(packed);
    const uint8_t *p = masks->data;
    masks->header = (const MaskHeader *)p;
    if (masks->header->magic != MASK_MAGIC) {
        free(masks->data);
        return 0;
    }
    p += sizeof(MaskHeader);
    masks->palette = (const uint16_t *)p;
    p += 512;
    masks->pixels = p;
    p += 256 * masks->header->tex_height;
    masks->quads = (const MaskQuad *)p;
    return 1;
}
