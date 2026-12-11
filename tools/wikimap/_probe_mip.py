"""Per-zoom baked layers: blur to the screen block, then quantise.

The measurements so far say the wiki art is *noisy*: at the wide zoom one screen
block covers several samples that all differ slightly, so runs never merge and a
fullscreen map costs 12k+ rectangles. Blurring each zoom level down to the size
where one baked sample is about one screen block, and quantising after the blur,
is what turns the noise into the flat bands the disc already uses.

Measured here: rectangles per layer, and what it looks like.
"""
import os

from PIL import Image, ImageFilter

HERE = os.path.dirname(os.path.abspath(__file__))
OUT = os.path.join(HERE, 'out')
SRC = os.path.join(HERE, 'simple.webp')
GX0, GY0, GX1, GY1 = (-386840.0, 268460.0, -59160.0, 596140.0)
W, H = 1600, 900

# (name, cm per screen pixel, centre) - the zooms the big map would offer.
VIEWS = (
    ('world', 205.0, -222000.0, 432000.0),
    ('region', 45.0, -325000.0, 430000.0),
    ('local', 12.0, -337109.0, 433224.0),
)


def bake(n, colors, blur):
    src = Image.open(SRC).convert('RGB')
    if blur > 0:
        src = src.filter(ImageFilter.GaussianBlur(blur))
    img = src.resize((n, n), Image.BOX)
    q = img.quantize(colors=colors, method=Image.MEDIANCUT)
    pal = q.getpalette()[: colors * 3]
    return q.tobytes(), [(pal[i * 3], pal[i * 3 + 1], pal[i * 3 + 2]) for i in range(colors)], n


def draw(base, cx, cy, cm_px, blk):
    grid, pal, n = base
    rects = []
    for sy in range(0, H, blk):
        y1 = min(sy + blk, H)
        fy = (GY1 - (cy + (H * 0.5 - (sy + y1) * 0.5) * cm_px)) / (GY1 - GY0)
        if not (0.0 <= fy < 1.0):
            continue
        gy = int(fy * (n - 1) + 0.5)
        start, prev = None, -2
        for sx in range(0, W, blk):
            x1 = min(sx + blk, W)
            fx = ((cx + ((sx + x1) * 0.5 - W * 0.5) * cm_px) - GX0) / (GX1 - GX0)
            idx = grid[gy * n + int(fx * (n - 1) + 0.5)] if 0.0 <= fx < 1.0 else -2
            if idx != prev:
                if start is not None:
                    rects.append((sy, y1, start, sx, prev))
                start, prev = (None, -2) if idx == -2 else (sx, idx)
        if start is not None:
            rects.append((sy, y1, start, W, prev))
    return rects


def render(rects, pal, path):
    img = Image.new('RGB', (W, H), (10, 14, 18))
    px = img.load()
    for y0, y1, x0, x1, ci in rects:
        col = pal[ci]
        for y in range(y0, y1):
            for x in range(x0, x1):
                px[x, y] = col
    img.save(path)


def main():
    print('%-7s %5s %5s %5s %6s  %8s' % ('zoom', 'grid', 'pal', 'blur', 'blk', 'rects'))
    for name, cm_px, cx, cy in VIEWS:
        span_cm = W * cm_px
        for grid in (256, 384, 512, 768):
            # blur radius given in source pixels of the 5734 map: one baked
            # sample covers (5734/grid) source px, and we want neighbouring
            # samples to differ only where there is a real edge.
            cell_src = 5734.0 / grid
            for blur in (0, cell_src * 0.5, cell_src * 1.0):
                base = bake(grid, 40, blur)
                best = None
                for blk in (6, 8, 10, 12):
                    r = len(draw(base, cx, cy, cm_px, blk))
                    if best is None or r < 8000:
                        best = (blk, r)
                print('%-7s %5d %5d %5.0f %6d  %8d   (1 sample = %.1f screen px)'
                      % (name, grid, 40, blur, best[0], best[1],
                         (span_cm / W) and ((GX1 - GX0) / grid) / cm_px))
        print()

    # Preview the blur level that will ship.
    for name, cm_px, cx, cy in VIEWS:
        base = bake(512, 48, 5734.0 / 512 * 0.75)
        rects = draw(base, cx, cy, cm_px, 8)
        render(rects, base[1], os.path.join(OUT, 'flat_%s.png' % name))
        print('flat_%s.png  rects=%d' % (name, len(rects)))


if __name__ == '__main__':
    main()
