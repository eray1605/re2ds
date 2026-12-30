// re2ds - save games: re2ds.sav on the SD card (libfat).
//
// The PS1 saves at a typewriter, using up an ink ribbon, into one of the
// memory card's slots; loading puts Leon back in that room. Here one file
// holds SAVE_SLOTS slots.
#pragma once

#include <stdint.h>

#include "script.h"

#define SAVE_SLOTS 12
#define BOX_SLOTS 64            // the item box
#define BGM_TABLE_BYTES 320     // 141 rooms x main, sub

typedef struct {
    uint8_t used;
    uint8_t stage, room, cam;
    uint16_t saves;             // how often this game was saved
    int16_t hp;
    int32_t x, y, z;
    int16_t dir;                // DS units
    int8_t equipped;
    uint8_t saved_once;
    InvSlot inventory[INV_PLAIN];
    InvSlot box[BOX_SLOTS];
    uint8_t locks[128];
    uint8_t script[SCRIPT_STATE_SIZE];
    // version 2: the room music table (sce_bgmtbl_set changes it)
    uint8_t bgm_saved;
    uint8_t bgm[BGM_TABLE_BYTES];
    // version 3: the documents found (bit n = item 0x68 + n)
    uint32_t files;
    // version 4: the map's visited rooms (bit n = piece n of page p)
    uint32_t map_seen[20];
    // version 5: for the ending's rank: play time (1/60 s), first aid sprays used
    uint32_t play_frames;
    uint16_t sprays;
    // version 6: poisoned
    uint8_t poison;
    // version 7: the partner's kept health (0x800cc780)
    int16_t partner_hp;
    uint8_t partner_poison;     // ... and her poison (0x800cc77f bit 0)
    // version 8: who is played, and Leon's things while it is Ada
    uint8_t player_type;
    PlayerStash stash;          // its last member (the side pack's slots) is version 9's
    // version 9: the side pack's two slots
    InvSlot more[INV_SLOTS - INV_PLAIN];
    // version 10: how often scenario B was finished (0x800cc77e)
    uint8_t rounds;
} SaveSlot;

int save_init(void);                     // mounts the SD card; 0 if there is none
int save_available(void);                // the card is there
int save_read(SaveSlot slots[SAVE_SLOTS]);         // 0 if there is no file yet
int save_write(const SaveSlot slots[SAVE_SLOTS]);  // 0 on failure

// The options menu's settings: re2ds.cfg beside the save games, written as safely. (The PS1 keeps
// them in every save game, 0x800cc2a9-ae, and loading one brings its own back.)
enum { AIM_MANUAL, AIM_AUTO };   // the PS1's control TYPE A (and B) / TYPE C
typedef struct {
    uint8_t bgm, se;            // 0-100 (0x800e050c, 0x800de0f0)
    uint8_t mono;               // 0x800c6221
    uint8_t aim;                // AIM_*
} Settings;
extern Settings settings;
int settings_read(void);        // 0 if there is no file: settings stays as it is
int settings_write(void);       // 0 on failure
