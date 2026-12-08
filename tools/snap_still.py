"""Read the heading, the compass, and the disc in one still frame.

The north marker cannot be validated from a single frame while the player is
turning: the log sample and the screenshot end up describing different headings,
and the error looks like a wrong axis. This waits until the heading stops
changing, captures, then checks that it is still the same afterwards, so the
compass in the picture and the number printed above really are the same instant.

Prints the heading in the game's own convention (0 = north, clockwise) next to
what the disc drew, which is what the marker has to agree with.
"""

import math
import os
import subprocess
import sys
import time

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
from gamepaths import game_dir

LOG = os.path.join(game_dir(), "sn2minimap.log")


def sample():
    """Newest 'player raw' line as (stamp, x, y, z, fx, fy, heading)."""
    with open(LOG, "rb") as fh:
        fh.seek(0, os.SEEK_END)
        size = fh.tell()
        fh.seek(max(0, size - 4000))
        lines = fh.read().decode("utf-8", "replace").splitlines()
    for line in reversed(lines):
        if "player raw:" not in line:
            continue
        stamp = line.split("]")[0].lstrip("[")
        body = line.split("player raw:", 1)[1]
        # X=-3283.0 Y=4422.6 Z=-18.8 (m)  fwd=(0.60 -0.80 0.00) heading=-53.3 deg
        #
        # The heading has to be taken from its own key, not from "the sixth
        # number": the forward vector contributes three numbers before it, so a
        # positional read lands on fwd.z and reports 0.0 every time.
        if "heading=" not in body:
            continue
        head_part, tail_part = body.split("heading=", 1)
        try:
            heading = float(tail_part.split()[0])
        except (ValueError, IndexError):
            continue
        fwd = head_part.split("fwd=(")[1].split(")")[0].split()
        coords = head_part.split("fwd=")[0].replace("=", " ").split()
        nums = [p for p in coords if _isnum(p)]
        if len(nums) < 3 or len(fwd) < 2:
            continue
        x, y, z = (float(v) for v in nums[:3])
        fx, fy = float(fwd[0]), float(fwd[1])
        return stamp, x, y, z, fx, fy, heading
    return None


def _isnum(text):
    try:
        float(text)
        return True
    except ValueError:
        return False


def wait_still(timeout=30.0):
    """Block until two consecutive samples agree, then return the latest."""
    deadline = time.time() + timeout
    previous = None
    while time.time() < deadline:
        current = sample()
        if current and previous and current[0] != previous[0]:
            if abs(current[6] - previous[6]) < 0.5:
                return current
        previous = current
        time.sleep(0.4)
    return sample()


def main():
    still = wait_still()
    if still is None:
        raise SystemExit("no 'player raw' line in the log yet")
    stamp, x, y, z, fx, fy, heading = still
    print("still sample %s" % stamp)
    print("  world   X %.1f  Y %.1f  Z %.1f (m)" % (x, y, z))
    print("  forward (%.2f, %.2f)  heading %.1f deg" % (fx, fy, heading))
    print("  as a compass bearing: %.1f deg" % (heading % 360.0))

    subprocess.run([sys.executable, os.path.join(os.path.dirname(os.path.abspath(__file__)),
                                                 "capture_window.py")], check=False)

    after = sample()
    if after is not None:
        drift = abs(after[6] - heading)
        print("  heading after capture %.1f deg (drift %.1f)" % (after[6], drift))
        if drift > 1.0:
            print("  WARNING: the player moved during the capture, re-run")
    return 0


if __name__ == "__main__":
    sys.exit(main())
