# RE2 (PS1, SLES-00972) – scripts, cutscenes, effects, media

Findings the DS engine is built on, beyond player control and enemies. Addresses are PS1 RAM
addresses (`SLES_009.72`, disc 1, Europe). **observed** = in the code as written,
**assumed** = interpretation.

---

## 1. Room scripts (SCD)

- Opcode handlers: jump table `0x8009f560`, **138 entries** (`0x00`–`0x89`). Each handler
  advances the thread's program counter (`thread+0x1c`) by the instruction size; the sizes
  in `source/script.c` (`scd_op_size`) and `tools/rdt2json.py` (`SCD_SIZES`) come from
  OpenBiohazard2 and, for the rest, from the handlers themselves. Only `0x1b` (a loop block
  with its count in a variable) is not implemented.
- A thread that jumps to the very end of its script block stops there (room 10F's init
  script does that).
- Work object (`work_set type, index`): 1 = Leon, 3 = enemy slot, 4 = room object (model of
  `obj_model_set`). Members (`FUN_8005202c`): see [enemy-zombie.md](enemy-zombie.md); for
  objects 0x0B–0x0D = position, 0x0F = facing. A facing a script sets keeps all 16 bits until Leon
  turns by himself (`script_dir`, `main.c`): 704's function 6 adds 150 a tick while it is ≤ `0x1000`,
  cut to 12 bits it never ended.
- `speed_set` (`0x2f`): index, s16 → `thread+0x158 + 2 * index`. 0–2 position speed, 3–5
  rotation speed, 6–11 their accelerations. `add_speed` (`0x30`) adds 0–2 to the work
  object's position (`+0x38..0x40`) and 3–5 to its rotation (`+0x74..0x78`); `add_aspeed`
  (`0x31`) adds 6–11 to 0–5. Room 102's gate swings open this way.
- `flr_set` (`0x38`, 3 bytes): floor sound area n on (1) / off (else), bit `0x80` of its floor
  field.
- `0x7c`/`0x7d`/`0x7e`/`0x7f` (6 bytes): change the colours / positions of a camera's lights
  (room data `+0x2c`, 0x28 bytes per camera). **DS:** `light_place`, `light_range`,
  `light_colour` (script.c) write the record of `game_light_record`.
- `cut_chg` (`0x29`) also stops automatic camera cuts (flag 1:`0x17`, `0x800c77d4 |= 0x100`) until
  `cut_auto 1`. `message_on` does not block on the PS1; the PAL dialogue messages of room 101
  are empty (voice only).
  The same holds for all spoken lines (Marvin in 202, Ada, ...): empty or only page codes
  (`\f`). The DS engine shows no box for those, so the English disc has no subtitle text.
  re2ds makes its own: `tools/subs2ds.py` runs whisper.cpp over the converted voice clips and
  movie audio (`subs/subs.txt`: `@clip`, then `start_ms end_ms text` lines); `source/subs.c`
  looks the line up by the clip's file name and the time into it, `menu_subtitle` draws it
  at the bottom of the upper screen (palette entries 240 white / 255 black, which the map's
  palette sets). During movies the upper screen is black with the lines.
- System flag 0:`0x19` (`0x800c77b4` bit `0x40`) is set once at boot (`FUN_8002a8b8`) and kept
  by the new-game reset (`FUN_8002b9f8`, which clears bits `0x26` only). About 30 rooms choose
  their items and enemies by it; with it Leon A has three more green herbs (103, 20B, 20F), a
  first aid spray (20D) and five more boxes of handgun bullets. `main.c` (`system_flags`) sets
  it for a new game and when loading. NORMAL / EASY (flag 0:`0x1a`) only changes enemy HP, see
  [enemy-others.md](enemy-others.md) section 10.
- **Door locks** (`0x8004dcbc`; data byte 15 = `0x80` | lock, byte 16 the key; bits `0x800cc630`).
  Not while Leon stands on an object (`0x800c79d8`). Key `0xFE`: unlocks from this side, room
  sound `0x26`, system message 10 "You unlocked it."; `0xFF`: sound `0x16`, 11 "It's locked from
  inside."; an item: with it sound `0x25`, 5 "You have used the <item>.", without sound `0x16`
  and message item - 76 (12 plain, 13-16 the suits of `0x59`-`0x5c`, 19 Power Room, 21 card key,
  22 Master Key; table `0x800977f0`, texts from `0x80097454`). The door only opens at the next
  press. After the message `0x8004dec0` takes one off the key's number (it comes with as many as it
  has doors) and with none left asks 9 "This key is useless now. Discard?"; on NO it stays with 1.
  The bits are flags 0x1f:n (n = lock & `0x3F`): scripts set them (10E, 115, 200, 304) and ask for them
  (109, 200, 211, 606), `lock_opened` / `lock_set`.
  **Ported** (`use_door`, `locked_text`, `key_step`). 8 "I can't leave Sherry alone" (Claire): enemy-others.md 17b.
- Item AOTs (handler `0x8004e02c`, type 2): data byte 7 bit 0 lets Leon crouch for it first
  (player routine 6); then the status screen opens as "item found" (`0x800cd750` = 2) with
  the item's picture and the system message "Will you take the\n`0xF9 1` name `0xF9 0`?"
  (`0xF8` the name, colour 1; at `0x80098bf0`) with YES / NO; YES takes it, or "You can't
  carry any\nmore items." (`0x80098c14`). **DS port:** the question in the message box with
  the picture (`pickup_step` in `main.c` reads the answer, flag 11:`0x1F`); the name in green
  (menu.c control code `\x01`); data byte 7 bit 0 makes Leon crouch first (`crouch_for`).
- **An AOT's fifth byte ("super", `0x8004d954`)** says what its area is measured from: 0 the room;
  `0x80 | n` object n (the switches on the sliding shelves of 112, 20D, 40A); `0xC0 | n` a body: 0
  the player, 1 the partner, 2 + k enemy k (table `0x800c7a10`; the things on corpses, e.g. Brad's
  Special Key in 103, and in 109, 20C, 507, 602). **DS port:** `in_aot` (`main.c`).
- **Using items** (observed, November 2026). AOT type 6 (`SCE_FLAG_CHG`, handler `0x8004e168`)
  sets flag `data[0]`:`data[2]` = `data[4]`. The AOT loop (`0x8004d9c0`) runs every frame: with
  SAT `0x40` and Leon in the area it writes the AOT's number to variable 1, else with SAT
  `0x20` and the point before him in it to variable 0, then calls the handler. The item places
  are type 6 with array 10: e.g. room 206 `aot_set 02 06 21 … 0a 00 2f 00 01 00` = flag 10:`0x2f`
  (the lighter) while Leon faces the fireplace. USE on the status screen (`0x800665a4`): items
  under 30 only buzz (sound 7); the spray and the herbs heal (jump table `0x800117f0`, part of
  the maximum HP `0x800c7956`: spray, G+R, G+G+G, G+R+B all; G+G, G+G+B half; G, G+B a
  quarter; blue and the mixes with it cure poison; a counter for the results); anything else
  needs flag 10:item (`FUN_8007282c` on `0x800c77dc`): then the item goes to variable 2
  (`0x800cc3ec`, step `0x80066790`) and the screen closes, else the buzz. The room's frame
  function asks for it (`cmp 00 02 00 2f 00` in 206, then its event; 10B also checks variable 0
  for which statue). After every frame's scripts `FUN_8004f484` sets variables 0–2 to −1 and
  clears the first 128 bits of array 10 (also at room entry). **DS port:** `check_aots` /
  `script_aot_frame_reset` / `game_item_use` (`main.c`), `use_item` (`menu.c`); array 10 is
  cleared just before the AOT check instead of after the scripts, so the status screen opened
  between two frames still sees it.
- **More AOT types** (handler table `0x8009f490`, observed November 2026). The AOT loop
  (`0x8004d880`) is run per object with a mask: SAT bit 0 the player, the others partner and
  enemies; byte 2 the floor (`0x80` any), byte 3 bit 7 a position relative to an object.
  - 7 water (`0x8004e1d4`): `obj+0x10c` = s16 `data[0]`, the surface (negative = above the
    floor). Walking (`pl_move_01_walk` `0x80039cf0`): on a step frame room effect `0x1a` at
    each foot while the surface is under 300 above it, the floor sound `0x1a` (`FUN_8005797c`);
    deeper than 500 above the floor (`obj+0x1c2`, `FUN_8004c348`) a third slower.
  - 8 move (`0x8004e1f0`): adds `data[0..2]` to the position (not on disc 1).
  - 11 damage (`0x8004e61c`): once per hit lock (`obj+0x1d3 & 0x80`) HP − `data[2]`, the hurt
    routine with kind `data[0]`, pushed at 200 away from the area's middle; room 100's fires
    (and 104, 108, 10A) are such areas with 0 damage.
  - 12 status (`0x8004e794`): opens the status screen.
  - 13 desk (`0x8004e7d4`): three u16: its lock bit (the doors' lock array `0x800cc630`, below
    `0x80`), the item AOT inside (at 0, 0), the camera of the desk. Locked:
    the Small Key (`0x1f`, `FUN_80064ba8(31)`; Claire's lockpick in slot 10) or "locked"; open:
    room sound `0x28`, the camera, the item's object on (`obj[0] |= 0x11`; its attribute
    `0x20` kept it off), 30 frames (`0x8004ea5c`), the item's question, then the object off.
    Rooms 10E, 113 (H. Gun Parts), 115,
    201. 10E and 115 may open theirs by script (0x1f:`0x12`, `0x1b`). **DS:** the locks in flag
    array 63 (or 0x1f), the key used up.
  - 14 terminal: program 1 is the "RODEM" fingerprint registry (`0x800384dc`, 13 steps at
    `0x800cbe31`): the title, "Enter your user name." and a 10 × 3 letter board
    (`FUN_80036b24` / `FUN_80036e00`); "GUEST" (`0x80010ac0`) → "Register your fingerprint.",
    flags 1:`0x16` and 4:`0x5b`; the next time "Please wait", "Registration complete", "valid
    for 24 hours" and 1:`0x16` cleared. **DS:** `terminal_tick` `TR_*`.
- **Picking items up** (`0x8004e02c`): data byte 7 bit 0 sends Leon into routine 6 first
  (`pl_move_06` `0x8003afe4`: PLD animation 6 forward, the "item found" screen, the animation
  backwards); with system flag 0:`0x19` ink ribbons come as 2. **DS:** `ST_PICKUP`.
- **Combining** (table `0x800a1cb8`, 4 bytes: item, operation, item / result, extra): operation 5
  loads ammunition, 4 upgrades a weapon with its parts (VP70 + `0x20` → `0x04`, magnum + `0x21`
  → `0x06`, shotgun + `0x22` → `0x08`), `0x0b` mixes herbs.
- **Leon's own item** (observed): when the status screen opens it puts the lighter (`0x2F`)
  into inventory slot 10 (`0x800cc660`, after the 8 + 2 others) while flag 3:`0xa2` is set
  (`0x80063fd8`). Leon has it there from the start (below), so the flag only gives it back; on
  disc 1 room 611 alone sets it (in a scene) and no script asks for it. **DS port:** the slot is
  that flag, set at a new game and when loading (`system_flags`); the status screen shows it in a
  box beside the condition (`SEL_SPECIAL` in `menu.c`).
- **Leon's things for a new game** (`FUN_80063868`, table `0x800a12b4`, 11 entries of item, count,
  attribute; Claire's follow): the Hand Gun with 18 rounds in slot 0 and in hand, the knife in
  slot 1, the lighter in slot 10; the item box empty. EASY (flag 1:5, `0x4000000`; the title sets
  it from system bit `0x20`, room 103 asks for it) adds 120 handgun bullets in slot 3 and three
  First Aid Sprays in the box's slots 1-3, and in scenario A the file "Hint files for the rookie
  mode" (`0x7F`). Its pages come with the story (`FUN_80065a40`; last page 2, then 3 with flag
  4:`0x0f`, 5 9:`0x40`, 6 9:`0x3c`, 8 9:`0x4f`, 9 9:`0x5a`, 11 9:`0x69`, 12 34:`0x2b`, 14
  3:`0x24`, the last that holds). **DS port:** `new_game_state`, `rookie_pages`.
- **Endless weapons:** a count of `0xFF` (items `0x0F`, `0x11`) or the item's bit in `0x800cc2c8`
  (`0x12`, the gatling gun, in every game) is never used up (`FUN_80065594`) and shows as the
  infinity sign (`FUN_8006e4d8`); firing one sets flag 1:8, 50 points less (`FUN_8006541c`).
  Items with 100 at most show a `%`. **DS port:** `ENDLESS`, `take_round`, `count_text`.
- `sce_item_get` (`0x76`, 3 bytes: item, count; `0x80054498`): someone hands Leon an item –
  Marvin's Blue Card Key in room 202. Into the inventory, else (DS) the item box.
  `sce_item_lost` (`0x62`, 2 bytes: item; `0x800542c4`): clears the slot holding the item
  (jewels placed, keys used up). Saves made before `0x76` worked get the card key when loaded
  (picked flag 8:5 set, terminal flag 4:0x46 not).
- `sce_em_set` (`0x44`): byte 9 is the enemy's "killed" bit, see
  [enemy-others.md](enemy-others.md) section 9.
- `work_copy` (`0x1d`, 4 bytes: variable, offset, size; `0x8005084c`): writes the variable
  (`0x800cc3e8 + 2 * n`) into the **next instruction** at the offset, a byte (size 0) or a
  u16. Scenes patch their own parameters this way: room 200's first-entry scene feeds a
  counting variable into `pos_set` (Leon's height) and `sce_scr_move` every frame. 42 rooms
  use it (112: 53 times, 500: 59). The room data lies in RAM and is loaded again on the next
  visit, on the PS1 as on the DS.
- `sce_scr_move` (`0x6d`, 4 bytes: s16 at +2; `0x80054998`): sets `s` = `0x800cc090`, a vertical
  pan over two pictures (`FUN_8002ada8`). The shown camera's picture lies at `0x80198000`
  (`FUN_8002b240` unpacks it there and stores a copy); the second one is part of the room, RDT
  offset 15 (+0x44), 320 x 240 raw BGR555 without a header, and continues the first upwards
  without a seam. Screen rows `0..s` show the last `s` rows of the room's picture, the rest the
  top of the camera's: 0 = the camera's alone, 240 = the room's alone, a growing `s` tilts the
  view up. (Bit 0 of `0x800cc092` would swap the two; nothing writes it.) The models are not
  moved with it: the scripts lower Leon or the partner themselves. `s` is only ever written by
  this opcode; both scenes set it back to 0 after the next cut.
  - 200, camera 11: 100 -> 205, one row a tick, from the hall's floor up to its ceiling while
    Leon's back sinks out of the picture. 216, camera 8 (event 9): 0 -> 220, from the door up to
    the ENTRANCE sign. Room 115 has such a picture too (the STARS office's ceiling), but its
    script never pans.
  - DS: `tools/bg2ds.py` scales and quantises the two as one 256 x 384 picture, so they share a
    palette; `bg/<room>_camNN.bin` then has the magic `BG_MAGIC_UP` and `_up.bin` holds the upper
    half. `pan` in main.c keeps it in RAM (48 KB, only while that camera is shown) and
    `pan_show` copies the window in the vblank that shows the tick's 3D frame. Such a camera is
    not shown inside `show_camera_view` but with the next frame, because the script sets `s`
    only after `cut_chg`.
- Room 200 (main hall), first entry (flag 4:6 clear, arrival camera 0): event 11 shows
  camera 11 with the pan and lowers Leon from y −1800 (the entrance landing) while the
  music starts; flag 4:6 is set either way. After Marvin (flag 4:7): event 5, Leon turns to
  a sound. Event 8: the Unicorn Medal (item `0x47`) in the statue plays movie 5.

### Camera zones, random numbers, object compares (observed, October 2026)

- `cut_replace` (`0x4b`, `0x80050ec8`: a, b) writes into the room's camera zone table: every a
  becomes b and every b a, on top of what was changed before; `cut_be_set` then looks for the new
  numbers. Room 119 puts it back with the numbers turned round, 10B lets 12 stand for 2 and later
  14 for 12. **DS:** `cam_map` (script.c) keeps the numbers so changed; until December 2026 it only
  noted a -> b, wrong at the second change.
- **Camera zones** (RVD, 20 bytes): byte 0 switches the record on, 1 the floor (`0xFF` any),
  2 / 3 cam0 / cam1, then the quad. The cut check (`FUN_8002ba94`) walks the records after
  the shown camera's first one while their cam0 is that camera and takes one only if byte 0
  is set: 21 zones in 11 rooms start off. `cut_be_set` (op `0x61`, `scd_op_61`: camera, n,
  value) sets byte 0 of the n-th record from the camera's first (room 206 turns off the cut to
  the fireplace's close-up after the painting burned). **DS:** room format 5, `role` bit
  `SWITCH_ON`; `game_cut_be_set`.
- The first record of a camera is its view area (`FUN_8002bbbc`, `0x800c5f78` on each cut);
  characters outside it are not drawn (`FUN_80026598`; parts flagged `0x9000`, the shotgun's
  standing legs, still are) - Leon too (he stood in the terminal's close-up). The view area's floor
  byte is not checked (room 10C's camera 0 has 31, 112 / 206 have 0); taken as a floor it
  made the DS fall back to camera 1 on 10C's stairs, whose zone sent it back to 0 at once.
- **Masks** (observed, November 2026): on each cut `FUN_80046334` builds a sprite per mask
  and a table of (on, group, depth); the PRI's offset groups are numbered from their count
  down to 1. Every frame `FUN_800464c0` links a mask into the ordering table at index
  **depth** (`0x800465c8`), but only while bit *group* of flag array **13 + camera** is set
  (`0x8004655c`; arrays 13-28 are cameras 0-15, 16 bytes apart from `0x800cc524`). Room
  entry (`FUN_8004f5a0`, `0x8004f6c4`) sets all 256 bytes; 211 `set`s in about 40 rooms
  switch groups (room 109: two sets of masks taking turns). A model's triangle goes to index
  OTZ / 8 (`0x80027190`), none below 1 (`0x8002716c` leaves out OTZ < 8), so a mask of
  **depth 0 covers everything**: 921 masks in 34 cameras (room 108 camera 0: the railing in
  front; room 204 camera 6: the wall around a window). The DS had put them at the eye (all
  four corners the same point, never drawn) and showed Leon and the enemies through them.
  **DS:** `mask2ds.py` keeps the screen rectangle of a mask nearer than its near plane
  (`MASK_NEAR_DEPTH`), drawn without the camera in front of every model; `MaskQuad.group`,
  `FLAGS_MASKS`; the masks are drawn before the models so a full polygon RAM drops models
  rather than masks.
  **Loading (DS):** while the CPU writes texture memory the 3D hardware reads nothing from it, and
  it draws from line 214 on. 64 KB of masks take until line 224-235: everybody was grey or invisible
  for a picture. `show_camera_view` therefore writes at most 96 rows (24 KB, until line 204-215) per
  vblank, to the end of the mask texture the old view does not use (`mask_at`), and the last 96 rows
  and the colours in the vblank of the cut. Everything else that loads during play asks
  `game_texture_wait` first.
- **Threads** (observed): at room entry `FUN_8004fb28` runs the init script's function 0 in
  thread 0, starts the main script's function 0 in thread 1 and lets all threads run once
  (`0x8004fc5c`); `evt_exec ff` takes a free thread from 2 on. Every frame the main loop (`FUN_8004fbdc`) starts the main script's
  **function 1 afresh in thread 0** before the threads run: the rooms' checks that go on all
  the time. Room 101's stops the fight music (`sce_bgm_control 01 05`, a fade) once flag 5:5
  and the four zombies' kill flags 6:3e-41 are set - the DS never ran it.
- **Order of a frame and of a room change** (observed, December 2026). Main loop `0x80025058`: a noted
  door (state 1), the camera zones (`0x8002ba94`, not while 1:`0x17` holds the camera), scripts
  (`0x8004fbdc`), enemies, player (`0x80039114`), objects (`0x80033b10`), AOTs (`0x8004eddc`), death,
  drawing. A door only notes itself (`0x8004dcbc`: state 1, `0x800c77d8 |= 0xff000000`, the rest of the
  frame stands still) and changes the room at the top of the next frame (`0x800260a4`). There: Leon's
  place, camera and variable `0x1b`; the room start `0x80046660`: scripts (init, then all threads
  once), sounds, every enemy's routine once and the motion `sce_em_set` gave it (`0x80046e3c`); then
  one look at the camera zones even if the camera is held (`0x8002ba94(1)`), and the fade in, about 5
  frames in which nothing moves (`0x800c77d8 |= 0xef000000`, `0x80025484`). So what main function 0
  does - enemies, objects, effects, boxes in nearly every room, a camera in 101, 109, 11C, 200, 204,
  208, 20C, 21B, 30B, 40E, 501, 703 - is in the first picture. No room opens a door, shows a message or
  plays a voice or a movie in that pass (every room, 1500 random flag states each, on the host).
  Function 1 (103's zombies) starts after the fade. **DS:** `enter_room`, `change_room`,
  `scripts_and_doors` (main.c), `run_threads` (script.c), `enemy_room_start`. The door's program plays
  after the loading, so 603's sound of that pass comes before it (PS1: while the door plays).
- `cut_old` (`0x2a`, `0x80050db4`) shows the camera before the last cut **of a script** (`0x800d0811`,
  set in `0x80050e1c` only) and lets go of a held camera (1:`0x17`). **DS:** `script_cut`; it kept the
  camera held: no automatic cuts after a scene in 10C, 112, 204, 206, 300, 306, 605, 616 and 617.
- `cut_replace` never changes the shown camera (107 and 109 cut by themselves after it), and the
  camera a door names is taken as it is: 502 from 508, 20C from 20E.
- **Variable `0x1d`** is a random number: the script runner (`FUN_8004fb28`) draws a new one
  every frame before the threads (`FUN_8004f338`: `s = (s + ((s & 0x7fffffff) >> 15) &
  0xffff) + (s & 0x7fff8000) * 2`, the low 16 bits), and `sce_rnd` (op `0x28`) once more.
  It stayed 0 here: room 204's dripping blood (`if cmp 00 1d 01 48 71`: over `0x7148`, then
  sound `0x11` and effect 6/5 where the drop lands) and other random sounds never came.
- **Members** (`member_set` `0x80051f7c`, table `0x80010f00`) and what the scripts do with them:
  0 / 1 the halves of the flags `obj+0`: `0x2` other bodies do not touch it (`0x80032914`), `0x4`
  they do not push it (`0x80032930`), `0x8` walls do not stop it (`0x8003323c`), `0x400` no shadow
  (`0x80025e00`); upper half `0x8` **not drawn** (`0x8002679c`, objects `0x80033fd8`: 11C, 209, 20B,
  60B, 617 hide Leon in close-ups, 500 Ada in camera 1, 103 and 110 the zombies behind the shutter,
  109, 111, 112, 11C, 509, 617 room objects), `0x20` two objects with it pass through each other
  (`0x80034e00`, 112). 5 `obj+7`: 109 lets its crows listen for a shot (`0x801105b4`). 6 the type:
  202 makes Marvin (`0x4a`) a zombie `0x1e` with 2 = 0 (routine 0, `0x80100674`). `0x11` the floor:
  always set along with y. `0x27` / `0x28` (`+0x118`) the last place free of walls, set with a jump.
  `0x1d` (`+0x146`) the speed 10B's licker falls at. `0x1f` (`+0x14e`) the pose blend's counter. `0x2a` (`+0x21a`) a zombie's lost arms. `0x2b`
  (`+0x1d3`) the hit lock: `0x80` = the zombies of 112 cannot touch Leon. **Ported** (`CHAR_*` in
  enemy.h, `OBJ_HI_*`, `zombie_start`) but `0x11`, `0x1f`, `0x27` and `0x28`, which the DS does not need.
- `member_cmp` compares Leon's and room objects' members too (position, facing): room 206's
  painting falls `while member_cmp 00 0c 03 a0 f6`; taken as always true the event never
  ended and the automatic cuts stayed off.
- **Who, where from:** variables `0x18` / `0x19` are the stage (0-based) and room, `0x1b` where
  he came from (stage 1-based << 8 | room, door code `0x800260a4`), `0x1c` the camera before;
  both are −1 in a new game (`0x8002b9f8`). 32 rooms ask for `0x1b`: the partner's place in stages
  4 and 5, arrival scenes. The door sets position, facing, floor and camera (variable `0x1a`)
  **before** the new room's scripts run (`0x800260fc`–`0x800261d8`), a loaded game has them from
  the save, but `0x1b` as 255 (`0x80194114`); the room start `0x80046660` then loads the camera's picture (`0x80046a80`), starts
  Leon's routine 0 (`0x80046ad4`) and only then the scripts (`0x80046adc`). **DS:** `enter_room`.
  Variable `0x20` is who is played (0 Leon, `0x0e` Ada; the scripts write it before a door, his
  init back, `0x80038ee4`), taken over as his type (`obj+8`) there.
- **Another player** (`FUN_80046660`, at a door, before the new room's scripts; DS:
  `script_player_change`, `player_change`). Only when variable `0x20` differs from the type:
  - Types: 0 Leon, 2 with the side pack (214, flag 8:`0x3f`), 4 / 6 the same two with the bandage (410), 8 / 10 his clothes from room 208
    (flags `0x1d`:5 / `0x1d`:`0x0f` put them in place of any even type below 12; `0x1d`:6 is type 9
    for the odd ones, Claire's), `0x0e` Ada (303 → 305–307, 403 → 404–410), `0x0f` Sherry.
  - Things (`FUN_8006448c`): Ada gets the table at `0x800a139c` - pistol (item 3) with 13, 45 rounds,
    a spray, and the film (`0x57`) in the slot of the lighter; Leon's are put aside under flag 4:`0x7f`
    and come back with him. So do his health and poison (`0x800cc2ba`, `0x800cc2af`); she starts at 200.
    In the save game since version 8 (`player_type`, `stash`).
  - Files: model PLD table `0x8009c350`, weapon sets PL00Wnn for all of Leon's (PL08W02 for 8 and
    10), PL0EW00 / W03 for Ada; voice CORE0E (table `0x800a0118`), same sound numbers as CORE00;
    portrait `0x2c` further right (`FUN_8006ed4c`). PL04 / PL06 are PL00 / PL02 with another picture.
  - Skin: mesh 0 of Ada (as player and as `0x41` / `0x43`) and of type 10 bends over several parts.
    Tables in the executable `0x80092d80`, `0x80092e14`, `0x80092ea8`, `0x80092f70`, `0x80092ff0`
    (`FUN_800189bc`; a later table wins) and `0x80093254` (`FUN_80018d6c`). DS: `model_skin`, 13 / 7
    matrices in the matrix stack from slot 16 on.
  - Enemies come from CDEMD2.EMS while she is played (table `0x800947a4`): other moves to hold her for
    `0x10`, `0x12`, `0x13`, `0x1f`, `0x20`, `0x26`, `0x29`, all else the same bytes (`emXX_a.bin`).
  - Hunk (`0x0c`) and To-fu (`0x0d`): section 8, "The extra modes". Claire and Sherry (types 1, 3 …,
    `0x0f`): section 13.
- **Slots** (`0x800cc638`, 4 bytes each: item, count, half; their number `0x800cc2a8`): 8, and 10 once
  flag 8:`0x3f` is set (room 214, 60F). The status screen sets the 10 each time it opens
  (`0x80063fc4`) without asking who is played; `FUN_8006448c` sets 8 for Ada and brings Leon's back.
  DS: `inventory_slots()` asks the flag alone. In the save game since version 9 (`more`,
  `stash.more`; the first eight stay where they were, older saves load).
  - Large weapons (`0x0e`–`0x13`, `0x80064a80`) take two slots; byte 2 is 1 / 2 for the left / right
    half, 3 in the item box (one slot there). A new one (`0x80064fb8`) goes into slots 0 and 1, the
    others move up by two (`0x80064d90`), so the large ones are always in front in pairs. DS: no byte
    for it, `inventory_half` counts from the order; the left half is the weapon's slot. The right
    half's icon is item + `0x56` in ITEMALL.PIX.
  - Taking (`0x8006d380`): items `0x14`–`0x1f` (ammunition, ribbons, small keys) go onto the first
    stack that takes all of them, else into the first free slot (`0x80064b44`; with 1: how many are
    free). The most in a slot: `0x800a1dec`, 8 bytes per item (most, ?, kind of number: 4 none,
    combinations, their address). DS `item_max`: magazines, 250 a stack, 100 fuel / M.G. / S. Shot,
    240 bolts.
  - After an item is gone the slots after it move up, the weapon in hand with them (`0x80064bf0`).
  - The item box's exchange (`0x8006b884`, DS `inventory_exchange`): the same ammunition fills up the
    slot (a full stack: the counts change places); from an empty slot onto a stack that has room;
    small for small and large for large in place; large for small needs one more free slot; what
    went into the box is no longer in hand. DS more: two small slots, or two of the box, change places.
  - Combining (`0x80066824`, tables behind `0x800a1df0`: with, operation, result, picture): the result
    is in the slot chosen first. 4 parts (full magazine) and herbs, 5 / 6 ammunition, 7 / 8 the
    grenade launcher's other rounds, 9 / 10 chemicals (section 13).
  - Older saves have a large weapon in one slot and gaps: `inventory_tidy` at the load, and when Leon
    gets his things back; what finds no room goes to the item box.
- **Members** (`0x8005202c` set, `0x800522cc` get), Leon's as anybody's: 0–1 `obj+0` / `+2`, 2–5
  routines 0–3, 6 type, 7 `obj+0x10e` (Leon: the weapon in hand & `0xfff`), 8 / 9 `obj+0xa` / `0xb`,
  `0x0b`–`0x0d` position, `0x0e`–`0x10` rotation, `0x11` floor, `0x17`–`0x1a` `obj+0x1d4`–`0x1da` (free
  for the scripts), `0x27` / `0x28` `obj+0x118` / `0x11a`. DS: `game_player_member`; one not
  modelled counts as a match in `member_cmp` for Leon and objects, as none for enemies and the partner.
- `sce_espr3d_on` (op `0x54`): as `sce_espr_on` (section 5), but three s16 angles before the
  s16 direction (`FUN_8001bc10`).
- **More opcodes** (observed, November 2026; handler table `0x8009f560`):
  - `sce_key_ck` / `sce_trg_ck` (`0x4f` / `0x50`): wanted result, u16 action bits held
    (`0x800c5f4c`) / newly pressed (`0x800c5f50`).
  - `sce_fade_set` (`0x53`, `0x80053bd8`): number 0–2, kind (2 takes the colours away, 1
    adds them), colours, s16 step: the level (table `0x800d76cc`, 0..`0x7fff`) goes by the
    step every frame, from 0 up for a step > 0, from full down for one < 0 (`00 02 07 00 04`
    = to black in 32 frames, `… 00 fc` back). `sce_fade_adjust` (`0x74`): number, s16 level.
    **DS:** the master brightness, the deepest of the three; reset with the room.
  - `sce_shake_on` (`0x5c`, `0x80053e44`): s8 x, s8 y - the picture's offset for all 240
    lines; the scripts give one every frame (the train, the lifts: 40D, 500, 601, 604, 703,
    704). **DS:** the bitmap layer's reference point and a shift after the 3D projection.
  - flags 1:`0x1c` / 1:`0x1d` (`0x800c77d4` & 8 / 4, `FUN_80029ec4`): the picture trembles by 16
    fixed offsets (`0x80095f80` / `0x80095fa0`) while one is set: rooms 505, 509, 603 and `0x33`
    landing. DS: `tremble_tick`.
  - `weapon_chg` (`0x5a`): the weapon in hand, 0 none. `0x81`: compares the rounds in it
    (compare op, value). `0x88`: item, count taken off it (gone at 0).
  - `sce_espr_on2` / `sce_espr3d_on2` (`0x64` / `0x75`): as `sce_espr_on` / `_3d_on` with a
    number in byte 1; `sce_espr_kill2` (`0x65`) ends the effect by it.
  - `dir_ck` (`0x39`, `FUN_80014fb4`): s16 x, z, angle - the point lies within the angle to
    either side of the work object's facing. `sce_em_pos_ck` (`0x85`, `FUN_8004d000`): two
    characters with no room box (flags `0x8400`) between them (room 109).
  - `plc_neck` (`0x41`, `0x800531d8`): mode 0-6 into `obj+0x1c0` (| `0x80`), s16 x y z into
    `obj+0x170`, two speeds; 862 uses, most on the people of the scenes.
  - `plc_flg` (`0x43`, `0x800533b4`): 0 ors, 1 sets, 2 xors the u16 into `obj+0x1cc` (member
    `0x16`) - the word `plc_motion` (`0x80052f08`) writes its byte 3 into: 4 loop / keep the
    mode, 8 twice as fast, 0x10 half speed (0x20 the tick parity), 0x40 no pose blend, 0x80
    backward, 1 / 2 keep a foot where it stands (`0x80015ba0` after each tick: the bone chain
    to the foot, the body shifted back by its slide), 0x100 the root motion counted from the
    mode's first keyframe (`0x8001581c`). **Ported** into `Plc.flags`; 1 / 2 (rooms 114, 301) and
    0x100 (room 30B) are ported too (section 2: root motion, foot planted). `parts_set` (`0x6e`, `0x80051d4c`): pad,
    part, field, u16 value into the work object's part (172 bytes each, `obj+0x198`), by the jump
    table `0x80010ee0`: field 0 its colour red | green << 8 (+`0x70`), 1 blue (+`0x72`; `0x80` =
    as it is, its light is multiplied by it), 2 / 3 the halves of its flags (+0, +2; bit 0 =
    drawn), 4-6 its turn (+`0x68`..). Fields 3-6 are used nowhere. 106 and 112 let zombies come
    out of the dark (0 to `0x80` in 32 / 16 ticks), 201 takes the licker outside the window away,
    702 shows Ada as a shadow (`0x20`), 101 takes Kendo's part 11 off once flag 8:`0x0f` is set; 60D sets Leon's to
    `0x80` (nothing), 30B shows his part 15 again (the weapon, always there on the DS). **Ported**
    for enemies and the partner (`enemy_part_set`, `game_light_part`: the material scaled).
  - `plc_neck`: ported (`docs/player-control.md`, the neck).
  - The lights (`0x6a` `light_pos_set`, `0x6b` `light_kido_set`, `0x7c` `light_color_set`,
    `0x7d`–`0x7f` the same for a given camera; handlers `0x800546b4`–`0x8005492c`) write
    into the room's light table (below, "Room lights"): `0x6a` pad, light, axis 11/12/13 =
    x/y/z, u16; `0x6b` light, u16 range; `0x7c` light, r, g, b; `0x7d` camera, light, axis,
    u16; `0x7e` pad, camera, light, u16; `0x7f` camera, light, r, g, b. Ported.
  - `super_on` (`0x72`, `0x800519fc`): pad, parent, part, s16 place, s16 turn - puts the work
    object once at the place in the frame of the room (0), Leon (0x40: obj+36 at `0x800c7818`;
    with part & 0x80 his part from `0x800c798c` = his obj+0x198), a character (0x80 | k) or a
    room object (0xc0 | n), turned as that frame and the turn (`0x800438c8`). Room 409 puts the
    thing Leon throws into his hand (part 11), 505 / 601 / 607 / 700 / 703 keep the partner at
    his side every frame. **Ported** (`game_super_on`; the turn only by the parent's facing).
  - `xa_vol` (`0x5f`, `0x80053d70`): the voice clips' volume 0-127 into `0x800cd6a0`, 120 at
    each room's start (`FUN_8004f484`). **Ported** (`voice_volume`; 120 = the DS's 127).
  - `splc_ret` (`0x70`, `0x80054a8c`) / `splc_sce` (`0x71`, `0x80054b28`): the partner back to
    her routine 1 (following Leon: aimed at him, `0x800c77d4 | 0x10000000`, her HP from
    `0x800cc780`) / to the scene (routine `0x0604`, standing, no target, HP -1, the bit
    cleared). **Ported** as flag 1:3 set / cleared (the bit the follow routine reads).
  - `scd_op_80` (`0x80053dac`): the music at byte 1 percent of the volume `0x800df0f0` had at
    the first such command since the room's start (kept at `0x800d081a`, 255 = none): room
    604's scene turns it down and back to 100. **Ported** (`music_scale`).
  - `scd_op_89` (`0x80054b90`, room 410): the partner's HP (+342, +354) and `0x800cc780` to
    200; `st_map_hint` (`0x84`, `0x80054ea4`): opens the status screen on the map
    (`0x800cd750` = 4), where the room to go to blinks with the room bank's sound `0x2b`: byte 1 is
    1 (30B: page 3, room 21A), 2 (301: page 5, 21A), 3 (603: page 16, 607), 4 (304: page
    3, 208) (`0x8006ab74`, rooms `0x800a1b6c`); `scd_op_1c` does nothing. `scd_op_89` is ported
    (`game_partner_hp`, enemy-others.md section 17); so is `st_map_hint`: the DS's map is always on
    the upper screen, it turns to that page for 12 seconds (`game_map_hint`).
  - **Flag 1:`0x1b`, the bars of the scenes** (observed, December 2026; 128 `set` to 1 and 118 to
    0 in 65 rooms, also the alligator and the second tyrant). `0x8002b8c8`: a level (`0x800d77e5`)
    goes 16 a frame up to 240 while the flag is set, else down to 0, and is the colour of two
    tiles 320 x 24 (rows 0–23 and 216–239, `0x80096030`) that are subtracted from the picture.
    The status screen does not open while it is set (`0x800259dc`) or while 2:7 holds the
    controls (`0x80025950`); `aot_on` and areas of type 12 open it all the same.
    **Ported:** `bars_draw` (two black polygons with that alpha), `menu_frame`.
    Some scenes end in a door with the flag still set (601, 607): the room start `0x80046660`
    clears 1:`0x0c`–`0x1f`, the door (`0x80025274`) all of group 2 (`script_room_enter`). Every
    other scene clears it itself; 11C ends the game.
  - Areas without the action button are looked at while 2:7 is set as well (`0x8004eddc`). The
    DS does so for doors only: the lift of 601 (function 2) walks Leon into one.
  - No effect on the DS: `rbj_reset` (`0x6c`, `0x80046bbc`: compacts the RBJ
    memory of characters gone; the DS loads each set apart).
  - `sce_parts_bomb` (`0x7a`, `0x80054c58`): pad, part, RGB, s16 direction, speed, its gain a
    tick, speed down, its gain; bits `0x4a` into the work object's part. `0x800281e4` moves it for
    29 ticks, `0x8002c86c` draws each polygon away from the part along its first corner's normal
    (4 units times the table `0x800960ac`: 30 at first, 465 at the end), in the colour, neither lit
    nor culled. `sce_parts_down` (`0x7b`, `0x80054d10`): part, s16 direction, speed, speed down, u8
    its gain, s16 x 3 the facing it has turned to after 16 ticks; bits `0x1062`. `0x80027f10`
    moves it with the parts below it: at the floor all speeds go to a quarter, blood (effect 0);
    the second time it is gone; walls turn it back. Room 101: Kendo's shotgun takes the zombie's
    arm (part 12 bursts, 13 drops); 500: Ada's shot takes a part 7. **Ported** (`enemy_part_bomb`,
    `burst_list`; `enemy_part_down`, `piece_spin`, `piece_at_wall`).
  - The lines (`0x77` layer, u16 depth: begin; `0x78` row, s16 x, s16 y; `0x79`: end;
    `0x8002a268` / `0x8002a0ec` / `0x8002a234`): a row of the finished picture copied over itself
    x pixels to the left. 507 (event 7) and 601 (event 14) run a band of 9 / 11 rows, 1–5 / 1–2
    pixels, down their monitor pictures, 2 / 3 rows a frame. **DS:** `game_line` (main.c): BG0
    and BG3 scrolled row by row in the HBlank interrupt, which stops by itself 6 frames after
    the last rows. Not by a repeating DMA: `glCallList` waits for all four channels.
  - **Loops and sleep:** no loop yields by itself (`ewhile` `0x800503a4`, `edwhile` `0x8005045c`
    and `next` return 1 = go on); every one in the rooms has its own `evt_next` or `sleep`.
    `sleep n` yields n times (`0x8004ffbc`), `wsleep` not at all. Until December 2026 the DS
    yielded once more at each `ewhile`, `edwhile` and `sleep`: such loops ran at half speed.
  - `mizu_div_set` (`0x5d`) only makes room for the pieces the
    PS1 cuts the water into (section 4); the DS needs none.
  - `sce_espr_task` (`0x82`, `0x80052cac`): kind, index - ends the effects that owner has
    (`0x80052db4`: 0 the world, 1 Leon, 2 the partner, 3 an enemy, 4 an object, as
    `sce_espr_on`'s bytes 4 / 5); kind 6 ends all (`0x8001ca68`). **Ported**
    (`roomfx_kill_owner`).
  - `mirror_set` (`0x73`, `0x80054bd8`, room 20E): axis, s16 plane, s16 low, s16 high into
    `0x800c77b9`.., `0x800c77d4 | 0x10000` on. Characters are drawn again from the camera
    mirrored at the plane (`0x8002dc2c`: axis 0 mirrors z, 1 x, 2 y) when the line from the
    camera to the reflection crosses the plane between low and high (`0x8002dee4`; camera
    and character on one side), as long as they stand in the view area (`0x80026790`). **Ported**
    (`game_mirror_begin`, `draw_player_mirrored`, `draw_mirrored`: drawn reflected at the plane,
    the other faces culled).
- **Room lights** (RDT section 9 "LIT", `tools/lit2ds.py` -> `room/<rdt>_lit.bin`): 40 bytes
  per camera - u8 gain, u8 type per light (3), RGB per light at +4, ambient RGB at +13, s16
  place per light at +16, u16 range per light at +34. Every character is lit with the shown
  camera's record (`FUN_80026598` -> `FUN_80072454`): a type-0 light is a point at its place,
  colour * (r - d) / r with r = range >> 4 and d = the distance on the floor plane in units
  of 16 (`SquareRoot0` of dx² + dz², the height not counted), 0 beyond; type 1 is a
  direction (the place as vector). Light matrix row = -gain * unit(character - light),
  colour matrix = colours << 4, back colour = the ambient, the RGB code 0x808080: a channel
  is ambient / 256 + sum colour / 256 * gain * falloff * (N . L) times the texture. The
  place that counts is that of the character's **part 0**, the hip (part + 0x5c), not his feet:
  the light's direction depends on the height. Light 2
  is black in every room on disc 1: it is the slot for the **light of a shot** (`0x80026310`,
  put back by `0x80026524` before the room objects are drawn, so only the characters get it): for
  two ticks a point light with range 6000, 1200 in front of Leon, 2400 up, the colour at least
  255 / 230 / 160, on the second tick half. Effect handlers 0x07 (muzzle flash; not the partner's,
  whose instance starts in state 1), 0x0E and 0x3E (explosions) and 0x46 (the flamethrower's
  flame) start it; asking again while it runs does not lengthen it. **Room objects** are lit the
  same way from their own place (`0x80033f70`; crates 900 higher), with their normals, except
  those with attribute bit 0x10 and water. A part with flag 0x1000 is
  lit from its own place (`0x80026c04`, the part's +0x5c) instead of part 0's: one that has fallen
  off, all 22 of the alligator (`0x801005a4`), parts 1-7 of a zombie whose legs are left standing
  (`0x80106cf8`). The G forms do not: `0x80102014`, `0x80104ffc`, `0x80101b94` set 0x1000 in his and
  Leon's obj+0, not in a part. **DS:** `lit_apart`, `light_part_alone` (enemies/draw.c), 0.7-1.1 ms a frame
  for the alligator. A light set while a part's matrix is current needs the camera's
  (`light_from_camera`): the moth's burning wings had turned the lamps for the rest of its body.
  **DS:** the hardware lights 0-2 per character
  (`game_light_character`, in whole numbers), the ambient as the emission, the vertex normals in the models'
  display lists (`tools/model2ds.py`, NORMAL before each VTX_16; `tools/obj2ds.py` does the same for the room objects, `object_light`;
  doors have none and keep the plain vertex colour). The shot's light: `game_flash_light`,
  `flash_record`. A light brighter than a hardware light can be
  (gain 2 and a colour over 128, near it) gives the rest to light 3 from the same direction.
  The DS cannot brighten past the texture (the PS1 can, to twice). Counted from the tables for
  characters everywhere in every camera's view area (every 400 units, 1028 cameras, 200 normals):
  a light over a hardware light's most at 0.8 % of the places, some spot of the body over the texture's
  brightness at 5.9 %; the light lost over the whole body is more than 1 % at 29 cameras,
  more than 5 % at three: 11C camera 11 (29 %), 206 camera 11 (9 %), 213 camera 8 (5 %, 14 %
  without light 3). Next come 500 and 60D (2-4 %). Not worth more: the highlight mode adds a grey
  from one table for the whole screen instead of multiplying, and brighter textures with
  dimmer lights would need second palettes and cut the bright texels everywhere. Compared by
  calculation (the PS1's integers against the DS's 5-bit lights, 26 normals, all 266 door arrivals
  of disc 1 with their cameras): from the hip at most 6 % of full brightness apart, most of it the
  DS's 32 steps; from the feet, as it was before, up to 43 % and over 10 % at 89 of them.
- **Model keyframes** (`tools/model2ds.py`): every keyframe carries one turn per bone of the
  model's first EMR set; a later set's EMR may have more or fewer parts - its frames are now
  cut or padded. Before, 26 models (dogs, crows, lickers, the alligator, Mr X, the G forms,
  six of Leon's weapon models) had those sets' frames shifted, read at a fixed stride.
- Flag array 33: the area maps found (bit per map page, `maps.bin`), set by the scripts where
  a map lies (room 20B: 2-4); not set at the start (`INIT_TBL`). The map shows rooms not
  visited only with the page's bit.

## 2. Characters moved by the scripts (plc_*)

The `plc_*` commands put an object (Leon, Kendo, a zombie) into routine 4 (`0x80061488`) with
a mode from table `0x800a0de0`:

| Op   | Name        | Arguments                                   |
|------|-------------|---------------------------------------------|
| 0x3F | plc_motion  | mode, animation, flags                      |
| 0x40 | plc_dest    | pad, mode, done bit, s16 x, s16 z           |
| 0x41 | plc_neck    | head turning (`docs/player-control.md`) |
| 0x42 | plc_ret     | back to the object's own control            |
| 0x43 | plc_flg     | 0 or / 1 set / 2 xor, u16 into the flags    |
| 0x58 | plc_rot     | 0 = turn per tick / 1 = once at the end, s16 |
| 0x5B | plc_cnt     | jump to keyframe                            |
| 0x66 | plc_stop    | freeze / resume                             |

Modes (handlers `0x800a0de0`): 0-3 play an animation from one of four sets (`FUN_800621b0`):
0 the room's (RBJ, `obj+0x190`), 1 `obj+0x108` (the character's own; the player's ten of the PLD:
1 steps back, 6 kneels down in 25 keys, backward he gets up), 2 `obj+0x180` (the player's weapon
set, PLW: 0 walks, 1 runs, 2 stands), 3 `obj+0x188`; 4 walk to, 5 run to, 6 stand (idle animation 2), 7 walk backward, 8 backward
without turning first, 9 turn to face, 0x0a-0x0d as 0-3 with the animation's root motion
(`FUN_800625ec`, below), 0x12 walk (and climb a box on the way), 0x14 paused, 0x15 turn to an
absolute facing. Flags (`obj+0x1cc`, `plc_flag`): 4 keep going (a new
`plc_dest` of the same mode only moves the destination; on arrival the mode goes on), 8
double speed, 0x10 half speed, 0x40 no pose blending, 0x80 backward, 1 / 2 a foot planted,
0x100 root motion counted from the first shown keyframe.

**Root motion** (modes 0x0a-0x0d; disc 1 uses 0x0a 27 times, 0x0b 5, 0x0c 2 - Leon's climbs
and falls in 109, 704, 30B, the lab): every tick `0x8001581c` takes the shown keyframe's
"speed" (frame header +6/+8/+10, `ModelFrame.speed`: the displacement since the animation's
start), moves the object by its difference to the last one (`0x80014cf0`, turned by the
facing, y as well) and keeps it; keyframe 0 starts the count anew from 0 (backward: from the
last keyframe's), so a first keyframe that is not 0 shifts the character once (Kendo's loop
in 101 has a constant (-404, 0, 318) and plays in mode 0: no motion). Flag 0x100 starts the
count at the first shown keyframe (`plc_cnt` before). **DS:** `plc.c` `root_move`, x and z
only.

**Foot planted** (flags 1 / 2, `0x80015ba0` after each tick of routine 4): the world place of
part 4 (1) or 7 (2) - the ends of the chains 0-1-2-3-4 and 0-1-5-6-7, parts 172 bytes at
`obj+0x198` - is compared with where it was drawn the frame before and the body moves by the
difference: the foot stays put. Room 114's zombie walks forward this way (`plc_motion 1 0 5`
in place, `plc_flg` switching 5 / 6 with each step). **DS:** enemies only (`enemies/scene_moves.c`
`plc_step`, the unblended keyframe pose before and after the tick). Speed and turn tables
are indexed with 16 for the player, enemy type − 0x40 for people. Arriving sets bit `done`
of flag array 5 (`FUN_800727d8`); only the room start (`FUN_8004f484`) clears bits
0x20-0x3f. **DS port:** the scenes wait for the bit after each destination (room 202:
`do evt_next while ck 5:0x21 0`), so `plc_dest` clears it for the moving modes - else the
first arrival answers every later wait and Leon never reaches Marvin. A `plc_dest` for an
object that is not there counts as arrived. Implementation: `source/plc.c`.

**Start motion:** `sce_em_set` bytes 18-21 are a motion and a control word (`obj+0x158`,
`+0x15a`). At the room's start `FUN_80046e3c` puts every object with a motion into routine 4
as if by `plc_motion`: mode = high byte − 1, animation = low byte, flags = control word.
Marvin (`0x0105`, `0x14`) lies in room animation 5 from the start; Kendo, Ben, Annette and
others start their poses this way (`source/enemy.c`, `enemy_room_start`).

RBJ section of the RDT: pairs (mask + EMR offset, EDD offset), both relative to the RBJ start;
mask bit 0 = the player, bit n ≥ 2 = enemy slot n − 2. Leon's climb animations are 6–9.

**The partner** (Ada, Sherry): `sce_em_set` with slot `0xff` creates it (the PS1 keeps it
at `0x800c7a14`), `work_set 2` selects it for `plc_*` and the member commands, and its room
animations are the RBJ set with mask bit 1. Room 301's scene with Ben waits for Ada's
`plc_dest` to arrive; while she was missing the scene stood still.

**Messages** (lang1): `0xFC` new line, `0xFD` + byte a new page (waits for a button), `0xFB` +
byte a question. The byte's low nibble picks the answers (`0x80096394`, 6 bytes each: count, x,
step, -, first word; words `0x8009a374`): 0 Yes / No, 1 Left / Right / No (shelf of 112), 2 the
digits 1-6 (safe of 20B), 3 Up / Down (switches of 213), 4 Left / Right / Cancel and 5 Yes / No /
Original (clothes of 208), 6 Machine Gun / Side Pack (214). `0x20` and `0x40` are the sounds. The
answer's number, from 0, is the low nibble of the message state (`0x8002ff18`) = flags `0x1C`-`0x1F`
of array 11 (`0x800de0c4`), `0x1F` the lowest bit (yes / no: set = no; `FUN_8004e2ac`). Only button
`0x1000` answers, with the sound 6 (select), for the second answer 5 (back), and only where the text
has `0x20` / `0x40` or for the system's own (`0x8002fcfc`); **DS:** always. `\v` and the number; `msgtop.c` draws 1-6 as buttons for the pen, B takes
the answer that says no if there is one. The safe: 2236. The panel: from 0, up +36 (at most 100),
down -14 (at least 0), 80 is right, so the order counts and the script asks switch by switch;
`menu_message_lever` frames the one asked about, which the pen can push or tap.

**aot_on** (`scd_op_47`) calls the AOT's type handler (`0x8009f490`) as if the player had used
it: rooms hand out puzzle rewards (item AOTs) and change rooms (door AOTs) this way. A door is
only noted there (`0x8004de70`: `0x800c77d8 |= 0xff000000`): the thread goes on (it returns 1) and
the room changes at the end of the frame, so the flags set behind the `aot_on` still count (410
function 6, 504 function 8, 505 function 27). Entering a room ends whatever Leon was doing
(`0x80046ad8`). DS: `game_aot_on`, `script_door_open`, `place_player` (main.c). Type 14
(`0x8004edb0`) starts a computer program (`0x80036a90`, `0x800c77b8` = `data[2] << 4 | data[0]`):
`& 3` picks it – 0 the hall's door lock service (`0x80037c6c`: "Hall side doors LOCKED", the
Blue Card Key, item `0x35`, sets flag 4:`0x46`), 1 the fingerprint check (`0x800384dc`) – and
`>> 4` is the camera that shows the computer (`FUN_80038a60` cuts to it and keeps the old one in
`+0x2dd`; the hall's camera 15 is the desktop). Observed, October 2026:
- A window opens over 12 frames (`FUN_800373c0(12, 10, 252, 139)`, room sound 6; closing:
  `0x80038b90`, sound 7, back to the old camera).
- `FUN_80037510(per_frame, text, &done)` types into a 30 × 12 character screen (`+4` chars,
  `+0x16c` colours), drawn by `FUN_80037924` as 8 × 10 sprites from (16, 21), CLUT `0x7b40` +
  colour: `|n` colour n, `]` new line, `[nnn` waits nnn frames, `^nn` nn back, room sound
  `0x10` per character, a blinking cursor; past line 12 it scrolls (`FUN_8003781c`). The texts
  (`0x800108c0`..): "DOOR LOCK SERVICE]------------------------------", "Hall side doors:
  |2RELEASED|0]" / "|2LOCKED|0]", "]The doors can be unlocked]by a |2CARD KEY|0.]",
  "]Checking up ID CARD[025.[025.[025.[025.", "]OK!]Hall side doors lock released.".
- After a text it waits for the action button (`0x800c5f4c & 0x1000`). The card: the status
  screen's question (`FUN_8002f2bc(0, 0x100, 7, …)`); yes: flag 4:`0x46`, the card's slot cleared.
- Released (state 7): camera 9, 60 frames, the lock (`FUN_80057364(0x2120000)`, room sound
  `0x12`), 60 frames; camera 2 the same (and camera 12 when `0x800c77d4 & 0x40000000`), then
  back to the screen camera.

## 3. Voices (xa_on)

- `xa_on kind, n` (`0x59` → `FUN_8001260c`) sets `0x800c77d4` bit `0x20`; `wsleeping` waits for
  it.
- Kind 0: the stage's clip table, its address stored to `0x800c6184` by
  `COMMON/BIN/STAGE<s>.BIN` (loaded at `0x8011a000`). Kind 1: the common table at `0x80092838`
  (19 entries, 13 used). Entries: u16 channel, u16 start, u16 length (sectors of that channel).
- Audio: `PL0/VOICE/VOICE0<s>.XAS` (stage s; `VOICE00` = common), 16 channels interleaved
  (file sector = block * 16 + channel), XA ADPCM 37.8 kHz mono. `tools/xa2ds.py`.
- When Leon dies (HP < 0 sets `0x800c77b4` bit 4), the death sequence plays common clip 0, on both discs
  (`0x80190268`). Claire's common table has two entries more and begins at `0x800927c4` of her program, 12
  bytes before the place the other tables' shift gives; read from there, clip 0 is her scream.
- DS: `voice_stop` kills the clip's channel only while the clip still plays (`tickGetCount`
  against its end, a frame early). It used to kill it two frames after the end, when the DS
  had often given the channel to a new music note.

**Sound effects** (`FUN_80057364`): the u32 of a bank's sound table gives the program
(byte 1 & 0x7F), the tone (byte 2 >> 4), the first SPU voice (byte 3 & 0x1F) and how many of
the next tones sound with it on the next voices (byte 3 >> 5). Every gun's shot (sound 0 of
`ARMSnn`) is two tones: the same sample dry and with the room's reverb (tone mode 4; the
reverb is on when the room header's byte 6 is not 0, `0x800bc060`); the custom shotgun's
second one is six semitones lower. 34 sounds in 25 room banks and one enemy bank are layered
too. `vab2ds.py` mixes the layers into one sample, each at its tone volume (vol / 127) and
saturated as the SPU's 16-bit mix (the VP70's shot: 2 × 90 / 127, about 3 dB louder than one
tone at full); the reverb: see below. The weapon banks are kept at 16 bits (`--16bit`),
which keeps the shots' fading boom that 8 bits turned to noise after 0.2 s.

**Reverb.** `0x80055028` (start of the game) sets libspu's type 3 (Studio B, 32 registers at
`0x800a37e8`) and the depth 64 of 127 on both sides (`0x800d082c`); nothing changes it later.
- **Who feeds it:** the voices whose VAB tone has mode bit 2. The game leaves the music's tones as
  they are: nearly all have it, so the music has reverb **in every room**. For the effects it sets or
  clears the bit at every sound. Clear unless the RDT header's byte 6 is set (17 rooms: 117, 200, 302,
  304, 30A, 400, 402, 405, 407-40C, 40F, 410, 60D); then: weapons and enemies all, `CORE00` 0-3 (Leon's
  voice), the room's sounds whose tone has the bit (`0x80057440`), every step (`FUN_8005797c`); never
  the door's or the menu's. Layers follow the first tone.
- **How it sounds:** first echo after 40 ms (left) and 49 ms (right), 5 dB below the dry sound, -20 dB
  after 0.37 s, -40 dB after 0.73 s; what comes from one side reaches the other 10 dB weaker after
  0.13 s; nearly as bright as the dry sound.
- **DS** (`reverb.c`): the ARM9 mixes what feeds it once more at 11 kHz (`mix_one`), runs the SPU's
  formula at half its rate and streams the result at 22 kHz on channels 11 and 12. It works 33-50 ms
  ahead of the DS; the combs read 33 ms nearer, so the echoes are on time. The lines (12 KB) and the
  code are in the ITCM (22 of 32 KB used now), the block in the DTCM. In melonDS 0.65 ms a frame and
  about 20 us a sound, nothing while no music plays.
- The music has 11 channels instead of 13. A note that loses its channel to a new one plays on in the
  reverb's mix (`ghost`, music.c), 33 ms late and up to 5 kHz. Over all rooms' music, a minute each,
  53 held notes break off (68 with 13 channels and without this).
- Tones played at 27 kHz or more have a low-passed quarter-rate copy for it in the music files (at
  most 100 KB a piece; the tightest room, 617, keeps 268 KB free).
- `tests/reverb_host.c` compares it with the SPU's own steps: 98 % alike, 0.4 dB quieter.

**Banks** (the first byte of `FUN_80057364`'s u32 and of `se_on`): 0 the last door's (its sound 1:
the door falling shut), 1 the weapon's (`ARMSnn`), 2 the room's, 3 the enemies' (`ENEMSE`), 4
`CORE00` (0-3 Leon's voice, from 4 on the menu's clicks). The low byte: 0 = heard the same
everywhere, 1 = at a place, 2 = at a place, never dulled by walls. `se_on` (`0x36`, `0x800527a4`, 12
bytes): bank, sound, that byte, the place's kind (0 none, 1 Leon, 2 the partner, 3 enemy n, 4
object n), n, s16 x, y, z added to it.

**Volume and side** (`FUN_800581c8`, each frame a sound starts in): from the shown **camera**, not
from Leon. The side turned to the sound plays at 127, the other by the angle between the view and
the sound (table `0x800a0010`: 127 ahead, 18 beside); both lose by the distance (table
`0x800a0090`, 250 a step: 16 at 2000, 35 at 6750, 70 from 31750 on); a room box with a flag of
`0x8400` between the camera and 1500 above the place leaves 65 %. The weapon bank's program 0 gets
10 more. **DS**: `sound_at` (main.c), the tables as formulas (within 2 of the original's values);
two volumes become one and a pan. Leon's steps, voice and weapons, the enemies, the partner's shots,
casings and `se_on` go through it.

**A tone's own volume** (0 to 127, 125 of 3006 are 0 and never heard): libsnd (`0x8007ebf8`)
multiplies the two volumes by the tone's / 127; it squares the result for the music only. A sound
heard the same everywhere has no volumes from `FUN_800581c8`: `FUN_80057e3c` passes the tone's own,
so it counts twice. `vab2ds.py` writes both into the bank (`SoundEntry.volume`, `volume_flat`),
`sound_play` and `sound_play_flat` use them. A step (`FUN_8005797c`) is by chance a semitone higher
(`0x80057d94`, `leon_step`).

## 4. Room objects (items lying around, gates)

**Texture memory.** The objects of a room get 104 KB; eleven rooms have more (111, 112, 202, 21A, 21B, 301,
401, 403, 408, 603, 615; 112: 180 KB), and what did not fit was not drawn (112's fourth shelf, and the shelves
in the picture of its puzzle). `plan_object_textures` (main.c) lets the largest textures go at half the
width and height until the placed ones fit, an item's last; `halved` keeps the palette.

- RDT header byte 2 = model count; section 10 = (TIM offset, MD1 offset) per model. The TIM
  is 8 bpp and shared; each face's CLUT field picks the palette row.
- `obj_model_set` (`0x2d`, 38 bytes): ins[1] = model (255 = none), position at +14, rotation at
  +20.
- `item_aot_set`: data[6] = the model of the item; the PS1 skips items already taken and hides
  their model. `tools/obj2ds.py`.

### Collision, pushing, crates (observed, November 2026)

`obj_model_set` (handler `0x800515dc`; the object is `0x800c7f20 + 504 * ins[1]`): ins[2] the
type (`obj+8`; 2 = a crate), ins[7] what it hangs on, ins[10] its flags (`obj[0]`, | 1),
ins[12] the attribute (`obj+0x10`; `0x20` takes flag 1 off: an item's model, off until its
desk or locker is opened; 10E, 113, 115, 201 - and for good in 502 and 505 with 0:`0x19`), ins[26]/[28]/[30] the box's offset x / y / z and ins[32]/[34]/[36]
half its size x / y / z. `FUN_800349b0` puts the box's middle at position + offset, with x
and z swapped while the object is turned a quarter (`obj+0x76 & 0x400`). Flags: `0x02` no
box, `0x08` the room's boxes do not stop it, `0x40` no characters, `0x80` can be pushed,
`0x100` can be climbed. Only 15 objects of disc 1 have a box: the statues of 10C, the
shelves of 112, the crates of 203, 306 and 603, 216, 403.

Every frame `FUN_80033b10` (not with flag 2:4):

- the box of every enemy and of Leon against every object's (`FUN_80034a78`: a character's
  box is `obj+0x9a` to each side, 1800 high; mode 0 moves the character out, mode 1 the
  object, mode 2 only tells). Which way is taken from where the character stood a frame
  before (`obj+0x4a` / `0x4e`): the side he came from, else the nearer side.
- Pushing: with exactly one object touched on Leon's floor, which he faces square on
  (`FUN_80034fd0`: the point 1.2 × half his width + 128 before him lies in the box) and
  which has flag `0x80`, a counter (`obj+0x144`, only in states 1 and 10) runs. From 6 on the
  object is put before him (mode 1); if it then touches a room box with flag `0x4000` on its
  floor (`FUN_80048e00`), an enemy or another object (`FUN_80034dd8`) it goes back and the
  count starts again, else `0x800c77d4 |= 0x2000`: walking (`0x80039b04`) goes to **state
  10** (`pl_move_0a` `0x8003bf54`). There Leon turns to the nearest quarter with the walking
  move going on, leans on with PLD move 7, then walks move 8 (568 units in 25 frames) while
  up is held and the flag comes again (DS: ten ticks of grace - the move walks 571 in keys
  0-18 and stands or steps back in the last 7, where he does not touch the object; its
  negative steps count as 0), with room sound 4 on key 1, and lets go with move 7
  backwards and room sound 0.
- A crate (type 2) whose box reaches a room box of shape 10 with flag `0x4000` tips over the
  ledge away from Leon (`FUN_800347dc`, `FUN_80034290`): it slides on at 13, 26, ... a frame,
  turns a quarter (the turn growing by 8), sinks a third of its speed for 12 frames, then
  falls with 160 more a frame to the floor below and bounces once by 30. A crate is drawn
  900 above its place (`0x8003400c`) - the DS had them half in the floor.
- Leon climbs onto an object with flag `0x100` like onto a climb box (`FUN_80035148`:
  `FUN_80035a2c` / `FUN_800358c8`, the point 1.35 × half his width + 128 before him in the
  box; `0x800c79d8` = the object), walks on its top (`FUN_80035ae0`: not off it, but over
  to another such object standing against it) and jumps down where there is room.
- The AOT loop runs for every object too (`FUN_8004eddc`: SAT bit 0 Leon, 1 the enemies, 2
  the **room objects**, 3 the partner): the AOT's number goes to `obj+0x0b` (member 9) and
  an event starts (DS: once on entry; every tick it filled the script threads). Room 10C: `aot_set 03 05 44 …` starts function 4 while something stands
  on the plate, which asks `member_cmp 00 09 00 03 00` of statue 1, takes flag `0x80` off it
  (`member_copy 10 00`, `calc … 7f ff`, `member_set2 00 10`) and sets it in place.
- For the **enemies** (SAT bit 1, `0x8004ee74`) the last matching AOT's number stays in member 9
  until another one matches; mostly AOTs of type 3, which do nothing else. The scripts of rooms
  100–104, 11D and 21A compare it. Leon's own member 9 is set the same way. DS: `enemies_aots`
  and `check_aots` in `main.c`.
- Members of an object (`work_set 04 n`; table `0x80010f00`): 0 flags, 6 type, 9 the AOT,
  `0x0a` attribute, `0x0b`–`0x0d` position, `0x0e`–`0x10` rotation, `0x11` floor, `0x1b` the
  push counter, `0x20`–`0x25` the box.
- The event AOT's handler (`0x8004e128`) starts nothing while flag 2:6 is set.

**Parents** (`obj+0x80`, a matrix): ins[7] of `obj_model_set` and byte 2 of `super_set`
(`0x48`, `0x80051888`: pad, parent, part, s16 place, s16 turn; on the work object): `0x00`
the room, `0x40` Leon, `0x80 | k` a character (0 Leon, 1 the partner, 2 + slot an enemy),
`0xc0 | n` object n; with byte 3 & `0x80` that part of the character - what somebody holds
in a scene (113, 115, 301, 304, 30B, 60C, 611, 702 …). `super_reset` (`0x49`,
`0x80051c2c`: pad, s16 turn) leaves the object in the room where it is. The boards of 205
hang on the window frames (`0xc0`, `0xc2` …) and fall with `super_reset`.

### See-through and animated objects, the water (observed, December 2026)

- **Attribute** (`obj+0x10`, ins[12]): `0x02` the object's semi-transparent texels (palette
  entries with bit 15) blend; bits 2-3 say how (`0x8002c25c`, into bits 5-6 of the texture page):
  0 half and half, 1 added, 2 subtracted, 3 a quarter added. `0x10` no lighting. Seen: `0x12`
  (glass of 10B, 10C, 206; 507, 612), `0x06` / `0x16` (light: 11C, 20E, 60A, 703), `0x0e` (60D),
  `0x1a` (water, puddles of 302, 40B).
- **Animation** (ins[3]-[5] = mode, ticks per frame, frames; list `0x800ce798`, 76 bytes each,
  `FUN_8003353c` every tick): mode `0x80 | m` copies 16 colours from the object's own CLUT row
  (x = frame * 16) to the row at (304, 480 + n) its faces are drawn with (`FUN_80033678`: m = 1
  once, 2 loop, 3 / 4 to and fro); `0x40 | m` would copy a 64 x 64 texture block
  (`FUN_80033840`). Disc 1 uses only `0x82`: the water (4 or 7 frames of 4 ticks), 302, 507, 60A,
  612. Room 204's object has the mode too, but no script ever starts the function that sets it (24): nothing to do.
- **Type 1 is the water**: a plane of tiles, 1800 x 1800 each, one quad per tile, all showing
  texels 0-63. ins[8] (`obj+0x10e`) picks its shape: columns and rows at `0x80096124`, a bit mask
  per row at `0x80096154` (+ 2 * the byte at `0x80096144`); 15 shapes, checked against the
  models of 13 surfaces. `FUN_8002e3f4` draws the tiles whose middle lies in the camera's view area.
- `mizu_div_set` (`0x5d`, `0x80053fd0`): how many tiles may be cut up. `FUN_8002e740` /
  `FUN_8002e8a0` replace the tile under Leon, the partner, every crate and every enemy by 13
  pieces (UV grid `0x80096250`), because the PS1 sorts whole polygons: the pieces before the legs
  cover them, the others not. The DS has a depth buffer and needs none of it.
- **DS port** (`upload_object_texture`, `upload_veils`, `draw_water`, `main.c`): half and half is
  a polygon alpha of 16, frames are palettes of 16 colours. What is subtracted or added becomes a
  texture with an alpha per texel (A5I3) for every frame, 32 KB at most (else halved): black with
  amount / 8, or light with amount / 23. A share is not an amount: subtracting 5 of 31 leaves the
  lights on the dark water and blackens the rest. So `water_alphas` thins the veil tile by tile
  where the picture under it is bright (least squares over 36 points, new with every camera).
  Computed against the exact subtraction: 1.1 of 31 off over all views with one density for all
  tiles (the solid plate before: 5), 0.6 to 1.2 with each tile's own in the five views tried. `obj2ds.py` keeps bit 15 of the palettes for this.

**DS port:** `objects_tick`, `objects_aots`, `push_tick`, `object_matrix`,
`game_draw_attached` (`source/main.c`; `ST_PUSH`, `player.on_object`); enemies are stopped
at the boxes by `game_blocked` instead of being pushed out. Nothing is missing
for the disc: a crate falling into water works out twelve places round it (`0x80034530`) but calls
no effect there, so the PS1 shows no splash; the AOT that moves what stands in it (type 8,
`0x8004e1f0`) and object flag `0x200` (pushed out of Leon, `0x80033c70`) are used by no room, and
306's lifts move their crates by script (`speed_set`, `add_speed`).

**Easier to see (DS only).** The things to take are drawn in full light as on the PS1, yet a ribbon is
4 x 3 pixels of the DS's picture. Their middle tones are up to half brighter (`item_colours`), and each
one drawn shows a small star every three seconds (`draw_glints`, `effect_glint`), not in scenes. The 27
of 166 without a model (in lockers, on bodies, in the picture) have none, or it would tell where to look.

## 5. Effect sprites (ESP)

`FUN_8001b8fc(param, dir, matrix, offset)` starts an effect: `param` = effect id << 24 |
(sub effect | palette row << 3) << 16 | parameter. Effect ids are looked up in the core ESP
(`COMMON/DATA/CORE00.ESP`, 8 ids) and the room's ESP (RDT offsets 18/19, 8 ids).

- Block: u16 frames, u16 sprites, u16 CLUT id, u16 texture page; frames of 8 bytes (first
  sprite, sprite count, time, size, …): time 255 = go to frame <first sprite>, time 0 = end;
  sprites of 4 bytes (u, v, s8 x, s8 y from the anchor); then a u16 table of sub effects (in
  u32 units), each u16 parts, u16, then per part u16 records, u16, records of 24 bytes: see
  "The parts' programs" below.
- Core texels: `COMMON/DATA/CORE01.TIM` (no header, 512 × 256 at 4 bpp) at VRAM (896, 256):
  pages 0x1e (left: smoke, fire) and 0x1f (right: blood, gun). Palettes: VRAM (272, 480 + row),
  as in `COMMON/DATA/TEX_PAL.TIM`.
- Room effects: RDT offset 20 = one 4 bpp TIM per used slot, with its own palettes; they go below each
  other to VRAM (288, 480) in slot order (`0x8001b724`).
- A palette row past an effect's own is therefore one of another effect. The game uses that: core effect
  4 row 10 (dust under a thrown Leon, `0x801041f8` in the overlay of `0x2b`) = effect 0 row 2; 503's room
  effect `0x15` row 5 = `0x16` row 2 (green); core effect 1 rows 4 and 5 (`0x8003a290`, `0x8003fcb8`,
  `0x80044dc4`, not started on the DS) = effect 2 rows 2 and 3. All other calls and scripts stay within
  rows 0-3. DS: `palette_row` (roomfx.c) finds the lender, so `core_fx.bin` needs no more rows.
- `sce_espr_on` (`0x3a`, `0x80052920`, 16 bytes): ?, id, sub | row << 3, owner kind, owner
  index, u16 parameter (the size), s16 x, y, z, s16 direction. The place is in the owner's
  frame and turned with it (`FUN_80052db4` picks its matrix, `FUN_8001d278` works the place
  out): kind 0 the world, 1 Leon, 2 the partner, 3 enemy n, 4 room object n; `0x80 | who << 5 |
  part` = that part of Leon (0) / the partner (1) / enemy n (2). The flags of the effect's part
  (u16 at +18 of its 24 bytes): `0x0800` = it keeps following the owner, else it stays where the
  owner was at the start; `0x0200` = a flat quad turned by `sce_espr3d_on`'s three angles and the
  owner, else it faces the camera; `0x1000` semi-transparent. (`0x0800` was taken for "drawn
  mirrored" before; the PS1 never mirrors a sprite, `0x8007339c`.)
- `sce_espr_kill` (`0x4c`, 5 bytes): id, type, owner kind, index - only this owner's effects.
- DS: `scripted_on`, `turn_axes`, `roomfx_kill` (roomfx.c), `game_effect_place` (main.c). An effect
  whose owner is not in the room is not started; if the owner goes later it stays at the last place.
- `tools/resp2ds.py`, `source/roomfx.c`, `tests/roomfx_host.c`.

### The parts' programs

Every part of a sub effect becomes an instance of its own (96 slots of 124 bytes at `0x800d0838`,
taken from the end; the later parts end with the first). It works on a copy of its current record:

| offset | field |
|---|---|
| 0, 1 | handler A and handler B (table `0x80095d00`) |
| 2, 3 | for the handlers: mostly the first frame and a time or a second handler |
| 4, 6 | scale x and y, 4096 = 1 |
| 8-10 | s8 acceleration x, y, z |
| 11 | records to go on by at the next change |
| 12-16 | s16 speed x, y, z |
| 18, 20, 22 | for the handlers: mostly the flags, texture page bits, a random range |

The first record usually only has handler 01, which sets flags, frame and blending and copies the
next record over (`0x8001d614`). Flags: 1 plays its frames, 2 moves, `0x200` flat quad, `0x400`
moves along the owner's axes instead of its own direction, `0x800` follows the owner, `0x1000`
semi-transparent, `0x2000` and `0x8000` both needed to be drawn. The blending is bits 5-6 of the
page: 0 half and half, 1 added, 2 subtracted, 3 a quarter added.

A frame (`FUN_8001ccec`): handler A of all instances; then for each its place, handler B, the
movement (place += speed, speed += acceleration), its frames. The handlers are listed with
their addresses in `run()` (roomfx.c): waits, random first frames, fires that grow and burn
down, blood trails that start the next drop, water jets, things that fall until they meet the
floor, a wall or water (`FUN_8004c348`, `FUN_8004ef44`), and so on. Left out on the DS: what
deals damage (enemy.c and main.c do that), the shot sounds of 07, and the engine's own effects
that the enemies or main.c move with a handle play only their first visible part.

**Size:** a texel is parameter / 4096 x scale / 4096 x 16 units (`0x8007339c`); on a flat quad x
the camera's distance / 16 (`0x80073640`). The DS took only the parameter's high byte before, so
scripted effects were about three times too small. The guns' effects stay at about a third of the
PS1's size on purpose (`GUN_FX_SIZE`): the original's looked far too big on the small screen.

**Blending:** the DS has only an alpha. Where an effect is only added or subtracted, what is nearly
black in it is invisible on the PS1 but made dark boxes here: `glow()` drops those colours and draws
dim palettes brighter with less alpha. Each instance has its own polygon id, as the DS does not blend
translucent polygons of one id with each other.

### Shadows and blood pools

Every character has a shadow (`obj+0x16c`, placed each frame by `FUN_80016254`): a flat
quad on the floor under one of its parts, turned with it, that the PS1 draws by subtracting a
colour from the picture. Its fields (shorts): 0 / 1 offset (turned by the facing), 2 / 3 **half** size
along / across the facing (`0x8001633c`: the corners are at -(w + 2) and +w), 4-6 world position at
floor height, 7 flags (4 drawn, 8 hidden), 8 facing, 10 the part it follows. Every init makes one
(`0x80015e20`: 0x808080 unless it names a colour); character flag `0x400` hides it. The room scripts
change it with `kage_set` (op `0x60`, `scd_op_60`: work 1 / 2 /
3 + index, colour, u16 sizes, s16 offsets): room 100's zombies `bf bf bf` (grey) 400 x 600,
the corpses of 113, 119 and 301 `10 bf bf` 800-2000 - a subtraction that takes little red:
blood. A zombie that dies (routine 7, `0x8010a380`) gets that colour, and its shadow grows by
5 a frame on both sides for 120 frames; Leon's (`0x8003ce98`) by 8 for 60.
**DS** (`enemies/shadow.c`): `init_shadow` has the table of what each type's init gives (which part, size,
offset); none have the crow's kin `0x23`, `0x29`, `0x37`, `0x3e`, `0x3f` and `0x2c`, `0x2d`, `0x2f` (flag
`0x400`). Leon's (`enemy_player_shadow`): 500 x 600, Ada and the women 420 x 520, Sherry 370 x 460.
It lies at the floor under the part (`0x80025d9c`): a licker on the ceiling has one below it, smaller the
higher it hangs (`0x80100c40`: (9000 - height) / 9000); a spider on a wall or in water has none
(`0x80104d6c`, `0x80100260`). `shadow_dies`: dog `10 bf bf` and Ivy `6f 3f 3f` + 8 for 90 ticks
(`0x801048c0`, `0x8010489c`), licker + 4 for 112 (`0x80100bc4`). The DS has no subtractive blending, so it
is a translucent soft disc (a 32 x 32 A5I3 texture, falling off as the PS1's does) of
what the subtraction leaves (dark red or black) at the strongest subtracted part's opacity.
3D pixels with alpha only blend with the background picture when it is the mixer's second
target: `REG_BLDCNT = BLEND_DST_BG3` (before, the effects' alpha was ignored over the picture).
The legs of a zombie torn in two have a shadow of their own (`0x8010b764`, 500 x 700, blood when they lie;
`legs_tick`), a dead spiderling leaves its own as a green stain (`0x80100c70`; `spiderling_stain`), and
Marvin (`0x4a`) has none until he is a zombie: his init (`0x80059738`) frees it (`0x80059754`).

## 6. Item pictures

`COMMON/DATA/ITPS.ITP`: 100 TIMs of 12288 bytes, 112 × 72 at 8 bpp with their own palette;
picture n shows item n. The PS1 shows them on pickup and on CHECK. `tools/itps2ds.py`.

## 7. Movies (STR)

`movie_on` numbers (`scd_op_6f` → `FUN_80031494`, table `0x8009a578`): 4 R10B, 5 R200,
6/7 R505, 8 R108L, 9 R109, 10 R204L, 11 R409, 12 R700L, 13 R703L, 14/17 R704L, 15 OPN2NDL.
Each is named after the room that plays it (room 2040 plays 10, the licker).

`PL0/ZMOVIE/*.STR`: MDEC video 320 × 160 at 15 fps with interleaved XA audio (stereo,
37.8 kHz, one sector in 8). The audio sectors are Form 2, so the files must be read as raw
2352-byte sectors (`tools/extract_psx_iso.py` does that). Leon's opening: `OPN1STL.STR`
(the diner, Claire) and `OPN2NDL.STR` (the tanker crash). `tools/str2ds.py` (ffmpeg), player
`source/movie.c`.

**What the discs share** (compared picture by picture; the voices are other ones but for the OPN2s):

| Claire's | the same pictures as | but for |
|----------|----------------------|---------|
| OPN2NDC (her A) | OPN2NDRL (his B), its sound too | pictures 1375-1434 of 1508 |
| OPN2NDRC (her B) | OPN2NDL (his A), its sound too | the same ones |
| R108C | R108L, one picture later | the first 35 |
| R408 | R409 | 1163-1327 of 2149 |
| R700C | **R703L**, to 1291 | the last 221 |
| R703C | **R700L**, to 854 | the last 368 |
| R704C | R704L, from 2295 on | the first half |
| OPN1STC | OPN1STL, from 1628 on (47 later there) | the first 1628 |
| R204C | none | |
| TITLEC (not used: it runs before the choice) | TITLEL, the same sound | 203-305 of 431 |

"RMV4" (`str2ds.py --base`) keeps only her own pictures and a list of spans: which file goes on where, each
with a key frame. All nine take 86 MB, the five that were in before took 84. `tests/movie_host.c` unpacks a
movie as the player does and compares each picture with the disc's.

## 8. Death sequence (DIEDEMO)

`COMMON/BIN/DIEDEMO.BIN`, loaded at `0x80190000`, states in table `0x80193560`, per game tick:

1. Delay by killer type (table `0x8019338c`; zombies 95 ticks). **The PAL disc never waits:** its
   state 0 goes on by 2 (`0x80190298`–`0x801902ac`), past this state; what is seen there is the
   disc loading the overlay. The DS loads nothing and keeps the table's wait. State 0 also holds the
   camera (`0x80190240`: `0x800c77d4 | 0x140`): from here on nothing Leon's body does cuts to another.
2. The screen fades to white, faster and faster (`0x801902fc`); it stays white while the
   voice clip still plays.
3. A free camera circles the body (`0x80191200`): parameters per killer in `0x801933ac`
   (28 bytes: radius, shrink per tick, vertical speed, turn speed and start offsets, eye
   height, duration, target type, bone). Zombies: radius 3000 − 8/tick, eye 1000 above the
   hip, turning 2/tick from facing + 600, 91 ticks. Two pairs of turn speed and start: whether
   the two look the same way (`FUN_800152b0`) or not; the point is a bone of Leon or of the
   killer. Types in `0x80193550` (`00 10 22 20 30 27 2e 33 31 23 2a 2b 34 36 24`): below `0x20`
   = `0x10`, `0x39` = `0x2e`, unknown = the first; the first form of `0x34` has no wait and
   `0x33`'s camera.
4. `COMMON/DATA/DIED00.DIE` (TIM 256 × 192, 8 bpp: 64 rows of writing, 128 of blood; the rest of the
   file is a sound bank with the sound of the blood) behind the body: three splashes of blood that run
   down and fade (`0x80191490`), then the writing as a grid that rises, drips and waves (`0x801914ec`);
   DS: died.c, `tools/die2ds.py`. With it the light flashes red (`0x80190e88`, 170 ticks).
   **Without a named killer** (`0x800c77b4 & 0x100` clear: a plain blow, fire, the partner's
   death) there is only the writing, no blood, the white comes slowly (+2 instead of +24 a tick), there is no orbit and no red light,
   and the camera variant is `0x801908fc`. Named (`0x800c79a8`): the zombie's bite in its hold,
   the dog from the front, the alligator's meal, the licker's leap, Mr. X's two-handed blow,
   `0x2b` impaling, Ivy's bite, the killing scenes of `0x30`, `0x31`, `0x33`, `0x34`, `0x36`.
   **DS:** `die_rows`, `game_player_killer`.
5. The camera rises and spins, the light dies, the screen fades out (`0x80191080`, 163 ticks);
   then the title.

### The ending (ENDING.BIN, observed November 2026)

The last rooms fade out and set system flag 0:`0x0a` (700 after movie 12 R700L, 703 after its
scene; also 11C), then loop. The main loop (`0x80025ed4`) sees it, blanks the screen
(`FUN_8002b1f4(2)`) and runs sub-program 5 (`FUN_80031244`; table `0x8009a4d4`, 12 bytes:
file, entry, load address pointer): file 2 of `COMMON/BIN` = `ENDING.BIN` at `0x8011a000`,
entry `0x8011a0c4`. Its main states (`0x8011c904` by `0x8011f0ac`: fade in, the script,
fade out, the end) run the script `0x8011a5b8` - 19 steps (jump table `0x8011a024`, step
`0x8011f01c`, frame counter `0x8011f0b0`). Flags 1:0 = Claire, 1:1 = scenario B.

- Steps 0/1: A plays MAIN26 (`FUN_80056410` with `0xff26`: main `0x26`, no sub) for 300 frames,
  then movie 17 (R704L); B movie 14 at once.
- Step 4: picture `END10` (Leon) / `END11` (Claire) (`FUN_8011c81c`: raw 320 × 240 16 bpp files
  `COMMON/DATA/END10..14.TIM`), MAIN2A, fade in.
- Step 5: after 480 frames (START: at once) the results fade in over it: texts 13-17 of the
  table `0x8011cb50` (CONGRATULATIONS!!, RANKING, CLEAR GAME, TOTAL TIME, NUMBER OF SAVES), the
  letter (text 4 + rank) and the scenario (texts 9-12), and ten glyphs (`FUN_8011b704`) for
  hh:mm:ss and the saves. 1200 frames later (START after 300) the picture fades out.
- Step 6, only with something new to give: the picture fades out and in with the reward
  ("YOUR REWARD", texts 18-20 the weapons `0x0F` / `0x11` / `0x12`, "YOU WILL RECEIVE LESS POINTS
  …", "CHECK ITEM BOX!!") for 900 frames, START after 300.
- Step 7, the clear data (`FUN_8011c1bc`, saved by MEM_CARD.BIN via `FUN_800311c4`): character
  **and** scenario change over (after Leon A Claire B, on disc 2). It is a new game's start - A
  room 100 at 18802, -3164 facing 2048, B room 104 at -17920, -21722 facing 400; 200 HP, the
  things of a new game, only the flags 1:0, 1:1 and 1:5 (EASY) kept - with the special weapons,
  old and new, in the item box from its third slot on. Its name on the card is "Scenario 1st" /
  "Scenario 2nd" (places 15 / 16); loaded, it starts with the opening movie (`0x801bf734`). A
  count of rounds (`0x800cc77e`) goes up after each B.
  Flags 0x1d (`0x800cc628`, 8 bytes) and the rounds are carried over: after A all of them, after B
  only `0x13` and `0x14`.
  What the scripts use of flags `0x1d` (the same rooms on both discs): 00 / 01 set in 214 (the
  second: 208, 40C), 02 in 60C, 03 and 10 in 40A (03: 410), 04 in 202, 05 / 06 / 0f the clothes of 208,
  09 set in 204 and 0a in 20F (read in 112, 204, 205, 207, 20B, 20F, 211), 0d in 60A, 0e in 60A and 612
  (60A, 60B, 60E, 610), 11 in 103.
- Steps 8-16, after a B scenario only: the extra modes and a hint, see "The extra modes" below; then
  `0x8011a334`: 60 frames, the new-game reset, the title (sub-program 0).
- Steps 17 / 18, the end of an extra mode (flag 1:6, `0x8011a29c`): nothing of the above. MAIN30 over a
  black screen, text 0 ("Agent survived …") from frame 180 to 500, text 1 ("End of one nightmare …")
  from 640 to 1060, 1200 the end. No results, no rank, no reward, no save.

**Rank** (`0x8011b9dc`): the play time (`0x800cc2a0` + VSyncs since the start / load; 216000 an
hour) costs 10 points for every started hour over 2.5 (at most 10); saves (`0x800cc2c0`) 5 each
(20 or more: all 100); first aid sprays used (`0x800cc2be`) 15 each (6 or more: all 100). The
sum of the three; a special weapon (flag 1:8) takes 50 off. Rank = how many of 269, 199, 144,
99, 0 the sum is under: A (269 and more) … E. The rewards, each with rank A or B, not on EASY and
unless already owned (`FUN_8011c0d8`: carried or in the box): all time points (2.5 h) → item
`0x11`; scenario B with no spray → `0x0F`; no save → `0x12`.

Texts: a glyph table at `0x8011c914` (10 bytes: tpage, clut, u, v, w, h, screen w, h; `END00.TIM`
sits at VRAM x 512, its palettes from y 480), strings of glyph numbers at `0x8011ccc4` (0xFF
ends one; A = 0 … Y = 22, digits 23-32, `:` 36, space 38). **DS port:** `ending.c` (steps 0-6
and the end), `tools/ending2ds.py` (`ending/pic0..4.bin`, `text.bin`, `reward.bin`), play time and
sprays in the saves (version 5), `tests/ending_host.c`. The clear data (`clear_data`, main.c) is for
**Leon's other scenario**, the only other one on this disc: a slot of `re2ds.sav` that was never
saved at a typewriter (saves 0). NEW GAME goes on offering LEON A and LEON B. Of flags 0x1d the
clothes (5, 6, `0x0F`) are not carried over, as the PS1's next scenario is the other character's.

### The extra modes: The 4th Survivor, The To-fu Survivor (observed December 2026)

**Earning them** (`0x8011bf6c`, after a scenario B, not on EASY: `0x8011bdb4` returns before). While
flag 0x1d:`0x13` is clear, rank A sets it: The 4th Survivor. Once it is set (from an earlier round),
0x1d:`0x14` is clear and `0x800cc77e` >= 2 - so at the end of the third B at the earliest, whatever
the rank -: The To-fu Survivor. They are **no line of the title menu**: the picture (END12 / END14, 340
frames, START after 180: "You can play another scenario if you make a new save data.") is followed by
the memory card, and the mode is a clear data to be loaded with LOAD GAME, on the card "Hunk" / "Tofu"
(`0x801bf3b0`) and "4th Survivor" (place 17 for both). It starts without a movie. The hint END13: A
without Brad's special key (8:`0x9c`) sets 0x1d:`0x12`; B without it as well shows it, texts 27
(frame 40-240) and 28 (240-440). SUB_33 plays from the clear data on.

**The start** (`0x8011c1bc` with flag 0:`0x1c`, block 4 of INIT_TBL.DAT): room 304, camera 3, at
-7423, -24492, facing 2048; type `0x0C` Hunk with 200 HP or `0x0D` To-fu with 400; flag 1:6, 1:0 and
1:1 stay as they were (Leon's: B). No timer. Things (`0x800a12b4`, rows 22 / 33): Hunk VP70 18, shotgun
5, magnum 8, handgun bullets 150, shells 15, magnum bullets 8, two G+B herbs; To-fu the knife, two
green herbs, a blue one. Both the G-virus (`0x52`) in the slot of the lighter.

**In play.** The scripts of 109, 10A, 10C, 10F, 110, 112-114, 200, 201, 204, 205, 207, 20A, 20B, 20F,
211, 216, 219, 21A, 302-304 and 30B ask for 1:6. They then set no items, item boxes or typewriters (so
no saving), turn the doors off the way into messages and place their own enemies. The way: 304 303
30B 302 21A 219 216 211 20F 20B 20A 200 201 204 205 207 10C 114 113 112 110 10F 10A 109 11C. Two
doors off it stay doors: 30B to 305 and 10A to 21B; whether one can walk to them is not settled.

| Room | Enemies | Room | Enemies | Room | Enemies |
|---|---|---|---|---|---|
| 303 | `13`, `1f` x 4 | 20F | `20` x 3 | 207 | `39` x 2, `2f` |
| 30B | `12` x 4 | 20B | `1f` x 7 | 10C | `2a` |
| 302 | `25` x 2 | 20A | `1f` x 6 | 113 | `24` x 3 |
| 21A | `20` x 3 | 201 | `26`, `25` x 2 | 110 | `39` x 2, `2f` |
| 219 | `1f` x 6 | 204 | `22` x 3 | 10F | `1f` x 7 |
| 216 | `20` x 3 | 205 | `2f`, `2e` x 2 | 10A | `1f` x 6 |
| 211 | `21` x 9 | 114 | `1f` x 7 | 109 | `2a` |

The engine has them all. Room 304's scene opens the locks 9 and 4 (flags 0x1f) and gives the maps of
several pages. Killed enemies count in group 7 throughout (`0x800188b0`). The player's scripted moves
come from the RBJ set with mask bit 31 instead of bit 0 (`0x800187a0`; 10C, 112, 11C, 200, 304). The
status screen draws no item marks on the map (`0x80069c70`). To-fu (`0x80039174`): the block's
colour is red 128, green and blue HP * 128 / 400, blue + up to 64 while poisoned; crumbs (effect
`0x01262000`) every 8th key of running (`0x8003a210`) and of the knife (`0x8003fc34`); his steps are
sounds 11 and 12 of his voices (CORE0D, `0x8005797c`). Pictures of the death: DIED0C, DIED0D.

**The end:** 11C, the helicopter; its script sets 0:`0x0a`, then steps 17 / 18.

**DS port:** `extra_type`, `run_ending`, `clear_data`, `new_game_state` (main.c); `ending_gifts`,
`ending_gift`, `ending_survivor` (ending.c); `rounds` in the saves (version 10); the converter's
stand-in doors stay off with 1:6 (`script_room_enter`). The mode is a clear data in `re2ds.sav` as on
the card. `make DEBUG_HEAP=1` alone also offers both at NEW GAME. All they need is on disc 1. The DS
map has no item marks anyway. Not certain: the size of the crumbs is the PS1's, unseen so far.

### The title's menu and the options (TITLE.BIN, CONFIG.BIN; observed December 2026)

The title has its own sound bank, `CORE11` (numbers as in bank 4: 4 the cursor, 5 back, 6 select; 0
the announcer, "Resident Evil 2", 4.2 s): the player's voice bank is only loaded with a room. LOAD GAME
and the choice of the scenario end the title with the announcer, a white flash and a slow fade to black
(`0x801909b4`, `0x80191b98`); on the DS a button skips it (`title_leave`, main.c). In the menus' code
5 and 6 had been swapped, by ear, everywhere.

The title's lines are LOAD GAME, NEW GAME, OPTION (`0x80190b80`). OPTION runs CONFIG.BIN
(sub-program 3, `0x801bf218`); in play SELECT does (`0x80025058`). Its pages: BUTTON CONFIG. (TYPE A,
B, C: `0x800cc2ae`), SOUND (STEREO / MONAURAL `0x800c6221`, BGM.VOL `0x800e050c` and SE.VOL
`0x800de0f0`, 0-100), MONITOR ADJUST (a picture; there is no screen position), RESET. TYPE A and B
aim by hand (`0x800cc2c8` bit 31), B has the cancel on the run button too; TYPE C turns to the enemy
by itself, and the left shoulder button to the next one (`0x800425a8`, 12 ticks at `0xd8`). The PS1
starts with TYPE A and keeps the settings in every save game.

**DS port:** `options.c` with `tools/config2ds.py` (`menu/config*.bin`; the pad's picture is a DS),
buttons and touch, `tests/options_host.c`. The settings are in a file of their own, `re2ds.cfg`,
written as safely as the saves (`settings_write`), so old saves load as before. Offered are TYPE A
and C, and C is the start, as the port always aimed (one constant in save.c). The music volume
covers the movies' sound as well, the effects' not the voices.

## 9. Item use, reloading, effects of a shot

**Messages** (November 2026): the PS1 writes them over the picture in the font of
`COMMON/DATA/TEX.TIM` (first texture page: an 8 × 8 font in ASCII order at y 0 / 8 / 16, and
the message font in 14 × 14 cells from y 28, 18 to a row: `.` `(` `)` … `0`–`9`, `A`–`Z`,
`a`–`z`, then kana). **DS:** `tools/font2ds.py` → `menu/font.bin`; `msgtop.c` draws the page
over the bottom of the picture (sprites, OAM 2–9), white with a
shadow, item names and the chosen answer green.

**Poison** (observed, November 2026): an effect with bit 8 of its byte 30 that hits a
player (`0x8001fae8`: the spiders' spit; two more places, `0x8002181c`, `0x80023500`) sets
`0x800c7a0c` = 5400 and the counter `0x800c7a0e` = 30. Nothing counts `0x800c7a0c` down:
while it is not 0 Leon's routine (`0x80039294`) takes the counter down every frame and at 0
one HP - never the last - and starts it at 30 again; he walks as in Caution (`obj+0x151` =
1, `0x8003979c`) and the status screen says
Poison (`0x80064a28`, before Fine / Caution / Danger). The blue herb and its mixes, `plc_heal`
(`0x83`: full HP too) and `poison_clr` (`0x87`) end it; `poison_ck` (`0x86`) asks. **DS:**
`player.poison`, `poison_tick`, `game_player_poison` (the spiders); save version 6. The tint in
Leon's routine (`0x8009c371`, up to 64) is only for character `0x0D` (`0x80039174`: Tofu, who also
reddens with his wounds): a poisoned Leon has none.

**Shots of the handguns** (December 2026): the Browning (`0x03`, `0x80040ca4`) has the VP70's flash
and one keyframe later smoke and the casing. The custom handgun (`0x04`, phase 2 `0x8004502c`) fires
a burst: with the button held another round on keyframes 3 and 6 of its move, otherwise the move
goes on from 10; flag 4:`0x7e` would make it single shots, nothing on disc 1 sets it. The gatling
gun (`0x12`, phase 2 `0x800453d8`) aims straight only: barrels up (move 10, sound `0x0B`), fire
while held (11; hits on two frames of three, 8 each), barrels down (13, sound `0x0C`).
**DS port:** `shot_fx`, `burst_tick`, `gatling_tick`.

See [player-control.md](player-control.md), section 5.

## 10. Room collision, slopes and stairs

Per frame the main loop (`0x80025058`) runs the player routine (`0x80039114`), then
`FUN_80033224(player, 0x8000)`, which tests the room boxes with `FUN_80048964(pos, radius,
1 << obj+0x106, 0x1008000)` unless `obj & 8`:

- A box counts if its quadrant bits (type & 0xF) contain the player's quadrant around the
  collision header's centre (`FUN_80048940`), the circle overlaps it, `id & 0x8000` (player;
  `0x400` enemies), not `id & 0x100`, and its floor bits contain `1 << obj+0x106`.
- Each counted box pushes the player out by its shape (`id & 0xF`, table `0x8009f448`):
  0/9/10/12 as a box (`0x800490a8`); 1–4 (`0x80049378`, `0x800497f0`, `0x80049cb0`,
  `0x8004a15c`) the right triangle in the box's corner (x1 z1), (x0 z1), (x1 z0), (x0 z0)
  with the diagonal as hypotenuse; 5 (`0x8004a60c`) the diamond between the edges'
  midpoints; 6 (`0x8004b3f8`) a circle of diameter w; 7 / 8 (`0x8004b598` / `0x8004b7ec`) a
  stadium: a box along x / z with round ends of diameter d / w (between them the box push);
  11 slope (`0x8004ba54`), 13 `0x8004bea0`. Counts over all rooms: 1–5: 142 boxes, 6: 144,
  7/8: 502.
- **Slope (11)**: height `FUN_8004c060`, 0..1800 over the box from the bottom edge
  ((type >> 4) & 3: 0 x min, 1 x max, 2 z min, 3 z max), y = that − ((type >> 6) & 31) · 1800:
  the field is the top floor, a slope rises one floor. Floor `obj+0x106` = −y / 1800
  (truncated: the lower floor on the way). Off slopes y snaps to −1800 · round(−y / 1800).
- **Stairs (12)** are walls to the push-out. With the same test without push-out
  (`0x80025058`: a point ahead of the player, radius 450, mask `0x8000`) touching one sets
  bit `0x10` in `obj+0x112` and remembers the box (`0x800cf1dc`); in states 0, 1, 2 and 4
  key bit `0x80` (held or pressed) then starts the stairs sequence `FUN_8004bc44`: state 7 (`0x1a` from
  state 4) walks them with `obj & 8` set - no room collision - for
  `−1 − (top − bottom) / 1800` floors, and sets the floor at the end.
- State A (10) is pushing an object: `FUN_80033b10` sets `0x800c77d4 & 0x2000` after 6 frames
  against one that can move (section 4, "Collision, pushing, crates").

**DS port:** slopes rise one floor up to the floor in the type field (rooms 409: 5 and 6;
it used to be taken as the rise). Stairs are walked freely, without the button, from the lowest floor
of their floor bits up to the floor in the type field (`0x8004d770` the bottom, `0x8004d728` the
top; the field alone is not the rise: 116, 304 and 701 have stairs from floor 1 to 4). They are
entered and left at their two ends only, each on its own floor (`stairs_stop`), count only while
their box is on (room 111 folds its stairs up: flag 0) and only for Leon at their height, not under
them (`on_stairs`); off them he is on a whole floor again. Leon's collision on them counts only
boxes on both floors his height at the next step lies between (`player_floors`, `source/main.c`):
the walls beside the stairs are on all their floors, a wall of one floor reaching over the steps is
not (room 103: a floor 2 wall over the top steps). A wall of the lowest floor that fills the room
under the stairs does not count before the bottom step either (`wall_under_stairs`; room 111's
begins 140 before it). Walked on the PC over all 16 stairs, both ways: 31 of 31 come out on the
right floor; 111, 116, 304 and 701 in melonDS too.

The DS measures these shapes (`penetration`: triangles and the diamond as polygons, the
stadiums by the distance to their axis); it used to take 1-5 as whole boxes (invisible walls
in their empty halves, e.g. room 103's walkway) and 7 / 8 as ellipses (corners cut).
The DS blocks a step of Leon that leads into a box deeper than the circle already was (the PS1
pushes out; enemies are pushed out here too: `game_push_out`, enemy-others.md 19): whoever stands in a box may walk out and along it (room 101: the script puts a
zombie into the shop window, box 11, and makes the window solid again; with "not deeper or
equal" it was stuck there). Lines of sight (shots, enemies spotting Leon) ignore a box one end
stands in. Enemies keep off each other (`put_apart`, `crowded`) but not off people (Kendo's body wedged
that zombie in). An enemy is drawn only while it stands in the view area of the shown camera
(PS1 `FUN_80026598` draws Leon and the enemies with the room objects' test `FUN_8002bc00`;
`camera_view_area`): room 101 parks the zombies that break through the shop window at
-32000, where camera 2 looks. Besides, an enemy is hidden when a tall solid wall stands both
between the camera and it and between Leon and it (`camera_occluded`; many cameras look
through outer walls), never behind a box the room script switches (`sca_id_set`: windows,
gates).

**Ledges that are off.** A box to climb up (shape 9) or jump down from (10) counts only with flag
`0x8000`, like every other box: 112's edge on the gallery and 509's box 11 begin without it, and
`sca_id_set` switches them and 306's box 11. Not asked for, A on the gallery of 112 let Leon jump down before the floor broke: no
sound, no planks, and the scene still waited (`box_in_front`, main.c).

**Jumping down** (`pl_move_09`, `0x8003ba78`; a box of shape 10 before Leon, or off a crate): the
room's move 7 up to key 14, then at once 1000 forward and 550 down (`0x8003bb50`; move 8, the fall, is
drawn that much higher), and y grows by 30 × 5, 6, 7 ... a tick. Every tick `FUN_8004c348` tells
what is under him: the highest top at or below his feet of the boxes with flag `0x8000` (not shape 10)
and of the room's objects, else 0; he lands less than 300 above it, on an object he then stands on it
(`0x800c79d8`). Meanwhile the boxes of the floor he is passing push him out. The landing, move 9,
starts on key 4 with the floor's sound + 0; on key 6 follows + 1.
**DS port:** `fall_tick`, `fall_ground`, `ground_under` (main.c).

`sca_id_set` (`0x800528d8`) sets bits 7-15 of a box's flag and leaves its shape (bits 0-3) alone.

## 11. Music (BGM)

**DS timing** (November 2026): the sequencer runs in a calico thread of its own
(`music_thread_main`, priority `MAIN_THREAD_PRIO - 4`, `threadTimerWait` at 60 Hz) behind a
recursive mutex that the game's calls take too. Stepped from the main loop, it started notes in
pairs whenever a pass took two frames and stalled during camera and room loads (catching up
6 frames at most): the music lagged and stuttered. The host tests still step it from
`music_frame`.

Three sequence slots: main (`0x800cf110`, 8 bytes: state, start mode, seq id, ..., volume)
and the two parts of a sub piece (`0x800cf118`, `0x800cf120`).

- **Room table** (`0x800cc2cc`, two bytes per room, saved): main byte bits 0-5 = `MAINxx`,
  bits 6-7 = start mode; sub byte bits 0-5 = `SUB_xx`, bit 6 / bit 7 = start mode of its
  first / second sequence; `0xFF` = none. At room entry (`FUN_80055ed8`) a new piece is
  loaded paused (`FUN_80056410`: `SsSeqPlay(seq, PAUSE, 1)`); `FUN_8005631c` then starts each
  slot whose mode is 0. A mode other than 0 waits for the room script's `sce_bgm_control`
  start (gun shop 101: `0x41`, room 204: `0x49`). The same piece goes on across rooms; entered
  with a mode other than 0 it fades out (90 frames). Leaving for another piece fades
  everything out over 90 frames (`FUN_800561a8` → `FUN_80056c20`). The starting table is one of
  five in INIT_TBL.DAT (1772 bytes each: Leon A, Claire A, Leon B, Claire B, the extra modes); Leon's
  B differs from his A in 26 rooms. `bgm_table.bin` has all five, `music_table_reset` picks.
- `SUB_xx.BGM` holds two sequences (the first at offset 0) and one VAB; the last 16 bytes give
  VB, VH, the second sequence, 0 (`FUN_80056828`). 47 of the 141 table entries name one
  (ambience and stingers: 104, 106, 108, 204, 206, 213, ...). The file index tables are
  `0x800a01b8` (MAIN) and `0x800a0238` (SUB), piece n = `MAINnn` / `SUB_nn` (checked by the
  sectors of `0x8009146c`; its size field belongs to the next file).
- Some sub sequences play programs only the main piece's VAB has: `SUB_00` (gun shop 101,
  the fight after the zombies break in) plays programs 5-10, which `MAIN01` holds besides
  its own 0-3; `SUB_00`'s VAB has only a 112-byte program 0. Room 101's script stops the main
  (`sce_bgm_control 0, 2`) and starts sub sequence 1 (`1, 1`) when the zombies come in.
- `sce_bgm_control` (`FUN_8005702c`): bits 28-31 slot (0 main, 1/2 sub), operation 1 start,
  2 stop, 3 resume, 4 pause, 5 fade out (`FUN_800755b8(seq, 0x7f, 0x5a)`, 90 frames); type
  0 = VAB header volume / pan (+0x18 / +0x19), n = program n − 1 (program attribute +0x01 /
  +0x04, any program). Volume and pan are stored minus 1, 0 = unchanged.
- **Pitch** (libsnd `FUN_8007e3e4`): the SPU pitch is `0x1000 · 2^((note − centre +
  shift / 128) / 12)` from the table at `0x800a3a10` (16 steps per semitone, index
  `shift >> 3`): the VAB tone's fine tune `shift` **raises** the pitch. The DS converters had
  it lowering, up to 1.7 semitones off for tones with shift 105-110 (the police station
  pieces 06/07, door and core sounds).
- libsnd applies controller 7 / 10 changes to the notes already sounding; piece 07 swells its
  chords with 246 of them. The police station pieces hold up to 14 notes at once.

**DS port** (`source/music.c`): three sequences (main, sub 1, sub 2) on two banks (MAIN,
SUB), start modes, fade, live volume and pan. **Channels** (November 2026): the music owns DS
channels 0-12 (voice i on channel i, started directly with `soundPreparePcm`), the effects
13-14 and 15 (`sound.c` `sound_channel`; 15 is the voice clips' and the movies', the effects'
while no clip plays; an effect with none free replaces its own that ends first). Before, all
16 were shared through `soundPlaySample`: an effect that found none free took a sounding note
(`music_yield`) - a gap in the music at every step or shot while the music was busy - and its
ARM7 round trip (`soundGetActiveChannels`) let the game's and the music's thread start on the
same channel. A new note takes a free voice, else the quietest one fading out, else the
oldest held one (room 103: 7 held notes and 137 tails cut a minute with 13 voices).
**Loops:** the DS plays the loop point plus the length (SOUNDxPNT + SOUNDxLEN) and repeats from
the loop point; `soundPlaySample` writes the whole size as the length, so every pass of a loop
ran on into the next tone's data (426 of the 683 music tones loop, all with a loop start > 0;
13-38 % of the music's loudness came from such foreign data). Notes are started with the loop
part as the length now. A sample played once counts as over a frame early (and sooner when
bent up), never late. A stop keeps the bank (a start replays from the beginning). A sub
sequence takes a program its own bank lacks from the main bank. `tools/bgm2ds.py --sub` writes
`RMU2` files.
**Timing:** the sequencer steps at 60 Hz on its own thread (priority above the game's). The
thread is woken by `threadTimerWait`, but a wake-up that comes while it waits for the lock or
a sound command is lost (calico: `threadUnblockAllByValue` wakes only waiting threads), so a
clock tick task half a frame ahead counts the frames due and the thread runs them (up to 6).
A room's banks are read before the lock is taken (`music_preload`; with the lock held the
main piece stood still while the next room's sub loaded, 100-400 KB from the card) and only
taken over under it; without memory for both it loads under the lock as before.
**Loudness:** the DS mixer adds up all channels and clips once a side gets more than about
one channel at full volume. The music plays at a master volume of 32 (48 before, 64 at first)
and keeps the summed volume of its channels under 160 (`MIX_LIMIT`): after the frame's new
notes start, every voice is scaled down at once if the sum is over; the gain holds for 60
frames and comes back by 1/256 a frame (it rose 2/256 a frame at once: at 48 the city's piece
pumped by up to 10 dB with every chord). The voices' volumes go out with 11 bits
(`soundChSetVolume` / the start's volume, 0..2047): at the music's level a voice had only
20-40 of the 0..127 steps, and a fading note came to 0 and ended at about −25 dB.
The voice clips duck the music while `voice_playing()` by the clock (it counted main-loop
passes: twice as long at 30 frames a second).
Pitch bends reach as far as the tone says (VAB tone bytes 12 / 13, `pbmin` down and `pbmax`
up, 0 to 12 semitones; `bgm2ds.py` stores them as `pbmin << 4 | pbmax` in the tone's 8th
byte); all were taken as ±2 semitones, so 16 pieces bent wrong (piece 07 by 1, MAIN00 6 / 12,
MAIN08 1-3). A camera cut stops the main loop for a few frames (reading and unpacking the
picture and the masks); `show_camera_view` calls `music_frame` between the steps so the notes
do not bunch up after it.
Voices follow the SPU envelope of their VAB tone (ADSR1/2, written by `bgm2ds.py`): attack,
exponential decay to the sustain level, sustain rising or falling while held (607 tones of the
music fade out on their own: bells, plucks - without it SUB_01's bell in the city rang on like
a siren), release after the note off (up to ~6 s). Step every 2^max(0, shift − 11) samples of
step << max(0, 11 − shift) (psx-spx), summed over 735 samples a frame; a fading voice ends
when its DS volume (0..2047) comes to 0, or below 1/128.

## 12. Main memory and the picture's budget (counted, December 2026)
- The heap is what lies between `__main_bss_end` and `0x023f0000`: 2942 KB. `tools/heap_rooms.py`
  plays the engine's loads and frees with the real file sizes in a model of the C library's
  `malloc`; 72 KB for FAT, NitroFS and libnds in it are an estimate. The fullest rooms: 617
  2546 KB, 40A 2410, 202 2405, 409 2386, 604 and 603 2371, 303 2353, 704 2335, 204 2325, 500 2251.
- The sums always fitted; what failed was a large file in a heap in pieces (604's sounds, 603's
  `em16`, 617's voice and its boss). Hence the order in `load_room`: everything of the old room
  goes first, its sound bank too (what still plays gets up to half a second), then the new room's
  music (`music_room_files`: it may stay for many rooms and would part their memory), then its
  files. What stays for good (`core_fx.bin`, the map's buffers) is loaded before the first room.
  `share_room_set` keeps equal `_rbj*` files once (301: 110 KB). When a file does not fit,
  `asset_alloc` asks `asset_low` (main.c: the map's 112 KB) and tries again.
- libnds asks `malloc` for three blocks of 24-64 bytes per texture, and every room makes its
  textures anew while its files load: they lay in the middle of the free memory and cut it up.
  After six rooms in a row 617 had 1.1 MB free but no place for the 354 KB of `em34`: an empty
  boss room. They now have a place of their own (`source/smallmem.c`, linked in with
  `--wrap=malloc` and `calloc`; most seen: see `SMALL_COUNT`), libnds' lists of them (128-296 bytes) too, and the music's table is read at boot. A test
  that starts in the room itself never shows this: walk through several first.
- A weapon changed in a room has its model and sounds loaded between that room's files, and the same goes
  for another player (Ada, Sherry): they stayed there when the room went, and once 102's zombies were
  mute (257 KB wanted, 1 MB free, the largest piece 235). `held_in_place` (main.c) loads them again at the next door, once the
  old room is gone and before anything of the new one; without a change it does nothing.
- newlib's `malloc` asks for the whole size again above its last free piece, not for what that lacks: 110 KB
  there and 184 KB above, side by side, had no place for 196 (617's sounds). `asset_alloc` gives the
  piece back (`malloc_trim`) and asks once more.
- The hardest walk so far: every room of both discs in random order with another weapon taken in each.
- `tools/room_spawns.py`: which enemies the scripts can put into a room at once.
- `tools/gx_budget.py`: vertices and polygons of the worst view of each room. Over the limit of
  `enemy_draw` (5900 / 1980) only with everybody in one view: 700, 205, 30B; 111's statues alone
  come to 4800 vertices.
- `make clean && make DEBUG_HEAP=1` (`debugtop.c`), over the game's screen: room, heap free,
  largest block (until January 2027 the compiler had dropped the trial `malloc`, and it showed the sum),
  least so far (KB); vertices and polygons now and the most of the room;
  milliseconds of work now, the most, and the longest pass; the last file that failed (also on
  the emulator's debug output, with the reason).

## 13. Disc 2: Claire (SLES-10972, December 2026)
- **What differs.** `COMMON` (but for the stage programs) is the same bytes as on disc 1. Both have the
  same 125 rooms; 21 RDTs are identical, 104 differ (`PL1/RDT/ROOMsss1.RDT`), with the same script
  opcodes. The program is the same one, moved: code by -24 / -28 / +20 / +48 bytes in stretches, the
  data from about `0x80092700` on by -104. `tools/exe_disc2.py` puts 104 bytes back in, so that the
  converters' table addresses hold (pointers inside the tables stay 104 lower). Real differences in the
  code: flag 1:0 set at the start (`0x8002baa0`), file numbers, the enemy table (CDEMD1 at `0x80093cb0`),
  the lighter's flag 3:`0xa2` (not there), the rookie file `0x18` with pages of its own (`0x80065a70`).
- **Files.** `tools/build_claire.sh` converts the disc like Leon's and keeps only the files that differ,
  under Leon's names in `nitrofiles/claire/` (`tools/claire_overlay.py`; an empty file: he has one, she
  has none). `asset_open` (assets.c) looks there first while `asset_claire` is set (`game_of`, main.c:
  before the first file of a new or loaded game). Without the folder NEW GAME does not ask who.
- **Her things** (row 1 of `0x800a12b4`): the Hand Gun (item 3) with 13 rounds, the knife, the lockpick
  (`0x30`) in slot 10. Sherry (row 1 of `0x800a139c`): a spray, item `0x31` in slot 10.
- **The lockpick** opens a locked drawer when there is no Small Key, after the same question, and stays.
- **Types**: 1 Claire (PL01), 3 with the side pack (PL03), 5 / 7 the same two with another picture, 9
  other clothes (PL09), `0x0f` Sherry. Weapon sets PL01Wnn for all the odd ones; with moves in them: 00,
  01, 03, 09-0F, 11, 12.
- **Start**: the same places as Leon's, A in 100, B in 104; music tables 1 and 3; portraits of ST1.TIM.
- **Enemies** in her scripts beyond Leon's: types `0x42`, `0x4b`, and `0x45` (Sherry, 56 spawns) where he
  has `0x41` (Ada).
- **Movies**: all hers (`R408` under the name of his R409), most of them sharing pictures with one of Leon's
  (7, "RMV4").
- **Her weapons** (`weapons[]`, main.c; the shapes of their hits and what the enemies do were there):
  - *Grenade launcher* (9 explosive, `0x0a` flame, `0x0b` acid; start `0x8004154c`, `0x80041930`,
    `0x80041a60`). Key 1 of the shot: effect 2 type `0x0c` out of the hand, moving along the hand's axes;
    nine sends five small ones. Handlers (`run`, roomfx.c): `0x11` leaves the launcher, `0x0f` flies (hits
    1000 above and below itself; ends after 15 ticks, the small ones after 10-12), `0x16` its smoke, `0x2f`
    / `0x30` / `0x31` bursts, `0x1b`-`0x1d`, `0x2e`, `0x32`, `0x40` the flame's fires on the floor, which
    burn (weapon `0x0a` from far). `game_grenade_hits` has the boxes. It is only loaded in the menu
    (`0x80040358`); with the last round gone it stays open (key 8).
  - *Bow gun* (`0x0c`; `0x80042810`, search `0x80042ae8`, flight `0x80042c60`): three rounds and three bolts
    a shot, 800 a tick; for ten ticks each turns to the nearest enemy ahead (within 10000, the outer two
    3000). 20 ticks in a wall, 75 in an enemy. DS: thin untextured rods.
  - *Colt S.A.A.* (`0x0d`; `0x80041be0`): a handgun with its effects on key 2.
  - *Spark Shot* (`0x0e`; `0x80044b7c`): straight only. Its first move is a beam ahead of 19 pieces, or, with
    somebody in its shape, a second round and move 11: lightning to that one's middle (effect 6).
  - *Mixing* (operations 7-10): another kind of rounds changes places with what is loaded (the weapon's
    item is the rounds' - 15); a chemical makes six grenades into flame (`0x24`) or acid (`0x25`) rounds.
  - Left out: a bolt's drops of blood while it sticks, zombies melting from acid (enemy-zombie.md 7).
- **Played as Sherry** (30A / 30D to 305, type `0x0f`): no weapon, 200 health, a body of 250. Rooms 306 and
  405 have her moves in the RBJ set instead of the grown-ups' (climb 133 keys, jump 30, fall 20, land 38;
  `rbj_move_keys`). Climbing she hangs on from key 57 to 86 one time in four (`0x8003b8c8`); the jump ends at
  key 26 (600 ahead, 150 down, speed 3; `0x8003bb84`). Left out: the smaller splashes of her feet.
- **Sherry as the partner**: enemy-others.md 17b.
