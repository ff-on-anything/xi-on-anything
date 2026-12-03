"""Item names and what gear fits, for the 3DS client, from the game's
item files.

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

The fifth string is the item's description, or a piece of gear's
stats. An 0xEF before a byte from 0x1F to 0x26 is an element's mark,
written here as the element's name.

  <out>/descs.bin   "XI3I0001" and as items.bin, each item's description

Gear has these after its number and four more words: its level (16
bits at +0x0E), the slots it fits (16 bits at +0x10, bit n the slot
0x050 numbers n: main, sub, range, ammo, head, body, hands, legs, feet,
neck, waist, two ears, two rings, back), the races (16 bits at +0x12,
bit n race n, 0 for any) and the jobs (32 bits at +0x14, bit n job n).
Checked against LandSandBoat's item_equipment table: 15,359 of its
15,528 items agree, and its jobs are these shifted down a bit. Every
item has its flags at +0x04 (0x8000 Rare, 0x4000 Ex), and a weapon its
skill at +0x22 (3,813 of LandSandBoat's 3,899 weapons agree).

  <out>/equip.bin   "XE3E0002", the items, then each item by number:
                    its number, slots (0 for an item that is not gear),
                    races and level (16 bits each), jobs (32 bits),
                    flags (16 bits), skill (8 bits) and a byte of nothing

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


ELEMENTS = ('Fire', 'Ice', 'Wind', 'Earth', 'Lightning', 'Water', 'Light',
            'Dark')
DESCRIPTION = 4


def strings(item):
    """The item's strings, by their place in its table; None for numbers."""
    for at in range(8, 400, 4):
        count = struct.unpack_from('<I', item, at)[0]
        if not 1 <= count <= 12 or \
                struct.unpack_from('<I', item, at + 4)[0] != 4 + 8 * count:
            continue
        out = []
        for k in range(count):
            off, kind = struct.unpack_from('<II', item, at + 4 + 8 * k)
            if kind:
                out.append(None)
                continue
            text = at + off
            while text < len(item) and item[text] < 0x20:
                text += 1
            end = item.find(0, text)
            out.append(item[text:end] if end > text else b'')
        return out
    return []


def readable(raw):
    """A description's bytes as text, its elements' marks as names."""
    out, k = [], 0
    while k < len(raw):
        if raw[k] == 0xEF and k + 1 < len(raw) and \
                0x1F <= raw[k + 1] <= 0x26:
            out.append(ELEMENTS[raw[k + 1] - 0x1F])
            k += 2
            continue
        out.append(raw[k:k + 1].decode('latin-1'))
        k += 1
    return ''.join(out).strip()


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


GEAR = 0x0E  # level, slots, races, then jobs
FLAGS, SKILL = 0x04, 0x22
MOST_LEVEL = 150  # past it, the words are not gear's


def items(files):
    """Each item's name, description and (slots, races, level, jobs,
    flags, skill), the first four 0 for an item that is not gear."""
    found, gear, descs = {}, {}, {}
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
            if not name or name == '.':
                continue
            key = struct.unpack_from('<I', item, 0)[0] & 0xffff
            found[key] = name
            texts = strings(item)
            if len(texts) > DESCRIPTION and texts[DESCRIPTION]:
                descs[key] = readable(texts[DESCRIPTION])
            level, slots, races = struct.unpack_from('<3H', item, GEAR)
            jobs = struct.unpack_from('<I', item, GEAR + 6)[0]
            flags = struct.unpack_from('<H', item, FLAGS)[0]
            if not slots or level > MOST_LEVEL:
                slots, races, level, jobs = 0, 0, 0, 0
            gear[key] = (slots, races, level, jobs, flags,
                         item[SKILL] if slots & 3 else 0)
    return found, gear, descs


def write_names(path, found):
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
    found, gear, descs = items(xifiles.Files(args.game))
    os.makedirs(args.out, exist_ok=True)
    write_names(os.path.join(args.out, 'items.bin'), found)
    write_names(os.path.join(args.out, 'descs.bin'), descs)
    with open(os.path.join(args.out, 'equip.bin'), 'wb') as f:
        f.write(b'XE3E0002' + struct.pack('<I', len(gear)))
        for number in sorted(gear):
            f.write(struct.pack('<4HIHBx', number, *gear[number]))
    print(f'{len(found)} item names, '
          f'{sum(1 for g in gear.values() if g[0])} pieces of gear in '
          f'{args.out}')


if __name__ == '__main__':
    main()
