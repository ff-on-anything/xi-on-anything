"""Mounts for the 3DS client, from the game's files.

  py -3.12 tools/mounts3ds.py <game folder> --out <folder>

A rider's mount comes in 0x00D as its number (Flags6, the mount index).
Mount 0, the chocobo, is file CHOCOBO; mount n is file MOUNTS + n. Each
file is a whole model, as tools/model3ds.py makes them, whose idle is
called chi.

A chocobo's rider plays its race's chocobo motions (gear3ds.py's extra
file) where the chocobo stands: they sit the rider on its back. A
chocobo digs with chh (its scheduler chor), kept in its attack's place.
On
another mount the rider plays one of seven sets of motions (1hi to 7hi,
also in the extra file), picked for each race by the mount file's moun
chunk (type 0x45): a byte a race after 8 others. Its skeleton (sk2) has
a list of points after the bones, each a bone and an offset from it;
points SEAT to SEAT + 7 are where each race's rider sits. The rider's
hips are put there, as the mount and the rider stand at the start of
their idles.

  <out>/mounts.pak  as model.pak, a model a mount
  <out>/mounts.bin  "XM3S0001", the count of mounts, then for each mount
                    and race (1 to 8): its set of motions (0 for the
                    chocobo's, 0xff for none), three zero bytes, and the
                    rider's offset from where the mount stands (x, y, z
                    floats, the mount's own frame)

Mounts are made from your own game files. Keep them on your own console.
"""
import argparse
import os
import struct
import sys

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import char3ds  # noqa: E402  pylint: disable=wrong-import-position
import gear3ds  # noqa: E402  pylint: disable=wrong-import-position
import model3ds  # noqa: E402  pylint: disable=wrong-import-position
import xidat  # noqa: E402  pylint: disable=wrong-import-position
import xifiles  # noqa: E402  pylint: disable=wrong-import-position

MOUNTS_COUNT = 38
CHOCOBO, MOUNTS = 39275, 102704
SEAT = 48
HIPS = 1
NONE = 0xff
# a mount's idle, and the chocobo's digging, as model3ds.py names them
ALIASES = {'chi': 'idl', 'chh': 'at0'}


def points_of(data):
    """The points after an sk2 chunk's bones: (bone, offset) each."""
    for at, _, typ, _ in xidat.chunks(data):
        if typ != 0x29:
            continue
        base = at + 16
        bones = struct.unpack_from('<H', data, base + 2)[0]
        e = base + 4 + 30 * bones
        count = struct.unpack_from('<H', data, e)[0]
        return [(struct.unpack_from('<H', data, e + 4 + 26 * k)[0],
                 struct.unpack_from('<3f', data, e + 4 + 26 * k + 14))
                for k in range(count)]
    return []


def sets_of(data):
    """Each race's set of rider motions (1 to 7), or None."""
    for at, name, typ, _ in xidat.chunks(data):
        if typ == 0x45 and name == 'moun':
            return list(data[at + 16 + 8:at + 16 + 16])
    return None


def posed(data, skel, name):
    """skel's bones' world matrices at the first frame of motion name."""
    m = gear3ds._motion(data, name)  # pylint: disable=protected-access
    return xidat.pose(skel, [m] if m else [], 0, list(char3ds.IDENT),
                      'motion*rest')


def apply(m, v):
    return [v[0] * m[0] + v[1] * m[4] + v[2] * m[8] + m[12],
            v[0] * m[1] + v[1] * m[5] + v[2] * m[9] + m[13],
            v[0] * m[2] + v[1] * m[6] + v[2] * m[10] + m[14]]


def rider_file(race):
    """The file of a race's motions on mounts other than the chocobo."""
    return gear3ds.rod_number(race) + 4


def seats(files, client, data):
    """Each race's (set, offset) on the mount in data."""
    sets = sets_of(data)
    if not sets:
        return [(0, (0.0, 0.0, 0.0))] * 8
    skel = gear3ds.skeleton_of(data)
    points = points_of(data)
    mount = posed(data, skel, 'chi0')
    out = []
    for race in range(1, 9):
        s = sets[race - 1]
        if not 1 <= s <= 7 or len(points) <= SEAT + race - 1:
            out.append((NONE, (0.0, 0.0, 0.0)))
            continue
        bone, offset = points[SEAT + race - 1]
        seat = apply(mount[bone], offset)
        base = gear3ds.read(files.path(client.race_files[race]))
        rider = gear3ds.read(files.path(rider_file(race)))
        hips = posed(rider, gear3ds.skeleton_of(base), f'{s}hi0')[HIPS]
        out.append((s, tuple(seat[i] - hips[12 + i] for i in range(3))))
    return out


def main():
    ap = argparse.ArgumentParser(
        description=__doc__.split('\n', maxsplit=1)[0])
    ap.add_argument('game')
    ap.add_argument('--out', required=True)
    args = ap.parse_args()
    files = xifiles.Files(args.game)
    client = xifiles.Client()
    made, table = {}, bytearray()
    for mount in range(MOUNTS_COUNT):
        path = files.path(CHOCOBO if mount == 0 else MOUNTS + mount)
        data = gear3ds.read(path) if path and os.path.exists(path) else None
        blob = model3ds.model_blob(data, ALIASES) if data else None
        if blob:
            made[mount] = blob
        for s, off in (seats(files, client, data) if blob else
                       [(NONE, (0.0, 0.0, 0.0))] * 8):
            table += struct.pack('<B3x3f', s, *off)
    os.makedirs(args.out, exist_ok=True)
    at = 16 + 12 * len(made)
    at += -at % 16
    index, body = bytearray(), bytearray()
    for mount in sorted(made):
        blob = made[mount]
        index += struct.pack('<3I', mount, at + len(body), len(blob))
        body += blob
        body += bytes(-len(body) % 16)
    with open(os.path.join(args.out, 'mounts.pak'), 'wb') as f:
        f.write(b'XMPK0001' + struct.pack('<2I', len(made), 0))
        f.write(index)
        f.write(bytes(at - 16 - len(index)))
        f.write(body)
    with open(os.path.join(args.out, 'mounts.bin'), 'wb') as f:
        f.write(b'XM3S0001' + struct.pack('<I', MOUNTS_COUNT) + table)
    print(f'{len(made)} mounts of {MOUNTS_COUNT}, '
          f'{(at + len(body)) // 1024} KB')


if __name__ == '__main__':
    main()
