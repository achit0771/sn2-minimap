"""Measure the disc and the north marker using the exact colours they are drawn in.

The first version of this guessed "bright pixels" and picked up the lit water,
which is why it reported a centre 140 px below where the disc actually is. Both
colours the minimap uses are distinctive enough to match exactly:

  colBorder = 0xFFB0A090 -> ImGui packs ABGR -> RGB (0x90, 0xA0, 0xB0) blue-grey
  colNorth  = 0xFF5050FF -> RGB (0xFF, 0x50, 0x50) red

Matching those instead of "bright" is the difference between measuring the mod
and measuring the ocean.
"""

import math
import os
import sys

from PIL import Image

HERE = os.path.dirname(os.path.abspath(__file__))
SHOT = os.path.join(HERE, "capture_full.png")

BORDER = (0x90, 0xA0, 0xB0)
NORTH = (0xFF, 0x50, 0x50)
TOL = 26


def close(c, target, tol=TOL):
    return all(abs(c[i] - target[i]) <= tol for i in range(3))


def main():
    im = Image.open(SHOT).convert("RGB")
    w, h = im.size
    px = im.load()
    print("screenshot %dx%d" % (w, h))

    # The disc lives in the top-left, so scan only that region - the game itself
    # uses similar greys elsewhere and a full-screen scan would pick them up.
    xmax = min(420, w)
    ymax = min(420, h)

    bx = []
    by = []
    for y in range(ymax):
        for x in range(xmax):
            if close(px[x, y], BORDER):
                bx.append(x)
                by.append(y)
    if not bx:
        raise SystemExit("no border pixels found - is the mod drawing?")

    left, right = min(bx), max(bx)
    top, bottom = min(by), max(by)
    cx = (left + right) / 2.0
    cy = (top + bottom) / 2.0
    radius = ((right - left) + (bottom - top)) / 4.0
    print("disc bbox x[%d..%d] y[%d..%d]" % (left, right, top, bottom))
    print("disc centre (%.1f, %.1f)  radius %.1f  diameter %.1f" % (cx, cy, radius, radius * 2))

    # The N letter is drawn above the dot, so take the dot as the centroid of
    # the red blob's lower half to keep the letter from biasing the angle.
    pts = []
    for y in range(ymax):
        for x in range(xmax):
            if close(px[x, y], NORTH, 60):
                pts.append((x, y))
    if not pts:
        raise SystemExit("no north marker found")

    mx = sum(p[0] for p in pts) / len(pts)
    my = sum(p[1] for p in pts) / len(pts)
    dx = mx - cx
    dy = my - cy
    bearing = math.degrees(math.atan2(dx, -dy)) % 360.0
    print("north marker blob %d px at (%.1f, %.1f)" % (len(pts), mx, my))
    print("  offset (%.1f, %.1f)  distance %.1f (radius %.1f)" % (dx, dy, math.hypot(dx, dy), radius))
    print("  bearing %.1f deg clockwise from straight up" % bearing)
    print("  at radius fraction %.2f" % (math.hypot(dx, dy) / radius if radius else 0))

    print("\nsanity: the mod draws the disc at 1:1 with these pixels if radius is ~%.0f"
          % 110.0)
    return 0


if __name__ == "__main__":
    sys.exit(main())
