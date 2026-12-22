"""Check that the fullscreen map is north-up, using two clicks 120 px
above and below the player. The upper mark must have the smaller world Y.

Run only on a disposable slot 0 with the big map open in follow mode
and the player stationary. Each click adds a temporary mark. Remove that
mark before the next probe, since deleting a mark clears the selection.
"""
import ctypes
import json
import os
import sys
import time
from ctypes import wintypes

from gamepaths import game_dir

user32 = ctypes.WinDLL("user32", use_last_error=True)
MOUSEEVENTF_LEFTDOWN = 0x0002
MOUSEEVENTF_LEFTUP = 0x0004
user32.SetProcessDpiAwarenessContext(ctypes.c_void_p(-4))
user32.GetForegroundWindow.restype = wintypes.HWND

WIN = game_dir()
MARKS = os.path.join(WIN, "mods", "sn2-minimap", "markers_savegame_0.json")
LOG = os.path.join(WIN, "mods", "sn2-minimap", "sn2minimap.log")


def require_game():
    if not user32.GetForegroundWindow() or user32.GetForegroundWindow() != find_window():
        raise SystemExit("Keep the game's map in the foreground for this test")


def remove_probe(expected):
    require_game()
    if marks() != expected:
        raise SystemExit("Marker list changed, stopping before deletion")
    user32.keybd_event(0x2E, 0, 0, 0)
    time.sleep(0.08)
    user32.keybd_event(0x2E, 0, 2, 0)
    time.sleep(0.5)
    if marks() != expected[:-1]:
        raise SystemExit("Probe removal failed; check the marker list")


def find_window():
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


def client_rect():
    hwnd = find_window()
    rect = wintypes.RECT()
    user32.GetClientRect(hwnd, ctypes.byref(rect))
    origin = wintypes.POINT(0, 0)
    user32.ClientToScreen(hwnd, ctypes.byref(origin))
    return origin.x, origin.y, rect.right, rect.bottom


def glide_to(x, y):
    cur = wintypes.POINT()
    user32.GetCursorPos(ctypes.byref(cur))
    steps = 24
    for i in range(1, steps + 1):
        nx = cur.x + int(round((x - cur.x) * i / steps))
        ny = cur.y + int(round((y - cur.y) * i / steps))
        user32.SetCursorPos(nx, ny)
        time.sleep(0.012)


def click_at(x, y):
    glide_to(x, y)
    time.sleep(0.3)
    require_game()
    user32.mouse_event(MOUSEEVENTF_LEFTDOWN, 0, 0, 0, 0)
    time.sleep(0.1)
    user32.mouse_event(MOUSEEVENTF_LEFTUP, 0, 0, 0, 0)
    time.sleep(0.8)


def marks():
    if not os.path.exists(MARKS):
        return []
    out = []
    with open(MARKS, "r", encoding="utf-8") as f:
        for line in f:
            line = line.strip()
            if not line or '"x"' not in line:
                continue
            out.append(json.loads(line))
    return out


def player_from_log():
    """Last 'player raw' line: X, Y in metres."""
    last = None
    with open(LOG, "r", encoding="utf-8", errors="replace") as f:
        for line in f:
            if "player raw:" in line:
                last = line
    if not last:
        raise SystemExit("no player line in the log")
    body = last.split("player raw:")[1]
    x = float(body.split("X=")[1].split()[0])
    y = float(body.split("Y=")[1].split()[0])
    return x, y


def probe(x, y, before, label):
    """Click, and return the world (x, y) in metres of the mark it created."""
    print("clicking %d,%d (%s probe)" % (x, y, label))
    click_at(x, y)
    now = marks()
    if len(now) != len(before) + 1 or now[:-1] != before:
        raise SystemExit("%s probe: expected a single new mark in slot 0" % label)
    mark = now[-1]
    remove_probe(now)
    return mark["x"] / 100.0, mark["y"] / 100.0


def main():
    require_game()
    before = marks()
    px, py = player_from_log()
    print("player: X %.1f  Y %.1f  (%d existing marks)" % (px, py, len(before)))

    ox, oy, cw, ch = client_rect()
    print("client %dx%d at %d,%d" % (cw, ch, ox, oy))
    cx = ox + cw // 2
    cy = oy + ch // 2

    # North is -Y. Probe both sides so a centre offset can't mask a reflection.
    up = probe(cx, cy - 120, before, "up")
    down = probe(cx, cy + 120, before, "down")

    dy_up = up[1] - py
    dy_down = down[1] - py
    dx_up = up[0] - px
    dx_down = down[0] - px
    print("up   probe: dX %+.1f m  dY %+.1f m" % (dx_up, dy_up))
    print("down probe: dX %+.1f m  dY %+.1f m" % (dx_down, dy_down))

    ok = True
    if not dy_up < 0.0:
        print("FAIL the up probe did not land NORTH of the player - map is not north-up")
        ok = False
    if not dy_down > 0.0:
        print("FAIL the down probe did not land SOUTH of the player - map is not north-up")
        ok = False
    if abs(dy_up + dy_down) > 0.15 * max(abs(dy_up), abs(dy_down), 1.0):
        print("FAIL the two probes are not symmetric: %+.1f vs %+.1f" % (dy_up, dy_down))
        ok = False
    if abs(dx_up) > 25.0 or abs(dx_down) > 25.0:
        print("FAIL a vertical click moved the mark east/west by %+.1f / %+.1f" % (dx_up, dx_down))
        ok = False

    if not ok:
        print("FAIL: the projection is wrong")
        return 1
    print("PASS: screen up is north, north-up (scale %.2f m/px)" % (abs(dy_up) / 120.0))
    return 0


if __name__ == "__main__":
    sys.exit(main())
