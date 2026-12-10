"""Outer ring: which family do the actors standing on the ground agree with?

Inside ~250 m the shallow family matches ground actors to a median of 0 m while
the deep family is ~273 m low, so the shallow one is the sea floor there. Beyond
that the shallow family goes silent and only the deep one answers, which is what
leaves the blank ring.

Filling that ring with the deep family is only honest if the deep family is
right *out there*. Ground actors decide it exactly as they did inside: coral,
crabs and resource nodes at r>280 m are physically resting on whatever floor is
there, so the family whose height lands near their Z is the floor.

If neither family matches, the ring is genuinely unsampled and must stay blank.

Read-only.

    python tools/probe_outer_anchors.py [min_radius_m]
"""

import math
import sys
from collections import defaultdict

sys.path.insert(0, __file__.rsplit("\\", 1)[0])
from probe_live_classes import (kernel32, read, u64, u32, modules, find_pid,
                                NameResolver, object_name, RVA_GWORLD,
                                OFF_WORLD_LEVELS, OFF_LEVEL_ACTORS,
                                OFF_OBJECT_CLASS)
from probe_player_level import (RVA_GETHEIGHT, RVA_GET_PLAYER_PAWN,
                                actor_location, call_remote,
                                OFF_LP_COMPONENTS, OFF_LP_INFO)

LANDSCAPE_CLASSES = {"Landscape", "LandscapeStreamingProxy"}
ANCHOR_HINTS = ("BP_Coral", "BP_Kelp", "BP_Rock", "BP_Plant", "BP_Resource",
                "BP_Ore", "BP_Creepvine", "BP_Brain", "BP_Anemone", "BP_Barnacle",
                "BP_Mushroom", "BP_Boulder", "BP_Reef", "BP_Flora", "BP_Crystal")


def main():
    min_r = float(sys.argv[1]) if len(sys.argv) > 1 else 280.0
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
    print(f"player ({px:.1f}, {py:.1f}, {pz:.1f}) m, outer ring >= {min_r:.0f} m\n")

    proxies, anchors = [], []
    arena, cnt = u64(h, world + OFF_WORLD_LEVELS), u32(h, world + OFF_WORLD_LEVELS + 8)
    levels = []
    if arena and cnt:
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
                if u32(h, a + OFF_LP_COMPONENTS + 8) > 0 and u64(h, a + OFF_LP_INFO):
                    proxies.append(a)
            elif nm.startswith(ANCHOR_HINTS):
                loc = actor_location(h, a)
                if not loc or abs(loc[2]) > 2.0e7:
                    continue
                r = math.hypot(loc[0] / 100.0 - px, loc[1] / 100.0 - py)
                if r >= min_r:
                    anchors.append((nm, loc, r))

    fams = defaultdict(list)
    for a in proxies:
        fams[u32(h, a + OFF_LP_COMPONENTS + 8)].append(a)
    print("families: " + ", ".join(f"comps={k} n={len(v)}" for k, v in sorted(fams.items())))
    print(f"{len(anchors)} anchors beyond {min_r:.0f} m\n")
    if not anchors:
        print(f"no ground actors beyond {min_r:.0f} m - nothing to check against")
        return 2

    rep = {k: v[0] for k, v in fams.items()}
    callers = {k: HeightCall(h, a, base + RVA_GETHEIGHT) for k, a in rep.items()}

    stats = {k: [] for k in rep}
    print(f"{'anchor':<40} {'r':>6} {'dz':>7} " + " ".join(f"{'f' + str(k):>9}" for k in sorted(rep)))
    for nm, loc, r in anchors[:80]:
        x, y, z = loc
        cells = {}
        for k, c in callers.items():
            got = c.call(x, y)
            cells[k] = got
        for k, got in cells.items():
            if got and got[1]:
                stats[k].append((got[0] - z) / 100.0)
        row = f"{nm[:39]:<40} {r:5.0f}m {(z / 100.0 - pz):6.1f} "
        for k in sorted(rep):
            got = cells[k]
            row += f"{(got[0] - z) / 100.0:9.1f}" if got and got[1] else f"{'--':>9}"
        print(row)

    print(f"\nresidual (family height - anchor Z) beyond {min_r:.0f} m, metres:")
    for k in sorted(stats):
        vals = stats[k]
        if not vals:
            print(f"  f{k}: no answers")
            continue
        vals.sort()
        n = len(vals)
        print(f"  f{k}: n={n:<4} median {vals[n // 2]:8.1f}  min {vals[0]:8.1f}  "
              f"max {vals[-1]:8.1f}")
    for c in callers.values():
        c.free()
    kernel32.CloseHandle(h)
    return 0


class HeightCall:
    """Thin wrapper over probe_height_call.Caller with the 4-arg signature."""

    def __init__(self, h, this, fn):
        from probe_height_call import Caller

        self._c = Caller(h, this, fn)

    def call(self, x, y):
        got = self._c.call(x, y, 0.0, 2)
        return got

    def free(self):
        self._c.free()


if __name__ == "__main__":
    sys.exit(main())
