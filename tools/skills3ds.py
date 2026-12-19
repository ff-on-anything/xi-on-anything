"""Spell and ability names for the 3DS client, from the game's files.

  py -3.12 tools/skills3ds.py <game folder> --out <folder>

The names are in two string tables ("d_msg" files): 55702 the spells'
and 55701 the abilities'. Each is a 64-byte head (the size of an entry
at +32, the entries at +40), then entries of that size, an entry's
number its spell's or ability's, its name 40 bytes in. An ability's
entry is its weapon skill's number, or 512 and its job ability's.

Key items' and zones' names are in tables of the same kind, written
another way: every byte after the 64-byte head is turned over (xor 0xFF,
when the byte at +0x0A is 1). 55695 has the key items in entries of a
fixed size; 55465 the zones', each entry where an index says (a word of
where, a word of how long, from the word at +28 on), the entries after
it. An entry is a count of fields, then a word pair a field (where it
is in the entry, its kind: 0 text, 1 a number). A text's letters are 28
bytes on from where its field is. A key item's first field is its
number; a zone's entry is its zone's.

  <out>/spells.bin, <out>/abilities.bin,  as tools/items3ds.py's
  <out>/keyitems.bin, <out>/zones.bin     items.bin, by number

What a spell costs and who learns it is in file 86, a record of 0x400
bytes a spell, each byte of it turned right by as many bits as make its
first two bytes the record's number. In a record: its number (16 bits),
its type, element, targets and skill (16 bits each), its MP (16 bits),
its casting time and its recast in quarter seconds (8 bits each), then
from +0x0E a byte a job (job n's at +0x0E + n), the level it learns the
spell at (0xFF: it does not). The English description is at +0xD1.

  <out>/spellinfo.bin   "XS3S0002", how many, then each spell: its
                        number, MP (16 bits each), casting time, recast,
                        element, skill (8 bits each), the 24 jobs' levels,
                        then who it may target (16 bits: 1 us, 2 a
                        player, 4 our party, 8 our alliance, 0x10 an
                        NPC, 0x20 an enemy)
  <out>/spelldescs.bin  as items.bin, each spell's description

Abilities are in file 85 the same way: its number, a byte of type and
one of icon, its MP (16 bits at +4), its recast timer (16 bits at +6:
the id 0x119 names it by), who it may target (16 bits at +8, as a
spell's), then its name at +0x0A and its description at +0x2A. Its
number is a job ability's (0 to 511) or a pet's command's (512 to 767),
or 768 and a weapon skill's.

  <out>/abilityinfo.bin   "XA3I0001", how many, then each job ability
                          and pet command by its number (16 bits, as
                          the 3DS uses it): who it may target (16
                          bits), its recast timer and a byte of nothing

  <out>/abilitydescs.bin  as items.bin, by abilities.bin's numbers
                          (512 and a job ability's or pet command's, a
                          weapon skill's own), each one's description
                          after its MP, when it costs any

Merits' names are in 55686, a turned-over table of the kind above,
one text field an entry: a merit's name at its number (a category's
0x40 step and twice its place there), its description at the number
after, and category n's name and description at 2n and 2n + 1. Unused
entries are named "MeripoName" or "Meripo".

  <out>/merits.bin      as items.bin, by those numbers

Job points' names are in 55694, the same way: job point n (its job
times 32 and its place) named at 2n, described at 2n + 1, and job j's
name at 2j.

  <out>/jobpoints.bin   as items.bin, by those numbers

Made from your own game files. Keep them on your own console.
"""
import argparse
import os
import struct
import sys

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import xifiles3ds as xifiles  # noqa: E402  pylint: disable=wrong-import-position

TABLES = (('spells.bin', 55702), ('abilities.bin', 55701))
NAME_AT = 40
KEY_ITEMS, ZONES, MERITS, JOB_POINTS = 55695, 55465, 55686, 55694
SPELL_DATA, SPELL = 86, 0x400
JOBS = 24
DESC_AT, DESC_SIZE = 0xD1, 0x80
ABILITY_DATA = 85
ABILITY_DESC_AT, ABILITY_DESC_SIZE = 0x2A, 0x100
WEAPON_SKILLS = 768
HEAD = 64
TEXT_AT = 28
TEXT, NUMBER = 0, 1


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


def entries(data):
    """Each entry of a turned-over table, in order."""
    inverted = data[10] == 1
    index_size = struct.unpack_from('<I', data, 28)[0]
    size = struct.unpack_from('<I', data, 32)[0]
    count = struct.unpack_from('<I', data, 40)[0]
    body = bytes(b ^ 0xFF for b in data[HEAD:]) if inverted else data[HEAD:]
    if size:
        return [body[k * size:(k + 1) * size] for k in range(count)]
    out = []
    for k in range(index_size // 8):
        at, length = struct.unpack_from('<II', body, 8 * k)
        out.append(body[index_size + at:index_size + at + length])
    return out


def fields(entry):
    """(kind, value) of each field: a text's letters, or a number."""
    count = struct.unpack_from('<I', entry, 0)[0]
    out = []
    for k in range(min(count, 64)):
        at, kind = struct.unpack_from('<II', entry, 4 + 8 * k)
        if kind == NUMBER and at + 4 <= len(entry):
            out.append((NUMBER, struct.unpack_from('<I', entry, at)[0]))
        elif kind == TEXT and at + TEXT_AT <= len(entry):
            text = entry[at + TEXT_AT:].split(b'\0')[0]
            out.append((TEXT, text.decode('latin-1')))
    return out


def key_item_names(data):
    out = {}
    for entry in entries(data):
        f = fields(entry)
        numbers = [v for k, v in f if k == NUMBER]
        texts = [v for k, v in f if k == TEXT and v]
        if numbers and texts and numbers[0] < 0x10000:
            out[numbers[0]] = texts[0]
    return out


def zone_names(data):
    out = {}
    for number, entry in enumerate(entries(data)):
        texts = [v for k, v in fields(entry) if k == TEXT and v]
        if texts:
            out[number] = texts[0]
    return out


def turned(block, number):
    """The block turned right by the bits that make it start with its
    number, or None."""
    for r in range(8):
        t = bytes(((x >> r) | (x << (8 - r))) & 0xFF for x in block)
        if struct.unpack_from('<H', t, 0)[0] == number:
            return t
    return None


def spell_info(data):
    """Each spell's (number, mp, cast, recast, element, skill, levels,
    targets) and its description."""
    info, descs = [], {}
    for k in range(1, len(data) // SPELL):
        r = turned(data[k * SPELL:(k + 1) * SPELL], k)
        if r is None:
            continue
        element, targets, skill, mp = struct.unpack_from('<4H', r, 4)
        levels = r[0x0E:0x0E + JOBS]
        if all(v == 0xFF for v in levels):
            continue
        info.append((k, mp, r[0x0C], r[0x0D], element & 0xFF,
                     skill & 0xFF, levels, targets))
        text = r[DESC_AT:DESC_AT + DESC_SIZE].split(b'\0')[0]
        if text:
            descs[k] = text.decode('latin-1')
    return info, descs


def ability_info(data):
    """Each job ability's and pet command's (number, targets, timer)."""
    out = []
    for k in range(min(len(data) // SPELL, 768)):
        r = turned(data[k * SPELL:(k + 1) * SPELL], k)
        if r is None:
            continue
        timer, targets = struct.unpack_from('<2H', r, 6)
        out.append((k, targets, timer & 0xFF))
    return out


def ability_descs(data):
    """Each ability's description, by abilities.bin's number."""
    out = {}
    for k in range(len(data) // SPELL):
        r = turned(data[k * SPELL:(k + 1) * SPELL], k)
        if r is None:
            continue
        text = r[ABILITY_DESC_AT:ABILITY_DESC_AT + ABILITY_DESC_SIZE]
        text = text.split(b'\0')[0].decode('latin-1')
        mp = struct.unpack_from('<H', r, 4)[0]
        if not text:
            continue
        key = k - WEAPON_SKILLS if k >= WEAPON_SKILLS else k + 512
        out[key] = f'MP {mp}\n{text}' if mp else text
    return out


def merit_names(data):
    out = {}
    for k, entry in enumerate(entries(data)):
        text = [v for kind, v in fields(entry) if kind == TEXT]
        if text and text[0] not in ('', '0') and \
                not text[0].startswith('Meripo'):
            out[k] = text[0]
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
    with open(files.path(SPELL_DATA), 'rb') as f:
        info, descs = spell_info(f.read())
    with open(os.path.join(args.out, 'spellinfo.bin'), 'wb') as f:
        f.write(b'XS3S0002' + struct.pack('<I', len(info)))
        for (number, mp, cast, recast, element, skill, levels,
             targets) in info:
            f.write(struct.pack('<2H4B', number, mp, cast, recast, element,
                                skill) + levels + struct.pack('<H', targets))
    write(os.path.join(args.out, 'spelldescs.bin'), descs)
    with open(files.path(ABILITY_DATA), 'rb') as f:
        data = f.read()
    found = ability_descs(data)
    write(os.path.join(args.out, 'abilitydescs.bin'), found)
    abilities = ability_info(data)
    with open(os.path.join(args.out, 'abilityinfo.bin'), 'wb') as f:
        f.write(b'XA3I0001' + struct.pack('<I', len(abilities)))
        for number, targets, timer in abilities:
            f.write(struct.pack('<2HBx', number, targets, timer))
    print(f"{len(abilities)} abilities' targets and timers")
    print(f'{len(found)} abilities\' descriptions')
    print(f'{len(info)} spells\' costs and levels')
    for name, number, read in (('keyitems.bin', KEY_ITEMS, key_item_names),
                               ('zones.bin', ZONES, zone_names),
                               ('merits.bin', MERITS, merit_names),
                               ('jobpoints.bin', JOB_POINTS, merit_names)):
        with open(files.path(number), 'rb') as f:
            found = read(f.read())
        write(os.path.join(args.out, name), found)
        print(f'{len(found)} names in {name}')


if __name__ == '__main__':
    main()
