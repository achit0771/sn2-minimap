"""Offline vectorisation: can the flat map be drawn as outlines instead of blocks?

The block probe settled one thing: to stay under the draw-list limit the picture
has to be coarsened to a 12 px screen grid, and at that size the map is mush. The
other way round is to vectorise once, offline: quantise the art, trace the border
of every colour region, simplify the rings, and ship vertices. Vertex count then
turns into noise, not into the whole screen.

The Painter has no concave fill, so a ring has to become triangles
(ear clipping: n points -> n-2 triangles -> 3(n-2) vertices). That count is what
decides whether this is worth building, and it is exactly what is measured here.
"""
import numpy as np
from PIL import Image, ImageDraw, ImageFilter

import os

HERE = os.path.dirname(os.path.abspath(__file__))
OUT = os.path.join(HERE, 'out')
SRC = os.path.join(HERE, 'simple.webp')


def quantise(n, colors, blur):
    src = Image.open(SRC).convert('RGB')
    if blur:
        src = src.filter(ImageFilter.GaussianBlur(blur))
    img = src.resize((n, n), Image.BOX)
    q = img.quantize(colors=colors, method=Image.MEDIANCUT)
    return np.array(q, dtype=np.uint8), colors


def trace(grid, label):
    """Collect every cell edge between `label` and something else, chained."""
    mask = grid == label
    h, w = mask.shape
    edges = {}                       # start point -> list of end points
    for y in range(h):
        row = mask[y]
        up = mask[y - 1] if y > 0 else np.zeros(w, bool)
        down = mask[y + 1] if y + 1 < h else np.zeros(w, bool)
        for x in range(w):
            if not row[x]:
                continue
            if y == 0 or not up[x]:
                edges.setdefault((x, y), []).append((x + 1, y))
            if y + 1 >= h or not down[x]:
                edges.setdefault((x + 1, y + 1), []).append((x, y + 1))
            if x == 0 or not row[x - 1]:
                edges.setdefault((x, y + 1), []).append((x, y))
            if x + 1 >= w or not row[x + 1]:
                edges.setdefault((x + 1, y), []).append((x + 1, y + 1))

    rings = []
    while edges:
        start = next(iter(edges))
        ring = [start]
        cur = start
        while True:
            nxt = edges.get(cur)
            if not nxt:
                break
            step = nxt.pop()
            if not nxt:
                del edges[cur]
            cur = step
            if cur == start:
                break
            ring.append(cur)
        if len(ring) > 3:
            rings.append(ring)
    return rings


def simplify(ring, eps):
    """Douglas-Peucker on a closed ring."""
    pts = np.array(ring, float)
    if len(pts) < 5:
        return ring
    keep = np.zeros(len(pts), bool)
    keep[0] = keep[-1] = True

    def walk(i0, i1):
        if i1 <= i0 + 1:
            return
        a, b = pts[i0], pts[i1]
        seg = b - a
        norm = np.hypot(*seg)
        sub = pts[i0 + 1:i1]
        if norm == 0:
            d = np.hypot(*(sub - a).T)
        else:
            d = np.abs(seg[0] * (sub[:, 1] - a[1]) - seg[1] * (sub[:, 0] - a[0])) / norm
        k = int(np.argmax(d))
        if d[k] > eps:
            keep[i0 + 1 + k] = True
            walk(i0, i0 + 1 + k)
            walk(i0 + 1 + k, i1)

    walk(0, len(pts) - 1)
    return [ring[i] for i in range(len(pts)) if keep[i]]


def main():
    print('%-5s %5s %4s %5s | %6s %7s %8s %9s' %
          ('grid', 'pal', 'eps', 'blur', 'rings', 'points', 'tris', 'verts'))
    for n in (512, 1024):
        for colors in (24, 48):
            for eps in (0.6, 1.2, 2.0):
                grid, _ = quantise(n, colors, n / 512.0 * 1.5)
                rings, pts, tris = 0, 0, 0
                for label in range(colors):
                    for ring in trace(grid, label):
                        s = simplify(ring, eps)
                        if len(s) < 4:
                            continue
                        rings += 1
                        pts += len(s)
                        tris += len(s) - 2
                print('%-5d %5d %4.1f %5.1f | %6d %7d %8d %9d' %
                      (n, colors, eps, n / 512.0 * 1.5, rings, pts, tris, tris * 3))

    # Show the shapes: simplified rings drawn as lines, so the eye can judge
    # whether a 1024/48/1.2 tracing still reads as the world map.
    grid, colors = quantise(1024, 48, 3.0)
    img = Image.new('RGB', (1024, 1024), (12, 16, 20))
    d = ImageDraw.Draw(img)
    for label in range(colors):
        for ring in trace(grid, label):
            s = simplify(ring, 1.2)
            if len(s) < 4:
                continue
            d.line([tuple(p) for p in s] + [tuple(s[0])], fill=(90, 200, 170), width=1)
    img.save(os.path.join(OUT, 'vector_rings.png'))
    print('vector_rings.png written')


if __name__ == '__main__':
    main()
