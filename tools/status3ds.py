"""The game's status effect icons, for the 3DS client's top screen.

  py -3.12 tools/status3ds.py <game folder> --out <folder>

File 87 (ROM/119/57.DAT) holds one 0x1800-byte record a status effect,
by its number: at +0x280 a u32 size, a u8 type, a 16-byte name, then a
32 by 32 picture (a BITMAPINFOHEADER and its pixels, 32 bits, rows from
the bottom up, alpha 0 to 0x80). The client draws them small on a 240
line screen, so each is halved to ICON pixels and laid in a grid of
GRID a row in one texture.

  <out>/status_icons.bin   "XS3C0001", the icon count, ICON, GRID, then
                           the texture: its format (0 RGB565, 1 RGBA4),
                           width, height and texel bytes (u32 each), and
                           the texels (tools/zone3ds.py's tiling)

Made from your own game files. Keep it on your own console.
"""
import argparse
import os
import struct
import sys

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import ui3ds  # noqa: E402  pylint: disable=wrong-import-position
import xifiles3ds as xifiles  # noqa: E402  pylint: disable=wrong-import-position

ICON_FILE, RECORD, AT = 87, 0x1800, 0x280
SIZE, ICON, GRID = 32, 16, 32


def icon_rows(record):
    """A record's picture as RGBA rows, top row first."""
    bits = AT + 4 + 1 + 16 + 40
    rows = []
    for y in range(SIZE):
        src = bits + (SIZE - 1 - y) * SIZE * 4
        px = [record[src + x * 4:src + x * 4 + 4] for x in range(SIZE)]
        rows.append([(b[2], b[1], b[0], min(255, b[3] * 2)) for b in px])
    return rows


def halve(rows):
    """Each 2 by 2 block as one pixel: its colour weighted by alpha."""
    out = []
    for y in range(0, len(rows), 2):
        row = []
        for x in range(0, len(rows[0]), 2):
            px = [rows[y + j][x + i] for j in (0, 1) for i in (0, 1)]
            a = sum(p[3] for p in px)
            if a:
                row.append(tuple(sum(p[c] * p[3] for p in px) // a
                                 for c in range(3)) + (a // 4,))
            else:
                row.append((0, 0, 0, 0))
        out.append(row)
    return out


def atlas(data):
    """Every record's icon in one grid, as RGBA rows."""
    count = len(data) // RECORD
    side = GRID * ICON
    rows = [[(0, 0, 0, 0)] * side for _ in range(side)]
    for k in range(min(count, GRID * GRID)):
        icon = halve(icon_rows(data[k * RECORD:(k + 1) * RECORD]))
        x0, y0 = k % GRID * ICON, k // GRID * ICON
        for y in range(ICON):
            rows[y0 + y][x0:x0 + ICON] = icon[y]
    return count, rows


def main():
    ap = argparse.ArgumentParser(
        description=__doc__.split('\n', maxsplit=1)[0])
    ap.add_argument('game')
    ap.add_argument('--out', required=True)
    args = ap.parse_args()
    path = xifiles.Files(args.game).path(ICON_FILE)
    if not path:
        raise SystemExit(f'no file {ICON_FILE} in {args.game}')
    with open(path, 'rb') as f:
        data = f.read()
    count, rows = atlas(data)
    fmt, w, h, texels = ui3ds.texture(rows)
    os.makedirs(args.out, exist_ok=True)
    out = os.path.join(args.out, 'status_icons.bin')
    with open(out, 'wb') as f:
        f.write(b'XS3C0001' + struct.pack('<7I', count, ICON, GRID, fmt, w,
                                          h, len(texels)) + texels)
    print(f'{count} icons, {w}x{h} in {out}')


if __name__ == '__main__':
    main()
