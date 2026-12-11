/*
 * Paths on foot through a zone's walk grid. The file's squares are
 * searched COARSE by COARSE, a searched square walkable when at least
 * half of its own are: big zones stay small enough for the heap. A* goes
 * in eight directions, not across a corner; the path is then pulled
 * straight between squares that see each other.
 */
#include "datadir.h"
#include "waygrid.h"

#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define COARSE 2
#define MOST_CELLS (512 * 512)
/* squares looked through round a place off the grid for one on it */
#define SNAP 6
#define STRAIGHT 10
#define DIAGONAL 14
#define HEAP_MOST (1 << 16)
#define HEAD_BYTES 24
/* the most squares a path takes before it is pulled straight */
#define PATH_MOST 8192

static Thread g_thread;
static LightEvent g_event;
static LightLock g_lock;
static int g_quit; /* __atomic */

/* the question and the answer, under g_lock */
static struct {
	int asked;
	u16 zone;
	float x, z, to_x, to_z;
} g_ask;
static struct {
	int n;
	float xz[WAYGRID_POINTS][2];
	float to[2];
} g_found;

/* the thread's own: the zone's grid, a byte a square */
static u16 g_zone = 0xFFFF;
static u8 *g_walk;
static int g_w, g_h;
static float g_x0, g_z0, g_cell;

static int walkable(int x, int z)
{
	return x >= 0 && z >= 0 && x < g_w && z < g_h && g_walk[z * g_w + x];
}

/* zone's grid, its squares joined COARSE by COARSE */
static void load(u16 zone)
{
	char path[48];
	FILE *f;
	u8 head[HEAD_BYTES], *bits = NULL;
	u16 across, down;
	size_t stride;

	free(g_walk);
	g_walk = NULL;
	g_zone = zone;
	data_path(path, sizeof(path), "walk/%u.wg", zone);
	f = fopen(path, "rb");
	if (!f)
		return;
	if (fread(head, 1, HEAD_BYTES, f) != HEAD_BYTES ||
	    memcmp(head, "XW3G0001", 8))
		goto done;
	memcpy(&g_x0, head + 8, 4);
	memcpy(&g_z0, head + 12, 4);
	memcpy(&g_cell, head + 16, 4);
	memcpy(&across, head + 20, 2);
	memcpy(&down, head + 22, 2);
	stride = (across + 7u) / 8u;
	g_w = (across + COARSE - 1) / COARSE;
	g_h = (down + COARSE - 1) / COARSE;
	g_cell *= COARSE;
	bits = malloc(stride * down);
	if ((size_t)g_w * g_h > MOST_CELLS || !bits ||
	    fread(bits, 1, stride * down, f) != stride * down)
		goto done;
	g_walk = calloc((size_t)g_w * g_h, 1);
	for (int z = 0; g_walk && z < down; ++z)
		for (int x = 0; x < across; ++x)
			g_walk[(z / COARSE) * g_w + x / COARSE] +=
				bits[z * stride + x / 8] >> (x % 8) & 1;
	for (int i = 0; g_walk && i < g_w * g_h; ++i)
		g_walk[i] = g_walk[i] * 2 >= COARSE * COARSE;
done:
	free(bits);
	fclose(f);
}

/* the walkable square nearest x, z within SNAP, or -1 */
static int snap(float x, float z)
{
	int cx = (int)floorf((x - g_x0) / g_cell);
	int cz = (int)floorf((z - g_z0) / g_cell);

	for (int r = 0; r <= SNAP; ++r)
		for (int dz = -r; dz <= r; ++dz)
			for (int dx = -r; dx <= r; ++dx)
				if ((abs(dx) == r || abs(dz) == r) &&
				    walkable(cx + dx, cz + dz))
					return (cz + dz) * g_w + cx + dx;
	return -1;
}

static u32 guess(int a, int b)
{
	int dx = abs(a % g_w - b % g_w), dz = abs(a / g_w - b / g_w);
	int lo = dx < dz ? dx : dz, hi = dx < dz ? dz : dx;

	return (u32)(DIAGONAL * lo + STRAIGHT * (hi - lo));
}

/* 1 when every square on the line from a to b is walkable */
static int sees(int a, int b)
{
	int x = a % g_w, z = a / g_w, tx = b % g_w, tz = b / g_w;
	int dx = abs(tx - x), dz = -abs(tz - z);
	int sx = x < tx ? 1 : -1, sz = z < tz ? 1 : -1, e = dx + dz;

	for (;;) {
		if (!walkable(x, z))
			return 0;
		if (x == tx && z == tz)
			return 1;
		if (2 * e >= dz) {
			e += dz;
			x += sx;
		}
		if (2 * e <= dx) {
			e += dx;
			z += sz;
		}
	}
}

struct entry {
	u32 f;
	int i;
};

static void push(struct entry *h, int *n, u32 f, int i)
{
	int k = (*n)++;

	while (k > 0 && h[(k - 1) / 2].f > f) {
		h[k] = h[(k - 1) / 2];
		k = (k - 1) / 2;
	}
	h[k] = (struct entry){ f, i };
}

static struct entry pop(struct entry *h, int *n)
{
	struct entry top = h[0], last = h[--*n];
	int k = 0;

	for (;;) {
		int c = 2 * k + 1;

		if (c >= *n)
			break;
		if (c + 1 < *n && h[c + 1].f < h[c].f)
			++c;
		if (h[c].f >= last.f)
			break;
		h[k] = h[c];
		k = c;
	}
	h[k] = last;
	return top;
}

/* the path from a to b into out (squares, a first): how many, 0 none */
static int search(int a, int b, int *out, int most)
{
	static const int step[8][2] = { { 1, 0 },  { -1, 0 }, { 0, 1 },
					{ 0, -1 }, { 1, 1 },  { 1, -1 },
					{ -1, 1 }, { -1, -1 } };
	int cells = g_w * g_h, nheap = 0, n = 0, found = 0;
	u32 *cost = malloc(cells * sizeof(*cost));
	/* the step each square was come to by */
	u8 *came = malloc(cells);
	struct entry *heap = malloc(HEAP_MOST * sizeof(*heap));

	if (!cost || !came || !heap)
		goto done;
	memset(cost, 0xFF, cells * sizeof(*cost));
	cost[a] = 0;
	push(heap, &nheap, guess(a, b), a);
	while (nheap && !found) {
		struct entry e = pop(heap, &nheap);
		int x = e.i % g_w, z = e.i / g_w;

		if (e.i == b) {
			found = 1;
			break;
		}
		if (e.f != cost[e.i] + guess(e.i, b))
			continue;
		for (int d = 0; d < 8; ++d) {
			int nx = x + step[d][0], nz = z + step[d][1];
			int v = nz * g_w + nx;
			u32 c;

			if (!walkable(nx, nz) ||
			    (d >= 4 && (!walkable(nx, z) || !walkable(x, nz))))
				continue;
			c = cost[e.i] + (d < 4 ? STRAIGHT : DIAGONAL);
			if (c >= cost[v] || nheap == HEAP_MOST)
				continue;
			cost[v] = c;
			came[v] = (u8)d;
			push(heap, &nheap, c + guess(v, b), v);
		}
	}
	if (!found)
		goto done;
	/* turned round to start at a, then pulled straight */
	/* back from b; a path too long for out is none */
	for (int i = b;; i -= step[came[i]][1] * g_w + step[came[i]][0]) {
		if (n == most) {
			n = 0;
			goto done;
		}
		out[n++] = i;
		if (i == a)
			break;
	}
	for (int i = 0; i < n / 2; ++i) {
		int t = out[i];

		out[i] = out[n - 1 - i];
		out[n - 1 - i] = t;
	}
	{
		int kept = 1;

		for (int i = 1; i < n; ++i)
			if (i == n - 1 || !sees(out[kept - 1], out[i + 1]))
				out[kept++] = out[i];
		n = kept;
	}
done:
	free(cost);
	free(came);
	free(heap);
	return n;
}

static void answer(u16 zone, float x, float z, float tx, float tz)
{
	static int path[PATH_MOST];
	int a = -1, b = -1, n = 0;

	if (zone != g_zone)
		load(zone);
	if (g_walk) {
		a = snap(x, z);
		b = snap(tx, tz);
	}
	if (a >= 0 && b >= 0)
		n = search(a, b, path, PATH_MOST);
	LightLock_Lock(&g_lock);
	g_found.n = n < WAYGRID_POINTS ? n : WAYGRID_POINTS;
	for (int i = 0; i < g_found.n; ++i) {
		g_found.xz[i][0] = g_x0 + (path[i] % g_w + 0.5f) * g_cell;
		g_found.xz[i][1] = g_z0 + (path[i] / g_w + 0.5f) * g_cell;
	}
	g_found.to[0] = tx;
	g_found.to[1] = tz;
	LightLock_Unlock(&g_lock);
}

static void finder(void *arg)
{
	(void)arg;
	while (!__atomic_load_n(&g_quit, __ATOMIC_ACQUIRE)) {
		u16 zone;
		float x, z, tx, tz;
		int asked;

		LightEvent_Wait(&g_event);
		LightLock_Lock(&g_lock);
		asked = g_ask.asked;
		g_ask.asked = 0;
		zone = g_ask.zone;
		x = g_ask.x;
		z = g_ask.z;
		tx = g_ask.to_x;
		tz = g_ask.to_z;
		LightLock_Unlock(&g_lock);
		if (asked)
			answer(zone, x, z, tx, tz);
	}
}

int waygrid_start(void)
{
	s32 prio = 0x30;

	if (g_thread)
		return 1;
	LightLock_Init(&g_lock);
	LightEvent_Init(&g_event, RESET_ONESHOT);
	svcGetThreadPriority(&prio, CUR_THREAD_HANDLE);
	/* the New 3DS's third core when it can, else after the main thread */
	g_thread = threadCreate(finder, NULL, 16 * 1024, prio + 1, 2, false);
	if (!g_thread)
		g_thread = threadCreate(finder, NULL, 16 * 1024, prio + 1, -2,
					false);
	return g_thread != NULL;
}

void waygrid_stop(void)
{
	if (!g_thread)
		return;
	__atomic_store_n(&g_quit, 1, __ATOMIC_RELEASE);
	LightEvent_Signal(&g_event);
	threadJoin(g_thread, U64_MAX);
	threadFree(g_thread);
	g_thread = NULL;
	free(g_walk);
	g_walk = NULL;
	g_zone = 0xFFFF;
}

void waygrid_ask(u16 zone, float x, float z, float to_x, float to_z)
{
	if (!g_thread)
		return;
	LightLock_Lock(&g_lock);
	g_ask.asked = 1;
	g_ask.zone = zone;
	g_ask.x = x;
	g_ask.z = z;
	g_ask.to_x = to_x;
	g_ask.to_z = to_z;
	LightLock_Unlock(&g_lock);
	LightEvent_Signal(&g_event);
}

int waygrid_path(float xz[][2], float to[2])
{
	int n;

	LightLock_Lock(&g_lock);
	n = g_found.n;
	memcpy(xz, g_found.xz, (size_t)n * sizeof(g_found.xz[0]));
	to[0] = g_found.to[0];
	to[1] = g_found.to[1];
	LightLock_Unlock(&g_lock);
	return n;
}
