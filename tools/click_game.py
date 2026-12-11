"""Click one point in the game, with the focus problem solved first.

A hand-run helper, not part of any test: pass screen coordinates, it makes the
game foreground, moves the OS cursor in small steps (the game ignores teleported
clicks), clicks, and reports the foreground state before and after so a
swallowed click is visible instead of silent.

The focus dance is not paranoia. On this machine the foreground window after a
launch is `GameInputServiceWindow` - an empty 204x59 window owned by a helper
process, not the game - and Windows refuses SetForegroundWindow from anything
that is not already in front. Minimising and restoring the game window is what
actually moves the foreground onto it; SetForegroundWindow alone returns true and
does nothing.
"""
import ctypes
import ctypes.wintypes as wt
import sys
import time

user32 = ctypes.windll.user32
user32.SetProcessDpiAwarenessContext(ctypes.c_void_p(-4))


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


def title(hwnd):
    if not hwnd:
        return "<none>"
    n = user32.GetWindowTextLengthW(hwnd)
    buf = ctypes.create_unicode_buffer(max(n + 1, 2))
    user32.GetWindowTextW(hwnd, buf, n + 1)
    return buf.value


def focus_game():
    hwnd = game_hwnd()
    if hwnd is None:
        return False
    for _ in range(4):
        if user32.GetForegroundWindow() == hwnd:
            return True
        user32.ShowWindow(hwnd, 6)   # SW_MINIMIZE
        time.sleep(0.5)
        user32.ShowWindow(hwnd, 9)   # SW_RESTORE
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
    if len(sys.argv) < 3:
        print("usage: click_game.py X Y [X Y ...]")
        return 2
    if not focus_game():
        print("FOCUS FAILED; foreground is %r" % title(user32.GetForegroundWindow()))
        return 1
    print("focus ok: %r" % title(game_hwnd()))
    coords = [int(v) for v in sys.argv[1:]]
    for i in range(0, len(coords) - 1, 2):
        x, y = coords[i], coords[i + 1]
        ok = glide_to(x, y)
        time.sleep(0.35)
        user32.mouse_event(0x0002, 0, 0, 0, 0)
        time.sleep(0.15)
        user32.mouse_event(0x0004, 0, 0, 0, 0)
        time.sleep(0.9)
        print("clicked (%d,%d) converged=%s" % (x, y, ok))
    print("foreground after: %r" % title(user32.GetForegroundWindow()))
    return 0


if __name__ == "__main__":
    sys.exit(main())
