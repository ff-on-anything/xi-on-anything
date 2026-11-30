"""One animated character for the 3DS viewer, built from the game's files.

  py -3.12 tools/char3ds.py <game folder> --race 8 \\
      --look 0x8,0x101d,0x201d,0x301d,0x401d,0x501d,0x6161,0x7021,0 \\
      [--at x,y,z] [--yaw r] [--scale s] --out <out.xc3>
  py -3.12 tools/char3ds.py <game folder> --from <chars.res> <entity> \\
      --out <out.xc3>

A character is a race and a Look, as the game's entity holds them
(tools/xifiles.py turns them into files). Everything in the pack comes
from those files (tools/xidat.py): each slot's meshes and textures, and
the race's skeleton and idle. --from takes the race, the Look, the place
and the heading from an entity in a character dump's .res file
(host/scene_chars_dump.inc).

Each mesh's hide byte hides material classes of the others, as the game
does (scene.c hide_set), so the file's hidden triangles are left out.
The idle is three layers: idl0 from the race file, idl1 from the file
after it and idl2 from the third after it, or the fourth when the main
hand is empty (on the replay scenes that one matched the unarmed, the
third the armed). A later layer's elements go over an earlier one's.
An element whose scale is not 1 is kept only on a bone a weapon hangs
from, where it places and sizes the weapon. Elsewhere it is left out:
the game poses those bones itself. Each frame of the pack is every
bone's local rotation (the motion's times the rest), offset and scale;
the viewer interpolates
between frames and builds the matrices.

Where the character stands: bone 0 is at the place, turned pi/2 - yaw
about the vertical, as the game puts it. The game also scales some
races' characters (Galka by 0.96 on the replay scenes); that scale is
not read from the files yet, so it is --scale, 1 by default.

Packs are made from your own game files. Keep them on your own console.

Pack layout, little-endian:
  "XC3A0001", ntex, nbatch, nbones, frames, speed (float), root[16]
  (floats, D3D row-major), where the texture data starts, where the
  geometry starts, its bytes, where the parents start, where the frames
  start (both from the start of the geometry), then
  each texture: as tools/zone3ds.py's
  each batch: texture (~0 none), flags (as tools/chars3ds.py's),
    vertices, indices, vertex offset, index offset, bone slots, where its
    slots' bones start (bytes, from the start of the geometry)
  then the texture data and the geometry: the vertices and indices as
  tools/chars3ds.py's, each batch's bones (a byte a slot), the parents
  (a 32-bit word a bone) and the frames (10 floats a bone a frame: the
  rotation x, y, z, w, the offset, the scale).
"""
import argparse
import math
import os
import re
import struct
import sys

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import chars3ds  # noqa: E402  pylint: disable=wrong-import-position
import xidat  # noqa: E402  pylint: disable=wrong-import-position
import xifiles  # noqa: E402  pylint: disable=wrong-import-position
import zone3ds  # noqa: E402  pylint: disable=wrong-import-position

# a mesh's hide byte, and the material classes it hides (scene.c)
HIDES = {2: (1,), 3: (1, 2), 4: (1, 2, 3), 5: (1, 2, 3, 8, 4),
         6: (1, 2, 3, 8), 0x12: (5,), 0x22: (7,), 0x32: (6,)}


def read(path):
    with open(path, 'rb') as f:
        return f.read()


def from_entity(res_path, number):
    """An entity's race, Look, place and yaw, from a dump's .res file."""
    with open(res_path, encoding='utf-8') as f:
        lines = f.read().splitlines()
    for i, line in enumerate(lines):
        m = re.match(r'entity (\d+) .* race (\d+) at (\S+) (\S+) (\S+) '
                     r'yaw (\S+)', line)
        if m and int(m.group(1)) == number:
            look = bytes.fromhex(''.join(lines[i + 1].split()[2:]))
            return (int(m.group(2)), list(struct.unpack('<9H', look)),
                    [float(m.group(k)) for k in (3, 4, 5)],
                    float(m.group(6)))
    raise SystemExit(f'no entity {number} in {res_path}')


def find_textures(datas):
    """Every img chunk by its 16-character name: (format, w, h, texels)."""
    out = {}
    for data in datas:
        for at, _, typ, _ in xidat.chunks(data):
            if typ != 0x20:
                continue
            flag, name, w, h, _, fourcc, size = xidat.img_info(data, at)
            if flag == 0xa1 and fourcc.startswith('DXT') and name not in out:
                fmt = struct.unpack('<I', fourcc.encode('latin-1'))[0]
                texels = data[at + 16 + 0x45:at + 16 + 0x45 + size]
                out[name] = (fmt, w, h, texels)
    return out


def motion_named(data, name):
    for at, n, typ, _ in xidat.chunks(data):
        if typ == 0x2b and n == name:
            return xidat.read_mo2(data, at)
    raise SystemExit(f'no motion {name!r} in the race files')


def merged_motion(layers, weapon_bones=()):
    """The motions' channels per bone, later layers over earlier ones.
    Elements whose scale is not 1 are kept only for the bones a weapon
    hangs from.
    """
    bones = {}
    for m in layers:
        for b, ch in m['bones'].items():
            unit = all(abs(c[0] - 1.0) < 1e-6 for c in ch[2])
            if unit or b in weapon_bones:
                bones[b] = ch
    return {'frames': layers[0]['frames'], 'speed': layers[0]['speed'],
            'bones': bones}


def frames_of(skel, motion):
    """Each frame's local rotation, offset and scale for every bone."""
    out = []
    for f in range(motion['frames']):
        for k, (_, _, rest_q, rest_t) in enumerate(skel):
            ch = motion['bones'].get(k)
            if ch:
                q = xidat.quat_mul(tuple(c[f] for c in ch[0]), rest_q)
                t = tuple(rest_t[i] + ch[1][i][f] for i in range(3))
                s = tuple(c[f] for c in ch[2])
            else:
                q, t, s = rest_q, rest_t, (1.0, 1.0, 1.0)
            out.append((*q, *t, *s))
    return out


def standing(at, yaw, scale):
    """Bone 0's world matrix: at the place, turned pi/2 - yaw."""
    a = math.pi / 2 - yaw
    c, s = math.cos(a) * scale, math.sin(a) * scale
    return [c, 0.0, s, 0.0, 0.0, scale, 0.0, 0.0, -s, 0.0, c, 0.0,
            at[0], at[1], at[2], 1.0]


class Batch(chars3ds.Batch):
    """chars3ds's batch, its slots naming skeleton bones."""

    def pack(self, bones=None):
        vb = bytearray()
        for a, b, uv, ba, bb in self.verts:
            vb += struct.pack('<10f4B', *a, *b, *uv,
                              3 * self.slots[ba], 3 * self.slots[bb], 0, 0)
        ib = struct.pack(f'<{3 * len(self.tris)}H',
                         *(i for t in self.tris for i in t))
        order = sorted(self.slots.items(), key=lambda s: s[1])
        return bytes(vb), ib, bytes(bone for bone, _ in order)


def skin(vert, uv, mirror):
    """A vertex for chars3ds's Batch: a, b, uv and the two bones."""
    a, b, _, _, (ba, ma, xa), (bb, mb, xb) = vert
    if mirror:
        a, b = chars3ds.flip(a, xa), chars3ds.flip(b, xb)
        ba, bb = ma, mb
    return (tuple(a), tuple(b), (uv[0], uv[1]), ba, bb)


def batches_of(found):
    """The meshes' visible triangles in batches, and their textures."""
    hidden = set()
    for m in found:
        hidden |= set(HIDES.get(m['hide'], ()))
    names, batches, tris = [], [], 0
    for m in found:
        draws = xidat.os2_draws(m['cmd'], m['nr'] + m['nw'], False,
                                classes=True) or []
        for tex, corners, cls in draws:
            if cls in hidden:
                continue
            if tex not in names:
                names.append(tex)
            for mirror in range(1 + m['mirror']):
                cur = Batch(names.index(tex), 0)
                for t in corners:
                    tri = tuple(skin(m['verts'][k], (u, v), mirror)
                                for k, u, v in t)
                    if not cur.fits(tri):
                        batches.append(cur)
                        cur = Batch(names.index(tex), 0)
                    cur.add(tri)
                    tris += 1
                if cur.tris:
                    batches.append(cur)
    return names, batches, tris, hidden


def write_pack(out, textures, names, batches, skel, motion, root):
    tex_blob, tex_table = bytearray(), []
    for name in names:
        fmt, w, h, texels = textures.get(name, (0, 8, 8, b''))
        conv = zone3ds.convert_texture(fmt, w, h, texels)
        tex_table.append((conv[0], conv[1], conv[2], conv[3], len(tex_blob),
                          len(conv[4])))
        tex_blob += conv[4]
        tex_blob += bytes(-len(tex_blob) % 128)
    geo, table = bytearray(), []
    for b in batches:
        vb, ib, slots = b.pack()
        voff = len(geo)
        geo += vb
        geo += bytes(-len(geo) % 16)
        ioff = len(geo)
        geo += ib
        geo += bytes(-len(geo) % 16)
        soff = len(geo)
        geo += slots
        geo += bytes(-len(geo) % 16)
        table.append((b.tex, b.flags, len(b.verts), len(ib) // 2, voff, ioff,
                      len(b.slots), soff))
    parents_at = len(geo)
    geo += struct.pack(f'<{len(skel)}I', *(p for p, _, _, _ in skel))
    geo += bytes(-len(geo) % 16)
    frames_at = len(geo)
    for f in frames_of(skel, motion):
        geo += struct.pack('<10f', *f)

    head = bytearray(b'XC3A0001')
    head += struct.pack('<4If', len(tex_table), len(table), len(skel),
                        motion['frames'], motion['speed'])
    head += struct.pack('<16f', *root)
    head += struct.pack('<5I', 0, 0, len(geo), parents_at, frames_at)
    for t in tex_table:
        head += struct.pack('<6I', *t)
    for t in table:
        head += struct.pack('<8I', *t)
    tex_start = len(head) + (-len(head) % 128)
    struct.pack_into('<2I', head, 92, tex_start, tex_start + len(tex_blob))
    with open(out, 'wb') as f:
        f.write(head + bytes(-len(head) % 128))
        f.write(tex_blob)
        f.write(geo)
    return len(table)


def build(args):
    if args.entity:
        race, look, at, yaw = from_entity(args.entity[0],
                                          int(args.entity[1]))
    else:
        if args.race is None or args.look is None:
            raise SystemExit('give --race and --look, or --from')
        race, look, at, yaw = args.race, args.look, args.at, args.yaw
    files = xifiles.Files(args.game)
    race_files, gear = xifiles.character(xifiles.Client(args.image), race,
                                         look)

    def data_of(number):
        path = files.path(number)
        if not path or not os.path.exists(path):
            raise SystemExit(f'file {number} is not in {args.game}')
        return read(path)

    base = data_of(race_files[0])
    skel = next((xidat.read_sk2(base, at_)
                 for at_, _, typ, _ in xidat.chunks(base) if typ == 0x29),
                None)
    if not skel:
        raise SystemExit(f'race file {race_files[0]} has no skeleton')
    found, datas, weapon_bones = [], [], set()
    for slot, number in zip(xifiles.SLOTS, gear):
        if number is None:
            continue
        data = data_of(number)
        datas.append(data)
        meshes = [xidat.read_os2(data, at_)
                  for at_, _, typ, _ in xidat.chunks(data) if typ == 0x2a]
        if not meshes:
            print(f'{slot}: file {number} has no mesh')
        if slot in ('main', 'sub', 'ranged'):
            weapon_bones |= {v[k][0] for m in meshes for v in m['verts']
                             for k in (4, 5)}
        found += meshes

    armed = look[xifiles.SLOTS.index('main')] & 0xfff
    motion = merged_motion([
        motion_named(base, 'idl0'),
        motion_named(data_of(race_files[1]), 'idl1'),
        motion_named(data_of(race_files[3 if armed else 4]), 'idl2')],
                           weapon_bones)
    names, batches, tris, hidden = batches_of(found)
    textures = find_textures(datas)

    ident = [1.0, 0, 0, 0, 0, 1.0, 0, 0, 0, 0, 1.0, 0, 0, 0, 0, 1.0]
    rest = xidat.pose(skel, [motion], 0, ident, 'motion*rest')
    root = xidat.mat_mul(xidat.mat_inverse_rigid(rest[0]),
                         standing(at, yaw, args.scale))
    nbatch = write_pack(args.out, textures, names, batches, skel, motion,
                        root)
    frames = motion['frames']
    print(f'{args.out}: race {race}, {len(found)} meshes, {tris} triangles '
          f'in {nbatch} batches, {len(names)} textures '
          f'({sum(n in textures for n in names)} found), {len(skel)} bones, '
          f'{frames} frames; hidden classes {sorted(hidden)}')


def floats(text):
    return [float(x) for x in text.split(',')]


def main():
    ap = argparse.ArgumentParser(
        description=__doc__.split('\n', maxsplit=1)[0])
    ap.add_argument('game')
    ap.add_argument('--race', type=int)
    ap.add_argument('--look', type=xifiles.parse_look,
                    help='face,head,body,hands,legs,feet,main,sub,ranged')
    ap.add_argument('--from', dest='entity', nargs=2,
                    metavar=('RES', 'ENTITY'))
    ap.add_argument('--at', type=floats, default=[0.0, 0.0, 0.0],
                    help='x,y,z')
    ap.add_argument('--yaw', type=float, default=0.0)
    ap.add_argument('--scale', type=float, default=1.0)
    ap.add_argument('--image', default=xifiles.IMAGE,
                    help='the unpacked FFXiMain.dll')
    ap.add_argument('--out', required=True)
    build(ap.parse_args())


if __name__ == '__main__':
    sys.exit(main())
