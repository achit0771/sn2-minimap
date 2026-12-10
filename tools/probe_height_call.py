"""Call ALandscapeProxy::GetHeightAtLocation out-of-process to prove the ABI.

Signature worked out from the disassembly at 0x03985520:

    void GetHeightAtLocation(this, TOptional<float>* out,
                             const FVector* location, EHeightfieldSource source)
    RCX=this  RDX=out  R8=location  R9d=source

TOptional<float> is 8 bytes: +0 float value, +4 bool bIsSet.
EHeightfieldSource: None=0 Simple=1 Complex=2 Editor=3.

Samples are taken around the *player*, not the origin - the shipped level is
nowhere near world zero, so a grid at 0,0 returns "not set" everywhere and tells
us nothing.

Only runs on StreamingProxy actors with components, and only calls a const
member function, so nothing in the target is mutated.

    python tools/probe_height_call.py [x_cm y_cm]
"""

import ctypes, struct, sys
from ctypes import wintypes

sys.path.insert(0, __file__.rsplit("\\", 1)[0])
from probe_live_classes import (kernel32, read, u64, u32, modules, find_pid,
                                NameResolver, object_name, RVA_GWORLD,
                                OFF_WORLD_PERSISTENTLEVEL, OFF_WORLD_LEVELS,
                                OFF_LEVEL_ACTORS, OFF_OBJECT_CLASS)

MEM_COMMIT_RESERVE = 0x3000
PAGE_EXECUTE_READWRITE = 0x40
OFF_LP_COMPONENTS = 0x04D8
RVA_GETHEIGHT = 0x03985520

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


def wmem(h, addr, data):
    n = ctypes.c_size_t()
    buf = ctypes.create_string_buffer(data, len(data))
    if not kernel32.WriteProcessMemory(h, addr, buf, len(data), ctypes.byref(n)):
        raise OSError(f"WriteProcessMemory {addr:#x}: {ctypes.GetLastError()}")


def rmem(h, addr, size):
    n = ctypes.c_size_t()
    buf = ctypes.create_string_buffer(size)
    if not kernel32.ReadProcessMemory(h, addr, buf, size, ctypes.byref(n)):
        return None
    return buf.raw[:n.value]


def stub_code(this, out, loc, source, fn):
    code = b"\x48\x83\xEC\x28"
    code += b"\x48\xB9" + struct.pack("<Q", this)
    code += b"\x48\xBA" + struct.pack("<Q", out)
    code += b"\x49\xB8" + struct.pack("<Q", loc)
    code += b"\x41\xB9" + struct.pack("<I", source)
    code += b"\x48\xB8" + struct.pack("<Q", fn)
    code += b"\xFF\xD0"
    code += b"\x48\x83\xC4\x28"
    code += b"\xC3"
    return code


class Caller:
    """One reusable remote stub: rewrite the immediates, re-run the thread."""

    def __init__(self, h, this, fn):
        self.h = h
        self.this = this
        self.fn = fn
        self.blob = kernel32.VirtualAllocEx(h, None, 0x1000, MEM_COMMIT_RESERVE,
                                            PAGE_EXECUTE_READWRITE)
        self.out = self.blob + 0x100
        self.loc = self.blob + 0x200
        self.code = self.blob + 0x300

    def call(self, x, y, z, source=2, timeout=2000):
        h = self.h
        wmem(h, self.loc, struct.pack("<ddd", x, y, z))
        wmem(h, self.out, b"\x00" * 8)
        wmem(h, self.code, stub_code(self.this, self.out, self.loc, source, self.fn))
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
        return val, bool(isset & 0xFF)

    def free(self):
        kernel32.VirtualFree(self.h, ctypes.c_void_p(self.blob), 0, 0x8000)


def landscapes(h, base, res):
    world = u64(h, base + RVA_GWORLD)
    levels = []
    arena, cnt = u64(h, world + OFF_WORLD_LEVELS), u32(h, world + OFF_WORLD_LEVELS + 8)
    if arena and cnt:
        raw = read(h, arena, 8 * min(cnt, 512))
        levels = [int.from_bytes(raw[i:i + 8], "little") for i in range(0, len(raw), 8)]
    p = u64(h, world + OFF_WORLD_PERSISTENTLEVEL)
    if p and p not in levels:
        levels.insert(0, p)
    out = []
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
            nm = object_name(h, res, cls) if cls else "?"
            if "landscape" not in nm.lower():
                continue
            cnum = u32(h, a + OFF_LP_COMPONENTS + 8)
            out.append((a, nm, cnum))
    return out


def main():
    px = float(sys.argv[1]) if len(sys.argv) > 2 else -337310.0
    py = float(sys.argv[2]) if len(sys.argv) > 2 else 434500.0

    for pid, name in find_pid():
        mods = modules(pid)
        if "subnautica2-win64-test.exe" in mods:
            base = mods["subnautica2-win64-test.exe"][0]
            break
    else:
        print("game not running")
        return 1
    h = kernel32.OpenProcess(0x1F0FFF, False, pid)
    if not h:
        print("OpenProcess failed")
        return 1
    res = NameResolver(h, base)
    fn = base + RVA_GETHEIGHT

    cands = [c for c in landscapes(h, base, res) if c[2] > 0]
    print(f"proxies with components: {len(cands)}  sampling around ({px:.0f}, {py:.0f})")

    for src in (1, 2):
        print(f"\n--- EHeightfieldSource = {src}")
        for a, nm, cnum in cands[:2]:
            c = Caller(h, a, fn)
            print(f"\n{nm} @ {a:#x} comps={cnum}")
            for gy in range(-2, 3):
                row = []
                for gx in range(-2, 3):
                    r = c.call(px + gx * 4000.0, py + gy * 4000.0, 0.0, src)
                    if r is None:
                        row.append("   err  ")
                    else:
                        v, s = r
                        row.append(f"{v:7.1f}{'*' if s else ' '}")
                print("   " + " ".join(row))
            c.free()
    kernel32.CloseHandle(h)
    return 0


if __name__ == "__main__":
    sys.exit(main())
