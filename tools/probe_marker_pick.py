"""Decide which actor classes should become disc markers, from live data.

The marker layer used to ask the engine for five UClasses; none of them has an
instance in the shipped build, so the disc stayed empty. The replacement walks
the level's actor array and classifies by class *name*. This script prints, for
every class that looks like a beacon / base / vehicle / POI, the number of
instances and the world positions, so the classification rules can be written
against what is actually there instead of against what the PDB suggests.

Read-only, ReadProcessMemory only.
"""

import ctypes
import math
import sys
from collections import Counter, defaultdict
from ctypes import wintypes

from probe_live_classes import (
    OFF_LEVEL_ACTORS,
    OFF_OBJECT_CLASS,
    OFF_WORLD_LEVELS,
    PROCESS_QUERY_INFORMATION,
    PROCESS_VM_READ,
    RVA_GWORLD,
    NameResolver,
    kernel32,
    find_pid,
    modules,
    object_name,
    pick_target,
    read,
    u64,
)

from probe_live_classes import (
    OFF_LEVEL_ACTORS,
    OFF_OBJECT_CLASS,
    OFF_WORLD_LEVELS,
    RVA_GWORLD,
    NameResolver,
    find_pid,
    modules,
    object_name,
    pick_target,
    read,
    u64,
)

OFF_ACTOR_ROOT = 0x01C0
OFF_ROOT_TRANSLATION = 0x0220

KEYWORDS = (
    "Beacon", "Signal", "Scannable", "Base", "Hatch", "Lifepod", "EscapePod",
    "Vehicle", "Tadpole", "Trident", "Submersible", "Wreck", "POI", "PlayerStart",
    "Sign", "Fragment", "Databox", "Supply", "Cache", "Pod", "Camp", "Wreckage",
)


def vec3(handle, address):
    raw = read(handle, address, 24)
    if raw is None:
        return None
    return (
        int.from_bytes(raw[0:8], "little", signed=True),
        int.from_bytes(raw[8:16], "little", signed=True),
        int.from_bytes(raw[16:24], "little", signed=True),
    )


def doubles(handle, address):
    raw = read(handle, address, 24)
    if raw is None:
        return None
    return (
        ctypes.c_double.from_buffer_copy(raw[0:8]).value,
        ctypes.c_double.from_buffer_copy(raw[8:16]).value,
        ctypes.c_double.from_buffer_copy(raw[16:24]).value,
    )


def actor_position(handle, actor):
    root = u64(handle, actor + OFF_ACTOR_ROOT)
    if not root:
        return None
    pos = doubles(handle, root + OFF_ROOT_TRANSLATION)
    if pos is None:
        return None
    if not all(abs(v) < 1e9 for v in pos):
        return None
    return pos


def actor_class(handle, resolve, actor):
    cls = u64(handle, actor + OFF_OBJECT_CLASS)
    if not cls:
        return "?"
    return object_name(handle, resolve, cls)


def actors_of_world(handle, world):
    out = []
    levels_ptr = u64(handle, world + OFF_WORLD_LEVELS)
    num = ctypes.c_int32.from_buffer_copy(read(handle, world + OFF_WORLD_LEVELS + 8, 4)).value
    if not levels_ptr or not (0 < num < 2000):
        return out
    for i in range(num):
        level = u64(handle, levels_ptr + i * 8)
        if not level:
            continue
        arr = u64(handle, level + OFF_LEVEL_ACTORS)
        count = ctypes.c_int32.from_buffer_copy(
            read(handle, level + OFF_LEVEL_ACTORS + 8, 4)
        ).value
        if not arr or not (0 < count < 200000):
            continue
        for j in range(count):
            actor = u64(handle, arr + j * 8)
            if actor:
                out.append(actor)
    return out


def main():
    pid, base, mods = pick_target()
    if not pid:
        print("game process with tbs.dll not found")
        return 1
    handle = kernel32.OpenProcess(PROCESS_VM_READ | PROCESS_QUERY_INFORMATION, False, pid)
    if not handle:
        print(f"OpenProcess failed: {ctypes.get_last_error()}")
        return 1
    print(f"pid={pid} base=0x{base:x}")

    world = u64(handle, base + RVA_GWORLD)
    if not world:
        print("GWorld null")
        return 1
    print(f"GWorld=0x{world:x}")

    resolve = NameResolver(handle, base)
    actors = actors_of_world(handle, world)
    print(f"actors: {len(actors)}")

    by_class = defaultdict(list)
    for actor in actors:
        cls = actor_class(handle, resolve, actor)
        by_class[cls].append(actor)

    interesting = {
        cls: members
        for cls, members in by_class.items()
        if any(k.lower() in cls.lower() for k in KEYWORDS)
    }
    print(f"interesting classes: {len(interesting)}")

    for cls in sorted(interesting, key=lambda c: -len(interesting[c])):
        members = interesting[cls]
        positions = [p for p in (actor_position(handle, a) for a in members) if p]
        print(f"\n=== {cls}  n={len(members)} positioned={len(positions)}")
        for pos in positions[:6]:
            print(f"    ({pos[0]:10.1f}, {pos[1]:10.1f}, {pos[2]:9.1f})")
        if len(positions) > 6:
            xs = [p[0] for p in positions]
            ys = [p[1] for p in positions]
            print(f"    span x={max(xs)-min(xs):.0f} y={max(ys)-min(ys):.0f}")

    return 0


if __name__ == "__main__":
    sys.exit(main())
