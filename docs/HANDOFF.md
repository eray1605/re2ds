# re2ds – handoff for a new Claude instance

This file is a complete briefing. Read it top to bottom once before touching anything. It
describes the project, the rules you must follow, the way the user works, everything that
has been built so far (with the reasons behind the decisions), how to build, test and
debug, how the reverse-engineering workflow works, what is known to be wrong or untested,
and what to do next. Later parts are reference tables (symbols, files, functions, rooms,
enemies, formats). Skim those, search them when needed.

Date of writing: 2026-10-20. Repository state: `develop` at the merge of PR #20
(`feature/enemies`). `main` is older (last release = PR #19).

---

## 0. Ten-line summary

1. **Project:** re2ds = a Nintendo DS port of *Resident Evil 2* (PS1, European disc 1,
   SLES-00972, Leon A). Local folder `/Users/eray1605/Downloads/OpenBiohazard2-master/re2ds`,
   GitHub `eray1605/re2ds`.
2. **It is not an emulator.** The engine in `source/` is new C code for the DS (libnds,
   devkitPro). The game data comes from the user's own disc and is converted by the scripts
   in `tools/` into `nitrofiles/`, which `make` packs into `re2ds.nds`.
3. **The PS1 program was reverse engineered** (Ghidra through the REA tools) so the new engine
   follows the original rules: enemy AI, damage, scripts, doors, camera, sound.
4. **Never commit or share Capcom data:** `build/`, `nitrofiles/`, `*.nds`, the disc, the
   icon made from the disc. They are in `.gitignore` or generated locally.
5. **Language:** talk to the user in **German**, write repository docs and code comments in
   **English**.
6. **Commit only after the user tested and confirmed.** One feature branch from `develop`
   plus one PR into `develop` per commit. Release = PR `develop` -> `main`, then delete and
   recreate `develop` from `main`.
7. **The user tests on a real DS flashcart (R4) and in melonDS** and reports in short German
   messages, often with screenshots. They test "later"; they asked for autonomous work.
8. **Everything on disc 1 for Leon A and B is ported**: rooms, doors, items, scripts, all
   enemies and bosses, the partner, weapons, saving, map, options, movies, music, title screen,
   ending with rank and rewards, 4th Survivor and Tofu. Claire (disc 2) is begun (engine-notes section 13);
   docs/CHECKLIST.md is the list that is kept up to date. Most of it was **not seen in the
   game yet**.
9. **Build:** `make DEVKITPRO=/opt/devkitpro DEVKITARM=/opt/devkitpro/devkitARM` in `re2ds/`.
   Host tests (no DS needed) are in `tests/`.
10. **Open on the user's side:** testing; docs/CHECKLIST.md section C says room by room what to
    look at.

---

## 1. The user and how to work with them

### 1.1 Who

The user (GitHub `eray1605`, e-mail eraybolel70@gmail.com — use it only for identification)
is a hobbyist who wants a playable RE2 on the DS. They are not a C expert; they are learning
to read the code (they just set up VS Code). They speak German, write fast, often with typos,
and expect results rather than discussion.

### 1.2 Hard rules from the user (memory files in
`/Users/eray1605/.claude/projects/-Users-eray1605/memory/`)

- **Always answer in German.** Repository documents (README, docs/, code comments, commit
  messages, PR texts) are English.
- **re2ds git workflow:** work on `develop`; every commit gets its own feature branch and a
  PR into `develop`. Never commit the ROM or Capcom data.
- **Commit/push only after the user tested and confirmed** ("nicht immer alles sofort
  pushen"). Autonomous implementation without commits is the default until they say
  otherwise. The last confirmation was: "Ja, Feature-Branch committen und PR nach develop
  öffnen" followed by "Ja, merge PR #20 in develop."
- Downloads need approval (state filename, source, size). sudo is done by the user.
- Releases: PR `develop` -> `main`, merge, then **delete `develop` (remote and local) and
  recreate it from `main`**. The user asked for this several times.

### 1.3 How the user communicates

- Short messages: "die hunde machen keine geräusche", "ok klappt mache bitte weiter".
- They post screenshots from melonDS. Read them carefully; they usually show a real bug.
- They sometimes ask conceptual questions (how does the converter work, how do I set up
  VS Code). Answer plainly in German, step by step, no jargon dumps.
- They get annoyed by: things that "must be done in pause", unreadable long texts, features
  that freeze the game, extra confirmation questions. They like: fast fixes, clear lists of
  what to test.
- At the end of every work block give **a German list of what to test**, numbered, concrete
  ("Raum 212: hört man Bellen?").
- When something cannot be verified on the host, say so honestly ("nur am PC geprüft").

### 1.4 The Claude Code environment (desktop app)

- The task list tool (`mcp__ccd_turn__update_plan`) must be kept up to date, and every turn
  that edits files or runs commands ends with `mcp__ccd_turn__wrap_up` (recap, optional
  question + buttons). After `wrap_up` with a question, write no further text.
- A usage limit can be reached mid-turn. When the system says so, finish the current piece and
  tell the user what is done and what is left.
- Use the scratchpad directory for temporary files:
  `/private/tmp/claude-501/-Users-eray1605-Downloads-OpenBiohazard2-master/<session>/scratchpad`.
  The repository itself must stay free of temporary material.
- macOS quirks met repeatedly: there is **no `timeout` command** (use
  `perl -e 'alarm N; exec @ARGV'`), `sed -i` needs `''`, `awk` has no `strtonum`, AddressSanitizer
  binaries produced hangs/no output (use `-fsanitize=undefined` only), and shell variables
  in `rm` were blocked by a safety check (write into a new folder instead).
- A `.vscode/` folder exists locally (include paths, build task); it is excluded through
  `.git/info/exclude`, do not commit it.

---

## 2. The project in detail

### 2.1 Goal

A complete RE2 for the DS (both characters eventually, but disc 1 / Leon A first). ROM size
limit 512 MB for the card; the current ROM is about 437 MB. The DS has 4 MB RAM, a 2D/3D
chip with 2048 polygons per frame, 6144 vertices, 512 KB texture memory, 16 sound channels,
ARM9 67 MHz. These limits shape everything (see ROADMAP.md).

### 2.2 Why not an emulator

The PS1 uses a MIPS R3000, different graphics and sound hardware. Instead the engine is
rewritten and the game's **data and rules** are reused. Room scripts (SCD bytecode) are
interpreted unchanged by `source/script.c`, so puzzles/doors/events behave as in the original.

### 2.3 Data flow

```
disc .bin ──extract_psx_iso.py──> build/disc1/ (files)
   │                                   │
   │                SLES_009.72 ──REA/Ghidra──> knowledge (docs/, symbols)
   ▼                                   │
tools/build_assets.sh + convert_room.sh ──> build/ds/ ──copied──> nitrofiles/
                                                  │
source/*.c ──make (devkitARM)──> re2ds.elf ──ndstool + nitrofiles──> re2ds.nds
```

Disc image: `/Users/eray1605/Downloads/Resident Evil 2 (Europe) (Disc 1)/Resident Evil 2 (Europe)
(Disc 1)/Resident Evil 2 (Europe) (Disc 1) (Track 1).bin`. Extracted tree: `re2ds/build/disc1/`
(`COMMON/`, `PL0/` (Leon), `ZMOVIE/`, `SLES_009.72`). Only the European disc 1 works because
many tables are read from fixed addresses of that executable.

### 2.4 Repository layout

| Path | Purpose |
|---|---|
| `source/` | the DS engine (C, libnds). ~44,000 lines; `source/enemies/` (~29,000) has one file per enemy (4.3). |
| `tools/` | converters (Python 3, two small C tools `bss2ppm`, `lz77`), `research/` helpers |
| `tests/` | host tests (compile on the Mac, no DS): `enemy_host`, `cutscene_host`, `script_host`, `save_host`, `player_host`, `roomfx_host`, `door_host` |
| `docs/` | knowledge about the original engine, written in English |
| `README.md`, `ROADMAP.md` | user-facing: setup for Windows/WSL/Mac, controls, status, plan |
| `start.command` | macOS helper: closes melonDS, copies the ROM to the SD sync folder, starts it |
| `Makefile` | builds with devkitARM; Docker fallback; icon hook |
| `build/` | intermediate files (ignored) incl. the extracted disc |
| `nitrofiles/` | converted game data (ignored; packed into the ROM) |

### 2.5 Environment on the user's Mac

- devkitPro at `/opt/devkitpro` (libnds, calico, devkitARM). Build command above.
- melonDS 1.1; config `~/Library/Preferences/melonDS/melonDS.toml` with DLDI enabled,
  `ImageSize 3` (1 GB SD image because the ROM is written there), FolderSync on
  `~/Documents/re2ds-sd`. `start.command` copies the new `re2ds.nds` there when its header
  differs. melonDS has no argv, so the engine reads NitroFS from the SD copy of the ROM
  ("sd_files" fallback in `main.c`).
- The user also uses a real DS with an R4 flashcart (icon request came from there).
- Python 3 with no extra packages (no PIL). `ffmpeg` is used by the converters
  (`bg2ds.quantise`, movies). `sips` (macOS) is handy to turn PPM/BMP into PNG for viewing.
- REA (Reverse Engineering Assistant) tools via MCP, Ghidra 12.1.4. See section 8.

---

## 3. Chronological history of the work

The project had many sessions; the earlier ones are only summarised. All of it is merged into
`main` (PR #1-#19) except the last block (PR #20 in `develop`).

### 3.1 Phase 1: rooms walkable (done before this handoff)
- Extractor for the PS1 ISO (`extract_psx_iso.py`), 125 rooms converted (`rdt2json.py` ->
  `room2ds.py`), backgrounds (`bss2ppm`, `bg2ds.py`: 256x192, 255 colours, LZ77), masks
  (`bssmask.py`, `mask2ds.py`), doors with their animations (`do2ds.py`, `door.c`), floors,
  stairs, slopes, collision (the debug warp menu on SELECT and its status screen are gone since
  November 2026).

### 3.2 Phase 2: script system
- `script.c` interprets the SCD opcodes with the sizes taken from the PS1 handlers. Threads,
  flags (64 arrays of 256 bits), variables, AOTs (area objects: doors, items, messages,
  events, typewriters, item boxes), cutscenes with `plc_*` commands, camera cuts, voices.

### 3.3 Phase 3-4: player and zombies
- Tank controls with health-dependent animations, aiming, firing, reload, auto-aim, grabs and
  struggling, death sequence ("YOU DIED"), zombies with the original AI, path zones
  (`blk2ds.py`), people moved by scripts (Kendo), shotgun impact (thrown back, heavy recoil).

### 3.4 Phase 5-7 pieces (earlier in this long session)
- **Music**: sequencer (`music.c`) with the PS1 sequence data, instruments as 8-bit samples,
  room music table that scripts change (`sce_bgmtbl_set`, op 0x57), volume/pan semantics from
  `sce_bgm_control`, saved in the save file. Later: start modes of the table (bits 6-7), fade
  out, live cc 7/10, 12 channels, and the fine tune sign (it raises the pitch; it was
  lowering it, which put the police station music out of tune). SUB_xx: both sequences,
  programs a sub lacks from the main bank (the fight at Kendo's: SUB_00 with MAIN01's tones).
  See [engine-notes.md](engine-notes.md) section 11.
- **Sound effects** (`sound.c`, banks keyed by note), enemy banks per voice kind pair
  (`enemse2ds.py`), voices (`xa2ds.py`, IMA-ADPCM), the movie player (`movie.c`, RMV1/RMV2,
  FFmpeg-decoded 256x128 frames, 15 fps opening / 10 fps in-game, 1 kHz TickTask clock).
- **Menus** (`menu.c`): inventory on the lower screen, equip/use/check/combine, item pictures,
  item box (64 slots), documents ("files", `files2ds.py`), saving with ink ribbons into
  12 slots (`save.c`, `re2ds.sav` on the SD card), title screen with LOAD GAME / NEW GAME /
  OPTION (`title2ds.py`), the options menu (`options.c`, `config2ds.py`; also SELECT in play;
  kept in `re2ds.cfg`), opening movie after NEW GAME, SELECT at boot skips movies.
- **Windows/WSL setup docs**, Docker fallback for devkitPro (devkitpro.org returned 403 at one
  point), `docs/how-re2ds-works.md` with diagrams for laypeople.

### 3.5 This session's block (all in PR #20)

In order of work:

1. **Enemy survey**: which enemy types occur in which rooms of disc 1 (table in section 12).
2. **Dog** (type 0x20): decompiled overlay `CDEMD0.EMS + 0x25b000`, states idle / circle /
   hunt / attack (leap with bite, bounce-off) / thrown back by hits / death. Per-weapon damage.
3. **Leon hurt/killed outside a grab**: `game_player_hurt(kind)` and `game_player_killed()`
   with PLD animations 3/4/5 and 2, state `ST_HURT`, voice calls.
4. **Crow** (0x21): perched, takeoff, flying band over Leon, dive, peck while sitting on him,
   shake-off with key presses, hit -> falls and dies.
5. **Licker** (0x22/0x24): hears noise (3000 any step, run/shot everywhere), turns, crawls, backs
   off, claw (keys 17-24), tongue (keys 1-5), jump attack (80/100 damage, survive with >= 40).
6. **SMG and flamethrower** (continuous fire): PLW moves 10-19, ammo accounting every 8th call.
7. **Map** (`map2ds.py`, `MAPS.PIX` + tables from the executable): 20 pages, 137 rooms; first
   as R-screen, then, on the user's request, live on the second screen: **since 2026-12-30 always on the upper one, the game on
   the lower one**; START opens the inventory, Y flips the map's pages; visited rooms are saved. The player's marker was removed on
   request at first and came back on request on 2027-01-02, as a live arrow (`map_marker`).
8. **Spider** (0x25) and small spiders (0x26), **Mr. X** (0x2a) first version.
9. **Non-zombie fallback**: types without own AI no longer use the zombie *grab* (their models
   lack set 2 = Leon's grab animations, which would crash); they strike instead.
10. **Partner object** (Ada/Sherry): `sce_em_set` slot 0xff, `work_set 2`, RBJ mask bit 1. Fixed
    the **freeze in room 301** (Ben scene waits for Ada's `plc_dest`). The user's screenshot
    of Ada's odd arms turned out to be the original animation data (rendered the same on the PC
    from the raw disc files); the user confirmed in-game matches.
11. **Door skip**: B during a door animation.
12. **Enemy sound bank fix**: bank chosen when enemies spawn after room entry (dogs were
    silent because they are spawned by the exec script after `enter_room`). Dog footsteps
    from EDD flag 0x40000.
13. **Message pages and yes/no**: converter keeps `0xFD` (new page -> `\f`) and `0xFB`
    (question -> `\v`); `menu.c` pages, YES/NO, answer in flag 11:0x1F. The other answers (digits,
    up / down, ...) came on 30 December 2026: engine-notes "Messages".
14. **`aot_on` opcode** (scd_op_47) implemented -> calls the AOT handler; many rooms use it for
    puzzle rewards and scripted door use.
15. **Hall terminal** (AOT type 14, `terminal_door_lock_service`): "DOOR LOCK SERVICE", needs the
    Blue Card Key (item 0x35), sets flag 4:0x46, key is consumed.
16. **ROM icon** from the disc's own title art (eye + red "2") via `tools/icon2ds.py`, built
    into `build/icon.bmp`; Makefile uses it when present.
17. **Docs** updated (`enemy-others.md`, `player-control.md`, `engine-notes.md`, ROADMAP).
18. **Host-test sweep** with UBSan over all rooms: clean.

---
## 4. Engine architecture (source/)

### 4.1 Timing and the main loop (`main.c`, function `main`)

- The DS runs at 60 Hz. The **game logic runs at 25 Hz** (`GAME_HZ 25`): the PS1 PAL game waits
  two vsyncs per gameplay frame. The loop accumulates `game_tick_acc += GAME_HZ` per DS frame
  and runs ticks while `game_tick_acc >= DS_HZ`. One PS1 frame = one game tick here, so every
  PS1 constant (speeds per frame, timers in frames) is used 1:1 per tick.
- Per DS frame: `scanKeys`, L opens the documents, `menu_frame`
  (inventory / messages; returns "paused"), the live map (`map_live`), `update_menu` (debug),
  `update_player_frame` (input, turning, aiming), then the tick loop:
  `update_player_tick` -> `enemy_tick` -> `update_pose` -> `die_tick` -> `effect_tick` ->
  `roomfx_tick` -> AOT checks -> special moves -> `script_tick` -> `map_mark_room`.
- The tick loop does not run while a message is open (`message_text`) or the hall terminal
  runs (`term.active`). `terminal_step` runs once per DS frame when no message is open.
- `pmMainLoop()` (calico) is called every frame (lid, reset).

### 4.2 The player (`main.c`)

- Struct `player` (position x/y/z in PS1 units, dir in DS units = RE2 units * 8, i.e. 32768 =
  360 degrees), state `PlayerState`:
  `ST_IDLE, ST_WALK, ST_RUN, ST_BACK, ST_TURN, ST_AIM, ST_FIRE, ST_RELOAD, ST_CLIMB, ST_JUMP,
  ST_FALL, ST_LAND, ST_HURT, ST_SCRIPT, ST_GRABBED, ST_DEAD`.
  Order matters: many checks use `>= ST_CLIMB` (no control) / `>= ST_GRABBED` (enemy.c moves
  him) / `< ST_HURT` (AOT checks allowed).
- Model `leon.bin`: 10 PLD animations (0-9), then the weapon set PLW (from 10 on;
  `PLW_FIRST 10`). Health levels Fine/Caution/Danger pick walk 0/3/6, run 1/4/7, stand 2/5/8.
  PLD 2 = death fall (113 keys), 3 = hurt from front, 4 = hurt from behind, 5 = light hit.
- HP 200 (PS1 `obj+0x156`); damage function `game_player_damage(d)` = PS1 `FUN_8003cf38`:
  damage below 41 counts x1.5; the first drop below 0 by at most 14 leaves 0 HP once
  (`saved_once`), otherwise death. `game_player_damage_spare(d)` = its second argument 1: never
  below 0 HP (crawlers, crows while he has HP, vines, G1's swings, G2's attacks, the last form). `game_player_thrown(dead)` ends an enemy's own throw: he gets up, or lies dead. `game_player_flung` / `game_player_struck` play an enemy's throw for him; `game_player_killer` names who killed him with a scene (camera and wait of the death sequence by type).
- `game_player_hurt(kind)` (0 light, 1 front, 2 back): PLD animation, pushed +-200 for 3 ticks
  (`hurt_tick`). `game_player_killed()`: PLD 2, then `ST_DEAD` starts the death sequence.
- Weapons: table `weapons[]` (item, range, damage near/mid/far from zombie table `0x8009c470`,
  lower key from `0x8009eed8`, reload events from PLW EDD flags, pump keys). Items: 1 knife,
  2 VP70, 3 Browning, 4 custom handgun, 5 magnum, 6 custom magnum, 7 shotgun, 8 custom
  shotgun, 0x0F SMG, 0x10 flamethrower. Frame handlers (muzzle flash, casings, shells) as
  data `shot_fx[]`. Continuous fire for 0x0F/0x10: `auto_fire_tick`.
- Special moves: climbing/jumping down via the room's RBJ animations 6-9.
- Death sequence (`die_tick`): DIEDEMO.BIN reimplementation (white flash, orbit camera,
  blood and the waving YOU DIED (died.c), fade) then a new game / load.

### 4.3 Enemies (`enemy.c`, `enemies/`)

Where things are:

| File | What |
|---|---|
| `enemy.h` | what the rest of the game may ask of the enemies |
| `enemy.c` | spawn, tick, room start, the members scripts read and write: what is the same for all |
| `enemies/state.h` | `Enemy`, `EnemyType`, the arrays, `EnemyKind` |
| `enemies/kinds.c`, `kinds.h` | the type numbers, `is_*`, and the table type -> `EnemyKind` |
| `enemies/game.h` | the `game_*` functions of main.c the enemies use, by subject |
| `enemies/dog.c`, `crow.c`, `licker.c`, `spider.c`, `tyrant.c`, ... | one enemy each; its description is at the top |
| `zombie.c`, `zombie_hit.c`, `zombie_vomit.c`, `crawler.c`, `legs.c` | the zombies |
| `birkin.c` (common), `birkin_g1.c`, `birkin_g2.c`, `birkin_b.c`, `birkin_last.c`, `train.c`, `tentacle.c` | Birkin's forms |
| `person.c`, `partner.c`, `actor.c`, `scene_moves.c` | people, Ada and Sherry, what scenes move |
| `move.c`, `path.c`, `body.c`, `surface.c` | steps and angles, zones, cylinders, walls and ceilings |
| `grab.c`, `victim.c`, `aim.c`, `hit.c`, `neck.c` | with Leon: he is held, shown in their moves, aims, shoots, looks |
| `load.c`, `anim.c`, `pose.c`, `shapes.c`, `draw.c`, `shadow.c`, `pieces.c`, `bursts.c` | models, animation, drawing, what comes off |

**The interface** (`EnemyKind`, state.h): `reset` (a new room), `begin` (once a tick), `spawn`, `tick`, `struck`
(a hit: `Hit`), `spared` (not to be aimed at now), `bodies` / `step_bodies` (its cylinders), `wall` (its radius
for the walls), `unmoved`, `no_body`, the growth of its blood. Every enemy's file ends with its
functions for it and `const EnemyKind x_kind`. **A new enemy:** `TYPE_X` in kinds.h, a file `enemies/x.c` with an
`x_kind`, `x.h` with `extern const EnemyKind x_kind;`, a line in the table of kinds.c; the Makefile finds the
file by itself. Then what is kept by type number: `hit_bodies` (hit.c: what shots meet), `hit_tables.h` (damage),
`init_shadow` (shadow.c) and, if its model has files of its own, `load_type` (load.c). Who is missing there gets a zombie's
hit box or no shadow, without a message. What a module does not put into its header is `static`; its lock between several enemies
(`crow_lock`, `claw_lock`, ...) too, and its `reset` clears it. File names must differ from those in `source/`
(the objects share one folder).

Common:
- `MAX_ENEMIES 33`: script slots 0-31 like the PS1 (room 40B uses 24) plus `PARTNER_SLOT 32` (sce_em_set slot 0xff); room animation sets only for slots < `RBJ_SLOTS` 16. `MAX_TYPES 4`
  models loaded at once (texture memory; `load_room` resets all texture memory with
  `textures_rebuild` so every room starts unfragmented). Models `model/emXX.bin`, `_tex.bin`, `_sets.bin`
  (animation sets: set 0 = first EMD EDD/EMR pair, set 1 = second, set 2 = third).
- `enemy_spawn` (sce_em_set): flags = variant (byte 4) | status (byte 5) << 8. Status bits:
  0x4000 hold, 0x8000 off (not processed/drawn), 0x2000 on ground, 0x1000 direct target.
- `enemy_tick` per tick: distance, sight check every 8 ticks (`game_sight_blocked`), path goal
  (`update_goal` with zones), push/bleed, then `plc_step` while a scene moves it, `script_mode` in
  `routine == 8`, else its kind's `tick`.
- `enemy_hit` (Leon's shot or stab): the nearest living enemy in the weapon's boxes, as on the PS1
  (`shot_meets`; damage by box and zone, hit_tables.h, docs/damage.md); per type: crow (any hit kills), dog table,
  licker table (0x22 / 0x24), spider, tyrant (just bleeds); zombies: magnum head burst,
  shotgun throw-back / heavy recoil, stagger, fall.
- Helpers added this session: `turn_delta` (FUN_80014fb4), `move_dir` (move along a direction
  with room collision and crowding), `new_state` (state + sub reset, used by all new AIs),
  `same_floor`, `strike` (fallback attack for types without AI).
- Animation: `set_anim(e, set, n, key)`; `anim_step(e, &fwd)` gives root motion; `update_pose`
  eases into new animations over 7 ticks like the PS1 (`FUN_80028a4c`).
- Drawing (`enemy_draw`): nearest first within the GX vertex/polygon budget
  (`VERTEX_LIMIT 5900`, `POLYGON_LIMIT 1980`).

Per type (details and PS1 addresses in `docs/enemy-zombie.md` and `docs/enemy-others.md`):

| Type | Name | States here | Notes |
|---|---|---|---|
| 0x10-0x1F | zombies | LURK, CHASE, LUNGE, GRAB, LYING, EAT, DOWN, DYING, DEAD | original AI, grabs with Leon's grab animations (set 2) |
| 0x20 | dog | PS1 numbers: IDLE 0, CIRCLE 1, HUNT 2, ATTACK 3, HOWL 5, BACK 6, KILL 7, STRAY 8, LOST 9, WATCH 11, FEED 12, FENCE 13 / THROUGH 14 / REAR 15 (room 21A), HURT 19, DYING | speed-driven (`obj+0x144`), leap 280/280, bite 30 HP, step sound 8 |
| 0x21 | crow | all 15 states of the PS1 (`crow_checks` / `crow_acts`) | 10 HP, one attacker at a time (`crow_lock`) calls the flock and holds Leon (`crow_hold`), peck 7 HP, dies by weapon |
| 0x22/0x24 | licker | IDLE, HEAR, DECIDE, BACK, CRAWL, RUN, PROWL, TURN, CLAW, TONGUE, JUMP, HURT | blind (noise), `licker_decide` by distance and direction, claw lock |
| 0x25 | spider | IDLE, WANDER, TURN, CHARGE, SPIT, EVADE, HURT | wall/ceiling variants drop when Leon is near |
| 0x26 | small spider | crawl, nip 2 HP | 1 HP |
| 0x2a | Mr. X | STAND, WALK, ATTACK, FLINCH, DOWN, RISE, FINISH | 20000+ HP by room; five blows picked by `ty_decide`; his moves count in the file's second set |
| 0x2d | zombie arms | HIDDEN, WAVE, REACH, HOLD, RETRACT, JOIN, GONE | room 205; hold Leon, no damage; `hide_bones` hides the model's other arm |
| 0x3a | giant moth | PERCH, TAKEOFF, IDLE, DECIDE, HOVER, APPROACH, SPORE, CLING, FLYOFF | room 613; clings: 3 HP / 4 ticks |
| 0x3b | larvae | CRAWL, SPIT, DROP, SIT, CIRCLE, SPAWNER | 1 HP; variants 2 and 4 only spawn others (`LV_SPAWNER`, `LV_SPAWNER5`) |
| 0x2e/0x39 | Ivy | WAIT, WALK, TURN, AWAY, SWIPE, SPIT, KILL, PLANTED, GRAB, OPEN | enemy-others.md 11; torn off limbs: `ivy_torn` |
| 0x2f | the room's vines | SWAY, BURN | Ivy's own are `ivy_vines[]` |
| 0x31 | Birkin G2 | ENTER, WALK, LUNGE, SWIPE, CLOSE, SWEEP, FLINCH, PUPPET | room 509; entrance via member 0x17 |
| 0x34 | Birkin's last form | WAIT, DROP, WALK, CLAW, PATH, CHANGE, FLINCH, SECOND (after the change: `gl_mode`, the PS1's modes 3-17) | room 617; signals 1/2/4/8/0x10 via member 0x17 |
| 0x29 | cockroaches | IDLE, CRAWL, JUMP, CLING, FALL | room 40B pipe (axis built in) |
| 0x3e/0x3f | lab machines | ST_PROP | only animate |
| 0x23 | alligator | WAIT, CRAWL, TURN, END, CYLINDER, FLINCH, AWAY | room 40A chase; it bites the gas cylinder and crawls on with it, a shot ends it (flag 5:0x1e); touched: bends bones 6/7 and throws Leon (60, hurt 30) |
| 0x40+ | people | stand / plc; the partner follows Leon (flag 1:3) | Ada (0x41) as partner, Ben (0x44 / 0x46; his chest bursts in 301), Irons (0x40, dead in 300), Kendo (0x48) ... |
| 0x30 | Birkin G1 | G1_CHANGE, WALK, SWING, QUICK, CHOP, FINISH, BACK, STUCK, ROAR, REEL, LAST, FLEE | room 303 (Leon B); change via member 0x17 |
| 0x33 | Birkin, 509 of Leon B | GB_INTRO, STAND, WALK, SPIN, SWING, CHAIN, SEIZE, LEAP, STAGGER, ROAR | change via member 0x17, answers with 0x18 = 1 (the script waits for it) |
| 0x36 / 0x37 | the last Birkin and his four tentacles | GM_WAIT, ADVANCE, ENTER, BACK, KILL, FLINCH; tentacles by commands | room 704 (Leon B); trigger bit 0 starts the scene, bit 1 = dead; `docs/enemy-others.md` section 21 |
| 0x27 0x28 | scene actors / plain fights | ACT_STAND (no set flag) | own fights (`em_*`, `ga_*`), table actor_types |
| 0x2c | the burning arm of 603 (Leon B) | ACT_STAND | done, enemy-others.md section 16 |
| 0x2b | second tyrant (702) | SUT_ENTER/WALK/SWING/BOTH/CHARGE/STAB/DRAW/STAND/REACT, his end `sut_scene` | done, enemy-others.md section 16 |
| others | none left in Leon's rooms | (zombie AI + `strike` as a fallback) | |

**Enemies stay dead:** `sce_em_set` byte 9 is a flag bit (array 6 in stages 1-3, array 7 later);
`script.c` skips the spawn when it is set and passes array/bit in spawn flags bits 16-31;
`enemy.c` sets it when the enemy's HP drops below 0 (`kill_flag`).

### 4.4 Scripts (`script.c`, `script.h`)

- SCD bytecode of the room (init script once, exec script function 0 on entry, events start
  other functions). `NUM_THREADS` threads, each with `pc`, sleep, block stack, call stack,
  `work_type`/`work_index` (work_set: 1 player, 2 partner, 3 enemy, 4 object).
- Flags: `flag_get(array, bit)`, `flag_set`. 64 arrays * 256 bits. Known arrays: 0-2 system,
  4 (`0x800cc450`) scenario/story flags, 5 (`0x800cc470`) room/event flags incl. plc arrival
  (`done`), 8 picked items, 9 (`0x800cc508`) visited rooms on the PS1 map, 11 (`0x800de0c4`)
  message choice (bit 0x1F = "no"), 32 (`0x800cc51c`) rooms cleared, 33 (`0x800cc520`) map
  found. The PS1 pointer table of arrays is `0x8009f94c` (index -> address, see section 11).
- Opcodes implemented: control flow (if/else/while/for/switch, gosub, evt_exec, evt_next,
  sleep), ck/set/cmp/calc/member_*, AOT set/reset/on, door_aot_set, item_aot_set, obj_model_set,
  sce_em_set, plc_* (via `plc.c`), cut_chg/cut_replace, message_on, xa_on, se_on, bgm control,
  bgmtbl_set, movie_on, sca_id_set, pos_set/dir_set, speed_set/add_speed, espr_on/kill,
  work_copy (0x1d: a variable into the next instruction's parameters, 42 rooms) ...
  sce_scr_move (0x6d) is the background pan of rooms 200 and 216, see engine-notes.md section 1.
  Unknown opcodes are skipped (counted in `script_unknown_ops`; `make WARN=1` names them).
- `OP_AOT_ON` (71) now calls `game_aot_on(n)` and yields (the PS1 runs the handler first).
- `OP_MESSAGE_ON` shows the room message and the thread waits until it is closed.
- `OP_MOVIE_ON` plays the movie synchronously and clears flag 0:0x16.

### 4.5 plc (`plc.c`)

Scripted movement of characters (`plc_dest`, `plc_motion`, `plc_rot`, `plc_neck` (ignored),
`plc_ret`, `plc_cnt`, `plc_stop`): mode 0 animations from the room's RBJ set, other modes from
the character's own sets. Arrival sets the `done` bit in flag array 5 -> scripts wait for it.
This is why a missing character (e.g. the partner before this session) freezes scenes.

### 4.6 Menus and the two screens (`menu.c`, `menu.h`)

- `lcdMainOnBottom`: the game (main engine) is below, the map (sub engine, 8 bpp bitmap) above,
  always (`map_live`, `menu_upper`), with the subtitles over its bottom.
- `menu_hud`: the upper screen's look, after RE: Deadly Silence (our own design, no picture of that
  game is used). The ground behind the map is 32 shades (`MENU_GROUND`, entries 208-239 of the upper
  palette; `menu_ground` gives the shade of a pixel, `menu_ground_dark` the one of tabs and shadows).
  `ground_palette` alone colours it every frame: the condition, its beat, a flash with a hit. Under
  the map (from `MENU_HUD_Y`; `map_draw` keeps clear of it) the bar: portrait, condition with the
  ECG, weapon and rounds in the PS1's message font (`msgtop_glyph`). It uses the subtitles' buffer
  and entries 66-207, given out as the pictures need them (`hud_col`, `hud_rgb`).
- Menus take the lower screen from the game: `game_lower_menu(1)` (main.c) keeps the picture's
  palette, turns the 3D layer off and undoes shake and brightness; `game_lower_menu(0)` brings
  back `bg_ram` (or the panned view). So `bg_ram` must hold what the game shows. `flush` sends the
  RAM copy `fb[256*192]` with the palette from `menu/items.bin`. While a menu is open
  `show_camera_view` and `pan_show` do not touch the screen.
- The status screen (`redraw`) has the things only: who is played, the condition and the weapon in
  hand are on the upper screen all the time. Same look as up there: `screen_ground`, `panel`, the
  PS1's message font (`font_draw`, `text`, `text_lines`). The icons' palette has no free entry, so
  `free_colours` joins the 39 nearest colours at the start: 32 for the ground (it beats with the
  upper one), 7 for the text; icons, portraits and pictures go through `now_colour`. Item box and
  lists (`menu_choose`, it scrolls after ten lines) are drawn the same way. "Back" can be tapped.
- States: `focus` (inventory open, pauses the game), `message` (text box; paged), `picture`
  (CHECK picture, an item found). The status screen shows with `focus` or `picture`; a message
  alone lies over the game (`msgtop.c`, sprites).
- `menu_overlay` draws another picture on the lower screen (the options); `menu_overlay_end`
  gives it back.
- Text: `page_end` stops at `\f` (page) and `\v` (question); `draw_message` shows a page
  (4 lines; 3 + YES/NO for questions). Left/right selects; A confirms, B = no; the answer is
  written to flag 11:0x1F before the message closes (scripts check it right after).
- Inventory: 8 slots, 10 with the side pack (`inventory_slots()`, flag 8:0x3f), and Leon's own item (the lighter, flag 3:0xa2) in a box under the
  last column; commands EQUIP/USE/CHECK/COMBINE, combining weapon + ammo and herbs. Large weapons take two
  slots, gaps close (all in script.c, engine-notes.md 2 "Slots"; `tests/player_host.c`). USE heals
  (herbs, spray) or uses an item at an item AOT (type 6, flag 10:item -> variable 2), see
  engine-notes.md section 1.
- Item box: `menu_item_box`. Choice lists: `menu_choose` (save slots, files).

### 4.7 Map (`main.c`, section "map", data from `tools/map2ds.py`)

- `map_page(stage0, room)` = PS1 `FUN_80069cbc`; `map_piece(page, room)` = `FUN_80069fb4`.
- `map_seen[20]` bits = visited pieces, saved in the save, set by `map_mark_room`
  every tick.
- `map_live(redraw)`: loads the page image (64 KB, 4bpp values expanded to 8 bpp), composes it into
  a 256x192 buffer: the ground, `map_head` (place and floor in the message font, the scale, the
  compass `map_compass` in a corner where no room lies; the PS1's large title and slanting compass
  are not used), all pieces
  with a shadow at 4/5 scale. The current room blinks via the palette (`map_palette`); it is redrawn
  only when the key (page, piece, seen bits) changes.
- Colours are our own (the PS1 makes its CLUTs at run time). Pixel values in pieces are kinds:
  1 floor, 4 walls, 2/3/5 stairs/furniture, 8 doors, 14 a landing (a guess), 15 highlights.
- Y turns to the next page with a visited room or a found map (`map_live`).
- `map_marker`: the player's place and direction (eight, as on the PS1), live. The place is the PS1's (`0x800696a8`): the upper left
  corner of its 12 x 12 marker is at ((x + 28000) / 450 + mx, my - (z + 28000) / 450). Every arrival point of the
  doors but four then lies in its room's piece (21B, 504, 60E reach farther: `mark_inside` takes the nearest dot).
  Only its 11 x 11 dots are drawn anew when he moves (0.2 ms in melonDS), with what was under them kept,
  so it needs none of the map's buffers. It ends above the subtitles' box (`MENU_SUB_Y`), hence `MAP_BOTTOM`.
- A room with a page per floor (112, 400, 401, 403, 603): the map follows the stairs (`mapv.own`).

### 4.8 Saving (`save.c`, `save.h`)

- `re2ds.sav` on the SD card (libfat), header "RSV1", version, slot count, slot size.
  `SAVE_VERSION 10`. Written as `re2ds.tmp` first and read back, then renamed (`tests/save_host.c`
  cuts the power at every step). Older versions are read as a prefix (new fields stay zero).
  Version 10: `rounds` (scenarios B finished). Door locks are the PS1's flags 1f:n as well as `locks`.
- `SaveSlot`: stage, room, camera, position, HP, inventory, item box, door locks, script
  state (flags + variables), music table, documents (`files`), `map_seen[20]`.

### 4.9 Sound, music, voices, movies

- `sound.c`: banks "RBS2" (`SoundBankHeader`, entries by note range with the tone's volume, 8-bit when
  `reserved == 1`). Banks: room bank (footsteps, room effects), enemy bank (chosen by
  `pick_enemy_bank()` from the voice kinds of spawned enemies), weapon bank (ARMSnn), voice
  bank (CORE00), door banks.
- `music.c`: sequencer for the BGM files, room table (`music_table_*`), 8-bit instruments.
- Voices: `xa2ds.py` per stage (`VOICE0s.XAS`), `voice_play(kind, n)`.
- `movie.c`: RMV3 files (groups of up to 30 frames with one palette: a key frame, then only the changed 8x8 tiles; `tools/rmvdelta.c`) at 15/10 fps, audio ring buffer, TickTask clock; RMV4 (Claire's) takes the pictures both discs have from Leon's file; still plays RMV1/RMV2.

### 4.10 Doors, effects, room objects

- `door.c`: DOORnn.DO2 programs (door model, camera, sound), played after the next room was
  loaded behind a black screen; B skips (`use_door`).
- `effect.c`: blood sprites (`game_blood`), `roomfx.c`: the room's ESP effects plus CORE00
  effects (muzzle flash, smoke, casings via `roomfx_throw`).
- Room objects: `obj2ds.py` models placed by `obj_model_set`, drawn only when inside the
  current camera's view area (PS1 `FUN_80033f70` / `FUN_8002bc00`). Water, glass and light among
  them are see-through and animated (`upload_object_texture`, `draw_water`; engine-notes 4).

### 4.11 The hall terminal (`main.c`, "terminals")

`SCE_TERMINAL = 14`. `terminal_start(a)`: program `data[0] & 3`, screen camera `data[2]` (the
hall: camera 15, the computer's desktop); 0 = door lock service (implemented), 1 = fingerprint
check (`terminal_rodem_fingerprint 0x800384dc`, ported: `TR_*`, main.c).
`terminal_tick` runs at the game's rate while `term.active` (the game ticks stop): it cuts to
the screen camera, opens a window over 12 ticks, types the PS1's texts into it a character a
tick (sound 0x10; `|n` colour, `]` line, `[nnn` pause), waits for A/B after each, asks for the
Blue Card Key in the message box, then shows the doors (camera 9 and 2, 60 + 60 ticks with the
lock sound 0x12 between) and closes the window. The text is drawn into the background bitmap
on five palette entries taken from the picture's least used ones (`terminal_palette`, the
picture reloads afterwards); the font is libnds' 8 x 8 squeezed to 6 columns. Details:
`docs/engine-notes.md` (computer programs).

---

## 5. Data formats (summary; full definitions in `source/formats.h`)

| Magic | File | Content |
|---|---|---|
| RBG1 (`BgHeader`) | `bg/roomXXX_camNN.bin`, `files/*.bin`, `title/*.bin` | u32 magic, u16 palette[256], LZ77 8 bpp 256x256 (or 256x192) |
| RMK2 (`MaskHeader`) | `mask/*.bin` | foreground mask atlas + quads (with mask group) |
| room (`RoomHeader`) | `room/roomSRR0.bin` | cameras, switches, boxes, doors, scripts, messages (ASCII + `\n \f \v`), floor sounds |
| RMD1 (`ModelHeader`) | `model/*.bin`, `room/*_rbj*.bin` | bones, display lists, frames (offset, speed, rotations x8), animations (pool entries frame \| flags<<12) |
| `_sets.bin` | `model/emXX_sets.bin` | u8 count, u16 first animation per set |
| RBS2 | `sound/*.bin` | sound banks |
| RMU3, RMU4 | `music/*.bin` | music: MAIN, SUB (format 1 = 8-bit) |
| RMV3, RMV4 (RMV1/RMV2) | `movie/*.bin` | movies: key frames + tile deltas, 8-bit audio (RMV4: with parts of another movie's file; older: whole frames) |
| RIT1 | `menu/items.bin` | icons, palette, portrait, item names |
| RMP1 | `menu/maps.bin` | 20 map pages: table, 137 pieces (16 bytes), LZ77 images |
| RSV1 | `re2ds.sav` | save slots |
| RVC1 | `voice/*.bin` | IMA-ADPCM voice clips |
| text | `subs/subs.txt` | subtitles from `tools/subs2ds.py` (whisper.cpp over the voices and movies; optional) |
| `room/roomSRR0_rbj.bin`, `_rbj_eN.bin`, `_rbj_p.bin` | | the room's animations for Leon, enemy slot N, the partner |

Coordinates: PS1 units; y negative is up; a floor level is 1800 (`LEVEL_HEIGHT`). Directions:
RE2 units 4096 = 360 deg; the DS engine uses 32768 (RE2 * 8). Facing vector = (cos, -sin).

---
## 6. Converters and the build pipeline (tools/)

### 6.1 Overview

All converters are Python 3 stdlib only (run with `python3 -I`), plus two small C tools:
`tools/bss2ppm.c` (PS1 MDEC background decoder, needs FFmpeg libavcodec/libavutil/libswscale)
and `tools/lz77.c` (LZ77 compressor compatible with the DS BIOS). `build_assets.sh` builds
both on first use.

```
tools/build_assets.sh <extracted disc dir> [ROOM1000 ROOM1010 ...]
```

- Without room arguments, every `PL0/RDT/ROOM****.RDT` is converted (Leon A = 125 rooms).
- Rooms are converted in parallel with `xargs -P <cpus>` by `tools/convert_room.sh`.
- Output goes to `build/ds/...`, then everything is copied to `nitrofiles/` (which `rm -rf`s
  `nitrofiles/` first!). `nitrofiles/` and `build/` must never be committed.
- The disc is extracted with `tools/extract_psx_iso.py` (writes movies/XA as `.raw2352` raw
  sectors which `str2ds.py`/`xa2ds.py` need).

### 6.2 Per-room steps (`convert_room.sh ROOMsrr0`)

| Step | Tool | Output |
|---|---|---|
| decode BSS backgrounds (MDEC) | `bss2ppm` | `build/bg/roomsrr_camNN.ppm` |
| room data to JSON | `rdt2json.py` | cameras, switches, collision, doors, scripts, messages (keeps `\f` page and `\v` question codes) |
| foreground masks | `bssmask.py` + `mask2ds.py` | `mask/roomsrr_*.bin` (RMK2) |
| backgrounds | `bg2ds.py` | `bg/roomsrr_camNN.bin` (RBG1, LZ77) |
| room binary | `room2ds.py` | `room/roomsrr0.bin` (spawn camera argument: 2 for ROOM1000) |
| room sound bank | `vab2ds.py --rdt` | `sound/roomsrr0.bin` |
| room animations (RBJ) | `rbj2ds.py` | `room/roomsrr0_rbj.bin` (Leon), `_rbj_eN.bin` (enemy slots), `_rbj_p.bin` (partner, RBJ mask bit 1) |
| path zones | `blk2ds.py` | `room/roomsrr0_blk.bin` |
| object models | `obj2ds.py` | `room/roomsrr0_obj.bin` |
| room effects (ESP) | `resp2ds.py` | `room/roomsrr0_esp.bin` |

### 6.3 Global steps (`build_assets.sh`)

| Data | Tool | Source on disc | Output |
|---|---|---|---|
| Leon model | `pld2json.py` + `model2ds.py` | PL0/PLD/PL00.PLD (+ W00) | `model/leon.bin`, `_tex.bin` |
| Leon per weapon | `plw2ds.py` | PL00Wnn.PLW | `model/leon_wNN.bin` |
| Leon's other clothes, Ada | `plw2ds.py [--skin]` | PL02 / 04 / 06 / 08 / 0A / 0E.PLD, PL08W02, PL0EWnn | `model/plXX_wNN.bin`, `_tex`, `_skin` |
| enemies/characters | `em2ds.py [--ada]` | SLES_009.72 + CDEMD0.EMS, CDEMD2.EMS | `model/emXX.bin`, `_tex`, `_sets`, `_skin`; `emXX_a.bin` while Ada is played; `em40/44/46_chest.bin` the chest that opens; `em36/37_leon.bin` Leon's moves with them (15 parts); `em28/30/31/33/34_shapes.bin` the shapes of the G adult's and Birkin's parts |
| room lights | `lit2ds.py` | PL0/RDT/*.RDT (section 9) | `room/<rdt>_lit.bin` |
| doors | `vab2ds.py`, `do2ds.py` | COMMON/DOOR/DOORnn.DO2 | `sound/doorNN.bin`, `door/doorNN_*` |
| enemy sounds | `enemse2ds.py` | COMMON/SOUND/ENEMSE.VBS | `sound/enemseNN.bin` |
| core sounds/voice | `vab2ds.py --vb` | CORE00.EDH/VB | `sound/core00.bin` |
| title sounds | `vab2ds.py --vb` | CORE11.EDH/VB | `sound/core11.bin` |
| weapon sounds | `vab2ds.py` | ARMSnn.EDH/VB | `sound/armsNN.bin` |
| music | `bgm2ds.py` (+ `--table`) | MAINxx.BGM, INIT_TBL.DAT | `music/*.bin`, `bgm_table.bin` |
| inventory | `menu2ds.py`, `itps2ds.py` | ST0.TIM, ITEMALL.PIX, ITPS.ITP | `menu/items.bin`, `pictures.bin` |
| effects | `esp2ds.py`, `resp2ds.py --core` | CORE00.ESP, CORE01.TIM, TEX_PAL.TIM | `effect/core.bin`, `core_fx.bin` |
| title screen | `title2ds.py` | TIT_BG.TIM, TMOJI.TIM | `title/*` |
| options menu | `config2ds.py` | CONFIG.BIN's pictures | `menu/config*.bin` |
| ending | `ending2ds.py` | (its docstring) | `ending/*`, `reward.bin` the weapons won |
| map | `map2ds.py` | SLES_009.72 + MAPS.PIX | `menu/maps.bin` (RMP1) |
| ROM icon | `icon2ds.py` | TIT_BG.TIM (eye) + TMOJI.TIM ("2") | `build/icon.bmp` (32x32, 16 colours) |
| documents | `files2ds.py` | FILES.TIM | `files/*` |
| YOU DIED | `die2ds.py` | DIED00.DIE | `die/died00.bin`, `die/died00_snd.bin` |
| ending | `ending2ds.py` | ENDING.BIN, END00.TIM, END10-14.TIM | `ending/pic0..4.bin`, `ending/text.bin` |
| voices | `xa2ds.py` | STAGEn.BIN + VOICE0n.XAS.raw2352 | `voice/*` |
| movies | `str2ds.py --fps [--base]` | *.STR.raw2352 | `movie/*.bin` (15 fps opening, 10 fps in-game, to fit 512 MB) |

The `Makefile` picks up `build/icon.bmp` as `GAME_ICON` if it exists (path built from the
Makefile's own directory: `_ICON := $(dir $(abspath $(firstword $(MAKEFILE_LIST))))build/icon.bmp`),
otherwise the libnds default icon is used. The icon is disc-derived -> never committed.

### 6.4 Debug/preview tools (not in the pipeline)

`scd_disasm.py` (room script disassembler — the most useful one), `room_map.py` (top-down
collision map), `check_projection.py`, `ds_preview.py` (renders a DS frame from converted
files), `preview_model.py`, `preview_anims.py` (contact sheet of animations),
`door_preview.py`, `reachability.py` (collision rule check from every door), `tim2png.py`.

Typical:
```
python3 -I tools/scd_disasm.py <disc>/PL0/RDT/ROOM1010.RDT | less
```

### 6.5 Building the ROM

```
make DEVKITPRO=/opt/devkitpro DEVKITARM=/opt/devkitpro/devkitARM
```
Result `re2ds.nds` (~ 450-500 MB with all movies). The Makefile rebuilds the ROM when
`nitrofiles/` changes. For melonDS on the Mac: `start.command` syncs the SD folder
`~/Documents/re2ds-sd` (DLDI SD image, saves) and starts melonDS. VS Code: the user has local
`.vscode/c_cpp_properties.json` and `tasks.json` (excluded via `.git/info/exclude`, NOT
committed); `code` CLI was installed via the VS Code command palette.

---

## 7. Testing

The user tests on real hardware (R4 flashcart, DSi XL) and in melonDS. Claude cannot see the
DS screen; only host tests. **Host tests run the real engine C files with stubbed graphics.**

### 7.1 Host tests (`tests/`)

| Test | Build | Run / purpose |
|---|---|---|
| `script_host.c` | `cc -O1 -g -fsanitize=undefined -Isource tests/script_host.c -o build/script_host` | `build/script_host $(ls nitrofiles/room/room????.bin)` (not `room*0.bin`: that also matches the `_rbj_e0.bin` files, counted as "bad header") — runs every room's scripts, reports unknown opcodes, hangs, out-of-range access. `SHOW_SPAWNS=1` prints sce_em_set, `AOTS=1` every AOT (type, data bytes), `ITEMS=1` the item AOTs. |
| `enemy_host.c` | `cc -O1 -g -fsanitize=undefined -Itests/stubs -Isource tests/enemy_host.c source/script.c source/enemy.c source/enemies/*.c source/plc.c -o build/enemy_host -lm` | one room's enemies vs a fake Leon. Env: `PREFLAGS=4:0x89` (flags before the room script), `SHOVE` (Leon stays where he is pushed), `TICKS` (default 100), `PX`/`PZ`/`PY` (Leon position), `NOISE` (from tick `NOISE_AT` on), `SHOOT` (Leon shoots every 15 ticks), `MASH` (button mashing when grabbed), `TRACE` (per-tick enemy dump with y and surface, sounds, blood), `ZONES=nitrofiles/room/room1020_blk.bin`, `WALLS` (use room collision; the lickers' wall crawl reads the boxes always), `EVENT=n` (start event function n at tick 5, e.g. `EVENT=3` lets the arms of room 205 out), `MEMBERS=tick:slot:member:value,...`, `LOOK=<Leon's facing>` (what his head turns to, every 45 ticks), `ROCKET=tick` (the rocket launcher is fired at the second tyrant), `SPAWN=slot:type:flags:x:y:z:dir,...` (an enemy the script only sets behind flags, e.g. room 10A's wall licker `0:0x22:0x0101:-27000:-3000:-12400:1024`), `FLAGS=array:bit,...` (set after the room's init, e.g. `1:3` for the partner following), `PARTNER_HP` (her kept health, 0 at a new game), `PLAYED=14` (Ada is played: the enemies of CDEMD2), `SHOOT_UNTIL` (no more shots from that tick on), `SPARE` (Leon's health by main.c's rule: a first hit that would kill by 14 or less leaves him 0, for the enemies that bite his head off then), `PDIR` (Leon's facing, DS units), `PMOVE=from:to:vx:vz` (Leon walks that much a tick in those ticks, facing that way), `USE=tick:item[:aot]` (the item USEd at that tick: variable 2, and variable 0 = the AOT; e.g. `USE=20:0x2f:2` lights room 206's fireplace). |
| `movie_host.c` | see the file's head | a movie unpacked as `movie.c` does, against the disc's pictures |
| `roomfx_host.c` | see the file's head | runs every effect of a room: starts, moves, ends, stays inside its data |
| `save_host.c` | see the file's head | the power goes at every step of a save; the slots must be the old or the new ones |
| `player_host.c` | see the file's head | Leon to Ada and back at the doors, with a save in between; the clothes of 208 |
| `cutscene_host.c` | `cc -Itests/stubs -Isource tests/cutscene_host.c source/script.c source/enemy.c source/enemies/*.c source/plc.c -o build/cutscene_host -lm` | `./build/cutscene_host nitro:/room/room3010.bin <event> [ticks]` — runs a scene (plc, messages, cuts, voices, spawns); ends when no thread runs. Loads `_rbj_eN.bin` and `_rbj_p.bin`. `PREFLAG=4:89` sets flags before the room script (comma list), `PX`/`PY`/`PZ` place Leon, `FROM=0x404 CUT=8` lets him come from a room, `PLAYER=14` as Ada; event `-1` = only the arrival. `TRACE_MEMBERS=1` prints the script's enemy member sets (e.g. when room 201's event 4 signals its licker). |
| `door_host.c` | `cc -Itests/stubs -Isource -ffunction-sections -Wl,-dead_strip tests/door_host.c source/script.c -o build/door_host -lm` | `build/door_host 0` — door program positions; `DOOR_DUMP=30,120` dumps frames. |
| `reverb_host.c` | see the file's head | the reverb against the SPU's own calculation: likeness, loudness, time |
| `music_host.c` | `cc -O1 -g -fsanitize=undefined -Itests/stubs -Isource tests/music_host.c -o build/music_host -lm` (`-DMAX_VOICES=n` to try other limits) | `./build/music_host <stage> <room hex> [seconds] [frame:id:op,...] [slow]` — plays a room's music: voices busy, notes that took a sounding voice (held / fading), DS channels missing (one-shots free theirs at their end), sound messages per frame, summed channel volume (peak/average; the DS clips past about 127, the music's limit is 160). |

`tests/stubs/` holds a fake `nds.h` etc. **When adding a new `game_*` hook called from
script.c or an enemy (enemies/game.h), add a stub to all four host tests** (this session added
`game_player_hurt`, `game_player_killed`, `game_aot_on`, `game_busy`).

### 7.2 Sanitizers on macOS

- ASAN-built host binaries hang on this macOS (known issue) -> use `-fsanitize=undefined` only.
- `timeout` is not installed. Use perl alarm:
  ```
  perl -e 'alarm 60; exec @ARGV' build/script_host nitrofiles/room/room*0.bin
  ```
- Sweep that was clean at the end of this session: script_host over all 125 rooms with UBSan;
  enemy_host for 1020 (zombies), dog rooms, crow room, licker rooms, 301 partner scene.

### 7.3 Compile check of the DS build

`make clean && make WARN=1` reports what the room scripts want and the port lacks (`script_warn`).

`make clean && make ROOMTEST=1` starts with a list of rooms (`room_tests[]`, `room_test` in main.c):
Leon stands at or near the thing to test with the item it needs; the bosses are at the end of the list,
each before its fight, with a magnum. B: the normal title; L + SELECT in
the game: back to the list. Another room is one more line of the table. Not for releases.
`make ...` must build with no warnings (the Makefile uses `-Wall`). Unused static functions
produce warnings -> remove them.

Entering a room (engine-notes.md, "Order of a frame and of a room change"): a door only notes itself
(`use_door`, `door_noted`), `change_room` follows at the end of the tick. `enter_room` places Leon and the
camera, runs the init script and all threads once (`script_room_enter`), then every enemy's start
(`enemy_room_start`); `first_camera` shows the picture. `play_reset` clears what a new game, a load or a death
must not keep. A new static that belongs to a room or a game goes into one of these.
Speed: `model_turn` (turn.c) and `draw_bone` lie in the ITCM. The hardware divider and square root may only be
used by the main thread, never in an interrupt.
Bursting parts: one system, `burst_part` / `bursts_tick` / `bursts_draw` (enemies/bursts.c), for Ivy, the moth
and the scripts' `sce_parts_bomb`. `dark_parts` are the parts an enemy's own routine does not show,
`parts_off` those a script switched off, `hide_bones` those torn off.
Steps: every enemy moves with `step_to` (enemies/move.c): the whole step, then out of the others' cylinders
(`put_apart`) and out of the room's boxes (`game_push_out`, main.c). `script_flags` (CHAR_NO_BODY,
CHAR_STAYS, CHAR_NO_WALLS) switch parts of it off.
Birkin's looks (`bk`, enemies/birkin.c; `load_shapes`, load.c): shapes, sizes and tints of single parts and the roving
eyes, one Birkin per room. Every type's own shadow is in the table
`init_shadow` (half sizes, as on the PS1); a room script can change it.

### 7.4 What only the user can test

Everything visual and timing-related: animations, camera, map look, message layout, the
terminal flow, sounds, the icon on the R4 menu. After a test round the user reports in German
with short sentences / screenshots; wait for "klappt"/"passt" before committing.

---

## 8. Reverse-engineering workflow

### 8.1 Files

- `SLES_009.72` (PS1 executable, loaded at 0x80010000, file offset = addr - 0x80010000 +
  0x800). Enemy AI is NOT in it: it lives in overlays in `PL0/PLD/CDEMD0.EMS`.
- `tools/research/psxexe_to_elf.py` wraps the EXE (+ overlays) into an ELF for Ghidra/REA.
- `tools/research/overlay_symbols.py SLES CDEMD0.EMS <type hex> <slot> <prefix>` prints the
  `--overlay FILE:OFFSET:SIZE:ADDR` argument (stderr) and the overlay's function-table symbols
  (stdout). Slot 0 code at 0x80100000, slot 1 at 0x8010d000. Loader table 0x8009328c,
  index `((type - 0x10) * 4 + 1) - slot`.
- Symbol files: `re2_symbols.txt` (main EXE names found so far), `re2_symbols_zombie.txt`,
  `re2_symbols_all.txt`. A symbol line `0xADDR name` makes Ghidra create a function there —
  this is how functions only reached through tables are found (e.g. 0x8004edb0, the terminal
  AOT handler).

Example (dog = type 0x20, slot 0):
```
cd tools/research
python3 -I overlay_symbols.py $DISC/SLES_009.72 $DISC/PL0/PLD/CDEMD0.EMS 20 0 dog > /tmp/dog.txt 2> /tmp/dog.arg
cat re2_symbols.txt /tmp/dog.txt > /tmp/sym.txt
python3 -I psxexe_to_elf.py $DISC/SLES_009.72 /tmp/re2_dog.elf /tmp/sym.txt $(cat /tmp/dog.arg)
```
Then open in REA (`mcp__rea__open_binary`), `mcp__rea__batch_decompile` the table entries,
`procedure_pseudo_code` for single functions.

When REA times out, Ghidra headless does the same (`support/analyzeHeadless <proj dir> <proj>
-import x.elf -processor MIPS:LE:32:default -preScript NoRet.java`, then `-process x.elf
-noanalysis -readOnly -postScript <a script that decompiles given addresses>`). Two traps:
without `-processor` Ghidra picks MIPS 64 R6 for these ELFs and every function decompiles to
`halt_baddata`; and its non-returning-function discovery marks `rand` (0x80015988) and
others as not returning, which cuts functions short ("Subroutine does not return"), so the
pre-script turns the option "Non-Returning Functions - Discovered" off.

### 8.2 Important PS1 addresses (main EXE)

| Address | Meaning |
|---|---|
| 0x800d... `obj` layout | enemy/player object; +0x14c anim select (0x0F0000 + key<<8 + anim), +0x144 speed, +0x156 HP |
| 0x80014c68 | move object by its speed along its direction |
| 0x80014fb4 | turn delta to a target (our `turn_delta`) |
| 0x800150f8 | cone check: returns 0 when INSIDE the cone |
| 0x80028a4c | animation blending (7 ticks) |
| 0x8002bc00 / 0x80033f70 | object culling by camera view area |
| 0x8003cf38 | player damage (x1.5 under 41, survive-once rule) |
| 0x8004edb0 | AOT type 14 handler (terminal) -> mode 7 -> 0x80036a90 |
| 0x80037c6c | terminal_door_lock_service |
| 0x800384dc | terminal_rodem_fingerprint (not ported) |
| 0x80069cbc / 0x80069fb4 | map page for a room / piece for a room |
| 0x800695ec / 0x8006a4a4 | map drawing / map screen |
| 0x8009328c | enemy code loader table |
| 0x8009c470 | weapon damage table (zombies) |
| 0x8009eed8 | weapon lower-key table |
| 0x8009f490 | AOT handler table (by AOT type) |
| 0x8009f94c | flag array pointer table |
| 0x800a13e0 | map image table |
| 0x800a2a08 | map page table |
| 0x800a0118 | voice/core file table per character |

Flag arrays (pointer table 0x8009f94c, PS1 bit order `0x80000000 >> (bit & 31)`):
array 4 = 0x800cc450 (story), 9 = 0x800cc508 (map visited), 11 = 0x800de0c4 (message answer,
bit 0x1F set = NO), 32 = 0x800cc51c (cleared), 33 = 0x800cc520 (map found).

### 8.3 Message codes (room message text)

`0xFC` newline, `0xFD arg` new page (we write `\f`), `0xFB arg` a question follows (we write
`\v`, and the low nibble of arg as a digit when it is not 0: which answers, engine-notes "Messages"), `0xFA arg` start code. Converter `rdt2json.py` keeps `\f` and `\v`; `menu.c` pages them.

### 8.4 Rules for porting

- Port behaviour, never copy data blobs into the repo; tables of numbers (speeds, damage,
  animation numbers) are fine in C with the PS1 address in a comment.
- Write a doc section (docs/enemy-*.md, engine-notes.md) for each ported routine: address,
  what it does, what we simplified.
- Mark guesses as such in comments ("not verified").

---

## 9. Known issues / untested state (end of this session)

Everything from PR #20 (develop) is **not yet tested by the user on the DS**, except: dog
sounds (fixed after report), map look (iterated), 301 Ben scene no freeze (fix done; user to
confirm), icon (made from disc).

Specific risks:
1. The enemies follow the PS1's states since December 2026 (docs/enemy-*.md); none of that was
   checked in the game yet. Mr X (Leon B) appears where the scripts put him, goes down under fire
   and gets up again (`docs/enemy-others.md` section 6).
2. Continuous fire: the SMG's casing rate is maybe too high. The rocket flies (core effect 2
   sub 5, `rocket_tick`, 768 a frame from the effect's own data) and Mr X flinches and goes
   down under 20000 HP (`tyrant_shot`).
3. Leon B: chosen at NEW GAME (the PS1 needs Claire A's clear data from disc 2); its start
   from ENDING.BIN, the rest is the room scripts with flag 1:1 - not played through.
4. Terminals: door lock service and the RODEM fingerprint registry (name board) ported.
5. Message paging: question boxes use 3 text lines + YES/NO; long questions may be cut.
6. Partner (slot 0xff): follows Leon while flag 1:3 is set and shoots zombies (PS1 routine
   `FUN_8005be50`, `docs/enemy-others.md` section 17); her shot's sound source and damage are
   assumed (the VP70's). Her HP (`0x800cc780`, 0 until room 410), the spiders' and dogs' bites on
   her (thrown back / forward), her death and the death sequence that follows, her health
   animations and her reactions to the spiders (aimed up / straight / down) are ported.
7. Alligator (0x23, room 40A0): ported with its cameras (`alligator_*`, enemies/alligator.c), the bite on the
   gas cylinder, the explosion (-> flag 5:0x1e) and the escape; not the cylinder's own polygons
   flying apart, and the escape of scenario B (0x80102898) never ran. Nothing of it was seen in the game.
8. Cockroaches (0x29): ported (`roach_*`): they cost no health; many of them on Leon for long kill
   him, keys shake them off. Those on him are drawn with his parts (`enemy_draw_clinging`).
9. Lickers and spiders on walls and ceilings are ported (`docs/enemy-others.md` sections 4
   and 5) but not tested on the DS yet; the spiders' poison flies (`spider_spit`).
10. Claire's weapons: ported, engine-notes section 13; not played by hand yet.
11. Ending: the movie, the picture and the results (rank, time, saves) are ported
    (`ending.c`, engine-notes section 8); the rewards and the clear data (Leon's other
    scenario; a slot with `saves == 0`) too,
    the extra modes (engine-notes section 8, "The extra modes"; `make DEBUG_HEAP=1` offers them at
    NEW GAME). Claire: chosen at NEW GAME, engine-notes section 13.
12. Ada model looks odd — confirmed identical to disc data; no change needed.

---

13. **Main RAM is tight** (2.9 MB of heap; the fullest room, 617, leaves 396 KB). `tools/heap_rooms.py`
    works out every room, `tools/gx_budget.py` the vertices and polygons; run both after adding files.
    `load_room` frees all of the old room before it reads the new one, so the heap stays whole; if a
    file still finds no place, `spare_memory` gives up the map's buffers. `make clean && make
    DEBUG_HEAP=1` shows heap, vertices, polygons and frame time over the game's screen.

## 10. Next steps (suggested order)

Leon A has every system it needs (November 2026): puzzles by USE (item AOTs), desks, both
terminals, water, damage areas, the partner, the ending with the rank, pushing statues and
crates (room 10C's red jewel needs it), poison, the scripts' fades and shakes, objects held
in scenes. What is left:

1. The user plays Leon A through on the DS; fix what turns up (state of the last PRs).
2. Release: PR develop -> main, then delete develop (remote + local) and recreate from main.
3. Leon B through (NEW GAME choice): Mr X's scripted appearances; play it through on the DS.
4. The smaller points of CHECKLIST B.
5. Performance on the real DS (polygon budget in rooms with many enemies; VERTEX_LIMIT).

---
## Appendix A. Finding a function

A list with line numbers was out of date after a day. The definitions of a file:

```
grep -nE '^[a-z].*\)( \{.*)?$' source/enemy.c source/enemies/*.c
```

Each file starts with a comment that says what it is for; the parts of main.c and the
others are set off by `// ------ name` lines (`grep -n '^// ---' source/main.c`).

## Appendix B. Named PS1 functions (tools/research/re2_symbols.txt)

```
# Startup / main loop
0x8002a338 main
0x8003673c pad_read_and_map
0x800310d0 task_scheduler
0x800396e4 player_control_dispatch
# Player control handlers (table 0x8009c398, indexed by obj+5)
0x80039760 pl_ctrl_00_stand
0x800399a4 pl_ctrl_01_walk
0x80039e10 pl_ctrl_02_run
0x8003a324 pl_ctrl_03_back
0x8003abf8 pl_ctrl_04_turn
0x8003f790 pl_ctrl_05_aim
0x8003afdc pl_ctrl_06
0x8003b11c pl_ctrl_07
0x8003b6d4 pl_ctrl_08
0x8003ba68 pl_ctrl_09
0x8003bee4 pl_ctrl_0a
0x8003c1d0 pl_ctrl_0b
# Player motion handlers (table 0x8009c3c8)
0x800398e8 pl_move_00_stand
0x80039bc8 pl_move_01_walk
0x8003a02c pl_move_02_run
0x8003a4a4 pl_move_03_back
0x8003adfc pl_move_04_turn
0x80040800 pl_move_05_aim
0x8003afe4 pl_move_06
0x8003b124 pl_move_07
0x8003b6e4 pl_move_08
0x8003ba78 pl_move_09
0x8003bf54 pl_move_0a
0x8003c1d8 pl_move_0b
# Terminals
0x80037c6c terminal_door_lock_service
0x800384dc terminal_rodem_fingerprint

# SCD opcode handlers (table 0x8009f560, used by room and door scripts)
0x8004fd7c scd_op_00
0x8004fd94 scd_op_01
0x8004fdf8 scd_op_02
0x8004fe10 scd_op_03
0x8004fe3c scd_op_04
0x8004fe74 scd_op_05
0x8004febc scd_op_06
0x8004fefc scd_op_07
0x8004ff38 scd_op_08
0x8004ff74 scd_op_09
0x8004ffbc scd_op_0a
0x80050024 scd_op_0b
0x80050058 scd_op_0c
0x800500b4 scd_op_0d
0x80050254 scd_op_0e
0x800502d4 scd_op_0f
0x800503a4 scd_op_10
0x800503e8 scd_op_11
0x8005045c scd_op_12
0x800505b8 scd_op_13
0x80050690 scd_op_14
0x800506a8 scd_op_15
0x800506c0 scd_op_16
0x800506f4 scd_op_17
0x80050740 scd_op_18
0x800507a8 scd_op_19
0x80050800 scd_op_1a
0x8005016c scd_op_1b
0x8004fd64 scd_op_1c
0x8005084c scd_op_1d
0x800508ec scd_op_21
0x8005094c scd_op_22
0x80050a0c scd_op_23
0x80050ab4 scd_op_24
0x80050ae4 scd_op_25
0x80050b24 scd_op_26
0x80050b70 scd_op_27
0x80050cf8 scd_op_28
0x80050d24 scd_op_29
0x80050db4 scd_op_2a
0x80051024 scd_op_2b
0x8005108c scd_op_2c
0x800515dc scd_op_2d
0x80051c80 scd_op_2e
0x80051e00 scd_op_2f
0x80051e2c scd_op_30
0x80051ea8 scd_op_31
0x80051f1c scd_op_32
0x80051f4c scd_op_33
0x80051f7c scd_op_34
0x80051fcc scd_op_35
0x800527a4 scd_op_36
0x800528d8 scd_op_37
0x800549c4 scd_op_38
0x80052764 scd_op_39
0x80052920 scd_op_3a
0x8005117c scd_op_3b
0x80050e60 scd_op_3c
0x800521b4 scd_op_3d
0x80052208 scd_op_3e
0x80052f08 scd_op_3f
0x80052f54 scd_op_40
0x800531d8 scd_op_41
0x80053318 scd_op_42
0x800533b4 scd_op_43
0x800534c8 scd_op_44
0x80054dc0 scd_op_45
0x800514d0 scd_op_46
0x80051544 scd_op_47
0x80051888 scd_op_48
0x80051c2c scd_op_49
0x8005313c scd_op_4a
0x80050ec8 scd_op_4b
0x80052c00 scd_op_4c
0x800146bc scd_op_4d
0x8005126c scd_op_4e
0x80053a90 scd_op_4f
0x80053acc scd_op_50
0x80053b08 scd_op_51
0x80052d50 scd_op_52
0x80053bd8 scd_op_53
0x80052a6c scd_op_54
0x80052504 scd_op_55
0x80052570 scd_op_56
0x80053b80 scd_op_57
0x80053438 scd_op_58
0x80053d08 scd_op_59
0x800543e4 scd_op_5a
0x8005349c scd_op_5b
0x80053e44 scd_op_5c
0x80053fd0 scd_op_5d
0x800541d0 scd_op_5e
0x80053d70 scd_op_5f
0x80054578 scd_op_60
0x80050fac scd_op_61
0x800542c4 scd_op_62
0x80053174 scd_op_63
0x800529c0 scd_op_64
0x80052c64 scd_op_65
0x8005336c scd_op_66
0x800510f8 scd_op_67
0x800511e8 scd_op_68
0x80051398 scd_op_69
0x800546b4 scd_op_6a
0x8005476c scd_op_6b
0x800508a8 scd_op_6c
0x80054998 scd_op_6d
0x80051d4c scd_op_6e
0x80054a44 scd_op_6f
0x80054a8c scd_op_70
0x80054b28 scd_op_71
0x800519fc scd_op_72
0x80054bd8 scd_op_73
0x80053cb8 scd_op_74
0x80052b30 scd_op_75
0x80054498 scd_op_76
0x80053ef4 scd_op_77
0x80053f40 scd_op_78
0x80053f98 scd_op_79
0x80054c58 scd_op_7a
0x80054d10 scd_op_7b
0x800547b8 scd_op_7c
0x80054820 scd_op_7d
0x800548dc scd_op_7e
0x8005492c scd_op_7f
```

## Appendix C. Enemies spawned by the init/entry scripts per room (generated)

From `SHOW_SPAWNS=1 build/script_host nitrofiles/room/room*0.bin` (type hex x count; only scripts that run without events/flags, so story spawns may be missing).

| room | types |
|---|---|
| 100 | 1fx6 |
| 101 | 48x1 1fx4 |
| 102 | 1fx4 |
| 103 | 11x1 1fx3 |
| 104 | 1fx6 |
| 105 | 10x3 |
| 106 | 12x1 13x1 |
| 107 | 10x3 |
| 109 | 21x6 |
| 10a | 10x2 |
| 110 | 10x3 |
| 113 | 1fx5 |
| 114 | 10x3 |
| 115 | 51x1 |
| 118 | 13x1 1fx2 |
| 119 | 1fx5 |
| 11a | 12x1 13x1 |
| 11b | 1fx6 |
| 11d | 1fx7 |
| 201 | 22x1 |
| 202 | 4ax1 |
| 204 | 22x1 1fx1 |
| 205 | 2dx10 |
| 207 | 13x1 1fx3 |
| 209 | 1fx6 |
| 20a | 1fx6 |
| 20b | 1fx6 |
| 20c | 13x1 1fx3 |
| 210 | 10x1 |
| 211 | 20x2 |
| 212 | 20x2 |
| 215 | 12x5 |
| 216 | 41x1 |
| 219 | 41x1 |
| 21a | 20x2 |
| 300 | 40x1 |
| 301 | 41x1 46x1 |
| 302 | 25x2 |
| 304 | 41x1 |
| 305 | 20x2 |
| 30b | 50x1 |
| 401 | 18x1 |
| 403 | 41x1 |
| 404 | 41x1 47x1 50x1 |
| 405 | 25x2 |
| 407 | 25x2 |
| 408 | 41x1 |
| 409 | 41x1 47x1 |
| 40a | 23x1 41x2 |
| 40b | 41x1 |
| 40d | 41x1 |
| 40e | 41x1 |
| 410 | 41x1 54x1 |
| 500 | 41x1 31x1 |
| 501 | 41x1 |
| 502 | 41x1 1fx5 |
| 503 | 41x1 |
| 504 | 41x1 |
| 505 | 41x1 |
| 507 | 2ax1 |
| 508 | 41x1 1fx4 |
| 509 | 31x1 |
| 603 | 16x1 |
| 605 | 24x2 |
| 607 | 43x1 |
| 608 | 3fx1 |
| 609 | 24x2 |
| 60a | 2fx6 |
| 60b | 2ex2 2fx1 |
| 60d | 3ex1 |
| 60e | 2ex1 2fx8 |
| 60f | 24x3 |
| 610 | 15x3 16x2 |
| 611 | 3fx1 |
| 613 | 3ax1 3bx6 |
| 614 | 3bx1 |
| 615 | 16x5 |
| 616 | 24x2 |
| 617 | 34x1 |
| 702 | 41x1 2bx1 |
| 703 | 4fx1 55x1 |

Type key: 0x10-0x1F zombies, 0x20 dog, 0x21 crow, 0x22 licker, 0x23 alligator, 0x24 licker (red), 0x25 spider, 0x26 small spider, 0x27 G embryo, 0x28 G adult, 0x29 cockroach, 0x2a Mr. X, 0x2b second tyrant, 0x2c burning arm, 0x2d zombie arms, 0x2e / 0x39 Ivy, 0x2f vines, 0x30 / 0x31 / 0x33 / 0x34 / 0x36 / 0x37 Birkin, 0x3a moth, 0x3b larvae, 0x3e / 0x3f lab machines, 0x40+ people.

## Appendix D. Existing docs

- `docs/damage.md`: RE2 (PS1, SLES-00972) – hits and weapon damage
- `docs/enemy-others.md`: RE2 (PS1, SLES-00972) – all enemies but zombies
- `docs/enemy-zombie.md`: RE2 (PS1, SLES-00972) – zombie AI
- `docs/engine-notes.md`: RE2 (PS1, SLES-00972) – scripts, cutscenes, effects, media
- `docs/how-re2ds-works.md`: How re2ds works – from the disc image to the DS ROM
- `docs/player-control.md`: RE2 (PS1, SLES-00972) – player control
- `ROADMAP.md`: re2ds – roadmap to the complete game
- `README.md`: re2ds – Resident Evil 2 (PS1) on the Nintendo DS

End of handoff. Keep this file updated at the end of each larger session.
