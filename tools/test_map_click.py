"""Click known offsets on the disc and check the world position they report.

The projection is the one place where a transposed rotation still looks
plausible: a mirrored map reports a point the same distance away on the other
side, and "roughly the right distance from the player" is what a bug looks like
when you only eyeball one click. So this checks both axes.

The expected value is computed from the heading and origin that the mod itself
logged with the click, not read from the player line beforehand. That is not
laziness: moving the cursor to the disc is itself mouse movement, and the game
reads look input from raw deltas, so the camera turns during the glide and any
heading sampled before the click is already stale. Using the logged pair makes
the check exact rather than approximate - and it still catches a transpose,
because a transpose changes the answer for a given heading.

Also covers the wheel: one notch over the disc must step the zoom, and one notch
over the game must not.
"""
import ctypes
import math
import os
import re
import sys
import time

HERE = os.path.dirname(os.path.abspath(__file__))
sys.path.insert(0, HERE)
from _click import glide_to  # noqa: E402
from _focus import focus_game  # noqa: E402

user32 = ctypes.windll.user32
user32.SetProcessDpiAwarenessContext(ctypes.c_void_p(-4))

MOUSEEVENTF_LEFTDOWN = 0x0002
MOUSEEVENTF_LEFTUP = 0x0004
MOUSEEVENTF_WHEEL = 0x0800

WIN = "D:/steam/steamapps/common/Subnautica2/Subnautica2/Binaries/Win64"
LOG = WIN + "/mods/sn2-minimap/sn2minimap.log"

CLICK = re.compile(
    r"map click: screen \((-?[\d.]+), (-?[\d.]+)\) heading (-?[\d.]+) deg from "
    r"\((-?[\d.]+), (-?[\d.]+)\) -> offset \((-?[\d.]+), (-?[\d.]+)\) m -> world "
    r"\((-?[\d.]+), (-?[\d.]+)\)")
ZOOM = re.compile(r"zoom -> ([\d.]+) m per radius")

# 2560x1600, size 320, margin 16, anchored top-right.
CX = 2560 - 160 - 16
CY = 160 + 16
RADIUS = 160
RANGE = 150.0
STEP = 80  # px; 80 / (160/150) = 75 m


def tail(path, n=16384):
    with open(path, "rb") as f:
        f.seek(0, os.SEEK_END)
        size = f.tell()
        f.seek(max(0, size - n))
        return f.read().decode("utf-8", "replace")


def last_click():
    found = CLICK.findall(tail(LOG))
    return found[-1] if found else None


def last_zoom():
    # A wider window than the click reader: the zoom only logs when the stop
    # actually changes, so the previous one can be minutes - and a lot of
    # "player raw" lines - behind. Reading 16 KB found nothing and the test then
    # compared against None, which looked like a failure to return to the start.
    found = ZOOM.findall(tail(LOG, 262144))
    return float(found[-1]) if found else None


def click_at(x, y):
    glide_to(x, y)
    time.sleep(0.35)
    user32.mouse_event(MOUSEEVENTF_LEFTDOWN, 0, 0, 0, 0)
    time.sleep(0.12)
    user32.mouse_event(MOUSEEVENTF_LEFTUP, 0, 0, 0, 0)
    time.sleep(0.6)


def wheel_at(x, y, notches):
    """Wheel at (x,y); notches > 0 is away from the user (zoom in)."""
    glide_to(x, y)
    time.sleep(0.3)
    amount = 120 if notches > 0 else -120
    for _ in range(abs(notches)):
        user32.mouse_event(MOUSEEVENTF_WHEEL, 0, 0, amount & 0xFFFFFFFF, 0)
        time.sleep(0.12)
    time.sleep(0.6)


def expect(dx_px, dy_px, hdg_deg):
    """World offset for a disc-space pixel offset, mirroring ui/geom discToWorld."""
    px_per_m = RADIUS / RANGE
    right = dx_px / px_per_m
    ahead = -dy_px / px_per_m
    c = math.cos(math.radians(hdg_deg))
    s = math.sin(math.radians(hdg_deg))
    return c * ahead - s * right, s * ahead + c * right


def check(label, entry, dx_px, dy_px):
    """entry is the last_click() match; compares offsets and world positions."""
    sx, sy = float(entry[0]), float(entry[1])
    hdg = float(entry[2])
    fromx, fromy = float(entry[3]), float(entry[4])
    offx, offy = float(entry[5]), float(entry[6])
    wx, wy = float(entry[7]), float(entry[8])
    want_x, want_y = expect(dx_px, dy_px, hdg)

    ok = True
    # 1 px of cursor error is 0.94 m at this range, so 3 m is "the right pixel".
    if abs(offx - want_x) > 3.0 or abs(offy - want_y) > 3.0:
        ok = False
        print("  %-12s offset (%7.1f, %7.1f) wanted (%7.1f, %7.1f)  MISMATCH"
              % (label, offx, offy, want_x, want_y))
    else:
        print("  %-12s offset (%7.1f, %7.1f) as expected" % (label, offx, offy))
    # The world position must be that offset added to the origin it logged.
    if abs(wx - (fromx + offx)) > 0.2 or abs(wy - (fromy + offy)) > 0.2:
        ok = False
        print("               world (%.1f, %.1f) is not origin (%.1f, %.1f) + offset"
              % (wx, wy, fromx, fromy))
    if abs(sx - (CX + dx_px)) > 3 or abs(sy - (CY + dy_px)) > 3:
        ok = False
        print("               screen (%.0f, %.0f) is not the point asked for (%d, %d)"
              % (sx, sy, CX + dx_px, CY + dy_px))
    return ok


def main():
    if not focus_game():
        print("INCONCLUSIVE: the game is not in the foreground")
        return 2

    failures = 0
    print("disc centre (%d, %d) r=%d range=%.0f m; %d px = %.0f m"
          % (CX, CY, RADIUS, RANGE, STEP, STEP / (RADIUS / RANGE)))

    for label, dx, dy in (
        ("right", STEP, 0),
        ("left", -STEP, 0),
        ("ahead", 0, -STEP),
        ("behind", 0, STEP),
        ("diagonal", STEP, -STEP),
    ):
        before = last_click()
        click_at(CX + dx, CY + dy)
        entry = last_click()
        if entry is None:
            print("  %-12s no map click logged at all" % label)
            failures += 1
            continue
        if entry == before:
            print("  %-12s the click was not reported" % label)
            failures += 1
            continue
        failures += not check(label, entry, dx, dy)

    print("click outside the disc (must not be reported)")
    before = last_click()
    click_at(CX - RADIUS - 60, CY)
    if last_click() != before:
        print("  a click outside the disc was reported as a map click")
        failures += 1
    else:
        print("  ignored, as it should be")

    print("wheel over the disc")
    start = last_zoom()
    wheel_at(CX, CY, 1)
    after_in = last_zoom()
    print("  zoom %s -> %s m" % (start, after_in))
    if start is not None and after_in == start:
        print("  a notch over the disc did not change the zoom")
        failures += 1
    wheel_at(CX, CY, -1)
    after_out = last_zoom()
    print("  zoom -> %s m" % after_out)
    if after_out != start:
        print("  one notch each way did not return to the starting stop")
        failures += 1

    print("wheel over the game, far from the disc (must not zoom)")
    held = last_zoom()
    wheel_at(500, 1200, 1)
    if last_zoom() != held:
        print("  a wheel turn off the disc changed the zoom")
        failures += 1
    else:
        print("  ignored, as it should be")

    print("FAIL: %d problem(s)" % failures if failures else "PASS: all disc input checks")
    return 1 if failures else 0


if __name__ == "__main__":
    sys.exit(main())
