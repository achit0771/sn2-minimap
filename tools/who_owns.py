"""List loaded modules of the game process and resolve which module owns a
given absolute address. Used to check whether the MinHook jump targets land in
our tbs.dll or in somebody else's DLL that hooked the same function."""

import ctypes
import sys
from ctypes import wintypes

kernel32 = ctypes.WinDLL("kernel32", use_last_error=True)
TH32CS_SNAPPROCESS = 0x00000002
TH32CS_SNAPMODULE = 0x00000008
TH32CS_SNAPMODULE32 = 0x00000010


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


class MODULEENTRY32W(ctypes.Structure):
    _fields_ = [
        ("dwSize", wintypes.DWORD), ("th32ModuleID", wintypes.DWORD),
        ("th32ProcessID", wintypes.DWORD), ("GlblcntUsage", wintypes.DWORD),
        ("ProccntUsage", wintypes.DWORD),
        ("modBaseAddr", ctypes.POINTER(ctypes.c_byte)),
        ("modBaseSize", wintypes.DWORD), ("hModule", wintypes.HMODULE),
        ("szModule", wintypes.WCHAR * 256), ("szExePath", wintypes.WCHAR * 260),
    ]


def main():
    kernel32.CreateToolhelp32Snapshot.restype = wintypes.HANDLE
    kernel32.CreateToolhelp32Snapshot.argtypes = [wintypes.DWORD, wintypes.DWORD]
    kernel32.Process32FirstW.argtypes = [wintypes.HANDLE, ctypes.POINTER(PROCESSENTRY32W)]
    kernel32.Process32NextW.argtypes = [wintypes.HANDLE, ctypes.POINTER(PROCESSENTRY32W)]
    kernel32.Module32FirstW.argtypes = [wintypes.HANDLE, ctypes.POINTER(MODULEENTRY32W)]
    kernel32.Module32NextW.argtypes = [wintypes.HANDLE, ctypes.POINTER(MODULEENTRY32W)]

    snap = kernel32.CreateToolhelp32Snapshot(TH32CS_SNAPPROCESS, 0)
    entry = PROCESSENTRY32W()
    entry.dwSize = ctypes.sizeof(PROCESSENTRY32W)
    pid = 0
    ok = kernel32.Process32FirstW(snap, ctypes.byref(entry))
    while ok:
        if "subnautica2-win64-test" in entry.szExeFile.lower():
            pid = entry.th32ProcessID
            break
        ok = kernel32.Process32NextW(snap, ctypes.byref(entry))
    kernel32.CloseHandle(snap)
    if not pid:
        print("game not running")
        return 1
    print(f"pid {pid}")

    snap = kernel32.CreateToolhelp32Snapshot(TH32CS_SNAPMODULE | TH32CS_SNAPMODULE32, pid)
    me = MODULEENTRY32W()
    me.dwSize = ctypes.sizeof(MODULEENTRY32W)
    mods = []
    ok = kernel32.Module32FirstW(snap, ctypes.byref(me))
    while ok:
        base = ctypes.cast(me.modBaseAddr, ctypes.c_void_p).value
        mods.append((base, me.modBaseSize, me.szModule))
        ok = kernel32.Module32NextW(snap, ctypes.byref(me))
    kernel32.CloseHandle(snap)

    mods.sort()
    interesting = [m for m in mods if any(
        k in m[2].lower() for k in ("tbs", "dwmapi", "subnautica"))]
    print("\n-- modules of interest --")
    for base, size, name in interesting:
        print(f"  {base:#014x} - {base + size:#014x}  {name}")

    queries = [int(a, 0) for a in sys.argv[1:]]
    if queries:
        print("\n-- address ownership --")
        for addr in queries:
            owner = "NOT IN ANY MODULE"
            for base, size, name in mods:
                if base <= addr < base + size:
                    owner = f"{name} + {addr - base:#x}"
                    break
            print(f"  {addr:#014x} -> {owner}")
    return 0


if __name__ == "__main__":
    sys.exit(main())
