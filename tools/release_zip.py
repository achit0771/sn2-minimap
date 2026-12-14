"""Build the release zip: mod.json + sn2-minimap.dll + sn2map.bin + README.md, flat at the root.

The version comes from mod.json, so there is one place to bump it.

    python tools/release_zip.py            -> build/sn2-minimap-<version>.zip
"""
import json
import os
import sys
import zipfile

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))

# (source path relative to ROOT, name inside the zip). Flat: the archive unpacks
# straight into mods/sn2-minimap/ with no wrapper directory.
FILES = [
    ("mod.json", "mod.json"),
    (os.path.join("build", "sn2-minimap.dll"), "sn2-minimap.dll"),
    (os.path.join("assets", "sn2map.bin"), "sn2map.bin"),
    ("README.md", "README.md"),
]


def main() -> int:
    with open(os.path.join(ROOT, "mod.json"), encoding="utf-8") as f:
        version = json.load(f)["version"]

    out = os.path.join(ROOT, "build", "sn2-minimap-%s.zip" % version)
    for src, _ in FILES:
        path = os.path.join(ROOT, src)
        if not os.path.isfile(path):
            print("missing %s (build first?)" % src, file=sys.stderr)
            return 1

    with zipfile.ZipFile(out, "w", zipfile.ZIP_DEFLATED) as z:
        for src, name in FILES:
            z.write(os.path.join(ROOT, src), name)

    with zipfile.ZipFile(out) as z:
        for info in z.infolist():
            print("%-20s %9d" % (info.filename, info.file_size))
    print("%s (%d bytes)" % (os.path.relpath(out, ROOT), os.path.getsize(out)))
    return 0


if __name__ == "__main__":
    sys.exit(main())
