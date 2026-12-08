"""Check whether the PDB carries a type (TPI) stream with struct member offsets.

Public symbols only give function RVAs. Member offsets (e.g.
UWorld::PersistentLevel, APlayerController::PlayerCameraManager) live in the
TPI stream as LF_STRUCTURE / LF_FIELDLIST records. If that stream exists and
holds the UWE game types, we can generate a full offset header - no reverse
engineering needed.
"""
import struct
import sys

PDB = r"D:\Steam\steamapps\common\Subnautica2\Subnautica2\Binaries\Win64\Subnautica2-Win64-Test.pdb"
EXE = r"D:\Steam\steamapps\common\Subnautica2\Subnautica2\Binaries\Win64\Subnautica2-Win64-Test.exe"

LF_STRUCTURE = 0x1505
LF_CLASS = 0x1504
LF_STRUCTURE19 = 0x1608
LF_CLASS19 = 0x1609


def read_pe_sections(path):
    with open(path, "rb") as f:
        data = f.read()
    e = struct.unpack_from("<I", data, 0x3C)[0]
    coff = e + 4
    n = struct.unpack_from("<H", data, coff + 2)[0]
    opt_size = struct.unpack_from("<H", data, coff + 16)[0]
    opt = coff + 20
    magic = struct.unpack_from("<H", data, opt)[0]
    base = struct.unpack_from("<Q", data, opt + 24)[0] if magic == 0x20B else struct.unpack_from("<I", data, opt + 28)[0]
    secs, s = [], opt + opt_size
    for i in range(n):
        o = s + i * 40
        name = data[o:o + 8].rstrip(b"\0").decode("ascii", "replace")
        vsize, vaddr = struct.unpack_from("<II", data, o + 8)
        secs.append((name, vaddr, vsize))
    return base, secs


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


def main():
    msf = Msf(PDB)
    print(f"total streams: {len(msf.streams)}")
    print("\nstream sizes (top 12 by size):")
    ranked = sorted(((sz, i) for i, (sz, _) in enumerate(msf.streams)), reverse=True)[:12]
    for sz, i in ranked:
        print(f"  stream {i:>4}  {sz / 1e6:>9.1f} MB")

    # TPI stream index comes from PDB info stream (stream 1)
    info = msf.read_stream(1)
    ver, sig, age = struct.unpack_from("<III", info, 0)
    print(f"\nPDB info stream: version={ver} signature={sig} age={age}")
    guid = info[12:28]
    names_end = info.find(b"\0", 28)
    names = info[28:names_end].decode("utf-8", "replace")
    print(f"  GUID {guid.hex()}  names={names}")

    # The DBI stream header has a TPI/DBI header pair. TPI stream index is
    # conventionally the one right after DBI; find it by checking the header.
    dbi = msf.read_stream(3)
    hdr_size, version, age2 = struct.unpack_from("<III", dbi, 0)
    globals_idx, publics_idx = struct.unpack_from("<HH", dbi, 16)
    symrec_idx = struct.unpack_from("<H", dbi, 20)[0]
    print(f"\nDBI header size={hdr_size} version={version} age={age2}")
    print(f"  SymRecordStream={symrec_idx} GlobalStream={globals_idx} PublicStream={publics_idx}")

    # Scan stream indices for a TPI-style header (version 20040203 / 0x4E1C0000 etc.)
    print("\nlooking for TPI stream header:")
    for i, (sz, blocks) in enumerate(msf.streams):
        if sz < 56 or not blocks:
            continue
        head = msf.read_stream(i)[:64]
        if len(head) < 56:
            continue
        ver2, hsz, tmin, tmax, itmin, itmax, tbytes, hbytes = struct.unpack_from("<IIIIIIII", head, 0)
        if ver2 in (20040203, 19990903, 20030901) and hsz == 56 and 0 <= tmin <= tmax < 100_000_000:
            print(f"  stream {i}: TPI version={ver2} header={hsz} "
                  f"type index range {tmin:#x}..{tmax:#x} "
                  f"({tmax - tmin + 1:,} types), type bytes={tbytes / 1e6:.1f} MB")
            # sample a few type records looking for UWE classes
            body = msf.read_stream(i)[hsz:hsz + min(tbytes, 400 << 20)]
            found = {}
            for needle in (b"UWorld\x00", b"APlayerController\x00", b"UUWESurvivalAttributeSet\x00",
                           b"ASN2PlayerCharacter\x00", b"AActor\x00", b"UCanvas\x00"):
                pos = body.find(needle)
                found[needle.rstrip(b"\0").decode()] = pos
            for k, v in found.items():
                print(f"      {k:<32} {'found at +%d' % v if v >= 0 else 'not in first slice'}")


if __name__ == "__main__":
    sys.exit(main())
