"""Column-major spans: keep the picture sharp, pay per run, not per block.

The row-major probe coarsened the map to 12 px blocks before it was affordable,
and at 12 px the art is mush. But the cost of a run-length decomposition depends
on which way you run: this map is wide and flat - shelves, ridges and coastlines
all stretch sideways - so a *vertical* run inside a 2-3 px column can be hundreds
of pixels long, while a horizontal run inside a row is only a few blocks.

Same picture, different axis. This measures the vertical one at full resolution,
and renders it, so the choice can be made on the pixels rather than the counts.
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


def quantise(n, colors, blur):
    src = Image.open(SRC).convert('RGB')
    if blur:
        src = src.filter(ImageFilter.GaussianBlur(blur))
    img = src.resize((n, n), Image.BOX)
    q = img.quantize(colors=colors, method=Image.MEDIANCUT)
    pal = q.getpalette()[: colors * 3]
    lut = np.array([(pal[i * 3], pal[i * 3 + 1], pal[i * 3 + 2]) for i in range(colors)],
                   dtype=np.uint8)
    return np.array(q, dtype=np.uint8), lut


def spans(base, cx, cy, cm_px, col):
    grid, n = base[0], base[0].shape[0]
    out = []
    for sx in range(0, W, col):
        x1 = min(sx + col, W)
        fx = ((cx + ((sx + x1) * 0.5 - W * 0.5) * cm_px) - GX0) / (GX1 - GX0)
        if not (0.0 <= fx < 1.0):
            continue
        gx = int(fx * (n - 1) + 0.5)
        prev = -2
        start = 0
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
            # idx == -2 means off-map: skip the pixel, no background rect
    return out


def render(spans_, lut, path):
    img = Image.new('RGB', (W, H), (10, 14, 18))
    for x0, x1, y0, y1, ci in spans_:
        img.paste(tuple(int(v) for v in lut[ci]), (x0, y0, x1, y1))
    img.save(path)


def main():
    print('%-7s %5s %4s %4s | %6s %7s' % ('zoom', 'grid', 'pal', 'col', 'spans', 'verts'))
    best = {}
    for n in (512, 1024):
        for colors in (32, 48):
            base = quantise(n, colors, n / 512.0 * 1.5)
            for col in (2, 3, 4, 6, 8):
                counts = []
                for name, cm_px, cx, cy in VIEWS:
                    s = spans(base, cx, cy, cm_px, col)
                    counts.append(len(s))
                    if (name, n, colors) not in best:
                        best[(name, n, colors)] = (col, len(s))
                print('%-7s %5d %4d %4d | %6d %7d  (%d/%d/%d)' %
                      ('all', n, colors, col, sum(counts), sum(counts) * 4,
                       counts[0], counts[1], counts[2]))

    # Ship candidate: 1024 grid, 48 colours, 3 px columns.
    base = quantise(1024, 48, 3.0)
    for name, cm_px, cx, cy in VIEWS:
        s = spans(base, cx, cy, cm_px, 3)
        render(s, base[1], os.path.join(OUT, 'col3_%s.png' % name))
        print('col3_%s.png  spans=%d' % (name, len(s)))


if __name__ == '__main__':
    main()
