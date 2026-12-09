"""Extract struct member offsets from the PDB TPI stream.

pdb_types.py can walk the type records but its field-list reader assumes each
sub-entry carries a length prefix -- LF_FIELDLIST sub-entries do not.  Each one
begins directly with a 2-byte leaf kind and is followed by 0xf1/0xf2/0xf3
padding to the next 4-byte boundary.  This module parses them properly.

Usage:
    pdb_members.py UObject AActor UWorld          # member offsets
    pdb_members.py --list UWE                    # classes whose name matches
    pdb_members.py --size UObject AActor         # just sizes
"""
import os
import struct
import sys

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import pdb_types as P

LF_BCLASS, LF_VBCLASS, LF_IVBCLASS = 0x1400, 0x1401, 0x1402
LF_FRIENDFCN, LF_INDEX, LF_VFUNCTAB, LF_FRIENDCLS = 0x1403, 0x1404, 0x1409, 0x140A
LF_ENUMERATE = 0x1502
LF_MEMBER, LF_STMEMBER, LF_METHOD = 0x150D, 0x150E, 0x150F
LF_NESTTYPE, LF_ONEMETHOD = 0x1510, 0x1511
LF_NESTTYPEEX, LF_MEMBERMODIFY = 0x1512, 0x1513

CLASS_KINDS = (0x1505, 0x1504, 0x1608, 0x1609)  # LF_STRUCTURE/CLASS + 19 variants
FIELDLIST = 0x1203


class Tpi:
    def __init__(self):
        msf = P.Msf(P.PDB)
        self.raw = msf.read_stream(2)
        ver, hsz, tmin, tmax, tbytes = struct.unpack_from("<IIIII", self.raw, 0)
        self.tmin, self.tmax = tmin, tmax
        self.body = self.raw[hsz:hsz + tbytes]
        self._index()

    def _index(self):
        """tidx -> (kind, byte offset of record) for classes and field lists."""
        self.by_idx = {}
        self.classes = []          # (tidx, name, size, field, count, prop)
        pos, tidx, n, body = 0, self.tmin, len(self.body), self.body
        while pos + 4 <= n:
            length = struct.unpack_from("<H", body, pos)[0]
            if length < 2 or pos + 2 + length > n:
                break
            kind = struct.unpack_from("<H", body, pos + 2)[0]
            if kind in CLASS_KINDS or kind == FIELDLIST:
                self.by_idx[tidx] = (kind, pos)
            if kind in CLASS_KINDS:
                try:
                    rec = body[pos + 4:pos + 2 + length]
                    count, prop, field, derived, _vs = struct.unpack_from("<HHIII", rec, 0)
                    size, np_ = P.read_numeric(rec, 16)
                    name, _ = P.read_cstr(rec, np_)
                    if name:
                        self.classes.append((tidx, name, size, field, count, prop))
                except struct.error:
                    pass
            pos += 2 + length
            tidx += 1

    def definition(self, name):
        """Best real definition (skip forward declarations) for a class name."""
        best = None
        for rec in self.classes:
            if rec[1] != name:
                continue
            is_fwd = (rec[5] & 0x0800) != 0 or rec[3] == 0
            if best is None:
                best = rec
            elif (best[5] & 0x0800) != 0 or best[3] == 0:
                if not is_fwd:
                    best = rec
        return best

    def members(self, field_tidx):
        """[(offset, name)] for LF_MEMBER entries; offset None for methods."""
        hit = self.by_idx.get(field_tidx)
        if not hit:
            return []
        kind, off = hit
        if kind != FIELDLIST:
            return []
        body = self.body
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
            if k == LF_MEMBER:
                p += 2                      # attribute
                p += 4                      # type index
                val, p = P.read_numeric(body, p)
                nm, p = P.read_cstr(body, p)
                if nm is not None:
                    out.append((val, nm))
            elif k == LF_STMEMBER:
                p += 2 + 4
                _nm, p = P.read_cstr(body, p)
            elif k == LF_ONEMETHOD:
                attr = struct.unpack_from("<H", body, p)[0]
                p += 2 + 4
                if attr & 0x0010:           # mprop_vbaseoffset present
                    p += 4
                _nm, p = P.read_cstr(body, p)
            elif k == LF_METHOD:
                p += 2 + 4
                _nm, p = P.read_cstr(body, p)
            elif k == LF_BCLASS:
                p += 2 + 4
                _v, p = P.read_numeric(body, p)
            elif k in (LF_VBCLASS, LF_IVBCLASS):
                p += 2 + 4 + 4
                _v, p = P.read_numeric(body, p)
                _v, p = P.read_numeric(body, p)
            elif k == LF_NESTTYPE:          # kind + attribute + type
                p += 2 + 4
                _nm, p = P.read_cstr(body, p)
            elif k == LF_NESTTYPEEX:        # kind + attribute + type
                p += 2 + 4
                _nm, p = P.read_cstr(body, p)
            elif k == LF_ENUMERATE:
                p += 2
                _v, p = P.read_numeric(body, p)
                _nm, p = P.read_cstr(body, p)
            elif k == LF_VFUNCTAB:          # skip the padded vftable pointer
                p += 6
            elif k in (LF_INDEX, LF_FRIENDCLS, LF_FRIENDFCN):
                p += 4
            else:
                break                        # unknown leaf: stop rather than skew
        return out


def run(argv):
    list_mode = "--list" in argv
    size_mode = "--size" in argv
    names = [a for a in argv if not a.startswith("--")]
    tpi = Tpi()

    if list_mode:
        pats = [n.lower() for n in names] or [""]
        hits = [c for c in tpi.classes
                if any(p in c[1].lower() for p in pats)]
        seen = {}
        for tidx, name, size, field, count, prop in hits:
            is_fwd = (prop & 0x0800) != 0 or field == 0
            if name not in seen or (is_fwd is False and seen[name][3]):
                seen[name] = (tidx, size, count, is_fwd)
        for name in sorted(seen):
            tidx, size, count, fwd = seen[name]
            flag = " fwd" if fwd else ""
            print(f"{name:<48} size={size:<6} members={count}{flag}")
        print(f"\n{len(seen)} unique names, {len(tpi.classes):,} class records", file=sys.stderr)
        return 0

    if size_mode:
        for n in names:
            d = tpi.definition(n)
            print(f"{n:<40} {'-' if not d else d[2]:>6}")
        return 0

    for n in names:
        d = tpi.definition(n)
        if not d:
            print(f"\n=== {n}: not found ===")
            continue
        tidx, _name, size, field, count, _prop = d
        ms = tpi.members(field)
        print(f"\n=== {n}  size={size}  declared={count}  parsed={len(ms)} ===")
        for off, nm in ms:
            print(f"  +0x{off:04X}  {nm}")
    return 0


if __name__ == "__main__":
    sys.exit(run(sys.argv[1:]))
