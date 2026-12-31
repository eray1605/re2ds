// Host test for the puzzles that ask more than yes / no: the room's own script (script.c), the
// message box and its buttons (menu.c, msgtop.c) and a pen or a pad that answers.
// Build: cc -O1 -g -fsanitize=undefined -Itests/stubs -Isource tests/puzzle_host.c tests/puzzle_screen.c -o build/puzzle_host -lm
// Run:   build/puzzle_host [directory for pictures]
#define OWN_MESSAGES
#define main script_host_main
#include "script_host.c"
#undef main
#include "menu.h"

void screen_init(void);
void screen_frame(uint32_t keys, int x, int y);
int screen_button(int k, int *x, int *y);
void screen_shot(const char *background, const char *name);

enum { PAD_A = 1, PAD_B = 2, PAD_RIGHT = 16, PAD_LEFT = 32 };
enum { BY_PEN, BY_PAD, BY_PUSH, BY_TAP }; // the buttons, the pad, the switch pushed, the switch tapped

static Room room_;
static int panel; // the power panel's room: its messages 1-5 are about the switches (main.c)

int game_message_open(void) { return menu_message_open(); }
void game_show_message(const char *text)
{
    menu_message(text);
    for (int k = 0; panel && k < 5; k++)
        if (text == room_message(&room_, 1 + k))
            menu_message_lever(85 + k * 64 / 3, 143);
}

static void load(const char *path)
{
    FILE *f = fopen(path, "rb");
    if (!f) {
        printf("no %s\n", path);
        exit(1);
    }
    fseek(f, 0, SEEK_END);
    long n = ftell(f);
    rewind(f);
    uint8_t *d = malloc(n);
    if (fread(d, 1, n, f) != (size_t)n)
        exit(1);
    fclose(f);
    const RoomHeader *h = (const RoomHeader *)d;
    room_ = (Room){ .data = d, .header = h };
    room_.doors = (const RoomDoor *)(d + sizeof(RoomHeader) + h->num_cameras * sizeof(RoomCamera) +
                                     h->num_switches * sizeof(RoomSwitch) + h->num_boxes * sizeof(RoomBox));
    room_.init_script = h->size_init ? d + h->off_init : NULL;
    room_.exec_script = h->size_exec ? d + h->off_exec : NULL;
}

// Runs one event of a room and gives the answers; returns how many questions came.
static int play(const char *room, int function, const char *answers, int how, const char *background, const char *picture)
{
    char path[64];
    snprintf(path, sizeof(path), "nitrofiles/room/room%s0.bin", room);
    load(path);
    panel = !strcmp(room, "213");
    script_state_reset();
    script_room_enter(&room_);
    for (int i = 0; i < 60; i++) {
        script_tick();
        while (menu_message_open())
            screen_frame(PAD_A, -1, 0), screen_frame(0, -1, 0);
    }
    script_start_event(function);
    int asked = 0, x, y;
    for (int i = 0; i < 3000; i++) {
        script_tick();
        for (int guard = 0; menu_message_open() && guard < 20; guard++) {
            screen_frame(0, -1, 0);
            if (!screen_button(0, &x, &y)) { // a plain page
                screen_frame(PAD_A, -1, 0);
                continue;
            }
            int want = answers[asked] ? answers[asked] - '0' : 0;
            if (picture && asked == 2) {
                char name[128];
                snprintf(name, sizeof(name), "%s/puzzle_%s.ppm", picture, room);
                screen_shot(background, name);
            }
            int lx = 85 + asked * 64 / 3;
            if (how == BY_PAD) {
                for (int k = 0; k < want; k++)
                    screen_frame(PAD_RIGHT, -1, 0), screen_frame(0, -1, 0);
                screen_frame(PAD_A, -1, 0);
            } else if (how == BY_PUSH) {
                for (int k = 0; k < 6 && menu_message_open(); k++)
                    screen_frame(0, lx, 143 + (want ? 3 : -3) * k);
            } else if (how == BY_TAP) {
                screen_frame(0, lx + 3, want ? 151 : 135);
            } else {
                screen_frame(0, 128, 60); // beside the buttons: no answer
                screen_frame(0, -1, 0);
                screen_frame(PAD_B, -1, 0); // nothing says no here
                screen_frame(0, -1, 0);
                if (!menu_message_open() || !screen_button(want, &x, &y)) {
                    printf("%s: a stray touch or B closed the question\n", room);
                    return -1;
                }
                screen_frame(0, x, y);
            }
            screen_frame(0, -1, 0);
            asked++;
        }
    }
    free((void *)room_.data);
    return asked;
}

#ifndef COMBINE_HOST
int main(int argc, char **argv)
{
    const char *pictures = argc > 1 ? argv[1] : NULL;
    static const char *const by[] = { "pen", "pad", "push", "tap" };
    int wrong = 0;
    flag_set(0, 0x19, 1);
    screen_init();
    // the safe of 20B: 2236 opens it (flag 4:0x25); its answers count from 0
    static const struct { const char *digits; int open; } safe[] = { { "1125", 1 }, { "1124", 0 }, { "0000", 0 }, { "5211", 0 } };
    for (int how = BY_PEN; how <= BY_PAD; how++)
        for (int i = 0; i < 4; i++) {
            int n = play("20b", 2, safe[i].digits, how, "build/bg/room20b_cam13.ppm", pictures), open = flag_get(4, 0x25);
            printf("safe  %s %s: %d questions, %s\n", safe[i].digits, by[how], n, open ? "open" : "shut");
            wrong += n != 4 || open != safe[i].open;
        }
    // the power panel of 213: 80 is right (flag 4:0x3c): +36 up to 100, -14 down to 0
    for (int how = BY_PEN; how <= BY_TAP; how++)
        for (int m = 0; m < 32; m++) {
            char a[6] = "";
            int power = 0;
            for (int k = 0; k < 5; k++) {
                int down = m >> k & 1;
                a[k] = (char)('0' + down);
                power += down ? -14 : 36;
                power = power > 100 ? 100 : power < 0 ? 0 : power;
            }
            int n = play("213", 4, a, how, "build/bg/room213_cam06.ppm", m ? NULL : pictures), on = flag_get(4, 0x3C);
            if (on)
                printf("power %s %s: on\n", a, by[how]);
            if (n != 5 || on != (power == 80)) {
                printf("power %s %s: %d questions, %d, %s\n", a, by[how], n, power, on ? "on" : "off");
                wrong++;
            }
        }
    printf("%d wrong\n", wrong);
    return wrong != 0;
}
#endif
