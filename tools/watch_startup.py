"""Follow sn2minimap.log across a game restart.

The mod opens its log with "w", so every launch truncates the file and the
offset has to snap back to zero - a plain `tail -f` would lock onto the stale
inode and then sit silent forever. Polling the size and resetting on shrink
handles that, and also survives the file being deleted and recreated.

Prints every new line, and additionally echoes the ones that matter for a
launch diagnosis so they are not lost in the per-frame marker scan spam.
"""

import os
import sys
import time

LOG = os.path.join(
    r"d:\steam\steamapps\common\Subnautica2\Subnautica2\Binaries\Win64",
    "sn2minimap.log",
)

KEY = (
    "SN2 Minimap starting",
    "module base",
    "settings",
    "startup complete",
    "gave up",
    "init failed",
    "markers disabled",
    "not the game executable",
    "marker scan #",
)


def main():
    deadline = time.time() + 15 * 60
    offset = 0
    seen_scan_1 = False
    print(f"watching {LOG}", flush=True)
    while time.time() < deadline:
        try:
            size = os.path.getsize(LOG)
        except OSError:
            time.sleep(0.3)
            continue

        if size < offset:
            # Truncated: the game just started and reopened the log.
            print("--- log truncated: new game run ---", flush=True)
            offset = 0
            seen_scan_1 = False

        if size == offset:
            time.sleep(0.3)
            continue

        try:
            with open(LOG, "r", encoding="utf-8", errors="replace") as fh:
                fh.seek(offset)
                chunk = fh.read()
                offset = fh.tell()
        except OSError:
            time.sleep(0.3)
            continue

        for line in chunk.splitlines():
            if not any(k in line for k in KEY):
                continue
            # Marker scans run at ~2 Hz; one sample every 200 is plenty to see
            # the counts evolve without burying the startup lines.
            if "marker scan #" in line:
                try:
                    n = int(line.split("marker scan #")[1].split(":")[0])
                except (IndexError, ValueError):
                    n = 0
                if seen_scan_1 and n % 200 != 0:
                    continue
                seen_scan_1 = True
            print(line.rstrip(), flush=True)

        time.sleep(0.3)


if __name__ == "__main__":
    sys.exit(main())
