"""Watch the position log until the player walks a straight line, then settle the
axis mapping from that walk.

Interactive prompts do not survive an automation loop, and asking someone to press
Enter at the exact moment they stopped swimming makes the sampled end position a
guess. So this detects the movement episode itself:

  stationary -> (position starts changing) -> moving -> stationary again

The start is the last resting sample before the movement, the end is the first
resting sample after it. A walk that curves is rejected rather than silently
averaging into the answer.

The compass bearing is supplied on the command line because only the player can
read it; everything else is measured.
"""

import argparse
import math
import os
import sys
import time

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
from gamepaths import game_dir

LOG = os.path.join(game_dir(), "sn2minimap.log")

REST_EPS = 0.08      # metres between samples that still counts as standing still
MIN_TRAVEL = 3.0     # ignore anything shorter than this; it is drift, not a walk


def _isnum(text):
    try:
        float(text)
        return True
    except ValueError:
        return False


def sample():
    """Newest 'player raw' line as (stamp, x, y, z, heading)."""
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


def neat(deg):
    return (deg + 180.0) % 360.0 - 180.0


def watch(timeout, bearing):
    """Block until one movement episode completes; return (start, end) samples."""
    deadline = time.time() + timeout
    last = None
    resting = None          # last sample known to be stationary
    moving = False
    walk_start = None
    last_moving = None
    announce = time.time()

    while time.time() < deadline:
        cur = sample()
        if cur is None:
            time.sleep(0.3)
            continue

        if last is not None and cur[0] != last[0]:
            step = math.hypot(cur[1] - last[1], cur[2] - last[2])

            if not moving:
                if step > REST_EPS:
                    moving = True
                    walk_start = last
                    last_moving = cur
                    print("movement detected at X %.1f Y %.1f" % (cur[1], cur[2]),
                          flush=True)
                else:
                    resting = cur
            else:
                if step > REST_EPS:
                    last_moving = cur
                # Two consecutive still samples end the episode.
                prev = last
                if (abs(cur[1] - prev[1]) < REST_EPS and abs(cur[2] - prev[2]) < REST_EPS
                        and cur[0] != prev[0]):
                    travel = math.hypot(cur[1] - walk_start[1], cur[2] - walk_start[2])
                    if travel >= MIN_TRAVEL:
                        print("stopped at X %.1f Y %.1f after %.1f m"
                              % (cur[1], cur[2], travel), flush=True)
                        return walk_start, cur
                    moving = False
                    walk_start = None

        last = cur
        if time.time() - announce > 20.0:
            print("still watching...", flush=True)
            announce = time.time()
        time.sleep(0.3)

    return None, None


def report(start, end, bearing):
    dx = end[1] - start[1]
    dy = end[2] - start[2]
    dz = end[3] - start[3]
    planar = math.hypot(dx, dy)

    print()
    print("walk   dX %.2f  dY %.2f  dZ %.2f  (%.1f m in the map plane)"
          % (dx, dy, dz, planar))

    travel = math.degrees(math.atan2(dy, dx))
    heading_delta = neat(end[4] - start[4])
    print("travel direction atan2(dY,dX) = %.1f deg" % travel)
    print("compass bearing while walking = %.1f deg" % bearing)
    print("mod heading drift during walk = %.1f deg" % heading_delta)

    if abs(heading_delta) > 20.0:
        print()
        print("The player turned while walking, so the straight-line assumption is")
        print("broken. Re-run and hold one direction.")
        return 1

    north_world = (travel - bearing) % 360.0
    print()
    print("=> north is at %.1f deg in atan2(dY, dX) world space" % north_world)

    for label, expect in (("+Y", 90.0), ("-Y", -90.0), ("+X", 0.0), ("-X", 180.0)):
        err = abs(neat(north_world - expect))
        print("   %-3s off by %5.1f deg" % (label, err))

    best_label, best_expect = min(
        (("+Y", 90.0), ("-Y", -90.0), ("+X", 0.0), ("-X", 180.0)),
        key=lambda kv: abs(neat(north_world - kv[1])))
    error = abs(neat(north_world - best_expect))

    print()
    if error > 25.0:
        print("No axis is within 25 deg - the walk was not straight, or the compass")
        print("bearing typed in does not match what was on screen. Re-run.")
        return 1
    if best_label == "-Y":
        print("=> north is -Y : agrees with the hardcoded constant in minimap.cpp")
    elif best_label == "+Y":
        print("=> north is +Y : CONTRADICTS the hardcoded -Y (measured twice as -Y).")
        print("   Suspect a stale build or a turn-contaminated walk before editing.")
        return 1
    else:
        print("=> north is %s, which contradicts Z-vertical / XY-plane. Suspicious;" % best_label)
        print("   confirm with a second run facing a different cardinal.")
        return 1
    return 0


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("--bearing", type=float, required=True,
                    help="compass bearing you will walk along (0 = north, clockwise)")
    ap.add_argument("--timeout", type=float, default=180.0)
    args = ap.parse_args()

    cur = sample()
    if cur is None:
        raise SystemExit("no 'player raw' line - is the game running with the mod?")
    print("watching the log from X %.1f Y %.1f (mod heading %.1f)"
          % (cur[1], cur[2], cur[4]))
    print("now: face bearing %.0f and swim a straight line for ~5 seconds" % args.bearing)
    print()

    start, end = watch(args.timeout, args.bearing)
    if start is None:
        print("no qualifying walk was seen within %.0f s" % args.timeout)
        return 1
    return report(start, end, args.bearing)


if __name__ == "__main__":
    sys.exit(main())
