"""Default layer set: what the map looks like with the noise filtered out.

8028 of the 8135 wiki points are resources, plants and wildlife. Drawn
unfiltered they are a confetti blanket that hides the terrain (see
wiki_world.png). The default view should show the ~370 points that are places,
tech and comms - the ones a player navigates to - and let the rest be switched
on per category.
"""
import json
import os

from PIL import Image, ImageDraw

HERE = os.path.dirname(os.path.abspath(__file__))
OUT = os.path.join(HERE, 'out')
SRC = os.path.join(HERE, 'simple.webp')
MARKERS = os.path.join(HERE, 'markers.json')
GX0, GY0, GX1, GY1 = (-386840.0, 268460.0, -59160.0, 596140.0)

DEFAULT_ON = {'地点': (255, 96, 48), '科技': (255, 208, 64),
              '通讯': (96, 224, 255), '利维坦类': (255, 48, 96), '其他': (200, 200, 200)}
OPTIONAL = {'资源': (160, 255, 96), '固着生命': (176, 128, 255), '移动生命': (255, 160, 224)}


def build_base(n=1024, colors=64):
    img = Image.open(SRC).convert('RGB').resize((n, n), Image.BOX)
    q = img.quantize(colors=colors, method=Image.MEDIANCUT)
    pal = q.getpalette()[: colors * 3]
    return q.tobytes(), [(pal[i * 3], pal[i * 3 + 1], pal[i * 3 + 2]) for i in range(colors)], n


def draw_base(base, px, w, h, cx, cy, cm_px, blk):
    grid, pal, n = base
    for sy in range(0, h, blk):
        y1 = min(sy + blk, h)
        fy = (GY1 - (cy + (h * 0.5 - (sy + y1) * 0.5) * cm_px)) / (GY1 - GY0)
        if not (0.0 <= fy < 1.0):
            continue
        gy = int(fy * (n - 1) + 0.5)
        start, prev = None, -2
        for sx in range(0, w, blk):
            x1 = min(sx + blk, w)
            fx = ((cx + ((sx + x1) * 0.5 - w * 0.5) * cm_px) - GX0) / (GX1 - GX0)
            if not (0.0 <= fx < 1.0):
                idx = -2
            else:
                idx = grid[gy * n + int(fx * (n - 1) + 0.5)]
            if idx != prev:
                if start is not None:
                    col = pal[prev]
                    for y in range(sy, y1):
                        for x in range(start, sx):
                            px[x, y] = col
                start, prev = (None, -2) if idx == -2 else (sx, idx)
        if start is not None:
            col = pal[prev]
            for y in range(sy, y1):
                for x in range(start, w):
                    px[x, y] = col


def main():
    with open(MARKERS, encoding='utf-8') as f:
        markers = json.load(f)['markers']

    for name, cm_px, cx, cy, blk, dot, layers in (
        ('default_world', 205.0, -222000.0, 432000.0, 6, 3, DEFAULT_ON),
        ('default_region', 45.0, -325000.0, 430000.0, 6, 4, DEFAULT_ON),
        ('all_region', 45.0, -325000.0, 430000.0, 6, 2, {**DEFAULT_ON, **OPTIONAL}),
    ):
        w, h = 1600, 900
        img = Image.new('RGB', (w, h), (10, 14, 18))
        draw_base(build_base(), img.load(), w, h, cx, cy, cm_px, blk)
        d = ImageDraw.Draw(img, 'RGBA')
        shown = 0
        for m in markers:
            col = layers.get(m['groupZh'])
            if col is None:
                continue
            sx = (m['x'] - cx) / cm_px + w * 0.5
            sy = h * 0.5 - (m['y'] - cy) / cm_px
            if not (-20 <= sx < w + 20 and -20 <= sy < h + 20):
                continue
            d.ellipse([sx - dot, sy - dot, sx + dot, sy + dot], fill=col + (240,))
            d.ellipse([sx - dot - 1, sy - dot - 1, sx + dot + 1, sy + dot + 1],
                      outline=(0, 0, 0, 140))
            shown += 1
        img.save(os.path.join(OUT, name + '.png'))
        print('%s.png  drawn %d' % (name, shown))


if __name__ == '__main__':
    main()
