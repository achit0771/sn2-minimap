"""Refit the world->wiki-pixel transform from the shipped markers.json.

The wiki map draws its markers at pixelX/pixelY inside a 5734x5734 image, from
world coordinates x/y. If that mapping is a pure axis-aligned scale then the
whole full-screen map is a two-line transform, and this script is the evidence
for the constants in src/ui/wiki.h ��� not a guess from eyeballing tiles.

Usage:
    verify_wiki_fit.py <markers.json>
"""

import io
import json
import sys


def fit(xs, ys):
    """Least squares y = a*x + b, plus the worst residual."""
    n = len(xs)
    mx = sum(xs) / n
    my = sum(ys) / n
    sxx = sum((x - mx) ** 2 for x in xs)
    sxy = sum((x - mx) * (y - my) for x, y in zip(xs, ys))
    a = sxy / sxx
    b = my - a * mx
    worst = max(abs(a * x + b - y) for x, y in zip(xs, ys))
    return a, b, worst


def main():
    path = sys.argv[1] if len(sys.argv) > 1 else "markers.json"
    with io.open(path, "r", encoding="utf-8") as f:
        doc = json.load(f)

    markers = doc["markers"]
    print("markers: %d" % len(markers))
    print("map meta: %s" % json.dumps({
        k: doc["map"][k] for k in ("imageWidth", "imageHeight", "bounds", "tileMaxLevel")
    }))

    for axis, world_key, pixel_key in (("X", "x", "pixelX"), ("Y", "y", "pixelY")):
        pts = [(m[world_key], m[pixel_key]) for m in markers
               if world_key in m and pixel_key in m]
        a, b, worst = fit([p[0] for p in pts], [p[1] for p in pts])
        print("%s: pixel = %.9f * world %+.6f   (n=%d, max residual %.6f px)"
              % (axis, a, b, len(pts), worst))

    # The bounds in map.bounds describe world coordinates as [[south, west],
    # [north, east]]; check they agree with the pixel extents under the fit.
    (south, west), (north, east) = doc["map"]["bounds"]
    a, b, _ = fit([m["x"] for m in markers], [m["pixelX"] for m in markers])
    c, d, _ = fit([m["y"] for m in markers], [m["pixelY"] for m in markers])
    print("fit corners: x %.1f..%.1f -> px %.1f..%.1f" % (west, east,
                                                          a * west + b, a * east + b))
    print("fit corners: y %.1f..%.1f -> py %.1f..%.1f" % (south, north,
                                                          c * south + d, c * north + d))
    print("image is %dx%d" % (doc["map"]["imageWidth"], doc["map"]["imageHeight"]))

    # Depth coverage: the terrain colour ramp needs it, the map itself does not.
    depths = [m["depth"] for m in markers if isinstance(m.get("depth"), (int, float))]
    if depths:
        print("depth: %d/%d labelled, %.1f..%.1f m"
              % (len(depths), len(markers), min(depths), max(depths)))


if __name__ == "__main__":
    main()
