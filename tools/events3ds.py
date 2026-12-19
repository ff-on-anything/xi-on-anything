"""Each zone's event scripts and English dialogue, for the 3DS client.

  py -3.12 tools/events3ds.py <game folder> --out <folder>

A zone's events are file 5820 + its number, its English lines file
6420 + its number and its NPCs' names 6720 + its number; from zone 256
on, 84735 +, 85335 + and 86235 + its number. They are copied as they are
(platforms/3ds/event.c reads the first two, zone_main.c the names).
Aht Urhgan Whitegate has a second set: half its events are in file
57881, their English lines in 57945 (SECOND_SETS):

  <out>/zones/<zone>.evt   the event scripts
  <out>/zones/<zone>.msg   the dialogue
  <out>/zones/<zone>.npc   32 bytes an NPC: its name (28 bytes, ending
                           in a zero) and its id
  <out>/zones/<zone>_2.evt, <zone>_2.msg   the second set, if any

Made from your own game files. Keep them on your own console.
"""
import argparse
import os
import shutil
import struct
import sys

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import xifiles3ds as xifiles  # noqa: E402  pylint: disable=wrong-import-position

ZONES = 300
# zones whose events are in two files, each with its own dialogue: the
# second set's event file and English dialogue file. Found by looking
# through every file for event blocks of the zone's NPCs.
SECOND_SETS = {50: (57881, 57945)}


def numbers(zone):
    """The zone's event, dialogue and NPC name file numbers."""
    if zone < 256:
        return 5820 + zone, 6420 + zone, 6720 + zone
    return 84735 + zone, 85335 + zone, 86235 + zone


def is_events(path):
    """A count of blocks whose sizes add up to the rest of the file."""
    with open(path, 'rb') as f:
        data = f.read()
    if len(data) < 4:
        return False
    count = struct.unpack_from('<I', data, 0)[0]
    if not 0 < count < 4096 or 4 + 4 * count > len(data):
        return False
    sizes = struct.unpack_from(f'<{count}I', data, 4)
    return 4 + 4 * count + sum(sizes) == len(data)


def is_dialogue(path):
    with open(path, 'rb') as f:
        head = f.read(4)
    return len(head) == 4 and \
        struct.unpack('<I', head)[0] & 0xF0000000 == 0x10000000


def main():
    ap = argparse.ArgumentParser(
        description=__doc__.split('\n', maxsplit=1)[0])
    ap.add_argument('game')
    ap.add_argument('--out', required=True)
    args = ap.parse_args()
    files = xifiles.Files(args.game)
    out = os.path.join(args.out, 'zones')
    os.makedirs(out, exist_ok=True)
    zones = size = 0
    for zone in range(ZONES):
        events, lines, npcs = (files.path(n) for n in numbers(zone))
        if not events or not lines or not os.path.exists(events) or \
                not os.path.exists(lines) or not is_events(events) or \
                not is_dialogue(lines):
            continue
        copies = [(events, 'evt'), (lines, 'msg')]
        if npcs and os.path.exists(npcs) and os.path.getsize(npcs) % 32 == 0:
            copies.append((npcs, 'npc'))
        for src, ext in copies:
            dst = os.path.join(out, f'{zone}.{ext}')
            shutil.copyfile(src, dst)
            size += os.path.getsize(dst)
        second = [files.path(n) for n in SECOND_SETS.get(zone, ())]
        found = len(second) == 2 and all(p and os.path.exists(p)
                                         for p in second)
        if found and is_events(second[0]) and is_dialogue(second[1]):
            for src, ext in zip(second, ('evt', 'msg')):
                dst = os.path.join(out, f'{zone}_2.{ext}')
                shutil.copyfile(src, dst)
                size += os.path.getsize(dst)
        zones += 1
    print(f'{zones} zones, {size / 1e6:.1f} MB in {out}')


if __name__ == '__main__':
    main()
