// re2ds - loading converted data from NitroFS (see formats.h)
#pragma once

#include <stdio.h>

#include "formats.h"

// Loads a whole file into a new 32-byte aligned buffer; returns NULL on error.
void *asset_load(const char *path, uint32_t *size_out);
// Claire is played: her disc's files (nitro:/claire/, tools/build_claire.sh) come before Leon's. An
// empty one there says that she has none where he has one.
extern int asset_claire;
FILE *asset_open(const char *path); // for reading; NULL: no such file
void *asset_alloc(uint32_t size); // ... only the buffer; asset_free
// Called when the heap has no room for a file: gives back what can be loaded again, 1 if there was
// any (then it is tried once more). Set by main.c.
extern int (*asset_low)(void);
#ifdef DEBUG_HEAP
uint32_t heap_free(uint32_t *largest); // bytes left, and the largest block that can still be had
extern uint32_t heap_low;              // the least there was since the start
extern char asset_failed[48];          // the last file that could not be loaded
#endif

typedef struct {
    void *data;
    const RoomHeader *header;
    const RoomCamera *cameras;
    const RoomSwitch *switches;
    const RoomBox *boxes;
    const RoomDoor *doors;
    const uint8_t *init_script, *exec_script;   // NULL if empty
    const RoomFloorSound *floor_sounds;
} Room;

// Text of message n of the room, or NULL.
const char *room_message(const Room *room, int n);

typedef struct {
    void *data;
    uint32_t size;               // bytes of the file
    const ModelHeader *header;
    const ModelBone *bones;
    const uint32_t *lists;       // file offsets per (bone, page), 0 = none
    const uint16_t *anim_pool;   // frame indices
    const ModelAnim *anims;
    uint32_t frame_size;         // bytes per ModelFrame incl. rotations
} Model;

typedef struct {
    void *data;
    const MaskHeader *header;
    const uint16_t *palette;
    const uint8_t *pixels;
    const MaskQuad *quads;
} Masks;

int room_load(Room *room, const char *path);   // frees room->data on error
int model_load(Model *model, const char *path);
int masks_load(Masks *masks, const char *path);   // 0 if the file is missing
void asset_free(void *data);

static inline const ModelFrame *model_frame(const Model *m, int index)
{
    return (const ModelFrame *)((const uint8_t *)m->data + m->header->off_frames + index * m->frame_size);
}

static inline const int16_t *model_frame_rot(const Model *m, int index)
{
    return (const int16_t *)((const uint8_t *)model_frame(m, index) + sizeof(ModelFrame));
}
