/*
 * Quests and missions as Chronicle tracks them (chronicle.h). Its rules
 * for reading the logs are Chronicle's (core/data.lua, BSD 3-Clause,
 * Copyright (c) 2026, jintawk): a quest is done or under way by its bits;
 * a story is told by bits of the missions done and the one we are on,
 * or by one number alone, the missions before it done.
 *
 * The license's full text, which goes with this code, is in
 * LICENSE-chronicle beside it.
 */
#include "chronicle.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define AREA_BYTES 12
#define ENTRY_BYTES 64
#define REQ_BYTES 4

/* the stories, as tools/chronicle3ds.py orders them */
enum {
	SANDORIA,
	BASTOK,
	WINDURST,
	ZILART,
	PROMATHIA,
	AHT_URHGAN,
	GODDESS,
	CRYSTALLINE,
	MOOGLE,
	SHANTOTTO,
	ADOULIN,
	RHAPSODIES,
	VORACIOUS,
	ASSAULT,
	CAMPAIGN,
};
#define ADOULIN_QUESTS 9
/* Promathia's three paths share its 5-3 (530) and end before 578 */
#define THREE_PATHS 530
#define PATHS_AFTER 540
#define PATHS_DONE 578
#define LAST_VERSE_AT 850
#define VORACIOUS_DONE 999

static u8 *g_file;
static size_t g_size;
static u32 g_nareas, g_nentries, g_at[5];
static const struct chr_area *g_area[CHR_KINDS][32];
static int g_narea[CHR_KINDS];

int chr_load(const char *path)
{
	FILE *f = fopen(path, "rb");
	long size;
	u16 n;

	free(g_file);
	g_file = NULL;
	g_narea[0] = g_narea[1] = 0;
	if (!f)
		return 0;
	fseek(f, 0, SEEK_END);
	size = ftell(f);
	fseek(f, 0, SEEK_SET);
	g_file = size > 36 ? malloc(size) : NULL;
	if (!g_file || fread(g_file, 1, size, f) != (size_t)size ||
	    memcmp(g_file, "XC3C0001", 8)) {
		free(g_file);
		g_file = NULL;
		fclose(f);
		return 0;
	}
	fclose(f);
	g_size = (size_t)size;
	memcpy(&n, g_file + 8, 2);
	g_nareas = n;
	memcpy(&g_nentries, g_file + 12, 4);
	memcpy(g_at, g_file + 16, sizeof(g_at));
	if (g_at[0] + (size_t)g_nareas * AREA_BYTES > g_size ||
	    g_at[1] + (size_t)g_nentries * ENTRY_BYTES > g_size ||
	    g_at[4] > g_size) {
		free(g_file);
		g_file = NULL;
		return 0;
	}
	for (u32 i = 0; i < g_nareas; ++i) {
		const struct chr_area *a =
			(const struct chr_area *)(g_file + g_at[0] +
						  i * AREA_BYTES);

		if (a->kind < CHR_KINDS && g_narea[a->kind] < 32 &&
		    a->first + (u32)a->n <= g_nentries)
			g_area[a->kind][g_narea[a->kind]++] = a;
	}
	return 1;
}

/*
 * chronicle_short.bin: "XC3S0001", how many, then each step's FNV-1a
 * hash and where its short form starts, by hash, then the short forms
 */
static u8 *g_short;
static u32 g_nshort;
static size_t g_short_size;

int chr_short_load(const char *path)
{
	FILE *f = fopen(path, "rb");
	long size;

	free(g_short);
	g_short = NULL;
	g_nshort = 0;
	if (!f)
		return 0;
	fseek(f, 0, SEEK_END);
	size = ftell(f);
	fseek(f, 0, SEEK_SET);
	g_short = size > 12 ? malloc(size) : NULL;
	if (!g_short || fread(g_short, 1, size, f) != (size_t)size ||
	    memcmp(g_short, "XC3S0001", 8)) {
		free(g_short);
		g_short = NULL;
		fclose(f);
		return 0;
	}
	fclose(f);
	memcpy(&g_nshort, g_short + 8, 4);
	g_short_size = (size_t)size;
	if (12 + (size_t)g_nshort * 8 > g_short_size) {
		free(g_short);
		g_short = NULL;
		g_nshort = 0;
		return 0;
	}
	return 1;
}

const char *chr_short(const char *step)
{
	u32 h = 0x811C9DC5u, lo = 0, hi = g_nshort;
	size_t blob = 12 + (size_t)g_nshort * 8;

	if (!step || !g_short)
		return step;
	for (const u8 *c = (const u8 *)step; *c; ++c)
		h = (h ^ *c) * 0x01000193u;
	while (lo < hi) {
		u32 mid = (lo + hi) / 2, key, at;

		memcpy(&key, g_short + 12 + mid * 8, 4);
		if (key < h) {
			lo = mid + 1;
		} else if (key > h) {
			hi = mid;
		} else {
			memcpy(&at, g_short + 12 + mid * 8 + 4, 4);
			return blob + at < g_short_size ?
				       (const char *)g_short + blob + at :
				       step;
		}
	}
	return step;
}

int chr_loaded(void)
{
	return g_file != NULL;
}

int chr_areas(int kind)
{
	return kind >= 0 && kind < CHR_KINDS ? g_narea[kind] : 0;
}

const struct chr_area *chr_area(int kind, int k)
{
	return k >= 0 && k < chr_areas(kind) ? g_area[kind][k] : NULL;
}

const struct chr_entry *chr_entry(const struct chr_area *a, int i)
{
	if (!a || i < 0 || i >= a->n)
		return NULL;
	return (const struct chr_entry *)(g_file + g_at[1] +
					  (a->first + i) * ENTRY_BYTES);
}

const struct chr_req *chr_req(const struct chr_entry *e, int i)
{
	size_t at = g_at[2] + ((size_t)e->req + i) * REQ_BYTES;

	if (i < 0 || i >= e->nreqs || at + REQ_BYTES > g_size)
		return NULL;
	return (const struct chr_req *)(g_file + at);
}

const char *chr_text(u32 at)
{
	if (!g_file || g_at[4] + (size_t)at >= g_size)
		return "";
	return (const char *)g_file + g_at[4] + at;
}

const char *chr_step(const struct chr_entry *e, int i)
{
	size_t at = g_at[3] + ((size_t)e->step + i) * 4;
	u32 s;

	if (i < 0 || i >= e->nsteps || at + 4 > g_size)
		return "";
	memcpy(&s, g_file + at, 4);
	return chr_text(s);
}

/* the pages' index: kind, area, number, where and how long, 12 bytes */
#define PAGE_ROW 12
static u8 *g_pages;
static u32 g_npages;

static int page_index(const char *path)
{
	FILE *f;
	u8 head[12];

	if (g_pages)
		return 1;
	f = fopen(path, "rb");
	if (!f)
		return 0;
	if (fread(head, 1, 12, f) == 12 && !memcmp(head, "XC3P0001", 8)) {
		memcpy(&g_npages, head + 8, 4);
		g_pages = malloc((size_t)g_npages * PAGE_ROW);
		if (g_pages &&
		    fread(g_pages, PAGE_ROW, g_npages, f) != g_npages) {
			free(g_pages);
			g_pages = NULL;
		}
	}
	fclose(f);
	return g_pages != NULL;
}

char *chr_page(const char *path, const struct chr_area *a,
	       const struct chr_entry *e, u32 *bytes)
{
	u32 lo = 0, hi, key = (u32)a->kind << 24 | (u32)a->which << 16 | e->id;
	FILE *f;

	if (!page_index(path))
		return NULL;
	hi = g_npages;
	while (lo < hi) {
		u32 mid = (lo + hi) / 2, at, n;
		const u8 *r = g_pages + mid * PAGE_ROW;
		u32 k = (u32)r[0] << 24 | (u32)r[1] << 16 | (r[2] | r[3] << 8);
		char *text;

		if (k < key) {
			lo = mid + 1;
			continue;
		}
		if (k > key) {
			hi = mid;
			continue;
		}
		memcpy(&at, r + 4, 4);
		memcpy(&n, r + 8, 4);
		f = fopen(path, "rb");
		text = f ? malloc(n + 1) : NULL;
		if (!text || fseek(f, at, SEEK_SET) ||
		    fread(text, 1, n, f) != n) {
			free(text);
			text = NULL;
		} else {
			text[n] = 0;
			*bytes = n;
		}
		if (f)
			fclose(f);
		return text;
	}
	return NULL;
}

static int bit(const struct xi_zone *z, int log, int k)
{
	return log >= 0 && log < XI_LOGS && k >= 0 && k < 256 &&
	       z->log[log][k >> 3] >> (k & 7) & 1;
}

static u32 word(const u8 *p, int at)
{
	u32 v;

	memcpy(&v, p + at, 4);
	return v;
}

/* the usual answer, from done and under way */
static int plain(int done, int now)
{
	return done ? CHR_DONE : now ? CHR_NOW : CHR_NOT;
}

/* a rule's answer for e that is not its area's own */
static int ruled(const struct chr_entry *e, int done, int now)
{
	if (e->flags & CHR_FLAG_UNDOABLE)
		return done ? CHR_DONE : CHR_UNDOABLE;
	if (e->flags & CHR_FLAG_ACTIVE_DONE)
		return done || now ? CHR_DONE : CHR_NOT;
	return plain(done, now);
}

static int quest_status(const struct xi_zone *z, const struct chr_area *a,
			const struct chr_entry *e)
{
	int which = e->flags & CHR_FLAG_MOG_GARDEN ? ADOULIN_QUESTS : a->which;
	int now = which < 8 ? XI_LOG_QUESTS + which : 28 + 2 * (which - 8);
	int done = which < 8 ? XI_LOG_DONE + which : now + 1;
	int id = e->flags & CHR_FLAG_MOG_GARDEN ? e->id - 1000 : e->id;
	int is_done = bit(z, done, id), is_now = bit(z, now, id);

	if (e->flags & CHR_FLAG_ONE_OF)
		for (int i = 0; i < 3; ++i)
			if (e->aux[i]) {
				is_done |= bit(z, done, e->aux[i]);
				is_now |= bit(z, now, e->aux[i]);
			}
	return ruled(e, is_done, is_now);
}

/* a story told by one number: the number, and whether none is under way */
static int line_number(const struct xi_zone *z, int which, u32 *v, int *none,
		       int *finished)
{
	const u8 *m = z->missions;
	u32 addons = m[20] | m[21] << 8;

	*none = *finished = 0;
	switch (which) {
	case PROMATHIA:
		*v = word(m, 12);
		return 1;
	case CRYSTALLINE:
		*v = addons & 15;
		return 1;
	case MOOGLE:
		*v = addons >> 4 & 15;
		return 1;
	case SHANTOTTO:
		*v = addons >> 8 & 15;
		return 1;
	case ADOULIN:
		*v = word(m, 24);
		return 1;
	case RHAPSODIES:
		*v = word(m, 28);
		return 1;
	case VORACIOUS:
		/*
		 * its top bit: none under way, the number the next; the game
		 * reads it less bit 12, and 999 is the story finished
		 */
		*v = word(z->voracious, 0);
		*none = !!(*v & 0x80000000u);
		*v &= 0x7FFFFFFFu & 0xEFFF;
		*finished = *v == VORACIOUS_DONE;
		*none |= *finished;
		return 1;
	}
	return 0;
}

static int line_status(const struct xi_zone *z, const struct chr_area *a,
		       const struct chr_entry *e, u32 v, int none, int finished)
{
	int active = -1, done, now;

	/* the story's last at or before the number, hidden ones too */
	for (int i = 0; v > 0 && i < a->n; ++i) {
		const struct chr_entry *o = chr_entry(a, i);

		if (o->id <= v && o->id > active)
			active = o->id;
	}
	if (finished)
		active = 0xFFFF;
	if (e->flags & CHR_FLAG_COP_PATH) {
		u32 progress = word(z->missions, 16);
		int nibble = (int)(progress >> (4 * e->aux[2]) & 15);

		if (v >= PATHS_DONE)
			return CHR_DONE;
		if (v >= THREE_PATHS && v < PATHS_AFTER)
			return e->aux[0] + (nibble > 9 ? 9 : nibble) >=
					       e->aux[1] ?
				       CHR_DONE :
				       CHR_NOW;
		return v >= e->aux[0] && v <= e->aux[1] ? CHR_NOW : CHR_NOT;
	}
	done = active >= 0 && e->id < active;
	now = active >= 0 && e->id == active && !none;
	return ruled(e, done, now);
}

static int mission_status(const struct xi_zone *z, const struct chr_area *a,
			  const struct chr_entry *e)
{
	const u8 *m = z->missions, *t = z->log[XI_LOG_QUESTS + 6];
	int id = e->id, done = 0, now = 0, none, finished;
	u32 v;

	if (line_number(z, a->which, &v, &none, &finished))
		return line_status(z, a, e, v, none, finished);
	switch (a->which) {
	case SANDORIA:
	case BASTOK:
	case WINDURST:
		done = bit(z, XI_LOG_MISSIONS_DONE, a->which * 64 + id);
		now = word(m, 0) == a->which && word(m, 4) == (u32)id;
		if (e->flags & CHR_FLAG_NATION_MAIN)
			for (int k = 6; k <= 9; ++k)
				done |= bit(z, XI_LOG_MISSIONS_DONE,
					    a->which * 64 + k);
		break;
	case ZILART:
		done = bit(z, XI_LOG_MISSIONS_DONE, 192 + id);
		now = word(m, 8) == (u32)id;
		if (e->flags & CHR_FLAG_LAST_VERSE &&
		    word(m, 12) >= LAST_VERSE_AT)
			done = 1;
		break;
	case AHT_URHGAN:
		done = bit(z, XI_LOG_MISSIONS_DONE2, id);
		now = word(t, 20) == (u32)id;
		break;
	case GODDESS:
		done = bit(z, XI_LOG_MISSIONS_DONE2, 64 + id);
		now = word(t, 24) == (u32)id;
		break;
	case ASSAULT:
		done = bit(z, XI_LOG_DONE + 6, 128 + id);
		now = word(t, 16) == (u32)id;
		break;
	case CAMPAIGN:
		done = id < 256 ? bit(z, 6, id) : bit(z, 7, id - 256);
		break;
	}
	return ruled(e, done, now);
}

int chr_status(const struct xi_zone *z, const struct chr_area *a,
	       const struct chr_entry *e)
{
	return a->kind == CHR_QUESTS ? quest_status(z, a, e) :
				       mission_status(z, a, e);
}

void chr_count(const struct xi_zone *z, const struct chr_area *a, int *done,
	       int *now, int *total)
{
	*done = *now = *total = 0;
	for (int i = 0; a && i < a->n; ++i) {
		const struct chr_entry *e = chr_entry(a, i);
		int s;

		if (e->flags & CHR_FLAG_HIDDEN)
			continue;
		s = chr_status(z, a, e);
		if (s == CHR_UNDOABLE)
			continue;
		++*total;
		*done += s == CHR_DONE;
		*now += s == CHR_NOW;
	}
}
