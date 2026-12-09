"""Dump every live actor class, and locate an actor's world position empirically.

Two needs:
  1. Pick the classes that actually mean "one beacon", "one base", "one vehicle"
     in this build. The native roots the mod asks for have no instances, so the
     real answer is among the blueprint classes - print all of them.
  2. Read a position without guessing struct offsets: scan the player pawn for
     the coordinate the log reports and print the offset that matched.

Usage:
    probe_dump.py                 list all classes with counts
    probe_dump.py --find-loc      also scan the pawn for its location offset
"""

import ctypes
import sys
from collections import Counter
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
OFF_STRUCT_SUPER = 0x0040


def read(h, addr, size):
    buf = ctypes.create_string_buffer(size)
    got = ctypes.c_size_t(0)
    if not kernel32.ReadProcessMemory(h, ctypes.c_void_p(addr), buf, size, ctypes.byref(got)):
        return None
    return buf.raw if got.value == size else None


def u64(h, addr):
    d = read(h, addr, 8)
    return None if d is None else int.from_bytes(d, "little")


def u32(h, addr):
    d = read(h, addr, 4)
    return None if d is None else int.from_bytes(d, "little")


class Names:
    def __init__(self, h, base):
        self.h = h
        self.blocks = []
        ptr = u64(h, base + RVA_GNAMEBLOCKSDEBUG)
        if ptr:
            raw = read(h, ptr, 8 * 64)
            if raw:
                self.blocks = [int.from_bytes(raw[i * 8:i * 8 + 8], "little") for i in range(64)]

    def __call__(self, name_id):
        block, off = name_id >> 16, name_id & 0xFFFF
        if block >= len(self.blocks) or not self.blocks[block]:
            return None
        head = read(self.h, self.blocks[block] + off * 2, 128)
        if head is None:
            return None
        header = int.from_bytes(head[0:2], "little")
        wide, length = header & 1, (header >> 6) & 0x3FF
        if not (0 < length < 200):
            return None
        body = head[2:2 + (length * 2 if wide else length)]
        try:
            return body.decode("utf-16-le" if wide else "latin-1")
        except Exception:
            return None


def name_of(h, names, obj):
    if not obj:
        return "?"
    raw = read(h, obj + OFF_OBJECT_NAME, 8)
    if raw is None:
        return "?"
    text = names(int.from_bytes(raw[0:4], "little"))
    number = int.from_bytes(raw[4:8], "little")
    if text is None:
        return "?"
    return f"{text}_{number - 1}" if number else text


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

    snap = kernel32.CreateToolhelp32Snapshot(0x00000002, 0)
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
    want_loc = "--find-loc" in sys.argv
    pid, base = pick()
    if not pid:
        print("no instrumented game process")
        return 1
    h = kernel32.OpenProcess(PROCESS_VM_READ | PROCESS_QUERY_INFORMATION, False, pid)
    names = Names(h, base)
    world = u64(h, base + RVA_GWORLD)

    levels = []
    arena = u64(h, world + OFF_WORLD_LEVELS)
    count = u32(h, world + OFF_WORLD_LEVELS + 8)
    if arena and count:
        for i in range(min(count, 512)):
            lv = u64(h, arena + i * 8)
            if lv:
                levels.append(lv)
    if u64(h, world + OFF_WORLD_PERSISTENTLEVEL):
        levels.append(u64(h, world + OFF_WORLD_PERSISTENTLEVEL))

    tally = Counter()
    actors = []
    for lv in levels:
        data = u64(h, lv + OFF_LEVEL_ACTORS)
        num = u32(h, lv + OFF_LEVEL_ACTORS + 8)
        if not data or not num:
            continue
        raw = read(h, data, 8 * num)
        if raw is None:
            continue
        for i in range(num):
            actor = int.from_bytes(raw[i * 8:i * 8 + 8], "little")
            if not actor:
                continue
            cls = u64(h, actor + OFF_OBJECT_CLASS)
            if not cls:
                continue
            tally[name_of(h, names, cls)] += 1
            actors.append((actor, cls))

    for name, cnt in tally.most_common():
        print(f"{cnt:6d}  {name}")

    if want_loc:
        # The pawn address appears in the mod's log; find it by scanning for the
        # player class instead of trusting a pasted address.
        pawn_classes = [c for c in set(cls for _, cls in actors)
                        if "Character" in name_of(h, names, c)]
        print("\ncharacter classes:", [name_of(h, names, c) for c in pawn_classes])
        for cls in pawn_classes:
            for actor, ac in actors:
                if ac != cls:
                    continue
                block = read(h, actor, 0x800)
                if block is None:
                    continue
                print(f"\nscanning {name_of(h, names, cls)} {actor:#x} for doubles")
                hits = []
                for off in range(0, 0x800 - 24, 8):
                    try:
                        vals = [int.from_bytes(block[off + k * 8:off + k * 8 + 8],
                                               "little", signed=True)
                                for k in range(3)]
                    except Exception:
                        continue
                    # cm-scale coordinates: all three within +-1e7 cm (100 km)
                    if all(abs(v) > 100 and abs(v) < 10_000_000 for v in vals[1:]):
                        hits.append((off, [v / 100.0 for v in vals]))
                for off, vals in hits[:20]:
                    print(f"  +{off:#05x}  ({vals[0]:.1f}, {vals[1]:.1f}, {vals[2]:.1f}) m")
                break
            break

    kernel32.CloseHandle(h)
    return 0


if __name__ == "__main__":
    sys.exit(main())
