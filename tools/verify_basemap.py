#!/usr/bin/env python3
"""verify_basemap.py - does the fullscreen map paint the palette in ImGui byte order?

The basemap is drawn as opaque rectangles of exact palette colours: no gradient,
no alpha blending, one palette entry per block. So in a screenshot of the map, a
correct picture contains hundreds of thousands of pixels that equal a palette
entry *byte for byte*, and a picture with red and blue exchanged contains none.
That is a set-membership test - no crop tolerance, no resize, no alignment, no
reference to the wiki image, nothing to tune.

It exists because the channel order was wrong and the picture merely looked
"unlike the wiki": water drawn beige, land drawn blue-green. Comparing averages
against the wiki could not separate that from a crop being off by a few pixels;
this can.

    python tools/verify_basemap.py <screenshot> <playerXm> <playerYm> <metresPerPixel>

The player position and scale are the two numbers the map's status bar prints
("X -3001  Y 4559 following" and "2464 m across" - across / panel width is the
scale). Both are in the log line 'big map opened at N m/px' as well.

Exit code 0 means the byte order is right.
"""
import struct
import sys

from PIL import Image

PANEL = (48, 48, 2512, 1552)
MINX, MINY, MAXX, MAXY = -386840.0, 268460.0, -59160.0, 596140.0


def load_palette(path='assets/sn2map.bin'):
    """Read the palette out of the baked map: magic, three u32, then RGB triples."""
    with open(path, 'rb') as f:
        head = f.read(4)
        if head not in (b'SN2R', b'SN2M'):
            raise SystemExit('%s: not a baked map (magic %r)' % (path, head))
        version, mip_count, palette_count = struct.unpack('<III', f.read(12))
        if version != 1:
            raise SystemExit('%s: version %d, this reader knows 1' % (path, version))
        raw = f.read(palette_count * 3)
    if len(raw) != palette_count * 3:
        raise SystemExit('%s: palette truncated' % path)
    return [tuple(raw[i * 3:i * 3 + 3]) for i in range(palette_count)]


def map_square(player_x_cm, player_y_cm, metres_per_pixel):
    """The part of the panel the map actually covers, clamped to the panel."""
    scale = 1.0 / (metres_per_pixel * 100.0)
    cx = (PANEL[0] + PANEL[2]) / 2.0
    cy = (PANEL[1] + PANEL[3]) / 2.0
    return (max(PANEL[0], int(round(cx + (MINX - player_x_cm) * scale))),
            max(PANEL[1], int(round(cy + (MINY - player_y_cm) * scale))),
            min(PANEL[2], int(round(cx + (MAXX - player_x_cm) * scale))),
            min(PANEL[3], int(round(cy + (MAXY - player_y_cm) * scale))))


def main(argv):
    if len(argv) != 5:
        raise SystemExit(__doc__.strip().splitlines()[-1])
    shot_path = argv[1]
    player_x_cm = float(argv[2]) * 100.0
    player_y_cm = float(argv[3]) * 100.0
    metres_per_pixel = float(argv[4])

    palette = load_palette()
    imgui_order = set(palette)
    rgb_order = set((b, g, r) for (r, g, b) in palette)

    shot = Image.open(shot_path).convert('RGB')
    box = map_square(player_x_cm, player_y_cm, metres_per_pixel)
    square = shot.crop(box)
    width, height = square.size
    if width < 64 or height < 64:
        raise SystemExit('the map square is %dx%d - is the map open, and are the '
                         'player position and scale right?' % (width, height))
    pixels = square.load()
    print('%s  panel %s  map square %s (%dx%d)  %.3f m/px'
          % (shot_path, PANEL, box, width, height, metres_per_pixel))

    total = hit_imgui = hit_rgb = 0
    for y in range(0, height, 2):
        for x in range(0, width, 2):
            colour = pixels[x, y]
            total += 1
            if colour in imgui_order:
                hit_imgui += 1
            if colour in rgb_order:
                hit_rgb += 1

    print()
    print('  sampled %d pixels inside the map square' % total)
    print('  exact palette hit, ImGui order (0xAABBGGRR)  %7d  %6.2f%%'
          % (hit_imgui, 100.0 * hit_imgui / total))
    print('  exact palette hit, R,G,B order               %7d  %6.2f%%'
          % (hit_rgb, 100.0 * hit_rgb / total))
    print()

    if hit_imgui > hit_rgb:
        print('PASS: the map is painted in ImGui byte order')
        ok = True
    else:
        print('FAIL: the map is painted with red and blue exchanged')
        ok = False

    # Side by side, so the colour can also be looked at and not only counted.
    side = 384
    game = square.resize((side, side), Image.BOX)
    canvas = Image.new('RGB', (side * 2 + 8, side), (255, 0, 255))
    canvas.paste(game, (0, 0))
    try:
        wiki = Image.open('tools/wikimap/simple.webp').convert('RGB')
        canvas.paste(wiki.resize((side, side), Image.BOX), (side + 8, 0))
        suffix = '_vs_wiki.png'
    except OSError:
        suffix = '_crop.png'
    out = shot_path.replace('.png', suffix)
    canvas.save(out)
    print('wrote %s' % out)
    return 0 if ok else 1


if __name__ == '__main__':
    sys.exit(main(sys.argv))
