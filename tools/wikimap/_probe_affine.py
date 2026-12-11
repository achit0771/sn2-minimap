"""Feasibility probe: can the wiki map raster be used as the big-map base layer?

1. Fit world(cm) -> wiki pixel from markers.json (both fields present).
2. Report residual, scale, orientation.
3. Bake a small RGB grid from the wiki raster and save a preview PNG so the
   fidelity of a rect-grid render can be judged before writing C++.
"""
import io
import json
import math
import os

from PIL import Image

HERE = os.path.dirname(os.path.abspath(__file__))


def load_json(name):
    with io.open(os.path.join(HERE, name), 'r', encoding='utf-8') as f:
        return json.load(f)


def fit_affine(pairs):
    """Least squares for px = a*x + b*y + c, py = d*x + e*y + f."""
    n = len(pairs)
    # Normal equations for the 3-parameter linear model, solved by Gaussian
    # elimination on the 3x3 normal matrix (no numpy dependency).
    def solve(xs, ys, zs):
        A = [[0.0] * 4 for _ in range(3)]
        rows = [(1.0, xs[i], ys[i]) for i in range(n)]
        for i in range(3):
            for j in range(3):
                A[i][j] = sum(r[i] * r[j] for r in rows)
            A[i][3] = sum(rows[k][i] * zs[k] for k in range(n))
        # Gaussian elimination with partial pivoting.
        for col in range(3):
            p = max(range(col, 3), key=lambda r: abs(A[r][col]))
            A[col], A[p] = A[p], A[col]
            pv = A[col][col]
            for j in range(col, 4):
                A[col][j] /= pv
            for r in range(3):
                if r != col and A[r][col] != 0.0:
                    f = A[r][col]
                    for j in range(col, 4):
                        A[r][j] -= f * A[col][j]
        return A[0][3], A[1][3], A[2][3]

    xs = [p[0] for p in pairs]
    ys = [p[1] for p in pairs]
    c0, a, b = solve(xs, ys, [p[2] for p in pairs])
    c1, d, e = solve(xs, ys, [p[3] for p in pairs])
    return (a, b, c0), (d, e, c1)


def main():
    m = load_json('markers.json')
    markers = m['markers']
    print('markers', len(markers))

    pairs = [(mk['x'], mk['y'], mk['pixelX'], mk['pixelY'])
             for mk in markers
             if mk.get('pixelX') is not None and mk.get('pixelY') is not None
             and mk.get('x') is not None and mk.get('y') is not None]
    print('with both coords', len(pairs))

    (a, b, c), (d, e, f) = fit_affine(pairs)
    print('px = %.9f*x + %.9f*y + %.3f' % (a, b, c))
    print('py = %.9f*x + %.9f*y + %.3f' % (d, e, f))
    print('scale px per cm: %.9f  (1 px = %.2f m)' % (math.hypot(a, d), 1.0 / math.hypot(a, d) / 100.0))

    resid = []
    for x, y, px, py in pairs:
        ex = a * x + b * y + c - px
        ey = d * x + e * y + f - py
        resid.append(math.hypot(ex, ey))
    resid.sort()
    print('residual px: median %.3f  p90 %.3f  max %.3f' %
          (resid[len(resid) // 2], resid[int(len(resid) * 0.9)], resid[-1]))

    # Where do the world bounds land in pixels, and which image holds them?
    wb = m['map']['bounds']
    print('world bounds', wb)
    for name, (gx, gy) in (('min', (wb[0][0], wb[0][1])), ('max', (wb[1][0], wb[1][1]))):
        print('  %s -> px %.1f py %.1f' % (name, a * gx + b * gy + c, d * gx + e * gy + f))

    print('image size', m['map']['imageWidth'], m['map']['imageHeight'])

    # Lifepod reference cross-check against cal-hd.json.
    cal = load_json('cal-hd.json')
    rp = cal['referencePoints'][0]
    print('lifepod game (%.0f, %.0f) -> px (%.1f, %.1f)' % (
        rp['gameX'], rp['gameY'],
        a * rp['gameX'] + b * rp['gameY'] + c,
        d * rp['gameX'] + e * rp['gameY'] + f))


if __name__ == '__main__':
    main()
