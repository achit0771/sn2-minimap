"""Reverse lookup: given an RVA, print the nearest public symbol at or below it.

Usage:
    python rva_sym.py 0x046D7960 0x04B52FC0

Useful when disassembly shows a `call`/`jmp` target and you want to know which
function it is without guessing from the address neighbourhood.
"""
import sys

import os as _os
_sys = sys
_sys.path.insert(0, _os.path.dirname(_os.path.abspath(__file__)))
import pdb_symbols as ps


def load_all():
    msf = ps.Msf(ps.PDB)
    syms = []
    for name, rva in ps.iter_public_symbols(msf):
        syms.append((rva, name))
    syms.sort()
    return syms


def nearest(syms, rva):
    lo, hi = 0, len(syms) - 1
    best = None
    while lo <= hi:
        mid = (lo + hi) // 2
        if syms[mid][0] <= rva:
            best = syms[mid]
            lo = mid + 1
        else:
            hi = mid - 1
    return best


def main(argv):
    targets = [int(a, 16) for a in argv[1:]]
    if not targets:
        print(__doc__)
        return 2
    syms = load_all()
    print(f"{len(syms):,} public symbols loaded")
    for t in targets:
        hit = nearest(syms, t)
        if hit is None:
            print(f"0x{t:08X}  (no symbol below)")
            continue
        rva, name = hit
        print(f"0x{t:08X}  -> 0x{rva:08X} +{t - rva}  {name}")
    return 0


if __name__ == "__main__":
    sys.exit(main(sys.argv))
