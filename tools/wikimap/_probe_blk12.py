"""Is a 12 px block actually mush, or was that my blur?

The ship12 preview looked washed out, but it blurred the art with an 8 px Gaussian
before quantising - which at world zoom is a 43-source-pixel blur inside one
screen block. That is a lot more than the block itself throws away. This renders
the same 12 px block with no blur and with mild blur, so the block size can be
judged on its own.
"""
import os

from PIL import Image, ImageFilter

HERE = os.path.dirname(os.path.abspath(__file__))
OUT = os.path.join(HERE, 'out')
SRC = os.path.join(HERE, 'simple.webp')
GX0, GY0, GX1, GY1 = (-386840.0, 268460.0, -59160.0, 596140.0)
W, H = 1600, 900
CX, CY, CM = -222000.0, 432000.0, 205.0


def bake(n, colors, blur):
    src = Image.open(SRC).convert('RGB')
    if blur:
        src = src.filter(ImageFilter.GaussianBlur(blur))
    img = src.resize((n, n), Image.BOX)
    q = img.quantize(colors=colors, method=Image.MEDIANCUT)
    pal = q.getpalette()[: colors * 3]
    return q.tobytes(), [(pal[i * 3], pal[i * 3 + 1], pal[i * 3 + 2]) for i in range(colors)]


def render(grid, pal, n, blk, path):
    img = Image.new('RGB', (W, H), (10, 14, 18))
    px = img.load()
    count = 0
    for sy in range(0, H, blk):
        y1 = min(sy + blk, H)
        fy = (GY1 - (CY + (H * 0.5 - (sy + y1) * 0.5) * CM)) / (GY1 - GY0)
        if not (0.0 <= fy < 1.0):
            continue
        gy = int(fy * (n - 1) + 0.5)
        start, prev = None, -2
        for sx in range(0, W, blk):
            x1 = min(sx + blk, W)
            fx = ((CX + ((sx + x1) * 0.5 - W * 0.5) * CM) - GX0) / (GX1 - GX0)
            idx = grid[gy * n + int(fx * (n - 1) + 0.5)] if 0.0 <= fx < 1.0 else -2
            if idx != prev:
                if start is not None:
                    col = pal[prev]
                    for y in range(sy, y1):
                        for x in range(start, sx):
                            px[x, y] = col
                    count += 1
                start, prev = (None, -2) if idx == -2 else (sx, idx)
        if start is not None:
            col = pal[prev]
            for y in range(sy, y1):
                for x in range(start, W):
                    px[x, y] = col
            count += 1
    img.save(path)
    return count


def main():
    for blur in (0, 2, 4, 6):
        for colors in (32, 64):
            grid, pal = bake(1024, colors, blur)
            n = render(grid, pal, 1024, 12, os.path.join(OUT, 'blk12_b%d_c%d.png' % (blur, colors)))
            print('blur=%d colors=%2d rects=%d' % (blur, colors, n))


if __name__ == '__main__':
    main()
