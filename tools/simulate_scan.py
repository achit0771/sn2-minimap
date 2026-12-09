"""Replay src/game/markers.cpp against live memory, without touching the DLL.

The DLL is locked by the running game, so a rebuild cannot be deployed until the
game is closed. This script runs the *same* algorithm in Python over the same
memory the C++ scanner reads, and prints what the disc would draw. If the numbers
here are right, the ported code is right; the only thing left to prove in-game is
that the DLL loaded and the render path calls it.

Mirrors, line for line:
  classifyClassName()  - the same substring rules, same order, same exclusions
  publish()            - nearest-wins replacement once kMaxMarkers is full
  clustering           - seed-anchored, kind-separated, kClusterCm radius
  culling              - kCullRadiusCm from the player

Read-only, ReadProcessMemory only.

Usage:
    python tools/simulate_scan.py
    python tools/simulate_scan.py --verbose   # list every marker, not just counts
"""

import ctypes
import math
import sys
from collections import Counter

from probe_live_classes import (
    OFF_LEVEL_ACTORS,
    OFF_OBJECT_CLASS,
    OFF_WORLD_LEVELS,
    PROCESS_QUERY_INFORMATION,
    PROCESS_VM_READ,
    RVA_GWORLD,
    NameResolver,
    kernel32,
    object_name,
    pick_target,
    read,
    u64,
)

OFF_ACTOR_ROOT = 0x01C0
OFF_ROOT_TRANSLATION = 0x0220

# Must match src/game/markers.cpp.
K_MAX_MARKERS = 96
K_CULL_RADIUS_CM = 40000.0
K_CLUSTER_CM = 4000.0
K_MAX_CLUSTERS = 48

VEHICLE_KW = ("tadpole", "trident", "submersible", "vehicle")
BASE_KW = ("basemodule", "baseroom", "basehatch", "basecorridor")
BEACON_KW = ("beacon", "signal")
POI_KW = ("wreck", "poi_", "lifepod")
LIFEPOD_FURNITURE = ("locker", "lighting", "fabricator", "terminal", "biobed", "wall")

BEACON, BASE, VEHICLE = 0, 1, 2
KIND_NAME = {BEACON: "beacon", BASE: "base", VEHICLE: "vehicle"}


def classify(name):
    """-> (kind, cluster) or (None, False). Mirrors classifyClassName()."""
    low = name.lower()
    if "playerstart" in low or "manager" in low:
        return None, False
    if any(k in low for k in VEHICLE_KW):
        if "fragment" in low:
            return None, False
        return VEHICLE, False
    if any(k in low for k in BASE_KW):
        if "scannable" in low:
            return None, False
        return BASE, True
    if any(k in low for k in BEACON_KW):
        return BEACON, False
    if any(k in low for k in POI_KW):
        if "wreck" in low:
            return BEACON, True
        if "lifepod" in low and any(k in low for k in LIFEPOD_FURNITURE):
            return None, False
        return BEACON, False
    return None, False


def publish(out, location, distance, kind):
    """Mirrors publish(): append, or replace the furthest once full."""
    if len(out) < K_MAX_MARKERS:
        out.append({"pos": location, "dist": distance, "kind": kind})
        return
    worst = max(range(len(out)), key=lambda i: out[i]["dist"])
    if distance < out[worst]["dist"]:
        out[worst] = {"pos": location, "dist": distance, "kind": kind}


def actor_position(handle, actor):
    root = u64(handle, actor + OFF_ACTOR_ROOT)
    if not root:
        return None
    raw = read(handle, root + OFF_ROOT_TRANSLATION, 24)
    if raw is None:
        return None
    pos = tuple(
        ctypes.c_double.from_buffer_copy(raw[i * 8:(i + 1) * 8]).value for i in range(3)
    )
    # Non-finite or denormal: a component that was never ticked.
    if not all(abs(v) < 1e9 for v in pos):
        return None
    return pos


def actors_of_world(handle, world):
    out = []
    levels_ptr = u64(handle, world + OFF_WORLD_LEVELS)
    num = ctypes.c_int32.from_buffer_copy(read(handle, world + OFF_WORLD_LEVELS + 8, 4)).value
    if not levels_ptr or not (0 < num < 4096):
        return out
    for i in range(num):
        level = u64(handle, levels_ptr + i * 8)
        if not level:
            continue
        arr = u64(handle, level + OFF_LEVEL_ACTORS)
        count = ctypes.c_int32.from_buffer_copy(
            read(handle, level + OFF_LEVEL_ACTORS + 8, 4)
        ).value
        if not arr or not (0 < count < 500000):
            continue
        for j in range(count):
            actor = u64(handle, arr + j * 8)
            if actor:
                out.append(actor)
    return out


def player_position():
    """Read the player position from the mod's own log, in centimetres.

    The mod already prints this every scan, and it reads the pawn through the
    same offsets this script uses for markers - so it is both authoritative and
    independent of the DLL currently loaded. Using it avoids a second, differently
    buggy pawn walk in the simulator.
    """
    import os
    import re

    log = os.path.join(
        os.path.dirname(os.path.abspath(__file__)),
        "..", "..", "..",
    )
    candidates = [
        r"D:\steam\steamapps\common\Subnautica2\Subnautica2\Binaries\Win64\sn2minimap.log",
        os.path.join(log, "sn2minimap.log"),
    ]
    pattern = re.compile(
        r"player raw: X=(-?[\d.]+) Y=(-?[\d.]+) Z=(-?[\d.]+) \(m\)"
    )
    for path in candidates:
        if not os.path.exists(path):
            continue
        with open(path, "r", encoding="utf-8", errors="replace") as f:
            last = None
            for line in f:
                m = pattern.search(line)
                if m:
                    last = m
        if last:
            return tuple(float(last.group(i)) * 100.0 for i in (1, 2, 3))
    return None


def main():
    verbose = "--verbose" in sys.argv
    pid, base, _mods = pick_target()
    if not pid:
        print("game process with tbs.dll not found")
        return 1
    handle = kernel32.OpenProcess(PROCESS_VM_READ | PROCESS_QUERY_INFORMATION, False, pid)
    if not handle:
        print(f"OpenProcess failed: {ctypes.get_last_error()}")
        return 1

    world = u64(handle, base + RVA_GWORLD)
    if not world:
        print("GWorld null")
        return 1

    player = player_position()
    if player is None:
        print("could not read player position from the mod log; culling will be wrong")
        player = (0.0, 0.0, 0.0)
    print(f"pid={pid} base=0x{base:x} world=0x{world:x}")
    print(f"player=({player[0]:.1f}, {player[1]:.1f}, {player[2]:.1f}) cm")

    resolve = NameResolver(handle, base)
    actors = actors_of_world(handle, world)
    print(f"actors={len(actors)}")

    cache = {}
    markers = []
    clusters = []
    raw = Counter()

    for actor in actors:
        cls = u64(handle, actor + OFF_OBJECT_CLASS)
        if not cls:
            continue
        if cls in cache:
            kind, cluster = cache[cls]
        else:
            kind, cluster = classify(object_name(handle, resolve, cls))
            cache[cls] = (kind, cluster)
        if kind is None:
            continue

        pos = actor_position(handle, actor)
        if pos is None:
            continue

        raw[KIND_NAME[kind]] += 1

        dx, dy, dz = (pos[i] - player[i] for i in range(3))
        dist_cm = math.sqrt(dx * dx + dy * dy + dz * dz)
        if dist_cm > K_CULL_RADIUS_CM:
            continue

        if not cluster:
            publish(markers, pos, dist_cm / 100.0, kind)
            continue

        target = None
        best = K_CLUSTER_CM
        for i, c in enumerate(clusters):
            if c["kind"] != kind:
                continue
            d = math.dist(pos, (c["seedX"], c["seedY"], c["seedZ"]))
            if d <= best:
                best = d
                target = i
        if target is None:
            if len(clusters) >= K_MAX_CLUSTERS:
                continue
            clusters.append(
                {"kind": kind, "seedX": pos[0], "seedY": pos[1], "seedZ": pos[2],
                 "sx": 0.0, "sy": 0.0, "sz": 0.0, "n": 0}
            )
            target = len(clusters) - 1
        c = clusters[target]
        c["sx"] += pos[0]
        c["sy"] += pos[1]
        c["sz"] += pos[2]
        c["n"] += 1

    for c in clusters:
        if not c["n"]:
            continue
        centre = (c["sx"] / c["n"], c["sy"] / c["n"], c["sz"] / c["n"])
        d = math.dist(centre, player)
        publish(markers, centre, d / 100.0, c["kind"])

    print(f"\nraw counts: {dict(raw)}")
    print(f"clusters: {len(clusters)}  (bases={sum(1 for c in clusters if c['kind'] == BASE)},"
          f" wrecks={sum(1 for c in clusters if c['kind'] == BEACON)})")
    print(f"markers published: {len(markers)} / {K_MAX_MARKERS}")

    print("\n=== what the disc would draw ===")
    for m in sorted(markers, key=lambda m: m["dist"]):
        if verbose or m["dist"] <= 150:
            print(f"  {KIND_NAME[m['kind']]:8s} {m['dist']:7.1f} m   "
                  f"({m['pos'][0]:10.1f}, {m['pos'][1]:10.1f}, {m['pos'][2]:9.1f})")
    if not markers:
        print("  (nothing - this is the bug)")
        return 1
    return 0


if __name__ == "__main__":
    sys.exit(main())
