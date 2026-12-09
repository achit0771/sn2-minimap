"""Capture a calibration frame: heading, compass strip, and disc, all at once.

Determining which world axis is north needs two facts from the same instant:

  * the world heading the mod logged (X/Y of the forward vector), and
  * the bearing the game's own compass shows, which is what "north" means to
    the player.

Reading the compass off a screenshot by eye needs the strip enlarged and the
centre marked, because the value that matters is the one under the indicator -
everything else on the strip is decoration. The centre line is drawn in magenta
so it cannot be confused with the game's own white tick marks.

Run it once facing one way, then again after turning roughly 90 degrees: two
pairs settle the axis mapping, where a single pair can be explained by more than
one wrong answer.
"""

import os
import subprocess
import sys
import time

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
from gamepaths import game_dir

from PIL import Image, ImageDraw

HERE = os.path.dirname(os.path.abspath(__file__))
LOG = os.path.join(game_dir(), "sn2minimap.log")
SHOT = os.path.join(HERE, "capture_full.png")


def _isnum(text):
    try:
        float(text)
        return True
    except ValueError:
        return False


def sample():
    """Newest 'player raw' line as (stamp, x, y, z, fx, fy, heading)."""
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
        try:
            fwd = head_part.split("fwd=(")[1].split(")")[0].split()
        except IndexError:
            continue
        nums = [p for p in head_part.split("fwd=")[0].replace("=", " ").split() if _isnum(p)]
        if len(nums) < 3 or len(fwd) < 2:
            continue
        x, y, z = (float(v) for v in nums[:3])
        return stamp, x, y, z, float(fwd[0]), float(fwd[1]), heading
    return None


def wait_still(timeout=40.0):
    """Block until two consecutive samples share a heading, then return the latest."""
    deadline = time.time() + timeout
    previous = None
    while time.time() < deadline:
        current = sample()
        if current and previous and current[0] != previous[0]:
            if abs(current[6] - previous[6]) < 0.3:
                return current
        previous = current
        time.sleep(0.4)
    return sample()


def main():
    still = wait_still()
    if still is None:
        raise SystemExit("no 'player raw' line in the log - is the game running with the mod?")

    stamp, x, y, z, fx, fy, heading = still
    print("still sample  %s" % stamp)
    print("  world       X %.1f  Y %.1f  Z %.1f (m)" % (x, y, z))
    print("  forward     (%.3f, %.3f)  z %.3f" % (fx, fy, 0.0))
    print("  atan2 deg   %.1f" % heading)
    print("  as bearing  %.1f" % (heading % 360.0))

    subprocess.run([sys.executable, os.path.join(HERE, "capture_window.py")], check=False)

    after = sample()
    if after is not None:
        drift = abs(after[6] - heading)
        print("  after shot  %.1f deg (drift %.1f)" % (after[6], drift))
        if drift > 0.5:
            print("  WARNING: heading moved during the capture; the compass below is not this frame")
            return 1

    if not os.path.exists(SHOT):
        raise SystemExit("no screenshot was written")

    im = Image.open(SHOT).convert("RGB")
    w, h = im.size
    print("  screenshot  %dx%d" % (w, h))

    # Compass strip: the whole top band, centred on the middle of the screen and
    # enlarged so the degree numbers are unambiguous.
    half = min(420, w // 2)
    strip = im.crop((w // 2 - half, 0, w // 2 + half, 120))
    strip = strip.resize((strip.width * 3, strip.height * 3), Image.LANCZOS)
    draw = ImageDraw.Draw(strip)
    cx = strip.width // 2
    draw.line([(cx, 0), (cx, strip.height)], fill=(255, 0, 255), width=2)
    out = os.path.join(HERE, "calib_compass.png")
    strip.save(out)
    print("  compass     %s" % out)

    print("\nRead the degree value sitting under the magenta line.")
    print("That is the game's own bearing, which is the definition of north here.")
    print("Use it to confirm you are actually facing 北 before walking - the")
    print("mapping itself is settled by tools/calibrate_north.py, which measures")
    print("where you move rather than what a number says.")
    return 0


if __name__ == "__main__":
    sys.exit(main())
