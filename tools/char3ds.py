"""One animated character for the 3DS viewer, built from the game's files.

  py -3.12 tools/char3ds.py <chars.xicd> <chars.res> <actor> \\
      --skeleton <file.DAT> --motions <file.DAT>:idl0,idl1,idl2 \\
      --dats <file.DAT>... --out <out.xc3>

Everything in the pack comes from the DAT files given (tools/xidat.py):
the meshes, their textures, the skeleton and the motions. A character
dump (host/scene_chars_dump.inc) only says which files this character
wears and where it stands: the meshes it drew, matched to their chunks
as "xidat.py check" matches them.

Each mesh's hide byte hides material classes of the others, as the game
does (scene.c hide_set), so the file's hidden triangles are left out.
The motions are layered in order, a later one's elements over an
earlier one's, without the elements whose scale is not 1: the game
poses those bones itself. Each frame of the pack is every bone's local
rotation (the motion's times the rest), offset and scale; the viewer
interpolates between frames and builds the matrices.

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
import os
import re
import struct
import sys

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import chars3ds  # noqa: E402  pylint: disable=wrong-import-position
import xidat  # noqa: E402  pylint: disable=wrong-import-position
import zone3ds  # noqa: E402  pylint: disable=wrong-import-position

# a mesh's hide byte, and the material classes it hides (scene.c)
HIDES = {2: (1,), 3: (1, 2), 4: (1, 2, 3), 5: (1, 2, 3, 8, 4),
         6: (1, 2, 3, 8), 0x12: (5,), 0x22: (7,), 0x32: (6,)}


def actor_of(res_path, actor):
    """An actor's first bone, bone count and skeleton bytes (chars.res)."""
    with open(res_path, encoding='utf-8') as f:
        lines = f.read().splitlines()
    for i, line in enumerate(lines):
        m = re.match(r'actor (\d+) bone (\d+) bones (\d+)', line)
        if m and int(m.group(1)) == actor:
            raw = bytes.fromhex(''.join(lines[i + 1].split()[2:]))
            return int(m.group(2)), int(m.group(3)), raw[0x70:0x70 + 44]
    raise SystemExit(f'no actor {actor} in {res_path}')


def find_textures(dats):
    """Every img chunk by its 16-character name: (format, w, h, texels)."""
    out = {}
    for path in dats:
        with open(path, 'rb') as f:
            data = f.read()
        for at, _, typ, _ in xidat.chunks(data):
            if typ != 0x20:
                continue
            flag, name, w, h, _, fourcc, size = xidat.img_info(data, at)
            if flag == 0xa1 and fourcc.startswith('DXT') and name not in out:
                fmt = struct.unpack('<I', fourcc.encode('latin-1'))[0]
                texels = data[at + 16 + 0x45:at + 16 + 0x45 + size]
                out[name] = (fmt, w, h, texels)
    return out


def merged_motion(path, names):
    """The motions' channels per bone, later layers over earlier ones."""
    with open(path, 'rb') as f:
        data = f.read()
    by_name = {name: xidat.read_mo2(data, at)
               for at, name, typ, _ in xidat.chunks(data) if typ == 0x2b}
    layers = [by_name[n] for n in names]
    bones = {}
    for m in layers:
        for b, ch in m['bones'].items():
            if all(abs(c[0] - 1.0) < 1e-6 for c in ch[2]):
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


def build(args):
    with open(args.dump, 'rb') as f:
        dump = chars3ds.read_dump(f.read())
    palette, items = dump[5], dump[6]
    bone0, nb, head = actor_of(args.res, args.actor)
    sources = xidat.check(args.dump, args.res, args.dats, quiet=True)
    meshes = sorted({it[0] for it in items if it[6] == bone0})
    with open(args.skeleton, 'rb') as f:
        data = f.read()
    skel = next((xidat.read_sk2(data, at)
                 for at, _, typ, _ in xidat.chunks(data)
                 if typ == 0x29 and data[at + 16:at + 60] == head), None)
    if not skel or len(skel) != nb:
        raise SystemExit('the skeleton file has not this actor\'s skeleton')
    path, names = args.motions.rsplit(':', 1)
    motion = merged_motion(path, names.split(','))

    found = []
    for i in meshes:
        if i not in sources:
            print(f'mesh {i}: not found in the files, left out')
            continue
        path, at = sources[i]
        with open(path, 'rb') as f:
            found.append(xidat.read_os2(f.read(), at))
    hidden = set()
    for m in found:
        hidden |= set(HIDES.get(m['hide'], ()))
    textures = find_textures(args.dats)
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
    geo += struct.pack(f'<{nb}I', *(p for p, _, _, _ in skel))
    geo += bytes(-len(geo) % 16)
    frames_at = len(geo)
    for f in frames_of(skel, motion):
        geo += struct.pack('<10f', *f)

    # where the character stands: the root the game had under bone 0
    ident = [1.0, 0, 0, 0, 0, 1.0, 0, 0, 0, 0, 1.0, 0, 0, 0, 0, 1.0]
    rest = xidat.pose(skel, [motion], 0, ident, 'motion*rest')
    root = xidat.mat_mul(xidat.mat_inverse_rigid(rest[0]), palette[bone0])
    for i, v in enumerate(args.offset):
        root[12 + i] += v

    head_b = bytearray(b'XC3A0001')
    head_b += struct.pack('<4If', len(tex_table), len(table), nb,
                          motion['frames'], motion['speed'])
    head_b += struct.pack('<16f', *root)
    head_b += struct.pack('<5I', 0, 0, len(geo), parents_at, frames_at)
    for t in tex_table:
        head_b += struct.pack('<6I', *t)
    for t in table:
        head_b += struct.pack('<8I', *t)
    tex_start = len(head_b) + (-len(head_b) % 128)
    struct.pack_into('<2I', head_b, 92, tex_start, tex_start + len(tex_blob))
    with open(args.out, 'wb') as f:
        f.write(head_b + bytes(-len(head_b) % 128))
        f.write(tex_blob)
        f.write(geo)
    frames = motion['frames']
    print(f'{args.out}: {len(found)} meshes, {tris} triangles in '
          f'{len(table)} batches, {len(names)} textures '
          f'({sum(n in textures for n in names)} found), {nb} bones, '
          f'{frames} frames; hidden classes {sorted(hidden)}')


def skin(vert, uv, mirror):
    """A vertex for chars3ds's Batch: a, b, uv and the two bones."""
    a, b, _, _, (ba, ma, xa), (bb, mb, xb) = vert
    if mirror:
        a, b = chars3ds.flip(a, xa), chars3ds.flip(b, xb)
        ba, bb = ma, mb
    return (tuple(a), tuple(b), (uv[0], uv[1]), ba, bb)


def main():
    ap = argparse.ArgumentParser(
        description=__doc__.split('\n', maxsplit=1)[0])
    ap.add_argument('dump')
    ap.add_argument('res')
    ap.add_argument('actor', type=int)
    ap.add_argument('--skeleton', required=True)
    ap.add_argument('--motions', required=True, help='file:name,name,...')
    ap.add_argument('--dats', nargs='+', required=True)
    ap.add_argument('--offset', type=lambda s: [float(x) for x in
                                                 s.split(',')],
                    default=[0.0, 0.0, 0.0],
                    help='x,y,z added to where the character stands')
    ap.add_argument('--out', required=True)
    build(ap.parse_args())


if __name__ == '__main__':
    sys.exit(main())
