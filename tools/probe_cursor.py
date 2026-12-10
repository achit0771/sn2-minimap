"""What does the game do with the OS cursor while it is in world?

The pointer layer needs to know which of two worlds it is in:

  * the cursor is free - visible, unclipped - so GetCursorPos converted with
    ScreenToClient is a truthful pointer, and a HUD element can be clicked;
  * the game owns the mouse - cursor hidden and/or clipped to a small box -
    so every absolute read returns the same pinned pixel and the only motion
    available is deltas, which a clipped cursor does not produce.

Reading ImGuiIO::MousePos was the first plan and it is dead: the shipped build's
ImGui backend sets DisplaySize but never MousePos, so the field sits at its
-FLT_MAX sentinel forever (see the "pointer space:" line in sn2minimap.log).

So measure the OS side instead. This prints, for a few cursor positions:

    GetCursorPos          where Windows thinks the cursor is
    ScreenToClient        the same, in the window's client pixels
    GetClipCursor         the clip rect, if the game confined the cursor
    GetCursorInfo         whether Windows considers the cursor visible
    WindowFromPoint       which window is actually under it

and then repeats while the cursor is nudged, to see whether the position tracks.
"""
import ctypes
import sys
import time
from ctypes import wintypes

try:
    ctypes.WinDLL("shcore").SetProcessDpiAwareness(2)
except Exception:  # noqa: BLE001
    pass

user32 = ctypes.WinDLL("user32", use_last_error=True)


class CURSORINFO(ctypes.Structure):
    _fields_ = [("cbSize", wintypes.DWORD),
                ("flags", wintypes.DWORD),
                ("hCursor", ctypes.c_void_p),
                ("ptScreenPos", wintypes.POINT)]


def find_window():
    found = []

    @ctypes.WINFUNCTYPE(ctypes.c_bool, ctypes.c_void_p, ctypes.c_void_p)
    def cb(hwnd, _):
        n = user32.GetWindowTextLengthW(hwnd)
        if n:
            buf = ctypes.create_unicode_buffer(n + 1)
            user32.GetWindowTextW(hwnd, buf, n + 1)
            if "Subnautica" in buf.value and user32.IsWindowVisible(hwnd):
                found.append(hwnd)
        return True

    user32.EnumWindows(cb, 0)
    return found[0] if found else None


def report(hwnd, label):
    pt = wintypes.POINT()
    user32.GetCursorPos(ctypes.byref(pt))
    sx, sy = pt.x, pt.y

    client = wintypes.POINT(sx, sy)
    user32.ScreenToClient(hwnd, ctypes.byref(client))

    clip = wintypes.RECT()
    user32.GetClipCursor(ctypes.byref(clip))
    clipped = not (clip.left == 0 and clip.top == 0 and clip.right == 1920 and clip.bottom == 1080)

    ci = CURSORINFO()
    ci.cbSize = ctypes.sizeof(CURSORINFO)
    user32.GetCursorInfo(ctypes.byref(ci))
    visible = bool(ci.flags & 0x00000001)   # CURSOR_SHOWING

    under = user32.WindowFromPoint(pt) if hasattr(user32, "WindowFromPoint") else None

    fg = user32.GetForegroundWindow()
    own_fg = fg == hwnd

    print("%-14s screen (%5d,%5d)  client (%5d,%5d)  clip [%d,%d..%d,%d]%s  cursor %s  "
          "fg=%s  under=%s" % (
              label, sx, sy, client.x, client.y,
              clip.left, clip.top, clip.right, clip.bottom,
              " CLIPPED" if clipped else "",
              "visible" if visible else "HIDDEN",
              "game" if own_fg else "other",
              hex(under) if under else "?"))
    return client.x, client.y


def main():
    hwnd = find_window()
    if hwnd is None:
        print("game window not found; start the game first", file=sys.stderr)
        return 1

    rect = wintypes.RECT()
    user32.GetWindowRect(hwnd, ctypes.byref(rect))
    crect = wintypes.RECT()
    user32.GetClientRect(hwnd, ctypes.byref(crect))
    print("window rect %dx%d at (%d,%d), client %dx%d" % (
        rect.right - rect.left, rect.bottom - rect.top, rect.left, rect.top,
        crect.right - crect.left, crect.bottom - crect.top))

    user32.SetForegroundWindow(hwnd)
    time.sleep(0.5)

    # Three points that all land inside the window: two corners of the client
    # area and the centre. If the position follows, the cursor is free.
    corners = [(0.15, 0.15), (0.84, 0.82), (0.5, 0.5)]
    for i, (fx, fy) in enumerate(corners):
        x = int(rect.left + (rect.right - rect.left) * fx)
        y = int(rect.top + (rect.bottom - rect.top) * fy)
        user32.SetCursorPos(x, y)
        time.sleep(0.35)
        report(hwnd, "target %.2f,%.2f" % (fx, fy))

    # And once with small nudges, to see whether a ~40 px move changes the read.
    base = wintypes.POINT()
    user32.GetCursorPos(ctypes.byref(base))
    for dx in (0, 40, 80, 120):
        user32.SetCursorPos(base.x + dx, base.y)
        time.sleep(0.25)
        report(hwnd, "nudge +%d" % dx)
    user32.SetCursorPos(base.x, base.y)
    return 0


if __name__ == "__main__":
    sys.exit(main())
