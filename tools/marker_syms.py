"""One-off: resolve the symbols the marker layer needs, and dump the prologue of
GetAllActorsOfClass so its calling convention can be checked against the bytes
instead of assumed.

Usage: python tools/marker_syms.py
"""

import os
import struct
import sys

HERE = os.path.dirname(os.path.abspath(__file__))
sys.path.insert(0, HERE)
from gamepaths import exe_path, pdb_path  # noqa: E402
import gen_offsets as G  # noqa: E402

INTERESTING = [
    "?Free@FMemory@@SAXPEAX@Z",
    "?Malloc@FMemory@@SAPEAX_KI@Z",
    "?Realloc@FMemory@@SAPEAXPEAX_K1@Z",
    "?GetName@UObject@@QEBAPEBDXZ",
    "?GetName@UObject@@QEBA?AVFString@@XZ",
    "?GetNameString@UObject@@QEBAPEBDXZ",
    "?GetFullName@UObject@@QEBA?AVFString@@PEBD0@Z",
    "?GetFName@UObject@@QEBA?AVFName@@XZ",
    "?GetClass@UObject@@QEBAPEAVUClass@@XZ",
    "?GetPathName@UObject@@QEBA?AVFString@@PEBVUObject@@@Z",
    "?StaticClass@UObject@@SAPEAVUClass@@XZ",
]

# Sections with their raw file offset, so a virtual address can be turned into a
# file offset and the bytes read directly.
def read_pe_sections_full(path):
    with open(path, "rb") as f:
        data = f.read(0x2000)
    e = struct.unpack_from("<I", data, 0x3C)[0]
    coff = e + 4
    n = struct.unpack_from("<H", data, coff + 2)[0]
    opt_size = struct.unpack_from("<H", data, coff + 16)[0]
    opt = coff + 20
    secs = []
    s = opt + opt_size
    for i in range(n):
        o = s + i * 40
        name = data[o:o + 8].rstrip(b"\0").decode("ascii", "replace")
        vsize, vaddr, rawsize, rawptr = struct.unpack_from("<IIII", data, o + 8)
        secs.append((name, vaddr, vsize, rawptr, rawsize))
    return secs


def rva_to_offset(secs, rva):
    for name, vaddr, vsize, rawptr, rawsize in secs:
        if vaddr <= rva < vaddr + max(vsize, rawsize):
            return rawptr + (rva - vaddr), name
    return None, None


def dump(path, rva, count=64):
    secs = read_pe_sections_full(path)
    off, sec = rva_to_offset(secs, rva)
    if off is None:
        return None, None
    with open(path, "rb") as f:
        f.seek(off)
        return f.read(count), sec


def main():
    msf = G.Msf(pdb_path())
    secs = G.read_pe_sections(exe_path())
    print("scanning public symbols...")
    hits = {}
    want = set(INTERESTING)
    construct = []
    total = 0
    for name, rva in G.iter_public_symbols(msf, secs):
        total += 1
        if name in want:
            hits.setdefault(name, rva)
        elif name.startswith("?Z_Construct_UClass_A") and name not in hits:
            construct.append((name, rva))
    print("scanned %d public symbols\n" % total)

    print("=== requested symbols")
    for name in INTERESTING:
        rva = hits.get(name)
        print("  %s  %s" % ("0x%08X" % rva if rva else "  MISSING", name))

    print("\n=== %d AActor-rooted Z_Construct accessors (first 200)" % len(construct))
    for name, rva in sorted(construct)[:200]:
        print("  0x%08X  %s" % (rva, name))


if __name__ == "__main__":
    main()
