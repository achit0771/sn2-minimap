"""Measure the disc in a capture: border, rings, dot positions, label boxes.

Written for the "two labels printed on top of each other at the centre" bug.
Colours come from the settings file, and ImU32 is 0xAABBGGRR, so a hex colour
of #RRGGBBAA has to be reversed before comparing against pixels.
"""

import sys

from PIL import Image


def rgb_of(hexstr):
    """#RRGGBBAA (file) -> (r, g, b) as drawn."""
    h = hexstr.lstrip("#")
    r, g, b = int(h[0:2], 16), int(h[2:4], 16), int(h[4:6], 16)
    return (r, g, b)


BORDER = rgb_of("#90A0B0FF")
PLAYER = rgb_of("#FFE040FF")  # (255, 224, 64)
MARKTEXT = rgb_of("#E0E0E0C0")  # (224, 224, 224)
VEHICLE = rgb_of("#70E060FF")
BASE = rgb_of("#F0F0F0FF")
BEACON = rgb_of("#F0C030FF")


def near(px, target, tol):
    return all(abs(px[i] - target[i]) <= tol for i in range(3))


def main(path):
    im = Image.open(path).convert("RGB")
    w, h = im.size
    px = im.load()

    # Border bbox -> disc geometry.
    xs, ys = [], []
    for y in range(0, min(h, 600)):
        for x in range(0, w):
            if near(px[x, y], BORDER, 6):
                xs.append(x)
                ys.append(y)
    if not xs:
        print("no border found")
        return 1
    x0, x1, y0, y1 = min(xs), max(xs), min(ys), max(ys)
    cx, cy = (x0 + x1) / 2.0, (y0 + y1) / 2.0
    r = (x1 - x0) / 2.0
    print(f"border bbox x {x0}..{x1} y {y0}..{y1}  diam {x1-x0}  centre ({cx:.1f},{cy:.1f}) r={r:.1f}")

    # Cluster the marker-coloured pixels into blobs, so we can tell a dot from
    # a smear of text.
    def blobs(target, tol, box):
        bx0, by0, bx1, by1 = box
        seen = set()
        out = []
        for y in range(by0, by1):
            for x in range(bx0, bx1):
                if (x, y) in seen:
                    continue
                if not near(px[x, y], target, tol):
                    continue
                stack = [(x, y)]
                seen.add((x, y))
                pts = []
                while stack:
                    cxx, cyy = stack.pop()
                    pts.append((cxx, cyy))
                    for ddx in (-1, 0, 1):
                        for ddy in (-1, 0, 1):
                            nx, ny = cxx + ddx, cyy + ddy
                            if not (bx0 <= nx < bx1 and by0 <= ny < by1):
                                continue
                            if (nx, ny) in seen:
                                continue
                            if near(px[nx, ny], target, tol):
                                seen.add((nx, ny))
                                stack.append((nx, ny))
                if len(pts) >= 4:
                    mx = sum(p[0] for p in pts) / len(pts)
                    my = sum(p[1] for p in pts) / len(pts)
                    out.append((len(pts), mx, my, min(p[0] for p in pts), max(p[0] for p in pts),
                                min(p[1] for p in pts), max(p[1] for p in pts)))
        out.sort(key=lambda t: -t[0])
        return out

    box = (int(x0) - 4, int(y0) - 4, int(x1) + 5, int(y1) + 5)
    for name, colour, tol in (("VEHICLE", VEHICLE, 20), ("BASE", BASE, 12), ("PLAYER", PLAYER, 24)):
        found = blobs(colour, tol, box)
        print(f"\n{name}: {len(found)} blobs")
        for n, mx, my, bx0_, bx1_, by0_, by1_ in found[:8]:
            print(f"  n={n:4d} centre ({mx:.1f},{my:.1f}) box x{bx0_}..{bx1_} y{by0_}..{by1_}"
                  f"  w={bx1_-bx0_+1} h={by1_-by0_+1}"
                  f"  offset from centre ({mx-cx:+.1f},{my-cy:+.1f})")

    # Text: wide-ish blobs of the marker-label colour inside the disc, printed as
    # bounding boxes. A label is many small glyph blobs, so report the row bands
    # instead - cheaper and it shows overlap directly.
    rows = {}
    for y in range(int(y0), int(y1) + 1):
        cnt = 0
        for x in range(int(x0), int(x1) + 1):
            if near(px[x, y], MARKTEXT, 14):
                cnt += 1
        if cnt >= 3:
            rows[y] = cnt
    bands = []
    for y in sorted(rows):
        if bands and y - bands[-1][1] <= 2:
            bands[-1][1] = y
            bands[-1][2] = max(bands[-1][2], rows[y])
        else:
            bands.append([y, y, rows[y]])
    print(f"\nMARKTEXT row bands inside disc: {len(bands)}")
    for b in bands:
        print(f"  rows {b[0]}..{b[1]}  max {b[2]} px  (offset from centre y {b[0]-cy:+.0f}..{b[1]-cy:+.0f})")
    return 0


if __name__ == "__main__":
    sys.exit(main(sys.argv[1] if len(sys.argv) > 1 else "tools/capture_full.png"))
