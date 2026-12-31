# re2ds – roadmap to the complete game

Goal: Resident Evil 2 (PS1, PAL; disc 1 = SLES-00972) complete as a native DS ROM – both
characters, both scenarios, with menus, sound and movies. The ROM is always built locally from
your own discs and is **never shared** (it contains Capcom's data).

Effort per phase: S (days), M (1–3 weeks), L (1–2 months), XL (several months).

## What is on the disc (disc 1, Leon)

| Contents | Files | Size on PS1 | Notes |
|---|---|---|---|
| rooms (RDT) | 125 in 7 stages | 20 MB | cameras, collision, scripts, texts, masks, effects, objects |
| backgrounds (BSS) | 128 files, 1285 camera slots | 80 MB | 320×240 MDEC each |
| movies (STR) | 15 | 380 MB | about 10 minutes |
| voices (XA) | 8 | 41 MB | |
| music (BGM) | 108 | 13 MB | sequences + samples |
| sound effects (EDH/VB) | 28 pairs | 1.6 MB | VAB-like |
| enemies (EMS) | 2 packs | 13 MB | models, animations, AI overlays |
| door animations (DO2) | 55 | 3.4 MB | |
| menu graphics (TIM/PIX) | ~50 | 11 MB | inventory, items, maps, files |

Disc 2 (Claire) has the same structure; `COMMON` is the same bytes.

## DS limits and what follows from them

- **ROM at most 512 MB.** Today about 425 MB for disc 1 with all its movies: the opening at
  15 fps, the in-game movies at 10 fps (≈ 300 KB/s); music, sound effects and the movies'
  sound are 8-bit PCM.
- **4 MB of main memory.** Only one room, its models and the current camera are loaded;
  backgrounds and movies are streamed from NitroFS.
- **3D: at most 2048 polygons per frame.** Leon alone has 454; enemies are drawn nearest first
  within the budget left after masks and effects.
- **Texture memory 512 KB** (banks A–D): Leon 96 KB, masks 64 KB, effects, room objects and
  room effects within budgets (96 KB each), the rest for enemies.
- **Sound: 16 channels** (PS1: 24) → a sequencer with channel priorities.
- **The second screen** as an advantage: the map always above, the game below, where the
  inventory and the other menus take its place and can be touched.

## Phases

### Phase 1 – every room walkable (L) – done
- Batch converter for all 125 rooms; 8-bit backgrounds with LZ77, loaded per camera.
- Doors with the door animations (DO2), floors, stairs and slopes, collision.
- Debug menu: warp to any room.

### Phase 2 – script system (XL) – done for disc 1
- SCD interpreter (`source/script.c`): control flow, flags, variables, threads, AOTs (doors
  with locks, items, messages, events), every opcode used on disc 1 with its size taken from
  the PS1 handlers.
- Cutscenes: `plc_*` (characters moved by the scripts), camera cuts, voices, room objects and
  their movement (`speed_set` / `add_speed`), effects (`sce_espr_on`).
- Done as well: head turning (`plc_neck`) and the room lights with their changes by the scripts
  (`0x6a`, `0x6b`, `0x7c`–`0x7f`).
- Open: `0x1b` (a loop with a variable count, not used on disc 1).

### Phase 3 – the player (M) – mostly done
- Done: tank controls, health animations, pose blending, aiming / firing / reloading for the
  handguns, magnums, shotguns and the knife (frame handlers as data), auto-aim, grab and
  struggle, death sequence; the shotgun's impact on zombies by distance (thrown backward,
  heavy recoil).
- Done as well: the sub machine gun and the flamethrower (continuous fire, handler
  `0x800442cc`), hurt and killed by enemies without a grab (PLD animations 2–5).
- Done as well: the rocket launcher, the custom weapons, the gatling gun, headless and split
  zombies, pushing objects, the side pack, the control types A and C.
- Done: Claire's weapons (grenade launcher, bow gun, Colt, Spark Shot).

### Phase 4 – enemies (XL) – every type of disc 1 there, details open
- Done: zombies with the original AI, path zones, hits, falling, dying, eating, people moved
  by scripts; dogs, crows, lickers (on the floor) and spiders after their overlays
  ([docs/enemy-others.md](docs/enemy-others.md)).
- Done as well: lickers and spiders on walls and ceilings, Ivy, moth and larvae, cockroaches, the
  alligator, Mr X, the embryo, G in all stages, the partner.
- Open: the details in part B of [docs/CHECKLIST.md](docs/CHECKLIST.md), and playing it through.

### Phase 5 – menus and saving (L) – done for disc 1
- Done: inventory on the lower screen, equip / check (with the item pictures) / combine;
  saving at the typewriters with ink ribbons (12 slots on the SD card), loading at the start
  and after dying; the item box (64 slots, shared by all save rooms, kept in the save); the
  documents (`FILES.TIM`, read when found, again with L on the status screen).
- Done as well: the map (`MAPS.PIX` and the PS1's page and room tables, `tools/map2ds.py`;
  always on the upper screen, START for the inventory, Y the next floor; visited rooms
  are kept in the save); B skips door animations.
- The title screen, NORMAL / EASY, the options, the ending with the rank, the rewards and the
  clear data for Leon's other scenario.

### Phase 6 – sound (L) – done for disc 1
- Room sound effects, enemy voices, footsteps, weapon sounds, music sequencer, voice clips.
- Open: the remaining one-off sounds (e.g. the PS1's death sound effect).

### Phase 7 – movies (L) – done for disc 1
- Done: player and converter (`tools/str2ds.py`, `source/movie.c`, paced by a tick clock); the
  opening; every in-game movie of disc 1 at its `movie_on` (movie table `0x8009a578`),
  including the ending.
- Claire's movies: those that are hers throughout. Open: the ones that share most pictures with
  Leon's (a format that keeps a shared picture once, or the ROM grows past 512 MB).

### Phase 8 – all scenarios (M)
- Disc 2 (Claire): converted by `tools/build_claire.sh` into `nitrofiles/claire/` (only what differs
  from Leon's), chosen at NEW GAME; rooms, model, voices, enemies, weapons. Open: Sherry, what
  the A game hands to the other's B game.
- Scenarios A/B (Leon's are there) with the clear data between the discs, the zapping system.
- 4th Survivor, Tofu (both are there, on disc 1), extra costumes.

### Phase 9 – polish (M)
- Performance and loading times, bugs, real hardware (flashcart), the ripple effect of the
  YOU DIED picture, the glass shards' exact physics.

## Biggest risks

1. **Polygon budget** with several enemies on screen – measure early in phase 4.
2. **Movies** – ARM9 time (67 MHz) and ROM size.
3. **Script edge cases** – every wrong opcode can block progress; the host tests run every
   room's scripts.
