"""Dump every plausible world-coordinate value inside the player pawn.

The previous scan looked for one exact triple and found nothing, which means
either the values are floats, or the position lives outside the first 0x800
bytes, or the triple is stored non-contiguously. This prints all doubles and
floats in a wide range so the layout can be read instead of guessed.
"""

import ctypes
import sys
import struct
from ctypes import wintypes

kernel32 = ctypes.WinDLL("kernel32", use_last_error=True)
kernel32.OpenProcess.restype = wintypes.HANDLE
kernel32.OpenProcess.argtypes = [wintypes.DWORD, wintypes.BOOL, wintypes.DWORD]
kernel32.ReadProcessMemory.restype = wintypes.BOOL
kernel32.ReadProcessMemory.argtypes = [
    wintypes.HANDLE, wintypes.LPCVOID, wintypes.LPVOID,
    ctypes.c_size_t, ctypes.POINTER(ctypes.c_size_t)]
kernel32.CloseHandle.argtypes = [wintypes.HANDLE]

PAWN = 0x21009b750b0
ROOT = 0x21006189340


def read(h, addr, size):
    buf = ctypes.create_string_buffer(size)
    got = ctypes.c_size_t(0)
    if not kernel32.ReadProcessMemory(h, ctypes.c_void_p(addr), buf, size, ctypes.byref(got)):
        return None
    return buf.raw if got.value == size else None


def main():
    pid = int(sys.argv[1])
    h = kernel32.OpenProcess(0x0410, False, pid)
    if not h:
        print("OpenProcess failed", ctypes.get_last_error())
        return 1

    for label, addr, size in (("pawn", PAWN, 0x1000), ("root", ROOT, 0x1000)):
        block = read(h, addr, size)
        print(f"\n=== {label} {addr:#x} ({'ok' if block else 'UNREADABLE'}) ===")
        if not block:
            continue
        print("-- doubles, |v| in 1e4..1e9 cm (100 m .. 10,000 km) --")
        for off in range(0, size - 8, 8):
            v = struct.unpack_from("<d", block, off)[0]
            if 1e4 < abs(v) < 1e9:
                print(f"  +{off:#05x}  double {v:18.2f}  ({v/100:12.2f} m)")
        print("-- floats, |v| in 1e4..1e9 --")
        for off in range(0, size - 4, 4):
            v = struct.unpack_from("<f", block, off)[0]
            if 1e4 < abs(v) < 1e9:
                print(f"  +{off:#05x}  float  {v:18.2f}")
    kernel32.CloseHandle(h)
    return 0


if __name__ == "__main__":
    sys.exit(main())
