"""Which way up is the wiki map? Ask the game's own depth, not the picture.

Both earlier probes compared the image with itself (brightness vs mirrored
brightness) and could not decide, because brightness is ambiguous: a deep basin
and a shadowed cliff are both dark.

markers.json carries `depth` per marker straight from the game's world
coordinates, so it is ground truth for "how deep is this spot". The wiki map is a
bathymetric rendering, so if its pixel rows are the right way up, image darkness
must track depth. A flipped map moves a marker by up to the full image height,
which lands it on a completely different depth - so the two hypotheses predict
visibly different correlations, unlike the brightness-only tests.
"""
import json, os
import numpy as np
from PIL import Image

HERE = os.path.dirname(os.path.abspath(__file__))
img = Image.open(os.path.join(HERE, 'simple.webp')).convert('RGB')
W, H = img.size
lum = np.asarray(img.convert('L'), dtype=np.float32)

d = json.load(open(os.path.join(HERE, 'markers.json'), encoding='utf-8'))
pts = [m for m in d['markers']
       if m.get('pixelX') is not None and m.get('depth') is not None
       and m['depth'] > 0]
print('markers with depth: %d' % len(pts))

px = np.clip(np.array([m['pixelX'] for m in pts]), 3, W - 4)
py = np.array([m['pixelY'] for m in pts])
dep = np.array([m['depth'] for m in pts], dtype=np.float32)
print('depth  min %.1f max %.1f median %.1f' % (dep.min(), dep.max(), np.median(dep)))


def patch_lum(ys):
    yi = np.clip(ys.astype(np.int32), 3, H - 4)
    acc = np.zeros(len(yi), dtype=np.float32)
    for dy in range(-3, 4):
        for dx in range(-3, 4):
            acc += lum[np.clip(yi + dy, 0, H - 1)][:, 0] * 0 + lum[np.clip(yi + dy, 0, H - 1), np.clip(px.astype(np.int32) + dx, 0, W - 1)]
    return acc / 49.0


for label, ys in (('direct ', py), ('flipped', H - 1 - py)):
    L = patch_lum(ys)
    r = float(np.corrcoef(L, dep)[0, 1])
    print('%-8s  corr(luminance, depth) = %+.4f   mean lum %.1f' % (label, r, L.mean()))

# Same question asked the other way round: bucket by depth and compare the
# luminance profile. Monotone decrease with depth is what a bathymetric map owes.
for label, ys in (('direct ', py), ('flipped', H - 1 - py)):
    L = patch_lum(ys)
    edges = [0, 25, 50, 100, 200, 400, 1e9]
    out = []
    for i in range(len(edges) - 1):
        sel = (dep >= edges[i]) & (dep < edges[i + 1])
        if sel.sum() >= 5:
            out.append('%3d-%4d m: n=%3d lum %5.1f' % (edges[i], edges[i + 1], sel.sum(), L[sel].mean()))
    print(label + ' | ' + ' | '.join(out))
