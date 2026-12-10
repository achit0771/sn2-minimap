"""Do the two landscape families cover the same ground, or are they two places?

probe_player_level.py showed the family with one component per proxy answers at
the player's feet (gap 7 m) while the four-component family answers 278 m lower
at the very same XY. Two families answering at one XY either tile the world
together or describe two different places - and the second case means one of
them is simply wrong to use.

So: where is each proxy actually rooted (full XYZ, not just Z), and how far out
does each family keep answering? Read-only.

    python tools/probe_family_coverage.py
"""

import struct, sys, math
from ctypes import wintypes

sys.path.insert(0, __file__.rsplit("\\", 1)[0])
from probe_live_classes import (kernel32, read, u64, u32, modules, find_pid,
                                NameResolver, object_name, RVA_GWORLD,
                                OFF_WORLD_LEVELS, OFF_LEVEL_ACTORS,
                                OFF_OBJECT_CLASS)
from probe_player_level import (RVA_GETHEIGHT, RVA_GET_PLAYER_PAWN, Height,
                                actor_location, call_remote, rmem,
                                OFF_LP_COMPONENTS, OFF_LP_INFO)


def main():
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

    proxies = []
    arena, cnt = u64(h, world + OFF_WORLD_LEVELS), u32(h, world + OFF_WORLD_LEVELS + 8)
    raw = read(h, arena, 8 * min(cnt, 512))
    levels = [int.from_bytes(raw[i:i + 8], "little") for i in range(0, len(raw), 8)]
    for li, lv in enumerate(levels):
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
            nm = object_name(h, res, cls) if cls else "?"
            if "landscape" not in nm.lower():
                continue
            comps = u32(h, a + OFF_LP_COMPONENTS + 8)
            info = u64(h, a + OFF_LP_INFO)
            loc = actor_location(h, a)
            if comps == 0 or not info or not loc:
                continue
            proxies.append({"actor": a, "level": li, "comps": comps,
                            "info": info, "loc": loc})

    fams = {}
    for p in proxies:
        fams.setdefault((p["comps"], p["info"]), []).append(p)
    print(f"{len(proxies)} proxies in {len(fams)} families")
    for (comps, info), members in sorted(fams.items()):
        xs = [m["loc"][0] / 100.0 for m in members]
        ys = [m["loc"][1] / 100.0 for m in members]
        zs = [m["loc"][2] / 100.0 for m in members]
        print(f"  comps={comps} info={info:#x} n={len(members):>2} "
              f"rootX {min(xs):8.1f}..{max(xs):8.1f}  "
              f"rootY {min(ys):8.1f}..{max(ys):8.1f}  "
              f"rootZ {min(zs):6.1f}..{max(zs):6.1f}  "
              f"levels {sorted({m['level'] for m in members})}")
        # distance from the player to the nearest proxy root, XY only
        d = min(math.hypot(m["loc"][0] / 100.0 - px, m["loc"][1] / 100.0 - py)
                for m in members)
        print(f"           nearest root is {d:.0f} m from the player (XY)")

    classes = [Height(h, p["actor"], base + RVA_GETHEIGHT) for p in proxies]
    keys = sorted(fams)
    print(f"\n{'offset m':>9} " + " ".join(f"f{k[0]:<1}" for k in keys) +
          "   (cells answered / total, height m)")
    answered = {k: 0 for k in keys}
    total = 0
    for radius in (0, 100, 200, 300, 500, 800, 1200, 1800):
        if radius == 0:
            points = [(0.0, 0.0)]
        else:
            points = [(radius * math.cos(math.radians(a)), radius * math.sin(math.radians(a)))
                      for a in range(0, 360, 45)]
        for dx, dy in points:
            x, y = ploc[0] + dx * 100.0, ploc[1] + dy * 100.0
            cells = []
            for k in keys:
                vals = []
                for idx, p in enumerate(proxies):
                    if (p["comps"], p["info"]) != k:
                        continue
                    r = classes[idx].call(x, y)
                    if r and r[1]:
                        vals.append(r[0] / 100.0)
                cells.append(vals)
                if vals:
                    answered[k] += 1
            total += 1
            desc = []
            for k, vals in zip(keys, cells):
                if not vals:
                    desc.append(f"f{k[0]}  --            ")
                elif len(set(round(v, 1) for v in vals)) == 1:
                    desc.append(f"f{k[0]} {len(vals):>2}/{len(fams[k]):<2} {vals[0]:8.1f}m  ")
                else:
                    desc.append(f"f{k[0]} {len(vals):>2}/{len(fams[k]):<2} {min(vals):7.1f}~{max(vals):6.1f}")
            print(f"{radius:>9} " + " ".join(desc))

    print(f"\ncoverage at {total} points: " +
          "  ".join(f"f{k[0]} {answered[k]}/{total}" for k in keys))
    for c in classes:
        c.free()
    kernel32.CloseHandle(h)
    return 0


if __name__ == "__main__":
    sys.exit(main())
