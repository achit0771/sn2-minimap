import json, os
from PIL import Image
HERE=os.path.dirname(os.path.abspath(__file__))
d=json.load(open(os.path.join(HERE,'markers.json'),encoding='utf-8'))
m=d['markers']
xs=[p['x'] for p in m]; ys=[p['y'] for p in m]
px=[p['pixelX'] for p in m]; py=[p['pixelY'] for p in m]
print('world x %.0f..%.0f  y %.0f..%.0f' % (min(xs),max(xs),min(ys),max(ys)))
print('pixel x %.1f..%.1f  y %.1f..%.1f' % (min(px),max(px),min(py),max(py)))
im=Image.open(os.path.join(HERE,'simple.webp')).convert('RGB')
print('image', im.size)
# world corners of the image, using affine
a=0.01749877927; c=6769.228557; b=-0.01749877726; d0=10431.721346
W,H=im.size
cx0=[(0-c)/a, (0-d0)/b]; cx1=[(W-c)/a, (H-d0)/b]
print('img col0 -> world x %.0f ; col W -> %.0f' % (cx0[0],cx1[0]))
print('img row0 -> world y %.0f ; row H -> %.0f' % (cx0[1],cx1[1]))
# how much of image is blank
small=im.resize((256,256), Image.BOX)
p=small.load()
blank=sum(1 for y in range(256) for x in range(256) if p[x,y][0]<12 and p[x,y][1]<14 and p[x,y][2]<18)
print('near-black fraction %.2f' % (blank/65536.0))
for name,(gx,gy) in {'player':(-337109,433224)}.items():
    print(name,'px',a*gx+c, b*gy+d0)
