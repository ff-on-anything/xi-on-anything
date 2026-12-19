"""Spell effects, for the 3DS client.

  py -3.12 tools/spells3ds.py <game folder> --out <folder>

Spell n's effect is file 2800 + n (Cure is 2801). It holds one folder:
particle generators (chunk type 0x05), schedules (0x07), curves (0x19),
sprites (0x1F) and their textures (0x20), and a sound (0x3D).

A schedule (from +0x10: where its commands start; +0x1C its ticks) is
commands in 4-byte units, each a kind and a length: 0x02 runs a
generator (16-bit start tick and ticks at +4, its name at +8), 0x03
runs another schedule or an event at a tick (+4, the name at +8), 0x00
ends it. A spell plays "main".

A generator's commands (the offsets at +0x70; the second list after a
32-byte head) are an op byte, a length (its low 3 bits, in 4-byte
units) and operands. Those read here: 0x01 its sprite (a name at +12),
0x02 velocity and 0x03 acceleration a tick, 0x06 where it starts, 0x09
and 0x0A its turn (radians), 0x0B and 0x0C its spin a tick, 0x0F its
size and 0x12 its growth a tick (3 floats each), 0x16 its colour (RGBA,
0x80 full), 0x1E its life in ticks (or 0x4B, 0x4C's first float), 0x2D
(or 0x27, 0x28) its curve's name at +8, and 0x1F how many ticks apart
it makes its particles (its second word, when a whole number; once when
there is none).

A sprite: its vertex count (16 bits), its texture's 16-letter name at
+0x0E, then from +0x1E vertices of 36 bytes (x, y, z, a normal, a colour
of 4 bytes, u, v), three a triangle. A curve: pairs of when (0 to 1)
and how much (0.5 full), as floats.

  <out>/spells/<n>.sfx   "XS3F0001", then
    sprites (32 bits), each: name (4 letters), texture (format, width,
      height, levels, bytes: 32 bits, then the bytes), batch (vertices,
      indices: 32 bits, then origin x, y, z, scale, u, v scale, u, v
      offset: floats, then the vertices and indices, padded to 4)
    curves (32 bits), each: name, points (32 bits), when and how much
    generators (32 bits), each: name, sprite, curve (4 letters each),
      life, every (ticks), offset, velocity, acceleration, turn, spin,
      size, growth (3 floats each), colour (32 bits)
    runs (32 bits): the main schedule flattened, each: start, ticks
      (floats) and its generator's name

Made from your own game files. Keep them on your own console.
"""
import argparse
import os
import struct
import sys

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import char3ds  # noqa: E402  pylint: disable=wrong-import-position
import xidat3ds as xidat  # noqa: E402  pylint: disable=wrong-import-position
import xifiles3ds as xifiles  # noqa: E402  pylint: disable=wrong-import-position
import zone3ds  # noqa: E402  pylint: disable=wrong-import-position

BASE, SPELLS = 2800, 288
GENERATOR, SCHEDULE, CURVE, SPRITE = 0x05, 0x07, 0x19, 0x1F
HEAD = 32
VERTEX = 36
DEPTH = 4
EVERY = 4.0


def floats3(ops):
    return struct.unpack_from('<3f', ops, 0) if len(ops) >= 12 \
        else (0.0, 0.0, 0.0)


def commands(b, start, end):
    at = start
    while at + 4 <= end:
        op, units = b[at], b[at + 1] & 7
        if op == 0 and units == 0:
            at += 4
            continue
        if units == 0:
            return
        yield op, b[at + 4:at + 4 * units]
        at += 4 * units


def generator(b):
    """A generator's settings, or None."""
    if len(b) < 0x8C:
        return None
    offs = struct.unpack_from('<7I', b, 0x70)
    valid = sorted(set(o for o in offs if 0x80 <= o < len(b))) + [len(b)]
    g = {'sprite': b'', 'curve': b'', 'life': 0.0, 'every': 0.0,
         'offset': (0.0,) * 3, 'velocity': (0.0,) * 3,
         'accel': (0.0,) * 3, 'turn': [0.0] * 3, 'spin': [0.0] * 3,
         'size': (1.0, 1.0, 1.0), 'grow': (0.0,) * 3,
         'colour': 0x80808080}
    for slot in (0, 1, 2):
        o = offs[slot]
        if not 0x80 <= o < len(b):
            continue
        end = valid[valid.index(o) + 1]
        start = o + HEAD if slot == 1 else o
        if slot == 1 and not g['life'] and start <= len(b):
            g['life'] = float(b[o + 18] if o + 18 < len(b) else 0)
        for op, ops in commands(b, start, end):
            if op == 0x01 and len(ops) >= 12:
                g['sprite'] = bytes(ops[8:12])
            elif op == 0x02:
                g['velocity'] = floats3(ops)
            elif op == 0x03:
                g['accel'] = floats3(ops)
            elif op == 0x06:
                g['offset'] = floats3(ops)
            elif op in (0x09, 0x0A):
                g['turn'] = [a + c for a, c in zip(g['turn'], floats3(ops))]
            elif op in (0x0B, 0x0C):
                g['spin'] = [a + c for a, c in zip(g['spin'], floats3(ops))]
            elif op == 0x0F:
                g['size'] = floats3(ops)
            elif op == 0x12:
                g['grow'] = floats3(ops)
            elif op == 0x16 and len(ops) >= 4:
                g['colour'] = struct.unpack_from('<I', ops, 0)[0]
            elif op == 0x1E and len(ops) >= 4:
                g['life'] = float(struct.unpack_from('<I', ops, 0)[0])
            elif op in (0x4B, 0x4C) and len(ops) >= 4:
                v = struct.unpack_from('<f', ops, 0)[0]
                if 0 < v < 10000:
                    g['life'] = v
            elif op in (0x2D, 0x27, 0x28) and len(ops) >= 8 and \
                    not g['curve']:
                g['curve'] = bytes(ops[4:8])
            elif op == 0x1F and len(ops) >= 8:
                # ticks apart as a whole number; a float here is not
                # read yet, and a particle every EVERY ticks stands in
                ticks = struct.unpack_from('<I', ops, 4)[0]
                g['every'] = float(ticks) if 1 <= ticks <= 1000 else EVERY
    if not g['life'] or g['life'] > 2000:
        g['life'] = 60.0
    return g


def sprite(b, textures):
    """A sprite's triangles and texture, or None."""
    if len(b) < 0x1E:
        return None
    count = struct.unpack_from('<H', b, 0)[0]
    name = b[0x0E:0x1E].decode('latin-1')
    if name not in textures or not count or \
            0x1E + VERTEX * count > len(b):
        return None
    corners = []
    for k in range(count - count % 3):
        at = 0x1E + VERTEX * k
        x, y, z = struct.unpack_from('<3f', b, at)
        u, v = struct.unpack_from('<2f', b, at + 28)
        corners.append(((x, y, z), u, v, tuple(b[at + 24:at + 28])))
    tris = [tuple(corners[k:k + 3]) for k in range(0, len(corners), 3)]
    return tris, textures[name]


def schedule(b):
    """A schedule's commands: (kind, tick, ticks, name)."""
    if len(b) < 0x20:
        return []
    at = struct.unpack_from('<I', b, 0x10)[0]
    out = []
    while 0 <= at < len(b) - 4:
        kind, units = b[at], b[at + 1]
        if kind == 0 or units == 0:
            break
        if kind in (0x02, 0x03) and at + 12 <= len(b):
            tick, ticks = struct.unpack_from('<2H', b, at + 4)
            out.append((kind, tick, ticks, bytes(b[at + 8:at + 12])))
        at += 4 * units
    return out


def flatten(schedules, name, at=0, depth=0):
    """The generator runs a schedule makes, through those it runs."""
    runs = []
    for kind, tick, ticks, other in schedules.get(name, []):
        if kind == 0x02:
            runs.append((float(at + tick), float(ticks), other))
        elif kind == 0x03 and depth < DEPTH and other in schedules:
            runs += flatten(schedules, other, at + tick, depth + 1)
    return runs


def spell(data):
    """A spell file's sprites, curves, generators and runs."""
    textures = char3ds.find_textures([data])
    sprites, curves, gens, schedules = {}, {}, {}, {}
    for at, name, kind, size in xidat.chunks(data):
        body = data[at + 16:at + size]
        key = name.encode('latin-1')[:4].ljust(4, b' ')
        if kind == SPRITE and key not in sprites:
            s = sprite(body, textures)
            if s:
                sprites[key] = s
        elif kind == CURVE:
            v = struct.unpack_from(f'<{len(body) // 4}f', body, 0)
            curves[key] = [(v[k], v[k + 1]) for k in range(0, len(v) - 1, 2)]
        elif kind == GENERATOR:
            g = generator(body)
            if g:
                gens[key] = g
        elif kind == SCHEDULE:
            schedules[key] = schedule(body)
    start = b'main' if b'main' in schedules else next(iter(schedules), None)
    runs = flatten(schedules, start) if start else []
    runs = [r for r in runs if r[2] in gens and
            gens[r[2]]['sprite'].ljust(4, b' ') in sprites]
    return sprites, curves, gens, runs


def write(path, sprites, curves, gens, runs):
    body = bytearray(b'XS3F0001' + struct.pack('<I', len(sprites)))
    for name, (tris, texture) in sprites.items():
        fmt, w, h, levels, texels = zone3ds.convert_texture(*texture)
        body += name + struct.pack('<5I', fmt, w, h, levels, len(texels))
        body += texels
        batch = zone3ds.Batch()
        for t in tris:
            batch.add(t)
        vb, ib, org, scale, uvs, uvo = batch.pack()
        body += struct.pack('<2I8f', len(batch.verts), len(ib) // 2, *org,
                            scale, *uvs, *uvo)
        body += vb + ib + bytes(-len(ib) % 4)
    body += struct.pack('<I', len(curves))
    for name, points in curves.items():
        body += name + struct.pack('<I', len(points))
        for p in points:
            body += struct.pack('<2f', *p)
    body += struct.pack('<I', len(gens))
    for name, g in gens.items():
        body += name + g['sprite'].ljust(4, b' ') + \
            g['curve'].ljust(4, b' ')
        body += struct.pack('<2f', g['life'], g['every'])
        for k in ('offset', 'velocity', 'accel', 'turn', 'spin', 'size',
                  'grow'):
            body += struct.pack('<3f', *g[k])
        body += struct.pack('<I', g['colour'])
    body += struct.pack('<I', len(runs))
    for start, ticks, name in runs:
        body += struct.pack('<2f', start, ticks) + name
    with open(path, 'wb') as f:
        f.write(body)


def main():
    ap = argparse.ArgumentParser(
        description=__doc__.split('\n', maxsplit=1)[0])
    ap.add_argument('game')
    ap.add_argument('--out', required=True)
    args = ap.parse_args()
    files = xifiles.Files(args.game)
    out = os.path.join(args.out, 'spells')
    os.makedirs(out, exist_ok=True)
    made = 0
    for n in range(1, SPELLS + 1):
        path = files.path(BASE + n)
        if not path or not os.path.exists(path):
            continue
        with open(path, 'rb') as f:
            sprites, curves, gens, runs = spell(f.read())
        if not runs:
            continue
        write(os.path.join(out, f'{n}.sfx'), sprites, curves, gens, runs)
        made += 1
    print(f'{made} spells\' effects in {out}')


if __name__ == '__main__':
    main()
