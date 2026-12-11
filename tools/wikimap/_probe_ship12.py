"""What the shipped look would be: 12 px blocks, 40 colours, nav markers on top.

The mip probe says world zoom costs 5.6k rectangles at a 12 px block, which is
comfortably under the 16384-rectangle draw-list limit; 8 px blocks cost 11.5k and
are too close to it. So 12 px is the block size that ships, and this renders what
that actually looks like - with and without the marker layer - before any C++
gets written.
"""
import json
import os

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

# Categories worth showing by default: places you navigate to, not every kelp.
# (groupEn values are the eight the wiki ships: Plants, Resources, Wildlife,
# Tech, Communications, Locations, Biological, Other - 456 of 8135 are nav.)
NAV = {'Locations', 'Tech', 'Communications', 'Biological', 'Other'}


def bake(n=512, colors=40, blur=8.0):
    src = Image.open(SRC).convert('RGB')
    if blur > 0:
        src = src.resize((n * 2, n * 2), Image.BOX).filter(
            ImageFilter.GaussianBlur(blur * n * 2 / 512.0))
    img = src.resize((n, n), Image.BOX)
    q = img.quantize(colors=colors, method=Image.MEDIANCUT)
    pal = q.getpalette()[: colors * 3]
    return q.tobytes(), [(pal[i * 3], pal[i * 3 + 1], pal[i * 3 + 2]) for i in range(colors)], n


def cell_to_px(grid, n, cx, cy, cm_px):
    fx = (cx - GX0) / (GX1 - GX0)
    fy = (GY1 - cy) / (GY1 - GY0)
    return fx * W, fy * H, ((GX1 - GX0) / n) / cm_px


def rects_for(grid, n, cx, cy, cm_px, blk):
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


def draw_markers(img, cx, cy, cm_px, only_nav):
    try:
        data = json.load(open(os.path.join(HERE, 'markers.json'), encoding='utf-8'))
        data = data.get('markers', data) if isinstance(data, dict) else data
    except Exception as exc:              # markers are optional for this probe
        print('  markers skipped:', exc)
        return 0
    px = img.load()
    hit = 0
    for m in data:
        if only_nav and m.get('groupEn') not in NAV:
            continue
        mx = W * 0.5 + (m['x'] - cx) / cm_px
        my = H * 0.5 - (m['y'] - cy) / cm_px
        if not (2 <= mx < W - 2 and 2 <= my < H - 2):
            continue
        col = (255, 214, 80)
        for dy in (-1, 0, 1):
            for dx in (-1, 0, 1):
                if abs(dx) + abs(dy) < 2:
                    px[int(mx) + dx, int(my) + dy] = col
        hit += 1
    return hit


def main():
    base = bake()
    for name, cm_px, cx, cy in VIEWS:
        rects = rects_for(base[0], base[2], cx, cy, cm_px, 12)
        img = Image.new('RGB', (W, H), (10, 14, 18))
        pix = img.load()
        for y0, y1, x0, x1, ci in rects:
            col = base[1][ci]
            for y in range(y0, y1):
                for x in range(x0, x1):
                    pix[x, y] = col
        plain = img.copy()
        plain.save(os.path.join(OUT, 'ship12_%s.png' % name))
        hit = draw_markers(img, cx, cy, cm_px, True)
        img.save(os.path.join(OUT, 'ship12_%s_marked.png' % name))
        print('%-7s rects=%5d verts=%6d markers=%4d' % (name, len(rects), len(rects) * 4, hit))


if __name__ == '__main__':
    main()
