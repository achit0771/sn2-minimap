"""Reverse lookup: given an RVA, print the nearest public symbol at or below it.

Usage:
    python rva_sym.py 0x046D7960 0x04B52FC0

Useful when disassembly shows a `call`/`jmp` target and you want to know which
function it is without guessing from the address neighbourhood.

A hit only counts when the query lands inside the symbol's own extent: within
the image, and no further from the symbol than the next symbol up. Otherwise
an address in the middle of nowhere would still get reported as "the symbol
below it", which reads like a confident answer and is not one.
"""
import os
import sys

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import pdb_symbols as ps


def load_all():
    msf = ps.Msf(ps.PDB)
    image_base, secs = ps.read_pe_sections(ps.EXE)
    # iter_public_symbols yields (name, rva); index by rva for the bisect.
    syms = [(rva, name) for name, rva in ps.iter_public_symbols(msf, secs)]
    syms.sort()
    image_end = max(rva + vsize for _name, rva, vsize in secs) if secs else 0
    return syms, image_end


def nearest(syms, rva):
    """Index of the last symbol at or below rva, or -1."""
    lo, hi = 0, len(syms) - 1
    best = -1
    while lo <= hi:
        mid = (lo + hi) // 2
        if syms[mid][0] <= rva:
            best = mid
            lo = mid + 1
        else:
            hi = mid - 1
    return best


def resolve(syms, image_end, rva):
    """(rva, name, delta) for a plausible hit, else (None, reason)."""
    if rva >= image_end:
        return None, f"outside the image (ends at 0x{image_end:08X})"

    i = nearest(syms, rva)
    if i < 0:
        return None, "below every symbol"

    sym_rva, name = syms[i]
    delta = rva - sym_rva
    # The next symbol up bounds this one's extent. Landing exactly on the next
    # symbol is a clean hit for that one, so treat delta == extent as the
    # boundary rather than as a stray address.
    if i + 1 < len(syms):
        extent = syms[i + 1][0] - sym_rva
        if delta > extent:
            return None, f"{delta:,} bytes past {name} - probably mid-data"
    return (sym_rva, name, delta), None


def main(argv):
    try:
        targets = [int(a, 16) for a in argv[1:]]
    except ValueError:
        print(__doc__)
        return 2
    if not targets:
        print(__doc__)
        return 2

    syms, image_end = load_all()
    print(f"{len(syms):,} public symbols loaded, image ends at 0x{image_end:08X}")
    for t in targets:
        hit, reason = resolve(syms, image_end, t)
        if hit is None:
            print(f"0x{t:08X}  (no symbol: {reason})")
            continue
        rva, name, delta = hit
        print(f"0x{t:08X}  -> 0x{rva:08X} +{delta}  {name}")
    return 0


if __name__ == "__main__":
    sys.exit(main(sys.argv))
