"""Scan the live ImGui context for the real display size.

The mod logs "display 3840x2160" but the window is 1707x1067, and the disc
measures exactly 220 px in that window - so ImGui coordinates land 1:1 on client
pixels and the size the mod reads cannot be the one ImGui draws with. Scan the
context for the actual pair instead of trusting an assumed struct offset.
"""

import ctypes
import struct
import subprocess
import sys
from ctypes import wintypes

k32 = ctypes.WinDLL("kernel32", use_last_error=True)

TH32CS_SNAPMODULE = 0x00000008
TH32CS_SNAPMODULE32 = 0x00000010
PROCESS_VM_READ = 0x0010
PROCESS_QUERY_INFORMATION = 0x0400

RVA_GIMGUI = 0x0DC81AC0
SCAN = 0x8000


class MODULEENTRY32(ctypes.Structure):
    _fields_ = [
        ("dwSize", wintypes.DWORD),
        ("th32ModuleID", wintypes.DWORD),
        ("th32ProcessID", wintypes.DWORD),
        ("GlblcntUsage", wintypes.DWORD),
        ("ProccntUsage", wintypes.DWORD),
        ("modBaseAddr", ctypes.c_void_p),
        ("modBaseSize", wintypes.DWORD),
        ("hModule", wintypes.HMODULE),
        ("szModule", ctypes.c_char * 256),
        ("szExePath", ctypes.c_char * 260),
    ]


def find_pid(name):
    out = subprocess.run(["tasklist", "/NH"], capture_output=True, text=True, errors="replace")
    for line in out.stdout.splitlines():
        parts = line.split()
        if len(parts) >= 2 and parts[0].lower().startswith(name):
            return int(parts[1])
    return None


def module_base(pid, want):
    snap = k32.CreateToolhelp32Snapshot(TH32CS_SNAPMODULE | TH32CS_SNAPMODULE32, pid)
    if snap == -1:
        raise SystemExit("snapshot failed: %d" % ctypes.get_last_error())
    entry = MODULEENTRY32()
    entry.dwSize = ctypes.sizeof(MODULEENTRY32)
    base = None
    try:
        ok = k32.Module32First(snap, ctypes.byref(entry))
        while ok:
            if entry.szModule.decode("mbcs", "replace").lower() == want.lower():
                base = entry.modBaseAddr
                break
            ok = k32.Module32Next(snap, ctypes.byref(entry))
    finally:
        k32.CloseHandle(snap)
    return base


def client_size():
    """The client area of the game window, straight from Win32."""
    user32 = ctypes.WinDLL("user32", use_last_error=True)
    found = []

    @ctypes.WINFUNCTYPE(wintypes.BOOL, wintypes.HWND, wintypes.LPARAM)
    def callback(hwnd, _lparam):
        pid = wintypes.DWORD()
        user32.GetWindowThreadProcessId(hwnd, ctypes.byref(pid))
        if pid.value == PID and user32.IsWindowVisible(hwnd):
            length = user32.GetWindowTextLengthW(hwnd)
            if length > 0:
                found.append(hwnd)
        return True

    user32.EnumWindows(callback, 0)
    for hwnd in found:
        rect = wintypes.RECT()
        if user32.GetClientRect(hwnd, ctypes.byref(rect)):
            w = rect.right - rect.left
            h = rect.bottom - rect.top
            if w > 100 and h > 100:
                title = ctypes.create_unicode_buffer(256)
                user32.GetWindowTextW(hwnd, title, 256)
                print("window %r client = %dx%d" % (title.value, w, h))
    return None


PID = None


def main():
    global PID
    PID = find_pid("subnautica2-win64-test")
    if PID is None:
        raise SystemExit("game is not running")
    base = module_base(PID, "Subnautica2-Win64-Test.exe")
    if base is None:
        raise SystemExit("could not find the game module")

    client_size()

    handle = k32.OpenProcess(PROCESS_VM_READ | PROCESS_QUERY_INFORMATION, False, PID)
    if not handle:
        raise SystemExit("OpenProcess failed: %d" % ctypes.get_last_error())

    def read(address, size):
        buf = ctypes.create_string_buffer(size)
        got = ctypes.c_size_t(0)
        if not k32.ReadProcessMemory(handle, ctypes.c_void_p(address), buf, size,
                                     ctypes.byref(got)) or got.value != size:
            raise SystemExit("read at 0x%X failed" % address)
        return buf.raw

    gimgui = struct.unpack("<Q", read(base + RVA_GIMGUI, 8))[0]
    print("exe base = 0x%X  GImGui = 0x%X" % (base, gimgui))
    if gimgui == 0:
        raise SystemExit("GImGui is null")

    raw = read(gimgui, SCAN)
    targets = {
        "window 1707x1067": (1707.0, 1067.0),
        "monitor 3840x2160": (3840.0, 2160.0),
        "logged 2560x1600": (2560.0, 1600.0),
    }
    print("\npairs found in the first 0x%X bytes of *GImGui:" % SCAN)
    for off in range(0, len(raw) - 8, 4):
        a, b = struct.unpack_from("<ff", raw, off)
        for label, (ta, tb) in targets.items():
            if abs(a - ta) < 1.5 and abs(b - tb) < 1.5:
                print("  +0x%04X  (%.0f, %.0f)  <- %s" % (off, a, b, label))

    print("\nfirst 0x60 bytes, as float pairs:")
    for off in range(0, 0x60, 8):
        a, b = struct.unpack_from("<ff", raw, off)
        print("  +0x%04X  (%.3f, %.3f)" % (off, a, b))

    k32.CloseHandle(handle)
    return 0


if __name__ == "__main__":
    sys.exit(main())
