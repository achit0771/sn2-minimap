"""Search the shipped PDB's public symbols by MSVC-mangled name fragment.

Usage:
    pdb_find.py "@ImGui@@"            # every ImGui public symbol
    pdb_find.py "NewFrame@ImGui@@"    # one function
    pdb_find.py "@UCanvas@@" "@AActor@@" --limit 40
"""
import re
import struct
import sys
import time

PDB = r"D:\Steam\steamapps\common\Subnautica2\Subnautica2\Binaries\Win64\Subnautica2-Win64-Test.pdb"
EXE = r"D:\Steam\steamapps\common\Subnautica2\Subnautica2\Binaries\Win64\Subnautica2-Win64-Test.exe"
S_PUB32 = 0x110E


def read_pe_sections(path):
    with open(path, "rb") as f:
        data = f.read()
    e = struct.unpack_from("<I", data, 0x3C)[0]
    coff = e + 4
    n = struct.unpack_from("<H", data, coff + 2)[0]
    opt_size = struct.unpack_from("<H", data, coff + 16)[0]
    opt = coff + 20
    magic = struct.unpack_from("<H", data, opt)[0]
    image_base = (struct.unpack_from("<Q", data, opt + 24)[0] if magic == 0x20B
                  else struct.unpack_from("<I", data, opt + 28)[0])
    secs = []
    s = opt + opt_size
    for i in range(n):
        o = s + i * 40
        name = data[o:o + 8].rstrip(b"\0").decode("ascii", "replace")
        vsize, vaddr = struct.unpack_from("<II", data, o + 8)
        secs.append((name, vaddr, vsize))
    return image_base, secs


class Msf:
    def __init__(self, path):
        self.f = open(path, "rb")
        hdr = self.f.read(64)
        assert hdr[:32].startswith(b"Microsoft C/C++ MSF 7.00")
        (self.block_size, self.free_map, self.num_blocks, self.dir_bytes,
         self.unknown, self.block_map_addr) = struct.unpack_from("<IIIIII", hdr, 32)
        n_dir_blocks = (self.dir_bytes + self.block_size - 1) // self.block_size
        self.f.seek(self.block_map_addr * self.block_size)
        dir_blocks = struct.unpack("<%dI" % n_dir_blocks, self.f.read(n_dir_blocks * 4))
        raw = b"".join(self._block(b) for b in dir_blocks)[:self.dir_bytes]
        n_streams = struct.unpack_from("<I", raw, 0)[0]
        sizes = struct.unpack_from("<%dI" % n_streams, raw, 4)
        off = 4 + n_streams * 4
        self.streams = []
        for sz in sizes:
            if sz == 0xFFFFFFFF:
                self.streams.append((0, []))
                continue
            nb = (sz + self.block_size - 1) // self.block_size
            blocks = struct.unpack_from("<%dI" % nb, raw, off) if nb else ()
            off += nb * 4
            self.streams.append((sz, list(blocks)))

    def _block(self, i):
        self.f.seek(i * self.block_size)
        return self.f.read(self.block_size)

    def read_stream(self, idx):
        size, blocks = self.streams[idx]
        return b"".join(self._block(b) for b in blocks)[:size]

    def iter_stream(self, idx, chunk=8 << 20):
        size, blocks = self.streams[idx]
        done = 0
        i = 0
        while i < len(blocks) and done < size:
            run = 1
            while (i + run < len(blocks) and blocks[i + run] == blocks[i + run - 1] + 1
                   and run * self.block_size < chunk):
                run += 1
            self.f.seek(blocks[i] * self.block_size)
            buf = self.f.read(run * self.block_size)
            take = min(len(buf), size - done)
            if take <= 0:
                break
            yield buf[:take]
            done += take
            i += run


def main():
    args = [a for a in sys.argv[1:] if not a.startswith("--")]
    limit = 20
    for a in sys.argv[1:]:
        if a.startswith("--limit"):
            limit = int(a.split("=")[1])
    if not args:
        print(__doc__)
        return 1

    t0 = time.time()
    _, secs = read_pe_sections(EXE)
    msf = Msf(PDB)
    sym_stream = struct.unpack_from("<H", msf.read_stream(3), 20)[0]

    hits = []
    leftover = b""
    total = 0
    for chunk in msf.iter_stream(sym_stream):
        buf = leftover + chunk
        pos = 0
        n = len(buf)
        while pos + 4 <= n:
            length = struct.unpack_from("<H", buf, pos)[0]
            if length < 2 or pos + 2 + length > n:
                break
            if struct.unpack_from("<H", buf, pos + 2)[0] == S_PUB32:
                total += 1
                offset, seg = struct.unpack_from("<IH", buf, pos + 8)
                name_end = buf.find(b"\0", pos + 14)
                if name_end < 0:
                    break
                name = buf[pos + 14:name_end].decode("utf-8", "replace")
                if any(a in name for a in args):
                    rva = secs[seg - 1][1] + offset if 1 <= seg <= len(secs) else -1
                    hits.append((rva, name))
                    if len(hits) > limit:
                        hits.sort()
                        hits = hits[:limit]
            pos += 2 + length
        leftover = buf[pos:]

    hits.sort()
    print(f"scanned {total:,} symbols in {time.time() - t0:.1f}s; showing {len(hits)} (limit {limit})\n")
    for rva, name in hits:
        print(f"0x{rva:08X}  {name}")
    return 0


if __name__ == "__main__":
    sys.exit(main())
