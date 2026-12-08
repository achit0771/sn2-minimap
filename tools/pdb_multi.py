"""One-pass public-symbol search for many substrings at once.

Usage:
    python pdb_multi.py "GetPlayerCameraManager" "GetPawn@" ...

Scans the PDB symbol stream once and prints every public symbol whose decorated
name contains one of the given substrings. Each pattern is capped so the output
stays readable.
"""
import os
import struct
import sys
import time

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import pdb_symbols as ps

LIMIT = 40


def main(argv):
    keys = argv[1:]
    if not keys:
        print(__doc__)
        return 2

    t0 = time.time()
    msf = ps.Msf(ps.PDB)
    _image_base, secs = ps.read_pe_sections(ps.EXE)
    sym_stream = ps.sym_record_stream(msf)

    hits = {k: [] for k in keys}
    counts = {k: 0 for k in keys}
    leftover = b""

    for chunk in msf.iter_stream(sym_stream):
        buf = leftover + chunk
        pos = 0
        n = len(buf)
        while pos + 4 <= n:
            length = struct.unpack_from("<H", buf, pos)[0]
            if length < 2 or pos + 2 + length > n:
                break
            if struct.unpack_from("<H", buf, pos + 2)[0] == ps.S_PUB32:
                flags, offset, seg = struct.unpack_from("<IIH", buf, pos + 4)
                end = buf.find(b"\0", pos + 14)
                if end < 0:
                    break
                name = buf[pos + 14:end].decode("utf-8", "replace")
                for k in keys:
                    if k in name:
                        counts[k] += 1
                        if len(hits[k]) < LIMIT and 1 <= seg <= len(secs):
                            hits[k].append((secs[seg - 1][1] + offset, name))
            pos += 2 + length
        leftover = buf[pos:]

    print(f"scan took {time.time() - t0:.1f}s\n")
    for k in keys:
        print(f"### {k}  ({counts[k]} total)")
        if not hits[k]:
            print("    (none)")
        for rva, name in hits[k]:
            print(f"    0x{rva:08X}  {name}")
        print()
    return 0


if __name__ == "__main__":
    sys.exit(main(sys.argv))
