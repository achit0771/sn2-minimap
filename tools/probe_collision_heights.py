"""Read ULandscapeHeightfieldCollisionComponent's cached height samples.

The collision component carries the cooked heightfield directly:

    +0x0560 CollisionSizeQuads
    +0x0564 CollisionScale
    +0x0608 HeightfieldRowsCount
    +0x060C HeightfieldColumnsCount
    +0x0610 CachedHeightFieldSamples      <- TArray<...>, +0 data, +8 num, +12 max

If CachedHeightFieldSamples is populated, terrain for the minimap needs no
engine call and no texture decoding: rows x columns of numbers, which is exactly
the grid the disc wants. This only reads memory.

    python tools/probe_collision_heights.py
"""

import struct, sys
sys.path.insert(0, __file__.rsplit("\\", 1)[0])
from probe_live_classes import (kernel32, read, u64, u32, modules, find_pid,
                                NameResolver, object_name, RVA_GWORLD,
                                OFF_WORLD_PERSISTENTLEVEL, OFF_WORLD_LEVELS,
                                OFF_LEVEL_ACTORS, OFF_OBJECT_CLASS)

OFF_LP_COMPONENTS = 0x04D8
OFF_HF_ROWS, OFF_HF_COLS, OFF_HF_SAMPLES = 0x0608, 0x060C, 0x0610
OFF_HF_QUADS, OFF_HF_SCALE = 0x0560, 0x0564


def main():
    for pid, name in find_pid():
        mods = modules(pid)
        if "subnautica2-win64-test.exe" in mods:
            base = mods["subnautica2-win64-test.exe"][0]
            break
    else:
        print("game not running")
        return 1
    h = kernel32.OpenProcess(0x0410, False, pid)
    res = NameResolver(h, base)
    world = u64(h, base + RVA_GWORLD)
    levels = []
    arena, cnt = u64(h, world + OFF_WORLD_LEVELS), u32(h, world + OFF_WORLD_LEVELS + 8)
    if arena and cnt:
        raw = read(h, arena, 8 * min(cnt, 512))
        levels = [int.from_bytes(raw[i:i + 8], "little") for i in range(0, len(raw), 8)]
    p = u64(h, world + OFF_WORLD_PERSISTENTLEVEL)
    if p and p not in levels:
        levels.insert(0, p)

    total = 0
    for lv in levels:
        data, num = u64(h, lv + OFF_LEVEL_ACTORS), u32(h, lv + OFF_LEVEL_ACTORS + 8)
        if not data or not num:
            continue
        raw = read(h, data, 8 * num)
        if raw is None:
            continue
        for i in range(num):
            a = int.from_bytes(raw[i * 8:i * 8 + 8], "little")
            if not a:
                continue
            cls = u64(h, a + OFF_OBJECT_CLASS)
            nm = object_name(h, res, cls) if cls else ""
            if "HeightfieldCollision" not in nm:
                continue
            total += 1
            if total > 6:
                break
            rows, cols = u32(h, a + OFF_HF_ROWS), u32(h, a + OFF_HF_COLS)
            quads = u32(h, a + OFF_HF_QUADS)
            scale = struct.unpack("<f", read(h, a + OFF_HF_SCALE, 4))[0]
            sdata, snum = u64(h, a + OFF_HF_SAMPLES), u32(h, a + OFF_HF_SAMPLES + 8)
            print(f"\n{a:#014x}  quads={quads} scale={scale:.3f} rows={rows} cols={cols}")
            print(f"  samples data={sdata:#x} num={snum} max={u32(h, a + OFF_HF_SAMPLES + 12)}")
            if sdata and snum:
                raw4 = read(h, sdata, min(snum, 4096) * 4)
                if raw4:
                    vals = struct.unpack(f"<{len(raw4)//4}f", raw4[:len(raw4)//4*4])
                    fin = [v for v in vals if v == v]
                    print(f"  float range {min(fin):.2f}..{max(fin):.2f}"
                          f"  first 8: " + " ".join(f"{v:.2f}" for v in vals[:8]))
                    rawb = read(h, sdata, min(snum, 4096))
                    if rawb:
                        print(f"  bytes range {min(rawb)}..{max(rawb)}"
                              f"  first 8: " + " ".join(str(b) for b in rawb[:8]))
                    secbase = (u32(h, a + 0x0558), u32(h, a + 0x055C))
                    print(f"  SectionBase (from HF offsets +0x558/+0x55c) = {secbase}")
    print(f"\n{total} heightfield collision components seen")
    kernel32.CloseHandle(h)
    return 0


if __name__ == "__main__":
    sys.exit(main())
