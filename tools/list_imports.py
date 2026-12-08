"""List the real import table of the SN2 executable.

We need a DLL we can proxy-hijack (drop a same-named DLL next to the exe and
Windows loads ours first). dwmapi.dll is already taken by SN2LAN, so we need
alternatives.

Prints: imported DLL name, number of imported functions, and whether the DLL
name looks like a good hijack candidate (loaded early, few exports, not
delay-loaded).
"""
import struct
import sys

import os as _os, sys as _sys
_sys.path.insert(0, _os.path.dirname(_os.path.abspath(__file__)))
from gamepaths import exe_path as _exe

EXE = _exe()


def main():
    with open(EXE, "rb") as f:
        data = f.read()

    e_lfanew = struct.unpack_from("<I", data, 0x3C)[0]
    coff = e_lfanew + 4
    n_sections = struct.unpack_from("<H", data, coff + 2)[0]
    opt_size = struct.unpack_from("<H", data, coff + 16)[0]
    opt = coff + 20
    magic = struct.unpack_from("<H", data, opt)[0]
    is64 = magic == 0x20B
    image_base = struct.unpack_from("<Q", data, opt + 24)[0] if is64 else struct.unpack_from("<I", data, opt + 28)[0]

    # data directory 1 = import table, 13 = delay import
    dd_off = opt + (112 if is64 else 96)
    import_rva, import_size = struct.unpack_from("<II", data, dd_off + 8 * 1)
    delay_rva, delay_size = struct.unpack_from("<II", data, dd_off + 8 * 13)

    secs = []
    s = opt + opt_size
    for i in range(n_sections):
        o = s + i * 40
        name = data[o:o + 8].rstrip(b"\0").decode("ascii", "replace")
        vsize, vaddr, rawsize, rawptr = struct.unpack_from("<IIII", data, o + 8)
        secs.append((name, vaddr, vsize, rawptr, rawsize))

    def rva2off(rva):
        for name, vaddr, vsize, rawptr, rawsize in secs:
            if vaddr <= rva < vaddr + max(vsize, rawsize):
                return rawptr + (rva - vaddr)
        return None

    def read_cstr(off):
        end = data.find(b"\0", off)
        return data[off:end].decode("ascii", "replace")

    print(f"image base 0x{image_base:X}  ({'PE32+' if is64 else 'PE32'})")
    print(f"import dir rva=0x{import_rva:X} size={import_size}   delay dir rva=0x{delay_rva:X} size={delay_size}\n")

    print(f"{'DLL':<28} {'#funcs':>7}  {'hijack?':<8} notes")
    print("-" * 78)
    rows = []
    off = rva2off(import_rva)
    while off is not None and off + 20 <= len(data):
        ilt, ts, fc, name_rva, iat = struct.unpack_from("<IIIII", data, off)
        if name_rva == 0:
            break
        dll = read_cstr(rva2off(name_rva))
        # count thunks
        cnt = 0
        t = rva2off(ilt if ilt else iat)
        if t is not None:
            while True:
                v = struct.unpack_from("<Q" if is64 else "<I", data, t)[0]
                if v == 0:
                    break
                cnt += 1
                t += 8 if is64 else 4
        rows.append((dll, cnt))
        off += 20

    # Known-safe proxy candidates and why
    notes = {
        "dwmapi.dll": "TAKEN by SN2LAN already",
        "winmm.dll": "classic hijack target, loaded early",
        "version.dll": "classic hijack target",
        "dbghelp.dll": "loaded early, good candidate",
        "dxgi.dll": "loaded early (DXGI), used by many mods",
        "d3d12.dll": "loaded at device creation",
        "d3d11.dll": "loaded at device creation",
        "bcrypt.dll": "loaded early, few exports",
        "powrprof.dll": "classic hijack target",
        "secur32.dll": "classic hijack target",
        "crypt32.dll": "classic hijack target",
        "userenv.dll": "classic hijack target",
        "netapi32.dll": "classic hijack target",
        "iphlpapi.dll": "classic hijack target",
    }
    for dll, cnt in rows:
        key = dll.lower()
        note = notes.get(key, "")
        if key == "dwmapi.dll":
            verdict = "NO"
        elif note:
            verdict = "YES"
        else:
            verdict = "?"
        print(f"{dll:<28} {cnt:>7}  {verdict:<8} {note}")

    print(f"\ntotal imported DLLs: {len(rows)}")
    return 0


if __name__ == "__main__":
    sys.exit(main())
