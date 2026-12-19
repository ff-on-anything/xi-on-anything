"""The game's zone maps, for the 3DS client's Map.

  py -3.12 tools/maps3ds.py <game folder> --out <folder>

The client keeps a table of every map (in FFXiMain's data, found here by
its first entries), 14 bytes an entry, ending at a zero scale:

  +0  the zone (16 bits; below zero: not a zone's map)
  +2  the map's number in the zone: the collision mesh says which one a
      place is on (tools/collision3ds.py)
  +4  low 4 bits: which run of files the image is in
  +5  the scale
  +6  the key item that is the map, from the run the high 4 bits of +4
      pick (0: 384 on, 1: 1855 on, 2: 2301 on); 0 for none
  +8  the image's file (16 bits) in the run the low bits of +4 pick
      (0: 5312 on, 1: 53295 on)
  +10 the image's offsets (16 bits each, below zero)

A place's pixel on the map's 512 square image, as the client's map draws
its marker (x, z the place's FFXI coordinates):

  px = int(x * scale / 5 + 0.5) - offset x
  py = -int(z * scale / 5 + 0.5) - offset y

and its square, as the map's corner shows it: the letter (px - 16) / 32
from A, the number (py - 16) / 32 + 1.

The image file is a "menumap" chunk and its image (DXT3, 512 square).

  <out>/maps/maps.bin   "XM3M0001", the maps (32 bits), each: its zone,
      key item (16 bits each), its number in the zone, scale (8 bits
      each), offset x, offset y (16 bits each)
  <out>/maps/<zone>_<number>.tex   its image: format (0 RGB565, 1
      RGBA4), width, height, mip levels, bytes (32 bits each), then the
      tiled texels, as a zone pack's

Made from your own game files. Keep them on your own console.
"""
import argparse
import os
import struct
import sys

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import ui3ds  # noqa: E402  pylint: disable=wrong-import-position
import xidat3ds as xidat  # noqa: E402  pylint: disable=wrong-import-position
import xifiles3ds as xifiles  # noqa: E402  pylint: disable=wrong-import-position
import zone3ds  # noqa: E402  pylint: disable=wrong-import-position

ENTRY = 14
# zones 100 and 101's first bytes: the table's start in every build
SIG = bytes.fromhex('64000001000101000100')
SIG_NEXT = bytes.fromhex('65000001')
IMAGE_RUNS = (5312, 53295)
KEY_ITEM_RUNS = (384, 1855, 2301)
IMAGE = 0x20


def read_table(image):
    """The client's map entries, as dicts."""
    at = image.find(SIG)
    while at >= 0 and image[at + ENTRY:at + ENTRY + 4] != SIG_NEXT:
        at = image.find(SIG, at + 1)
    if at < 0:
        raise SystemExit('the map table is not in the client image')
    maps = []
    while image[at + 5]:
        zone, number, _, runs, scale, item, _, image_file, ox, oy = \
            struct.unpack_from('<hbBBbbBHhh', image, at)
        at += ENTRY
        if zone < 0 or (runs & 0xF) >= len(IMAGE_RUNS):
            continue
        maps.append({
            'zone': zone, 'number': number, 'scale': abs(scale),
            'item': KEY_ITEM_RUNS[runs >> 4] + item if item > 0 else 0,
            'file': IMAGE_RUNS[runs & 0xF] + image_file, 'ox': ox, 'oy': oy})
    return maps


def map_texture(path):
    """A map file's image as a 3DS texture, or None."""
    with open(path, 'rb') as f:
        d = f.read()
    for at, _, kind, _ in xidat.chunks(d):
        if kind != IMAGE:
            continue
        _, rows = ui3ds.image_pixels(d, at)
        if rows is None:
            return None
        px = [[(r, g, b, 255) for r, g, b, _ in row] for row in rows]
        w, h = len(px[0]), len(px)
        levels, texels = 0, bytearray()
        while True:
            texels += zone3ds.tile(px, False)
            levels += 1
            if min(len(px[0]), len(px)) <= 8:
                break
            px = zone3ds.halve(px)
        return struct.pack('<5I', 0, w, h, levels, len(texels)) + texels
    return None


def main():
    ap = argparse.ArgumentParser(
        description=__doc__.split('\n', maxsplit=1)[0])
    ap.add_argument('game')
    ap.add_argument('--out', required=True)
    args = ap.parse_args()
    with open(xifiles.IMAGE, 'rb') as f:
        maps = read_table(f.read())
    files = xifiles.Files(args.game)
    out = os.path.join(args.out, 'maps')
    os.makedirs(out, exist_ok=True)
    table, made, size = bytearray(), {}, 0
    for m in maps:
        key = (m['zone'], m['number'])
        if key in made:
            continue
        path = files.path(m['file'])
        tex = map_texture(path) if path and os.path.exists(path) else None
        if not tex:
            continue
        with open(os.path.join(out, f'{key[0]}_{key[1]}.tex'), 'wb') as f:
            f.write(tex)
        made[key] = True
        size += len(tex)
        table += struct.pack('<2H2B2h', m['zone'], m['item'], m['number'],
                             m['scale'], m['ox'], m['oy'])
    with open(os.path.join(out, 'maps.bin'), 'wb') as f:
        f.write(b'XM3M0001' + struct.pack('<I', len(made)) + table)
    print(f'{len(made)} maps, {size / 1e6:.1f} MB in {out}')


if __name__ == '__main__':
    main()
