# re2ds – checklist of what is still missing

As of 2026-12-31, branch `feature/title-sounds`. Every room of Leon's disc 1 loads,
its scripts run without an unknown opcode or a hang in `tests/script_host.c`, and every enemy type the
rooms spawn has a handler; nobody has played Leon A through since the enemies were rewritten.
What is left is mostly details (B) and testing (C); a tick with "not seen in the game yet" means
written, not proven. Each item names what is missing, the room or type, the place in the code, the source of the
claim and an effort guess: **S** hours, **M** a day or a few, **L** a week or more. "Scan" as the
source means: found by reading all 125 room scripts against the code, not in any other document.
**(unverified)** marks what could not be checked in the code; the effects described in group A are
read from the scripts, not seen in the game. (B) after a room means Leon's B scenario. Items that
the other docs call open but that the code already has are not listed; see D for those docs.

## A. Missing or wrong, noticeable in play

Stairs (found 30 December 2026 by walking the room boxes with the engine's own collision code):

- [x] Stairs that begin above floor 0 rose one floor too many: in 116, 304 and 701 Leon came out on floor 5 instead of 4, where the doors and the scene of 304 want floor 4. **Done**, walked in melonDS (`slope_rise`, main.c; engine-notes.md 10).
- [x] 111: from floor 0 he could not step onto the stairs, and they counted while folded up. **Done**; up and down walked in melonDS, the folded stairs not seen in the game yet.
- [x] Stairs could be entered from the side, from under them and left between two floors. **Done** (`stairs_stop`).

Affecting many rooms (do these first):

- [x] **Previous room is never set.** Script variable `0x1B` (`0x800cc41e`; stage << 8 | room, written by the PS1's door code at `0x800261c8`) is compared in 32 rooms and always 0 here. Among others the partner's place or presence depends on it (402, 405, 407, 408, 40A, 40B, 40D, 40E, 410, 501, 502, 503, 508), and arrival scenes (108, 109, 205, 219, 307, 404, 501, 505, 609). In 405 she is not spawned at all. — `use_door` / `enter_room` (main.c), a `VAR_` in script.h; must be set before `script_room_enter`. Fix together with the next item, or 405 may start a scene that is not Leon's. Whether a save has to keep it: (unverified). Source: scan, PS1 code. **S** **Done** (engine-notes.md 2, "Who, where from"; not yet seen in the game).
- [x] **Leon's floor, type and state read as "true".** `game_player_member` (main.c) knows only members `0x09`, `0x0B`–`0x0D`, `0x0F`; `OP_MEMBER_CMP` (script.c) takes every other one as a match. Floor `0x11`: 400, 401, 403; type `0x06`: 400, 405, 509; `0x02` / `0x03` / `0x04`: 205, 60A; `0x07`: 409; `0x1a`: 202. The rooms are listed below. Source: scan. **M** **Done** (members `0x02`–`0x04`, `0x06`, `0x07`, `0x11`, `0x17`–`0x1a`; not yet seen in the game).
- [x] **Effects tied to a character or object appear at the wrong place.** `sce_espr_on` with an owner (byte 4: 1 Leon, 2 partner, 3 enemy, 4 object; bit `0x80`: one of their parts, PS1 `0x80052db4`) gives offsets from the owner; `roomfx_on` / `roomfx_spawn` (roomfx.c) use them as room coordinates and keep the owner only for the kill. 156 calls: 101, 206, 216, 219, 304, 404, 40A, 500, 501, 505, 604, 611. Source: scan, PS1 code. **M** **Done, not seen in the game yet:** `game_effect_place` (main.c), `scripted_on` (roomfx.c); also `sce_espr_kill` per owner and the wrong mirroring.
- [x] **Scripted sounds of three banks are silent.** `game_play_sound` (main.c) plays bank 2 only. Bank 4: 52 calls in 16 rooms (112, 208, 20B, 212, 214, 401, 408–40B, 410, 605, 60A–60C, 610); bank 3: 16 calls (10B, 114, 210, 215, 21A, 303, 500); bank 0: 8 calls (305, 307, 401, 403, 404, 501, 603, 605). Which PS1 bank each number is: (unverified). Source: scan. **M** **Done, not seen in the game yet:** `game_se_on`; bank 0 = the last door, 4 = CORE00.
- [x] **No sound comes from a side.** Scripts, enemies, doors of the room and the partner play at pan 64; `se_on`'s position is dropped by the interpreter. — `game_play_sound`, `game_enemy_sound` (main.c). Source: code. **M** **Done, not seen in the game yet:** `sound_at`, by the shown camera.

In the order of the game:

- [x] 101: the effects of the shop scene that hang on an enemy's parts (13 calls) are misplaced, see the owner item above. — roomfx.c. Source: scan. **S** after that item **Done, not seen in the game yet:** with the owner item.
- [x] 202, 21B, 410, 504, 505, 607: a door opened by a script (`aot_on`) changed the room in the middle of the script: 21B's and 308's main script then started at a wrong place, flags set behind it were lost (505: the rookie file page, 208), Leon could stay without control. — `game_aot_on`, `script_door_open`, `place_player` (main.c), `OP_AOT_ON` (script.c). **Done, not seen in the game yet.** See: 21B's lift to 308 and back.
- [x] 110, 205, 207, 60A, 60B, 60E, 610: Ivy's own vines. — `ivy_vines_*` in enemies/ivy_vines.c. **Done, not seen in the game yet:** the vines, and Ivy herself redone from her code (enemy-others.md 11).
- [x] 112: six `sce_espr3d_on` effects that follow a character or object are skipped. — `OP_SCE_ESPR3D_ON` in script.c (`if (!ins[4])`). Source: scan. **S** with the owner item **Done, not seen in the game yet:** with the owner item.
- [x] 200, 216: **the vertical pan of the background** (`sce_scr_move`, `0x6d`): the hall's first view tilts up to the ceiling, 216's from the door up to the sign. The upper picture lies in the room's RDT. — `pan` (main.c), `tools/bg2ds.py`. **Done** (engine-notes.md 1; not yet seen in the game).
- [x] 205: the events of the arms at two cameras start even when no arm holds Leon (member `0x02` == 5). — `game_player_member`. Source: scan. **S** with the member item **Done** (with the member and room variables).
- [x] 206: twelve effects on a room object are misplaced. — roomfx.c. Source: scan. **S** with the owner item **Done, not seen in the game yet:** with the owner item.
- [x] 301, 303: the embryo's scene variants 0 / 1 were stand-ins; 301 and 300: Ben's chest never burst, he and Irons lay there unhurt. — `embryo_scene`, `chest_tick`, enemies/embryo.c and person.c. **Done, not seen in the game yet** (enemy-others.md 16).
- [x] Enemies' textures: texels of the colour 0x0000 were black instead of left out (the embryo's legs, wings, ...). — `clear_first` in `tools/model2ds.py`. **Done, not seen in the game yet.**
- [x] 303 → 305, 306, 307, and 403 → 404, 405, 409, 410: **the parts played as Ada**: her model, moves, voice, portrait, things and health, the enemies' own moves to hold her; Leon gets his back. — `script_player_change`, `player_files`. **Done** (engine-notes.md 2, "Another player"; not yet seen in the game).
- [x] 208, 214, 410: the same variable asks for other clothes of Leon (2 the side pack, 4 / 6 with the bandage, 8 / 10 chosen in 208). **Done** (as above; not yet seen in the game).
- [x] 214: **the side pack gives ten slots** instead of 8 once flag 8:`0x3f` is set (`0x80063fc4` → `0x800cc2a8`): menu, item box, save game. — `inventory_slots`. **Done** (engine-notes.md 2, "Slots"; not yet seen in the game).
- [x] Everywhere: **large weapons take two slots**: Spark Shot, sub machine gun, flamethrower, rocket launcher, gatling and machine gun (`0x0e`–`0x13`), always the first ones; they need two free ones ("You need two item spaces to obtain this item."). — `inventory_add`, `inventory_half`, `inventory_exchange`, menu.c. **Done** (engine-notes.md 2, "Slots"; not yet seen in the game).
- [x] Everywhere: a stack has a most (`0x800a1dec`), what does not fit takes another slot; small keys stack too; weapon parts give a full magazine. — `item_max`, `stack_for`, `combine`. **Done** (as above).
- [x] Grenade launcher: exchanging the kind of round loaded (combine operations 7 / 8) and the chemicals (9 / 10, `0x80066824`). Only Claire's. — `combine`. **Done** (host test `combine_host.c`).
- [x] Everywhere: the slots close up after an item is gone (`0x80064bf0`). — `inventory_close_gaps`. **Done** (as above).
- [x] 304, 306, 30A, 400, 402, 405, 407–40A, 410: **the moving water surface**. It was there, but as a solid grey plate that stood still and hid the painted floor; now it darkens what is under it and its waves move. With it every other see-through or animated room object: the glass of 10B, 10C and 206, 11C, 20E, the puddles of 302, 40B, 507, 60A, 60D, 612, 703. — `upload_object_texture`, `draw_water` (main.c). **Done** (engine-notes.md 4, "See-through and animated objects"; not yet seen in the game).
- [x] 304: sixteen effects on Leon's body parts are misplaced. — roomfx.c. Source: scan. **S** with the owner item **Done, not seen in the game yet:** with the owner item.
- [x] 400, 401, 403: the setup for the wrong floor runs: 403 entered below always gets the upper floor's branch (its lower AOTs, collision, map and music never), 401 picks its zombie and the partner by the floor. — `game_player_member` `0x11`. Source: scan. **S** with the member item **Done** (with the member and room variables).
- [x] 405, 509: both branches of "is the player of this type" run (member `0x06`). — `game_player_member`. Source: scan. **S** with the member item **Done** (with the member and room variables).
- [x] 40A: the alligator's death and escape. **No free camera after all:** what was read as one is the gas cylinder's object; the PS1 cuts to cameras 5 and 9 / 8 (0 and 1 as it surfaces). With them came the bite on the cylinder, the bursting jaw, slow motion, the escape down the side channel. — `alligator_*`, enemies/alligator.c, enemy-others.md 12. **Done, not seen in the game yet.**
- [x] 40A, 500, 501, 505: effects on the partner, enemies and objects (37 calls) are misplaced. — roomfx.c. Source: scan. **S** with the owner item **Done, not seen in the game yet:** with the owner item.
- [x] 507, 601: rows of the picture shifted sideways (opcodes `0x77`–`0x79`), the band in the monitor pictures. — `game_line`, main.c. **Done, not seen in the game yet.**
- [x] Script loops (`while`, `do`) ran at half speed, every `sleep` one frame too long. — `run_thread`, script.c. **Done** (engine-notes.md 1); scenes are to be watched once for their timing.
- [x] 603 (B): the burning arm (type `0x2c`) never acted. — `TYPE_CLAW_ARM`, enemies/actor.c. **Done, not seen in the game yet** (enemy-others.md 16).
- [x] 604: 66 effects on the parts of the characters spawned there (Mr X, type `0x43`) are misplaced. — roomfx.c. Source: scan. **S** with the owner item **Done, not seen in the game yet:** with the owner item.
- [x] 608, 611: the camera swap for room 608 never happens, since variable `0x19` (current room) is not set; `0x18` (stage) is not either. — `enter_room`, main.c. Source: scan, PS1 code. **S** **Done** (with the member and room variables).
- [x] 60A: the check "aiming and firing at the vines" is always true, so the script's burning step needs only the item and the key. — `game_player_member` `0x03` / `0x04`. Source: scan. **S** with the member item **Done** (with the member and room variables).
- [x] After the ending: the special weapons (rocket launcher, SMG, gatling gun, endless) with the reward screen, and the clear data for Leon's other scenario (the PS1's is Claire's, disc 2); LEON B stays a choice at NEW GAME. — ending.c, `clear_data`, `gatling_tick` (main.c). **Done, not seen in the game yet** (engine-notes.md 8, "The ending").
- [x] The extra modes after the ending: The 4th Survivor and The To-fu Survivor, earned as on the PS1 and loaded as clear data; the count of rounds (save version 10). — `run_ending`, `clear_data`, `new_game_state` (main.c), ending.c. **Done, not seen in the game yet** (engine-notes.md 8, "The extra modes"). For tests `make DEBUG_HEAP=1` offers both at NEW GAME.
- [x] The options menu (control type, stereo / mono, volumes, monitor picture, reset): SELECT in play, OPTION on the title. — options.c, `settings_*` (save.c). **Done, not seen in the game yet** (engine-notes.md 8, "The title's menu and the options"). The PS1 has no screen position.

Asked for on 31 December 2026:

- [x] Things lying around are hard to see: brighter, and a star every three seconds. **Done,** seen in melonDS (engine-notes.md 4).
- [x] The documents had no visible way in: "Files (L)" in the head of the status screen, for the pen too; B goes back to the list. **Done,** seen in melonDS.
- [x] YES / NO made no sound when pressed. **Done,** not heard yet.

Claire (disc 2; engine-notes.md 13):

- [x] Her disc converted, chosen at NEW GAME, own model, things, voices, portraits, saves. **Done;** 100-105 seen in melonDS (a ROM that plays itself).
- [x] Her weapons: bow gun (lies in 101), grenade launcher with its three rounds, Colt S.A.A., Spark Shot. — `weapons[]`, `launcher_tick`, `bolts_*`, `spark_*` (main.c), `fx_burst` (roomfx.c). **Done;** each fired and reloaded in melonDS (a ROM that plays itself); sounds not heard yet.
- [x] Acid rounds: a zombie that survives them sways, loses health slowly and an arm; one they kill may lose its head (damage.md 3, "Acid"). — `zombie_acid`, `zombie_melts`, `melt_list`. **Done;** arm, head and fumes seen in melonDS (a ROM that plays itself).
- [x] The grenade's and the rocket's own effects on zombies: burning bodies, legs, head and arms off. — `weapon_burns`, `grenade_burns`. **Done;** burning and the legs seen in melonDS, head and arms only in the host test.
- [x] Sherry: type `0x45` / `0x4f` as the partner, types `0x42` and `0x4b`, the part played as her, door message 8 (enemy-others.md 17b, engine-notes.md 13). **Done;** followed, left behind, climbed and jumped down in melonDS (a ROM that plays itself), her scenes not played through.
- [x] Marvin (`0x4a`, 202): the hand with the gun, and his skin fades into a zombie's while the scene waits for it (enemy-others.md 17b). — `marvin_turns`, `turn_over`. **Done;** the change seen in melonDS (a ROM that plays itself), the scene only in the host test.
- [x] Her movies: all nine, with her own voices; pictures that one of Leon's has too are taken from his file (engine-notes.md 7, "RMV4"). — `str2ds.py --base`, `movie.c`. **Done;** each compared with the disc picture by picture (`movie_host.c`), R108 and R703 played in melonDS (a ROM that plays itself).
- [x] What A hands to the other's B: both discs set and check the same flags `0x1d` (engine-notes.md 8), which the clear data keeps. **Done:** every room of both in A and B with none, all and two mixes of them (`KEPT=` in `script_host.c`), no problem; not played from an ending on.

## B. Smaller deviations from the PS1

Scripts, room and sound:

- [x] `parts_set` (`0x6e`): colour and on / off of single parts (106 and 112: zombies come out of the dark, 201 the licker at the window, 702 Ada as a shadow). — `enemy_part_set`, enemies/pieces.c. **Done, not seen in the game yet** (engine-notes.md 1).
- [x] `sce_parts_bomb` / `sce_parts_down` (101, 500): the part flies apart / drops off, turns, bounces and is gone. — `enemy_part_bomb` / `_down`. **Done, not seen in the game yet** (engine-notes.md 1).
- [x] Members the scripts wrote but nobody kept: flags `0` / `1` (**not drawn**, no shadow, no walls, no bodies), Marvin's change into a zombie in 202 (`6`, `2`), the crows of 109 (`5`), 10B's licker (`0x1d`), a zombie's arms (`0x2a`), Leon's hit lock (`0x2b`). — `game_player_member_set`, `game_object_member_set` (main.c), `enemy_member_set` (enemy.c). **Done, not seen in the game yet** (engine-notes.md 1). The others have no effect here.
- [x] Only the first part of each sub effect of a room effect is played. — `roomfx_spawn`. Source: engine-notes.md. **M** **Done, not seen in the game yet:** the parts' programs run as on the PS1, scripted effects have the original's size (they were about three times too small); engine-notes.md section 5.
- [x] Room lights compared with the original: characters are lit from the hip (before: from the feet, up to 43 % off), room objects are lit too (before: always at full brightness), a shot, an explosion and the flamethrower light up everybody near for two ticks. **Done**, calculated for all 266 door arrivals (at most 6 % apart) and seen in melonDS. Left: models cannot get brighter than their texture (over 5 % of the light lost only at 11C camera 11, 206 camera 11, 213 camera 8), the alligator's and the G forms' long parts are not lit one by one. — `game_light_character`, `object_light`, `game_flash_light`, main.c. Source: engine-notes.md, Room lights.
- [x] The first licker (204) and 10B's went hunting as soon as they had landed: on the PS1 they lie low until the scene's second signal, then raise the head and listen. **Done**, seen in melonDS for 204 (`licker_hang`, enemies/licker.c; enemy-others.md 4).
- [x] At a camera cut Leon could be missing for one picture while the masks were written into the texture memory: now by DMA in the vblank. **Done** (`show_camera_view`, main.c).
- [x] At a cut to one of 210 cameras (masks of more than 128 rows) everybody was still grey or invisible for one picture, and the old view's masks showed scraps of the new ones: the masks load in pieces that fit into the vblank, beside those still shown (`mask_write`); enemies, effects and objects that load during play wait for the vblank too (`game_texture_wait`). **Done**, seen and measured in melonDS (all loads end by line 215; drawing starts at 214).
- [x] Member `0x11` (the floor) of enemies was unknown to the scripts (617, 601: positions kept over a scene). — `enemy_member_get`.
- [x] No reverb: on the PS1 nearly all music has it, in every room, only 5 dB below the dry sound; the effects have it in 17 rooms (200, 117, 302, 304, most of stage 4, 60D ...). **Done** (`reverb.c`, engine-notes.md "Reverb"): 98 % the same as the SPU's calculation (`tests/reverb_host.c`), the DS's mixer output recorded in melonDS and right; not heard on a real DS yet, nor its CPU time measured there (0.65-0.8 ms of a 60 Hz frame in melonDS).
- [x] Every sound played at full volume: the PS1's tones have their own (30 to 127, 125 are silent), weapons get 10 more, a step is by chance a semitone higher, casings sound from where they fall. **Done, not heard in the game yet** (`SoundEntry.volume`, `sound_at`, `leon_step`). See: menu clicks and voices are softer than before, the shots stand out, nothing important is too quiet beside the music.
- [x] The map's hints where to go next (`st_map_hint`; 301, 304, 30B, 603). **Done** (`game_map_hint`): the upper screen turns to that floor for 12 seconds, the room blinks; Y goes back. See: at the end of these scenes.
- [x] A part dropped by a script did not turn back at walls (101, 500: `piece_at_wall`); the moth walks at half speed on half of its steps (613). **Done, not seen in the game yet.**
- [x] YOU DIED was a picture that faded in: now the blood splashes and runs down with its sound, the writing rises, drips and waves (died.c). **Done, seen in melonDS**, with and without a named killer; the sound's volume not checked.
- [x] 40A: the picture trembles at the alligator's steps, its moves' keys have their sounds, the cylinder's polygons fly apart. — `alligator_keys`, `game_object_burst`. **Done**; the cylinder seen in melonDS, the rest not yet.
- [x] G1's face as he screams (303, 219), G2's darker parts (500, 505). — `g1_face_tick`, `g2_spawn`. **Done, seen in melonDS** in a staged scene, not in play.
- [x] Cockroaches: the splash by weapon (`roach_hit_fx`). Small spiders fall over an edge and sink in water (`spiderling_floor`, `SPL_SINK`). **Done, not seen in the game yet**; the spiders run in the host test.
- [x] 204's animated object: **nothing to do**, no script on the disc ever starts it.
- [x] 20E: only Leon was reflected, no enemies. — `draw_mirrored`, enemies/draw.c, `game_mirror_begin`, main.c. **Done, not seen in the game yet.**
- [x] The splash of a crate and water that carries crates: **nothing to do** - the PS1 only computes the places and shows no splash (`0x80034530`), and no room of disc 1 has the carrying AOT (engine-notes.md 4).
- [x] Which side of a one-sided door is which: `0xFE` unlocks it, `0xFF` is the side it stays locked on, as it was (`0x8004dcbc`). New with it: the PS1's texts per key, the three lock sounds, keys that are counted down and may be discarded. — `use_door`, `key_step`, main.c. **Done, not seen in the game yet.**
- [x] The background pan of 216 and the second picture behind it: identified and ported with 200's (`sce_scr_move`, engine-notes.md 1; 216's runs from the door up to the ENTRANCE sign).

Leon and weapons:

- [x] Leon's things at the start: 18 rounds, the handgun first and in hand; the lighter is his from the start; EASY's bullets, sprays and rookie file. — `new_game_state`, `rookie_pages`, main.c. **Done, not seen in the game yet** (engine-notes.md 1).
- [x] The Browning's and the custom handgun's own shot effects, and the latter's burst of three. — `shot_fx`, `burst_tick`, main.c. **Done, not seen in the game yet** (engine-notes.md 9).
- [x] The poison tint: Leon has none on the PS1 either, only Tofu (engine-notes.md 9). **Done** (nothing to do).
- [x] The "item taken" flags of stages 5-7 are in array 34 (`0x800cc4d8`) on the PS1 (`0x8005126c`, `0x80051398`: stage >= 5); here all were in array 8, 33 numbers were used twice, so an item taken in stages 1-4 was missing later (501, 502, 60F, 607, 60A, 704, ...). — `flags_item_picked`, script.h. **Done, not seen in the game yet.** Saves of older builds made in stages 5-7 show the items taken there again.
- [x] The boxes of the hit test, the heights by aim and the zones are the PS1's (a cone and two guessed distances before); knife, flames and rocket hit by their own boxes, the sub machine gun every third frame. — `enemy_hit`, `enemy_hit_box`, enemies/hit.c, `knife_tick`, main.c. Source: damage.md 1. **M** **Done, not seen in the game yet.**

Enemies:

- [x] All: distance between enemies per type, pushed out of each other and out of boxes. **Done, not seen in the game yet** (section 19 of enemy-others.md; left: the lickers' radius for walls).
- [x] Zombies: water puts out the flames under its surface (`burn_flames`). **Done, not seen in the game yet**.
- [x] Spiders: states, hits by weapon, legs, death, small ones from the PS1 code. **Done, not seen in the game yet** (section 5 of enemy-others.md lists what is left out).
- [x] Crow: the speed of a bolt that nails it is a guess. Left so: only the bowgun does it, and Leon never has one. The foot that slid in the hop is done, not seen in the game yet.
- [x] The alligator's 22 parts and a zombie's legs left standing are lit each where it is (`lit_apart`); the light is worked out in whole numbers. Alligator compared in melonDS, legs and the moth's burning wings (lamps no longer turned) not seen in the game yet.
- [x] Licker: shot off a wall it flies out from it, with the PS1's animations; its three body cylinders on a wall. **Done, not seen in the game yet**.
- [x] Mr X (B) walks round a wall he is stuck at (`FUN_8010110c`). **Done, not seen in the game yet**.
- [x] Cockroaches (40B): damage and the place on Leon's body as on the PS1; they also crawled the wrong way round the pipe. — `roach_*`, `enemy_draw_clinging`. Source: enemy-others.md 15. **S** **Done, not seen in the game yet**
- [x] Ivy: the limbs torn off it at its death (`0x80103ae0`): they burst into their triangles. — `ivy_torn`, `burst_part`, enemies/ivy.c and bursts.c. **Done, not seen in the game yet** (enemy-others.md 11).
- [x] Moth, larvae: hit and death effects, dust, burning and beating wings, blood pools, the spit. — `moth_*`, `larva_*`. **Done, not seen in the game yet** (enemy-others.md 8).
- [x] G adult: smoke, reactions by weapon, the arm that comes off, melting with the sac and embryos; G embryo: laying, on Leon with his own moves, melting. — `ga_*`, `embryo_*`. **Done, not seen in the game yet** (enemy-others.md 16).
- [x] G adult, embryo: tints of single parts (they turn green as they melt; Leon's trunk and head go dark when the embryo goes down his throat). — `melt_colour`, `leon_blood`. **S** **Done, not seen in the game yet.**
- [x] 303 (scenario A): the G adult lies as a sac and grows into itself (`0x80101c10`). — `ga_spawn`, `ga_grow_tick`, `ga_shape`, `em28_shapes.bin`. **Done, not seen in the game yet** (enemy-others.md 16). Its eye moves now, seen in melonDS (`ga_eye`).
- [x] Spider: legs and abdomen burst, the acid makes half a leg drop (`0x80110930`, `0x80112b48`); a trodden small one leaves a green stain. — `spider_burst_part`, `spider_drop_part`, `spiderling_stain`. **Done, not seen in the game yet** (enemy-others.md 5).
- [x] A zombie torn in two: its legs walk on, fall and lie, with their own shadow (`0x8010b668`). — `legs_tick`. **Done, not seen in the game yet** (damage.md).
- [x] What a script set before it restarts a zombie stays or goes as on the PS1 (routine 0 in 202, state 13 in 100, 102, 104, 105, 114, 11D: shadow, clothes, parts). — `zombie_start`, `zombie_renew`. **Done, not seen in the game yet** (enemy-zombie.md, state 13).
- [x] Leon held by an enemy with fewer parts than he has was bent at random: the converter cut his moves to its count and `update_pose` (main.c) read the missing turns out of the next keyframe. Crow `0x21`, spiderling `0x26`, embryo `0x27`, cockroach `0x29`, clawed arm `0x2c` (`PLAYER_PARTS`), the last Birkin and his tentacles `0x36` / `0x37` (`emXX_leon.bin`) in `tools/em2ds.py`. **Done, not seen in the game yet.**
- [x] G1, `0x33`: arm / body change of shape, moving eye, what the weapons leave on them, Birkin's scenes in 219. — `g1_*`, `gb_*`, `bk_*`. Source: enemy-others.md 18, 19. **M** **Done, not seen in the game yet.**
- [x] G1, `0x33`, G2, zombies: blood at Leon's single parts, his head off when `0x33` kills him (`0x80106630`, `0x80105208`, `0x80106f04`, `0x8010b574`; nothing flies on the PS1 either). — `leon_blood`, `game_player_part_tint`. Source: enemy-others.md 18, 19. **S** **Done, not seen in the game yet.**
- [x] G2: growing parts and box, effects of the change, weapon marks; his leap down in 509 (he fought at y -5796), the claw through the roof of the cable car (500) and the arm in the lift (505). — `g2_*`. Source: enemy-others.md 13. **M** **Done, not seen in the game yet.**
- [x] G2: the camera stays where it is while he runs Leon through (the death sequence holds it, `0x80190240`: so with every killer). — `check_camera_switch`. Source: enemy-others.md 13. **S** **Done, not seen in the game yet.**
- [x] Last form (617): Leon's own parts tinted with blood when he is killed (`0x80108650`, `0x80108a30`). — `leon_blood`. Source: enemy-others.md 14. **S** **Done, not seen in the game yet.**
- [x] Last form (617): first form's body, the change, the jaws, eyes, shadow, what the weapons leave, the bloody claw, melting at the end. — `gl_*`, `bk_*`. Source: enemy-others.md 14. **S** **Done, not seen in the game yet.**
- [x] `0x2b` (702): red claw while he holds the dead Leon, bursting polygons, shadow. — `sut_*`. Source: enemy-others.md 16. **S** **Done, not seen in the game yet.**
- [x] 702: the dust under a thrown Leon in its greenish brown (palette row 10); 503: effect `0x15` with row 5 in green. — `palette_row` (roomfx.c), main.c `DOWN_TOSS_LAND`. Source: engine-notes.md 5. **S** **Done, not seen in the game yet.**
- [x] Last Birkin (704, B): roving eyes, the colour as it dies, shadow (the "flag switch" and "wobble" were the shaking picture and blood, both in already). — `gm_*`. Source: enemy-others.md 21. **S** **Done, not seen in the game yet.**
- [x] Shadows as each type's init sets them (size, part, offset), Leon's by who is played, pools of dog, licker and Ivy. — `init_shadow`, `shadow_dies`, `draw_shadow`. Source: engine-notes.md, Shadows. **S** **Done, not seen in the game yet** (they are twice as wide as before: the PS1's sizes are half sizes).
- [x] Partner: the damage of her shot is read from the PS1 (the handgun's); Ivy, vines and moths hit her, dogs bite Leon first and then her; the PS1 has no scene of a dog eating her. — `partner_hit`, `vine_hit`, `dog_bites`. Source: enemy-others.md 17, code. **M** **Done, not seen in the game yet**
- [x] Other people only stand when a script gives them their own routine 1. — `person_tick`, enemies/person.c. Nothing to port: in the scripts of Leon A and B only Ada gets it (enemy-others.md 17).

## C. Implemented, not checked in the game

Host-tested at best.

The two screens (30 December 2026), anywhere:

- [ ] The game below, the map above. START: the item window in place of the game, the map stays; START / B: the room comes back whole, also while the picture shakes (train, lift) and in rooms with a tall picture (200, 303).
- [ ] The item window in the look of the upper screen: every condition's colour, side pack, large weapons, E on the weapon in hand, commands that do nothing are dark, "Back" by touch; item box; files and saves (the list scrolls). Opening, tapping, CHECK and Back were run in melonDS.
- [ ] An item found: its picture with the question; a message; CHECK; the files (L) and back; SELECT; the item box; the typewriter; LOAD at the title.
- [ ] Subtitles over the map, the map whole again after them. Y: the next floor.
- [ ] The upper screen (`menu_hud`): the ground in the colour of the condition, its beat, the flash with a hit; portrait, ECG, weapon and rounds; it follows poison, healing, firing, another weapon, Ada. FINE with the handgun was seen in melonDS, the others on the PC only.

Things on bodies and objects (30 December 2026; until then their areas were looked for at the room's origin):

- [ ] 103: Brad's Special Key; 109, 20C, 507, 602: what lies on the dead can be taken.
- [ ] 20D, 40A: the shelves with a switch.

Lockers and desks (30 December 2026; until then none could be opened, and what lies in them was seen through the door):

- [x] 115 (the weapon locker, open) and 201 (Small Key): closed, open with the item, the question, closed again. Seen in melonDS with test builds.
- [x] 113 (Small Key) and 10E (its script opens the drawer: no key asked) the same way: seen in the log of a self-playing build.
- [ ] 502 and 505: the item in the box is found but not seen, as on the PS1.

Questions with other answers than yes / no (30 December 2026; until then the safe could not be opened and the shelf of 112, the clothes of 208 and the locker of 214 lacked answers). `tests/puzzle_host.c` plays the first two on the PC with pen and pad. `make ROOMTEST=1` starts in front of each of them. Not seen on a DS yet:

- [ ] 20B: the safe, 2-2-3-6 with the pad; a wrong number. (Tapped in melonDS: it opens.)
- [ ] 213: the power panel. The frame lies on the switch asked about; push, tap, buttons, pad; the needle on 80.
- [ ] (Each worked once in a self-playing build: the shelf moves, the guns are taken.) 112 (Left / Right / No), 208 (Left / Right / Cancel; Yes / No / Original), 214 (Machine Gun / Side Pack).

Leon A, in the order of the game:

- [ ] 100–103: shoot zombies with each weapon you have, let one bite, let one crawl. See: recoil by distance, crawling, struggle, the knock-down, Leon's shadow under him.
- [ ] 101: Kendo's last shots. See: flash and smoke at his gun, blood at the zombies, not elsewhere in the shop.
- [ ] Everywhere: sounds. Hear: things left and right of the picture from that side; far or behind a wall they are quieter; Leon's steps and shots change with the camera.
- [ ] 112, 206, 304, 603, 604: effects on objects and figures. See: they sit on them and move along.
- [ ] 100: the wreck's fires. See: big, moving flames with a little smoke, no dark boxes; the frame rate holds.
- [ ] 101, 20C, 20D, 603, 60A: blood, breaking walls, steam, fires. See: many pieces, each ends or goes on as it should.
- [ ] 108, 109, 601: an effect more has texture memory now. See: no enemy or object is missing or white.
- [ ] Shots, shotgun, flamethrower: the flash and flame stay at the hand and are no bigger than before.
- [ ] 305, 307, 401, 404, 501, 603, 605: scenes with a door. Hear: it falls shut. Terminals (401, 408–410, 60A–610): they click.
- [ ] NEW GAME on EASY and on NORMAL: compare items and how much zombies take. See: other item counts, enemies with less health on EASY.
- [ ] 102, 11D: zombies at the gate. See: they rattle, then come in when the script opens it.
- [ ] 109: walk under the crows, fire once, let them reach you. See: perched birds take off as a flock, circle, peck, one holds Leon and is shaken off; a strong weapon bursts them.
- [ ] 10A, 10B, 110: lickers. Stand still, walk, run, fire. See: they react to noise only, back off, claw, tongue, leap (80 / 100 damage). **1 January 2027, in melonDS, a ROM that plays itself:** 10A: on the ceiling, leaps, claws, holds, burns, dies. Left: 10B, 110, noise alone.
- [ ] 201, 204, 20D, 20E, 211, 215: lickers again. See: the one outside the window in 201, the one on the ceiling in 204, climbing down, lying low after a hit. **1 January 2027, in melonDS, a ROM that plays itself:** 204.
- [ ] 113: licker `0x24`. See: the same behaviour as `0x22`, tougher.
- [ ] 20F, 211, 212, 216, 21A, 305: dogs; let one kill you once. See: run, leap, bite, being thrown, the death scene; in 21A they circle behind the fence, leap at it (it shakes) and break out. **1 January 2027, in melonDS, a ROM that plays itself:** 20F, 211, 21A, 305: run, leap, fall, lie. Left: the death scene, the fence of 21A.
- [ ] 205: pass the wall with the arms close by. See: they grab, Leon tears free, no event without a hold.
- [ ] 211: crows and dogs in one room. See: all of them visible, no missing model.
- [ ] 20E: walk past the mirror. See: Leon's reflection in the right place and size.
- [ ] 207: enter, leave, come back. See: four zombies each time, with sound (memory is tight here).
- [ ] 301: the scene in the cell, then the creature. See: Ben's chest bulges and bursts, the embryo comes out and crawls off, the scene runs to its end; on coming back Ben lies there torn open. 300: so does Irons.
- [x] 303: the G adult. See: it lays embryos, swings, dies; nothing unseen bites Leon (the unseen embryo that brings the model walked and bit for 15 each time, fixed). **31 December 2026, in melonDS, a ROM that plays itself, magnum:** intro, embryos, blows, death with melting.
- [ ] 302, 405, 407: spiders on floor, walls, ceiling; get hit by the poison. See: the spit flies, Leon is poisoned, a herb cures it, dead ones fall. **1 January 2027, in melonDS, a ROM that plays itself:** 407 on the wall, 405, 302.
- [ ] 304 to 508: let the partner be bitten, and let her die once. See: she follows, aims, limps, is thrown, and her death ends the game.
- [x] 40A: the alligator, once with the gas cylinder and once by running. See: it surfaces in cameras 0 and 1, chases, Leon is thrown at a touch, it takes the cylinder in its jaws and crawls on, a shot blows it up (camera 5, slow motion, the upper jaw flies off, it stays lying); without the cylinder, shot in camera 8, it backs away in camera 9 and the way is free. **31 December 2026, in melonDS, a ROM that plays itself, magnum:** surfacing, chase, the cylinder in its jaws, the shot at it that kills it. Not caught in a picture: the explosion itself, the jaw flying off. **1 January 2027:** shot down without the cylinder in A (camera 9, rears up, turns, lunges down the side channel, controls free in camera 8) and B (camera 7, it stays lying in the channel); Leon thrown at a touch. Put right on the way: it stood across the channel in the first pictures of the escape (moves are eased in as the PS1 does, `blend_ticks`). In B Leon is pushed aside by it as it lies there and gets past along the free wall (`bodies`, seen).
- [ ] 40B: cockroaches. See: they crawl on the pipe's wall with their legs to it, fly at Leon, hang on his parts and move with them; they cost no health, but many of them for long kill him; keys shake them off; a shot or a step kills one. **1 January 2027, in melonDS, a ROM that plays itself:** on the pipe's wall and at Leon; 8 to 14 ms a frame.
- [x] 500, 505, 509: G2. See: he walks, strikes, seizes Leon, changes, dies; the room's script goes on. **31 December 2026, in melonDS, a ROM that plays itself, magnum:** 500's scene and claws, 509 from the intro over the change to his death. 505 is on the way (its G2 stands outside the car).
- [ ] 603, 605, 609, 60F, 616: lickers `0x24` and zombies in the laboratory. See: as above. **1 January 2027, in melonDS, a ROM that plays itself:** 616.
- [ ] 60A, 60B, 60E, 610: Ivy and the vines; use the flamethrower. See: the vines on her sway, lash and hold Leon; swipe, spit (petals open), hold with acid, free by mashing; she leans over to a Leon behind her; petals stay open from half her health; at his last health she bites his head off; the vines fall with her, burn (flame round) or are torn off (rocket); burning room vines free the way. **31 December 2026, in melonDS, a ROM that plays itself, magnum:** 60B: she stands, strikes, dies by magnum. Left: vines, flamethrower, seizing.
- [ ] 613, 614: moth and larvae. See: it flies and poisons, larvae crawl and spit, the room is usable afterwards. **31 December 2026, in melonDS, a ROM that plays itself, magnum:** 613: she wakes, flies, sprays, lands, dies. Left: the larvae, 614.
- [x] 702: the tyrant's second form with the partner's rocket scene. See: he enters, charges, stabs; the rocket scene ends him. **31 December 2026, in melonDS, a ROM that plays itself, magnum:** entry, charge, stab, the rocket launcher, the shot with its cameras, the explosion.
- [x] 617: the last form. See: both phases and the change between them. **31 December 2026, in melonDS, a ROM that plays itself, magnum:** entry through the ceiling, both forms, the change between them. His end not yet.
- [ ] Ending: movie, picture, results, reward, clear data. See: time, saves, rank, the weapons earned, then the slot for the clear data and the title; load it: the opening, the other scenario's start, the weapons in the item box. **1 January 2027, in melonDS, a ROM that plays itself:** after each of the four scenarios: results, the slot, the title, LOAD: the other one's B starts in 104 with the reward in the item box; after a B the next first scenario and The 4th Survivor.
- [ ] Options: every page with buttons and touch. See: volumes and mono at once, TYPE A does not turn Leon to an enemy, TYPE C does and L goes to the next one; kept after switching off; RESET goes to the title.
- [ ] EASY: bullets ×120 at the start, three sprays in the box, the rookie file under L. The Browning, the custom handgun (hold A: three rounds) and the gatling gun: flash, casings, sound.
- [ ] 303 → 305, 306, 307 and 403 → 404, 405, 409, 410: Ada. See: she is drawn whole (hips, shoulders), aims and reloads her pistol, pistol / 45 rounds / spray / film and her portrait on the lower screen, a zombie and the dog of 305 seize her; afterwards Leon has all his things, his weapon in hand and his health again. **1 January 2027, in melonDS, a ROM that plays itself:** she is drawn whole in every room, the scenes of 404 and 410 run, Leon is back after 410.
- [ ] After 410: Leon with the bandage, with every weapon. 208: the other clothes, if the locker is open.
- [ ] Through a door with a weapon in hand. See: the weapon keeps its own picture (it fell back to grey before).
- [ ] Save and load in each stage, including a save made before version 9. See: same room, partner health, items, map.
- [ ] 214, the side pack: afterwards two rows of five slots in the menu, five of two in the item box; touch and cursor reach all ten; fill them, save and load; Ada's part and back.
- [ ] Take the sub machine gun or the flamethrower: with one slot free (refused), with two. See: one wide box in front, the cursor passes it in one step, equip, shoot, reload, item box in and out, save and load. An older save with such a weapon: it takes two slots, or lies in the item box when there was no room.
- [ ] Water: 405 and 407 (sewer corridors), 400 / 402, 304 / 306, 40A and 410: dark, moving waves, the lights on the water stay visible, no edges between the tiles that disturb, the legs of who stands in it are darkened; frame rate with zombies in the water. Glass in 206 and 10B, the light in 11C, the puddles in 302, the clouds in 612.
- [ ] Pan: first entry of 200 from the front door: the view tilts up evenly, no wrong picture flashes at the cut, Leon's back sinks out below, then camera 0. 216, the scene of event 7: from the door up to the ENTRANCE sign.
- [ ] Combine two stacks of bullets, a weapon with its parts (full magazine), use up the last ribbon and a small key: no gaps stay.
- [ ] Sub machine gun, flamethrower, custom weapons, rocket launcher. See: continuous fire, flame, burning zombies, headless and split zombies. **1 January 2027, in melonDS, a ROM that plays itself:** every weapon of both fires, throws its casings and reloads, and each sound it asks for is in its bank.

Leon B:

- [ ] Start B at NEW GAME and play it through. See: its own opening and start in 104.
- [ ] 109, 10C, 10D, 20C, 20D, 507, 602, 604: Mr X. See: five blows, going down under fire, getting up, finishing a weak Leon. **1 January 2027, in melonDS, a ROM that plays itself:** 10C: walks up, blows, finishes a weak Leon and a Claire.
- [ ] 219, 303: G1. See: change, pipe swings, the railing at the end. **31 December 2026, in melonDS, a ROM that plays itself, magnum:** 303: intro, change, pipe blows. **1 January 2027:** his end in 303: gets up once more, drags himself to the railing, climbs over and is gone. Left: 219.
- [x] 509: type `0x33`. See: intro, leap, seizing Leon, end. **31 December 2026, in melonDS, a ROM that plays itself, magnum:** intro, blows, his fall and escape. Seizing Leon not seen.
- [x] 704: the train with the last Birkin and four tentacles. See: he advances, his tentacles strike, the end scene. **1 January 2027, in melonDS, a ROM that plays itself, magnum:** entrance, advance, death, the end scene to where the controls are free again.
- [x] Scenes: `plc_motion` modes 1 / `0x0b` gave the player the weapon set's moves instead of his own (`obj+0x108`, the PLD): in some 150 places of both discs he limped or ran on the spot where he kneels down and gets up (Marvin in 202, Ben in 301, ...), and in 704 he ran through Birkin instead of stepping back from him. **Done** (`player_body`, main.c; engine-notes.md 2), 202 and 704 seen in melonDS; the partner and the enemies had the right set.

## D. Technical

- [x] `save_write` (save.c) overwrites the only file with all 12 slots; power loss while saving loses every save. Write a second file first, then swap. Source: code. **S** **Done** (`re2ds.tmp` first, `tests/save_host.c`).
- [x] Frame time, counted in a simulated ARM9 (DS code, caches of 8 / 4 KB, 46 cycles a miss; the geometry engine's own time is not in it): on average 17.6 ms in 40B with 24 cockroaches in view (single frames 19.2) and 13.8 in 100 with six zombies (18.8), of the 16.7 a frame has. Now 10.4 (11.9) and 6.1 (9.5): a bone's three turns are one matrix (`model_turn`, turn.c, in the ITCM with the enemies' `draw_bone`), lines, round and slanted boxes, `camera_sees` and the effects' corners in whole numbers. **Done, not seen in the game yet.** See: nobody looks bent, walls of rooms 100, 103 (round and slanted boxes) as before, enemies do not vanish at the edge of the picture. Largest part left: `game_light_character`, 150000 cycles in 40B.
- [ ] Performance on a real DS is not measured with many enemies (40B, 207, 610, 704). Measure with `make clean && make DEBUG_HEAP=1`: milliseconds, vertices and polygons of the frame and the most of the room stand over the upper screen. **M**
- [x] Vertex and polygon budgets counted for every room (`tools/gx_budget.py`): 40B, 207, 211, 610 and 704 fit with everybody in one view. Only 700 (five `0x17` and Sherry), 205 (ten arms, type `0x2d`) and 30B go over the limit of `enemy_draw` when all of them meet in one view: the farthest one is missing then. **Done, by calculation, not seen in the game yet.**
- [x] Main memory (2942 KB of heap): `tools/heap_rooms.py` counts what every room needs; the fullest is 617 with 2546 KB. What failed was a heap in pieces: the old room goes before the new one loads, and libnds' small blocks per texture have a place of their own (`smallmem.c`) now, equal animation sets are loaded once, what stays is loaded first, 80 KB less of fixed buffers, and the map's buffers go when a file does not fit. **Done, not seen in the game yet.** See: many doors in a row, 603, 604 and 617 with all sounds; the map still comes up on the lower screen. A failed file is named by `make DEBUG_HEAP=1`. **1 January 2027:** a weapon changed in a room left its files between the next rooms': in a walk through half the rooms with a change in each, 204's enemies were mute and 103's zombies unseen. `held_in_place`, `malloc_trim` in `asset_alloc`, `calloc` in `smallmem.c`; then all 241 entries of both discs without a missing file.
- [x] `MAX_TYPES` is 4 models at once (enemies/load.c, `load_type`): enough. `tools/room_spawns.py` walks the scripts of every room: 110, 211, 303 and 610 name five types in branches that exclude each other; at most three meet in a visit, later events and what enemies spawn included. **Done.**
- [x] Flag 1:`0x1b`: the black bars over scenes, and no status screen while they are there or a script holds the controls (`bars_draw`, main.c; `menu_frame`, menu.c). A new room clears it as on the PS1 (`script_room_enter`). **Done, not seen in the game yet.** See: bars in 101, 301; START does nothing in a scene; no bars left after 601, 607.
- [x] 601: the lift's scene walks Leon into a door with the controls held; doors are looked at during scenes now (`check_aots`). **Done, not seen in the game yet.** See: the lift goes on to 602, 606 or 700.
- [x] An arm shot or torn off, and a crow's parts, are gone at the second touch of the floor; a dog's torn parts burst (`piece_lies`, `dog_torn`, enemies/pieces.c and dog.c). **Done, not seen in the game yet.**
- [x] `use_door` and `load_game` ran the room's init script before `place_player`, so scripts saw Leon's old position, and on loading camera -1. **Done, not seen in the game yet:** first the place, then the scripts, then the picture (`enter_room`, `first_camera`; PS1 `0x80046a80`–`0x80046adc`).
- [x] The first pass of a room's scripts ran after the door and the fade in, so enemies, objects and cameras popped in. **Done, not seen in the game yet:** all threads run once before the first picture, a door changes the room at the end of the tick, `cut_old` lets go of the camera (engine-notes.md, "Order of a frame and of a room change"). See: 101, 200, 204, 21B, 501, 703 show the right camera at once; nobody appears after the fade but in 103; the cameras change again after the scenes of 10C, 204, 300, 617; the doors into 405 and 30B have their picture.
- [x] What a game broken off left behind: a question about a key, an item half picked up or a door still open after RESET or his death (`play_reset`, main.c); a loaded game has 255 as the room before (`0x80194114`); the tall pictures' upper half (200) loads with the map's buffers gone too (`pan_load`). **Done, not seen in the game yet.**
- [x] The host tests knew no previous room and no player type. `script_host.c` takes `FROM=0x203`, `PLAYER=14`, `SCENARIO=1` like `cutscene_host.c`: every room from every door that leads there, Leon and Ada, both scenarios, 1068 entries without an unknown opcode or a hang. **Done.**
- [x] Every room with a way in loaded and run in melonDS by a ROM that goes through them alone (all but 11C, 11D, 40C, 509 and 600, 30 December 2026): no hang, no file that did not load, at least 552 KB of memory left; 500 takes 204 ms for its first pictures. **Done.**
- [x] Doors no walk reached (`tools/reachability.py` names 49 of 265): walked again with the engine's own collision code, with climbing, jumping down, ladders and lifts; what is left is meant to be shut or opened by a script. **Done, by calculation.**
- [x] Jumping down from a ledge: Leon came down 1000 too short, always one floor, and never onto an object. In 603 he could not get from the gangway to the ground, where the lift's scene waits for him. **Done** (`fall_tick`, `fall_ground`, main.c; engine-notes.md 10), walked in melonDS: gangway, two steps, crate, ground.
- [x] `sca_id_set` wiped the shape of a box (112's ledges became walls). **Done, by the PS1's code** (`game_set_box_flag`). See: 112, the shelves can be climbed and jumped down from on both sides.
- [x] The title and its menus were silent, select and back were swapped. **Done** (bank `CORE11`, announcer, flash and fade), every key's sound checked in melonDS. The sounds must be converted again (`tools/build_assets.sh`).
- [x] 112: with A at the edge of the gallery Leon jumped down before the floor broke, without sound, dust and planks. **Done** (`box_in_front` asks for flag `0x8000`; also for 306 and 509), before and after seen in melonDS.
- [x] 112: the fourth shelf was invisible, and objects of ten more rooms could be: no texture memory left. **Done** (`plan_object_textures`), every object placed on entering the eleven rooms has its texture in melonDS.
- [x] tests/door_host.c does not link any more. **Done** (all 37 door files run).
- [x] A warning for skipped opcodes, unmodelled members and silent banks in a debug build: `make clean && make WARN=1`, once each on the emulator's debug output; `-DSCRIPT_WARN` in the host tests (`script_warn`, script.c). **Done**, seen on the host only; no opcode of the rooms' first functions is skipped by mistake.
- [x] Converted files older than their converters: `leon.bin` and the 19 `leon_wNN.bin` in `nitrofiles/` were from before the vertex normals, so neither the room lights nor any colour of the material (death, blood on his parts, poison) reached Leon. Converted again; the enemies' files and the room animations were up to date. The masks of room 100 were still of the old form (`RMK1`): the engine left them all out, nothing in the picture hid Leon there. After a change in `tools/` convert everything that uses it. **Done, not seen in the game yet.** See: Leon is lit like the zombies beside him, e.g. in 100, 103, 200. 100: he goes behind the wreck and the other things in front.
- [x] README.md and ROADMAP.md brought up to date (enemies, ending, title, options, neck, lights). **Done**
- [x] docs/HANDOFF.md brought up to date: enemies, known issues, next steps; the function index with its line numbers is gone (a `grep` instead). **Done**
- [x] docs/engine-notes.md: crouching and room lights are no longer listed as missing. **Done**
- [x] docs/enemy-others.md 16 / 20 and the comment above `actor_types` (enemies/actor.c) brought up to date. **Done**

## E. Git

- [x] Into `develop`: PR #41 (lockers, puzzles, upper screen), the item window, the stairs; released as PR #44. **Done**
- [x] `feature/checklist` (sound volumes, map hints, jumping down, small effects): PR #45, released as PR #46. **Done**
- [x] `feature/room-lights` (room lights, the first licker): PR #47, released as PR #48. **Done**
- [x] `feature/reverb`: merged (PR 49) and released (PR 50). The music and sound files must be converted again (`tools/build_assets.sh`).
