"""Walk the live world's actor lists from outside the process.

Answers two questions the minimap log cannot: does UWorld::PersistentLevel have
any actors at all, and does any of them carry one of the UClass pointers the
marker scanner resolved? If the arrays are full but no actor matches, the
scanner is querying the wrong kind of object (components rather than actors).
If the arrays are empty, GetAllActorsOfClass is pointed at the wrong world.

Read-only: every access is ReadProcessMemory.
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

# RVAs from src/offsets.h
RVA_GWORLD = 0x0DC51A08

# Member offsets from the PDB (tools/pdb_members.py)
OFF_WORLD_PERSISTENTLEVEL = 0x0030
OFF_WORLD_LEVELS = 0x01C8
OFF_LEVEL_ACTORS = 0x00A0
OFF_OBJECT_CLASS = 0x0010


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
    data = read(handle, address, 8)
    return None if data is None else int.from_bytes(data, "little")


def u32(handle, address):
    data = read(handle, address, 4)
    return None if data is None else int.from_bytes(data, "little")


def tarray(handle, address):
    """Return (data, num, max) for a TArray whose header is at `address`."""
    data = u64(handle, address)
    num = u32(handle, address + 8)
    cap = u32(handle, address + 12)
    if data is None or num is None or cap is None:
        return None, 0, 0
    return data, num, cap


def find_pid(name_part):
    TH32CS_SNAPPROCESS = 0x00000002

    class PROCESSENTRY32W(ctypes.Structure):
        _fields_ = [
            ("dwSize", wintypes.DWORD),
            ("cntUsage", wintypes.DWORD),
            ("th32ProcessID", wintypes.DWORD),
            ("th32DefaultHeapID", ctypes.POINTER(ctypes.c_ulong)),
            ("th32ModuleID", wintypes.DWORD),
            ("cntThreads", wintypes.DWORD),
            ("th32ParentProcessID", wintypes.DWORD),
            ("pcPriClassBase", ctypes.c_long),
            ("dwFlags", wintypes.DWORD),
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
    found = []
    ok = kernel32.Process32FirstW(snap, ctypes.byref(entry))
    while ok:
        if name_part.lower() in entry.szExeFile.lower():
            found.append((entry.th32ProcessID, entry.szExeFile))
        ok = kernel32.Process32NextW(snap, ctypes.byref(entry))
    kernel32.CloseHandle(snap)
    return found


class MODULEENTRY32W(ctypes.Structure):
    _fields_ = [
        ("dwSize", wintypes.DWORD),
        ("th32ModuleID", wintypes.DWORD),
        ("th32ProcessID", wintypes.DWORD),
        ("GlblcntUsage", wintypes.DWORD),
        ("ProccntUsage", wintypes.DWORD),
        ("modBaseAddr", ctypes.POINTER(ctypes.c_byte)),
        ("modBaseSize", wintypes.DWORD),
        ("hModule", wintypes.HMODULE),
        ("szModule", wintypes.WCHAR * 256),
        ("szExePath", wintypes.WCHAR * 260),
    ]


def module_base(pid):
    TH32CS_SNAPMODULE = 0x00000008
    TH32CS_SNAPMODULE32 = 0x00000010
    for fn in (kernel32.Module32FirstW, kernel32.Module32NextW):
        fn.restype = wintypes.BOOL
        fn.argtypes = [wintypes.HANDLE, ctypes.POINTER(MODULEENTRY32W)]
    snap = kernel32.CreateToolhelp32Snapshot(
        TH32CS_SNAPMODULE | TH32CS_SNAPMODULE32, pid
    )
    entry = MODULEENTRY32W()
    entry.dwSize = ctypes.sizeof(MODULEENTRY32W)
    base = 0
    have_tbs = False
    ok = kernel32.Module32FirstW(snap, ctypes.byref(entry))
    while ok:
        name = entry.szModule.lower()
        if name == "subnautica2-win64-test.exe":
            base = ctypes.cast(entry.modBaseAddr, ctypes.c_void_p).value or 0
        if name == "tbs.dll":
            have_tbs = True
        ok = kernel32.Module32NextW(snap, ctypes.byref(entry))
    kernel32.CloseHandle(snap)
    return base, have_tbs


def pick_target():
    """There can be a launcher stub plus the real game, and only the game has
    tbs.dll injected. Choose by module list, not by process order."""
    candidates = find_pid("Subnautica2-Win64-Test")
    if not candidates:
        return None, 0, False
    fallback = None
    for pid, _name in candidates:
        base, have_tbs = module_base(pid)
        if base and have_tbs:
            return pid, base, have_tbs
        if base and fallback is None:
            fallback = (pid, base, have_tbs)
    if fallback:
        return fallback
    return candidates[0][0], 0, False


def scan_level(handle, level, label, tally, known, examples):
    data, num, cap = tarray(handle, level + OFF_LEVEL_ACTORS)
    print(f"  {label}: level={level:#x} actors data={data and hex(data)} "
          f"num={num} max={cap}")
    if data is None or num <= 0 or num > 200000:
        return 0
    ptrs = read(handle, data, num * 8)
    if ptrs is None:
        print(f"    -> could not read the {num * 8} byte pointer array")
        return 0
    seen = 0
    for i in range(num):
        actor = int.from_bytes(ptrs[i * 8 : i * 8 + 8], "little")
        if actor == 0:
            continue
        cls = u64(handle, actor + OFF_OBJECT_CLASS)
        if cls is None:
            continue
        seen += 1
        tally[cls] += 1
        if cls in known:
            examples.setdefault(cls, []).append(actor)
    return seen


def main():
    pid, base, have_tbs = pick_target()
    if not pid:
        print("game process not running")
        return 1
    print(f"pid {pid} exe base {base:#x} tbs.dll={have_tbs}")
    if not base:
        print("could not locate the game image in that process")
        return 1

    handle = kernel32.OpenProcess(PROCESS_VM_READ | PROCESS_QUERY_INFORMATION, False, pid)
    if not handle:
        print(f"OpenProcess failed: {ctypes.get_last_error()}")
        return 1

    world = u64(handle, base + RVA_GWORLD)
    print(f"GWorld = {world and hex(world)}")
    if not world:
        print("GWorld is null: not in a level right now")
        return 1

    # The five UClass pointers the marker scanner resolved, from the log
    # ("marker classes: ping=... vehicle=... trident=... sub=... base=...").
    known = {}
    for text in sys.argv[1:]:
        name, _, value = text.partition("=")
        known[int(value, 0)] = name
    print(f"known classes: { {hex(k): v for k, v in known.items()} }")

    tally = Counter()
    examples = {}
    total = 0

    persistent = u64(handle, world + OFF_WORLD_PERSISTENTLEVEL)
    print(f"PersistentLevel = {persistent and hex(persistent)}")
    if persistent:
        total += scan_level(handle, persistent, "persistent", tally, known, examples)

    levels_data, levels_num, levels_max = tarray(handle, world + OFF_WORLD_LEVELS)
    print(f"Levels: data={levels_data and hex(levels_data)} num={levels_num} max={levels_max}")
    if levels_data and 0 < levels_num < 4096:
        ptrs = read(handle, levels_data, levels_num * 8)
        if ptrs:
            for i in range(levels_num):
                lvl = int.from_bytes(ptrs[i * 8 : i * 8 + 8], "little")
                if lvl:
                    total += scan_level(handle, lvl, f"level[{i}]", tally, known, examples)

    print(f"\ntotal actors with a readable class: {total}")
    if known:
        print("matches against the scanner's classes:")
        for cls, name in known.items():
            print(f"  {name:8s} {cls:#x} -> {tally.get(cls, 0)} actor(s)"
                  + (f"  e.g. {examples[cls][0]:#x}" if cls in examples else ""))

    print("\ntop classes by actor count (pointer -> count):")
    for cls, count in tally.most_common(15):
        tag = f"  <== {known[cls]}" if cls in known else ""
        print(f"  {cls:#x} -> {count}{tag}")

    kernel32.CloseHandle(handle)
    return 0


if __name__ == "__main__":
    sys.exit(main())
