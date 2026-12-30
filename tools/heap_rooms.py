"""Main memory: what every room of disc 1 needs when it is entered, and what fails if it is too much.

Plays the engine's loads and frees (enter_room, load_room, load_type, music_room, show_camera_view,
use_door, ...) with the sizes of the files in nitrofiles/ in a model of the C library's heap (best
fit, blocks joined again when freed, 32 byte places as asset_load asks for), so that a heap in pieces
counts too. The heap is what the linker map leaves of the 4 MB: from __main_bss_end to 0x023f0000,
where calico's ARM7 part begins. Enemies come from the scripts (room_spawns.py), music from
music/bgm_table.bin and the scripts' sce_bgmtbl_set.

Per room: the worst arrival over every branch of its scripts, then the most a voice clip, a movie or
another camera needs on top. Then a walk through DOORS doors in a row (the heap keeps what the
rooms before left of it) that counts what could not be loaded.

Usage: python3 -I tools/heap_rooms.py [--elf re2ds.elf] [--doors 4000] [--all] [ROOM ...]
"""
import argparse
import bisect
import collections
import functools
import os
import random
import re
import struct
import sys

HERE = os.path.dirname(os.path.abspath(__file__))
sys.path.insert(0, HERE)
import room_spawns  # noqa: E402

NITRO = os.path.join(HERE, "..", "nitrofiles")
SOURCE = os.path.join(HERE, "..", "source")
HEAP_END = 0x023F0000   # calico, ds7_maine: 0x02ff0000 - 0xc00000 on a DS
SKINNED = (0x36, 0x37, 0x41, 0x43)
CHESTS = (0x40, 0x44, 0x46)
PAGE = 512 + 128 * 256
RBJ_SLOTS = 16


@functools.lru_cache(None)
def size(path):
    p = os.path.join(NITRO, path)
    return os.path.getsize(p) if os.path.exists(p) else 0


@functools.lru_cache(None)
def content(path):
    p = os.path.join(NITRO, path)
    return open(p, "rb").read() if os.path.exists(p) else b""


class Heap:
    """newlib's malloc, its large blocks: the smallest free block that is large enough, else the top"""

    def __init__(self, total):
        self.total = total
        self.free_at = {0: total}   # start: length
        self.order = [(total, 0)]
        self.used = {}              # name: (start, length)
        self.peak = self.now = 0
        self.failed = []
        self.spared = 0

    def _drop(self, start):
        n = self.free_at.pop(start)
        self.order.pop(bisect.bisect_left(self.order, (n, start)))
        return n

    def _add(self, start, n):
        self.free_at[start] = n
        bisect.insort(self.order, (n, start))

    def alloc(self, name, n, align=32):
        if not n:
            return False
        assert name not in self.used, name
        n = (n + align - 1) & -align
        want = n + 8 + (align + 16 if align > 8 else 0)
        top = max(self.free_at, default=None)
        pick = None
        for k in range(bisect.bisect_left(self.order, (want, 0)), len(self.order)):
            if self.order[k][1] != top:
                pick = self.order[k][1]
                break
        if pick is None and top is not None and self.free_at[top] >= want:
            pick = top
        if pick is None:
            if "map" in self.used and not name.startswith("map"):   # spare_memory
                self.free("map")
                self.free("map screen")
                self.spared += 1
                return self.alloc(name, n, align)
            self.failed.append((name, n))
            return False
        length = self._drop(pick)
        start = (pick + 8 + align - 1 & -align) - 8     # the data at the aligned place, 8 bytes before it
        if start != pick and start - pick < 16:
            start += align
        end = (start + 8 + n + 7) & -8
        if start > pick:
            self._add(pick, start - pick)
        if end < pick + length:
            self._add(end, pick + length - end)
        self.used[name] = (start, end - start)
        self.now += end - start
        self.peak = max(self.peak, self.now)
        return True

    def free(self, name):
        if name not in self.used:
            return
        start, n = self.used.pop(name)
        self.now -= n
        end = start + n
        if end in self.free_at:
            n += self._drop(end)
        for s in [s for s in self.free_at if s + self.free_at[s] == start]:
            n += self._drop(s)
            start = s
        self._add(start, n)

    def rename(self, old, new):
        if old in self.used:
            self.used[new] = self.used.pop(old)

    def largest(self):
        return self.order[-1][0] if self.order else 0


def scripts(room):
    for b in (room.init, room.main):
        for code, start in b:
            for _, op, ins in room_spawns.instructions(code, start):
                yield op, ins


class Data:
    """What the scripts and tables say about each room, read once"""

    def __init__(self, names=None):
        t = content("music/bgm_table.bin")
        stages = t[0]
        self.first = t[1:1 + stages]
        n = 2 * (t[1 + stages] | t[2 + stages] << 8)
        self.pairs = [t[3 + stages + k * n:3 + stages + (k + 1) * n] for k in range(3)] # A, B, the extra modes
        self.changed = collections.defaultdict(set)
        self.rooms = {r.name: r for r in room_spawns.rooms()}
        self.voices, self.movies = collections.defaultdict(set), collections.defaultdict(set)
        self.doors = collections.defaultdict(set)
        names_c = open(os.path.join(SOURCE, "main.c")).read().split("movie_names[] = {")[1].split("};")[0]
        movies = {int(a): b for a, b in re.findall(r'\[(\d+)\] = "(\w+)"', names_c)}
        for r in self.rooms.values():
            for op, ins in scripts(r):
                if op == 87:
                    self.changed["%x%02x" % (ins[3], ins[2])].add((ins[4] | ins[6], ins[5] | ins[7]))
                elif op == 89:
                    n = ins[2] | ins[3] << 8
                    self.voices[r.name].add("voice/s%d_%02d.bin" % (r.stage, n) if ins[1] == 0 else "voice/c_%02d.bin" % n)
                elif op == 111 and ins[1] in movies:
                    self.movies[r.name].add("movie/%s.bin" % movies[ins[1]])
                elif op in (59, 104):   # x y z dir, stage, room, camera, floor, texture, door
                    at = 14 if op == 59 else 22
                    self.doors[r.name].add(("%x%02x" % (ins[at + 8] + 1, ins[at + 9]), ins[at + 12]))
        self.pairs_e = content("sound/enem_pairs.bin")
        self.visits = {}

    def music(self, room):
        i = self.first[int(room[0]) - 1] + int(room[1:], 16)
        out = {(p[2 * i], p[2 * i + 1]) for p in self.pairs if 2 * i + 1 < len(p)}
        return out | self.changed.get(room, set())

    def arrivals(self, room):
        if room not in self.visits:
            self.visits[room] = room_spawns.visits(self.rooms[room])[0]
        return self.visits[room]

    def bank(self, voices):
        """enemy_sound_set: the pair for the kinds of voice spawned so far (the first two)"""
        kinds = []
        for v in voices:
            if v and v not in kinds:
                kinds.append(v)
        if not kinds:
            return -1
        first, second = kinds[0], kinds[1] if len(kinds) > 1 else 0
        for i in range(self.pairs_e[0]):
            a, b = self.pairs_e[1 + 2 * i], self.pairs_e[2 + 2 * i]
            if (a == first and second in (0, b)) or (b == first and second in (0, a)):
                return i
        return -1


def lz_size(path):
    d = content(path)
    return d[1] | d[2] << 8 | d[3] << 16 if d else 0


class Game:
    """The engine's order of loads and frees"""

    def __init__(self, data, heap_size, weapon=0x08, look="pl0a"):
        self.d, self.h = data, Heap(heap_size)
        self.main = self.sub = None
        self.bank = -1
        self.types, self.weapon, self.look = [], weapon, look
        self.boot()

    def load(self, name, path):
        return self.h.alloc(name, size(path))

    def boot(self):
        h = self.h
        # FAT and NitroFS: the card's cache and the three file buffers (SD_HANDLES x SD_BUFFER); the C
        # library's own, libnds' lists of textures: not counted block by block
        h.alloc("system", 48 * 1024 + 24 * 1024)
        h.alloc("leon", size("model/%s_w%02x.bin" % (self.look, self.weapon)))
        h.alloc("rooms", size("room/index.bin"))
        h.alloc("effect", size("effect/core.bin"))
        h.alloc("items", size("menu/items.bin"))
        pictures = content("menu/pictures.bin")
        h.alloc("picture", struct.unpack_from("<H", pictures, 6)[0] * struct.unpack_from("<H", pictures, 8)[0], 8)
        h.alloc("font", size("menu/font.bin"))
        h.alloc("subs", size("subs/subs.txt") + 1, 8)
        h.alloc("pairs", size("sound/enem_pairs.bin"))
        h.alloc("table", size("music/bgm_table.bin"))
        h.alloc("voices", size("sound/core00.bin"))
        h.alloc("weapon", size("sound/arms%02x.bin" % self.weapon))
        if size("model/%s_skin.bin" % self.look):
            h.alloc("skin", size("model/%s_skin.bin" % self.look))
        self.map()
        self.load("core effects", "effect/core_fx.bin")

    def temp(self, name, n, align=32):
        """a buffer that is freed right away"""
        ok = self.h.alloc(name, n, align)
        self.h.free(name)
        return ok

    def room(self, room, spawns, music, camera=0, door=None):
        h, r = self.h, "room/room%s0" % room
        h.alloc("next", size(r + ".bin"))
        h.free("room")
        h.rename("next", "room")
        for t in list(self.types):
            self.drop_type(t)
        for n in ["above", "enemy sounds", "partner", "door bank", "clip", "rbj", "zones", "objects", "effects",
                  *("rbj %s" % i for i in [*range(RBJ_SLOTS), "p"])]:
            h.free(n)
        self.bank = -1
        if h.spared:                    # map_door
            h.free("map")
            h.free("map screen")
        h.rename("room sounds", "old sounds")
        self.load("room sounds", "sound/room%s0.bin" % room)
        self.load("rbj", r + "_rbj.bin")
        held = {content(r + "_rbj.bin")}
        for i in [*range(RBJ_SLOTS), "p"]:
            path = r + ("_rbj_p.bin" if i == "p" else "_rbj_e%d.bin" % i)
            if size(path):
                self.load("rbj %s" % i, path)
                if content(path) in held:       # share_room_set
                    h.free("rbj %s" % i)
                held.add(content(path))
        self.load("zones", r + "_blk.bin")
        self.load("objects", r + "_obj.bin")
        self.load("effects", r + "_esp.bin")
        self.temp("lights", size(r + "_lit.bin"))
        self.temp("Leon's picture", size("model/%s_tex.bin" % self.look))
        self.temp("empty masks", 65536, 8)
        h.free("old sounds")
        self.music(*music)
        seen = []
        for s in spawns:
            self.spawn(s, seen)
        self.view(room, camera)
        if door is not None:
            self.load("door program", "door/door%02x_prog.bin" % door)
            self.load("door model", "door/door%02x_model.bin" % door)
            self.load("door picture", "door/door%02x_tex.bin" % door)
            self.load("door bank", "sound/door%02x.bin" % door)
            for n in ("door program", "door model", "door picture"):
                h.free(n)
        self.temp("object picture", self.object_size(room), 8)

    @staticmethod
    @functools.lru_cache(None)
    def object_size(room):
        d = content("room/room%s0_obj.bin" % room)
        n = struct.unpack_from("<H", d, 6)[0] if len(d) >= 8 else 0
        return max((struct.unpack_from("<HH", d, 8 + 8 * i) for i in range(n)), key=lambda s: s[0] * s[1], default=(0, 0))[0] ** 2

    def music(self, entry, sub_entry):
        h = self.h
        main = None if entry == 0xFF else entry & 0x3F
        sub = None if sub_entry == 0xFF else sub_entry & 0x3F
        load_main = main is not None and main != self.main
        again = load_main or (main is None and self.main is not None)
        load_sub = sub is not None and (sub != self.sub or again)
        if load_main or load_sub or again:
            h.free("sub music")
            self.sub = None
            if load_main or main is None:
                h.free("main music")
                self.main = None
        if load_main and self.load("main music", "music/main%02x.bin" % main):
            self.main = main
        if load_sub and self.load("sub music", "music/sub_%02x.bin" % sub):
            self.sub = sub
        if sub is None:
            h.free("sub music")
            self.sub = None

    def drop_type(self, t):
        for part in ("", " skin", " morph", " corners", " chest", " chest corners", " Leon's", " shapes"):
            self.h.free("%02x%s" % (t, part))
        self.types.remove(t)

    def spawn(self, s, seen):
        self.load_type(s.type)
        if s.type in (0x2e, 0x39):
            self.load_type(0x2f)    # her vines
        if s.voice:
            seen.append(s.voice)
        bank = self.d.bank(seen)
        if bank != self.bank:
            if self.bank >= 0:
                self.h.free("enemy sounds")
            self.bank = bank
            if bank >= 0:
                self.load("enemy sounds", "sound/enem%02d.bin" % bank)

    def load_type(self, t):
        if t in self.types:
            return
        m, h = "model/em%02x" % t, self.h
        if not self.load("%02x" % t, m + ".bin"):
            return
        self.types.append(t)
        self.temp("sets", size(m + "_sets.bin"))
        if t in SKINNED:
            self.load("%02x skin" % t, m + "_skin.bin")
        if t in (0x36, 0x2b):
            self.load("%02x morph" % t, m + "_morph.bin")
            d = content(m + "_morph.bin")
            if d:
                h.alloc("%02x corners" % t, struct.unpack_from("<4H", d)[3] * 2, 8)
        if t in CHESTS:
            self.load("%02x chest" % t, m + "_chest.bin")
        if t in (0x36, 0x37):
            self.load("%02x Leon's" % t, m + "_leon.bin")
        if t in (0x30, 0x31, 0x33, 0x34):
            self.load("%02x shapes" % t, m + "_shapes.bin")
        self.temp("%02x picture" % t, size(m + "_tex.bin"))

    def view(self, room, cam):
        h = self.h
        h.free("above")
        path = "bg/room%s_cam%02d.bin" % (room, cam)
        h.alloc("picture of the view", size(path) or size("bg/room%s_cam00.bin" % room))
        up = "bg/room%s_cam%02d_up.bin" % (room, cam)
        if size(up):
            self.load("above, packed", up)
            h.alloc("above", 256 * 192)
            h.free("above, packed")
        h.free("masks")
        mask = "mask/room%s_cam%02d.bin" % (room, cam)
        if size(mask):
            self.load("masks, packed", mask)
            h.alloc("masks", lz_size(mask))
            h.free("masks, packed")
        h.free("picture of the view")

    def map(self):
        """the map on the lower screen, once it was looked at"""
        if "map" not in self.h.used:
            self.h.alloc("map", 256 * 256, 8)
            self.h.alloc("map screen", 256 * 192, 8)
            self.temp("map, packed", 24 * 1024, 8)

    def clip(self, path):
        self.h.free("clip")
        self.load("clip", path)

    def movie(self, path):
        d = content(path)
        magic, max_lz = d[:4], movie_lz(d)
        three = magic == MOVIE3
        h = self.h
        h.alloc("movie packed", max_lz, 8)
        h.alloc("movie sound", 32768 * (2 if magic == MOVIE1 else 1))
        if three:
            h.alloc("movie change", TILES // 8 + 256 * 128)
        for n in ("movie packed", "movie sound", "movie change"):
            h.free(n)


MOVIE1 = MOVIE3 = b""
TILES = 0


def movie_lz(d):
    return struct.unpack_from("<I", d, MOVIE_LZ)[0]


MOVIE_LZ = 0


def movie_format():
    """magic numbers and the place of max_lz from movie.c"""
    global MOVIE1, MOVIE3, TILES, MOVIE_LZ
    c = open(os.path.join(SOURCE, "movie.c")).read()
    MOVIE1 = struct.pack("<I", int(re.search(r"#define MOVIE_MAGIC (0x\w+)", c)[1], 16))
    MOVIE3 = struct.pack("<I", int(re.search(r"#define MOVIE_MAGIC3 (0x\w+)", c)[1], 16))
    TILES = 256 * 128 // 64
    at = 0
    head = c[:c.index("} MovieHeader")].rsplit("typedef struct", 1)[1]
    head = re.sub(r"//.*", "", head)
    for typ, names in re.findall(r"(uint\d+_t)\s+([^;]+);", head):
        n = int(typ[4:-2]) // 8
        for name in names.split(","):
            if name.strip() == "max_lz":
                MOVIE_LZ = at
            at += n


def heap_size(elf):
    if not elf:
        return None
    d = open(elf, "rb").read()          # __main_bss_end: the symbol table of a 32 bit ELF
    shoff, = struct.unpack_from("<I", d, 32)
    shsize, shnum = struct.unpack_from("<HH", d, 46)
    sections = [struct.unpack_from("<10I", d, shoff + k * shsize) for k in range(shnum)]
    for s in sections:
        if s[1] != 2:
            continue
        names = sections[s[6]][4]
        for at in range(s[4], s[4] + s[5], 16):
            name, value = struct.unpack_from("<II", d, at)
            if name and d[names + name:names + name + 15] == b"__main_bss_end\0":
                return HEAP_END - value
    raise SystemExit("no __main_bss_end in " + elf)


def weapon_for(room):
    """the largest he can have: the custom shotgun, in the laboratory the flamethrower; his clothes"""
    return (0x10 if int(room[0]) >= 6 else 0x08), ("pl0a" if int(room, 16) >= 0x208 else "leon")


def worst(data, room, total):
    """(peak, resident, what failed, the game) of the worst arrival, plus the worst thing on top"""
    best = None
    pictures = [d for d in {t for _, t in ((x, t) for r in data.doors for x, t in data.doors[r] if x == room)}] or [None]
    door = max(pictures, key=lambda t: 0 if t is None else size("door/door%02x_model.bin" % t) + size("sound/door%02x.bin" % t))
    arrivals = {}
    for s, late in data.arrivals(room).items():
        key = frozenset((x.type, x.voice) for x in s)
        arrivals.setdefault(key, s | frozenset(x for x in late if x.type not in {y.type for y in s}))
    keys = [k for k in arrivals if not any(k < o for o in arrivals)] or [frozenset()]
    music = [m for m in data.music(room)] or [(0xFF, 0xFF)]
    weight = lambda m: (size("music/main%02x.bin" % (m[0] & 63)) if m[0] != 0xFF else 0) + \
        (size("music/sub_%02x.bin" % (m[1] & 63)) if m[1] != 0xFF else 0)
    song = max(music, key=weight)
    cams = range(data.rooms[room].cameras)
    cam = max(cams, key=lambda c: lz_size("mask/room%s_cam%02d.bin" % (room, c)), default=0)
    for k in keys:
        weapon, look = weapon_for(room)
        g = Game(data, 64 << 20, weapon, look)
        g.room(room, sorted(arrivals.get(k, frozenset())), song, cam, door)
        resident = g.h.now
        enter = g.h.peak
        extra = 0
        for path in data.voices[room]:
            extra = max(extra, size(path))
        g.h.peak = 0
        for path in data.movies[room]:
            g.movie(path)
        extra = max(extra, g.h.peak - resident)
        need = max(enter, resident + extra)
        if best is None or need > best[0]:
            best = (need, resident, enter, extra, g, k, song)
    return best


def groups(g):
    """the resident blocks by kind, in KB"""
    kinds = collections.OrderedDict()
    for name, (_, n) in g.h.used.items():
        kind = ("Leon" if name in ("leon", "skin", "voices", "weapon") else "enemies" if re.match(r"[0-9a-f]{2}( |$)", name)
                else "moves" if name.startswith("rbj") else "music" if "music" in name
                else "sounds" if name in ("room sounds", "enemy sounds", "door bank")
                else "effects" if "effects" in name else "objects" if name == "objects"
                else "map" if name.startswith("map") else "room" if name in ("room", "zones", "masks", "above")
                else "fixed")
        kinds[kind] = kinds.get(kind, 0) + n
    return kinds


def walk(data, total, doors, seed=1, spared=None):
    """Doors in a row, a random branch behind each: {(room, what): times}, tightest heap per room"""
    rnd = random.Random(seed)
    lost, room = collections.Counter(), "100"
    least = {}
    g = Game(data, total)
    stay = 0
    everywhere = sorted(data.doors)
    for n in range(doors):
        out = sorted(x for x in data.doors[room] if x[0] in data.rooms)
        stay += 1
        if not out or stay > 25:        # on to another part of the game
            room, door, stay = rnd.choice(everywhere), None, 0
        else:
            room, door = rnd.choice(out)
        weapon, look = weapon_for(room)
        if weapon != g.weapon or look != g.look: # his model with the next weapon beside the old one
            g.weapon, g.look = weapon, look
            g.h.alloc("next", size("model/%s_w%02x.bin" % (look, weapon)))
            g.h.free("leon")
            g.h.rename("next", "leon")
            g.h.free("weapon")
            g.load("weapon", "sound/arms%02x.bin" % weapon)
            g.h.free("skin")
            g.load("skin", "model/%s_skin.bin" % look)
        arrivals = sorted(data.arrivals(room), key=sorted) or [frozenset()]
        spawns = rnd.choice(arrivals)
        late = data.arrivals(room).get(spawns, frozenset())
        music = rnd.choice(sorted(data.music(room)) or [(0xFF, 0xFF)])
        g.h.failed = []
        g.h.peak = 0
        g.room(room, sorted(spawns), music, rnd.randrange(max(1, data.rooms[room].cameras)), door)
        seen = [s.voice for s in sorted(spawns) if s.voice]
        for s in sorted(late):
            g.spawn(s, seen)
        for path in sorted(data.voices[room]):
            g.clip(path)
        for path in sorted(data.movies[room]):
            g.movie(path)
        for cam in range(data.rooms[room].cameras):
            g.view(room, cam)
        g.map()                         # (each room tries again)
        for name, n in g.h.failed:
            lost[room, name] += 1
        least[room] = min(least.get(room, total), total - g.h.peak)
        for name in [x for x in g.h.used if x == "next"]:
            g.h.free(name)
    if spared:
        spared[0] = g.h.spared
    return lost, least


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("--elf", default=os.path.join(HERE, "..", "re2ds.elf"))
    ap.add_argument("--heap", type=int, help="bytes, in place of the ELF's")
    ap.add_argument("--doors", type=int, default=4000)
    ap.add_argument("--all", action="store_true", help="every room, not the ten tightest")
    ap.add_argument("rooms", nargs="*")
    a = ap.parse_args()
    movie_format()
    total = a.heap or heap_size(a.elf)
    data = Data()
    print("heap: %d bytes (%d KB)" % (total, total >> 10))
    table = []
    for room in a.rooms or sorted(data.rooms):
        table.append((worst(data, room, total), room))
    table.sort(key=lambda t: -t[0][0])
    kinds = ["fixed", "map", "Leon", "room", "moves", "objects", "effects", "sounds", "music", "enemies"]
    print("KB    need  left | resident + most on top | " + " ".join("%7s" % k for k in kinds))
    for (need, resident, enter, extra, g, types, song), room in table if a.all or a.rooms else table[:10]:
        k = groups(g)
        print("%s  %5d %5d |    %5d  +%4d        | %s  types %s, music %02x/%02x" % (
            room, need >> 10, (total - need) >> 10, resident >> 10, (need - resident) >> 10,
            " ".join("%7d" % (k.get(x, 0) >> 10) for x in kinds),
            " ".join(sorted({"%02x" % t for t, _ in types})) or "-", song[0], song[1]))
    if a.rooms:
        return
    g_spared = [0]
    lost, least = walk(data, total, a.doors, spared=g_spared)
    print("\n%d doors in a row: %s" % (a.doors, "everything was loaded" if not lost else "NOT loaded:"))
    for (room, name), n in sorted(lost.items(), key=lambda t: -t[1])[:40]:
        print("  %s  %-20s %d times" % (room, name, n))
    print("the map had to go for a file: %d times" % g_spared[0])
    print("least left in the walk (KB): " + ", ".join("%s %d" % (r, n >> 10) for r, n in sorted(least.items(), key=lambda t: t[1])[:12]))


if __name__ == "__main__":
    main()
