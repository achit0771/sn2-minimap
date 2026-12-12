"""Does GetHeightAtLocation care about Z or the source argument?

probe_layers.py showed the two families are two different terrains, not two
layers of one column, so "ask each family and keep the highest" cannot tell a
cave floor from the ceiling above it. The remaining cheap question: does the
engine itself let you ask for a specific layer, either by the Z in the location
vector or by the `source` argument?

If neither moves the answer, the only honest option is a manual depth slice
(the player picks a band), because there is no way to ask "what floor is at
-320 m here".

Read-only.

    python tools/probe_zslice.py [x_m y_m z_m]
"""

import ctypes, struct, sys, math, os
from ctypes import wintypes

sys.path.insert(0, __file__.rsplit("\\", 1)[0])
from probe_layers import Height, RVA_GETHEIGHT, OFF_LP_COMPONENTS, OFF_LP_INFO
from probe_live_classes import (kernel32, read, u64, u32, modules, find_pid,
                                NameResolver, object_name, RVA_GWORLD,
                                OFF_WORLD_PERSISTENTLEVEL, OFF_WORLD_LEVELS,
                                OFF_LEVEL_ACTORS, OFF_OBJECT_CLASS)

LOG = ("D:/steam/steamapps/common/Subnautica2/Subnautica2/Binaries/Win64/"
       "mods/sn2-minimap/sn2minimap.log")


def player_from_log():
    import re
    if not os.path.exists(LOG):
        return None
    with open(LOG, "rb") as fh:
        fh.seek(0, os.SEEK_END)
        fh.seek(max(0, fh.tell() - 400000))
        text = fh.read().decode("utf-8", "replace")
    hits = re.findall(r"player raw: X=(-?[0-9.]+) Y=(-?[0-9.]+) Z=(-?[0-9.]+)", text)
    return tuple(float(v) for v in hits[-1]) if hits else None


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
    if not world:
        print("no world")
        return 1

    if len(sys.argv) >= 4:
        px, py, pz = (float(v) for v in sys.argv[1:4])
    else:
        got = player_from_log()
        if not got:
            print("no player line; pass x y z")
            return 1
        px, py, pz = got
    print(f"player ({px:.1f}, {py:.1f}, {pz:.1f}) m")

    proxies, levels = [], []
    arena, cnt = u64(h, world + OFF_WORLD_LEVELS), u32(h, world + OFF_WORLD_LEVELS + 8)
    if arena and cnt:
        raw = read(h, arena, 8 * min(cnt, 512))
        levels = [int.from_bytes(raw[i:i + 8], "little") for i in range(0, len(raw), 8)]
    p = u64(h, world + OFF_WORLD_PERSISTENTLEVEL)
    if p:
        levels.insert(0, p)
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
            nm = object_name(h, res, cls) if cls else "?"
            if "landscape" not in nm.lower():
                continue
            comps = u32(h, a + OFF_LP_COMPONENTS + 8)
            info = u64(h, a + OFF_LP_INFO)
            if comps == 0 or not info:
                continue
            proxies.append({"actor": a, "comps": comps, "info": info})

    # one representative proxy per family
    seen, reps = set(), []
    for pr in proxies:
        k = (pr["comps"], pr["info"])
        if k in seen:
            continue
        seen.add(k)
        reps.append((k, Height(h, pr["actor"], base + RVA_GETHEIGHT)))

    probes = [(0.0, 0.0), (100.0, 0.0), (0.0, 100.0), (-100.0, 0.0), (0.0, -100.0)]
    zs = [0.0, -10000.0, -30000.0, -60000.0]
    sources = [0, 1, 2, 3]

    for (comps, info), ch in reps:
        print(f"\n=== family comps={comps} info={info:#x} ===")
        print("  z(cm)  | " + "  ".join(f"src{s}" for s in sources))
        for zc in zs:
            for dx, dy in probes:
                x, y = (px + dx) * 100.0, (py + dy) * 100.0
                outs = []
                for s in sources:
                    r = ch.call(x, y, source=s, z=zc)
                    outs.append(f"{r[0]/100.0:8.1f}" if (r and r[1]) else "      --")
                print(f"  {zc:7.0f} d({dx:5.0f},{dy:5.0f}) | " + "  ".join(outs))
        ch.free()
    kernel32.CloseHandle(h)
    return 0


if __name__ == "__main__":
    sys.exit(main())
