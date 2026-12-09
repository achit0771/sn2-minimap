"""Walk each candidate class's inheritance chain and resolve names.

GetAllActorsOfClass only ever returns AActor-derived instances, and only those
placed in a level. The scanner currently asks for five classes and gets nothing,
so the first question is whether those five are actor classes at all. A
component class, or a class whose only live instance is the class default
object, will never match no matter how correct the call is.

Names are resolved through GNameBlocksDebug when available, so the output is
readable without a symbol for FNamePool.

Read-only: every access is ReadProcessMemory.
"""

import ctypes
import sys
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

RVA_ACTOR_STATICCLASS = 0x03979990
RVA_GNAMEBLOCKSDEBUG = 0x0DEE9E40

OFF_OBJECT_CLASS = 0x0010
OFF_OBJECT_NAME = 0x0018
OFF_STRUCT_SUPER = 0x0040
OFF_CLASS_CDO = 0x0110

MAX_SUPER_DEPTH = 40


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


class NameResolver:
    """FName -> str via the debug block array.

    UE5 packs a name id as (block << 16) | offset. FNameEntry begins with a
    uint16 header holding the length in its low 10 bits, and the characters
    follow at +2. Anything unexpected returns None rather than mojibake, so a
    wrong block array shows up as "?" instead of as plausible garbage.
    """

    def __init__(self, handle, base):
        self.handle = handle
        self.blocks = None
        ptr = u64(handle, base + RVA_GNAMEBLOCKSDEBUG)
        if ptr:
            raw = read(handle, ptr, 8 * 64)
            if raw:
                cand = [int.from_bytes(raw[i * 8 : i * 8 + 8], "little") for i in range(64)]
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
        body = head[2 : 2 + (length * 2 if is_wide else length)]
        try:
            text = body.decode("utf-16-le" if is_wide else "latin-1")
        except Exception:
            return None
        return text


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
    return f"{text}_{number}" if number else text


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
            found.append(entry.th32ProcessID)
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
    candidates = find_pid("Subnautica2-Win64-Test")
    if not candidates:
        return None, 0
    for fn in (kernel32.Module32FirstW, kernel32.Module32NextW):
        fn.restype = wintypes.BOOL
        fn.argtypes = [wintypes.HANDLE, ctypes.POINTER(MODULEENTRY32W)]
    fallback = None
    for pid in candidates:
        snap = kernel32.CreateToolhelp32Snapshot(0x00000008 | 0x00000010, pid)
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
    return fallback if fallback else (None, 0)


def main():
    pid, base = pick_target()
    if not pid:
        print("game process not found")
        return 1
    handle = kernel32.OpenProcess(PROCESS_VM_READ | PROCESS_QUERY_INFORMATION, False, pid)
    if not handle:
        print(f"OpenProcess failed: {ctypes.get_last_error()}")
        return 1

    resolve = NameResolver(handle, base)
    print(f"pid {pid} base {base:#x} name blocks: "
          f"{'resolved' if resolve.blocks else 'UNAVAILABLE'}")

    actor_class = u64(handle, base + RVA_ACTOR_STATICCLASS)
    print(f"AActor UClass = {actor_class and hex(actor_class)} "
          f"name={object_name(handle, resolve, actor_class)}")

    candidates = []
    for text in sys.argv[1:]:
        name, _, value = text.partition("=")
        candidates.append((name, int(value, 0)))

    print()
    for label, cls in candidates:
        chain_names = []
        cursor = cls
        reached_actor = False
        depth = 0
        for depth in range(MAX_SUPER_DEPTH):
            if not cursor:
                break
            if cursor == actor_class:
                reached_actor = True
                chain_names.append("AActor")
                break
            chain_names.append(object_name(handle, resolve, cursor))
            cursor = u64(handle, cursor + OFF_STRUCT_SUPER)
        cdo = u64(handle, cls + OFF_CLASS_CDO) if cls else None
        print(f"{label:8s} {cls:#x}  cdo={cdo and hex(cdo)} "
              f"is_actor={reached_actor} depth={depth}")
        print(f"         chain: {' -> '.join(chain_names)}")

    kernel32.CloseHandle(handle)
    return 0


if __name__ == "__main__":
    sys.exit(main())
