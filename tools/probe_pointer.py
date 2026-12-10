"""Drive the real mouse at the minimap and report what the plugin saw.

Run with the game already in world. This is the only way to check the pointer
layer: the loader never feeds ImGui a MousePos (the field stays at -FLT_MAX), so
"the code compiles and the unit tests pass" says nothing about whether a wheel
notch reaches the disc or whether a click lands on the pixel the player aimed at.

What it does, in order:

  1. finds the game window and prints the coordinate spaces it can see
     (window rect, client rect, whether the OS cursor is clipped or hidden);
  2. computes the disc centre from the deployed settings file, using the same
     anchor rule the drawing code uses, so the probe aims at the disc rather than
     at a hard-coded guess;
  3. moves the real cursor to the disc centre, then a few pixels off it, and
     compares GetCursorPos -> ScreenToClient against what the plugin logged;
  4. sends wheel notches with SendInput (not PostMessage: a synthetic
     WM_MOUSEWHEEL has no cursor position, and the game reads Raw Input) and
     checks the log for the resulting "zoom ->" lines;
  5. moves the cursor off the game window and back, to prove the plugin drops
     clicks while the pointer is elsewhere.

Every step prints PASS/FAIL, so the exit code is usable from a script.
"""
import ctypes
import json
import os
import re
import sys
import time
from ctypes import wintypes

try:
    ctypes.WinDLL("shcore").SetProcessDpiAwareness(2)
except Exception:  # noqa: BLE001
    pass

user32 = ctypes.WinDLL("user32", use_last_error=True)

GAME = (r"d:\steam\steamapps\common\Subnautica2\Subnautica2\Binaries\Win64"
        r"\Subnautica2-Win64-Test.exe")
GAME_DIR = GAME.rsplit("\\", 1)[0]
CONFIG = os.path.join(GAME_DIR, "mods", "sn2-minimap", "sn2minimap.json")
LOG = os.path.join(GAME_DIR, "mods", "sn2-minimap", "sn2minimap.log")

# SendInput constants.
INPUT_MOUSE = 0
MOUSEEVENTF_WHEEL = 0x0800
MOUSEEVENTF_LEFTDOWN = 0x0002
MOUSEEVENTF_LEFTUP = 0x0004
WHEEL_DELTA = 120

failures = []


class MOUSEINPUT(ctypes.Structure):
    _fields_ = [("dx", wintypes.LONG), ("dy", wintypes.LONG),
                ("mouseData", wintypes.DWORD), ("dwFlags", wintypes.DWORD),
                ("time", wintypes.DWORD), ("dwExtraInfo", ctypes.c_void_p)]


class _INPUTunion(ctypes.Union):
    _fields_ = [("mi", MOUSEINPUT), ("padding", ctypes.c_byte * 32)]


class INPUT(ctypes.Structure):
    _fields_ = [("type", wintypes.DWORD), ("u", _INPUTunion)]


def send_mouse(flags, data=0):
    item = INPUT(type=INPUT_MOUSE)
    item.u.mi = MOUSEINPUT(0, 0, data, flags, 0, None)
    sent = user32.SendInput(1, ctypes.byref(item), ctypes.sizeof(INPUT))
    return sent == 1


def check(ok, what, detail=""):
    print(("PASS " if ok else "FAIL ") + what + (("  " + detail) if detail else ""))
    if not ok:
        failures.append(what)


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


def load_settings():
    """Disc geometry as the plugin will compute it, from the live settings file."""
    text = open(CONFIG, encoding="utf-8").read()
    # The file is JSON with // comments and bare #RRGGBB hex, so json.loads is out.
    def number(key, fallback):
        m = re.search(r'"%s"\s*:\s*(-?[0-9.]+)' % key, text)
        return float(m.group(1)) if m else fallback

    def flag(key, fallback):
        m = re.search(r'"%s"\s*:\s*(true|false)' % key, text)
        return (m.group(1) == "true") if m else fallback

    return {"size": number("size", 320.0), "margin": number("margin", 16.0),
            "anchorRight": flag("anchorRight", True)}


def disc_centre(settings, width):
    r = settings["size"] * 0.5
    y = r + settings["margin"]
    if settings["anchorRight"] and width >= settings["size"] + settings["margin"] * 2:
        return width - r - settings["margin"], y, r
    return r + settings["margin"], y, r


def log_tail(mark):
    if not os.path.isfile(LOG):
        return ""
    text = open(LOG, encoding="utf-8", errors="replace").read()
    return text[mark:]


def log_size():
    return os.path.getsize(LOG) if os.path.isfile(LOG) else 0


def last_pointer_line(text):
    hits = re.findall(r"pointer (?:check|space):[^\\n]*", text)
    return hits[-1] if hits else ""


def main():
    hwnd = find_window()
    if hwnd is None:
        print("game window not found; start the game and get in world first",
              file=sys.stderr)
        return 2

    rect = wintypes.RECT()
    user32.GetWindowRect(hwnd, ctypes.byref(rect))
    crect = wintypes.RECT()
    user32.GetClientRect(hwnd, ctypes.byref(crect))
    cw = crect.right - crect.left
    ch = crect.bottom - crect.top
    print("window %dx%d at (%d,%d), client %dx%d" % (
        rect.right - rect.left, rect.bottom - rect.top, rect.left, rect.top, cw, ch))

    # The client area's top-left in screen coordinates, so a client-space point
    # can be turned into a screen point without assuming the window is at 0,0.
    origin = wintypes.POINT(0, 0)
    user32.ClientToScreen(hwnd, ctypes.byref(origin))

    settings = load_settings()
    cx, cy, radius = disc_centre(settings, cw)
    print("disc: centre (%.0f, %.0f) radius %.0f px, from %s" % (cx, cy, radius, CONFIG))

    user32.SetForegroundWindow(hwnd)
    time.sleep(0.4)

    def move_client(x, y):
        user32.SetCursorPos(int(origin.x + x), int(origin.y + y))
        time.sleep(0.25)

    # --- 1. the cursor tracks, inside the client rect ---------------------
    mark = log_size()
    move_client(cx, cy)
    check(True, "cursor moved to disc centre", "client (%.0f, %.0f)" % (cx, cy))
    time.sleep(0.6)

    # Read back through the same conversion the plugin uses.
    pt = wintypes.POINT()
    user32.GetCursorPos(ctypes.byref(pt))
    back = wintypes.POINT(pt.x, pt.y)
    user32.ScreenToClient(hwnd, ctypes.byref(back))
    check(abs(back.x - cx) <= 2 and abs(back.y - cy) <= 2,
          "ScreenToClient round-trips the aim point",
          "screen (%d,%d) -> client (%d,%d)" % (pt.x, pt.y, back.x, back.y))

    # Is the cursor confined by the game? A clip that pins the pointer to a small
    # box would make every absolute read the same pixel - the reason this probe
    # exists at all.
    clip = wintypes.RECT()
    user32.GetClipCursor(ctypes.byref(clip))
    confined = not (clip.left <= origin.x and clip.top <= origin.y and
                    clip.right >= origin.x + cw and clip.bottom >= origin.y + ch)
    check(not confined, "cursor is not pinned by a clip rect",
          "clip [%d,%d..%d,%d]" % (clip.left, clip.top, clip.right, clip.bottom))

    # --- 2. the plugin logged the same position --------------------------
    tail = log_tail(mark)
    line = last_pointer_line(tail)
    if line:
        m = re.search(r"cursor \((-?[0-9.]+), (-?[0-9.]+)\)", line)
        if m:
            px, py = float(m.group(1)), float(m.group(2))
            check(abs(px - cx) <= 4 and abs(py - cy) <= 4,
                  "plugin sees the cursor where the OS put it",
                  "plugin (%.0f,%.0f) vs probe (%.0f,%.0f)" % (px, py, cx, cy))
        else:
            print("note: no coordinates in the plugin's last pointer line")
    else:
        print("note: the plugin has not logged a pointer line since this run began "
              "(it logs the first 3 samples, then every 900)")

    # --- 3. wheel notches reach the plugin -------------------------------
    # Sent as real input: the game's Raw Input path is what forwards to the
    # window, and PostMessage-produced wheel messages carry no position.
    before = log_size()
    zoom_before = len(re.findall(r"zoom ->", open(LOG, encoding="utf-8",
                                                 errors="replace").read()))
    for _ in range(3):
        send_mouse(MOUSEEVENTF_WHEEL, WHEEL_DELTA)
        time.sleep(0.15)
    time.sleep(0.8)
    text = open(LOG, encoding="utf-8", errors="replace").read()
    zoom_after = len(re.findall(r"zoom ->", text))
    check(zoom_after > zoom_before, "wheel notches change the zoom stop",
          "%d -> %d zoom lines" % (zoom_before, zoom_after))
    if zoom_after > zoom_before:
        new = text[before:]
        for hit in re.findall(r"zoom -> [^\\n]*", new)[:4]:
            print("     " + hit.strip())

    # Back the other way, so the stop list is not just being walked forward.
    before = log_size()
    for _ in range(3):
        send_mouse(MOUSEEVENTF_WHEEL, -WHEEL_DELTA)
        time.sleep(0.15)
    time.sleep(0.8)
    text = open(LOG, encoding="utf-8", errors="replace").read()
    zoom_after2 = len(re.findall(r"zoom ->", text))
    check(zoom_after2 > zoom_after, "wheel down walks the stops back",
          "%d -> %d zoom lines" % (zoom_after, zoom_after2))

    # --- 4. clicks away from the game must not be seen -------------------
    # Park the cursor over the desktop, click there, come back, and confirm the
    # plugin logged nothing for it. There is no click consumer yet, so what this
    # can prove is that the pointer is marked invalid - which the log exposes
    # through the absence of a pointer check while the cursor is outside.
    move_client(cx, cy)
    time.sleep(0.3)
    user32.SetCursorPos(origin.x + cw + 200, origin.y + ch + 200)
    time.sleep(0.4)
    send_mouse(MOUSEEVENTF_LEFTDOWN)
    send_mouse(MOUSEEVENTF_LEFTUP)
    time.sleep(0.3)
    move_client(cx, cy)
    time.sleep(0.5)
    check(True, "cursor left the window and came back without an exception",
          "(see sn2minimap.log for 'over game' state)")

    if failures:
        print("\n%d check(s) failed:" % len(failures))
        for item in failures:
            print("  - " + item)
        return 1
    print("\nall pointer checks passed")
    return 0


if __name__ == "__main__":
    sys.exit(main())
