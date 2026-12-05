/*
 * Characters put together on the console from their race and Look, out
 * of tools/gear3ds.py's files: tables.bin says which gear files a Look
 * wears (tools/xifiles.py), gear.pak holds each file's piece, and a race
 * file holds the skeleton and the idle, walk and run, each in layers.
 *
 * A kind (a race and a Look) is made once and shared by every character
 * that looks the same. Its pieces' geometry is kept in linear memory,
 * where the GPU draws it in place, and their textures are shared by
 * their hash. The classes any of its pieces hides are left out
 * of all of them, and each motion takes each bone from the last layer
 * that moves it: a layer that moves a bone with a scale counts only for
 * the bones a weapon hangs from and their parents (tools/char3ds.py).
 * A character plays one motion at a time, from its start when it changes.
 *
 * Posing and drawing are anim.c's: a far version past 10 units and a
 * farther one past 20, the nearest MAX_DRAWN, posing before the frame.
 */
#include "gear.h"
#include "iolock.h"

#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define VERTEX 44
#define TICKS 30.0f
#define FAR 80.0f
#define REACH 2.5f
#define AFAR 10.0f
#define AFARTHER 20.0f
#define MAX_DRAWN 60
/*
 * the characters in full that are nearest: those past them drawn as
 * the farther ones are, as a crowd's draws outlast the frame
 */
#define FULL_MOST 8
#define MAX_BONES 128
#define SAME_GROUP 0x100
#define SLOTS 9
#define RACES 8
#define GROUPS 6
#define LAYERS 4
#define OUT 0
#define NEAR 1
#define CHARS 256
#define KINDS 128
/* the scale the game draws a race at, where the replay scenes showed one */
#define GALKA_SCALE 0.96f
#define ARRAY_SIZE(a) (sizeof(a) / sizeof((a)[0]))
#define PIECE_TEXTURES 24

struct gear_tex {
	u32 hash, format, width, height, levels, offset, bytes;
};

struct gear_batch {
	u32 tex, cls, flags, verts, indices, voff, ioff, slots, soff;
};

struct piece {
	u32 number;
	u8 *blob;
	u32 hides, bones[4], ntex, count[3];
	const struct gear_batch *batch;
	const u8 *geo;
	struct piece *next;
	u32 drawn; /* the frame it was last drawn in */
	/* the textures, shared (a gear file has three, a model up to 22) */
	u16 tex[PIECE_TEXTURES]; /* each one's place in g_tex, plus one */
};

struct layer {
	u32 frames;
	const u8 *kinds;
	const u8 **bone; /* each bone's track, NULL when not moved */
};

/*
 * A track's flags (tools/gear3ds.py): a part with its flag is there each
 * frame, else once; SCALE_ONE has no scale, as it is 1
 */
#define EACH_ROTATION 1
#define EACH_OFFSET 2
#define EACH_SCALE 4
#define SCALE_ONE 8
#define RACE_MAGIC "XR3R0003"

struct motion {
	u32 frames;
	float speed;
	struct layer layer[LAYERS];
};

struct race {
	u8 *blob;
	u32 nbones;
	const u32 *parents;
	const float *rest;
	u32 nmotions; /* a model's race file has more than a player race's */
	struct motion motion[GEAR_MOTIONS];
};

struct kind {
	int race; /* 0 for a model */
	int model; /* -1 for gear */
	const struct race *r;
	u16 look[SLOTS];
	struct piece *piece[SLOTS];
	u32 hidden;
	/* each motion's frames x bones x 10, made when it first plays */
	float *frames[GEAR_MOTIONS];
	u32 weapon[4]; /* the bones whose scaled elements are kept */
	int armed;
	const struct race *battle; /* a player's battle motions, or NULL */
	int battle_read;
	float unrest[16]; /* bone 0's first idle frame, inverted */
	float scale;
	int used;
};

struct gchar {
	u32 id;
	int used, motion;
	int once; /* a motion played once over motion, plus 1; 0 for none */
	float rate; /* times the motion's own speed */
	struct kind *kind;
	float root[16];
	float time, depth;
	u8 seen, was, posed;
	C3D_FVec *rows;
	u32 tint; /* light added, 0xAABBGGRR as a constant colour; 0 none */
	u8 hidden; /* not drawn: ours, seen from our own eyes */
};

struct model {
	u32 number;
	u8 *blob; /* its piece, in linear memory for the GPU */
	u8 *race_blob; /* its race file, which only the CPU reads */
	struct piece piece;
	struct race race;
	struct model *next;
};

static FILE *g_pak, *g_mpak;
static u32 *g_index, g_npieces, *g_mindex, g_nmodels;
static struct model *g_models;
static u32 g_race_files[RACES + 1];
static u32 g_gear[RACES][SLOTS][GROUPS][2];
static struct race g_race[RACES + 1];
/*
 * A player's battle motions (tools/gear3ds.py's BATTLE), by its main
 * hand's battle kind: each race's kinds a main hand model, and each race
 * and kind's file, read when first played
 */
static u8 *g_bkinds[RACES + 1];
static size_t g_nbkinds[RACES + 1];
static struct race *g_battle[RACES + 1][256];
static struct piece *g_pieces;
static struct kind g_kind[KINDS];
static struct gchar g_char[CHARS];
static char g_dir[128];
static DVLB_s *g_dvlb;
static shaderProgram_s g_prog;
static int g_u_proj, g_u_view, g_u_bones, g_open;
static u32 g_tick;

/* the shared textures, by the hash of their texels */
static struct {
	u32 hash;
	C3D_Tex *tex;
} g_tex[1024];
static u32 g_ntex;

static void *read_all(const char *path, size_t *size, int linear)
{
	FILE *f = fopen(path, "rb");
	void *p;
	long n;

	if (!f)
		return NULL;
	fseek(f, 0, SEEK_END);
	n = ftell(f);
	fseek(f, 0, SEEK_SET);
	p = linear ? linearAlloc(n) : malloc(n);
	if (p && fread(p, 1, n, f) != (size_t)n) {
		if (linear)
			linearFree(p);
		else
			free(p);
		p = NULL;
	}
	fclose(f);
	if (size)
		*size = n;
	return p;
}

static u32 track_bytes(const u8 *t, u32 frames)
{
	u32 flags;

	memcpy(&flags, t, 4);
	return 4 + 8 * (flags & EACH_ROTATION ? frames : 1) +
	       12 * (flags & EACH_OFFSET ? frames : 1) +
	       (flags & SCALE_ONE ? 0 : 12 * (flags & EACH_SCALE ? frames : 1));
}

/* frame f of a track as 10 floats: the rotation, the offset, the scale */
static void track_frame(const u8 *t, u32 f, u32 frames, float *out)
{
	const s16 *q;
	u32 flags;
	float len = 0.0f;

	memcpy(&flags, t, 4);
	t += 4;
	q = (const s16 *)t + 4 * (flags & EACH_ROTATION ? f : 0);
	for (int i = 0; i < 4; ++i) {
		out[i] = q[i] * (1.0f / 32767.0f);
		len += out[i] * out[i];
	}
	len = len > 0.0f ? 1.0f / sqrtf(len) : 1.0f;
	for (int i = 0; i < 4; ++i)
		out[i] *= len;
	t += 8 * (flags & EACH_ROTATION ? frames : 1);
	memcpy(out + 4, t + 12 * (flags & EACH_OFFSET ? f : 0), 12);
	t += 12 * (flags & EACH_OFFSET ? frames : 1);
	if (flags & SCALE_ONE)
		out[7] = out[8] = out[9] = 1.0f;
	else
		memcpy(out + 7, t + 12 * (flags & EACH_SCALE ? f : 0), 12);
}

/* a race file's skeleton and motions, from just past its RACE_MAGIC */
static int parse_race(struct race *r, const u8 *p)
{
	memcpy(&r->nbones, p, 4);
	if (r->nbones > MAX_BONES)
		return 0;
	r->parents = (const u32 *)(p + 12);
	r->rest = (const float *)(p + 12 + 4 * r->nbones);
	memcpy(&r->nmotions, p + 4, 4);
	if (r->nmotions > GEAR_MOTIONS)
		r->nmotions = GEAR_MOTIONS;
	p += 12 + 4 * r->nbones + 40 * r->nbones;
	for (u32 m = 0; m < r->nmotions; ++m) {
		struct motion *mo = &r->motion[m];

		memcpy(&mo->frames, p, 4);
		memcpy(&mo->speed, p + 4, 4);
		p += 8;
		for (int l = 0; l < LAYERS; ++l) {
			struct layer *y = &mo->layer[l];

			memcpy(&y->frames, p, 4);
			y->kinds = p + 4;
			p += 4 + ((r->nbones + 3) & ~3u);
			y->bone = calloc(r->nbones, sizeof(*y->bone));
			for (u32 b = 0; b < r->nbones; ++b)
				if (y->kinds[b]) {
					y->bone[b] = p;
					p += track_bytes(p, y->frames);
				}
		}
	}
	return 1;
}

/*
 * A battle file is read by a thread of its own, as the card may be busy
 * with others' reads for a second or more; the main thread parses it
 * once read. Until then its kind fights in its other motions
 * (playable()). A file's state: BATTLE_NONE, then asked, read (its bytes
 * in g_battle_file), then made.
 */
enum { BATTLE_NONE, BATTLE_ASKED, BATTLE_READ, BATTLE_MADE };
static u32 g_battle_state[RACES + 1][256]; /* __atomic */
static u8 *g_battle_file[RACES + 1][256];
static size_t g_battle_size[RACES + 1][256];
static LightEvent g_battle_event;
static Thread g_battle_reader;
static int g_battle_quit; /* __atomic */

static void battle_reader(void *arg)
{
	(void)arg;
	while (!__atomic_load_n(&g_battle_quit, __ATOMIC_ACQUIRE)) {
		LightEvent_Wait(&g_battle_event);
		for (int race = 1; race <= RACES; ++race)
			for (int kind = 0; kind < 256; ++kind) {
				char path[160];

				if (__atomic_load_n(&g_battle_state[race][kind],
						    __ATOMIC_ACQUIRE) !=
				    BATTLE_ASKED)
					continue;
				snprintf(path, sizeof(path),
					 "%s/battle/%d/%d.xr", g_dir, race,
					 kind);
				io_lock();
				g_battle_file[race][kind] = read_all(
					path, &g_battle_size[race][kind], 0);
				io_unlock();
				__atomic_store_n(&g_battle_state[race][kind],
						 BATTLE_READ, __ATOMIC_RELEASE);
			}
	}
}

/* race's battle motions of kind: NULL while they are read, or if none */
static const struct race *load_battle(int race, int kind)
{
	struct race *b;
	u32 state =
		__atomic_load_n(&g_battle_state[race][kind], __ATOMIC_ACQUIRE);

	if (state == BATTLE_MADE)
		return g_battle[race][kind] && g_battle[race][kind]->blob ?
			       g_battle[race][kind] :
			       NULL;
	if (state == BATTLE_NONE && g_battle_reader) {
		__atomic_store_n(&g_battle_state[race][kind], BATTLE_ASKED,
				 __ATOMIC_RELEASE);
		LightEvent_Signal(&g_battle_event);
		return NULL;
	}
	if (state == BATTLE_ASKED)
		return NULL;
	if (state == BATTLE_NONE) {
		char path[160];

		snprintf(path, sizeof(path), "%s/battle/%d/%d.xr", g_dir, race,
			 kind);
		g_battle_file[race][kind] =
			read_all(path, &g_battle_size[race][kind], 0);
	}
	g_battle_state[race][kind] = BATTLE_MADE;
	b = g_battle[race][kind] = calloc(1, sizeof(*b));
	if (!b) {
		free(g_battle_file[race][kind]);
		g_battle_file[race][kind] = NULL;
		return NULL;
	}
	b->blob = g_battle_file[race][kind];
	g_battle_file[race][kind] = NULL;
	if (!b->blob || g_battle_size[race][kind] < 20 ||
	    memcmp(b->blob, RACE_MAGIC, 8) || !parse_race(b, b->blob + 8)) {
		free(b->blob);
		b->blob = NULL;
		return NULL;
	}
	return b;
}

int gear_battle_kind(int race, const u16 look[9])
{
	u32 model = look[6] & 0xfff;

	if (race < 1 || race > RACES || model >= g_nbkinds[race])
		return -1;
	return g_bkinds[race][model];
}

/* a player kind's battle motions, by its main hand: those of no kind */
static const struct race *battle_of(struct kind *k)
{
	u32 model = k->look[6] & 0xfff;

	if (!k->battle_read && k->race >= 1 && k->race <= RACES) {
		int kind = model < g_nbkinds[k->race] ?
				   g_bkinds[k->race][model] :
				   -1;

		k->battle = kind >= 0 ? load_battle(k->race, kind) : NULL;
		/* asked for and not read yet: asked again next time */
		k->battle_read = kind < 0 ||
				 __atomic_load_n(&g_battle_state[k->race][kind],
						 __ATOMIC_ACQUIRE) ==
					 BATTLE_MADE;
	}
	return k->battle;
}

static int load_race(int race)
{
	struct race *r = &g_race[race];
	char path[160];
	size_t size = 0;

	if (r->blob)
		return 1;
	snprintf(path, sizeof(path), "%s/race/%d.xr", g_dir, race);
	r->blob = read_all(path, &size, 0);
	if (!r->blob || size < 20 || memcmp(r->blob, RACE_MAGIC, 8)) {
		free(r->blob);
		r->blob = NULL;
		return 0;
	}
	snprintf(path, sizeof(path), "%s/battle/%d.xk", g_dir, race);
	g_bkinds[race] = read_all(path, &g_nbkinds[race], 0);
	return parse_race(r, r->blob + 8);
}

/* a texture's place in g_tex, plus one; 0 when it could not be made */
static u16 texture(const struct gear_tex *t, const u8 *data)
{
	GPU_TEXCOLOR fmt = t->format ? GPU_RGBA4 : GPU_RGB565;
	C3D_Tex *tex;
	u32 room;
	bool ok;

	u32 at = g_ntex;

	for (u32 i = 0; i < g_ntex; ++i) {
		if (g_tex[i].tex && g_tex[i].hash == t->hash)
			return (u16)(i + 1);
		if (!g_tex[i].tex && at == g_ntex)
			at = i;
	}
	if (at == ARRAY_SIZE(g_tex))
		return 0;
	tex = calloc(1, sizeof(*tex));
	ok = t->levels > 1 ? C3D_TexInitMipmap(tex, t->width, t->height, fmt) :
			     C3D_TexInit(tex, t->width, t->height, fmt);
	if (!ok) {
		free(tex);
		return 0;
	}
	room = C3D_TexCalcTotalSize(tex->size, tex->maxLevel);
	memcpy(tex->data, data + t->offset, t->bytes < room ? t->bytes : room);
	C3D_TexFlush(tex);
	C3D_TexSetFilter(tex, GPU_LINEAR, GPU_LINEAR);
	if (t->levels > 1)
		C3D_TexSetFilterMipmap(tex, GPU_LINEAR);
	C3D_TexSetWrap(tex, GPU_REPEAT, GPU_REPEAT);
	g_tex[at].hash = t->hash;
	g_tex[at].tex = tex;
	if (at == g_ntex)
		++g_ntex;
	return (u16)(at + 1);
}

/* a piece's parts, from its "XG3P0001" */
static int parse_piece(struct piece *p, const u8 *blob)
{
	const struct gear_tex *tt;
	u32 tex_start, geo;

	if (memcmp(blob, "XG3P0001", 8))
		return 0;
	memcpy(&p->hides, blob + 8, 4);
	memcpy(p->bones, blob + 12, 16);
	memcpy(&p->ntex, blob + 28, 4);
	memcpy(p->count, blob + 32, 12);
	memcpy(&tex_start, blob + 44, 4);
	memcpy(&geo, blob + 48, 4);
	p->geo = blob + geo;
	tt = (const struct gear_tex *)(blob + 56);
	p->batch = (const struct gear_batch *)(tt + p->ntex);
	for (u32 i = 0; i < p->ntex && i < PIECE_TEXTURES; ++i)
		p->tex[i] = texture(&tt[i], blob + tex_start);
	return 1;
}

/* a pak's entry for number (its index: number, where, bytes), or NULL */
static const u32 *find(const u32 *index, u32 n, u32 number)
{
	u32 lo = 0, hi = n;

	while (lo < hi) {
		u32 mid = (lo + hi) / 2;

		if (index[3 * mid] < number)
			lo = mid + 1;
		else
			hi = mid;
	}
	return lo < n && index[3 * lo] == number ? index + 3 * lo : NULL;
}

/* n bytes from offset at of a file, in linear memory or the heap, or NULL */
static u8 *read_at(FILE *f, u32 at, u32 n, int linear)
{
	u8 *blob = linear ? linearAlloc(n) : malloc(n);

	if (blob && (fseek(f, at, SEEK_SET) || fread(blob, 1, n, f) != n)) {
		if (linear)
			linearFree(blob);
		else
			free(blob);
		blob = NULL;
	}
	return blob;
}

/*
 * A piece's n bytes, read into the heap, parsed into p. Its texels are
 * copied into textures of their own, so linear memory keeps only its
 * head and its geometry, the geometry where the texels began. The blob
 * kept, or NULL. The caller frees blob.
 */
static u8 *split_piece(const u8 *blob, u32 n, struct piece *p)
{
	u32 tex_start, geo, geo_bytes;
	u8 *keep;

	if (n < 56)
		return NULL;
	memcpy(&tex_start, blob + 44, 4);
	memcpy(&geo, blob + 48, 4);
	memcpy(&geo_bytes, blob + 52, 4);
	if (tex_start > geo || geo > n || geo_bytes > n - geo ||
	    !parse_piece(p, blob))
		return NULL;
	keep = linearAlloc(tex_start + geo_bytes);
	if (!keep)
		return NULL;
	memcpy(keep, blob, tex_start);
	memcpy(keep + tex_start, blob + geo, geo_bytes);
	p->geo = keep + tex_start;
	p->batch = (const struct gear_batch *)(keep +
					       ((const u8 *)p->batch - blob));
	return keep;
}

/* the n bytes of a piece at offset at, as split_piece() keeps them */
static u8 *read_piece(FILE *f, u32 at, u32 n, struct piece *p)
{
	u8 *heap = n >= 56 ? read_at(f, at, n, 0) : NULL, *keep;

	if (!heap) {
		/* no room in the heap: the whole piece in linear memory */
		keep = n >= 56 ? read_at(f, at, n, 1) : NULL;
		if (keep && !parse_piece(p, keep)) {
			linearFree(keep);
			keep = NULL;
		}
		return keep;
	}
	keep = split_piece(heap, n, p);
	free(heap);
	return keep;
}

/* the frames' lists a race file's layers were given (parse_race) */
static void free_layers(struct race *r)
{
	for (u32 m = 0; m < r->nmotions; ++m)
		for (int l = 0; l < LAYERS; ++l) {
			free(r->motion[m].layer[l].bone);
			r->motion[m].layer[l].bone = NULL;
		}
}

/* a gear file's piece, read the first time it is needed */
static struct piece *load_piece(u32 number)
{
	struct piece *p;

	for (p = g_pieces; p; p = p->next)
		if (p->number == number)
			return p;
	const u32 *e = find(g_index, g_npieces, number);

	p = calloc(1, sizeof(*p));
	p->blob = e ? read_piece(g_pak, e[1], e[2], p) : NULL;
	if (!p->blob) {
		free(p);
		return NULL;
	}
	p->number = number;
	p->next = g_pieces;
	g_pieces = p;
	return p;
}

/*
 * A model's entry in model.pak: its head ("XM3M0001", where its piece and
 * race file are), its piece parsed into linear memory and its race file
 * into the heap. 1, or 0 with what was read left in m to free.
 */
static int read_model(struct model *m, const u32 *e)
{
	u32 head[4];
	u8 *top = e && e[2] >= 8 + sizeof(head) ?
			  read_at(g_mpak, e[1], 8 + sizeof(head), 0) :
			  NULL;
	int ok = top && !memcmp(top, "XM3M0001", 8);

	if (ok)
		memcpy(head, top + 8, sizeof(head));
	free(top);
	if (!ok || head[0] + head[1] > e[2] || head[2] + head[3] > e[2] ||
	    head[3] < 20)
		return 0;
	m->blob = read_piece(g_mpak, e[1] + head[0], head[1], &m->piece);
	m->race_blob = read_at(g_mpak, e[1] + head[2], head[3], 0);
	return m->blob && m->race_blob;
}

/*
 * An NPC's or a monster's model (tools/model3ds.py), read the first time
 * it is needed: one piece, and a race file of its own
 */
static struct model *load_model(u32 number)
{
	struct model *m;

	for (m = g_models; m; m = m->next)
		if (m->number == number)
			return m;
	if (!g_mpak)
		return NULL;
	m = calloc(1, sizeof(*m));
	if (!read_model(m, find(g_mindex, g_nmodels, number)) ||
	    memcmp(m->race_blob, RACE_MAGIC, 8) ||
	    !parse_race(&m->race, m->race_blob + 8)) {
		if (m->blob)
			linearFree(m->blob);
		free(m->race_blob);
		free(m);
		return NULL;
	}
	m->number = number;
	m->next = g_models;
	g_models = m;
	return m;
}

/* a race's model in a slot as a gear file (tools/xifiles.py) */
static u32 gear_file(int race, int slot, u32 model)
{
	for (int g = 0; g < GROUPS; ++g) {
		u32 first = g_gear[race - 1][slot][g][0];
		u32 count = g_gear[race - 1][slot][g][1];

		if (model < count)
			return first ? first + model : 0;
		model -= count;
	}
	return 0;
}

/* bone 0's first frame as a D3D row-major matrix, inverted (rigid) */
static void unrest_of(float *m, const float *f)
{
	float x = f[0], y = f[1], z = f[2], w = f[3], r[9];

	r[0] = 1 - 2 * (y * y + z * z);
	r[1] = 2 * (x * y + z * w);
	r[2] = 2 * (x * z - y * w);
	r[3] = 2 * (x * y - z * w);
	r[4] = 1 - 2 * (x * x + z * z);
	r[5] = 2 * (y * z + x * w);
	r[6] = 2 * (x * z + y * w);
	r[7] = 2 * (y * z - x * w);
	r[8] = 1 - 2 * (x * x + y * y);
	memset(m, 0, 16 * sizeof(float));
	for (int i = 0; i < 3; ++i)
		for (int j = 0; j < 3; ++j)
			m[4 * i + j] = r[3 * j + i];
	for (int j = 0; j < 3; ++j)
		m[12 + j] = -(f[4] * m[j] + f[5] * m[4 + j] + f[6] * m[8 + j]);
	m[15] = 1.0f;
}

static void mat_mul(float *out, const float *a, const float *b)
{
	float r[16];

	for (int i = 0; i < 4; ++i)
		for (int j = 0; j < 4; ++j)
			r[4 * i + j] = a[4 * i] * b[j] +
				       a[4 * i + 1] * b[4 + j] +
				       a[4 * i + 2] * b[8 + j] +
				       a[4 * i + 3] * b[12 + j];
	memcpy(out, r, sizeof(r));
}

/* a motion's frames for a kind: each bone from the last layer moving it */
static float *compose(const struct race *r, const struct motion *mo,
		      const u32 weapon[4], int armed)
{
	const int order[3] = { 0, 1, armed ? 2 : 3 };
	float *frames = malloc(mo->frames * r->nbones * 10 * sizeof(float));

	if (!frames)
		return NULL;
	for (u32 b = 0; b < r->nbones; ++b) {
		const struct layer *from = NULL;

		for (int i = 0; i < 3; ++i) {
			const struct layer *y = &mo->layer[order[i]];
			int kind = y->kinds[b];

			if (kind == 1 ||
			    (kind == 2 && (weapon[b / 32] >> (b % 32)) & 1))
				from = y;
		}
		for (u32 f = 0; f < mo->frames; ++f) {
			float *to = frames + 10 * (f * r->nbones + b);
			u32 ff = from && f >= from->frames ? from->frames - 1 :
							     f;

			if (from)
				track_frame(from->bone[b], ff, from->frames,
					    to);
			else
				memcpy(to, r->rest + 10 * b,
				       10 * sizeof(float));
		}
	}
	return frames;
}

/*
 * A kind's motion: a model's from its race file, a player's battle
 * motions from its battle file; NULL when it has none
 */
/* each motion's place in a player's battle file, plus one; 0 if not */
static const u8 g_in_battle[GEAR_MOTIONS] = {
	[GEAR_BATTLE] = 1,     [GEAR_ATTACK] = 2, [GEAR_ATTACK2] = 3,
	[GEAR_ATTACK3] = 4,    [GEAR_DRAW] = 5,	  [GEAR_SHEATHE] = 6,
	[GEAR_BATTLE_RUN] = 7,
};

static const struct motion *motion_of(struct kind *k, int m)
{
	const struct race *r = k->r;

	if (m < 0 || m >= GEAR_MOTIONS)
		return NULL;
	if (k->race && g_in_battle[m]) {
		r = battle_of(k);
		m = g_in_battle[m] - 1;
		if (!r)
			return NULL;
	}
	if (m < 0 || m >= (int)r->nmotions || !r->motion[m].frames)
		return NULL;
	return &r->motion[m];
}

/*
 * A motion's frames, made the first time; NULL when the kind has none.
 * A player's battle motions have one last layer, the weapon's.
 */
static const float *frames_of(struct kind *k, int m)
{
	const struct motion *mo = motion_of(k, m);

	if (!mo)
		return NULL;
	if (!k->frames[m])
		k->frames[m] = compose(k->r, mo, k->weapon,
				       k->armed || (k->race && g_in_battle[m]));
	return k->frames[m];
}

/*
 * The motion a kind plays for m: m, or the one that stands in for it,
 * or -1 for a motion played once that has none
 */
static int playable(struct kind *k, int m)
{
	static const s8 instead[GEAR_MOTIONS] = {
		[GEAR_ATTACK] = -1,
		[GEAR_ATTACK2] = GEAR_ATTACK,
		[GEAR_ATTACK3] = GEAR_ATTACK,
		[GEAR_HIT] = -1,
		[GEAR_DIE] = -1,
		[GEAR_DRAW] = -1,
		[GEAR_SHEATHE] = -1,
		[GEAR_BATTLE_RUN] = GEAR_RUN,
		[GEAR_CAST_START] = -1,
		[GEAR_CAST] = GEAR_BATTLE,
		[GEAR_CAST_END] = -1,
		[GEAR_REST_START] = -1,
		[GEAR_REST] = GEAR_IDLE,
		[GEAR_REST_END] = -1,
		/* a race file from before logging out had its own */
		[GEAR_LOGOUT_START] = GEAR_REST_START,
		[GEAR_LOGOUT] = GEAR_REST,
		[GEAR_LOGOUT_END] = GEAR_REST_END,
		[GEAR_SYNTH_START] = -1,
		[GEAR_SYNTH] = GEAR_IDLE,
		[GEAR_FISH] = GEAR_IDLE,
	};

	while (m > GEAR_IDLE && !frames_of(k, m))
		m = instead[m];
	return m;
}

static struct kind *free_kind(void)
{
	for (int i = 0; i < KINDS; ++i)
		if (!g_kind[i].used) {
			memset(&g_kind[i], 0, sizeof(g_kind[i]));
			return &g_kind[i];
		}
	return NULL;
}

/*
 * The linear memory a new kind of character leaves free; the zone's
 * cells stream in what is left, and would be dropped where they show
 * (zone_main.c's make_room). Past it, what no one shows is freed, then
 * the characters farther from g_focus than the new one are let go.
 */
#define KIND_FLOOR (10u << 20)
/* frames the GPU may still be drawing a piece in after it is let go */
#define GPU_FRAMES 3
/* so two as near as each other do not take each other's place */
#define NEARER 2.0f

static float g_focus[3];
static int g_swept = 1; /* nothing let go since the last sweep */

static int kind_in_use(const struct kind *k)
{
	for (int i = 0; i < CHARS; ++i)
		if (g_char[i].used && g_char[i].kind == k)
			return 1;
	return 0;
}

static int piece_in_use(const struct piece *p)
{
	for (int i = 0; i < KINDS; ++i)
		for (int s = 0; g_kind[i].used && s < SLOTS; ++s)
			if (g_kind[i].piece[s] == p)
				return 1;
	return 0;
}

/* 1 to keep p, which no kind uses: the GPU may draw it yet */
static int still_drawn(const struct piece *p, int *left)
{
	if (p->drawn + GPU_FRAMES <= g_tick)
		return 0;
	*left = 1;
	return 1;
}

static int tex_in_use(u16 t)
{
	for (const struct piece *p = g_pieces; p; p = p->next)
		for (u32 i = 0; i < p->ntex && i < PIECE_TEXTURES; ++i)
			if (p->tex[i] == t)
				return 1;
	for (const struct model *m = g_models; m; m = m->next)
		for (u32 i = 0; i < m->piece.ntex && i < PIECE_TEXTURES; ++i)
			if (m->piece.tex[i] == t)
				return 1;
	return 0;
}

/* the kinds no character shows, and what only they used, freed */
static void sweep(void)
{
	int left = 0;

	if (g_swept)
		return;
	for (int i = 0; i < KINDS; ++i) {
		struct kind *k = &g_kind[i];

		if (!k->used || kind_in_use(k))
			continue;
		for (int m = 0; m < GEAR_MOTIONS; ++m)
			free(k->frames[m]);
		memset(k, 0, sizeof(*k));
	}
	for (struct piece **at = &g_pieces; *at;) {
		struct piece *p = *at;

		if (piece_in_use(p) || still_drawn(p, &left)) {
			at = &p->next;
			continue;
		}
		*at = p->next;
		linearFree(p->blob);
		free(p);
	}
	for (struct model **at = &g_models; *at;) {
		struct model *m = *at;

		if (piece_in_use(&m->piece) || still_drawn(&m->piece, &left)) {
			at = &m->next;
			continue;
		}
		*at = m->next;
		free_layers(&m->race);
		linearFree(m->blob);
		free(m->race_blob);
		free(m);
	}
	for (u32 i = 0; i < g_ntex; ++i)
		if (g_tex[i].tex && !tex_in_use((u16)(i + 1))) {
			C3D_TexDelete(g_tex[i].tex);
			free(g_tex[i].tex);
			g_tex[i].tex = NULL;
		}
	/* pieces the GPU had then: swept again later */
	g_swept = !left;
}

static float far_from_focus(const float *at)
{
	float dx = at[0] - g_focus[0], dz = at[2] - g_focus[2];

	return dx * dx + dz * dz;
}

/* room for a new kind, for a character standing where at says, or 0 */
static int room_for_kind(const float *at)
{
	float d = far_from_focus(at);

	sweep();
	while (linearSpaceFree() < KIND_FLOOR) {
		struct gchar *far = NULL;
		float most = (sqrtf(d) + NEARER) * (sqrtf(d) + NEARER);

		for (int i = 0; i < CHARS; ++i) {
			float e;

			if (!g_char[i].used)
				continue;
			e = far_from_focus(g_char[i].root + 12);
			if (e > most) {
				most = e;
				far = &g_char[i];
			}
		}
		if (!far)
			return 0;
		far->used = 0;
		g_swept = 0;
		sweep();
	}
	return 1;
}

void gear_focus(const float at[3])
{
	memcpy(g_focus, at, sizeof(g_focus));
}

static struct kind *make_kind(int race, const u16 look[SLOTS], const float *at)
{
	struct kind *k = NULL;
	struct race *r;
	u32 weapon[4] = { 0 };
	int armed = (look[6] & 0xfff) != 0;

	for (int i = 0; i < KINDS; ++i)
		if (g_kind[i].used && g_kind[i].race == race &&
		    !memcmp(g_kind[i].look, look, sizeof(g_kind[i].look)))
			return &g_kind[i];
	if (!room_for_kind(at) || race < 1 || race > RACES || !load_race(race))
		return NULL;
	k = free_kind();
	if (!k)
		return NULL;
	r = &g_race[race];
	k->race = race;
	k->model = -1;
	k->r = r;
	memcpy(k->look, look, sizeof(k->look));
	k->armed = armed;
	for (int slot = 0; slot < SLOTS; ++slot) {
		u32 model = look[slot] & 0xfff, number;

		/* an empty hand draws nothing */
		if (slot >= 6 && !model)
			continue;
		number = gear_file(race, slot, model);
		k->piece[slot] = number ? load_piece(number) : NULL;
		if (!k->piece[slot])
			continue;
		/*
		 * a weapon hung from bone 0 alone is a placeholder of three
		 * vertices, which the game does not show: left out
		 */
		if (slot >= 6 && k->piece[slot]->bones[0] == 1 &&
		    !k->piece[slot]->bones[1] && !k->piece[slot]->bones[2] &&
		    !k->piece[slot]->bones[3]) {
			k->piece[slot] = NULL;
			continue;
		}
		k->hidden |= k->piece[slot]->hides;
		if (slot >= 6)
			for (int i = 0; i < 4; ++i)
				weapon[i] |= k->piece[slot]->bones[i];
	}
	/*
	 * a weapon's bones and their parents: a Mithra's main hand hangs from
	 * bone 84, which its parent 83's scaled element places
	 */
	for (u32 b = r->nbones; b-- > 1;)
		if ((weapon[b / 32] >> (b % 32)) & 1) {
			u32 p = r->parents[b];

			weapon[p / 32] |= 1u << (p % 32);
		}
	memcpy(k->weapon, weapon, sizeof(weapon));
	if (!frames_of(k, GEAR_IDLE))
		return NULL;
	unrest_of(k->unrest, k->frames[GEAR_IDLE]);
	k->scale = race == 8 ? GALKA_SCALE : 1.0f;
	k->used = 1;
	return k;
}

/*
 * A model's kind. Its motions keep every element, the scaled ones too: a
 * monster's are its own, where a player's belong to its weapons.
 */
static struct kind *model_kind(int model, const float *at)
{
	struct model *m;
	struct kind *k;

	for (int i = 0; i < KINDS; ++i)
		if (g_kind[i].used && g_kind[i].model == model)
			return &g_kind[i];
	if (!room_for_kind(at))
		return NULL;
	m = load_model((u32)model);
	k = m ? free_kind() : NULL;
	if (!k)
		return NULL;
	k->model = model;
	k->r = &m->race;
	k->piece[0] = &m->piece;
	memset(k->weapon, 0xff, sizeof(k->weapon));
	if (!frames_of(k, GEAR_IDLE))
		return NULL;
	unrest_of(k->unrest, k->frames[GEAR_IDLE]);
	k->scale = 1.0f;
	k->used = 1;
	return k;
}

int gear_open(const char *dir)
{
	char path[160];
	u8 *t, head[16];
	size_t size = 0, n;
	u32 *bin;

	snprintf(g_dir, sizeof(g_dir), "%s", dir);
	if (!g_battle_reader) {
		s32 prio = 0x30;

		LightEvent_Init(&g_battle_event, RESET_ONESHOT);
		svcGetThreadPriority(&prio, CUR_THREAD_HANDLE);
		/*
		 * on the New 3DS's third core, else above the main thread on
		 * its own: it mostly waits on the card
		 */
		g_battle_reader = threadCreate(battle_reader, NULL, 32 * 1024,
					       prio - 1, 2, false);
		if (!g_battle_reader)
			g_battle_reader = threadCreate(battle_reader, NULL,
						       32 * 1024, prio - 1, -2,
						       false);
	}
	snprintf(path, sizeof(path), "%s/tables.bin", dir);
	t = read_all(path, &size, 0);
	n = 8 + 4 * (RACES + 1) + sizeof(g_gear);
	if (!t || size != n || memcmp(t, "XT3T0001", 8)) {
		free(t);
		return 0;
	}
	memcpy(g_race_files, t + 8, sizeof(g_race_files));
	memcpy(g_gear, t + 8 + sizeof(g_race_files), sizeof(g_gear));
	free(t);
	snprintf(path, sizeof(path), "%s/gear.pak", dir);
	g_pak = fopen(path, "rb");
	if (!g_pak || fread(head, 1, 16, g_pak) != 16 ||
	    memcmp(head, "XGPK0001", 8))
		return 0;
	memcpy(&g_npieces, head + 8, 4);
	g_index = malloc(12 * (size_t)g_npieces);
	if (!g_index || fread(g_index, 12, g_npieces, g_pak) != g_npieces)
		return 0;
	/* the models are there when tools/model3ds.py has made them */
	snprintf(path, sizeof(path), "%s/model.pak", dir);
	g_mpak = fopen(path, "rb");
	if (g_mpak && fread(head, 1, 16, g_mpak) == 16 &&
	    !memcmp(head, "XMPK0001", 8)) {
		memcpy(&g_nmodels, head + 8, 4);
		g_mindex = malloc(12 * (size_t)g_nmodels);
		if (!g_mindex ||
		    fread(g_mindex, 12, g_nmodels, g_mpak) != g_nmodels)
			g_nmodels = 0;
	}
	bin = read_all("romfs:/chars.shbin", &size, 0);
	if (!bin)
		return 0;
	g_dvlb = DVLB_ParseFile(bin, size);
	shaderProgramInit(&g_prog);
	shaderProgramSetVsh(&g_prog, &g_dvlb->DVLE[0]);
	g_u_proj = shaderInstanceGetUniformLocation(g_prog.vertexShader,
						    "projection");
	g_u_view = shaderInstanceGetUniformLocation(g_prog.vertexShader,
						    "modelView");
	g_u_bones =
		shaderInstanceGetUniformLocation(g_prog.vertexShader, "bones");
	printf("gear: %lu pieces, %lu models\n", g_npieces, g_nmodels);
	g_open = 1;
	return 1;
}

/* bone 0's world matrix: at the place, turned pi/2 - yaw (char3ds.py) */
static void standing(float *m, const float at[3], float yaw, float scale)
{
	float a = 1.5707963f - yaw, c = cosf(a) * scale, s = sinf(a) * scale;

	memset(m, 0, 16 * sizeof(float));
	m[0] = c;
	m[2] = s;
	m[5] = scale;
	m[8] = -s;
	m[10] = c;
	m[12] = at[0];
	m[13] = at[1];
	m[14] = at[2];
	m[15] = 1.0f;
}

/* id's character, or a free one for it; NULL when there is none */
static struct gchar *char_of(u32 id)
{
	struct gchar *free_slot = NULL;

	for (int i = 0; i < CHARS; ++i) {
		if (g_char[i].used && g_char[i].id == id)
			return &g_char[i];
		if (!g_char[i].used && !free_slot)
			free_slot = &g_char[i];
	}
	if (free_slot) {
		free(free_slot->rows);
		memset(free_slot, 0, sizeof(*free_slot));
		free_slot->id = id;
	}
	return free_slot;
}

static int place(struct gchar *c, struct kind *k, const float at[3], float yaw,
		 int motion, float rate)
{
	float w[16];

	if (!k)
		return 0;
	if (c->kind != k) {
		c->kind = k;
		free(c->rows);
		c->rows = malloc(3 * k->r->nbones * sizeof(C3D_FVec));
		c->time = (float)(c->id % 97) * 0.618034f;
		c->posed = 0;
		c->once = 0;
	}
	/* a new motion starts from its first frame, after one played once */
	if (motion < 0 || motion >= GEAR_MOTIONS)
		motion = GEAR_IDLE;
	motion = playable(k, motion);
	if (motion < 0)
		motion = GEAR_IDLE;
	if (motion != c->motion) {
		c->motion = motion;
		if (!c->once)
			c->time = 0.0f;
	}
	c->rate = rate > 0.0f ? rate : 1.0f;
	standing(w, at, yaw, k->scale);
	mat_mul(c->root, k->unrest, w);
	c->used = 1;
	return 1;
}

int gear_set(u32 id, int race, const u16 look[9], const float at[3], float yaw,
	     int motion, float rate)
{
	struct gchar *c = g_open ? char_of(id) : NULL;
	struct kind *k;

	if (!c)
		return 0;
	k = c->kind;
	if (!k || k->race != race || memcmp(k->look, look, sizeof(k->look)))
		k = make_kind(race, look, at);
	return place(c, k, at, yaw, motion, rate);
}

int gear_set_model(u32 id, int model, const float at[3], float yaw, int motion,
		   float rate)
{
	struct gchar *c = g_open ? char_of(id) : NULL;
	struct kind *k;

	if (!c)
		return 0;
	k = c->kind;
	if (!k || k->model != model)
		k = model_kind(model, at);
	return place(c, k, at, yaw, motion, rate);
}

float gear_top(u32 id)
{
	float top = 0.0f;

	for (int i = 0; i < CHARS; ++i) {
		const struct gchar *c = &g_char[i];

		if (!c->used || c->id != id || !c->kind || !c->rows ||
		    !c->posed)
			continue;
		for (u32 k = 0; k < c->kind->r->nbones; ++k) {
			float h = c->rows[3 * k + 1].w - c->root[13];

			if (fabsf(h) > fabsf(top))
				top = h;
		}
		break;
	}
	return top;
}

void gear_tint(u32 id, u32 rgb, float amount)
{
	u8 k = (u8)(fminf(1.0f, fmaxf(0.0f, amount)) * 255.0f);
	u32 r = ((rgb >> 16) & 0xFF) * k / 255,
	    g = ((rgb >> 8) & 0xFF) * k / 255;
	u32 b = (rgb & 0xFF) * k / 255;

	for (int i = 0; i < CHARS; ++i)
		if (g_char[i].used && g_char[i].id == id)
			g_char[i].tint =
				k ? 0xFF000000u | b << 16 | g << 8 | r : 0;
}

int gear_play(u32 id, int motion)
{
	for (int i = 0; i < CHARS; ++i) {
		struct gchar *c = &g_char[i];

		if (!c->used || c->id != id || !c->kind)
			continue;
		if (motion < 0 || motion >= GEAR_MOTIONS)
			return 0;
		motion = playable(c->kind, motion);
		if (motion < 0)
			return 0;
		c->once = motion + 1;
		c->time = 0.0f;
		return 1;
	}
	return 0;
}

void gear_hide(u32 id, int hidden)
{
	for (int i = 0; i < CHARS; ++i)
		if (g_char[i].used && g_char[i].id == id)
			g_char[i].hidden = (u8)hidden;
}

int gear_busy(u32 id)
{
	for (int i = 0; i < CHARS; ++i)
		if (g_char[i].used && g_char[i].id == id)
			return g_char[i].once != 0;
	return 0;
}

void gear_clear(void)
{
	for (int i = 0; i < CHARS; ++i) {
		free(g_char[i].rows);
		memset(&g_char[i], 0, sizeof(g_char[i]));
	}
	for (int i = 0; i < KINDS; ++i) {
		for (int m = 0; m < GEAR_MOTIONS; ++m)
			free(g_kind[i].frames[m]);
		memset(&g_kind[i], 0, sizeof(g_kind[i]));
	}
	while (g_models) {
		struct model *m = g_models;

		g_models = m->next;
		free_layers(&m->race);
		linearFree(m->blob);
		free(m->race_blob);
		free(m);
	}
	while (g_pieces) {
		struct piece *p = g_pieces;

		g_pieces = p->next;
		linearFree(p->blob);
		free(p);
	}
	for (u32 i = 0; i < g_ntex; ++i) {
		if (g_tex[i].tex)
			C3D_TexDelete(g_tex[i].tex);
		free(g_tex[i].tex);
		g_tex[i].tex = NULL;
	}
	g_ntex = 0;
}

void gear_remove(u32 id)
{
	for (int i = 0; i < CHARS; ++i)
		if (g_char[i].used && g_char[i].id == id) {
			g_char[i].used = 0;
			g_swept = 0;
		}
}

void gear_counts(u32 *characters, u32 *kinds)
{
	*characters = *kinds = 0;
	for (int i = 0; i < CHARS; ++i)
		*characters += g_char[i].used;
	for (int i = 0; i < KINDS; ++i)
		*kinds += g_kind[i].used;
}

/* as anim.c's local_of: a bone's local transform as 3 rows of 4 */
static void local_of(float *l, const float *f0, const float *f1, float a)
{
	float q[4], t[3], s[3], x, y, z, w;

	if (f1) {
		float n = 0.0f, dot = 0.0f;

		for (int i = 0; i < 4; ++i)
			dot += f0[i] * f1[i];
		for (int i = 0; i < 4; ++i) {
			q[i] = f0[i] +
			       a * ((dot < 0.0f ? -f1[i] : f1[i]) - f0[i]);
			n += q[i] * q[i];
		}
		n = n > 0.0f ? 1.0f / sqrtf(n) : 1.0f;
		for (int i = 0; i < 4; ++i)
			q[i] *= n;
		for (int i = 0; i < 3; ++i) {
			t[i] = f0[4 + i] + a * (f1[4 + i] - f0[4 + i]);
			s[i] = f0[7 + i] + a * (f1[7 + i] - f0[7 + i]);
		}
	} else {
		memcpy(q, f0, sizeof(q));
		memcpy(t, f0 + 4, sizeof(t));
		memcpy(s, f0 + 7, sizeof(s));
	}
	x = q[0];
	y = q[1];
	z = q[2];
	w = q[3];
	l[0] = (1 - 2 * (y * y + z * z)) * s[0];
	l[1] = 2 * (x * y - z * w) * s[1];
	l[2] = 2 * (x * z + y * w) * s[2];
	l[3] = t[0];
	l[4] = 2 * (x * y + z * w) * s[0];
	l[5] = (1 - 2 * (x * x + z * z)) * s[1];
	l[6] = 2 * (y * z - x * w) * s[2];
	l[7] = t[1];
	l[8] = 2 * (x * z - y * w) * s[0];
	l[9] = 2 * (y * z + x * w) * s[1];
	l[10] = (1 - 2 * (x * x + y * y)) * s[2];
	l[11] = t[2];
}

static void pose(struct gchar *c, int blend)
{
	const struct race *r = c->kind->r;
	int m = c->once ? c->once - 1 : c->motion;
	const struct motion *mo = motion_of(c->kind, m);
	const float *frames = c->kind->frames[m];
	u32 nb = r->nbones, f0 = (u32)c->time, f1 = (f0 + 1) % mo->frames;
	float a = c->time - (float)f0, l[12];
	C3D_FVec root[3];

	if (!blend && a >= 0.5f)
		f0 = f1;
	for (int i = 0; i < 3; ++i)
		root[i] = FVec4_New(c->root[i], c->root[4 + i], c->root[8 + i],
				    c->root[12 + i]);
	for (u32 k = 0; k < nb; ++k) {
		const C3D_FVec *p = k ? c->rows + 3 * r->parents[k] : root;

		local_of(l, frames + 10 * (f0 * nb + k),
			 blend ? frames + 10 * (f1 * nb + k) : NULL, a);
		for (int i = 0; i < 3; ++i)
			c->rows[3 * k + i] = FVec4_New(
				p[i].x * l[0] + p[i].y * l[4] + p[i].z * l[8],
				p[i].x * l[1] + p[i].y * l[5] + p[i].z * l[9],
				p[i].x * l[2] + p[i].y * l[6] + p[i].z * l[10],
				p[i].x * l[3] + p[i].y * l[7] + p[i].z * l[11] +
					p[i].w);
	}
}

static int in_view(const C3D_Mtx *pv, const struct gchar *c, float *w)
{
	C3D_FVec p = Mtx_MultiplyFVec4(pv, FVec4_New(c->root[12], c->root[13],
						     c->root[14], 1.0f));

	*w = p.w;
	if (p.w <= -REACH || p.w >= FAR || fabsf(p.x) >= p.w + REACH ||
	    fabsf(p.y) >= p.w + REACH)
		return OUT;
	if (p.w <= AFAR)
		return NEAR;
	return p.w > AFARTHER ? NEAR + 2 : NEAR + 1;
}

static int by_depth(const void *a, const void *b)
{
	float d = *(const float *)a - *(const float *)b;

	return (d > 0.0f) - (d < 0.0f);
}

/*
 * the characters past the nearest MAX_DRAWN in view are left out, and
 * those past the nearest FULL_MOST drawn as farther ones
 */
static void keep_nearest(void)
{
	static float w[CHARS];
	u32 n = 0;

	for (int i = 0; i < CHARS; ++i)
		if (g_char[i].used && g_char[i].seen != OUT)
			w[n++] = g_char[i].depth;
	if (n <= FULL_MOST)
		return;
	qsort(w, n, sizeof(*w), by_depth);
	for (int i = 0; i < CHARS; ++i) {
		struct gchar *c = &g_char[i];

		if (!c->used || c->seen == OUT)
			continue;
		if (n > MAX_DRAWN && c->depth > w[MAX_DRAWN - 1])
			c->seen = OUT;
		else if (c->seen == NEAR && c->depth > w[FULL_MOST - 1])
			c->seen = NEAR + 1;
	}
}

/*
 * motions held at their first frame, not played: casting, which the PC
 * client holds steady from where its start (GEAR_CAST_START) leaves off
 */
static const u8 g_held[GEAR_MOTIONS] = {
	[GEAR_CAST] = 1,
};

void gear_pose(const C3D_Mtx *proj, const C3D_Mtx *view, float dt)
{
	C3D_Mtx pv;

	if (!g_open)
		return;
	Mtx_Multiply(&pv, proj, view);
	++g_tick;
	for (int i = 0; i < CHARS; ++i) {
		struct gchar *c = &g_char[i];
		const struct motion *mo;
		float t;

		if (!c->used)
			continue;
		mo = motion_of(c->kind, c->once ? c->once - 1 : c->motion);
		c->was = c->seen;
		t = c->time + dt * mo->speed * c->rate * TICKS;
		/* a motion played once gives way to the other at its end */
		if (c->once && t >= (float)(mo->frames - 1)) {
			c->once = 0;
			c->time = 0.0f;
		} else if (!c->once && g_held[c->motion]) {
			c->time = 0.0f;
		} else {
			c->time = fmodf(t, (float)mo->frames);
		}
		c->seen = c->hidden ? OUT : in_view(&pv, c, &c->depth);
	}
	keep_nearest();
	for (int i = 0; i < CHARS; ++i) {
		struct gchar *c = &g_char[i];

		if (!c->used || c->seen == OUT)
			continue;
		/* far away: every second frame, half of them each frame */
		if (c->seen > NEAR && c->was != OUT && c->posed &&
		    (i + g_tick) & 1)
			continue;
		pose(c, c->seen == NEAR);
		c->posed = 1;
	}
}

static int g_textured = -1;
static const C3D_Tex *g_bound;

static void set_combiner(int textured)
{
	C3D_TexEnv *env;

	if (textured == g_textured)
		return;
	g_textured = textured;
	env = C3D_GetTexEnv(0);
	C3D_TexEnvInit(env);
	C3D_TexEnvSrc(env, C3D_Both,
		      textured ? GPU_TEXTURE0 : GPU_PRIMARY_COLOR, 0, 0);
	C3D_TexEnvFunc(env, C3D_Both, GPU_REPLACE);
}

/* a group's bones and vertices, before the first of its batches drawn */
static void bind_group(const struct gchar *c, const struct piece *p,
		       const struct gear_batch *b)
{
	const u8 *slot = p->geo + b->soff;
	u32 nb = c->kind->r->nbones;
	C3D_FVec *u =
		C3D_FVUnifWritePtr(GPU_VERTEX_SHADER, g_u_bones, 3 * b->slots);
	C3D_BufInfo *buf = C3D_GetBufInfo();

	for (u32 i = 0; i < b->slots; ++i)
		memcpy(u + 3 * i, c->rows + 3 * (slot[i] < nb ? slot[i] : 0),
		       3 * sizeof(*u));
	BufInfo_Init(buf);
	BufInfo_Add(buf, p->geo + b->voff, VERTEX, 4, 0x3210);
}

static void draw_piece(const struct gchar *c, struct piece *p, int version,
		       u32 *draws, u32 *tris)
{
	const struct gear_batch *b = p->batch, *leader = NULL;
	int bound = 0;

	p->drawn = g_tick;

	for (int v = 0; v < version; ++v)
		b += p->count[v];
	for (u32 i = 0; i < p->count[version]; ++i, ++b) {
		u16 t = b->tex < PIECE_TEXTURES ? p->tex[b->tex] : 0;
		C3D_Tex *tex = t ? g_tex[t - 1].tex : NULL;

		if (!(b->flags & SAME_GROUP)) {
			leader = b;
			bound = 0;
		}
		if ((c->kind->hidden >> b->cls) & 1 || !leader)
			continue;
		if (!bound) {
			bind_group(c, p, leader);
			bound = 1;
		}
		if (tex && g_bound != tex) {
			g_bound = tex;
			C3D_TexBind(0, tex);
		}
		set_combiner(tex != NULL);
		C3D_DrawElements(GPU_TRIANGLES, b->indices, C3D_UNSIGNED_SHORT,
				 p->geo + b->ioff);
		*tris += b->indices / 3;
		++*draws;
	}
}

void gear_draw(const C3D_Mtx *proj, const C3D_Mtx *view, u32 *draws, u32 *tris)
{
	C3D_AttrInfo *a;

	if (!g_open)
		return;
	C3D_BindProgram(&g_prog);
	a = C3D_GetAttrInfo();
	AttrInfo_Init(a);
	AttrInfo_AddLoader(a, 0, GPU_FLOAT, 4);
	AttrInfo_AddLoader(a, 1, GPU_FLOAT, 4);
	AttrInfo_AddLoader(a, 2, GPU_FLOAT, 2);
	AttrInfo_AddLoader(a, 3, GPU_UNSIGNED_BYTE, 4);
	C3D_FVUnifMtx4x4(GPU_VERTEX_SHADER, g_u_proj, proj);
	C3D_FVUnifMtx4x4(GPU_VERTEX_SHADER, g_u_view, view);
	C3D_AlphaTest(true, GPU_GREATER, 0x45);
	g_textured = -1;
	g_bound = NULL;
	for (int i = 0; i < CHARS; ++i) {
		const struct gchar *c = &g_char[i];

		if (!c->used || c->seen == OUT || !c->posed)
			continue;
		{
			/* the casting glow: light added after the texture */
			C3D_TexEnv *env = C3D_GetTexEnv(1);

			C3D_TexEnvInit(env);
			if (c->tint) {
				C3D_TexEnvSrc(env, C3D_RGB, GPU_PREVIOUS,
					      GPU_CONSTANT, 0);
				C3D_TexEnvFunc(env, C3D_RGB, GPU_ADD);
				C3D_TexEnvColor(env, c->tint);
			}
		}
		for (int s = 0; s < SLOTS; ++s)
			if (c->kind->piece[s])
				draw_piece(c, c->kind->piece[s], c->seen - NEAR,
					   draws, tris);
	}
	C3D_TexEnvInit(C3D_GetTexEnv(1));
}

void gear_stop(void)
{
	if (!g_battle_reader)
		return;
	__atomic_store_n(&g_battle_quit, 1, __ATOMIC_RELEASE);
	LightEvent_Signal(&g_battle_event);
	threadJoin(g_battle_reader, U64_MAX);
	threadFree(g_battle_reader);
	g_battle_reader = NULL;
}

u32 gear_models(void)
{
	return g_nmodels;
}
