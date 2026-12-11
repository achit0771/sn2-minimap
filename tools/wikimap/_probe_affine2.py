"""Is the wiki image's pixel grid a clean affine map of game world XY?

Everything downstream depends on this. The map image is the tile pyramid's base,
the markers carry both `x/y` (game world, centimetres) and `pixelX/pixelY`
(image pixels), and 8135 points of paired data is far more than enough to prove
the relation - or to catch the case where the image is rotated, mirrored, or
keyed off a different origin than the one in `bounds`.

Least squares on `pixel = a * world + b`, independently per axis, then the
residuals. If the map is axis-aligned the cross terms vanish and both axes share
one scale; a rotation would put a large residual here even though every single
point still fits its own axis. That is the failure mode worth testing for.
"""
import json
import os

HERE = os.path.dirname(os.path.abspath(__file__))

with open(os.path.join(HERE, 'markers.json'), encoding='utf-8') as fh:
    data = json.load(fh)

markers = [m for m in data['markers']
           if m.get('x') is not None and m.get('pixelX') is not None]
print('paired markers:', len(markers))

# Full affine per axis: pixel = a*x + b*y + c.
rows = [([m['x'], m['y'], 1.0], m['pixelX'], m['pixelY']) for m in markers]


def solve(normal, rhs, n):
    # Gaussian elimination with partial pivoting on an n x (n+1) system.
    a = [row[:] + [rhs[i]] for i, row in enumerate(normal)]
    for i in range(n):
        p = max(range(i, n), key=lambda r: abs(a[r][i]))
        a[i], a[p] = a[p], a[i]
        if abs(a[i][i]) < 1e-12:
            raise SystemExit('singular system')
        for r in range(n):
            if r != i and a[r][i] != 0.0:
                f = a[r][i] / a[i][i]
                for c in range(i, n + 1):
                    a[r][c] -= f * a[i][c]
    return [a[i][n] / a[i][i] for i in range(n)]


def fit(target_index):
    normal = [[0.0] * 3 for _ in range(3)]
    rhs = [0.0] * 3
    for xs, px, py in rows:
        t = px if target_index == 0 else py
        for i in range(3):
            for j in range(3):
                normal[i][j] += xs[i] * xs[j]
            rhs[i] += xs[i] * t
    return solve(normal, rhs, 3)


cx = fit(0)
cy = fit(1)
print('pixelX = %.10g*x + %.10g*y + %.6f' % tuple(cx))
print('pixelY = %.10g*x + %.10g*y + %.6f' % tuple(cy))

worst = 0.0
sumsq = 0.0
for xs, px, py in rows:
    ex = sum(cx[i] * xs[i] for i in range(3)) - px
    ey = sum(cy[i] * xs[i] for i in range(3)) - py
    worst = max(worst, abs(ex), abs(ey))
    sumsq += ex * ex + ey * ey
print('worst residual: %.3f px   rms: %.3f px' % (worst, (sumsq / (2 * len(rows))) ** 0.5))

# What the fit implies for the declared bounds.
b = data['map']['bounds']
for name, (gx, gy) in (('min corner', (b[0][0], b[1][0])), ('max corner', (b[0][1], b[1][1]))):
    print('%s world (%.0f, %.0f) -> pixel (%.1f, %.1f)' %
          (name, gx, gy, cx[0] * gx + cx[1] * gy + cx[2], cy[0] * gx + cy[1] * gy + cy[2]))

# Inverse, which is what the mod actually needs: world from pixel.
det = cx[0] * cy[1] - cx[1] * cy[0]
print('det %.6g -> world-x per pixel %.3f cm, world-y per pixel %.3f cm'
      % (det, 1.0 / abs(cx[0]), 1.0 / abs(cy[1])))
print('scale ratio x/y: %.9f (1.0 = square cells)'
      % (abs(cy[1] / cx[0]) if cx[0] else float('nan')))
