"""The product shot: baked base + the wiki's own marker layer, category-coloured.

The base proves the art is affordable; the markers are the part that makes the
map useful (8135 points with Chinese names, depth and description already
translated). This is what v0.2 would look like, drawn entirely with filled
rects and dots - no texture, no font file.
"""
import json
import os

from PIL import Image, ImageDraw

HERE = os.path.dirname(os.path.abspath(__file__))
OUT = os.path.join(HERE, 'out')
SRC = os.path.join(HERE, 'simple.webp')
MARKERS = os.path.join(HERE, 'markers.json')
GX0, GY0, GX1, GY1 = (-386840.0, 268460.0, -59160.0, 596140.0)

# One colour per groupZh, chosen to sit apart on the pale sea floor.
GROUP_COLOURS = {
    '地点': (255, 96, 48),
    '科技': (255, 208, 64),
    '通讯': (96, 224, 255),
    '利维坦类': (255, 48, 96),
    '资源': (160, 255, 96),
    '固着生命': (176, 128, 255),
    '移动生命': (255, 160, 224),
    '其他': (200, 200, 200),
}


def build_base(n=1024, colors=64):
    img = Image.open(SRC).convert('RGB').resize((n, n), Image.BOX)
    q = img.quantize(colors=colors, method=Image.MEDIANCUT)
    pal = q.getpalette()[: colors * 3]
    rgb = [(pal[i * 3], pal[i * 3 + 1], pal[i * 3 + 2]) for i in range(colors)]
    return q.tobytes(), rgb, n


def draw_base(base, img, w, h, cx, cy, cm_px, blk, px):
    grid, pal, n = base
    for sy in range(0, h, blk):
        y1 = min(sy + blk, h)
        wy = cy + (h * 0.5 - (sy + y1) * 0.5) * cm_px
        fy = (GY1 - wy) / (GY1 - GY0)
        if not (0.0 <= fy < 1.0):
            continue
        gy = int(fy * (n - 1) + 0.5)
        run_start, prev = None, -2
        for sx in range(0, w, blk):
            x1 = min(sx + blk, w)
            wx = cx + ((sx + x1) * 0.5 - w * 0.5) * cm_px
            fx = (wx - GX0) / (GX1 - GX0)
            if not (0.0 <= fx < 1.0):
                if run_start is not None:
                    col = pal[prev]
                    for y in range(sy, y1):
                        for x in range(run_start, sx):
                            px[x, y] = col
                    run_start, prev = None, -2
                continue
            idx = grid[gy * n + int(fx * (n - 1) + 0.5)]
            if idx != prev:
                if run_start is not None:
                    col = pal[prev]
                    for y in range(sy, y1):
                        for x in range(run_start, sx):
                            px[x, y] = col
                run_start, prev = sx, idx
        if run_start is not None:
            col = pal[prev]
            for y in range(sy, y1):
                for x in range(run_start, w):
                    px[x, y] = col


def main():
    with open(MARKERS, encoding='utf-8') as f:
        data = json.load(f)
    markers = data['markers']

    for name, cm_px, cx, cy, blk, dot in (
        ('wiki_world', 205.0, -222000.0, 432000.0, 6, 3),
        ('wiki_region', 45.0, -325000.0, 430000.0, 6, 4),
    ):
        w, h = 1600, 900
        img = Image.new('RGB', (w, h), (10, 14, 18))
        draw_base(build_base(), img, w, h, cx, cy, cm_px, blk, img.load())
        d = ImageDraw.Draw(img, 'RGBA')
        shown = 0
        for m in markers:
            sx = (m['x'] - cx) / cm_px + w * 0.5
            sy = h * 0.5 - (m['y'] - cy) / cm_px
            if not (-20 <= sx < w + 20 and -20 <= sy < h + 20):
                continue
            col = GROUP_COLOURS.get(m['groupZh'], (200, 200, 200))
            d.ellipse([sx - dot, sy - dot, sx + dot, sy + dot], fill=col + (235,))
            shown += 1
        img.save(os.path.join(OUT, name + '.png'))
        print('%s.png  markers drawn %d / %d' % (name, shown, len(markers)))


if __name__ == '__main__':
    main()
