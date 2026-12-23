#!/usr/bin/env python3
"""check_arenas.py - check a mod's 2-Player Battle arenas against your own disc.

    python3 tools/mods/check_arenas.py DISC_IMAGE [MOD_FOLDER]

MOD_FOLDER defaults to the arenas that come with Moonsprout. Reads the map units an arena names from
the disc and checks what the game would only show by crashing or by an unfair match:

  - every unit is in the arena's unit list, nothing overlaps, every door meets another door;
  - at most 16 rooms and 36 cells across (fixed-size tables in the map generator);
  - enough places for the yellow marbles (the game stops without them);
  - half a turn maps the layout onto itself, so both sides are the same;
  - wherever the game starts looking, it puts the two Onions into the same two rooms, one each way
    round, and each of those rooms has a single place for an Onion;
  - the cave and layout files are in the mod or on the disc, and the light and surroundings files on
    the disc.

Prints one line per arena. Exits 1 when a check fails. Nothing is written.
"""

import heapq
import json
import os
import re
import sys

HERE = os.path.dirname(os.path.abspath(__file__))
sys.path.insert(0, HERE)
import disc as discfile  # noqa: E402

REPO = os.path.dirname(os.path.dirname(HERE))
DEFAULT_MOD = os.path.join(REPO, "port", "launcher", "res", "mods", "battle-arenas")
CAP, ROOM, CORRIDOR = 0, 1, 2
UP, RIGHT, DOWN, LEFT = range(4)
STEP = ((0, -1), (1, 0), (0, 1), (-1, 0))
GEN_ITEM, GEN_START = 2, 7
MAX_ROOMS, MAX_CELLS = 16, 36


class Bad(Exception):
    pass


def tokens(data):
    """Whitespace-separated words outside # comments, without the braces."""
    text = re.sub(rb"#[^\n]*", b"", data).decode("latin-1")
    return [t for t in text.split() if t not in ("{", "}")]


class Unit:
    """One map unit: size, kind, doors [(direction, offset, {other door: distance})], spawn places."""

    def __init__(self, name, w, h, kind, doors):
        self.name, self.w, self.h, self.kind, self.doors, self.gens = name, w, h, kind, doors, []


def read_units(disc, list_name):
    it = iter(tokens(disc.read("user/Mukki/mapunits/units/" + list_name)))

    def num():
        return int(next(it))

    units = {}
    for _ in range(num()):
        num()  # version
        name = next(it)
        w, h, kind = num(), num(), num()
        num(), num()  # room flags
        doors = []
        for _ in range(num()):
            num()  # index
            direction, offset = num(), num()
            num()  # way point
            links = {}
            for _ in range(num()):
                distance = float(next(it))
                other = num()
                num()  # enemy flag
                links[other] = distance
            doors.append((direction, offset, links))
        units[name] = Unit(name, w, h, kind, doors)
    for unit in units.values():
        if unit.kind != ROOM:
            continue
        words = tokens(disc.read_inner("user/Mukki/mapunits/arc/%s/texts.szs" % unit.name, "layout.txt")[1])
        unit.gens = [int(words[1 + 8 * i]) for i in range(int(words[0]))]
    return units


class Placed:
    def __init__(self, unit, turns, x, y):
        self.unit, self.turns, self.x, self.y = unit, turns, x, y
        self.w, self.h = (unit.h, unit.w) if turns % 2 else (unit.w, unit.h)
        self.doors = []  # (cell inside, cell outside, direction)
        for direction, offset, _ in unit.doors:
            d = (direction + turns) % 4
            if (direction < 2) != (d < 2):
                offset = (self.w if d in (UP, DOWN) else self.h) - 1 - offset
            inside = {UP: (x + offset, y), RIGHT: (x + self.w - 1, y + offset),
                      DOWN: (x + offset, y + self.h - 1), LEFT: (x, y + offset)}[d]
            self.doors.append((inside, (inside[0] + STEP[d][0], inside[1] + STEP[d][1]), d))

    def cells(self):
        return [(i, j) for i in range(self.x, self.x + self.w) for j in range(self.y, self.y + self.h)]


def read_layout(data, units):
    words = iter(tokens(data))
    if float(next(words)) != 1.0:
        raise Bad("the first number must be 1.0, or the game sometimes makes a random map")
    layouts = []
    for _ in range(int(next(words))):
        rows = []
        for _ in range(int(next(words))):
            name = next(words)
            turns, x, y = (int(next(words)) for _ in range(3))
            if name not in units:
                raise Bad("%s is not in the unit list" % name)
            rows.append(Placed(units[name], turns, x, y))
        layouts.append(rows)
    if not layouts:
        raise Bad("no layout in the file, so the game would make a random map")
    return layouts


def distances(layout, joined, start):
    """Distance from a room to every other placed unit, the way RandMapScore counts it."""
    best, heap = {}, [(0.0, start, i) for i in range(len(layout[start].doors))]
    reach = {start: 0.0}
    while heap:
        dist, unit, door = heapq.heappop(heap)
        if (unit, door) in best:
            continue
        best[unit, door] = dist
        other, entry = joined[unit, door]
        if other not in reach or dist < reach[other]:
            reach[other] = dist
        if other == start:
            continue
        for leave, length in layout[other].unit.doors[entry][2].items():
            heapq.heappush(heap, (dist + length, other, leave))
    return reach


def slots(placed):
    """Places the game can put a yellow marble (RandItemUnit::getItemDropList)."""
    unit = placed.unit
    if unit.kind == ROOM:
        return unit.gens.count(GEN_ITEM)
    if unit.kind == CAP:
        return int(unit.name.startswith("item"))
    straight = len(unit.doors) != 2 or unit.doors[0][0] % 2 == unit.doors[1][0] % 2
    return int(straight)


def check_layout(layout, marbles):
    owner = {}
    for i, p in enumerate(layout):
        for cell in p.cells():
            if cell in owner:
                raise Bad("%s overlaps %s at %s" % (p.unit.name, layout[owner[cell]].unit.name, cell))
            owner[cell] = i
    at = {(inside, outside): (i, k) for i, p in enumerate(layout) for k, (inside, outside, _) in enumerate(p.doors)}
    joined = {}
    for (inside, outside), door in at.items():
        if (outside, inside) not in at:
            raise Bad("a door of %s at %s leads nowhere" % (layout[door[0]].unit.name, inside))
        joined[door] = at[outside, inside]

    xs, ys = [c[0] for c in owner], [c[1] for c in owner]
    width, height = max(xs) - min(xs) + 1, max(ys) - min(ys) + 1
    if max(width, height) > MAX_CELLS:
        raise Bad("%d x %d cells; at most %d" % (width, height, MAX_CELLS))
    rooms = [i for i, p in enumerate(layout) if p.unit.kind == ROOM]
    if len(rooms) > MAX_ROOMS:
        raise Bad("%d rooms; at most %d" % (len(rooms), MAX_ROOMS))
    places = sum(slots(p) for p in layout)
    if places < marbles:
        raise Bad("%d places for %d yellow marbles" % (places, marbles))

    turned = {(inside[0], inside[1], d) for p in layout for inside, _, d in p.doors}
    cx, cy = min(xs) + max(xs), min(ys) + max(ys)
    if {(cx - x, cy - y, (d + 2) % 4) for x, y, d in turned} != turned:
        raise Bad("the two sides differ: the doors do not match after half a turn")
    look = {(p.unit.name, p.x, p.y, p.w, p.h) for p in layout if p.unit.kind != CORRIDOR}
    if {(n, cx - x - w + 1, cy - y - h + 1, w, h) for n, x, y, w, h in look} != look:
        raise Bad("the two sides differ: the rooms do not match after half a turn")

    def farthest(start):
        reach = distances(layout, joined, start)
        if len(reach) != len(layout):
            raise Bad("not every part of the map can be reached")
        homes = [i for i in rooms if i != start and GEN_START in layout[i].unit.gens]
        if not homes:
            raise Bad("fewer than two rooms can hold an Onion")
        top = max(int(reach[i]) for i in homes)
        return [i for i in homes if int(reach[i]) == top], top

    pairs = set()
    for start in rooms:
        for red in farthest(start)[0]:
            for blue in farthest(red)[0]:
                pairs.add((red, blue))
    if len(pairs) != 2 or len({frozenset(p) for p in pairs}) != 1:
        raise Bad("the Onions can end up in different rooms from match to match: %s" % sorted(pairs))
    red, blue = sorted(pairs)[0]
    a, b = layout[red], layout[blue]
    if (cx - a.x - a.w + 1, cy - a.y - a.h + 1) != (b.x, b.y):
        raise Bad("the Onion rooms are not opposite each other")
    if a.unit.gens.count(GEN_START) != 1:
        raise Bad("%s has more than one place for an Onion" % a.unit.name)
    return "%dx%d cells, %d parts, %d rooms, bases %d apart, %d places for %d marbles" % (
        width, height, len(layout), len(rooms), distances(layout, joined, red)[blue], places, marbles)


def check_arena(disc, mod, arena):
    def own(*parts):
        """A file of the mod, else the disc's, as in the game."""
        path = os.path.join(mod, "files", *parts)
        if not os.path.exists(path):
            return disc.read("/".join(parts))
        with open(path, "rb") as f:
            return f.read()

    cave = own("user", "Mukki", "mapunits", "caveinfo", arena["cave"])
    words = tokens(cave)
    value = {words[i]: words[i + 2] for i in range(len(words) - 2) if re.fullmatch(r"\{f0..\}", words[i])}
    have = {p.lower() for p in disc.fst}
    needed = ["user/Mukki/mapunits/units/" + value["{f008}"], "user/Abe/cave/" + value["{f009}"]]
    if value["{f00A}"] != "none":
        needed.append("user/Kando/map/vrbox/" + value["{f00A}"])
    units = read_units(disc, value["{f008}"])
    missing = [n for n in needed if not any(p == n.lower() or p.startswith(n.lower() + "/") or
                                            p == n.lower() + ".szs" for p in have)]
    if missing:
        raise Bad("not on the disc: " + ", ".join(missing))
    layouts = read_layout(own("user", "Abe", "vs", arena["layout"]), units)
    return "; ".join(check_layout(layout, arena.get("marbles", 7)) for layout in layouts)


def main():
    if len(sys.argv) not in (2, 3):
        print(__doc__)
        return 2
    disc = discfile.Disc(sys.argv[1], REPO)
    mod = sys.argv[2] if len(sys.argv) == 3 else DEFAULT_MOD
    with open(os.path.join(mod, "files", "user", "mppm", "vs", "arenas.json"), encoding="utf-8") as f:
        arenas = json.load(f)["arenas"]
    failed = 0
    for arena in arenas:
        try:
            print("ok    %-14s %s" % (arena["name"], check_arena(disc, mod, arena)))
        except (Bad, StopIteration, KeyError, ValueError, OSError, discfile.DiscError) as e:
            failed += 1
            print("FAIL  %-14s %s: %s" % (arena.get("name", "?"), type(e).__name__, e))
    return 1 if failed else 0


if __name__ == "__main__":
    sys.exit(main())
