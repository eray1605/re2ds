// Host test: the change of the player at a door (source/script.c, script_player_change), as the
// rooms of Leon's A ask for it, and a save game in between.
//   cc -O1 -g -fsanitize=undefined -Wall -Isource tests/player_host.c -o build/player_host && build/player_host
#define main script_host_main
#include "script_host.c"
#undef main
#include "../source/save.h"

static int bad;
static void check(int ok, const char *what)
{
    if (!ok) {
        printf("wrong: %s\n", what);
        bad++;
    }
}

static void set(const InvSlot *s, int n, int in_hand)
{
    inventory_reset();
    memcpy(inventory, s, (size_t)n * sizeof(*s));
    inventory_equipped = in_hand;
}

static int is(const InvSlot *want, int n, int in_hand)
{
    InvSlot all[INV_SLOTS] = { { 0 } };
    memcpy(all, want, (size_t)n * sizeof(*want));
    int ok = !memcmp(all, inventory, sizeof(all)) && inventory_equipped == in_hand;
    for (int i = 0; !ok && i < INV_SLOTS; i++)
        printf("%02x:%d%s ", inventory[i].item, inventory[i].count, i == inventory_equipped ? "*" : "");
    return ok;
}
#define SET(hand, ...) do { const InvSlot s_[] = { __VA_ARGS__ }; set(s_, sizeof(s_) / sizeof(*s_), hand); } while (0)
#define IS(what, hand, ...) do { const InvSlot s_[] = { __VA_ARGS__ }; check(is(s_, sizeof(s_) / sizeof(*s_), hand), what); } while (0)

// Large weapons, full stacks, gaps, the item box (0x80064fb8, 0x80064bf0, 0x8006d380, 0x8006b884)
static void slot_rules(void)
{
    InvSlot box, rest[INV_SLOTS];
    script_state_reset(); // eight slots
    SET(1, { 1, 0 }, { 2, 9 }, { 0x14, 240 });
    check(inventory_add(0x0F, 100), "a large weapon");
    IS("... in front, the rest moves up", 3, { 0x0F, 100 }, { 0x0F, 100 }, { 1, 0 }, { 2, 9 }, { 0x14, 240 });
    check(inventory_half(0) == 1 && inventory_half(1) == 2 && !inventory_half(2) && inventory_left(1) == 0, "its halves");
    check(inventory_add(0x14, 10) && inventory[4].count == 250, "a stack up to 250");
    check(inventory_add(0x14, 1) && inventory[5].item == 0x14 && inventory[5].count == 1, "... then a new one");
    check(inventory_add(0x10, 100) && inventory_free() == 0 && inventory[0].item == 0x10 && inventory[2].item == 0x0F &&
              inventory_half(2) == 1 && inventory_half(3) == 2 && inventory_equipped == 5, "a second large weapon");
    inventory_clear(3);
    check(inventory_free() == 2 && inventory[2].item == 1 && inventory_equipped == 3, "one of them away by its right half");
    inventory_add(0x30, 1);
    check(!inventory_add(0x0F, 5) && inventory_free() == 1, "one slot is not enough");
    SET(2, { 1, 0 }, { 0x30, 1 }, { 2, 9 }, { 0x31, 1 });
    inventory_remove(0x30);
    IS("a gap closes", 1, { 1, 0 }, { 2, 9 }, { 0x31, 1 });
    inventory_add(0x1F, 1);
    inventory_add(0x1F, 1);
    IS("small keys stack", 1, { 1, 0 }, { 2, 9 }, { 0x31, 1 }, { 0x1F, 2 });
    inventory_use_one(0x1F);
    check(inventory[3].count == 1, "one key used");
    inventory_use_one(0x1F);
    IS("the last key used", 1, { 1, 0 }, { 2, 9 }, { 0x31, 1 });

    SET(1, { 1, 0 }, { 2, 9 }, { 0x14, 200 });
    box = (InvSlot){ 0x14, 80 };
    check(inventory_exchange(2, &box) && box.item == 0x14 && box.count == 30 && inventory[2].count == 250, "box: filled up");
    check(inventory_exchange(2, &box) && box.count == 250 && inventory[2].count == 30, "box: a full stack changes places");
    box = (InvSlot){ 0x14, 5 };
    check(inventory_exchange(6, &box) && !box.item && inventory[2].count == 35, "box: into the stack from an empty slot");
    check(inventory_exchange(1, &box) && box.item == 2 && box.count == 9, "box: put away");
    IS("... and the gap closes", -1, { 1, 0 }, { 0x14, 35 });
    check(inventory_exchange(5, &box) && !box.item, "box: taken out");
    IS("... to the end", -1, { 1, 0 }, { 0x14, 35 }, { 2, 9 });
    box = (InvSlot){ 0x11, 4 };
    inventory_equipped = 2;
    check(inventory_exchange(0, &box) && box.item == 1, "box: a large weapon for a small thing");
    IS("... in front", 3, { 0x11, 4 }, { 0x11, 4 }, { 0x14, 35 }, { 2, 9 });
    box = (InvSlot){ 0x10, 60 };
    check(inventory_exchange(1, &box) && box.item == 0x11 && box.count == 4, "box: large for large");
    IS("... in its place", 3, { 0x10, 60 }, { 0x10, 60 }, { 0x14, 35 }, { 2, 9 });
    box = (InvSlot){ 0x30, 1 };
    check(inventory_exchange(1, &box) && box.item == 0x10 && box.count == 60, "box: large for small");
    IS("... both slots free", 1, { 0x14, 35 }, { 2, 9 }, { 0x30, 1 });
    SET(1, { 1, 0 }, { 2, 9 }, { 0x31, 1 }, { 0x32, 1 }, { 0x33, 1 }, { 0x34, 1 }, { 0x35, 1 }, { 0x36, 1 });
    box = (InvSlot){ 0x0F, 60 };
    check(!inventory_exchange(3, &box) && box.item == 0x0F && inventory[3].item == 0x32, "box: no room");
    inventory_clear(7);
    check(!inventory_exchange(7, &box) && inventory_exchange(2, &box) && box.item == 0x31 && !inventory_free(), "box: one slot free");

    // an older save: one slot each, gaps
    SET(3, { 1, 0 }, { 0, 0 }, { 0x14, 20 }, { 0x0F, 80 }, { 0, 0 }, { 0x26, 1 });
    check(inventory_tidy(rest) == 0, "an older inventory");
    IS("... put in order", 0, { 0x0F, 80 }, { 0x0F, 80 }, { 1, 0 }, { 0x14, 20 }, { 0x26, 1 });
    check(inventory_tidy(rest) == 0, "once more");
    IS("... changes nothing", 0, { 0x0F, 80 }, { 0x0F, 80 }, { 1, 0 }, { 0x14, 20 }, { 0x26, 1 });
    SET(7, { 1, 0 }, { 2, 9 }, { 0x31, 1 }, { 0x32, 1 }, { 0x33, 1 }, { 0x34, 1 }, { 0x35, 1 }, { 0x0F, 60 });
    check(inventory_tidy(rest) == 1 && rest[0].item == 0x0F && rest[0].count == 60 && inventory_equipped == -1, "... a full one");
}

int main(void)
{
    int16_t hp = 73;
    uint8_t poison = 1;
    int type = 0;
    script_state_reset();
    inventory_reset();
    inventory_add(0x02, 11);
    inventory_add(0x07, 5);
    inventory_add(0x15, 14);
    inventory_equipped = 1;
    InvSlot leons[INV_SLOTS];
    memcpy(leons, inventory, sizeof(leons));

    type = script_player_change(type, &hp, &poison); // any door
    check(type == 0 && hp == 73 && poison && !memcmp(leons, inventory, sizeof(leons)), "a door of Leon's");
    for (int round = 0; round < 2; round++) { // 303 -> 305 ... 307, 403 -> 404 ... 410
        script_set_var(VAR_PLAYER_TYPE, PLAYER_ADA);
        type = script_player_change(type, &hp, &poison);
        check(type == PLAYER_ADA && hp == 200 && !poison, "Ada's health");
        check(inventory[0].item == 0x03 && inventory[0].count == 13 && inventory[1].item == 0x14 &&
                  inventory[1].count == 45 && inventory[2].item == 0x23 && !inventory[3].item && inventory_equipped == 0,
              "Ada's things");
        hp = 40;
        inventory[0].count = 2;
        inventory_remove(0x23);
        type = script_player_change(type, &hp, &poison); // from room to room of hers
        check(type == PLAYER_ADA && hp == 40 && inventory[0].count == 2 && !inventory_has(0x23), "a door of Ada's");

        // saved and loaded there: everything goes through the slot
        static SaveSlot s;
        script_state_get(s.script);
        s.stash = player_stash;
        s.player_type = (uint8_t)type;
        memcpy(s.inventory, inventory, sizeof(s.inventory));
        memcpy(s.more, inventory + INV_PLAIN, sizeof(s.more));
        script_state_reset();
        inventory_reset();
        memset(&player_stash, 0, sizeof(player_stash));
        script_state_set(s.script);
        player_stash = s.stash;
        memcpy(inventory, s.inventory, sizeof(s.inventory));
        memcpy(inventory + INV_PLAIN, s.more, sizeof(s.more));
        inventory_equipped = 0;
        type = script_player_change(s.player_type, &hp, &poison);
        check(type == PLAYER_ADA && hp == 40 && inventory[0].count == 2, "loaded as Ada");

        int next = round ? 4 : 0; // 410: with the bandage
        script_set_var(VAR_PLAYER_TYPE, next);
        type = script_player_change(type, &hp, &poison);
        check(type == next && hp == 73 && poison == 1 && !memcmp(leons, inventory, sizeof(leons)) && inventory_equipped == 1,
              "Leon again");
        check(!flag_get(ITEMS_PUT_ASIDE), "the stash is empty again");
    }
    // the clothes of room 208
    static const struct { int var, flag, want; } clothes[] = {
        { 0, 5, 8 }, { 2, 5, 8 }, { 0, 0x0F, 10 }, { 1, 6, 9 }, { 1, 5, 1 }, { 0, 6, 0 }, { PLAYER_ADA, 5, PLAYER_ADA },
    };
    for (unsigned i = 0; i < sizeof(clothes) / sizeof(clothes[0]); i++) {
        script_state_reset();
        flag_set(0x1D, clothes[i].flag, 1);
        script_set_var(VAR_PLAYER_TYPE, clothes[i].var);
        type = script_player_change(6, &hp, &poison);
        check(type == clothes[i].want && script_get_var(VAR_PLAYER_TYPE) == clothes[i].want, "the clothes of room 208");
    }
    // a save game from before version 8 made in Ada's part, played as Leon: she takes over at the load
    script_state_reset();
    memset(&player_stash, 0, sizeof(player_stash));
    memcpy(inventory, leons, sizeof(leons));
    inventory_equipped = -1;
    hp = 150;
    poison = 0;
    script_set_var(VAR_PLAYER_TYPE, PLAYER_ADA);
    type = script_player_change(0, &hp, &poison);
    script_set_var(VAR_PLAYER_TYPE, 0);
    check(type == PLAYER_ADA && inventory_has(0x03), "an older save game");
    type = script_player_change(type, &hp, &poison);
    check(hp == 150 && inventory_equipped == -1 && !memcmp(leons, inventory, sizeof(leons)), "... and back");
    // the side pack of room 214: ten slots, all of them put aside for Ada and brought back
    script_state_reset();
    inventory_reset();
    memset(&player_stash, 0, sizeof(player_stash));
    for (int i = 0; i < INV_PLAIN; i++)
        check(inventory_add(0x30 + i, 1), "eight slots");
    check(inventory_slots() == 8 && !inventory_add(0x40, 1) && !inventory_has(0x40), "the ninth without the pack");
    flag_set(SIDE_PACK, 1);
    check(inventory_slots() == 10 && inventory_add(0x40, 1) && inventory_add(0x14, 7) && !inventory_add(0x41, 1) &&
              inventory_add(0x14, 5) && inventory[9].count == 12,
          "ten slots");
    inventory_equipped = 8;
    memcpy(leons, inventory, sizeof(leons));
    script_set_var(VAR_PLAYER_TYPE, PLAYER_ADA);
    type = script_player_change(2, &hp, &poison);
    check(!inventory_has(0x40) && !inventory[8].item && !inventory[9].item, "Ada without the pack's things");
    script_set_var(VAR_PLAYER_TYPE, 2);
    type = script_player_change(type, &hp, &poison);
    check(type == 2 && !memcmp(leons, inventory, sizeof(leons)) && inventory_equipped == 8, "the pack's things again");
    inventory_remove(0x40);
    check(inventory[8].item == 0x14 && !inventory[9].item && inventory_equipped == -1, "the ninth given away");
    slot_rules();
    printf("%d wrong\n", bad);
    return bad != 0;
}
