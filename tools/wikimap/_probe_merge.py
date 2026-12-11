"""Greedy 2D rectangle merge: how few filled rects can cover a quantised grid?

Horizontal runs alone are wasteful on flat areas (a lake is a run per row).
A greedy maximal-rectangle pass over equal colours should collapse those to one
rect per region, which is what makes a baked base layer affordable inside an
ImGui draw list.
"""
import io
import os

from PIL import Image

HERE = os.path.dirname(os.path.abspath(__file__))
SRC = os.path.join(HERE, 'simple.webp')
BOUNDS = (-386840.0, 268460.0, -59160.0, 596140.0)


def grid(n, colors):
    img = Image.open(SRC).convert('RGB').resize((n, n), Image.BOX)
    q = img.quantize(colors=colors, method=Image.MEDIANCUT)
    return q


def view_bounds(n, px_w, px_h, cx_cm, cy_cm, cm_per_px):
    gx0, gy0, gx1, gy1 = BOUNDS
    cell = (gx1 - gx0) / n
    half_w = px_w * 0.5 * cm_per_px
    half_h = px_h * 0.5 * cm_per_px
    i0 = max(int((cx_cm - half_w - gx0) / cell) - 1, 0)
    i1 = min(int((cx_cm + half_w - gx0) / cell) + 2, n)
    j0 = max(int((gy1 - (cy_cm + half_h)) / cell) - 1, 0)
    j1 = min(int((gy1 - (cy_cm - half_h)) / cell) + 2, n)
    return i0, i1, j0, j1


def greedy(q, i0, i1, j0, j1):
    w = i1 - i0
    h = j1 - j0
    idx = list(q.getdata())
    n = q.width
    used = [[False] * w for _ in range(h)]
    val = [[idx[(j0 + j) * n + i0 + i] for i in range(w)] for j in range(h)]
    rects = 0
    for j in range(h):
        for i in range(w):
            if used[j][i]:
                continue
            c = val[j][i]
            # widen
            iw = i
            while iw < w and val[j][iw] == c and not used[j][iw]:
                iw += 1
            # deepen while the full width matches
            jd = j
            while jd < h:
                ok = True
                for k in range(i, iw):
                    if used[jd][k] or val[jd][k] != c:
                        ok = False
                        break
                if not ok:
                    break
                jd += 1
            for jj in range(j, jd):
                for k in range(i, iw):
                    used[jj][k] = True
            rects += 1
    return rects, w * h


def main():
    for n in (192, 256, 384):
        for colors in (64, 128, 256):
            q = grid(n, colors)
            line = 'grid %3d colors %3d:' % (n, colors)
            for label, args in (('world', (1920, 1080, -222000.0, 432000.0, 205.0)),
                                ('mid  ', (1920, 1080, -337109.0, 433224.0, 60.0)),
                                ('close', (1920, 1080, -337109.0, 433224.0, 15.0))):
                b = view_bounds(n, *args)
                r, cells = greedy(q, *b)
                line += '  %s %6d/%6d' % (label, r, cells)
            print(line)


if __name__ == '__main__':
    main()
