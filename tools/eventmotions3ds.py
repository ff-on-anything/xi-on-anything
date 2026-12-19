"""The actions event scripts play on characters, for the 3DS client.

  py -3.12 tools/eventmotions3ds.py <game folder> --out <folder> [--jobs N]

Opcode 0x66 plays an action on a character of a player race: a value
names its files, and four letters at +11 a scheduler in them. As the PC
client reads them (FFXiMain 0x100d1f70 in build 30251227_0), the files
are the same for every race:

  value under 70    FIRST + value, its third layer in ARMS + value
  70 to 139         61241, 61381 (each + value - 70)
  140 to 209        87825, 87965 (each + value - 140)
  210 to 279        102239, 102379 (each + value - 210)

(The client takes the third layer from 70 files before ARMS for some
characters; the viewer leaves those arms out.) A scheduler plays its
motions one after another (gear3ds.scheduler_motions); each is a
motion's 3 letters with its layer's digit after.

  <out>/race/<race>.xv   "XR3V0001", the count, then each action (by
                         value, then name): its value (32 bits), its
                         name (4 bytes), where it starts and its bytes;
                         then the actions, each a motion as the race
                         file has them (gear3ds.motion_blob)

Made from your own game files. Keep them on your own console.
"""
import argparse
import concurrent.futures
import os
import struct
import sys

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import gear3ds  # noqa: E402  pylint: disable=wrong-import-position
import xidat3ds as xidat  # noqa: E402  pylint: disable=wrong-import-position
import xifiles3ds as xifiles  # noqa: E402  pylint: disable=wrong-import-position

MAGIC = b'XR3V0001'
VALUES = 280
# (first value, the main file of it, its third layer's file)
RANGES = ((210, 102239, 102379), (140, 87825, 87965), (70, 61241, 61381),
          (0, 32712, 32852))
SCHEDULER = 0x07


def files_of(value):
    """An action value's main file and its third layer's."""
    for first, start, arms in RANGES:
        if value >= first:
            return start + value - first, arms + value - first
    return None


def read(files, number):
    path = files.path(number)
    return gear3ds.read(path) if path and os.path.exists(path) else b''


def action(data, arms, name, skel):
    """A scheduler's motions one after another, in its layers, as a
    race file's motion; None when it plays none."""
    # pylint: disable=protected-access
    found = [[gear3ds._motion(data, f'{m}{layer}') for layer in (0, 1)] +
             [gear3ds._motion(arms, f'{m}2') if arms else None]
             for m in gear3ds.scheduler_motions(data, name)]
    found = [layers for layers in found if any(layers)]
    if not found:
        return None
    speed = next(m['speed'] for layers in found for m in layers if m)
    lengths = [max(gear3ds._resample(m, speed)['frames']
                   for m in layers if m) for layers in found]
    layers = [gear3ds.join([x[k] for x in found], lengths, speed)
              for k in range(3)]
    return gear3ds.motion_blob(skel, layers + [None])


def race_actions(game, race):
    """A race's actions: [(value, name, blob)] by value and name."""
    files, client = xifiles.Files(game), xifiles.Client()
    skel = gear3ds.skeleton_of(read(files, client.race_files[race]))
    out = []
    for value in range(VALUES):
        number, arms_number = files_of(value)
        data = read(files, number)
        if not data:
            continue
        arms = read(files, arms_number)
        names = sorted({n for _, n, typ, _ in xidat.chunks(data)
                        if typ == SCHEDULER and len(n) == 4})
        for name in names:
            blob = action(data, arms, name, skel)
            if blob:
                out.append((value, name.encode('latin-1'), blob))
    return out


def pack(actions):
    at = len(MAGIC) + 4 + 16 * len(actions)
    out = bytearray(MAGIC + struct.pack('<I', len(actions)))
    for value, name, blob in actions:
        out += struct.pack('<I', value) + name + struct.pack('<2I', at,
                                                              len(blob))
        at += len(blob)
    for _, _, blob in actions:
        out += blob
    return bytes(out)


def _one(args):
    game, race = args
    return race, pack(race_actions(game, race))


def main():
    ap = argparse.ArgumentParser(
        description=__doc__.split('\n', maxsplit=1)[0])
    ap.add_argument('game')
    ap.add_argument('--out', required=True)
    ap.add_argument('--jobs', type=int, default=os.cpu_count() or 4)
    args = ap.parse_args()
    os.makedirs(os.path.join(args.out, 'race'), exist_ok=True)
    with concurrent.futures.ProcessPoolExecutor(args.jobs) as ex:
        for race, blob in ex.map(_one, [(args.game, r) for r in range(1, 9)]):
            path = os.path.join(args.out, 'race', f'{race}.xv')
            with open(path, 'wb') as f:
                f.write(blob)
            print(f'race {race}: {len(blob) // 2**20} MB in {path}')


if __name__ == '__main__':
    main()
