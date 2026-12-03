"""The game's cutscene cameras, for the 3DS client.

  py -3.12 tools/cutscenes3ds.py <game folder> --out <folder>

An event script starts a cutscene with opcode 0x45: a schedule, by its
four letters, from file 30704 + n (n past 300 is 25937 more, past 600
39643 more), where n is the script's operand. In that file each
schedule is a chunk of type 0x07 and each camera path one of type 0x06.

A schedule (from +0x10): where its commands start, two words, and how
long it runs in ticks. Its commands are in 4-byte units, each a kind
and a length (in units): 0x01 starts it, 0x04 plays a chunk for the
ticks in its +6 (16 bits), by the chunk's four letters at +8 (here,
those of camera paths), 0x00 ends it. The paths play one after another.

A camera path: how many keys at +0x10, then 0x30 bytes a key from +0x20:
where the camera is (3 floats), a fourth not used here, where it looks
(3 floats), one not used, and when the key is, from 0 at the path's
start to 1 at its end.

  <out>/zones/cut<n>.bin   "XC3T0001", the schedules (32 bits), then
                           each: its four letters, its paths (32 bits),
                           then each path: its ticks and keys (16 bits
                           each), then each key: x, y, z, look x, y, z,
                           when (floats)

Made from your own game files. Keep them on your own console.
"""
import argparse
import os
import struct
import sys

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import xidat  # noqa: E402  pylint: disable=wrong-import-position
import xifiles  # noqa: E402  pylint: disable=wrong-import-position

BASE = 30704
SCHEDULE, CAMERA = 0x07, 0x06
PLAY, END = 0x04, 0x00
MOST = 1000


def file_of(n):
    if n >= 600:
        return BASE + n + 39643
    if n >= 300:
        return BASE + n + 25937
    return BASE + n


def camera_path(b):
    """A camera chunk's keys: (eye, at, when)."""
    count = struct.unpack_from('<I', b, 0x10)[0]
    keys = []
    for k in range(count):
        at = 0x20 + 0x30 * k
        if at + 0x30 > len(b):
            break
        v = struct.unpack_from('<12f', b, at)
        keys.append((v[0:3], v[4:7], v[8]))
    return keys


def schedule_paths(b):
    """A schedule's camera paths, in order: (four letters, ticks)."""
    if len(b) < 0x20:
        return []
    at = struct.unpack_from('<I', b, 0x10)[0]
    out = []
    while 0 <= at < len(b) - 4:
        kind, units = b[at], b[at + 1]
        if kind == END or units == 0:
            break
        if kind == PLAY and at + 12 <= len(b):
            ticks = struct.unpack_from('<H', b, at + 6)[0]
            out.append((bytes(b[at + 8:at + 12]), ticks))
        at += 4 * units
    return out


def cutscenes(data):
    """Each schedule's paths, with the camera paths' keys."""
    schedules, paths = {}, {}
    for at, name, kind, size in xidat.chunks(data):
        body = data[at + 16:at + size]
        key = name.encode('latin-1')[:4]
        if kind == SCHEDULE:
            schedules[key] = schedule_paths(body)
        elif kind == CAMERA:
            paths[key] = camera_path(body)
    out = {}
    for name, plays in schedules.items():
        found = [(ticks, paths[p]) for p, ticks in plays
                 if p in paths and paths[p]]
        if found:
            out[name] = found
    return out


def write(path, found):
    body = bytearray(b'XC3T0001' + struct.pack('<I', len(found)))
    for name in sorted(found):
        body += name.ljust(4, b'\0')[:4]
        body += struct.pack('<I', len(found[name]))
        for ticks, keys in found[name]:
            body += struct.pack('<2H', ticks, len(keys))
            for eye, look, when in keys:
                body += struct.pack('<7f', *eye, *look, when)
    with open(path, 'wb') as f:
        f.write(body)


def main():
    ap = argparse.ArgumentParser(
        description=__doc__.split('\n', maxsplit=1)[0])
    ap.add_argument('game')
    ap.add_argument('--out', required=True)
    args = ap.parse_args()
    files = xifiles.Files(args.game)
    out = os.path.join(args.out, 'zones')
    os.makedirs(out, exist_ok=True)
    made = scenes = 0
    for n in range(MOST):
        path = files.path(file_of(n))
        if not path or not os.path.exists(path):
            continue
        with open(path, 'rb') as f:
            found = cutscenes(f.read())
        if not found:
            continue
        write(os.path.join(out, f'cut{n}.bin'), found)
        made += 1
        scenes += len(found)
    print(f'{scenes} cutscenes in {made} files, in {out}')


if __name__ == '__main__':
    main()
