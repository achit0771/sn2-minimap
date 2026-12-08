"""Dump raw bytes at absolute addresses in the live game process, and follow
the MinHook relay chain (entry jmp -> relay -> detour)."""

import ctypes
import struct
import sys
from ctypes import wintypes

kernel32 = ctypes.WinDLL("kernel32", use_last_error=True)
PROCESS_VM_READ = 0x0010
PROCESS_QUERY_INFORMATION = 0x0400

kernel32.OpenProcess.restype = wintypes.HANDLE
kernel32.OpenProcess.argtypes = [wintypes.DWORD, wintypes.BOOL, wintypes.DWORD]
kernel32.ReadProcessMemory.argtypes = [
    wintypes.HANDLE, wintypes.LPCVOID, wintypes.LPVOID,
    ctypes.c_size_t, ctypes.POINTER(ctypes.c_size_t),
]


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


def pid_of():
    kernel32.CreateToolhelp32Snapshot.restype = wintypes.HANDLE
    kernel32.Process32FirstW.argtypes = [wintypes.HANDLE, ctypes.POINTER(PROCESSENTRY32W)]
    kernel32.Process32NextW.argtypes = [wintypes.HANDLE, ctypes.POINTER(PROCESSENTRY32W)]
    snap = kernel32.CreateToolhelp32Snapshot(0x2, 0)
    e = PROCESSENTRY32W()
    e.dwSize = ctypes.sizeof(PROCESSENTRY32W)
    pid = 0
    ok = kernel32.Process32FirstW(snap, ctypes.byref(e))
    while ok:
        if "subnautica2-win64-test" in e.szExeFile.lower():
            pid = e.th32ProcessID
            break
        ok = kernel32.Process32NextW(snap, ctypes.byref(e))
    kernel32.CloseHandle(snap)
    return pid


def modules(pid):
    kernel32.CreateToolhelp32Snapshot.restype = wintypes.HANDLE
    kernel32.Module32FirstW.argtypes = [wintypes.HANDLE, ctypes.POINTER(MODULEENTRY32W)]
    kernel32.Module32NextW.argtypes = [wintypes.HANDLE, ctypes.POINTER(MODULEENTRY32W)]
    snap = kernel32.CreateToolhelp32Snapshot(0x8 | 0x10, pid)
    m = MODULEENTRY32W()
    m.dwSize = ctypes.sizeof(MODULEENTRY32W)
    out = []
    ok = kernel32.Module32FirstW(snap, ctypes.byref(m))
    while ok:
        base = ctypes.cast(m.modBaseAddr, ctypes.c_void_p).value
        out.append((base, m.modBaseSize, m.szModule))
        ok = kernel32.Module32NextW(snap, ctypes.byref(m))
    kernel32.CloseHandle(snap)
    return sorted(out)


def read(handle, addr, size):
    buf = ctypes.create_string_buffer(size)
    got = ctypes.c_size_t(0)
    ok = kernel32.ReadProcessMemory(
        handle, ctypes.c_void_p(addr), buf, size, ctypes.byref(got))
    if not ok:
        return None
    return buf.raw[: got.value]


def owner(mods, addr):
    for base, size, name in mods:
        if base <= addr < base + size:
            return f"{name}+{addr - base:#x}"
    return "anonymous"


def main():
    pid = pid_of()
    if not pid:
        print("game not running")
        return 1
    mods = modules(pid)
    handle = kernel32.OpenProcess(PROCESS_VM_READ | PROCESS_QUERY_INFORMATION, False, pid)

    for text in sys.argv[1:]:
        addr = int(text, 0)
        print(f"\n=== {addr:#014x} ({owner(mods, addr)}) ===")
        data = read(handle, addr, 24)
        if data is None:
            print("  unreadable")
            continue
        print("  bytes: " + " ".join(f"{b:02X}" for b in data))

        # Follow an E9 rel32 jmp chain, up to 4 hops.
        cur = addr
        for hop in range(4):
            d = read(handle, cur, 13)
            if not d or d[0] != 0xE9:
                print(f"  hop{hop}: not a rel32 jmp (opcode {d[0]:#04x})" if d else "  hop: unreadable")
                break
            rel = struct.unpack("<i", d[1:5])[0]
            nxt = cur + 5 + rel
            print(f"  hop{hop}: jmp -> {nxt:#014x} ({owner(mods, nxt)})")
            # MinHook relay: jmp [rip+0] followed by an 8-byte absolute address.
            if d[5] == 0xFF and d[6] == 0x25:
                target = struct.unpack("<Q", read(handle, cur + 6, 8))[0]
                print(f"           relay -> {target:#014x} ({owner(mods, target)})")
                cur = target
            else:
                cur = nxt

    kernel32.CloseHandle(handle)
    return 0


if __name__ == "__main__":
    sys.exit(main())
