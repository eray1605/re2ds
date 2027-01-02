# RE2 (PS1, SLES-00972) – all enemies but the zombies

Source: `SLES_009.72` + the enemy code from `PL0/PLD/CDEMD0.EMS` (disc 1, Europe).
**observed** = in the code as written, **assumed** = interpretation. Basics (code slots,
damage, hits) in [enemy-zombie.md](enemy-zombie.md) and [damage.md](damage.md).

---

## 1. Load table of all enemy types (observed)

`0x8009328c`, index `(type − 0x10) * 4 + 1 − slot`, 8 bytes each: sector offset in
`CDEMD0.EMS` (× 2048) and size. Slot 0 is linked at `0x80100000`, slot 1 at `0x8010D000`.

| Type   | Enemy (after the known RE2 ids, ✔ = confirmed in the code) | Slot 0 sector | Size    |
|--------|--------------------------------------------------|--------------:|--------:|
| `0x10`–`0x1F` | zombies ✔                                 | `0x001a`      | 52,592  |
| `0x20` | Cerberus (dog) ✔                                 | `0x04b6`      | 21,790  |
| `0x21` | crow ✔                                           | `0x0528`      | 18,980  |
| `0x22` | licker ✔                                         | `0x0562`      | 30,000  |
| `0x23` | alligator (room 40A) ✔                           | `0x05f1`      | 18,236  |
| `0x24` | licker, tougher variant ✔                        | `0x06a5`      | 23,592  |
| `0x25` | spider                                           | `0x071f`      | 25,964  |
| `0x26` | small spider                                     | `0x076b`      | 4,298   |
| `0x27` | G embryo                                         | `0x078a`      | 13,852  |
| `0x28` | G adult                                          | `0x07c3`      | 26,208  |
| `0x29` | cockroach (room 40B) ✔                           | `0x0872`      | 7,460   |
| `0x2a`, `0x2b` | Mr. X                                    | `0x0898`/`0x0911` | ~19,800 |
| `0x2d` | zombie arms through the windows (room 205) ✔    | `0x09af`      | 5,276   |
| `0x2e`, `0x39` | Ivy (green / purple, one code) ✔             | `0x09db`      | 22,478  |
| `0x2f` | Ivy's vines (segments, own objects) ✔            | `0x0a76`      | 9,216   |
| `0x3e`, `0x3f` | lab machines (60D; 608, 611): props ✔   | …             | …       |
| `0x3a` | giant moth (room 613) ✔                          | `0x0eed`      | 19,752  |
| `0x3b` | moth larvae (rooms 613, 614) ✔                   | `0x0f31`      | 5,286   |
| `0x31` | Birkin G2 (room 509) ✔                           | `0x0b39`      | 31,624  |
| `0x34` | Birkin's last form (room 617) ✔                  | `0x0c9f`      | 44,364  |
| `0x30` | Birkin G1 (room 303, section 18) ✔           | …             | 30,044  |
| `0x33` | Birkin, room 509 of Leon B (section 19) ✔   | …             | 26,100  |
| `0x36` | the last Birkin, tentacles `0x37` (section 21) ✔ | …         | …       |

`tools/research/overlay_symbols.py` prints the complete list.

People (types `0x40` and up, e.g. Kendo `0x48`) are not enemies: the room scripts move them
(routine 4, `plc_*`), see [engine-notes.md](engine-notes.md). The partner following Leon is in
section 17.

### Entry (observed)

Every block has an entry function that the executable calls per frame. It dispatches on
`obj+4` through a main table (init, AI, hit, death, …):

| Enemy  | Entry        | Main table   |
|--------|--------------|--------------|
| zombie | `0x801002c0` | `0x8010c654` |
| dog    | `0x80100004` | `0x8010525c` |
| crow   | `0x8010d13c` (slot 1) | `0x801118a4` |
| licker `0x22` | `0x80102e5c` | `0x80107468` |

For the dog and the crow the entry lowers the hit lock `+0x1d3` by 1 every frame (observed).
That settles an open point of [damage.md](damage.md).

---

## 2. Dog (Cerberus, type `0x20`)

**HP** (observed, init `0x801000f4`): table `0x801051d4` + random 0–3:
129, 95, 95, 95, 129, 80, 95, 95, 80, 95, 69, 80, 69, 95, 69, 80.
With mode flag `0x20`: 67, 67, 92, 75, 92, 75, 67, 69, 75, 67, 40, 67, 40, 67, 40, 79.

Collision box 600, start state by spawn variant (table `0x8010527c`).

### States (observed)

Table `0x80105288`; start state by spawn variant: 0, 9 → 0, 1 → 1, 2 → 2, 3 → 4, 4 → 10, 5 → 12, 6 → 14,
7 → 13, 8 → 15. The disc has variant 0 (211, 212, 305, 21A later) and 7 / 8 (21A). **DS:** all but 4 and
10 (asleep until he comes, variants 3 / 4) and 16 (variant 9), which no room uses.

| State | Routine | Behaviour |
|-------|---------|-----------|
| 0 | `0x801004cc` | walks straight on at 30; at a wall (1 in 32: sniffs 90 ticks) toward a random zone, turning 16, until the way is free |
| 1 | `0x801007a8` | walks at a point ±512 / ±1024 beside him (`0x801052cc`), turning 16; aggression +1 a tick within 3000, +21 when he runs; above 64 → 2; leaps when he is ±11° ahead |
| 2 | `0x80100aa4` | runs at him (sub states `0x801052ec`), turning 96, or 32–64 (`0x801052fc`) with a second dog in the room; U-turn after too many misses; 16 ticks on the spot and it turns anyway |
| 3 | `0x80101170` | crouch, leap, landing (keeps running at 240) or bounce |
| 5 | `0x80101a78` | up again with him within ±45°: growls (anim 3), barks (anim 4, sound 4) |
| 6 | `0x80101b40` | ... otherwise: hops back (anim 9, 50 a tick), turning 64 to him |
| 7 | `0x80101c40` | at his throat, entered at the top of the leap |
| 8 | `0x801020e4` | runs off to a random zone for 40–60 ticks, misses +300 |
| 9 | `0x80102214` | he is on another floor: stands 60 ticks, then 0 |
| 11 | `0x80102328` | another dog has him (`0x800c77f0 & 0x40`): walks up to 2500 and looks on |
| 12 | `0x801024a0` | eats him (anim `0x0e`) |
| 13 | `0x80102744` | 21A, behind the fence: stands about (anims `0x0b` / `0x1a`), then runs in a circle until it faces −x; 7 in 16: 15 |
| 14 | `0x80102ac0` | 21A, set by function 7: crouches when member 5 is 1, leaps (320 up) out through the fence, hunts. No bite, no hits meanwhile |
| 15 | `0x80102cec` | leaps at the fence, bounces off and sets member `0x17` = 1; function 4 of the room then shakes the fence (AOTs 5 / 6). Variant 8 waits here for the script |

With 20 HP or less he is bitten from the front only (for the throat): seen from behind the dog runs off
(state 8) until its misses reach 600. **Attack condition** (`FUN_80104b6c`): distance < 4000, same level, a free path within
±22.5°, the player not in a locking animation right now.

**Bite** (`FUN_80104c84`, observed):
- A hit if the player is within **1000** units of a body point of the dog (model part at
  `+0x30c`, assumed the head) (only **700** if the player has ≤ 20 HP; assumed a fairness
  rule).
- Damage: base value 20 → **30 HP**.
- If the bite kills and the dog is in **front** of the player (`FUN_800152b0` = 0), its own
  **kill scene** starts (`0x80101c80`): Leon is turned to face it, its move `0x17` and move 0 of
  its third set for him (145 keys) go from one point; after 12 frames it falls to the floor and
  the death counts; then move `0x18`. From behind he dies the plain death. **DS:** `dog_kill`.
- The dog can attack another object instead of the player (`+0x227`).

### Movement, animations and reactions (observed, October 2026)

All animations are in the EMD's first set (27); `obj+0x14c` = `0x0F0000 + start key·0x100 +
number` as for the zombie. The dog moves by its own speed `obj+0x144` along its facing
(`FUN_80014c68`), not by the animation's root motion.

| Anim | Use |
|------|-----|
| `0x00` | standing, sniffing (state 0, 90 frames) |
| `0x01` | walking (states 0 and 1, speed 30) |
| `0x02` / `0x0D` / `0x0C` | running straight / turning left / right (`0x801054cc`, by the sign of the turn) |
| `0x07` | getting up after a hit |
| `0x11` | thrown back by a hit (also the death) |
| `0x12` | lying |
| `0x14` | crouching and leaping |
| `0x15` | landing after a missed leap |
| `0x16` | bouncing off after a bite |

- **State 0** (`0x80100708` / `0x801004cc`): walks between the room's waypoints at 30 a
  frame; 1/32 at a waypoint: sniffs. To state 1 when the player is on its floor and closer
  than 4000, or another dog attacked (`0x800c77f0 & 0x20`); to state 2 at a shot.
- **State 1** circling: target = player + offset from `0x801052cc` (x and z each one of
  1024, 0, −512, 0, −1024, 0, 512, 0), turning 16. Within 3000: if the player is within ±11°
  ahead (`FUN_800150f8(…, 0x80)` returns 0 **inside** the cone) and farther than 600 → leap.
- **State 2** hunting: speed +40 a frame up to 240, turning `0x60` (or from `0x801052fc`);
  every frame the player is not ahead adds 10 to `obj+0x21a`; above 450 a U-turn (sub state 2:
  slows by 6 to 10, turns `0x60` while drifting on, speeds up by 6). After a bite it waits
  `0x80105244[rand & 7]` frames (7, 31, 15, 15, 15, 15, 7, 31) before turning to the player.
- **Leap** (`0x801011d0` ff.): 8 frames crouching at speed 65, then 280 forward and 280 up
  (vertical speed −280, gravity +40 a frame, `FUN_80014cf0`); bites only while rising. Missed:
  +20 to `obj+0x21a`, lands (sound 10). Bit: bounces off backward (direction + `0x800`) at a
  quarter of the speed, turning `0x80` a frame up to `0x800`.
- **Hit** (`0x801031d8`): thrown along the player's facing plus `0x801053c0[rand & 7]`
  (`0x80`, −`0xC0`, −`0x80`, `0xC0`, −`0x100`, `0x100`, `0x100`, −`0x100`) at 240, 10 slower
  a frame (half and falling first when hit in the air, then no slide; 2 in 16 it lands on its feet,
  `0x80103600`); then lies (`0x12`), gets up (`0x07`), state 5 or 6. Hit again on the ground
  (`0x801037e4`) it lies down anew and hunts at once after that. Sound 1. Weapons 4, 15 and 18 throw it up
  (`0x80103ec4`). Behind the fence it goes back to state 13.
- **Death** (`0x8010400c`): the same throw, sound 7, then lies for good (routine 7). By weapon (`0x8010543c`):
  magnum, rocket and the grenade from near tear parts 2–4 and 7–10 off (`0x801042d4`; how they fly is an
  estimate on the DS); the shotgun from near does so only in a leap, and the rest flies on into Leon
  (`0x801041c8`); fire chars it. **Left out:** the acid's and the spark shot's tints.

The player's side of a bite (`FUN_80105050`): player routine 2 (damage), state 2 + side
(`FUN_800152b0`): `0x8003c528` plays PLD animation 3 (front, pushed back 200 a frame while the
animation eases in) or 4 (from behind, pushed forward), voice 1 / 2. A light hit (states 0 /
1, `0x8003c408`) plays PLD 5. Killed outside a grab (`FUN_80105098`, routine 3,
`0x8003ccd0`): PLD 2, voice 3.

### Damage against the dog (near / middle / far)

Handgun 18/16/15, shotgun 59/40/30, custom shotgun 300/75/65, magnum 200, custom magnum 300,
SMG 10, bowgun 26, knife 10.
A dog with 95 HP thus needs **6 handgun shots** or 2–4 shotgun shots.

---

## 3. Crow (type `0x21`)

**HP: fixed 10** (observed, init `0x8010d2fc`). Small collision box (300), hovers above the
floor (floor height via `FUN_8004c348`). Spawn flags: `0x4000` = starts in a fixed state
(assumed: perched), `0x40` = inactive at first.

**Control** (`0x8010d4e4`, observed): with a 1/32 chance per frame a random waypoint is chosen
for 0–127 frames (`FUN_800471f8`), otherwise the crow flies towards the player
(`FUN_80046fb0`). Once the player is dead it only circles a little. The line of sight to the
player is checked every frame (flag `2` in `+0x22a`). Below a distance of 900 the collision
box is lowered (assumed: a dive).

**States** (think / move tables `0x801118c4` / `0x80111900` by `obj+5`, observed; a change made
by the first is carried out by the second in the same frame):

| State | Behaviour |
|-------|-----------|
| 0 | perched: waits 0–99 frames, then one of six small moves (anims 0–2, 1 backwards, a hop with 10 one time in 16); wakes when the player is within 1800, runs within 5400, shoots, or its time (`obj+0x158`) is up |
| 1 | waits 0–7 frames, then 2 (3 with status `0x40`) |
| 2 | takes off: anim 7, speed 100–131 rising by 1 to 300, vertical speed −10, −80, −60, −100, −80 in steps; turns `0x20`, half the frames to the player, half to the point "his place minus its own" (a slip of the game) |
| 3 | status `0x40`: out through a wall, anim 6, 13 frames straight on, then sinking 80 |
| 4 | flies: anim 3 (glide, +2) or 4 (flap, +3) for 0–31 frames, toward the player or a waypoint (`0x20`); beyond 7200 it lands (7) or turns sharply (8); 1/16: climb (5, −40) or sink (6, +40) to stay 1800–4800 above the player's feet |
| 7 | lands: down 120 a frame, brakes, looks round (anim 8), takes off again; stays (0) when the player is dead |
| 8 / 9 | sharp turn (`0x60`) in the air / turns on the floor (anim 8) |
| 10 | flew into a wall head on above 230: sound 3, falls (anim 9), lies up to 15 frames, 9 |
| 11 | slow attack (one in 16): at feet − 2700, `0x60`; touches him at 231 or more → 12, else 8 |
| 12 | runs into him: light hurt, no damage; the crow falls and gets up |
| 13 | dive: at the height of his head (feet − `0xb40`), 60 a frame, turning `0x60` / +4 (those called `0x180` / +12); within 650 and ±99 in height → 14 |
| 14 | at his head, below |

**The flock** (`obj+0x22a`, `0x801114f8`): one crow at a time attacks (`0x800c77f0 & 1`): 901–7199
away, in sight, he within ±22.5° ahead (`0x801111bc`). Once at his head it calls all others
(bit 8): they dive too and flutter about him. When it lets go they all leave (bit `0x10`: a random
zone, no attack for 30 frames); when it has killed him they circle for another 120 frames.

**At his head** (`0x8010f480`): it stays where it is and faces him, anim 5. The attacker holds Leon
(routine 5, no key works) and pecks: blood, sound 2, damage 5 → **7 HP**; 4 frames later it goes
up (150, −15 a frame) for 3–10 frames, down as long, and pecks again. The others do no damage. A
counter of 100 drops by 1 per frame and 3 more per new button; below 0 it flies off.
Only a Leon at 0 HP already dies of it: `FUN_8003cf38`'s second argument is 1 while he has any.
Leon's side is `0x8011170c` / `0x80111748`: he keeps his place and facing and fends it off with
moves 0, then 1 over and over, then 2 of the crow's third set.

**Death** (routine 3, table `0x801119b4` by weapon; all with feathers, effect `0x0c`):

| Weapons | |
|---|---|
| 0–4, 13–16, 18 (`0x8010f900`) | anim 9, knocked away at 100, tumbles and falls (gravity 20); sound 5, anim `0x0b` for 11 frames, then lies twitching in its blood |
| 7, 8 shotguns (`0x80110248`) | blown away at 600; a wall throws it back; slides 16 frames, lies still |
| 12 bowgun (`0x8010ff80`) | the bolt nails it to the wall, where it flaps ever more rarely until it drops |
| 5, 6, 9–11, 17 (`0x8010fc6c`) | bursts: body and head gone, each wing and leg bursts or comes off |

**DS**: `crow_tick` (`crow_checks`, `crow_acts`), `crow_hold`, `crow_shot`. The bolt's speed is a
guess (200). In the hop part 11, a foot, stays where it is and the body moves (`0x80103fac`,
`crow_foot`); at the end it is back at its place. Not checked in the game yet.

**Status `0x4000`** (init `0x8010d2fc`): routine 4 (`0x801104a8`, table `0x80111a00`) with state
= variant, the status bit cleared; it waits for the room script's member `0x17` (room 109):
0 (`0x80110520`) sits until bit 0, then takes off (state 1); 1 (`0x80110608`) on bit 1 flaps
up (300 a frame, rising 20) toward (−12500, −12852) for 3 frames, then toward (−3919, −12288)
for 60 (turning `0x60`, sound 1 each time), then flies about (4); 2 (`0x801107c4`) is unseen
(`obj[0] |= 0x80008`) until bit 2, then flies straight in at 300 slowing 10 a frame for 6
frames through the wall (bit 8), then 4; 3 (`0x80110958`) lies twitching (below). Status
`0x40` alone makes it unhittable (`obj+0x1d3 = 0x80`) and ignore walls. **DS**: `CROW_HELD`,
`CROW_INTRO`, `CROW_BURST`, `CROW_LIE`; `0x40`: not hit by shots, flies through walls.

**Variant 3** (`0x80110958`, no room of disc 1 uses it): unhittable (`obj+0x1d3 = 0x80`), anim
`0x0b`. Its shadow becomes a blood pool (`FUN_80016984(shadow, 0xbfbf10)`, 400 × 400, +10 on
both sides in each of 60 waiting frames, `obj+0x15a`). It waits `obj+0x219` frames (first
25–56, kept in `obj+0x158` too), then twitches: from keyframe 11 for 6 steps once `obj+0x158`
is 91 or more, otherwise from keyframe 0 for 12 or keyframe 11 for 7 (rand & 1). From 91 on
the twitch steps every other frame (`obj+0x21a`); one starting at keyframe 0 makes sound 3
half the time while `obj+0x158` < 90. After each twitch `obj+0x158` grows by 10 + (rand & 15)
and becomes the next pause; from 151 on it lies still (step 3). **DS:** `CROW_LIE`, the same
(not hit by shots).

**Damage against the crow:** every weapon does at least 15 (handgun 15, SMG 15, knife 15
near), so **every hit** kills a crow.

---

## 4. Licker (type `0x22`, tougher variant `0x24`)

**HP type `0x22`** (observed, init `0x80103158`): table `0x80107124`:
97, 111, 91, 85, 120, 125, 109, 111, 111, 109, 91, 111, 125, 120, 97, 111.
With mode flag `0x20`: 75, 75, 80, 80, 85, 79, 72, 100, 90, 85, 92, 107, 99, 111, 100, 110.
With story flag `0xa4` set there are −10 or −20 HP.

**Set by a scene** (observed, init `0x80103158`): with status bit `0x4000` the start state
comes from `0x801073bc[variant & 3]` instead of `0x801073b8`: 16, 17, 18, 22. All of them
wait for the room script's signal (member 0x17, `obj+0x1d4`) before anything happens:
16/17 wait with animation 3 and then drop: 16 (`0x80104d14`, on the ceiling) lets go with
animation `0x12`, then turns over and falls with `0x13`; 17 (`0x80104f74`, set upright
somewhere above, e.g. room 10B's) falls with `0x13` at once.
Both fall at +72 a frame more each frame (`obj+0x146`) and play `0x13` to its end on the
floor; 17 hisses (sound 2) on landing. There they lie low (animation 3, `obj+0x22c |= 2`) until
the script's **second** signal (`0x80104f40`, `0x801050e8`; 204 and 10B send it when the scene is
over), then state 14: the head comes up and it listens. 22 plays animation `0xe` and then
backs off (state 5), 18 (`0x80105114`) plays animation 0 once and on the signal crawls on
by it until the next signal - room 201's licker passing the window outside on the first
visit, which never comes in (room 201's event 4 signals it, and again about 100 frames
later). **DS port:** `LICK_SCRIPT` (`licker_script`): waits, not aimed at nor in the way; on
the signal the crawler crawls (on its wall), 16 and 17 drop (`LICK_HANG`) and wait for the second one (its sub 4), 22 hunts.

**Ceiling and walls** (observed, October 2026): status bits 8–11 (`(+0x10e >> 8) & 0xF`) put
it on a surface. The init (`0x80103158`) writes a rotation delta to `0x80107524/26/28` (x, y,
z), which the move routine (`0x80102e5c`) multiplies in **before** the object's matrix
(`FUN_80072938`: delta × matrix, world space; the facing `+0x76` is applied after it, so
motion = R(surface) × Ry(dir) × root motion, `FUN_80014d94`):

| Bits 8–11 | Delta | Wall side `+0x16b` | Up (the side's normal) |
|---|---|---|---|
| 0 | — | floor | −y |
| 1 | Rz +0x400 | 0 | +x |
| 2 | Rz −0x400 | 2 | −x |
| 3 | Rx −0x400 | 3 | +z |
| 4 | Rx +0x400 | 1 | −z |
| 5 | Rx 0x800, Ry 0x800 (= Rz 0x800) | ceiling | +y |

A wall is a side of a room collision box: side 0 = `x + w`, 1 = `z`, 2 = `x`, 3 = `z + d`
(`FUN_8004cd24`); `FUN_8004c8b8` gives the side a point is nearest to (the box cut along its
diagonals). Boxes a licker can crawl on have flag `0x200`. The start state comes from
`0x801073b8[variant & 3]` = 0, 7, 11, 23 (with status `0x4000`: `0x801073bc` = 16, 17, 18, 22);
states index the table at `0x80107488`.

- **State 7** (`0x801039a4`, variant 1: on a wall): anim 1. Each frame `FUN_801007ac` looks
  2200 ahead along its facing (`0x801073c0`), notes the quadrant it heads to (`+0x16a`,
  `(angle + 0x100) & 0xc00`) and lists the boxes there (`FUN_80048964`, radius 10, its floor
  level `-y / 1800`): no climbable box → the wall ends (`0x40000000`); a box without `0x200`
  but with `0x400` → `0x20000000`; its own box → x or z snapped onto the side; another box
  whose nearest side is across (other parity) → that side. Heard him (`FUN_80100db0`) or
  `0x20000000` → state 13. Wall goes on → root motion (`FUN_8001581c` + `FUN_80014d94`). Into a
  corner: anim `0x11` (root 2200, −1693, 0), then turned by `(2h − s − r)` quarters about y
  in world space (the side and the facing both move on) and moved `0x69d` along the new
  heading. Round an edge: anim `0x10` (root 2200, 1648, 0), turned by `(h − s)`, moved
  `0x670`. The new side is snapped to the box's face.
- **State 13** (`0x801044b0`): down the wall. Higher than `0x903` above the floor (`+0x1c2`):
  anim `0x1b` (root 0, 0, −1338 — down the wall), its motion turned by `0x800` when the side
  minus the heading quadrant is negative. Lower: anim `0x0c` or `0x1a` (root ±1614 down and
  1614 out), easing to `0x64f` above the floor over 22 frames; then `0x64f` out from the wall
  (`0x801001a4` turned by the side), on the floor, rotation cleared (`FUN_80019e54`), anim 3
  for 4 frames → state 14.
- **State 11** (`0x80104250`, variant 2: ceiling): anim 3 until it hears him or was shot
  (`+0x219 == 2`); anim `0x12` falling at +72 a frame more each frame; when `0x12` ends:
  `+0xa8c` lower, rotation cleared, facing `(angle of its 2200-ahead + 0x100) & 0xc00`; anim
  `0x13` falling until the next step reaches y 0; `0x13` to its end → state 0. **State 23**
  (`0x80102bec`, variant 3) is the same but waits for member `0x17`.
- **Hit on a surface**: with `+0x220` (a wall box) set or above the floor the hit routine is
  table `0x801074e8[2]` (`0x801059a8`; type `0x24` `0x80104660`): anim `0x17`, or `0x18` when the
  wall's side `+0x16b` − heading `+0x16a` (0 counts as 4) is not negative (type `0x24`: `0x11` /
  `0x12`), 4 keys, falling from the hit on (+48 a frame more each frame) and moving 150 a frame out
  from its wall by side (`+0x144/+0x148`; a ceiling has side 0: toward +x). Then `+0x4f5` lower,
  facing `quadrant * 0x400 − 0x800`, rotation cleared; anim `0x19` to the floor and to its end;
  dead (HP < 0), or anim `0x16` (up) and the next state by distance (`FUN_801055cc`). One that
  climbed up itself (`+0x22c & 0x80`) has `[5]` (`0x80106114`): anim `0x22`, holding on for its 6
  keys, then 600 out from its wall and straight down.
- **State 1** (`0x801035c4`): a licker on the floor climbs up to the ceiling. State 15
  (`0x80104808`, its decider) picks it a quarter of the time for status bit `0x10` and HP < 50.
  Steps: 0–1 anim 6 (`FUN_80019ba0`, until bit 2 of `obj+0x22c`); 2 the nearest box of the
  climbable ones (`FUN_8004d79c(0xf, 0x200, -1)` fills the list `0x800c7730`; distance to the
  side `FUN_8004c8b8` faces it from), its centre as the goal (`obj+0x234` / `0x238`), counter
  `obj+0x158` = 0; 3 walks there (`FUN_80019f40`, turn `0x40`; over 179 frames: back to state
  0) until `FUN_8010029c` (a box 10 ahead with flag `0x200`, or the ceiling height above it
  within reach, `obj+0x236`) - then `FUN_801003ec` takes that wall (side `obj+0x218` = the side
  ^ 2, the point in front of it), `obj+0x22c |= 0xc0`; 4 anim `0x11` up onto it, then
  `FUN_8010066c` (placed out from the wall, the surface rotation `0x80107524..28` from table
  `0x80107194` by side and kind); 5 up the wall until `FUN_8010029c` finds the ceiling
  (`obj+0x232` = 1), `FUN_801003ec` again; 6 anim `0x11` onto the ceiling, state 21. State 21
  (`0x801051c8`): anim 1 along the ceiling toward its target object (`obj+0x228`, turn `0x40`)
  until within 2500 or after 255 frames: state 11 (it waits on the ceiling and drops). **DS**:
  `LICK_CLIMB` (`licker_climb`): picked at the end of a flinch; it takes the box side facing it,
  stands on its face 1693 up, heads up the wall (the facing whose forward is −y), and takes the
  ceiling at 5400 above the floor (204's / 20E's ceiling lickers hang there; the PS1 asks the
  room). Upside down the model's forward runs along 180° − facing, so the crawl to Leon turns
  to 180° − the way to him. Not checked on screen yet.

**DS port:** `SURF_*` and `surface_vec`/`surface_turn` in `enemies/surface.c` (the model is drawn with
`T × R(surface) × Ry(dir)`), `wall_ahead`, `wall_turn`; states `LICK_WALL` (7), `LICK_DOWN`
(13), `LICK_HANG` (11/16/17/23) and `LICK_FALL` (hit routine 2). Deviations: the clinging
part of the fall after a hit ends at the floor at the latest, and the crawl down picks whichever way of `0x1b` goes
down. Type `0x24` (its own overlay; init `0x80103028` also reads the surface bits 8–11 like
`0x22`'s) has no corner, edge or step-off animations in its model (26 against 37), and no room
puts it on a wall: floor in 113, 609, 60F, 616, the ceiling (`0x05xx`) in 605 and 616. On the
ceiling it turns over and drops when it hears him. Room 201's licker outside the window
(status `0x44`, wall side 1, facing `0x770`) now crawls along its wall; the facing is not
quite along the wall, so it also creeps down a little, as the PS1 computes it. The room script blackens it
with `parts_set` (engine-notes.md 1): at first the legs (`0x0e`–`0x15`) are off and all is a
little dark (`0x70`); while it crawls into the window the hind legs are switched on (ticks 12 and
16), then all fades to black by 4 a tick, and the front half goes off at tick 28, the legs at 45
(functions 5, 6, 8–10). **DS:** the same (`enemy_part_set`: `Enemy.parts_off`, `part_tints`).

### Attacks (observed)

| Attack | Routine | Range / cone | Damage to the player |
|--------|---------|--------------|----------------------|
| **Claw swipe** | state 8, `0x801020bc` | frames 17–24, ±22.5°, range from table `0x80107382` per frame | 25 → **37 HP** |
| **Tongue lash** | state 9, `0x801023c4` | frames 1–5, ±30°, **2800** | 15 → **22 HP** |
| **Jump attack** | state 10, `0x80103e8c` | frames 11–14 in the air, distance < 2200, he from 199 to one side of its facing to 711 to the other (angle, `0x801140b8`) | **80**, or **100** if the player has > 110 HP |

About the **jump attack**:
- If the player survives, he is set to **at least 40 HP** and knocked down (routine 2 sub 2 / 3).
  The claw and the tongue only make him wince (sub 0 / 1).
- If he dies, its own kill scene starts (flags `0x4000100`).
- The 40 are set after the damage (`0x80103f84`), so they also hold for one the general mercy rule
  (once, down to −14) has just spared: the jump kills below 66 HP, or below 80 with that used up.

Only **one licker at a time** attacks with the claw (lock `0x8010752c`).

### Perception and movement (observed, October 2026)

The licker is blind. Lying (`FUN_80100db0`) it hears any noise within 3000 (`0x800c77f0 &
0x170000`), running and shots (`0x800c77f2 & 5`) everywhere, and feels him touch it. With its head
up (`FUN_80100f00`, state 14) it hears any move within 3000 and any noise within 5000.

| State | Routine | Animation | Behaviour |
|-------|---------|-----------|-----------|
| 0 | `0x801017c8` | 3, 1 | listens, then crawls about and along the walls (`FUN_8010162c`: 1800 ahead, turns 12) |
| 2 | `0x801019a4` | 2, then 4 | turns to him (`0x60`), 5 frames, decides |
| 4 | `0x80101c08` | 5 | lies down again → 0 |
| 6 | `0x80101efc` | 1 **backwards** | backs off to key 46, then decides; no pause since its last hit and within 2000 → tongue (±67°) or turn; `0x22` beyond 4000: leap, 20 or claw |
| 8 | `0x801020bc` | 7 | claw: keys 17–24, reach by key 3500, 4600, 4500, 4200, 3500, 3000, 2500, 2000 |
| 9 | `0x801023c4` | `0x15` | tongue: keys 1–5, ±30°, 2800 |
| 10 | `0x80103cec` | `0x1f`, `0x20`, `0x21` | leap: take off, in the air (550 forward −8 a frame, 245 up, gravity 35), lands and slides (−60) |
| 12 | `0x8010263c` | 6, 0 | walks to where it heard him (`0x40`); within 2500 decides, beyond 8000 gives up |
| 14 | `0x8010281c` | 4, twice | head up, listens → 15, or 4 |
| 15 | `0x80104808` | – | decides (below) |
| 19 | `0x8010291c` | 1 | crawls at him (`0x10`); beyond 4000 → 20, within 2000 → tongue |
| 20 | `0x80102a2c` | `0x1e` | rushes at him (`0x32`), round what stops it; within 2200 decides, 180 frames → 0 |

Claw and leap start with the body raised, the tongue with it low (`obj+0x22c & 2`); between them it
plays 6 (backwards to rise). A hit leaves 40 frames without another (`obj+0x22e`, "pause").

**State 15** by distance and his direction from its facing (±22.5°, ±45°, ±135°). In brackets a Leon
under 100 HP:

| Distance | Straight ahead | up to 45° | farther round |
|---|---|---|---|
| < 2500 | tongue 1/4 (`0x24`: 1/2), else back (6); in the pause always 6 | the same (1/4) | tongue 1/4, else turn |
| < 4500 | leap 3/8 (1/4), else claw or 19; `0x24` always claw; in the pause 19 | claw; in the pause 6 or 19 | turn |
| < 6500 | leap 5/8 (1/4), else 19; `0x24` leap 3/8, claw 1/8, else 19 | 19, turn 1/4 | 20 (`0x24`: 6) |
| farther | leap 5/8 (1/4), else 20 | the same | up to 135° the same, behind it 12 |

After a hit (`FUN_801055cc`): within 2500 and Leon facing it → 19, farther off → 20; else 12 or 15.
The leap goes about 7300 far, but Leon's body stops it (the two cylinders below): so it still hits
him from nearer.

**DS**: `licker_decide`, `licker_tick`. The numbers of the `LICK_*` states are the DS's own. Until
December 2026 the DS had claw and tongue the wrong way round, no backing off, and the leap flew
through Leon and never hit. Not checked in the game yet.

Hit (`0x8010574c`): pushed along the player's facing (speed −6 a frame), sound 7; the next
state by distance (`FUN_801055cc`). Death (`0x80106a20`): anim `0x1c`, then `0x0b`, sound 8.
Type `0x24` has fewer animations: its tongue is 15, hit 16, death 20, jump 23 / 24 / 25.

### Type `0x24`

The same attack values (tongue 15, jump 80/100, observed), but much less damage from weapons
(see below). HP (init, `0x80103080`): with the EASY bit (`0x800c77b4 & 0x20`) table `0x80105840`
(100–140, −40 after flag 4:`0xa4`), else `0x80105860` (87–126, −30): on EASY it has *more* HP.

### Damage against lickers (near / middle / far)

| Weapon         | `0x22`        | `0x24`       |
|----------------|---------------|--------------|
| handgun        | 14 / 13 / 12  | 10 / 9 / 8   |
| shotgun        | 50 / 45 / 40  | 30 / 27 / 25 |
| custom shotgun | 110 / 95 / 80 | 50 / 47 / 45 |
| magnum         | 200           | **40**       |
| GL acid        | 130 / 60 / 10 | 65 / 65 / 15 |
| SMG            | 11            | 8            |

A normal licker with 111 HP thus needs 8 handgun shots or 3 shotgun shots from near.

---

## 5. Spider (type `0x25`) and the small ones (`0x26`)

Overlay slot 1 (`0x8010d000`), main table `0x801132b8`; init `0x8010d1ec`. **HP** `0x801131cc`
+ rand & 3: 109, 109, 109, 109, 129, 109, 109, 129, 109, 109, 109, 129, 109, 99, 109, 109.
Spawn variant `& 0xf`: 0 floor, 2–3 ceiling, 4–11 walls (orientation `(variant − 4) >> 1`
quarter turns); the floor state table is `0x801132e8`. No root motion: the spider moves by
`obj+0x144`.

| State | Routine | Anim | Behaviour |
|-------|---------|------|-----------|
| 0 | `0x8010d708` | 0 | decides every frame, a later rule wins: `(rand + 10) & 0x1f` frames over → 1 or 4; not facing (±90°) and within 8000 → 5; a shot → 9 or 5; `+0x218` at 0 and facing (±11°): 3001–7499 → 7, 1001–5999 → 8 (3/16) or 7 |
| 1–3 | `0x8010d850` | 2 / 3 | walks (table `0x80113310`: anim, turn, speed) for `rand & 0x2e` frames, on the floor until 1500 from him; a step is the speed + what its foot (part 12) went (`0x80111ff4`; nothing without that leg) |
| 4 | `0x8010da00` | 3 | turns ±`0x18` on the spot for up to 63 frames |
| 5 / 6 | `0x8010db04` | 2 / 3 | turns on the spot (`0x80` / `0x20`) for 60–91 frames |
| 7 | `0x8010dc64` | 4, 5, 5, 7 | crouches (speed 100), aims (`0x40`), rushes at 300 turning `0x10` for 10–41 frames until it runs into something or he is off by `0x200`, stops, `+0x218` = 15; bites within 1500 and `0x10cc` in height (`FUN_80112a64`): 20 → 30 HP, sound 1 |
| 8 | `0x8010df0c` | `0x0b` | spits (`FUN_80112828`) as the move starts, sound 3 at key 5, no turning; `+0x218` = 15 |
| 9 | `0x8010e198` | 8 | jumps aside: 400–463 toward the player's direction + rand (+ `0x800`) + `0x380` |

**Ceiling and walls** (observed, October 2026; init `0x8010d1ec`): the variant (`& 0xf`) picks
the surface `+0x222`, which picks the state table: 0 floor (`0x801132e8`), 2–3 ceiling (1,
`0x80113334`), 4–11 a wall (3, `0x80113394`; 2, `0x80113364`, after it came down from the
ceiling). Unlike the licker the spider turns its own model: `+0x74/+0x76/+0x78` = x, facing,
z (`Rx * Ry * Rz`, like the bones).

- **Ceiling:** z `0x800` (upside down), so it walks along its facing + `0x800` (`+0x21a`,
  `FUN_80014c68`) and aims at Leon mirrored through itself (`FUN_80112114`). `+0x22c` (how high
  a wall climb ends) = y + 1250. Decide (`0x8010e36c`): idle anim 0 for `(rand + 10) & 0x1f`,
  then walk (1) or wander (4); a shot → evade (9) or turn (5); with `+0x218` at 0: Leon
  3001–7499 away → walk, or charge (7) if it faces him (±`0x80`) and 3/16 of the time; nearer
  than 3000 and facing → spit (8) 3/16, else charge. Walk (`0x8010d850`, table `0x80113310`:
  anim 2, turn 48) for `rand & 0x2e` frames, then the wall check (`0x8010e4a8`): by a box with
  flag `0x200` within 800 (stretches they keep off) nothing; by one with `0x400`: if `+0x232`
  is over and no spider goes between wall and ceiling (`0x800c77f0 & 0x20`) it takes the wall
  it faces (`FUN_801121a0`: the box side nearest it that its facing quadrant points out of),
  if that wall goes on 2500 both ways (`FUN_80112390`) and Leon is within 3000 of its plane
  (`FUN_80112454`) → state 10; otherwise wander. Charge (`0x8010e678`): anim 4 creeping at 100,
  aims (`0x40`), rushes at 300 turning `0x10` and drops poison (effect `0x8a`, sound 3) every
  12 frames, stops (anim 7), `+0x218` = 60. State 10 (`0x8010e920`): turns its facing to the
  side angle `0x18` a frame, anim `0xe` at 25 a frame, then 450 on, y + 1250, `+0x22c` = y.
- **Wall:** head down (`FUN_8010ec88`): an even side turns z `0x400` and the head's turn
  within the wall (`+0x226`) goes on x; an odd side turns x by its facing (side × `0x400`) and
  the head's turn adds to the facing (`FUN_80112284`, side 0 the other way). It crawls along
  where its head points (`FUN_801122e4`). Set on a wall: facing side × `0x400`, `+0x22c` =
  variant bits 4–7 × −1800 + 1250 (−3960 for 0); waits (`0x8010fb34`) until Leon is within
  `0x1c20` or near its plane. Come down from the ceiling (`0x8010ed40`): down at 100 a frame
  until 3500 above Leon, pause 15–30 frames (`0x8010ef78`). Then: spit (7, `0x8010f8dc`,
  nearer than 3000 3/16) — the head turns `0x40` a frame toward his side for up to 16 frames,
  anim `0xb`, effect `0x89` (`0x88` from 3000 on); or turn (3, `0x8010f050`) — the head to
  ±`0x400` (his side) `0x20` a frame, then rush (6, `0x8010f738`): anim 4, then 300 a frame
  along the wall until 2500 from its end, or a bite (within 2000, `0x10cc` in height: 20 →
  30 HP). After either: climb (4, `0x8010f1ec`): the head turns up (rate at random ±64/±32
  from `0x80113384`, pauses of 15–30), then up at 100 to `+0x22c`; state 5 (`0x8010f47c`): anim
  `0xe` (25 a frame up), onto the ceiling facing out of the wall, 1225 into the room,
  `+0x232` = 150.
- **Hit up there:** see Hits. On a wall it climbs (0x40 a frame, no pauses); going between wall
  and ceiling (`+0x236`) it bleeds and goes on.
- **Death up there:** ceiling (`0x80110e9c`): z back to 0, 800 lower, falls +40 a frame more
  each frame, sound 5, anim `0xc`. Wall (`0x8011118c`): 480 a frame down plus +40, upright on
  landing, facing −(head + side × `0x400` for odd sides).

**DS port:** `spider_pose`, `spider_vec`, `spider_ceiling`, `spider_wall`, states
`SP_WALK`, `SP_TO_WALL`, `SP_W_*`, `SP_TO_CEILING`. The poison flies (`spider_spit`,
`FUN_80112828`): effect `0x1d` of the room's ESP, palette row 1, from part 0 + (1000, 0, −100)
turned by the body (with sub bit `0x80` by its wall / ceiling rotation). Its moving part
(handler byte `0x20`, the record's growth bytes 0 / +10 / 0, start speeds along the throw /
up) is sub 0 four drops: 150 / −80, 180 / −90, 210 / −100, 235 / −95, sub 1 three: 75, 90, 105 / 0, sub 2 one:
0 / 0 (handler `0x38`, `0x80021798`: within 600). The floor spit (state 8) is sub
`obj+0x222` (0) along its facing + `obj+0x21a`; the wall spit is `0x88` / `0x89` (sub 1
within 3000) along `FUN_8010fa94` (side × `0x400` + ¾ of the head's turn, negated on side
0); the drops of the ceiling run are `0x8a` (sub 2, straight down). Handler 32
(`0x8001fa94`) hurts each frame what it meets: `FUN_80043f94(point, 800, 20)` - Leon and
the partner (flag `0x10000000`), within 800 across and inside the body's height, not
unhittable; Leon routine 2, the partner −20 HP - and poisons (`0x8001fae8`). The floor
(handler `0x34`) ends it with smoke (effect 3, sub `0x0f`) and sound 4. **DS:** the flight one
step a game tick, every drop of its own (`acid_throw`; `MAX_ACID` 12), the hit 1800 high, the end
on the floor of its spider (Leon's for wall / ceiling spiders). The meeting on the ceiling (state 11, `0x8010eb4c`: another spider on a wall within 2500 when it would go down; anim 2, a turn of 0 or ±`0x40` a frame taken once toward it, 60 frames on, then decide) is `SP_MEET`, a spider coming
down onto a wall is put on its box's face. Also fixed:
the spider's turn (5) and charge (7) counted as a zombie on the ground (`ST_DOWN` /
`ST_LYING`), so high shots passed over it and Leon could walk through it.

**Hits** (routine 2, table `0x801133b0` by weapon):

| Weapon | Code | What |
|---|---|---|
| knife, handguns, bowgun, 19 | `0x8010fc9c` by surface | floor and ceiling (`0x8010fcd8`): anim 1, then 9 when stabbed or shot within 3000, else 1, 9 or 5 (`0x80113410`); wall: climbs |
| 4, 15, 18 (rapid fire) | `0x80110690` | blood at part 0, 1, 2 or 19 and at a leg; three zone counters of 6 (`+0x151`), one below 0: a leg goes; then as above |
| 5–8, 17 (magnums, shotguns, rocket) | `0x8010ff60` | a leg goes, anim 1, state 9; on wall / ceiling an odd variant also drops one or two small ones, an even one falls |
| 9 / 10 / 14 | `0x80110784` / `0x80110868` / `0x80110a94` | like 5–8 with flames / five flames / like 5–8 with sparks, no leg |
| 11 (acid) | `0x80110930` | a leg goes, smoke |
| 16 (flamethrower) | `0x80110afc` | five flames every 30 frames; does not stop it |

**A leg goes** (`FUN_80112b48`): one of eight at random, if it is there and more than two are left
(`+0x220` mask, `+0x221` count); its parts 3 + 2r and 4 + 2r burst (bits `0x4a`, colour `2f2f2f`: behind
it at 600, 100 less a frame, up 120, 10 less a frame). The acid (`0x80110930`) makes only the lower half
drop (bits `0x1062`, from `0x801109dc`: 100 a frame behind it, 30 faster down each); that is `3f1f10`, the upper half
stays, smoking, in `4f2f10`. The abdomen bursts straight up (`0x80111814`: 240, 15 less a frame).
**DS:** `spider_burst_part`, `spider_acid_leg`, `spider_drop_part`.

**Death** (routine 3, table `0x80113440`): anim 12 (206 keys), dead from key 180 (`0x80110cb4`).
From the ceiling (`0x80110e9c`) and off a wall (`0x8011118c`) as above; in water a splash and
sound 6. The heavy weapons (`0x80111454`) burst the abdomen (part 19, `0x80111814`), 6–9 small ones
come out, dead from key 12. Fire (9, 10, 16) and acid, sparks: flames, smoke, its colours down to
`0x202f2f` / `0x101f3f` / `0x3f3f3f`. **Dead** (routine 7, `0x80111c7c`): anim 13 every 30–61 frames,
a pool (`0xbf10bf`, 90 frames, 8 a frame); in water it dips and bobs 70 below the surface
(`0x80111e9c`). Not killed on the floor by a heavy weapon or by acid it lies with **1 HP**
(`+0x224`): shot again, aimed down, it bursts open (`0x801113c4`, 1–4 small ones, heavy
`0x8011177c` 6–9).

**The small ones** (`0x26`, overlay at `0x80100000`, 1 HP): `FUN_80112c90` copies the one the room has
set (variant 0, never seen, `FUN_8001a8b0`) - on disc 1 only room 201 has one - up to 17 in all.
States (`0x8010107c`): 1 crawl `0x801002f4` (pauses of up to 63 frames, then up to 78 at 90–153,
turning 64 to him or one time in four away, shaking ±120, never into water), 2 fall `0x80100724`,
3 leap `0x8010085c` (within 2000, ±`0x100`, 30–60 frames apart: 90–153 on, 300 up; 1 HP that never
kills, a light hurt, bounces off), 4 swim `0x801009c0` (450 frames, then it is gone). Who walks or
runs within 500 treads on it (`0x801003cc`). Dead it is gone at once, but on the floor its shadow stays
as a stain: `0x80100c60` colours it `bf 10 bf` (green) and `0x8001adc4` does not free it. One that dies in
the air leaves none (flag `0x400`), one in the water sinks turning, without blood or sound (`0x80100d1c`, `SPL_SINK`).
**DS:** `spiderling_stain`.

**DS:** `spider_common`, `spider_shot`, `spider_dies`, `spider_dying`, `spider_dead`,
`spider_effect` (table `0x8011351c`), `spider_brood`, `spiderling_*`. Not ported: the fall of an even
variant shot by a heavy weapon (`0x80110134`, `0x80110494`: no room of disc 1 sets one). A
small one that crawls over an edge falls (`0x801006f4`, `SPL_DROP`). Assumed: one zone counter instead of three.

## 6. Mr. X (type `0x2a`)

Overlay slot 0, main table `0x80104c98`, states `0x80104cb4` (checks) and `0x80104d00`
(actions); init `0x80101324`. **The init swaps his first two animation sets** (`0x80101354`, not
for variant 7): all move numbers below count in the *second* set of the file.

- **Walk:** mode 1 (`0x80101d6c`, move 1, turns `0x30`); from `0x157d` on (`0x1965` in class 1)
  mode 2 (`0x80101ee4`, move 8, long steps, turns `0x20`) until closer than `0xed7`. He never
  stands still by himself.
- **What he does** (`FUN_8010197c`, every step of both; *a* = the angle to Leon, *d* the distance;
  not while Leon lies thrown by him or is dead), the first that holds:
  1. a wall 700 behind Leon, HP < 71, |a| < `0x2aa`, d < 2000 → mode 6;
  2. HP < 51, |a| < `0x2aa`, d < 2200, `+0x22d` = 0 → mode 3;
  3. a punch less than 35 frames ago (`+0x22a`), `+0x22c` = 0, same angle and distance → mode 6;
  4. no punch lately: d < 2200 and |a| < 800 (over 35, or d < 1600; HP < 41: d < 2000, |a| < 500)
     → mode 4 / 5 by the side, else he turns `0x20` to Leon;
  5. mode 1, not class 1, HP ≥ 81, `+0x22b` = 0, d 3201–3699, |a| < 200, 1 in 32 → mode 8.

| Mode | Move, part, keys | Reach | Damage | Leon |
|---|---|---|---|---|
| 3 `0x8010204c` both fists | 2, 12, 56–59 | 850 | 50 | thrown; killed: the end below. Broken off before key 52 when he is off by `0x352` or beyond `0x1068` (`+0x22d` = 30) |
| 4 `0x801022cc` / 5 `0x80102444` punch | 6, 12 / 7, 15, 5–14 | the sector the hand sweeps ±600 (`FUN_801003dc`) | 20 | thrown; `+0x22a` = 35 |
| 6 `0x801025b0` swing | 12, 12, 47–50 | 550 | 40 | ordinary hurt; `+0x22c` = 50 |
| 7 `0x80102790` | 15, 15, 14–19 | 950 | 10 | never entered: no code writes `0x701` |
| 8 `0x801029d4` backhand | 3, 12, 21–25 | 750 | 30 | thrown; `+0x22b` = 200 |

- **Thrown** (`FUN_80100784`): from behind when the hand comes from there (its place a frame ago);
  Leon turned once by up to 512 to face him or away. Moves: player-control.md.
- **The end** (mode 16, `0x80103844`; Leon's side `0x80103c18`): he goes on with move 2 for 7 frames
  drawing Leon to (2000, 270) before him (1600, 300 when they look the same way), move 12 from key 9
  (blood at key 50), at key 63 move 13, looping 116–149. Leon: move 3 of the third set (from key 6 at
  half speed: the display buffer's number), at key 26 move 0 from key 16, 36 frames, move 5 to key 12.
- **HP** 20000 + `0x80104660` (EASY `0x80104674`: 180, 340, 220, 240, 175, 240, 310, 240, 310, 300):
  class (status `0x300`) 1–3 → entries 0–2, class 0 → 20250; rooms 117, 10D, 507, 109, 20D (made
  class 1), 20C, 602 (class 2) → entries 3–9.

**DS:** `ty_decide`, `ty_attack`, `ty_reaches`, `ty_finish`, `ty_life`.

**Round a wall** (`ty_turn`): while he walks (modes 1 / 2) and faces within `0x50` of the side of the
box he touched in the last tick (`obj+0x114`, side `FUN_8004c8b8`), `obj+0x158` counts; under 16
another way sets it to 0. From 61 he turns 32 a tick more, away from the box's middle
(`FUN_8010110c`), on top of the 48 / 32 to his goal, until 93 (long steps: one tick, limit 49).

**Hits** (routine 2 `0x80103f30`, observed November 2026): the kind (`obj+0x1d2`) comes from
`FUN_80103eb8`: HP under 20000 → 3, else a draw (`FUN_80100630(4, …)`) → 4 (nothing), else
1 with status `0x20` in `obj+0x1d0`, else 0. Handlers (table `0x80104d48`): 0 and 1
(`0x80103fbc` / `0x80104078`) flinch with move 4 or 5 (a random bit) / 9, turning to Leon;
3 (`0x801040e8`) goes down - `FUN_800188ac` sets his set flag (room 10D: the scripts then drop an item), move 10, `obj+0x10e |= 0x4000`, `obj[0] |= 2` - and lies until
the room script sets member `0x17` (`obj+0x1d4`), then gets up with move 11 (waiting for it
again). Routine 3 (`0x80104274`) is his death in the scenes. Start HP 20000 + table
`0x80104660` (EASY `0x80104674`): 250, 450, 300, 300, 220, 300, 400, 300, 400, 350 by the
room's case. **DS:** `tyrant_shot`, `TY_FLINCH` / `TY_DOWN` / `TY_RISE`; the draw is taken as
1 in 4.

**Held** (status `0x4000`): the init (`0x80101324`) starts him in state 9 + variant (table
`0x80104c90`: 9 ... 17). Variant 6 (rooms 20C, 20D; state 15, `0x8010372c`) clears member
`0x17`, waits for the script to set it to 1, then plays move 16 without room collision
(`obj[0] |= 8`) - he breaks in through the wall - and walks on with the hold cleared.
Variant 4 (604's scene, state 13, `0x80103050`, steps table `0x8010009c`) is driven by
member `0x17` = 1 … 8, free of collision (`obj[0] |= 0xa`): he waits at y −25000; 1: his
own move 14 from key 51 while he drops 1000 a frame to −18000, to its end; 2 / 3: his own
moves 1 and 9; 4: the room's move 1 (`FUN_8001581c` / `FUN_800289d4` with the room set
`obj+0x190`); 5: turns round, room move 1, his own move 8; 6: room move 2; 7: room move 3;
8: turns round, room move 4, then room move 0. **DS:** `TY_BREAK_IN`, `TY_SCENE`
(`tyrant_scene`); the play rates (256 / 1024 / 4096) are taken as one key a frame.

## 7. Zombie arms (type `0x2d`)

Room 205 sets ten of them (slots 0–9, so the DS keeps eleven slots: 0–9 and the partner).
The room script parks them (status `0x80`) and lets them out from the camera events 3–6.
Code: CDEMD0.EMS sector `0x9af`, size `0x149c`, at `0x80100000`.

- **Model:** one model, two arms: parts 1–7 and 8–14 (table `0x80101387`). Spawn variant
  bit 0 picks the arm; the other one's parts are never drawn (`0x801000f8`). The hand is part
  3 / 10 (`0x8010138a + variant * 7`): reach checks measure from it. HP 250, any hit sends the
  arm back (routine 2 `0x80100f30`, routine 3 `0x80100fc0`: blood at the arm, HP back to 250).
- **Modes** (obj+5, check table `0x801013c0`, action table `0x801013e0`):

| Mode | Check / action | What it does |
|---|---|---|
| 0 hidden | `0x8010050c` / `0x80100674` | 400 back inside the wall, waits `rand & 15` ticks; Leon < 2500 in the front half → out at once (mode 1); Leon < 3000 within ±`0x2f8` → slides out (anim 0, +50 per tick up to key 10). Sound 4, at most every 60 ticks. |
| 1 wave | `0x801007a8` / `0x80100830` | anim 1 or 2, `rand & 31 + 60` ticks, turns `0x20` toward Leon but at most ±`0x180` from its set direction; hand < 900 from Leon → mode 3; time up → mode 5. |
| 3 reach | `0x801009a0` / `0x80100a90` | anim 3, turns `0x30`; from key 5 hand < 600 and no cooldown: holds him (mode 4), or joins the arm that already does (mode 6). End → mode 5. |
| 4 hold | `0x80100b68` | anim 5; Leon (player routine 5, `0x801011fc`) plays set 2 anim 0 facing the arm (turned round if it got him from behind). Counter 150, −1 per tick and −2 per key pressed; then he plays set 2 anim 1 and is free, 120 ticks no new hold (`0x800c77f0`). **No damage.** |
| 5 retract | `0x80100d34` | anim 4, sound 6, back 30 per tick; then hidden for good (mode 7 has no code). |
| 6 join | `0x80100e40` | anim 5 until the hold ends, then mode 1. |

## 8. Giant moth (type `0x3a`) and larvae (`0x3b`)

Room 613: the moth (slot 1, variant `0x10`: on the wall) and six larvae (variant 8). Their set
flags (`sce_em_set` byte 9: `0x10`, `0x21`–`0x25`, `0x2e`, array 7 in stage 6) tell the room
script when all are dead (function 3 checks them before it lets Leon go on). Room 614 has one
larva spawner (variant `0x6002`).

**Moth** (CDEMD0.EMS sector `0xeed`, size `0x4d28`; routines `0x80104a3c`: init `0x801001ac`,
1 AI `0x801003d8`, 2 hit `0x80102814`, 3 death `0x80103644`, 7 `0x80103dbc`). HP 250 (200 with
`0x800c77b4 & 0x20`). It lives mostly on the floor (`obj+0x220` = in the air; `obj+0x221` bit 0
= has its wings). Flight is ballistic: `FUN_80014cf0` adds the vertical speed `obj+0x146` to y
every frame, gravity `obj+0x158` per flight class (`obj+0x222`, table `0x80104ab0`: forward 500 /
360 / 180 / 10, the take-off ends below -140 / -340 / -320 / -200, gravity 10 / 30 / 40 / 40).
Flying height `0x30f` over the floor. AI modes (obj+5 of routine 1, table `0x80104a5c`):

| Mode | Code | What it does | DS |
|---|---|---|---|
| 0 | `0x801004a0` | anim 0, 30–61 frames (20 after a hit on the floor, `obj+0x243`) | `MO_IDLE` |
| 1 | `0x80100558` | target over 6000 or cooling down (`obj+0x22c`): class 0 (over 10000) / 1, rams (`0x22b`); 5 or 4 alternately (`0x80104a90`), 9 without wings. Within: class 2, clings (`0x22a`); 4, with wings 8 one time in eight (`0x80104a98`) | `MO_DECIDE` |
| 2 | `0x80100738` | steps `0x80104aa0`: take-off (vertical speed −20 a frame more, y += −0x36 + speed/16), the arc (gravity; ram and cling checks), landing (y = floor, −80 bounce, sound 7, slowing 10 a frame), 15–30 frames, then 1 (9 when Leon is dead). Reached from the hits only | `MO_FALL` steps |
| 3 | `0x80100c50` | `0x80104ae0`: onto Leon (anim 9, (distance − 1000, 500 from behind) / 26 a frame, turning 0x18; rises 0x37 a frame without wings), holds (anim 10: 20 − key presses, every 4 frames 3 HP and its own 20 − 3, y ±0x20, dust at part 12 / 9 one time in eight), lets go (backwards 100, falling 40 → 500, spinning 0x80; on the floor sound 7, with wings 1 and 120 frames no clinging, else 30 frames then 1 and 60) | `MO_CLING` |
| 4 | `0x8010117c` | anim 3 / 0 in bouts of 15–30, turning 0x30 to Leon (away when he is dead), up to 60 frames or facing him: 11 (9 without wings or Leon dead); without wings it clings within reach | `MO_TURN` |
| 5 | `0x801014d8` / `FUN_801013ec` | anim 2 along the zone path (turn 0x10), 50 a frame (75 without wings, halved on some keys) for half the distance; then 11 - class 0 over 10000 or class 1 over 6000: 1; class 1 within: clings, no ram; the class + 1 | `MO_WALK` |
| 6 | `0x80101674` | turns (0x30 a frame, wobbling) to the quarter direction nearest the way away from Leon, then 11 allowed to land on a wall (`0x228`), class 1 | `MO_AWAY` |
| 7 | `0x80101808` / `0x80104af0` | on a wall: anim 5, then 8 (the model pitched −0x400), rests 135–165 frames (`0x80104afc`) or until hit (`0x227`), then backwards 70, spinning ±0x40, falling 10 → 500; on the floor mode 0 | `MO_WALL` |
| 8 | `0x80101b9c` | rises 0x6f a frame to its height, six bouts of 15 frames fluttering ±8 (sound 5 at 15 and 7); from the second on spores every frame (`FUN_801048d4`: entry 5 of `0x80104c44` = room effect `0x20`, around its frame (0x400 − 16r, y − 50..300, 16r − 0x600)); down again 0x6f a frame, 1 | `MO_SPORE` |
| 9 | `0x80101e04` | crawls the zone path (anim 3, turn 0x18, 75 a frame) for distance / 75 frames, pausing 15–46 frames every 31–46 (or until Leon is within 3000); then 4. Clings within reach unless another moth holds Leon (`0x800c77f0 & 0x20`) | `MO_CRAWL` |
| 10 | `0x801020f0` / `0x80104b04` | variant `0x10` on the wall; leaves as in 7 when the room script sets member `0x17` or it is hit | `MO_PERCH` |
| 11 | `0x80102220` / `0x80104b10` | take-off, then a glide (`0x80102298`): rises until it stops, falls to half that height, the gravity turns round (it levels out) and then holds; lands within `0xc3` of the floor | `MO_GLIDE` |
| 12 | `0x801026fc` | walks off (50 a frame) for 450 frames or until Leon is within 1700 | `MO_FLEE` |

**Ram** (`FUN_801044f4`, in the arcs while `0x22b`, once a flight): Leon within 1850 and ±`0x180`
(`FUN_80104448`): sound 4, 20 damage (`FUN_8003cf38` / the partner `FUN_8006139c`), thrown
(`FUN_80104614`: routine 2, state 2 + side), it veers ±`0x80`. **Rest**: at two thirds and one
third of its HP (`0x801029dc`, count `0x22d` = 2; a hit on the wall too) `0x227` is set and
`0x801006f4` sends it to 6. **Hits** (routine 2, table `0x80104b1c` by `obj+5` = the weapon id;
the partner's shots are 3): knife, handguns, Colt, SMG (`0x80102850` / `0x80102d20`) - an effect,
sound 3, the AI goes on; magnums, shotguns, bowgun (`0x80102a80`) - in the air knocked down
(`0x80102c3c`: turned away from Leon by 0x100, gravity 40, the arc, landing, a pause), on the
floor a short rest. The table goes on past 15 by item id: 16 the flamethrower (`0x801033e4`),
17 the rocket launcher and 9 the grenade rounds (`0x80102d84`: an effect, `FUN_8010468c(obj,
0, 7)`, then the heavy weapons' knock-down), 11 the acid rounds (`0x80103284`: two effects,
the same knock-down), 10 the flame rounds (`0x80102e28`: 15 off the wings, with wings it
burns), 14 the Spark Shot (`0x80103350`). **The wings** have their own health (`obj+0x22f`,
30 at the init `0x80100358`): each flamethrower hit (`0x80103478`) takes 6. While they last
(or once they are gone) it is a light hit (`0x80102850`, an effect every 15 frames,
`obj+0x232`). When it reaches 0 with wings, it is unhittable for a moment, sound 3, and
knocked down: on the floor it burns there (`0x80103060`: anim 0, parts 3–6 shrunk by 128 a
frame from 4095 to 1024), the wings burn off (`obj+0x221` = 0) and the AI goes on (routine 1
state 1); in the air it falls (`0x80102c3c`) and burns where it lands; on a wall step 3.
**Death** (routine 3, `0x80104bcc`): sound 6, the fall in the air, anim 7 on the floor, routine 7;
the heavy weapons burst parts (`0x8010384c`). **DS**: `moth_tick`, `moth_shot` (the rocket
launcher knocks it down, the flamethrower burns the wings off after their 30 HP, then it
crawls). **Wobble and pitch:** in modes 4, 5, 6 and 9 its x turn (`obj+0x74`) follows table
`0x80104ad0` (0, 12, 24, 12, 0, −12, −24, −12) by a tick counter (mode 4 `obj+0x158 & 7`,
5 and 9 `(obj+0x158 & 0xe) / 2`, 6 `obj+0x16b`), 0 in the others; on a wall, with anim 8,
its z turn (`obj+0x78`) is −`0x400` (mode 7 adds it at `0x801018f4`, mode 10 sets it at
`0x8010218c`), and leaving the wall turns it back by 128 a frame (`0x80101a58`); the death
clears it (`0x80103750`). DS: `roll` / `tilt` the same. **Burnt wings:** its MD1 has 17
meshes for 13 parts; 13–16 are the burnt wings. When they burn (`0x80103060`) parts 3–6 are
scaled (part+140..144, flag `0x400`) from 4095 down 128 a frame; below 1025 their mesh data
(part+8..+20) and colour (+112) are copied from parts 13–16 and the flag is cleared: full
size, the stumps. DS: `em2ds.py` keeps meshes 13–16 of type `0x3a` as roots of their own
(not drawn); `mo_wing_scale` shrinks parts 3–6 (their own mesh), then `mo_stumps` draws
13–16 in their place, after the fall (`mo_burning`, `MO_BURN`). (A model converted before this
has no stumps: the wings come back.)

**Its effects.** `0x8010468c(obj, part, kind)`: from the part's middle towards Leon;
`0x801047b8(obj, kind, point)`: from one of 18 points in a part's frame (`0x80104c98`) along its
facing, with kind | `0x80` on the floor under it. Kinds `0x80104c44` (id, sub, size); by the
weapon `0x80104b6b`, its point `0x80104b7f` (12 = 300 over part 0, else part 0 itself):
- **Dust** (`0x801008ac`: room effect `0x21` at six points of the wings): the take-off, the
  landing and rising to spread spores. The spores are effect `0x20` at size `0x2800`.
- **Hits:** the light weapons one effect (SMG and gatling gun a second at part 0 or 1), the
  grenade and the rocket kind 7, acid two of kind 8, the flamethrower flames (kind 3) at the
  wings every 15 ticks. Sound 3 only when the weapon changed or its lock ran out (`obj+0x23b`).
  A heavy hit on the floor has no effect: the wings beat for 12 ticks (`0x8010416c`: parts 3–6
  turned about x between −256 and 768, 512 a tick, over the animation; also while they burn).
- **Smoke** (`obj+0x233`, `0x801000c0`): 20 ticks after the Spark Shot, 45 when it dies of it.
- **On Leon:** blood (kind 2) at part 12 or 9 one tick in eight (`0x80104aec`).
- **Death:** heavy weapons (`0x8010384c`) burst part 2 (part flag 8, section 11: up 20, colour
  10 10 10, scale 3072; the grenade only from near) with two effects at each of the points 14–17;
  the grenade, the rocket and fire darken the whole body; acid (`0x80103b2c`) also melts part 1
  (part flag `0x10`: `0x8002cf24` draws every triangle's first corner down on the floor).
- **Its blood** (`0x80103e14`, after the fall): the shadow (2000 x 1400) turns af 4f af - green
  on the floor - and grows 10 / 14 a tick for 90 ticks.
**DS:** `moth_effect`, `moth_effect_at`, `moth_dust`, `moth_beat`. The tints 40 20 50 and
30 10 40 are a plain darkening, the melting part 1 (acid: Claire's) is not drawn.

**Larvae** (sector `0xf31`, size `0x14a6`). HP 1. Mode by `variant & 15` (`0x80101418`):
0 crawl (speed 2, turns 2 toward Leon every 4 ticks, spits when Leon < 1800 within ±`0x100`,
one at a time for 90 ticks: the spit is effect `0x2b` (`FUN_8001bc10(0x2b001000)`, sound 0)
whose parts (rooms 613 / 614) all run effect handler 2: no hit, it hurts nobody), 1 falls from the ceiling (+40 a tick up to 600, sound 1), 2 / 7 spawners
(below), 3–6 sit on walls, 8 crawls in circles (turn ±2 a tick, reversed every 2048 ticks).
Killed (`0x80100ebc`): an effect by the weapon (`0x8010145f` → `0x80101488`: blood 0:9, fire 5:4,
acid 4:`0xf`), it flattens (y scale − `0x200` a tick, 8 ticks) while its shadow (500 x 200) turns
into its pool (af 4f af, + 16 / 32 a tick); after 1–45 ticks by the weapon (`0x80101473`) both
shrink away, 128 and 12 / 4 a tick (`0x8010104c`). The parts are tinted meanwhile (part flag
`0x80`, `0x80028844`: the second corner 00 40 00, the third half way to 10 10 10; **DS:** a plain
darkening). DS: `flat`, `larva_shot`.

**Spawners** (invisible; room 614 slot 0, variant `0x6002`; the room script sets member `0x17`
by its variable `0x1a`): mode 2 (`0x801009a8`, steps `0x80101440`) waits for the member, then
counts down 269–300 frames (10 more a frame while Leon walks, `0x800c77f8` = `0x101` / `0x301`,
15 while he runs, `0x201`); at 0 or with Leon dead, one time in two (`0x5335`) a batch of 2
(5 one time in four, `0x990`) at Leon's place. Mode 4 (`0x80100e20`, variant 7) releases 5 at
its own place each time the member is set (and clears it). A batch (`0x80100b50`): larvae of
variant `0x6001` at the place ±112 and the spawner's height, one a frame, after some a pause
of 1–2 frames (`0x8010144c`); only while the room has fewer larvae than `0x80101424`[moths] =
24 / 20 / 13 (counted every 15 frames, `FUN_80100c88`). **DS**: `larva_spawner`,
`larva_release`.

## 9. Enemies stay dead (set flag)

`scd_op_44` (`0x800534c8`) skips an `sce_em_set` whose byte 9 is not `0xff` when that bit is
set in array 6 (`0x800cc478`, stages 1–3) or array 7 (`0x800cc498`, stages 4–7, or with
system flag 1:6); the enemy keeps the bit in obj+0x1ce and sets it when it dies. The DS
version: `script.c` checks and passes array/bit in the upper bits of the spawn flags,
`enemy.c` sets the flag when the enemy's HP drops below 0.

## 10. NORMAL / EASY

`COMMON/BIN/TITLE.BIN` asks NORMAL / EASY after NEW GAME and sets `0x800c77b4 |= 0x20000`, plus
bit `0x20` (flag 0:`0x1a`) for EASY. Only enemy overlays read that bit: they take their HP
from a second table. Items and Leon are the same.

| Type | Normal | Easy |
|---|---|---|
| zombie `0x10`-`0x1f` | `0x8010c494` (50–128), +15 while fewer than 4 objects are active (`0x800c77ef`) | `0x8010c4b4` (28–100), no +15 |
| dog `0x20` | `0x801051d4` (69–129) | `0x801051f4` (40–92) |
| licker `0x22` | `0x80107124` (85–125), −10 after flag 4:`0xa4` | `0x80107144` (72–111), −20 |
| licker `0x24` | `0x80105860` (87–126), −30 after flag 4:`0xa4` | `0x80105840` (100–140), −40 |
| spider `0x25` | `0x801061cc` (99–129) | `0x801061ec` (49–99) |
| Mr. X `0x2a` | 20000 + `0x80104660`[case] | 20000 + `0x80104674`[case] (`ty_life`) |
| moth `0x3a` | 250 | 200 |
| alligator, plants, G (`0x23`, `0x2b`, `0x2e`, `0x31`, `0x33`, `0x34`, `0x39`) | own tables | own tables (`easy()`) |

## 11. Ivy (types `0x2e` / `0x39`) and its vines (`0x2f`)

Ivy: rooms 110, 205, 207, 60B, 60E, 610; the rooms' own vines also in 60A. Code: CDEMD0.EMS
(sector of `0x2e`; the vines' overlay is `0x2f`'s), init `0x80100158`, routine 1 `0x80100660`,
modes `0x80105640`. `0x39` runs the same code; only its palette and its acid's (row 1) differ.

- **HP:** `0x80105568` (easy `0x80105588`) + `rand & 3`; after flag 4:`0xa4` 50 less (easy 20).
- **Start mode** by `variant & 15` (`0x80105638`: 0, 1, 0, 0, 8, 8, 9, 11; 8 and 9
  are in no room - 60E's variant 6 stands in a function nothing calls). Variant 7 (room
  60B) is mode 11 (`0x80102f64`, steps `0x801056c0`): anim 12 held among the plants until flag
  4:`0x5f` (`FUN_8007282c(0x800cc450, 0x5f)`, which 60B's script sets), then anim 12 played through
  as it rises, then still (`0x7f0000`) until the script sets member `0x17`: mode 1, the status
  bits cleared. **DS**: `IV_PLANTED`.
- **Its vines** (`0x2f` with variant 0–31): the init makes 4 (3 with variant bit `0x10`) from one of
  the sets at `0x801055b8` and hangs them on parts of its body (`obj+0x1b4`). Their modes while it
  lives: 0–2 hang (each from another key), 3 the lash (`0x80100744`, 5 damage) with Leon beside
  it for 90 ticks, 4 spread and then round him while it holds him, 5 and 6 twitch (hit; dying), 7
  laid on the ground (planted). Ivy's modes send them commands; else `0x80104dfc` picks.
  When it dies (their routine 2): 0 (`0x80100ed4`) they sink to the floor with it - one of them (the
  lasher) lashes on from there at whoever comes within 1000, twice at the most (2,
  `0x8010120c`) -, 4 (`0x8010170c`) burn and shrink, 5 (`0x80101894`) are torn off.
  **DS:** `ivy_vines[]`, no enemy slots of their own: `ivy_vines_make` / `_tick` / `_draw`,
  `ivy_command`, `ivy_death_command`, `vine_live`, `vine_fallen`. They are 96 vertices each and
  are left out one by one when the frame is full (two Ivies with 8 vines: 5436 of 5900).
- **The room's vines** (`0x2f` init `0x8010012c`; variant low byte 0: a chain, 1–31: Ivy's,
  from `0x20` on the room's - room 60A has five `0x2020`, 60E six `0x2021`): turned up
  `0x400` (`obj+0x74`), facing `0x800` but `0x2021`; mode 9 (`0x80100c54`, routine 1
  `0x801003c0`, table `0x80102268` by `obj+5`). Step 0 (`0x80100ce4`): anim 1 or 2 (from key
  `rand & 15` at first), again when it ends; not `0x2021`, its pause `obj+0x222` over and
  Leon within 2000 (`obj+0x1f0`): step 1 (`0x80100dd8`): anim 4 turned to `0x400`, its hit
  latch `obj+0x229` cleared; on the keys with frame flag `0x20000` (3–14 of anim 4) one hit
  a swing (`0x80101f64`, damage 1); at its end step 0, the pause 30–45, turned to `0x800`.
  The hit (`0x80101dbc`): parts 1 and 2 within 700 of Leon (x and z, `FUN_80015174`), the
  same floor (`obj+0x106` = −y / 1800), him not unhittable: `FUN_8003cf38(dmg, 1)`, which
  never kills, hurt from the front or behind (`0x80101fdc`), sound 0; then the
  partner while she follows. The same hit with 5 in modes 3 (`0x80100744`) and of the
  routine-2 table (`0x80101404`), Ivy's own vines. Member `0x17` = 1 or `0x800c77f0 & 0x10`:
  routine 3 state `0x0a` (`0x80101964`, table `0x801022c0` by `obj+5`; state 10 `0x80101a54`)
  - it burns away: anim 5 or 6 (key `rand & 7`), facing `0x800`, sound 8 unless another
  vine burns already (`0x800c77f0 | 0x10` makes the others follow); every 12 frames
  (`obj+0x158`) effect 5 sub 6 from parts 0–2 (`0x801020bc`, table `0x80102310`: size
  `0x1000` while `obj+0x176` > 2048, then `0x800`); `obj+0x176` falls 32 a frame from 4096
  and the parts' colour (part+112) darkens by 1 a frame (`0x80102048`); below 0 routine 7,
  variant | `0x4000`. **DS:** `IV_SWAY` with `vine_hit` and `IV_BURN`; the turn up is
  `roll` (drawn before the facing like the PS1's x turn, and `bone_point` turns the parts
  by it): room 60A's vines stand out of the wall at z −17850 about head high, 800–1600 into
  the room (without it they hung to the floor). The darkening: `game_light_dim` scales the
  next `game_light_character` (lights, diffuse, emission) by `obj+0x176` / 4096 - from the
  PS1's neutral 128 down 1 a frame, black when it is gone. Not the partner.
- **Two fronts** (`obj+0x231`): animations 0–12 lean one way, 13–25 the other, and everything
  that looks at an angle adds `0x800` with it. The end of mode 2 flips it - nothing else.
- **Modes** (`0x80105640`), anims + 13 on the second front:

| Mode | Code | What |
|---|---|---|
| 0 | `0x801007e4` | waits (anim 0) until Leon is within 10000 |
| 1 | `0x801009d8` | walks (anim 1, root motion), turning 6 a tick to the zone path; after 90 ticks with Leon within 1500 it stands 90 ticks and only turns; not moved for 120 ticks: mode 3 |
| 2 | `0x80101148` | leans over (anim 7) when Leon is within 3000 and ±`0x200` of its back, 60 ticks apart; flips the front; with Leon running 6 in 16 straight to the short spit (`obj+0x23e`) |
| 3 | `0x80101464` | turns away for `0x400` at 6 a tick, walking |
| 4 | `0x80101590` | swipe (anim 2): 15 on keys 55–62 (parts 21, 23 / 15, 17 within 800–1000, `0x801055a8`); a wall within 40 of part 17 / 23 on keys 55–79: anim 6, thrown back |
| 5 | `0x801019b4` | opens its petals (32 a tick), spits (anim 0), closes them; for good open: spits at key 16 |
| 6 | `0x80101d18` | bites his head off (anim 10; player routine 6) |
| 7 | `0x80102348` | at half its HP the petals open for good, 8 a tick |
| 10 | `0x80102958` | the hold (player routine 5): draws him in within 7 + 31 ticks (anims 8, 9), after 45 ticks three spurts of acid and 20 damage, 25 ticks later once more, then lets go (anim 11); 30 key presses free him |
| 11 | `0x80102f64` | planted (above) |

- **The choice** (`0x80100d94`): the hold when part 11 is within 1500 of Leon in front; the swipe
  within 4000 and ±`0x100` when no other Ivy swipes (`0x800c77f0 & 0x40`) and he is not running;
  the spit at 4001–9000; the head bite within 2700 only for a Leon a hit has left at 0 HP
  (`0x800c77f0 & 0x20`: `FUN_8003cf38`'s hits that spare him once), and only on the first front -
  also out of the hold. Pauses after each from `0x80105670` (15, 30, 60, 45 and more).
- **The spit** (`0x801019f0`): at the keyframe with bit `0x10000` effect `0x1d000c00 |
  obj+0x224 << 16` from part 11 along its facing and the part's turn. It flies like the spiders'
  (section 5): sub 0 150 on, 80 up, +10 down a frame - from 2400 up it comes down 4000–6000 away;
  sub 1 (75 / 0, the short one of mode 2) 800–1600 away. 20 damage within 800 (effect handler 32,
  `0x8001fa94`).
- **Its body** (`obj+0x94`): the cylinder of radius 700 that walls, Leon and the others meet stands
  800 before its place (behind it on the second front). In the swipe and the turn it stays where
  it is while the root sways about it; reset when mode 1 begins.
- **Its neck**: part 9 follows Leon up to 512, 12 a tick (`0x80017738`). **The petals**: parts 11–13.
- **Hit** (routine 2, `0x801056c4` by weapon): costs it one tick, the vines beat about. The
  rocket's stagger (anims 3 / 4) is never seen: 300 damage always kill it.
- **Death** (`0x80105718` by weapon id): anim 12 with its root motion. The vines fall with it, but: the
  grenade (`0x09`) tears those of one side off, or none; the rocket (`0x11`, `0x13`) all; the
  acid round (`0x0b`) burns them all and darkens it at once; flame round (`0x0a`), Spark Shot (`0x0e`)
  and flamethrower (`0x10`) let it wither.
- **Limbs torn off** (`0x80103ae0(obj, first part, end)`): shot dead with a magnum or a shotgun
  (5-8, `0x80103b78`) from near (6 and 8 from any distance) it loses the lower half of a leg
  (parts 6-8; aimed at the legs, `obj+0x1d2 % 3` = 0) or two petals (12, 13); the grenade and the
  rocket always do that (`0x80103d00`), the rocket one arm as well (`0x80104134`: 14-19 or 20-25).
  The parts burst (**part flag 8**, any enemy's: `0x800281e4` moves them, `0x8002c86c` /
  `0x8002cbbc` draw them): the turn stays, 30 ticks, speeds in part `+0x98` (direction) `+0x9a`
  (up, + `+0x9e` a tick) `+0x9c` (on, + `+0xa4`, not below 0), one colour without the lights
  (`+0x70`, here 10 40 10: dark green), each triangle off along the normal of its first corner:
  (normal >> 10) x table `0x800960ac` (30 .. 465; a second one up to 2790 for `+0xa0 & 0x8000`).
  Here 150 up, 10 down, 300 on, 100 slower. **DS:** `ivy_torn`, `burst_part`, `bursts_tick`,
  `bursts_draw` (12 at most; the part goes into `dark_parts`).
- **Hit and death effects:** parts by the zone (legs 3 / 7, else 10; grenade 5 / 11), any of 8
  (`0x80105714`) for the custom handgun, SMG and gatling gun, none for the knife.
- **DS:** `ivy_tick` (states `IV_*`), `ivy_choice`, `ivy_step` (the body), `ivy_petals`,
  `ivy_neck`, `ivy_effects`, `ivy_shot`. The partner is not hit by it or its vines. Host checks:
  `enemy_host` in room 60E with `SPARE=1` for the head bite. Not seen in the game yet.

## 12. Alligator (type `0x23`)

Room 40A (the sewer). Overlay at `0x80100000`: init `0x801004e0`, routine 1 `0x80100738`
(check table `0x80104490`, action table `0x801044b0`, mode *m* = entries *m*+1 / *m*+9),
hit routine `0x80101f84` (types by `FUN_80101e40`), death routine `0x80102bf8`.

- **HP** 25000 + 240 (`0x80104442`; easy `0x80104440`, also 240).
- **Start:** mode 0 waits for `obj+0x1d4` (member `0x17`), which the room script's function
  11 sets (`member_copy 10 17; calc or 1`). Then anim 6 (surfacing), z = −`0x52dc`, anim 3 and a
  quarter turn (`+0x400`). **The turns move it** (`FUN_80019c2c`: root motion, sideways too), some
  7000 units each: its lanes are z −24100, x −24300, z −900. What it went past the turning point
  is taken back by 6 a frame (`obj+0x21c` / `0x21e`).
- **The chase** (modes 1 / 2, anims 0 crawl / 1 lunge, root motion): at x < −`0x45d5`
  (mode 3: sound 4, anims 2 and 3, `+0x400`) and again at z > −`0x1c9b`; after the second
  turn mode 7 plays anim 0 to key `0x42` and mode 4 (`0x80100f2c`) eats Leon (HP −1, player
  routine 5): camera 7, it at x −`0x5a26`, Leon at (x + `0x2993`, −`0x393`), anim 4; from key 13
  anim 5 and move 1 of its third set for him (`0x80102cb8`, 120 keys, voice 2 at key 3) from one
  point; then anim 11 for good. (The other camera, 14, needs an item check the DS leaves out.)
- **Surfacing** also holds the camera and the controls' bars (flags 1:`0x17`, 1:`0x1b`): camera 0 from
  key 70 of anim 6, 1 from its end; free after the turn. Function 11 waits for 1:`0x1b` to clear.
- **The gas cylinder** (room object 1, `0x800c8118`): script function 10 lowers it (flags 5:00 and
  5:01, 4:`0x9b`); it hangs at z ≈ −9500. With 5:00 set and the cylinder `0x2199`–`0x2327` ahead
  (`0x80100938`), the alligator snaps at it, crawling on: `obj+0x226` 1 … 7 (`0x80101798`, every
  tick) bends parts 6 / 7 by (240, −320) in 13 ticks, (−140, −60) in and out over 6, (75, 100) over
  7; the cylinder is pushed along 8100 ahead, hangs on part 6 after the first (its matrix in the
  part's frame) and slides to x 1750, y −210 there. With 7 it goes on with it, lunges and all.
- **Hits** (`FUN_80101e40`): `obj+0x226` = 7 → type 1. HP below 25000 with `obj+0x218` bit `0x10`
  (past key `0x71` of the second turn) in camera 8 → type 2, scenario B 3. Else one hit in four:
  type 4, anim 10, then none for 120–183 ticks (`obj+0x22e`).
- **Type 1, the explosion** (`0x801020ec`): anim 9 at half speed (`0x800d76ca` = 4 VSyncs a frame).
  Seen from camera 6 / 13 with it at z < −13300, camera 5 shows it, Leon not drawn, and the old one
  comes back at the end. The cylinder goes back to the room where it is and bursts (six core effects
  3 sub `0x0f`, `0x80103240`; gone after 9 ticks); part 7, the upper jaw, bursts (`0x8010419c`) while it
  flies from Leon at 700, up 500, 70 a tick down (`0x80103534`); eight ticks of blood and scraps
  (`0x80103d38`); the picture trembles twice. It is pushed on (−500 + 40, 38 …) to x −25800 or z 600
  (200 a tick), turned to 160 past its lane, a little darker (`obj+0x176` 3678 → 3478 of 4096), and
  stays lying there: flag 5:`0x1e`, status `0x4000`.
- **Type 2, the escape** (`0x8010262c`): controls off (2:7), Leon not drawn, camera 9 - for which function
  11 swaps the channel's cameras (function 13). Hit in the turn (`obj+0x225`) it is put at (−20125,
  −904). Anim 7 backs out of the turn, then five lunges down the side channel, camera 8, status
  `0x4000`. Type 3 (`0x80102898`): camera 7 or 14, anim 8, and it lies there.
- **Touched on the way** (`FUN_801012d0`, from modes 1, 2, 3 and 7): when Leon's collision
  flag `0x800c77f4+0x0e` is set (he runs into its box, `obj+0x9a` = 600 to each side), he is
  not held or unhittable (`0x800c79c7`) and it holds nothing but the cylinder (`obj+0x226` 0
  or 7), `obj+0x224` = 1. `FUN_8010135c` (every tick, routine 1 `0x80100328`) bends its body:
  `obj+0x22a` (added to part 6's z turn, `obj+0x198 + 6 * 172 + 108`) by +40 and `obj+0x228`
  (part 7) by −200 over steps 2 / 3 (4 ticks each, eased in / out by `FUN_80101b80` /
  `FUN_80101c48`: a·t²/n² − a·(t−1)²/n²), back over steps 4 / 5 (3 ticks each). In steps 4 / 5
  a Leon still touching it is thrown (`FUN_8010154c`): player routine 5, state 2 (front) or 3
  (`FUN_800152b0`: facing the way it faces, from behind); turned toward the channel's axis
  by where it is (z ≥ −8999: `0x800`, from behind 0; else x ≥ −15599: 0, from behind
  `0x800`; else `0x400`, from behind `0xc00`) – `FUN_8001503c(leon, axis, 0x600)` turns
  `obj+0x76` once by `0x600` the shorter way, onto the axis when it is closer than that;
  `FUN_8003cf38(60)` (30 once it is hurt, `obj+0x218` bit `0x20`, set by a hit below 25000
  HP); blood on him (`0x80103c04`, effect `0x12000`, four ticks); the lunge waits 70 ticks
  again (`obj+0x238`). Mode 4 (it has him) clears the bend.
- **Its body:** the three cylinders of the table in section 19 (600 at 3000 ahead, 1450 at 450, 950 at
  1900). Nobody moves it (status 4), so Leon is put out of them, alive or dead (`alligator_push`),
  and his collision bits (`0x800c7802`, `FUN_8003316c`) are what "touched" above asks for
  (`alligator_touches`: within 100 of one). After its end in scenario B the
  middle one is a cylinder of 5500, 4800 to its side (`0x80102ad4`): one half of the channel is shut, the
  other (z -2700 to -1150) is free. Under water it is in nobody's way.
- **Blending:** each move has its own (third argument of `FUN_80019c2c`): crawl 32, lunge 4 (7 in the
  escape), first half of the turn 16, flinch 3, all others none (`blend_ticks`). Anim 7 starts with
  its root turned by 90°: eased in, it stood across the channel for a moment.
- **DS:** all of it (`alligator_*`, enemies/alligator.c; `game_object_hang`, `game_slow_motion`,
  `game_player_unseen`, main.c). At its steps the picture trembles (`0x801003f0`) and the moves' keys
  play their own sounds (`FUN_800159c8`; `alligator_keys`). The cylinder's polygons fly apart while it is
  there for its 9 ticks (`0x80034a34`, table `0x800960e8`; `game_object_burst`, main.c; seen in melonDS).

## 13. Birkin G2 (type `0x31`)

Room 509 (Leon A; with flag 1:1 the room sets `0x33` instead). Overlay `0x59c800` in CDEMD0.EMS,
init `0x801004c0`, routine 1 `0x801009b4` dispatches by `variant & 0x3f` (`0x80107a94`).

- **HP** 700 (easy 600). Variants 2 / 3: 5000 HP, puppets of the scenes (room 500).
- **Entrance** (mode 7, `0x80103aa0`): pose anim `0x13`; `obj+0x1d4` bit 1 (script member
  `0x17` = 1) → the rest of `0x13` (the shoulders heave), `0x14` (they burst, from frame 46 the new
  head grows out: part 3's height `0x200` to `0x1000`), `0x15`, `0x16` held for 45 frames (the eye on
  the arm, part 4, opens and looks), then played (parts 8, 6 and 7, the claws, grow from keys 16, 21
  and 41 on); then he sets bit 2 – the script waits for member `0x17` ≥ 2. On bit 4 (`member_set 17
  04`; the script puts him at y -5796) he leaps down, 200 a frame ahead and falling 30 faster each
  frame, with anim `0x0f`, and fights when that has ended.
- **Choice** (mode 1 check `0x80100c4c`, later ones over earlier ones): below 100 HP (or
  `obj+0x224` 0) variant 1, mode 6; within 1500 and ±`0x400`: mode 5; 2501–3399, ±`0x400`,
  no cooldown: mode 2, the lunge; within 2500, ±`0x4c8`, cooldown (`obj+0x21a`) under 10:
  mode 4, the claw that seizes him; while the cooldown runs, Leon running
  within 3400, ±`0x270`, 1 in 4: mode 8, the sweep; none with Leon held (`0x800c79c7`).
  With Leon below 60 HP an attack is held back up to two times (`obj+0x228` 1, 2; the third
  goes and clears it): mode 3 (`0x801019d4`, check `0x8010186c`) - anim `0x17` (blend
  `0x0f`: turning 32 a frame to Leon while `obj+0x14e` runs); at its end within 3400 mode 2,
  or 1 in 4 a feint (anim 6 up to key 18, then mode 1, cooldown 15); farther mode 1 (15). The
  check: below 100 the change; from key 11 Leon coming at it (his speed `obj+0x144` > 0 not
  turned away, or < 0 backing into it, `FUN_800152b0`) within 1500 and ±`0x400`: mode 4;
  outside ±`0x400` or 5001 away, from key 26: mode 1 (cooldown 10).
- **Too close** (mode 5, `0x80102878`, check `0x80102818`): backs off, anim 1 (2 in variant 1)
  played backwards for 40 frames, turning 32 a frame to Leon, half speed while `obj+0x14e` (the blend counter of the
  anim word's top byte, `0x1f`, counting down) is 21 or more - its first 11 frames; ±`0x400` and 2501 or
  more away: mode 1. At the end mode 1, but within 3000 and ±`0x400` mode 4 (rand & 1) or 2
  (Leon's HP `0x800c794a` > 0, else 4).
- **The change** (mode 6, `0x80102d48`): anim `0x0e`, sound 12, his HP kept in `obj+0x15a`
  and 9000 while it plays (unhittable `obj+0x1c0 | 2`); effects `0x13d0` at part 3 (keys 30,
  35, 50 and every 4 of 21–61), `0x17b8` / `0x117b8` at part 2 on keys 6–24 (blood); parts 1
  and 2 change their shape (part 1 from key 21, +64 a frame to 4096; part 2 on keys 61–91; key 40 /
  15 their colours, dark red), the collision box +5 a frame to 1100. From then on he breathes with
  both (table `0x80107a48`) and the eye looks about (16 frames of 32 at random). At the end mode 1 (variant 1), cooldown 10, the HP back, at most 100.
- **Second manner** (variant 1, check table `0x80107af4`, actions `0x80107b10`): mode 1 walks
  with anim 2; its check (`0x80100e8c`): within 1500 and ±`0x400` mode 5; no cooldown,
  Leon not held, ±`0x270` and under 3000: mode 2. Modes 2 and 4 are one claw
  (`0x80102a08`): anim 12 or 13 (rand & 1), turning 8 a frame to Leon, 16 more on the keys
  with frame flag `0x10000` (anim 12: 27–34, 13: 26–43); there part 6's place or 500 along
  it within 800 of Leon (x and z, `FUN_800151d4`), once a swing (`0x800c79c7 | 0x80`):
  `FUN_8003cf38(5)` twice, sound 6, blood at the part (`0x801078a0`, effects `0xc18` /
  `0x1000`); at the end mode 1, cooldown 20.
- **The lunge** (mode 2, `0x80101178`): anim 6, from key 15 while Leon has more than 60 HP;
  half as far while it blends in (15 frames). Keys 6–18 turn 8 a frame; Leon over 3800 or
  outside ±`0x590`: mode 1, cooldown 10. At key 40 with Leon within 3000: anim 7, a second
  blow, which hits him though he still reels. Blows on the keys with frame flag `0x30000` (anim 6:
  27–34, 7: 11–21), turning 32 (the second `0x80` more with Leon outside ±`0x400`): part 6, 300
  before or 400 behind its place, within 1200 of Leon: 20, sound 3, hurt from the side the claw
  comes from (the second from the other). At the end mode 1, cooldown 20.
- **The seizing claw** (mode 4, `0x80101b78`): anim 5; on keys 5–20 it turns `0x80` a frame, and
  part 11 within 800 of Leon seizes him (his routine 5: he hangs on that part's x / z and is
  turned to G2, voice 0, sound 8, no damage). After the keys he is free. At the end of the anim:
  not seized, mode 1 (cooldown 15); **Leon at 20 HP or less**: G2 runs him through, wherever he
  is by then - anim 9, 500 damage, the third set's only animation (index 24, 100 keys) for Leon
  (`0x80106e58`), both moving from one point (`FUN_80015534` / `80015658`); voice 3 at key 10, he hits the
  floor at keys 89 and 98 (`FUN_8005797c`, kind 2: the floor's sound + 2) - then anim `0x17` over and over;
  else mode 2 (`(r >> (r2 & 3) & 3) == 0`) or the blow: anim 9 from key 1, at key 10 anim 11,
  whose keys 0–13 hit with part 6 (or 500 along it) within 800: 15, sound 4; mode 1,
  cooldown 10–17 (30 when it did not get to it).
- **The sweep** (mode 8, `0x80104884`): that blow alone, 30, cooldown 10.
- None of these three kills (`FUN_8003cf38(n, 1)`: 0 HP at least); only the 500 and the second
  manner's claw do. While they hit they also scrape walls (`FUN_8004c348` 1000 along part 6: sparks,
  sound 7 every 7 frames).
- **Hits** (`0x8010516c`): sound 2 and blood (not the knife's); points by weapon (`0x80107b5b`, by
  `obj+5`: 3 1 4 4 3 10 20 6 10 8 20 8 3 2 20 1 0 20 2) onto a meter (`obj+0x219`, 1 off every 16
  frames). At 12, unless he is in an attack (`obj+0x21c & 0x80`), he flinches (`0x801065f4`):
  anim 4, or 3 from behind, with its motion, sound 9, up to key 15; it counts as an attack held
  back. The first time below 200 HP the meter is 50 at once.
- **HP:** not on EASY he heals 1 every 8 frames below 500. After 2000 frames below 501 HP
  (`obj+0x224`) he changes anyway. Killed before the change he is put back to 10 HP
  (`0x80106758`): only the second manner dies.
- **Walk** (mode 1, `0x80100f64`): anim 1 (variant 1: anim 2), turns `0x20` (`0x30` when off by
  more than `0x338`), root motion, sounds 13 / 9.
- **On the cable car** (room 500, variant 2; mode 0 `0x80103244`, 1 `0x801033a0`): only parts 4–8 of
  him are ever drawn. The script's member `0x17` = `0x10` + n: the claw comes through the roof at
  place n of `0x80107b3c`, 1500 down on keys 5–9 of anim `0x10`, its back to Leon (turning 128 a
  frame), gropes (anim `0x12`) and is drawn out again (`0x11`, 300 a frame for five). With frame flag
  `0x30000` (`0x10`: 9–11; `0x12`: 15–19, 43–52) part 6 within 800 / 500 of Leon hits: 5 + 5 / 5 + 2,
  can kill. A hit (`obj+0x1d3`) while it gropes drives it out. Then bit `0x10` is taken off.
- **In the lift** (room 505, variant 3; mode 9 `0x80104e0c`): on bit 1 the arm reaches in with the
  room's own moves 0 and 1, its parts shown and hidden on their keys. It touches nobody.
- **Marks:** every blow that hits colours parts 6–8 dark red for good (`0x801050f4`). The shotguns'
  blood goes on through him for three frames (`0x801054a0`); fire, smoke or sparks at single parts by
  weapon (9 `0x8010594c`, 10 and 16 `0x801056d8`, 11 `0x80105828`, 14 `0x80105c34`, 17 `0x80105ac0`;
  the shells only in box 0–2, the flames not again for 45 frames); the eye swells and looks away
  (`0x801074e8`).
- **DS:** all of the above. `g2_enter`, `g2_grow`, `g2_looks`, `g2_roof`, `g2_lift`; what the Birkins
  share (`bk`, `bk_marks`, `bk_spray`, `bk_twitch`, `bk_tint`) stands before them, the shapes come from
  `emXX_shapes.bin` (`tools/em2ds.py`, `SHAPES`). Leon "coming at it": nearer than a tick before. The
  own colours of a part (`0x80028844`: two corners of each face one colour, one mixed with another)
  are an even tint of the whole part. The camera stays where it is while he runs Leon through: nothing
  of G2's, the death sequence holds it from its first tick on, whoever the killer is (`0x80190240`:
  `0x800c77d4 | 0x140`; main.c `check_camera_switch`). At key 10 Leon's head gets 48 / `0x101030`, part 0
  96 / `0x101030` (`0x80106f04`, `leon_blood`). Parts 4 and 5 are darker in 500 / 505 (`+0x70`: `0x404040`, `0x606060`); a shot at the claw takes no HP (5000).
  Death: anim 10, then the kill flag (7:`0x17`) the room script checks. Not checked in the game yet.

## 14. Birkin's last form (type `0x34`)

Room 617 (the lab). Overlay `0x64f800` (size `0xad4c`): init `0x8010062c`, routine 1 `0x80100a08`
(`variant & 0x3f` → `0x8010aa90`; both variants use the check table `0x8010aa98` and the action
table `0x8010aae0`, mode *m* = entries *m*+2 / *m*+20), death `0x801072e8`.

- **HP** 1000 (easy 900); after the change 700 (easy 500).
- **Start** (mode 13, `0x80104910`): anim `0x17` until `obj+0x1d4` bit 1 (script function 7:
  `member_set 0c` −`0x2328`, then `member_set 17 01`); it falls (speed + 30 a tick) to the
  floor, anims `0x19` and 9, then mode 1 with `obj+0x21e` = 30.
- **Walk** (mode 1, `0x80101670`): anim 2, turns `0x10` (`0x20` when off by more than `0x338`).
  Check `0x8010157c`: ±`0x200`, < 4000, no cooldown → mode 2; ±`0x400`, < 2000 → mode 8;
  HP < 700 → mode 0.
- **Claw** (mode 2, `0x80101874`): anim 3 or 4 (4 within 2500). On the hit keys (frame flag
  `0x10000`: 26-30 / 14-17) he turns 128 a frame and the claw - part 18 / 14 (`0x80108e88` /
  `0x80108f44`) - hits within 1700, or 1500 of the point 600 along it (`FUN_800151d4`): 15 HP, player
  routine 2 sub 2 / 3 by the side he is struck from, mirrored for the other arm. Once the other arm
  follows (table `0x8010ab68`: at key 30 from key 7, at key 19 from key 20) while Leon is within 4000
  and +-`0x200`; it clears his hit flag, so both can land. After a hit anim 9 (steps 2 / 3), left at
  key 26 when he is off by more than 824 or beyond 5000 (cooldown 5), else cooldown 10. If it kills
  Leon: player routine 6 (`0x80108650`): move 0 of the third set for him, 78 keys with its own root
  motion; by the arm of move 3 his head comes off and hangs on the claw's part 18 at (0, 600, 300),
  the other opens his body; blood every second key under 60. **DS:** `glast_torn_start`,
  `game_player_head_torn`. A claw that has hit stays bloody (`0x80105780`: part 19 / 14, own colour 64
  mixed with 48; DS `bk_tint`). Leon's own parts are tinted too: `0x80108650` part 0 (head off) or 1
  (64 / 48), thrown to death (`0x80108bcc`, key 30 of move 1) parts 0, 1, 2, 5, 8, 9, 12 (48 / `0x202020`).
  **DS:** `leon_blood` (enemies/victim.c) and `game_player_part_tint` (main.c), as for every killer below.
- **Change** (mode 0, `0x80100bd4`): anim `0x0b` (HP reset, `obj+0x1d4` bit 2), 150 frames standing,
  `0x0c`, `0x0a` (variant 1), bit 8, then waits for bit `0x10` – the room script (function 3: bit test
  2 → event 13, whose end sets member `0x17` = `0x10`).
- **Shapes** (DS: `em34_shapes.bin`, `gl_*`): the model's vertices are the second form; the second
  shape of all 27 parts is the first (weight 4096 from the init). In the 150 frames (`gl_quiver`) the
  chest, part 10, breathes, for the last 80 it quivers and parts 11 and 15 bleed, for the last 30 part
  26 goes with it. In anim `0x0c` (`gl_burst`) all other parts lose 64 a frame, the chest ever more;
  when it is through, part 26 is hidden. The chest has four more shapes, moved by moods
  (`0x80109158`, `obj+0x228`; DS `gl_chest`): 0 breathes, 4 opens its jaws, 6 chews, 5 shuts them (at
  the end of the change), 3 gapes. Mode 2 is not used.
- **Eyes** (`0x8010a250`): on part 16 and part 10 (page 2), a new aim at every 32nd key. A third on
  part 10's page 0 moves by +-5 only; the DS leaves it still (its page has other faces on it).
- **Shadow**: 1500 x 1800 from the drop on; in the change it goes to 2300 x 1300, and in the second
  form it shrinks with the height: 2300 + *y* * 23 / 100 by 1300 + *y* * 13 / 100 (`0x80100290`).
- **Death** (`0x801072e8`): anim `0x11`, bit 4 (script function 3 → event 14), anim `0x1c`. In the
  first the chest bleeds (keys 11-89, then every 4th), from key 61 its sixth shape grows by 4 a frame
  to 2048 and the pose sinks (`obj+0x1de`, 4 a frame to 2048). In the second (`0x80107cec`) the eight
  limbs shrink by 8 a frame to 128 of 4096, the chest grows on in heaves (table `0x801000c8`), the
  shadow turns to `10 bf bf`, blood every 8 frames, until the shape is at 5097. DS: `gl_melt`.
- **Close by** (mode 8, action `0x80103ecc`, check `0x80103df4`): anim 2 (`0x1f0002`) for 40
  frames (`obj+0x158`), turning 32 a frame (`FUN_80014ef8`) toward `obj+0x1c4` / `0x1c6` -
  the next point of the zone path at Leon (`FUN_80046fb0` at `0x80100130`, Leon himself where
  there is no zone, `FUN_80047260` = 255) - and 32 more when that is off by more than 824
  (`FUN_80014fb4`); while `obj+0x14e` (the blend counter, from `0x1f` down) is 21 or more -
  its first 11 frames - the speed is halved. The check: HP < 700 → mode 0;
  2501–3999 away, within ±`0x200` and no cooldown → mode 2 (the claw); at the end mode 1.
- **Hits, first form** (routine 2, `0x80106958`): each weapon adds its points (`0x8010ab73`, by the
  item number: knife 1, handguns 3, shotgun 5, ... magnum 10-15, rocket 20) to `obj+0x21d`; one point
  goes every 16 frames (`obj+0x21c`). At 12 he flinches (`0x80106dc8`, anim 8 from key 5), then mode 1.

**After the change** (`obj+0x10e` bit 0). `0x801014c4` ends the change: mode 3, `obj+0x21e` and
`obj+0x23c` 90. The frame loop (`0x80100134`) counts `0x21e` (swipe), `0x232` (leap), `0x233` (hop)
and `0x23c` (throw) down, and `0x8010a728` notes which places on the two blocks (four each,
`0x8010a970`, tops at -3600) lie within +-`0x270` of his facing and which of the eight places on the
floor round his block (`0x8010a998`) is nearest to Leon.

| Mode | Action | What he does |
|------|--------|--------------|
| 3 | `0x80102644` | walks (anim 5) along the zone path, turning 4 / 12 a frame by his speed; over 150 frames within 3500 → hop away (check below) |
| 4 | `0x80102830` | charges (anim 0) at about 350 a frame, a third / two thirds slower when off by `0x200` / `0x400`; claw 20 HP (never kills); ends a move or two after he came within 4500, at once when shot; 90 frames at a wall turn him from it |
| 5 | `0x80102ee8` | leaps (anims 6, `0x0d`, `0x0e`) to 1500 short of Leon: -900 up, distance / 16 (400-600) a frame, from a block / 21; 15 HP and a light hurt at the take-off, 30 HP coming down |
| 6 | `0x801037a0` | lands (anim `0x0f` from key 2); on a block his radius is 500 and grows back by 10 a frame |
| 7 | `0x801038d4` | a leap that meets an outer wall above 3200, Leon not in front: along the wall (anim 7 / `0x10`) and off it, 30 HP |
| 10 | `0x801040bc` | stands (anim `0x12`): after a hit one landing in four, and by a dead Leon |
| 11 | `0x80104190` | hops (anims `0x13`, `0x14`), `obj+0x226`: 1 / 2 / 3 to Leon's sides, 4 back, 5 from a block to the floor and on into mode 4 |
| 12 | `0x80104714` | Leon aims (player state 5): ducks 30 frames (anims `0x15`, `0x16`), then leaps |
| 14 | `0x80104b1c` | swipes (anim `0x1a`, keys 16-30), 20 HP |
| 15 | `0x80104eb8` | seizes and throws Leon (anim `0x1b`): 70 HP, or all but 100 when he has more than 170 |
| 16 / 17 | `0x801052c0` | jumps onto a block (18 frames, -1100 up) / from one block to the other (16, -800) |

- **Check of mode 3** (`0x801021a4`), later cases override earlier ones. On the floor: +-`0x338`, < 3300,
  no `0x21e` → 14; +-`0x100`, < 3800, no `0x23c` and three to six swipes done (or Leon under 30 HP) → 15;
  more than two places in front of him but not Leon → 16; +-`0x2c8`, > 3000, he sees Leon → 5 (12 when he
  aims); after five leaps → 16; Leon out of his front for 200 frames → 16, 5 or 4; > 8000 unseen → 4.
  On a block: three places in front → 17 (one to four times, `obj+0x236`), then +-`0x2c8` → 5 or hop 5;
  after 150 frames something in any case.
- **Leon's throw** (his routine 5, `0x801082bc`): moves 1 and 2 of the enemy's third set. He is drawn
  to his place for 8 frames, then both follow their moves from one anchor (`FUN_80015534` /
  `FUN_80015658`), then he flies backwards, turned by 300, at 1.5 times the move's way, and gets up
  (his crouch backwards). Killed (routine 6 sub 2, `0x80108a30`): turned by 100, and from key 35 his own
  death from key 85.
- **Hits, second form** (`0x80106e5c`): no flinch. On the floor one in four makes him hop (1, one in
  four 4) or leap, not within 60 frames of the last hop. In the air (`obj+0x21a` bit `0x80`) nothing;
  he dies when he has landed.
- **DS:** `GL_PATH` is mode 8, `GL_SECOND` all the modes after the change (`gl_mode`). Walls stop the
  second form at its own radius (`gl_wall`; on a block also the rails, box flag `0x200`), and the
  blocks' tops come from the boxes (`gl_floor`). The first form cannot be killed (it changes at 700).
  What the weapons leave on him is in `weapon_marks` (`bk_marks`), as for G1 and G2; the shotguns'
  spray comes from part 9 (`0x80106280`).

## 15. Cockroaches (type `0x29`) and the lab machines (`0x3e`, `0x3f`)

**Cockroaches:** room 40B sets 24 (slots 0–23 – the DS keeps the PS1's 33 object slots,
`0x800c7a14`, `MAX_ENEMIES` 33). 10 HP. Init `0x801002c0`, every tick `0x80100078`, modes via
`0x80101b24` / `0x80101b38`.

- They live on the inside of the sewer pipe; the overlay has it built in: axis along x at
  z −`0x6270`, y −`0x708`, radius `0x708`, x kept in −`0x6978`..−`0x1c84`; `obj+0x218` is the angle
  round it (0 = the side to +z, `0x400` the top, `0xc00` the bottom), and z / y follow from it
  (`0x8010180c`). The model is turned about x accordingly (DS: `Enemy.roll`). Parts 2 and 3, the
  wings, show only in the air and on a dead one.
- Mode 0 (`0x8010051c`): anims 1 / 0 for a while; mode 1 (`0x80100608`): crawls, speed up to
  `0x8c` (+`0x14`), heading turned `0x20` a tick to a random aim; x along the axis, the
  sideways part (× `0x64000` / `0x113fa0`) round it. Aim reached, one time in four: from the
  upper half (y < −`0x708`) one time in four mode 2, else mode 0.
- Mode 2 (`0x8010088c`): takes a free one of 32 places on Leon (table `0x80101b54`, 14 bytes each:
  part, place on it, turn), anim 2, then upright and facing him anim 3, sound 3 every 16 ticks. Speed
  +0, +1, +2 … to 200, turns 64 a tick to the place, up / down by at most 100. Within 200 of it (level
  and height) it clings. After 90 ticks, or when it has clung before, it no longer aims and sinks; the
  wall then takes it back (else it slides along the wall).
- Mode 3 (`0x80100e58`): hangs in the matrix of that part, `0x5a` + rand / 16 ticks, −8 a tick with
  a key pressed (`0x800c5f46`). Leon is in player routine 5 (`0x801016b4`): voice, their set 2 move 0
  once, then move 1; **it takes no health**. The last one off frees him. Mode 4 (`0x8010105c`): falls
  away from him (50 a tick), sound 1, back on the pipe.
- While more than two are on him, each adds 1 a tick to a count (`0x80101d20`; less than three: 0).
  When another lands at 226 or more he dies (HP −1) and all the others go for him and stay.
- Any hit kills one (routines 2 and 3 are both `0x80101360`): it falls, anim 4, slides to the bottom of
  the pipe (`0x801013f8`). Leon walking or running within `0x226` of one at his feet treads on it
  (`0x8010018c`, `0x801015b0`): sound 2, blood. The dead stay.
- **DS:** `roach_*`, `enemy_draw_clinging` (called by Leon's `draw_bone`). The splash goes by the
  weapon (`0x8010197c`, `roach_hit_fx`). They do not push Leon: `FUN_80032fb0` only moves their hit zones,
  and `FUN_800328d4`, which pushes, leaves out what has flag 2, as they have. Until December
  2026 they crawled the wrong way round the pipe, cost 1 HP every 32 ticks and vanished when shot.
  Not seen in the game yet.

**Machines:** `0x3e` (a column, 60D) and `0x3f` (an apparatus, 608 / 611) are set like enemies
but are machines: the DS plays their animation and never aims at them or lets them act.

## 16. The G forms and the second tyrant of the scenes

Types `0x27` (G embryo), `0x28` (G adult), `0x2b` (the second tyrant, 702), `0x2c` (603), `0x30`
(G1: 219, 303), `0x33` (G2 of the other scenario, 509), `0x36` / `0x37` (704: a body and four
tentacles, section 21). All of them have their own code.
The room scripts move them with `plc_*` (which works for every enemy) and set member `0x17`.
Only 509 waits for an answer (`member_cmp` on member `0x18` of `0x33`, section 19); the other
scenes run through.

**The burning arm of 603** (type `0x2c`, sector `0x991`, 500 bytes; init `0x80100064`, routine 1
`0x801000d0`): Leon B's event 28. Three parts, one move of 66 keys: it stands in its first key until
member `0x17` is set, plays the move once and stays in the last. Three flames follow its parts
(`0x8010014c`: core effect 5 sub 1; parts 0 and 1, there 500 up its part, size `0x1600`; part 2,
100 behind, `0x1200`). **DS:** `TYPE_CLAW_ARM`, `ACT_STAND`, `flame_parts[2]`. Not seen in the game yet.

- **Without a set flag** (byte 9 `0xff`: 301, 219; the embryo next to 303's adult)
  they are actors (`ACT_STAND`): their idle animation, never aimed at. So is 303's unseen
  embryo beside the adult although it has a flag (variant 0, `0x63`): it stays in state 0, which
  is empty (`0x80100664`, `0x8010066c`), and only brings the model.
- **With one** (303's G adult `0x62` and embryos `0x81`/`0x82`, 702's tyrant `0x28`,
  509's `0x33` `0x17`): their fights, below and in sections 18 and 19.
  HP from their inits (`sh 0x156`; EASY when `0x800c77b4 & 0x20`): embryo 1, G adult 600 / EASY
  450 (`0x80100520`), G1 500 / 400 (`0x801004ac`; its own fight: section 18), `0x33` 900 / 750 (`0x801002f8`; section 19).

**The G adult of 303** (type `0x28`, CDEMD0.EMS `0x3e1800`, size `0x6660`, at `0x80100000`;
routines `0x801062e8`: init `0x80100504`, 1 `0x80100b0c`, hit `0x80103d34`, death `0x8010525c`).
Routine 1 picks the mode by `obj+0x10e & 0x3f` (`0x80106354`): 0 its fight, 1 the scenes'
(`0x80104d90`); mode 0 runs a decision and an action by state `obj+5` (`0x8010635c` /
`0x80106384`). Init: HP 600 (EASY 450), a hit count `obj+0x220` = 6, no laying for 10 frames.

| State | Action | What |
|-------|--------|------|
| 1 walk | `0x80100d5c` / `0x80100f7c` | move 1 along the zone path to Leon (`FUN_80046fb0`), turning 16 a frame (8 when slow). Leon outside ±1224 for more than 60 frames (counted while outside ±1024) within 6000: 2. The way 2000 ahead free, fewer than five embryos, no pause (`obj+0x218`): 6. Leon within ±824: under 3500 with no swipe pause (`obj+0x21d`) and Leon free: 3, under 2000: 9 |
| 2 turn | `0x801010a4` | move 8 turning away from Leon (-32), then 2048 about; it cannot die meanwhile (`0x8010525c`: HP 0) |
| 3 swipe | `0x80101200` | move 4; keys 6–29 turn to Leon at 8 (over 4500 or outside ±1224: back to 1, 15 frames' pause); its facing + 512 kept on him (4, 32 on keys 54–75); keys 54–75 hit when part 12 is within 800 of him or part 10 within 1000: `FUN_8003cf38(30)`, a hurt reaction, sound 6, blood at part 12; at the end it faces 1024 further |
| 4 / 5 | `0x801015e8` / `0x801016ac` | moves 2 and 3 (not reached from its own code) |
| 6 lay | `0x80101770` | move 5 for 120 frames: an embryo (`0x8001a8b0` type `0x27`, variant 2) at part 4 at once, one at 100, one more at 90 half the time (while `0x800c77ef` < 5); smoke every 16 frames under 60; then 300 + rand frames without laying (half with fewer than four), within 4000: 3 |
| 7 | `0x80101b3c` | move 10, a pause (not reached) |
| 9 back | `0x80102f98` / `0x801030dc` | move 1 backward, 10 a frame, 130–161 frames; decides as 1 (behind ±1524 within 5000 after 90 frames: 2; over 3500: 1) |

States 2, 3, 6 keep it from being stopped (`obj+0x222`). **Hits** (routine 2, `0x80103d34`): the
weapon's points (`0x80106634`, two bytes a weapon: the first is the size of the splash, the second
the points, weapons 1–18: 3 1 1 1 3 3 2 2 0 0 0 0 1 0 0 0 0 0) come off the count, never under 1; at 1
with Leon within ±450 of its facing − 574 it is 0 and it reels. By weapon (`0x80104050`): flame
rounds and the flamethrower (every 45 frames) flames at parts 2, 0, 5, 16 (`0x8010320c`), acid rounds
(`0x801032e0`), grenade (`0x801033b4`), rocket (`0x801034d8`), the Spark Shot smoke (`0x801036c4`) and
two of the acid's; the magnums 16 sprays of blood out behind it, 200 apart (`0x80103988`). Acid,
Spark Shot and rocket make it twitch (`0x80104f5c`: moves 6 and 10).

**The reel** (`0x80104220`): move 2, move 9 for 180 frames, moves 11 and 3. Its big arm (parts 9–12)
comes off (`0x80104600`), falls, bounces and melts; the stump bleeds every 4 frames, then the arm
grows again part by part.

**Death** (`0x8010525c`, `0x801052a8`): move 7 (from key 50 without the arm), then 14, 15, 16; from
frame 120 on (sound 12) its parts melt down to the floor (up −7, across −4 of 4096 a frame, along the
room's axes), smoke every 3 frames at part 1, the shadow grows 5 a frame and turns into a pool
(`f0 10 f0`). Part 1 does not melt: it swells into a sac (the shapes of EMD section 0,
`FUN_80048298`: weight +10 a frame, with beats from the table `0x8010009c`). At 4096 up to four
embryos come out (`0x80105a00`, variant 3, four in the room at most), and the sac beats on for 500
frames (`0x80105ab4`).

**DS:** `enemies/g_adult.c` `g_adult_tick` / `g_adult_shot`, `ga_weapon_fx`, `ga_arm_tick`; the sac's shapes in
`em28_shapes.bin` (`em2ds.py` `SHAPES`; without the file the part keeps its first shape). While it melts
parts 0, 1 and 3 turn green, one a third tick down to `40 60 40` (`0x8010581c`; `melt_colour`).

**State 8** (`0x80101c10`, variant 0 in 303, scenario A; init `0x80100504`): it lies as a sac, held
(`0x4000`), until the script sets member `0x17` = 1 (event 16). Its body, part 1, is in shape 1, the limbs
small, parts 2, 4 and 9–17 in colour `60 80 60`. Then it twitches six times (sound 8), and from sound 9 on the
sac shrinks to the body in beats (table `0x80100004`) while the limbs grow out of it: one leg at once, the
other from frame 61, the clawed arm from 101, the neck from 161, the head from 231; a limb takes its own
colour as it is done. Meanwhile it gets up (move 13), then it walks. The unseen embryo (`0x27` variant 0) at the same place only brings that model: what is seen
is all the adult's. Later its body breathes (`0x801002a8`, table `0x80106308`). Only flag 2:2 stops the
adult (`0x80100144`), a scene's 2:7 does not. **DS:** `ga_spawn`, `ga_grow_tick`, `ga_shape`; variant 1
walks at once as there. The script lifts the adult for the picture (cut 7: 1500 above the floor), so what
it lays starts on `floor_y`. Its eye, the third page of part 1
(`0x80113348`, `0x80105ed4`), looks somewhere else at every key with a sound (`ga_eye`).

**The second tyrant of 702** (type `0x2b`, CDEMD0.EMS sector `0x911`; main table
`0x80104b44`: init `0x80101b20`, routine 1 `0x80101c64`, hit `0x80102f90`, end `0x8010346c`;
frame `0x8010187c`). HP 20000 + 200 (EASY 250, `0x80104b40`); init starts state 8. Every frame:
nothing at all while flag 2:2 is set (a scene's 2:7 does **not** stop him); member `0x1a`
(`obj+0x1da`) = Leon farther than 2800 while he walks (`0x80101d80`), `0x19` (`obj+0x1d8`) = 1
once the HP are under 20000, never under 10000; the pause `obj+0x22a` counts down, the timer
`obj+0x234` up (0 by a hit on him, by his own hits, by the charge it starts). Script: function 7
is his entrance, 11 (`0x19` = 1 and `0x1a` = 1, flag 5:`0d`) has Ada throw the launcher down, 14
to 16 the end.

States (`0x80104b54` control / `0x80104b78` move; angles RE2 units, `a` = Leon's bearing off his facing):

| state | what |
|-------|------|
| 1 walk `0x80101d44` | move 1, turning 32 a frame (64 out of reach). Timer > 220, \|a\| < 300, d > 3500: 4. No pause: within 2300 (1 in 64 2600; 1900 with Leon under 81 HP) Leon at 40 HP or less: 3 at any angle; \|a\| < 400: 3, or 2 when a < 140, a no larger than the frame before (or 1 in 4), 3 times in 4. Out of reach, 6500 (1 in 64 5500) < d < 7500 and \|a\| < 300: 4. Leon dead: 6 |
| 2 swing `0x80101fd4` | move 2, part 10 keys 14–19, 200; pause 30. Key 20 with a hit, a in −149..299, d < 1800: 5 |
| 3 both hands `0x8010226c` | move 4, parts 10 and 16 keys 15–19, 170, Leon's half width × 3: throws him, pause 48. Back to 1 at keys 10–12 with Leon (81 HP or more) 2901 or more away, at key 30 without a hit. Killed him: `obj+0x21c \| 8`, 7 |
| 4 charge `0x80102584` | move 8, part 10 keys 27–33, 400, × 2: throws him. No hit stops it; Leon over 700 aside before key 27: key 27 at once. Dust (effect 1 sub 6) at parts 9–11, keys 22–25 |
| 5 stab `0x801027d0` | move 9, part 10 keys 6–10, 200; key 15 back to 1, pause 30. With 8 set Leon is drawn 200 a frame to (900, −180); from key 41 move 3 from key 10 (the claw stays where it was, `0x80100b08`) with **Leon's move 0 of set 2** from one point (`FUN_80015534`), then 6 |
| 6 `0x80102b68` | stands in the last pose, turning **away** from the body 8 a frame |
| 7 `0x80102c04` | the dead Leon is drawn 400 a frame to 2000 ahead, both turn to each other; 22 frames, then 2 and 5 (which need no hit then) |
| 8 entrance `0x80102df4` | move 10 key 0, nothing touches him; member `0x17` = 1: its first 16 keys, the light on; 2: the rest, 6 frames, then backwards; 3: 1 |

**The hit test** (`FUN_80100790(obj, part, key0, key1, range, Leon's obj+0x9a)`): the part's
place this frame and the one before (`obj+0x22c` / `0x22e`; state 3 keeps one for each hand);
Leon nearer the body than (the two reaches + 500 + his half width) / 2 and his bearing within
the angle swept between them (the short way) widened by the range each side; once a move
(`obj+0x158`), an effect `0x62800` at him. **Damage** (`0x80100bf8`: `FUN_8003cf38(n, 0)`): 2:
15, 3: 25, 4: 30, 5: 10; sound 5 with each. Movement is the root's way between two keys, forward
and sideways (`FUN_80019c2c`); the key counter is the *next* key while the tests run.

**The throw** (`0x80101300`): player-control.md ("Thrown by the second tyrant").

**A hit on him** (`0x80102f90`, by the weapon's item): items 2, 3, 4, `0a`, `0c`, `0f` nothing;
1, 5, 6, `0d`, `10`, `12` one in 4, 7, 8, 9, `0b`, `0e` one in 3 (`FUN_80100e1c`: one hit at a
random place in each block of n; a counter for each kind) break off what he does: move 5 from
behind, 6 or 7 from the front turning 8 a frame, then 1.

**Looks:** the heart is mesh 5 between the two shapes of EMD section 0 (`FUN_80048298`;
`0x80100c30`: 40 frames a beat); 14 flames (core effect 5 sub 3) hang on his parts (init); the
shown cut's third light stands 4500 over him, colour (`aa`, `46`, 0), range 7000 (`0x801017e8`).

**The end** (`0x8010346c`, steps `0x80104ba8`). Leon fires the launcher (item `0x11`) facing him
within 300: that is the hit, at any range, no flight. 0: he stands at (−14547, −14636) facing
1432, move 5 frozen at key 10; Leon aims from (−19025, −20861), cut 11, flags 2:7, 2:0, 1:`17`,
1:`1b`; member `0x18` = 1 starts function 15 (voice 0:2), which answers 2 and 3. 1–6: cuts 8, 9
and 10, the rocket leaves the hand of an unseen Leon 10000, 5000 and 3000 ahead (effect 2 sub 5
twice, the room's `0x27` sub 2) for 40, 32 and 10 frames. 7: explosion (effect 3 sub 7, sounds
`0x10a` and `0x20f`, shake 1:`1d`), voice 0:3, 15 parts fly off (1, 2, 4, 6, 8–12, 14–19:
`0x80100108`, `0x8010024c`), the others' polygons burst. 8: 14 more explosions, smoke at frame
16; when the voice has ended the set flag (7:`28`) falls and Leon is back. 9: function 16 sets
`0x18` = 4: the pieces lie where he was when the shot fell (none within 1024 of a wall), dark.

**DS:** `sut_*` in `enemies/super_tyrant.c` (`sut_fight`, `sut_stab`, `sut_shot`, `sut_scene`, `sut_draw`),
`enemy_rocket_fired` called by `rocket_launch`; in `main.c` `game_player_tossed`,
`game_player_scene`, `game_scene_rocket`; shapes in `em2b_morph.bin` (`em2ds.py` `MORPH`).
His claw, parts 8–11, turns red when the dead Leon hangs on it (`0x80102a7c`: `FUN_8010167c`, part
colour 208, 80, 80 of 128; `part_colour`). Parts 0, 3, 5, 7, 13 and 20 burst (`0x8010158c`: part flags
`0x4a`, colour `202038`): every polygon flies along the normal of its first corner (>> 10, times the
table `0x800960e8`: 180, 354, ... for each tick; `0x8002c868`), the part rises by 10, and at tick 16
they are gone (`sut_fly`). Shadow 550 x 750; that it goes when he bursts is the DS's choice.
The wait before the death sequence goes by killer (90 frames for him, `0x8019338c`; `die_rows`, main.c). The dust under a thrown Leon (`0x4550448`, `0x801041f8`: core effect 4, palette row 10 =
VRAM row 490, a greenish brown) has a palette of effect 0: engine-notes.md, section 5.

## 17. The partner following Leon (Ada `0x41`)

The people's routines are in the main executable, not in an overlay: table `0x800a0408`,
routine 1 `0x8005bdac` -> `FUN_8005be50`. Every 16 frames `FUN_80061090(obj, 3000)` picks a
mode (enemies near, ...; table `0x800a068c`); each mode runs a decision table, then the action
table `0x800a06fc`, both by state `obj+5` (mode 0's decisions at `0x800a06c4`, modes 1–10 at
`0x800a0734 + 0x38 · (mode − 1)`). Ported as `partner_follow` in `enemies/partner.c`; the DS takes it
while flag 1:3 is set (`0x800c77d4 & 0x10000000`, room 304 sets it as Ada comes along) for the
slot `0xff` object.

**Who gets routine 1.** The people's init (`0x80058bcc`) leaves an object in it only with spawn flag
`0x400`; without, it sets status `0x5000` and routine 4 step 6 (`0x80061938`: stands in set 1's animation
2), from where the `plc_*` commands move it. Later only `plc_ret`, `splc_ret` and member 2 could give it
back. In all rooms of Leon's disc: flag `0x400` only on Ada, and on Sherry (`0x45`, room 504) if flag 1:0
is set (Claire); all 110 `plc_ret` are on Leon; the 8 `splc_ret` (216, 304, 40E, 500, 503, 504, 505) are on
the partner; member 2 of a person is only written in 202 (0, with type `0x1e`: Marvin the zombie).
Sherry has a routine of her own (types `0x45` / `0x4f`), section 17b.
The init also sets flag 1:3 with `0x400` and clears it without, for types `0x41`, `0x43`, `0x45`, `0x4f`
(`0x80058f64`; `person_new`).

**Enemies** (`FUN_80060d18`, every frame): the three nearest she sees (alive, no `0xc000` in
`obj+0x10e`, line of sight between the heads) with their distances (`0x800cf198..`,
`0x800d7588..`). **Mode** (`FUN_80061090(obj, 3000)`, every 16 frames, `0x800a06c3`): 0 none
seen; none within 3000: 2 / 4 Leon faces the one (±0x400) or not, with more 6 / 8 / 10 he
faces all / none / some; within 3000: 1 / 3 she faces it or not, with more 5 / 7 / 9 (all /
none / some). A new mode sets the goal kind (`0x800a06b8`: 2 for modes 3, 4, 7–10, else 0) and
bit `0x8000` of `obj+0x21c` for the next 16 frames.

**Goal** (`FUN_8005bb74`, every frame): kind 0 a point 1000 from Leon at his facing ±1300,
kind 2 800 at +1920 (behind him; table `0x800a0674`, Sherry's types `0x45`/`0x4f` have their
own row: 700 / ±1100, 600 / 2176, 1920), the nearer of the two (`FUN_80060b24`); Leon himself
when it lies outside the room's zones. `obj+0x218/0x21a` holds it, `obj+0x21e` the distance to
it; the way there goes by the zone paths (`FUN_80046fb0`, as the zombies do).

| State | Decision / action | What |
|-------|-------------------|------|
| 0 stand | `0x8005c950` / `0x8005ccf8` | goal more than 3000 away, or the mode just changed, or mode 10 and over 500: walk (1), or 12 when the way is not within ±0x400; else step aside (3) when Leon runs (`obj+5` 2) at her within 4000 or walks (1) at her within 1000 — he does not face away (`FUN_800152d0`: ±0x400) and she faces him (±0x200). When Leon fires (`0x800c77f2 & 1`, the DS's `NOISE_SHOT`) and she sees an enemy: 5 (`0x8005c4fc`) |
| 0 stand, odd modes | `0x8005cbc0` | an enemy seen and no pause: 5 (`0x8005c608`); goal more than 3000 away: walk / 12; nothing else |
| 1 walk | `0x8005d1e4` / `0x8005d3bc` | goal under 300: 11; over 5000: run; under 2000 with Leon running at her: 3; turns to the way at 0x28 a frame. 60 frames close to Leon (1500) or blocked close to the goal: 4 |
| 1 walk, modes 1–10 | `0x8005cf14` | the nearest enemy under 2000 and nearer than Leon: 5 (`0x8005cd94`); under 1500 and within ±0x4b0 of her facing: turns away from it at 0x28; no state 4 |
| 2 run | `0x8005d768` / `0x8005d8ec` | back to walking under 3000; turns at 0x38 (modes 1–10, `0x8005d590`: away from an enemy under 2000 within ±0x400; turning about at 0x50) |
| 5 shoot | `0x8005dddc` / `0x8005de18` | steps below |
| 3 step aside | `0x8005da48` / `0x8005db18` | walks on, turning 0x80 a frame (0x60 the first) to the side of Leon's facing she stands on (`FUN_80014fb4`), until she faces his way (±0x200) after 5 frames, or 120 frames |
| 4 face Leon | `0x8005dc90` | turns on the spot to him at 0x50 |
| 11 align | `0x8005f0d0` | turns on the spot to Leon's facing at 0xa0 (modes 3, 4, 7–10, `0x8005f130`: to his back) |
| 12 turn first | `0x8005f2bc` / `0x8005db18` | timer 60 (`obj+0x158`); walks on in her step-aside column turning *away* from the way at 0x30 (`FUN_80014ef8` with -48: the angle + 0x800; modes 1–10, `0x8005f1a0`: an enemy within 1500 and not blocked, to the point (its x, her own z) at +48); the point by Leon under 200: 11; the timer under 30 with it over 1000 away, or over 700 with Leon's speed (`obj+0x144`) over 100, or the timer out: 13 |
| 13 turn on the spot | `0x8005f394` / `0x8005dcf8` | her walk column, speed 0, turning to the point by Leon (`obj+0x218`) at 0xa0 until it is within ±0x50: 1 |

Blocked (`obj+0x110 & 1`) for 60 frames (`obj+0x224`), she turns about for 30 frames to her
facing + 0x880 − 0 or 0x100 by random (`obj+0x220`, bit 0x1000 of `obj+0x21c`); running, 15.

Animations of her own set 1 by her health (`obj+0x151`, worked out at step 0 of standing,
`0x8005c950`: HP ×4096 / max under 2000 or poisoned - `0x800cc77f` bit 0, set when a spider's
spit hits her, `0x8001fb54`, cleared by `scd_op_89` - caution, under 800 danger): stand 2 / 5 /
8 (`0x800115d4`), walk and turning to Leon 0 / 3 / 6 (`0x800115dc`), run 1 / 4 / 7
(`0x800115e4`), step aside 0 / 9 / 9 (`0x800115e8`). Ported (`partner_enter`); with the 0 HP
of a new game she walks in the danger column until room 410. Walking hurt (not the first
column) she reacts to the nearest enemy at any distance (`0x8005d060`).

**Shooting** (state 5, steps `obj+6` by tables `0x800a09b8` / `0x800a09d0`). The reactions
go by the nearest enemy's class (`0x800a0954` by type: 1 the spiders `0x25`, 2 the small ones
`0x26`, else 0; tables `0x800a0994` Leon fires, `0x800a09a0` standing, `0x800a09ac` walking;
class 2's do nothing). **Spiders** (`0x8005c6e4` / `0x8005c7ec` / `0x8005ce54`): by its height
over her (`dy` = its y - hers) within -4999..1999 she raises the gun, aimed up under -2000,
down from -499 on, else straight; Leon firing: the nearest within 1500; standing: the nearest,
else the second within 2000; walking: the nearest within 2500 (standing and walking skip
status `0x2000`). Up is set 1 13 aim / 12 fire. Ported (`react_class`, `react_spider_at`).
Zombies (class 0): a standing
one is shot straight (`obj+0x154` `0x4000`), a crawling one (variant bit 0, `*obj &
0x4000000`) down (`0x2000`); one lying otherwise is left alone. Standing she takes the nearest,
but a standing second within 3000 before a crawling first; walking only a standing one within
2500 (or one crawling). `obj+0x1b4` = the target. Her animations: set 1 number 9 up, 11 / 15
aim straight / down, 10 / 14 fire (`0x800115ec`, `0x800115f8`; 13 / 12 up for `0x8000`).

| Step | Action | What |
|------|--------|------|
| 0 up | `0x8005debc` | 9 forward, turning to the target at 0xd8; sets "armed" (`obj+0x21c & 0x4000`) and a delay of 7 (`obj+0x14e`) |
| 1 aim | `0x8005e0c4` / `0x8005e154` | not armed: 3. Straight, or down once the delay is over (`0x8005dfdc`): the target hit-locked (`+0x1d3`) or dead: 3; standing: fire; crawling: fire in the odd modes, else 3. The aim animation up to 30 frames, then 3 |
| 2 fire | `0x8005e228` | the shot (`FUN_8003dd58` / `FUN_8003dd8c` with `obj[0] >> 29`: not a weapon but the aim - `0x8003f8b4` copies bits 13-15 of `obj+0x154`, up / straight / down, into bits 29-31 of `obj[0]`), fire and flash at her hand (`0x030a0e00`, `0x01000e00` at 138 / 615 / 8, part 11); armed again only when it hit; at the end 1 |
| 3 down | `0x8005e44c` | 9 backwards from key 1 (`FUN_800289d4` flags `0x10000`), then state 0 and 30 frames (`obj+0x22a`) before she raises it again |

So she fires every 16 frames at a standing zombie while her shots hit, and stops when it goes
down. Her shot borrows Leon's: for `FUN_8003ef98` / `FUN_8003dd58` her type byte is set to 1
(Leon) for the moment, and the shot's parameters are rows 0-2 of Leon's table `0x8009eaa8` (by
the aim through `0x8009f06c`: the handgun's rows). The damage is row 2 of the enemy's own table
(`FUN_8003dd8c`, argument `0x20000` + aim), the Browning's - the same numbers as the VP70's for every
type -, and the enemy reacts as to weapon 3 (`obj+5`). DS: `PARTNER_WEAPON`.
**No shot sound**: nothing on her path plays one - not her routine (`0x8005e228` calls
`0x8003ef98`, `0x8003dd58`, `0x8003f61c`, `0x8001b8fc` twice, `0x8003dd8c`, `0x800289d4`, none
of them `FUN_80057364`), not her fire animations (set 1 10 / 12 / 14 carry no frame flags),
not the muzzle effects (CORE00 3 sub 2 and 1 sub 0 run effect handler 2, `0x8001d710`, which
plays nothing; handler 14, `0x8001e294`, the bullet's hit on a wall, plays sound `0x10` of bank
1). Leon's own shot is `FUN_80057364(0x01000001)` in his weapon's frame handler. The DS plays
the VP70's shot (ARMS02, loaded at her first shot) for her all the same. Steps 4 (animation 16) and 5 (re-aim, 9 from key 3) are not reached from the
zombies' code.

**Health.** `0x800cc780` keeps her HP while she is away: the people's init (`0x80059404`, with
the follow bit set) and `splc_ret` give it to `obj+0x156` (and 200 to the maximum `obj+0x162`),
`scd_op_89` (room 410) sets both to 200. Nothing else writes it: a new game starts it at 0
(BSS; INIT_TBL.DAT has 0 there too), so until room 410 the first bite kills her. It is in the
save (DS: `SaveSlot.partner_hp`, version 7; an older save gets 200 from stage 4 on, else 0).

**Who goes for her.** `FUN_80060d18` marks her three nearest seen enemies in the top bits of
their `obj+0x1f4` (1, 2, 3; the low bits the distance to her, `obj+0x1f8` the way from her). A
spider (`0x80105ea0` -> `obj+0x237`) takes her instead of Leon when it is her nearest and
nearer her than him; a dog (`0x80105130` -> `obj+0x227`) when it is her nearest, or her second
and nearer her while she has 21 HP or more. Their bites try Leon first, then her while she
follows (`0x80105a64`, `0x80104c84`), whoever they go for; so does the DS (`dog_bites`, `spider_bites`).

**Being hit** (`FUN_8006139c(enemy, damage, mode)`, called by the dogs, spiders, small spiders,
Ivy and its vines and the giant moth): nothing while `obj+0x1d3 & 0x80`; else the damage comes
off `obj+0x156` and `0x800cc780`, routine 2, state 0 + `FUN_800152b0` (1 when the enemy faces
her way; mode bit 2: state 2 +), and under 0 HP (mode 0) routine 3: returns 2. The spiders and
dogs then throw her (`0x80105e28`, `0x80105050`: routine 2, state 2 + side, `obj+0x1d3 |= 0x80`).
Routine 2 (`0x80059b60`, table `0x800a050c`): states 0/1 (`0x800607a8`) set 0 animation 5, her
sound 0, speed 0; states 2/3 (`0x800608a8`) animation 3 / 4, speed -200 / +200 while the
animation blends in (3 frames), sound 0; at the end routine 1 state 0 and `0x1d3` cleared.
Routine 3 (`0x800609f0`): animation 2 (set 0, 119 frames, down to the floor), sound 3,
`0x800c77b4 |= 0x04000000` (the main loop, `0x80025bf0`, starts the death sequence on it as it
does for Leon's death), then routine 7. **Ported** (`partner_bitten`, `partner_hurt_tick`).

**Her death sequence** (DIEDEMO.BIN): with the follow bit set and her routine 3, `0x80193734`
= 1 and the killer 14 (Ada; 15 Sherry for her type bit 4, `0x801931cc`), which picks DIED0E.DIE
(its picture is DIED00's). No killer is set (`0x800c77b4 & 0x100` clear), so the wait is
skipped (`0x8019059c`) and the camera starts with `FUN_801908fc`'s values: from Leon's hip, 3000
away at his facing, turning 16 a frame, rising 8 faster by 1 a frame; `FUN_80191200` then
follows her part 0. No voice clip (Leon's 0 belongs to his HP). Ported in `main.c` `die_tick`.

**Mode 10's pick** when Leon fires (`0x8005c4fc` / `0x8005c6e4`, `FUN_8006120c`): of the three
she sees the last (so the farthest) within ±0x400 of her facing, else the last of all; one with
HP under 0 (zombies: or status `0x2000`) gives way to `FUN_80061318`: the last other one she
sees that is not the one at Leon (`0x800c79a8`), else that one. Ported (`partner_pick`; the DS
takes the zombie holding Leon for `0x800c79a8`). States 6–10 of routine 1 (`0x8005e5c4` …)
are not reached from her follow code.

**Others that hit her**, each after Leon was out of reach and with the follow bit set: Ivy's swipe
(`0x80104c18`, at each of its four parts; 15, thrown), a vine's lash (`0x80101f64`: 1 or 5, mode 1:
it leaves her 0 HP and she staggers on the spot, state 0 / 1), the moth's ram (`0x80104590`; 20,
thrown). Ported (`partner_hit`, `partner_target`); no room of Leon's disc brings her together with
them.

**No dog eats her.** The throat scene (`0x80101c80`) always takes Leon (`0x800c77f4`), and a dog that
goes for her (`obj+0x227`) never starts it, for either of the two (`0x80104d94`). Only a dog that goes
for Leon but kills her from the front starts it (`0x80104da4`) - with Leon as the victim, which
looks like an oversight; on the DS she dies her plain death there and the game ends just the same.

**G embryo** (type `0x27`, CDEMD0.EMS sector `0x78a`; routines `0x80103570`: init `0x801001cc`,
1 `0x801005c0` - decisions `0x80103590`, actions `0x801035b0` by obj+5 -, 2 nothing, 3 death
`0x80102b90` / `0x80102bcc`). HP by variant: 3 (303's script) 2–3, 2 (laid by the G adult) and
the others 1–2. Variant 0 lies held (status `0x4000`, its parts hidden: it only brings the model
for those 303's adult lays), 1 sits in another object (`0x800c7a18`, Ben in 301; state 3, twelve
steps, below), 2 starts in state 6 at the G adult's
part. Squashed: in states 1, 5, 6 (late) and 7 Leon within 400 walking or running
(`0x800c77f2 & 6`) kills it (routine 3 state 1: blood effects `0x81fa0` / `0x817d0`).

| State | Code | What it does |
|---|---|---|
| 1 crawl | `0x80100674` / `0x801006d4` | speed in bursts (−10 a frame, 30..120, +3 × the burst counter `obj+0x16a` for its first half), the turn `obj+0x15a` built up 4 a frame toward the zone path (12 while turning the other way; it stays when the way is ahead), one time in eight 0x20 away from Leon; after 20–51 frames half the time 5, of those half 7. Leon within 3000 and ±0x80: 2 |
| 2 hop | `0x80100af4` | anim 2, vertical −180 and gravity 15 × frames, forward + 200 (300 at most), turning 0x28 to Leon; anim 3 from the top; landed: 1 (or 7 half the time), forward − 150; Leon within 700 and not held: 4 |
| 4 on Leon | `0x80101348`, steps `0x80100044` | below |
| 5 stop | `0x80102010` | turns 0x100 to Leon slowing (−2 × frames), watches 30–61 frames (turns 0x80 when he is out of ±0x200 until ±0x20); then 1, or backs off (away 8, +10 to 100) |
| 6 laid | `0x8010231c` | 91 frames at the G adult's part 4 (move 12), moving out 5 a frame, half its size, parts 4–9 hidden, part 1 for the first 30; sound 7, falls (+30 a frame); lies 120–151 frames writhing (moves 11, 9 at 60, sound 5), growing 18 of 4096 a frame, then 1 at 80 |
| 7 lurk | `0x80102848` | slows (−5 × frames) turning 0x40 to Leon, waits 60–91 frames; Leon within 2500: lunges (anim 13 by its root motion), then 1 at 100 (80 when he stayed away) |

**On Leon** (state 4; by `obj+6`). Several can sit on him; out of reach of shots until they jump off.

| Step | What |
|---|---|
| 0, 1 | climbs round him (`FUN_80102ae8`: radius 300, 64 a frame), 150 up a frame, to his hip. He still walks about |
| 2, 3 | 60–91 frames swinging to and fro round him |
| 4, 5 | 15–30 frames more, then Leon's routine is 5 (`0x800c77f8`): he is held |
| 6 | to 0x200 beside his face and up to his head, 200 a frame |
| 7, 8 | bites (move 8): `FUN_8003cf38(10)`, its own HP − 1; 45–60 frames at 350 from his head, blood every 4, a sound of 0 / 8 / 10 / 11 every 8 |
| 9, 10 | jumps off (move 3): 100 down and 120 on, falling 15 × frames faster; when that was its last HP 300 / 200, and it dies landing. `0x800c77f0 \| 1`: every other one on him goes to step 9 too |
| 11–14 | Leon killed: move 15, 120 frames round his head from 250 on, 2 closer a frame from 60 on, ever smaller (−15 of 4096), its parts hidden one after the other: it goes down his throat |

He shakes it off in steps 3, 5 and 6: 390–453, less 16 a frame with a new key and 48 a footstep
(`FUN_80101fdc`; `0x800c77f2 & 2` is set when he starts to walk and when a foot comes down,
`0x80039ce0`); then step 9.

*Leon's routine 5* (`0x8010321c`, `0x80103258`, steps `0x801000b4` by his `obj+6`), with the embryo's
third set: 0/1 move 0 struggling, 2/3 move 4 rights himself and is free, 4/5 move 1 and 6/7 move 2
while it goes in, 8/9 move 3 falls (blood at his head at keys 2–14, 5, 45, 48), 10 dead.

**Death** (`0x80102bcc`): move 9, sound 3, effect 0:8 at part 0; weapons 9, 10, 16, 17 flames (5:4), 11
and 14 acid (4:`0xf`); slides to a stop (−20 × frames). Stepped on: three effects 0:8 (`0x1fa0`,
`0x17d0` twice), no slide, no sound. Then all parts melt down in 103 frames (up −40, across +10 of
4096, along the room's axes), red and blue go down to 0x20, the shadow grows 10 a frame and turns
purple. Routine 7 (`0x80102ffc`): 31 frames later what is left turns see-through and fades in 80.

**DS**: `embryo_tick`, `embryo_laid`, `embryo_on_leon`, `embryo_leon`, `embryo_melt` for variants 2 / 3;
it crawls along the facing it had 6 ticks ago (the delay line `obj+0x218`..`0x226`, `0x8010015c`:
`em_was`). A footstep is taken as every 15 ticks of walking (his healthy walk). The body turns green as
it melts (`0x80102ecc`, `0x801030ec`; `melt_colour`); Leon's part 0, then his head go dark while it goes
down his throat (64 / `0x101010`, `leon_blood`). `em27.bin` has five empty parts more (`em2ds.py` `PLAYER_PARTS`): the embryo has 10, Leon's moves
in its third set 15.

**Ben and the embryo** (301, Leon A, event 4; flags 3:`0x40`, 3:`0x42` set, 3:`0x41` clear). Script
function 27 writes `0x9df3` / `0xc248` into the embryo's members `0x17` / `0x18` (a point to crawl
to, x / z; bit 0 of the first starts it) and later waits until the embryo's z is −21000 or more.

- *Ben*, routine 8 (`0x80063184`; `0x44` / `0x46`): room move 0, 175 keys, one a tick, then he
  stays on the last. The shapes of his torso (EMD section 0, `FUN_80048298`) are blended by a
  weight: 512 at first; until key 42 +200 for two ticks and −80 for four, in turns; from key 51
  +200 a tick up to 4096. Blood (effect 0, kinds 0–2) from his torso; blood textures
  (`0x800169f4` / `0x80016b70` / `0x80016c98`) on torso and one arm from key 40, on the head and
  the other arm from 50. The opening is a part of its own (list 15) that moves with the torso
  (`0x800589d0`). Key 70: the embryo's step 5.
- *Embryo*, state 3 (`0x80100c98`, steps `0x8010000c`): 0/1 unseen, waits; 2 writhes in the torso
  (moves 4 / 5, only parts 5–9 seen); 5/6 climbs out along move 6 (60 keys, root motion from the
  torso); 8/9 falls (300 on a tick); 10/11 crawls to the point, turning 16 a tick.
- *Spawn flags* of the people: `0x44` / `0x46` flag `0x200` torn open and bloody, `0x100` bloody;
  Irons (`0x40`, room 300, `0x0a00`) `0x200` the same, `0x800` his other left hand. Irons' own
  scene (`0x8006284c`) is Claire's: not ported.

**DS**: `chest_tick`, `embryo_scene`, `chest_shape` in `enemies/` (`person.c`, `embryo.c`, `shapes.c`); `emXX_chest.bin` from
`tools/em2ds.py` (its docstring has the layout).

### 17b. Sherry as the partner (`0x45`, `0x4f`)

`0x8005f3ec`, ported as `girl_follow` in `enemies/partner.c`. Enemies, modes, zone paths, the sidestep, the turn to
the player's face and the spin are Ada's; she never attacks. By the distance to her goal:

| State | What |
|-------|------|
| stands | from 1500 on she comes along (turns first when it is not before her); within 200 she looks round at the player (set 1's animations 9 / 11 and the next one held), until it is 400 away |
| walks | from 2000 on she runs, within 150 she lines up with the player; sidestep when the player runs at her; round an enemy within 1500; 60 ticks blocked: turns to the player |
| runs | within 1000 she walks; round an enemy within 2000 |
| left behind | at 8000 she is **afraid** (`obj+0x21c & 0x2000`, `follow_afraid`): crouches (set 0's animation 6) and stays down. The player within 3000 brings her up again (the same backwards); an enemy within 6000 makes her walk, within 5000 run away from it, till it is 7000 away |
| blocked | 60 ticks: turns about and runs for 15, 30 with an enemy within 3000 |

While she is afraid no door opens for Claire: message 8, "I can't leave Sherry alone" (`0x8004dcfc`, before
the lock; `enemy_partner_afraid`). Killed, she brings DIED0F.DIE (`enemy_partner_sherry`). In deep water she
walks a third slower.

**What people wear and hold** (`armed`, `draw_worn`): status `0x800` (Ada `0xc00`) gives types `0x41`, `0x42`
(Irons), `0x43`, `0x47`, `0x49` mesh 15 for the right hand, the one with a gun. Ada has mesh 16 at her hip
once flag 3:`0x50` is set (30B); Sherry's pendant is her mesh 15, with flag 4:`0xff` (set in 114, cleared in
10E and 604). It hangs still, the PS1 lets it swing (`0x80017fe8`). Type `0x4b` has no code of its own.
**Marvin turns** (`0x4a`, room 202; `0x80059738`, then `0x80059d0c` / `0x8005a0f0` every tick; `marvin_turns`
in `enemies/person.c`, `turn_mesh`, `turn_over` in `enemies/draw.c`). His meshes 15 and 17-22 are parts 13, 8, 12, 14, 9, 10, 11 again
(table `0x800a03f8`), the same corners with a zombie's skin; 16 is the torn chest every zombie has, 23 the right hand with the gun (status
`0x800`). Status `0x200` lets one skin fade into the other in 127 ticks and goes out at the end; scenes 3 and
10 wait for that (they copy it to member `0x1a` and compare). `0x100`, or `0x200` already at his first tick (he
is met as a zombie), shows the new one at once. The PS1 adds two skins, `0x808080` in all; the DS lays the second
over the first with alpha 0-30, at equal depth (the hand with the gun has other corners: from half way on
it lies over the zombie's and fades). Only then do the DS's polygons blend with each other (`render_frame`).

**Body half widths** (`obj+0x9a`, table `0x80011308`): `0x40`, `0x42` 500; the other men 450; the women 350;
Sherry 250. The one who is played: Leon 450, the women 350, Sherry 250 (`player_half`, main.c `body_half`; at
walls Leon has 400 here).

## 18. Birkin G1 (type `0x30`)

Birkin with the pipe, room 303 of Leon B (script functions 12 / 13, flag 4:`0x39`), overlay
CDEMD0.EMS `0x54f000`, size `0x755c`, at `0x80100000`. Routines `0x801073b4`: init `0x80100434`,
1 `0x80100a88`, hit `0x801047b4`, death `0x80105b00`; state `obj+5` with a check (`0x8010744c`)
and a move (`0x80107484`). HP 500, EASY 400. Variant (`& 0xfff`): 0 the change first, 1 fights at
once (coming back), 2 / 4 room 219's scene actors.

| State | Code | What it does |
|---|---|---|
| 1 walk | `0x80100ef8` / `0x801010c0` | anim 1 (12 in a rage), turns 16 to the path goal and 32 more outside ±`0x338`; +40 out of the camera's area. Within 1500: 5 (3 half the time with cooldown < 10). No cooldown and Leon free: 1801–2999 → 2 (7 in a rage 3 in 4, or after the pipe was stuck), up to 2499 → 7 one time in 4, closer → 3. **Leon hurt or held within 3000 → 4** |
| 2 swing / 7 quick swing | `0x80101238` | anim 4 / 11 (in a rage from key 33 / 17), gives up when Leon gets over 3800 or outside ±`0x52c`; missed: the back-hand (anim 8), after a hit one time in 4. Pipe points 500 / 1100 along part 6 within 900 of Leon: 30 damage |
| 3 chop | `0x801019f0` | anim 2 (rage: from key 10), points 500 / 1000 within 800: 20 damage, Leon on his face (player-control.md, sub 5 from key 5) |
| 4 the killing blow | `0x80101c54` | backs off up to 90 frames to 2001–3299, ±`0x100`, then anim 6; keys 42–45 points 300 / 1100 within 600: **500 damage** whatever Leon is doing. Then his death (Leon's set, anim 28), a second blow, he walks off |
| 5 back off | `0x80102484` | the walk **backwards** 60 frames |
| 6 stuck | `0x801025b0` | the pipe hit a wall (`0x8000`) during a swing: sparks, anim 7; the next swing is the quick one; half the time state 4 at once when Leon is ahead |
| 8 roar | `0x80102700` | anim 17, then he is in a **rage** until he hits |
| 9 flight | `0x801027f8` | to the nearest of five places at the railing (`0x801073dc`), turns to it, anim 16 over it and gone |
| 10 the change | `0x80102bc8` | started by member `0x17`: 120 frames of anim 14, 18 (from key 118 the hand has the pipe), 15 (he grows 30 / 10 / 30 a frame from `0xc28` / `0xeb8` / `0xc28` to `0x1000`), 19 |

**Hits** fill a meter (`obj+0x219`) by weapon (`0x80107530`: 1 4 4 4 10 20 6 7 10 10 20 6 4 20 1 0
20 2; it runs down 1 in 16 frames; none in a rage). At 12 he reels (anim 9 / 10), then roars.
The first time below 200 HP he reels once more and stays in a rage from then on. **Death**: kill
flag at once, reels, gets up, one last swing with the back-hand (30 damage), then state 9.

The swings and the chop never kill (`FUN_8003cf38(n, 1)`: 0 HP at least), they knock him down;
only the killing blow does.

`FUN_8001581c`'s 4th parameter 1 and `0x10000` in `FUN_800289d4` play an animation backwards.

**DS**: `g1_tick` / `g1_shot`; the hand without the pipe is mesh 16 (`EXTRA_LISTS` in `em2ds.py`).
**The change** goes by shapes (`FUN_80048298`, weights at the part's record): before it chest,
shoulder, arm and hand (parts 1, 2, 4, 5) are still a man's; the shoulder trembles from the last 40
frames of step 3 on, bursts at key 15 of anim 15 (five effects at part 2), and from key 21 the parts
go over to their new shape. In step 5 the eye on part 4 opens and looks to both sides. Its iris is
moved like on a spring (`0x80106804`), after a hit it swells and looks away (`0x80106dc0`). Weapons
leave the same kind of marks as on G2 (`0x80104cf0`–`0x801051d0`, `weapon_marks[]`).

**Room 219** (variants 2 of A, 4 of B; `obj+0x1d4` driven by the script): A, he puts the embryo into
Ben's mouth: it grows out of his hand (mesh 17), goes over to Ben (mesh 18), and is dropped at the
end. B, he only comes, looks and leaves. `g1_scene_tick`.

**DS**: `g1_looks`, `g1_tremble`, the change in `g1_tick`. The iris moves the texture of its page, not
single faces. Leon cut down: at key 5 his head gets 64 / `0x202030`, part 0 128 / `0x101030`
(`0x80106760`; `leon_blood`). As he screams at the end of the change six
faces of G1's own head (part 3) show other places of the texture (`0x80106bd8`, script `0x8010750c`;
`g1_face_tick`, seen in melonDS). The rest not checked in the game yet.

## 19. Birkin in 509, Leon B (type `0x33`)

The other scenario's second form: room 509 sets it instead of `0x31` when flag 1:1 is on (kill flag
7:`0x17`). Overlay CDEMD0.EMS `0x5f3000`, size `0x65f4`, at `0x80100000`. Routines `0x80106388`: init
`0x80100284`, 1 `0x801004c8` (states `obj+5` at `0x801063a8`), hit `0x801035b0`, death `0x80104384`,
4 scenes `0x801049dc`. HP 900, EASY 750. Variant 1 has changed already, 2 is a scene's. He does
not use the room's floor plan alone but its path zones (0-10).

| State | What it does |
|---|---|
| 0 the change | driven by member `0x17` = 1, 2, 3 (function 7 of the script). At the end of anim 5 he roars (6), parts 20-22 grow in height `0x100` a frame, and 30 frames later he sets **member `0x18` = 1, which the script waits for** |
| 1 stands | 60 frames |
| 2 walks | anim 1, enraged 3; turns 24 to the path goal (32 beyond 5000). 20 frames stuck at a wall: up to 45 frames in the zone's own direction (`0x80106344`). Then the checks below |
| 3 spins | 64 a frame up to 32 frames on the spot, twice the animation speed; Leon within 4500 but outside ±`0x400`, 6 in 16. Three times running the same way: round the other |
| 4 swing | anim 7 (one arm) or 8, by the side Leon is on; 4000 / 3000 away, each arm has its cooldown. 4 in 16 the other arm follows at once. Parts 13 / 19 within 1700 / 1500: 20 damage, **Leon is thrown** (his routine 5, `0x80104fa4`: hurt move 3 / 4, 600 a frame less 90 each, along the room's x whatever way he faces) |
| 5 chain | only enraged, under 3000: anim 9. Part 9 within 1200 (10 damage) seizes him, then 10, 20 and 20 with the knock-down; Leon hangs on the parts the frame flags name. Missed: anim 12. Either way the rage is over |
| 6 kill | Leon under 20 HP and facing him, 3500: anim 6, 11, part 6 within 1200: dead (set 2, anim 6); from behind 10 damage |
| 7 leap | 3 in 16 when Leon's zone is not "near" his (`0x8010641c`, below 450 HP `0x80106495`): up to the ledge (5000, -6000, -16600), a while out of sight, longer the farther Leon is, then down into the zone by him (`0x80106410`) |
| 8 staggers / 9 roars | `obj+0x226` (40) used up: above 600 HP (EASY 500) anim 4 and maybe a leap, below anim 6 and he **runs** until his chain is over |

**Hits** never stop him; they take from `obj+0x226` by weapon (`0x8010655c` / `0x80106570`), not
while Leon has under 20 HP. **Death**: anim 4, runs in the zone's direction to the shaft's wall,
climbs the rail (17, 18, 19), jumps (15), leaps (20) and flies up 180 a frame out of the picture.

**Looks**: in the change the whole body goes from 3480 to 4607 of 4096 and settles at 4095
(`obj+0x176`), eight parts from their first shape to the second (`FUN_80106238`), the eye on part 11
opens. Afterwards the chest (part 2) breathes between its shapes 2 and 3 (`0x80105794`). The eye
(`0x80105410`) goes up and down and to the side Leon is on; `obj+0x228` = 1 wanders at random
(`0x8010554c`), 2 shuts and opens it again after a hit (`0x801055f8`). A shotgun's blood goes on
through him at part 9 (`0x80103cb8`), the spark shot leaves sparks for 45 frames (`obj+0x219`).

**Leon killed** (`0x80105208`): `0x80104f64` only flings him. On keys 120–131 of move 6 (frame flag
`0x10000`) his head (part 8, a woman's parts 15–18 too) is switched off - it does not fly, there is only
blood at it - and parts 0, 9 and 13 get 64 / `0x101020`. `0x80027f10` moves parts with flag `0x20`; no
overlay of an enemy sets that on Leon's.

**DS**: `gb_spawn` / `gb_tick` / `gb_shot`, `gb_change`, `gb_looks`, `gb_marks`; the head goes with
`game_player_head_torn(100, ..)`, the blood with `leon_blood`. Not ported: variant 2. After 300 frames without
a wall he climbs where he is. Not checked in the game yet.

**Bodies** (`FUN_800330d8` / `FUN_800328d4`): every figure is an upright cylinder, radius
`obj+0x9a`, half height `obj+0x9e`; whoever moves is put back out of the other by the overlap
(Leon 450). `bodies()` holds them, `push_out` moves the enemy out of Leon and
`enemy_blocks_player` stops Leon at them; without it they walked through him and swung past.

| Type | Radius (`obj+0x9a`) |
|---|---|
| `0x22` / `0x24` licker on the floor | two: 592 at 672 ahead, 384 at 96 behind |
| ... on a wall (`0x801010d0`), under 3600 up | three: 384 at 672 ahead, 384 at 96 behind, 896 at 1024 ahead; Leon gives way, not the licker |
| `0x23` alligator | three: 600 at 3000 ahead, 1450 at 450, 950 at 1900; nobody moves it (status bit 4) |
| `0x25` spider | 1000 |
| `0x28` G adult | 1300, and 800 each at parts 3 and 18 |
| `0x2a` tyrant / `0x2b` second tyrant | 700 / 1000 |
| `0x2e`, `0x39` Ivy | 700 at 800 ahead, 800 behind on its second front (section 11) |
| `0x30` G1 / `0x31` G2 / `0x33` | 800 / 900, growing to 1100 in the change / 1100 |
| `0x34` last form | 1100, growing to 1400, at 400 ahead; and 1000 at part 26 |
| `0x36` the last Birkin | 6000 at 2000 behind its place, and one at the mouth that goes ahead when it snaps |
| `0x37` tentacles | 800 at part 3, 600 at parts 2 and 1 and between them, 500 up and down |
| zombies | 350: with Leon the 800 of `CONTACT_DISTANCE`, which all types not listed use here |

The DS does not animate the growth.

**Among each other and at walls** (`step_to`, `put_apart`, `stand_aside`; main.c `game_push_out`): every
tick an enemy does its whole step, is put out of all the others' cylinders by the overlap (their
radii added: two zombies keep 1000) and then out of the room's boxes with flag `0x400`
(`FUN_80033224`, `FUN_80048964`): a circle of `obj+0x90` round its first cylinder's middle. It
slides along walls and round others, where the DS stopped it before.

| Type | Radius for the others | For walls |
|---|---|---|
| zombie, standing / on the ground | 500 / 200 | 500 / 200 |
| `0x20` dog, at 500 ahead | 0: the others' alone, two dogs pass | 600 |
| `0x21` crow (not in the air) | 350 | old test |
| `0x25`, `0x2a`, `0x30`, `0x31` | table above | 800, 700, 800, 900 |
| `0x28`, `0x2b`, `0x33` | table above | 1300, 1000, 1200 |
| `0x3a` moth (not in the air) / `0x3b` larva | 800 / 100 | 800 / 200 |
| lickers | table above | old test (PS1 1000 at 672 ahead of part 1) |

Pushed by nobody: the alligator (status 4), embryos, small spiders and dead ones (status 2), the last
form (only by object 0) and the train. *Not the PS1's:* a box an enemy already stands in does not push
(windows), a zombie comes out of a box by 60 a tick, nobody is put within 100 of a box (then
`game_blocked` and `crowded` decide as before), and a height difference of 3000 stands for the
half heights. The lickers keep the old wall test because 1000 held them fast in the halls of 605 and
616. The second tyrant's and Ivy's own steps still use `crowded`. Zombies meet Leon at 800, not at 950.

**Who knocks Leon down** (player routine 2, sub 4 / 5): only G1 and `0x33`. All others set sub 2 / 3
(front / back) or 0 / 1 (light).

## 20. Open points

- The G adult's eye on part 1 stands still (section 16).
- The licker has no scene of its own for Leon: its table for him (`0x80114520`) is empty on the
  disc, and it never puts him into routine 5 / 6.
- `FUN_8003cf38`'s second argument 1 (a hit that never kills) is `game_player_damage_spare`. Ivy's swipe (`0x80104b48`) passes bit 15 of `obj+0x238`; nothing found sets it.
- Ivy: the partner is not hit.

## 21. The last Birkin (types `0x36`, `0x37`)

Room 704, the train of Leon B. `0x36` is the body (enemy 0, overlay at `0x80100000`), `0x37` the
four tentacles (enemies 1-4) that hang on its head part. Code: `gm_*` in `enemies/train.c`, `gt_*` in `enemies/tentacle.c`.
The body fills the carriage and only moves along x; the script's facing is overwritten with 0.

**Models** (`tools/em2ds.py`):
- *Skins.* Mesh 0 of both bends over several parts: each corner has a matrix blended from two
  parts (`emXX_skin.bin`: 9 matrices for the body, 14 for a tentacle). `gm_skin` puts them into
  matrix stack slots 16 and up, the mesh's display list restores one per corner.
- *Head shapes.* Mesh 2 has four further shapes (EMD section 0, `FUN_80048298`). `gm_shape`
  writes the corners in the display list anew from the rest shape plus the weights (4096 = 1).
- *Texture.* 512 wide with three palettes: page 0 is 256 wide, pages 2 and 3 are 128
  (`TEXTURE_PAGES`). All other types have one 128 page per palette.
- The parts past the skeleton of two (head, mouth and the lumps) are added from its init
  (`0x801003cc`, `EXTRA_PARTS`).

**Body states** (`obj+5`):

| State | Code | Does |
|---|---|---|
| 0 wait | `0x8010096c` | 120-151 ticks; every 16 a free tentacle strikes; then advances or goes back, by its place and the distance |
| 1 advance | `0x80100d1c` | pulls itself along by the four tentacles, up to x 12000 |
| 2 enter | `0x8010111c` | the scene of function 6; starts with trigger bit 0 |
| 3 back | `0x8010181c` | creeps back, down to x 4000 |
| 4 kill | `0x80101ab4` | bites Leon to death (500) |
| routine 2 | `0x80102adc` | flinches back |
| dying | `0x80102be8` | sets trigger bit 1 (function 7 goes on), tears off the tentacles, sinks down |

**Head** (`obj+0x218`), its own machine over the shapes' weights: 0 sways, 1 snaps, 3 the
entrance, 4 chews, 5 dies. It snaps when Leon is within 6000 in front of it: 40 HP, never the last
one, if he is within 1500 of the mouth. With no health left he is bitten to death instead.

**Tentacle commands** (`FUN_80104c94` writes them): 0 drawn in, 3 blow from the side, 4 waves, 5
comes out, 6 goes in, 7 one blow while out, 8 / 9 / 0xa / 0xf the entrance, 0xb grips the floor or a wall
while the body advances, 0xd sweeps the floor, 0xe torn off. The body orders 3 and 0xd
(`0x801053c8`).

| Blow | Damage | Leon (his routine 5, `0x801056e8`) |
|---|---|---|
| 3 | 15, can kill | staggers; farther than 6000 from it he flies back until a wall |
| 0xd | 15, never kills | swept off his feet |
| 0xd again while he falls | 10, never kills | knocked on |

Leon's moves are the tentacles' third set (`game_player_swatted`, `main.c`); the bite's are the body's.

**Hits.** HP 600, EASY 400. The tentacles have −1 and cannot be hurt or aimed at. Each weapon
adds points (`0x80105407`: 5, 14, 20 or 1); one goes every 16 ticks, at 15 it flinches. While it moves
(`GMF_FIRM`) it does not flinch, and a deadly hit only takes effect at the end of the move. Leon's
line is tested against its big cylinder (`hit_bodies`), not its place, which lies far inside.

**Checked** on the Mac only (enemy_host, cutscene_host, and pictures drawn from the display lists
by a small rasterizer): entrance, blows, bite, death and the script to the end of function 7.

**Looks:**
- *Eyes* (`0x80104de8`, records `0x80105364`): the irises of the head's two eyes are some faces of its
  page 3 only (17 triangles and 6 quads, lists `0x80105340` / `0x80105350`). Each gets a new aim within
  15 texels every 16 keys (`0x801001a0`), both look straight ahead once it dies. `gm_find_eyes` keeps
  where their 75 texture places are in the display list, `gm_eyes_draw` moves them.
- *Colour* (`0x801034b8`): dying, parts 0-2 go from 128, 128, 128 to 48, 48, 64, one every other tick.
- *Shadow* 4000 x 4000 for the body.
- `0x223` / `0x224` (`0x80104cac`) is no switch of part 3 but the shaking of the picture (`gm_shake`),
  and `0x8010510c` no wobble but the blood of a body shot dead on the way (in `gm_tick`).

**Left out:** the shadows of the tentacles.

## Tools

```bash
# symbols + the overlay argument for an enemy type (type in hex, slot 0/1, prefix)
python3 -I tools/research/overlay_symbols.py SLES_009.72 PL0/PLD/CDEMD0.EMS 20 0 em20 > sym_em20.txt 2> ovl_em20.arg
python3 -I tools/research/psxexe_to_elf.py SLES_009.72 dog.elf sym_em20.txt $(cat ovl_em20.arg)
```
