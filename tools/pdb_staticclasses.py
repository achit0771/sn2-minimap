"""Resolve the "get this class's UClass*" function for each marker class.

Each marker layer is "give me every live actor of class X".  The only thing that
needs to be known per class is its UClass*, which `GetAllActorsOfClass` takes as
its TSubclassOf argument.

The obvious symbol to look for is `?StaticClass@A<Class>@@SAPEAVUClass@@XZ`, and
that is what the first version of this tool searched for - and it resolved to
nothing for all 21 classes.  `StaticClass` is declared inline in the generated
headers, so it is *not* emitted as a public symbol.  What every UClass does have
is the code-generated constructor accessor:

    ?Z_Construct_UClass_AUWEPingMarker_NoRegister@@YAPEAVUClass@@XZ

which returns the UClass*, constructing it on first call, and is exported once
per class.  `_NoRegister` matters: the variant without the suffix registers the
class with the object system, which is not something a mod should be doing.

Either way this is a *function*: calling it returns the UClass*, dereferencing
its address would read the function's first bytes.  The marker layer calls it
once at init and caches the pointer.

Usage:
    python tools/pdb_staticclasses.py                  # default marker set
    python tools/pdb_staticclasses.py AUWEPingMarker   # specific classes
    python tools/pdb_staticclasses.py --scan '*'       # every A* class
"""
import os
import sys

HERE = os.path.dirname(os.path.abspath(__file__))
sys.path.insert(0, HERE)

import gen_offsets as G  # noqa: E402  (Msf, read_pe_sections, iter_public_symbols)

# The classes the marker layer asks for.  Every one of these was confirmed to
# exist in the shipped PDB's type stream first (see tools/pdb_members.py --list);
# this list is only about which of them are worth drawing.
DEFAULT = [
    # beacons / pings the player places
    "AUWEPingMarker",
    # lifepod: the manager is the only lifepod actor class in this build
    "ASN2LifepodManager",
    # vehicles
    "ASN2Tadpole",
    "ASN2TadpoleChassis",
    "ASN2Submersible",
    "ASN2Submarine",
    "ASN2Trident",
    # base modules - one per built piece, aggregated by distance at draw time
    "ASN2BaseScannerStation",
    "ASN2Fabricator",
    "ASN2Bioreactor",
    "ASN2BioBed",
    "ASN2Locker",
    "ASN2ProcessorStation",
    "ASN2Refinery",
    "ASN2MetalFarm",
    "ASN2PowerCell",
    "ASN2BoxOfHolding",
    "ASN2ComputerCore",
    "ASN2CoralDome",
    "ASN2SolarPanelBase",
    "AUWESculpturalBaseActor",
]

PREFIX = "?Z_Construct_UClass_"
# Two spellings exist, and not every class has both. `_NoRegister` is preferred
# because it only constructs the UClass; the bare one additionally registers the
# class with the object system on first call. For classes the game already
# loaded that path early-outs, but the safer spelling exists for most classes
# and there is no reason not to take it when it is there.
SUFFIXES = ("_NoRegister@@YAPEAVUClass@@XZ", "@@YAPEAVUClass@@XZ")


def decorated(cls):
    return [PREFIX + cls + s for s in SUFFIXES]


def scan(msf, secs, wanted, prefixes):
    """Return {class name: rva} for every UClass accessor we care about."""
    # decorated name -> (class, preference rank); rank 0 is the preferred
    # spelling, so a class that has both keeps the safer one regardless of the
    # order the symbol stream happens to emit them in.
    exact = {}
    for c in wanted:
        for rank, name in enumerate(decorated(c)):
            exact[name] = (c, rank)

    found = {}
    rank_of = {}
    for name, rva in G.iter_public_symbols(msf, secs):
        if not name.startswith(PREFIX):
            continue
        rest = name[len(PREFIX):]
        suffix = next((s for s in SUFFIXES if rest.endswith(s)), None)
        if suffix is None:
            continue
        cls = rest[: -len(suffix)]
        if exact:
            hit = exact.get(name)
            if hit is None:
                continue
            cls, rank = hit
            if cls in found and rank_of[cls] <= rank:
                continue
        else:
            if not any(cls.startswith(p) for p in prefixes):
                continue
            rank = SUFFIXES.index(suffix)
            if cls in found:
                continue
        found[cls] = rva
        rank_of[cls] = rank
    return found


def main(argv):
    msf = G.Msf(G.PDB)
    secs = G.read_pe_sections(G.EXE)

    scan_all = "--scan" in argv
    if scan_all:
        i = argv.index("--scan")
        raw = argv[i + 1] if i + 1 < len(argv) else "*"
        prefixes = [p for p in raw.split(",") if p]
        if prefixes == ["*"]:
            prefixes = ["SN2", "UWE"]
        wanted = []
    else:
        prefixes = []
        wanted = [a for a in argv[1:] if not a.startswith("-")] or DEFAULT

    found = scan(msf, secs, wanted, prefixes)

    for cls in wanted:
        rva = found.get(cls)
        print("%-28s %s" % (cls, ("0x%08X" % rva) if rva else "MISSING"))
    if scan_all:
        for cls in sorted(found):
            print("%-44s 0x%08X" % (cls, found[cls]))
        print("-- %d classes --" % len(found))

    missing = [c for c in wanted if c not in found]
    for cls in missing:
        print("missing: %s" % cls, file=sys.stderr)
    return 1 if missing else 0


if __name__ == "__main__":
    sys.exit(main(sys.argv))
