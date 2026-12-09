#!/usr/bin/env python3
"""run_configfile_test.py - run test_configfile.exe in a scratch directory.

The mod derives its settings path from the directory the module lives in, so the
only way to test "what happens on first run" without touching the real game
install is to copy the exe somewhere disposable and run it there.

The scratch directory is created under the system temp folder, the exe is copied
in, the test runs with that as its working directory AND its module directory,
and the whole thing is removed afterwards - including on failure, so a run that
crashes does not leave a partial settings file behind for the next run to find
(it would, and the next run's "first run" assertions would then fail).
"""
import pathlib
import shutil
import subprocess
import sys
import tempfile


def main():
    if len(sys.argv) != 2:
        print("usage: run_configfile_test.py <path-to-test_configfile.exe>")
        return 2

    exe = pathlib.Path(sys.argv[1]).resolve()
    if not exe.is_file():
        print(f"test binary not found: {exe}")
        return 2

    scratch = pathlib.Path(tempfile.mkdtemp(prefix="sn2mm-config-"))
    try:
        target = scratch / exe.name
        shutil.copy2(exe, target)

        # Any similarly-named file left by a previous run is already prevented by
        # using a fresh directory, but be explicit anyway: the first assertion in
        # the test is that no settings file exists yet.
        for stale in scratch.glob("sn2minimap.json"):
            stale.unlink()

        result = subprocess.run([str(target)], cwd=str(scratch), capture_output=True, text=True)
        sys.stdout.write(result.stdout)
        if result.stderr:
            sys.stderr.write(result.stderr)

        # Leave no settings file behind even on success; the temp dir goes too,
        # but being explicit costs nothing and makes a leaked file obvious.
        for produced in scratch.glob("sn2minimap.*"):
            produced.unlink(missing_ok=True)
        return result.returncode
    finally:
        shutil.rmtree(scratch, ignore_errors=True)


if __name__ == "__main__":
    sys.exit(main())
