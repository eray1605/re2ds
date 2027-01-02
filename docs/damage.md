# RE2 (PS1, SLES-00972) – hits and weapon damage

Sources as in [player-control.md](player-control.md) and [enemy-zombie.md](enemy-zombie.md).
**observed** = in the code as written, **assumed** = interpretation.

---

## 1. Sequence of a shot

1. **Pick the target** – `FUN_8003ed74` when the weapon is raised (observed):
   - walks all active enemies (HP ≥ 0, no flags `0xc000` in `+0x10e`),
   - checks the line of sight (`FUN_8004d000`),
   - takes the **nearest** enemy, optionally only up to a maximum distance,
   - enemies with flag `0x2000` (lying or crawling) are only taken if there is no other,
   - without a target `+0x1b4` points at the player himself.
2. **Classify the aim height** – `FUN_8003ef98` (observed): compares the target's height with
   the aim posture and sets the upper 3 bits of the player flag word. This picks one of
   3 shot shapes per weapon (table `0x8009ea60 + weapon*0x18 + shape*8`).
3. **Use up a round** – the handler from `0x8009f070[weapon]`, mostly just `FUN_80065594`.
4. **Hit check** – `FUN_8003dd8c`, in the frames the shot shape gives (a list of pairs
   `(box set, frames)` at the entry's second word; box set `0xFF` = a pause of that many
   frames, frames `0xFF` = the end, box set `0xFE` = loop for continuous fire). Walked from
   the shot's first frame (observed, `FUN_8003dd58` sets it up, the fire routine
   `0x800403ec` calls the check every frame): the handguns and the magnum check once, the
   custom magnum on frames 1, 2, 3, the shotgun on 1, 3, 5
   (`00 01 ff 01 00 01 ff 01 00 01 ff 01 00 ff`), the custom shotgun on 1, 3, 5, 7. Each check
   damages the nearest enemy not locked, and the hit locks it for 15 frames: so the shotguns hit
   up to three / four enemies in a row, the custom magnum three. **DS:** `Weapon.hit_keys`
   (main.c), `Enemy.hit_lock` (enemies/state.h).

### Hit check (`0x8003dd8c`, observed)

For every enemy that
- is active and has HP ≥ 0,
- **has no hit lock right now** (`+0x1d3 == 0`, see recoil below),
- is in the line of sight,

up to **3 test boxes** of the shot shape are tested (`FUN_8003e914`): 0 near, 1 middle, 2 far.
The point tested is the middle of the enemy's first cylinder (`+0x84` / `+0x8c`: its place and
the offset `+0x94` ahead). A box has four halfwords `x0, z0, length / 4, half width / 4` in the
shooter's frame (x along his facing). Every half width grows by the enemy's radius `+0x9a`, only
the near box's length by `+0x1ee`. A box farther away that holds the enemy replaces the result of
the one before, also when it meets nothing that can be hit. Of all enemies hit **only the
nearest** takes the damage. Real sizes (from – to, half width):

| Weapon | Aim | near | middle | far |
|--------|-----|------|--------|-----|
| handguns, sub machine gun | straight | 200–4200, 1500 | 4200–8200, 2000 | 8200–38200, 2500 |
| | up / down | 100–4100 | 4100–8100 | 8200 / 8100, 10000 long |
| magnums | straight | 200–4200, 500 | 4200–8200, 600 | 7200–37200, 700 |
| | up / down | 100–4100 | 4100–8100 | 8100–18100 |
| shotgun | straight | 200–4200, 2500 | 4200–8200, 3500 | 8200–38200, 4500 |
| | up | 100–3100, 2000 | 3100–9100, 3000 | 9100–19100, 4000 |
| | down | 100–4100, 2000 | 4100–8100, 3000 | 8100–18100, 4000 |
| custom shotgun | straight | 200–4200, 2500 | 4200–8200, 4000 | 8200–38200, 5000 |
| | up | 100–3100, 2000 | 3100–7100, 3500 | 7100–17100, 4500 |
| | down | 100–4100, 2000 | 4100–8100, 3500 | 8100–18100, 4500 |
| spark shot | all | 200–9200, 2000 | – | – |
| gatling gun | straight | three boxes 200–30200, 2000, at the heights straight, down, up | | |

Grenade launcher, bowgun, flamethrower and rocket have none: what they fire hits by itself.

**Heights** (`FUN_8003e750`): the enemy's y minus the shooter's must lie in a range `a..b` of the
damage row: `+8` aimed up, `+0xc` straight, `+0x10` down (y down is positive). With
`t = (b - a) / 3` the middle and far box lie `t` and `2t` higher when aimed up, lower when aimed
down; straight all three are the same. On a level floor a shot aimed down therefore only
reaches the near box, and the handguns aimed up (-5000..-2000) pass over a zombie. The zone goes
by the third of the range: masks `0x8009ef14`, for each third (from below) the first bit the
enemy has set in `obj+0` bits 26-28 (1 legs, 2 body, 4 above):

| | lowest third | middle | top |
|---|---|---|---|
| y below `b` by | less than t | t–2t | more than 2t |
| up, down | 4, 2, 1 | 2, 1, 4 | 1, 2, 4 |
| straight | 4, 2 | 2 | 1, 2 |

None: no hit. The bits: zombie 3, on the ground 1; dog 3, lying 1, in its leap 6; crow 2; licker
by its height (`+0x232`, `0x8010e4e8`): low on the floor 1 (3 while Leon holds a shotgun),
raised 3, wall 6, ceiling 4, falling 0; spider 3, ceiling 4, wall by height 7 / 6 / 4; moth 3,
flying or on a wall 6; tyrants, alligator, `0x33`, `0x34` 7. So a low licker or a crow on the
floor is only hit aimed down, one on the ceiling only aimed up. A zombie on the ground
(`0x80100380`) also cannot be hit aimed straight / up unless it is 1000 / 1500 lower (not for
the spark shot and the gatling gun).

**DS:** `enemy_hit`, `hit_body`, `shot_boxes`, `shot_zone` (enemies/hit.c), `hit_windows` (hit_tables.h).

### Hits by a box of their own (`FUN_800439f0`, observed)

The knife, each flame and the rocket ask for a box at a point: from, length, half width, all but
the first grown by `+0x1ee`; the middle of the enemy's cylinder must be in it and the point within
its half height `+0x9e` + 100 of its middle `+0x98`. No line of sight. The damage is the one
from near. The first enemy in the list is hit, with flag `0x10000` all. Zone 1; with `0x20000` 0 below
half its middle, 2 above one and a half (bit 4 only); with `0x40000` 0 on the same floor.

| | From – to, half width | Flags | When |
|---|---|---|---|
| knife (`0x8003f7d4`) | -200–800, 500, 200 under the hand | `0x20000`, aimed down `0x60000` | keys 7-11 of the slash; sound 6 |
| flame (`0x80022b0c`) | -1400–200, 800 | `0x20000` | every tick until it meets something |
| rocket (`0x8001f0c4`) | -800–800, 800 | `0x30000`, then at the floor `0x20000` | every tick |

**DS:** `enemy_hit_box` (enemies/hit.c), `knife_tick`, `game_flame_hits`, `rocket_tick` (main.c).

### What a hit does

Then (observed):

```c
entry = damage_table[enemy->type][weapon - 1];           // 20 bytes, see 2.
dmg   = (entry.w0 >> (box * 10)) & 0x3ff;
enemy->hp -= dmg;                                         // +0x156
enemy->previous_routine = enemy->routine;                 // +0x1fc
enemy->routine0 = (enemy->hp < 0) ? 3 /*death*/ : 2 /*hit*/;

zone_counter[zone] -= (entry.w1 >> (box * 3)) & 7;        // +0x153/+0x152/+0x151
if (zone_counter[zone] < 0) zone_counter[zone] = 0xFF;    // zone destroyed

enemy->hit_kind = box * 3 + zone;                         // +0x1d2
enemy->routine1 = weapon;                                 // +5: the reaction depends on the weapon
enemy->lock     = (entry.w1 >> (box * 7 + 9)) & 0x7f;     // +0x1d3, recoil / lock time
direction_flags = 0x20 / 0x40 / 0x80 by the angle player → enemy
```

---

## 2. Damage tables

Pointer table per enemy type: `0x8009ebe8[type]` (observed). Zombies:

| Enemy types                  | Table        |
|------------------------------|--------------|
| `0x10`–`0x14`, `0x18`–`0x1F` | `0x8009c470` |
| `0x15`–`0x17`                | `0x8009c5d8` |

The others have their own (types without one use the zombies'):

| Type | Table | Type | Table | Type | Table |
|---|---|---|---|---|---|
| `0x20` | `0x8009c740` | `0x27` | `0x8009cfb0` | `0x31` | `0x8009daf0` |
| `0x21` | `0x8009c8a8` | `0x28` | `0x8009d118` | `0x33` | `0x8009dc58` |
| `0x22` | `0x8009ca10` | `0x29` | `0x8009d280` | `0x34` | `0x8009ddc0` |
| `0x23` | `0x8009cce0` | `0x2a` | `0x8009d550` | `0x36` | `0x8009e090` |
| `0x24` | `0x8009cb78` | `0x2b` | `0x8009d6b8` | `0x3a` | `0x8009e1f8` |
| `0x25` `0x26` | `0x8009ce48` | `0x2d` | `0x8009d3e8` | `0x3b` | `0x8009e360` |
| `0x2e` `0x2f` `0x39` | `0x8009d820` | `0x30` `0x32` `0x35` | `0x8009d988` | | |

E.g. the magnum does 900 to a zombie but 90 / 88 / 85 to G1, 81 / 78 / 75 to Mr. X.

Each entry: 20 bytes per weapon (weapon id 1–18):
`w0` = 3 × 10 bits of damage (near/middle/far), `w1` = 3 × 3 bits of zone damage + 3 × 7 bits
of lock time, then 6 × s16 (assumed: height / range limits of the zones).

### Zombie (standard, `0x8009c470`) – observed

| Id | Weapon             | Damage near / middle / far | Zone near/middle/far | Lock |
|---:|--------------------|----------------------------|----------------------|-----:|
| 1  | knife              | 3 / 0 / 0                  | 4 / 2 / 0            | 15   |
| 2  | H&K VP70           | 16 / 15 / 14               | 4 / 2 / 0            | 5    |
| 3  | Browning           | 16 / 15 / 14               | 4 / 2 / 0            | 5    |
| 4  | custom handgun     | 16 / 15 / 14               | 4 / 2 / 0            | 1    |
| 5  | magnum             | 900 / 900 / 900            | 2 / 1 / 0            | 15   |
| 6  | custom magnum      | 900 / 900 / 900            | 2 / 1 / 0            | 15   |
| 7  | shotgun            | **200 / 60 / 40**          | 2 / 1 / 0            | 15   |
| 8  | custom shotgun     | **300 / 80 / 60**          | 2 / 1 / 0            | 15   |
| 9  | grenade launcher   | 200 / 50 / 10              | 2 / 1 / 0            | 15   |
| 10 | GL flame rounds    | 200 / 50 / 5               | 2 / 1 / 0            | 15   |
| 11 | GL acid rounds     | 200 / 50 / 10              | 2 / 1 / 0            | 15   |
| 12 | bowgun             | 30 / 30 / 30               | 2 / 1 / 0            | 0    |
| 13 | Colt SAA           | 16 / 15 / 14               | 4 / 2 / 0            | 5    |
| 14 | spark shot         | 60 / 60 / 60               | 2 / 1 / 0            | 15   |
| 15 | SMG                | 4 / 4 / 4                  | 2 / 1 / 0            | 1    |
| 16 | flamethrower       | 15 / 15 / 15               | 2 / 1 / 0            | 5    |
| 17 | rocket launcher    | 900 / 900 / 900            | 2 / 1 / 0            | 15   |
| 18 | gatling            | 8 / 8 / 8                  | 2 / 1 / 0            | 2    |

### Zombie types `0x15`–`0x17` (`0x8009c5d8`) – differences

These types are much tougher against handguns and shotguns:

| Weapon               | Damage near / middle / far |
|----------------------|----------------------------|
| handguns, Colt       | 11 / 10 / 9                |
| shotgun              | 60 / 40 / 30               |
| custom shotgun       | 80 / 60 / 50               |
| grenade / flame      | 80 / 50 / 10 (or 5)        |
| bowgun               | 25                         |
| spark shot           | 41                         |
| SMG                  | 3                          |
| flamethrower         | 12                         |
| gatling              | 6                          |

Magnum, rocket launcher and GL acid stay the same.

### Shots to kill (standard zombie, derived)

Zombie HP on NORMAL 50–128 (+15 in rooms with fewer than 4 objects), mostly about 80; on
EASY 28–100, mostly 54 (see [enemy-zombie.md](enemy-zombie.md)): about 6 handgun hits on
NORMAL, 3-4 on EASY. A hit kills as soon as the HP drop **below 0**:

| Weapon                | 50 HP | 80 HP | 128 HP |
|-----------------------|------:|------:|-------:|
| handgun (near, 16)    | 4     | 6     | 9      |
| shotgun near          | 1     | 1     | 1      |
| shotgun far           | 2     | 3     | 4      |
| SMG                   | 13    | 21    | 33     |
| magnum                | 1     | 1     | 1      |

---

## 3. The zombie's hit reaction (`0x80104e80`, observed)

1. **Let go of the player:** if exactly this zombie holds the player, the player is released
   at once (player routine back to 1, grab flag off).
2. **Lying zombie** (`+0x21a & 2`): state 5/6, plus effects per weapon:
   - GL flame (10): the zombie burns (`FUN_80106068`, flag `0x800`),
   - GL acid (11): `FUN_80106250`,
   - grenade (9): `FUN_8010634c`,
   - spark shot (14): `FUN_80106450`,
   - flamethrower (16): burns from the 10th hit on (counter `+0x23a`, checked ≥ 9 before it
     counts the hit; the normal flinch `0x80105378` does the same standing).
   Burning is the HP loss every 8 frames from the walking routine.

   **Acid (`FUN_80106250`, observed):** `+0x21a | 0x1800`. Fumes (core effect 4 sub `0xf`) at the
   chest (6000), part 12 and part 3 (4000 each, not where the part is off); the parts' colours
   become 40 40 1e (0, 1, 8), 50 50 28 (2, 5) and 60 60 32 (9, 12). Called by the recoil (near
   box: hit table rows 9-11 at `0x8010c8a8` + 36 each, all `0x80105b00`), on the ground, by a
   crawler's hit and by a killing hit; the middle and the far box only bend it. While `0x1000` is
   set the chase and the lunge turn it by 64 - `rand` / 2 every frame, and it loses 1 HP every 8
   frames without the burning one's quicker pace. At 200 damage from near no zombie (at
   most 143 HP) lives to reel and lose an arm; what sways is one hit on the ground from farther
   off (50 or 10 damage), when it is up again.
   - First recoil (`0x80105d50`), half the time: a forearm and its hand (parts 10-11, flag
     `0x20`; or 13-14, `0x40`, which clears `0x20`) **melt** for 50 frames, gain 5, fumes 3000 / 2000.
   - Death by acid (`0x80108660`), half the time: the head melts, 30 frames, gain 10, fumes 4000;
     such a one does not crawl on (`0x80108890`).
   - **Melting (part flag `0x10`):** `0x800282dc` adds the gain (part `+0x9c`, `+0x9d`) to `+0x98`
     (triangles) and `+0x9a` (quads) while the counter `+0x9e` runs; with its bit 15 set the part
     then drops off, 30 faster a frame, and is gone at the first touch of the floor (`0x80028098`).
     `0x8002cf24` / `0x8002d294` draw each polygon's first corner that much lower in the room, not
     below the floor.

   **Grenade and rocket (observed):** `FUN_8010634c` leaves two flames (chest 10000, hips 5096,
   both 200 up) and the charred colours, but no status `0x80`: no HP loss, no quicker pace. The
   grenade does it on the ground and when it kills, the rocket when it kills from near. Tables for
   9 / 17, near box: the legs zone `0x80107378` (legs off, alive or dead); dead otherwise
   `0x80108b2c`: the rocket tears off head and arms, the grenade a quarter of the time
   (`0x80108c34`), else it throws the zombie back (`0x80109550`), as the rocket does from the middle.
   **DS:** `weapon_burns`, `zombie_acid`, `acid_arm`, `acid_dies`, `zombie_melts`, `melt_tick`,
   `melt_list`, `grenade_burns`, `burn_drain`; the melting moves with the game's ticks.

   **Burning (`FUN_80106068`, observed):** status `+0x10e | 0x80`, `+0x21a | 0x800`. Three
   flames follow its parts (`FUN_8001b8fc` with the part's matrix; core effect 5 sub 3, which
   loops): by `rand & 1` the chest (parameter 10000, offset 0/200/0), the head (5000) and the
   hips (part 3, 5096, 200 up), or the chest (10000), the hips (5000, 200 up) and a leg
   (part 6, 5096, 200 down); a part whose flag word bit 0 is clear (shot off) gets none.
   Unless the weapon (`obj+5` in the hit routine) is the flamethrower, the parts' colours go
   down to 0x40 (chest, hand parts), 0x48, 0x50 (head, arm), 0x70 (parts 2 and 5) of 0x80:
   charred. The flag `0x80` makes the chase and the lunge skip a key like the fast zombies
   (`FUN_80029e00`); every 8 frames (`+0x236 & 7`) they turn by 64 − 128 × ((rand >>
   (rand & 3)) & 1) and take 1 HP; below 0 it dies (routine 3, hit kind 4, the normal death
   `0x80108470`, which keeps it alight). The GL flame round (10) sets it alight on the
   ground, in the near box (its hit table: the recoil `0x80105b00`) and with a killing hit.
   **How long it burns (observed):** the flames loop for good, on the body too; only a part
   shot off takes its flame along (`FUN_8001c8e8`), and handler 25 (`0x8001f3ec`) puts out one
   under a water surface (`0x8004ef44`). The body (routine 7, `0x8010a74c`) with status `0x80`
   goes on darkening: every 4 frames all 15 parts' colours − 1 until the chest's is `0x10`.
   **DS:** `zombie_burn`, `burn_flames` (handles `FIRE_FX` + slot × 3), `burn_drain`, `body_dark`, `flames_out` (each flame whose own height is under the water of the AOT it is in goes out for good; HP loss and darkening go on, as on the PS1);
   the darkening as one dimming of the whole model (`CHARRED_DIM`).
3. **Falling over:** a counter `+0x223` (start 16–31, for a third of the zombies 32–47)
   decides whether a hit knocks the zombie down (then state 5). If the counter is 0 (or ≤ 23
   with flag `0x40` in `+0x10e` and not the knife), the first such hit only sets a mark
   (`+0x222 = 1`); the **next** one knocks it down. With the **knife** it falls on the first.
   The weapon's own value is taken off per hit (`0x8010ca57`, DS `stagger_hit`).
4. **Shooting off an arm:** if zone 1 (`+0x152`) is destroyed and the hit came from the side
   (`0x40`/`0x80`), an arm falls off: flag `0x20` (one side) or `0x40` (the other side),
   sound 9, the severed part as an effect. **Without that arm the zombie cannot grab on that
   side any more.** The chase state checks this, observed.
   In detail (`0x801051c8`): only on its feet, alive, not out of stagger and with both arms
   left. Side `0x80` (attacker 45–135° to one side) → parts 13/14 fly off and flag `0x40`,
   else parts 10/11 and `0x20`: 200 up, 10 against its facing, 50 a frame faster down. Half
   the time (not for type `0x1e`) the upper arm becomes mesh 15, a stump.
   **In the grab** (`0x80102948`, 1 in 16 when Leon pushes it away) a whole arm comes off
   (`0x8010c138`) and stays half way to Leon for 60 frames, bleeding every 4th. Here the PS1
   notes the *other* arm as lost (part 9 with `0x40`, part 12 with `0x20`); kept on the DS.
   **DS:** `shoot_arm`, `tear_arm`, `drop_parts`. Hits aimed down count for the legs, all
   others for the upper body. A loose part turns flat in 16 ticks, bounces at a quarter of its
   speed (`0x8002802c`) and is gone at its second touch of the floor (`0x800280c4`): all parts
   with bit `0x20` (`0x1062`; also the arms of `0x80108d9c` and a crow's, `0x80102f1c`). A dog's
   (`0x801042d4`) have `0x4a` and burst. Meshes 15 and 16 (the torn chest) are display lists behind those of the
   bones (`tools/em2ds.py`, `EXTRA_LISTS`). The DS shows one loose piece per enemy.
5. Then a jump into the actual hit animation:
   `0x8010c764[weapon*9 + hit_kind]` (standing) or `0x8010ca0c[weapon]` (crawler).

### Body zones

Derived from the model parts that fall off when the zone is hit (see 4.):

| Zone | Counter  | Start | Meaning                                                 |
|------|----------|------:|---------------------------------------------------------|
| 0    | `+0x153` | 13    | **legs** (parts 3, 5, 6 fly off → crawler)              |
| 1    | `+0x152` | 13    | **upper body**: arms (parts 9/12) and head (part 8)     |
| 2    | `+0x151` | 13    | cannot be hit on zombies (mask bit missing)             |

With a handgun from near (4 per hit) a zone is destroyed after **4 hits**, with the shotgun
(2) after 7.

### Hit lock

`+0x1d3` gets the "lock" value from the table. While it is not 0, the hit check ignores this
enemy (observed). Rapid-fire weapons therefore have low values (SMG 1, gatling 2), single
shots higher ones (handgun 5, shotgun 15). It drops by 1 per frame in the enemy's entry
routine (observed for the dog and the crow, see [enemy-others.md](enemy-others.md)).

---

## 4. Hit animations, death and head shots

### Dispatch (observed)

Both routines (hit `0x80104e80`, death `0x80108190`) end in a jump through a table
`[weapon * 9 + box * 3 + zone]` - the weapon is `obj+5` of routine 2, box × 3 + zone the hit
region `obj+0x1d2` (0..8):

- hit, standing: `0x8010c764` – crawler: `0x8010ca0c[weapon]` (always `0x801077c8`)
- death, standing: `0x8010ca48` – crawler: `0x8010ccf0[weapon]` (always `0x80108954`)

The death routine also counts every killed enemy once in `0x800cc2bc` (assumed: statistics
for the final ranking) and releases a grabbed player.

### Important handlers

| Address      | Effect (observed)                                                                       |
|--------------|------------------------------------------------------------------------------------------|
| `0x80105378` | normal flinch (see below)                                                                |
| `0x80107e30` | flinch under continuous fire (SMG 15, gatling 18; hit zones 0, 1 of each box - 2 is empty): set 1 anim 28 / 29 / 30 (`0x80100124[rand & 7]`, blend 7), blood at part 0 (effect 7000) or, zone % 3 = 0, part 1 (6096), groan 12 every 150 frames (`obj+0x239`), shoved once from Leon by 20–83 and 64 − (rand & 127) aside, facing jittered as much and turned 16 to him; at its end 1 or 2, 1 in 8 state 11 (facing him ±512 within 5000, he free). **DS:** `zombie_smg` / `ST_SMG` |
| `0x80108470` | **normal death**: falls forward / backward, blood. If it fell **forward**, **25 %** are not dead but become a **crawler with 1 HP** (variant 1; not headless, not in water): 1 in 8 of them crawls on, the others lie still until Leon comes near. **DS:** `crawl_after` in `fallen` |
| `0x80107378` | **legs off** (shotguns aimed at the legs at any distance, the magnums' killing hit there): falls forward (set 1 animation 1 from key 0–7). 50 %: parts 3 and 4 (shin, foot) burst - part 3 rises 10 a frame in dark red for 30 frames and is gone (part flag 8, `0x800281e4`) - then another 50 % parts 5–7. Then a **crawler** (10 HP after a deadly hit, except 25 % of those that lost a leg → dead), half crawling, half lying in wait. It counts as killed for the room either way (`FUN_800188ac`). **DS:** `zombie_legs`, `split_tick`; the bursting part is only blood |
| `0x80109204` | **head bursts**: part 8 flies away from the player, blood, splatter sound; out of reach of shots (`+0x1d3 \| 0x80`). **50 %** (sub 3/4): the zombie walks on headless with its gait (blend 15), turning 8 a frame to its goal, for 30–93 frames (1–3 s), then falls forward (set 1 animation 1) and lies dead; else it falls at once (animation 1, or 2 from key 10 backward). **DS:** `ST_HEADLESS` / `headless_tick` |
| `0x80108b2c` | **upper body torn**: head, the arm of parts 9–11 and with 50 % that of parts 12–14 fly off, the chest becomes mesh 16; then 50 % (sub 5/6) on headless for 15–46 frames as above, else it falls. **DS:** as `0x80109204` |
| `0x8010663c` | **shotgun point blank into the upper body**: aimed up → `0xafc` (head and arms off); a hit that leaves it alive always, a deadly one 1 in 4 (else thrown backward `0x80109550`): it reels back (set 1 animation 4, from behind 3; blood, groan, sound 9) and at key 20 comes apart - parts 1-7 (hips and legs) keep their world matrix and stay standing, the upper body falls (10 a frame, +5, +55 after key 34; bounces twice at 200 above the floor, sound 4) and at the end crawls on (`0x10e` = `0x2001`, collision 200, HP 10 after a deadly hit). From then on the legs move for themselves (`0x8010b668`, parts 1-6): they walk on in its gait 10-17 a frame for 11-42 frames, fall (set 1 animation 1, 30 a frame) and lie (animation `0x16`), half of them twitching with pauses of 61-92 frames. **DS:** `zombie_split` / `split_tick`, `legs_go` / `legs_tick`, `Legs` |
| `0x80109550` | **thrown backward** (impulse 400, −50 per frame); with the bowgun the bolt stays in the part hit |

### The normal flinch and the recoil (observed, October 2026)

`0x80105378` (handguns everywhere, the shotgun from far): the zombie keeps its gait (it
switches to `obj+0x218`, blend 15) and goes on at half its root motion (`+0x144/+0x148 >> 1`),
turning `0x10` a frame to its goal. Its upper body bends: part 0 (the chest, the root) is
turned by `-a` about z after its own rotation (`FUN_80088e00`), part 1 (the hips, parent of
the legs) by `+a` before (`FUN_80088f10`), so only the chest, head and arms lean. `a` =
frame × bend × 8 for frames 0..3 (sub 1), then 16..0 × bend (sub 2); bend `+0x16b` = `0x18`
(weapon `0x10`: 2), its sign `+0x15a` −1 when hit from behind (`+0x1d0 & 0x20`): from the
front it leans back, from behind forward. In sub 2 it may grab Leon (within `0x514`, the arm
cones). Sub 3 decides: 1/16 state 11 (facing him ±512, nearer than 4000, he free), not
facing (outside ±1024) → 50 % turn round (12), else lunge (2) or chase (1). A groan (sound `0xb`/`0xc`) when its voice
pause `+0x239` is over (150 frames). Each hit costs stagger `+0x223` (`0x8010ca57[weapon]`:
knife 9, handguns 15, ..., 20 for weapon 12); while the zombie has more than 80 HP it comes
back (16–31). A hit while the stagger is spent (the dispatcher `0x80104e80`, sub 0): the first
time `+0x222` = 1 and the recoil `0x80105b00` (set 1 animation 4 and a shove of 450 back in
one frame; from behind animation 3, no shove; bleeding 10 frames), the next time (or a stab,
weapon 1) knocked down (state 5). At the recoil's end (`0x80105f74`): 1 in 4 state 11 (facing
him ±512 within 4000, he free), else behind it (outside ±900) within 3000 1 in 2 the turn
round, else lunge or chase.

**DS port:** `zombie_flinch_start` / `zombie_flinch` / `flinch_bend` (the bend is drawn on
bones 0 and 1) and `zombie_recoil` (`ST_RECOIL`; the shove spread over four ticks:
200 + 150 + 100 + 50) and `zombie_smg` (the SMG's flinch); state 11 is `zombie_dive` /
`ST_DIVE`, the turn round `turn_round` / `ST_TURN` (see [enemy-zombie.md](enemy-zombie.md)).
Fire (`FUN_80106068`): see section 3.

### When does the head burst? (observed)

Only with strong weapons on the **upper body (zone 1)**:

| Weapon                    | Condition                                                         |
|---------------------------|-------------------------------------------------------------------|
| magnum, custom magnum     | **always** (every hit is deadly, death handler `0x80109204`)      |
| shotgun                   | near (box 0) **and** the aim flag "high" set → 100 %, even if the HP would last |
| custom shotgun            | near: aim flag "high" **or** 25 % chance → upper body torn (with the head) |
| rocket launcher           | near: **always** upper body torn (with the head)                  |
| grenade launcher (grenade)| near, zone 1/2: like the custom shotgun, but only a 1/4 chance    |
| handguns, SMG, knife, …   | **never** – only the normal death `0x80108470`                    |

Hits on the **legs (zone 0)** lead to `0x80107378` even with the magnum, rocket launcher and
shotgun. The zombie then mostly survives as a **crawler with 10 HP** although the damage was
deadly.

"Aim flag high" = the top bit of the player flag word (`0x800c77f4 < 0`). `FUN_8003ef98` sets
it on the shot when the weapon hand is above the enemy's target window (assumed: the player
aims up).

### Zombie model parts (derived)

From the parts that fall off and the clothing variants in the initialisation:

| Part     | Meaning (derived)                  |
|----------|------------------------------------|
| 3, 5, 6  | legs (lower / upper leg)           |
| 8        | head                               |
| 9–11     | one arm (upper arm, forearm, hand) |
| 12–14    | the other arm                      |

Parts 8, 11 and 14 (head and hands) get their own skin model for type `0x12`, the others the
clothing, which fits this assignment.

### More details

- A crawler that grabs the player's leg loses its head (part 8) in frame 22 of the kick-off
  animation – the well-known head stomp (observed in state 3, sub state 5).
- Lying zombies (`+0x21a & 2`) die without an animation, with a fire / acid / grenade effect
  depending on the weapon.

---

## 5. For the DS port

- The damage tables are `source/hit_tables.h` (all types, damage and lock; read from
  `SLES_009.72`, file offset = address − `0x80010000` + `0x800`); `weapon_hit` in `enemies/hit.c` looks
  them up. The zone damage is still written out in the zombie code.
- The hit check is the PS1's (section 1), without the hand's height: the aim posture itself picks
  the boxes. The line of sight is a ray against the room's collision boxes.

---

## 6. Open points

- Meaning of `+0x10c` (condition "== 0" for crawling on; assumed: height above the floor).
- Cross-check the model part assignment with the EMD skeleton (e.g. with OpenBiohazard2's
  `modeldumper`).
- `0x800c77ef`: used here as the condition "enemies active in the room" (without it no hits,
  no aiming). In [enemy-zombie.md](enemy-zombie.md) it gives +15 HP if `< 4`. Assumed: the
  number of active enemies, so zombies in empty rooms would be tougher. Still to check.
