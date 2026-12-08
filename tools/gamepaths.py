"""Locate the Subnautica 2 installation without hardcoding a drive letter.

Every tool that needs the game's exe or PDB goes through here. Resolution
order, first hit wins:

  1. $SN2_DIR                -- the Binaries/Win64 directory itself
  2. $SN2_GAME_DIR           -- the install root (the one holding version.json)
  3. Steam library discovery -- every library on every drive, via
                                libraryfolders.vdf + appmanifest_1962700.acf

Both variables may point at any level of the tree: this module walks up and
down from whatever it is given until it finds Subnautica2-Win64-Test.exe.

If nothing is found, game_dir() raises with the paths it tried, so a failed
run says what to set rather than dying on a FileNotFoundError somewhere deep.
"""

import os
import re
import sys

APP_ID = "1962700"
EXE_NAME = "Subnautica2-Win64-Test.exe"
PDB_NAME = "Subnautica2-Win64-Test.pdb"
BIN_REL = os.path.join("Subnautica2", "Binaries", "Win64")

_HERE = os.path.dirname(os.path.abspath(__file__))
_PROJECT_ROOT = os.path.dirname(_HERE)


def _steam_roots():
    """Registry-declared Steam install, plus the usual defaults."""
    roots = []
    try:
        import winreg

        for hive, key in (
            (winreg.HKEY_CURRENT_USER, r"Software\Valve\Steam"),
            (winreg.HKEY_LOCAL_MACHINE, r"SOFTWARE\WOW6432Node\Valve\Steam"),
            (winreg.HKEY_LOCAL_MACHINE, r"SOFTWARE\Valve\Steam"),
        ):
            for value in ("SteamPath", "InstallPath"):
                try:
                    with winreg.OpenKey(hive, key) as k:
                        path = winreg.QueryValueEx(k, value)[0]
                        if path:
                            roots.append(os.path.normpath(path))
                except OSError:
                    pass
    except ImportError:
        pass

    for drive in "CDEFGH":
        roots.append(rf"{drive}:\Steam")
        roots.append(rf"{drive}:\Program Files (x86)\Steam")

    seen, out = set(), []
    for r in roots:
        low = r.lower()
        if low not in seen and os.path.isdir(r):
            seen.add(low)
            out.append(r)
    return out


def _library_folders(steam_root):
    """All library roots listed in libraryfolders.vdf, steam_root first."""
    libs = [steam_root]
    vdf = os.path.join(steam_root, "steamapps", "libraryfolders.vdf")
    try:
        with open(vdf, "r", encoding="utf-8", errors="replace") as f:
            text = f.read()
    except OSError:
        return libs

    # The vdf nests libraries as "path"  "D:\\SteamLibrary".
    for m in re.finditer(r'"path"\s+"([^"]+)"', text):
        p = m.group(1).replace("\\\\", "\\")
        if os.path.isdir(p) and p.lower() not in {x.lower() for x in libs}:
            libs.append(p)
    return libs


def _candidates():
    """Yield plausible Binaries/Win64 directories, cheapest first."""
    for var in ("SN2_DIR", "SN2_GAME_DIR"):
        raw = os.environ.get(var)
        if not raw:
            continue
        raw = os.path.expandvars(os.path.expanduser(raw))
        yield from _expand(raw)

    for steam in _steam_roots():
        for lib in _library_folders(steam):
            yield os.path.join(lib, "steamapps", "common", "Subnautica2", BIN_REL)
            yield os.path.join(lib, "steamapps", "common", "Subnautica2")


def _expand(path):
    """Turn any path inside the install into the Binaries/Win64 directory."""
    path = os.path.abspath(path)
    # Direct hit.
    yield path
    # User pointed at the exe, the PDB, or the Win64 dir.
    if os.path.isfile(path):
        yield os.path.dirname(path)
    # Walk up: /Subnautica2/Subnautica2/Binaries/Win64 from the root.
    for _ in range(6):
        yield os.path.join(path, BIN_REL)
        yield path
        parent = os.path.dirname(path)
        if parent == path:
            break
        path = parent


def game_dir():
    """Absolute path to the directory holding the game exe and PDB.

    Raises RuntimeError listing what was tried when the install is missing.
    """
    tried = []
    for cand in _candidates():
        if not cand:
            continue
        cand = os.path.normpath(cand)
        if cand in tried:
            continue
        tried.append(cand)
        if os.path.isfile(os.path.join(cand, EXE_NAME)):
            return cand

    shown = "\n  ".join(tried[:12])
    raise RuntimeError(
        "Subnautica 2 install not found.\n"
        "Set SN2_GAME_DIR to the install root, e.g.\n"
        r'  set SN2_GAME_DIR=C:\Program Files (x86)\Steam\steamapps\common\Subnautica2'
        "\n(or SN2_DIR to the Binaries\\Win64 folder).\n"
        f"Looked in:\n  {shown}"
    )


def exe_path():
    return os.path.join(game_dir(), EXE_NAME)


def pdb_path():
    return os.path.join(game_dir(), PDB_NAME)


if __name__ == "__main__":
    try:
        d = game_dir()
    except RuntimeError as e:
        print(e, file=sys.stderr)
        raise SystemExit(1)
    print(f"game dir : {d}")
    print(f"exe      : {exe_path()}  ({'found' if os.path.isfile(exe_path()) else 'MISSING'})")
    print(f"pdb      : {pdb_path()}  ({'found' if os.path.isfile(pdb_path()) else 'MISSING'})")
