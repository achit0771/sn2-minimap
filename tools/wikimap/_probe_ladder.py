"""The zoom ladder the big map would actually ship, each level on its own mip.

An earlier probe baked one 1024 grid and sampled it at every zoom, which at the
world zoom means stepping 7.7 cells per screen block - reading 1 cell in 8 and
throwing the rest away. That overstates the cost of the detail the picture has
and understates the aliasing. The fix is what any tiled map does: a mip per zoom,
chosen so one mip cell lands on about one screen block.

So this bakes the ladder the map would ship, picks the matching mip for each
level, and reports rectangles and vertices per level. Those counts, not the
earlier ones, are the budget the C++ has to fit inside: 65536 vertices is the
16-bit ImDrawIdx ceiling, i.e. 16384 runs at four vertices each.
"""
import os

from PIL import Image

HERE = os.path.dirname(os.path.abspath(__file__))
OUT = os.path.join(HERE, 'out')
SRC = os.path.join(HERE, 'simple.webp')
GX0, GY0, GX1, GY1 = (-386840.0, 268460.0, -59160.0, 596140.0)
W, H = 1600, 900

# cm per screen pixel. 205 shows the whole 3.28 km map on 1600 px, so that is the
# top of the ladder; each step down halves the span.
ZOOMS = (205.0, 102.0, 45.0, 24.0, 12.0)
CENTRE = (-222000.0, 432000.0)
LIMIT_V = 65536


def mip_for(cm_px, block_px, block_world_cm):
    """Smallest mip whose cell is no coarser than half a screen block."""
    span = GX1 - GX0
    want = span / (block_px * cm_px)          # cells needed for 1 cell = 1 block
    for n in (128, 256, 512, 1024, 2048):
        if n >= want * 0.5:
            return n
    return 2048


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


def runs(grid, n, cx, cy, cm_px, blk):
    out = []
    for sy in range(0, H, blk):
        y1 = min(sy + blk, H)
        fy = (GY1 - (cy + (H * 0.5 - (sy + y1) * 0.5) * cm_px)) / (GY1 - GY0)
        if not (0.0 <= fy < 1.0):
            continue
        gy = int(fy * (n - 1) + 0.5)
        start, prev = None, -2
        for sx in range(0, W, blk):
            x1 = min(sx + blk, W)
            fx = ((cy * 0 + cx + ((sx + x1) * 0.5 - W * 0.5) * cm_px) - GX0) / (GX1 - GX0)
            idx = grid[gy * n + int(fx * (n - 1) + 0.5)] if 0.0 <= fx < 1.0 else -2
            if idx != prev:
                if start is not None:
                    out.append((sy, y1, start, sx, prev))
                start, prev = (None, -2) if idx == -2 else (sx, idx)
        if start is not None:
            out.append((sy, y1, start, W, prev))
    return out


def render(rs, pal, path):
    img = Image.new('RGB', (W, H), (10, 14, 18))
    px = img.load()
    for y0, y1, x0, x1, ci in rs:
        col = pal[ci]
        for y in range(y0, y1):
            for x in range(x0, x1):
                px[x, y] = col
    img.save(path)


def main():
    cx, cy = CENTRE
    print('%-5s %6s %5s %4s | %7s %8s  %s' %
          ('zoom', 'cm/px', 'mip', 'blk', 'rects', 'verts', 'headroom'))
    for cm in ZOOMS:
        best = None
        for blk in (8, 10, 12, 16):
            n = mip_for(cm, blk, blk * cm)
            g, pal, n = baked(n)
            rs = runs(g, n, cx, cy, cm, blk)
            v = len(rs) * 4
            if best is None or v < LIMIT_V:
                best = (blk, n, rs, v, pal)
            if v < LIMIT_V * 0.75:
                break
        blk, n, rs, v, pal = best
        print('%-5.0f %6.0f %5d %4d | %7d %8d  %s' %
              (cm, cm, n, blk, len(rs), v,
               '%.1fx' % (LIMIT_V / v) if v < LIMIT_V else 'OVER'))
        render(rs, pal, os.path.join(OUT, 'ladder_%03.0f.png' % cm))


if __name__ == '__main__':
    main()
