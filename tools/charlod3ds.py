"""Fewer triangles for a character seen from afar (tools/char3ds.py).

The game's files have one mesh a piece of gear, so the far version is
made here. Its triangles are simplified by collapsing edges: a vertex
moves onto a neighbour and the triangles that shared the edge go. The
cost of a collapse is how far it moves the surface (the quadric error
of Garland and Heckbert), measured on the character in its rest pose.

A vertex only ever moves onto one that is already there. So every vertex
left keeps its bones, weights and texture coordinates, and the far mesh
skins as the near one does. An edge with a triangle on one side only
(the outline of a piece, or a seam in its texture) costs much more to
move away from, so outlines and seams hold. A collapse that would turn a
triangle over is not made.
"""
import heapq
import math

# how much more moving off an open edge costs than moving off a surface
EDGE_WEIGHT = 50.0
# a triangle may turn by up to this (the cosine) in one collapse
MAX_TURN = 0.2


def sub(a, b):
    return (a[0] - b[0], a[1] - b[1], a[2] - b[2])


def cross(a, b):
    return (a[1] * b[2] - a[2] * b[1], a[2] * b[0] - a[0] * b[2],
            a[0] * b[1] - a[1] * b[0])


def dot(a, b):
    return a[0] * b[0] + a[1] * b[1] + a[2] * b[2]


def plane_quadric(n, d, w):
    """The quadric of the plane n.p + d = 0 (n of length 1), times w: the
    upper triangle of its 4x4 matrix, row by row.
    """
    a, b, c = n
    return (w * a * a, w * a * b, w * a * c, w * a * d,
            w * b * b, w * b * c, w * b * d,
            w * c * c, w * c * d,
            w * d * d)


def add(q, r):
    return tuple(x + y for x, y in zip(q, r))


def error(q, p):
    x, y, z = p
    return (q[0] * x * x + 2 * q[1] * x * y + 2 * q[2] * x * z +
            2 * q[3] * x + q[4] * y * y + 2 * q[5] * y * z + 2 * q[6] * y +
            q[7] * z * z + 2 * q[8] * z + q[9])


def normal(p0, p1, p2):
    n = cross(sub(p1, p0), sub(p2, p0))
    length = math.sqrt(dot(n, n))
    return (n[0] / length, n[1] / length, n[2] / length) if length else None, \
        length / 2


def simplify(tris, pos, keep):
    """The triangles (vertex index triples) left after collapsing edges
    until at most keep of them remain, in their first order. pos gives
    each vertex's position.
    """
    alive = [list(t) for t in tris]
    nverts = len(pos)
    quad = [(0.0,) * 10 for _ in range(nverts)]
    faces = [set() for _ in range(nverts)]
    for f, (i, j, k) in enumerate(alive):
        n, area = normal(pos[i], pos[j], pos[k])
        if n is None:
            continue
        q = plane_quadric(n, -dot(n, pos[i]), area)
        for v in (i, j, k):
            quad[v] = add(quad[v], q)
            faces[v].add(f)
    # open edges: a plane through the edge, across the triangle
    count = {}
    for f, t in enumerate(alive):
        for e in range(3):
            key = tuple(sorted((t[e], t[(e + 1) % 3])))
            count.setdefault(key, []).append(f)
    for (u, v), fs in count.items():
        if len(fs) != 1:
            continue
        t = alive[fs[0]]
        n, _ = normal(*(pos[x] for x in t))
        if n is None:
            continue
        side = cross(sub(pos[v], pos[u]), n)
        length = math.sqrt(dot(side, side))
        if not length:
            continue
        side = (side[0] / length, side[1] / length, side[2] / length)
        edge_len = math.sqrt(dot(sub(pos[v], pos[u]), sub(pos[v], pos[u])))
        q = plane_quadric(side, -dot(side, pos[u]),
                          EDGE_WEIGHT * edge_len * edge_len)
        quad[u] = add(quad[u], q)
        quad[v] = add(quad[v], q)

    version = [0] * nverts
    heap = []

    def push(u, v):
        cost = error(add(quad[u], quad[v]), pos[v])
        heapq.heappush(heap, (cost, u, v, version[u], version[v]))

    def neighbours(u):
        return {x for f in faces[u] for x in alive[f] if x != u}

    for u in range(nverts):
        for v in neighbours(u):
            push(u, v)

    left = sum(1 for f in alive if f)
    gone = [False] * nverts
    while left > keep and heap:
        _, u, v, vu, vv = heapq.heappop(heap)
        if gone[u] or gone[v] or vu != version[u] or vv != version[v]:
            continue
        # the triangles that keep u: none may turn over
        moved = [f for f in faces[u] if v not in alive[f]]
        ok = True
        for f in moved:
            t = alive[f]
            before, _ = normal(*(pos[x] for x in t))
            after, _ = normal(*(pos[v] if x == u else pos[x] for x in t))
            if before is None or after is None or \
                    dot(before, after) < MAX_TURN:
                ok = False
                break
        if not ok:
            continue
        for f in list(faces[u]):
            t = alive[f]
            if v in t:
                for x in t:
                    faces[x].discard(f)
                alive[f] = None
                left -= 1
            else:
                alive[f] = [v if x == u else x for x in t]
                faces[v].add(f)
        faces[u] = set()
        gone[u] = True
        # only the costs of v's edges change: the others stay queued
        quad[v] = add(quad[v], quad[u])
        version[v] += 1
        for x in neighbours(v):
            push(v, x)
            push(x, v)
    return [tuple(t) for t in alive if t]
