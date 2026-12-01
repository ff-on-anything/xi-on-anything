"""NPC and monster models for the 3DS client, from the game's files.

  py -3.12 tools/model3ds.py <game folder> --out <folder> [--jobs N]

An NPC or a monster of one model (0x00E SubKind 0) names a model number.
The client turns it into a file number by range (FFXiMain's function at
0x387959 in this build; the bases are the same in every build seen):

  under 1500     1300 + model
  1500 - 2999    51795 + model - 1500
  3000 - 3499    99907 + model - 3000
  3500 and up    101739 + model - 3500

The file holds the whole model: its skeleton, meshes, textures and
motions. Each model becomes a piece as tools/gear3ds.py makes for gear,
and a race file of its own: its skeleton, and the motions of MOTIONS,
each in layer 0 alone. The idle stands in for a missing walk or run. A
battle motion the file does not have is written with no frames, and the
console plays another in its place. A monster's motions are kept whole:
the elements with a scale that tools/char3ds.py leaves out of a
player's are its own.

  <out>/model.pak   "XMPK0001", the count and a zero word, then each
                    model's number, where it starts and its bytes (by
                    number), then each model: "XM3M0001", where its piece
                    starts and its bytes, where its race file starts and
                    its bytes, then the two, 16-byte aligned.

Models are made from your own game files. Keep them on your own console.
"""
import argparse
import concurrent.futures
import os
import struct
import sys

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import char3ds  # noqa: E402  pylint: disable=wrong-import-position
import gear3ds  # noqa: E402  pylint: disable=wrong-import-position
import xidat  # noqa: E402  pylint: disable=wrong-import-position
import xifiles  # noqa: E402  pylint: disable=wrong-import-position

MODELS = 4500
# (first model, the file number of the first model) for each range
RANGES = ((3500, 101739), (3000, 99907), (1500, 51795), (0, 1300))
# the motions, in platforms/3ds/gear.h's order: idle, walk, run, the
# battle stance, three attacks, a hit from the front, dying and dead,
# three a player's alone (None), then casting: its start, while it lasts,
# its end
MOTIONS = ('idl0', 'wlk0', 'run0', 'btl0', 'at00', 'at10', 'at20', 'dfi0',
           'ded0', 'cor0', None, None, None, 'ma00', 'ma10', 'ma20')
STANDS_IN = 3  # the motions before this one are the idle when missing


def model_file(model):
    for first, base in RANGES:
        if model >= first:
            return base + model - first
    return None


def empty_layer(nbones):
    return struct.pack('<I', 1) + bytes(nbones + (-nbones % 4))


def race_blob(data, skel):
    """The model's own race file: its motions, in layer 0."""
    motions = {n: xidat.read_mo2(data, at)
               for at, n, typ, _ in xidat.chunks(data) if typ == 0x2b}
    idle = motions.get('idl0') or next(iter(motions.values()), None)
    out = bytearray(b'XR3R0002')
    out += struct.pack('<3I', len(skel), len(MOTIONS), len(gear3ds.LAYERS))
    out += struct.pack(f'<{len(skel)}I', *(p for p, _, _, _ in skel))
    for _, _, q, t in skel:
        out += struct.pack('<10f', *q, *t, 1.0, 1.0, 1.0)
    for k, name in enumerate(MOTIONS):
        m = motions.get(name) if name else None
        m = m or (idle if k < STANDS_IN else None)
        if m is None:
            out += struct.pack('<If', 0 if k >= STANDS_IN else 1, 1.0)
            out += b''.join(empty_layer(len(skel))
                            for _ in gear3ds.LAYERS)
            continue
        out += struct.pack('<If', m['frames'], m['speed'])
        out += gear3ds.layer_blob(skel, m)
        out += b''.join(empty_layer(len(skel))
                        for _ in gear3ds.LAYERS[1:])
    return bytes(out)


def model_blob(data):
    """A model's piece and race file in one, or None without a model."""
    skel = gear3ds.skeleton_of(data)
    if not skel:
        return None
    rest = xidat.pose(skel, [], 0, list(char3ds.IDENT), 'motion*rest')
    piece = gear3ds.piece(data, rest)
    if piece is None:
        return None
    race = race_blob(data, skel)
    head = 8 + 16
    piece_at = head + (-head % 16)
    race_at = piece_at + len(piece) + (-len(piece) % 16)
    out = bytearray(b'XM3M0001')
    out += struct.pack('<4I', piece_at, len(piece), race_at, len(race))
    out += bytes(piece_at - len(out))
    out += piece
    out += bytes(race_at - len(out))
    out += race
    return bytes(out)


_FILES = {}


def _start(game):
    _FILES['files'] = xifiles.Files(game)


def _one(model):
    files = _FILES['files']
    path = files.path(model_file(model))
    if not path or not os.path.exists(path):
        return model, None
    with open(path, 'rb') as f:
        data = f.read()
    try:
        return model, model_blob(data)
    except (struct.error, IndexError, ValueError, KeyError):
        return model, None


def main():
    ap = argparse.ArgumentParser(
        description=__doc__.split('\n', maxsplit=1)[0])
    ap.add_argument('game')
    ap.add_argument('--out', required=True)
    ap.add_argument('--jobs', type=int, default=os.cpu_count() or 4)
    args = ap.parse_args()
    made = {}
    with concurrent.futures.ProcessPoolExecutor(
            args.jobs, initializer=_start, initargs=(args.game,)) as ex:
        for model, blob in ex.map(_one, range(MODELS), chunksize=16):
            if blob:
                made[model] = blob
    os.makedirs(args.out, exist_ok=True)
    at = 16 + 12 * len(made)
    at += -at % 16
    index, body = bytearray(), bytearray()
    for model in sorted(made):
        blob = made[model]
        index += struct.pack('<3I', model, at + len(body), len(blob))
        body += blob
        body += bytes(-len(body) % 16)
    path = os.path.join(args.out, 'model.pak')
    with open(path, 'wb') as f:
        f.write(b'XMPK0001' + struct.pack('<2I', len(made), 0))
        f.write(index)
        f.write(bytes(at - 16 - len(index)))
        f.write(body)
    print(f'{len(made)} models of {MODELS} numbers, '
          f'{(at + len(body)) // 2**20} MB in {path}')


if __name__ == '__main__':
    main()
