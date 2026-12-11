"""What actually ships: baked indexed grids + a marker table, as bytes.

No image decoder in the DLL means the asset format is ours to choose, and the
cheapest useful one is exactly what the draw loop wants to read: an 8-bit index
per sample plus a small RGB palette. This measures the files at the resolutions
that rendered acceptably, so "does the DLL grow by 300 KB or 3 MB" is a number.
"""
import json
import os
import zlib

from PIL import Image

HERE = os.path.dirname(os.path.abspath(__file__))
OUT = os.path.join(HERE, 'out')
SRC = os.path.join(HERE, 'simple.webp')
MARKERS = os.path.join(HERE, 'markers.json')


def kb(n):
    return n / 1024.0


def bake(n, colors):
    img = Image.open(SRC).convert('RGB').resize((n, n), Image.BOX)
    q = img.quantize(colors=colors, method=Image.MEDIANCUT)
    idx = q.tobytes()                      # 1 byte per sample
    pal = bytes(q.getpalette()[: colors * 3])
    return idx, pal


def main():
    print('%-6s %-5s %9s %9s %10s %10s' % ('grid', 'pal', 'idx raw', 'idx zlib', 'pal', 'total zlib'))
    for n in (512, 768, 1024, 1536):
        for colors in (48, 64, 96):
            idx, pal = bake(n, colors)
            z = zlib.compress(idx, 9)
            print('%-6d %-5d %9.0f %9.0f %10d %10.0f KB' %
                  (n, colors, kb(len(idx)), kb(len(z)), len(pal), kb(len(z) + len(pal))))

    with open(MARKERS, encoding='utf-8') as f:
        ms = json.load(f)['markers']
    keep = ('id', 'nameZh', 'groupZh', 'categoryZh', 'x', 'y', 'depth')
    slim = [{k: m.get(k) for k in keep} for m in ms]
    raw = json.dumps(slim, ensure_ascii=False, separators=(',', ':')).encode('utf-8')
    print('\nmarkers: %d pts, all categories, slim json %.0f KB -> zlib %.0f KB'
          % (len(slim), kb(len(raw)), kb(len(zlib.compress(raw, 9)))))
    nav = [m for m in slim if m['groupZh'] in ('地点', '科技', '通讯', '利维坦类', '其他')]
    raw2 = json.dumps(nav, ensure_ascii=False, separators=(',', ':')).encode('utf-8')
    print('markers: %d pts, navigation layers only, %.0f KB -> zlib %.0f KB'
          % (len(nav), kb(len(raw2)), kb(len(zlib.compress(raw2, 9)))))

    idx, pal = bake(1024, 64)
    with open(os.path.join(OUT, 'baked_1024_64.bin'), 'wb') as f:
        f.write(b'SN2B' + bytes([64]) + (1024).to_bytes(4, 'little') + pal + zlib.compress(idx, 9))
    print('\nwrote baked_1024_64.bin %.0f KB' % kb(os.path.getsize(os.path.join(OUT, 'baked_1024_64.bin'))))


if __name__ == '__main__':
    main()
