"""Preview the base layer the mod can actually draw.

Everything here stays in centimetres (game world units are cm) and renders the
way the mod must: one axis-aligned filled rectangle per grid cell, no texture.
"""
import io
import json
import os

from PIL import Image, ImageDraw

HERE = os.path.dirname(os.path.abspath(__file__))
OUT = os.path.join(HERE, 'out')
os.makedirs(OUT, exist_ok=True)

# world(cm) -> wiki pixel, fitted from all 8135 markers (residual 0.004 px).
A, B, C = 0.017498779, -0.000000002, 6769.229
D, E, F = -0.000000000, -0.017498777, 10431.721

SRC = os.path.join(HERE, 'simple.webp')


def load_json(name):
    with io.open(os.path.join(HERE, name), 'r', encoding='utf-8') as f:
        return json.load(f)


def build_grid(img, bounds, n):
    x0, y0 = bounds[0]
    x1, y1 = bounds[1]
    grid = Image.new('RGB', (n, n))
    px = grid.load()
    for gy in range(n):
        wy = y1 + (y0 - y1) * (gy + 0.5) / n
        for gx in range(n):
            wx = x0 + (x1 - x0) * (gx + 0.5) / n
            sx = min(max(int(round(A * wx + B * wy + C)), 0), img.width - 1)
            sy = min(max(int(round(D * wx + E * wy + F)), 0), img.height - 1)
            px[gx, gy] = img.getpixel((sx, sy))
    return grid


def render(grid, markers, w, h, cx_cm, cy_cm, cm_per_px, out_path, cats):
    bounds = (-386840.0, 268460.0, -59160.0, 596140.0)
    gx0, gy0, gx1, gy1 = bounds
    n = grid.width
    cell_cm = (gx1 - gx0) / n

    img = Image.new('RGB', (w, h), (9, 13, 17))
    d = ImageDraw.Draw(img, 'RGBA')

    half_w_cm = w * 0.5 * cm_per_px
    half_h_cm = h * 0.5 * cm_per_px
    i0 = max(int((cx_cm - half_w_cm - gx0) / cell_cm) - 1, 0)
    i1 = min(int((cx_cm + half_w_cm - gx0) / cell_cm) + 2, n)
    j0 = max(int((gy1 - (cy_cm + half_h_cm)) / cell_cm) - 1, 0)
    j1 = min(int((gy1 - (cy_cm - half_h_cm)) / cell_cm) + 2, n)

    cell_px = cell_cm / cm_per_px
    for j in range(j0, j1):
        wy_top = gy1 - j * cell_cm
        sy = h * 0.5 - (wy_top - cy_cm) / cm_per_px
        for i in range(i0, i1):
            wx_left = gx0 + i * cell_cm
            sx = w * 0.5 + (wx_left - cx_cm) / cm_per_px
            d.rectangle([sx, sy, sx + cell_px, sy + cell_px], fill=grid.getpixel((i, j)))

    for mk in markers:
        col = cats.get(mk.get('categoryId'))
        if col is None:
            continue
        sx = w * 0.5 + (mk['x'] - cx_cm) / cm_per_px
        sy = h * 0.5 - (mk['y'] - cy_cm) / cm_per_px
        if -5 <= sx < w + 5 and -5 <= sy < h + 5:
            r = 2.0
            d.ellipse([sx - r, sy - r, sx + r, sy + r], fill=col)

    ccx, ccy = w * 0.5, h * 0.5
    d.line([ccx - 9, ccy, ccx + 9, ccy], fill=(255, 96, 96), width=2)
    d.line([ccx, ccy - 9, ccx, ccy + 9], fill=(255, 96, 96), width=2)
    img.save(out_path)
    print('wrote', out_path, 'cells %d..%d x %d..%d (%.1f px each)' %
          (i0, i1, j0, j1, cell_px))


def main():
    img = Image.open(SRC).convert('RGB')
    m = load_json('markers.json')
    markers = [mk for mk in m['markers'] if mk.get('x') is not None]
    bounds = m['map']['bounds']

    n = 512
    grid = build_grid(img, bounds, n)
    q = grid.quantize(colors=256, method=Image.MEDIANCUT, dither=Image.NONE).convert('RGB')
    print('512 grid, 256 colours')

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

    # Whole world on a 1600x1000 canvas: 3277 m wide -> 2.05 m/px = 205 cm/px.
    render(q, markers, 1600, 1000, -222000.0, 432000.0, 205.0,
           os.path.join(OUT, 'world_205.png'), cats)
    # Typical big-map zoom: 900 m across 1200 px = 0.75 m/px = 75 cm/px.
    render(q, markers, 1200, 900, -337109.0, 433224.0, 75.0,
           os.path.join(OUT, 'zoom_075.png'), cats)
    # Tight zoom: 200 m across 1200 px = 16.7 cm/px.
    render(q, markers, 1200, 900, -337109.0, 433224.0, 16.7,
           os.path.join(OUT, 'zoom_017.png'), cats)


if __name__ == '__main__':
    main()
