"""Bake a colour grid from the wiki raster and preview how it would look
drawn as flat rectangles (the only primitive the mod's Painter has).

The wiki map exposes the same world as a 5734x5734 image where one pixel is
0.57 m. The mod cannot upload a texture (no AddImage in the loader's ABI), so
the realistic way to reuse that art is to sample it down to a coarse grid and
draw each cell as a filled rectangle.

This script answers two questions before any C++ is written:
  * how many colours survive at a given grid resolution (a palette is the
    cheapest way to ship the data), and
  * whether the result still reads as the wiki map once each cell is a 4 px
    square and colours are quantised.
"""
import io
import json
import math
import os

from PIL import Image, ImageDraw

HERE = os.path.dirname(os.path.abspath(__file__))
OUT = os.path.join(HERE, 'out')
os.makedirs(OUT, exist_ok=True)

# world(cm) -> wiki pixel, fitted from 8135 markers (residual 0.004 px).
A, B, C = 0.017498779, -0.000000002, 6769.229
D, E, F = -0.000000000, -0.017498777, 10431.721

SRC = os.path.join(HERE, 'simple.webp')


def load_json(name):
    with io.open(os.path.join(HERE, name), 'r', encoding='utf-8') as f:
        return json.load(f)


def main():
    img = Image.open(SRC).convert('RGB')
    print('raster', img.size)
    m = load_json('markers.json')
    x0, y0 = m['map']['bounds'][0]
    x1, y1 = m['map']['bounds'][1]
    print('bounds', x0, y0, x1, y1)

    # Cell grid: cover the whole world bounds with N cells per side.
    for n in (256, 512, 1024):
        cells = []
        for gy in range(n):
            # Row 0 = world y max (north at the top of the image).
            wy = y1 + (y0 - y1) * (gy + 0.5) / n
            row = []
            for gx in range(n):
                wx = x0 + (x1 - x0) * (gx + 0.5) / n
                px = int(round(A * wx + B * wy + C))
                py = int(round(D * wx + E * wy + F))
                px = min(max(px, 0), img.width - 1)
                py = min(max(py, 0), img.height - 1)
                row.append(img.getpixel((px, py)))
            cells.append(row)

        flat = [c for row in cells for c in row]
        uniq = set(flat)
        print('grid %4d: %d cells, %d distinct colours' % (n, len(flat), len(uniq)))

        # Quantise to 64 levels per channel for the preview: what a small
        # palette would look like.
        q = {(r >> 2) << 2 | 0: None for r in range(256)}
        if n == 512:
            prev = Image.new('RGB', (n, n))
            prev.putdata([((r >> 2) * 4 + 2, (g >> 2) * 4 + 2, (b >> 2) * 4 + 2)
                          for (r, g, b) in flat])
            prev.resize((512, 512), Image.NEAREST).save(os.path.join(OUT, 'grid512.png'))

            # Simulate the on-screen result: 320 px disc worth of cells, each
            # drawn as a flat square, which is what AddRectFilled gives.
            disc = 320
            sub = prev.resize((disc, disc), Image.NEAREST)
            big = Image.new('RGB', (360, 360), (12, 16, 20))
            big.paste(sub, (20, 20))
            big.save(os.path.join(OUT, 'sim_disc320.png'))
            print('preview -> out/grid512.png, out/sim_disc320.png')


if __name__ == '__main__':
    main()
