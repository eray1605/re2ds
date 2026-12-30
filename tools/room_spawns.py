"""Which enemies a room can hold: walks the converted room scripts (nitrofiles/room) over all their
branches and gives, per room, the sets of enemies that can stand in it at once.

A flag or variable the branches ask for is a choice made once per visit (the same flag asked twice
gives the same answer, `set` changes it); what the walk does not know (positions, items) goes both
ways. Two stages: `arrival` is the init script and the main script's functions 0 and 1 of the first
tick, `later` everything the events can add to it. Used by heap_rooms.py and gx_budget.py.

Usage: python3 -I tools/room_spawns.py [ROOM ...]      (e.g. 303 610; none = all)
"""
import collections
import glob
import os
import struct
import sys

HERE = os.path.dirname(os.path.abspath(__file__))
sys.path.insert(0, HERE)
from rdt2json import SCD_SIZES  # noqa: E402

ROOMS = os.path.join(HERE, "..", "nitrofiles", "room")
PARTNER = 32
VAR_CHANGING = {0, 1, 2, 0x1A, 0x1C, 0x1D}   # the AOT, item, camera and random variables
LIMIT = 20000                               # states of one function before the walk gives up
Spawn = collections.namedtuple("Spawn", "slot type variant voice kill x y z")


class Room:
    def __init__(self, name, folder=ROOMS):
        self.name = name                    # "303"
        d = open(os.path.join(folder, "room%s0.bin" % name.lower()), "rb").read()
        self.data = d
        self.cameras = d[6]
        o_init, n_init, o_exec, n_exec = struct.unpack_from("<4I", d, 28)
        self.init = self.functions(o_init, n_init)
        self.main = self.functions(o_exec, n_exec)
        self.stage = int(name[0])

    def functions(self, at, size):
        if not size:
            return []
        block = self.data[at:at + size]
        n = struct.unpack_from("<H", block)[0] // 2
        starts = struct.unpack_from("<%dH" % n, block)
        return [(block, s) for s in starts]


def rooms(names=None):
    out = []
    for p in sorted(glob.glob(os.path.join(ROOMS, "room???0.bin"))):
        n = os.path.basename(p)[4:7]
        if not names or n in names:
            out.append(Room(n))
    return out


def instructions(code, start):
    """(pos, opcode, bytes) up to the function's end: an evt_end outside every block"""
    pos, end = start, start
    while pos < len(code):
        op = code[pos]
        size = SCD_SIZES.get(op)
        if not size:
            return
        yield pos, op, code[pos:pos + size]
        if op in (6, 7, 13, 15, 17, 19):
            end = max(end, pos + (0 if op == 7 else size) + struct.unpack_from("<H", code, pos + 2)[0])
        if op in (1, 25, 3) and pos >= end:
            return
        pos += size


def u16(b, i):
    return b[i] | b[i + 1] << 8


def s16(b, i):
    v = u16(b, i)
    return v - 65536 if v & 0x8000 else v


COMPARE = {0: lambda a, b: a == b, 1: lambda a, b: a > b, 2: lambda a, b: a >= b, 3: lambda a, b: a < b,
           4: lambda a, b: a <= b, 5: lambda a, b: a != b, 6: lambda a, b: a & b != 0}


def fits(limits):
    values = {v + d for _, v, _ in limits for d in (-1, 0, 1)} | {0}
    return any(all(COMPARE.get(op, lambda a, b: True)(x, v) == want for op, v, want in limits) for x in values)


class Walk:
    """One room's scripts. A state is (flags and variables known so far, spawned enemies, events started)"""

    def __init__(self, room):
        self.room = room
        self.blocks = {"init": room.init, "main": room.main}
        self.memo = {}
        self.given_up = False
        self.tested = set()     # flags asked around something of interest
        for _ in range(3):      # what a skipped block sets may matter
            self.memo.clear()
            before = len(self.tested)
            for b in self.blocks:
                for n in range(len(self.blocks[b])):
                    self.interesting(b, n)
            if len(self.tested) == before:
                break

    def interesting(self, b, n, stack=()):
        """Does function n spawn anything, by itself or by what it calls or starts?"""
        if n >= len(self.blocks[b]) or (b, n) in stack:
            return False
        if (b, n) not in self.memo:
            code, start = self.blocks[b][n]
            hit = False
            for pos, op, ins in instructions(code, start):
                hit |= self.op_matters(b, op, ins, stack + ((b, n),))
            self.memo[b, n] = hit
        return self.memo[b, n]

    def op_matters(self, b, op, ins, stack=()):
        if op == 68:
            return True
        if op == 24:
            return self.interesting(b, ins[1], stack)
        if op in (3, 4):
            return self.interesting(b, ins[3], stack)
        if op == 34:
            return (ins[1], ins[2]) in self.tested
        return False

    def range_matters(self, b, code, a, z):
        """anything of interest, or a way out of the function, in [a, z)"""
        pos = a
        while pos < z:
            op, size = code[pos], SCD_SIZES.get(code[pos], 0)
            if not size:
                return True
            if op in (1, 25, 26, 23) or self.op_matters(b, op, code[pos:pos + size]):
                return True
            pos += size
        return False

    # env: frozenset of ("f", array, bit, value) and ("v", variable, op, value, holds)
    def run(self, b, n, env, spawned, events, depth=0):
        """All ends of function n: set of (env, spawned, events)"""
        if depth > 8 or n >= len(self.blocks[b]):
            return {(env, spawned, events)}
        code, start = self.blocks[b][n]
        ends, seen = set(), set()
        todo = [(start, env, spawned, events, ())]
        while todo:
            state = todo.pop()
            if state in seen:
                continue
            seen.add(state)
            if len(seen) > LIMIT:
                self.given_up = True
                break
            pos, env, spawned, events, blocks = state
            while blocks and pos >= blocks[-1][1]:
                blocks = blocks[:-1]
            if pos >= len(code):
                ends.add((env, spawned, events))
                continue
            op = code[pos]
            size = SCD_SIZES.get(op, 0)
            ins = code[pos:pos + size]
            nxt = pos + size
            if not size or op in (1, 25):
                ends.add((env, spawned, events))
                continue
            if op == 6:
                end = nxt + u16(ins, 2)
                join = end
                if end >= 4 and code[end - 4] == 7 and end - 4 > pos:
                    join = end - 4 + u16(code, end - 2)
                if not self.range_matters(b, code, nxt, join):
                    env = self.forget(code, nxt, join, env)
                    todo.append((join, env, spawned, events, blocks))
                    continue
                blocks += ((6, end),)
            elif op in (13, 17, 15, 19):
                end = nxt + u16(ins, 2)
                if not self.range_matters(b, code, nxt, end):
                    env = self.forget(code, nxt, end, env)
                    todo.append((end, env, spawned, events, blocks))
                    continue
                if op == 19: # each case, or none
                    p, values = nxt, []
                    while p < end and code[p] in (20, 21):
                        if code[p] == 21:
                            e = env
                            for v in values:
                                e = e and self.compare(e, ins[1], 0, v, False)
                            if e is not None:
                                todo.append((p + 2, e, spawned, events, blocks + ((19, end),)))
                            break
                        v = s16(code, p + 4)
                        e = self.compare(env, ins[1], 0, v, True)
                        if e is not None:
                            todo.append((p + 6, e, spawned, events, blocks + ((19, end),)))
                        values.append(v)
                        p += 6 + u16(code, p + 2)
                    else:
                        todo.append((end, env, spawned, events, blocks))
                    continue
                blocks += ((op, end),)
            elif op == 7:
                todo.append((pos + u16(ins, 2), env, spawned, events, blocks))
                continue
            elif op == 23:
                target = pos + s16(ins, 4)
                todo.append((max(target, nxt) if target <= pos else target, env, spawned, events, ()))
                continue
            elif op == 26: # break
                k = len(blocks) - 1
                while k >= 0 and blocks[k][0] == 6:
                    k -= 1
                if k >= 0:
                    todo.append((blocks[k][1], env, spawned, events, blocks[:k]))
                    continue
            elif op == 24:
                if self.interesting(b, ins[1]):
                    for e in self.run(b, ins[1], env, spawned, events, depth + 1):
                        todo.append((nxt,) + e + (blocks,))
                    continue
            elif op == 4:
                if self.interesting(b, ins[3]):
                    events = events | {(b, ins[3])}
            elif op == 3:
                if self.interesting(b, ins[3]):
                    events = events | {(b, ins[3])}
                ends.add((env, spawned, events))
                continue
            elif op == 33 or op in (35, 57, 62, 79, 80, 94, 133):
                end = blocks[-1][1] if blocks else nxt
                for want in (True, False):
                    if op == 33:
                        e = self.flag(env, ins[1], ins[2], ins[3] if want else 1 - ins[3])
                    elif op == 35 and ins[2] not in VAR_CHANGING:
                        e = self.compare(env, ins[2], ins[3], s16(ins, 4), want)
                    else:
                        e = env
                    if e is not None:
                        todo.append((nxt if want else end, e, spawned, events, blocks if want else blocks[:-1]))
                continue
            elif op == 34:
                key = ("f", ins[1], ins[2])
                env = frozenset(e for e in env if e[:3] != key)
                if ins[3] != 7:
                    env = env | {key + (ins[3],)}
            elif op in (36, 37, 38, 39):
                v = {36: 1, 37: 1, 38: 3, 39: 2}[op]
                env = frozenset(e for e in env if not (e[0] == "v" and e[1] == ins[v]))
                if op == 36:
                    env = env | {("v", ins[1], 0, s16(ins, 2), True)}
            elif op == 68:
                slot = PARTNER if ins[2] == 0xFF else ins[2]
                new = Spawn(slot, ins[3], u16(ins, 4), ins[7], ins[9], s16(ins, 10), s16(ins, 12), s16(ins, 14))
                for want in (True, False) if ins[9] != 0xFF else (True,):
                    if ins[9] != 0xFF: # the flag of one killed before
                        array = 7 if self.room.stage > 3 else 6
                        e = self.flag(env, array, ins[9], 0 if want else 1)
                        if e is None:
                            continue
                    else:
                        e = env
                    s = frozenset(x for x in spawned if x.slot != slot) | {new} if want else spawned
                    todo.append((nxt, e, s, events, blocks))
                continue
            todo.append((nxt, env, spawned, events, blocks))
        return ends

    def forget(self, code, a, z, env):
        """a block not walked: what it sets is unknown from here on"""
        pos, gone = a, set()
        while pos < z:
            op, size = code[pos], SCD_SIZES.get(code[pos], 0)
            if not size:
                break
            if op == 34:
                gone.add(("f", code[pos + 1], code[pos + 2]))
            elif op in (36, 37, 38, 39):
                gone.add(("v", code[pos + {36: 1, 37: 1, 38: 3, 39: 2}[op]]))
            pos += size
        return frozenset(e for e in env if e[:3] not in gone and e[:2] not in gone) if gone else env

    def flag(self, env, array, bit, value):
        self.tested.add((array, bit))
        for e in env:
            if e[:3] == ("f", array, bit):
                return env if e[3] == value else None
        return env | {("f", array, bit, value)}

    @staticmethod
    def compare(env, var, op, value, want):
        limits = [e[2:] for e in env if e[0] == "v" and e[1] == var] + [(op, value, want)]
        return env | {("v", var, op, value, want)} if fits(limits) else None

    def arrival(self):
        """[(env, spawned)] once the init script and the first tick are over"""
        none = frozenset()
        states = {(none, none, none)}
        if self.interesting("init", 0):
            states = self.run("init", 0, none, none, none)
        for n in (0, 1):
            if self.interesting("main", n):
                states = {e for s in states for e in self.run("main", n, *s)}
        for _ in range(8): # events started at once
            out = set()
            for env, spawned, events in states:
                if not events:
                    out.add((env, spawned, events))
                    continue
                (b, n), rest = next(iter(events)), frozenset(list(events)[1:])
                out |= self.run(b, n, env, spawned, rest)
            if out == states:
                break
            states = out
        self.states = states
        return {(e, s) for e, s, _ in states}

    def events(self):
        """The main script's functions that can start after the arrival: 1 (every tick), those of the
        event areas (type 5, 0x8004e128) and what they start"""
        roots, seen = {1}, set()
        for b in self.blocks:
            for code, start in self.blocks[b]:
                for _, op, ins in instructions(code, start):
                    at = {44: 14, 70: 4, 103: 22}.get(op)
                    if at and ins[2] == 5:
                        roots.add(ins[at + 3])
        while roots - seen:
            n = min(roots - seen)
            seen.add(n)
            calls, done = [n], set()
            while calls:
                c = calls.pop()
                if c in done or c >= len(self.blocks["main"]):
                    continue
                done.add(c)
                for _, op, ins in instructions(*self.blocks["main"][c]):
                    if op in (3, 4):
                        roots.add(ins[3])
                    elif op == 24:
                        calls.append(ins[1])
        return seen

    def later(self, env):
        """Every enemy an event of the room can add for a visit that began with env: the flags the
        room's own scripts change, and the kill flags, may be anything by then"""
        changed, varied = set(), set()
        for b in self.blocks:
            for code, start in self.blocks[b]:
                for _, op, ins in instructions(code, start):
                    if op == 34:
                        changed.add((ins[1], ins[2]))
                    elif op in (36, 37, 38, 39):
                        varied.add(ins[{36: 1, 37: 1, 38: 3, 39: 2}[op]])
        kept = frozenset(e for e in env if (e[0] == "f" and e[1:3] not in changed and e[1] not in (6, 7)) or
                         (e[0] == "v" and e[1] not in varied))
        found = set()
        for n in self.events():
            if self.interesting("main", n):
                for _, spawned, _ in self.run("main", n, kept, frozenset(), frozenset()):
                    found |= spawned
        return found


def visits(room):
    """{arrival enemies: later enemies} for each different arrival, only the richest later set"""
    w = Walk(room)
    out = {}
    for env, spawned in w.arrival():
        out.setdefault(spawned, set()).add(env)
    result = {}
    cache = {}
    for spawned, envs in out.items():
        late = set()
        for env in envs:
            if env not in cache:
                cache[env] = w.later(env)
            late |= cache[env]
        result[spawned] = frozenset(late)
    return result, w.given_up


def main():
    for r in rooms(set(sys.argv[1:])):
        v, given_up = visits(r)
        if not any(v) and not any(v.values()):
            continue
        arrive = {frozenset(s.type for s in k) for k in v}
        both = {frozenset(s.type for s in k | l) for k, l in v.items()}
        top = [t for t in both if not any(t < o for o in both)]
        print("%s  %d arrivals, at most %d enemies  types at the door: %s  over the visit: %s%s" % (
            r.name, len(v), max(len(k) for k in v),
            " | ".join(" ".join("%02x" % x for x in sorted(t)) or "-"
                       for t in sorted((t for t in arrive if not any(t < o for o in arrive)), key=sorted)),
            " | ".join(" ".join("%02x" % x for x in sorted(t)) or "-" for t in sorted(top, key=sorted)),
            "  (walk given up)" if given_up else ""))
        if max(len(t) for t in both) > 4:
            print("    more than four types")


if __name__ == "__main__":
    main()
