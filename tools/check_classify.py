"""Apply src/game/markers.cpp's classifyClassName() rules to the live class census.

The C++ rule table is the source of truth; this mirrors it so a rule change can be
checked against the 356 classes actually present in the world before rebuilding
and relaunching the game.

Usage:
    python tools/check_classify.py [classes.txt]
"""
import sys

VEHICLE = ("tadpole", "trident", "submersible", "vehicle")
BASE = ("basemodule", "baseroom", "basehatch", "basecorridor")
BEACON = ("beacon", "signal")
POI = ("wreck", "poi_", "lifepod")
LIFEPOD_FURNITURE = ("locker", "lighting", "fabricator", "terminal", "biobed", "wall")

# Merge radius per clustered kind, mirroring kClusterCm / kVehicleClusterCm.
CLUSTER_CM = 4000.0        # base modules, wreck interior pieces
VEHICLE_CLUSTER_CM = 1000.0  # hull + its docked chassis


def has(name, needles):
    return any(n in name for n in needles)


def classify(name):
    """-> (kind, cluster_cm) or (None, None). cluster_cm > 0 means "merge"."""
    lower = name.lower()
    if "playerstart" in lower or "manager" in lower:
        return None, None
    if has(lower, VEHICLE):
        if "fragment" in lower:
            return None, None
        return "VEHICLE", VEHICLE_CLUSTER_CM
    if has(lower, BASE):
        if "scannable" in lower:
            return None, None
        return "BASE", CLUSTER_CM
    if has(lower, BEACON):
        return "BEACON", 0.0
    if has(lower, POI):
        if "wreck" in lower:
            return "BEACON", CLUSTER_CM
        if "lifepod" in lower and has(lower, LIFEPOD_FURNITURE):
            return None, None
        return "BEACON", 0.0
    return None, None


def main():
    path = sys.argv[1] if len(sys.argv) > 1 else "tools/_all_classes.txt"
    hits = {"VEHICLE": [], "BASE": [], "BEACON": [], None: []}
    with open(path, encoding="utf-8", errors="replace") as f:
        for line in f:
            parts = line.split()
            if len(parts) < 2:
                continue
            count, name = int(parts[0]), parts[1]
            kind, cluster = classify(name)
            hits[kind].append((count, name, cluster))

    for kind in ("VEHICLE", "BASE", "BEACON"):
        rows = hits[kind]
        print(f"\n=== {kind}: {len(rows)} classes, {sum(c for c, _, _ in rows)} actors ===")
        for count, name, cluster in sorted(rows, reverse=True):
            flag = "  [clustered]" if cluster else ""
            print(f"  {count:6d}  {name}{flag}")

    print(f"\nunclassified: {len(hits[None])} classes")


if __name__ == "__main__":
    main()
