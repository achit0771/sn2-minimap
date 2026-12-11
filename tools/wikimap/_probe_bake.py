"""The design that actually fits: sample the base per *screen block*, not per grid cell.

terrain_draw.cpp already solves the same problem - walk fixed-size screen blocks,
quantise each to a palette index, merge horizontal runs. If the wiki base is
baked offline into (a) an indexed 8-bit grid and (b) a small palette, the same
loop paints it with no image decoder in the DLL at all.

Cost is then driven by block size and palette size, *not* by grid resolution -
which is what makes the wiki art usable at all. Measured here.
"""
import math
import os

from PIL import Image

HERE = os.path.dirname(os.path.abspath(__file__))
OUT = os.path.join(HERE, 'out')
SRC = os.path.join(HERE, 'simple.webp')
BOUNDS = (-386840.0, 268460.0, -59160.0, 596140.0)
GX0, GY0, GX1, GY1 = BOUNDS


def make_grid(n, colors):
    """What would be baked into the DLL / data file: indices + palette."""
    img = Image.open(SRC).convert('RGB').resize((n, n), Image.BOX)
    q = img.quantize(colors=colors, method=Image.MEDIANCUT)
    pal = q.getpalette()[: colors * 3]
    rgb = [(pal[i * 3], pal[i * 3 + 1], pal[i * 3 + 2]) for i in range(colors)]
    data = q.tobytes()
    return data, rgb, n


def sample(grid, n, fx, fy):
    """Nearest sample of the baked grid at fractional image coords."""
    x = int(fx * (n - 1) + 0.5)
    y = int(fy * (n - 1) + 0.5)
    if x < 0:
        x = 0
    elif x >= n:
        x = n - 1
    if y < 0:
        y = 0
    elif y >= n:
        y = n - 1
    return grid[y * n + x]


def nearest_in(pal, r, g, b):
    best, bd = 0, 1 << 30
    for i, (pr, pg, pb) in enumerate(pal):
        d = (pr - r) ** 2 + (pg - g) ** 2 + (pb - b) ** 2
        if d < bd:
            bd, best = d, i
    return best


def draw(base, w, h, cx, cy, cm_px, blk):
    """Paint at screen block size `blk`, merging horizontal runs of equal colour.

    Returns (rects, rows) - rects is what the draw list would receive.
    """
    grid, pal, n = base
    rows_x = []
    for sy in range(0, h, blk):
        y0 = sy
        y1 = min(sy + blk, h)
        wy = cy + (h * 0.5 - (y0 + y1) * 0.5) * cm_px
        fy = (GY1 - wy) / (GY1 - GY0)
        run = []
        prev = -1
        for sx in range(0, w, blk):
            x0 = sx
            x1 = min(sx + blk, w)
            wx = cx + ((x0 + x1) * 0.5 - w * 0.5) * cm_px
            fx = (wx - GX0) / (GX1 - GX0)
            if not (0.0 <= fx < 1.0 and 0.0 <= fy < 1.0):
                if run:
                    rows_x.append((y0, y1, run[0], run[1], prev))
                    run = []
                    prev = -1
                continue
            idx = sample(grid, n, fx, fy)
            if idx != prev:
                if run:
                    rows_x.append((y0, y1, run[0], run[1], prev))
                run = [x0, x1]
                prev = idx
            else:
                run[1] = x1
        if run:
            rows_x.append((y0, y1, run[0], run[1], prev))
    return len(rows_x), rows_x


def render(rects, pal, w, h, path):
    img = Image.new('RGB', (w, h), (9, 13, 17))
    px = img.load()
    for y0, y1, x0, x1, ci in rects:
        col = pal[ci]
        for y in range(y0, y1):
            for x in range(x0, x1):
                if 0 <= x < w and 0 <= y < h:
                    px[x, y] = col
    img.save(path)


VIEWS = (
    ('world', 205.0, -222000.0, 432000.0),
    ('region', 40.0, -330000.0, 433000.0),
    ('local', 12.0, -337109.0, 433224.0),
)

W, H = 1600, 900


def main():
    print('%-6s %-5s %-7s %5s %8s' % ('grid', 'pal', 'view', 'blk', 'rects'))
    for n in (512, 1024):
        for colors in (32, 64, 128):
            base = make_grid(n, colors)
            for name, cm_px, cx, cy in VIEWS:
                for blk in (4, 6, 8, 12):
                    r, _ = draw(base, W, H, cx, cy, cm_px, blk)
                    print('%-6d %-5d %-7s %5d %8d' % (n, colors, name, blk, r))
            print()

    # What it looks like at the sizes that are affordable.
    for n, colors, blk, tag in ((1024, 64, 8, 'a'), (1024, 96, 6, 'b'), (512, 64, 4, 'c')):
        base = make_grid(n, colors)
        for name, cm_px, cx, cy in VIEWS:
            r, rects = draw(base, W, H, cx, cy, cm_px, blk)
            render(rects, base[1], W, H, os.path.join(OUT, 'bake_%s_%s.png' % (tag, name)))
            print('bake_%s_%s.png  grid=%d pal=%d blk=%d rects=%d' % (tag, name, n, colors, blk, r))


if __name__ == '__main__':
    main()
