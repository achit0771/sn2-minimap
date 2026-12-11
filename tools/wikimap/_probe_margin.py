"""Is there dead space in the wiki image, and does the whole disc still hold data?"""
from PIL import Image
import numpy as np
im = Image.open('simple.webp').convert('RGB')
a = np.asarray(im).astype(np.float32)
print('shape', a.shape)
# uniform rows/cols = padding
colsd = a.std(axis=(0,2)); rowsd = a.std(axis=(1,2))
print('cols with sd<0.5:', int((colsd<0.5).sum()), 'left', int(np.argmax(colsd>=0.5)), 'right', int(len(colsd)-np.argmax(colsd[::-1]>=0.5)))
print('rows with sd<0.5:', int((rowsd<0.5).sum()), 'top', int(np.argmax(rowsd>=0.5)), 'bottom', int(len(rowsd)-np.argmax(rowsd[::-1]>=0.5)))
for i,(y,x) in enumerate([(0,0),(0,-1),(-1,0),(-1,-1),(256,256),(2867,2867)]):
    print('px',y,x,a[y,x])
