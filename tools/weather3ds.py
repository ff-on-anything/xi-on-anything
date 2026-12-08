"""Each zone's weather particles (rain, snow, dust...), for the 3DS client.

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
  +0x68  32 bits: with 0x20000000 set it makes one particle holding
         (its low 9 bits) of them, or one when they are 0 (0x56); else
         its low 9 bits and one more, each on its own (0x1004a560)
  +0x70  where each list of commands starts (32 bits each); the second
         starts inside the first list's 0x01, 32 bytes before its end

A command is a word, its op (bits 0-7) and its length in words (bits
8-12), then its operands. A list's commands up to its 0x0E, or to the
end after its 0x56, run as a particle is made (table 0x1005228c); those
after, every tick (table 0x1004de4c). Those read here, as made:

  0x01  the quad, its name at +8, where a particle starts from (3
        floats at +0x10) and how many ticks it lives (16 bits at +0x1E,
        and up to the 16 bits at +0x20 more, at random: 0x10051279).
        With 4 in its first byte the generator follows the camera, its
        start in the world's axes; with 4 in its fourth, it starts in
        the camera's own (x right, y down, z ahead); with neither, the
        start is a place in the zone
  0x02  its velocity a tick, 0x03 its acceleration (3 floats each).
        Without operands, they move it each tick
  0x06  where it starts: at a random distance up to the first float
        plus the second, at two random angles each up to pi
        (0x10051cb4)
  0x07  the same, then stretched by 3 floats and turned by 2 angles
        (0x10051d63); only those not turned are kept
  0x09  its turn (3 angles): turned a quarter about x, its quad lies
        flat; else only the turn in the screen's plane is kept, as its
        quad faces the camera
  0x12  how much its size grows a tick (3 floats), with 0x08 each tick
        (0x1004d849)
  0x1F  where it starts, as 0x07, with a range of angles about y and
        how many steps they take (0x10051e91); only those without are
        kept
  0x0F  its size (3 floats), 0x16 its colour (red, green, blue,
        alpha; 0x80 whole)
  0x1E  how it is blended (16 bits; 0x1004667e): 0x48 (the default),
        0x49 and 0x68 add its light, 0x03, 0x44 and 0x64 blend it,
        0x46 and 0x47 darken what is behind
  0x2D  its alpha follows a curve over its life, the curve named at +4
        (0x10050a92 binds it to the colour's fourth byte), as the
        curve's value times 255
  0x63  binds a curve the same way, which 0x3F, each tick, multiplies
        its alpha by
  0x90  its colour is lit by the zone's light (0x1004f3bc)

and each tick:

  0x08  its size grows by 0x12's
  0x2C  its velocity is multiplied by the float (0x1004c4db)
  0x2E  it fades with its distance from the camera, whole up to the
        first float, gone at the second (0x1004af2a)
  0x45  it shows a frame of its quad at random (0x1004d9a2)

0x0D, 0x0E, 0x1B, 0x1D, 0x45 (as made, without a parent effect), 0x50,
0x56 and 0x91 are the generator's bookkeeping, and 0x30 the order it is
drawn in among the others. A generator with any other command in its
first two lists or the fifth is left out, as what it does is not read
yet; the third and fourth hold its bookkeeping.

A quad: how many frames it has (16 bits at +2), its texture's
16-character name at +8, then from +0x1C each frame: six vertices of 24
bytes (x, y, z, a colour, u, v), two triangles, and 4 bytes between
frames. A particle shows each frame in turn over its life (0x1D,
0x0D). The frames here are cells of a grid on the texture.

A quad or texture not in the zone's file comes from file 0, which holds
the effects every zone shares (its folder "effe"). A blizzard's haze
draws a small mesh (chunk type 0x2E, scrambled as tools/furniture3ds.py
reads it) in place of a quad: a square, its texture named after its
folder's (8 characters each), taken here as a quad over the whole
texture, its half width the largest of its coordinates that comes four
times or more.

  <out>/zones/<zone>.wx   "XW3W0001", the textures and the generators
    (16 bits each), then each texture: its format (0 RGB565, 1 RGBA4),
    width, height and texel bytes (32 bits each) and its texels
    (tools/ui3ds.py's texture()); then each generator: its weather's
    folder (4 characters), its texture (32 bits), its quad's corners
    (x, y, u, v at the least x and y, then at the most: 8 floats), how
    many it makes at once, its wait, its random wait and its life
    (16 bits each), where it starts from (3 floats, from the camera or
    in the zone),
    its velocity and acceleration (3 floats each), its random distance
    and the distance added (2 floats), its size (2 floats), its colour
    (red, green, blue, alpha), its start's stretch (3 floats), its
    frame (32 bits: 0 the zone's, 1 the world's axes about the camera,
    2 the camera's), and its alpha
    curve: how many pairs (32 bits, 0 for none) and up to CURVE of
    them (time, value), then its quad's frames and the grid's columns
    (16 bits each) and a cell's width and height in the texture (2
    floats), then its blend (0 added, 1 blended, 2 darkening), whether
    it is lit and shows frames at random and a byte of 0 (a byte each),
    its fade's distances, its velocity's factor a tick and its turn (4
    floats), its alpha's second curve as the first, and how much its
    size grows a tick (2 floats) and whether it lies flat (a byte, then
    3 of 0)

Made from your own game files. Keep them on your own console.
"""
import argparse
import collections
import os
import struct
import sys

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import collision3ds  # noqa: E402  pylint: disable=wrong-import-position
import furniture3ds  # noqa: E402  pylint: disable=wrong-import-position
import sky3ds  # noqa: E402  pylint: disable=wrong-import-position
import ui3ds  # noqa: E402  pylint: disable=wrong-import-position
import xidat  # noqa: E402  pylint: disable=wrong-import-position
import xifiles  # noqa: E402  pylint: disable=wrong-import-position

MAGIC = b'XW3W0004'
ZONES = 300
FOLDER, END, GENERATOR, CURVE_CHUNK, IMAGE, QUAD, MESH = (
    0x01, 0x00, 0x05, 0x19, 0x20, 0x21, 0x2E)
# the largest mesh read as a quad, in bytes
MESH_QUAD = 512
WEATHER = 'weat'
BURST = 0x20000000
FOLLOWS_CAMERA = 4
IN_ZONE, WORLD_AXES, CAMERA_AXES = 0, 1, 2
# the commands a generator here may hold (see the docstring), as made
# and each tick
KNOWN = {0x00, 0x01, 0x02, 0x03, 0x06, 0x07, 0x09, 0x0D, 0x0E, 0x0F, 0x12,
         0x16, 0x1B, 0x1D, 0x1E, 0x1F, 0x2D, 0x30, 0x45, 0x50, 0x56, 0x63,
         0x90, 0x91}
TICK = {0x00, 0x02, 0x03, 0x08, 0x0D, 0x1B, 0x2C, 0x2E, 0x3F, 0x45, 0x50}
QUARTER = 1.5708
# the lists that hold only bookkeeping
BOOKS = (2, 3)
HEAD = 32
BLENDS = {0x48: 0, 0x49: 0, 0x68: 0, 0x03: 1, 0x44: 1, 0x64: 1, 0x46: 2,
          0x47: 2}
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


def made_op(g, op, arg):
    """Reads a command run as a particle is made into g; False when it
    leaves the generator out."""
    if op == 0x01 and len(arg) >= 0x22:
        life, more = struct.unpack_from('<2h', arg, 0x1E)
        g['life'] = max(0, life + more // 2)
        g['at'] = floats(arg[0x10:], 3)
        g['frame'] = (CAMERA_AXES if arg[3] & FOLLOWS_CAMERA else
                      WORLD_AXES if arg[0] & FOLLOWS_CAMERA else IN_ZONE)
        g['quad'] = arg[8:12].decode('latin-1')
    elif op == 0x06 and floats(arg, 2):
        g['ball'] = floats(arg, 2)
    elif op in (0x07, 0x1F) and floats(arg, 7):
        f = floats(arg, 7)
        if f[5] or f[6] or (op == 0x1F and any(arg[0x1C:0x2C])):
            return False
        g['ball'], g['stretch'] = f[:2], f[2:5]
    elif op == 0x09 and floats(arg, 3):
        turn = floats(arg, 3)
        g['flat'] = int(abs(abs(turn[0]) - QUARTER) < 0.01)
        if turn[1] or (turn[0] and not g['flat']):
            return False
        g['turn'] = turn[2]
    elif op == 0x12 and floats(arg, 3):
        g['grow'] = floats(arg, 3)[:2]
    elif op == 0x0F and floats(arg, 2):
        g['size'] = floats(arg, 2)
    elif op == 0x16 and len(arg) >= 4:
        g['colour'] = bytes(arg[:4])
    elif op == 0x1E and len(arg) >= 2:
        blend = struct.unpack_from('<H', arg)[0] & 0xff
        if blend not in BLENDS:
            return False
        g['blend'] = BLENDS[blend]
    elif op == 0x2D and len(arg) >= 8:
        g['curve'] = arg[4:8].decode('latin-1')
    elif op == 0x63 and len(arg) >= 8:
        g['curve2'] = arg[4:8].decode('latin-1')
    elif op == 0x90:
        g['lit'] = 1
    return True


def tick_op(g, op, arg):
    """Reads a command run each tick into g."""
    if op == 0x08:
        g['grows'] = True
    elif op == 0x2C and floats(arg, 1):
        g['damp'] = floats(arg, 1)[0]
    elif op == 0x2E and floats(arg, 2):
        g['fade'] = floats(arg, 2)
    elif op == 0x3F:
        g['fades'] = True
    elif op == 0x45:
        g['pick'] = 1


def generator(b):
    """A generator's settings as a dict, or None when it holds a command
    not read here."""
    if len(b) < 0x90:
        return None
    rnd, wait = struct.unpack_from('<2H', b, 0x64)
    flags = struct.unpack_from('<I', b, 0x68)[0]
    offs = struct.unpack_from('<7I', b, 0x70)
    starts = sorted(set(o for o in offs if 0x80 <= o < len(b))) + [len(b)]
    count = flags & 0x1ff
    g = {'count': max(1, count) if flags & BURST else count + 1,
         'wait': wait, 'rnd': rnd, 'life': 0, 'at': (0.0,) * 3,
         'vel': (0.0,) * 3, 'acc': (0.0,) * 3, 'ball': (0.0, 0.0),
         'size': (1.0, 1.0), 'colour': b'\x80\x80\x80\x80', 'quad': None,
         'stretch': (1.0, 1.0, 1.0), 'frame': IN_ZONE, 'curve': None,
         'curve2': None, 'fades': False, 'blend': 0, 'lit': 0, 'pick': 0,
         'fade': (0.0, 0.0), 'damp': 1.0, 'turn': 0.0, 'flat': 0,
         'grow': (0.0, 0.0), 'grows': False}
    for slot, o in enumerate(offs):
        if not 0x80 <= o < len(b):
            continue
        end = starts[starts.index(o) + 1]
        ticking, made = slot in BOOKS, False
        for op, arg in commands(b, o + HEAD if slot == 1 else o, end):
            if op == 0x02 and floats(arg, 3):
                g['vel'] = floats(arg, 3)
            elif op == 0x03 and floats(arg, 3):
                g['acc'] = floats(arg, 3)
            elif op == 0x0E or (made and op == 0x00):
                ticking = True
            elif ticking and op in TICK:
                tick_op(g, op, arg)
            elif slot in BOOKS:
                continue
            elif ticking or op not in KNOWN or not made_op(g, op, arg):
                return None
            made = made or op == 0x56
    if not g['fades']:
        g['curve2'] = None
    if not g['grows']:
        g['grow'] = (0.0, 0.0)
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


def mesh_quad(b, folder):
    """A small mesh as a quad: (texture, corners, frames), or None."""
    tag = folder.strip().encode('latin-1')
    at = b.find(tag.ljust(8))
    if at < 0 or len(b) > MESH_QUAD:
        return None
    name = b[at + 8:at + 16].decode('latin-1').strip().lower()
    sizes = collections.Counter(
        round(abs(v), 3) for v in struct.unpack_from(f'<{len(b) // 4}f', b)
        if 0.05 < abs(v) < 100.0)
    half = max((v for v, n in sizes.items() if n >= 4), default=0.0)
    if not name or not half:
        return None
    return name, (-half, -half, 0.0, 0.0, half, half, 1.0, 1.0), (1, 1, 0.0,
                                                                   0.0)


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


def weather(data, common=({}, {}), keys=None):
    """The zone file's weather generators read here, each with its
    folder, quad and texture: (generators, {texture: rows}).
    common: file 0's quads and images (shared()); keys: the meshes'
    (collision3ds.key_table())."""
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
        elif kind == MESH and keys:
            quads.setdefault((folder, name), mesh_quad(
                bytes(furniture3ds.unscramble(b, keys)), folder))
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
        keys2 = (curves.get((g['folder'], g['curve2'])) if g['curve2']
                 else [])
        if q and q[0] in images and keys is not None and keys2 is not None:
            g['texture'], g['corners'], g['frames'] = q
            g['keys'], g['keys2'] = keys, keys2
            used[q[0]] = images[q[0]]
            out.append(g)
    return out, used


def pack_curve(keys):
    """How many pairs a curve has, then CURVE pairs."""
    flat = [v for k in keys for v in k]
    return struct.pack(f'<I{2 * CURVE}f', len(keys),
                       *(flat + [0.0] * (2 * CURVE - len(flat))))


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
        body += struct.pack('<3fI', *g['stretch'], g['frame'])
        body += pack_curve(g['keys'])
        body += struct.pack('<2H2f4B4f', *g['frames'], g['blend'], g['lit'],
                            g['pick'], 0, *g['fade'], g['damp'], g['turn'])
        body += pack_curve(g['keys2'])
        body += struct.pack('<2f4B', *g['grow'], g['flat'], 0, 0, 0)
    with open(path, 'wb') as f:
        f.write(MAGIC + struct.pack('<2H', len(names), len(gens)) + body)


def main():
    ap = argparse.ArgumentParser(
        description=__doc__.split('\n', maxsplit=1)[0])
    ap.add_argument('game')
    ap.add_argument('--out', required=True)
    ap.add_argument('--zones', nargs='*', type=int, default=[])
    ap.add_argument('--image', default=xifiles.IMAGE)
    args = ap.parse_args()
    files = xifiles.Files(args.game)
    out = os.path.join(args.out, 'zones')
    os.makedirs(out, exist_ok=True)
    made = 0
    with open(files.path(COMMON), 'rb') as f:
        common = shared(f.read())
    with open(args.image, 'rb') as f:
        keys = collision3ds.key_table(f.read())
    for zone in args.zones or range(ZONES):
        path = sky3ds.zone_file(files, zone)
        if not path or not os.path.exists(path):
            continue
        with open(path, 'rb') as f:
            gens, images = weather(f.read(), common, keys)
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
