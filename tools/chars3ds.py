"""Converts a character dump (host/scene_chars_dump.inc) for the 3DS viewer.

  py -3.12 tools/chars3ds.py <chars_XXXXXXXX.xicd> <out.xc3>

The viewer (platforms/3ds/zone_main.c) skins the characters in its
vertex shader, from the pose they had in the dumped frame. An actor's
triangles of one texture become batches of shared vertices, each using at
most MAX_SLOTS bone matrices, which the viewer uploads as uniforms before
the batch.

A vertex is FFXI's: a position in each of two bones' spaces, the weights
already applied (w is the weight), so the world position is A.a + B.b.
An item's mirrored copy takes the mirror bones and flips the axis the
vertex names, so it is made here as vertices of its own.

Packs are made from your own game files. Keep them on your own console.

Pack layout, little-endian:
  "XC3P0002", ntex, nbatch, where the texture data starts, where the
  geometry starts, its bytes, then
  each texture: as tools/zone3ds.py's (format, width, height, levels,
    offset, bytes)
  each batch: texture (~0 none), flags (1: environment-mapped, whose
    texture's alpha is not its opacity), vertices, indices, vertex
    offset, index offset, bone slots, where its matrices start
  then the texture data and the geometry. A vertex is 44 bytes: a[4],
  b[4], u, v (floats), then the two bones' first uniform (slot times 3)
  as bytes and 2 unused bytes. A slot's matrix is 3 rows of 4 floats:
  world x, y and z as dot products with (x, y, z, w).
"""
import argparse
import os
import struct
import sys

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import zone3ds  # noqa: E402  pylint: disable=wrong-import-position

MAX_SLOTS = 28
GFX_TRIANGLELIST = 4


def read_dump(data):
    r = zone3ds.Reader(data)
    if r.take(8) != b'XICD0002':
        raise SystemExit('not a character dump (XICD0002): dump again')
    view, proj = r.f32(16), r.f32(16)
    nmesh, nib, ntex, nbones, nitem = r.u32(5)
    textures = []
    for _ in range(ntex):
        fmt, w, h, n = r.u32(4)
        textures.append(zone3ds.convert_texture(fmt, w, h, r.take(n)))
    meshes = []
    for _ in range(nmesh):
        n = r.u32()
        verts = [struct.unpack_from('<16f2I', r.take(72)) for _ in range(n)]
        uv = [struct.unpack_from('<2f', r.take(8)) for _ in range(n)]
        meshes.append((verts, uv))
    ibs = []
    for _ in range(nib):
        isize, n = r.u32(2)
        raw = r.take(n)
        kind = 'H' if isize == 2 else 'I'
        fmt = f'<{n // isize}{kind}'
        ibs.append(struct.unpack(fmt, raw))
    bones = [r.f32(16) for _ in range(nbones)]
    items = [r.u32(9) for _ in range(nitem)]
    return view, proj, textures, meshes, ibs, bones, items


def triangles(prim, first, count, idx):
    if prim == GFX_TRIANGLELIST:
        for i in range(count):
            yield idx[first + 3 * i:first + 3 * i + 3]
    else:
        for i in range(count):
            a, b, c = idx[first + i:first + i + 3]
            yield (a, b, c) if i % 2 == 0 else (b, a, c)


def flip(p, axis):
    """A position with the mirror's axis (1 x, 2 y, 3 z) negated."""
    if not axis:
        return p
    q = list(p)
    q[axis - 1] = -q[axis - 1]
    return tuple(q)


def skin_vertex(vert, uv, mirror, bone0):
    """(a, b, uv, global bone a, global bone b) of one vertex."""
    a, b = vert[0:4], vert[4:8]
    bones, axes = vert[16], vert[17]
    if mirror:
        ba, bb = (bones >> 16) & 255, bones >> 24
        a, b = flip(a, axes & 3), flip(b, (axes >> 2) & 3)
    else:
        ba, bb = bones & 255, (bones >> 8) & 255
    return (a, b, (uv[0], 1.0 - uv[1]), bone0 + ba, bone0 + bb)


class Batch:
    """Shared vertices of one texture, using at most MAX_SLOTS bones."""

    def __init__(self, tex, flags):
        self.tex = tex
        self.flags = flags
        self.slots = {}
        self.index = {}
        self.verts = []
        self.tris = []

    def fits(self, tri):
        need = {v[3] for v in tri} | {v[4] for v in tri}
        return len(self.slots) + len(need - self.slots.keys()) <= MAX_SLOTS \
            and len(self.verts) + 3 <= 65535

    def add(self, tri):
        ids = []
        for v in tri:
            for bone in (v[3], v[4]):
                self.slots.setdefault(bone, len(self.slots))
            i = self.index.get(v)
            if i is None:
                i = self.index[v] = len(self.verts)
                self.verts.append(v)
            ids.append(i)
        self.tris.append(ids)

    def pack(self, bones):
        vb = bytearray()
        for a, b, uv, ba, bb in self.verts:
            vb += struct.pack('<10f4B', *a, *b, *uv,
                              3 * self.slots[ba], 3 * self.slots[bb], 0, 0)
        ib = struct.pack(f'<{3 * len(self.tris)}H',
                         *(i for t in self.tris for i in t))
        mats = bytearray()
        for bone, _ in sorted(self.slots.items(), key=lambda s: s[1]):
            m = bones[bone] if bone < len(bones) else (0.0,) * 16
            for col in range(3):
                mats += struct.pack('<4f', m[col], m[4 + col], m[8 + col],
                                    m[12 + col])
        return bytes(vb), ib, bytes(mats)


def groups(items, meshes, ibs):
    """Each actor's triangles by texture, in the order the items came."""
    out = {}
    for mesh, ib, first, count, prim, tex, bone0, mirror, flags in items:
        if mesh >= len(meshes) or ib >= len(ibs):
            continue
        verts, uv = meshes[mesh]
        tris = out.setdefault((bone0, tex, flags), [])
        for tri in triangles(prim, first, count, ibs[ib]):
            if max(tri) < len(verts):
                tris.append(tuple(skin_vertex(verts[i], uv[i], mirror,
                                              bone0) for i in tri))
    return out


def convert(dump, out):
    _, _, textures, meshes, ibs, bones, items = read_dump(dump)
    batches = []
    tris = 0
    # one batch an actor and texture, split where it would pass MAX_SLOTS:
    # triangles in order of their bones, so a batch fills with neighbours
    for (_, tex, flags), group in groups(items, meshes, ibs).items():
        group.sort(key=lambda t: sorted({v[3] for v in t} |
                                        {v[4] for v in t}))
        cur = Batch(tex, flags)
        for t in group:
            if not cur.fits(t):
                batches.append(cur)
                cur = Batch(tex, flags)
            cur.add(t)
            tris += 1
        if cur.tris:
            batches.append(cur)

    tex_blob, tex_table = bytearray(), []
    for fmt, w, h, levels, data in textures:
        tex_table.append((fmt, w, h, levels, len(tex_blob), len(data)))
        tex_blob += data
        tex_blob += bytes(-len(tex_blob) % 128)
    geo, table = bytearray(), []
    for b in batches:
        vb, ib, mats = b.pack(bones)
        voff = len(geo)
        geo += vb
        geo += bytes(-len(geo) % 16)
        ioff = len(geo)
        geo += ib
        geo += bytes(-len(geo) % 16)
        moff = len(geo)
        geo += mats
        table.append((b.tex, b.flags, len(b.verts), len(ib) // 2, voff,
                      ioff, len(b.slots), moff))

    head = bytearray(b'XC3P0002')
    head += struct.pack('<5I', len(tex_table), len(table), 0, 0, len(geo))
    for t in tex_table:
        head += struct.pack('<6I', *t)
    for t in table:
        head += struct.pack('<8I', *t)
    tex_start = len(head) + (-len(head) % 128)
    struct.pack_into('<2I', head, 16, tex_start, tex_start + len(tex_blob))
    with open(out, 'wb') as f:
        f.write(head + bytes(-len(head) % 128))
        f.write(tex_blob)
        f.write(geo)
    print(f'{out}: {len(items)} items, {tris} triangles in {len(table)} '
          f'batches, {len(tex_table)} textures ({len(tex_blob) >> 10} KB), '
          f'geometry {len(geo) >> 10} KB')


def main():
    ap = argparse.ArgumentParser(
        description=__doc__.split('\n', maxsplit=1)[0])
    ap.add_argument('dump')
    ap.add_argument('out')
    a = ap.parse_args()
    with open(a.dump, 'rb') as f:
        convert(f.read(), a.out)


if __name__ == '__main__':
    sys.exit(main())
