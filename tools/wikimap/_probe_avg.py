"""Compare point-sampled vs area-averaged base grids.

The wiki raster has marker dots, labels and texture baked into it. Point
sampling keeps them as isolated speckles; a box filter over the source rows
removes them and leaves the biome/depth shapes, which is what a base layer wants.
"""
import io
import json
import os

from PIL import Image, ImageDraw

HERE = os.path.dirname(os.path.abspath(__file__))
OUT = os.path.join(HERE, 'out')
os.makedirs(OUT, exist_ok=True)

A, B, C = 0.017498779, -0.000000002, 6769.229
D, E, F = -0.000000000, -0.017498777, 10431.721

SRC = os.path.join(HERE, 'simple.webp')
BOUNDS = (-386840.0, 268460.0, -59160.0, 596140.0)


def load_json(name):
    with io.open(os.path.join(HERE, name), 'r', encoding='utf-8') as f:
        return json.load(f)


def build_averaged(img, n):
    """Downsample by area-average, working from the fitted crop of the raster."""
    gx0, gy0, gx1, gy1 = BOUNDS
    # The world bounds map exactly onto the full 5734x5734 raster.
    return img.resize((n, n), Image.BOX)


def render(grid, w, h, cx_cm, cy_cm, cm_per_px, out_path, markers, cats):
    gx0, gy0, gx1, gy1 = BOUNDS
    n = grid.width
    cell_cm = (gx1 - gx0) / n
    cell_px = cell_cm / cm_per_px

    img = Image.new('RGB', (w, h), (9, 13, 17))
    d = ImageDraw.Draw(img, 'RGBA')
    half_w = w * 0.5 * cm_per_px
    half_h = h * 0.5 * cm_per_px
    i0 = max(int((cx_cm - half_w - gx0) / cell_cm) - 1, 0)
    i1 = min(int((cx_cm + half_w - gx0) / cell_cm) + 2, n)
    j0 = max(int((gy1 - (cy_cm + half_h)) / cell_cm) - 1, 0)
    j1 = min(int((gy1 - (cy_cm - half_h)) / cell_cm) + 2, n)

    for j in range(j0, j1):
        sy = h * 0.5 - (gy1 - j * cell_cm - cy_cm) / cm_per_px
        for i in range(i0, i1):
            sx = w * 0.5 + (gx0 + i * cell_cm - cx_cm) / cm_per_px
            d.rectangle([sx, sy, sx + cell_px, sy + cell_px], fill=grid.getpixel((i, j)))

    if markers:
        for mk in markers:
            col = cats.get(mk.get('categoryId'))
            if col is None:
                continue
            sx = w * 0.5 + (mk['x'] - cx_cm) / cm_per_px
            sy = h * 0.5 - (mk['y'] - cy_cm) / cm_per_px
            if -4 <= sx < w + 4 and -4 <= sy < h + 4:
                d.ellipse([sx - 2, sy - 2, sx + 2, sy + 2], fill=col)
    img.save(out_path)
    print('wrote', out_path, 'cell %.1f px' % cell_px)


def main():
    img = Image.open(SRC).convert('RGB')
    m = load_json('markers.json')
    markers = [mk for mk in m['markers'] if mk.get('x') is not None]
    cats = {
        'Resources::Titanium': (215, 225, 245),
        'Resources::Copper': (240, 150, 80),
        'Resources::Silver': (250, 250, 255),
        'Resources::Quartz': (150, 220, 255),
        'Resources::Gold': (255, 205, 70),
        'Resources::Sulfur': (235, 235, 100),
        'Resources::Celestine': (170, 175, 255),
        'Locations::Point of Interest': (255, 110, 160),
        'Tech::Fragment': (110, 255, 190),
        'Tech::Data Box': (110, 200, 255),
        'Tech::Supply Crate': (255, 170, 80),
        'Communications::Blackbox': (255, 255, 255),
    }

    for n in (256, 384):
        g = build_averaged(img, n).quantize(colors=128, method=Image.MEDIANCUT).convert('RGB')
        render(g, 1200, 900, -337109.0, 433224.0, 75.0,
               os.path.join(OUT, 'avg%d_zoom075.png' % n), markers, cats)
        render(g, 1600, 1000, -222000.0, 432000.0, 205.0,
               os.path.join(OUT, 'avg%d_world.png' % n), markers, cats)


if __name__ == '__main__':
    main()
