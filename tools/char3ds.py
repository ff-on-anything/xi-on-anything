"""Animated characters for the 3DS viewer, built from the game's files.

  py -3.12 tools/char3ds.py <game folder> --race 8 \\
      --look 0x8,0x101d,0x201d,0x301d,0x401d,0x501d,0x6161,0x7021,0 \\
      [--at x,y,z] [--yaw r] [--scale 8=0.96] --out <out.xc3>
  py -3.12 tools/char3ds.py <game folder> --from <chars.res> <entity> \\
      --out <out.xc3>
  py -3.12 tools/char3ds.py <game folder> --crowd <chars.res> \\
      --out <out.xc3>

A character is a race and a Look, as the game's entity holds them
(tools/xifiles3ds.py turns them into files). Everything in the pack comes
from those files (tools/xidat3ds.py): each slot's meshes and textures, and
the race's skeleton and idle. --from takes the race, the Look, the place
and the heading from an entity in a character dump's .res file
(host/scene_chars_dump.inc), and --crowd takes every entity there of a
player race.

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
the viewer interpolates between frames and builds the matrices. Each
character's idle starts at its own frame, so a crowd does not move as
one.

Where a character stands: bone 0 is at the place, turned pi/2 - yaw
about the vertical, as the game puts it. The game also scales some
races' characters (Galka by 0.96 on the replay scenes); that scale is
not read from the files yet, so it is --scale, 1 for a race not given.

A character's triangles go into groups of at most 28 bones, two or
three a character, each drawn as a batch for each texture. Each kind
also has two far versions, its triangles simplified to the shares
--far-shares gives (0.4 and 0.15 by default, tools/charlod3ds.py), which
the viewer draws for a character far away and farther. Textures are
shared by their bytes, and characters of the same race and Look share
their batches and frames.

Packs are made from your own game files. Keep them on your own console.

Pack layout, little-endian:
  "XC3A0004", ntex, nchar, nbatch, where the texture data starts, where
  the geometry starts, its bytes, then
  each texture: as tools/zone3ds.py's
  each character: its first batch and batches, the same for each of its
    two far versions, bones, frames, speed and
    first frame (floats), root[16] (floats, D3D row-major), where its
    parents start, where its frames start (from the start of the
    geometry)
  each batch: texture (~0 none), flags (0x100: the same vertices and
    bones as the batch before, so the viewer sends no bones), vertices,
    indices, vertex offset, index offset, bone slots, where its slots'
    bones start (bytes, from the start of the geometry)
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
import charlod3ds as charlod  # noqa: E402  pylint: disable=wrong-import-position
import chars3ds  # noqa: E402  pylint: disable=wrong-import-position
import xidat3ds as xidat  # noqa: E402  pylint: disable=wrong-import-position
import xifiles3ds as xifiles  # noqa: E402  pylint: disable=wrong-import-position
import zone3ds  # noqa: E402  pylint: disable=wrong-import-position

# a mesh's hide byte, and the material classes it hides (scene.c)
HIDES = {2: (1,), 3: (1, 2), 4: (1, 2, 3), 5: (1, 2, 3, 8, 4),
         6: (1, 2, 3, 8), 0x12: (5,), 0x22: (7,), 0x32: (6,)}
IDENT = [1.0, 0, 0, 0, 0, 1.0, 0, 0, 0, 0, 1.0, 0, 0, 0, 0, 1.0]
# a batch's flag: a further part of the batch before it, with the same
# vertices and bones
SAME_GROUP = 0x100
# the shares of the triangles the far and the farther versions keep
FAR_SHARES = (0.4, 0.15)


def read(path):
    with open(path, 'rb') as f:
        return f.read()


def entities(res_path):
    """Every entity in a dump's .res file: number, race, Look, place, yaw."""
    with open(res_path, encoding='utf-8') as f:
        lines = f.read().splitlines()
    out = []
    for i, line in enumerate(lines):
        m = re.match(r'entity (\d+) .* race (\d+) at (\S+) (\S+) (\S+) '
                     r'yaw (\S+)', line)
        if m:
            look = bytes.fromhex(''.join(lines[i + 1].split()[2:]))
            out.append((int(m.group(1)), int(m.group(2)),
                        list(struct.unpack('<9H', look)),
                        [float(m.group(k)) for k in (3, 4, 5)],
                        float(m.group(6))))
    return out


def from_entity(res_path, number):
    """An entity's race, Look, place and yaw, from a dump's .res file."""
    for e in entities(res_path):
        if e[0] == number:
            return e[1:]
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


def motion_named(data, name, base=None):
    """A motion of a race file; else of the race's base file, where some
    races keep a layer (an Elvaan female's idl1)."""
    for d in (data, base):
        if d is None:
            continue
        for at, n, typ, _ in xidat.chunks(d):
            if typ == 0x2b and n == name:
                return xidat.read_mo2(d, at)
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


class Group(chars3ds.Batch):
    """Triangles of any texture sharing one set of at most 28 bones and
    one vertex buffer: drawn as a part for each texture, the bones sent
    once.
    """

    def __init__(self):
        super().__init__(0, 0)
        self.texes = []

    def add_tri(self, tex, tri):
        self.add(tri)
        self.texes.append(tex)

    def pack(self, bones=None):
        """The vertices, each part's (texture, indices), and the bones."""
        vb = bytearray()
        for a, b, uv, ba, bb in self.verts:
            vb += struct.pack('<10f4B', *a, *b, *uv,
                              3 * self.slots[ba], 3 * self.slots[bb], 0, 0)
        parts = []
        for tex in sorted(set(self.texes)):
            ids = [i for t, ids in zip(self.texes, self.tris) if t == tex
                   for i in ids]
            parts.append((tex, struct.pack(f'<{len(ids)}H', *ids)))
        order = sorted(self.slots.items(), key=lambda s: s[1])
        return bytes(vb), parts, bytes(bone for bone, _ in order)


def skin(vert, uv, mirror):
    """A vertex for chars3ds's Batch: a, b, uv and the two bones."""
    a, b, _, _, (ba, ma, xa), (bb, mb, xb) = vert
    if mirror:
        a, b = chars3ds.flip(a, xa), chars3ds.flip(b, xb)
        ba, bb = ma, mb
    return (tuple(a), tuple(b), (uv[0], uv[1]), ba, bb)


def tris_of(found):
    """The meshes' visible triangles, each with its texture's index, in
    the meshes' order, and the textures' names.
    """
    hidden = set()
    for m in found:
        hidden |= set(HIDES.get(m['hide'], ()))
    names, tris = [], []
    for m in found:
        draws = xidat.os2_draws(m['cmd'], m['nr'] + m['nw'], False,
                                classes=True) or []
        for tex, corners, cls in draws:
            if cls in hidden:
                continue
            if tex not in names:
                names.append(tex)
            for mirror in range(1 + m['mirror']):
                for t in corners:
                    tris.append((names.index(tex),
                                 tuple(skin(m['verts'][k], (u, v), mirror)
                                       for k, u, v in t)))
    return names, tris


def rest_position(vert, rest):
    """Where a vertex is with the skeleton at rest: each bone's part,
    (x, y, z, weight) times its matrix, added.
    """
    out = [0.0, 0.0, 0.0]
    for p, bone in ((vert[0], vert[3]), (vert[1], vert[4])):
        m = rest[bone] if bone < len(rest) else IDENT
        for i in range(3):
            out[i] += (p[0] * m[i] + p[1] * m[4 + i] + p[2] * m[8 + i] +
                       p[3] * m[12 + i])
    return tuple(out)


def far_tris(tris, rest, share):
    """The triangles simplified to about share of them, each texture's
    on its own (tools/charlod3ds.py), in their first order.
    """
    out = []
    for tex in sorted({t for t, _ in tris}):
        index, verts, mine = {}, [], []
        for t, tri in tris:
            if t != tex:
                continue
            ids = []
            for v in tri:
                if v not in index:
                    index[v] = len(verts)
                    verts.append(v)
                ids.append(index[v])
            mine.append(ids)
        pos = [rest_position(v, rest) for v in verts]
        kept = charlod.simplify(mine, pos, math.ceil(len(mine) * share))
        out += [(tex, tuple(verts[i] for i in t)) for t in kept]
    return out


def groups_of(tris):
    """The triangles in groups, in their order, a new group when one would
    pass 28 bones: a mesh's triangles use bones near each other, so a
    character comes to two or three groups.
    """
    groups = [Group()]
    for tex, tri in tris:
        if not groups[-1].fits(tri):
            groups.append(Group())
        groups[-1].add_tri(tex, tri)
    return [g for g in groups if g.tris]


class Pack:
    """The characters of one pack, and what they share."""

    def __init__(self, game, image, far_shares=FAR_SHARES):
        self.game = game
        self.files = xifiles.Files(game)
        self.client = xifiles.Client(image)
        self.data = {}
        self.tex_keys, self.tex_table, self.tex_blob = {}, [], bytearray()
        self.batches, self.geo = [], bytearray()
        self.kinds = {}
        self.chars = []
        self.far_shares = far_shares

    def data_of(self, number):
        if number not in self.data:
            path = self.files.path(number)
            if not path or not os.path.exists(path):
                raise SystemExit(f'file {number} is not in {self.game}')
            self.data[number] = read(path)
        return self.data[number]

    def texture(self, entry):
        """The texture's index, converting it the first time it is seen."""
        if entry not in self.tex_keys:
            conv = zone3ds.convert_texture(*entry)
            self.tex_keys[entry] = len(self.tex_table)
            self.tex_table.append((conv[0], conv[1], conv[2], conv[3],
                                   len(self.tex_blob), len(conv[4])))
            self.tex_blob += conv[4]
            self.tex_blob += bytes(-len(self.tex_blob) % 128)
        return self.tex_keys[entry]

    def put(self, data):
        at = len(self.geo)
        self.geo += data
        self.geo += bytes(-len(self.geo) % 16)
        return at

    def kind(self, race, look):
        """The batches and frames of a race and Look, made once."""
        key = (race, tuple(look))
        if key in self.kinds:
            return self.kinds[key]
        race_files, gear = xifiles.character(self.client, race, look)
        base = self.data_of(race_files[0])
        skel = next((xidat.read_sk2(base, at)
                     for at, _, typ, _ in xidat.chunks(base) if typ == 0x29),
                    None)
        if not skel:
            raise SystemExit(f'race file {race_files[0]} has no skeleton')
        found, datas, weapon_bones = [], [], set()
        for slot, number in zip(xifiles.SLOTS, gear):
            if number is None:
                continue
            data = self.data_of(number)
            datas.append(data)
            meshes = [xidat.read_os2(data, at)
                      for at, _, typ, _ in xidat.chunks(data) if typ == 0x2a]
            if not meshes:
                print(f'{slot}: file {number} has no mesh')
            if slot in ('main', 'sub', 'ranged'):
                weapon_bones |= {v[k][0] for m in meshes
                                 for v in m['verts'] for k in (4, 5)}
            found += meshes
        # and their parents: a Mithra's main hand hangs from bone 84,
        # which its parent 83's scaled element places
        for b in sorted(weapon_bones, reverse=True):
            while b:
                b = skel[b][0]
                weapon_bones.add(b)
        armed = look[xifiles.SLOTS.index('main')] & 0xfff
        motion = merged_motion([
            motion_named(base, 'idl0'),
            motion_named(self.data_of(race_files[1]), 'idl1', base),
            motion_named(self.data_of(race_files[3 if armed else 4]),
                         'idl2', base)], weapon_bones)
        names, tris = tris_of(found)
        textures = find_textures(datas)
        index = [self.texture(textures.get(n, (0, 8, 8, b''))) for n in names]
        rest = xidat.pose(skel, [], 0, IDENT, 'motion*rest')
        versions = [tris] + [far_tris(tris, rest, s) for s in self.far_shares]
        ranges = [r for v in versions
                  for r in self.put_groups(groups_of(v), index)]

        parents_at = self.put(struct.pack(
            f'<{len(skel)}I', *(p for p, _, _, _ in skel)))
        frames_at = self.put(b''.join(struct.pack('<10f', *f)
                                      for f in frames_of(skel, motion)))
        rest = xidat.pose(skel, [motion], 0, IDENT, 'motion*rest')
        self.kinds[key] = (ranges, len(skel), motion['frames'],
                           motion['speed'], parents_at, frames_at,
                           xidat.mat_inverse_rigid(rest[0]),
                           [len(v) for v in versions])
        return self.kinds[key]

    def put_groups(self, groups, index):
        """Each group's batches, a batch a texture; their first and count."""
        first = len(self.batches)
        for g in groups:
            vb, parts, slots = g.pack()
            voff, soff = self.put(vb), self.put(slots)
            for k, (tex, ib) in enumerate(parts):
                self.batches.append((index[tex], SAME_GROUP if k else 0,
                                     len(g.verts), len(ib) // 2, voff,
                                     self.put(ib), len(g.slots), soff))
        return first, len(self.batches) - first

    def add(self, race, look, at, yaw, scale, phase):
        """A character standing at a place; returns its triangles in each
        version, near first.
        """
        (ranges, nbones, frames, speed, parents_at, frames_at, unrest,
         tris) = self.kind(race, look)
        root = xidat.mat_mul(unrest, standing(at, yaw, scale))
        self.chars.append((*ranges, nbones, frames, speed,
                           phase % 1.0 * frames, *root, parents_at,
                           frames_at))
        return tris

    def write(self, out):
        head = bytearray(b'XC3A0004')
        head += struct.pack('<6I', len(self.tex_table), len(self.chars),
                            len(self.batches), 0, 0, len(self.geo))
        for t in self.tex_table:
            head += struct.pack('<6I', *t)
        for c in self.chars:
            head += struct.pack('<8I2f16f2I', *c)
        for t in self.batches:
            head += struct.pack('<8I', *t)
        tex_start = len(head) + (-len(head) % 128)
        struct.pack_into('<2I', head, 20, tex_start,
                         tex_start + len(self.tex_blob))
        with open(out, 'wb') as f:
            f.write(head + bytes(-len(head) % 128))
            f.write(self.tex_blob)
            f.write(self.geo)


def build(args):
    if args.crowd:
        chosen = [e for e in entities(args.crowd)
                  if 1 <= e[1] <= xifiles.RACES]
        if not chosen:
            raise SystemExit(f'no entity of a player race in {args.crowd}')
    elif args.entity:
        number = int(args.entity[1])
        chosen = [(number, *from_entity(args.entity[0], number))]
    elif args.race is not None and args.look is not None:
        chosen = [(0, args.race, args.look, args.at, args.yaw)]
    else:
        raise SystemExit('give --race and --look, --from or --crowd')
    if len(args.far_shares) != 2:
        raise SystemExit('--far-shares is two shares, far and farther')
    pack = Pack(args.game, args.image, args.far_shares)
    tris = [0, 0, 0]
    for number, race, look, at, yaw in chosen:
        each = pack.add(race, look, at, yaw, args.scale.get(race, 1.0),
                        number * 0.618034)
        tris = [t + n for t, n in zip(tris, each)]
    pack.write(args.out)
    print(f'{args.out}: {len(pack.chars)} characters '
          f'({len(pack.kinds)} kinds), {tris[0]} triangles near, '
          f'{tris[1]} far, {tris[2]} farther, in '
          f'{len(pack.batches)} batches, {len(pack.tex_table)} textures, '
          f'{len(pack.geo) // 1024} KB of geometry, '
          f'{len(pack.tex_blob) // 1024} KB of textures')
    return tris[0]


def floats(text):
    return [float(x) for x in text.split(',')]


def race_scales(items):
    out = {}
    for item in items:
        race, scale = item.split('=')
        out[int(race)] = float(scale)
    return out


def main():
    ap = argparse.ArgumentParser(
        description=__doc__.split('\n', maxsplit=1)[0])
    ap.add_argument('game')
    ap.add_argument('--race', type=int)
    ap.add_argument('--look', type=xifiles.parse_look,
                    help='face,head,body,hands,legs,feet,main,sub,ranged')
    ap.add_argument('--from', dest='entity', nargs=2,
                    metavar=('RES', 'ENTITY'))
    ap.add_argument('--crowd', metavar='RES',
                    help='every entity of a player race in a dump')
    ap.add_argument('--at', type=floats, default=[0.0, 0.0, 0.0],
                    help='x,y,z')
    ap.add_argument('--yaw', type=float, default=0.0)
    ap.add_argument('--scale', nargs='*', default=[], metavar='RACE=S',
                    help='a race\'s scale, 1 for a race not given')
    ap.add_argument('--far-shares', type=floats, default=list(FAR_SHARES),
                    help='the shares of triangles kept for far and farther')
    ap.add_argument('--image', default=xifiles.IMAGE,
                    help='the unpacked FFXiMain.dll')
    ap.add_argument('--out', required=True)
    args = ap.parse_args()
    args.scale = race_scales(args.scale)
    build(args)


if __name__ == '__main__':
    sys.exit(main())
