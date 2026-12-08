"""Verify SN2LAN's hardcoded RVAs against the installed experimental build.

If the prologue bytes at these RVAs match, then:
  1. the shipped PDB belongs to this exact executable, and
  2. the same PDB can be used to resolve any engine symbol we need
     (no UE4SS, no pattern scanning).
"""
import struct
import sys

import os as _os, sys as _sys
_sys.path.insert(0, _os.path.dirname(_os.path.abspath(__file__)))
from gamepaths import exe_path as _exe

EXE = _exe()

# RVA -> expected prologue bytes, from tc1911/subnautica2-lan src/hooks.cpp
CHECKS = {
    "StaticLoadClass     0x1878790": (0x1878790, bytes([0x48, 0x89, 0x5C, 0x24, 0x08, 0x48, 0x89, 0x74, 0x24, 0x10])),
    "ImGui::NewFrame     0x60830D0": (0x60830D0, bytes([0x48, 0x8B, 0xC4, 0x53, 0x55, 0x57, 0x48, 0x81, 0xEC])),
}


def sections(data):
    e_lfanew = struct.unpack_from("<I", data, 0x3C)[0]
    assert data[e_lfanew:e_lfanew + 4] == b"PE\0\0", "not a PE file"
    coff = e_lfanew + 4
    n_sections = struct.unpack_from("<H", data, coff + 2)[0]
    opt_size = struct.unpack_from("<H", data, coff + 16)[0]
    opt = coff + 20
    magic = struct.unpack_from("<H", data, opt)[0]
    image_base = struct.unpack_from("<Q", data, opt + 24)[0] if magic == 0x20B else struct.unpack_from("<I", data, opt + 28)[0]
    out = []
    sec = opt + opt_size
    for i in range(n_sections):
        off = sec + i * 40
        name = data[off:off + 8].rstrip(b"\0").decode("ascii", "replace")
        vsize, vaddr, rawsize, rawptr = struct.unpack_from("<IIII", data, off + 8)
        out.append((name, vaddr, vsize, rawptr, rawsize))
    return image_base, out


def rva_to_offset(secs, rva):
    for name, vaddr, vsize, rawptr, rawsize in secs:
        if vaddr <= rva < vaddr + max(vsize, rawsize):
            return rawptr + (rva - vaddr)
    return None


def main():
    with open(EXE, "rb") as f:
        data = f.read()
    image_base, secs = sections(data)
    print(f"image base = 0x{image_base:X}")
    print(f"sections   = {len(secs)}")
    for name, vaddr, vsize, rawptr, rawsize in secs:
        print(f"  {name:<10} rva=0x{vaddr:08X} vsize=0x{vsize:08X} raw=0x{rawptr:08X}")
    print()
    ok = True
    for label, (rva, expect) in CHECKS.items():
        off = rva_to_offset(secs, rva)
        if off is None:
            print(f"{label}: RVA not inside any section")
            ok = False
            continue
        got = data[off:off + len(expect)]
        match = got == expect
        ok = ok and match
        print(f"{label}: {'MATCH' if match else 'MISMATCH'}")
        print(f"    expected {expect.hex(' ')}")
        print(f"    actual   {got.hex(' ')}")
    print()
    print("RESULT:", "all prologues match -> PDB belongs to this exe" if ok else "MISMATCH -> RVAs are for a different build")
    return 0 if ok else 1


if __name__ == "__main__":
    sys.exit(main())
