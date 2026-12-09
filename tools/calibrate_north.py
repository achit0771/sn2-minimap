"""Settle which world axis the game calls north, from movement rather than pixels.

Reading the compass off a screenshot means reading a number by eye, and that is
exactly the kind of measurement that produced the false "86 degree" error last
time. Movement gives the answer objectively:

  walk in a straight line while facing a known compass bearing, and the world
  delta is that bearing as a vector in the map plane.

Both ends of the vector come from the mod's own position log, recorded by the
same source at the same rate - no parsing of the HUD, and no colour thresholds
that can latch onto lit water instead of a marker.

The bearing you type in is what the game's compass showed, because that is the
only definition of north this project has to satisfy: whatever the player calls
north. Any cardinal works, so tell it which way you actually faced.
"""

import argparse
import math
import os
import sys
import time

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
from gamepaths import game_dir

LOG = os.path.join(game_dir(), "sn2minimap.log")


def _isnum(text):
    try:
        float(text)
        return True
    except ValueError:
        return False


def sample():
    """Newest 'player raw' line as (stamp, x, y, z, heading) or None."""
    if not os.path.exists(LOG):
        return None
    with open(LOG, "rb") as fh:
        fh.seek(0, os.SEEK_END)
        size = fh.tell()
        fh.seek(max(0, size - 4000))
        lines = fh.read().decode("utf-8", "replace").splitlines()
    for line in reversed(lines):
        if "player raw:" not in line or "heading=" not in line:
            continue
        stamp = line.split("]")[0].lstrip("[")
        body = line.split("player raw:", 1)[1]
        head_part, tail_part = body.split("heading=", 1)
        try:
            heading = float(tail_part.split()[0])
        except (ValueError, IndexError):
            continue
        nums = [p for p in head_part.split("fwd=")[0].replace("=", " ").split() if _isnum(p)]
        if len(nums) < 3:
            continue
        x, y, z = (float(v) for v in nums[:3])
        return stamp, x, y, z, heading
    return None


def wait_new(previous_stamp, timeout=8.0):
    deadline = time.time() + timeout
    while time.time() < deadline:
        current = sample()
        if current and current[0] != previous_stamp:
            return current
        time.sleep(0.3)
    return sample()


def neat(deg):
    return (deg + 180.0) % 360.0 - 180.0


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("--bearing", type=float, default=None,
                    help="compass bearing you faced while walking (0 = north, clockwise). "
                         "Omit to be prompted for it after the walk.")
    args = ap.parse_args()

    first = sample()
    if first is None:
        raise SystemExit("no 'player raw' line yet - start the game with the mod installed")

    print("start  X %.1f  Y %.1f  Z %.1f   heading %.1f" % (first[1], first[2], first[3], first[4]))
    print()
    print("In the game now:")
    print("  1. face a compass direction you can read - 北 / N is the obvious one")
    print("  2. hold forward and swim in a straight line for about 5 seconds")
    print("  3. release, and stop moving completely")
    print()
    input("Press Enter here once you have stopped... ")

    # Take the resting position, not whatever was on screen when Enter arrived:
    # keep sampling until the position stops changing for a couple of seconds.
    settled = sample()
    while True:
        nxt = wait_new(settled[0], timeout=3.0)
        if nxt is None:
            break
        moved = math.hypot(nxt[1] - settled[1], nxt[2] - settled[2])
        settled = nxt
        if moved < 0.05:
            break

    bearing = args.bearing
    if bearing is None:
        answer = input("What bearing did the compass read while you walked (0 = 北/N)? ").strip()
        try:
            bearing = float(answer)
        except ValueError:
            raise SystemExit("that is not a number")

    dx = settled[1] - first[1]
    dy = settled[2] - first[2]
    dz = settled[3] - first[3]

    print()
    print("end    X %.1f  Y %.1f  Z %.1f   heading %.1f" % (settled[1], settled[2], settled[3],
                                                            settled[4]))
    print("delta  dX %.2f  dY %.2f  dZ %.2f  (metres)" % (dx, dy, dz))

    planar = math.hypot(dx, dy)
    if planar < 3.0:
        raise SystemExit("\nmoved less than 3 m in the map plane - was forward held long enough?")

    travel = math.degrees(math.atan2(dy, dx))
    print("travel direction, atan2(dY, dX) = %.1f deg" % travel)
    print("compass said you were facing    = %.1f deg" % bearing)

    # The world direction of compass bearing 0 (north) is wherever the travel
    # vector sits once the bearing is subtracted.
    north_world = (travel - bearing) % 360.0
    print()
    print("=> world direction of north = %.1f deg in atan2(dY, dX)" % north_world)

    candidates = [
        ("+Y", 90.0),
        ("-Y", -90.0),
        ("+X", 0.0),
        ("-X", 180.0),
    ]
    label, expect = min(candidates, key=lambda kv: abs(neat(north_world - kv[1])))
    error = abs(neat(north_world - expect))
    print("closest axis: %s   (off by %.1f deg)" % (label, error))

    # The mod's own forward-heading convention needs to agree too: turning right
    # has to increase the compass number, or the disc will spin backwards even
    # once the axis is right.
    heading_delta = neat(settled[4] - first[4])
    print()
    print("mod heading changed by %.1f deg during the walk" % heading_delta)
    print("(the player did not turn, so this should be ~0; a large value means the")
    print(" walk was not straight and the numbers above are unreliable)")

    if error > 25.0:
        print()
        print("That is too far from any axis to call. Either the walk curved, or the")
        print("compass was not where you thought. Run it again.")
        return 1

    if abs(heading_delta) > 25.0:
        print()
        print("The heading moved during the walk, so the travel vector is not a straight")
        print("line in the direction you faced. Re-run and do not turn while swimming.")
        return 1

    print()
    if label == "-Y":
        print("=> north is -Y, which matches the hardcoded constant in minimap.cpp.")
    elif label == "+Y":
        print("=> north is +Y, which CONTRADICTS the hardcoded -Y")
        print("   (measured twice: compass 0 -> -Y, compass 90 -> +X). Either the walk")
        print("   was bad or the build under test is stale - investigate before editing.")
        return 1
    else:
        print("=> north is along %s, which contradicts the axis calibration" % label)
        print("   (Z vertical, map plane XY). Do not trust this result -")
        print("   re-run facing a different cardinal before believing it.")
        return 1
    return 0


if __name__ == "__main__":
    sys.exit(main())
