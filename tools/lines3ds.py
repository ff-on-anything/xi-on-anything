"""Zone lines for the 3DS client, from the game's zone files.

  py -3.12 tools/lines3ds.py <game folder> --out <folder>

A zone's file starts with a RID chunk (type 0x36): after its 64-byte
head, 64 bytes an area, its centre (3 floats), its rotation (3 floats,
radians), its size (3 floats), its name (4 bytes), the name of the line
it leads to, and the zone it is in (16 bits). An area whose name starts
with z and that leads to a line is a zone line: walking into it, the
client sends its name (0x05E), and the server moves us on. LandSandBoat
names the same lines in data/zones/*/zone.yaml. A line whose name starts
with zmr or zms goes into our Mog House; its zone number is the
Residential Area's, so it is filed under the town whose file holds it.

The zone files are those numbered 100 to 399 and 83800 to 84099. A
zone may have its areas in more than one.

  <out>/lines.bin   "XL3L0001", the zones, then each zone's number, its
                    first line and its lines (3 words), then each line:
                    its name, its centre (3 floats), its turn about the
                    vertical, and half its size (3 floats)
  <out>/mhdoors.bin "XD3M0001", how many, then each Mog House room's
                    door: the room (16 bits, 2 more of nothing), the
                    foot of its middle (3 floats) and its turn. A room's
                    file (tools/collision3ds.py's ROOM_FILES) has one
                    area, "_720", the door the game walks out through.

Made from your own game files. Keep them on your own console.
"""
import argparse
import math
import os
import struct
import sys

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import collision3ds  # noqa: E402  pylint: disable=wrong-import-position
import xidat  # noqa: E402  pylint: disable=wrong-import-position
import xifiles  # noqa: E402  pylint: disable=wrong-import-position

FILES = list(range(100, 400)) + list(range(83800, 84100))


def file_zone(number):
    return number - 100 if number < 83800 else number - 83800 + 256


def lines_of(data, own):
    """Each zone line in a file's RID chunks: (zone, name, centre, turn,
    size, the other rotations)."""
    out = []
    for at, _, typ, size in xidat.chunks(data):
        if typ != 0x36 or data[at + 16:at + 20] != b'RID\0':
            continue
        for o in range(at + 16 + 64, at + size - 63, 64):
            name, to = data[o + 36:o + 40], data[o + 40:o + 44]
            if name[:1] != b'z' or to == bytes(4):
                continue
            v = struct.unpack_from('<9f', data, o)
            zone = struct.unpack_from('<H', data, o + 44)[0]
            if name[:3] in (b'zmr', b'zms'):
                zone = own
            out.append((zone, name, v[0:3], v[4], v[6:9], (v[3], v[5])))
    return out


def room_door(data):
    """A Mog House room's door ("_720"): the foot of its middle and its
    turn, or None."""
    for at, _, typ, size in xidat.chunks(data):
        if typ != 0x36 or data[at + 16:at + 20] != b'RID\0':
            continue
        for o in range(at + 16 + 64, at + size - 63, 64):
            if data[o + 36:o + 40] == b'_720':
                v = struct.unpack_from('<9f', data, o)
                # the game's y is down: the foot is half the height below
                return (v[0], v[1] + v[7] / 2, v[2]), v[4]
    return None


def write_doors(files, out):
    doors = bytearray()
    n = 0
    for room, number in sorted(collision3ds.ROOM_FILES.items()):
        path = files.path(number)
        if not path or not os.path.exists(path):
            continue
        with open(path, 'rb') as f:
            door = room_door(f.read())
        if door:
            doors += struct.pack('<H2x4f', room, *door[0], door[1])
            n += 1
    with open(os.path.join(out, 'mhdoors.bin'), 'wb') as f:
        f.write(b'XD3M0001' + struct.pack('<I', n) + doors)
    return n


def main():
    ap = argparse.ArgumentParser(
        description=__doc__.split('\n', maxsplit=1)[0])
    ap.add_argument('game')
    ap.add_argument('--out', required=True)
    args = ap.parse_args()
    files = xifiles.Files(args.game)
    zones = {}
    tilted = odd = 0
    for number in FILES:
        path = files.path(number)
        if not path or not os.path.exists(path):
            continue
        with open(path, 'rb') as f:
            data = f.read()
        if b'RID\0' not in data:
            continue
        for zone, name, at, turn, size, other in lines_of(
                data, file_zone(number)):
            lines = zones.setdefault(zone, {})
            if name in lines:
                continue
            lines[name] = (at, turn, size)
            tilted += any(abs(r) > 1e-3 for r in other)
            step = turn % (math.pi / 2)
            odd += min(step, math.pi / 2 - step) > 1e-3
    out = bytearray(b'XL3L0001')
    out += struct.pack('<I', len(zones))
    body, first = bytearray(), 0
    for zone in sorted(zones):
        lines = zones[zone]
        out += struct.pack('<3I', zone, first, len(lines))
        for name, (at, turn, size) in sorted(lines.items()):
            body += name + struct.pack('<7f', *at, turn,
                                       *(s / 2 for s in size))
        first += len(lines)
    os.makedirs(args.out, exist_ok=True)
    with open(os.path.join(args.out, 'lines.bin'), 'wb') as f:
        f.write(out + body)
    print(f'{first} zone lines in {len(zones)} zones; {odd} not turned by '
          f'a quarter, {tilted} tilted')
    print(f'{write_doors(files, args.out)} Mog House doors')


if __name__ == '__main__':
    main()
