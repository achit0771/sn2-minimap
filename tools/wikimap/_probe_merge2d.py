"""Can the map afford 4-6 px blocks instead of 8?

1D runs are what the ladder probe measured. A run is only ever one block tall,
so the picture is a stack of 8 px stripes and the block edge is what reads as
mosaic. The fix costs nothing if the same colour that runs across a row also
runs down the next row: merge vertically and one rectangle replaces several
runs. Greedy the way every tilemap does it - extend right while the colour
matches, then extend down while the whole span matches.

The numbers that matter are rectangles (16384 is the ceiling, four vertices per
rectangle against a 16-bit ImDrawIdx) and whether the result still fits at 4 px.
"""
import os

from PIL import Image

HERE = os.path.dirname(os.path.abspath(__file__))
OUT = os.path.join(HERE, 'out')
SRC = os.path.join(HERE, 'simple.webp')
GX0, GY0, GX1, GY1 = (-386840.0, 268460.0, -59160.0, 596140.0)
W, H = 1600, 900
ZOOMS = (205.0, 102.0, 45.0, 24.0, 12.0)
CENTRE = (-222000.0, 432000.0)
LIMIT_V = 65536


def mip_sizes(cm):
    """Smallest mip whose cell is no coarser than a third of a screen block."""
    span = GX1 - GX0
    for blk in (4, 6, 8):
        pass
    return None


_cache = {}


def baked(n, colors=64):
    key = (n, colors)
    if key in _cache:
        return _cache[key]
    img = Image.open(SRC).convert('RGB').resize((n, n), Image.BOX)
    q = img.quantize(colors=colors, method=Image.MEDIANCUT)
    pal = q.getpalette()[: colors * 3]
    _cache[key] = (q.tobytes(), [(pal[i * 3], pal[i * 3 + 1], pal[i * 3 + 2])
                                 for i in range(colors)], n)
    return _cache[key]


def sample_grid(n, cx, cy, cm, blk):
    """Colour index per screen block, -1 outside the image."""
    cols, rows = (W + blk - 1) // blk, (H + blk - 1) // blk
    out = [-1] * (cols * rows)
    for r in range(rows):
        sy = r * blk
        y = cy + (H * 0.5 - (sy + min(blk, H - sy) * 0.5)) * cm
        fy = (GY1 - y) / (GY1 - GY0)
        if not (0.0 <= fy < 1.0):
            continue
        gy = int(fy * (n - 1) + 0.5)
        base = r * cols
        row = gy * n
        for c in range(cols):
            sx = c * blk
            x = cx + ((sx + min(blk, W - sx) * 0.5) - W * 0.5) * cm
            fx = (x - GX0) / (GX1 - GX0)
            if 0.0 <= fx < 1.0:
                out[base + c] = row + int(fx * (n - 1) + 0.5)
    return out, cols, rows


def merge2d(grid, cols, rows):
    used = bytearray(cols * rows)
    rects = []
    for r in range(rows):
        for c in range(cols):
            i = r * cols + c
            col = grid[i]
            if col < 0 or used[i]:
                continue
            w = 1
            while c + w < cols and not used[i + w] and grid[i + w] == col:
                w += 1
            h = 1
            while r + h < rows:
                j = (r + h) * cols + c
                ok = True
                for k in range(w):
                    if used[j + k] or grid[j + k] != col:
                        ok = False
                        break
                if not ok:
                    break
                h += 1
            for hh in range(h):
                j = (r + hh) * cols + c
                for k in range(w):
                    used[j + k] = 1
            rects.append((c, w, r, h, col))
    return rects


def render(rects, pal, n, cols, cm, path):
    """Draws the merged rectangles back out, so a bug shows as a wrong picture."""
    blk = W // cols
    img = Image.new('RGB', (W, H), (10, 14, 18))
    px = img.load()
    for c, w, r, h, ci in rects:
        col = pal[ci]
        x0, y0 = c * blk, r * blk
        for y in range(y0, min(y0 + h * blk, H)):
            for x in range(x0, min(x0 + w * blk, W)):
                px[x, y] = col
    img.save(path)


def main():
    cx, cy = CENTRE
    print('%-5s %5s %4s %6s | %7s %8s %s' %
          ('cm/px', 'cells', 'blk', 'rects', 'verts', '', 'headroom'))
    for cm in ZOOMS:
        for blk in (4, 6, 8):
            # one mip cell per screen block, but never finer than 2x the block
            need = (GX1 - GX0) / (cm * blk)
            n = 128
            while n < need and n < 2048:
                n *= 2
            g, pal, n = baked(n)
            grid, cols, rows = sample_grid(n, cx, cy, cm, blk)
            rects = merge2d(grid, cols, rows)
            v = len(rects) * 4
            print('%-5.0f %5d %4d %6d | %7d %8s' %
                  (cm, n, blk, len(rects), v,
                   '%.1fx' % (LIMIT_V / v) if v < LIMIT_V else 'OVER'))
            if blk == 4:
                render(rects, pal, n, cols, cm,
                       os.path.join(OUT, 'm2d_%03.0f_b4.png' % cm))


if __name__ == '__main__':
    main()
