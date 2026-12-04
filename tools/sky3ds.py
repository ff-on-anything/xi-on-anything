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

The zone file also has the sky's pictures, image chunks named by what
they are: "suny_e01" fair weather's clouds, "fine_a01" high thin ones,
"moonshap" the moon's phases (in cells of a 4 by 4 grid) and "lf01"
the sun's glow (its top's largest shape) among a lens flare's pieces.

  <out>/zones/<zone>.skx   "XK3S0001", then the clouds, the high
    clouds, the moon and the sun, each a texture: its format (0 RGB565,
    1 RGBA4), width, height and texel bytes (32 bits each) and its
    texels (tools/ui3ds.py's texture(); 0 by 0 when the zone has none);
    then the moon's cells (a byte, how many) in order, each its cell
    (a byte, 4 a row)

Made from your own game files. Keep them on your own console.
"""
import argparse
import os
import struct
import sys

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import ui3ds  # noqa: E402  pylint: disable=wrong-import-position
import xidat  # noqa: E402  pylint: disable=wrong-import-position
import xifiles  # noqa: E402  pylint: disable=wrong-import-position
import zone3ds  # noqa: E402  pylint: disable=wrong-import-position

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


SKY_IMAGES = ('suny_e01', 'fine_a01', 'moonshap', 'lf01')
IMAGE = 0x20
# the largest a sky texture is kept: the 3DS shows them small
SKY_MOST = 128
MOON_GRID = 4


def sky_images(data):
    """The zone file's sky pictures by name, as RGBA rows."""
    found = {}
    for at, _, typ, _ in xidat.chunks(data):
        if typ != IMAGE:
            continue
        name = data[at + 16 + 9:at + 16 + 17].decode('latin-1').strip()
        if name in SKY_IMAGES and name not in found:
            rows = ui3ds.image_pixels(data, at)[1]
            if rows:
                found[name] = rows
    return found


def shrink(rows):
    while len(rows[0]) > SKY_MOST or len(rows) > SKY_MOST:
        rows = zone3ds.halve(rows)
    return rows


def sun_glow(rows):
    """The lens flare's top shape (the sun's glow), cut out and square."""
    top = rows[:len(rows) // 2]
    lit = [(x, y) for y, row in enumerate(top) for x, p in enumerate(row)
           if p[3] > 24]
    if not lit:
        return None
    x0, x1 = min(p[0] for p in lit), max(p[0] for p in lit) + 1
    y0, y1 = min(p[1] for p in lit), max(p[1] for p in lit) + 1
    return zone3ds.resize([row[x0:x1] for row in top[y0:y1]], 64, 64)


def moon_cells(rows):
    """The moon atlas's cells that hold a phase, in reading order."""
    cell = len(rows) // MOON_GRID
    out = []
    for k in range(MOON_GRID * MOON_GRID):
        cx, cy = k % MOON_GRID * cell, k // MOON_GRID * cell
        if any(rows[y][x][3] > 64 for y in range(cy, cy + cell, 4)
               for x in range(cx, cx + cell, 4)):
            out.append(k)
    return out


def texture_bytes(rows):
    if not rows:
        return struct.pack('<4I', 0, 0, 0, 0)
    fmt, w, h, texels = ui3ds.texture(shrink(rows))
    return struct.pack('<4I', fmt, w, h, len(texels)) + texels


def write_sky_images(data, path):
    """<zone>.skx from the zone file's data; False when it has none."""
    found = sky_images(data)
    if 'suny_e01' not in found and 'moonshap' not in found:
        return False
    moon = found.get('moonshap')
    cells = moon_cells(moon) if moon else []
    glow = sun_glow(found['lf01']) if 'lf01' in found else None
    with open(path, 'wb') as f:
        f.write(b'XK3S0001')
        for rows in (found.get('suny_e01'), found.get('fine_a01'), moon,
                     glow):
            f.write(texture_bytes(rows))
        f.write(bytes([len(cells)] + cells))
    return True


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
            data = f.read()
        found = records(data)
        if not found:
            continue
        write_sky_images(data, os.path.join(out, f'{zone}.skx'))
        body = b''.join(w.encode('latin-1') + struct.pack('<HH', m, 0) +
                        s + h + g for w, m, s, h, g in sorted(found))
        with open(os.path.join(out, f'{zone}.sky'), 'wb') as f:
            f.write(MAGIC + struct.pack('<HH', len(found), 0) + body)
        made += 1
    print(f'{made} zones in {out}')


if __name__ == '__main__':
    main()
