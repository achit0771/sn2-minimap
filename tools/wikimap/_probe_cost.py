"""How many draw calls does a baked grid need?

The Painter can only fill axis-aligned rectangles, and ImGui's vertex buffer is
the practical limit (a rect is 4 verts / 6 indices, and the game's ImGui is happy
around a few hundred thousand verts). This counts the rectangles a frame needs
with horizontal run merging, at the zoom stops the map will actually use.
"""
import io
import json
import os

from PIL import Image

HERE = os.path.dirname(os.path.abspath(__file__))

A, B, C = 0.017498779, -0.000000002, 6769.229
D, E, F = -0.000000000, -0.017498777, 10431.721

SRC = os.path.join(HERE, 'simple.webp')
BOUNDS = (-386840.0, 268460.0, -59160.0, 596140.0)


def grid(n, colors):
    img = Image.open(SRC).convert('RGB').resize((n, n), Image.BOX)
    q = img.quantize(colors=colors, method=Image.MEDIANCUT).convert('RGB')
    return q


def count_runs(g, px_w, px_h, cx_cm, cy_cm, cm_per_px):
    gx0, gy0, gx1, gy1 = BOUNDS
    n = g.width
    cell_cm = (gx1 - gx0) / n
    half_w = px_w * 0.5 * cm_per_px
    half_h = px_h * 0.5 * cm_per_px
    i0 = max(int((cx_cm - half_w - gx0) / cell_cm) - 1, 0)
    i1 = min(int((cx_cm + half_w - gx0) / cell_cm) + 2, n)
    j0 = max(int((gy1 - (cy_cm + half_h)) / cell_cm) - 1, 0)
    j1 = min(int((gy1 - (cy_cm - half_h)) / cell_cm) + 2, n)

    runs = 0
    cells = 0
    for j in range(j0, j1):
        prev = None
        for i in range(i0, i1):
            c = g.getpixel((i, j))
            cells += 1
            if c != prev:
                runs += 1
                prev = c
    return runs, cells


def main():
    print('%-6s %-7s %-28s %s' % ('grid', 'colors', 'view', 'rects (cells)'))
    for n in (192, 256, 384, 512):
        for colors in (64, 128, 256):
            g = grid(n, colors)
            # whole world on a 1920x1080 screen
            r, c = count_runs(g, 1920, 1080, -222000.0, 432000.0, 205.0)
            print('%-6d %-7d %-28s %d (%d)  verts %d' %
                  (n, colors, 'world 1920x1080 @205cm', r, c, r * 4))
            # mid zoom, what the map opens at
            r, c = count_runs(g, 1920, 1080, -337109.0, 433224.0, 60.0)
            print('%-6d %-7d %-28s %d (%d)  verts %d' %
                  (n, colors, 'mid 1920x1080 @60cm', r, c, r * 4))
            r, c = count_runs(g, 1920, 1080, -337109.0, 433224.0, 15.0)
            print('%-6d %-7d %-28s %d (%d)  verts %d' %
                  (n, colors, 'close 1920x1080 @15cm', r, c, r * 4))


if __name__ == '__main__':
    main()
