"""Dump the first N bytes at one or more RVAs of the game executable.

Used to capture hook-site prologues for the runtime build check, and to
confirm a resolved address really starts with the expected instruction.
"""
import struct
import sys

import os as _os, sys as _sys
_sys.path.insert(0, _os.path.dirname(_os.path.abspath(__file__)))
from gamepaths import exe_path as _exe

EXE = _exe()


def sections(data):
    e = struct.unpack_from("<I", data, 0x3C)[0]
    coff = e + 4
    n = struct.unpack_from("<H", data, coff + 2)[0]
    opt_size = struct.unpack_from("<H", data, coff + 16)[0]
    opt = coff + 20
    secs, s = [], opt + opt_size
    for i in range(n):
        o = s + i * 40
        name = data[o:o + 8].rstrip(b"\0").decode("ascii", "replace")
        vsize, vaddr, rawsize, rawptr = struct.unpack_from("<IIII", data, o + 8)
        secs.append((name, vaddr, vsize, rawptr, rawsize))
    return secs


def rva_to_off(secs, rva):
    for name, vaddr, vsize, rawptr, rawsize in secs:
        if vaddr <= rva < vaddr + max(vsize, rawsize):
            return rawptr + (rva - vaddr), name
    return None, None


def main(argv):
    with open(EXE, "rb") as f:
        data = f.read()
    secs = sections(data)
    rvas = []
    nbytes = 16
    for a in argv[1:]:
        if a.startswith("-n"):
            nbytes = int(a[2:])
        else:
            rvas.append(int(a, 16))
    if not rvas:
        rvas = [0x060830D0, 0x0487FCE0]
    for rva in rvas:
        off, sec = rva_to_off(secs, rva)
        if off is None:
            print("0x%08X: not mapped" % rva)
            continue
        b = data[off:off + nbytes]
        hexs = " ".join("%02X" % x for x in b)
        arr = ", ".join("0x%02X" % x for x in b)
        print("0x%08X  [%s]" % (rva, sec))
        print("  hex:   %s" % hexs)
        print("  cpp:   %s" % arr)
    return 0


if __name__ == "__main__":
    sys.exit(main(sys.argv))
