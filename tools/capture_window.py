"""Capture the game window (and a bottom-left crop) so we can see whether the
minimap is actually on screen."""

import ctypes
import os
import sys
import time
from ctypes import wintypes

from PIL import ImageGrab

user32 = ctypes.WinDLL("user32", use_last_error=True)
user32.GetWindowTextLengthW.argtypes = [wintypes.HWND]
user32.GetWindowTextW.argtypes = [wintypes.HWND, wintypes.LPWSTR, ctypes.c_int]
user32.IsWindowVisible.argtypes = [wintypes.HWND]
user32.GetWindowRect.argtypes = [wintypes.HWND, ctypes.POINTER(wintypes.RECT)]
user32.SetForegroundWindow.argtypes = [wintypes.HWND]


def find_windows(substr):
    found = []
    proc = ctypes.WINFUNCTYPE(wintypes.BOOL, wintypes.HWND, wintypes.LPARAM)

    def cb(hwnd, _):
        if not user32.IsWindowVisible(hwnd):
            return True
        n = user32.GetWindowTextLengthW(hwnd)
        if n == 0:
            return True
        buf = ctypes.create_unicode_buffer(n + 1)
        user32.GetWindowTextW(hwnd, buf, n + 1)
        if substr.lower() in buf.value.lower():
            found.append((hwnd, buf.value))
        return True

    user32.EnumWindows(proc(cb), 0)
    return found


def main():
    out_dir = os.path.dirname(os.path.abspath(__file__))
    wins = find_windows("subnautica")
    if not wins:
        print("game window not found; grabbing full screen")
        img = ImageGrab.grab(all_screens=True)
        path = os.path.join(out_dir, "capture_full.png")
        img.save(path)
        print(path)
        return 0

    hwnd, title = wins[0]
    print(f"window: {title!r} hwnd={hwnd}")

    try:
        user32.SetForegroundWindow(hwnd)
        time.sleep(0.8)
    except Exception as exc:  # noqa: BLE001 - best effort only
        print(f"could not focus window: {exc}")

    rect = wintypes.RECT()
    user32.GetWindowRect(hwnd, ctypes.byref(rect))
    w = rect.right - rect.left
    h = rect.bottom - rect.top
    print(f"rect: {rect.left},{rect.top} {w}x{h}")

    bbox = (rect.left, rect.top, rect.right, rect.bottom)
    img = ImageGrab.grab(bbox=bbox, all_screens=True)
    full = os.path.join(out_dir, "capture_full.png")
    img.save(full)
    print(full)

    # Bottom-left corner at native resolution: where the minimap should be.
    crop = img.crop((0, max(0, h - 420), min(420, w), h))
    crop = crop.resize((crop.width * 2, crop.height * 2))
    bl = os.path.join(out_dir, "capture_bottomleft.png")
    crop.save(bl)
    print(bl)

    # Centre of the screen too, in case the layout is unexpected.
    cx, cy = w // 2, h // 2
    mid = img.crop((max(0, cx - 300), max(0, cy - 200), cx + 300, cy + 200))
    mid_path = os.path.join(out_dir, "capture_center.png")
    mid.save(mid_path)
    print(mid_path)
    return 0


if __name__ == "__main__":
    sys.exit(main())
