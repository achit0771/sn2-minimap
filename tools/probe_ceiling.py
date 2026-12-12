"""How much of the disc is ceiling rather than floor?

sampleWorld keeps the highest surface at each XY. That is right for a top-down
map, but if any cell's highest surface sits ABOVE the player, the disc is
drawing something over the player's head - a cave roof or an overhang - and the
player reads it as "the map is wrong about where I am".

This walks a square grid around the player and counts how many cells answer
above the player's own Z, by how much, and where they are. A flat open-water
spot should score near zero; a cave should score high.

Read-only: ReadProcessMemory plus one const member call per sample.

    python tools/probe_ceiling.py [half_width_m]
"""

import ctypes, struct, sys, math, re, os
from ctypes import wintypes

sys.path.insert(0, __file__.rsplit("\\", 1)[0])
from probe_live_classes import (kernel32, read, u64, u32, modules, find_pid,
                                NameResolver, object_name, RVA_GWORLD,
                                OFF_WORLD_PERSISTENTLEVEL, OFF_WORLD_LEVELS,
                                OFF_LEVEL_ACTORS, OFF_OBJECT_CLASS)

RVA_GETHEIGHT = 0x03985520
OFF_LP_COMPONENTS = 0x04D8
OFF_LP_INFO = 0x02E8
LOG = ("D:/steam/steamapps/common/Subnautica2/Subnautica2/Binaries/Win64/"
       "mods/sn2-minimap/sn2minimap.log")

kernel32.VirtualAllocEx.restype = ctypes.c_void_p
kernel32.VirtualAllocEx.argtypes = [wintypes.HANDLE, ctypes.c_void_p,
                                    ctypes.c_size_t, wintypes.DWORD, wintypes.DWORD]
kernel32.WriteProcessMemory.argtypes = [wintypes.HANDLE, ctypes.c_void_p,
                                        ctypes.c_void_p, ctypes.c_size_t,
                                        ctypes.POINTER(ctypes.c_size_t)]
kernel32.ReadProcessMemory.argtypes = [wintypes.HANDLE, ctypes.c_void_p,
                                       ctypes.c_void_p, ctypes.c_size_t,
                                       ctypes.POINTER(ctypes.c_size_t)]
kernel32.CreateRemoteThread.restype = wintypes.HANDLE
kernel32.CreateRemoteThread.argtypes = [wintypes.HANDLE, ctypes.c_void_p,
                                        ctypes.c_size_t, ctypes.c_void_p,
                                        ctypes.c_void_p, wintypes.DWORD,
                                        ctypes.POINTER(wintypes.DWORD)]
kernel32.WaitForSingleObject.argtypes = [wintypes.HANDLE, wintypes.DWORD]
kernel32.VirtualFree.argtypes = [wintypes.HANDLE, ctypes.c_void_p,
                                 ctypes.c_size_t, wintypes.DWORD]


def rmem(h, addr, size):
    n = ctypes.c_size_t()
    buf = ctypes.create_string_buffer(size)
    if not kernel32.ReadProcessMemory(h, addr, buf, size, ctypes.byref(n)):
        return None
    return buf.raw[:n.value]


def wmem(h, addr, data):
    n = ctypes.c_size_t()
    buf = ctypes.create_string_buffer(data, len(data))
    kernel32.WriteProcessMemory(h, addr, buf, len(data), ctypes.byref(n))


class Height:
    def __init__(self, h, this, fn):
        self.h, self.this, self.fn = h, this, fn
        self.blob = kernel32.VirtualAllocEx(h, None, 0x1000, 0x3000, 0x40)
        self.out, self.loc, self.code = (self.blob + 0x100, self.blob + 0x200,
                                         self.blob + 0x300)

    def call(self, x, y, source=2, timeout=2000):
        h = self.h
        wmem(h, self.loc, struct.pack("<ddd", x, y, 0.0))
        wmem(h, self.out, b"\x00" * 8)
        code = b"\x48\x83\xEC\x28"
        code += b"\x48\xB9" + struct.pack("<Q", self.this)
        code += b"\x48\xBA" + struct.pack("<Q", self.out)
        code += b"\x49\xB8" + struct.pack("<Q", self.loc)
        code += b"\x41\xB9" + struct.pack("<I", source)
        code += b"\x48\xB8" + struct.pack("<Q", self.fn)
        code += b"\xFF\xD0" + b"\x48\x83\xC4\x28\xC3"
        wmem(h, self.code, code)
        tid = wintypes.DWORD()
        th = kernel32.CreateRemoteThread(h, None, 0, ctypes.c_void_p(self.code),
                                         None, 0, ctypes.byref(tid))
        if not th:
            return None
        kernel32.WaitForSingleObject(th, timeout)
        kernel32.CloseHandle(th)
        raw = rmem(h, self.out, 8)
        if raw is None:
            return None
        val, isset = struct.unpack("<fI", raw)
        return (val, True) if (isset & 0xFF) else (val, False)

    def free(self):
        kernel32.VirtualFree(self.h, ctypes.c_void_p(self.blob), 0, 0x8000)


PLAYER = re.compile(r"player raw: X=(-?[\d.]+) Y=(-?[\d.]+) Z=(-?[\d.]+)")


def player_from_log():
    if not os.path.exists(LOG):
        return None
    with open(LOG, "rb") as fh:
        fh.seek(0, os.SEEK_END)
        fh.seek(max(0, fh.tell() - 400000))
        text = fh.read().decode("utf-8", "replace")
    hits = PLAYER.findall(text)
    return tuple(float(v) for v in hits[-1]) if hits else None


def main():
    half = float(sys.argv[1]) if len(sys.argv) > 1 else 200.0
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
        print("no world (still on the menu?)")
        return 1
    got = player_from_log()
    if not got:
        print("no 'player raw:' line in the log")
        return 1
    px, py, pz = got
    print(f"player ({px:.1f}, {py:.1f}, {pz:.1f}) m, scanning +/-{half:.0f} m\n")

    proxies = []
    levels = []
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
    if not proxies:
        print("no loaded landscape proxies")
        return 1
    classes = [Height(h, pr["actor"], base + RVA_GETHEIGHT) for pr in proxies]

    step = 10.0
    n = int(half * 2 / step) + 1
    answered = above = below = missing = 0
    worst_above = None
    buckets = {}
    grid = []
    for iy in range(n):
        row = []
        for ix in range(n):
            dx = -half + ix * step
            dy = -half + iy * step
            x, y = (px + dx) * 100.0, (py + dy) * 100.0
            best, have = None, False
            for ch in classes:
                r = ch.call(x, y)
                if r and r[1]:
                    z = r[0] / 100.0
                    if abs(z) < 1e9 and (not have or z > best):
                        best, have = z, True
            if not have:
                missing += 1
                row.append(" ")
                continue
            answered += 1
            d = best - pz            # >0 means the surface is over the player's head
            if d > 0.5:
                above += 1
                row.append("#")
                if worst_above is None or d > worst_above[0]:
                    worst_above = (d, dx, dy, best)
                buckets[int(d // 10) * 10] = buckets.get(int(d // 10) * 10, 0) + 1
            else:
                below += 1
                row.append(".")
        grid.append("".join(row))

    print(f"samples {answered + missing}  answered {answered}  missing {missing}")
    print(f"surface ABOVE player : {above:5d}  ({100.0*above/max(1,answered):.1f}% of answered)")
    print(f"surface below player : {below:5d}  ({100.0*below/max(1,answered):.1f}%)")
    if worst_above:
        d, dx, dy, best = worst_above
        print(f"highest ceiling      : +{d:.1f} m at ({dx:+.0f}, {dy:+.0f}) m, surface {best:.1f} m")
    if buckets:
        print("ceiling height histogram (m above the player):")
        for k in sorted(buckets):
            print(f"  {k:4d}..{k+10:4d} : {'*' * max(1, buckets[k] * 60 // max(1, above))} {buckets[k]}")

    print(f"\nmap ('#' = surface above the player, '.' = below, ' ' = no data), "
          f"cell {step:.0f} m, north is up:")
    for row in grid:
        print("  " + row)

    for ch in classes:
        ch.free()
    kernel32.CloseHandle(h)
    return 0


if __name__ == "__main__":
    sys.exit(main())
