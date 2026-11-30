"""Converts a zone dump (host/scene_dump.inc) into a pack for the 3DS viewer.

  py -3.12 tools/zone3ds.py <zone_XXXXXXXX.xizd> <out.xz3> [--cell 32]

The pack is what platforms/3ds/zone_main.c draws. It holds:
  - textures, decoded from D3D formats and tiled for the PICA200
    (RGB565, or RGBA4 when a texture has alpha)
  - the zone's triangles in world space, grouped into square cells on
    the ground plane and, within a cell, into batches of one texture and
    material
  - where the game's camera was

Packs are made from your own game files. Keep them on your own console.

Pack layout, little-endian:
  "XZ3P0001", cam[3], fwd[3], up[3] (floats), ntex, ncell, nbatch,
  vbytes, where the texture data starts, where the vertex data starts,
  then
  ntex times: format (0 RGB565, 1 RGBA4), width, height, offset, bytes
  ncell times: min[3], max[3] (floats), first batch, batches
  nbatch times: texture (~0 none), flags (1 alpha test, 2 blended,
    4 clamped), vertices, offset
  then the texture data and the vertex data (24-byte vertices: float
  x, y, z, u, v, then RGBA bytes). Offsets in the tables are from the
  start of their data, and every texture starts 128-byte aligned.
"""
import argparse
import collections
import struct
import sys

DXT1, DXT2, DXT3, DXT4, DXT5 = (struct.unpack('<I', s)[0] for s in (
    b'DXT1', b'DXT2', b'DXT3', b'DXT4', b'DXT5'))
D3DPT_TRIANGLELIST, D3DPT_TRIANGLESTRIP = 4, 5


class Reader:
    """Little-endian reads from a bytes object."""

    def __init__(self, data):
        self.data, self.at = data, 0

    def take(self, n):
        b = self.data[self.at:self.at + n]
        self.at += n
        return b

    def u32(self, n=1):
        v = struct.unpack_from(f'<{n}I', self.data, self.at)
        self.at += 4 * n
        return v if n > 1 else v[0]

    def f32(self, n):
        v = struct.unpack_from(f'<{n}f', self.data, self.at)
        self.at += 4 * n
        return v


# --- textures ---------------------------------------------------------------

def rgb565(c):
    r, g, b = (c >> 11) & 31, (c >> 5) & 63, c & 31
    return (r * 255 + 15) // 31, (g * 255 + 31) // 63, (b * 255 + 15) // 31


def dxt_colors(c0, c1, four):
    a, b = rgb565(c0), rgb565(c1)
    if four or c0 > c1:
        return [a + (255,), b + (255,),
                tuple((2 * x + y) // 3 for x, y in zip(a, b)) + (255,),
                tuple((x + 2 * y) // 3 for x, y in zip(a, b)) + (255,)]
    return [a + (255,), b + (255,),
            tuple((x + y) // 2 for x, y in zip(a, b)) + (255,), (0, 0, 0, 0)]


def dxt5_alphas(a0, a1):
    if a0 > a1:
        return [a0, a1] + [((7 - i) * a0 + i * a1) // 7 for i in range(1, 7)]
    return ([a0, a1] + [((5 - i) * a0 + i * a1) // 5 for i in range(1, 5)]
            + [0, 255])


def decode_dxt(fmt, w, h, data):
    """RGBA rows, top first."""
    px = [[(0, 0, 0, 255)] * w for _ in range(h)]
    bw, bh = max(1, (w + 3) // 4), max(1, (h + 3) // 4)
    size = 8 if fmt == DXT1 else 16
    for by in range(bh):
        for bx in range(bw):
            at = (by * bw + bx) * size
            blk = data[at:at + size]
            if len(blk) < size:
                continue
            alpha = None
            if fmt in (DXT2, DXT3):
                bits = int.from_bytes(blk[:8], 'little')
                alpha = [((bits >> (4 * i)) & 15) * 17 for i in range(16)]
            elif fmt in (DXT4, DXT5):
                table = dxt5_alphas(blk[0], blk[1])
                bits = int.from_bytes(blk[2:8], 'little')
                alpha = [table[(bits >> (3 * i)) & 7] for i in range(16)]
            col = blk[-8:]
            c0, c1, idx = struct.unpack('<HHI', col)
            pal = dxt_colors(c0, c1, fmt != DXT1)
            for i in range(16):
                x, y = bx * 4 + (i & 3), by * 4 + (i >> 2)
                if x < w and y < h:
                    p = pal[(idx >> (2 * i)) & 3]
                    if alpha is not None:
                        p = p[:3] + (alpha[i],)
                    px[y][x] = p
    return px


def decode_plain(fmt, w, h, data):
    """RGBA rows, top first, for the uncompressed formats; None if unknown."""
    bpp = {21: 4, 22: 4, 23: 2, 24: 2, 25: 2, 26: 2}.get(fmt)
    if not bpp or len(data) < w * h * bpp:
        return None
    px = []
    for y in range(h):
        row = []
        for x in range(w):
            at = (y * w + x) * bpp
            if bpp == 4:
                b, g, r, a = data[at:at + 4]
                row.append((r, g, b, 255 if fmt == 22 else a))
                continue
            c = data[at] | data[at + 1] << 8
            if fmt == 23:
                row.append(rgb565(c) + (255,))
            elif fmt == 26:
                row.append(tuple(((c >> s) & 15) * 17 for s in (8, 4, 0, 12)))
            else:
                r, g, b = ((c >> 10) & 31, (c >> 5) & 31, c & 31)
                a = 255 if fmt == 24 or c & 0x8000 else 0
                row.append((r * 255 // 31, g * 255 // 31, b * 255 // 31, a))
        px.append(row)
    return px


def morton(x, y):
    """The PICA200's order of texels within an 8x8 tile."""
    return ((x & 1) | (y & 1) << 1 | (x & 2) << 1 | (y & 2) << 2 |
            (x & 4) << 2 | (y & 4) << 3)


def tile(px):
    """Rows (top first) as PICA200 16-bit texels: format and bytes.

    The PICA200 stores a texture bottom row first, in 8x8 tiles, so
    texture coordinate t runs up the image (the converter turns D3D's v
    into 1 - v). Textures smaller than 8 texels are scaled up to 8.
    """
    h, w = len(px), len(px[0])
    tw, th = max(8, w), max(8, h)
    alpha = any(p[3] < 250 for row in px for p in row)
    out = bytearray(tw * th * 2)
    for ty in range(th):
        src = px[(ty * h) // th]
        yb = th - 1 - ty
        for tx in range(tw):
            r, g, b, a = src[(tx * w) // tw]
            if alpha:
                v = (r >> 4) << 12 | (g >> 4) << 8 | (b >> 4) << 4 | a >> 4
            else:
                v = (r >> 3) << 11 | (g >> 2) << 5 | b >> 3
            at = ((yb // 8) * (tw // 8) + tx // 8) * 64 + morton(tx, yb)
            struct.pack_into('<H', out, at * 2, v)
    return (1 if alpha else 0), tw, th, bytes(out)


def convert_texture(fmt, w, h, data):
    if fmt in (DXT1, DXT2, DXT3, DXT4, DXT5):
        px = decode_dxt(fmt, w, h, data)
    else:
        px = decode_plain(fmt, w, h, data)
    if px is None:
        px = [[(128, 128, 128, 255)] * max(w, 1) for _ in range(max(h, 1))]
    return tile(px)


# --- geometry ---------------------------------------------------------------

def transform(m, x, y, z):
    """D3D row vectors: p * M."""
    return (x * m[0] + y * m[4] + z * m[8] + m[12],
            x * m[1] + y * m[5] + z * m[9] + m[13],
            x * m[2] + y * m[6] + z * m[10] + m[14])


def triangles(prim, count):
    """Vertex indices of a list's or a strip's triangles."""
    if prim == D3DPT_TRIANGLELIST:
        for i in range(count):
            yield 3 * i, 3 * i + 1, 3 * i + 2
    else:
        for i in range(count):
            yield (i, i + 1, i + 2) if i % 2 == 0 else (i + 1, i, i + 2)


def camera(view):
    """Position, forward and up in the world, from a D3D view matrix."""
    right = (view[0], view[4], view[8])
    up = (view[1], view[5], view[9])
    fwd = (view[2], view[6], view[10])
    t = (view[12], view[13], view[14])
    pos = tuple(-(t[0] * right[i] + t[1] * up[i] + t[2] * fwd[i])
                for i in range(3))
    return pos, fwd, up


def align(b, n=128):
    return b + bytes(-len(b) % n)


def convert(dump, out, cell_size):
    r = Reader(dump)
    if r.take(8) != b'XIZD0001':
        raise SystemExit('not a zone dump (XIZD0001)')
    view = r.f32(16)
    ninst, nvb, ntex = r.u32(3)
    textures = []
    for _ in range(ntex):
        fmt, w, h, n = r.u32(4)
        textures.append(convert_texture(fmt, w, h, r.take(n)))
    vbs = []
    for _ in range(nvb):
        n = r.u32()
        vbs.append(r.take(n))

    # (cell, texture, flags) -> vertex bytes
    batches = collections.defaultdict(bytearray)
    boxes = {}
    tris = 0
    for _ in range(ninst):
        world = r.f32(16)
        iflags, nsub = r.u32(2)
        for _ in range(nsub):
            vb, tex, prim, count, sflags = r.u32(5)
            data = vbs[vb]
            flags = ((1 if iflags & 1 else 0) |
                     (2 if sflags & 1 or iflags & 8 else 0) |
                     (4 if iflags & 2 else 0))
            for tri in triangles(prim, count):
                verts = []
                for i in tri:
                    x, y, z = struct.unpack_from('<3f', data, i * 36)
                    color = data[i * 36 + 24:i * 36 + 28]  # B, G, R, A
                    u, v = struct.unpack_from('<2f', data, i * 36 + 28)
                    verts.append((transform(world, x, y, z), u, v, color))
                p = [v[0] for v in verts]
                if p[0] == p[1] or p[1] == p[2] or p[0] == p[2]:
                    continue
                cx = sum(q[0] for q in p) / 3
                cz = sum(q[2] for q in p) / 3
                cell = (int(cx // cell_size), int(cz // cell_size))
                key = (cell, tex, flags)
                buf = batches[key]
                for (x, y, z), u, v, c in verts:
                    buf += struct.pack('<5f4B', x, y, z, u, 1.0 - v,
                                       c[2], c[1], c[0], c[3])
                lo, hi = boxes.get(cell, ([1e30] * 3, [-1e30] * 3))
                for q in p:
                    lo = [min(a, b) for a, b in zip(lo, q)]
                    hi = [max(a, b) for a, b in zip(hi, q)]
                boxes[cell] = (lo, hi)
                tris += 1

    cells = sorted(boxes)
    cam, fwd, up = camera(view)
    tex_blob, tex_table = bytearray(), []
    for fmt, w, h, data in textures:
        tex_table.append((fmt, w, h, len(tex_blob), len(data)))
        tex_blob += data
        tex_blob += bytes(-len(tex_blob) % 128)
    vert_blob, cell_table, batch_table = bytearray(), [], []
    for cell in cells:
        first = len(batch_table)
        # opaque first, blended last, within a cell
        keys = sorted((k for k in batches if k[0] == cell),
                      key=lambda k: (k[2] & 2, k[1]))
        for k in keys:
            data = batches[k]
            batch_table.append((k[1], k[2], len(data) // 24, len(vert_blob)))
            vert_blob += data
            vert_blob += bytes(-len(vert_blob) % 16)
        lo, hi = boxes[cell]
        cell_table.append((lo, hi, first, len(batch_table) - first))

    head = bytearray(b'XZ3P0001')
    head += struct.pack('<9f', *cam, *fwd, *up)
    head += struct.pack('<6I', len(tex_table), len(cell_table),
                        len(batch_table), len(vert_blob), 0, 0)
    for t in tex_table:
        head += struct.pack('<5I', *t)
    for lo, hi, first, n in cell_table:
        head += struct.pack('<6f2I', *lo, *hi, first, n)
    for b in batch_table:
        head += struct.pack('<4I', *b)
    tex_start = len(head) + (-len(head) % 128)
    struct.pack_into('<2I', head, 60, tex_start, tex_start + len(tex_blob))
    with open(out, 'wb') as f:
        f.write(align(bytes(head)))
        f.write(bytes(tex_blob))
        f.write(bytes(vert_blob))
    print(f'{out}: {tris} triangles in {len(cell_table)} cells and '
          f'{len(batch_table)} batches, {len(tex_table)} textures '
          f'({len(tex_blob) >> 10} KB), vertices {len(vert_blob) >> 20} MB')


def main():
    ap = argparse.ArgumentParser(
        description=__doc__.split('\n', maxsplit=1)[0])
    ap.add_argument('dump')
    ap.add_argument('out')
    ap.add_argument('--cell', type=float, default=32.0,
                    help='cell size on the ground, in game units')
    a = ap.parse_args()
    with open(a.dump, 'rb') as f:
        convert(f.read(), a.out, a.cell)


if __name__ == '__main__':
    sys.exit(main())
