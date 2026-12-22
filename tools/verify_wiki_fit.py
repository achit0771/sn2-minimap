"""Compare Wiki standard tile positions to the legacy pixel fields.

The site prefers gameToWikiLatLng(x,y) and renders through createWikiCrs().
pixelY counts from the opposite edge of the image. Never fit the display
projection to that raw field. Run with an optional path to markers.json.
"""

import json
import sys
from pathlib import Path


def tile_position(x, y, bounds):
    """Apply the site's -90 degree location transform and Leaflet axes."""
    (south, west), (north, east) = bounds
    cx = (west + east) / 2
    cy = (south + north) / 2
    lng = cx + (x - cy)
    lat = cy - (y - cx)
    return (lng - west) / (east - west), (north - lat) / (north - south)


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
    path = Path(sys.argv[1]) if len(sys.argv) > 1 else Path(__file__).parent / "wikimap" / "markers.json"
    doc = json.loads(path.read_text(encoding="utf-8"))
    meta = doc["map"]
    width, height = meta["imageWidth"], meta["imageHeight"]
    markers = doc["markers"]
    print("markers: %d" % len(markers))
    errors = []
    for m in markers:
        u, v = tile_position(m["x"], m["y"], meta["bounds"])
        errors.append(max(abs(u * width - m["pixelX"]), abs(v * height - (height - m["pixelY"]))))
    print("standard map vs legacy X and inverted Y: max per-axis error %.6f px" % max(errors))
    if max(errors) > 0.005001:
        raise SystemExit("outside the two-decimal rounding interval")
    for axis, key, pixel in (("X", "x", "pixelX"), ("Y", "y", "pixelY")):
        a, b, worst = fit([m[key] for m in markers],
                          [m[pixel] if key == "x" else height - m[pixel] for m in markers])
        print("%s: display = %.9f * world %+.6f (max residual %.6f px)" % (axis, a, b, worst))


if __name__ == "__main__":
    main()
