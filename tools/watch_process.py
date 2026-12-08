"""Watch the game process and its mod log for a fixed window.

Prints one line per sample: elapsed seconds, whether the process is still
alive, the log size, and the newest log line. A crash shows up as the process
disappearing between two samples, with the last log line right before it.
"""

import os
import subprocess
import sys
import time

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
from gamepaths import game_dir

GAME_DIR = game_dir()
LOG = os.path.join(GAME_DIR, "sn2minimap.log")
PROCESS = "Subnautica2-Win64-Test.exe"


def alive():
    # tasklist truncates image names to 25 characters ("Subnautica2-Win64-Test.ex"),
    # so an IMAGENAME filter never matches the full name. Match on the prefix
    # instead of trusting the filter.
    out = subprocess.run(
        ["tasklist", "/NH"],
        capture_output=True, text=True, errors="replace",
    ).stdout
    return "subnautica2-win64-test" in out.lower()


def log_state():
    try:
        size = os.path.getsize(LOG)
        with open(LOG, "rb") as fh:
            fh.seek(max(0, size - 400))
            tail = fh.read().decode("utf-8", "replace").strip().splitlines()
        return size, (tail[-1] if tail else "")
    except FileNotFoundError:
        return -1, "(no log)"


def main():
    seconds = int(sys.argv[1]) if len(sys.argv) > 1 else 200
    step = 5
    start = time.time()
    last_size = None
    # None means "no sample yet", which is not the same as "was alive and died".
    # Without this the very first sample of a game that was never running would
    # be reported as a crash between two samples.
    was_alive = None
    # The window is measured from the moment the game appears, not from when the
    # watcher was started: the whole point is to watch the play session, and the
    # game may take a minute to come up after the launcher is clicked.
    appeared_at = None
    while True:
        elapsed = time.time() - start
        now_alive = alive()
        size, line = log_state()
        grew = "" if last_size is None or size == last_size else "  (log grew)"
        if now_alive and appeared_at is None:
            appeared_at = time.time()
            print("[%6.1fs] game process appeared, watching for %ds" % (elapsed, seconds),
                  flush=True)
        print("[%6.1fs] alive=%s log=%d%s  %s" % (elapsed, now_alive, size, grew, line),
              flush=True)
        last_size = size
        if was_alive is None and not now_alive:
            print("[%6.1fs] the game is not running yet - waiting for it to start"
                  % elapsed, flush=True)
        elif not now_alive and was_alive:
            print("[%6.1fs] PROCESS GONE - it died between the previous sample and this one"
                  % elapsed, flush=True)
            print("last log line: %s" % line, flush=True)
            return 1
        was_alive = now_alive
        if appeared_at is not None and time.time() - appeared_at >= seconds:
            state = "process still alive" if now_alive else "process died at the end"
            print("[%6.1fs] window complete, %s" % (elapsed, state), flush=True)
            return 0 if now_alive else 1
        time.sleep(step)


if __name__ == "__main__":
    sys.exit(main())
