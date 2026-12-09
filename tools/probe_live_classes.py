"""Name the classes the marker scanner resolved, and list what actually exists.

The minimap reports `raw ... = 0` for all five classes while the world holds
tens of thousands of actors, so either the class pointers are wrong or the
classes genuinely have no instances. This script settles it from outside the
process: it reads the FName of each pointer the log printed, then walks every
actor in the world and tallies the class names that actually occur.

Read-only, ReadProcessMemory only.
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
kernel32.CloseHandle.restype = wintypes.BOOL
kernel32.CloseHandle.argtypes = [wintypes.HANDLE]
kernel32.ReadProcessMemory.restype = wintypes.BOOL
kernel32.ReadProcessMemory.argtypes = [
    wintypes.HANDLE, wintypes.LPCVOID, wintypes.LPVOID,
    ctypes.c_size_t, ctypes.POINTER(ctypes.c_size_t),
]

RVA_GWORLD = 0x0DC51A08
RVA_GNAMEBLOCKSDEBUG = 0x0DEE9E40

OFF_WORLD_PERSISTENTLEVEL = 0x0030
OFF_WORLD_LEVELS = 0x01C8
OFF_LEVEL_ACTORS = 0x00A0
OFF_OBJECT_CLASS = 0x0010
OFF_OBJECT_NAME = 0x0018
OFF_STRUCT_SUPER = 0x0040
OFF_CLASS_CDO = 0x0110


def read(handle, address, size):
    buf = ctypes.create_string_buffer(size)
    got = ctypes.c_size_t(0)
    ok = kernel32.ReadProcessMemory(
        handle, ctypes.c_void_p(address), buf, size, ctypes.byref(got)
    )
    if not ok or got.value != size:
        return None
    return buf.raw


def u64(handle, address):
    d = read(handle, address, 8)
    return None if d is None else int.from_bytes(d, "little")


def u32(handle, address):
    d = read(handle, address, 4)
    return None if d is None else int.from_bytes(d, "little")


class NameResolver:
    def __init__(self, handle, base):
        self.handle = handle
        self.blocks = None
        ptr = u64(handle, base + RVA_GNAMEBLOCKSDEBUG)
        if ptr:
            raw = read(handle, ptr, 8 * 64)
            if raw:
                cand = [int.from_bytes(raw[i * 8: i * 8 + 8], "little") for i in range(64)]
                if any(cand):
                    self.blocks = cand

    def __call__(self, name_id):
        if self.blocks is None:
            return None
        block, offset = name_id >> 16, name_id & 0xFFFF
        if block >= len(self.blocks) or not self.blocks[block]:
            return None
        entry = self.blocks[block] + offset * 2
        head = read(self.handle, entry, 128)
        if head is None:
            return None
        header = int.from_bytes(head[0:2], "little")
        is_wide = header & 1
        length = (header >> 6) & 0x3FF
        if not (0 < length < 200):
            return None
        body = head[2: 2 + (length * 2 if is_wide else length)]
        try:
            return body.decode("utf-16-le" if is_wide else "latin-1")
        except Exception:
            return None


def object_name(handle, resolve, obj):
    if not obj:
        return "?"
    raw = read(handle, obj + OFF_OBJECT_NAME, 8)
    if raw is None:
        return "?"
    name_id = int.from_bytes(raw[0:4], "little")
    number = int.from_bytes(raw[4:8], "little")
    text = resolve(name_id)
    if text is None:
        return "?"
    return f"{text}_{number - 1}" if number else text


def find_pid():
    TH32CS_SNAPPROCESS = 0x00000002

    class PROCESSENTRY32W(ctypes.Structure):
        _fields_ = [
            ("dwSize", wintypes.DWORD), ("cntUsage", wintypes.DWORD),
            ("th32ProcessID", wintypes.DWORD),
            ("th32DefaultHeapID", ctypes.POINTER(ctypes.c_ulong)),
            ("th32ModuleID", wintypes.DWORD), ("cntThreads", wintypes.DWORD),
            ("th32ParentProcessID", wintypes.DWORD),
            ("pcPriClassBase", ctypes.c_long), ("dwFlags", wintypes.DWORD),
            ("szExeFile", wintypes.WCHAR * 260),
        ]

    kernel32.CreateToolhelp32Snapshot.restype = wintypes.HANDLE
    kernel32.CreateToolhelp32Snapshot.argtypes = [wintypes.DWORD, wintypes.DWORD]
    for fn in (kernel32.Process32FirstW, kernel32.Process32NextW):
        fn.restype = wintypes.BOOL
        fn.argtypes = [wintypes.HANDLE, ctypes.POINTER(PROCESSENTRY32W)]

    snap = kernel32.CreateToolhelp32Snapshot(TH32CS_SNAPPROCESS, 0)
    entry = PROCESSENTRY32W()
    entry.dwSize = ctypes.sizeof(PROCESSENTRY32W)
    out = []
    ok = kernel32.Process32FirstW(snap, ctypes.byref(entry))
    while ok:
        if "subnautica" in entry.szExeFile.lower():
            out.append((entry.th32ProcessID, entry.szExeFile))
        ok = kernel32.Process32NextW(snap, ctypes.byref(entry))
    kernel32.CloseHandle(snap)
    return out


class MODULEENTRY32W(ctypes.Structure):
    _fields_ = [
        ("dwSize", wintypes.DWORD), ("th32ModuleID", wintypes.DWORD),
        ("th32ProcessID", wintypes.DWORD), ("GlblcntUsage", wintypes.DWORD),
        ("ProccntUsage", wintypes.DWORD),
        ("modBaseAddr", ctypes.POINTER(ctypes.c_byte)),
        ("modBaseSize", wintypes.DWORD), ("hModule", wintypes.HMODULE),
        ("szModule", wintypes.WCHAR * 256), ("szExePath", wintypes.WCHAR * 260),
    ]


def modules(pid):
    TH32CS_SNAPMODULE = 0x00000008
    TH32CS_SNAPMODULE32 = 0x00000010
    for fn in (kernel32.Module32FirstW, kernel32.Module32NextW):
        fn.restype = wintypes.BOOL
        fn.argtypes = [wintypes.HANDLE, ctypes.POINTER(MODULEENTRY32W)]
    snap = kernel32.CreateToolhelp32Snapshot(TH32CS_SNAPMODULE | TH32CS_SNAPMODULE32, pid)
    entry = MODULEENTRY32W()
    entry.dwSize = ctypes.sizeof(MODULEENTRY32W)
    out = {}
    ok = kernel32.Module32FirstW(snap, ctypes.byref(entry))
    while ok:
        base = ctypes.cast(entry.modBaseAddr, ctypes.c_void_p).value or 0
        out[entry.szModule.lower()] = (base, entry.modBaseSize)
        ok = kernel32.Module32NextW(snap, ctypes.byref(entry))
    kernel32.CloseHandle(snap)
    return out


def pick_target():
    """The launcher stub shares the exe name; the real game has tbs.dll."""
    for pid, name in find_pid():
        mods = modules(pid)
        if "subnautica2-win64-test.exe" in mods and "tbs.dll" in mods:
            return pid, mods["subnautica2-win64-test.exe"][0], mods
    return None, 0, {}


def main():
    pid, base, mods = pick_target()
    if not pid:
        print("game process with tbs.dll not found")
        return 1
    handle = kernel32.OpenProcess(PROCESS_VM_READ | PROCESS_QUERY_INFORMATION, False, pid)
    if not handle:
        print(f"OpenProcess failed: {ctypes.get_last_error()}")
        return 1

    resolve = NameResolver(handle, base)
    print(f"pid {pid} base {base:#x} names: {'ok' if resolve.blocks else 'UNAVAILABLE'}")

    # 1. What are the five pointers the mod actually resolved?
    print("\n=== classes the mod resolved (from the log) ===")
    targets = {
        "ping": 0x00007FF48D15CF38,
        "vehicle": 0x00007FF48D20E6E8,
        "trident": 0x00007FF48D218F80,
        "sub": 0x00007FF48D21C450,
        "base": 0x00007FF48D161858,
    }
    for label, ptr in targets.items():
        name = object_name(handle, resolve, ptr)
        cdo = u64(handle, ptr + OFF_CLASS_CDO) if ptr else None
        superc = u64(handle, ptr + OFF_STRUCT_SUPER) if ptr else None
        supername = object_name(handle, resolve, superc) if superc else "-"
        print(f"  {label:8s} {ptr:#014x} name={name!r:34s} super={supername!r} cdo={cdo}")

    # 2. What classes do actors in the world actually have?
    world = u64(handle, base + RVA_GWORLD)
    print(f"\nGWorld = {world:#x}")
    if not world:
        print("no world")
        return 1

    levels = []
    arena = u64(handle, world + OFF_WORLD_LEVELS)
    count = u32(handle, world + OFF_WORLD_LEVELS + 8)
    if arena and count:
        for i in range(min(count, 512)):
            lv = u64(handle, arena + i * 8)
            if lv:
                levels.append(lv)
    persist = u64(handle, world + OFF_WORLD_PERSISTENTLEVEL)
    if persist and persist not in levels:
        levels.insert(0, persist)

    tally = Counter()
    seen = 0
    for lv in levels:
        data = u64(handle, lv + OFF_LEVEL_ACTORS)
        num = u32(handle, lv + OFF_LEVEL_ACTORS + 8)
        if not data or not num:
            continue
        raw = read(handle, data, 8 * num)
        if raw is None:
            continue
        for i in range(num):
            actor = int.from_bytes(raw[i * 8: i * 8 + 8], "little")
            if not actor:
                continue
            cls = u64(handle, actor + OFF_OBJECT_CLASS)
            if not cls:
                continue
            name = object_name(handle, resolve, cls)
            tally[name] += 1
            seen += 1

    print(f"actors scanned: {seen}, distinct classes: {len(tally)}")
    print("\n=== classes containing any of the searched names ===")
    needles = ("ping", "beacon", "marker", "signal", "vehicle", "trident", "submar",
               "submers", "tadpole", "base", "lifepod", "escape")
    hits = [(n, c) for n, c in tally.items()
            if any(k in n.lower() for k in needles)]
    for name, cnt in sorted(hits, key=lambda x: -x[1])[:60]:
        print(f"  {cnt:6d}  {name}")
    if not hits:
        print("  (none)")

    print("\n=== top 40 classes overall ===")
    for name, cnt in tally.most_common(40):
        print(f"  {cnt:6d}  {name}")

    kernel32.CloseHandle(handle)
    return 0


if __name__ == "__main__":
    sys.exit(main())
