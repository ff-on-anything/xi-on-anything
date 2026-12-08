"""Each zone's falling weather (rain, for now), for the 3DS client.

  py -3.12 tools/weather3ds.py <game folder> --out <folder> [--zones N...]

A zone file keeps each weather's look in a folder inside one named
"weat" (tools/sky3ds.py). Besides the sky's colours, a folder holds
particle generators (chunk type 0x05), the quads they draw (0x21) and
the quads' textures (0x20).

A generator (FFXiMain 0x1004a3a5, the interpreter 0x1004e6e0):

  +0x64  a random wait, +0x66 a wait (16 bits each): after making its
         particles it waits the wait, plus one, plus up to the random
         wait, in ticks (60 a second)
  +0x68  32 bits: with 0x20000000 set it makes (its low 9 bits)
         particles at once, else one
  +0x70  where each list of commands starts (32 bits each); the second
         list starts with a 32-byte head: where a particle starts from
         (3 floats at +4) and how many ticks it lives (a byte at +0x12)

A command is a word, its op (bits 0-7) and its length in words (bits
8-12), then its operands. Those read here: 0x01 the quad (its name at
+8; 4 in its first byte: the generator follows the camera), 0x02 its
velocity a tick and 0x03 its acceleration (3 floats each), 0x06 where
it starts, at a random distance up to the first float plus the second,
at two random angles each up to pi (0x10051cb4), 0x0F its size (3
floats) and 0x16 its colour (red, green, blue, alpha; 0x80 whole).
Without operands, 0x02 and 0x03 move it each tick. A generator with any
other command is left out, as what it does is not read yet.

A quad: its texture's 16-character name at +8, then from +0x1C six
vertices of 24 bytes (x, y, z, a colour, u, v), two triangles.

  <out>/zones/<zone>.wx   "XW3W0001", the textures and the generators
    (16 bits each), then each texture: its format (0 RGB565, 1 RGBA4),
    width, height and texel bytes (32 bits each) and its texels
    (tools/ui3ds.py's texture()); then each generator: its weather's
    folder (4 characters), its texture (32 bits), its quad's corners
    (x, y, u, v at the least x and y, then at the most: 8 floats), how
    many it makes at once, its wait, its random wait and its life
    (16 bits each), where it starts from (3 floats, from the camera),
    its velocity and acceleration (3 floats each), its random distance
    and the distance added (2 floats), its size (2 floats) and its
    colour (red, green, blue, alpha)

Made from your own game files. Keep them on your own console.
"""
import argparse
import os
import struct
import sys

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import sky3ds  # noqa: E402  pylint: disable=wrong-import-position
import ui3ds  # noqa: E402  pylint: disable=wrong-import-position
import xidat  # noqa: E402  pylint: disable=wrong-import-position
import xifiles  # noqa: E402  pylint: disable=wrong-import-position

MAGIC = b'XW3W0001'
ZONES = 300
FOLDER, END, GENERATOR, IMAGE, QUAD = 0x01, 0x00, 0x05, 0x20, 0x21
WEATHER = 'weat'
BURST = 0x20000000
FOLLOWS_CAMERA = 4
# the commands a generator here may hold (see the docstring); 0x0D,
# 0x1D, 0x50 and 0x56 are its bookkeeping between the lists
KNOWN = {0x00, 0x01, 0x02, 0x03, 0x06, 0x09, 0x0D, 0x0F, 0x16, 0x1D, 0x50,
         0x56}
HEAD = 32


def commands(b, start, end):
    """(op, operands) of the commands from start to end."""
    at = start
    while at + 4 <= end:
        word = struct.unpack_from('<I', b, at)[0]
        op, units = word & 0xff, (word >> 8) & 0x1f
        if units == 0:
            at += 4
            continue
        yield op, b[at + 4:at + 4 * units]
        at += 4 * units


def floats(b, n):
    return struct.unpack_from(f'<{n}f', b) if len(b) >= 4 * n else None


def generator(b):
    """A generator's settings as a dict, or None when it is not one
    that falls about the camera with only the commands read here."""
    if len(b) < 0x90:
        return None
    rnd, wait = struct.unpack_from('<2H', b, 0x64)
    flags = struct.unpack_from('<I', b, 0x68)[0]
    if not flags & BURST:
        return None
    offs = struct.unpack_from('<7I', b, 0x70)
    starts = sorted(set(o for o in offs if 0x80 <= o < len(b))) + [len(b)]
    head = offs[1]
    if not 0x80 <= head <= len(b) - HEAD:
        return None
    g = {'count': flags & 0x1ff, 'wait': wait, 'rnd': rnd,
         'life': b[head + 0x12], 'at': floats(b[head + 4:], 3),
         'vel': (0.0,) * 3, 'acc': (0.0,) * 3, 'ball': (0.0, 0.0),
         'size': (1.0, 1.0), 'colour': b'\x80\x80\x80\x80', 'quad': None}
    for slot, o in enumerate(offs):
        if not 0x80 <= o < len(b):
            continue
        end = starts[starts.index(o) + 1]
        for op, arg in commands(b, o + HEAD if slot == 1 else o, end):
            if op not in KNOWN:
                return None
            if op == 0x01 and len(arg) >= 12:
                if not arg[0] & FOLLOWS_CAMERA:
                    return None
                g['quad'] = arg[8:12].decode('latin-1')
            elif op == 0x02 and floats(arg, 3):
                g['vel'] = floats(arg, 3)
            elif op == 0x03 and floats(arg, 3):
                g['acc'] = floats(arg, 3)
            elif op == 0x06 and floats(arg, 2):
                g['ball'] = floats(arg, 2)
            elif op == 0x09 and any(floats(arg, 3) or ()):
                return None
            elif op == 0x0F and floats(arg, 2):
                g['size'] = floats(arg, 2)
            elif op == 0x16 and len(arg) >= 4:
                g['colour'] = bytes(arg[:4])
    if not g['quad'] or not g['count'] or not g['life']:
        return None
    return g


def quad(b):
    """A quad's texture name and corners: (name, (x, y, u, v) at the
    least x and y, the same at the most), or None."""
    if len(b) < 0x1C + 6 * 24:
        return None
    name = b[16:24].decode('latin-1').strip().lower()
    verts = [struct.unpack_from('<3fI2f', b, 0x1C + 24 * i)
             for i in range(6)]
    lo = min(verts, key=lambda v: (v[0], v[1]))
    hi = max(verts, key=lambda v: (v[0], v[1]))
    return name, (lo[0], lo[1], lo[4], lo[5], hi[0], hi[1], hi[4], hi[5])


def weather(data):
    """The zone file's generators that fall about the camera, each with
    its folder, quad and texture: (generators, {texture: rows})."""
    path, quads, images, found = [], {}, {}, []
    for at, name, kind, size in xidat.chunks(data):
        if kind == FOLDER:
            path.append(name.strip('\0'))
            continue
        if kind == END:
            if path:
                path.pop()
            continue
        if WEATHER not in path or path.index(WEATHER) + 1 >= len(path):
            continue
        folder = path[path.index(WEATHER) + 1][:4].ljust(4)
        b = data[at + 16:at + size]
        if kind == QUAD:
            quads[(folder, name)] = quad(b)
        elif kind == IMAGE:
            got = ui3ds.image_pixels(data, at)
            if got and got[1]:
                images.setdefault(got[0], got[1])
        elif kind == GENERATOR:
            g = generator(b)
            if g:
                g['folder'] = folder
                found.append(g)
    out = []
    for g in found:
        q = quads.get((g['folder'], g['quad']))
        if q and q[0] in images:
            g['texture'], g['corners'] = q
            out.append(g)
    return out, images


def write(path, gens, images):
    names = sorted(set(g['texture'] for g in gens))
    body = b''
    for name in names:
        fmt, w, h, texels = ui3ds.texture(images[name])
        body += struct.pack('<4I', fmt, w, h, len(texels)) + texels
    for g in gens:
        body += g['folder'].encode('latin-1')
        body += struct.pack('<I8f4H3f3f3f2f2f', names.index(g['texture']),
                            *g['corners'], g['count'], g['wait'], g['rnd'],
                            g['life'], *g['at'], *g['vel'], *g['acc'],
                            *g['ball'], *g['size'])
        body += g['colour']
    with open(path, 'wb') as f:
        f.write(MAGIC + struct.pack('<2H', len(names), len(gens)) + body)


def main():
    ap = argparse.ArgumentParser(
        description=__doc__.split('\n', maxsplit=1)[0])
    ap.add_argument('game')
    ap.add_argument('--out', required=True)
    ap.add_argument('--zones', nargs='*', type=int, default=[])
    args = ap.parse_args()
    files = xifiles.Files(args.game)
    out = os.path.join(args.out, 'zones')
    os.makedirs(out, exist_ok=True)
    made = 0
    for zone in args.zones or range(ZONES):
        path = sky3ds.zone_file(files, zone)
        if not path or not os.path.exists(path):
            continue
        with open(path, 'rb') as f:
            gens, images = weather(f.read())
        target = os.path.join(out, f'{zone}.wx')
        if not gens:
            if os.path.exists(target):
                os.remove(target)
            continue
        write(target, gens, images)
        made += 1
        print(f'zone {zone}: ' + ', '.join(
            f"{g['folder'].strip()} {g['count']}/{g['wait'] + 1}"
            for g in gens))
    print(f'{made} zones in {out}')


if __name__ == '__main__':
    main()
