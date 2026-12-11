"""What the ladder costs on disk: one baked mip per zoom, index + palette, zlib.

The 255 KB figure from earlier was one 1024 grid. A ladder is five, so this
measures what shipping all of them actually costs a mod download - and whether
the markers layer is bigger than the art, which decides whether the map is a
"big asset" feature or a small one.
"""
import json
import os
import zlib

from PIL import Image

HERE = os.path.dirname(os.path.abspath(__file__))
SRC = os.path.join(HERE, 'simple.webp')
LADDER = (128, 256, 512, 1024, 2048)
COLORS = 64


def bake(n, colors=COLORS):
    img = Image.open(SRC).convert('RGB').resize((n, n), Image.BOX)
    q = img.quantize(colors=colors, method=Image.MEDIANCUT)
    return q.tobytes(), q.getpalette()[: colors * 3]


def main():
    total = 0
    print('%-6s %8s %8s %9s' % ('mip', 'raw B', 'zlib B', 'zlib KB'))
    for n in LADDER:
        idx, pal = bake(n)
        z = zlib.compress(idx, 9)
        total += len(z) + len(pal)
        print('%-6d %8d %8d %9.1f' % (n, len(idx), len(z), len(z) / 1024.0))
    print('ladder total      %9.1f KB' % (total / 1024.0))

    with open(os.path.join(HERE, 'markers.json'), encoding='utf-8') as fh:
        data = json.load(fh)
    marks = data['markers']
    nav = [m for m in marks if m.get('groupEn') in
           ('Locations', 'Tech', 'Communications', 'Biological', 'Other')]

    def thin(rows):
        out = []
        for m in rows:
            out.append({
                'i': m['id'], 'n': m.get('nameZh') or m.get('nameEn'),
                'g': m.get('groupEn'), 'c': m.get('categoryEn'),
                'x': m['x'], 'y': m['y'], 'd': m.get('depth'),
            })
        return json.dumps(out, ensure_ascii=False, separators=(',', ':')).encode('utf-8')

    for label, rows in (('all', marks), ('nav', nav)):
        raw = thin(rows)
        print('markers %-4s %5d rows  raw %7.1f KB  zlib %6.1f KB' %
              (label, len(rows), len(raw) / 1024.0, len(zlib.compress(raw, 9)) / 1024.0))


if __name__ == '__main__':
    main()
