/*
 * The Wayfinder's routes. Each zone line, home point, guide and dock is
 * a place in a graph, with us and the target. Within a zone we walk from
 * any place to any other; a zone line takes us to where it leads; a
 * home point, guide or waypoint we know takes us to any other of its
 * kind we know, and an airship or ferry to its other dock, if we can pay
 * (gil, or a waypoint's kinetic units) and hold its key item. A
 * Teleport we can cast takes us from anywhere to where it lands.
 *
 * Each place is in the graph twice: on foot, and riding. A stable's
 * renter takes us riding to where its chocobo starts, and our own mount
 * (a companion key item) puts us riding where we stand, each only where
 * chocobos may go. Riding, we go RIDE_SPEED, and across zone lines into
 * zones that let us. A zone that does not puts us on foot. Getting off
 * is free, and the warps and rides are taken on foot. A rental's ride
 * ends after RIDE_S. Our own mount is called again, so its rides have
 * no end.
 *
 * The cheapest way by Dijkstra is the route, its cost in seconds:
 * walking is a straight line made longer by WALK_DETOUR, and the
 * cheapest mode weighs gil far above time. A place reaches only its own
 * zone's places on foot or riding (g_bucket), so a route costs about
 * the places times their zone's, not the places squared.
 */
#include "way.h"
#include "homepoint.h"

#include <math.h>
#include <stdlib.h>
#include <string.h>

/*
 * way.bin's head: its version's digit last in its magic. Version 1 had
 * no transports, version 2 no waypoints, version 3 no teleports and
 * version 4 no stables, each head a word shorter.
 */
#define HEAD_BYTES(version) (24 + 4 * (version))
#define LINE_BYTES 20
#define SPOT_BYTES 12
#define RIDE_BYTES 28
#define STOP_BYTES 16
#define CAST_BYTES 16
#define STEP_BYTES 24
#define STABLE_BYTES 24
#define MOUNT_ZONES 320
#define ZONES 512
#define VERSION_LAST '5'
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
/*
 * A chocobo goes MOUNT_SPEED 80 to our BASE_SPEED 50 (LandSandBoat's
 * map.lua). The seconds a rental's talk takes, calling a mount, and
 * getting off.
 */
#define RIDE_SPEED (RUN_SPEED * 1.6f)
#define RENT_S 20.0f
#define MOUNT_S 5.0f
#define DISMOUNT_S 1.0f
/* a rental's ride: 30 minutes, 15 under MOUNT_LEVEL (rental_chocobo.lua) */
#define RIDE_S 1800.0f
#define RIDE_LOW_S 900.0f
#define MOUNT_LEVEL 20
/* key items: a stable's licence, the mounts' (Chocobo to Bubble Crab) */
#define CHOCOBO_LICENSE 138
#define COMPANION_FIRST 3072
#define COMPANION_LAST 3110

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
	NODE_CAST,
	NODE_STABLE,
	NODE_SADDLE /* where a stable's chocobo starts */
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
static u32 g_nstables, g_nsteps;
static int g_version;
static u32 g_at_strings, g_head;
static int (*g_has_key_item)(u16 id);
static int (*g_may_cast)(u16 spell);
static int g_mode = WAY_FASTEST;
static int g_found = -1, g_to_found;
static u32 g_character;
static s32 g_hp_known[WORDS], g_sg_known[WORDS];
static s32 g_wp_known[WAYPOINT_WORDS];
static u32 g_kinetic;

static int g_level, g_riding, g_licensed, g_companion;
static float g_limit;

/*
 * The places on foot (g_n of them), then the same places riding: the
 * arrays after g_node have 2 * g_n. g_bucket holds each zone's places,
 * from g_zone_first[zone]. The home points, guides, waypoints and
 * teleports each follow on from g_hp_first, g_sg_first, g_wp_first and
 * g_cast_first.
 */
static struct node *g_node;
static int g_nnodes, g_n;
static float *g_cost, *g_ridden;
static int *g_prev, *g_heap, *g_at, *g_bucket;
static u8 *g_done;
static int g_nheap;
static int g_zone_first[ZONES + 1];
static int g_hp_first, g_sg_first, g_wp_first, g_cast_first;

/*
 * places.bin: the head, each place's PLACE_BYTES, then its names.
 * g_folded holds each name folded (way_fold), one after another, and
 * g_fold_at where each starts.
 */
#define PLACES_HEAD 16
#define PLACE_BYTES 16
#define HOPS_FAR 8 /* zone lines past which a place counts as far */
static u8 *g_places;
static size_t g_places_size;
static u32 g_nplaces, g_names_at;
static char *g_folded;
static u32 *g_fold_at;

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

static const u8 *stables(void)
{
	return casts() + (size_t)g_ncasts * CAST_BYTES;
}

static const u8 *mounts(void)
{
	return stables() + (size_t)g_nstables * STABLE_BYTES;
}

static const u8 *steps(void)
{
	return mounts() + (g_version >= 5 ? MOUNT_ZONES / 8 : 0);
}

static void free_all(void)
{
	free(g_file);
	free(g_node);
	free(g_cost);
	free(g_ridden);
	free(g_prev);
	free(g_heap);
	free(g_at);
	free(g_bucket);
	free(g_done);
	g_file = NULL;
	g_node = NULL;
	g_cost = g_ridden = NULL;
	g_prev = g_heap = g_at = g_bucket = NULL;
	g_done = NULL;
}

/* each zone's places into g_bucket, counted first to find each start */
static void fill_buckets(void)
{
	int at[ZONES];

	memset(g_zone_first, 0, sizeof(g_zone_first));
	for (int i = 2; i < g_n; ++i)
		if (g_node[i].zone < ZONES)
			++g_zone_first[g_node[i].zone + 1];
	for (int z = 0; z < ZONES; ++z)
		g_zone_first[z + 1] += g_zone_first[z];
	memcpy(at, g_zone_first, sizeof(at));
	for (int i = 2; i < g_n; ++i)
		if (g_node[i].zone < ZONES)
			g_bucket[at[g_node[i].zone]++] = i;
}

int way_load(const char *path)
{
	FILE *f = fopen(path, "rb");
	long size;
	int n;

	free_all();
	if (!f)
		return 0;
	fseek(f, 0, SEEK_END);
	size = ftell(f);
	fseek(f, 0, SEEK_SET);
	g_file = size > HEAD_BYTES(4) ? malloc(size) : NULL;
	if (!g_file || fread(g_file, 1, size, f) != (size_t)size ||
	    memcmp(g_file, "XW3W000", 7) || g_file[7] < '1' ||
	    g_file[7] > VERSION_LAST) {
		fclose(f);
		free(g_file);
		g_file = NULL;
		return 0;
	}
	fclose(f);
	g_size = (size_t)size;
	g_version = g_file[7] - '0';
	g_nlines = rd32(g_file + 8);
	g_nhps = rd32(g_file + 12);
	g_nsgs = rd32(g_file + 16);
	g_head = HEAD_BYTES(g_file[7] - '0');
	g_nrides = g_file[7] >= '2' ? rd32(g_file + 20) : 0;
	g_nstops = g_file[7] >= '3' ? rd32(g_file + 24) : 0;
	g_ncasts = g_file[7] >= '4' ? rd32(g_file + 28) : 0;
	g_nstables = g_file[7] >= '5' ? rd32(g_file + 32) : 0;
	g_nsteps = rd32(g_file + g_head - 8);
	g_at_strings = rd32(g_file + g_head - 4);
	if ((size_t)(steps() - g_file) + (size_t)g_nsteps * STEP_BYTES >
		    g_size ||
	    g_at_strings > g_size) {
		free_all();
		return 0;
	}
	n = 2 + 2 * (int)g_nlines + (int)g_nhps + (int)g_nsgs +
	    2 * (int)g_nrides + (int)g_nstops + (int)g_ncasts +
	    2 * (int)g_nstables;
	g_node = malloc(n * sizeof(*g_node));
	g_bucket = malloc(n * sizeof(*g_bucket));
	g_cost = malloc(2 * n * sizeof(*g_cost));
	g_ridden = malloc(2 * n * sizeof(*g_ridden));
	g_prev = malloc(2 * n * sizeof(*g_prev));
	g_heap = malloc(2 * n * sizeof(*g_heap));
	g_at = malloc(2 * n * sizeof(*g_at));
	g_done = malloc(2 * n);
	if (!g_node || !g_bucket || !g_cost || !g_ridden || !g_prev ||
	    !g_heap || !g_at || !g_done) {
		free_all();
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
	g_hp_first = g_nnodes;
	g_sg_first = g_nnodes + (int)g_nhps;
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
	g_wp_first = g_nnodes;
	for (u32 i = 0; i < g_nstops; ++i) {
		const u8 *w = stops() + i * STOP_BYTES;

		g_node[g_nnodes++] = (struct node){ NODE_WAYPOINT, rd16(w + 2),
						    (int)i, rdf(w + 8),
						    rdf(w + 12) };
	}
	g_cast_first = g_nnodes;
	for (u32 i = 0; i < g_ncasts; ++i) {
		const u8 *c = casts() + i * CAST_BYTES;

		g_node[g_nnodes++] = (struct node){ NODE_CAST, rd16(c + 4),
						    (int)i, rdf(c + 8),
						    rdf(c + 12) };
	}
	/* a stable, then where its chocobo starts */
	for (u32 i = 0; i < g_nstables; ++i) {
		const u8 *s = stables() + i * STABLE_BYTES;

		g_node[g_nnodes++] = (struct node){ NODE_STABLE, rd16(s),
						    (int)i, rdf(s + 8),
						    rdf(s + 12) };
		g_node[g_nnodes++] = (struct node){ NODE_SADDLE, rd16(s + 2),
						    (int)i, rdf(s + 16),
						    rdf(s + 20) };
	}
	g_n = g_nnodes;
	fill_buckets();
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
	fprintf(f, "wayfinder=%d\nway_found=%d\nway_to_found=%d\n", g_mode,
		g_found, g_to_found);
}

int way_load_setting(const char *name, int value)
{
	if (!strcmp(name, "wayfinder"))
		way_set_mode(value);
	else if (!strcmp(name, "way_found"))
		g_found = value;
	else if (!strcmp(name, "way_to_found"))
		g_to_found = value;
	else
		return 0;
	return 1;
}

int way_found(void)
{
	return g_found;
}

int way_to_found(void)
{
	return g_found >= 0 && g_to_found;
}

void way_set_found(int row)
{
	g_found = row;
	g_to_found = row >= 0;
}

void way_toggle_found(void)
{
	if (g_found >= 0)
		g_to_found = !g_to_found;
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
	    b->kind == NODE_START || b->kind == NODE_SADDLE)
		return -1.0f;
	/* a target that is a zone alone is reached by coming into it */
	if (b->kind == NODE_TARGET && g_node[NODE_TARGET].ref == WAY_ZONE)
		return 0.0f;
	return walk_s(a, b);
}

/* 1 when chocobos may go in zone */
static int zone_rides(u16 zone)
{
	return g_version >= 5 && zone < MOUNT_ZONES &&
	       (mounts()[zone / 8] >> (zone % 8) & 1);
}

/* a stable's chocobo for us, as rental_chocobo.lua prices it */
static u32 stable_gil(int i)
{
	const u8 *s = stables() + i * STABLE_BYTES;

	return s[5] ? 100u + 2u * (u32)g_level : 50u + (u32)g_level;
}

static float ride_s(const struct node *a, const struct node *b)
{
	float dx = a->x - b->x, dz = a->z - b->z;

	return sqrtf(dx * dx + dz * dz) * WALK_DETOUR / RIDE_SPEED;
}

/*
 * As step_cost, from place u to v of either layer (riding past g_n): the
 * seconds, and the gil paid; < 0 when there is no such step
 */
static float edge(int u, int v, u32 gil, u32 *paid)
{
	int ru = u >= g_n, rv = v >= g_n;
	int bu = ru ? u - g_n : u, bv = rv ? v - g_n : v;
	const struct node *a = &g_node[bu], *b = &g_node[bv];
	int line = a->kind == NODE_FROM && b->kind == NODE_TO &&
		   a->ref == b->ref;
	float per_gil = g_mode == WAY_CHEAPEST ? GIL_CHEAPEST : GIL_FASTEST;

	*paid = 0;
	if (!ru && !rv)
		return step_cost(bu, bv, gil, paid);
	if (!ru) {
		if (a->kind == NODE_STABLE && b->kind == NODE_SADDLE &&
		    a->ref == b->ref) {
			const u8 *s = stables() + a->ref * STABLE_BYTES;

			*paid = stable_gil(a->ref);
			if (!g_licensed || g_level < s[4] || *paid > gil)
				return -1.0f;
			return RENT_S + (a->zone != b->zone ? ZONE_S : 0.0f) +
			       per_gil * *paid;
		}
		return bu == bv && g_companion && g_level >= MOUNT_LEVEL &&
				       zone_rides(a->zone) ?
			       MOUNT_S :
			       -1.0f;
	}
	if (!rv) {
		if (bu == bv)
			return DISMOUNT_S;
		/* a zone line into a zone without chocobos puts us down */
		if (line)
			return zone_rides(b->zone) ? -1.0f : ZONE_S;
		if (b->kind != NODE_TARGET || a->zone != b->zone)
			return -1.0f;
		if (g_node[NODE_TARGET].ref == WAY_ZONE)
			return 0.0f;
		return ride_s(a, b);
	}
	if (line)
		return zone_rides(b->zone) ? ZONE_S : -1.0f;
	if (a->zone != b->zone || b->kind == NODE_TO || b->kind == NODE_LAND ||
	    b->kind == NODE_START || b->kind == NODE_SADDLE ||
	    b->kind == NODE_TARGET)
		return -1.0f;
	return ride_s(a, b);
}

static void heap_swap(int i, int k)
{
	int t = g_heap[i];

	g_heap[i] = g_heap[k];
	g_heap[k] = t;
	g_at[g_heap[i]] = i;
	g_at[g_heap[k]] = k;
}

static void heap_up(int i)
{
	while (i > 0 && g_cost[g_heap[(i - 1) / 2]] > g_cost[g_heap[i]]) {
		heap_swap(i, (i - 1) / 2);
		i = (i - 1) / 2;
	}
}

static void heap_down(int i)
{
	for (;;) {
		int l = 2 * i + 1, r = l + 1, least = i;

		if (l < g_nheap && g_cost[g_heap[l]] < g_cost[g_heap[least]])
			least = l;
		if (r < g_nheap && g_cost[g_heap[r]] < g_cost[g_heap[least]])
			least = r;
		if (least == i)
			return;
		heap_swap(i, least);
		i = least;
	}
}

/* v in the heap at its cost, which only falls */
static void heap_put(int v)
{
	if (g_at[v] < 0) {
		g_at[v] = g_nheap;
		g_heap[g_nheap++] = v;
	}
	heap_up(g_at[v]);
}

static int heap_take(void)
{
	int top = g_heap[0];

	g_at[top] = -1;
	if (--g_nheap > 0) {
		g_heap[0] = g_heap[g_nheap];
		g_at[g_heap[0]] = 0;
		heap_down(0);
	}
	return top;
}

static void relax(int u, int v, u32 gil)
{
	u32 paid;
	float c, ridden = 0.0f;

	if (g_done[v])
		return;
	c = edge(u, v, gil, &paid);
	if (c < 0.0f)
		return;
	if (u >= g_n && v >= g_n) {
		ridden = g_ridden[u] + c;
		if (ridden > g_limit)
			return;
	}
	if (g_cost[u] + c >= g_cost[v])
		return;
	g_cost[v] = g_cost[u] + c;
	g_prev[v] = u;
	g_ridden[v] = ridden;
	heap_put(v);
}

static void relax_both(int u, int v, u32 gil)
{
	relax(u, v, gil);
	relax(u, v + g_n, gil);
}

static void relax_range(int u, int first, int end, u32 gil)
{
	for (int v = first; v < end; ++v)
		relax(u, v, gil);
}

/*
 * The places u may reach: its zone's, the target, itself in the other
 * layer, a zone line's or ride's or stable's other end (the place after
 * it), and on foot its kind's other warps and the teleports
 */
static void relax_from(int u, u32 gil)
{
	int base = u >= g_n ? u - g_n : u;
	const struct node *a = &g_node[base];

	if (a->zone < ZONES)
		for (int k = g_zone_first[a->zone];
		     k < g_zone_first[a->zone + 1]; ++k)
			relax_both(u, g_bucket[k], gil);
	if (a->zone == g_node[NODE_TARGET].zone)
		relax(u, NODE_TARGET, gil);
	relax(u, u >= g_n ? base : base + g_n, gil);
	if (a->kind == NODE_FROM || a->kind == NODE_BOARD ||
	    a->kind == NODE_STABLE)
		relax_both(u, base + 1, gil);
	if (u >= g_n)
		return;
	if (a->kind == NODE_HP)
		relax_range(u, g_hp_first, g_sg_first, gil);
	else if (a->kind == NODE_SG)
		relax_range(u, g_sg_first, g_sg_first + (int)g_nsgs, gil);
	else if (a->kind == NODE_WAYPOINT)
		relax_range(u, g_wp_first, g_wp_first + (int)g_nstops, gil);
	relax_range(u, g_cast_first, g_cast_first + (int)g_ncasts, gil);
}

static u8 how_between(const struct node *a, const struct node *b)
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

/* the leg from place u to v, of either layer */
static u8 leg_how(int u, int v)
{
	int bu = u >= g_n ? u - g_n : u, bv = v >= g_n ? v - g_n : v;

	if (u < g_n && v >= g_n)
		return bu == bv ? WAY_MOUNT : WAY_RENT;
	return how_between(&g_node[bu], &g_node[bv]);
}

void way_key_items(int (*has_key_item)(u16 id))
{
	g_has_key_item = has_key_item;
}

void way_spells(int (*may_cast)(u16 spell))
{
	g_may_cast = may_cast;
}

void way_rider(int level, int riding)
{
	g_level = level;
	g_riding = riding;
}

static int has(u16 key_item)
{
	return g_has_key_item && g_has_key_item(key_item);
}

int way_route(u16 zone, float x, float z, const struct way_target *t, u32 gil,
	      struct way_leg *legs, int most)
{
	int path[PATH_MOST], n = 0, at, start;

	if (!g_file || g_mode == WAY_OFF || !t)
		return 0;
	g_node[NODE_START] = (struct node){ NODE_START, zone, 0, x, z };
	g_node[NODE_TARGET] =
		(struct node){ NODE_TARGET, t->zone, t->found, t->x, t->z };
	g_licensed = has(CHOCOBO_LICENSE);
	g_companion = 0;
	for (u16 k = COMPANION_FIRST; k <= COMPANION_LAST && !g_companion; ++k)
		g_companion = has(k);
	g_limit = g_companion		? INFINITY :
		  g_level < MOUNT_LEVEL ? RIDE_LOW_S :
					  RIDE_S;
	for (int i = 0; i < 2 * g_n; ++i) {
		g_cost[i] = INFINITY;
		g_ridden[i] = 0.0f;
		g_prev[i] = -1;
		g_at[i] = -1;
		g_done[i] = 0;
	}
	start = g_riding && zone_rides(zone) ? NODE_START + g_n : NODE_START;
	g_cost[start] = 0.0f;
	g_nheap = 0;
	heap_put(start);
	while (g_nheap > 0) {
		int u = heap_take();

		if (u == NODE_TARGET)
			break;
		g_done[u] = 1;
		relax_from(u, gil);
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
		int u = path[k], v = path[k - 1];
		int bu = u >= g_n ? u - g_n : u, bv = v >= g_n ? v - g_n : v;
		const struct node *a = &g_node[bu], *b = &g_node[bv];
		struct way_leg *l;
		u32 paid;

		/* getting off is no leg of its own */
		if (u >= g_n && v == bu)
			continue;
		l = &legs[at++];
		l->how = leg_how(u, v);
		l->riding = u >= g_n && (v >= g_n || v == NODE_TARGET);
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
			l->how == WAY_RENT ? a->ref :
					     -1;
		edge(u, v, 0xFFFFFFFFu, &paid);
		l->gil = paid;
	}
	/* a zone alone is reached on coming in: no walk after that */
	if (at > 1 && t->found == WAY_ZONE && legs[at - 1].how == WAY_WALK)
		--at;
	return at;
}

/* s's letters and digits, in lower case, into out (n bytes) */
static void way_fold(const char *s, char *out, size_t n)
{
	size_t k = 0;

	for (; *s && k + 1 < n; ++s) {
		unsigned char ch = (unsigned char)*s;

		if (ch >= 'A' && ch <= 'Z')
			out[k++] = (char)(ch - 'A' + 'a');
		else if ((ch >= 'a' && ch <= 'z') || (ch >= '0' && ch <= '9'))
			out[k++] = (char)ch;
	}
	out[k] = 0;
}

static const char *place_name(u32 row)
{
	u32 at = g_names_at +
		 rd32(g_places + PLACES_HEAD + row * PLACE_BYTES + 12);

	return at < g_places_size ? (const char *)g_places + at : "";
}

int way_places_load(const char *path)
{
	FILE *f = fopen(path, "rb");
	long size;
	size_t folded = 0;

	free(g_places);
	free(g_folded);
	free(g_fold_at);
	g_places = NULL;
	g_folded = NULL;
	g_fold_at = NULL;
	g_nplaces = 0;
	if (!f)
		return 0;
	fseek(f, 0, SEEK_END);
	size = ftell(f);
	fseek(f, 0, SEEK_SET);
	g_places = size > PLACES_HEAD ? malloc(size) : NULL;
	if (!g_places || fread(g_places, 1, size, f) != (size_t)size ||
	    memcmp(g_places, "XW3P0001", 8)) {
		fclose(f);
		free(g_places);
		g_places = NULL;
		return 0;
	}
	fclose(f);
	g_places_size = (size_t)size;
	g_nplaces = rd32(g_places + 8);
	g_names_at = rd32(g_places + 12);
	if (PLACES_HEAD + (size_t)g_nplaces * PLACE_BYTES > g_names_at ||
	    g_names_at > g_places_size) {
		free(g_places);
		g_places = NULL;
		g_nplaces = 0;
		return 0;
	}
	/* names are shared between places, so each is counted for each */
	for (u32 i = 0; i < g_nplaces; ++i)
		folded += strlen(place_name(i)) + 1;
	g_fold_at = malloc(g_nplaces * sizeof(*g_fold_at));
	g_folded = malloc(folded);
	folded = 0;
	if (!g_fold_at || !g_folded) {
		free(g_places);
		g_places = NULL;
		g_nplaces = 0;
		return 0;
	}
	for (u32 i = 0; i < g_nplaces; ++i) {
		g_fold_at[i] = (u32)folded;
		way_fold(place_name(i), g_folded + folded, 96);
		folded += strlen(g_folded + folded) + 1;
	}
	return 1;
}

int way_place(int row, struct way_place *p)
{
	const u8 *r;

	if (!g_places || row < 0 || (u32)row >= g_nplaces)
		return 0;
	r = g_places + PLACES_HEAD + row * PLACE_BYTES;
	p->kind = r[0];
	p->tags = r[1];
	p->zone = rd16(r + 2);
	p->x = rdf(r + 4);
	p->z = rdf(r + 8);
	p->name = place_name((u32)row);
	return 1;
}

void way_place_target(int row, struct way_target *t)
{
	struct way_place p;

	memset(t, 0, sizeof(*t));
	if (!way_place(row, &p))
		return;
	t->zone = p.zone;
	t->found = p.kind == PLACE_ZONE ? WAY_ZONE : WAY_NPC;
	t->x = p.x;
	t->z = p.z;
	t->name = p.name;
}

/*
 * The zone lines from zone to each zone, into hops (ZONES of them),
 * HOPS_FAR for those farther: a search's order by how near a place is
 */
static void zone_hops(u16 zone, u8 *hops)
{
	u16 queue[ZONES];
	int head = 0, tail = 0;

	memset(hops, HOPS_FAR, ZONES);
	if (zone >= ZONES)
		return;
	hops[zone] = 0;
	queue[tail++] = zone;
	while (head < tail) {
		u16 z = queue[head++];

		if (hops[z] + 1 >= HOPS_FAR)
			continue;
		for (u32 i = 0; g_file && i < g_nlines; ++i) {
			const u8 *l = lines() + i * LINE_BYTES;
			u16 to = rd16(l + 2);

			if (rd16(l) == z && to < ZONES &&
			    hops[to] == HOPS_FAR) {
				hops[to] = hops[z] + 1;
				queue[tail++] = to;
			}
		}
	}
}

/* a word for each tag, which a query may name for its places */
static const char *const g_tag_word[] = { "shop", "guild", "moogle",
					  "auction" };

static int tags_named(const char *folded)
{
	int tags = 0;

	for (int k = 0; folded[0] && k < 4; ++k)
		if (!strncmp(g_tag_word[k], folded, strlen(folded)))
			tags |= 1 << k;
	return tags;
}

int way_search(const char *query, int kind, int tags, u16 zone, float x,
	       float z, int *rows, int most)
{
	static u8 hops[ZONES];
	char want[64];
	float key[64];
	int n = 0, named;

	if (!g_places || most <= 0)
		return 0;
	if (most > 64)
		most = 64;
	way_fold(query ? query : "", want, sizeof(want));
	named = tags_named(want);
	zone_hops(zone, hops);
	for (u32 i = 0; i < g_nplaces; ++i) {
		const u8 *r = g_places + PLACES_HEAD + i * PLACE_BYTES;
		const char *name = g_folded + g_fold_at[i];
		const char *at = want[0] ? strstr(name, want) : name;
		u16 pz = rd16(r + 2);
		float k, dx, dz;
		int j;

		if ((kind && r[0] != kind) || (tags && !(r[1] & tags)))
			continue;
		if (!at && !(r[1] & named))
			continue;
		if (!want[0] && !kind && !tags)
			continue;
		/* by: the name's start, the zone lines, the distance here */
		dx = rdf(r + 4) - x;
		dz = rdf(r + 8) - z;
		k = (at == name ? 0.0f : 100000.0f) +
		    (pz < ZONES ? hops[pz] : HOPS_FAR) * 10000.0f +
		    (pz == zone ? fminf(sqrtf(dx * dx + dz * dz), 9999.0f) :
				  0.0f);
		if (n == most && k >= key[n - 1])
			continue;
		j = n < most ? n++ : n - 1;
		while (j > 0 && key[j - 1] > k) {
			key[j] = key[j - 1];
			rows[j] = rows[j - 1];
			--j;
		}
		key[j] = k;
		rows[j] = (int)i;
	}
	return n;
}
