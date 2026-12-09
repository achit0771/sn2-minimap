"""Locate a coordinate triple by value.

Guessing struct offsets has now failed twice (transform layout changed, root
component offset unverified). This does the opposite: it searches the whole
actor, and the whole root component, for the triple the mod logged, and reports
every offset where -X,-Y,-Z (in cm) appears. Whatever offset wins is the one the
scanner should read.

Usage:
    probe_scan.py -3356.3 4333.7 -13.0
"""

import ctypes
import sys
from ctypes import wintypes

kernel32 = ctypes.WinDLL("kernel32", use_last_error=True)
PROCESS_VM_READ = 0x0010
PROCESS_QUERY_INFORMATION = 0x0400

kernel32.OpenProcess.restype = wintypes.HANDLE
kernel32.OpenProcess.argtypes = [wintypes.DWORD, wintypes.BOOL, wintypes.DWORD]
kernel32.ReadProcessMemory.restype = wintypes.BOOL
kernel32.ReadProcessMemory.argtypes = [
    wintypes.HANDLE, wintypes.LPCVOID, wintypes.LPVOID,
    ctypes.c_size_t, ctypes.POINTER(ctypes.c_size_t)]
kernel32.CloseHandle.argtypes = [wintypes.HANDLE]

RVA_GWORLD = 0x0DC51A08
RVA_GNAMEBLOCKSDEBUG = 0x0DEE9E40
OFF_WORLD_PERSISTENTLEVEL = 0x0030
OFF_WORLD_LEVELS = 0x01C8
OFF_LEVEL_ACTORS = 0x00A0
OFF_OBJECT_CLASS = 0x0010
OFF_OBJECT_NAME = 0x0018
OFF_ACTOR_ROOT = 0x01C0


def read(h, addr, size):
    buf = ctypes.create_string_buffer(size)
    got = ctypes.c_size_t(0)
    if not kernel32.ReadProcessMemory(h, ctypes.c_void_p(addr), buf, size, ctypes.byref(got)):
        return None
    return buf.raw if got.value == size else None


def u64(h, a):
    d = read(h, a, 8)
    return None if d is None else int.from_bytes(d, "little")


def u32(h, a):
    d = read(h, a, 4)
    return None if d is None else int.from_bytes(d, "little")


class Names:
    def __init__(self, h, base):
        self.h = h
        self.blocks = []
        ptr = u64(h, base + RVA_GNAMEBLOCKSDEBUG)
        if ptr:
            raw = read(h, ptr, 8 * 64)
            if raw:
                self.blocks = [int.from_bytes(raw[i*8:i*8+8], "little") for i in range(64)]

    def __call__(self, nid):
        b, off = nid >> 16, nid & 0xFFFF
        if b >= len(self.blocks) or not self.blocks[b]:
            return None
        head = read(self.h, self.blocks[b] + off * 2, 128)
        if head is None:
            return None
        hdr = int.from_bytes(head[0:2], "little")
        wide, ln = hdr & 1, (hdr >> 6) & 0x3FF
        if not (0 < ln < 200):
            return None
        try:
            return head[2:2 + (ln*2 if wide else ln)].decode("utf-16-le" if wide else "latin-1")
        except Exception:
            return None


def name_of(h, names, obj):
    if not obj:
        return "?"
    raw = read(h, obj + OFF_OBJECT_NAME, 8)
    if raw is None:
        return "?"
    t = names(int.from_bytes(raw[0:4], "little"))
    n = int.from_bytes(raw[4:8], "little")
    if t is None:
        return "?"
    return f"{t}_{n-1}" if n else t


class MODULEENTRY32W(ctypes.Structure):
    _fields_ = [("dwSize", wintypes.DWORD), ("th32ModuleID", wintypes.DWORD),
                ("th32ProcessID", wintypes.DWORD), ("GlblcntUsage", wintypes.DWORD),
                ("ProccntUsage", wintypes.DWORD),
                ("modBaseAddr", ctypes.POINTER(ctypes.c_byte)),
                ("modBaseSize", wintypes.DWORD), ("hModule", wintypes.HMODULE),
                ("szModule", wintypes.WCHAR * 256), ("szExePath", wintypes.WCHAR * 260)]


class PROCESSENTRY32W(ctypes.Structure):
    _fields_ = [("dwSize", wintypes.DWORD), ("cntUsage", wintypes.DWORD),
                ("th32ProcessID", wintypes.DWORD),
                ("th32DefaultHeapID", ctypes.POINTER(ctypes.c_ulong)),
                ("th32ModuleID", wintypes.DWORD), ("cntThreads", wintypes.DWORD),
                ("th32ParentProcessID", wintypes.DWORD),
                ("pcPriClassBase", ctypes.c_long), ("dwFlags", wintypes.DWORD),
                ("szExeFile", wintypes.WCHAR * 260)]


def pick():
    kernel32.CreateToolhelp32Snapshot.restype = wintypes.HANDLE
    kernel32.CreateToolhelp32Snapshot.argtypes = [wintypes.DWORD, wintypes.DWORD]
    for fn in (kernel32.Module32FirstW, kernel32.Module32NextW):
        fn.restype = wintypes.BOOL
        fn.argtypes = [wintypes.HANDLE, ctypes.POINTER(MODULEENTRY32W)]
    for fn in (kernel32.Process32FirstW, kernel32.Process32NextW):
        fn.restype = wintypes.BOOL
        fn.argtypes = [wintypes.HANDLE, ctypes.POINTER(PROCESSENTRY32W)]

    snap = kernel32.CreateToolhelp32Snapshot(2, 0)
    pe = PROCESSENTRY32W()
    pe.dwSize = ctypes.sizeof(PROCESSENTRY32W)
    pids = []
    ok = kernel32.Process32FirstW(snap, ctypes.byref(pe))
    while ok:
        if "subnautica" in pe.szExeFile.lower():
            pids.append(pe.th32ProcessID)
        ok = kernel32.Process32NextW(snap, ctypes.byref(pe))
    kernel32.CloseHandle(snap)
    for pid in pids:
        snap = kernel32.CreateToolhelp32Snapshot(0x18, pid)
        me = MODULEENTRY32W()
        me.dwSize = ctypes.sizeof(MODULEENTRY32W)
        found = {}
        ok = kernel32.Module32FirstW(snap, ctypes.byref(me))
        while ok:
            found[me.szModule.lower()] = ctypes.cast(me.modBaseAddr, ctypes.c_void_p).value or 0
            ok = kernel32.Module32NextW(snap, ctypes.byref(me))
        kernel32.CloseHandle(snap)
        if "subnautica2-win64-test.exe" in found and "tbs.dll" in found:
            return pid, found["subnautica2-win64-test.exe"]
    return None, 0


def main():
    if len(sys.argv) < 4:
        print("usage: probe_scan.py X Y Z   (metres, from the mod log)")
        return 2
    want = [float(v) * 100.0 for v in sys.argv[1:4]]

    pid, base = pick()
    if not pid:
        print("no instrumented game process")
        return 1
    h = kernel32.OpenProcess(PROCESS_VM_READ | PROCESS_QUERY_INFORMATION, False, pid)
    names = Names(h, base)
    world = u64(h, base + RVA_GWORLD)

    levels = []
    arena = u64(h, world + OFF_WORLD_LEVELS)
    cnt = u32(h, world + OFF_WORLD_LEVELS + 8)
    if arena and cnt:
        for i in range(min(cnt, 512)):
            lv = u64(h, arena + i * 8)
            if lv:
                levels.append(lv)
    p = u64(h, world + OFF_WORLD_PERSISTENTLEVEL)
    if p:
        levels.append(p)

    target = None
    for lv in levels:
        data = u64(h, lv + OFF_LEVEL_ACTORS)
        num = u32(h, lv + OFF_LEVEL_ACTORS + 8)
        if not data or not num:
            continue
        raw = read(h, data, 8 * num)
        if raw is None:
            continue
        for i in range(num):
            actor = int.from_bytes(raw[i*8:i*8+8], "little")
            if not actor:
                continue
            cname = name_of(h, names, u64(h, actor + OFF_OBJECT_CLASS))
            if "Character" in cname:
                target = (actor, cname)
                break
        if target:
            break

    if not target:
        print("no character found")
        return 1
    actor, cname = target
    root = u64(h, actor + OFF_ACTOR_ROOT)
    print(f"character {cname} actor {actor:#x} root {root:#x}")
    print(f"looking for ({want[0]:.0f}, {want[1]:.0f}, {want[2]:.0f}) cm\n")

    def scan(label, addr, size):
        block = read(h, addr, size)
        if block is None:
            print(f"{label}: unreadable")
            return
        found = 0
        for off in range(0, size - 24, 8):
            vals = [int.from_bytes(block[off+k*8:off+k*8+8], "little", signed=True)
                    for k in range(3)]
            if all(abs(vals[k] - want[k]) < 2000 for k in range(3)):
                print(f"  {label} +{off:#05x}  "
                      f"({vals[0]/100:.1f}, {vals[1]/100:.1f}, {vals[2]/100:.1f}) m")
                found += 1
                if found > 12:
                    print("  ...")
                    return
        if not found:
            print(f"  {label}: no match in {size:#x} bytes")

    scan("actor", actor, 0x800)
    if root:
        scan("root ", root, 0x800)

    kernel32.CloseHandle(h)
    return 0


if __name__ == "__main__":
    sys.exit(main())
