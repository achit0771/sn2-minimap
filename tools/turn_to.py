"""Turn the camera to an exact compass heading, using the mod's own readout.

    turn_to.py 90            turn until the heading reads 90 deg
    turn_to.py 90 --tolerance 2

WHY A CLOSED LOOP: `look.py` turns by a measured pixels-per-degree constant,
and that constant is only right for one in-game sensitivity setting. In
practice a 180 deg request produced 220 deg, which is fine for "look over
there" but useless for framing a screenshot or lining up a click on something
I can only identify by bearing. The mod already prints `heading=` every two
seconds to the loader log; reading it back turns the guess into a servo.

Directions: the number this reads is the `heading=` the mod logs, which is
`atan2(forward.Y, forward.X)` in degrees - UE's yaw, so it grows when the view
turns right. It is NOT the compass the player sees on screen: north is -Y, so
the on-screen bearing is `heading + 90` (a heading of -118 logs as HDG 242, and
the disc's "N" sits at heading -90). Targets here are in log space.
"""
import ctypes
import os
import re
import sys
import time

user32 = ctypes.windll.user32
user32.SetProcessDpiAwarenessContext(ctypes.c_void_p(-4))

MOUSEEVENTF_MOVE = 0x0001
PIXELS_PER_DEGREE = 4.6  # see docstring: nominal, corrected by the loop
MAX_STEP_PX = 60.0       # one huge jump gets clamped by the engine

LOG = os.environ.get("SN2_LOADER_LOG") or (
    r"D:\steam\steamapps\common\Subnautica2\Subnautica2\Binaries\Win64\logs\loader.log"
)
HEADING_RE = re.compile(rb"player raw:.*heading=(-?[0-9.]+) deg")
HERE = os.path.dirname(os.path.abspath(__file__))
sys.path.insert(0, HERE)


def screen_centre():
    return user32.GetSystemMetrics(0) // 2, user32.GetSystemMetrics(1) // 2


def read_heading():
    """Last heading the mod logged, or None."""
    try:
        with open(LOG, "rb") as f:
            f.seek(0, os.SEEK_END)
            f.seek(max(0, f.tell() - 65536))
            tail = f.read()
    except OSError:
        return None
    hits = HEADING_RE.findall(tail)
    return float(hits[-1]) if hits else None


def wrap(deg):
    return (deg + 180.0) % 360.0 - 180.0


def step(dx):
    user32.mouse_event(MOUSEEVENTF_MOVE, int(round(dx)), 0, 0, 0)


def main():
    if len(sys.argv) < 2:
        raise SystemExit("usage: turn_to.py <heading> [--tolerance DEG]")
    target = float(sys.argv[1])
    tol = 3.0
    for i, a in enumerate(sys.argv):
        if a == "--tolerance":
            tol = float(sys.argv[i + 1])

    cx, cy = screen_centre()
    best = None
    deadline = time.time() + 40.0
    while time.time() < deadline:
        current = read_heading()
        if current is None:
            raise SystemExit("no 'player raw:' line in the log - is the game in world?")
        err = wrap(target - current)
        if abs(err) <= tol:
            print(f"heading {current:.1f} deg (target {target:.1f}, err {err:+.1f})")
            return
        # Keep the pointer off the minimap disc, whose drag handler would eat
        # the motion; the centre of the screen is safe and stable.
        user32.SetCursorPos(cx, cy)
        step(max(-MAX_STEP_PX, min(MAX_STEP_PX, err * PIXELS_PER_DEGREE)))
        if best is None or abs(err) < abs(best):
            best = err
        time.sleep(0.35)
    raise SystemExit(f"gave up: heading stuck at err {best:+.1f} deg")


if __name__ == "__main__":
    main()
