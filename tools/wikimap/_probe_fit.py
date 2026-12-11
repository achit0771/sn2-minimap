"""Quality against cost for the big map, on the axis that actually moves.

The map is geometry only - the loader gives a plugin an ImDrawList and nothing
else, so there is no texture to sample and every pixel is a filled rectangle.
That makes one number the whole design: how many rectangles a frame costs.

A 1:1 block grid costs one rectangle per block, so the picture is a mosaic of
8 px squares (or 4 px at four times the cost). Merging neighbours that share a
colour is what buys resolution back: the fill is quantised to 64 colours, so
large stretches of seabed come out as one rectangle and only the busy
shorelines stay at block size.

This sweeps (mip, block) pairs and reports rectangles, vertices, and the cell
size in screen pixels - the last being the honest measure of how coarse the
picture is. 16384 rectangles is the ceiling: ImDrawIdx is 16 bits, four
vertices per rectangle.
"""
import os

from PIL import Image

HERE = os.path.dirname(os.path.abspath(__file__))
OUT = os.path.join(HERE, 'out')
SRC = os.path.join(HERE, 'simple.webp')
GX0, GY0, GX1, GY1 = (-386840.0, 268460.0, -59160.0, 596140.0)
W, H = 1600, 900
CENTRE = (-222000.0, 432000.0)
LIMIT_RECTS = 16384
COLORS = 64

_cache = {}


def baked(n, colors=COLORS):
    key = (n, colors)
    if key in _cache:
        return _cache[key]
    img = Image.open(SRC).convert('RGB').resize((n, n), Image.BOX)
    q = img.quantize(colors=colors, method=Image.MEDIANCUT)
    idx = q.tobytes()
    pal = q.getpalette()[: colors * 3]
    _cache[key] = (idx, [(pal[i * 3], pal[i * 3 + 1], pal[i * 3 + 2])
                         for i in range(colors)], n)
    return _cache[key]


def grid_for(n, cx, cy, cm, blk):
    """Palette index per screen block, -1 outside the map."""
    idx, pal, _ = baked(n)
    cols, rows = (W + blk - 1) // blk, (H + blk - 1) // blk
    out = [-1] * (cols * rows)
    for r in range(rows):
        sy = r * blk
        y = cy + (H * 0.5 - (sy + min(blk, H - sy) * 0.5)) * cm
        fy = (GY1 - y) / (GY1 - GY0)
        if not (0.0 <= fy < 1.0):
            continue
        gy = int(fy * (n - 1) + 0.5)
        for c in range(cols):
            sx = c * blk
            x = cx + ((sx + min(blk, W - sx) * 0.5) - W * 0.5) * cm
            fx = (x - GX0) / (GX1 - GX0)
            if 0.0 <= fx < 1.0:
                out[r * cols + c] = idx[gy * n + int(fx * (n - 1) + 0.5)]
    return out, cols, rows


def merge(grid, cols, rows):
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
                if any(used[j + k] or grid[j + k] != col for k in range(w)):
                    break
                h += 1
            for hh in range(h):
                j = (r + hh) * cols + c
                for k in range(w):
                    used[j + k] = 1
            rects.append((c, w, r, h, col))
    return rects


def render(rects, pal, blk, path):
    img = Image.new('RGB', (W, H), (10, 14, 18))
    px = img.load()
    for c, w, r, h, ci in rects:
        col = pal[ci]
        for y in range(r * blk, min((r + h) * blk, H)):
            for x in range(c * blk, min((c + w) * blk, W)):
                px[x, y] = col
    img.save(path)


def main():
    cx, cy = CENTRE
    span = GX1 - GX0
    print('%-6s %5s %4s %5s | %6s %6s | %s' %
          ('cm/px', 'mip', 'blk', 'cellpx', 'rects', 'verts', 'verdict'))
    for cm in (205.0, 102.0, 45.0, 24.0, 12.0, 6.0):
        best = None
        for blk in (4, 5, 6, 8):
            for n in (128, 256, 512, 1024, 2048):
                cellpx = (span / n) / cm
                if cellpx < blk * 0.9:      # mip finer than the block grid: no gain
                    continue
                if cellpx > blk * 4.0:      # mip too coarse: blocks duplicate cells
                    continue
                grid, cols, rows = grid_for(n, cx, cy, cm, blk)
                rects = merge(grid, cols, rows)
                v = len(rects) * 4
                ok = len(rects) <= LIMIT_RECTS
                # prefer the smallest cell, then the fewest rectangles
                score = (cellpx, len(rects))
                if ok and (best is None or score < best[0]):
                    best = (score, n, blk, cellpx, len(rects), v, grid, cols, rows)
                print('%-6.0f %5d %4d %5.1f | %6d %6d | %s' %
                      (cm, n, blk, cellpx, len(rects), v,
                       'ok' if ok else 'over'))
        if best:
            _, n, blk, cellpx, nr, v, grid, cols, rows = best
            print('  -> pick cm/px %.0f: mip %d, blk %d, cell %.1f px, %d rects' %
                  (cm, n, blk, cellpx, nr))
            render(merge(grid, cols, rows), baked(n)[1], blk,
                   os.path.join(OUT, 'fit_%03.0f.png' % cm))
        print()


if __name__ == '__main__':
    main()
