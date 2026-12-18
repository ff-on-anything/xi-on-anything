"""Offline FFXI Sk2/Os2 skinned .glb exporter and 3D prop builder.

Parses FFXI 0x29 (Sk2 skeleton), 0x2a (Os2 skinned mesh), and 0x20 (DXT
texture) chunks straight from local .DAT files, computes the exact mesh_hash
used by host/scene.c and tex_hash used by gfx_pbr_hash_tex(), and exports
valid glTF 2.0 (.glb) assets plus models.json entries for Phase 3 overrides.

    python3 tools/pbr/pbr_model_export.py export --skl ROM/27/82.DAT \\
        --dat ROM/27/87.dat --out pack/models/hume_m_head.glb
    python3 tools/pbr/pbr_model_export.py prop-tree \\
        --out pack/models/olive_tree.glb --tex-hash b6def5852d5c58a2
"""

import argparse
import json
import math
import os
import struct
import sys
import zlib

FNV_OFFSET = 14695981039346656037
FNV_PRIME = 1099511628211
MASK64 = (1 << 64) - 1


def fnv1a(data, seed=FNV_OFFSET):
    """Computes 64-bit FNV-1a over bytes."""
    h = seed
    for b in data:
        h = ((h ^ b) * FNV_PRIME) & MASK64
    return h


def hash_tex(w, h, fourcc_u32, raw_bytes):
    """Matches gfx_pbr_hash_tex() in runtime/portable/gfx/gfx_pbr_pack.c."""
    hv = fnv1a(struct.pack('<III', w, h, fourcc_u32))
    if raw_bytes:
        hv = fnv1a(raw_bytes, hv)
    return hv or 1


def hash_char_mesh(nr, nw, verts_bytes):
    """Matches mesh_build() mesh_hash in host/scene.c."""
    hv = fnv1a(struct.pack('<II', nr, nw))
    if verts_bytes:
        hv = fnv1a(verts_bytes, hv)
    return hv or 1


def walk_dat_chunks(raw):
    """Yields (chunk_type, tag_bytes, payload_bytes) from an FFXI .DAT."""
    off = 0
    n = len(raw)
    while off + 16 <= n:
        tag = raw[off:off + 4]
        info = struct.unpack_from('<I', raw, off + 4)[0]
        ct = info & 0x7f
        cl = ((info >> 7) & 0x7ffff) * 16
        if cl < 16 or off + cl > n:
            break
        yield ct, tag, raw[off + 16:off + cl]
        off += cl


def decode_rgb565(c):
    """Unpacks RGB565 into 8-bit (r, g, b)."""
    return (((c >> 11) & 31) * 255 // 31,
            ((c >> 5) & 63) * 255 // 63,
            (c & 31) * 255 // 31)


def decode_dxt(src, kind, w, h):
    """Decodes DXT1 (1), DXT3 (3), or DXT5 (5) bytes into RGBA8 bytearray."""
    blk = 8 if kind == 1 else 16
    bw = (w + 3) // 4
    bh = (h + 3) // 4
    out = bytearray(w * h * 4)
    pos = 0
    for by in range(bh):
        for bx in range(bw):
            cb = pos if kind == 1 else pos + 8
            c0, c1, bits = struct.unpack_from('<HHI', src, cb)
            p0 = decode_rgb565(c0)
            p1 = decode_rgb565(c1)
            if kind != 1 or c0 > c1:
                pal = (
                    (*p0, 255),
                    (*p1, 255),
                    ((2 * p0[0] + p1[0]) // 3, (2 * p0[1] + p1[1]) // 3,
                     (2 * p0[2] + p1[2]) // 3, 255),
                    ((p0[0] + 2 * p1[0]) // 3, (p0[1] + 2 * p1[1]) // 3,
                     (p0[2] + 2 * p1[2]) // 3, 255),
                )
            else:
                pal = (
                    (*p0, 255),
                    (*p1, 255),
                    ((p0[0] + p1[0]) // 2, (p0[1] + p1[1]) // 2,
                     (p0[2] + p1[2]) // 2, 255),
                    (0, 0, 0, 0),
                )
            alphas = [255] * 16
            if kind == 3:
                for i in range(16):
                    v = (src[pos + i // 2] >> ((i & 1) * 4)) & 15
                    alphas[i] = v * 17
            elif kind == 5:
                a0, a1 = src[pos], src[pos + 1]
                at = [a0, a1, 0, 0, 0, 0, 0, 0]
                for i in range(2, 8):
                    if a0 > a1:
                        at[i] = ((8 - i) * a0 + (i - 1) * a1) // 7
                    elif i < 6:
                        at[i] = ((6 - i) * a0 + (i - 1) * a1) // 5
                    else:
                        at[i] = 0 if i == 6 else 255
                ab = 0
                for i in range(6):
                    ab |= src[pos + 2 + i] << (8 * i)
                for i in range(16):
                    alphas[i] = at[(ab >> (3 * i)) & 7]
            for i in range(16):
                x = bx * 4 + (i & 3)
                y = by * 4 + (i >> 2)
                if x < w and y < h:
                    c = pal[(bits >> (2 * i)) & 3]
                    di = (y * w + x) * 4
                    out[di] = c[0]
                    out[di + 1] = c[1]
                    out[di + 2] = c[2]
                    out[di + 3] = c[3] if kind == 1 else alphas[i]
            pos += blk
    return bytes(out)


def encode_png_rgba(w, h, rgba):
    """Encodes tightly packed RGBA8 bytes into a valid PNG byte string."""
    def chunk(tag, data):
        crc = zlib.crc32(tag + data) & 0xffffffff
        return struct.pack('>I', len(data)) + tag + data + struct.pack('>I',
                                                                       crc)

    rows = bytearray()
    stride = w * 4
    for y in range(h):
        rows.append(0)
        rows.extend(rgba[y * stride:(y + 1) * stride])
    ihdr = struct.pack('>IIBBBBB', w, h, 8, 6, 0, 0, 0)
    return (b'\x89PNG\r\n\x1a\n' + chunk(b'IHDR', ihdr) +
            chunk(b'IDAT', zlib.compress(bytes(rows), 6)) + chunk(b'IEND', b''))


def parse_dat_textures(raw):
    """Extracts 0x20 textures as {full_key: (tex_hash, w, h, rgba)}."""
    out = {}
    for ct, _, p in walk_dat_chunks(raw):
        if ct != 0x20 or len(p) < 69:
            continue
        cat = p[1:9].decode('latin1', 'replace').rstrip('\x00 ').lower()
        name = p[9:17].decode('latin1', 'replace').rstrip('\x00 ').lower()
        w, h = struct.unpack_from('<ii', p, 21)
        fcc = p[57:61][::-1]
        if w <= 0 or h <= 0 or fcc[:3] != b'DXT' or fcc[3:4] not in b'135':
            continue
        kind = fcc[3] - ord('0')
        blk = 8 if kind == 1 else 16
        dsz = ((w + 3) // 4) * ((h + 3) // 4) * blk
        if 69 + dsz > len(p):
            continue
        dxt = p[69:69 + dsz]
        fcc_u32 = struct.unpack('<I', fcc)[0]
        th = hash_tex(w, h, fcc_u32, dxt)
        rgba = decode_dxt(dxt, kind, w, h)
        key = (cat, name)
        out[key] = (th, w, h, rgba)
    return out


# --- 4x4 column-major matrix helpers (glTF & FFXI palette convention) ---

def mat4_id():
    """Returns a 4x4 identity matrix in column-major order."""
    return [1.0, 0.0, 0.0, 0.0,
            0.0, 1.0, 0.0, 0.0,
            0.0, 0.0, 1.0, 0.0,
            0.0, 0.0, 0.0, 1.0]


def mat4_from_qt(qx, qy, qz, qw, tx, ty, tz):
    """Builds a column-major rigid 4x4 matrix from quaternion + translation."""
    ql = math.sqrt(qx * qx + qy * qy + qz * qz + qw * qw)
    if ql > 1e-8:
        qx, qy, qz, qw = qx / ql, qy / ql, qz / ql, qw / ql
    xx, yy, zz = qx * qx, qy * qy, qz * qz
    xy, xz, yz = qx * qy, qx * qz, qy * qz
    wx, wy, wz = qw * qx, qw * qy, qw * qz
    return [
        1.0 - 2.0 * (yy + zz), 2.0 * (xy + wz), 2.0 * (xz - wy), 0.0,
        2.0 * (xy - wz), 1.0 - 2.0 * (xx + zz), 2.0 * (yz + wx), 0.0,
        2.0 * (xz + wy), 2.0 * (yz - wx), 1.0 - 2.0 * (xx + yy), 0.0,
        tx, ty, tz, 1.0,
    ]


def mat4_mul(a, b):
    """Multiplies column-major 4x4 matrices A * B."""
    out = [0.0] * 16
    for col in range(4):
        for row in range(4):
            out[col * 4 + row] = (
                a[0 * 4 + row] * b[col * 4 + 0] +
                a[1 * 4 + row] * b[col * 4 + 1] +
                a[2 * 4 + row] * b[col * 4 + 2] +
                a[3 * 4 + row] * b[col * 4 + 3]
            )
    return out


def mat4_inv_rigid(m):
    """Inverts a column-major rigid (rotation + translation) mat4."""
    r00, r10, r20 = m[0], m[1], m[2]
    r01, r11, r21 = m[4], m[5], m[6]
    r02, r12, r22 = m[8], m[9], m[10]
    tx, ty, tz = m[12], m[13], m[14]
    itx = -(r00 * tx + r10 * ty + r20 * tz)
    ity = -(r01 * tx + r11 * ty + r21 * tz)
    itz = -(r02 * tx + r12 * ty + r22 * tz)
    return [
        r00, r01, r02, 0.0,
        r10, r11, r12, 0.0,
        r20, r21, r22, 0.0,
        itx, ity, itz, 1.0,
    ]


def mat4_xform_pt(m, p):
    """Transforms 3D point p by column-major 4x4 matrix m."""
    return (
        m[0] * p[0] + m[4] * p[1] + m[8] * p[2] + m[12],
        m[1] * p[0] + m[5] * p[1] + m[9] * p[2] + m[13],
        m[2] * p[0] + m[6] * p[1] + m[10] * p[2] + m[14],
    )


def mat4_xform_dir(m, v):
    """Transforms 3D direction v by upper-left 3x3 of column-major matrix m."""
    return (
        m[0] * v[0] + m[4] * v[1] + m[8] * v[2],
        m[1] * v[0] + m[5] * v[1] + m[9] * v[2],
        m[2] * v[0] + m[6] * v[1] + m[10] * v[2],
    )


def norm3(v):
    """Normalizes a 3-tuple vector safely."""
    l = math.sqrt(v[0] * v[0] + v[1] * v[1] + v[2] * v[2])
    if l > 1e-6:
        return (v[0] / l, v[1] / l, v[2] / l)
    return (0.0, -1.0, 0.0)


def parse_sk2_bones(raw):
    """Parses the first 0x29 Sk2 skeleton into global bind matrices."""
    for ct, _, p in walk_dat_chunks(raw):
        if ct != 0x29 or len(p) < 4:
            continue
        nb = struct.unpack_from('<H', p, 2)[0]
        if 4 + nb * 30 > len(p):
            continue
        parents = []
        locals_m = []
        for b in range(nb):
            off = 4 + b * 30
            par = p[off]
            qx, qy, qz, qw, tx, ty, tz = struct.unpack_from('<7f', p, off + 2)
            parents.append(par)
            locals_m.append(mat4_from_qt(qx, qy, qz, qw, tx, ty, tz))
        globals_m = []
        for b in range(nb):
            par = parents[b]
            if b == 0 or par >= b:
                globals_m.append(locals_m[b])
            else:
                globals_m.append(mat4_mul(globals_m[par], locals_m[b]))
        ibms = [mat4_inv_rigid(m) for m in globals_m]
        return parents, globals_m, ibms
    return None, None, None


def decode_os2_bones(da, db, remap):
    """Decodes 16-bit bone descriptors identically to cv_bones() in scene.c."""
    ba = da & 0x7f
    bb = db & 0x7f
    ma = (da >> 7) & 0x7f
    mb = (db >> 7) & 0x7f
    if remap:
        ba = remap[ba] if ba < len(remap) else 0
        bb = remap[bb] if bb < len(remap) else 0
        ma = remap[ma] if ma < len(remap) else 0
        mb = remap[mb] if mb < len(remap) else 0
    bones = ((ba & 0xff) | ((bb & 0xff) << 8) | ((ma & 0xff) << 16) |
             ((mb & 0xff) << 24))
    mirror = (da >> 14) | ((db >> 14) << 2)
    return bones, mirror, ba, bb, ma, mb


SIGN_AXIS = (
    (1.0, 1.0, 1.0),
    (-1.0, 1.0, 1.0),
    (1.0, -1.0, 1.0),
    (1.0, 1.0, -1.0),
)


def parse_os2_mesh(raw):
    """Parses the first 0x2a Os2 mesh chunk and computes exact mesh_hash."""
    for ct, _, p in walk_dat_chunks(raw):
        if ct != 0x2a or len(p) < 40:
            continue
        ver = p[0]
        flags = p[2]
        mirror_flag = p[4] & 1
        if ver > 1 or (flags & 0x7f) != 0:
            continue
        cmd_off = struct.unpack_from('<I', p, 6)[0] * 2
        remap_off, remap_cnt = struct.unpack_from('<IH', p, 12)
        remap_off *= 2
        cnt_off = struct.unpack_from('<I', p, 18)[0] * 2
        desc_off = struct.unpack_from('<I', p, 24)[0] * 2
        src_off = struct.unpack_from('<I', p, 30)[0] * 2
        remap = None
        if flags & 0x80:
            remap = list(struct.unpack_from(f'<{remap_cnt}H', p, remap_off))
        nr, nw = struct.unpack_from('<HH', p, cnt_off)
        verts = []
        vbytes = bytearray()
        for i in range(nr):
            ax, ay, az, nax, nay, naz = struct.unpack_from(
                '<6f', p, src_off + 24 * i)
            d = struct.unpack_from('<H', p, desc_off + 4 * i)[0]
            bones, mir, ba, bb, ma, mb = decode_os2_bones(d, d, remap)
            vbytes.extend(struct.pack(
                '<16fII', ax, ay, az, 1.0, 0.0, 0.0, 0.0, 0.0,
                nax, nay, naz, 0.0, 0.0, 0.0, 0.0, 0.0, bones, mir))
            verts.append(((ax, ay, az, 1.0), (0.0, 0.0, 0.0, 0.0),
                          (nax, nay, naz), (0.0, 0.0, 0.0),
                          (ba, bb, ma, mb), mir))
        wbase = src_off + 24 * nr
        for i in range(nw):
            r = struct.unpack_from('<14f', p, wbase + 56 * i)
            va = (r[0], r[2], r[4], r[6])
            vb = (r[1], r[3], r[5], r[7])
            na = (r[8], r[10], r[12])
            nb = (r[9], r[11], r[13])
            da, db = struct.unpack_from('<HH', p, desc_off + 4 * (nr + i))
            bones, mir, ba, bb, ma, mb = decode_os2_bones(da, db, remap)
            vbytes.extend(struct.pack(
                '<16fII', va[0], va[1], va[2], va[3],
                vb[0], vb[1], vb[2], vb[3],
                na[0], na[1], na[2], 0.0, nb[0], nb[1], nb[2], 0.0,
                bones, mir))
            verts.append((va, vb, na, nb, (ba, bb, ma, mb), mir))
        mh = hash_char_mesh(nr, nw, bytes(vbytes))
        tris = parse_os2_cmd(p, cmd_off)
        return {
            'mesh_hash': mh,
            'nr': nr,
            'nw': nw,
            'mirror': mirror_flag,
            'verts': verts,
            'tris': tris,
        }
    return None


def parse_os2_cmd(p, off):
    """Parses Os2 draw commands into list of (tex_key, [(vidx, u, v), ...])."""
    groups = []
    cur_tex = ('', '')
    pos = off
    for _ in range(100000):
        if pos + 2 > len(p):
            break
        op = struct.unpack_from('<H', p, pos)[0]
        if op == 0xffff:
            break
        if op & 0x8000:
            k = (op >> 4) & 15
            if k == 1:
                pos += 0x2e
            elif k == 0:
                cat = p[pos + 2:pos + 10].decode('latin1', 'replace')
                nm = p[pos + 10:pos + 18].decode('latin1', 'replace')
                cur_tex = (cat.rstrip('\x00 ').lower(),
                           nm.rstrip('\x00 ').lower())
                pos += 0x12
            else:
                break
            continue
        n = struct.unpack_from('<H', p, pos + 2)[0]
        if op == 0x54:
            q = pos + 4
            tri_list = []
            for _ in range(n):
                i0, i1, i2 = struct.unpack_from('<HHH', p, q)
                u0, v0, u1, v1, u2, v2 = struct.unpack_from('<6f', p, q + 6)
                tri_list.append(((i0, u0, v0), (i1, u1, v1), (i2, u2, v2)))
                q += 30
            groups.append((cur_tex, tri_list))
            pos += 4 + n * 30
        elif op == 0x5453:
            q = pos + 4
            tri_list = []
            if n > 0:
                i0, i1, i2 = struct.unpack_from('<HHH', p, q)
                u0, v0, u1, v1, u2, v2 = struct.unpack_from('<6f', p, q + 6)
                strip = [(i0, u0, v0), (i1, u1, v1), (i2, u2, v2)]
                q += 30
                for _ in range(n - 1):
                    vi, u, v = struct.unpack_from('<Hff', p, q)
                    strip.append((vi, u, v))
                    q += 10
                for t in range(n):
                    a, b, c = strip[t], strip[t + 1], strip[t + 2]
                    if t & 1:
                        tri_list.append((a, c, b))
                    else:
                        tri_list.append((a, b, c))
            groups.append((cur_tex, tri_list))
            pos += 0x18 + n * 10
        elif op == 0x43:
            pos += 4 + n * 10
        elif op == 0x4353:
            pos += 0x0c + n * 2
        else:
            break
    return groups


def skin_os2_vertex(v, globals_m, mirrored):
    """Evaluates one Os2 vertex in skeleton bind pose for glTF export."""
    va, vb, na, nb, (ba, bb, ma, mb), mir = v
    if mirrored:
        ba, bb = ma, mb
        sa = SIGN_AXIS[mir & 3]
        sb = SIGN_AXIS[(mir >> 2) & 3]
        pa_l = (va[0] * sa[0], va[1] * sa[1], va[2] * sa[2])
        pb_l = (vb[0] * sb[0], vb[1] * sb[1], vb[2] * sb[2])
        na_l = (na[0] * sa[0], na[1] * sa[1], na[2] * sa[2])
        nb_l = (nb[0] * sb[0], nb[1] * sb[1], nb[2] * sb[2])
    else:
        pa_l, pb_l = va[:3], vb[:3]
        na_l, nb_l = na, nb
    wa, wb = va[3], vb[3]
    nbones = len(globals_m)
    ba = ba if ba < nbones else 0
    bb = bb if bb < nbones else 0
    ma4 = globals_m[ba]
    mb4 = globals_m[bb]
    # Note: va[:3] already has weight wa applied, and translation scales by wa.
    xa = mat4_xform_dir(ma4, pa_l)
    xb = mat4_xform_dir(mb4, pb_l)
    px = xa[0] + ma4[12] * wa + xb[0] + mb4[12] * wb
    py = xa[1] + ma4[13] * wa + xb[1] + mb4[13] * wb
    pz = xa[2] + ma4[14] * wa + xb[2] + mb4[14] * wb
    n1 = mat4_xform_dir(ma4, na_l)
    n2 = mat4_xform_dir(mb4, nb_l)
    nrm = norm3((n1[0] + n2[0], n1[1] + n2[1], n1[2] + n2[2]))
    return (px, py, pz), nrm, (ba, bb, 0, 0), (wa, wb, 0.0, 0.0)


def subdivide_skinned(verts, tris, smooth=0.18):
    """Performs 1 level of midpoint triangle subdivision with subtle bulge."""
    new_verts = list(verts)
    edge_mid = {}
    new_tris = []

    def get_mid(ia, ib):
        key = (ia, ib) if ia < ib else (ib, ia)
        if key in edge_mid:
            return edge_mid[key]
        pa, na, uva, ja, wa = new_verts[ia]
        pb, nb, uvb, jb, wb = new_verts[ib]
        # Subtle PN-style outward curvature along averaged vertex normal.
        dx, dy, dz = pb[0] - pa[0], pb[1] - pa[1], pb[2] - pa[2]
        elen = math.sqrt(dx * dx + dy * dy + dz * dz)
        mn = norm3((na[0] + nb[0], na[1] + nb[1], na[2] + nb[2]))
        ndot = na[0] * nb[0] + na[1] * nb[1] + na[2] * nb[2]
        bulge = elen * smooth * max(0.0, 1.0 - max(-1.0, min(1.0, ndot))) * 0.5
        mp = (0.5 * (pa[0] + pb[0]) + mn[0] * bulge,
              0.5 * (pa[1] + pb[1]) + mn[1] * bulge,
              0.5 * (pa[2] + pb[2]) + mn[2] * bulge)
        muv = (0.5 * (uva[0] + uvb[0]), 0.5 * (uva[1] + uvb[1]))
        # Combine bone weights from both endpoints and keep top 2.
        bw = {}
        for k in range(2):
            if wa[k] > 1e-5:
                bw[ja[k]] = bw.get(ja[k], 0.0) + 0.5 * wa[k]
            if wb[k] > 1e-5:
                bw[jb[k]] = bw.get(jb[k], 0.0) + 0.5 * wb[k]
        top = sorted(bw.items(), key=lambda x: -x[1])[:2]
        if not top:
            mj, mw = (0, 0, 0, 0), (1.0, 0.0, 0.0, 0.0)
        elif len(top) == 1:
            mj, mw = (top[0][0], 0, 0, 0), (1.0, 0.0, 0.0, 0.0)
        else:
            s = top[0][1] + top[1][1]
            mj = (top[0][0], top[1][0], 0, 0)
            mw = (top[0][1] / s, top[1][1] / s, 0.0, 0.0)
        idx = len(new_verts)
        new_verts.append((mp, mn, muv, mj, mw))
        edge_mid[key] = idx
        return idx

    for i0, i1, i2 in tris:
        m01 = get_mid(i0, i1)
        m12 = get_mid(i1, i2)
        m20 = get_mid(i2, i0)
        new_tris.append((i0, m01, m20))
        new_tris.append((m01, i1, m12))
        new_tris.append((m20, m12, i2))
        new_tris.append((m01, m12, m20))
    return new_verts, new_tris


def pack_glb(gltf_obj, bin_blob):
    """Packs glTF JSON dict + binary buffer into a binary .glb payload."""
    jbytes = json.dumps(gltf_obj, separators=(',', ':')).encode('utf-8')
    jpad = (-len(jbytes)) & 3
    jbytes += b' ' * jpad
    bpad = (-len(bin_blob)) & 3
    bin_blob = bytes(bin_blob) + b'\x00' * bpad
    total = 12 + 8 + len(jbytes) + 8 + len(bin_blob)
    hdr = struct.pack('<III', 0x46546c67, 2, total)
    jc = struct.pack('<II', len(jbytes), 0x4e4f534a) + jbytes
    bc = struct.pack('<II', len(bin_blob), 0x004e4942) + bin_blob
    return hdr + jc + bc


def write_skinned_glb(out_path, prims, ibms):
    """Writes multi-primitive skinned glTF 2.0 .glb with bone_0..bone_N."""
    blob = bytearray()
    bvs = []
    accs = []
    imgs = []
    texs = []
    mats = []
    mesh_prims = []

    def add_bv(data):
        pad = (-len(blob)) & 3
        if pad:
            blob.extend(b'\x00' * pad)
        off = len(blob)
        blob.extend(data)
        idx = len(bvs)
        bvs.append({'buffer': 0, 'byteOffset': off, 'byteLength': len(data)})
        return idx

    ibm_bytes = bytearray()
    for m in ibms:
        ibm_bytes.extend(struct.pack('<16f', *m))
    ibm_bv = add_bv(ibm_bytes)
    ibm_acc = len(accs)
    accs.append({
        'bufferView': ibm_bv,
        'componentType': 5126,
        'count': len(ibms),
        'type': 'MAT4',
    })

    for pr in prims:
        verts, tris = pr['verts'], pr['tris']
        pos_b, nrm_b, uv_b, j_b, w_b, i_b = (
            bytearray(), bytearray(), bytearray(),
            bytearray(), bytearray(), bytearray())
        pmin = [1e30, 1e30, 1e30]
        pmax = [-1e30, -1e30, -1e30]
        for vp, vn, uv, jt, wt in verts:
            for c in range(3):
                pmin[c] = min(pmin[c], vp[c])
                pmax[c] = max(pmax[c], vp[c])
            pos_b.extend(struct.pack('<3f', *vp))
            nrm_b.extend(struct.pack('<3f', *vn))
            uv_b.extend(struct.pack('<2f', *uv))
            j_b.extend(struct.pack('<4B', *jt))
            w_b.extend(struct.pack('<4f', *wt))
        for t in tris:
            i_b.extend(struct.pack('<3I', *t))
        nv = len(verts)
        a_pos = len(accs)
        accs.append({'bufferView': add_bv(pos_b), 'componentType': 5126,
                     'count': nv, 'type': 'VEC3', 'min': pmin, 'max': pmax})
        a_nrm = len(accs)
        accs.append({'bufferView': add_bv(nrm_b), 'componentType': 5126,
                     'count': nv, 'type': 'VEC3'})
        a_uv = len(accs)
        accs.append({'bufferView': add_bv(uv_b), 'componentType': 5126,
                     'count': nv, 'type': 'VEC2'})
        a_jt = len(accs)
        accs.append({'bufferView': add_bv(j_b), 'componentType': 5121,
                     'count': nv, 'type': 'VEC4'})
        a_wt = len(accs)
        accs.append({'bufferView': add_bv(w_b), 'componentType': 5126,
                     'count': nv, 'type': 'VEC4'})
        a_idx = len(accs)
        accs.append({'bufferView': add_bv(i_b), 'componentType': 5125,
                     'count': len(tris) * 3, 'type': 'SCALAR'})
        mat = {
            'pbrMetallicRoughness': {
                'baseColorFactor': pr.get('base_color', [1.0, 1.0, 1.0, 1.0]),
                'roughnessFactor': pr.get('roughness', 0.65),
                'metallicFactor': pr.get('metallic', 0.05),
            },
            'doubleSided': True,
        }
        if pr.get('png'):
            ibv = add_bv(pr['png'])
            ii = len(imgs)
            imgs.append({'bufferView': ibv, 'mimeType': 'image/png'})
            ti = len(texs)
            texs.append({'source': ii})
            mat['pbrMetallicRoughness']['baseColorTexture'] = {'index': ti}
        mi = len(mats)
        mats.append(mat)
        mesh_prims.append({
            'attributes': {
                'POSITION': a_pos,
                'NORMAL': a_nrm,
                'TEXCOORD_0': a_uv,
                'JOINTS_0': a_jt,
                'WEIGHTS_0': a_wt,
            },
            'indices': a_idx,
            'material': mi,
        })

    nodes = [{'name': 'mesh_root', 'mesh': 0, 'skin': 0}]
    joints = []
    for b in range(len(ibms)):
        joints.append(len(nodes))
        nodes.append({'name': f'bone_{b}'})
    gltf = {
        'asset': {'version': '2.0', 'generator': 'xi-on-anything pbr_model'},
        'scene': 0,
        'scenes': [{'nodes': [0]}],
        'nodes': nodes,
        'meshes': [{'primitives': mesh_prims}],
        'skins': [{'inverseBindMatrices': ibm_acc, 'joints': joints}],
        'materials': mats,
        'accessors': accs,
        'bufferViews': bvs,
        'buffers': [{'byteLength': len(blob)}],
    }
    if imgs:
        gltf['images'] = imgs
        gltf['textures'] = texs
    os.makedirs(os.path.dirname(os.path.abspath(out_path)), exist_ok=True)
    with open(out_path, 'wb') as f:
        f.write(pack_glb(gltf, blob))


def write_prop_glb(out_path, prims):
    """Writes a multi-primitive static glTF 2.0 .glb (Y-up)."""
    blob = bytearray()
    bvs = []
    accs = []
    imgs = []
    texs = []
    mats = []
    mesh_prims = []

    def add_bv(data):
        pad = (-len(blob)) & 3
        if pad:
            blob.extend(b'\x00' * pad)
        off = len(blob)
        blob.extend(data)
        idx = len(bvs)
        bvs.append({'buffer': 0, 'byteOffset': off, 'byteLength': len(data)})
        return idx

    for pr in prims:
        verts, tris = pr['verts'], pr['tris']
        pos_b, nrm_b, uv_b, i_b = (
            bytearray(), bytearray(), bytearray(), bytearray())
        pmin = [1e30, 1e30, 1e30]
        pmax = [-1e30, -1e30, -1e30]
        for vp, vn, uv in verts:
            for c in range(3):
                pmin[c] = min(pmin[c], vp[c])
                pmax[c] = max(pmax[c], vp[c])
            pos_b.extend(struct.pack('<3f', *vp))
            nrm_b.extend(struct.pack('<3f', *vn))
            uv_b.extend(struct.pack('<2f', *uv))
        for t in tris:
            i_b.extend(struct.pack('<3I', *t))
        nv = len(verts)
        a_pos = len(accs)
        accs.append({'bufferView': add_bv(pos_b), 'componentType': 5126,
                     'count': nv, 'type': 'VEC3', 'min': pmin, 'max': pmax})
        a_nrm = len(accs)
        accs.append({'bufferView': add_bv(nrm_b), 'componentType': 5126,
                     'count': nv, 'type': 'VEC3'})
        a_uv = len(accs)
        accs.append({'bufferView': add_bv(uv_b), 'componentType': 5126,
                     'count': nv, 'type': 'VEC2'})
        a_idx = len(accs)
        accs.append({'bufferView': add_bv(i_b), 'componentType': 5125,
                     'count': len(tris) * 3, 'type': 'SCALAR'})
        mat = {
            'pbrMetallicRoughness': {
                'baseColorFactor': pr.get('base_color', [1.0, 1.0, 1.0, 1.0]),
                'roughnessFactor': pr.get('roughness', 0.80),
                'metallicFactor': pr.get('metallic', 0.0),
            },
            'doubleSided': pr.get('double_sided', False),
        }
        if pr.get('png'):
            ibv = add_bv(pr['png'])
            ii = len(imgs)
            imgs.append({'bufferView': ibv, 'mimeType': 'image/png'})
            ti = len(texs)
            texs.append({'source': ii})
            mat['pbrMetallicRoughness']['baseColorTexture'] = {'index': ti}
        mi = len(mats)
        mats.append(mat)
        mesh_prims.append({
            'attributes': {
                'POSITION': a_pos,
                'NORMAL': a_nrm,
                'TEXCOORD_0': a_uv,
            },
            'indices': a_idx,
            'material': mi,
        })

    gltf = {
        'asset': {'version': '2.0', 'generator': 'xi-on-anything pbr_model'},
        'scene': 0,
        'scenes': [{'nodes': [0]}],
        'nodes': [{'name': 'prop_root', 'mesh': 0}],
        'meshes': [{'primitives': mesh_prims}],
        'materials': mats,
        'accessors': accs,
        'bufferViews': bvs,
        'buffers': [{'byteLength': len(blob)}],
    }
    if imgs:
        gltf['images'] = imgs
        gltf['textures'] = texs
    os.makedirs(os.path.dirname(os.path.abspath(out_path)), exist_ok=True)
    with open(out_path, 'wb') as f:
        f.write(pack_glb(gltf, blob))


def make_bark_png():
    """Synthesizes a 64x64 procedural olive-bark RGBA PNG."""
    w, h = 64, 64
    px = bytearray(w * h * 4)
    for y in range(h):
        for x in range(w):
            ridge = math.sin(x * 0.45 + math.sin(y * 0.18) * 1.4)
            grain = math.sin(x * 1.7 + y * 0.35) * 0.35
            t = 0.5 + 0.35 * ridge + 0.15 * grain
            r = int(max(30, min(140, 66 + t * 44)))
            g = int(max(24, min(120, 52 + t * 34)))
            b = int(max(18, min(95, 38 + t * 24)))
            i = (y * w + x) * 4
            px[i:i + 4] = bytes((r, g, b, 255))
    return encode_png_rgba(w, h, bytes(px))


def make_leaf_png():
    """Synthesizes a 64x64 dappled Mediterranean olive foliage RGBA PNG."""
    w, h = 64, 64
    px = bytearray(w * h * 4)
    for y in range(h):
        for x in range(w):
            v1 = math.sin(x * 0.35 + y * 0.25)
            v2 = math.cos(x * 0.7 - y * 0.55)
            t = 0.5 + 0.28 * v1 + 0.22 * v2
            r = int(max(26, min(92, 42 + t * 38)))
            g = int(max(36, min(112, 56 + t * 44)))
            b = int(max(20, min(68, 30 + t * 28)))
            i = (y * w + x) * 4
            px[i:i + 4] = bytes((r, g, b, 255))
    return encode_png_rgba(w, h, bytes(px))


def add_tapered_limb(verts, tris, p0, p1, r0, r1, segs=8):
    """Appends a tapered 3D cylinder limb from p0 to p1."""
    dx, dy, dz = p1[0] - p0[0], p1[1] - p0[1], p1[2] - p0[2]
    ax = norm3((dx, dy, dz))
    ref = (1.0, 0.0, 0.0) if abs(ax[1]) > 0.9 else (0.0, 1.0, 0.0)
    u = norm3((ax[1] * ref[2] - ax[2] * ref[1],
               ax[2] * ref[0] - ax[0] * ref[2],
               ax[0] * ref[1] - ax[1] * ref[0]))
    v = (ax[1] * u[2] - ax[2] * u[1],
         ax[2] * u[0] - ax[0] * u[2],
         ax[0] * u[1] - ax[1] * u[0])
    base = len(verts)
    for pt, rad, tv in ((p0, r0, 0.0), (p1, r1, 1.0)):
        for s in range(segs + 1):
            ang = 2.0 * math.pi * s / segs
            ca, sa = math.cos(ang), math.sin(ang)
            nx = u[0] * ca + v[0] * sa
            ny = u[1] * ca + v[1] * sa
            nz = u[2] * ca + v[2] * sa
            vp = (pt[0] + nx * rad, pt[1] + ny * rad, pt[2] + nz * rad)
            verts.append((vp, norm3((nx, ny, nz)), (s / segs, tv)))
    stride = segs + 1
    for s in range(segs):
        a = base + s
        b = base + s + 1
        c = base + stride + s
        d = base + stride + s + 1
        tris.append((a, b, d))
        tris.append((a, d, c))


def add_canopy_lobe(verts, tris, center, rx, ry, rz, rings=6, segs=10):
    """Appends an organic ruffled 3D foliage cluster lobe."""
    base = len(verts)
    for j in range(rings + 1):
        phi = math.pi * j / rings
        sp, cp = math.sin(phi), math.cos(phi)
        for i in range(segs + 1):
            th = 2.0 * math.pi * i / segs
            ct, st = math.cos(th), math.sin(th)
            ruff = 1.0 + 0.14 * math.sin(3.0 * th + 2.0 * phi)
            nx, ny, nz = sp * ct, cp, sp * st
            vp = (center[0] + nx * rx * ruff,
                  center[1] + ny * ry * ruff,
                  center[2] + nz * rz * ruff)
            verts.append((vp, norm3((nx / rx, ny / ry, nz / rz)),
                          (i / segs * 2.0, j / rings * 2.0)))
    stride = segs + 1
    for j in range(rings):
        for i in range(segs):
            a = base + j * stride + i
            b = a + 1
            c = a + stride
            d = c + 1
            if j > 0:
                tris.append((a, c, b))
            if j + 1 < rings:
                tris.append((b, c, d))


def build_demo_tree_glb(out_path):
    """Builds a 3D volumetric tree (bark trunk + branches + canopy clusters)."""
    bark_v, bark_t = [], []
    add_tapered_limb(bark_v, bark_t, (0.0, 0.0, 0.0), (0.04, 0.95, -0.02),
                     0.18, 0.12, 10)
    add_tapered_limb(bark_v, bark_t, (0.04, 0.92, -0.02), (0.0, 1.55, 0.02),
                     0.12, 0.07, 8)
    branches = (
        ((0.02, 1.05, 0.0), (0.48, 1.55, 0.22), 0.07, 0.03),
        ((0.02, 1.10, 0.0), (-0.45, 1.52, 0.18), 0.07, 0.03),
        ((0.01, 1.15, 0.0), (0.12, 1.60, -0.46), 0.06, 0.03),
        ((0.00, 1.25, 0.0), (-0.22, 1.72, -0.34), 0.05, 0.025),
    )
    for p0, p1, r0, r1 in branches:
        add_tapered_limb(bark_v, bark_t, p0, p1, r0, r1, 6)

    leaf_v, leaf_t = [], []
    lobes = (
        ((0.0, 1.92, 0.0), 0.72, 0.42, 0.68),
        ((0.52, 1.62, 0.24), 0.56, 0.34, 0.52),
        ((-0.50, 1.58, 0.20), 0.54, 0.34, 0.52),
        ((0.14, 1.66, -0.48), 0.52, 0.34, 0.50),
        ((-0.26, 1.78, -0.34), 0.46, 0.30, 0.46),
        ((0.28, 1.82, 0.34), 0.44, 0.28, 0.44),
    )
    for ctr, rx, ry, rz in lobes:
        add_canopy_lobe(leaf_v, leaf_t, ctr, rx, ry, rz)

    prims = [
        {'verts': bark_v, 'tris': bark_t, 'roughness': 0.88,
         'metallic': 0.0, 'png': make_bark_png()},
        {'verts': leaf_v, 'tris': leaf_t, 'roughness': 0.78,
         'metallic': 0.0, 'double_sided': True, 'png': make_leaf_png()},
    ]
    write_prop_glb(out_path, prims)


def append_manifest(manifest_path, entry):
    """Adds or updates an entry by id in models/models.json."""
    data = {'models': []}
    if os.path.isfile(manifest_path):
        with open(manifest_path, 'r', encoding='utf-8') as f:
            data = json.load(f)
    models = [m for m in data.get('models', []) if m.get('id') != entry['id']]
    models.append(entry)
    data['models'] = models
    os.makedirs(os.path.dirname(os.path.abspath(manifest_path)), exist_ok=True)
    with open(manifest_path, 'w', encoding='utf-8') as f:
        json.dump(data, f, indent=2)
        f.write('\n')


def cmd_export(args):
    """Exports one FFXI Os2 + Sk2 .DAT pair into a skinned .glb."""
    with open(args.skl, 'rb') as f:
        skl_raw = f.read()
    with open(args.dat, 'rb') as f:
        dat_raw = f.read()
    _, globals_m, ibms = parse_sk2_bones(skl_raw)
    if not globals_m:
        sys.stderr.write(f'no 0x29 Sk2 skeleton in {args.skl}\n')
        return 1
    os2 = parse_os2_mesh(dat_raw)
    if not os2:
        sys.stderr.write(f'no 0x2a Os2 mesh in {args.dat}\n')
        return 1
    texs = parse_dat_textures(dat_raw)
    first_th = 0
    prims = []
    for tex_key, tri_list in os2['tris']:
        if not tri_list:
            continue
        verts = []
        tris = []
        vmap = {}
        passes = (0, 1) if os2['mirror'] else (0,)
        for mir in passes:
            for tri in tri_list:
                idx3 = []
                for vi, u, v in tri:
                    if vi >= len(os2['verts']):
                        continue
                    k = (mir, vi, round(u, 4), round(v, 4))
                    if k not in vmap:
                        vp, vn, jt, wt = skin_os2_vertex(
                            os2['verts'][vi], globals_m, mir)
                        vmap[k] = len(verts)
                        verts.append((vp, vn, (u, v), jt, wt))
                    idx3.append(vmap[k])
                if len(idx3) == 3:
                    if mir:
                        tris.append((idx3[0], idx3[2], idx3[1]))
                    else:
                        tris.append((idx3[0], idx3[1], idx3[2]))
        for _ in range(args.subdivide):
            verts, tris = subdivide_skinned(verts, tris, args.smooth)
        png = None
        if tex_key in texs:
            th, tw, thh, rgba = texs[tex_key]
            if not first_th:
                first_th = th
            png = encode_png_rgba(tw, thh, rgba)
        prims.append({
            'verts': verts,
            'tris': tris,
            'png': png,
            'roughness': args.roughness,
            'metallic': args.metallic,
        })
    write_skinned_glb(args.out, prims, ibms)
    total_t = sum(len(pr['tris']) for pr in prims)
    mh_hex = f"{os2['mesh_hash']:016x}"
    sys.stderr.write(
        f'exported {args.out}: mesh_hash={mh_hex} '
        f'tex_hash={first_th:016x} bones={len(ibms)} tris={total_t}\n')
    if args.manifest:
        entry = {
            'id': args.id or os.path.splitext(os.path.basename(args.out))[0],
            'kind': 'char',
            'file': os.path.basename(args.out),
            'mesh_hash': mh_hex,
            'space': 'ffxi',
        }
        if first_th:
            entry['tex_hash'] = f'{first_th:016x}'
        append_manifest(args.manifest, entry)
    return 0


def cmd_prop_tree(args):
    """Generates a 3D volumetric tree .glb and optional models.json entry."""
    build_demo_tree_glb(args.out)
    sys.stderr.write(f'wrote 3D tree prop {args.out}\n')
    if args.manifest:
        entry = {
            'id': args.id or os.path.splitext(os.path.basename(args.out))[0],
            'kind': 'prop',
            'file': os.path.basename(args.out),
            'space': 'gltf',
            'fit_bounds': True,
            'scale': args.scale,
            'double_sided': True,
        }
        if args.tex_hash:
            entry['tex_hash'] = args.tex_hash
        if args.mesh_hash:
            entry['mesh_hash'] = args.mesh_hash
        append_manifest(args.manifest, entry)
    return 0


def main(argv):
    """CLI entry point."""
    ap = argparse.ArgumentParser(description='FFXI Phase 3 model exporter')
    sub = ap.add_subparsers(dest='cmd', required=True)

    p_exp = sub.add_parser('export', help='Export Sk2+Os2 DAT to skinned GLB')
    p_exp.add_argument('--skl', required=True, help='Skeleton 0x29 DAT path')
    p_exp.add_argument('--dat', required=True, help='Model 0x2a DAT path')
    p_exp.add_argument('--out', required=True, help='Output .glb path')
    p_exp.add_argument('--manifest', help='Optional models.json to update')
    p_exp.add_argument('--id', help='Override entry id in models.json')
    p_exp.add_argument('--subdivide', type=int, default=0,
                       help='Subdivision passes (0..2)')
    p_exp.add_argument('--smooth', type=float, default=0.18,
                       help='Normal bulge factor during subdivision')
    p_exp.add_argument('--roughness', type=float, default=0.65)
    p_exp.add_argument('--metallic', type=float, default=0.05)

    p_tr = sub.add_parser('prop-tree', help='Generate a 3D volumetric tree GLB')
    p_tr.add_argument('--out', required=True, help='Output .glb path')
    p_tr.add_argument('--manifest', help='Optional models.json to update')
    p_tr.add_argument('--id', help='Override entry id in models.json')
    p_tr.add_argument('--tex-hash', help='Target FFXI texture hash (16 hex)')
    p_tr.add_argument('--mesh-hash', help='Target FFXI mesh hash (16 hex)')
    p_tr.add_argument('--scale', type=float, default=1.0)

    args = ap.parse_args(argv)
    if args.cmd == 'export':
        return cmd_export(args)
    return cmd_prop_tree(args)


if __name__ == '__main__':
    sys.exit(main(sys.argv[1:]))
