"""Follow the loader log and the mod log across a game restart.

Two files now, because the loader owns the entry point:

  logs/loader.log                    - written by SN2Loader before any plugin
                                       runs, so it is the only evidence that
                                       the loader was in the process at all.
  mods/sn2-minimap/sn2minimap.log    - written by the mod, opened with "w".

That split is the point: an empty loader.log next to a non-empty mod log means
the log came from somewhere else (a stale build, another DLL), which is exactly
the confusion that cost an hour earlier. This watches both so the launch can be
diagnosed from one screen.

The mod truncates on open, so a plain tail -f would lock onto the dead inode and
go silent. Polling size and snapping back on shrink handles truncation, deletion
and recreation.
"""

import os
import sys
import time

GAME = r"d:\steam\steamapps\common\Subnautica2\Subnautica2\Binaries\Win64"

FILES = [
    # (label, path, keys that survive the noise)
    (
        "LOADER",
        os.path.join(GAME, "logs", "loader.log"),
        # Deliberately not "load": every line carries the "[loader]" tag, so it
        # matched everything and the filter stopped filtering.
        (
            "plugin scan",
            "plugin(s)",
            "loading from",
            "skip",
            "refus",
            "failed",
            "rejected",
            "WARN",
            "ERROR",
            "overlay:",
            "GWorld changed",
            "player pawn",
            "marker scan #",
        ),
    ),
    (
        "MOD",
        os.path.join(GAME, "mods", "sn2-minimap", "sn2minimap.log"),
        (
            "SN2 Minimap starting",
            "module base",
            "settings",
            "startup complete",
            "gave up",
            "init failed",
            "markers disabled",
            "not the game executable",
            "marker scan #",
        ),
    ),
]


def main():
    deadline = time.time() + 15 * 60
    state = {label: {"offset": 0, "scan1": False} for label, _, _ in FILES}

    for label, path, _ in FILES:
        print(f"watching [{label}] {path}", flush=True)

    while time.time() < deadline:
        moved = False
        for label, path, keys in FILES:
            st = state[label]
            try:
                size = os.path.getsize(path)
            except OSError:
                continue

            if size < st["offset"]:
                print(f"--- [{label}] truncated: new game run ---", flush=True)
                st["offset"] = 0
                st["scan1"] = False

            if size == st["offset"]:
                continue

            try:
                with open(path, "r", encoding="utf-8", errors="replace") as fh:
                    fh.seek(st["offset"])
                    chunk = fh.read()
                    st["offset"] = fh.tell()
            except OSError:
                continue

            for line in chunk.splitlines():
                if not any(k in line for k in keys):
                    continue
                # Marker scans run at ~2 Hz; every 200th sample shows the counts
                # evolving without burying the startup lines.
                if "marker scan #" in line:
                    try:
                        n = int(line.split("marker scan #")[1].split(":")[0])
                    except (IndexError, ValueError):
                        n = 0
                    if st["scan1"] and n % 200 != 0:
                        continue
                    st["scan1"] = True
                print(f"[{label}] {line.rstrip()}", flush=True)
                moved = True

        if not moved:
            time.sleep(0.3)

    return 0


if __name__ == "__main__":
    sys.exit(main())
