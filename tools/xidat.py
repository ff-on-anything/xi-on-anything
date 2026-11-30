"""Reads FINAL FANTASY XI's DAT files: the chunks, and the models in them.

  py -3.12 tools/xidat.py chunks <file.DAT>

A DAT file is a run of chunks. Each starts with 16 bytes: a 4-character
name, then a word with the chunk's type in its low 7 bits and its size in
16-byte units in the next 19, then 8 bytes the game fills in once loaded.
The chunk's data follows the 16 bytes.
"""
import argparse
import struct
import sys

CHUNK_TYPES = {
    0x20: 'img',  # a texture
    0x29: 'sk2',  # a skeleton
    0x2a: 'os2',  # a skinned mesh
    0x2b: 'mo2',  # a motion
}


def chunks(data):
    """(offset, name, type, size) of each chunk, size including its header."""
    out = []
    at = 0
    while at + 16 <= len(data):
        name = data[at:at + 4].decode('latin-1')
        info = struct.unpack_from('<I', data, at + 4)[0]
        size = ((info >> 7) & 0x7ffff) * 16
        out.append((at, name, info & 0x7f, size))
        if size < 16:
            break
        at += size
    return out


def img_info(data, at):
    """An img chunk's flag, name, width, height, FourCC and data size.

    Its data starts with a flag byte, a 16-character name (as the meshes'
    texture records name it, 'tim     ' and the texture's own name), then
    a BITMAPINFOHEADER. A compressed one (DXT) has its FourCC stored
    backwards after the header, then the size of its texels.
    """
    base = at + 16
    flag = data[base]
    name = data[base + 1:base + 17].decode('latin-1')
    w, h, _, bits = struct.unpack_from('<IIHH', data, base + 0x15)
    fourcc = data[base + 0x39:base + 0x3d][::-1].decode('latin-1')
    size = struct.unpack_from('<I', data, base + 0x3d)[0]
    return flag, name, w, h, bits, fourcc, size


def os2_section(data, base, at):
    """An os2 header's (offset, length) pair at `at`, in bytes from base."""
    off, words = struct.unpack_from('<IH', data, base + at)
    return base + 2 * off, 2 * words


def read_os2(data, at):
    """An os2 chunk: its flags, vertices and command stream.

    The data starts with a header of (32-bit offset, 16-bit length) pairs,
    both in 16-bit words from the start of the data: the command stream
    at +0x06, the bone remap at +0x0c, the vertex counts at +0x12, each
    vertex's bone words at +0x18 and the vertices at +0x1e.

    Rigid vertices (one bone) are a position and a normal, 24 bytes.
    Weighted ones (two bones) are 56 bytes: x, y, z, w, then the normal's
    x, y, z, each as the first bone's value then the second's; w is the
    weight. A bone word holds the bone in bits 0-6, its mirror bone in
    7-13 and the mirror's axis in 14-15. With the remap (flags bit 0x80),
    each bone number is an index into it.
    """
    base = at + 16
    flags = data[base + 2]
    cmd, cmd_len = os2_section(data, base, 0x06)
    remap_at, remap_len = os2_section(data, base, 0x0c)
    counts, _ = os2_section(data, base, 0x12)
    desc, _ = os2_section(data, base, 0x18)
    src, _ = os2_section(data, base, 0x1e)
    nr, nw = struct.unpack_from('<HH', data, counts)
    remap = (struct.unpack_from(f'<{remap_len // 2}H', data, remap_at)
             if flags & 0x80 else None)

    def bone(word):
        b, m = word & 0x7f, (word >> 7) & 0x7f
        if remap:
            b, m = remap[b], remap[m]
        return b, m, word >> 14

    verts = []
    for i in range(nr):
        x, y, z, nx, ny, nz = struct.unpack_from('<6f', data, src + 24 * i)
        d = struct.unpack_from('<H', data, desc + 4 * i)[0]
        verts.append(((x, y, z, 1.0), (0.0,) * 4, (nx, ny, nz),
                      (0.0,) * 3, bone(d), bone(d)))
    for i in range(nw):
        v = struct.unpack_from('<14f', data, src + 24 * nr + 56 * i)
        da, db = struct.unpack_from('<HH', data, desc + 4 * (nr + i))
        verts.append((v[0:8:2], v[1:8:2], v[8:14:2], v[9:14:2],
                      bone(da), bone(db)))
    return {'flags': flags, 'mirror': data[base + 4] & 1, 'verts': verts,
            'nr': nr, 'nw': nw, 'cmd': data[cmd:cmd + cmd_len]}


def os2_draws(cmd, nverts, interleaved):
    """The command stream's draws: (texture name, triangles), a triangle
    three (vertex, u, v) corners; None if it doesn't parse.

    A list (0x54) has n triangles of 30 bytes: three vertices, then
    three (u, v) pairs. A strip (0x5453) has n triangles: the first is
    as a list's, then each of n - 1 corners of 10 bytes (a vertex, u, v)
    makes a triangle with the two before it. `interleaved` reads a
    list's triangle as three such corners instead, to test the layout.
    """
    draws, tex, at = [], None, 0
    while at + 2 <= len(cmd):
        op = struct.unpack_from('<H', cmd, at)[0]
        if op == 0xffff:
            return draws
        if op & 0x8000:
            kind = (op >> 4) & 15
            if kind == 0:
                tex = cmd[at + 2:at + 18].split(b'\0')[0].decode('latin-1')
                at += 0x12
            elif kind == 1:
                at += 0x2e
            else:
                return None
            continue
        n = struct.unpack_from('<H', cmd, at + 2)[0]
        tris = []
        if op == 0x54:
            for t in range(n):
                p = at + 4 + 30 * t
                if interleaved:
                    c = [struct.unpack_from('<Hff', cmd, p + 10 * k)
                         for k in range(3)]
                else:
                    i = struct.unpack_from('<3H', cmd, p)
                    uv = struct.unpack_from('<6f', cmd, p + 6)
                    c = [(i[k], uv[2 * k], uv[2 * k + 1]) for k in range(3)]
                tris.append(c)
            at += 4 + 30 * n
        elif op == 0x5453:
            i = struct.unpack_from('<3H', cmd, at + 4)
            uv = struct.unpack_from('<6f', cmd, at + 10)
            c = [(i[k], uv[2 * k], uv[2 * k + 1]) for k in range(3)]
            tris.append(list(c))
            for t in range(1, n):
                c.append(struct.unpack_from('<Hff', cmd,
                                            at + 34 + 10 * (t - 1)))
                tris.append(c[-3:] if t % 2 == 0 else
                            [c[-2], c[-3], c[-1]])
            at += 0x18 + 10 * n
        elif op == 0x43:
            at += 4 + 10 * n
            continue
        elif op == 0x4353:
            at += 0xc + 2 * n
            continue
        else:
            return None
        if any(v >= nverts for t in tris for v, _, _ in t):
            return None
        draws.append((tex, tris))
    return draws


def compare(found, want):
    """Vertices whose position, weights, normal or bones differ, and
    whose positions alone differ."""
    diff = moved = 0
    for k in range(found['nr'] + found['nw']):
        a, b, na, _, (ba, ma, xa), (bb, mb, xb) = found['verts'][k]
        w = want[k]
        if any(abs(x - y) > 1e-5 for x, y in zip(a + b, w[0:8])):
            moved += 1
        if (any(abs(x - y) > 1e-5 for x, y in zip(a + b + na, w[0:4] +
                                                  w[4:8] + w[8:11])) or
                w[16] != (ba | bb << 8 | ma << 16 | mb << 24) or
                w[17] != (xa | xb << 2)):
            diff += 1
    return diff, moved


def corner_key(a, b, u, v):
    """A corner as positions and texture coordinates, rounded."""
    return tuple(round(x, 4) for x in (*a, *b, u, v))


def tri_key(corners):
    """A triangle whatever corner it starts at or which way it winds."""
    return tuple(sorted(corners))


def game_tris(mesh, uv, ib, items):
    """The game's triangles of one mesh, from the dump's index buffer."""
    out = set()
    for _, _, first, count, prim, _, _, mirror, _ in items:
        if mirror:
            continue
        idx = ib[first:first + (3 * count if prim == 4 else count + 2)]
        for t in range(count):
            tri = idx[3 * t:3 * t + 3] if prim == 4 else idx[t:t + 3]
            out.add(tri_key([corner_key(mesh[i][0:4], mesh[i][4:8], *uv[i])
                             for i in tri]))
    return out


def file_tris(found):
    """The same, from an os2 chunk's command stream."""
    out = set()
    draws = os2_draws(found['cmd'], found['nr'] + found['nw'], False) or []
    for _, tris in draws:
        for t in tris:
            out.add(tri_key([corner_key(found['verts'][i][0],
                                        found['verts'][i][1], u, v)
                             for i, u, v in t]))
    return out


def check(dump_path, res_path, game):
    """Each dumped mesh against the os2 chunks holding its first vertices
    and its first triangle record (chars_*.res): equipment variants share
    their vertices, not their texture coordinates.
    """
    import re  # pylint: disable=import-outside-toplevel
    import chars3ds  # pylint: disable=import-outside-toplevel
    with open(dump_path, 'rb') as f:
        dump = chars3ds.read_dump(f.read())
    meshes, ibs, items = dump[3], dump[4], dump[6]
    with open(res_path, encoding='utf-8') as f:
        text = f.read()
    srcs = re.findall(r'^src \w+ (.*)$', text, re.M)
    firsts = re.findall(r'^tri \w+ (.*)$', text, re.M)
    files = {}
    for path in game:
        with open(path, 'rb') as f:
            files[path] = f.read()
    good = bad = tri_checked = tri_bad = 0
    for i, line in enumerate(srcs):
        pat = bytes.fromhex(line.replace(' ', ''))[:32]
        tri = (bytes.fromhex(firsts[i].replace(' ', ''))[:40]
               if i < len(firsts) else b'')
        mine = [it for it in items if it[0] == i]
        theirs = (game_tris(meshes[i][0], meshes[i][1], ibs[mine[0][1]],
                            mine) if mine else set())
        best, fewest = None, (float('inf'), float('inf'))
        for path, data in files.items():
            for at, name, typ, size in chunks(data):
                if (typ != 0x2a or data.find(pat, at, at + size) < 0 or
                        data.find(tri, at, at + size) < 0):
                    continue
                found = read_os2(data, at)
                if found['nr'] + found['nw'] > len(meshes[i][0]):
                    continue
                diff, moved = compare(found, meshes[i][0])
                # of the variants with these vertices, the one with
                # the triangles the game drew
                score = (diff, len(theirs - file_tris(found)) if not diff
                         else float('inf'))
                if score < fewest:
                    fewest = score
                    best = (diff, moved, path, name, found['nr'] +
                            found['nw'], found)
        if best is None:
            print(f'mesh {i}: not in the files given')
            continue
        diff, moved, path, name, n, found = best
        bad += diff > 0
        good += diff == 0
        if diff:
            print(f'mesh {i} ({name}, {path}): {n} vertices, {diff} differ, '
                  f'{moved} in position')
            continue
        if not mine:
            continue
        ours = file_tris(found)
        tri_checked += 1
        if theirs - ours:
            tri_bad += 1
            print(f'mesh {i} ({name}): {len(theirs - ours)} of the game\'s '
                  f'{len(theirs)} triangles not in the file\'s {len(ours)}')
        elif ours - theirs:
            print(f'mesh {i} ({name}): the file has {len(ours - theirs)} '
                  f'triangles the game did not draw (hidden materials)')
    print(f'{good} meshes match, {bad} differ')
    print(f'triangles: {tri_checked - tri_bad} of {tri_checked} meshes have '
          f'every triangle the game drew')


def main():
    ap = argparse.ArgumentParser(
        description=__doc__.split('\n', maxsplit=1)[0])
    sub = ap.add_subparsers(dest='what', required=True)
    p = sub.add_parser('chunks', help="list a DAT file's chunks")
    p.add_argument('dat')
    p = sub.add_parser('check', help='dumped meshes against the files')
    p.add_argument('dump', help='chars_*.xicd (host/scene_chars_dump.inc)')
    p.add_argument('res', help='its chars_*.res')
    p.add_argument('dats', nargs='+', help='the DAT files to look in')
    a = ap.parse_args()
    if a.what == 'check':
        check(a.dump, a.res, a.dats)
        return
    with open(a.dat, 'rb') as f:
        data = f.read()
    if a.what == 'chunks':
        for at, name, typ, size in chunks(data):
            kind = CHUNK_TYPES.get(typ, '')
            print(f'{at:#08x} {name!r:8} type {typ:#04x} {kind:4} '
                  f'size {size:#x}')


if __name__ == '__main__':
    sys.exit(main())
