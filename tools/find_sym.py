"""Find public symbols whose name contains a substring.

gen_offsets.py resolves symbols by exact decorated name; when adding one, the
decorated name has to be discovered first. This is the discovery step: it reads
the same MSF symbol stream and prints every match with its RVA, so the exact
string can be pasted into WANTED.

    python tools/find_sym.py GName
    python tools/find_sym.py GetName --limit 40
"""

import argparse
import os
import sys

HERE = os.path.dirname(os.path.abspath(__file__))
sys.path.insert(0, HERE)

from gen_offsets import EXE, PDB, Msf, read_pe_sections, iter_public_symbols


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("needle")
    ap.add_argument("--limit", type=int, default=20)
    ap.add_argument("--exact-case", action="store_true")
    args = ap.parse_args()

    if not os.path.exists(PDB):
        print("PDB not found: %s" % PDB, file=sys.stderr)
        return 1

    msf = Msf(PDB)
    secs = read_pe_sections(EXE)
    needle = args.needle if args.exact_case else args.needle.lower()

    found = 0
    for name, rva in iter_public_symbols(msf, secs):
        hay = name if args.exact_case else name.lower()
        if needle in hay:
            print("%#010x  %s" % (rva, name))
            found += 1
            if found >= args.limit:
                print("... (limit reached)")
                break
    if not found:
        print("no match for %r" % args.needle)
    return 0


if __name__ == "__main__":
    sys.exit(main())
