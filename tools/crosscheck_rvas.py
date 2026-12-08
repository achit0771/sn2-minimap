"""Cross-check every hardcoded RVA in tc1911/subnautica2-lan against the PDB.

If all of them resolve to the same address, then the shipped PDB is a complete,
authoritative symbol source for this exact executable - which means we can build
a native mod for the experimental branch WITHOUT UE4SS (no pattern scanning,
no feature-code maintenance).

RVAs harvested from the cloned repo:
  src/hooks.cpp        kStaticLoadClassRva .. kPlayerControllerGetLocalPlayerRva
  src/game_overlay.cpp kBeginRva .. kAddMouseButtonEventRva
"""
import struct
import sys

PDB = r"D:\Steam\steamapps\common\Subnautica2\Subnautica2\Binaries\Win64\Subnautica2-Win64-Test.pdb"
EXE = r"D:\Steam\steamapps\common\Subnautica2\Subnautica2\Binaries\Win64\Subnautica2-Win64-Test.exe"
S_PUB32 = 0x110E

# (label, expected RVA, name fragment to find in the PDB)
EXPECTED = [
    ("hooks.cpp    kStaticLoadClassRva",              0x1878790, "?StaticLoadClass@@YA"),
    ("hooks.cpp    kUNetDriverClassGetterRva",        0x462D520, "UNetDriver"),
    ("hooks.cpp    kIpNetDriverStaticClassRva",       0x5947AB0, "IpNetDriver"),
    ("hooks.cpp    kVoiceChatTickRva",                0x682C0F0, "UWEVoiceChatWorldSubsystem@@UEAAXM@Z"),
    ("hooks.cpp    kImGuiNewFrameRva",                0x60830D0, "?NewFrame@ImGui@@YAXXZ"),
    ("hooks.cpp    kWorldTickRva",                    0x487FCE0, "?Tick@UWorld@@QEAAX"),
    ("hooks.cpp    kSetClientTravelRva",              0x4FEE290, "SetClientTravel"),
    ("hooks.cpp    kGEngineRva",                      0xDC4AED8, "?GEngine@@3PEAVUEngine@@EA"),
    ("hooks.cpp    kGetLocalPlayerRva",               0x7B2B820, "GetLocalPlayer@USN2Statics@@"),
    ("hooks.cpp    kGetGameLoginOptionsRva",          0x7A50AF0, "GetGameLoginOptions"),
    ("hooks.cpp    kGetFirstLocalPlayerControllerRva", 0x4FC69D0, "?GetFirstLocalPlayerController@UEngine@@"),
    ("hooks.cpp    kPlayerControllerGetLocalPlayerRva", 0x4B528F0, "?GetLocalPlayer@APlayerController@@"),
    ("game_overlay  kBeginRva",                       0x5FDE9C0, "?Begin@ImGui@@YA_NPEBD"),
    ("game_overlay  kEndRva",                         0x603F330, "?End@ImGui@@YAXXZ"),
    ("game_overlay  kTextUnformattedRva",             0x60D2810, "?TextUnformatted@ImGui@@YAXPEBD0@Z"),
    ("game_overlay  kButtonRva",                      0x5FEBD60, "?Button@ImGui@@YA_NPEBD"),
    ("game_overlay  kInputTextRva",                   0x60747A0, "?InputText@ImGui@@YA_NPEBD"),
    ("game_overlay  kSameLineRva",                    0x60982A0, "?SameLine@ImGui@@YAX"),
    ("game_overlay  kSetNextWindowPosRva",            0x609DCF0, "?SetNextWindowPos@ImGui@@YAX"),
    ("game_overlay  kSetNextWindowSizeRva",           0x609DD30, "?SetNextWindowSize@ImGui@@YAX"),
    ("game_overlay  kIsWindowHoveredRva",             0x60799A0, "?IsWindowHovered@ImGui@@YA_N"),
    ("game_overlay  kGetMousePosRva",                 0x6069860, "?GetMousePos@ImGui@@YA"),
    ("game_overlay  kGetCursorScreenPosRva",          0x6067AE0, "?GetCursorScreenPos@ImGui@@YA"),
    ("game_overlay  kIsItemActiveRva",                0x6078A20, "?IsItemActive@ImGui@@YA_NXZ"),
    ("game_overlay  kIsItemHoveredRva",               0x6078AC0, "?IsItemHovered@ImGui@@YA_NH@Z"),
    ("game_overlay  kSetNextItemWidthRva",            0x609DC70, "?SetNextItemWidth@ImGui@@YAXM@Z"),
    ("game_overlay  kGetIoRva",                       0x60682F0, "?GetIO@ImGui@@YA"),
    ("game_overlay  kAddMousePosEventRva",            0x5FDA130, "?AddMousePosEvent@ImGuiIO@@"),
    ("game_overlay  kAddMouseButtonEventRva",         0x5FD9F70, "?AddMouseButtonEvent@ImGuiIO@@"),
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
    secs, s = [], opt + opt_size
    for i in range(n):
        o = s + i * 40
        name = data[o:o + 8].rstrip(b"\0").decode("ascii", "replace")
        vsize, vaddr = struct.unpack_from("<II", data, o + 8)
        rawsize, rawptr = struct.unpack_from("<II", data, o + 16)
        secs.append((name, vaddr, vsize, rawptr, rawsize))
    return data, image_base, secs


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

    def iter_stream(self, idx, chunk=8 << 20):
        size, blocks = self.streams[idx]
        done, i = 0, 0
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
    data, image_base, secs = read_pe_sections(EXE)
    msf = Msf(PDB)
    sym_stream = struct.unpack_from("<H", msf.read_stream(3), 20)[0]

    # one pass: collect every public symbol whose name contains a fragment we want
    wanted = {frag: [] for _, _, frag in EXPECTED}
    leftover = b""
    for chunk in msf.iter_stream(sym_stream):
        buf = leftover + chunk
        pos, n = 0, len(buf)
        while pos + 4 <= n:
            length = struct.unpack_from("<H", buf, pos)[0]
            if length < 2 or pos + 2 + length > n:
                break
            if struct.unpack_from("<H", buf, pos + 2)[0] == S_PUB32:
                offset, seg = struct.unpack_from("<IH", buf, pos + 8)
                end = buf.find(b"\0", pos + 14)
                if end < 0:
                    break
                name = buf[pos + 14:end].decode("utf-8", "replace")
                for frag in wanted:
                    if frag in name:
                        rva = secs[seg - 1][1] + offset if 1 <= seg <= len(secs) else -1
                        wanted[frag].append((rva, name))
            pos += 2 + length
        leftover = buf[pos:]

    print(f"{'label':<46} {'expected':>10} {'PDB':>10}  verdict   symbol")
    print("-" * 130)
    n_ok = n_bad = n_missing = 0
    for label, exp, frag in EXPECTED:
        cands = wanted[frag]
        if not cands:
            print(f"{label:<46} 0x{exp:08X} {'-':>10}  MISSING   (no symbol matching {frag!r})")
            n_missing += 1
            continue
        # prefer exact RVA hit, otherwise the first candidate
        exact = [c for c in cands if c[0] == exp]
        rva, name = exact[0] if exact else sorted(cands)[0]
        if rva == exp:
            verdict, n_ok = "MATCH", n_ok + 1
        else:
            verdict, n_bad = "MISMATCH", n_bad + 1
        short = name if len(name) <= 58 else name[:55] + "..."
        print(f"{label:<46} 0x{exp:08X} 0x{rva:08X}  {verdict:<9} {short}")
        if len(cands) > 1 and not exact:
            for alt in sorted(cands)[1:4]:
                print(f"{'':<46} {'':>10} 0x{alt[0]:08X}  candidate {alt[1][:58]}")

    print("-" * 130)
    print(f"MATCH {n_ok} / MISMATCH {n_bad} / MISSING {n_missing}   (total {len(EXPECTED)})")

    # byte-level sanity: read the prologue at a few of the resolved RVAs
    def rva_bytes(rva, k=12):
        for name, vaddr, vsize, rawptr, rawsize in secs:
            if vaddr <= rva < vaddr + max(vsize, rawsize):
                off = rawptr + (rva - vaddr)
                return data[off:off + k]
        return b""

    print("\nprologue bytes at resolved RVAs (sanity):")
    for label, exp, _ in EXPECTED[:4] + EXPECTED[4:5]:
        b = rva_bytes(exp)
        print(f"  {label:<46} {' '.join(f'{x:02x}' for x in b)}")

    return 0 if n_bad == 0 and n_missing == 0 else 1


if __name__ == "__main__":
    sys.exit(main())
