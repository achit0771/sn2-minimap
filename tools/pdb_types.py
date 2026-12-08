"""Parse the PDB TPI stream to extract C++ struct member offsets.

Public symbols give function RVAs; the TPI stream gives every struct/class
layout including member offsets. If this works, we can auto-generate an
offset header for UWorld / AActor / APlayerController / UWE game classes
instead of reverse engineering them.

TPI header (56 bytes, version 20040203):
    uint32 Version, HeaderSize, TypeIndexBegin, TypeIndexEnd,
           TypeRecordBytes
    uint16 HashStreamIndex, HashAuxStreamIndex
    uint32 HashKeySize, NumHashBuckets
    int32  HashValueBufferOffset; uint32 HashValueBufferLength
    int32  IndexOffsetBufferOffset; uint32 IndexOffsetBufferLength
    int32  HashAdjBufferOffset; uint32 HashAdjBufferLength
"""
import struct
import sys

import os as _os, sys as _sys
_sys.path.insert(0, _os.path.dirname(_os.path.abspath(__file__)))
from gamepaths import pdb_path as _pdb

PDB = _pdb()

LF_FIELDLIST = 0x1203
LF_MEMBER = 0x150D
LF_STRUCTURE = 0x1505
LF_CLASS = 0x1504
LF_STRUCTURE19 = 0x1608
LF_CLASS19 = 0x1609
LF_ARRAY = 0x1503

# Numeric leaf kinds
LEAF_CHAR, LEAF_SHORT, LEAF_USHORT = 0x8000, 0x8001, 0x8002
LEAF_LONG, LEAF_ULONG, LEAF_REAL32 = 0x8003, 0x8004, 0x8005
LEAF_REAL64, LEAF_VBIG, LEAF_UBIG = 0x8006, 0x8009, 0x800A

WANT = ["UWorld", "AActor", "APlayerController", "APawn", "ACharacter",
        "ASN2PlayerCharacter", "UUWESurvivalAttributeSet", "UCanvas",
        "USceneComponent", "UObject", "ULevel", "UGameViewportClient",
        "APlayerCameraManager", "ULocalPlayer", "UEngine"]


class Msf:
    def __init__(self, path):
        self.f = open(path, "rb")
        hdr = self.f.read(64)
        assert hdr[:32].startswith(b"Microsoft C/C++ MSF 7.00")
        (self.block_size, _, _, self.dir_bytes, _,
         self.block_map_addr) = struct.unpack_from("<IIIIII", hdr, 32)
        nb = (self.dir_bytes + self.block_size - 1) // self.block_size
        self.f.seek(self.block_map_addr * self.block_size)
        db = struct.unpack("<%dI" % nb, self.f.read(nb * 4))
        raw = b"".join(self._block(b) for b in db)[:self.dir_bytes]
        n = struct.unpack_from("<I", raw, 0)[0]
        sizes = struct.unpack_from("<%dI" % n, raw, 4)
        off = 4 + n * 4
        self.streams = []
        for sz in sizes:
            if sz == 0xFFFFFFFF:
                self.streams.append((0, []))
                continue
            k = (sz + self.block_size - 1) // self.block_size
            blocks = struct.unpack_from("<%dI" % k, raw, off) if k else ()
            off += k * 4
            self.streams.append((sz, list(blocks)))

    def _block(self, i):
        self.f.seek(i * self.block_size)
        return self.f.read(self.block_size)

    def read_stream(self, idx):
        size, blocks = self.streams[idx]
        return b"".join(self._block(b) for b in blocks)[:size]


def read_cstr(buf, pos):
    end = buf.find(b"\0", pos)
    if end < 0:
        return None, pos
    return buf[pos:end].decode("utf-8", "replace"), end + 1


def read_numeric(buf, pos):
    """Read a numeric leaf; returns (value, newpos)."""
    v = struct.unpack_from("<H", buf, pos)[0]
    if v < 0x8000:
        return v, pos + 2
    pos += 2
    if v == LEAF_CHAR:
        return struct.unpack_from("<b", buf, pos)[0], pos + 1
    if v == LEAF_SHORT:
        return struct.unpack_from("<h", buf, pos)[0], pos + 2
    if v == LEAF_USHORT:
        return struct.unpack_from("<H", buf, pos)[0], pos + 2
    if v == LEAF_LONG:
        return struct.unpack_from("<i", buf, pos)[0], pos + 4
    if v == LEAF_ULONG:
        return struct.unpack_from("<I", buf, pos)[0], pos + 4
    if v == LEAF_VBIG:
        return struct.unpack_from("<q", buf, pos)[0], pos + 8
    if v == LEAF_UBIG:
        return struct.unpack_from("<Q", buf, pos)[0], pos + 8
    return None, pos


def parse_type_records(body, tmin, tmax):
    """Yield (type_index, kind, record_bytes) for every LF_STRUCTURE/CLASS."""
    pos = 0
    tidx = tmin
    n = len(body)
    out = {}
    offsets = {}
    while pos + 4 <= n and tidx < tmax:
        length = struct.unpack_from("<H", body, pos)[0]
        if length < 2 or pos + 2 + length > n:
            break
        kind = struct.unpack_from("<H", body, pos + 2)[0]
        rec = body[pos + 4:pos + 2 + length]
        if kind in (LF_STRUCTURE, LF_CLASS, LF_STRUCTURE19, LF_CLASS19):
            try:
                count, prop, field, derived, vshape = struct.unpack_from("<HHIII", rec, 0)
                # size is a NUMERIC LEAF, not a plain uint16
                size, np_ = read_numeric(rec, 16)
                name, _ = read_cstr(rec, np_)
                if name:
                    out[tidx] = (kind, name, size, field, derived, count, prop)
            except struct.error:
                pass
        elif kind == LF_FIELDLIST:
            offsets[tidx] = pos
        pos += 2 + length
        tidx += 1
    return out, offsets


def parse_fieldlist(body, off):
    """Return list of (offset, name) for LF_MEMBER entries in a fieldlist record."""
    length = struct.unpack_from("<H", body, off)[0]
    kind = struct.unpack_from("<H", body, off + 2)[0]
    if kind != LF_FIELDLIST:
        return []
    end = off + 2 + length
    p = off + 4
    members = []
    while p + 2 <= end:
        mlen = struct.unpack_from("<H", body, p)[0]
        if mlen < 2:
            p += 2
            continue
        mkind = struct.unpack_from("<H", body, p + 2)[0]
        if mkind == LF_MEMBER:
            q = p + 4
            attr = struct.unpack_from("<H", body, q)[0]
            q += 2
            tidx = struct.unpack_from("<I", body, q)[0]
            q += 4
            val, q2 = read_numeric(body, q)
            if val is not None:
                name, _ = read_cstr(body, q2)
                if name:
                    members.append((val, name))
        p += 2 + mlen
    return members


def main():
    msf = Msf(PDB)
    tpi = msf.read_stream(2)
    ver, hsz, tmin, tmax, tbytes = struct.unpack_from("<IIIII", tpi, 0)
    print(f"TPI version={ver} header={hsz} type range {tmin:#x}..{tmax:#x} "
          f"({tmax - tmin + 1:,} types), type record bytes = {tbytes / 1e6:.1f} MB")

    body = tpi[hsz:hsz + tbytes]
    print("parsing type records...")
    structs, field_offsets = parse_type_records(body, tmin, tmax)
    print(f"found {len(structs):,} LF_STRUCTURE / LF_CLASS records\n")

    # index by name - prefer real definitions over forward declarations
    # (a fwdref has property & 0x800 set and field == 0)
    by_name = {}
    for tidx, rec in structs.items():
        kind, name, size, field, derived, count, prop = rec
        if not name:
            continue
        is_fwd = (prop & 0x0800) != 0 or field == 0
        prev = by_name.get(name)
        if prev is None:
            by_name[name] = rec
        else:
            prev_fwd = (prev[6] & 0x0800) != 0 or prev[3] == 0
            if prev_fwd and not is_fwd:
                by_name[name] = rec

    print(f"{'class':<34} {'typeidx':>9} {'size':>6} {'members':>8}")
    print("-" * 62)
    for w in WANT:
        if w in by_name:
            tidx, kind, size, field, derived, count, prop = by_name[w]
            print(f"{w:<34} {tidx:>9} {size:>6} {count:>8}")
        else:
            print(f"{w:<34} {'-':>9} {'-':>6} {'-':>8}")

    # dump member offsets for a few interesting ones
    for target in ("UWorld", "APlayerController", "ASN2PlayerCharacter", "UCanvas", "APawn"):
        if target not in by_name:
            continue
        tidx, kind, size, field, derived, count, prop = by_name[target]
        # fieldlist lives in the TPI stream too, at byte offset = index into
        # the record stream; we must map type index -> byte offset.
        # Rebuild the index->offset map on demand.
        print(f"\n=== {target} (size {size}, {count} members, type index {tidx}) ===")
        foff = field_offsets.get(field)
        if foff is None:
            print("  could not locate LF_FIELDLIST")
            continue
        members = parse_fieldlist(body, foff)
        for moff, mname in members[:200]:
            print(f"  +0x{moff:04X}  {mname}")
        if len(members) > 200:
            print(f"  ... {len(members) - 200} more")


def type_offset(body, tmin, want_idx):
    """Walk records until we reach want_idx; return its byte offset."""
    pos, tidx, n = 0, tmin, len(body)
    while pos + 4 <= n:
        length = struct.unpack_from("<H", body, pos)[0]
        if length < 2 or pos + 2 + length > n:
            return None
        if tidx == want_idx:
            return pos
        pos += 2 + length
        tidx += 1
    return None


if __name__ == "__main__":
    sys.exit(main())
