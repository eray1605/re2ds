# Review: `enemy.c` split into `enemies/`

Date: 2027-01-02. Branch `feature/enemy-files`, working tree against its base commit `cabfd17`.

Scope: `source/enemy.c` (27,700 lines) became `source/enemies/*.c/.h` plus a small `source/enemy.c`; the
`if` / `switch` chains over enemy types became members of `EnemyKind`. Also looked at: Makefile, docs, tests, tools,
the comment changes in `main.c`. Requirement: the game behaves as before.

## Verdict

**No change of behaviour was found that the game can reach.** The dispatch gives the same answers as the old chains for
every type that has a model; the one difference (finding 3) concerns five type numbers nobody can spawn. Memory
placement, cache flushes and the build are in order. What is left is upkeep: a few wrong documents, two traps for
whoever adds an enemy, and very long functions that were long before.

Not proven here: how it looks and how fast it runs on a DS. That needs a played test.

## What became of the findings (same day)

- **Fixed:** 2, 3, 4, 5 (both functions are `static inline` again), 6, 9, 10, the build line, every entry under "Outdated or
  wrong documents", and comments in `plc.c`, `roomfx.c`, `acid.h` and the test stubs that still pointed to `enemy.c`.
- **1:** both are part of the commit; a copy with exactly the files git would take builds.
- **7:** nothing to do. **8:** left for later: the compiler sees a mismatch.
- **Maintainability and long functions:** for later steps, each on its own branch.

The line numbers below are those before the fixes.

## What was checked, and how

| What | How | Result |
|---|---|---|
| Every function | both versions cut into functions, comments removed, compared token by token | all old bodies are the same but for `dog_enter` -> `new_state` (same body), numbers replaced by `TYPE_*`, and 16 functions read by hand (the dispatch and what it touches). `actor_tick`, `is_actor` and `is_tyrant` are gone, their cases are in the kinds |
| Tables, macros, static variables, structs | the same comparison at file level | none lost, none twice, no macro with two values, no `static` variable in a header. The structs got names, their fields are unchanged; `EnemyType` has the new `kind` |
| Old chains against `EnemyKind` | read type by type: reset, begin, spawn, tick, struck, spared, bodies, step_bodies, wall, unmoved, no_body, blood | equal, see findings 3 and 7 |
| `bodies`, `step_bodies`, `wall_radius`, `pushed_by_others`, `alive`, `enemy_blocks_player`, `enemy_in_box` | host test, old and new: types `0x00`-`0x5f`, 40,000 random enemies each | equal for 91 of 96 types; the other five are finding 3 |
| What the recorder did not reach | nine staged scenes, old and new, 24 random runs of 900 ticks each, all enemies compared after every tick, undefined-behaviour sanitizer on | equal (after leaving out two unused fields, finding 7). Lines reached: `chest_tick`, `embryo_scene`, `sut_burst`, `tyrant_scene` 100 %, `sut_scene`, `gb_change` 99 %, `react_fire` 94 %, `partner_pick` 62 % (the rest by text only) |
| Room scripts | `cutscene_host`, 10 rooms x 20 events, old and new | 200 runs, equal output |
| `enemy_room_reset` | each old assignment looked up in the new `*_reset` functions | all there. What was not reset before still is not |
| ITCM | `nm`, `size`, disassembly of the existing `re2ds.elf` (`make -n`: up to date with the sources) | `draw_bone` is in the ITCM once, 7,628 bytes (before: 7,756). The ITCM holds 24.8 of 32 KB |
| Memory | old and new objects, same flags | code 32 KB smaller, constants 1 KB more, variables the same. Stack of `enemy_tick` 80 bytes (216 before), `enemy_draw` 1,256 (1,360) |
| Cache | all `DC_FlushRange` calls | five before, the same five now, same ranges |
| Object names, dependencies | `source/` and `source/enemies/` share one object folder | no two files of one name; the `.d` files name the headers in `enemies/` |
| Prototypes | `-Wmissing-prototypes -Wredundant-decls -Wshadow -Wextra`; clang's `-Wmissing-variable-declarations` | no function or variable without a declaration in scope, no conflict. `main.c` now includes `enemies/game.h`, so the compiler compares both sides. No include cycles |
| Build lines | `enemy_host` and `cutscene_host` built from the documented lines | both link |

**Not checked:** the ROM was neither built nor started; picture, sound, frame time and texture loading on a DS or in
melonDS; drawing code (the same text, but the host test has no graphics); `claw_arm_struck`, which the game cannot reach
(that arm is never aimed at); a third of `partner_pick` by running it. The recorder's own runs were not repeated.

## Findings

NEW: caused by the split. OLD: was there before. All but the second half of 5 are CONFIRMED by reading both versions or by a
test.

| # | Severity | Where | What and consequence | New / old | Status | Suggested fix |
|---|---|---|---|---|---|---|
| 1 | medium (process) | `source/enemies/`, `tests/stubs/malloc.h` | Both are still untracked. A commit of the changed files alone does not build from a fresh clone | NEW | CONFIRMED | `git add source/enemies tests/stubs/malloc.h`, then build once from a clean checkout |
| 2 | low | `.vscode/tasks.json:14` (local file, not in the repo) | The task "Host-Test: Gegner" lacks `source/enemies/*.c`: it no longer links | NEW | CONFIRMED | add it to the line |
| 3 | low | `enemies/zombie.c:687` `zombie_spared` | Types without an entry in `kinds.c` (`0x32`, `0x35`, `0x38`, `0x3c`, `0x3d`) get the zombie's kind. In the states 13, 17 and 18 they are not aimed at; before, only real zombies were spared. No model exists for these types, so they never spawn | NEW | CONFIRMED | `is_zombie(e) &&` as in `zombie_step_bodies`, or leave it |
| 4 | low (trap) | `enemies/kinds.c:80` `kinds_begin` | Runs `begin` once per line of the table, not once per kind. Right today (each has one type); a kind with `begin` and two types would count its timers down twice a tick | NEW | CONFIRMED | skip a kind that an earlier line has, in `kinds_reset` too |
| 5 | low (speed) | `enemies/draw.c:339`, `:442` | `flinch_bend` and `eye_shift` were inlined into `draw_bone` in the ITCM and are calls into main memory now: two an enemy (parts 0 and 1), two a part with a moving eye. More calls between files also lose inlining elsewhere. Probably not measurable (PLAUSIBLE) | NEW | CONFIRMED | measure 40B or 207 with `DEBUG_HEAP=1` against the old build; if it shows, make them `static inline` in their headers |
| 6 | low | `enemies/state.h:447-449` | Repeats the five diagnostic variables `enemy.h:141-142` declares | NEW | CONFIRMED | drop them in `state.h` |
| 7 | none | `enemies/actor.c:45`, `enemies/g_adult.c:860`; `enemies/body.c:63` | `ga_meter` and `ga_lay_cd` are set for the G adult alone (before: for every actor), and `wall_radius` asks `mo_air` of every type. Only the G adult reads the first two, only `moth.c` sets the last | NEW | CONFIRMED | none |
| 8 | low | `enemies/game.h`, `script.h` | Nine `game_*` functions are declared in both (before: in `enemy.c` and `script.h`). Two places to change, but the compiler sees a mismatch | OLD | CONFIRMED | keep one; `game.h` includes `script.h` already |
| 9 | low | `enemies/tyrant.c:44` | Own `extern int script_stage, script_room` although `script.h` is included | OLD | CONFIRMED | delete the line |
| 10 | low | `enemies/draw.c:322` | The comment says `draw_bone` takes 4 KB of the ITCM; it is 7.6 KB | OLD | CONFIRMED | correct the number |

## Maintainability

The split is a clear gain: one enemy is one file, most of its state is `static` there, and `kinds.c` is the only list. Left to do:

- **Type checks outside the kinds.** `state.h:425` says `enemy.c`, `hit.c` and `aim.c` know the enemies only through
  `EnemyKind`. That is the aim, not the state: `enemy_member_get` / `enemy_member_set` and `enemy_tick` (`enemy.c`),
  `hit_body` (`hit.c:72`), `enemy_draw` and `draw_bone` (`draw.c`), `init_shadow`, `shadow_dies` (`shadow.c`),
  `load_type` (`load.c`) still ask for types. Good next members: `member_set` (what a script writes), `hit_body`,
  `draw`, `dead` (a tick of the corpse).
- **Data by type number** lies in `hit_bodies` (`hit.c:45`), `hit_tables.h` and the table in `init_shadow`
  (`shadow.c:26`). Who forgets a new enemy there gets a zombie's hit box or no shadow, without a message.
- **Shared state** that many files write: `grab` (22 files), `bk` (10). `bk` is the looks of all Birkins and the G adult, so only one of
  them can be in a room; worth a line in `birkin.h`. `sut`, `alg` and `roach` are public mostly because `draw.c` reads them: a
  `draw` member would let them be `static`.
- **Headers show too much:** the state numbers of most enemies (`GB_*`, `G1_*`, `CROW_*`, `LICK_*`, `IV_*`, ...) are in the headers
  although one or two of each are used elsewhere.
- **Files that include each other:** `zombie` with `aim`, `burning`, `crawler`, `grab`, `move`, `zombie_hit`, `zombie_vomit`; `body` with
  `move` and `alligator`; `tentacle` with `train`. `draw.c` needs 28 headers, `enemy.c` 27.
- **Names:** `x_turns` / `x_turn` (`g1_turns`, `dog_turn`, `alligator_turn`) means "its tick" but reads like turning round, which
  other functions with that word do. `x_start` beside `x_spawn` is as unclear. Suggestion: `x_kind_tick`, `x_kind_spawn`.
- **Object names:** two files of one name in `source/` and `source/enemies/` would silently lose one. `HANDOFF.md` says so; the
  Makefile could stop with an error.

## Longest functions (a to-do for later steps)

45 of 921 functions have more than 100 lines. The split made none of them longer.

| Lines | Function | File |
|---:|---|---|
| 603 | `gt_command` | `tentacle.c` |
| 485 | `moth_tick` | `moth.c` |
| 482 | `g1_tick` | `birkin_g1.c` |
| 460 | `g2_tick` | `birkin_g2.c` |
| 374 | `gb_tick` | `birkin_b.c` |
| 306 | `licker_tick` | `licker.c` |
| 299 | `g_adult_tick` | `g_adult.c` |
| 295 | `ivy_tick` | `ivy.c` |
| 244 | `glast_tick` | `birkin_last.c` |
| 227 | `spider_wall` | `spider.c` |
| 203 | `sut_fight` | `super_tyrant.c` |
| 198 | `crow_acts` | `crow.c` |
| 194 | `embryo_tick` | `embryo.c` |
| 192 | `embryo_on_leon` | `embryo.c` |
| 186 | `zombie_struck` | `zombie_hit.c` |
| 168 | `enemy_draw` | `draw.c` |

Most are one `switch` over the states: one function per state, as `dog.c` has it, is the simple way. `zombie_struck` mixes blood,
head, arms, shotgun and stagger and would gain most from being split by weapon.

## Outdated or wrong documents

| Where | What | |
|---|---|---|
| `HANDOFF.md:311` | The recipe for a new enemy leaves out `hit_bodies` (`hit.c`), `hit_tables.h`, `init_shadow` (`shadow.c`) and, for extra files of a model, `load_type` (`load.c`) | NEW |
| `enemy-others.md:1575` | `marvin_turns` is in `enemies/person.c`; only `turn_mesh` and `turn_over` are in `draw.c` | NEW |
| `CHECKLIST.md:146` | "`is_person` branch, enemies/person.c": it is `person_tick` now | NEW |
| `enemies/state.h:425` | The claim about `enemy.c`, `hit.c`, `aim.c` (see Maintainability) | NEW |
| `selber-programmieren.md:165` | The example line with `e->airborne = ...` is not in `licker.c`, nor was it in the old `enemy.c` | OLD |
| `selber-programmieren.md:530`, `:533` | `main.c` has 10,000 lines (not 3800), `script.c` 1,400 (not 900) | OLD |
| `selber-programmieren.md:355`, `:908`, `:808` | `print_status` and `licker_drop` do not exist any more | OLD |
| `HANDOFF.md:327` | `enemy_hit` is described with a cone and two distances; it has the PS1's boxes (`CHECKLIST.md` says so too) | OLD |
| `HANDOFF.md:364` | `ACT_IDLE/WALK/ATTACK/FLINCH` do not exist; there is only `ACT_STAND` | OLD |
| `HANDOFF.md:628`, `tests/cutscene_host.c:4` | The build line has no `-lm` (README has it): fine on macOS, may not link on Linux | OLD |

## Before merging

1. Findings 1 and 2; the four NEW lines of the table above.
2. A clean build (`make clean && make`) and a start in melonDS.
3. Play the rooms whose code only ran in staged tests: 301 (Ben), 604 (Mr X), 702 (the second tyrant and the rocket), 509 (B, the
   change), and any fight with Ada or Sherry along.
