#!/usr/bin/env python3
"""mutate.py - do the tests actually fail when the code is wrong?

A passing test suite proves nothing until it has been seen to fail. This applies
one deliberate bug at a time to a copy of the real source tree, recompiles the
real test binary against it, and reports whether the suite noticed.

Each mutant is a bug a person could plausibly write, not a random bit flip. The
script refuses to run a mutant whose target text is not found exactly once, so a
refactor that moves the code makes this script say SKIPPED rather than quietly
reporting "all detected" against a mutation that never happened - the failure
mode that makes mutation testing untrustworthy.

The whole of src/ is copied per mutant rather than a single file, because some
targets live in headers (the colour conversion, the zoom cycle) and a mutated
copy of a header only takes effect if it shadows the real one on the include
path.

Two mutants that look tempting are deliberately absent, because they do not
change the observable result and a suite cannot honestly be asked to catch them:

  * letting an over-long number parse from its truncated prefix - the leftover
    digits are then rejected by the entry loop as an unexpected token, so the
    file is still refused, one step later;
  * accepting an unterminated string - the scan then runs to the end of the
    buffer and the "unexpected end of file" check refuses the document anyway.
"""
import pathlib
import shutil
import subprocess
import sys

HERE = pathlib.Path(__file__).resolve().parent.parent
SRC = HERE / "src"
TOOLS = HERE / "tools"
WORK = HERE / "build" / "mut"

# (name, suite, file relative to src, original text, mutated text, what the bug is)
#
# suite selects which test binary is compiled against the mutant: "json" for the
# settings reader, "geom" for the disc/zoom math.
MUTANTS = [
    (
        "trailing_text",
        "json",
        "util/json.cpp",
        'if (i < length) return fail(line, "unexpected text after the closing \'}\'");',
        'if (false) return fail(line, "unexpected text after the closing \'}\'");',
        "a file with a second stray object is half-applied instead of refused",
    ),
    (
        "no_line_comments",
        "json",
        "util/json.cpp",
        "if (c == '/' && i + 1 < length && text[i + 1] == '/') {",
        "if (false) {",
        "the mod's own // comments in the template stop parsing",
    ),
    (
        "no_block_comments",
        "json",
        "util/json.cpp",
        "if (c == '/' && i + 1 < length && text[i + 1] == '*') {",
        "if (false) {",
        "/* */ comments stop parsing",
    ),
    (
        "colour_r_b_swap",
        "json",
        "ui/config.h",
        "const uint32_t r = (nibbleOf(digits[0]) << 4) | nibbleOf(digits[1]);",
        "const uint32_t r = (nibbleOf(digits[4]) << 4) | nibbleOf(digits[5]);",
        "R and B swapped: every colour in the overlay is wrong",
    ),
    (
        "colour_alpha_dropped",
        "json",
        "ui/config.h",
        "const uint32_t a = (n == 8) ? ((nibbleOf(digits[6]) << 4) | nibbleOf(digits[7])) : 0xFFu;",
        "const uint32_t a = 0xFFu;",
        "#RRGGBBAA silently loses its alpha, so opacity is always opaque",
    ),
    (
        "no_capacity_check",
        "json",
        "util/json.cpp",
        'if (count_ >= kCapacity) return fail(line, "too many keys");',
        'if (false) return fail(line, "too many keys");',
        "past kCapacity keys it writes out of bounds instead of refusing",
    ),
    (
        "no_colon_check",
        "json",
        "util/json.cpp",
        'if (i >= length || text[i] != \':\') return fail(line, "expected \':\' after a key");',
        "if (false) return fail(line, \"expected ':' after a key\");",
        "a key with no colon is accepted and reads the next token as its value",
    ),
    (
        "null_is_zero",
        "json",
        "util/json.cpp",
        "entry.value.type = JsonType::Missing;",
        "entry.value.type = JsonType::Number;",
        '"key": null reads as 0 instead of "use the default"',
    ),
    (
        "zoom_negative_wrap_lost",
        "geom",
        "ui/config.h",
        "    if (stop < 0) {\n        stop += kZoomStopCount;\n    }",
        "    if (false) {\n        stop += kZoomStopCount;\n    }",
        "cycling backwards lands on index -1 and rangeMetres() reads out of bounds",
    ),
    (
        "zoom_clamps_instead_of_wrapping",
        "geom",
        "ui/config.h",
        "    stop %= kZoomStopCount;",
        "    if (stop >= kZoomStopCount) stop = kZoomStopCount - 1;",
        "N stops at the widest zoom instead of cycling back to the tightest",
    ),
]

SUITES = {
    "json": (TOOLS / "test_json.cpp", "util/json.cpp"),
    "geom": (TOOLS / "test_geom.cpp", None),
}


def build_and_run(source_root, suite, out_exe):
    test_source, extra_source = SUITES[suite]
    compile_cmd = [
        "g++",
        "-std=c++17",
        "-I",
        str(source_root),
        "-O1",
        "-o",
        str(out_exe),
        str(test_source),
    ]
    if extra_source is not None:
        compile_cmd.append(str(source_root / extra_source))

    comp = subprocess.run(compile_cmd, capture_output=True, text=True)
    if comp.returncode != 0:
        return None, comp.stderr
    run = subprocess.run([str(out_exe)], capture_output=True, text=True)
    return run.returncode, run.stdout + run.stderr


def main():
    if WORK.exists():
        shutil.rmtree(WORK)
    WORK.mkdir(parents=True)

    # Baseline first, per suite. If the unmutated tree does not pass, every
    # "detected" below is meaningless.
    for suite in SUITES:
        baseline = WORK / f"baseline_{suite}"
        shutil.copytree(SRC, baseline / "src")
        code, out = build_and_run(baseline / "src", suite, WORK / f"baseline_{suite}.exe")
        if code != 0:
            print(f"BASELINE FAILS for {suite} - cannot trust any result below\n{out}")
            return 2

    detected = 0
    failures = []

    for name, suite, rel, old, new, description in MUTANTS:
        tree = WORK / name
        shutil.copytree(SRC, tree / "src")
        target = tree / "src" / rel
        original = target.read_text(encoding="utf-8")

        occurrences = original.count(old)
        if occurrences != 1:
            failures.append(f"SKIPPED {name}: target text appears {occurrences} times, want 1")
            continue

        target.write_text(original.replace(old, new), encoding="utf-8")

        code, out = build_and_run(tree / "src", suite, WORK / f"{name}.exe")
        if code is None:
            failures.append(f"SKIPPED {name}: mutant does not compile\n{out[-400:]}")
            continue

        if code == 0:
            failures.append(f"UNDETECTED {name} [{suite}]: {description}")
            print(f"UNDETECTED  {name:32s} [{suite}] {description}")
        else:
            detected += 1
            lines = [line for line in out.strip().splitlines() if line.startswith("FAIL")]
            first = lines[0] if lines else "(crashed or exited non-zero without a FAIL line)"
            print(f"detected    {name:32s} [{suite}] {first}")

    print(f"\ndetected={detected} of {len(MUTANTS)}")
    if failures:
        print()
        for line in failures:
            print(line)
        if any(line.startswith("UNDETECTED") for line in failures):
            print("\nThe suite does not cover the bugs above.")
        return 1
    return 0


if __name__ == "__main__":
    sys.exit(main())
