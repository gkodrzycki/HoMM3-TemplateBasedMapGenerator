"""Change one setting, keep the seed, and see how much of the map changes.

python3 mapgen/tests/settings.py [-j 8] [--out DIR] [--old] [TEMPLATE] [SEEDS]

For every setting it makes the map with and without the change and prints, for each kind of thing,
the share that differs: 0 means identical, 100 that nothing is shared. "inside" are the zones whose
setting was changed, "outside" are the others; for settings of the whole map everything is inside.
Terrain compares tiles, the others compare things with their place (guards also with their number).
--old marks a generator without --log: everything then counts as inside.
"""
import argparse
import copy
import json
import multiprocessing
import sys
import tempfile
from pathlib import Path

import numpy as np

sys.path.insert(0, str(Path(__file__).parent))
from batch import ROOT, generate, seeds  # noqa: E402

import h3map  # noqa: E402

KINDS = ["zones", "terrain", "towns", "roads", "mines", "treasure", "guards", "walkable", "scenery"]


def zone(t, i):
    return next(z for z in t["zones"] if z["Id"] == i)


def value(t, i, v):
    t["connections"][i]["Options"]["Value"] = v


def same(t):
    pass


def more_mines(t):
    zone(t, 2)["Minimum mines"]["Gold"] = zone(t, 2)["Minimum mines"].get("Gold", 0) + 1


def fewer_mines(t):
    zone(t, 2)["Minimum mines"].pop("Sulfur")


def other_town(t):
    """The town type of this zone, without the types drawn before: always a different town."""
    zone(t, 2)["Town types"] = ["Fortress"]


def drop_town(t):
    zone(t, 2)["Town types"].remove("Fortress")


def denser(t):
    zone(t, 2)["Treasure"][1]["Density"] += 2


def richer(t):
    zone(t, 2)["Treasure"][0]["High"] += 2000


def add_neutral(t):
    zone(t, 2)["Neutral towns"] = {"Minimum castles": 1}


def no_anchor(t):
    zone(t, 2).pop("Anchored objects", None)


def rename(t):
    t["pack"]["Options"]["Name"] = "Other"


# name: (zones that may change, change)
CHANGES = {
    "nothing": ([], same),
    "map name": ([], rename),
    "terrain of zone 2": ([2], lambda t: zone(t, 2).update(Terrain=["Snow"])),
    "terrain of zone 1": ([1], lambda t: zone(t, 1).update(Terrain=["Snow"])),
    "town of zone 2": ([2], other_town),
    "one town type less in zone 2": ([2], drop_town),
    "monsters of zone 2 strong": ([2], lambda t: zone(t, 2)["Monsters"].update(Strength="strong")),
    "connection 1-2 worth 20,000": ([1, 2], lambda t: value(t, 0, 20000)),
    "connection 1-2 not guarded": ([1, 2], lambda t: value(t, 0, 0)),
    "one mine more in zone 2": ([2], more_mines),
    "one mine less in zone 2": ([2], fewer_mines),
    "treasure denser in zone 2": ([2], denser),
    "treasure richer in zone 2": ([2], richer),
    "neutral town in zone 2": ([2], add_neutral),
    "no anchored object in zone 2": ([2], no_anchor),
    "zone 2 larger": ([1, 2, 3, 4, 5], lambda t: zone(t, 2)["Type"].update({"Base Size": 40})),
}


def things(folder: Path, old: bool) -> dict:
    """kind -> set of things, each a tuple that starts with x, y"""
    m = h3map.load(str(folder / "map.h3m"))
    size = m.size
    grid = np.zeros((size, size), int) if old else np.array(json.loads((folder / "log.json").read_text())["zones"])
    out = {k: set() for k in KINDS}
    for y in range(size):
        for x in range(size):
            if m.passable[0, y, x]:
                out["walkable"].add((x, y))
            out["zones"].add((x, y, int(grid[y, x])))
            out["terrain"].add((x, y, int(m.terrain[0, y, x])))
            if m.road[0, y, x]:
                out["roads"].add((x, y))
    for o in m.objects:
        kind = {"town": "towns", "mine": "mines", "monster": "guards", "scenery": "scenery"}.get(o.kind, "treasure")
        out[kind].add((o.x, o.y, o.t.sprite, o.sub, str(sorted(o.props.items()))))
    return out, grid


def differ(a: set, b: set) -> tuple[int, int]:
    return len(a ^ b), len(a | b)


def job(args):
    a, template, seed, name, folder = args
    t = json.loads(template.read_text())
    CHANGES[name][1](t)
    folder.mkdir(parents=True, exist_ok=True)
    (folder / "template.json").write_text(json.dumps(t))
    log = () if a.old else ("--log", folder / "log.json")
    return generate(a.gen.resolve(), folder / "template.json", seed, folder, 60, log)["state"] == "ok"


def compare(args):
    a, name, before, after = args
    try:
        (p, grid), (q, _) = things(before, a.old), things(after, a.old)
    except FileNotFoundError:
        return name, None
    inside = CHANGES[name][0]
    out = {}
    for k in KINDS:
        for part in (0, 1):  # inside, outside
            keep = lambda s: {x for x in s if (int(grid[x[1], x[0]]) in inside or a.old) == (part == 0)}  # noqa: E731
            out[k, part] = differ(keep(p[k]), keep(q[k]))
    return name, out


def main():
    a = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    a.add_argument("-j", type=int, default=8)
    a.add_argument("--gen", type=Path, default=ROOT / "mapgen")
    a.add_argument("--out", type=Path)
    a.add_argument("--old", action="store_true")
    a.add_argument("template", type=Path, nargs="?", default=ROOT / "mapgen/tests/templates/JebusCross_M.json")
    a.add_argument("seeds", type=seeds, nargs="?", default=list(range(1, 21)))
    a = a.parse_args()
    out = (a.out or Path(tempfile.mkdtemp(prefix="settings-"))).resolve()
    where = {(n, s): out / n.replace(" ", "_").replace(",", "") / str(s) for n in ["base", *CHANGES] for s in a.seeds}
    CHANGES["base"] = ([], same)
    with multiprocessing.Pool(a.j) as pool:
        made = pool.map(job, [(a, a.template.resolve(), s, n, f) for (n, s), f in where.items()], chunksize=1)
        found = pool.map(compare, [(a, n, where["base", s], f) for (n, s), f in where.items() if n != "base"])
    CHANGES.pop("base")
    print(f"{a.template.stem}, {len(a.seeds)} seeds, {sum(made)} of {len(made)} maps made. "
          "Percent of things that differ, inside / outside the changed zones")
    print(f"{'setting':32}" + "".join(f"{k:>12}" for k in KINDS))
    leaks = 0
    for name in CHANGES:
        rows = [r for n, r in found if n == name and r]
        cells = []
        for k in KINDS:
            parts = []
            for part in (0, 1):
                d, n = np.sum([r[k, part] for r in rows], axis=0) if rows else (0, 0)
                parts.append("-" if n == 0 else f"{100 * d / n:.0f}")
                leaks += part == 1 and d > 0
            cells.append("/".join(parts))
        print(f"{name:32}" + "".join(f"{c:>12}" for c in cells))
    print(f"{leaks} kinds changed outside the zones of the setting; files in {out}")
    return leaks > 0


if __name__ == "__main__":
    sys.exit(main())
