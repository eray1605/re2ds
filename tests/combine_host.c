// Host test of combining Claire's ammunition (menu.c combine).
//   cc -O1 -g -fsanitize=undefined -Itests/stubs -Isource -w tests/combine_host.c tests/puzzle_screen.c -o build/combine_host -lm
#define COMBINE_HOST
#include "puzzle_host.c"
int menu_test_combine(int a, int b);

static int wrong;
static void check(const char *what, InvSlot a, InvSlot b, int in_hand, InvSlot want_a, InvSlot want_b, int want_hand)
{
    for (int order = 0; order < 2; order++) { // chosen first or second
        for (int i = 0; i < 10; i++)
            inventory[i] = (InvSlot){ 0 };
        inventory[0] = (InvSlot){ 3, 13 };
        inventory[1] = a;
        inventory[2] = b;
        inventory_equipped = in_hand;
        int did = order ? menu_test_combine(2, 1) : menu_test_combine(1, 2);
        int ok = did && inventory[1].item == want_a.item && inventory[1].count == want_a.count &&
                 inventory[2].item == want_b.item && inventory[2].count == want_b.count && inventory_equipped == want_hand;
        wrong += !ok;
        printf("%s, %s: %d/%d %d/%d in hand %d%s\n", what, order ? "back" : "on", inventory[1].item, inventory[1].count,
               inventory[2].item, inventory[2].count, inventory_equipped, ok ? "" : "  WRONG");
    }
}

int main(void)
{
#define S(i, c) (InvSlot){ i, c }
    check("load grenades", S(0x09, 2), S(0x18, 6), 1, S(0x09, 8), S(0, 0), 1);
    check("flame for grenades", S(0x09, 2), S(0x19, 6), 1, S(0x0A, 6), S(0x18, 2), 1);
    check("acid into the empty one", S(0x0A, 0), S(0x1A, 6), 1, S(0x0B, 6), S(0, 0), 1);
    check("few with chemical", S(0x18, 5), S(0x24, 1), 0, S(0x19, 5), S(0, 0), 0);
    check("many with chemical", S(0x18, 20), S(0x25, 1), 0, S(0x18, 14), S(0x1A, 6), 0);
    check("bolts", S(0x0C, 3), S(0x1D, 60), 1, S(0x0C, 18), S(0x1D, 45), 1);
    printf("%d wrong\n", wrong);
    return wrong != 0;
}
