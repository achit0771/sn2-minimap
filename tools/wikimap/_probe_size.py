"""What does shipping the base image cost, and how good is it?

The mod has no texture API, so the base layer would have to be decoded at
runtime and drawn as rectangles. That removes the quantisation ceiling: the
image can be any resolution, and the draw loop samples it per screen block the
same way terrain_draw already samples the heightfield.

Here: compressed size of the base at several resolutions, so "how big does the
DLL get" is a measured number rather than a guess.
"""
import io
import os

from PIL import Image

HERE = os.path.dirname(os.path.abspath(__file__))
OUT = os.path.join(HERE, 'out')
os.makedirs(OUT, exist_ok=True)
SRC = os.path.join(HERE, 'simple.webp')


def kb(p):
    return os.path.getsize(p) / 1024.0


def main():
    src = Image.open(SRC).convert('RGB')
    print('source', src.size, '%.0f KB' % kb(SRC))
    rows = []
    for n in (512, 768, 1024, 1536, 2048):
        im = src.resize((n, n), Image.BOX)
        p_png = os.path.join(OUT, 'base_%d.png' % n)
        p_jpg = os.path.join(OUT, 'base_%d.jpg' % n)
        im.save(p_png, optimize=True)
        im.save(p_jpg, quality=82, optimize=True)
        rows.append((n, kb(p_png), kb(p_jpg), n * n * 3 / 1024.0))
    print('%-6s %10s %10s %12s' % ('size', 'png KB', 'jpg82 KB', 'raw RGB KB'))
    for n, a, b, raw in rows:
        print('%-6d %10.0f %10.0f %12.0f' % (n, a, b, raw))

    # Visual check of the 1024 base at the mid zoom, drawn as flat rects on a
    # 4 px screen block (the block size terrain_draw already uses).
    base = Image.open(os.path.join(OUT, 'base_1024.png')).convert('RGB')
    bounds = (-386840.0, 268460.0, -59160.0, 596140.0)
    gx0, gy0, gx1, gy1 = bounds
    for name, (w, h, cx, cy, cmpx) in (
        ('mid', (1600, 900, -337109.0, 433224.0, 60.0)),
        ('close', (1600, 900, -337109.0, 433224.0, 15.0)),
        ('world', (1600, 900, -222000.0, 432000.0, 205.0)),
    ):
        img = Image.new('RGB', (w, h), (9, 13, 17))
        px = img.load()
        blk = 4
        for sy in range(0, h, blk):
            wy = cy + (h * 0.5 - sy - blk * 0.5) * cmpx
            fy = (gy1 - wy) / (gy1 - gy0)
            for sx in range(0, w, blk):
                wx = cx + (sx + blk * 0.5 - w * 0.5) * cmpx
                fx = (wx - gx0) / (gx1 - gx0)
                if not (0.0 <= fx < 1.0 and 0.0 <= fy < 1.0):
                    continue
                col = base.getpixel((int(fx * 1023), int(fy * 1023)))
                for y in range(sy, min(sy + blk, h)):
                    for x in range(sx, min(sx + blk, w)):
                        px[x, y] = col
        img.save(os.path.join(OUT, 'block4_%s.png' % name))
        print('wrote block4_%s.png' % name)


if __name__ == '__main__':
    main()
