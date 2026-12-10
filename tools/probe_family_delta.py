"""Two landscapes, same XY, 284 m apart: two frames or two terrains?

If the gap is a constant it is one heightfield answered in two vertical frames,
and a per-family offset is the whole fix. If the gap varies with position they
are different geometry, and picking the wrong one would paint a plausible but
wrong seabed - so the sampler would need a real discriminator instead.

Also records where each family declines to answer, which is what tells apart a
local streaming landscape from a broad coarse one.

Read-only.

    python tools/probe_family_delta.py
"""

import ctypes, struct, sys
from ctypes import wintypes

sys.path.insert(0, __file__.rsplit("\\", 1)[0])
from probe_live_classes import (kernel32, read, u64, u32, modules, find_pid,
                               NameResolver, object_name, RVA_GWORLD,
                               OFF_WORLD_PERSISTENTLEVEL, OFF_WORLD_LEVELS,
                               OFF_LEVEL_ACTORS, OFF_OBJECT_CLASS)

RVA_GETHEIGHT = 0x03985520
OFF_LP_COMPONENTS = 0x04D8
OFF_LP_INFO = 0x02E8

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

    levels = []
    arena, cnt = u64(h, world + OFF_WORLD_LEVELS), u32(h, world + OFF_WORLD_LEVELS + 8)
    if arena and cnt:
        raw = read(h, arena, 8 * min(cnt, 512))
        levels = [int.from_bytes(raw[i:i + 8], "little") for i in range(0, len(raw), 8)]
    p = u64(h, world + OFF_WORLD_PERSISTENTLEVEL)
    if p:
        levels.insert(0, p)

    wide, local = None, None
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
            cnum = u32(h, a + OFF_LP_COMPONENTS + 8)
            if u64(h, a + OFF_LP_INFO) == 0:
                continue
            if cnum > 1 and wide is None:
                wide = a
            elif cnum == 1 and local is None:
                local = a
    if wide is None or local is None:
        print(f"need both families: wide={wide} local={local}")
        return 1
    print(f"wide proxy  (comps>1): {wide:#x}")
    print(f"local proxy (comps=1): {local:#x}")

    fn = base + RVA_GETHEIGHT
    cw, cl = Height(h, wide, fn), Height(h, local, fn)

    px, py = -336600.0, 433900.0
    print(f"\n{'dx':>7} {'dy':>7} | {'wide':>10} {'local':>10} | {'delta':>8}")
    deltas = []
    for dy in (-40000.0, -20000.0, 0.0, 20000.0, 40000.0):
        for dx in (-40000.0, -20000.0, 0.0, 20000.0, 40000.0):
            x, y = px + dx, py + dy
            rw = cw.call(x, y)
            rl = cl.call(x, y)
            sw = f"{rw[0]/100.0:10.1f}" if rw and rw[1] else "        --"
            sl = f"{rl[0]/100.0:10.1f}" if rl and rl[1] else "        --"
            if rw and rw[1] and rl and rl[1]:
                d = (rw[0] - rl[0]) / 100.0
                deltas.append(d)
                print(f"{dx/100:7.0f} {dy/100:7.0f} | {sw} {sl} | {d:8.1f}")
            else:
                print(f"{dx/100:7.0f} {dy/100:7.0f} | {sw} {sl} |      n/a")
    cw.free()
    cl.free()

    if deltas:
        print(f"\ndelta: n={len(deltas)} min {min(deltas):.1f} max {max(deltas):.1f} "
              f"range {max(deltas)-min(deltas):.1f} m  mean {sum(deltas)/len(deltas):.1f}")
    kernel32.CloseHandle(h)
    return 0


if __name__ == "__main__":
    sys.exit(main())
