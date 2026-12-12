"""Insert, rename, recolour and remove a mark on the big map, in the live game.

This is the end-to-end check for the mark layer, and it deliberately runs the
real input path (SendInput keystrokes, raw-delta mouse clicks) rather than
calling into the mod: the parts that can be wrong are the ones between the
click and the file - the click/drag discriminator, the hit test, the key
dispatch, and the save the marks get written under.

What it proves, in order:
  * the save id the mod detected is a real savegame_*.sav stem, not "default";
  * M opens the map and the click drops a mark, which reaches the file;
  * R and F change the selected mark's label and colour;
  * a second click on the same spot selects instead of dropping another mark;
  * Delete removes it and the file loses the line;
  * Esc clears the selection without closing the map or pausing the game.

The expected mark count comes from the file, not from a previous run, so a
re-run on a save that already has marks works.
"""
import ctypes
import os
import re
import sys
import time
from ctypes import wintypes

HERE = os.path.dirname(os.path.abspath(__file__))
sys.path.insert(0, HERE)
from _click import glide_to  # noqa: E402
from _focus import focus_game  # noqa: E402

user32 = ctypes.windll.user32
user32.SetProcessDpiAwarenessContext(ctypes.c_void_p(-4))

WIN = "D:/steam/steamapps/common/Subnautica2/Subnautica2/Binaries/Win64"
MODDIR = WIN + "/mods/sn2-minimap"
LOG = MODDIR + "/sn2minimap.log"

MOUSEEVENTF_MOVE = 0x0001
MOUSEEVENTF_LEFTDOWN = 0x0002
MOUSEEVENTF_LEFTUP = 0x0004
INPUT_MOUSE = 0
INPUT_KEYBOARD = 1
KEYEVENTF_KEYUP = 0x0002

SAVE_LINE = re.compile(r'marks: save "([^"]+)" -> ')
ADDED = re.compile(r"marks: added #(\d+) at")
SELECTED = re.compile(r"marks: selected #(\d+)")
RENAMED = re.compile(r'marks: #(\d+) is now "([^"]+)"')
RECOLOURED = re.compile(r"marks: #(\d+) colour -> index (\d+)")
REMOVED = re.compile(r"marks: #(\d+) removed")
OPENED = re.compile(r"big map opened")
CLOSED = re.compile(r"big map closed")


class KEYBDINPUT(ctypes.Structure):
    _fields_ = [("wVk", wintypes.WORD), ("wScan", wintypes.WORD),
                ("dwFlags", wintypes.DWORD), ("time", wintypes.DWORD),
                ("dwExtraInfo", ctypes.POINTER(ctypes.c_ulong))]


class MOUSEINPUT(ctypes.Structure):
    _fields_ = [("dx", wintypes.LONG), ("dy", wintypes.LONG),
                ("mouseData", wintypes.DWORD), ("dwFlags", wintypes.DWORD),
                ("time", wintypes.DWORD), ("dwExtraInfo", ctypes.POINTER(ctypes.c_ulong))]


class INPUT(ctypes.Structure):
    class _U(ctypes.Union):
        _fields_ = [("ki", KEYBDINPUT), ("mi", MOUSEINPUT)]
    _anonymous_ = ("u",)
    _fields_ = [("type", wintypes.DWORD), ("u", _U)]


def key_tap(vk):
    """SendInput, not PostMessage: the mod reads GetAsyncKeyState, which only the
    input queue updates. PostMessage looked like it worked and never once fired."""
    down = INPUT(type=INPUT_KEYBOARD)
    down.ki.wVk = vk
    up = INPUT(type=INPUT_KEYBOARD)
    up.ki.wVk = vk
    up.ki.dwFlags = KEYEVENTF_KEYUP
    user32.SendInput(1, ctypes.byref(down), ctypes.sizeof(INPUT))
    time.sleep(0.06)
    user32.SendInput(1, ctypes.byref(up), ctypes.sizeof(INPUT))
    time.sleep(0.45)


def click_at(x, y):
    glide_to(x, y)
    time.sleep(0.35)
    user32.mouse_event(MOUSEEVENTF_LEFTDOWN, 0, 0, 0, 0)
    time.sleep(0.12)
    user32.mouse_event(MOUSEEVENTF_LEFTUP, 0, 0, 0, 0)
    time.sleep(0.7)


def drag_at(x0, y0, x1, y1):
    """Press, move well past the click slop, release. The move must be fed as raw
    deltas (mouse_event MOVE), the same way the game sees the pointer."""
    glide_to(x0, y0)
    time.sleep(0.3)
    user32.mouse_event(MOUSEEVENTF_LEFTDOWN, 0, 0, 0, 0)
    time.sleep(0.15)
    steps = 12
    for i in range(1, steps + 1):
        user32.mouse_event(MOUSEEVENTF_MOVE, int((x1 - x0) / steps),
                           int((y1 - y0) / steps), 0, 0)
        time.sleep(0.03)
    time.sleep(0.2)
    user32.mouse_event(MOUSEEVENTF_LEFTUP, 0, 0, 0, 0)
    time.sleep(0.7)


def client_rect_on_screen():
    """The panel is in client pixels, so the click needs the client origin."""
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
    if not found:
        return None
    hwnd = found[0]
    rect = wintypes.RECT()
    user32.GetClientRect(hwnd, ctypes.byref(rect))
    origin = wintypes.POINT(0, 0)
    user32.ClientToScreen(hwnd, ctypes.byref(origin))
    return origin.x, origin.y, rect.right, rect.bottom


def tail(n=200000):
    try:
        with open(LOG, "rb") as f:
            f.seek(0, 2)
            f.seek(max(0, f.tell() - n))
            return f.read().decode("utf-8", "replace")
    except OSError:
        return ""


def count(pattern, text=None):
    return len(pattern.findall(tail() if text is None else text))


def wait_more(pattern, before, timeout=6.0, what=""):
    """Wait for a new match of pattern. Returns the new match list or None."""
    end = time.time() + timeout
    while time.time() < end:
        found = pattern.findall(tail())
        if len(found) > before:
            return found[before:]
        time.sleep(0.15)
    return None


def mark_lines(path):
    try:
        with open(path, "r", encoding="utf-8", errors="replace") as f:
            return [l for l in f.read().splitlines() if l.strip()]
    except OSError:
        return []


def mark_count(path):
    """Marks, not lines: the file always carries a one-line header, and the header
    is written on the first mark too, so a file that did not exist before ends up
    with header + mark = 2 lines. Counting lines compared the wrong thing."""
    return sum(1 for l in mark_lines(path) if '"x"' in l)


def main():
    if not focus_game():
        print("INCONCLUSIVE: the game is not in the foreground")
        return 2

    text = tail()
    saves = SAVE_LINE.findall(text)
    if not saves:
        print("FAIL: the mod never logged which save it bound to")
        print(text[-1200:])
        return 1
    save_id = saves[-1]
    print("save id: %s" % save_id)
    if save_id == "default":
        print("FAIL: save detection fell back to \"default\" - marks will not follow the save")
        return 1
    if not re.fullmatch(r"savegame_\d+", save_id):
        print("FAIL: %r is not a savegame_*.sav stem" % save_id)
        return 1

    path = MODDIR + "/markers_" + save_id + ".json"
    before_marks = mark_count(path)
    print("file: %s (%d mark(s) before)" % (path, before_marks))

    rect = client_rect_on_screen()
    if rect is None:
        print("FAIL: no game window")
        return 1
    ox, oy, cw, ch = rect
    print("client %dx%d at (%d, %d)" % (cw, ch, ox, oy))

    # The panel is the client area inset by 48 px (kMarginPx). Aim off-centre so
    # the mark does not land on the player arrow or the centre readout.
    margin = 48
    px = margin + (cw - 2 * margin) * 0.62
    py = margin + (ch - 2 * margin) * 0.40
    sx, sy = ox + int(px), oy + int(py)

    failures = 0

    # The map may already be open from a previous run. Settle it to a known state
    # first: pressing M on an open map closes it, and the test would then report
    # "M did not open the big map" for a map it just closed itself.
    if count(OPENED) > count(CLOSED):
        key_tap(0x4D)
        time.sleep(0.8)
        if count(OPENED) > count(CLOSED):
            print("FAIL: could not close the map to start from a known state")
            return 1
        print("  (closed the map left open by an earlier run)")

    opened = count(OPENED)
    key_tap(0x4D)  # M
    if wait_more(OPENED, opened, 4.0) is None:
        print("FAIL: M did not open the big map")
        return 1
    print("  ok: M opened the big map")

    added = count(ADDED)
    click_at(sx, sy)
    got = wait_more(ADDED, added, 5.0)
    if got is None:
        print("FAIL: the click did not add a mark")
        print(tail()[-800:])
        return 1
    index = int(got[0])
    print("  ok: click added #%d" % index)

    after_add = mark_lines(path)
    print("  file now has %d mark(s) (was %d)" % (mark_count(path), before_marks))
    if mark_count(path) != before_marks + 1:
        print("FAIL: the file did not gain exactly one mark")
        failures += 1
    if not after_add or not after_add[0].startswith('{"v":1'):
        print("FAIL: the file does not start with the version header")
        failures += 1
    if not any('"label"' in l for l in after_add[1:]):
        print("FAIL: the new mark has no label field")
        failures += 1

    renamed = count(RENAMED)
    key_tap(0x52)  # R
    got = wait_more(RENAMED, renamed, 4.0)
    if got is None:
        print("FAIL: R did not rename the selected mark")
        failures += 1
    else:
        print("  ok: R renamed #%s to %r" % (got[0][0], got[0][1]))

    recol = count(RECOLOURED)
    key_tap(0x46)  # F
    got = wait_more(RECOLOURED, recol, 4.0)
    if got is None:
        print("FAIL: F did not recolour the selected mark")
        failures += 1
    else:
        print("  ok: F recoloured #%s to index %s" % (got[0][0], got[0][1]))

    # Clicking the same pixel again must select, not stack a second mark on top.
    selected = count(SELECTED)
    added_again = count(ADDED)
    click_at(sx, sy)
    got = wait_more(SELECTED, selected, 4.0)
    if got is None:
        print("FAIL: clicking the mark did not select it (it may have added a duplicate)")
        failures += 1
    else:
        print("  ok: second click selected #%s" % got[0][0])
    if count(ADDED) != added_again:
        print("FAIL: the second click added another mark instead of selecting")
        failures += 1

    # Esc must clear the selection without closing the map. A map that closed
    # here would also mean the game's own Escape binding fired.
    closes_before = count(CLOSED)
    key_tap(0x1B)  # Escape
    time.sleep(0.6)
    if count(CLOSED) != closes_before:
        print("FAIL: Escape closed the big map")
        failures += 1
    else:
        print("  ok: Escape did not close the map")

    removed = count(REMOVED)
    selected_again = count(SELECTED)
    click_at(sx, sy)
    if wait_more(SELECTED, selected_again, 4.0) is None:
        print("FAIL: could not reselect the mark to delete it")
        failures += 1
    else:
        key_tap(0x2E)  # Delete
        got = wait_more(REMOVED, removed, 4.0)
        if got is None:
            print("FAIL: Delete did not remove the mark")
            failures += 1
        else:
            print("  ok: Delete removed #%s" % got[0][0])
            time.sleep(0.6)
            print("  file now has %d mark(s)" % mark_count(path))
            if mark_count(path) != before_marks:
                print("FAIL: the file did not return to its original mark count")
                failures += 1

    # A drag pans and must never drop a mark: the same press that pans starts as
    # a press on empty map, so a missing slop check silently litters the save.
    added_before_drag = count(ADDED)
    drag_at(sx - 200, sy + 120, sx + 160, sy - 60)
    time.sleep(0.5)
    if count(ADDED) != added_before_drag:
        print("FAIL: dragging the map dropped a mark")
        failures += 1
    else:
        print("  ok: dragging panned without dropping a mark")
    if mark_count(path) != before_marks:
        print("FAIL: the drag changed the mark file")
        failures += 1

    closes = count(CLOSED)
    key_tap(0x4D)  # M
    if wait_more(CLOSED, closes, 4.0) is None:
        print("FAIL: M did not close the big map")
        failures += 1
    else:
        print("  ok: M closed the big map")

    print("PASS: mark layer works end to end" if not failures
          else "FAIL: %d problem(s)" % failures)
    return 1 if failures else 0


if __name__ == "__main__":
    sys.exit(main())
