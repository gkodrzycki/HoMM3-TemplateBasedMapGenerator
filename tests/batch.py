"""Generate many maps and check the .h3m files.

python3 mapgen/tests/batch.py [-j 8] [--gen DIR] [--out DIR] TEMPLATE... SEEDS

SEEDS is a list like 1-200 or 7,8,20. For every template it prints how many runs failed or never
ended, how many mines are missing, and the faults found in the finished maps:
  overlap      two objects on the same blocked tile, or a monster or pickup inside another object
  unreachable  towns and objects with a value that no player can get to
  faction      players whose settings name another town than the one they start in
  G1           bypass rate over all maps, for all pickups and for those worth at least 2,500
Every run gets its own folder DIR/<template>/<seed> with the map, the script and the messages.
"""
import argparse
import json
import multiprocessing
import os
import resource
import subprocess
import sys
import tempfile
import time
from collections import Counter
from pathlib import Path

ROOT = Path(__file__).resolve().parents[2]
sys.path.insert(0, str(ROOT))

import numpy as np  # noqa: E402

try:
    import h3map  # noqa: E402
    from h3map.metrics import Metrics  # noqa: E402
    from h3map.unlock import Unlock  # noqa: E402
    HAS_H3MAP = True
except ImportError:
    HAS_H3MAP = False


def seeds(text: str) -> list[int]:
    out = []
    for part in text.split(","):
        a, _, b = part.partition("-")
        out += range(int(a), int(b or a) + 1)
    return out


def generate(gen: Path, template: Path, seed: int, folder: Path, cpu: int, args=()) -> dict:
    """One run in its own folder. The limit is processor time, so a busy machine does not matter."""
    folder.mkdir(parents=True, exist_ok=True)
    for name in ("stats", "dist"):
        if not (folder / name).exists():
            (folder / name).symlink_to(gen / name)
    out = folder / "map.h3m"
    out.unlink(missing_ok=True)
    start = time.time()
    with open(folder / "messages.txt", "w") as log:
        code = subprocess.run(
            [gen / "Generator", "--template", template, "--seed", str(seed), "--location", out, *args],
            cwd=folder, stdout=log, stderr=log,
            preexec_fn=lambda: resource.setrlimit(resource.RLIMIT_CPU, (cpu, cpu))).returncode
    lines = (folder / "messages.txt").read_text(errors="replace").splitlines()
    state = "ok" if code == 0 and out.exists() else "endless" if code in (2, -24, -9) else "error"
    text = [x for x in lines if "what()" in x or x.startswith("Error")]
    return {"seed": seed, "state": state, "error": text[-1].split("what():")[-1].removeprefix("Error:").strip() if text else "",
            "warnings": [x for x in lines if x.startswith("Warning")],
            "seconds": time.time() - start, "map": str(out)}


def overlaps(m) -> int:
    """Blocked tiles used twice, and monsters or pickups standing on a blocked tile or on each other."""
    solid, small = Counter(), Counter()
    for o in m.objects:
        if o.kind == "monster" or o.pickup:
            small[o.x, o.y] += 1
        else:
            solid.update(o.blocked)
    return sum(n - 1 for n in solid.values()) + sum(n - 1 + (t in solid) for t, n in small.items())


def wrong_factions(m) -> int:
    """The settings are a bit mask of town types, and the player gets a hero of that type."""
    town = {(*o.visit[0], o.z): o.sub for o in m.of("town")}
    return sum(p.main_town not in town or p.towns != 1 << town[p.main_town] for p in m.active_players)


def inspect(path: str, folder: Path) -> dict:
    if not HAS_H3MAP:
        lua = (folder / "generated_script.lua").read_text(errors="replace")
        mines = sum(1 for line in lua.splitlines() if line.startswith("instance:mine("))
        return {"mines": mines, "overlap": 0, "faction": 0, "unreachable": [],
                "near": [0, 0], "loose": [0, 0]}
    m = h3map.load(path)
    k = Metrics(Unlock(m))
    lost = k.used & ~np.isfinite(k.toll).any(axis=0)
    near, loose = k.bypassed()
    return {"mines": sum(o.kind == "mine" for o in m.objects), "overlap": overlaps(m), "faction": wrong_factions(m),
            "unreachable": [f"{m.objects[i].name} ({m.objects[i].x}, {m.objects[i].y})"
                            for i in np.flatnonzero(lost)],
            "near": [len(near), int((k.v[near] >= 2500).sum())],
            "loose": [len(loose), int((k.v[loose] >= 2500).sum())]}


def run(job) -> dict:
    r = generate(*job)
    if r["state"] == "ok":
        r |= inspect(r["map"], job[3])
    return r


def wanted(template: Path) -> int:
    zones = json.loads(template.read_text())["zones"]
    return sum(sum(z.get("Minimum mines", {}).values()) for z in zones)


def main():
    a = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    a.add_argument("-j", type=int, default=8)
    a.add_argument("--gen", type=Path, default=ROOT / "mapgen", help="folder with Generator, stats and dist")
    a.add_argument("--out", type=Path)
    a.add_argument("--cpu", type=int, default=30, help="processor seconds before a run counts as endless")
    a.add_argument("template", type=Path, nargs="+")
    a.add_argument("seeds", type=seeds)
    a = a.parse_args()
    out = (a.out or Path(tempfile.mkdtemp(prefix="maps-"))).resolve()
    jobs = [(a.gen.resolve(), t.resolve(), s, out / t.stem / str(s), a.cpu)
            for t in a.template for s in a.seeds]
    bad = 0
    with multiprocessing.Pool(a.j) as pool:
        results = pool.map(run, jobs, chunksize=1)
    for t in a.template:
        r = [x for x, j in zip(results, jobs) if j[1] == t.resolve()]
        ok, want = [x for x in r if x["state"] == "ok"], wanted(t)
        print(f"{t.stem}: {len(ok)} of {len(r)} maps made, "
              f"{sum(x['state'] == 'error' for x in r)} errors, "
              f"{sum(x['state'] == 'endless' for x in r)} endless, "
              f"median {np.median([x['seconds'] for x in r]):.2f} s")
        for text, n in Counter(x["error"] for x in r if x["state"] == "error").most_common(5):
            print(f"    {n} x {text}, seeds {[x['seed'] for x in r if x['error'] == text][:5]}")
        if ok:
            near, loose = (np.sum([x[k] for x in ok], axis=0) for k in ("near", "loose"))
            lost = [(x["seed"], u) for x in ok for u in x["unreachable"]]
            print(f"  mines {np.mean([x['mines'] for x in ok]):.1f} of {want}, complete on "
                  f"{sum(x['mines'] == want for x in ok)} of {len(ok)}, lowest {min(x['mines'] for x in ok)}")
            print(f"  overlaps on {sum(x['overlap'] > 0 for x in ok)} maps, {sum(x['overlap'] for x in ok)} tiles"
                  f"; {len(lost)} objects out of reach {lost[:3]}")
            print(f"  wrong faction for {sum(x['faction'] for x in ok)} players")
            print(f"  G1 {loose[0]} of {near[0]} = {loose[0] / max(near[0], 1):.3f}, worth 2,500+ "
                  f"{loose[1]} of {near[1]} = {loose[1] / max(near[1], 1):.3f}")
            notes = Counter(w for x in ok for w in x["warnings"])
            print(f"  warnings on {sum(bool(x['warnings']) for x in ok)} maps {notes.most_common(3)}")
        bad += len(r) - len(ok) + sum(x["mines"] != want or x["faction"] > 0 for x in ok)
    print("files in", out)
    return bad > 0


if __name__ == "__main__":
    sys.exit(main())
