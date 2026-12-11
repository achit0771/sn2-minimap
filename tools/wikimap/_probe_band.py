"""Band quantisation: turn the shaded art into a contour chart.

The vertical-span probe at full resolution costs 80k spans at world zoom, and the
12 px block probe costs 4k but looks like mush. Both are the same knob pushed to
opposite ends. A contour chart sits in between: the art is already shaded
bathymetry, so throwing away *shade* and keeping only *depth bands* is not
lossy - it is the thing a nautical chart does. Eight or ten bands mean a wide
shelf is one run, and a median filter before banding stops the speckle from
shattering the runs.
"""
import os

import numpy as np
from PIL import Image, ImageFilter

HERE = os.path.dirname(os.path.abspath(__file__))
OUT = os.path.join(HERE, 'out')
SRC = os.path.join(HERE, 'simple.webp')
GX0, GY0, GX1, GY1 = (-386840.0, 268460.0, -59160.0, 596140.0)
W, H = 1600, 900

VIEWS = (
    ('world', 205.0, -222000.0, 432000.0),
    ('region', 45.0, -325000.0, 430000.0),
    ('local', 12.0, -337109.0, 433224.0),
)

# Depth ramp: the discs use the same light-cyan -> deep-navy order, so the big
# map is read the same way as the disc it replaces.
RAMP = [
    (196, 226, 224), (150, 198, 208), (104, 166, 190), (68, 132, 166),
    (44, 100, 142), (28, 74, 118), (18, 52, 92), (12, 34, 70),
]


def band_image(n, bands, median):
    src = Image.open(SRC).convert('RGB')
    g = src.convert('L').resize((n, n), Image.BOX)
    if median:
        g = g.filter(ImageFilter.MedianFilter(median))
    a = np.array(g, dtype=np.float32) / 255.0
    q = np.clip((a * bands).astype(np.int32), 0, bands - 1)
    return q.astype(np.uint8)


def spans(grid, cx, cy, cm_px, axis, step):
    n = grid.shape[0]
    out = []
    if axis == 'row':
        for sy in range(0, H, step):
            y1 = min(sy + step, H)
            fy = (GY1 - (cy + (H * 0.5 - (sy + y1) * 0.5) * cm_px)) / (GY1 - GY0)
            if not (0.0 <= fy < 1.0):
                continue
            gy = int(fy * (n - 1) + 0.5)
            prev, start = -2, 0
            for sx in range(0, W + 1):
                idx = -2
                if sx < W:
                    fx = ((cx + ((sx + 0.5) - W * 0.5) * cm_px) - GX0) / (GX1 - GX0)
                    if 0.0 <= fx < 1.0:
                        idx = int(grid[gy, int(fx * (n - 1) + 0.5)])
                if idx != prev:
                    if prev >= 0 and sx > start:
                        out.append((sy, y1, start, sx, prev))
                    start, prev = (0, -2) if idx < 0 else (sx, idx)
    else:
        for sx in range(0, W, step):
            x1 = min(sx + step, W)
            fx = ((cx + ((sx + x1) * 0.5 - W * 0.5) * cm_px) - GX0) / (GX1 - GX0)
            if not (0.0 <= fx < 1.0):
                continue
            gx = int(fx * (n - 1) + 0.5)
            prev, start = -2, 0
            for sy in range(0, H + 1):
                idx = -2
                if sy < H:
                    fy = (GY1 - (cy + (H * 0.5 - (sy + 0.5)) * cm_px)) / (GY1 - GY0)
                    if 0.0 <= fy < 1.0:
                        idx = int(grid[int(fy * (n - 1) + 0.5), gx])
                if idx != prev:
                    if prev >= 0 and sy > start:
                        out.append((sx, x1, start, sy, prev))
                    start, prev = (0, -2) if idx < 0 else (sy, idx)
    return out


def render(sp, path, horizontal):
    img = Image.new('RGB', (W, H), (10, 14, 18))
    for a, b, c, d, ci in sp:
        col = RAMP[min(ci, len(RAMP) - 1)]
        box = (a, c, b, d) if horizontal else (a, c, b, d)
        if horizontal:
            box = (c, a, d, b)
        img.paste(col, box)
    img.save(path)


def main():
    print('%-5s %3s %4s %4s | %7s %7s %7s' % ('grid', 'bd', 'med', 'step', 'world', 'region', 'local'))
    for n in (1024, 2048):
        for bands in (6, 8, 12):
            for med in (3, 5):
                g = band_image(n, bands, med)
                for axis, step in (('row', 2), ('col', 3)):
                    c = [len(spans(g, cx, cy, cm, axis, step)) for _, cm, cx, cy in VIEWS]
                    tag = '%s%d' % (axis[0], step)
                    print('%-5d %3d %4d %4s | %7d %7d %7d' % (n, bands, med, tag, *c))

    g = band_image(2048, 8, 5)
    for name, cm, cx, cy in VIEWS:
        for axis, step in (('row', 2), ('col', 3)):
            sp = spans(g, cx, cy, cm, axis, step)
            render(sp, os.path.join(OUT, 'band8_%s_%s%d.png' % (name, axis[0], step)),
                   axis == 'row')
            print('band8_%s_%s%d.png spans=%d' % (name, axis[0], step, len(sp)))


if __name__ == '__main__':
    main()
