"""Final budget: block size vs. rectangles, no blur, all three zooms.

The blur was the mush, not the block size. So the real question is just how
coarse the block has to be to stay under the draw-list limit, with the art
untouched. This sweeps block size at the palette size that ships (64) for the
three zooms the big map would offer, and renders the widest one at each size so
the trade is visible rather than inferred.
"""
import os

from PIL import Image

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

# ImGui'ImDrawList uses ImDrawIdx: at 16 bits a draw list tops out at 65536
# vertices, and a run is one quad = 4 vertices. That is the 16384 this whole
# probe is measured against.
VERT_LIMIT = 65536


def bake(n=1024, colors=64):
    img = Image.open(SRC).convert('RGB').resize((n, n), Image.BOX)
    q = img.quantize(colors=colors, method=Image.MEDIANCUT)
    pal = q.getpalette()[: colors * 3]
    return q.tobytes(), [(pal[i * 3], pal[i * 3 + 1], pal[i * 3 + 2]) for i in range(colors)], n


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
            fx = ((cx + ((sx + x1) * 0.5 - W * 0.5) * cm_px) - GX0) / (GX1 - GX0)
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
    grid, pal, n = bake()
    print('%-7s %4s %7s %8s  %s' % ('zoom', 'blk', 'rects', 'verts', 'headroom'))
    for name, cm, cx, cy in VIEWS:
        for blk in (6, 8, 10, 12, 16):
            rs = runs(grid, n, cx, cy, cm, blk)
            v = len(rs) * 4
            print('%-7s %4d %7d %8d  %s' %
                  (name, blk, len(rs), v, 'OK  %.1fx' % (VERT_LIMIT / v) if v < VERT_LIMIT
                   else 'OVER'))
        print()

    for blk in (8, 12):
        rs = runs(grid, n, VIEWS[0][2], VIEWS[0][3], VIEWS[0][1], blk)
        render(rs, pal, os.path.join(OUT, 'final_world_blk%d.png' % blk))
    rs = runs(grid, n, VIEWS[1][2], VIEWS[1][3], VIEWS[1][1], 8)
    render(rs, pal, os.path.join(OUT, 'final_region_blk8.png'))
    rs = runs(grid, n, VIEWS[2][2], VIEWS[2][3], VIEWS[2][1], 8)
    render(rs, pal, os.path.join(OUT, 'final_local_blk8.png'))
    print('previews written')


if __name__ == '__main__':
    main()
