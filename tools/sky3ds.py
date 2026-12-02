"""Each zone's sky colours by weather and hour, for the 3DS client.

  py -3.12 tools/sky3ds.py <game folder> --out <folder> [--zones N...]

A zone file (100 + the zone, or 83800 + zone - 256) keeps its look at
times of day in chunks of type 0x2F, named for their hour ("0600" is
6:00), in a folder for each weather ("fine", "suny", "clod", "mist",
"rain", "squl", "wind" and others) inside a folder named "weat". The
game blends between the hours either side of the time.

In each, from +0x6C, are the sky's eight colours from the horizon up
(bytes red, green, blue, then one not used), and from +0x8C how high
each is, 0 at the horizon and 1 overhead (floats). The fog's colour is
at +0x18.

Written for the 3DS:

  <out>/zones/<zone>.sky
    "XS3S0001", the records (16 bits), 2 bytes not used; then each
    record: its weather (4 characters), its time (16 bits, minutes from
    midnight), 2 bytes not used, the eight colours (red, green, blue, 0),
    their eight heights (floats), the fog's colour (red, green, blue, 0)

Made from your own game files. Keep them on your own console.
"""
import argparse
import os
import struct
import sys

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import xidat  # noqa: E402  pylint: disable=wrong-import-position
import xifiles  # noqa: E402  pylint: disable=wrong-import-position

MAGIC = b'XS3S0001'
ZONES = 300
LOOK = 0x2F
FOLDER = 0x01
END = 0x00
SKY, HEIGHTS, FOG = 0x6C, 0x8C, 0x18
COLOURS = 8


def colour(b, at):
    return bytes(b[at:at + 3]) + b'\0'


def records(data):
    """(weather, minutes, sky colours, heights, fog) of each hour."""
    path, out = [], []
    for at, name, kind, size in xidat.chunks(data):
        if kind == FOLDER:
            path.append(name.strip('\0'))
        elif kind == END:
            if path:
                path.pop()
        elif kind == LOOK and len(path) >= 2 and path[-2] == 'weat':
            b = data[at + 16:at + size]
            if len(b) < HEIGHTS + 4 * COLOURS or not name.isdigit():
                continue
            minutes = int(name[:2]) * 60 + int(name[2:])
            sky = b''.join(colour(b, SKY + 4 * i) for i in range(COLOURS))
            heights = b[HEIGHTS:HEIGHTS + 4 * COLOURS]
            out.append((path[-1][:4].ljust(4), minutes, sky, heights,
                        colour(b, FOG)))
    return out


def zone_file(files, zone):
    return files.path(100 + zone if zone < 256 else 83800 + zone - 256)


def main():
    ap = argparse.ArgumentParser(
        description=__doc__.split('\n', maxsplit=1)[0])
    ap.add_argument('game')
    ap.add_argument('--out', required=True)
    ap.add_argument('--zones', nargs='*', type=int, default=[])
    args = ap.parse_args()
    files = xifiles.Files(args.game)
    out = os.path.join(args.out, 'zones')
    os.makedirs(out, exist_ok=True)
    made = 0
    for zone in args.zones or range(ZONES):
        path = zone_file(files, zone)
        if not path or not os.path.exists(path):
            continue
        with open(path, 'rb') as f:
            found = records(f.read())
        if not found:
            continue
        body = b''.join(w.encode('latin-1') + struct.pack('<HH', m, 0) +
                        s + h + g for w, m, s, h, g in sorted(found))
        with open(os.path.join(out, f'{zone}.sky'), 'wb') as f:
            f.write(MAGIC + struct.pack('<HH', len(found), 0) + body)
        made += 1
    print(f'{made} zones in {out}')


if __name__ == '__main__':
    main()
