"""Count live UObject instances by class, from outside the process.

GetAllActorsOfClass walks ULevel::Actors, so it only ever returns actors that
live in a level. Ping markers in Subnautica 2 are stored differently - the PDB
puts them in UUWEPingSystemComponent (a player-controller component) and
UUWEPingMarkerComponent. This script walks GUObjectArray instead, which sees
every live UObject regardless of where it is owned, and counts instances per
class pointer. If a class has instances here but zero in the level walk, the
data exists and only the access path is wrong.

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

RVA_GUOBJECTARRAY = 0x0DA89670

OFF_ARRAY_OBJOBJECTS = 0x0010   # FUObjectArray::ObjObjects
OFF_CHUNKED_OBJECTS = 0x0000    # FChunkedFixedUObjectArray::Objects
OFF_CHUNKED_MAXELEMENTS = 0x0010
OFF_CHUNKED_MAXCHUNKS = 0x0018
OFF_ITEM_OBJECT = 0x0008        # FUObjectItem::Object
OFF_OBJECT_CLASS = 0x0010       # UObjectBase::ClassPrivate

CHUNK_SIZE = 65536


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


def pick_target():
    """The launcher stub and the real game share a name; only the game has the
    proxy DLL loaded. Choose on that, never on process order."""
    candidates = find_pid("Subnautica2-Win64-Test")
    if not candidates:
        return None, 0
    TH32CS_SNAPMODULE = 0x00000008
    TH32CS_SNAPMODULE32 = 0x00000010
    for fn in (kernel32.Module32FirstW, kernel32.Module32NextW):
        fn.restype = wintypes.BOOL
        fn.argtypes = [wintypes.HANDLE, ctypes.POINTER(MODULEENTRY32W)]

    fallback = None
    for pid, _name in candidates:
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
        if base and have_tbs:
            return pid, base
        if base and fallback is None:
            fallback = (pid, base)
    return fallback if fallback else (candidates[0][0], 0)


def main():
    known = {}
    for text in sys.argv[1:]:
        name, _, value = text.partition("=")
        known[int(value, 0)] = name

    pid, base = pick_target()
    if not pid or not base:
        print("game process not found")
        return 1
    print(f"pid {pid} exe base {base:#x}")

    handle = kernel32.OpenProcess(PROCESS_VM_READ | PROCESS_QUERY_INFORMATION, False, pid)
    if not handle:
        print(f"OpenProcess failed: {ctypes.get_last_error()}")
        return 1

    # GUObjectArray is the array object itself, not a pointer to one: the symbol
    # resolves to the first field (ObjFirstGCIndex), so +0x00 is an int32 pair,
    # not an address. Reading it as a pointer gives plausible-looking garbage
    # (0xcf530000cf54), which is exactly the kind of value that wastes an hour.
    array = base + RVA_GUOBJECTARRAY
    if not u32(handle, array):
        print("GUObjectArray unreadable")
        return 1
    chunks = u64(handle, array + OFF_ARRAY_OBJOBJECTS + OFF_CHUNKED_OBJECTS)
    max_elements = u32(handle, array + OFF_ARRAY_OBJOBJECTS + OFF_CHUNKED_MAXELEMENTS)
    max_chunks = u32(handle, array + OFF_ARRAY_OBJOBJECTS + OFF_CHUNKED_MAXCHUNKS)
    print(f"GUObjectArray={array:#x} chunks={chunks and hex(chunks)} "
          f"maxElements={max_elements} maxChunks={max_chunks}")
    if not chunks or not max_elements or max_elements > 8_000_000:
        print("object array header does not look right")
        return 1

    chunk_ptrs = read(handle, chunks, min(max_chunks, 1024) * 8)
    if chunk_ptrs is None:
        print("could not read the chunk pointer table")
        return 1

    tally = Counter()
    examples = {}
    live = 0
    for slot in range(min(max_elements, 4_000_000)):
        idx, off = divmod(slot, CHUNK_SIZE)
        cp = int.from_bytes(chunk_ptrs[idx * 8 : idx * 8 + 8], "little")
        if cp == 0:
            continue
        obj = u64(handle, cp + off * 32 + OFF_ITEM_OBJECT)
        if not obj:
            continue
        cls = u64(handle, obj + OFF_OBJECT_CLASS)
        if not cls:
            continue
        live += 1
        tally[cls] += 1
        if cls in known:
            examples.setdefault(cls, []).append(obj)

    print(f"\nlive objects with a readable class: {live}")
    if known:
        print("scanner's classes, counted across ALL objects (not just level actors):")
        for cls, name in known.items():
            n = tally.get(cls, 0)
            print(f"  {name:8s} {cls:#x} -> {n}" + (f"  e.g. {examples[cls][0]:#x}" if n else ""))

    print("\ntop 15 classes by instance count:")
    for cls, count in tally.most_common(15):
        tag = f"  <== {known[cls]}" if cls in known else ""
        print(f"  {cls:#x} -> {count}{tag}")

    kernel32.CloseHandle(handle)
    return 0


if __name__ == "__main__":
    sys.exit(main())
