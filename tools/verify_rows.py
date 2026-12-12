#!/usr/bin/env python3
"""verify_rows.py - does the map read the raster's rows the way the file stores them?

The companion to verify_basemap.py, which pins the colour channel order. This one
pins the row order: pick the rung the code would pick for the current scale, take
one sample per texel (not per drawn block, so the 8 px blocks cannot bias it),
project the texel's world position to the screen, and read that one pixel. A
correct row order lands on the same palette index; an upside-down one lands on a
different place on the map and, near any coastline, on a different index.

    python tools/verify_rows.py <screenshot> <playerXm> <playerYm> <metresPerPixel>

Exit code 0 means the rows are read as stored.
"""
import ctypes
import struct
import sys
from ctypes import wintypes

from PIL import Image

PANEL = (48, 48, 2512, 1552)
MINX, MINY, MAXX, MAXY = -386840.0, 268460.0, -59160.0, 596140.0


def _decompressor():
    """MSZIP, from cabinet.dll - compressapi.dll does not load on this machine."""
    api = ctypes.WinDLL('cabinet.dll', use_last_error=True)
    api.CreateDecompressor.argtypes = [wintypes.DWORD, ctypes.c_void_p,
                                       ctypes.POINTER(ctypes.c_void_p)]
    api.CreateDecompressor.restype = wintypes.BOOL
    api.Decompress.argtypes = [ctypes.c_void_p, ctypes.c_void_p, ctypes.c_size_t,
                               ctypes.c_void_p, ctypes.c_size_t,
                               ctypes.POINTER(ctypes.c_size_t)]
    api.Decompress.restype = wintypes.BOOL
    api.CloseDecompressor.argtypes = [ctypes.c_void_p]
    return api


def load(path='assets/sn2map.bin'):
    """Return (palette, [(size, pixels), ...]) with every rung decompressed."""
    api = _decompressor()
    with open(path, 'rb') as f:
        data = f.read()
    if data[:4] not in (b'SN2R', b'SN2M'):
        raise SystemExit('%s: not a baked map (magic %r)' % (path, data[:4]))
    offset = 4
    version, mip_count, palette_count = struct.unpack_from('<III', data, offset)
    offset += 12
    if version != 1:
        raise SystemExit('%s: version %d, this reader knows 1' % (path, version))
    palette = [tuple(data[offset + i * 3:offset + i * 3 + 3]) for i in range(palette_count)]
    offset += palette_count * 3

    rungs = []
    for _ in range(mip_count):
        size, stored, raw = struct.unpack_from('<III', data, offset)
        offset += 12
        blob = data[offset:offset + stored]
        offset += stored
        handle = ctypes.c_void_p()
        if not api.CreateDecompressor(2, None, ctypes.byref(handle)):
            raise SystemExit('CreateDecompressor failed')
        out = ctypes.create_string_buffer(raw)
        produced = ctypes.c_size_t(0)
        ok = api.Decompress(handle, blob, len(blob), out, raw, ctypes.byref(produced))
        api.CloseDecompressor(handle)
        if not ok or produced.value != raw:
            raise SystemExit('rung %d: decompressed %d of %d bytes'
                             % (len(rungs), produced.value, raw))
        rungs.append((size, out.raw[:produced.value]))
    return palette, rungs


def rung_for(metres_per_pixel, rungs):
    """The rung whose texel is at least one 8 px block wide, like mipForMetresPerPixel."""
    target_cm = metres_per_pixel * 100.0 * 8.0
    for index, (size, _) in enumerate(rungs):
        if (MAXX - MINX) / size <= target_cm:
            return index
    return len(rungs) - 1


def main(argv):
    if len(argv) != 5:
        raise SystemExit(__doc__.strip().splitlines()[-1])
    shot_path = argv[1]
    player_x_cm = float(argv[2]) * 100.0
    player_y_cm = float(argv[3]) * 100.0
    metres_per_pixel = float(argv[4])

    palette, rungs = load()
    index = rung_for(metres_per_pixel, rungs)
    size, pixels = rungs[index]
    cell_cm = (MAXX - MINX) / size
    print('rung %d: %d px, cell %.0f cm (a 8 px block is %.0f cm)'
          % (index, size, cell_cm, metres_per_pixel * 800.0))

    index_of = dict((rgb, i) for i, rgb in enumerate(palette))
    shot = Image.open(shot_path).convert('RGB')
    screen = shot.load()
    scale = 1.0 / (metres_per_pixel * 100.0)
    cx = (PANEL[0] + PANEL[2]) / 2.0
    cy = (PANEL[1] + PANEL[3]) / 2.0

    as_stored = reversed_rows = neither = total = 0
    for row in range(size):
        for col in range(size):
            x_cm = MINX + (col + 0.5) * cell_cm
            # Row 0 is the top of the image, which is the largest Y: north is -Y,
            # so the top of the image is the south end of the world.
            y_stored = MAXY - (row + 0.5) * cell_cm
            y_flipped = MINY + (row + 0.5) * cell_cm
            sx = cx + (x_cm - player_x_cm) * scale
            if not (PANEL[0] <= sx < PANEL[2]):
                continue
            want = pixels[row * size + col]
            hit_stored = hit_flipped = False
            sy = cy + (y_stored - player_y_cm) * scale
            if PANEL[1] <= sy < PANEL[3]:
                hit_stored = index_of.get(screen[int(round(sx)), int(round(sy))]) == want
            sy = cy + (y_flipped - player_y_cm) * scale
            if PANEL[1] <= sy < PANEL[3]:
                hit_flipped = index_of.get(screen[int(round(sx)), int(round(sy))]) == want
            total += 1
            if hit_stored:
                as_stored += 1
            elif hit_flipped:
                reversed_rows += 1
            else:
                neither += 1

    print('texels whose centre lands on screen: %d' % total)
    print('  row order as stored (row 0 = largest Y = south) %6d  %6.2f%%'
          % (as_stored, 100.0 * as_stored / total))
    print('  row order reversed                               %6d  %6.2f%%'
          % (reversed_rows, 100.0 * reversed_rows / total))
    print('  neither (block edges, markers, text)             %6d  %6.2f%%'
          % (neither, 100.0 * neither / total))
    print()

    if as_stored > reversed_rows * 3:
        print('PASS: the rows are read as the file stores them')
        return 0
    if reversed_rows > as_stored * 3:
        print('FAIL: the rows are read upside down')
        return 1
    print('INCONCLUSIVE: the two orders score about the same')
    return 1


if __name__ == '__main__':
    sys.exit(main(sys.argv))
