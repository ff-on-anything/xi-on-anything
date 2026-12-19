"""Which models share a skeleton and motions, for the 3DS viewer.

The viewer draws a character whose model has no room yet with one
already made from the same race file (a Quadav of another colour), as
its skeleton and motions are the same. This reads model.pak
(tools/model3ds.py) and writes beside it:

  families.bin  "XMFA0001", how many models (the highest number plus
                one), then a 16-bit family for each model number: the
                same for models whose race files are the same, 0 for a
                model not in the pack.

Usage: families3ds.py <out>, the folder holding model.pak.
"""
import argparse
import hashlib
import os
import struct


def families(pak):
    """Each model number's family, from model.pak's bytes."""
    count = struct.unpack_from('<I', pak, 8)[0]
    family, seen = {}, {}
    for i in range(count):
        number, at, size = struct.unpack_from('<3I', pak, 16 + 12 * i)
        entry = pak[at:at + size]
        if entry[:8] != b'XM3M0001':
            continue
        _, _, race_at, race_size = struct.unpack_from('<4I', entry, 8)
        key = hashlib.sha1(entry[race_at:race_at + race_size]).digest()
        family[number] = seen.setdefault(key, len(seen) + 1)
    return family


def main():
    parser = argparse.ArgumentParser(
        description=__doc__.split('\n', maxsplit=1)[0])
    parser.add_argument('out', help='the folder holding model.pak')
    args = parser.parse_args()
    with open(os.path.join(args.out, 'model.pak'), 'rb') as f:
        family = families(f.read())
    most = max(family) + 1
    out = bytearray(b'XMFA0001' + struct.pack('<I', most))
    for n in range(most):
        out += struct.pack('<H', family.get(n, 0))
    path = os.path.join(args.out, 'families.bin')
    with open(path, 'wb') as f:
        f.write(out)
    print(f'{path}: {len(family)} models, '
          f'{len(set(family.values()))} families')


if __name__ == '__main__':
    main()
