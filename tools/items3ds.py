"""Item names for the 3DS client, from the game's item files.

  py -3.12 tools/items3ds.py <game folder> --out <folder>

The item files (73 to 77, 91, and 55667 to 55671 but 55669) are 0xC00
bytes an item, each byte turned right by 5 bits. An item starts with
its number (32 bits), and somewhere after its fixed fields comes a
string table: a count, then a word pair a string (its offset from the
table, a kind). The first string is the name; its offset is 4 + 8 times
the count, just past the table, which is how the table is found. The
text follows a few words of its own head, up to a zero.

  <out>/items.bin   "XI3I0001", the items, then each item's number (16
                    bits, 16 bits of nothing) and where its name starts,
                    by number, then the names, each ending in a zero

Made from your own game files. Keep them on your own console.
"""
import argparse
import os
import struct
import sys

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import xifiles  # noqa: E402  pylint: disable=wrong-import-position

FILES = (73, 74, 75, 76, 77, 91, 55667, 55668, 55670, 55671)
ITEM = 0xC00


def unturn(data):
    return bytes(((b >> 5) | (b << 3)) & 0xff for b in data)


def name_of(item):
    """An item's name, or None."""
    for at in range(8, 400, 4):
        count = struct.unpack_from('<I', item, at)[0]
        if not 1 <= count <= 12 or \
                struct.unpack_from('<I', item, at + 4)[0] != 4 + 8 * count:
            continue
        text = at + 4 + 8 * count
        while text < len(item) and item[text] < 0x20:
            text += 1
        end = item.find(0, text)
        return item[text:end].decode('latin-1') if end > text else None
    return None


def names(files):
    out = {}
    for number in FILES:
        path = files.path(number)
        if not path or not os.path.exists(path):
            continue
        with open(path, 'rb') as f:
            data = unturn(f.read())
        for at in range(0, len(data) - ITEM + 1, ITEM):
            item = data[at:at + ITEM]
            name = name_of(item)
            # an unused number's name is a dot
            if name and name != '.':
                out[struct.unpack_from('<I', item, 0)[0] & 0xffff] = name
    return out


def main():
    ap = argparse.ArgumentParser(
        description=__doc__.split('\n', maxsplit=1)[0])
    ap.add_argument('game')
    ap.add_argument('--out', required=True)
    args = ap.parse_args()
    found = names(xifiles.Files(args.game))
    index, text = bytearray(), bytearray()
    for number in sorted(found):
        index += struct.pack('<HHI', number, 0, len(text))
        text += found[number].encode('latin-1') + b'\0'
    os.makedirs(args.out, exist_ok=True)
    with open(os.path.join(args.out, 'items.bin'), 'wb') as f:
        f.write(b'XI3I0001' + struct.pack('<I', len(found)) + index + text)
    print(f'{len(found)} item names in {args.out}')


if __name__ == '__main__':
    main()
