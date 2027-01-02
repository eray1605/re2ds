// re2ds - what all the enemies' files share: an enemy and its type, the room's enemies, and what a
// kind of enemy has to offer (EnemyKind).
#include <nds.h>
#include <stdint.h>

#include "state.h"
#include "assets.h"
#include "enemy.h"

EnemyTarget leon_now;    // Leon as of the last tick

EnemyType types[MAX_TYPES];
Enemy enemies[MAX_ENEMIES];

int32_t leon_x, leon_z;  // where he is this tick (tear_arm)

const Model *room_sets[MAX_ENEMIES]; // the room's animations per slot (RBJ masks)

void enemy_set_room_set(int slot, const Model *set)
{
    if (slot >= 0 && slot < MAX_ENEMIES)
        room_sets[slot] = set;
}

// diagnostics for the debug screen
int enemy_jumps, enemy_jump_max, enemy_toggles; // moves > 200 per tick, largest, draw on/off while visible
int enemy_spawn_calls;
int enemy_last_error;   // 0 ok, 1 model file, 2 model format, 3 no type slot, 4 no anims,
                        // 5 bad slot, 6 texture file, 7 texture memory

int enemy_count(void)
{
    int n = 0;
    for (int i = 0; i < MAX_ENEMIES; i++)
        n += enemies[i].active;
    return n;
}

void new_state(Enemy *e, int state)
{
    e->state = state;
    e->sub = 0;
    e->sub2 = 0;
}

int rnd_mask(int n) // the overlays' ((r & 0xff) >> (r & 3)) & n
{
    int r = rnd(), s = rnd() & 3;
    return (r >> s) & n;
}
