/*
 * The Wayfinder's routes. Each zone line, home point, guide and dock is
 * a place in a graph, with us and the target. Within a zone we walk from
 * any place to any other; a zone line takes us to where it leads; a
 * home point, guide or waypoint we know takes us to any other of its
 * kind we know, and an airship or ferry to its other dock, if we can pay
 * (gil, or a waypoint's kinetic units) and hold its key item. A
 * Teleport we can cast takes us from anywhere to where it lands. The
 * cheapest way by Dijkstra is the route, its cost in seconds: walking is
 * a straight line made longer by WALK_DETOUR, and the cheapest mode
 * weighs gil far above time.
 */
#include "way.h"
#include "homepoint.h"

#include <math.h>
#include <stdlib.h>
#include <string.h>

/*
 * way.bin's head: its version's digit last in its magic. Version 1 had
 * no transports, version 2 no waypoints, version 3 no teleports, each
 * head a word shorter.
 */
#define HEAD_BYTES(version) (24 + 4 * (version))
#define LINE_BYTES 20
#define SPOT_BYTES 12
#define RIDE_BYTES 28
#define STOP_BYTES 16
#define CAST_BYTES 16
#define STEP_BYTES 24
#define NO_KEY_ITEM 0xFFFF
/* units a second we run, and how much longer than straight a way is */
#define RUN_SPEED 5.0f
#define WALK_DETOUR 1.4f
/* seconds a zone change and a warp take */
#define ZONE_S 10.0f
#define WARP_S 15.0f
/* a Teleport's casting time and its zoning */
#define CAST_S 30.0f
/* the seconds a gil costs in each mode */
#define GIL_FASTEST 0.001f
#define GIL_CHEAPEST 10.0f
#define GUIDE_GIL 1000u
#define WORDS 4
#define WAYPOINT_WORDS 5
/* the kinetic units a waypoint costs, as waypoint.lua charges them */
#define KU_CITY_HERE 1
#define KU_CITY 15
#define KU_FIELD_HERE 2
#define KU_FIELD 50
#define KU_RUNE 100
/* waypoint groups: the two Adoulins, then the fields */
#define WP_CITY_LAST 2
#define WP_FIELD_FIRST 3
#define WP_FIELD_LAST 9
/* Lower Jeuno's, to the Adoulins only; a warp rune's place, one way */
#define WP_JEUNO 10
#define WP_RUNE 20
/* the offset of a waypoint always there: no bit says it is unlocked */
#define WP_ALWAYS 0xFFFF
/* the most places a route goes through */
#define PATH_MOST 64

enum {
	NODE_START,
	NODE_TARGET,
	NODE_FROM,
	NODE_TO,
	NODE_HP,
	NODE_SG,
	NODE_BOARD,
	NODE_LAND,
	NODE_WAYPOINT,
	NODE_CAST
};

struct node {
	u8 kind;
	u16 zone;
	int ref; /* its line, home point, guide, ride, waypoint or teleport */
	float x, z;
};

static u8 *g_file;
static size_t g_size;
static u32 g_nlines, g_nhps, g_nsgs, g_nrides, g_nstops, g_ncasts;
static u32 g_nsteps;
static u32 g_at_strings, g_head;
static int (*g_has_key_item)(u16 id);
static int (*g_may_cast)(u16 spell);
static int g_mode = WAY_FASTEST;
static u32 g_character;
static s32 g_hp_known[WORDS], g_sg_known[WORDS];
static s32 g_wp_known[WAYPOINT_WORDS];
static u32 g_kinetic;

static struct node *g_node;
static int g_nnodes;
static float *g_cost;
static int *g_prev;
static u8 *g_done;

static u16 rd16(const u8 *p)
{
	return (u16)(p[0] | p[1] << 8);
}

static u32 rd32(const u8 *p)
{
	return p[0] | p[1] << 8 | p[2] << 16 | (u32)p[3] << 24;
}

static float rdf(const u8 *p)
{
	u32 v = rd32(p);
	float f;

	memcpy(&f, &v, 4);
	return f;
}

static const u8 *lines(void)
{
	return g_file + g_head;
}

static const u8 *spots(void)
{
	return lines() + (size_t)g_nlines * LINE_BYTES;
}

static const u8 *rides(void)
{
	return spots() + (size_t)(g_nhps + g_nsgs) * SPOT_BYTES;
}

static const u8 *stops(void)
{
	return rides() + (size_t)g_nrides * RIDE_BYTES;
}

static const u8 *casts(void)
{
	return stops() + (size_t)g_nstops * STOP_BYTES;
}

static const u8 *steps(void)
{
	return casts() + (size_t)g_ncasts * CAST_BYTES;
}

int way_load(const char *path)
{
	FILE *f = fopen(path, "rb");
	long size;
	int n;

	free(g_file);
	free(g_node);
	free(g_cost);
	free(g_prev);
	free(g_done);
	g_file = NULL;
	g_node = NULL;
	if (!f)
		return 0;
	fseek(f, 0, SEEK_END);
	size = ftell(f);
	fseek(f, 0, SEEK_SET);
	g_file = size > HEAD_BYTES(4) ? malloc(size) : NULL;
	if (!g_file || fread(g_file, 1, size, f) != (size_t)size ||
	    memcmp(g_file, "XW3W000", 7) || g_file[7] < '1' ||
	    g_file[7] > '4') {
		fclose(f);
		free(g_file);
		g_file = NULL;
		return 0;
	}
	fclose(f);
	g_size = (size_t)size;
	g_nlines = rd32(g_file + 8);
	g_nhps = rd32(g_file + 12);
	g_nsgs = rd32(g_file + 16);
	g_head = HEAD_BYTES(g_file[7] - '0');
	g_nrides = g_file[7] >= '2' ? rd32(g_file + 20) : 0;
	g_nstops = g_file[7] >= '3' ? rd32(g_file + 24) : 0;
	g_ncasts = g_file[7] >= '4' ? rd32(g_file + 28) : 0;
	g_nsteps = rd32(g_file + g_head - 8);
	g_at_strings = rd32(g_file + g_head - 4);
	if ((size_t)(steps() - g_file) + (size_t)g_nsteps * STEP_BYTES >
		    g_size ||
	    g_at_strings > g_size) {
		free(g_file);
		g_file = NULL;
		return 0;
	}
	n = 2 + 2 * (int)g_nlines + (int)g_nhps + (int)g_nsgs +
	    2 * (int)g_nrides + (int)g_nstops + (int)g_ncasts;
	g_node = malloc(n * sizeof(*g_node));
	g_cost = malloc(n * sizeof(*g_cost));
	g_prev = malloc(n * sizeof(*g_prev));
	g_done = malloc(n);
	if (!g_node || !g_cost || !g_prev || !g_done) {
		free(g_file);
		g_file = NULL;
		return 0;
	}
	g_nnodes = 2;
	for (u32 i = 0; i < g_nlines; ++i) {
		const u8 *l = lines() + i * LINE_BYTES;

		g_node[g_nnodes++] = (struct node){ NODE_FROM, rd16(l), (int)i,
						    rdf(l + 4), rdf(l + 8) };
		g_node[g_nnodes++] = (struct node){ NODE_TO, rd16(l + 2),
						    (int)i, rdf(l + 12),
						    rdf(l + 16) };
	}
	for (u32 i = 0; i < g_nhps + g_nsgs; ++i) {
		const u8 *s = spots() + i * SPOT_BYTES;

		g_node[g_nnodes++] =
			(struct node){ i < g_nhps ? NODE_HP : NODE_SG,
				       rd16(s + 2), rd16(s), rdf(s + 4),
				       rdf(s + 8) };
	}
	for (u32 i = 0; i < g_nrides; ++i) {
		const u8 *r = rides() + i * RIDE_BYTES;

		g_node[g_nnodes++] = (struct node){ NODE_BOARD, rd16(r), (int)i,
						    rdf(r + 4), rdf(r + 8) };
		g_node[g_nnodes++] = (struct node){ NODE_LAND, rd16(r + 2),
						    (int)i, rdf(r + 12),
						    rdf(r + 16) };
	}
	for (u32 i = 0; i < g_nstops; ++i) {
		const u8 *w = stops() + i * STOP_BYTES;

		g_node[g_nnodes++] = (struct node){ NODE_WAYPOINT, rd16(w + 2),
						    (int)i, rdf(w + 8),
						    rdf(w + 12) };
	}
	for (u32 i = 0; i < g_ncasts; ++i) {
		const u8 *c = casts() + i * CAST_BYTES;

		g_node[g_nnodes++] = (struct node){ NODE_CAST, rd16(c + 4),
						    (int)i, rdf(c + 8),
						    rdf(c + 12) };
	}
	return 1;
}

int way_mode(void)
{
	return g_mode;
}

void way_set_mode(int mode)
{
	g_mode = (mode % WAY_MODES + WAY_MODES) % WAY_MODES;
}

const char *way_mode_name(int mode)
{
	return mode == WAY_FASTEST  ? "Fastest" :
	       mode == WAY_CHEAPEST ? "Cheapest" :
				      "Off";
}

void way_save(FILE *f)
{
	fprintf(f, "wayfinder=%d\n", g_mode);
}

int way_load_setting(const char *name, int value)
{
	if (strcmp(name, "wayfinder"))
		return 0;
	way_set_mode(value);
	return 1;
}

static void known_path(char *out, size_t n)
{
	snprintf(out, n, "sdmc:/3ds/xinet/way_%08lx.bin",
		 (unsigned long)g_character);
}

void way_known_load(u32 character)
{
	static int loaded;
	char path[64];
	FILE *f;

	if (loaded && character == g_character)
		return;
	loaded = 1;
	g_character = character;
	memset(g_hp_known, 0, sizeof(g_hp_known));
	memset(g_sg_known, 0, sizeof(g_sg_known));
	memset(g_wp_known, 0, sizeof(g_wp_known));
	g_kinetic = 0;
	known_path(path, sizeof(path));
	f = fopen(path, "rb");
	if (!f)
		return;
	/* a file from before waypoints ends after the guides */
	if (fread(g_hp_known, sizeof(g_hp_known), 1, f) != 1 ||
	    fread(g_sg_known, sizeof(g_sg_known), 1, f) != 1) {
		memset(g_hp_known, 0, sizeof(g_hp_known));
		memset(g_sg_known, 0, sizeof(g_sg_known));
	} else if (fread(g_wp_known, sizeof(g_wp_known), 1, f) != 1 ||
		   fread(&g_kinetic, sizeof(g_kinetic), 1, f) != 1) {
		memset(g_wp_known, 0, sizeof(g_wp_known));
		g_kinetic = 0;
	}
	fclose(f);
}

static void known_save(void)
{
	char path[64];
	FILE *f;

	known_path(path, sizeof(path));
	f = fopen(path, "wb");
	if (!f)
		return;
	fwrite(g_hp_known, sizeof(g_hp_known), 1, f);
	fwrite(g_sg_known, sizeof(g_sg_known), 1, f);
	fwrite(g_wp_known, sizeof(g_wp_known), 1, f);
	fwrite(&g_kinetic, sizeof(g_kinetic), 1, f);
	fclose(f);
}

void way_known_home_points(const s32 words[4])
{
	memcpy(g_hp_known, words, sizeof(g_hp_known));
	known_save();
}

void way_known_guides(const s32 words[4])
{
	memcpy(g_sg_known, words, sizeof(g_sg_known));
	known_save();
}

void way_known_waypoints(const s32 words[5], u32 kinetic)
{
	memcpy(g_wp_known, words, sizeof(g_wp_known));
	g_kinetic = kinetic;
	known_save();
}

int way_target(int kind, int area, int entry, const char *text,
	       struct way_target *t)
{
	u32 h = 0x811C9DC5u, lo = 0, hi = g_nsteps;
	u32 want_hi = (u32)kind << 24 | (u32)area << 16 | (u32)entry;

	if (!g_file || !text)
		return 0;
	for (const u8 *c = (const u8 *)text; *c; ++c)
		h = (h ^ *c) * 0x01000193u;
	while (lo < hi) {
		u32 mid = (lo + hi) / 2;
		const u8 *s = steps() + mid * STEP_BYTES;
		u32 key_hi = (u32)s[0] << 24 | (u32)s[1] << 16 | rd16(s + 2);
		u32 key_lo = rd32(s + 4);

		if (key_hi < want_hi || (key_hi == want_hi && key_lo < h)) {
			lo = mid + 1;
		} else if (key_hi != want_hi || key_lo != h) {
			hi = mid;
		} else {
			u32 name = rd32(s + 20);

			t->zone = rd16(s + 8);
			t->found = (u8)rd16(s + 10);
			t->x = rdf(s + 12);
			t->z = rdf(s + 16);
			t->name = g_at_strings + name < g_size ?
					  (const char *)g_file + g_at_strings +
						  name :
					  "";
			return 1;
		}
	}
	return 0;
}

static int hp_known(int i)
{
	return i >= 0 && i < 32 * WORDS &&
	       ((u32)g_hp_known[i / 32] >> (i % 32) & 1);
}

/* 1 when a waypoint is ours to use: unlocked, or its rune held */
static int wp_known(int stop)
{
	const u8 *w = stops() + stop * STOP_BYTES;
	int bit = rd16(w), key = rd16(w + 6);

	if (key && (!g_has_key_item || !g_has_key_item((u16)key)))
		return 0;
	if (bit == WP_ALWAYS)
		return 1;
	return bit < 32 * WAYPOINT_WORDS &&
	       ((u32)g_wp_known[bit / 32] >> (bit % 32) & 1);
}

static int wp_city(int group)
{
	return group >= 1 && group <= WP_CITY_LAST;
}

static int wp_field(int group)
{
	return group >= WP_FIELD_FIRST && group <= WP_FIELD_LAST;
}

/*
 * The kinetic units going from waypoint a to b costs, as waypoint.lua
 * charges them; 0 when there is no such trip: a field is reached from
 * the Adoulins only, Lower Jeuno goes to them only, and a rune's place
 * is left on foot
 */
static u32 wp_cost(int a, int b)
{
	const u8 *s = stops() + a * STOP_BYTES, *d = stops() + b * STOP_BYTES;
	int from = rd16(s + 4), to = rd16(d + 4);
	int here = rd16(s + 2) == rd16(d + 2) || (wp_city(from) && wp_city(to));

	if (from == WP_RUNE || (wp_field(to) && !wp_city(from)) ||
	    (from == WP_JEUNO && !wp_city(to)))
		return 0;
	if (to == WP_RUNE)
		return KU_RUNE;
	if (wp_field(to))
		return here ? KU_FIELD_HERE : KU_FIELD;
	return here ? KU_CITY_HERE : KU_CITY;
}

/* 1 when we may cast teleport i: its spell ours, and its gate crystal */
static int cast_known(int i)
{
	const u8 *c = casts() + i * CAST_BYTES;

	return g_may_cast && g_may_cast(rd16(c)) && g_has_key_item &&
	       g_has_key_item(rd16(c + 2));
}

static float walk_s(const struct node *a, const struct node *b)
{
	float dx = a->x - b->x, dz = a->z - b->z;

	return sqrtf(dx * dx + dz * dz) * WALK_DETOUR / RUN_SPEED;
}

/* the seconds from node u to v, and their gil; < 0 when there is no way */
static float step_cost(int u, int v, u32 gil, u32 *paid)
{
	const struct node *a = &g_node[u], *b = &g_node[v];
	float per_gil = g_mode == WAY_CHEAPEST ? GIL_CHEAPEST : GIL_FASTEST;

	*paid = 0;
	if (a->kind == NODE_FROM && b->kind == NODE_TO && a->ref == b->ref)
		return ZONE_S;
	if (a->kind == NODE_BOARD && b->kind == NODE_LAND && a->ref == b->ref) {
		const u8 *r = rides() + a->ref * RIDE_BYTES;
		u16 key = rd16(r + 24);

		*paid = rd32(r + 20);
		if (*paid > gil || (key != NO_KEY_ITEM &&
				    (!g_has_key_item || !g_has_key_item(key))))
			return -1.0f;
		return rd16(r + 26) + per_gil * *paid;
	}
	if (a->kind == NODE_HP && b->kind == NODE_HP && hp_known(a->ref) &&
	    hp_known(b->ref) && a->ref != b->ref) {
		*paid = hp_cost(a->ref, b->ref, 0);
		return *paid <= gil ? WARP_S + per_gil * *paid : -1.0f;
	}
	if (a->kind == NODE_SG && b->kind == NODE_SG &&
	    sg_known(a->ref, g_sg_known) && sg_known(b->ref, g_sg_known) &&
	    a->ref != b->ref) {
		*paid = GUIDE_GIL;
		return gil >= GUIDE_GIL ? WARP_S + per_gil * GUIDE_GIL : -1.0f;
	}
	if (a->kind == NODE_WAYPOINT && b->kind == NODE_WAYPOINT &&
	    a->ref != b->ref && wp_known(a->ref) && wp_known(b->ref)) {
		u32 units = wp_cost(a->ref, b->ref);

		return units && units <= g_kinetic ? WARP_S + per_gil * units :
						     -1.0f;
	}
	/* a Teleport is cast wherever we stand */
	if (b->kind == NODE_CAST)
		return cast_known(b->ref) ? CAST_S : -1.0f;
	if (a->zone != b->zone || b->kind == NODE_TO || b->kind == NODE_LAND ||
	    b->kind == NODE_START)
		return -1.0f;
	/* a target that is a zone alone is reached by coming into it */
	if (b->kind == NODE_TARGET && g_node[NODE_TARGET].ref == WAY_ZONE)
		return 0.0f;
	return walk_s(a, b);
}

static u8 leg_how(const struct node *a, const struct node *b)
{
	if (a->kind == NODE_FROM && b->kind == NODE_TO)
		return WAY_LINE;
	if (a->kind == NODE_HP && b->kind == NODE_HP)
		return WAY_HOME_POINT;
	if (a->kind == NODE_SG && b->kind == NODE_SG)
		return WAY_GUIDE;
	if (a->kind == NODE_BOARD && b->kind == NODE_LAND)
		return WAY_RIDE;
	if (a->kind == NODE_WAYPOINT && b->kind == NODE_WAYPOINT)
		return WAY_WAYPOINT;
	if (b->kind == NODE_CAST)
		return WAY_SPELL;
	return WAY_WALK;
}

void way_key_items(int (*has_key_item)(u16 id))
{
	g_has_key_item = has_key_item;
}

void way_spells(int (*may_cast)(u16 spell))
{
	g_may_cast = may_cast;
}

int way_route(u16 zone, float x, float z, const struct way_target *t, u32 gil,
	      struct way_leg *legs, int most)
{
	int path[PATH_MOST], n = 0, at;

	if (!g_file || g_mode == WAY_OFF || !t)
		return 0;
	g_node[NODE_START] = (struct node){ NODE_START, zone, 0, x, z };
	g_node[NODE_TARGET] =
		(struct node){ NODE_TARGET, t->zone, t->found, t->x, t->z };
	for (int i = 0; i < g_nnodes; ++i) {
		g_cost[i] = INFINITY;
		g_prev[i] = -1;
		g_done[i] = 0;
	}
	g_cost[NODE_START] = 0.0f;
	for (;;) {
		int u = -1;

		for (int i = 0; i < g_nnodes; ++i)
			if (!g_done[i] && g_cost[i] < INFINITY &&
			    (u < 0 || g_cost[i] < g_cost[u]))
				u = i;
		if (u < 0 || u == NODE_TARGET)
			break;
		g_done[u] = 1;
		for (int v = 0; v < g_nnodes; ++v) {
			u32 paid;
			float c;

			if (g_done[v])
				continue;
			c = step_cost(u, v, gil, &paid);
			if (c >= 0.0f && g_cost[u] + c < g_cost[v]) {
				g_cost[v] = g_cost[u] + c;
				g_prev[v] = u;
			}
		}
	}
	if (g_prev[NODE_TARGET] < 0)
		return 0;
	for (at = NODE_TARGET; at >= 0 && n < PATH_MOST; at = g_prev[at])
		path[n++] = at;
	if (at >= 0)
		return 0;
	/* the path is target first: its legs start from us */
	at = 0;
	for (int k = n - 1; k > 0 && at < most; --k) {
		const struct node *a = &g_node[path[k]],
				  *b = &g_node[path[k - 1]];
		struct way_leg *l = &legs[at++];
		u32 paid;

		l->how = leg_how(a, b);
		l->zone = a->zone;
		l->to_zone = b->zone;
		l->x = a->x;
		l->z = a->z;
		l->to_x = b->x;
		l->to_z = b->z;
		l->to = l->how == WAY_HOME_POINT || l->how == WAY_GUIDE ?
				b->ref :
			l->how == WAY_RIDE ?
				rd16(rides() + a->ref * RIDE_BYTES + 24) :
			l->how == WAY_SPELL ?
				rd16(casts() + b->ref * CAST_BYTES) :
				-1;
		step_cost(path[k], path[k - 1], 0xFFFFFFFFu, &paid);
		l->gil = paid;
	}
	/* a zone alone is reached on coming in: no walk after that */
	if (at > 1 && t->found == WAY_ZONE && legs[at - 1].how == WAY_WALK)
		--at;
	return at;
}
