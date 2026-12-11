"""Does the art go north-up or south-up? Ask the land, not the luminance.

_probe_updown.py correlated marker depth against pixel brightness and got
r = -0.163 direct versus -0.178 mirrored - a difference too small to decide
anything, because brightness conflates "deep water" with "shadowed cliff" and
most markers sit on or near a coast either way.

This asks a sharper question. Most structural markers (bases, wrecks, tech sites)
stand on sand, and sand is warm: red well above blue. Water is the opposite, cold:
blue above red. So classify each marker's pixel as land or water by R - B and
count how many land where they should.

A wrong orientation moves a marker by up to the image's full height, which lands
it in open ocean far from any coastline - so the two hypotheses predict very
different land rates, unlike brightness where both orientations can score well.
"""
import json
import os

import numpy as np
from PIL import Image

HERE = os.path.dirname(os.path.abspath(__file__))

img = Image.open(os.path.join(HERE, 'simple.webp')).convert('RGB')
W, H = img.size
rgb = np.asarray(img, dtype=np.float32)

with open(os.path.join(HERE, 'markers.json'), encoding='utf-8') as fh:
    markers = json.load(fh)['markers']

# Structural groups: these are placed on things a cartographer drew, not scattered
# resources. Plants and ore are everywhere and would score the same either way.
STRUCTURAL = ('Locations', 'Communications', 'Tech')

pts = [m for m in markers
       if m.get('pixelX') is not None and m.get('groupEn') in STRUCTURAL]
print('structural markers: %d' % len(pts))

px = np.array([m['pixelX'] for m in pts], dtype=np.float32)
py = np.array([m['pixelY'] for m in pts], dtype=np.float32)


def warmth(ys):
    """R - B at each marker, averaged over a 5x5 patch.

    The patch matters: a marker's exact pixel is the wiki's own icon, which is
    drawn in whatever colour that category uses. The ground under and around the
    icon is what says whether it is on sand or on water.
    """
    xi = np.clip(px.astype(np.int32), 2, W - 3)
    yi = np.clip(ys.astype(np.int32), 2, H - 3)
    acc = np.zeros(len(xi), dtype=np.float32)
    for dy in range(-2, 3):
        for dx in range(-2, 3):
            patch = rgb[np.clip(yi + dy, 0, H - 1), np.clip(xi + dx, 0, W - 1)]
            acc += patch[:, 0] - patch[:, 2]
    return acc / 25.0


direct = warmth(py)
flipped = warmth(H - 1 - py)

# A marker is "on land" when the patch is warmer than neutral. The threshold is
# zero rather than a tuned number: the question is which way round, and a
# threshold picked to make one side win would be the answer written into the
# test.
for label, score in (('direct  (py)', direct), ('flipped (H-1-py)', flipped)):
    land = int((score > 0.0).sum())
    print('%-18s on land %4d / %4d  (%5.1f%%)   mean warmth %+6.1f'
          % (label, land, len(score), 100.0 * land / len(score), score.mean()))

# And the distribution, because a mean can be dragged by a handful of outliers.
for label, score in (('direct ', direct), ('flipped', flipped)):
    q = np.percentile(score, [10, 25, 50, 75, 90])
    print('%s warmth p10 %+6.1f p25 %+6.1f p50 %+6.1f p75 %+6.1f p90 %+6.1f'
          % (label, q[0], q[1], q[2], q[3], q[4]))
