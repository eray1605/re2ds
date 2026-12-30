# RE2 (PS1, SLES-00972) – zombie AI

Source: `SLES_009.72` + the zombie code from `PL0/PLD/CDEMD0.EMS` (disc 1, Europe),
analysed with REA + Ghidra 12.1.4. Addresses are PS1 RAM addresses, zombie code in slot 0
(`0x80100000`). Legend as in [player-control.md](player-control.md):
**observed** = in the code as written, **assumed** = interpretation.

---

## 1. Where the enemy code lives

The enemy AI is **not** in the executable; it is loaded from the disc per room
(observed, `FUN_8001b284`):

- Two code slots of `0xD000` bytes: **slot 0 = `0x80100000`**, slot 1 = `0x8010D000`.
  Slot 0 overwrites the 2 KB placeholder at the end of the EXE.
- All zombie types `0x10`–`0x1F` share **one** code block.
- The block is in `PL0/PLD/CDEMD0.EMS` twice, linked once per slot:
  - file offset `0x0000`, 52,592 bytes → linked for slot 1 (`0x8010D000`)
  - file offset `0xD000`, 52,592 bytes → linked for slot 0 (`0x80100000`)
- The load table in the executable is at `0x8009328c` (sector offset, size).

The gameplay loop (`0x80025058`) calls `type_table_0x800c7a58[obj->type](obj)` per frame for
every active object and computes the **distance to the player** before
(`obj+0x1f0 = sqrt(dx² + dz²)`, player position `0x800c782c`/`0x800c7834`).

**DS port:** no code loading needed; the zombie AI is plain C in the DS engine
(`source/enemy.c`).

---

## 2. Structure

Main table at the end of the zombie code (`0x8010c654`, indexed with routine 0 = `obj+4`):

| Routine 0 | Address      | Meaning                                    |
|-----------|--------------|--------------------------------------------|
| 0         | `0x80100674` | initialisation (once)                      |
| 1         | `0x801010b4` | **AI per frame**                           |
| 2         | `0x80104e80` | taking a hit (assumed)                     |
| 3         | `0x80108190` | death (assumed)                            |
| 4         | `0x80061488` | shared routine in the executable (also the player's): moved by the room script (`plc_*`, see [engine-notes.md](engine-notes.md)) |
| 8         | `0x80109c3c` | the room script's zombie modes (modes table `0x8010cd3c`) |

The AI routine first dispatches on the kind (`obj+0x10e & 0x3f`, table `0x8010c678`):
even values → `0x801010f4` (standing zombie), odd → `0x80101178` (crawler).
Then, as for the player, every state (`obj+5`) has a **decision** and a **movement**
routine:

| State | Decision     | Movement     | Meaning (assumed unless marked)              |
|-------|--------------|--------------|----------------------------------------------|
| 0     | `0x801011fc` | `0x8010135c` | **lurking / standing** (observed)            |
| 1     | `0x8010167c` | `0x801019d0` | **shuffling towards the player** (observed)  |
| 2     | `0x80101f0c` | `0x80102218` | lunge with raised arms                       |
| 3     | `0x8010259c` | `0x801025a4` | **grab and bite** (observed)                 |
| 4     | `0x801030a4` | `0x801030ac` | empty (both routines only return)            |
| 5     | `0x801030b4` | `0x801030bc` | lying on the ground (set after a fall)       |
| 6     | `0x80103880` | `0x80103888` | after the bite that kills Leon (grab, `0x801028c8`): animation `0x18`, sound 10/11, `+0x1d3 \| 0x80`, then state 8 with the hold flag `0x4000` |
| 7     | `0x801036ac` | `0x801036b4` | spawned lying, gets up                       |
| 8     | `0x80103aa8` | `0x80103ab0` | eats (observed): sub 1 while hold flag `0x4000`, then sub 3 plays animation `0x15` once and goes to state 1 (chases Leon); sub 6/7 eats the dead player, turning to him |
| 9     | `0x80103d7c` | `0x80103d84` | knocked over by another zombie               |
| 10    | `0x801040b0` | `0x801040b8` | **rattles at a gate** the room script names (observed, see below) |
| 11    | (none)       | `0x801042d8` | **dives at Leon's legs** (observed, see below) |
| 12    | `0x80104548` | `0x80104680` | **turns round to a noise behind it** (observed, see below) |
| 13    | `0x80104860` | `0x80104868` | **as new** at another place; set by room scripts (observed, see below) |
| 14    | (none)       | `0x80104cb4` | **vomits at a target out of reach** (observed, see section 4) |
| 15    | (none)       | `0x80104d94` | set by the init (`0x80100b40`): init kind 10. It holds animation 0 until bit 0 of `+0x1d4` is set, then plays it with its root motion to the end and goes to state 5 sub 6 (`0x00060501`), clearing `+0x1d3 & 0x80`, the hold flag `0x4000` and `obj[0]` bit 8. Scripts set it too (room 112). DS: `hang_tick` (`ST_HANG`) |

Routine 8 (room script modes, observed): mode 0 stand, 1 walk to the destination (turn rate
0x24, own gait), 2 lunge (animation 0x0A, holds at key 0x11 for 0x18 ticks), 3 eat (0x15).

---

## 3. Initialisation (`0x80100674`, observed)

**Hit points:** a random value from a table of 16 entries. The index is
`(rand() >> (rand() & 3)) & 15`, so the values are not evenly distributed:

| Table                             | Values                                                          |
|-----------------------------------|-----------------------------------------------------------------|
| normal (`0x8010c494`)             | 80, 94, 128, 75, 60, 95, 58, 75, 50, 83, 79, 66, 80, 65, 82, 65 |
| EASY (`0x800c77b4 & 0x20`, flag 0:`0x1a`, `0x8010c4b4`) | 54, 28, 54, 54, 70, 40, 54, 100, 40, 54, 70, 54, 54, 70, 54, 40 |

- On NORMAL, if `0x800c77ef < 4` there are **+15 HP**. `0x800c77ef` counts the objects the
  room has activated (`FUN_8001a8b0` adds 1): a zombie among few gets 15 more. EASY skips it.
- Zombie type `0x11`: fixed **250 HP**.
- **Clothes** (observed): the textures of types `0x12` and `0x1f` hold four 128-pixel pages
  (0 heads and hands, 1-3 whole bodies). `FUN_800169f4` retargets every face of a mesh to a
  page and its palette (CLUT row `0x1e0` + page). Type `0x1f`: all bones but 8, 11, 14 take
  page `obj+0x1cf & 0x3f` (byte 8 of `sce_em_set`), or a random 1-3 when that is 0
  (`(rand + (rand << (rand & 3))) % 3 + 1`): 1 a light shirt, 2 a jacket, 3 a police
  uniform. Type `0x12`: half get the second head (bone 8 → page 2), half the third body
  (page 3, hands 11 / 14 on page 2). DS: `enemy_set_skin`, `Enemy.bone_page`.
- **Crawler** (`obj+0x10e & 1`): HP halved, smaller collision box (200 instead of 500), and
  status bit `0x2000` (a lower priority target for the auto-aim). The kind table
  `0x8010c678` (by `obj+0x10e & 0x3f`) sends **every odd variant** to the crawler routine
  `0x80101178` (observed); disc 1 sets them in rooms 11A (3), 204 (7), 20B (1) and 603 (5).
  That routine runs by `obj+5` (tables `0x8010c730` / `0x8010c73c`, observed):
  - 0 crawls (`0x80102e14` / `0x80102f58`): set 1 animation 5 (blend 15, random key 0-15),
    turning `0x18` a frame to its goal while the root motion is over 20, 7-14 frames apart
    once more; it grabs Leon's leg within `0x514` when he is in one of its arm cones
    (facing ± `0x100`, half `0x100`) on its floor and nobody holds him;
  - 1 grabs (`0x801025a4` with the crawler's animations: `0x0e` grab, `0x0f` bite at key 1
    for 5 (×1.5), `0x10` let go). Shaken off, at key 22 Leon stamps its head off (part 8,
    blood, sound 2; Ada: at key 27, sound 8, the head stays) and at the end of `0x10` it is dead (sub 6: routine 7, HP −1). Leon's
    side is `FUN_8010ae98` (table `0x8010cd50`, variants 2 / 3): set 2 animations 6 / 10
    grab, + 1 struggle, + 2 break free, then 9, the stamp (from behind turned round);
  - 2 lies (`0x801039a4` / `0x80103a84`: animation `0x17`) until Leon comes near in front.
  Hit (`0x801077c8`): animation 6 from a random key 0-7, groan `0xc`, then on. Death
  (`0x80108954`): animation 7, blood, groan `0xb` / `0xd`.
  **DS:** `is_crawler`, `crawler_tick` (`ST_CRAWL`, `ST_CR_HIT`, `ST_CR_LIE`), the grab with
  `grab.crawler`; variant 3 crawls, 1 lies in wait, 5 / 7 lie as dead (HP −1, no target).
  Shots pass over a crawler unless Leon aims down (as over a lying zombie).
- A third of the zombies (`(rand >> (rand & 3)) % 3 == 0`), and type `0x11` always, get
  flag `0x8000` in `obj+0x21a` and a stagger counter of 32–47 instead of 16–31: **fast
  zombies** (observed). In chase (`0x801019d0`) and lunge (`0x80102218`) they skip a keyframe
  whenever the key % 3 == 2 (`FUN_80029e00`, also with status bit `0x80` of `obj+0x10e`);
  the chase adds a turn of 8 there. Root motion is the difference to the last frame read
  (`FUN_8001581c`, `obj+0x20c`), so the skipped key's distance is kept: they walk a third
  faster.
- Gait (`obj+0x218`): animation **0 or 2** of set 0 (table `0x80100004` =
  `0,2,0,2,0,2,2,0`, index `(rand >> (rand & 3)) & 7`). The faster variants 1/3 and the
  gaits 4–7 are not used here.

**Eating** (routine 8 mode 3, `0x80109f9c`, observed): animation `0x15`, then one of
`0x12`-`0x14` (table `0x801000a8`) after another, every second one with blood at the mouth
(effect `0x17b8` at part 8, 200 out) on the keyframes with EDD flag `0x10000` - in every zombie
model `0x12`: 20, 45; `0x13`: 21, 45, 70; `0x14`: 12, 22 (the DS model keeps only the flag bits
0-3, so `enemy.c` lists them). Mode 2 (`0x80109d98`) lunges and at key `0x11` holds the target,
which plays the zombie's set 2 (routine `0x2004`): Kendo in room 101. **DS:** the victim gets
the blood of Leon's death in that animation (spurts from key 41, the floor from 100).

**Spawn variants** (`obj+0x10e & 0x3f`, from the room script):

| Value | Start                                                   |
|-------|---------------------------------------------------------|
| 1     | state 2 at once                                         |
| 2, 4  | lying (state 7, animation `0x16`/`0x17`)                |
| 3     | state 0                                                 |
| 5, 7  | lies as if dead (HP = −1), gets up later                |
| 6     | state 1 at once (starts walking)                        |
| 8     | state 8                                                 |
| 10    | state 15, a special collision mode                      |
| odd   | crawler                                                 |

---


**The body** (routine 7, `0x8010a380`, states by table `0x8010019c`): a zombie that fell dead
lies in pose `0x17` (`0x16` when it fell backward, `obj+0x21a & 4`), HP −1, its blood pool
growing; one in three (rand % 3 == 0) twitches - the pose's ten keys played again 40 times
after 1–16 frames (`0x8010a54c`), then 30 times after 60–123 frames (`0x8010a5fc`), then it
lies still (state 7, its parts frozen with `0x8000`); the others lie still at once (state 8:
the pool only). **DS:** `body_start` / `body_tick` in `enemy.c`.

## 4. Perception (observed)

`FUN_80014fb4(obj, x, z, half_angle)` returns **0** if the target is inside the cone
`±half_angle` around the facing. Angles in 4096 = 360°:

| Value         | Cone   |
|---------------|--------|
| `0x200`       | ±45°   |
| `0x320` (800) | ±70°   |
| `0x400`       | ±90°   |
| `0x52c`       | ±116°  |

The player's noises are bits in `0x800c77f2` (set by the player control):
`0x01` shot, `0x02` walking, `0x04` running (assumed), `0x08`/`0x10` aiming.

Distances in game units. For comparison: 500 is about the collision width of a zombie.

### State 0 – lurking (`0x801011fc`)

```c
d = obj->dist;                                          // obj+0x1f0
front90 = in_cone(player, 0x400);
front70 = in_cone(player, 800);
if (d < 5000 && front90 && obj->awake)                  → state 1 (chase)
if (d < 3000 && !front70 && noise & 0x15 && 50 %)       → state 12 (turn round)
if (d < 2000 && !front90 && noise & 0x17 && 50 %)       → state 12
```

`obj->awake` = flag `0x800` in `obj+0x154` (line of sight, see below).

### State 1 – chasing (`0x8010167c`)

```c
if (d < 1200 && nobody_grabbing && same_level
    && ((left_arm  && grabbable(facing + 22.5°))
     || (right_arm && grabbable(facing - 22.5°))))      → state 3 (grab), set the grab flag
if (d < 3500 && !front90 && noise & 0x15 && 25 %)       → state 12
if (d < 2500 && !front90 && noise & 0x17 && 50 %)       → state 12
if (player_hp == -32768 && front45 && d < 1000)         → state 8 (eat)
```

`left_arm`/`right_arm` = flags `0x20`/`0x40` in `+0x21a` not set (which side is left is
assumed). `grabbable` = `FUN_800150f8`. So without `0x20` it reaches from its facing to
facing + `0x200`, without `0x40` from facing - `0x200` to its facing. The same two cones count
in the lunge, the turn (`0x801045dc`), the flinch (`0x80105928`) and for a moving crawler
(`0x80102e14`), but not in the dive or for a crawler lying in wait (`0x801039a4`). **DS:**
`arms_reach`. How an arm is lost: [damage.md](damage.md), section 4.

The lunge (`0x80101f0c`) turns round too: within 3000, Leon outside ±90°, `noise & 0x17`, 50 %.

### State 2 – the lunge against a wall (`0x801022f4`, observed)

It turns 16 a frame to its goal. While its steps are blocked (`obj+0x110` bit 0) a timer of
45–76 frames runs down; each time it ends, the zombie turns 16 a frame **away** for 5–12
frames. DS: `veer` / `veer_wait` in `lunge`.

### State 9 – knocked by another zombie (`0x80103d84`, observed)

`obj+0x16b` = 1 if it faces the same way as the one that ran into it (within 90°): it goes back
(animation 4, or 13 from key 20), else forward (animation 3). Shoved 400 a frame, 30 less each
time; when that is over (14 frames) 7 in 8 fall (animation 1 / 2 from key 10 / 15, stagger
16–31), the others play the animation out and chase. **DS:** `knocked_tick` (`ST_KNOCKED`).

### State 10 – rattling the gate (`0x801040b8`, observed)

Chase and lunge decide it (`0x80101794`, `0x80102024`) when member `0x17` (`obj+0x1d4`) has
`0x8000` or `0x4000` and the last step was blocked. Only the scripts of rooms 102 and 11D set
these bits, when the zombie stands in the area at the gate (member 9, see below).

- Sub 1: its gait on the spot, turning 32 a frame to the direction in member `0x17 & 0xfff`.
- Sub 2/3: the room's animations for this slot (RBJ, `obj+0x190`): 0 / 1 for `0x8000`, 2 / 3 or
  4 / 5 for `0x4000`, from a random key 0–7, for 60–187 frames; then the chase.
- Member `0x18` (`obj+0x1d6`) tells the script: `0x4000` every frame, `0x8000` on the keyframes
  with EDD flag `0x10`. The script then plays room sound `0x20` and turns object 0, the gate,
  by a few units, and sets the member to 0.

DS: `zombie_rattles` / `rattle_tick` (`ST_RATTLE`); the flagged keys are a table, as the
converted animations keep only bits 0–3.

### State 13 – as new (`0x80104868`, observed)

Set by the scripts of rooms 100, 102, 104, 105, 114 and 11D together with a new position:
fresh HP from the normal table (no +15), zones 13, stagger 16–31, not fast, all limbs back;
then the chase (variant 6), else state 0. Rooms 100 and 104 do it for the zombies that stand in
an area Leon has left behind (member 9). All parts are drawn again (flags 1) in their own colours, `obj+0`
is `0x0c000001`; the shadow is not touched (room 100 sets it to `bf bf bf` just before), type `0x1f`
without a fixed skin draws new clothes (`0x801049e8`). DS: `zombie_renew`; the number is mapped in
`enemy_member_set`, because 13–15 mean other states in the DS code.

**Routine 0** (the init `0x80100674`, set by the script of 202 for Marvin) leaves more alone: the parts' flags
and colours (`parts_set`; only the two spare parts 15 and 16 go), members `0x14`–`0x1a`, the zone, the kill
flag. The shadow is new (400 x 600), HP, stagger, zones and the animation too. DS: `zombie_start`.
A zombie that **becomes a crawler** (`0x80107734`, `0x801088b8`) only gets another variant, box and state.

### State 12 – turning round (`0x80104548` / `0x80104680`, observed)

- Sub 0: set 1 animation `0x19` (blend 7), turned 32 to Leon (`FUN_80014ef8`), the turn
  per frame taken once: `FUN_80014fb4(Leon, 190)` - 0 within ±190, else ±190; a groan (10)
  when its voice pause is over.
- Sub 1: on the spot, the facing + that turn each frame, until Leon is within ±320 or the
  animation ends.
- Sub 2 / 3: animation `0x1b`, turning 32 a frame to him with its root motion; at its end or
  key 25 back to the chase (state 1). Its decision grabs him in the first 11 keys: within
  1300, nobody holding him, same floor, an arm left whose cone (facing ±256, half 256) he is
  in → state 3.

### State 11 – the dive (`0x801042d8`, observed)

Reached 1 in 16 at the end of the flinch, 1 in 4 at the end of the recoil, 1 in 8 at the
end of the SMG's twitch, always with Leon in front (±512) and free.

- Sub 0: set 1 animation `0x0a` (blend 15, the room script's lunge), turned 128 to its goal;
  the hit mark `+0x222` and the bend cleared, lying flag `+0x21a | 2`, out of reach of shots
  (`+0x1d3 | 0x80`) and a low priority target (`+0x10e | 0x2000`); a groan (10 or 11).
- Sub 1: `+0x158` counts the frames; on odd ones the root motion is read
  (`FUN_8001581c`: the distance since the last read, so two keys - the animation's keys
  come in pairs), on even ones a quarter of the last is added. Up to key 18 it turns 16 a
  frame to its goal; from key 18, Leon within ±256 and 1800 on its floor and free, it
  becomes **variant 1, a crawler**, and holds his leg (crawler state 1, the grab flag set).
- At the end: state 5 sub 2 (lies, gets up), stagger 16–31.

**DS:** `turn_round` / `turn_tick` (`ST_TURN`) from the lurk, chase, lunge, flinch and
recoil; `zombie_dive` / `dive_tick` (`ST_DIVE`) from the flinch, the recoil and the SMG's
twitch; the grab is the crawler's (`start_grab` with the variant set to 1).
"Nobody grabbing" is the global flag `0x80` in `0x800c79c7`, so only **one zombie at a
time** can bite.

### State 14 – vomiting (`0x80104cb4`, observed)

The chase (`0x801016f0`) and the lunge (`0x80101f80`) decide it while `obj+0x23e` is 0:

- at the **partner**: this zombie is one of the three nearest she sees (`obj+0x1f4` bits
  30/31 and distance, filled by `0x80060d18`), within 2000 and ±`0x100` of its facing;
- at **Leon**: within 2000 and ±45° in front, **on another floor level** (`obj+0x106`), nobody
  holding him (`0x800c79c7`). Player kind 15 (`0x800c77fc`) needs no other level.

The state: animation `0x11`, no root motion; at key 10 the room's effect 10 (`0x0a001000`)
leaves the **head** (part matrix `+0x5a8` = 72 + 8 × 172) and sound 5 plays; at the end lurking
(state 0) and `obj+0x23e` = 60, counted down every frame (`0x80100480`).

**Effect 10 is the vomit**, and it hurts. Handlers (table `0x80095d00`, bytes 0/1 of a stage):

- It starts at 48 a frame along the facing, 0 down, and gains 11 a frame down. It goes on
  following the head's matrix (effect flag `0x800`). Its frames last 23.
- Handler 31 (`0x8001f97c`): waits 4 frames, then sends a copy from the head; copies do the
  same (effect byte 27) up to **four waves**. Then handler 53.
- Handler 53 (`0x800214c0`): `FUN_80043f94(point, 500, 5)`, Leon or the partner within 500 and
  inside the body's height: 5 HP (Leon × 1.5 = 7), routine 2 state 0 (the light reaction),
  sound `0x306`. The wave is not used up, but a body with `+0x1d3` set is passed over, and the
  reaction sets it (`0x8003c488`).
- On the floor handler 51 (`0x80021374`): sound `0x306`, the splash `0x030f1400`, the end.

As the waves fall from the head they miss a Leon who stands higher; from a level above they
reach one below.

**Every grab needs Leon's floor level**: chase `0x80101884`, lunge `0x801020cc`, crawler
`0x80102e88` and lying `0x80103a34`, dive `0x801044ac`, turn `0x801045a8`, hit `0x801058e8`. The
level is byte 6 of `sce_em_set`; for all zombies of disc 1 that spawn it is −y / 1800.

**DS:** `zombie_vomits` / `vomit_state` (`ST_VOMIT`), `vomit_start` / `vomit_tick`; the grabs test
`same_level`. The floor under a wave is the zombie's, or Leon's when he is lower and within
500 of it (the PS1 asks the room, `FUN_8004c348`). Not ported: player kind 15 (Leon never is).

A hit ends the turn and the vomiting (routine 2 overwrites the state): `zombie_flinch_start`
puts both back to the chase. The turn and the dive are for real zombies only (`is_zombie`);
the types that borrow this AI have neither the animations nor the grab.

---

## 5. Movement (state 1, `0x801019d0`, observed)

- Animation = the chosen gait. The **speed comes from the animation** (`FUN_8001581c`, as
  for the player).
- Course: the zombie turns towards its target (`obj+0x1c4/0x1c6`) every frame with
  - **8** units/frame if `d < 5000`,
  - **16** if `d < 3000` (called in addition),
  - otherwise after a "weaving" pattern from table `0x8010c748` (32 entries, duration + a bit
    for turning faster) with random ±16 jerks.
- **Moaning:** every 30–45 frames a 1/32 chance of sound 10 or 11, then a 150 frame pause.
- Every 100–131 frames: 25 % chance of state 2 if `d < 5000`.
- State 2 at once if `d < 2000`, the player is in the ±45° cone and nobody is grabbing.
- The grab test (`d < 1200`, two ±22.5° arm cones from `FUN_800150f8`, one grabber at a
  time) is the same in the lunge (`0x80101f0c`).
- State 2 at once if the player runs (`0x04`), `d < 2500` and in the ±116° cone.
- With flag `0x1000` in `obj+0x21a` the zombie loses 1 HP every 8 frames and staggers
  (assumed: burning or acid). It dies below 0 HP.

The target is found through the room's path zones (RDT section 12, `FUN_80046fb0` /
`FUN_80047308`): a depth-first search through the zones with portal midpoints, an 800 unit
pull-back and a shortcut test; status bit `0x1000` targets the player directly.

---

## 6. Grab and bite (state 3, `0x801025a4`, observed)

Sequence over the sub state `obj+6`:

1. **Grab:** animation `0x0b` (crawler `0x0e`). The zombie turns to the player at once.
   The player goes into his routine 5 ("grabbed"), the global grab flag is set, moaning.
2. **Struggle:** a counter starts at **148**. −2 per frame, and −5 more per newly pressed
   button from `0x34f` (D-pad, aim, fire, run). Below 0 → **broken free** (step 4).
3. **Bite:** when the animation reaches the bite frame, damage is dealt:

   | Variant                       | Bite frame | Base value | Taken by the player |
   |-------------------------------|-----------:|-----------:|--------------------:|
   | standing                      | 16         | 20         | **30 HP**           |
   | crawler                       | 1          | 5          | 7 HP                |
   | type `0x17`/`0x11`            | 16         | 30         | 45 HP               |
   | type `0x17`/`0x11` crawling   | 1          | 10         | 15 HP               |

   Damage function `0x8003cf38` (executable, observed):
   ```c
   if (dmg < 41) dmg += dmg / 2;     // ×1.5
   player_hp -= dmg;                 // 0x800c794a, maximum 200
   if (player_hp < 0) {
       if (player_hp < -14 || saved_once) → the player dies (returns 2)
       else { player_hp = 0; saved_once = 1; → breaks free (returns 1) }
   }
   ```
   A player with few HP thus survives **once, narrowly** with 0 HP if the bite would take
   him at most 14 points below zero.
   With its second argument 1 the hit **never kills**: below 0 it always leaves 0 HP, sets
   `saved_once` and returns 1. The zombie passes its crawler bit (`obj+0x10e & 1`), so a
   crawler's bite cannot kill, it lets go instead. **DS:** `game_player_damage_spare`.
4. **Pushed away:** the zombie staggers back. With a 1/16 chance it loses an arm (flag
   `0x40` or `0x20` in `+0x21a`; the arm stays in Leon's hands for 60 frames, see
   [damage.md](damage.md)). From key 7 on it is
   thrown back with the animation's motion and 30 more a frame. At key 22 it **falls on its
   back** 15 times in 16 (`0x80102c48`: set 1 animation 2 from key 20, stagger 16–31), else it
   stays up and lurks. In keys 7–24 it knocks over one it touches on its feet (state 9).
   **DS:** `grab_zombie` case 5, `topple`, `knock_others`.

---

### Additions (observed, October 2026)

- **Animation selection** `obj+0x14c` = `0x0F0000 + start key·0x100 + number`. Set 0 (EMD
  sections 1/2, `obj+0x108`/`obj+0x17c`) = gaits; set 1 = the rest: 0 standing (59 keys),
  8/9 getting up, 0x0B grab, 0x12 eat, 0x16/0x17 lying.
- **Spawn** (`FUN_800534c8`, opcode 0x44): `obj+0x10e` = u16 from script bytes 4/5
  (variant | status << 8), `obj+0x158`/`0x15a` = the script u16 at +0x12/+0x14,
  `obj+0x154` = 0. Status bit `0x1000`: the target is the player directly (no path search,
  `FUN_80046fb0`); `0x2000`: on the ground (set when knocked down, spawned lying or
  crawling; cleared when it gets up) – the auto-aim takes it only if nothing else is in
  sight (`FUN_8003ed74`); `0x4000`: held lying; `0x8000`: the object is not processed or
  drawn.
- **State 0 movement** (`0x8010135c`): step 0 = standing animation from a random key 0–31,
  timer `0x158` = rand+150, `0x15a` = rand+300 (rand = 0..255, `FUN_80015988`). When `0x15a`
  runs out: moan (sound 11, 50 %), 50 % step 2 = gait without start offset, turns with 16
  towards the target for rand+150 frames, then step 0 again. Chases if `d < 3000` or
  (`d < 7500` and line of sight).
- **State 7** (`0x801036b4`): lying animation 0x17 (0x16 with `0x21a & 4`), waits until
  `0x10e & 0x4000` is cleared, then gets up with 8 (9) from key rand&15 moaning (10/11/12),
  then state 1. In room 100, exec function 2 clears the bit for zombie 0 after 50 frames
  (`member_copy` → `calc AND 0xBFFF` → `member_set2`).
- **State 1 turning**: target turn 8/frame below 5001, otherwise after table `0x8010c748`
  (32 u16: frames, bit 15 = 8/frame **away** from the target, i.e. weaving); every 30–45
  frames +16 and a moan chance; below 3000 another +16. A ±16 random jerk on each table
  change. `FUN_80014ef8(obj, x, z, rate)`: turns by at most `rate` (negative = away).
- **Line of sight** `obj+0x154 & 0x800` (`FUN_80046fb0`, every 8 frames): a line from part 8
  of the zombie to a part of the player crosses no room box with flag `0x2000`
  (`FUN_8004d000`; shapes 1–5 and 13 do not count, table `0x8009f480`). Box height: from
  `-1800 · (lowest floor bit)` to `-((type>>11)·100 + ((type>>6)&31)·1800)` – cars (1800
  high) do not block the view.
- **Members** (`FUN_8005202c`, for `member_set`/`member_copy`/`member_cmp`): 0 = `obj+0`
  (bit 0 = exists), 2/3/4/5 = `obj+4..7` (routines), 7 = `obj+0x10e`, 9 = `obj+0xb`,
  0x0B–0x0D = position, 0x0E–0x10 = rotation (0x0F = facing), 0x14/0x15 = destination,
  0x17 = `obj+0x1d4`, 0x1A = `obj+0x1da` (target).

## 7. Open points

- The crawler tables in detail.
- The acid rounds (weapon 11, Claire's): 1 HP every 8 frames, swaying, an arm melting off
  (`0x80105d48`, `0x80106250`). Not ported, Leon has no grenade launcher.
- What an enemy's door AOT (room 410, SAT `0x42`) and water AOTs (SAT bit 1) do on the DS.
- Hits, weapon damage, death and head shots: see [damage.md](damage.md).

---

## Tools

Building an ELF with the executable and the zombie code:

```bash
python3 -I tools/research/psxexe_to_elf.py SLES_009.72 sles_zombie.elf tools/research/re2_symbols_all.txt \
    --overlay "PL0/PLD/CDEMD0.EMS:0xD000:0xCD70:0x80100000"
```
