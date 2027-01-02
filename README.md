# re2ds – Resident Evil 2 (PS1) on the Nintendo DS

re2ds is a native Nintendo DS engine for **Resident Evil 2** (PS1, PAL disc 1, Leon,
SLES-00972). It is not an emulator: converters turn the data of *your own* disc into DS
formats, and a C engine (devkitARM + libnds) plays them with the game's original rules,
reverse engineered from the PS1 executable.

![re2ds running on a Nintendo DSi XL: Leon in the alley behind the gun shop, an earlier version with the game on the upper screen](docs/images/dsi-xl.jpg)

*Running on real hardware (Nintendo DSi XL).*

> **No game data is included, and none may be shared.** Everything under `build/` and
> `nitrofiles/` and the ROM `re2ds.nds` contain Capcom's data: they are generated locally
> from your own disc, are ignored by git, and must never be committed or distributed.

## Status

Playable from the opening movie through Leon's disc 1 rooms:

- **World:** all 125 rooms of disc 1 – pre-rendered backgrounds with depth masks, camera
  switches, collision, floors / stairs / slopes, doors with their 3D door animations, locks
  and keys, room objects (items lying around, gates), lockers and drawers that open.
- **Leon:** tank controls, walk / run / turn with the original turn rates and health
  animations, pose blending, climbing / jumping down, aiming with auto-aim (standing enemies
  before those on the ground), firing with muzzle flash and casings, reloading, the empty
  click, the knife, turning his head, being poisoned; the special weapons.
- **Enemies:** every type the rooms of disc 1 use, after the PS1's own code: zombies, dogs,
  crows, lickers, spiders, Ivy, moth, cockroaches, the alligator, Mr X and all forms of G;
  the partner (Ada) and the people moved by the room scripts.
- **Scenarios:** Leon A and Leon B, NORMAL and EASY, the parts played as Ada; The 4th Survivor
  (HUNK, To-fu) once earned.
- **Scripts:** a SCD bytecode interpreter covering every opcode used on disc 1: flags,
  threads, AOTs, items, messages, cutscenes (`plc_*`), camera cuts, voices, effects.
- **Two screens:** the map always on the upper one, over a ground in the colour of the condition
  (green, yellow, red, violet when poisoned) that beats with the heart, as in RE: Deadly Silence,
  with a small live arrow for where the player is and looks;
  under it the portrait, the ECG, the weapon in hand and its rounds. The game is on the lower one.
- **Status screen** (START, over the game, with touch): inventory, equip, check with the item pictures,
  combine (loading weapons, mixing herbs), the item box, the files, menu sounds.
- **Title and options:** LOAD GAME / NEW GAME / OPTION; control type, stereo or mono, volumes.
- **Ending:** movie, results with the rank, the special weapons as a reward, and the clear data
  to go on with Leon's other scenario.
- **Sound:** sound effects per room, footsteps, music (the PS1 sequences on a DS sequencer),
  voice clips (XA) for all stages, the opening movies with sound.
- **Effects:** blood, muzzle fire, smoke, fires, glass shards (the PS1's ESP sprites with
  their real palettes).
- **Death:** the PS1's death sequence (white flash, circling camera, YOU DIED).
- **Saving:** at the typewriters with an ink ribbon, 12 slots in `re2ds.sav` on the SD card;
  the options in `re2ds.cfg` beside it.

Much of this is tested on the PC only and not yet played through; [docs/CHECKLIST.md](docs/CHECKLIST.md)
lists what is missing or to be checked. Claire (disc 2)
can be chosen at NEW GAME once her disc is converted, but she is only begun: see
[ROADMAP.md](ROADMAP.md).

## Repository layout

| Path | Contents |
|------|----------|
| `source/` | the DS engine (C). `formats.h` describes every DS data format. |
| `tools/` | converters (Python 3, two small C tools) from the PS1 disc to `nitrofiles/` |
| `tools/research/` | reverse engineering helpers: the EXE as an ELF for Ghidra/REA, symbol lists |
| `tests/` | host tests that run the engine's script / enemy / cutscene code on a PC |
| `docs/` | analysis notes of the original engine (addresses, tables, behaviour) |
| `Makefile` | devkitPro ARM9 build with NitroFS |
| `start.command` | builds the ROM and starts it in melonDS (macOS) |
| `tools/setup_wsl.sh` | installs everything on Ubuntu / WSL (packages, devkitPro or its Docker image) |

Main engine modules:

| File | Role |
|------|------|
| `main.c` | game loop, rooms, cameras, Leon, rendering, weapons, death sequence |
| `script.c` | the room script interpreter (SCD), flags, AOTs, inventory |
| `enemy.c` | the enemies' tick: who is in the room, what happens to all of them |
| `enemies/` | one file per enemy (`dog.c`, `licker.c`, ...) and per thing they share (`move.c`, `grab.c`, `hit.c`, ...); `kinds.c` lists them |
| `plc.c` | characters moved by the scripts (cutscenes) |
| `door.c` | door animations (DO2 programs) |
| `menu.c` | the status screen and the other menus on the lower screen, subtitles on the upper one |
| `options.c` | the options menu |
| `ending.c` | the ending: results, rank, rewards |
| `effect.c`, `roomfx.c` | blood and casings; ESP effects of the core and the rooms |
| `sound.c`, `music.c` | sound banks, voices, the music sequencer |
| `movie.c` | movie player (FMV) |
| `save.c` | save games and settings on the SD card |
| `assets.c`, `subs.c` | file loading from NitroFS; the subtitles |

## Building

New to the project? [docs/how-re2ds-works.md](docs/how-re2ds-works.md) explains in plain
language how the disc image becomes a DS ROM.

The game data is not in this repository: you convert it from **your own disc 1** (PAL,
SLES-00972) and build the ROM on your computer. Never share the ROM – it contains Capcom's
data.

The steps are always the same:

1. install the tools (once),
2. extract your disc image,
3. convert the game data (once, a few minutes),
4. build the ROM with `make`,
5. play it in melonDS.

You need a `.bin/.cue` dump of disc 1; only the `.bin` of **Track 1** is used.

### Windows

Everything runs in **Ubuntu inside Windows (WSL)**. Only melonDS runs as a normal Windows
program.

**1. Install WSL and Ubuntu (once).** Open PowerShell as administrator (right-click the Start
button → *Terminal (Admin)*), run `wsl --install` and restart Windows. Then press the Windows
key and type *Ubuntu* to open it. The first start asks for a new Linux user name and password
(they do not have to match your Windows ones). If Ubuntu does not show up, run
`wsl --install -d Ubuntu` in PowerShell.

**2. Get re2ds and install the tools (once).** In the Ubuntu window:

```bash
cd ~
git clone https://github.com/eray1605/re2ds.git
cd re2ds
tools/setup_wsl.sh
```

The script asks for your Linux password and installs everything (compiler, Python, FFmpeg,
devkitPro). If devkitpro.org is blocked for your network (`403 Forbidden`), it uses
devkitPro's Docker image instead – nothing to do for you.

> **All following commands are typed in the Ubuntu window, in the `re2ds` folder.** In a new
> Ubuntu window go there first with `cd ~/re2ds`.

**3. Extract your disc.** You do **not** change into the folder of your `.bin` – stay in
`re2ds` and type the full path of the file. In Ubuntu, `C:\` is `/mnt/c/` and `\` becomes
`/`. Example for a file in your *Downloads* folder (put your Windows user name instead of
`YourName`; keep the quotes, the name has spaces):

```bash
python3 -I tools/extract_psx_iso.py "/mnt/c/Users/YourName/Downloads/Resident Evil 2 (Europe) (Disc 1) (Track 1).bin" build/disc1
```

Tips: `ls /mnt/c/Users/` shows the Windows user names, and the **Tab** key completes a path
while you type it.

**4. Convert the game data** (a few minutes; fills `nitrofiles/`, about 380 MB):

```bash
tools/build_assets.sh build/disc1
```

Claire, if you have disc 2 as well (about 110 MB more; without it the game is Leon's alone):

```bash
python3 -I tools/extract_psx_iso.py "/mnt/c/Users/YourName/Downloads/Resident Evil 2 (Europe) (Disc 2) (Track 1).bin" build/disc2
tools/build_claire.sh build/disc2
```

**5. Build the ROM:**

```bash
make
```

This makes `re2ds.nds`. If the script set up Docker: after restarting Windows run
`sudo service docker start` once before `make`.

**6. Play.** Open `re2ds.nds` in melonDS for Windows (<https://melonds.kuribo64.net/>).
Windows can open the Ubuntu folder directly – this shows it in the Explorer, where you can
drag `re2ds.nds` onto melonDS:

```bash
explorer.exe .
```

Or copy it to your desktop. Put your Windows user name instead of `YourName` (`ls /mnt/c/Users/`
lists them); if there is no `Desktop` folder, your desktop lies in OneDrive
(`/mnt/c/Users/YourName/OneDrive/Desktop/`):

```bash
cp re2ds.nds /mnt/c/Users/YourName/Desktop/
```

For saving see [Saving](#saving); if the game does not start, see
[If it does not start](#if-it-does-not-start).

### macOS and Linux

Install the tools once:

- **macOS:** devkitPro's installer (<https://devkitpro.org/wiki/Getting_Started>, then
  `sudo dkp-pacman -S nds-dev`), and `brew install python ffmpeg`.
- **Ubuntu / Debian:** `tools/setup_wsl.sh` works there as well.
- Elsewhere: devkitPro with `nds-dev`, Python 3, FFmpeg with its libraries (`libavcodec`,
  `libavutil`, `libswscale`), a C compiler and `pkg-config`.

Then, in the `re2ds` folder:

```bash
python3 -I tools/extract_psx_iso.py "path/to/Resident Evil 2 (Europe) (Disc 1) (Track 1).bin" build/disc1
tools/build_assets.sh build/disc1
make
./start.command      # macOS: builds if needed and starts melonDS
```

### Subtitles (optional)

The English disc has no text for what is spoken. `tools/build_assets.sh` can make subtitles
for the cutscene voices and the movies with speech recognition
([whisper.cpp](https://github.com/ggml-org/whisper.cpp)) from your own disc's audio; they
are shown on the upper screen, under the map. Without whisper the step is skipped.

```bash
brew install whisper-cpp            # Linux: build whisper.cpp, put whisper-cli on the PATH
mkdir -p ~/.cache/whisper-cpp
curl -L -o ~/.cache/whisper-cpp/ggml-small.en.bin \
  https://huggingface.co/ggerganov/whisper.cpp/resolve/main/ggml-small.en.bin
```

The first run takes a while (results are cached in `build/subs_work`). `WHISPER_CLI` and
`WHISPER_MODEL` choose another program or model.

### After updating the code

```bash
git pull
tools/build_assets.sh build/disc1   # only when the release notes say the data changed
make
```

`make` finds devkitPro in `/opt/devkitpro` (or where `DEVKITARM` points) and otherwise builds
in devkitPro's Docker image `devkitpro/devkitarm`. Single rooms can be converted again with
`tools/convert_room.sh build/disc1 ROOM1010`. Files with Form 2 sectors (XA voices, the
audio of the movies) are extracted as raw sectors with a `.raw2352` suffix; the converters
need them like that.

## Controls

| Button | Action |
|--------|--------|
| D-pad | walk / turn (up = forward, down = backward) |
| B | run (hold with up) |
| A | action: doors, items, examine; fire while aiming |
| R | aim (hold); up / down aims high / low |
| L while aiming | control TYPE C: turns to the next enemy |
| B during a door | skips the door animation |
| SELECT | the options |
| START | opens and closes the inventory (pauses the game); skips a movie |
| Y | the map: the next floor you have been to |
| touch | select in the inventory, the other menus and questions; tap the digits of the safe, push the switches of the power panel |
| L in the inventory | the documents (files) found so far |
| A / B while reading a document | next page / close (left: page back) |

Debug:

| Button | Action |
|--------|--------|
| hold SELECT while the game boots | leaves out the title movie and the opening (NEW GAME) |
| L + A at a door | opens any lock |
| L + A at a typewriter | saves without an ink ribbon |

In melonDS's default keyboard mapping START is Enter and SELECT is Backspace (check
*Config → Input and hotkeys*).

## Saving

Saving needs an SD card: on a flashcart or a DSi it is the card the ROM runs from
(`re2ds.sav` next to it). In melonDS it is a virtual card:

1. *Config → Emu settings → DLDI*: tick **Enable DLDI (for homebrew)**, set the SD card
   image size to **1 GB** and tick **Sync SD to folder** with an empty folder, e.g.
   `Documents/re2ds-sd`.
2. Copy `re2ds.nds` into that folder after every build (melonDS closed). With DLDI on, the
   game reads its data from that copy. On macOS `start.command` does this by itself
   (folder `~/Documents/re2ds-sd`, or set `RE2DS_SD`); on Windows (your Windows user name
   instead of `YourName`, see step 6): `cp re2ds.nds /mnt/c/Users/YourName/Documents/re2ds-sd/`.

The save file `re2ds.sav` then appears in that folder. (A 512 MB image is too small: melonDS
keeps the ROM there padded to 512 MB.)

## If it does not start

- **Emulator:** use melonDS. Other emulators (DeSmuME, NO$GBA, DraStic) are not tested; the
  ROM is about 390 MB and reads its data from the cartridge while it plays.
- **Real hardware:** a DSi or 3DS with TWiLight Menu++, or a DS flashcart, from an SD card with
  room for the whole ROM (tested on a DSi XL). Start it from the menu like any other `.nds`.
- **`ERROR: NitroFS init failed`** – the game cannot read its data. In melonDS with DLDI on
  (see [Saving](#saving)) the game reads it from the copy in the SD folder, so copy the new
  `re2ds.nds` there (melonDS closed). *Step 4* means the `re2ds.nds` there is from another
  build. On a flashcart the game also finds a ROM in a folder up to two levels down.
- **A white or black screen** after a code update: convert the data again
  (`tools/build_assets.sh build/disc1`) and run `make`; an old `nitrofiles/` may not fit a newer
  engine.

When you open an issue, write which emulator or console you use and what the screens show.

## Tests

The host tests compile the engine's platform-independent parts for the PC:

```bash
# every room's scripts with stubbed engine hooks; reports unknown opcodes
cc -O1 -g -fsanitize=undefined -Isource tests/script_host.c -o build/script_host
build/script_host nitrofiles/room/room[0-9][0-9a-f][0-9a-f]0.bin

# zombies against a scripted player
cc -Itests/stubs -Isource tests/enemy_host.c source/script.c source/enemy.c source/enemies/*.c source/plc.c -o build/enemy_host -lm
build/enemy_host

# a room event with Leon and the enemies moved by the script (here: Kendo in room 101)
cc -Itests/stubs -Isource tests/cutscene_host.c source/script.c source/enemy.c source/enemies/*.c source/plc.c -o build/cutscene_host -lm
build/cutscene_host nitro:/room/room1010.bin 0x16 1200
```

The safe and the power panel, answered with pen and pad: `tests/puzzle_host.c`. The others (`save_host.c`, `options_host.c`, `ending_host.c`, `player_host.c`, `music_host.c`, …) have
their build line at the top of the file.

`tools/scd_disasm.py ROOM1010.RDT` disassembles a room's scripts; `--check` validates the jump
targets of all block opcodes over all rooms.

## How the original works

The engine follows the PS1 code wherever it has been analysed; source comments name the
PS1 functions and tables they reproduce (`FUN_8003ed74`, `0x8009f560`, …). The notes in
[docs/](docs/) collect what is known:

- [how-re2ds-works.md](docs/how-re2ds-works.md) – start here: the whole pipeline from the disc
  image to the ROM in plain language, what REA / Ghidra do, what each converter does
- [selber-programmieren.md](docs/selber-programmieren.md) – (German) a step-by-step guide to
  working on re2ds yourself: C basics, building, host tests, room scripts, reading the PS1
  code in Ghidra, worked examples, git workflow
- [player-control.md](docs/player-control.md) – input, the player state machine, turning,
  aiming, firing, reloading
- [enemy-zombie.md](docs/enemy-zombie.md) – the zombie AI
- [enemy-others.md](docs/enemy-others.md) – all other enemies, the partner, the enemy load table
- [damage.md](docs/damage.md) – hit checks, damage tables, hit reactions, head shots
- [engine-notes.md](docs/engine-notes.md) – scripts, cutscenes, voices, room objects, effects,
  item pictures, movies, the death sequence, the ending, the options

To look at the code yourself, wrap the executable as an ELF (optionally with an overlay such as
the zombie code or `DIEDEMO.BIN`) and open it in Ghidra:

```bash
python3 -I tools/research/psxexe_to_elf.py build/disc1/SLES_009.72 sles.elf tools/research/re2_symbols.txt
```

### Conventions

- World coordinates are RE2 game units, used directly as DS 20.12 fixed point
  (4096 units = 1.0); −Y is up.
- Angles: RE2 uses 4096 per turn, the DS engine 32768 (× 8).
- Models face +X; the model matrix is `T(pos) · Ry(dir)`, bones `M_parent · T(pos) · Rx · Ry · Rz`.
- The PAL game logic runs at 25 Hz (`VSync(2)` at 50 Hz); the DS engine steps the game logic
  at that rate and turns per DS frame scaled to it.
- Camera: `lookAt(from, to)` with up = −Y, projected onto 320 × 240 at distance
  `RID.distance >> 7`, scaled by 0.8 for 256 × 192.

## Contributing

- Keep the engine faithful to the original: when something is ported, say in a comment which
  PS1 function or table it comes from, and mark guesses as such.
- Write code and comments in English and match the style of the surrounding code.
- Run the host tests before sending changes; they need your own converted data.
- Never commit anything generated from the disc (`build/`, `nitrofiles/`, `*.nds`).

Built on the file format work of [OpenBiohazard2](https://github.com/OpenBiohazard2/OpenBiohazard2)
(a Go reimplementation of the PC version), whose script opcode table and readers were the
starting point for several converters.
