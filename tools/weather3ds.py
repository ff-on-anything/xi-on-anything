"""Each zone's falling weather (rain and snow), for the 3DS client.

  py -3.12 tools/weather3ds.py <game folder> --out <folder> [--zones N...]

A zone file keeps each weather's look in a folder inside one named
"weat" (tools/sky3ds.py). Besides the sky's colours, a folder holds
particle generators (chunk type 0x05), the quads they draw (0x21), the
quads' textures (0x20) and curves (0x19): (time, value) pairs, time
from 0 to 1.

A generator (FFXiMain 0x1004a3a5, the interpreter 0x1004e6e0):

  +0x64  a random wait, +0x66 a wait (16 bits each): after making its
         particles it waits the wait, plus one, plus up to the random
         wait, in ticks (60 a second)
  +0x68  32 bits: with 0x20000000 set it makes (its low 9 bits)
         particles at once, else one
  +0x70  where each list of commands starts (32 bits each); the second
         starts inside the first list's 0x01, 32 bytes before its end

A command is a word, its op (bits 0-7) and its length in words (bits
8-12), then its operands. Those read here:

  0x01  the quad, its name at +8, where a particle starts from (3
        floats at +0x10) and how many ticks it lives (16 bits at +0x1E,
        and up to the 16 bits at +0x20 more, at random: 0x10051279).
        With 4 in its first byte the generator follows the camera, its
        start in the world's axes; with 4 in its fourth, it starts in
        the camera's own (x right, y down, z ahead)
  0x02  its velocity a tick, 0x03 its acceleration (3 floats each).
        Without operands, they move it each tick
  0x06  where it starts: at a random distance up to the first float
        plus the second, at two random angles each up to pi
        (0x10051cb4)
  0x07  the same, then stretched by 3 floats and turned by 2 angles
        (0x10051d63); only those not turned are kept
  0x0F  its size (3 floats), 0x16 its colour (red, green, blue,
        alpha; 0x80 whole)
  0x2D  its alpha follows a curve over its life, the curve named at +4
        (0x10050a92 binds it to the colour's fourth byte), as the
        curve's value times 255

0x0D, 0x0E, 0x1B, 0x1D, 0x50 and 0x56 are the generator's bookkeeping.
A generator with any other command is left out, as what it does is not
read yet.

A quad: how many frames it has (16 bits at +2), its texture's
16-character name at +8, then from +0x1C each frame: six vertices of 24
bytes (x, y, z, a colour, u, v), two triangles, and 4 bytes between
frames. A particle shows each frame in turn over its life (0x1D,
0x0D). The frames here are cells of a grid on the texture.

A quad or texture not in the zone's file comes from file 0, which holds
the effects every zone shares (its folder "effe").

  <out>/zones/<zone>.wx   "XW3W0001", the textures and the generators
    (16 bits each), then each texture: its format (0 RGB565, 1 RGBA4),
    width, height and texel bytes (32 bits each) and its texels
    (tools/ui3ds.py's texture()); then each generator: its weather's
    folder (4 characters), its texture (32 bits), its quad's corners
    (x, y, u, v at the least x and y, then at the most: 8 floats), how
    many it makes at once, its wait, its random wait and its life
    (16 bits each), where it starts from (3 floats, from the camera),
    its velocity and acceleration (3 floats each), its random distance
    and the distance added (2 floats), its size (2 floats), its colour
    (red, green, blue, alpha), its start's stretch (3 floats), its
    frame (32 bits: 1 the world's axes, 2 the camera's), and its alpha
    curve: how many pairs (32 bits, 0 for none) and up to CURVE of
    them (time, value), then its quad's frames and the grid's columns
    (16 bits each) and a cell's width and height in the texture (2
    floats)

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

MAGIC = b'XW3W0002'
ZONES = 300
FOLDER, END, GENERATOR, CURVE_CHUNK, IMAGE, QUAD = (0x01, 0x00, 0x05,
                                                   0x19, 0x20, 0x21)
WEATHER = 'weat'
BURST = 0x20000000
FOLLOWS_CAMERA = 4
WORLD_AXES, CAMERA_AXES = 1, 2
# the commands a generator here may hold (see the docstring)
KNOWN = {0x00, 0x01, 0x02, 0x03, 0x06, 0x07, 0x09, 0x0D, 0x0E, 0x0F, 0x16,
         0x1B, 0x1D, 0x2D, 0x50, 0x56}
HEAD = 32
CURVE = 8
COMMON, SHARED = 0, 'effe'
FRAME = 6 * 24 + 4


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
    g = {'count': flags & 0x1ff, 'wait': wait, 'rnd': rnd,
         'life': 0, 'at': (0.0,) * 3,
         'vel': (0.0,) * 3, 'acc': (0.0,) * 3, 'ball': (0.0, 0.0),
         'size': (1.0, 1.0), 'colour': b'\x80\x80\x80\x80', 'quad': None,
         'stretch': (1.0, 1.0, 1.0), 'frame': 0, 'curve': None}
    for slot, o in enumerate(offs):
        if not 0x80 <= o < len(b):
            continue
        end = starts[starts.index(o) + 1]
        for op, arg in commands(b, o + HEAD if slot == 1 else o, end):
            if op not in KNOWN:
                return None
            if op == 0x01 and len(arg) >= 0x22:
                life, more = struct.unpack_from('<2h', arg, 0x1E)
                g['life'] = max(0, life + more // 2)
                g['at'] = floats(arg[0x10:], 3)
                if arg[3] & FOLLOWS_CAMERA:
                    g['frame'] = CAMERA_AXES
                elif arg[0] & FOLLOWS_CAMERA:
                    g['frame'] = WORLD_AXES
                else:
                    return None
                g['quad'] = arg[8:12].decode('latin-1')
            elif op == 0x02 and floats(arg, 3):
                g['vel'] = floats(arg, 3)
            elif op == 0x03 and floats(arg, 3):
                g['acc'] = floats(arg, 3)
            elif op == 0x06 and floats(arg, 2):
                g['ball'] = floats(arg, 2)
            elif op == 0x07 and floats(arg, 7):
                f = floats(arg, 7)
                if f[5] or f[6]:
                    return None
                g['ball'], g['stretch'] = f[:2], f[2:5]
            elif op == 0x2D and len(arg) >= 8:
                g['curve'] = arg[4:8].decode('latin-1')
            elif op == 0x09 and any(floats(arg, 3) or ()):
                return None
            elif op == 0x0F and floats(arg, 2):
                g['size'] = floats(arg, 2)
            elif op == 0x16 and len(arg) >= 4:
                g['colour'] = bytes(arg[:4])
    if not g['quad'] or not g['count'] or not g['life']:
        return None
    return g


def curve(b):
    """A curve's (time, value) pairs, up to the one at time 1."""
    keys = []
    for at in range(0, len(b) - 7, 8):
        keys.append(struct.unpack_from('<2f', b, at))
        if keys[-1][0] >= 1.0 or len(keys) == CURVE:
            break
    return keys


def corners(b, at):
    """A frame's (x, y, u, v) at the least x and y, then at the most."""
    verts = [struct.unpack_from('<3fI2f', b, at + 24 * i) for i in range(6)]
    lo = min(verts, key=lambda v: (v[0], v[1]))
    hi = max(verts, key=lambda v: (v[0], v[1]))
    return (lo[0], lo[1], lo[4], lo[5], hi[0], hi[1], hi[4], hi[5])


def quad(b):
    """A quad's texture name, its first frame's corners and its frames
    as a grid: (name, corners, (frames, columns, width, height)), or
    None. Frames not in a grid are left out."""
    if len(b) < 0x1C + 6 * 24:
        return None
    name = b[16:24].decode('latin-1').strip().lower()
    first = corners(b, 0x1C)
    frames = struct.unpack_from('<H', b, 2)[0]
    if frames < 2 or len(b) < 0x1C + FRAME * frames - 4:
        return name, first, (1, 1, 0.0, 0.0)
    cells = [corners(b, 0x1C + FRAME * k)[2:4] for k in range(frames)]
    cols = next((k for k in range(1, frames) if cells[k][1] != cells[0][1]),
                frames)
    w = cells[1][0] - cells[0][0]
    h = cells[cols][1] - cells[0][1] if cols < frames else 0.0
    grid = all(abs(cells[k][0] - cells[0][0] - w * (k % cols)) < 1e-3 and
               abs(cells[k][1] - cells[0][1] - h * (k // cols)) < 1e-3
               for k in range(frames))
    return name, first, (frames, cols, w, h) if grid else (1, 1, 0.0, 0.0)


def shared(data):
    """File 0's quads and images: ({name: quad}, {texture: rows})."""
    path, quads, images = [], {}, {}
    for at, name, kind, size in xidat.chunks(data):
        if kind == FOLDER:
            path.append(name.strip('\0'))
        elif kind == END:
            if path:
                path.pop()
        elif path and path[-1] == SHARED and kind == QUAD:
            quads.setdefault(name, quad(data[at + 16:at + size]))
        elif path and path[-1] == SHARED and kind == IMAGE:
            got = ui3ds.image_pixels(data, at)
            if got and got[1]:
                images.setdefault(got[0], got[1])
    return quads, images


def weather(data, common=({}, {})):
    """The zone file's generators that fall about the camera, each with
    its folder, quad and texture: (generators, {texture: rows}).
    common: file 0's quads and images (shared())."""
    path, quads, images, curves, found = [], {}, {}, {}, []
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
        elif kind == CURVE_CHUNK:
            curves[(folder, name)] = curve(b)
        elif kind == IMAGE:
            got = ui3ds.image_pixels(data, at)
            if got and got[1]:
                images.setdefault(got[0], got[1])
        elif kind == GENERATOR:
            g = generator(b)
            if g:
                g['folder'] = folder
                found.append(g)
    out, used = [], {}
    for g in found:
        q = quads.get((g['folder'], g['quad'])) or common[0].get(g['quad'])
        if q and q[0] not in images and q[0] in common[1]:
            images[q[0]] = common[1][q[0]]
        keys = curves.get((g['folder'], g['curve'])) if g['curve'] else []
        if q and q[0] in images and keys is not None:
            g['texture'], g['corners'], g['frames'] = q
            g['keys'] = keys
            used[q[0]] = images[q[0]]
            out.append(g)
    return out, used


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
        keys = [v for k in g['keys'] for v in k]
        body += struct.pack(f'<3f2I{2 * CURVE}f', *g['stretch'], g['frame'],
                            len(g['keys']),
                            *(keys + [0.0] * (2 * CURVE - len(keys))))
        body += struct.pack('<2H2f', *g['frames'])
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
    with open(files.path(COMMON), 'rb') as f:
        common = shared(f.read())
    for zone in args.zones or range(ZONES):
        path = sky3ds.zone_file(files, zone)
        if not path or not os.path.exists(path):
            continue
        with open(path, 'rb') as f:
            gens, images = weather(f.read(), common)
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
