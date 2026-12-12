"""How many terrain surfaces live at one XY, and does the player's Z pick between them?

The disc draws the *highest* surface at each cell. That is right for a top-down
map, but it means a player 300 m down still sees the shallow shelf overhead -
the cave-layer problem in PLAN.md 9.1. The fix only works if one XY really does
carry several distinct surfaces, so measure that first.

For every landscape family this prints the height it gives at a grid of points
around the player, together with the player's own Z (read from the mod's log,
because the pawn helper probe_player_level.py was deleted). A family returning
something far above the player at every point is the ceiling the disc is
currently drawing instead of the floor.

Read-only: ReadProcessMemory plus one const member call per sample.

    python tools/probe_layers.py [x_m y_m z_m]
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
    """One remote-call stub per proxy, reused for every sample."""

    def __init__(self, h, this, fn):
        self.h, self.this, self.fn = h, this, fn
        self.blob = kernel32.VirtualAllocEx(h, None, 0x1000, 0x3000, 0x40)
        self.out, self.loc, self.code = (self.blob + 0x100, self.blob + 0x200,
                                         self.blob + 0x300)

    def call(self, x, y, source=2, timeout=2000, z=0.0):
        h = self.h
        wmem(h, self.loc, struct.pack("<ddd", x, y, z))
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
    if not hits:
        return None
    return tuple(float(v) for v in hits[-1])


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
        print("no world (still on the menu?)")
        return 1

    if len(sys.argv) >= 4:
        px, py, pz = (float(v) for v in sys.argv[1:4])
    else:
        got = player_from_log()
        if not got:
            print("no 'player raw:' line in the log; pass x y z in metres")
            return 1
        px, py, pz = got
    print(f"player ({px:.1f}, {py:.1f}, {pz:.1f}) m  [log]" if len(sys.argv) < 4
          else f"player ({px:.1f}, {py:.1f}, {pz:.1f}) m  [argv]")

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

    fams = {}
    for pr in proxies:
        fams.setdefault((pr["comps"], pr["info"]), []).append(pr)
    print(f"{len(proxies)} proxies in {len(fams)} families")
    for k, members in sorted(fams.items()):
        print(f"  comps={k[0]} info={k[1]:#x} n={len(members)}")
    if not proxies:
        print("no loaded landscape proxies - is the world streamed in?")
        return 1

    classes = [(pr["comps"], pr["info"],
                Height(h, pr["actor"], base + RVA_GETHEIGHT)) for pr in proxies]
    keys = sorted(fams)

    print(f"\n{'dx':>6} {'dy':>6} | " + " ".join(f"comps{k[0]}".ljust(16) for k in keys))
    print("-" * (17 + 17 * len(keys)))
    rows = []
    for radius in (0, 50, 100, 200, 300, 400, 600):
        pts = [(0.0, 0.0)] if radius == 0 else [
            (radius * math.cos(math.radians(a)), radius * math.sin(math.radians(a)))
            for a in range(0, 360, 90)]
        for dx, dy in pts:
            x, y = (px + dx) * 100.0, (py + dy) * 100.0
            cells = []
            for k in keys:
                vals = []
                for comps, info, ch in classes:
                    if (comps, info) != k:
                        continue
                    r = ch.call(x, y)
                    if r and r[1]:
                        vals.append(r[0] / 100.0)
                if not vals:
                    cells.append("--".ljust(16))
                elif len(set(round(v, 1) for v in vals)) == 1:
                    cells.append(f"{vals[0]:8.1f}m".ljust(16))
                else:
                    cells.append(f"{min(vals):6.1f}~{max(vals):6.1f}".ljust(16))
            print(f"{dx:6.0f} {dy:6.0f} | " + " ".join(cells))
            rows.append((dx, dy, cells))

    print(f"\nplayer Z {pz:8.1f} m")
    print("a surface far ABOVE this is a ceiling the disc draws instead of the floor")
    for comps, info, ch in classes:
        ch.free()
    kernel32.CloseHandle(h)
    return 0


if __name__ == "__main__":
    sys.exit(main())
