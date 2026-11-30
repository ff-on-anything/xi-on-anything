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


def check(dump_path, res_path, game):
    """Each dumped mesh against the os2 chunks holding its first vertices.

    The best of them is the one it came from: several files can hold the
    same vertices.
    """
    import re  # pylint: disable=import-outside-toplevel
    import chars3ds  # pylint: disable=import-outside-toplevel
    with open(dump_path, 'rb') as f:
        meshes = chars3ds.read_dump(f.read())[3]
    with open(res_path, encoding='utf-8') as f:
        srcs = re.findall(r'^src \w+ (.*)$', f.read(), re.M)
    files = {}
    for path in game:
        with open(path, 'rb') as f:
            files[path] = f.read()
    good = bad = 0
    for i, line in enumerate(srcs):
        pat = bytes.fromhex(line.replace(' ', ''))[:32]
        best, fewest = None, float('inf')
        for path, data in files.items():
            for at, name, typ, size in chunks(data):
                if typ != 0x2a or data.find(pat, at, at + size) < 0:
                    continue
                found = read_os2(data, at)
                if found['nr'] + found['nw'] > len(meshes[i][0]):
                    continue
                diff, moved = compare(found, meshes[i][0])
                if diff < fewest:
                    fewest = diff
                    best = (diff, moved, path, name, found['nr'] +
                            found['nw'])
        if best is None:
            print(f'mesh {i}: not in the files given')
            continue
        diff, moved, path, name, n = best
        bad += diff > 0
        good += diff == 0
        if diff:
            print(f'mesh {i} ({name}, {path}): {n} vertices, {diff} differ, '
                  f'{moved} in position')
    print(f'{good} meshes match, {bad} differ')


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
