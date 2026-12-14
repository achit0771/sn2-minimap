"""Bake the wiki map into the asset the mod ships.

The DLL has no image decoder and the draw path has no texture API, so the map
ships as what the renderer actually reads: one 8-bit palette index per sample,
at a ladder of resolutions, plus a small table of named points. That decision and
the numbers behind it are in tools/wikimap/_probe_*.py; this file is the
production version of the one probe that mattered (_probe_asset.py).

Two steps, because the two halves need different toolchains:

  1. this script (Pillow) decodes the source image, resamples it down the ladder,
     quantises each rung to one shared palette, and writes an *uncompressed*
     staging file;
  2. tools/bake_compress.cpp (MSZIP, from the Windows compression API) turns the
     staging file into the shipped .bin.

The split is deliberate. Python has the only webp decoder around, and Windows
has the only compressor that produces blocks its own decompressor accepts --
`zlib.compressobj(wbits=-15)` spliced into MSZIP frames does not, which cost an
afternoon and is recorded in NOTES.md.

Staging and shipped files share one layout, differing only in magic and in
whether each block is stored raw or MSZIP'd:

    char     magic[4]        "SN2MRAW" / "SN2M"  (first 4 bytes; see below)
    u32      version         1
    u32      mipCount
    u32      paletteCount
    u8       palette[paletteCount * 3]      RGB, index order
    per mip:
        u32  size             grid is size x size
        u32  storedBytes      bytes that follow
        u32  rawBytes         size * size, always
        u8   data[storedBytes]
    u32      markerCount
    u32      markerStoredBytes
    u32      markerRawBytes
    u8       markers[markerStoredBytes]

Marker payload, per point, little endian:

    i32 x, i32 y         game world centimetres
    u8  category         see CATEGORY_ORDER
    u16 nameBytes
    u8  name[nameBytes]  UTF-8

Usage:
    python tools/bake_map.py                 # staging + pack (if the packer exists)
    python tools/bake_map.py --stage-only
"""

import argparse
import json
import os
import struct
import subprocess
import sys

from PIL import Image

HERE = os.path.dirname(os.path.abspath(__file__))
ROOT = os.path.dirname(HERE)
WIKI = os.path.join(HERE, 'wikimap')
SOURCE_IMAGE = os.path.join(WIKI, 'simple.webp')
SOURCE_MARKERS = os.path.join(WIKI, 'markers.json')
STAGING = os.path.join(WIKI, 'out', 'sn2map.stage.bin')
OUTPUT = os.path.join(ROOT, 'assets', 'sn2map.bin')
PACKER = os.path.join(ROOT, 'build', 'bake_compress.exe')

MAGIC_STAGE = b'SN2R'
MAGIC_PACKED = b'SN2M'
VERSION = 1

# The ladder. Each rung is chosen so that at some view scale one grid cell is
# about one screen block (8 px); _probe_ladder.py is where those scales came
# from. Ascending, so the renderer can stop at the first rung that is fine enough.
MIP_SIZES = (128, 256, 512, 1024, 2048, 4096)

# One palette for every rung. Per-rung palettes would cost 192 bytes each and
# buy nothing: the source is one image, and a shared palette means a cell that
# is the same water at two zoom levels is the same index, so the seams between
# rungs do not show up as colour steps.
# 256 rather than 64: the source carries ~400k distinct colours, and a 64-entry
# palette flattens the seabed into visible bands. Measured against a 2048 BOX
# downsample, mean absolute channel error is 4.14/255 at 64 colours and 2.07 at
# 256. The index is 8 bits either way, so the asset only grows by the palette
# itself (192 -> 768 bytes).
PALETTE_COLORS = 256

# Categories drive the colour of a wiki dot. The game's own scanner supplies the
# live markers; these are the static ones a player wants to see from the start
# (wrecks, biomes, leviathan sightings), which the mod cannot discover on its own.
CATEGORY_ORDER = ('地点', '科技', '通讯', '利维坦类', '其他')


def load_markers():
    """Slim the wiki marker dump down to what a map dot needs.

    Everything richer -- icons, descriptions, coordinates in three different
    frames -- is dropped here rather than at draw time, because the shipped file
    is read once at startup and every unused field is bytes in the download.
    """
    with open(SOURCE_MARKERS, encoding='utf-8') as fh:
        data = json.load(fh)

    categories = {name: i for i, name in enumerate(CATEGORY_ORDER)}
    points, skipped = [], 0
    for m in data['markers']:
        x, y = m.get('x'), m.get('y')
        group = m.get('groupZh')
        name = (m.get('nameZh') or m.get('nameEn') or '').strip()
        if x is None or y is None or group not in categories or not name:
            skipped += 1
            continue
        points.append((int(round(x)), int(round(y)), categories[group], name))

    print('markers: %d kept, %d skipped (no world position or not a nav layer)'
          % (len(points), skipped))
    return points, categories


def encode_markers(points):
    out = bytearray()
    for x, y, cat, name in points:
        raw = name.encode('utf-8')
        if len(raw) > 0xFFFF:
            raw = raw[:0xFFFF]
        out += struct.pack('<iiBH', x, y, cat, len(raw))
        out += raw
    return bytes(out)


def bake_mips(image):
    """One palette, every rung, resampled with BOX.

    BOX (area average) rather than BILINEAR/LANCZOS: the map is a rasterisation
    of coastlines, and averaging keeps a small island from disappearing at 128
    while ringing from LANCZOS would put halos along every shore.
    """
    base = image.convert('RGB')
    ladder = [base.resize((n, n), Image.BOX) for n in MIP_SIZES]

    # Quantise the finest rung and reuse its palette for the rest, so that a
    # cell means the same colour at every zoom level.
    reference = ladder[-1].quantize(colors=PALETTE_COLORS, method=Image.MEDIANCUT)
    palette = bytes(reference.getpalette()[: PALETTE_COLORS * 3])
    if len(palette) != PALETTE_COLORS * 3:
        raise SystemExit('source image has fewer colours than the palette expects')

    rungs = []
    for size, img in zip(MIP_SIZES, ladder):
        q = img.quantize(palette=reference, dither=Image.Dither.NONE)
        rungs.append((size, q.tobytes()))
    return palette, rungs


def write_staging(palette, rungs, marker_count, marker_blob, path):
    os.makedirs(os.path.dirname(path), exist_ok=True)
    with open(path, 'wb') as fh:
        fh.write(MAGIC_STAGE)
        fh.write(struct.pack('<III', VERSION, len(rungs), PALETTE_COLORS))
        fh.write(palette)
        for size, data in rungs:
            fh.write(struct.pack('<III', size, len(data), len(data)))
            fh.write(data)
        fh.write(struct.pack('<III', marker_count, len(marker_blob), len(marker_blob)))
        fh.write(marker_blob)
    return os.path.getsize(path)


def main():
    ap = argparse.ArgumentParser(description=__doc__)
    ap.add_argument('--stage-only', action='store_true',
                    help='stop after the staging file; do not run the packer')
    args = ap.parse_args()

    if not os.path.exists(SOURCE_IMAGE):
        raise SystemExit('missing %s -- the wiki tiles are baked from it' % SOURCE_IMAGE)

    image = Image.open(SOURCE_IMAGE)
    print('source: %s %dx%d %s' % (os.path.basename(SOURCE_IMAGE), image.width, image.height,
                                   image.mode))

    palette, rungs = bake_mips(image)
    for size, data in rungs:
        print('  mip %4d  %8.1f KB raw' % (size, len(data) / 1024.0))

    points, _ = load_markers()
    marker_blob = encode_markers(points)
    print('  markers  %8.1f KB raw  (%d points)' % (len(marker_blob) / 1024.0, len(points)))

    staged = write_staging(palette, rungs, len(points), marker_blob, STAGING)
    print('staging: %s  %.1f KB' % (STAGING, staged / 1024.0))
    if args.stage_only:
        return

    if not os.path.exists(PACKER):
        raise SystemExit('missing %s -- build it first: cmake --build build --target bake_compress'
                         % PACKER)

    result = subprocess.run([PACKER, '--in', STAGING, '--out', OUTPUT, '--verify'],
                            capture_output=True, text=True)
    sys.stdout.write(result.stdout)
    sys.stderr.write(result.stderr)
    if result.returncode != 0:
        raise SystemExit('packer failed with %d' % result.returncode)
    print('shipped: %s  %.1f KB' % (OUTPUT, os.path.getsize(OUTPUT) / 1024.0))


if __name__ == '__main__':
    main()
