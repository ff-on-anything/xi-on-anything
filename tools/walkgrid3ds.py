"""Where one can walk in each zone, as a grid for the 3DS's Wayfinder.

  py -3.12 tools/walkgrid3ds.py <xiNavmeshes checkout> <LandSandBoat
      checkout> --out <folder> [--zones N...]

LandSandBoat's navmeshes (https://github.com/LandSandBoat/xiNavmeshes,
GPL-2.0) are Recast/Detour meshes of the polygons a character can walk
on, one file a zone, named as the zone (sql/zone_settings.sql). Detour
is right-handed and Y-up: a point x, y, z there is x, -y, -z in the game.

A navmesh file is "MSET" (as an int), its version, how many tiles, the
mesh's parameters (7 words), then each tile: its reference and bytes (a
word each) and the tile: a "DNAV" header (100 bytes: 15 words, of which
the 7th and 8th are its polygons and vertices, then 10 floats), its
vertices (3 floats each), then its polygons (32 bytes each: a word, 6
vertices, 6 neighbours and the flags, 16 bits each, the vertex count and
the area and kind, a byte each). A polygon of kind 1 links two places
off the mesh, and flag 0x10 is a disabled one: neither is walked on.

Each walkable polygon is filled into a grid of CELL-unit squares, seen
from above; a square is walkable when its middle is in one. Levels over
each other fall into one.

  <out>/walk/<zone>.wg  "XW3G0001", x and z of the first square's
      corner (floats), CELL (float), squares across and down (16 bits
      each), then a bit a square, row by row from the least z, each row
      a whole number of bytes, the least x first in each byte's low bit

Made from LandSandBoat's navmeshes. Keep it on your own card.
"""
import argparse
import math
import os
import re
import struct
import sys

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import wayfinder3ds  # noqa: E402  pylint: disable=wrong-import-position

MAGIC = b'XW3G0001'
CELL = 2.0
SET_MAGIC = ord('M') << 24 | ord('S') << 16 | ord('E') << 8 | ord('T')
SET_HEAD = 40
TILE_HEAD = 8
MESH_HEAD = 100
POLY_BYTES = 32
POLY_DISABLED = 0x10
POLY_OFFMESH = 1


def polygons(path):
    """Each walkable polygon of a navmesh file, as (x, z) corners in the
    game's coordinates."""
    d = open(path, 'rb').read()
    magic, _, ntiles = struct.unpack_from('<3i', d, 0)
    if magic != SET_MAGIC:
        return []
    out = []
    at = SET_HEAD
    for _ in range(ntiles):
        _, size = struct.unpack_from('<Ii', d, at)
        at += TILE_HEAD
        if size <= 0:
            continue
        tile = d[at:at + size]
        at += size
        npolys, nverts = struct.unpack_from('<2i', tile, 24)
        verts = struct.unpack_from(f'<{3 * nverts}f', tile, MESH_HEAD)
        base = MESH_HEAD + 12 * nverts
        for p in range(npolys):
            o = base + POLY_BYTES * p
            corners = struct.unpack_from('<6H', tile, o + 4)
            flags, count, kind = struct.unpack_from('<HBB', tile, o + 28)
            if flags & POLY_DISABLED or kind >> 6 == POLY_OFFMESH:
                continue
            out.append([(verts[3 * v], -verts[3 * v + 2])
                        for v in corners[:count]])
    return out


def grid(polys):
    """The walk grid of polygons: (x0, z0, across, down, rows of bits)."""
    xs = [x for p in polys for x, _ in p]
    zs = [z for p in polys for _, z in p]
    x0, z0 = math.floor(min(xs)), math.floor(min(zs))
    across = int((max(xs) - x0) / CELL) + 1
    down = int((max(zs) - z0) / CELL) + 1
    stride = (across + 7) // 8
    bits = bytearray(stride * down)
    for p in polys:
        lo_z = max(0, int((min(z for _, z in p) - z0) / CELL))
        hi_z = min(down - 1, int((max(z for _, z in p) - z0) / CELL))
        for row in range(lo_z, hi_z + 1):
            z = z0 + (row + 0.5) * CELL
            # the polygon's span along x at this row's middle
            span = []
            for (ax, az), (bx, bz) in zip(p, p[1:] + p[:1]):
                if (az <= z) != (bz <= z):
                    span.append(ax + (z - az) * (bx - ax) / (bz - az))
            if len(span) < 2:
                continue
            first = math.ceil((min(span) - x0) / CELL - 0.5)
            last = math.floor((max(span) - x0) / CELL - 0.5)
            for col in range(max(0, first), min(across - 1, last) + 1):
                bits[row * stride + col // 8] |= 1 << (col % 8)
    return x0, z0, across, down, bytes(bits)


def nav_files(navmeshes, lsb):
    """Each zone's number to its navmesh file, by the zone's name."""
    ids = wayfinder3ds.zone_ids(lsb)
    out = {}
    for name in os.listdir(navmeshes):
        if not name.endswith('.nav'):
            continue
        stem = name[:-4]
        key = re.sub(r'[^a-z0-9]', '', stem.lower())
        number = int(stem) if stem.isdigit() else next(
            (v for k, v in ids.items()
             if re.sub(r'[^a-z0-9]', '', k) == key), None)
        if number is not None:
            out[number] = os.path.join(navmeshes, name)
    return out


def main():
    ap = argparse.ArgumentParser(
        description=__doc__.split('\n', maxsplit=1)[0])
    ap.add_argument('navmeshes')
    ap.add_argument('lsb')
    ap.add_argument('--out', required=True)
    ap.add_argument('--zones', type=int, nargs='*')
    args = ap.parse_args()
    files = nav_files(args.navmeshes, args.lsb)
    os.makedirs(os.path.join(args.out, 'walk'), exist_ok=True)
    total = 0
    for zone in sorted(args.zones or files):
        if zone not in files:
            print(f'zone {zone}: no navmesh')
            continue
        polys = polygons(files[zone])
        if not polys:
            print(f'zone {zone}: no polygons')
            continue
        x0, z0, across, down, bits = grid(polys)
        blob = MAGIC + struct.pack('<3f2H', x0, z0, CELL, across,
                                   down) + bits
        with open(os.path.join(args.out, 'walk', f'{zone}.wg'), 'wb') as f:
            f.write(blob)
        total += len(blob)
        print(f'zone {zone}: {len(polys)} polygons, {across} x {down}, '
              f'{len(blob) // 1024} KB')
    print(f'{total // 1024} KB in all')


if __name__ == '__main__':
    main()
