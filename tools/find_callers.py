import struct, sys
EXE = r"d:/steam/steamapps/common/Subnautica2/Subnautica2/Binaries/Win64/Subnautica2-Win64-Test.exe"
BASE = 0x140000000
TARGET = 0x1446D4370
data = open(EXE,'rb').read()
pe = struct.unpack_from('<I', data, 0x3C)[0]
nsec = struct.unpack_from('<H', data, pe+6)[0]
optsz = struct.unpack_from('<H', data, pe+20)[0]
secs=[]
for i in range(nsec):
    o = pe+24+optsz+i*40
    name = data[o:o+8].rstrip(b'\0').decode()
    vsize, va, rsize, rptr = struct.unpack_from('<IIII', data, o+8)
    secs.append((name, va, vsize, rptr, rsize))
print("sections:", [(s[0], hex(BASE+s[1]), hex(s[2])) for s in secs if s[0]=='.text'])
hits=[]
for name, va, vsize, rptr, rsize in secs:
    if name != '.text': continue
    blob = data[rptr:rptr+rsize]
    for i in range(len(blob)-5):
        if blob[i] == 0xE8:
            rel = struct.unpack_from('<i', blob, i+1)[0]
            site = BASE + va + i
            if (site + 5 + rel) & 0xFFFFFFFFFFFFFFFF == TARGET:
                hits.append(site)
print("calls to GetAllActorsOfClass:", len(hits))
for h in hits[:12]: print(hex(h))
