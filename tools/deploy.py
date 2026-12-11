"""Copy the built plugin into the game's mods/ directory.

    python tools/deploy.py
    python tools/deploy.py --build build
    python tools/deploy.py --game-dir <Binaries/Win64>

The mod is an SN2Loader plugin now, not a DLL proxy. That changes where things
go: there is no tbs.dll next to the exe any more, and the loader owns the
dwmapi.dll slot itself. A plugin is two files in its own directory:

    mods/sn2-minimap/mod.json
    mods/sn2-minimap/sn2-minimap.dll

Both are copied, because a stale mod.json next to a fresh DLL is a version skew
the loader will not report: it reads `version` from the manifest and the code
from the DLL, and nothing compares them.

Refuses to run while the game is up. The loader keeps the plugin DLL mapped, so
the copy either fails outright or - worse - succeeds by truncating a file that is
still mapped, which crashes the game on its next page fault rather than at the
copy.
"""

import argparse
import os
import shutil
import sys

HERE = os.path.dirname(os.path.abspath(__file__))
ROOT = os.path.dirname(HERE)
sys.path.insert(0, HERE)
from gamepaths import game_dir  # noqa: E402

MOD_ID = "sn2-minimap"
DLL_NAME = "sn2-minimap.dll"
MANIFEST = "mod.json"
# The baked wiki map. Not optional: without it the big map has no basemap and
# draws an empty rectangle, so a deploy that forgets it produces a build that
# looks broken in exactly one feature.
ASSET = os.path.join("assets", "sn2map.bin")


def find_build(explicit):
    if explicit:
        probes = [os.path.join(ROOT, explicit)]
    else:
        probes = sorted(
            (os.path.join(ROOT, name) for name in os.listdir(ROOT)
             if name.startswith("build") and os.path.isdir(os.path.join(ROOT, name))),
            key=os.path.getmtime, reverse=True)
    for directory in probes:
        candidate = os.path.join(directory, DLL_NAME)
        if os.path.isfile(candidate):
            return directory
    return None


def game_running():
    """True if the game process exists.

    tasklist rather than a psutil import: this has to work on a bare interpreter,
    and the name is exact enough that a false positive means the game really is
    up.
    """
    import subprocess
    try:
        out = subprocess.run(
            ["tasklist", "/FI", "IMAGENAME eq Subnautica2-Win64-Test.exe", "/NH"],
            capture_output=True, text=True, timeout=15)
    except (OSError, subprocess.SubprocessError):
        return False
    return "Subnautica2-Win64-Test.exe" in (out.stdout or "")


def main():
    parser = argparse.ArgumentParser()
    parser.add_argument("--build", default=None)
    parser.add_argument("--game-dir", default=None)
    parser.add_argument("--force", action="store_true",
                        help="copy even if the game process is running")
    args = parser.parse_args()

    if game_running() and not args.force:
        print("the game is still running; close it first", file=sys.stderr)
        return 1

    try:
        target = args.game_dir or game_dir()
    except RuntimeError as exc:
        print(exc, file=sys.stderr)
        return 1

    build = find_build(args.build)
    if build is None:
        print("plugin DLL not found; build it first", file=sys.stderr)
        return 1

    manifest = os.path.join(ROOT, MANIFEST)
    if not os.path.isfile(manifest):
        print("%s is missing from the repository root" % MANIFEST, file=sys.stderr)
        return 1

    destination = os.path.join(target, "mods", MOD_ID)
    os.makedirs(destination, exist_ok=True)

    sources = [manifest, os.path.join(build, DLL_NAME)]
    asset = os.path.join(ROOT, ASSET)
    if not os.path.isfile(asset):
        # A warning rather than a refusal: the disc and every live feature work
        # without it, and refusing to deploy would block a build that can still be
        # tested. The message says which feature is missing.
        print("warning: %s not found; the big map will have no basemap "
              "(run tools/bake_map.py)" % ASSET, file=sys.stderr)
    else:
        sources.append(asset)

    for source in sources:
        shutil.copy2(source, os.path.join(destination, os.path.basename(source)))

    # The mod keeps its own log beside the settings file it writes. Removing it
    # here makes the next run's log start at line one; leaving it behind has
    # twice made a stale line look like the current build's output.
    for stale in ("sn2minimap.log",):
        path = os.path.join(destination, stale)
        if os.path.isfile(path):
            os.remove(path)

    print("deployed to %s" % destination)
    print("  %s" % DLL_NAME)
    print("  %s" % MANIFEST)
    if os.path.isfile(asset):
        print("  %s" % os.path.basename(ASSET))
    return 0


if __name__ == "__main__":
    sys.exit(main())
