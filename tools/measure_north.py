"""Measure the disc and the north marker using the exact colours they are drawn in.

The first version of this guessed "bright pixels" and picked up the lit water,
which is why it reported a centre 140 px below where the disc actually is. Both
colours the minimap uses are distinctive enough to match exactly:

  colBorder = 0xFFB0A090 -> ImGui packs ABGR -> RGB (0x90, 0xA0, 0xB0) blue-grey
  colNorth  = 0xFF5050FF -> RGB (0xFF, 0x50, 0x50) red

Matching those instead of "bright" is the difference between measuring the mod
and measuring the ocean.

The second version still took a bounding box of every border-coloured pixel. The
readout text under the disc antialiases to (161, 160, 160), which is inside the
colour tolerance, so the box grew 122 px downwards and the centre came out 6.4 px
low. It now takes the largest connected component of border pixels (the rim
alone) and fits a circle to it; the residual is ~0.3 px, so the centre is exact
rather than approximate. Same for red: the dot and the "N" letter are separate
blobs and are never averaged together.

Usage: python tools/measure_north.py [screenshot.png] [compass-degrees]

With the compass heading that was on screen when the shot was taken, it prints
the expected bearing for north = world -Y and whether the pixels agree.
"""

import math
import os
import sys

from PIL import Image

HERE = os.path.dirname(os.path.abspath(__file__))
# Kept stills are named calib_*.png (and gitignored); pass a path to measure
# your own shot instead.
SHOT = os.path.join(HERE, "calib_menu.png")

BORDER = (0x90, 0xA0, 0xB0)
NORTH = (0xFF, 0x50, 0x50)

# Tight on purpose. The rim is drawn with no antialiasing into a flat colour, so
# the core pixels are exactly (144,159,175); a loose tolerance instead catches
# whatever the world behind the disc happens to be. At 22 the sky in a bright
# surface frame contributes 14 465 pixels near the border colour and the
# "largest component" becomes the sky, not the ring - the fit then landed at
# (301.5, 35.8) with a 30 px residual and reported north 80 deg wrong.
TOL = 10

# Only scan the top-left corner: the disc is anchored there and the game uses
# similar greys elsewhere on screen.
SCAN = 420


def close(c, target, tol=TOL):
    return all(abs(c[i] - target[i]) <= tol for i in range(3))


def blobs(points):
    """8-connected components of a set of (x, y) pixels, largest first."""
    remaining = set(points)
    out = []
    while remaining:
        seed = remaining.pop()
        comp = [seed]
        stack = [seed]
        while stack:
            x, y = stack.pop()
            for dx in (-1, 0, 1):
                for dy in (-1, 0, 1):
                    n = (x + dx, y + dy)
                    if n in remaining:
                        remaining.discard(n)
                        comp.append(n)
                        stack.append(n)
        out.append(comp)
    out.sort(key=len, reverse=True)
    return out


def fit_circle(points):
    """Algebraic (Kasa) circle fit: returns (cx, cy, r)."""
    n = float(len(points))
    sx = sum(p[0] for p in points)
    sy = sum(p[1] for p in points)
    sxx = sum(p[0] ** 2 for p in points)
    syy = sum(p[1] ** 2 for p in points)
    sxy = sum(p[0] * p[1] for p in points)
    sxz = sum(p[0] * (p[0] ** 2 + p[1] ** 2) for p in points)
    syz = sum(p[1] * (p[0] ** 2 + p[1] ** 2) for p in points)
    sz = sum(p[0] ** 2 + p[1] ** 2 for p in points)

    a = [[sxx, sxy, sx], [sxy, syy, sy], [sx, sy, n]]
    b = [sxz, syz, sz]
    for i in range(3):
        p = max(range(i, 3), key=lambda r: abs(a[r][i]))
        a[i], a[p] = a[p], a[i]
        b[i], b[p] = b[p], b[i]
        for r in range(3):
            if r == i:
                continue
            f = a[r][i] / a[i][i]
            for c in range(i, 3):
                a[r][c] -= f * a[i][c]
            b[r] -= f * b[i]
    da, db, dc = (b[i] / a[i][i] for i in range(3))
    cx = da / 2.0
    cy = db / 2.0
    return cx, cy, math.sqrt(dc + cx * cx + cy * cy)


def main():
    shot = sys.argv[1] if len(sys.argv) > 1 else SHOT
    compass = float(sys.argv[2]) if len(sys.argv) > 2 else None

    im = Image.open(shot).convert("RGB")
    w, h = im.size
    px = im.load()
    print("screenshot %s  %dx%d" % (os.path.basename(shot), w, h))

    xmax = min(SCAN, w)
    ymax = min(SCAN, h)

    rim_px = [(x, y) for y in range(ymax) for x in range(xmax) if close(px[x, y], BORDER)]
    if not rim_px:
        raise SystemExit("no border pixels found - is the mod drawing?")

    rim = blobs(rim_px)
    rim = max(rim, key=len)
    cx, cy, radius = fit_circle(rim)
    resid = sorted(abs(math.hypot(p[0] - cx, p[1] - cy) - radius) for p in rim)
    print("rim: %d px in largest component, circle fit centre (%.2f, %.2f) r=%.2f"
          % (len(rim), cx, cy, radius))
    print("  fit residual: median %.2f px, p90 %.2f px"
          % (resid[len(resid) // 2], resid[int(len(resid) * 0.9)]))

    red_px = [(x, y) for y in range(ymax) for x in range(xmax) if close(px[x, y], NORTH, 40)]
    if not red_px:
        raise SystemExit("no north marker found")

    # The dot sits on the rim (fraction ~0.99 measured) and the letter sits
    # radially outside it (~1.09). Picking "the largest blob" is not enough:
    # when north points straight up the two touch and merge into one blob whose
    # centroid lands on the letter, reading 1.09 r. Keep only the red pixels in
    # the dot's radius band and take their centroid - that is the marker.
    band = [(x, y) for (x, y) in red_px
            if 0.90 <= math.hypot(x - cx, y - cy) / radius <= 1.03]
    if not band:
        raise SystemExit("no red pixels near the rim - marker style changed?")
    mx = sum(p[0] for p in band) / len(band)
    my = sum(p[1] for p in band) / len(band)
    n = len(band)

    dx = mx - cx
    dy = my - cy
    bearing = math.degrees(math.atan2(dx, -dy)) % 360.0
    print("north dot: %d px at (%.1f, %.1f)" % (n, mx, my))
    print("  offset (%.1f, %.1f)  distance %.1f (radius %.1f, fraction %.3f)"
          % (dx, dy, math.hypot(dx, dy), radius, math.hypot(dx, dy) / radius))
    print("  bearing %.1f deg clockwise from straight up" % bearing)

    if compass is not None:
        # North is world -Y (measured by walking, see NOTES.md). Facing compass
        # b, north sits b degrees counter-clockwise from straight up.
        want = (360.0 - compass) % 360.0
        err = (bearing - want + 180.0) % 360.0 - 180.0
        print("  compass %.1f -> expected %.1f deg, measured %.1f deg, error %+.1f deg"
              % (compass, want, bearing, err))
        print("  %s" % ("AGREES with north = -Y" if abs(err) <= 3.0 else "DISAGREES - recheck"))

    # Config::size = 220 and margin = 16, so the disc must come out at r=110 with
    # its centre 126 px from the corner. Both still frames measure 109.4 and
    # (126.5, 126.5), which is the check that the disc is sized in the same
    # pixels the screenshot is taken in - the mod reads the window's client rect
    # (commit c46931e), and a mismatch there is what made an earlier version
    # draw a disc that did not line up with the HUD.
    print("\nsanity: config size=220 margin=16 -> radius 110, centre 126;"
          " got radius %.2f, centre (%.1f, %.1f)" % (radius, cx, cy))
    return 0


if __name__ == "__main__":
    sys.exit(main())
