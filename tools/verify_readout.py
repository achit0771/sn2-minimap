"""Check the on-screen readout against one logged frame.

The mod's numbers are easy to believe and hard to check: a bearing that is 90
degrees out still looks like a bearing, and the north marker on the disc still
looks like a north marker. So this measures the things that can be measured from
a screenshot and compares them with what the log says the engine reported at the
same moment.

What it measures, without any OCR:

  * the disc centre, from the yellow player arrow. The arrow is a fixed triangle
    whose tip sits 7 px above the centre, so the tip row pins the centre.
  * the north marker's dot, from its red colour. The letter N is the same
    colour, so the mask is split into connected components and the one sitting
    on the rim is taken.
  * the game's own compass ribbon: the digit positions lie on a straight line in
    bearing, so a least-squares fit over them recovers that line, and evaluating
    it at the bright pointer gives the heading the game itself is displaying.

Usage:
    python tools/verify_readout.py tools/capture_full.png --heading -9.7

--heading is the `heading=` value from the mod log for the same frame.
"""

import argparse
import itertools
import math
import sys

import numpy as np
from PIL import Image

# Colours as the mod writes them. ImGui packs 0xAABBGGRR, so the byte order in
# config.h is reversed relative to an RGB tuple.
COL_PLAYER_RGB = (255, 224, 64)   # Config::colPlayer = 0xFF40E0FF
COL_NORTH_RGB = (255, 80, 80)     # Config::colNorth  = 0xFF5050FF

DISC_MARGIN = 16.0                # Config::margin
DISC_SIZE = 220.0                 # Config::size
ARROW_TIP = 7.0                   # drawPlayerArrow: tip above the centre
NORTH_INSET = 2.0                 # drawNorthMarker: dot sits radius-2 from centre

NUMBER_BAND = (56, 92)            # rows containing the ribbon digits
# Rows that hold the pointer and nothing attached to it. Starting at 20 matters:
# one row higher the pointer merges into the skyline above it, stops looking
# like a triangle, and the shape test rejects it.
POINTER_BAND = (20, 40)


def near(rgb, target, tol):
    """Boolean mask of pixels within `tol` of `target` in every channel."""
    return np.all(np.abs(rgb - np.array(target, dtype=int)) <= tol, axis=2)


def components(mask, min_px=4):
    """8-connected components as lists of (y, x) pixel coordinates."""
    seen = np.zeros_like(mask, dtype=bool)
    out = []
    height, width = mask.shape
    for sy, sx in zip(*np.nonzero(mask)):
        if seen[sy, sx]:
            continue
        stack = [(sy, sx)]
        seen[sy, sx] = True
        pts = []
        while stack:
            y, x = stack.pop()
            pts.append((y, x))
            for dy in (-1, 0, 1):
                for dx in (-1, 0, 1):
                    ny, nx = y + dy, x + dx
                    if 0 <= ny < height and 0 <= nx < width and mask[ny, nx] \
                            and not seen[ny, nx]:
                        seen[ny, nx] = True
                        stack.append((ny, nx))
        if len(pts) >= min_px:
            out.append(pts)
    out.sort(key=len, reverse=True)
    return out


def disc_centre(rgb, search=400):
    """Centre of the disc, from the player arrow's tip row.

    The arrow is the only saturated yellow on screen. Its tip row is one or two
    pixels wide and the triangle widens as y increases, so the topmost row that
    contains the colour is the centre minus ARROW_TIP.
    """
    mask = near(rgb, COL_PLAYER_RGB, 70)
    mask[search:, :] = False
    mask[:, search:] = False
    ys, xs = np.nonzero(mask)
    if len(xs) == 0:
        raise SystemExit("no player arrow found: is the readout on screen?")
    tip_y = int(ys.min())
    cx = float(xs[ys == tip_y].mean())
    return cx, tip_y + ARROW_TIP, len(xs)


def north_dot(rgb, cx, cy, radius, search=400):
    """Bearing of the north marker's dot, degrees clockwise from up.

    The letter N is drawn just outside the dot in the same colour, so the mask
    holds two blobs. The dot is the one whose centroid sits closer to the rim;
    averaging both would bias the bearing by several degrees.
    """
    mask = near(rgb, COL_NORTH_RGB, 55)
    mask[search:, :] = False
    mask[:, search:] = False
    blobs = components(mask)
    if not blobs:
        raise SystemExit("no north marker found: is showNorthMarker off?")
    want = radius - NORTH_INSET
    best = None
    for pts in blobs:
        arr = np.array(pts, dtype=float)
        mx, my = arr[:, 1].mean(), arr[:, 0].mean()
        r = math.hypot(mx - cx, my - cy)
        if best is None or abs(r - want) < best[0]:
            best = (abs(r - want), mx, my, r, len(pts))
    _, mx, my, r, n = best
    bearing = math.degrees(math.atan2(mx - cx, -(my - cy))) % 360.0
    return bearing, r, n, len(blobs)


def ribbon_clusters(gray, x_min):
    """Column runs in the digit band that are digit-sized.

    The glyphs are pale text over bright water, so a fixed threshold picks up
    clouds and reef. Comparing each column against the median of its own row
    removes the background gradient while leaving the glyphs.
    """
    lo, hi = NUMBER_BAND
    band = gray[lo:hi]
    mask = band - np.median(band, axis=1, keepdims=True) > 18
    count = mask.sum(axis=0)

    runs, start = [], None
    for x in range(band.shape[1]):
        if count[x] >= 3:
            if start is None:
                start = x
            end = x
        elif start is not None:
            runs.append((start, end))
            start = None
    if start is not None:
        runs.append((start, band.shape[1] - 1))

    merged = []
    for a, b in runs:
        if merged and a - merged[-1][1] <= 6:
            merged[-1] = (merged[-1][0], b)
        else:
            merged.append((a, b))
    return [((a + b) / 2.0, a, b) for a, b in merged
            if 12 <= (b - a + 1) <= 45 and a > x_min]


def fit_ribbon(clusters, values):
    """Find the bearing(x) = k*x + c line that explains the most numbers.

    Nothing here knows the pixels-per-degree scale: it is recovered from the
    frame. The only premise is the one the compass is built on, that equal
    bearing steps are equal pixel steps. Ransacking all (cluster, value) pairs
    and scoring each hypothesis by how many of the listed numbers it explains
    means stray blobs -- the letter N, a bright wisp of reef -- cannot drag the
    fit, which is what a plain least-squares over every detected blob does.
    """
    best = None
    xs = [c[0] for c in clusters]
    for (i, xi), (j, xj) in itertools.permutations(enumerate(xs), 2):
        if abs(xj - xi) < 20:
            continue
        for a, b in itertools.permutations(values, 2):
            if b <= a:
                continue
            k = (b - a) / (xj - xi)
            if k <= 0:
                continue
            c0 = a - k * xi
            hits = []
            for x in xs:
                want = k * x + c0
                d = min(abs(want - v) for v in values)
                if d < 3.0:
                    hits.append((x, want))
            score = (len(hits), -max(abs(k * x + c0 -
                                      min(values, key=lambda v: abs(v - (k * x + c0))))
                                    for x, _ in hits))
            if best is None or score > best[0]:
                best = (score, k, c0, hits)
    return best


def pointer_x(gray, cx):
    """x of the ribbon's active pointer, found by shape rather than brightness.

    The pointer is a small down-pointing triangle. Brightness alone does not
    find it: it sits over water and is only 10 to 20 levels above its
    surroundings, while the reef behind it is far brighter than the glyphs. Its
    one unambiguous property is that each row is narrower than the row above,
    ending in a one-pixel apex -- so a connected component whose row widths fall
    to nothing is the pointer, and nothing else in the band does that.
    """
    lo, hi = POINTER_BAND
    band = gray[lo:hi]
    mask = band - np.median(band, axis=1, keepdims=True) > 10
    best = None
    for pts in components(mask, min_px=8):
        arr = np.array(pts)
        height = arr[:, 0].max() - arr[:, 0].min() + 1
        width = arr[:, 1].max() - arr[:, 1].min() + 1
        if not (4 <= height <= 12 and 8 <= width <= 44):
            continue
        rows = {}
        for y, x in pts:
            rows.setdefault(y, []).append(x)
        profile = [len(v) for _, v in sorted(rows.items())]
        if profile[0] < 8 or profile[-1] > max(2, profile[0] // 4):
            continue
        # The apex is what matters: it is the pixel the reading is taken at.
        apex_y = max(rows)
        apex_x = float(np.mean(rows[apex_y]))
        if apex_x < cx + 400:
            continue
        if best is None or profile[0] > best[0]:
            best = (profile[0], apex_x)
    return None if best is None else best[1]


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("image")
    ap.add_argument("--heading", type=float,
                    help="the heading= value from the mod log for this frame")
    ap.add_argument("--values", type=str, default="15,30,60,75,105,120,150",
                    help="the compass numbers visible, left to right")
    args = ap.parse_args()

    pil = Image.open(args.image).convert("RGB")
    rgb = np.asarray(pil).astype(int)
    gray = np.asarray(pil.convert("L")).astype(float)

    cx, cy, n_arrow = disc_centre(rgb)
    radius = DISC_SIZE * 0.5
    expect = radius + DISC_MARGIN
    print(f"disc centre   = ({cx:.1f}, {cy:.1f})  expected ({expect:.0f}, "
          f"{expect:.0f})  arrow px={n_arrow}")

    n_bearing, n_len, n_px, n_blobs = north_dot(rgb, cx, cy, radius)
    print(f"north marker  = {n_bearing:6.2f} deg  at {n_len:5.1f} px "
          f"(want {radius - NORTH_INSET:.0f})  dot {n_px} px of {n_blobs} blobs")

    clusters = ribbon_clusters(gray, x_min=cx + 400)
    values = [float(v) for v in args.values.split(",")]
    fit = fit_ribbon(clusters, values)
    if fit is None:
        print(f"ribbon        = {len(clusters)} clusters, no consistent fit")
        return 1
    score, k, c0, hits = fit
    resid = max(abs(k * x + c0 - min(values, key=lambda v: abs(v - (k * x + c0))))
                for x, _ in hits)
    print(f"ribbon        = {len(hits)}/{len(values)} numbers, "
          f"{k:.5f} deg/px, max residual {resid:.2f} deg "
          f"({len(clusters)} clusters seen)")
    for x, want in sorted(hits):
        print(f"    x={x:7.1f} -> {want:6.1f} deg")

    px = pointer_x(gray, cx)
    pointer_bearing = None
    if px is not None:
        pointer_bearing = k * px + c0
        print(f"ribbon pointer= x {px:.1f} -> {pointer_bearing:6.2f} deg")

    print()
    ok = True

    h = math.radians(args.heading) if args.heading is not None else None
    if h is not None:
        marker = math.degrees(math.atan2(-math.cos(h), -math.sin(h))) % 360.0
        err = ((n_bearing - marker + 180) % 360) - 180
        print(f"heading       = {args.heading:7.2f} -> facing {(args.heading + 90) % 360:6.2f} deg")
        print(f"  north marker expected {marker:6.2f}, measured {n_bearing:6.2f}, "
              f"error {err:+.2f} deg")
        if abs(err) >= 1.0:
            ok = False

    if pointer_bearing is not None and args.heading is not None:
        want = (args.heading + 90.0) % 360.0
        err = ((pointer_bearing - want + 180) % 360) - 180
        print(f"  ribbon pointer expected {want:6.2f}, measured {pointer_bearing:6.2f}, "
              f"error {err:+.2f} deg")
        if abs(err) >= 1.5:
            ok = False

    print(f"\n{'PASS' if ok else 'FAIL'}")
    return 0 if ok else 1


if __name__ == "__main__":
    sys.exit(main())
