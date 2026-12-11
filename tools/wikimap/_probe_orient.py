"""Overlay the marker set on the wiki art, upright and mirrored, side by side.

The affine fit pins every marker to a pixel, so the only open question is which
way up the art is: the fit says pixelY falls as world Y rises, and the game says
north is world -Y, so an unmirrored draw would put north at the bottom. One of
those has to give, and the art itself is the tiebreak.

Markers are drawn last and in one colour so they cannot be mistaken for the art:
if the wiki's own icons and craters line up under them, that orientation is the
one the art was authored in. Two crops are rendered rather than the whole 5734 px
map, because the interesting question is local: do the dots land on the features
they name, or on open water.
"""
import json
import os

from PIL import Image, ImageDraw

HERE = os.path.dirname(os.path.abspath(__file__))
OUT = os.path.join(HERE, 'out')

img = Image.open(os.path.join(HERE, 'simple.webp')).convert('RGB')
W, H = img.size

with open(os.path.join(HERE, 'markers.json'), encoding='utf-8') as fh:
    markers = [m for m in json.load(fh)['markers'] if m.get('pixelX') is not None]
print('markers: %d' % len(markers))

# The marker set is dominated by plants and resources, which are scattered
# everywhere and therefore prove nothing about alignment. The sparse, structural
# categories are the ones that sit on visible features.
WANTED = ('Locations', 'Communications', 'Tech', 'Biological')
pts = [m for m in markers if m.get('groupEn') in WANTED]
print('structural markers: %d' % len(pts))

for flip in (False, True):
    canvas = img.copy()
    draw = ImageDraw.Draw(canvas)
    for m in markers:
        x = m['pixelX']
        y = H - 1 - m['pixelY'] if flip else m['pixelY']
        draw.ellipse([x - 2, y - 2, x + 2, y + 2], fill=(255, 0, 255))
    for m in pts:
        x = m['pixelX']
        y = H - 1 - m['pixelY'] if flip else m['pixelY']
        draw.ellipse([x - 9, y - 9, x + 9, y + 9], outline=(0, 255, 0), width=3)

    name = 'orient_flip.png' if flip else 'orient_direct.png'
    canvas.resize((900, 900), Image.LANCZOS).save(os.path.join(OUT, name))

    # A local crop where the structural markers cluster: a base on the shallow
    # shelf, at native resolution, so the art underneath can be read.
    for m in pts:
        if m.get('categoryEn') == 'Abandoned Base':
            cx = m['pixelX']
            cy = H - 1 - m['pixelY'] if flip else m['pixelY']
            box = (int(cx - 260), int(cy - 160), int(cx + 260), int(cy + 160))
            box = (max(0, box[0]), max(0, box[1]), min(W, box[2]), min(H, box[3]))
            canvas.crop(box).save(os.path.join(OUT, name.replace('.png', '_crop.png')))
            print('%s crop for %s at (%.0f, %.0f)' %
                  (name, m.get('nameEn'), m['pixelX'], cy))
            break
