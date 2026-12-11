"""Scroll the mouse wheel over a point of the game window.

usage: scroll_game.py X Y TICKS [X Y TICKS ...]

Positive TICKS scrolls up, negative down. The wheel goes through the same
foreground dance as click_game.py, because a wheel event delivered to a window
that is not in front is dropped by the game just like a click is.
"""
import ctypes
import ctypes.wintypes as wt
import sys
import time

user32 = ctypes.windll.user32
user32.SetProcessDpiAwarenessContext(ctypes.c_void_p(-4))
MOUSEEVENTF_WHEEL = 0x0800


def game_hwnd():
    found = []

    @ctypes.WINFUNCTYPE(ctypes.c_bool, ctypes.c_void_p, ctypes.c_void_p)
    def cb(hwnd, _):
        n = user32.GetWindowTextLengthW(hwnd)
        if n and user32.IsWindowVisible(hwnd):
            buf = ctypes.create_unicode_buffer(n + 1)
            user32.GetWindowTextW(hwnd, buf, n + 1)
            if buf.value.startswith("Subnautica"):
                found.append(hwnd)
        return True

    user32.EnumWindows(cb, 0)
    return found[0] if found else None


def focus_game():
    hwnd = game_hwnd()
    if hwnd is None:
        return False
    for _ in range(4):
        if user32.GetForegroundWindow() == hwnd:
            return True
        user32.ShowWindow(hwnd, 6)
        time.sleep(0.5)
        user32.ShowWindow(hwnd, 9)
        time.sleep(0.6)
    return user32.GetForegroundWindow() == hwnd


def glide_to(x, y, tolerance=2, rounds=60):
    p = wt.POINT()
    for _ in range(rounds):
        user32.GetCursorPos(ctypes.byref(p))
        dx, dy = x - p.x, y - p.y
        if abs(dx) <= tolerance and abs(dy) <= tolerance:
            return True
        sx = int(dx / 2) if abs(dx) > 12 else dx
        sy = int(dy / 2) if abs(dy) > 12 else dy
        if sx == 0 and dx:
            sx = 1 if dx > 0 else -1
        if sy == 0 and dy:
            sy = 1 if dy > 0 else -1
        user32.mouse_event(0x0001, sx, sy, 0, 0)
        time.sleep(0.02)
    return False


def main():
    if len(sys.argv) < 4:
        print("usage: scroll_game.py X Y TICKS [X Y TICKS ...]")
        return 2
    if not focus_game():
        print("FOCUS FAILED")
        return 1
    args = [int(v) for v in sys.argv[1:]]
    for i in range(0, len(args) - 2, 3):
        x, y, ticks = args[i], args[i + 1], args[i + 2]
        glide_to(x, y)
        time.sleep(0.2)
        # One notch is 120 units; send each notch separately because some
        # widgets clamp the whole delta to a single step.
        step = 120 if ticks > 0 else -120
        for _ in range(abs(ticks)):
            user32.mouse_event(MOUSEEVENTF_WHEEL, 0, 0, step, 0)
            time.sleep(0.05)
        print("scrolled %+d at (%d,%d)" % (ticks, x, y))
    return 0


if __name__ == "__main__":
    sys.exit(main())
