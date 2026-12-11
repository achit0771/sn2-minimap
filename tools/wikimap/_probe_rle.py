import os
from PIL import Image
HERE=os.path.dirname(os.path.abspath(__file__))
SRC=os.path.join(HERE,'simple.webp')
img=Image.open(SRC).convert('RGB')
print('%-6s %8s %9s %9s %9s' % ('mip','raw','rowgb','tilegb','runs'))
for n in (128,256,512,1024,2048):
    im=img.resize((n,n), Image.BOX).quantize(colors=64, method=Image.MEDIANCUT)
    idx=im.tobytes()
    # row RLE: (count, idx) pairs, count<=255
    out=bytearray(); i=0; cnt=0
    L=len(idx)
    while i<L:
        j=i+1
        while j<L and idx[j]==idx[i] and j-i<255: j+=1
        out.append(j-i); out.append(idx[i]); cnt+=1; i=j
    # gray+RLE per row skip: also try packbits-like on 4-byte groups
    print('%-6d %8d %9d %9d %9d' % (n, L, len(out), 0, cnt))
