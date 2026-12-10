"""Dump one enum's enumerator list from the PDB TPI stream.

Member offsets are useless without the enum values an argument expects; this
prints name -> value for an enum found by name, so a magic number at a call
site can be tied back to the enumerator it came from.

Note: enumerators inside an LF_FIELDLIST are LF_ENUMERATE (0x1502), not
LF_MEMBER, and sub-entries carry no length prefix -- hence the shared
sub-entry walker in pdb_members.Tpi rather than pdb_types.parse_fieldlist.

Usage:
    pdb_enum.py EHeightfieldSource
    pdb_enum.py --list height        # enums whose name matches a substring
"""
import os
import struct
import sys

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
from pdb_members import Tpi, LF_ENUMERATE

LF_ENUM = 0x1507     # 0x1506 is LF_UNION; the two are easy to swap
LF_FIELDLIST = 0x1203


def enums(tpi):
    """[(tidx, name, underlying_tidx, field_tidx, count)] for every LF_ENUM."""
    out = []
    body, pos, tidx, n = tpi.body, 0, tpi.tmin, len(tpi.body)
    while pos + 4 <= n and tidx < tpi.tmax:
        length = struct.unpack_from("<H", body, pos)[0]
        if length < 2 or pos + 2 + length > n:
            break
        kind = struct.unpack_from("<H", body, pos + 2)[0]
        if kind == LF_ENUM:
            rec = body[pos + 4:pos + 2 + length]
            try:
                count, prop, underlying, field = struct.unpack_from("<HHII", rec, 0)
                name, _ = __import__("pdb_types").read_cstr(rec, 12)
                if name:
                    out.append((tidx, name, underlying, field, count))
            except struct.error:
                pass
        pos += 2 + length
        tidx += 1
    return out


def enumerators(tpi, field_tidx):
    """[(name, value)] for LF_ENUMERATE sub-entries of a field list."""
    hit = tpi.by_idx.get(field_tidx)
    if not hit or hit[0] != LF_FIELDLIST:
        return []
    body = tpi.body
    off = hit[1]
    end = off + 2 + struct.unpack_from("<H", body, off)[0]
    p = off + 4
    out = []
    while p + 2 <= end:
        low = body[p]
        if low == 0xF1:
            p += 1
            continue
        if low == 0xF2:
            p += 2
            continue
        if low == 0xF3:
            p += 3
            continue
        k = struct.unpack_from("<H", body, p)[0]
        p += 2
        if k == LF_ENUMERATE:
            p += 2                              # attribute
            val, p = __import__("pdb_types").read_numeric(body, p)
            nm, p = __import__("pdb_types").read_cstr(body, p)
            if nm is not None:
                out.append((nm, val))
        else:
            # unknown sub-entry: cannot size it, stop rather than desync
            break
    return out


def main(argv):
    if len(argv) < 2:
        print(__doc__)
        return 2
    tpi = Tpi()
    all_enums = enums(tpi)
    if argv[1] == "--list":
        needle = argv[2].lower() if len(argv) > 2 else ""
        for tidx, name, _u, field, count in all_enums:
            if needle in name.lower():
                print(f"{tidx:#08x}  count={count:<3} {name}")
        return 0
    want = argv[1]
    for tidx, name, underlying, field, count in all_enums:
        if name != want:
            continue
        print(f"enum {name}  typeidx={tidx:#x} underlying={underlying:#x} count={count}")
        for nm, val in enumerators(tpi, field):
            print(f"   {nm} = {val}")
        return 0
    print("not found")
    return 1


if __name__ == "__main__":
    sys.exit(main(sys.argv))
