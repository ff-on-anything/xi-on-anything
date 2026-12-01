"""Spell and ability names for the 3DS client, from the game's files.

  py -3.12 tools/skills3ds.py <game folder> --out <folder>

The names are in two string tables ("d_msg" files): 55702 the spells'
and 55701 the abilities'. Each is a 64-byte head (the size of an entry
at +32, the entries at +40), then entries of that size, an entry's
number its spell's or ability's, its name 40 bytes in. An ability's
entry is its weapon skill's number, or 512 and its job ability's.

  <out>/spells.bin, <out>/abilities.bin   as tools/items3ds.py's
                                          items.bin, by entry

Made from your own game files. Keep them on your own console.
"""
import argparse
import os
import struct
import sys

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import xifiles  # noqa: E402  pylint: disable=wrong-import-position

TABLES = (('spells.bin', 55702), ('abilities.bin', 55701))
NAME_AT = 40


def names(data):
    size, count = struct.unpack_from('<I', data, 32)[0], \
        struct.unpack_from('<I', data, 40)[0]
    out = {}
    for k in range(count):
        entry = data[64 + k * size:64 + (k + 1) * size]
        name = entry[NAME_AT:].split(b'\0')[0]
        # an unused entry's name is a dot
        if name and name != b'.':
            out[k] = name.decode('latin-1')
    return out


def write(path, found):
    index, text = bytearray(), bytearray()
    for number in sorted(found):
        index += struct.pack('<HHI', number, 0, len(text))
        text += found[number].encode('latin-1') + b'\0'
    with open(path, 'wb') as f:
        f.write(b'XI3I0001' + struct.pack('<I', len(found)) + index + text)


def main():
    ap = argparse.ArgumentParser(
        description=__doc__.split('\n', maxsplit=1)[0])
    ap.add_argument('game')
    ap.add_argument('--out', required=True)
    args = ap.parse_args()
    files = xifiles.Files(args.game)
    os.makedirs(args.out, exist_ok=True)
    for name, number in TABLES:
        with open(files.path(number), 'rb') as f:
            found = names(f.read())
        write(os.path.join(args.out, name), found)
        print(f'{len(found)} names in {name}')


if __name__ == '__main__':
    main()
