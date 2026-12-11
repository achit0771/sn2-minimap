"""Which vertical orientation keeps a marker on its own terrain?

The affine fit proved the wiki's own pixel mapping exactly (0.005 px residual),
so a marker at game (x, y) sits at pixel (px, py) - that part is not in doubt.
What is in doubt is which way is up in the picture.

The mod's compass convention says north is world -Y. The wiki, like every map
ever published, almost certainly draws north up. If those two agree then the
image has +Y downwards and pixelY must fall as Y rises - but the fit says it
*rises* (coefficient -0.0175, so larger Y is a smaller pixelY, i.e. higher up).

So one of the two is 180 degrees out. They cannot both be right, and the
difference is not cosmetic: it decides both whether the big map is drawn
flipped and whether the small disc's "N" is on the right side.

The tiebreak uses the art itself. Deeper water is darker, and every marker
carries its own depth. So: correlate marker depth against the luminance of the
pixel the marker claims, and against the luminance of the vertically mirrored
pixel. Whichever orientation puts each marker on terrain of its own depth is the
one the art was drawn in.
"""
import json
import os

import numpy as np
from PIL import Image

HERE = os.path.dirname(os.path.abspath(__file__))

img = Image.open(os.path.join(HERE, 'simple.webp')).convert('L')
W, H = img.size
pix = np.asarray(img, dtype=np.float32)

with open(os.path.join(HERE, 'markers.json'), encoding='utf-8') as fh:
    markers = json.load(fh)['markers']

pts = [m for m in markers if m.get('depth') is not None and m.get('pixelX') is not None]
print('markers with depth: %d' % len(pts))

depths = np.array([m['depth'] for m in pts], dtype=np.float32)
px = np.array([m['pixelX'] for m in pts], dtype=np.float32)
py = np.array([m['pixelY'] for m in pts], dtype=np.float32)


def luminance(ys):
    xi = np.clip(px.astype(np.int32), 0, W - 1)
    yi = np.clip(ys.astype(np.int32), 0, H - 1)
    # 3x3 mean: a single pixel can land on a marker icon or an outline in the
    # wiki's own art, which says nothing about the ground under it.
    acc = np.zeros(len(xi), dtype=np.float32)
    for dy in (-1, 0, 1):
        for dx in (-1, 0, 1):
            acc += pix[np.clip(yi + dy, 0, H - 1), np.clip(xi + dx, 0, W - 1)]
    return acc / 9.0


def corr(a, b):
    a = a - a.mean()
    b = b - b.mean()
    d = float(np.sqrt((a * a).sum() * (b * b).sum()))
    return float((a * b).sum() / d) if d > 0.0 else float('nan')


direct = luminance(py)
flipped = luminance(H - 1 - py)

# Depth is positive downwards and deep water is dark, so a correct orientation
# gives a *negative* correlation: more depth, less light.
print('direct  (py)     r = %+.3f' % corr(depths, direct))
print('flipped (H-1-py) r = %+.3f' % corr(depths, flipped))

# Sanity: shallow and deep halves, because a single r can hide a nonlinear ramp.
for label, sel in (('shallow <40m', depths < 40.0), ('deep >150m', depths > 150.0)):
    print('%-12s n=%4d  direct %6.1f  flipped %6.1f' %
          (label, int(sel.sum()), direct[sel].mean(), flipped[sel].mean()))

# And the same question asked of the map's own edge: the wiki crops to a disc of
# interest, so a big lump of black outside it is water with no data, not trench.
edge = pix[0:40, :]
print('top edge mean %.1f   bottom edge mean %.1f' % (edge.mean(), pix[-40:, :].mean()))
