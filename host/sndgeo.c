/*
 * Zone geometry for sound (host/sndgeo.h).
 *
 * The game's zone object (FFXI_SCENE_MGR) holds the zone's collision at
 * +0x178: mesh instances sorted into a grid of 4-unit cells. FFXI_SND_RAY
 * is the game's segment test against it, the one that keeps the camera out
 * of walls, without the actors. docs/sound.md has its contract.
 *
 * Calling it costs up to 45 us a segment in a dense zone, as translated
 * x87 code. seg_cast() below does the same walk natively on the same data.
 * FFXI_SNDGEO_TEST=1 runs both on 20 segments and one room query a frame
 * from the camera, and logs whether they agree and what each costs.
 */
#include "sndgeo.h"

#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "build.h"
#include "addons/game.h"
#include "gthread.h"
#include "gwin.h"
#include "runtime.h"

#if defined(FFXI_SND_RAY) && defined(FFXI_SCENE_MGR)
/* The zone object's collision. */
#define COL 0x178u
#define COL_SKIP_ID 0x04u /* instances with this id are left out */
#define COL_ORIGIN 0x40u /* x and z added before the grid lookup */
#define COL_CELLS_X 0x48u
#define COL_CELLS_Z 0x4cu
#define COL_GRID 0x60u /* cells, row by row: each a chain of blocks */
#define COL_WIDE 0x3413au /* look 2 cells around, not 1 */
/* The last hit's details, which the game's own callers read after a call. */
#define COL_HIT_A 0x1807cu
#define COL_HIT_B 0x3413cu
#define COL_HIT_B_WORDS 9u
#define CELL 4.0f

/*
 * A block: a word (count in bits 0-10, 0x2000 to skip), count pairs of
 * (instance, mesh), then the next block. An instance holds its
 * local-to-world matrix at +0, world-to-local at +0x40, its y range at
 * +0xb4 and its id at +0xbc. A mesh holds vertices, normals, triangles
 * (four u16: three vertices, a normal) and the triangle count (s16).
 */
#define BLK_COUNT 0x7ffu
#define BLK_SKIP 0x2000u
#define INST_W2L 0x40u
#define INST_YMIN 0xb4u
#define INST_YMAX 0xb8u
#define INST_ID 0xbcu
#define MESH_TRIS 0x08u
#define MESH_NTRIS 0x0cu
#define EDGE_EPS -0.0001f

/* World y grows downward: up is -y. */
#define UP_Y -1.0f
#define ROOM_REACH 40.0f
#define ROOM_RING 12
#define ROOM_UP 4
#define END_SKIP 0.5f

static uint32_t collision(void)
{
	uint32_t zone = rd32(FFXI_SCENE_MGR);

	return zone ? zone + COL : 0;
}

int sndgeo_ready(void)
{
	uint32_t col = collision();

	return col && gt_is_game() && rd32(col + COL_GRID) &&
	       (int32_t)rd32(col + COL_CELLS_X) > 0 &&
	       (int32_t)rd32(col + COL_CELLS_Z) > 0;
}

/* The point lies in the collision grid; the test finds nothing outside. */
static int in_grid(uint32_t col, const float p[3])
{
	float cx = (rdf32(col + COL_ORIGIN) + p[0]) / CELL;
	float cz = (rdf32(col + COL_ORIGIN + 4) + p[2]) / CELL;

	return cx >= 0.0f && cx < (float)(int32_t)rd32(col + COL_CELLS_X) &&
	       cz >= 0.0f && cz < (float)(int32_t)rd32(col + COL_CELLS_Z);
}

static void rdvec(uint32_t a, float v[3])
{
	memcpy(v, GUEST_PTR(a), 12);
}

/* p times the 4x3 part of the row-vector matrix at m. */
static void xform(uint32_t m, const float p[3], float out[3])
{
	float r[16];

	memcpy(r, GUEST_PTR(m), sizeof(r));
	for (int j = 0; j < 3; ++j)
		out[j] = p[0] * r[j] + p[1] * r[4 + j] + p[2] * r[8 + j] +
			 r[12 + j];
}

/*
 * The game's inside test: for each edge, every component of the edge's
 * cross product times the face normal must be at least EDGE_EPS.
 */
static int edge_ok(const float p[3], const float a[3], const float b[3],
		   const float n[3])
{
	float e0 = b[0] - a[0], e1 = b[1] - a[1], e2 = b[2] - a[2];
	float p0 = p[0] - a[0], p1 = p[1] - a[1], p2 = p[2] - a[2];

	return (p2 * e1 - p1 * e2) * n[0] >= EDGE_EPS &&
	       (p0 * e2 - p2 * e0) * n[1] >= EDGE_EPS &&
	       (p1 * e0 - p0 * e1) * n[2] >= EDGE_EPS;
}

struct seg {
	float a[3], b[3], ylo, yhi, skip_id;
	float best; /* squared distance from a to the nearest hit */
};

/* The (instance, mesh) pairs one cast has tested: a mesh spans cells. */
#define SEEN_SLOTS 4096u
#define SEEN_PROBES 32u
static struct {
	uint32_t inst, mesh, gen;
} g_seen[SEEN_SLOTS];
static uint32_t g_gen;

/* 1 the first time a cast meets the pair. */
static int first_visit(uint32_t inst, uint32_t mesh)
{
	uint32_t h = (inst * 2654435761u ^ mesh * 40503u) >> 20;

	for (uint32_t i = 0; i < SEEN_PROBES; ++i) {
		uint32_t k = (h + i) & (SEEN_SLOTS - 1);

		if (g_seen[k].gen != g_gen) {
			g_seen[k].inst = inst;
			g_seen[k].mesh = mesh;
			g_seen[k].gen = g_gen;
			return 1;
		}
		if (g_seen[k].inst == inst && g_seen[k].mesh == mesh)
			return 0;
	}
	return 1;
}

/*
 * Each mesh's bounds in its own space, for the zone's collision grid
 * g_box_grid. A mesh is checked by its triangle list too, in case a new
 * zone reuses an address.
 */
#define BOX_SLOTS 16384u
#define BOX_PROBES 32u
#define BOX_MARGIN 0.01f
static struct {
	uint32_t mesh, tris;
	int ntris;
	float lo[3], hi[3];
} g_box[BOX_SLOTS];
static uint32_t g_box_grid;

/* The mesh's bounds; 0 when the table is full. */
static int mesh_box(uint32_t mesh, float lo[3], float hi[3])
{
	uint32_t verts = rd32(mesh), tris = rd32(mesh + MESH_TRIS);
	int ntris = (int16_t)rd16(mesh + MESH_NTRIS);
	uint32_t h = (mesh * 2654435761u) >> 18;

	for (uint32_t i = 0; i < BOX_PROBES; ++i) {
		uint32_t k = (h + i) & (BOX_SLOTS - 1);

		if (g_box[k].mesh == mesh && g_box[k].tris == tris &&
		    g_box[k].ntris == ntris) {
			memcpy(lo, g_box[k].lo, sizeof(g_box[k].lo));
			memcpy(hi, g_box[k].hi, sizeof(g_box[k].hi));
			return 1;
		}
		if (g_box[k].mesh && g_box[k].mesh != mesh)
			continue;
		for (int j = 0; j < 3; ++j) {
			lo[j] = 1e30f;
			hi[j] = -1e30f;
		}
		for (int t = 0; t < ntris; ++t) {
			const uint16_t *v = (const uint16_t *)GUEST_PTR(
				tris + 8u * (uint32_t)t);
			static const uint16_t mask[3] = { 0x7fff, 0x3fff,
							  0x3fff };

			for (int c = 0; c < 3; ++c) {
				float p[3];

				rdvec(verts + (v[c] & mask[c]) * 12u, p);
				for (int j = 0; j < 3; ++j) {
					lo[j] = fminf(lo[j], p[j]);
					hi[j] = fmaxf(hi[j], p[j]);
				}
			}
		}
		for (int j = 0; j < 3; ++j) {
			lo[j] -= BOX_MARGIN;
			hi[j] += BOX_MARGIN;
		}
		g_box[k].mesh = mesh;
		g_box[k].tris = tris;
		g_box[k].ntris = ntris;
		memcpy(g_box[k].lo, lo, sizeof(g_box[k].lo));
		memcpy(g_box[k].hi, hi, sizeof(g_box[k].hi));
		return 1;
	}
	return 0;
}

/* The segment a + t d, t in [0, 1], meets the box. */
static int seg_box(const float a[3], const float d[3], const float lo[3],
		   const float hi[3])
{
	float t0 = 0.0f, t1 = 1.0f;

	for (int j = 0; j < 3; ++j) {
		float u, v;

		if (d[j] == 0.0f) {
			if (a[j] < lo[j] || a[j] > hi[j])
				return 0;
			continue;
		}
		u = (lo[j] - a[j]) / d[j];
		v = (hi[j] - a[j]) / d[j];
		t0 = fmaxf(t0, fminf(u, v));
		t1 = fminf(t1, fmaxf(u, v));
		if (t0 > t1)
			return 0;
	}
	return 1;
}

static void seg_mesh(struct seg *s, uint32_t inst, uint32_t mesh)
{
	float a[3], b[3], d[3], lo[3], hi[3];
	uint32_t verts = rd32(mesh), norms = rd32(mesh + 4),
		 tris = rd32(mesh + MESH_TRIS);
	int ntris = (int16_t)rd16(mesh + MESH_NTRIS);

	if (rdf32(inst + INST_YMIN) > s->yhi ||
	    s->ylo > rdf32(inst + INST_YMAX) ||
	    rdf32(inst + INST_ID) == s->skip_id || !first_visit(inst, mesh))
		return;
	xform(inst + INST_W2L, s->a, a);
	xform(inst + INST_W2L, s->b, b);
	for (int j = 0; j < 3; ++j)
		d[j] = b[j] - a[j];
	if (mesh_box(mesh, lo, hi) && !seg_box(a, d, lo, hi))
		return;
	for (int i = 0; i < ntris; ++i) {
		const uint16_t *t =
			(const uint16_t *)GUEST_PTR(tris + 8u * (uint32_t)i);
		float n[3], v0[3], v1[3], v2[3], p[3], w[3], den, k;

		rdvec(norms + (t[3] & 0x7fffu) * 12u, n);
		for (int j = 0; j < 3; ++j)
			n[j] = -n[j];
		den = n[0] * d[0] + n[1] * d[1] + n[2] * d[2];
		if (den == 0.0f)
			continue;
		rdvec(verts + (t[0] & 0x7fffu) * 12u, v0);
		k = -1.0f / den *
		    (n[0] * (a[0] - v0[0]) + n[1] * (a[1] - v0[1]) +
		     n[2] * (a[2] - v0[2]));
		if (!(k >= 0.0f && k < 1.0f))
			continue;
		for (int j = 0; j < 3; ++j)
			p[j] = a[j] + k * d[j];
		rdvec(verts + (t[1] & 0x3fffu) * 12u, v1);
		rdvec(verts + (t[2] & 0x3fffu) * 12u, v2);
		if (!edge_ok(p, v0, v1, n) || !edge_ok(p, v1, v2, n) ||
		    !edge_ok(p, v2, v0, n))
			continue;
		xform(inst, p, w);
		k = (s->a[0] - w[0]) * (s->a[0] - w[0]) +
		    (s->a[1] - w[1]) * (s->a[1] - w[1]) +
		    (s->a[2] - w[2]) * (s->a[2] - w[2]);
		if (k < s->best)
			s->best = k;
	}
}

/* Every instance listed in a cell. */
static void seg_cell(struct seg *s, uint32_t blk)
{
	while (blk) {
		uint32_t h = rd32(blk), n = h & BLK_COUNT, e = blk + 4;

		for (; !(h & BLK_SKIP) && n; --n, e += 8)
			if (rd32(e + 4))
				seg_mesh(s, rd32(e), rd32(e + 4));
		if (h & BLK_SKIP)
			e += 8 * n;
		blk = rd32(e);
	}
}

/*
 * The game's walk (FFXI_SND_RAY) steps along the segment at most 4 units
 * at a time across the ground plane. Each step tests the instances in the
 * cells around its start, and the first step with a hit gives the nearest
 * hit. This visits the same cells, but tests each instance once, against
 * the whole segment, and skips a mesh whose bounds the segment misses.
 * 1 on a hit, with *dist from a to it.
 */
static int seg_cast(uint32_t col, const float a[3], const float b[3],
		    float *dist)
{
	uint32_t grid = rd32(col + COL_GRID);
	int nx = (int32_t)rd32(col + COL_CELLS_X),
	    nz = (int32_t)rd32(col + COL_CELLS_Z);
	int r = rd8(col + COL_WIDE) ? 2 : 1, px = -1, pz = -1;
	float ox = rdf32(col + COL_ORIGIN), oz = rdf32(col + COL_ORIGIN + 4);
	float d[3];
	int n = 1 + (int)(sqrtf((b[0] - a[0]) * (b[0] - a[0]) +
				(b[2] - a[2]) * (b[2] - a[2])) *
			  0.25f);
	struct seg s;

	if (!grid)
		return 0;
	if (grid != g_box_grid) {
		memset(g_box, 0, sizeof(g_box));
		g_box_grid = grid;
	}
	if (++g_gen == 0) {
		memset(g_seen, 0, sizeof(g_seen));
		g_gen = 1;
	}
	memcpy(s.a, a, sizeof(s.a));
	memcpy(s.b, b, sizeof(s.b));
	s.ylo = fminf(a[1], b[1]);
	s.yhi = fmaxf(a[1], b[1]);
	s.skip_id = rdf32(col + COL_SKIP_ID);
	s.best = 1e6f;
	for (int j = 0; j < 3; ++j)
		d[j] = b[j] - a[j];
	for (int i = 0; i < n; ++i) {
		float k = (float)i / (float)n;
		int cx = (int)((ox + a[0] + d[0] * k) * 0.25f);
		int cz = (int)((oz + a[2] + d[2] * k) * 0.25f);

		if (cx < 0 || cx >= nx || cz < 0 || cz >= nz ||
		    (cx == px && cz == pz))
			continue;
		px = cx;
		pz = cz;
		for (int z = cz - r < 0 ? 0 : cz - r; z <= cz + r && z < nz;
		     ++z)
			for (int x = cx - r < 0 ? 0 : cx - r;
			     x <= cx + r && x < nx; ++x)
				seg_cell(&s, rd32(grid +
						  4u * (uint32_t)(nx * z + x)));
	}
	if (s.best >= 1e6f)
		return 0;
	if (dist)
		*dist = sqrtf(s.best);
	return 1;
}

int sndgeo_blocked(const float from[3], const float to[3])
{
	uint32_t col = collision();
	float d[3], a[3], b[3], n, k;

	if (!sndgeo_ready() || !in_grid(col, from) || !in_grid(col, to))
		return -1;
	for (int i = 0; i < 3; ++i)
		d[i] = to[i] - from[i];
	n = sqrtf(d[0] * d[0] + d[1] * d[1] + d[2] * d[2]);
	if (n <= 2.0f * END_SKIP)
		return 0;
	k = END_SKIP / n;
	for (int i = 0; i < 3; ++i) {
		a[i] = from[i] + d[i] * k;
		b[i] = to[i] - d[i] * k;
	}
	return seg_cast(col, a, b, NULL);
}

/* Room ray i's far end from at. */
static void room_ray(const float at[3], int i, float b[3])
{
	/* Straight up, then three at 45 degrees. */
	static const float up_h[ROOM_UP] = { 0.0f, 0.7071f, 0.7071f, 0.7071f };
	int up = i >= ROOM_RING, j = up ? i - ROOM_RING : i;
	float yaw = up ? 2.0944f * (float)j : 0.5236f * (float)j;
	float h = up ? up_h[j] : 1.0f;
	float v = up ? sqrtf(1.0f - h * h) : 0.0f;

	b[0] = at[0] + cosf(yaw) * h * ROOM_REACH;
	b[1] = at[1] + UP_Y * v * ROOM_REACH;
	b[2] = at[2] + sinf(yaw) * h * ROOM_REACH;
}

float sndgeo_room(const float at[3], struct sndgeo_room *out)
{
	uint32_t col = collision();
	float sum = 0.0f;
	int hits = 0;

	if (!sndgeo_ready() || !in_grid(col, at))
		return -1.0f;
	for (int i = 0; i < ROOM_RING + ROOM_UP; ++i) {
		float b[3], d = ROOM_REACH;

		room_ray(at, i, b);
		hits += seg_cast(col, at, b, &d);
		sum += d < ROOM_REACH ? d : ROOM_REACH;
	}
	sum /= (float)(ROOM_RING + ROOM_UP);
	if (out) {
		out->size = sum;
		out->hit = (float)hits / (float)(ROOM_RING + ROOM_UP);
	}
	return sum;
}

#if defined(FFXI_SND_CAMERA)
#define TEST_SEGS 20
#define TEST_LOG_FRAMES 120
/* The camera manager: *(*FFXI_SND_CAMERA + 0x50), eye at +0x44, at +0x50. */
#define CAM_MGR 0x50u
#define CAM_EYE 0x44u
#define CAM_AT 0x50u

static uint32_t g_buf; /* guest memory: from, to and the hit point */

/* FFXI_SND_RAY itself, to check seg_cast() against. */
static int game_cast(uint32_t col, const float a[3], const float b[3],
		     float *dist)
{
	uint32_t keep_a, keep_b[COL_HIT_B_WORDS], hit;

	if (!g_buf)
		g_buf = gheap_alloc(36, 1);
	for (int i = 0; i < 3; ++i) {
		wrf32(g_buf + 4u * i, a[i]);
		wrf32(g_buf + 12u + 4u * i, b[i]);
	}
	keep_a = rd32(col + COL_HIT_A);
	for (uint32_t i = 0; i < COL_HIT_B_WORDS; ++i)
		keep_b[i] = rd32(col + COL_HIT_B + 4u * i);
	hit = guest_thiscall(FFXI_SND_RAY, col, 3,
			     (uint32_t[]){ g_buf, g_buf + 12u, g_buf + 24u }) &
	      0xffu;
	wr32(col + COL_HIT_A, keep_a);
	for (uint32_t i = 0; i < COL_HIT_B_WORDS; ++i)
		wr32(col + COL_HIT_B + 4u * i, keep_b[i]);
	if (hit) {
		float d[3];

		for (int i = 0; i < 3; ++i)
			d[i] = rdf32(g_buf + 24u + 4u * i) - a[i];
		*dist = sqrtf(d[0] * d[0] + d[1] * d[1] + d[2] * d[2]);
	}
	return hit != 0;
}

static int camera(float eye[3], float at[3])
{
	uint32_t scene = rd32(FFXI_SND_CAMERA);
	uint32_t mgr = scene ? rd32(scene + CAM_MGR) : 0;

	if (!mgr)
		return 0;
	rdvec(mgr + CAM_EYE, eye);
	rdvec(mgr + CAM_AT, at);
	return 1;
}

/* Up to n entities within reach and 50 degrees of the view, chest high. */
static int entity_points(const float eye[3], const float at[3], float (*out)[3],
			 int n)
{
	uint32_t count = xi_game_entity_count();
	float f[3], fn;
	int got = 0;

	for (int j = 0; j < 3; ++j)
		f[j] = at[j] - eye[j];
	fn = sqrtf(f[0] * f[0] + f[1] * f[1] + f[2] * f[2]);
	if (fn <= 0.0f)
		return 0;
	for (uint32_t i = 0; i < count && got < n; ++i) {
		uint32_t e = xi_game_entity(i);
		float x[3], d[3], dn;

		if (!e)
			continue;
		rdvec(e + 4u, x);
		x[1] += UP_Y;
		for (int j = 0; j < 3; ++j)
			d[j] = x[j] - eye[j];
		dn = sqrtf(d[0] * d[0] + d[1] * d[1] + d[2] * d[2]);
		if (dn < 1.0f || dn > ROOM_REACH ||
		    (d[0] * f[0] + d[1] * f[1] + d[2] * f[2]) / (dn * fn) <
			    0.64f)
			continue;
		memcpy(out[got++], x, sizeof(x));
	}
	return got;
}

static struct {
	uint32_t frames, ents, ents_blocked, unknown, checks, differ;
	uint64_t seg_ns, room_ns, frame_max_ns, game_ns;
	float size, hit;
	float down, up; /* 300-unit vertical rays from the eye, -1 clear */
	float eye[3];
} g_t;

/* Both casts of one segment: counts where they differ. */
static void check(uint32_t col, const float a[3], const float b[3])
{
	float dn = -1.0f, dg = -1.0f;
	uint64_t t0 = rt_monotonic_ns();
	int g = game_cast(col, a, b, &dg);

	g_t.game_ns += rt_monotonic_ns() - t0;
	g_t.checks++;
	int m = seg_cast(col, a, b, &dn);

	if (m != g || fabsf(dn - dg) > 0.01f) {
		static int shown;

		g_t.differ++;
		if (shown++ < 12)
			rt_log("[sndgeo] differ: %.2f %.2f %.2f -> %.2f %.2f %.2f: game %d %.2f, ours %d %.2f\n",
			       a[0], a[1], a[2], b[0], b[1], b[2], g, dg, m,
			       dn);
	}
}

static void test_log(void)
{
	float n = (float)g_t.frames;

	rt_log("[sndgeo] eye %.1f %.1f %.1f: ground %.1f, overhead %.1f; room %.1f units, %.0f%% of rays hit; %u entities in view, %u blocked; %u unknown\n",
	       g_t.eye[0], g_t.eye[1], g_t.eye[2], g_t.down, g_t.up,
	       g_t.size / n, 100.0f * g_t.hit / n, g_t.ents, g_t.ents_blocked,
	       g_t.unknown);
	rt_log("[sndgeo] cost: %.2f us a segment, %.0f us a room, %.0f us a frame (max %.0f); the game's cast %.1f us a ray; %u of %u casts differ from it\n",
	       (double)g_t.seg_ns / 1e3 / (TEST_SEGS * (double)n),
	       (double)g_t.room_ns / 1e3 / (double)n,
	       (double)(g_t.seg_ns + g_t.room_ns) / 1e3 / (double)n,
	       (double)g_t.frame_max_ns / 1e3,
	       (double)g_t.game_ns / 1e3 / (double)g_t.checks, g_t.differ,
	       g_t.checks);
	memset(&g_t, 0, sizeof(g_t));
}

static void test_frame(void)
{
	float eye[3], at[3], pts[TEST_SEGS][3], v[3], d;
	struct sndgeo_room r;
	uint32_t col = collision();
	uint64_t t0, t1, t2;
	int ents, i;

	if (!sndgeo_ready() || !camera(eye, at) || !in_grid(col, eye))
		return;
	ents = entity_points(eye, at, pts, TEST_SEGS);
	/* Pad to 20 with level points 20 units around the eye. */
	for (i = ents; i < TEST_SEGS; ++i) {
		pts[i][0] = eye[0] + 20.0f * cosf(0.3f * (float)i);
		pts[i][1] = eye[1];
		pts[i][2] = eye[2] + 20.0f * sinf(0.3f * (float)i);
	}
	t0 = rt_monotonic_ns();
	for (i = 0; i < TEST_SEGS; ++i) {
		int b = sndgeo_blocked(eye, pts[i]);

		g_t.unknown += b < 0;
		if (i < ents) {
			g_t.ents++;
			g_t.ents_blocked += b == 1;
		}
	}
	t1 = rt_monotonic_ns();
	sndgeo_room(eye, &r);
	t2 = rt_monotonic_ns();
	g_t.seg_ns += t1 - t0;
	g_t.room_ns += t2 - t1;
	if (t2 - t0 > g_t.frame_max_ns)
		g_t.frame_max_ns = t2 - t0;
	g_t.size += r.size;
	g_t.hit += r.hit;
	memcpy(g_t.eye, eye, sizeof(eye));
	memcpy(v, eye, sizeof(v));
	v[1] -= UP_Y * 300.0f;
	g_t.down = seg_cast(col, eye, v, &d) ? d : -1.0f;
	v[1] = eye[1] + UP_Y * 300.0f;
	g_t.up = seg_cast(col, eye, v, &d) ? d : -1.0f;
	/* Every 4th frame, check this frame's casts against the game's. */
	if (g_t.frames % 4 == 0) {
		for (i = 0; i < TEST_SEGS; ++i)
			check(col, eye, pts[i]);
		for (i = 0; i < ROOM_RING + ROOM_UP; ++i) {
			room_ray(eye, i, v);
			check(col, eye, v);
		}
	}
	if (++g_t.frames < TEST_LOG_FRAMES)
		return;
	test_log();
	/* Every entity within reach, in view or not. */
	uint32_t near = 0, behind = 0;

	for (uint32_t k = 0; k < xi_game_entity_count(); ++k) {
		uint32_t e = xi_game_entity(k);
		float x[3];

		if (!e)
			continue;
		rdvec(e + 4u, x);
		x[1] += UP_Y;
		if ((x[0] - eye[0]) * (x[0] - eye[0]) +
			    (x[2] - eye[2]) * (x[2] - eye[2]) >
		    ROOM_REACH * ROOM_REACH)
			continue;
		near++;
		behind += sndgeo_blocked(eye, x) == 1;
	}
	rt_log("[sndgeo] all entities within reach: %u, %u blocked\n", near,
	       behind);
	/* The room's rays, ring then up: -1 clear. */
	char line[256];
	int len = 0;

	for (i = 0; i < ROOM_RING + ROOM_UP && len < (int)sizeof(line) - 8;
	     ++i) {
		room_ray(eye, i, v);
		len += snprintf(line + len, sizeof(line) - (size_t)len, " %.1f",
				seg_cast(col, eye, v, &d) ? d : -1.0f);
	}
	rt_log("[sndgeo] rays:%s\n", line);
}
#else
static void test_frame(void)
{
}
#endif

void sndgeo_frame(void)
{
	static int test = -1;

	if (test < 0) {
		const char *e = getenv("FFXI_SNDGEO_TEST");

		test = e && atoi(e) != 0;
	}
	if (test)
		test_frame();
}
#else
int sndgeo_ready(void)
{
	return 0;
}

int sndgeo_blocked(const float from[3], const float to[3])
{
	(void)from;
	(void)to;
	return -1;
}

float sndgeo_room(const float at[3], struct sndgeo_room *out)
{
	(void)at;
	(void)out;
	return -1.0f;
}

void sndgeo_frame(void)
{
}
#endif
