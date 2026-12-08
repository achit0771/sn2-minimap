"""Minimal MSF 7.0 / PDB reader - extracts S_PUB32 public symbols with RVAs.

No third-party deps. Streams the symbol record stream so the 2.3 GB PDB never
has to fit in RAM.

Purpose: prove that the shipped PDB can resolve arbitrary engine symbols
(e.g. UCanvas::K2_DrawLine, ImGui::NewFrame) to real RVAs on the installed
experimental build - which is what lets us build a native mod without UE4SS.
"""
import struct
import sys
import time

import os as _os, sys as _sys
_sys.path.insert(0, _os.path.dirname(_os.path.abspath(__file__)))
from gamepaths import exe_path as _exe, pdb_path as _pdb

PDB = _pdb()
EXE = _exe()

S_PUB32 = 0x110E

# (substring, label) - first match wins for each label
TARGETS = [
    ("ImGui::NewFrame", "ImGui::NewFrame"),
    ("ImGui::Begin", "ImGui::Begin"),
    ("ImGui::GetIO", "ImGui::GetIO"),
    ("ImGui::Render", "ImGui::Render"),
    ("ImDrawList::AddCircleFilled", "ImDrawList::AddCircleFilled"),
    ("UCanvas::K2_DrawLine", "UCanvas::K2_DrawLine"),
    ("UCanvas::K2_DrawText", "UCanvas::K2_DrawText"),
    ("UCanvas::K2_DrawBox", "UCanvas::K2_DrawBox"),
    ("UCanvas::K2_DrawTexture", "UCanvas::K2_DrawTexture"),
    ("UCanvas::Project", "UCanvas::Project"),
    ("UGameplayStatics::ProjectWorldToScreen", "ProjectWorldToScreen"),
    ("AActor::GetActorLocation", "AActor::GetActorLocation"),
    ("APlayerController::GetPlayerCameraManager", "GetPlayerCameraManager"),
    ("UWorld::GetWorld", "UWorld::GetWorld"),
    ("UWorld::LineTraceSingleByChannel", "LineTraceSingleByChannel"),
    ("StaticLoadClass", "StaticLoadClass"),
]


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
        assert hdr[:32].startswith(b"Microsoft C/C++ MSF 7.00"), "not an MSF 7.0 file"
        (self.block_size, self.free_map, self.num_blocks, self.dir_bytes,
         self.unknown, self.block_map_addr) = struct.unpack_from("<IIIIII", hdr, 32)
        n_dir_blocks = (self.dir_bytes + self.block_size - 1) // self.block_size
        self.f.seek(self.block_map_addr * self.block_size)
        dir_blocks = struct.unpack("<%dI" % n_dir_blocks, self.f.read(n_dir_blocks * 4))
        raw = b"".join(self._block(b) for b in dir_blocks)
        raw = raw[:self.dir_bytes]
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
        """Yield the stream in chunks, coalescing runs of consecutive blocks."""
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


def sym_record_stream(msf):
    """Index of the symbol record stream, as declared by the DBI stream.

    Stream 11 happens to hold it in this particular PDB, but that number is a
    coincidence of the build, not a rule - the DBI header names the real one.
    """
    dbi = msf.read_stream(3)
    return struct.unpack_from("<H", dbi, 20)[0]


def iter_public_symbols(msf, secs, chunk=8 << 20):
    """Yield (name, rva) for every S_PUB32 in the symbol record stream.

    The S_PUB32 payload carries a section-relative offset plus a 1-based
    section index, so the section's virtual address must be added to obtain a
    true RVA. Getting this wrong shifts every code address by 0x1000 and every
    data address by megabytes - MinHook would then hook the wrong bytes.

    Streams in chunks so the 2.15 GB PDB never has to fit in RAM.
    """
    leftover = b""
    for chunk_bytes in msf.iter_stream(sym_record_stream(msf), chunk):
        buf = leftover + chunk_bytes
        pos, n = 0, len(buf)
        while pos + 4 <= n:
            length = struct.unpack_from("<H", buf, pos)[0]
            if length < 2 or pos + 2 + length > n:
                break
            if struct.unpack_from("<H", buf, pos + 2)[0] == S_PUB32 and length > 10:
                off, seg = struct.unpack_from("<IH", buf, pos + 8)
                end = buf.find(b"\0", pos + 14)
                if end > 0 and 1 <= seg <= len(secs):
                    yield buf[pos + 14:end].decode("utf-8", "replace"), secs[seg - 1][1] + off
            pos += 2 + length
        leftover = buf[pos:]


def main():
    t0 = time.time()
    image_base, secs = read_pe_sections(EXE)
    print(f"PE image base 0x{image_base:X}, {len(secs)} sections")

    msf = Msf(PDB)
    print(f"MSF block size {msf.block_size}, {len(msf.streams)} streams")

    dbi = msf.read_stream(3)
    public_stream = struct.unpack_from("<H", dbi, 16)[0]
    sym_stream = struct.unpack_from("<H", dbi, 20)[0]
    print(f"DBI: PublicStream={public_stream} SymRecordStream={sym_stream}")

    size, _ = msf.streams[sym_stream]
    print(f"symbol record stream size {size / 1e6:.1f} MB - scanning...")

    pending = dict(TARGETS)
    found = {}
    total_pub = 0
    leftover = b""

    for chunk in msf.iter_stream(sym_stream):
        buf = leftover + chunk
        pos = 0
        n = len(buf)
        while pos + 4 <= n:
            length = struct.unpack_from("<H", buf, pos)[0]
            if length < 2 or pos + 2 + length > n:
                break
            kind = struct.unpack_from("<H", buf, pos + 2)[0]
            if kind == S_PUB32:
                total_pub += 1
                flags, offset, seg = struct.unpack_from("<IIH", buf, pos + 4)
                name_end = buf.find(b"\0", pos + 14)
                if name_end < 0:
                    break
                name = buf[pos + 14:name_end].decode("utf-8", "replace")
                for key in list(pending):
                    if key in name:
                        found[pending.pop(key)] = (name, offset, seg)
                        print(f"  [{len(found)}/{len(TARGETS)}] {name}  seg={seg} off=0x{offset:X}")
            pos += 2 + length
        leftover = buf[pos:]

    print(f"\nscanned {total_pub:,} public symbols in {time.time() - t0:.1f}s")

    print("\n=== RVAs ===")
    for label, _ in TARGETS:
        if label not in found:
            print(f"  {label:<32} NOT FOUND")
            continue
        name, offset, seg = found[label]
        if 1 <= seg <= len(secs):
            sec_name, sec_rva, sec_vsize = secs[seg - 1]
            rva = sec_rva + offset
            print(f"  {label:<32} RVA 0x{rva:08X}   (seg {seg} {sec_name} + 0x{offset:X})")
        else:
            print(f"  {label:<32} seg {seg} out of range")

    if "ImGui::NewFrame" in found:
        _, offset, seg = found["ImGui::NewFrame"]
        rva = secs[seg - 1][1] + offset
        verdict = "MATCH" if rva == 0x60830D0 else f"MISMATCH (expected 0x60830D0)"
        print(f"\nCross-check against SN2LAN's hardcoded kImGuiNewFrameRva: {verdict}")
    if "StaticLoadClass" in found:
        _, offset, seg = found["StaticLoadClass"]
        rva = secs[seg - 1][1] + offset
        verdict = "MATCH" if rva == 0x1878790 else f"MISMATCH (expected 0x1878790)"
        print(f"Cross-check against SN2LAN's hardcoded kStaticLoadClassRva: {verdict}")


if __name__ == "__main__":
    main()
