"""Which landscape family is the sea floor? Ask the things that sit on it.

Two families of LandscapeStreamingProxy answer at the same XY but disagree by
170..840 m. The player's own Z settles it locally, but only locally - and a map
needs the right answer everywhere the player can travel.

Decisive evidence: this world is full of actors that physically rest on the sea
floor - coral, kelp, rocks, resource nodes, wreckage. Each one's own world Z is
a measurement of the ground under it. For each family, compare that actor's Z
with the height the family reports at the actor's XY. The family that is right
has a residual near zero and, more importantly, a *small spread* across the
whole map; the wrong one is off by a distance that grows as you move away.

Only the two exact landscape class names are ever queried: passing a blueprint
whose name merely contains "landscape" crashes the game (BP_LandscapeTexturePatch
was exactly that mistake).

Read-only.

    python tools/probe_seabed_anchor.py [max_actors]
"""

import math
import struct
import sys
from collections import defaultdict
from ctypes import wintypes

sys.path.insert(0, __file__.rsplit("\\", 1)[0])
from probe_live_classes import (kernel32, read, u64, u32, modules, find_pid,
                                NameResolver, object_name, RVA_GWORLD,
                                OFF_WORLD_LEVELS, OFF_LEVEL_ACTORS,
                                OFF_OBJECT_CLASS)
from probe_player_level import (RVA_GETHEIGHT, RVA_GET_PLAYER_PAWN, Height,
                                actor_location, call_remote,
                                OFF_LP_COMPONENTS, OFF_LP_INFO)

LANDSCAPE_CLASSES = {"Landscape", "LandscapeStreamingProxy"}

# Actors that are known to sit on or in the ground. Matched by prefix because
# the blueprints are named by content, and the suffix is the variant.
ANCHOR_HINTS = ("BP_Coral", "BP_Kelp", "BP_Rock", "BP_Plant", "BP_Resource",
                "BP_Ore", "BP_Creepvine", "BP_Brain", "BP_Anemone", "BP_Barnacle",
                "BP_Mushroom", "BP_Boulder", "BP_Reef", "BP_Flora", "BP_Crystal")


def main():
    limit = int(sys.argv[1]) if len(sys.argv) > 1 else 4000
    for pid, name in find_pid():
        mods = modules(pid)
        if "subnautica2-win64-test.exe" in mods:
            base = mods["subnautica2-win64-test.exe"][0]
            break
    else:
        print("game not running")
        return 1
    h = kernel32.OpenProcess(0x1F0FFF, False, pid)
    res = NameResolver(h, base)
    world = u64(h, base + RVA_GWORLD)
    pawn = call_remote(h, base + RVA_GET_PLAYER_PAWN, world)
    ploc = actor_location(h, pawn)
    px, py, pz = (v / 100.0 for v in ploc)
    print(f"player ({px:.1f}, {py:.1f}, {pz:.1f}) m\n")

    proxies, anchors = [], []
    arena, cnt = u64(h, world + OFF_WORLD_LEVELS), u32(h, world + OFF_WORLD_LEVELS + 8)
    raw = read(h, arena, 8 * min(cnt, 1024))
    levels = [int.from_bytes(raw[i:i + 8], "little") for i in range(0, len(raw), 8)]
    for lv in levels:
        data, num = u64(h, lv + OFF_LEVEL_ACTORS), u32(h, lv + OFF_LEVEL_ACTORS + 8)
        if not data or not num or num > 500000:
            continue
        raw = read(h, data, 8 * num)
        if raw is None:
            continue
        for i in range(num):
            a = int.from_bytes(raw[i * 8:i * 8 + 8], "little")
            if not a:
                continue
            cls = u64(h, a + OFF_OBJECT_CLASS)
            if not cls:
                continue
            nm = object_name(h, res, cls)
            if nm in LANDSCAPE_CLASSES:
                if (u32(h, a + OFF_LP_COMPONENTS + 8) > 0 and u64(h, a + OFF_LP_INFO)):
                    proxies.append(a)
            elif nm.startswith(ANCHOR_HINTS):
                loc = actor_location(h, a)
                if loc and abs(loc[2]) < 2.0e7:
                    anchors.append((nm, loc))

    fams = defaultdict(list)
    for a in proxies:
        fams[u32(h, a + OFF_LP_COMPONENTS + 8)].append(a)
    print(f"{len(proxies)} usable proxies in {len(fams)} families: "
          + ", ".join(f"comps={k} n={len(v)}" for k, v in sorted(fams.items())))
    print(f"{len(anchors)} ground-anchored actors\n")
    if not anchors:
        print("no anchors: is a save actually loaded?")
        return 2

    # One representative per family is enough: probe_family_coverage showed every
    # proxy within a family answers identically at a shared XY.
    rep = {k: v[0] for k, v in fams.items()}
    callers = {k: Height(h, a, base + RVA_GETHEIGHT) for k, a in rep.items()}

    print(f"{'anchor':<44} {'dz to player':>12} " +
          " ".join(f"{'f' + str(k):>10}" for k in sorted(rep)))
    stats = {k: [] for k in rep}
    step = max(1, len(anchors) // 60)
    shown = 0
    for nm, loc in anchors:
        x, y, z = loc[0], loc[1], loc[2]
        cells = {}
        for k, c in callers.items():
            r = c.call(x, y)
            cells[k] = (r[0], r[1]) if r else None
        for k, v in cells.items():
            if v and v[1]:
                stats[k].append((v[0] - z) / 100.0)
        if shown % 1 == 0 and shown < 60 and (shown % step == 0 or shown < 20):
            d = math.hypot(x / 100.0 - px, y / 100.0 - py)
            row = f"{nm[:43]:<44} {d:11.0f}m "
            for k in sorted(rep):
                v = cells[k]
                row += f"{(v[0] - z) / 100.0:10.1f}" if v and v[1] else f"{'--':>10}"
            print(row)
        shown += 1

    print("\nresidual (family height - anchor Z), metres:")
    for k in sorted(stats):
        vals = stats[k]
        if not vals:
            print(f"  f{k}: no answers")
            continue
        vals.sort()
        n = len(vals)
        mean = sum(vals) / n
        var = sum((v - mean) ** 2 for v in vals) / n
        print(f"  f{k}: n={n:<4} median {vals[n // 2]:8.1f}  mean {mean:8.1f}  "
              f"sd {var ** 0.5:7.1f}  range {vals[0]:8.1f}..{vals[-1]:8.1f}")
    print("\nthe correct family has a median near zero and a small sd;")
    print("a family that is offset by a varying amount has a large sd.")
    for c in callers.values():
        c.free()
    kernel32.CloseHandle(h)
    return 0


if __name__ == "__main__":
    sys.exit(main())
