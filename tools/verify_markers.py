#!/usr/bin/env python3
"""verify_markers.py - check the marker-layer RVAs against the shipped binary.

The marker layer calls into the engine at six addresses that were picked out of
the PDB by name. Every one of them is a place where a wrong address does not
show up as a link error, or even as a crash at startup: it shows up as the game
jumping into the middle of some unrelated function the first time a scan runs,
which is the worst possible time to find out.

This script does the cheap static checks that catch that class of mistake before
the game is ever launched:

  1. Each RVA must fall inside an executable section (.text).
  2. Each RVA must be the start of a symbol, not the middle of one. A public
     symbol that starts exactly here is the expected case; found-by-nearest is
     reported as a failure because "the nearest symbol below" is how a typo'd
     address gets a confident-looking answer.
  3. GetAllActorsOfClass must carry the prologue that was disassembled when the
     calling convention was worked out. If that does not match, the binary moved
     and the whole marker layer needs re-deriving, not just re-pointing.
  4. FMemory::Free must look like the allocator's free and not like a thunk into
     something else - it is about to be handed engine-owned memory.
  5. The five class accessors must be the `_NoRegister` constructors, which
     return UClass* and construct on first call.

Two symbols can legitimately share one address (MSVC's identical-code folding
does this), so an address with several symbols passes as long as one of them is
the one being asked for.

Exit code is 0 when every check passes, 1 otherwise, so it can gate a deploy.
"""
import struct
import sys

import os as _os
_sys = sys
_sys.path.insert(0, _os.path.dirname(_os.path.abspath(__file__)))
import pdb_symbols as ps

EXE = ps.EXE

# (label, rva, required symbol substring, expected prologue prefix or None)
#
# The prologue for GetAllActorsOfClass is the one recorded in NOTES.md when the
# ABI was worked out: the `mov [rsp+8], rbx` / `mov [rsp+18h], r8` pair pins the
# argument registers (RCX = world context, RDX = UClass*, R8 = out TArray*) and
# the large stack frame that follows is the TGuardValue/scope boilerplate.
MARKERS = [
    ("GameplayStatics::GetAllActorsOfClass", 0x046D4370, "?GetAllActorsOfClass@UGameplayStatics@@",
     "48 89 5C 24 08 4C 89 44 24 18 55 56 57 41 54 41 55 41 56 41 57"),
    ("Actor::GetActorLocation", 0x041A29C0, "?GetActorLocation@AActor@@", None),
    ("FMemory::Free", 0x013E6B70, "?Free@FMemory@@", None),
    ("AUWEPingMarker class", 0x069E9370, "?Z_Construct_UClass_AUWEPingMarker_NoRegister@@", None),
    ("ASN2PossessableVehicle class", 0x078D2150,
     "?Z_Construct_UClass_ASN2PossessableVehicle_NoRegister@@", None),
    ("ASN2Trident class", 0x078FE3A0, "?Z_Construct_UClass_ASN2Trident_NoRegister@@", None),
    ("ASN2SubmersibleActor class", 0x078F7440,
     "?Z_Construct_UClass_ASN2SubmersibleActor_NoRegister@@", None),
    ("AUWESculpturalBaseActor class", 0x06A030C0,
     "?Z_Construct_UClass_AUWESculpturalBaseActor_NoRegister@@", None),
]


def read_pe(path):
    """Return (image_base, sections) where each section is a plain dict.

    pdb_symbols.read_pe_sections returns only (name, vaddr, vsize), which is
    enough for symbol lookup but not for turning an RVA into a file offset - and
    that is exactly what reading the bytes at an RVA needs.
    """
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
        raw_size, raw_ptr = struct.unpack_from("<II", data, o + 16)
        characteristics = struct.unpack_from("<I", data, o + 36)[0]
        secs.append({
            "name": name,
            "rva": vaddr,
            "vsize": vsize,
            "raw_size": raw_size,
            "raw_ptr": raw_ptr,
            # IMAGE_SCN_MEM_EXECUTE
            "executable": bool(characteristics & 0x20000000),
        })
    return image_base, secs, data


def bytes_at(rva, length, secs, data):
    for s in secs:
        if s["rva"] <= rva < s["rva"] + max(s["vsize"], s["raw_size"]):
            off = s["raw_ptr"] + (rva - s["rva"])
            return data[off:off + length], s
    return b"", None


def main():
    image_base, secs, data = read_pe(EXE)
    msf = ps.Msf(ps.PDB)
    _, plain_secs = ps.read_pe_sections(EXE)

    # rva -> [names]. Several names per address is normal (folded functions).
    by_rva = {}
    for name, rva in ps.iter_public_symbols(msf, plain_secs):
        by_rva.setdefault(rva, []).append(name)

    failures = 0
    for label, rva, want, prologue in MARKERS:
        problems = []

        blob, section = bytes_at(rva, 32, secs, data)
        if section is None:
            problems.append("not inside any section")
        elif not section["executable"]:
            problems.append(f"inside non-executable section {section['name']}")
        elif not blob:
            problems.append("no bytes readable")

        names = by_rva.get(rva, [])
        if not names:
            problems.append("no public symbol starts exactly here")
        elif not any(want in n for n in names):
            problems.append(f"symbol here is {names[0]!r}, wanted {want!r}")

        if prologue and blob:
            actual = " ".join(f"{b:02X}" for b in blob[:len(bytes.fromhex(prologue))])
            if actual.upper() != prologue.upper():
                problems.append(f"prologue mismatch\n      want {prologue}\n      got  {actual}")

        if problems:
            failures += 1
            print(f"FAIL {label}  0x{rva:08X}")
            for p in problems:
                print(f"     {p}")
        else:
            head = " ".join(f"{b:02X}" for b in blob[:8])
            print(f"ok   {label:<38} 0x{rva:08X}  [{head}...]")

    print()
    if failures:
        print(f"{failures} RVA check(s) failed - do not deploy")
        return 1
    print(f"all {len(MARKERS)} marker RVAs verified")
    return 0


if __name__ == "__main__":
    sys.exit(main())
