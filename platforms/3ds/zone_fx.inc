/*
 * Part of zone_main.c, which includes it:
 * effects and spell animations, and where they draw.
 */

static int load_flocks(int zone)
{
	char path[64];
	size_t at = 12;
	u32 n;

	free_flocks();
	data_path(path, sizeof(path), "zones/%d.fx", zone);
	g_fx = read_all(path, &g_fx_size, 0);
	if (!g_fx || g_fx_size < 12 || memcmp(g_fx, "XF3X0001", 8))
		return 0;
	memcpy(&n, g_fx + 8, 4);
	for (u32 i = 0; i < n && i < FLOCKS; ++i) {
		struct flock *f = &g_flock[g_nflocks];
		u32 t[5], b[2], vb, ib;
		float q[8];
		bool ok;

		if (at + 20 > g_fx_size)
			break;
		memcpy(t, g_fx + at, 20);
		at += 20;
		if (at + t[4] + 40 > g_fx_size)
			break;
		ok = t[3] > 1 ?
			     C3D_TexInitMipmap(&f->tex, t[1], t[2],
					       t[0] ? GPU_RGBA4 : GPU_RGB565) :
			     C3D_TexInit(&f->tex, t[1], t[2],
					 t[0] ? GPU_RGBA4 : GPU_RGB565);
		if (ok) {
			u32 room = C3D_TexCalcTotalSize(f->tex.size,
							f->tex.maxLevel);

			memcpy(f->tex.data, g_fx + at,
			       t[4] < room ? t[4] : room);
			C3D_TexFlush(&f->tex);
			C3D_TexSetFilter(&f->tex, GPU_LINEAR, GPU_LINEAR);
		}
		at += t[4];
		memcpy(b, g_fx + at, 8);
		memcpy(q, g_fx + at + 8, 32);
		at += 40;
		vb = 16 * b[0];
		ib = 2 * b[1];
		if (at + vb + ib > g_fx_size)
			break;
		f->geo = linearAlloc(vb + ib);
		if (!f->geo)
			break;
		memcpy(f->geo, g_fx + at, vb + ib);
		at += vb + ib + ((4 - ib % 4) % 4);
		f->batch.flags = B_ATEST;
		f->batch.verts = b[0];
		f->batch.indices = b[1];
		f->batch.voff = 0;
		f->batch.ioff = vb;
		memcpy(f->batch.org, q, sizeof(q));
		memcpy(&f->nroutes, g_fx + at, 4);
		at += 4;
		if (f->nroutes > FLOCK_ROUTES)
			f->nroutes = FLOCK_ROUTES;
		for (u32 r = 0; r < f->nroutes && at + 4 <= g_fx_size; ++r) {
			const float *p;

			memcpy(&f->npoints[r], g_fx + at, 4);
			at += 4;
			p = (const float *)(g_fx + at);
			f->route[r] = p;
			at += 12 * f->npoints[r];
			for (u32 k = 0; k < f->npoints[r]; ++k) {
				const float *a = p + 3 * k;
				const float *c =
					p + 3 * ((k + 1) % f->npoints[r]);
				float dx = c[0] - a[0], dy = c[1] - a[1];
				float dz = c[2] - a[2];

				f->length[r] +=
					sqrtf(dx * dx + dy * dy + dz * dz);
			}
		}
		++g_nflocks;
	}
	return g_nflocks > 0;
}

/*
 * Footstep dust (tools/effects3ds.py's dust.bin): as the game's footstep
 * generator makes it, a square of the dust sprite flat on the ground at
 * our feet, growing DUST_GROW a tick from nothing, spinning up to
 * DUST_SPIN a tick either way and kept DUST_LIFE ticks (60 a second),
 * faded by the file's curve (0.5 is opaque). One every DUST_EVERY seconds
 * we run. Each has two squares of its own in linear memory, one drawn
 * while the other is written.
 */
#define DUSTS 24
#define DUST_LIFE 72.0f
#define DUST_GROW 0.008f
#define DUST_SPIN 0.0035f
#define DUST_EVERY 0.3f
#define DUST_SIDE 0.15f
#define DUST_ABOVE 0.04f
#define DUST_CURVE 8
#define QUAD_BYTES 80 /* 4 vertices of 16 bytes, 6 indices */
static C3D_Tex g_dust_tex;
static float g_dust_curve[DUST_CURVE][2];
static int g_dust_points, g_dust_ready;
static struct dust {
	float at[3], age, angle, spin;
	int live;
	u8 *geo; /* two squares */
} g_dust[DUSTS];
static float g_dust_wait;
static int g_dust_side;

static void load_dust(void)
{
	size_t size = 0;
	u8 *d = read_all(DATA_FILE("dust.bin"), &size, 0);
	u32 t[5], n;
	bool ok;

	if (!d || size < 28 || memcmp(d, "XD3D0001", 8)) {
		free(d);
		return;
	}
	memcpy(t, d + 8, 20);
	if (28 + (size_t)t[4] + 4 > size) {
		free(d);
		return;
	}
	ok = t[3] > 1 ? C3D_TexInitMipmap(&g_dust_tex, t[1], t[2],
					  t[0] ? GPU_RGBA4 : GPU_RGB565) :
			C3D_TexInit(&g_dust_tex, t[1], t[2],
				    t[0] ? GPU_RGBA4 : GPU_RGB565);
	if (ok) {
		u32 room = C3D_TexCalcTotalSize(g_dust_tex.size,
						g_dust_tex.maxLevel);

		memcpy(g_dust_tex.data, d + 28, t[4] < room ? t[4] : room);
		C3D_TexFlush(&g_dust_tex);
		C3D_TexSetFilter(&g_dust_tex, GPU_LINEAR, GPU_LINEAR);
		C3D_TexSetWrap(&g_dust_tex, GPU_CLAMP_TO_EDGE,
			       GPU_CLAMP_TO_EDGE);
	}
	memcpy(&n, d + 28 + t[4], 4);
	for (u32 k = 0;
	     k < n && k < DUST_CURVE && 28 + t[4] + 4 + 8 * (k + 1) <= size;
	     ++k)
		memcpy(g_dust_curve[k], d + 28 + t[4] + 4 + 8 * k, 8);
	g_dust_points = n < DUST_CURVE ? (int)n : DUST_CURVE;
	free(d);
	for (int i = 0; ok && i < DUSTS; ++i) {
		g_dust[i].geo = linearAlloc(2 * QUAD_BYTES);
		if (!g_dust[i].geo)
			ok = false;
	}
	g_dust_ready = ok;
}

/* how opaque, 0 to 1, a dust is part of the way through its life */
static float dust_alpha(float part)
{
	for (int k = 0; k + 1 < g_dust_points; ++k) {
		float t0 = g_dust_curve[k][0], t1 = g_dust_curve[k + 1][0];

		if (part <= t1) {
			float w = t1 > t0 ? (part - t0) / (t1 - t0) : 0.0f;
			float v = g_dust_curve[k][1] + (g_dust_curve[k + 1][1] -
							g_dust_curve[k][1]) *
							       w;

			return fminf(1.0f, fmaxf(0.0f, 2.0f * v));
		}
	}
	return 0.0f;
}

/* a dust at our feet now and then while we run */
static void step_dust(float dt, int running)
{
	float side, c = cosf(g_me_yaw), s = sinf(g_me_yaw);

	if (!g_dust_ready || !running) {
		g_dust_wait = 0.0f;
		return;
	}
	g_dust_wait -= dt;
	if (g_dust_wait > 0.0f)
		return;
	g_dust_wait = DUST_EVERY;
	g_dust_side = !g_dust_side;
	side = g_dust_side ? DUST_SIDE : -DUST_SIDE;
	for (int i = 0; i < DUSTS; ++i) {
		struct dust *p = &g_dust[i];

		if (p->live)
			continue;
		/* heading (cos h, -sin h): its side is (sin h, cos h) */
		p->at[0] = g_me[0] + s * side;
		p->at[1] = g_me[1] + DUST_ABOVE * g_up;
		p->at[2] = g_me[2] + c * side;
		p->age = 0.0f;
		p->angle = (float)(rand() % 628) / 100.0f;
		p->spin = DUST_SPIN * ((float)(rand() % 201) / 100.0f - 1.0f);
		p->live = 1;
		break;
	}
}

static void draw_dust(const C3D_Mtx *view, u32 *tris)
{
	static u32 frame;
	struct pack_batch b = {
		.flags = 0,
		.verts = 4,
		.indices = 6,
		.voff = 0,
		.ioff = 64,
		.scale = 0.5f / 32767.0f,
		.uvs = { 0.5f / 32767.0f, 0.5f / 32767.0f },
		.uvo = { 0.5f, 0.5f },
	};
	static const s16 corner[4][2] = {
		{ -32767, -32767 },
		{ 32767, -32767 },
		{ 32767, 32767 },
		{ -32767, 32767 },
	};
	static const u16 index[6] = { 0, 1, 2, 0, 2, 3 };

	if (!g_dust_ready)
		return;
	++frame;
	for (int i = 0; i < DUSTS; ++i) {
		struct dust *p = &g_dust[i];
		u8 *q = p->geo + (frame & 1) * QUAD_BYTES;
		float ticks = g_dt * 60.0f, size;
		u8 alpha;
		C3D_Mtx mv = *view;

		if (!p->live)
			continue;
		p->age += ticks;
		p->angle += p->spin * ticks;
		if (p->age >= DUST_LIFE) {
			p->live = 0;
			continue;
		}
		alpha = (u8)(255.0f * dust_alpha(p->age / DUST_LIFE));
		for (int v = 0; v < 4; ++v) {
			s16 *w = (s16 *)(q + 16 * v);

			w[0] = corner[v][0];
			w[1] = 0;
			w[2] = corner[v][1];
			w[3] = 0;
			w[4] = corner[v][0];
			w[5] = corner[v][1];
			q[16 * v + 12] = q[16 * v + 13] = q[16 * v + 14] = 0x80;
			q[16 * v + 15] = alpha;
		}
		memcpy(q + 64, index, sizeof(index));
		GSPGPU_FlushDataCache(q, QUAD_BYTES);
		size = DUST_GROW * p->age;
		Mtx_Translate(&mv, p->at[0], p->at[1], p->at[2], true);
		Mtx_RotateY(&mv, p->angle, true);
		Mtx_Scale(&mv, size, 1.0f, size);
		draw_with(&b, q, &mv, &g_dust_tex, tris);
	}
}

/*
 * Spell effects (tools/spells3ds.py's spells/<n>.sfx): a spell's
 * schedule flattened to generator runs; each run makes particles (once
 * at its start, or one every so many ticks), each a sprite that moves,
 * grows, spins and fades by its generator's numbers and curve, drawn
 * adding its light. FX_SPELLS spells' files kept, FX_PLAYS playing.
 */
#define FX_SPELLS 4
#define SPELL_EFFECTS 0 /* simulated from the files: not yet faithful */
#define FX_PLAYS 4
#define FX_PARTICLES 128
#define FX_SPRITES 12
#define FX_CURVES 24
#define FX_GENS 32
#define FX_RUNS 64
struct fx_sprite {
	char name[4];
	C3D_Tex tex;
	struct pack_batch b;
	u8 *geo;
};
struct fx_curve {
	char name[4];
	u32 n;
	const float *p;
};
struct fx_gen {
	char name[4];
	int sprite, curve;
	float life, every;
	float offset[3], vel[3], acc[3], turn[3], spin[3], size[3], grow[3];
	u32 colour;
};
struct fx_run {
	float start, ticks;
	int gen;
};
static struct fx_spell {
	int number;
	u32 used;
	u8 *file;
	u32 nsprites, ncurves, ngens, nruns;
	struct fx_sprite sprite[FX_SPRITES];
	struct fx_curve curve[FX_CURVES];
	struct fx_gen gen[FX_GENS];
	struct fx_run run[FX_RUNS];
} g_fx_spell[FX_SPELLS];
static struct fx_play {
	struct fx_spell *s;
	float at[3], t, end, next[FX_RUNS];
} g_fx_play[FX_PLAYS];
static struct fx_particle {
	struct fx_spell *s;
	int gen;
	float pos[3], vel[3], turn[3], size[3], age;
} g_fx_part[FX_PARTICLES];
static u32 g_fx_tick;

/*
 * What a spell let go held for the GPU: freed FX_GPU_FRAMES frames on,
 * when no frame being drawn can use it
 */
#define FX_GPU_FRAMES 3
/*
 * room for all that every effect kept holds, let go at once (checked
 * by RFX_GRAVES): one with no grave would never be freed
 */
#define FX_GRAVES 640
static struct fx_grave {
	C3D_Tex tex;
	u8 *geo;
	u32 frame;
	int used;
} g_fx_grave[FX_GRAVES];
static u32 g_fx_frame;

static void fx_bury(C3D_Tex *tex, u8 *geo)
{
	for (int i = 0; i < FX_GRAVES; ++i)
		if (!g_fx_grave[i].used) {
			g_fx_grave[i].tex = *tex;
			g_fx_grave[i].geo = geo;
			g_fx_grave[i].frame = g_fx_frame;
			g_fx_grave[i].used = 1;
			return;
		}
	/* none free: kept, not freed while the GPU may use it */
}

static void fx_free_buried(void)
{
	++g_fx_frame;
	for (int i = 0; i < FX_GRAVES; ++i)
		if (g_fx_grave[i].used &&
		    g_fx_frame - g_fx_grave[i].frame > FX_GPU_FRAMES) {
			if (g_fx_grave[i].tex.data)
				C3D_TexDelete(&g_fx_grave[i].tex);
			linearFree(g_fx_grave[i].geo);
			g_fx_grave[i].used = 0;
		}
}

static void fx_forget(struct fx_spell *s)
{
	for (u32 i = 0; i < s->nsprites; ++i)
		fx_bury(&s->sprite[i].tex, s->sprite[i].geo);
	for (int i = 0; i < FX_PLAYS; ++i)
		if (g_fx_play[i].s == s)
			g_fx_play[i].s = NULL;
	for (int i = 0; i < FX_PARTICLES; ++i)
		if (g_fx_part[i].s == s)
			g_fx_part[i].s = NULL;
	free(s->file);
	memset(s, 0, sizeof(*s));
}

static int fx_find(const char *name, const char *names, size_t stride, u32 n)
{
	for (u32 i = 0; i < n; ++i)
		if (!memcmp(names + stride * i, name, 4))
			return (int)i;
	return -1;
}

/* reads and checks n bytes at *at of the file, or NULL */
static const u8 *fx_take(const u8 *f, size_t size, size_t *at, size_t n)
{
	const u8 *p = f + *at;

	if (*at + n > size)
		return NULL;
	*at += n;
	return p;
}

static int fx_load(struct fx_spell *s, int number)
{
	char path[64];
	size_t size = 0, at = 12;
	const u8 *p;
	u32 n;

	data_path(path, sizeof(path), "spells/%d.sfx", number);
	s->file = read_all(path, &size, 0);
	if (!s->file || size < 12 || memcmp(s->file, "XS3F0001", 8))
		return 0;
	memcpy(&n, s->file + 8, 4);
	for (u32 i = 0; i < n; ++i) {
		struct fx_sprite *sp = &s->sprite[s->nsprites];
		u32 t[5], b[2], vb, ib;

		p = fx_take(s->file, size, &at, 24);
		if (!p)
			return 0;
		memcpy(sp->name, p, 4);
		memcpy(t, p + 4, 20);
		p = fx_take(s->file, size, &at, t[4]);
		if (!p)
			return 0;
		if (s->nsprites < FX_SPRITES &&
		    (t[3] > 1 ?
			     C3D_TexInitMipmap(&sp->tex, t[1], t[2],
					       t[0] ? GPU_RGBA4 : GPU_RGB565) :
			     C3D_TexInit(&sp->tex, t[1], t[2],
					 t[0] ? GPU_RGBA4 : GPU_RGB565))) {
			u32 room = C3D_TexCalcTotalSize(sp->tex.size,
							sp->tex.maxLevel);

			memcpy(sp->tex.data, p, t[4] < room ? t[4] : room);
			C3D_TexFlush(&sp->tex);
			C3D_TexSetFilter(&sp->tex, GPU_LINEAR, GPU_LINEAR);
			C3D_TexSetWrap(&sp->tex, GPU_CLAMP_TO_EDGE,
				       GPU_CLAMP_TO_EDGE);
		}
		p = fx_take(s->file, size, &at, 40);
		if (!p)
			return 0;
		memcpy(b, p, 8);
		vb = 16 * b[0];
		ib = 2 * b[1];
		sp->b.verts = b[0];
		sp->b.indices = b[1];
		sp->b.voff = 0;
		sp->b.ioff = vb;
		memcpy(sp->b.org, p + 8, 32);
		p = fx_take(s->file, size, &at, vb + ib + (4 - ib % 4) % 4);
		if (!p)
			return 0;
		if (s->nsprites < FX_SPRITES) {
			sp->geo = linearAlloc(vb + ib);
			if (!sp->geo) {
				C3D_TexDelete(&sp->tex);
				return 0;
			}
			memcpy(sp->geo, p, vb + ib);
			++s->nsprites;
		}
	}
	p = fx_take(s->file, size, &at, 4);
	if (!p)
		return 0;
	memcpy(&n, p, 4);
	for (u32 i = 0; i < n; ++i) {
		struct fx_curve *c = &s->curve[s->ncurves];
		u32 points;

		p = fx_take(s->file, size, &at, 8);
		if (!p)
			return 0;
		memcpy(&points, p + 4, 4);
		if (s->ncurves < FX_CURVES) {
			memcpy(c->name, p, 4);
			c->n = points;
			c->p = (const float *)(s->file + at);
			++s->ncurves;
		}
		if (!fx_take(s->file, size, &at, 8 * points))
			return 0;
	}
	p = fx_take(s->file, size, &at, 4);
	if (!p)
		return 0;
	memcpy(&n, p, 4);
	for (u32 i = 0; i < n; ++i) {
		struct fx_gen *g = &s->gen[s->ngens];
		char sprite[4], curve[4];

		p = fx_take(s->file, size, &at, 12 + 8 + 84 + 4);
		if (!p)
			return 0;
		if (s->ngens >= FX_GENS)
			continue;
		memcpy(g->name, p, 4);
		memcpy(sprite, p + 4, 4);
		memcpy(curve, p + 8, 4);
		memcpy(&g->life, p + 12, 8);
		memcpy(g->offset, p + 20, 84);
		memcpy(&g->colour, p + 104, 4);
		g->sprite = fx_find(sprite, s->sprite[0].name,
				    sizeof(s->sprite[0]), s->nsprites);
		g->curve = fx_find(curve, s->curve[0].name, sizeof(s->curve[0]),
				   s->ncurves);
		++s->ngens;
	}
	p = fx_take(s->file, size, &at, 4);
	if (!p)
		return 0;
	memcpy(&n, p, 4);
	for (u32 i = 0; i < n; ++i) {
		struct fx_run *r = &s->run[s->nruns];

		p = fx_take(s->file, size, &at, 12);
		if (!p)
			return 0;
		if (s->nruns >= FX_RUNS)
			continue;
		memcpy(&r->start, p, 8);
		r->gen = fx_find((const char *)p + 8, s->gen[0].name,
				 sizeof(s->gen[0]), s->ngens);
		if (r->gen >= 0)
			++s->nruns;
	}
	s->number = number;
	return 1;
}

static struct fx_spell *fx_spell(int number)
{
	struct fx_spell *old = &g_fx_spell[0];

	for (int i = 0; i < FX_SPELLS; ++i) {
		if (g_fx_spell[i].file && g_fx_spell[i].number == number) {
			g_fx_spell[i].used = ++g_fx_tick;
			return &g_fx_spell[i];
		}
		if (g_fx_spell[i].used < old->used)
			old = &g_fx_spell[i];
	}
	fx_forget(old);
	if (!fx_load(old, number)) {
		fx_forget(old);
		return NULL;
	}
	old->used = ++g_fx_tick;
	return old;
}

/* spell number's effect at a place, if its file is on the card */
static void fx_play(int number, const float *at)
{
	struct fx_spell *s = fx_spell(number);
	struct fx_play *slot = NULL;

	if (!s || !s->nruns)
		return;
	for (int i = 0; i < FX_PLAYS && !slot; ++i)
		if (!g_fx_play[i].s)
			slot = &g_fx_play[i];
	if (!slot)
		slot = &g_fx_play[0];
	memset(slot, 0, sizeof(*slot));
	slot->s = s;
	memcpy(slot->at, at, sizeof(slot->at));
	for (u32 i = 0; i < s->nruns; ++i) {
		const struct fx_run *r = &s->run[i];
		float end = r->start + r->ticks + s->gen[r->gen].life;

		slot->next[i] = r->start;
		if (end > slot->end)
			slot->end = end;
	}
	log_line("spell effect %d: %lu runs\n", number,
		 (unsigned long)s->nruns);
}

static void fx_spawn(struct fx_play *pl, int gen)
{
	const struct fx_gen *g = &pl->s->gen[gen];

	for (int i = 0; i < FX_PARTICLES; ++i) {
		struct fx_particle *q = &g_fx_part[i];

		if (q->s)
			continue;
		q->s = pl->s;
		q->gen = gen;
		q->age = 0.0f;
		for (int c = 0; c < 3; ++c) {
			q->pos[c] = pl->at[c] + g->offset[c];
			q->vel[c] = g->vel[c];
			q->turn[c] = g->turn[c];
			q->size[c] = g->size[c];
		}
		return;
	}
}

/* how much of a curve, 0 to 1, part of the way through a life */
static float fx_curve(const struct fx_curve *c, float part)
{
	for (u32 k = 0; k + 1 < c->n; ++k) {
		float t0 = c->p[2 * k], t1 = c->p[2 * k + 2];

		if (part <= t1) {
			float w = t1 > t0 ? (part - t0) / (t1 - t0) : 0.0f;
			float v = c->p[2 * k + 1] +
				  (c->p[2 * k + 3] - c->p[2 * k + 1]) * w;

			return fminf(1.0f, fmaxf(0.0f, 2.0f * v));
		}
	}
	return 0.0f;
}

static u8 fx_byte(u32 colour, int shift, float k)
{
	return (u8)fminf(255.0f, ((colour >> shift) & 0xFF) * 2.0f * k);
}

static void set_pass(int blended);

static void draw_effects(const C3D_Mtx *view, u32 *tris)
{
	float ticks = g_dt * 60.0f;
	C3D_TexEnv *env = C3D_GetTexEnv(1);
	int drew = 0;

	fx_free_buried();

	for (int i = 0; i < FX_PLAYS; ++i) {
		struct fx_play *pl = &g_fx_play[i];

		if (!pl->s)
			continue;
		pl->t += ticks;
		for (u32 k = 0; k < pl->s->nruns; ++k) {
			const struct fx_run *r = &pl->s->run[k];
			float every = pl->s->gen[r->gen].every;

			while (pl->next[k] <= pl->t &&
			       pl->next[k] < r->start + r->ticks) {
				fx_spawn(pl, r->gen);
				pl->next[k] = every > 0.0f ?
						      pl->next[k] + every :
						      r->start + r->ticks;
			}
		}
		if (pl->t > pl->end)
			pl->s = NULL;
	}
	for (int i = 0; i < FX_PARTICLES; ++i) {
		struct fx_particle *q = &g_fx_part[i];
		const struct fx_gen *g;
		const struct fx_sprite *sp;
		float k = 1.0f;
		C3D_Mtx mv = *view;

		if (!q->s)
			continue;
		g = &q->s->gen[q->gen];
		q->age += ticks;
		if (q->age >= g->life || g->sprite < 0) {
			q->s = NULL;
			continue;
		}
		for (int c = 0; c < 3; ++c) {
			q->vel[c] += g->acc[c] * ticks;
			q->pos[c] += q->vel[c] * ticks;
			q->size[c] += g->grow[c] * ticks;
			q->turn[c] += g->spin[c] * ticks;
		}
		if (g->curve >= 0)
			k = fx_curve(&q->s->curve[g->curve], q->age / g->life);
		if (!drew) {
			/* light added; colour and fade by a constant stage */
			C3D_AlphaBlend(GPU_BLEND_ADD, GPU_BLEND_ADD,
				       GPU_SRC_ALPHA, GPU_ONE, GPU_SRC_ALPHA,
				       GPU_ONE);
			C3D_TexEnvInit(env);
			C3D_TexEnvSrc(env, C3D_Both, GPU_PREVIOUS, GPU_CONSTANT,
				      0);
			C3D_TexEnvFunc(env, C3D_Both, GPU_MODULATE);
			drew = 1;
		}
		C3D_TexEnvColor(
			env, (u32)fx_byte(g->colour, 0, 1.0f) |
				     (u32)fx_byte(g->colour, 8, 1.0f) << 8 |
				     (u32)fx_byte(g->colour, 16, 1.0f) << 16 |
				     (u32)fx_byte(g->colour, 24, k) << 24);
		sp = &q->s->sprite[g->sprite];
		Mtx_Translate(&mv, q->pos[0], q->pos[1], q->pos[2], true);
		if (fabsf(g->turn[0]) < 1e-3f && fabsf(g->turn[1]) < 1e-3f &&
		    fabsf(g->spin[0]) < 1e-6f && fabsf(g->spin[1]) < 1e-6f) {
			/*
			 * not tilted: it faces the camera, turned only in the
			 * screen's plane, and its up (FFXI's -y) the screen's
			 */
			for (int r = 0; r < 3; ++r) {
				mv.r[r].x = r == 0 ? 1.0f : 0.0f;
				mv.r[r].y = r == 1 ? 1.0f : 0.0f;
				mv.r[r].z = r == 2 ? 1.0f : 0.0f;
			}
			Mtx_RotateZ(&mv, q->turn[2], true);
			Mtx_Scale(&mv, q->size[0], -q->size[1], q->size[2]);
		} else {
			Mtx_RotateX(&mv, q->turn[0], true);
			Mtx_RotateY(&mv, q->turn[1], true);
			Mtx_RotateZ(&mv, q->turn[2], true);
			Mtx_Scale(&mv, q->size[0], q->size[1], q->size[2]);
		}
		draw_with(&sp->b, sp->geo, &mv, (C3D_Tex *)&sp->tex, tris);
	}
	if (drew) {
		C3D_TexEnvInit(env);
		set_pass(1);
	}
}

/*
 * Spell effects recorded from the PC client (tools/fxrec3ds.py's
 * spells/<n>.rfx, n the animation the server names for the spell's
 * result): its frames played RFX_FPS a second where the spell lands,
 * each frame's batches with their textures, light added or blended as
 * recorded. RFX_SPELLS spells' files kept, RFX_PLAYS playing.
 */
#define RFX_SPELLS 32
/*
 * the linear memory the effects kept may take: a melee hit's is a tenth
 * of a weapon skill's, so they are kept by size, the least used let go.
 * Characters come first: gear.c asks for it back (rfx_make_room).
 */
#define RFX_KEPT (4u << 20)
#define RFX_PLAYS 4
/* a world recording's number: WORLD_RFX and its model's */
#define WORLD_RFX 100000
#define RFX_TEXTURES 16
_Static_assert(FX_GRAVES >=
		       RFX_SPELLS * (RFX_TEXTURES + 1) + FX_SPELLS * FX_SPRITES,
	       "a grave for all the effects hold");
#define RFX_ATEST 1
#define RFX_ADDED 2
#define RFX_BLENDED 4
#define RFX_ALPHA4X 8
/*
 * a batch placed on the line from the caster to the target: its place in
 * bits 8 to 15, in RFX_LINE_STEPS, turned as the line runs
 */
#define RFX_ON_LINE 16
#define RFX_FACES_CAMERA 32 /* a sprite the PC turned to its camera */
#define RFX_LINE_STEPS 20.0f
struct rfx_batch {
	struct pack_batch b;
	u32 tex, flags;
};
static struct rfx_spell {
	int number;
	u32 used;
	u8 *geo; /* every frame's vertices and indices, in linear memory */
	u32 ntex, fps, nframes, part, nbatches; /* part: where it lands */
	C3D_Tex tex[RFX_TEXTURES];
	struct rfx_batch *batch; /* all frames' */
	u32 *first; /* each frame's first batch; first[nframes] the end */
	u32 lead_ms; /* from where it lands to its first drawing */
	u32 bytes; /* the linear memory its textures and vertices take */
} g_rfx[RFX_SPELLS];
/* a playing effect follows its caster and target, where last seen */
static struct rfx_play {
	struct rfx_spell *s;
	u32 caster, id;
	float from[3], at[3], t;
} g_rfx_play[RFX_PLAYS];
static u32 g_rfx_tick;
static const u8 *spell_row(u16 id);
static u16 spell_targets(u16 id);
static u16 ability_targets(u16 id);
static const u8 *ability_row(u16 id);
/* who a spell may target (spellinfo.bin): us, and an enemy */
#define TARGETS_US 0x01
#define TARGETS_ENEMY 0x20

static void rfx_forget(struct rfx_spell *r)
{
	static const C3D_Tex none;

	for (u32 i = 0; i < r->ntex; ++i)
		fx_bury(&r->tex[i], NULL);
	if (r->geo)
		fx_bury((C3D_Tex *)&none, r->geo);
	for (int i = 0; i < RFX_PLAYS; ++i)
		if (g_rfx_play[i].s == r)
			g_rfx_play[i].s = NULL;
	free(r->batch);
	free(r->first);
	memset(r, 0, sizeof(*r));
}

/* the last rfx_load failed for want of memory, not of its file */
static int g_rfx_short;

/*
 * A compressed effect is read whole when the heap keeps RFX_WHOLE_FLOOR
 * free besides, and decompressed from memory: the card is read in one go
 * rather than a little at a time. The packed copy is taken after the
 * unpacked one and freed at once, so it leaves no hole.
 */
#define RFX_WHOLE_FLOOR (3u << 20)
/* the reader's last read: whole or not, and how long it decompressed */
static int g_rfx_whole;
static u32 g_rfx_unpack_ms;

/* f's n packed bytes decompressed into out: 1 when they were */
static int unpack_rfx(FILE *f, u8 *out, size_t n)
{
	long packed = fseek(f, 0, SEEK_END) ? 0 : ftell(f);
	u8 *in = NULL;
	u64 from;
	int ok;

	g_rfx_whole = 0;
	if (packed > 0 &&
	    heap_free_kb() >= (RFX_WHOLE_FLOOR + (u32)packed) >> 10)
		in = malloc(packed);
	rewind(f);
	if (in && fread(in, 1, packed, f) == (size_t)packed) {
		g_rfx_whole = 1;
		from = osGetTime();
		ok = decompress(out, n, NULL, in, packed);
	} else {
		rewind(f);
		from = osGetTime();
		ok = decompress(out, n, decompressCallback_Stdio, f, 0);
	}
	g_rfx_unpack_ms = (u32)(osGetTime() - from);
	free(in);
	return ok;
}

/*
 * An effect's file: compressed (tools/lz3ds.py, its first byte 0x11) it is
 * decompressed as it is read, so that only what it makes is held. NULL
 * with *size 0 when there is none, or not 0 when the heap had no room.
 */
static u8 *read_rfx(const char *path, size_t *size)
{
	FILE *f = fopen(path, "rb");
	decompressType type;
	size_t n = 0;
	u8 *out = NULL;
	int c;

	*size = 0;
	if (!f) {
		/* not there, or not opened now: tried again later */
		*size = errno != ENOENT;
		return NULL;
	}
	c = fgetc(f);
	rewind(f);
	if (c != DECOMPRESS_LZ11) {
		fclose(f);
		out = read_all(path, size, 0);
		if (!out && !*size)
			*size = 1;
		return out;
	}
	if (decompressHeader(&type, &n, decompressCallback_Stdio, f, 0) >= 0 &&
	    type == DECOMPRESS_LZ11 && n) {
		out = malloc(n);
		if (out && !unpack_rfx(f, out, n)) {
			free(out);
			out = NULL;
		}
	}
	fclose(f);
	*size = n;
	return out;
}

static void rfx_path(int number, char *path, size_t size)
{
	if (number >= WORLD_RFX)
		data_path(path, size, "world/%d.rfx", number - WORLD_RFX);
	else
		data_path(path, size, "spells/%d.rfx", number);
}

/* effect number made from its file's bytes f, which stay the caller's */
static int rfx_load(struct rfx_spell *r, int number, const u8 *f, size_t size)
{
	size_t at = 12, geo_bytes = 0, pass;
	u32 n;
	int ok = 0;

	if (size < 12 || memcmp(f, "XR3F0001", 8))
		goto done;
	memcpy(&n, f + 8, 4);
	for (u32 i = 0; i < n; ++i) {
		u32 t[5];

		if (at + 20 > size)
			goto done;
		memcpy(t, f + at, 20);
		at += 20;
		if (at + t[4] > size)
			goto done;
		if (r->ntex < RFX_TEXTURES) {
			C3D_Tex *tx = &r->tex[r->ntex];
			bool made =
				t[3] > 1 ?
					C3D_TexInitMipmap(tx, t[1], t[2],
							  t[0] ? GPU_RGBA4 :
								 GPU_RGB565) :
					C3D_TexInit(tx, t[1], t[2],
						    t[0] ? GPU_RGBA4 :
							   GPU_RGB565);

			if (made) {
				u32 room = C3D_TexCalcTotalSize(tx->size,
								tx->maxLevel);

				r->bytes += room;
				memcpy(tx->data, f + at,
				       t[4] < room ? t[4] : room);
				C3D_TexFlush(tx);
				C3D_TexSetFilter(tx, GPU_LINEAR, GPU_LINEAR);
			}
			++r->ntex;
		}
		at += t[4];
	}
	if (at + 12 > size)
		goto done;
	memcpy(&r->fps, f + at, 4);
	memcpy(&r->nframes, f + at + 4, 4);
	memcpy(&r->part, f + at + 8, 4);
	at += 12;
	/* twice: first how much there is, then copied */
	for (pass = 0; pass < 2; ++pass) {
		size_t a = at, g = 0;
		u32 k = 0;

		for (u32 fr = 0; fr < r->nframes; ++fr) {
			u32 nb;

			if (pass)
				r->first[fr] = k;
			if (a + 4 > size)
				goto done;
			memcpy(&nb, f + a, 4);
			a += 4;
			for (u32 b = 0; b < nb; ++b) {
				u32 h[4], vb, ib;

				if (a + 48 > size)
					goto done;
				memcpy(h, f + a, 16);
				vb = 16 * h[2];
				ib = 2 * h[3];
				if (a + 48 + vb + ib > size)
					goto done;
				if (pass) {
					struct rfx_batch *x = &r->batch[k];

					x->tex = h[0];
					x->flags = h[1];
					x->b.flags = (h[1] & RFX_ATEST ?
							      B_ATEST :
							      0) |
						     B_VALPHA |
						     (h[1] & RFX_ALPHA4X ?
							      B_ALPHA2X :
							      0);
					x->b.verts = h[2];
					x->b.indices = h[3];
					x->b.voff = (u32)g;
					x->b.ioff = (u32)g + vb;
					memcpy(x->b.org, f + a + 16, 32);
					memcpy(r->geo + g, f + a + 48, vb + ib);
				}
				g += (vb + ib + 15) & ~15u;
				a += 48 + vb + ib + (4 - ib % 4) % 4;
				++k;
			}
		}
		if (!pass) {
			geo_bytes = g;
			r->nbatches = k;
			r->batch = calloc(k ? k : 1, sizeof(*r->batch));
			r->first = calloc(r->nframes + 1, sizeof(*r->first));
			r->geo = geo_bytes ? linearAlloc(geo_bytes) : NULL;
			r->bytes += (u32)geo_bytes;
			if (!r->batch || !r->first || (geo_bytes && !r->geo)) {
				g_rfx_short = 1;
				goto done;
			}
		} else {
			r->first[r->nframes] = k;
		}
	}
	for (u32 fr = r->part; fr < r->nframes; ++fr)
		if (r->first[fr + 1] > r->first[fr]) {
			r->lead_ms = (fr - r->part) * 1000u / r->fps;
			break;
		}
	if (r->geo)
		GSPGPU_FlushDataCache(r->geo, geo_bytes);
	r->number = number;
	ok = 1;
done:
	return ok;
}

/*
 * The effects' files are read by a thread of their own, as a large one
 * takes the card a few hundred milliseconds; the main thread makes each
 * from its bytes (rfx_take()). A slot is the main thread's while free,
 * read, missing or short, and the reader's while wanted. Short is a file
 * the heap had no room for: asked for again after RFX_RETRY_MS.
 */
enum { RFX_FREE, RFX_WANTED, RFX_READ, RFX_MISSING, RFX_SHORT };
#define RFX_RETRY_MS 2000
static u64 g_rfx_retry; /* no reads asked for before it */
#define RFX_ASKS 8
static struct {
	int number;
	u32 state; /* __atomic */
	u8 *file;
	size_t size;
} g_rfx_ask[RFX_ASKS];
static LightEvent g_rfx_event;
static Thread g_rfx_reader;
static int g_rfx_quit; /* __atomic */
/* effects with no file, not asked for again */
#define RFX_NONE 32
static int g_rfx_none[RFX_NONE], g_rfx_nones;
/*
 * Effects played before their file was read, started once it is: as
 * late as the reading took, so they keep time with their sounds
 */
static struct rfx_wait {
	int number;
	u32 caster, id;
	float at[3];
	u64 asked;
} g_rfx_wait[RFX_PLAYS];
/* one asked for longer ago than this is not started when it comes */
#define RFX_LATE_MS 1500
/* a read longer than this is logged, with how long the card was busy */
#define RFX_SLOW_MS 200

static void rfx_reader(void *arg)
{
	(void)arg;
	while (!__atomic_load_n(&g_rfx_quit, __ATOMIC_ACQUIRE)) {
		LightEvent_Wait(&g_rfx_event);
		for (int i = 0; i < RFX_ASKS; ++i) {
			char path[64];
			u32 state = RFX_MISSING;
			u64 asked = osGetTime(), locked;

			if (__atomic_load_n(&g_rfx_ask[i].state,
					    __ATOMIC_ACQUIRE) != RFX_WANTED)
				continue;
			rfx_path(g_rfx_ask[i].number, path, sizeof(path));
			io_lock_first();
			locked = osGetTime();
			g_rfx_ask[i].file = read_rfx(path, &g_rfx_ask[i].size);
			io_unlock();
			if (osGetTime() - asked >= RFX_SLOW_MS) {
				log_line("effect %d: card free in %lu ms, ",
					 g_rfx_ask[i].number,
					 (unsigned long)(locked - asked));
				log_line("read in %lu ms (%s, %lu unpacking)\n",
					 (unsigned long)(osGetTime() - locked),
					 g_rfx_whole ? "whole" : "streamed",
					 (unsigned long)g_rfx_unpack_ms);
			}
			if (g_rfx_ask[i].file)
				state = RFX_READ;
			else if (g_rfx_ask[i].size)
				state = RFX_SHORT;
			__atomic_store_n(&g_rfx_ask[i].state, state,
					 __ATOMIC_RELEASE);
		}
	}
}

static void start_rfx_reader(void)
{
	s32 prio = 0x30;

	LightEvent_Init(&g_rfx_event, RESET_ONESHOT);
	svcGetThreadPriority(&prio, CUR_THREAD_HANDLE);
	/*
	 * above the main thread, on its core: it mostly waits on the card,
	 * and so takes the core only for a moment between its reads
	 */
	g_rfx_reader =
		threadCreate(rfx_reader, NULL, 32 * 1024, prio - 1, 2, false);
	/* the New 3DS's third core, where decompressing slows nothing */
	if (!g_rfx_reader)
		g_rfx_reader = threadCreate(rfx_reader, NULL, 32 * 1024,
					    prio - 1, -2, false);
}

static void stop_rfx_reader(void)
{
	if (!g_rfx_reader)
		return;
	__atomic_store_n(&g_rfx_quit, 1, __ATOMIC_RELEASE);
	LightEvent_Signal(&g_rfx_event);
	threadJoin(g_rfx_reader, U64_MAX);
	threadFree(g_rfx_reader);
	g_rfx_reader = NULL;
	for (int i = 0; i < RFX_ASKS; ++i) {
		free(g_rfx_ask[i].file);
		g_rfx_ask[i].file = NULL;
		g_rfx_ask[i].state = RFX_FREE;
	}
}

static struct rfx_spell *rfx_kept(int number)
{
	for (int i = 0; i < RFX_SPELLS; ++i)
		if (g_rfx[i].first && g_rfx[i].number == number) {
			g_rfx[i].used = ++g_rfx_tick;
			return &g_rfx[i];
		}
	return NULL;
}

/* number made from its file f in a slot of g_rfx, the least used's */
/* the least used effect kept and not playing, or NULL */
static struct rfx_spell *rfx_idle(void)
{
	struct rfx_spell *old = NULL;

	for (int i = 0; i < RFX_SPELLS; ++i) {
		int playing = 0;

		/* a world model's (a home point's crystal) shows always */
		if (!g_rfx[i].first || g_rfx[i].number >= WORLD_RFX)
			continue;
		for (int k = 0; k < RFX_PLAYS; ++k)
			playing |= g_rfx_play[k].s == &g_rfx[i];
		if (!playing && (!old || g_rfx[i].used < old->used))
			old = &g_rfx[i];
	}
	return old;
}

static struct rfx_spell *rfx_make(int number, const u8 *f, size_t size)
{
	struct rfx_spell *old = NULL;
	u64 from = svcGetSystemTick();
	u32 kept = 0;

	for (int i = 0; i < RFX_SPELLS; ++i)
		kept += g_rfx[i].first ? g_rfx[i].bytes : 0;
	/* room made for it: the least used let go while over the budget */
	while (kept + size > RFX_KEPT) {
		struct rfx_spell *idle = rfx_idle();

		if (!idle)
			break;
		kept -= idle->bytes;
		rfx_forget(idle);
	}
	for (int i = 0; i < RFX_SPELLS && !old; ++i)
		if (!g_rfx[i].first)
			old = &g_rfx[i];
	if (!old)
		old = rfx_idle();
	if (!old)
		return NULL;
	rfx_forget(old);
	g_rfx_short = 0;
	if (!rfx_load(old, number, f, size)) {
		rfx_forget(old);
		if (!g_rfx_short)
			return NULL;
		/* no room: the others not playing go, and it is tried again */
		for (int i = 0; i < RFX_SPELLS; ++i) {
			int playing = 0;

			for (int k = 0; k < RFX_PLAYS; ++k)
				playing |= g_rfx_play[k].s == &g_rfx[i];
			if (&g_rfx[i] != old && !playing)
				rfx_forget(&g_rfx[i]);
		}
		log_line("recorded effect %d: no room, others let go\n",
			 number);
		if (!rfx_load(old, number, f, size)) {
			rfx_forget(old);
			return NULL;
		}
	}
	old->used = ++g_rfx_tick;
	log_line("recorded effect %d made in %lu ms\n", number,
		 (unsigned long)((svcGetSystemTick() - from) /
				 (SYSCLOCK_ARM11 / 1000)));
	return old;
}

/*
 * gear.c's room for a character (gear_room_hook): the effects kept and
 * not playing are let go, the least used first; 1 while any of theirs is
 * still to be freed
 */
static int rfx_make_room(void)
{
	struct rfx_spell *idle = rfx_idle();

	for (int i = 0; i < FX_GRAVES; ++i)
		if (g_fx_grave[i].used)
			return 1;
	if (!idle)
		return cap_cells();
	log_line("recorded effect %d let go for a character\n", idle->number);
	rfx_forget(idle);
	return 1;
}

/*
 * Effect number's file there but not read for want of the heap (size
 * bytes of it): every effect waits RFX_RETRY_MS. Said once an effect.
 */
static void rfx_short(int number, size_t size)
{
	static int said[32];
	static u32 n;

	g_rfx_retry = osGetTime() + RFX_RETRY_MS;
	for (u32 i = 0; i < n && i < ARRAY_SIZE(said); ++i)
		if (said[i] == number)
			return;
	said[n++ % ARRAY_SIZE(said)] = number;
	log_line("recorded effect %d: not read (%lu KB), %lu KB heap free, ",
		 number, (unsigned long)(size >> 10), heap_free_kb());
	log_line("%lu KB at most in a block\n",
		 (unsigned long)(heap_largest() >> 10));
}

/*
 * Effect number when it is made, else NULL: then its file is asked for,
 * once, unless it has none
 */
static struct rfx_spell *rfx_spell(int number)
{
	struct rfx_spell *r = rfx_kept(number);
	int free_slot = -1;

	if (r)
		return r;
	for (int i = 0; i < g_rfx_nones && i < RFX_NONE; ++i)
		if (g_rfx_none[i] == number)
			return NULL;
	if (!g_rfx_reader) {
		char path[64];
		size_t size = 0;
		u8 *f;

		rfx_path(number, path, sizeof(path));
		f = read_rfx(path, &size);
		if (!f && !size)
			g_rfx_none[g_rfx_nones++ % RFX_NONE] = number;
		else if (!f)
			rfx_short(number, size);
		if (!f)
			return NULL;
		r = rfx_make(number, f, size);
		free(f);
		return r;
	}
	if (osGetTime() < g_rfx_retry)
		return NULL;
	for (int i = 0; i < RFX_ASKS; ++i) {
		u32 state =
			__atomic_load_n(&g_rfx_ask[i].state, __ATOMIC_ACQUIRE);

		if (state != RFX_FREE && g_rfx_ask[i].number == number)
			return NULL;
		if (state == RFX_FREE && free_slot < 0)
			free_slot = i;
	}
	if (free_slot >= 0) {
		g_rfx_ask[free_slot].number = number;
		__atomic_store_n(&g_rfx_ask[free_slot].state, RFX_WANTED,
				 __ATOMIC_RELEASE);
		LightEvent_Signal(&g_rfx_event);
	}
	return NULL;
}

static void rfx_start(struct rfx_spell *r, u32 caster, u32 id, const float *at,
		      float late)
{
	struct rfx_play *slot = &g_rfx_play[0];

	if (!r->nframes || !r->fps)
		return;
	for (int i = 0; i < RFX_PLAYS; ++i)
		if (!g_rfx_play[i].s) {
			slot = &g_rfx_play[i];
			break;
		}
	slot->s = r;
	slot->caster = caster;
	slot->id = id;
	memcpy(slot->at, at, sizeof(slot->at));
	memcpy(slot->from, place_of(caster) ? place_of(caster) : at,
	       sizeof(slot->from));
	slot->t =
		(r->part < r->nframes ? (float)r->part / r->fps : 0.0f) + late;
}

/*
 * animation number's recorded effect from caster to target id, if its
 * file is here: at once when it is made, else once its file is read
 */
static void rfx_play(int number, u32 caster, u32 id, const float *at)
{
	struct rfx_spell *r = rfx_spell(number);
	struct rfx_wait *w = &g_rfx_wait[0];

	if (r) {
		rfx_start(r, caster, id, at, 0.0f);
		log_line("recorded effect %d: %lu frames\n", number,
			 (unsigned long)r->nframes);
		return;
	}
	for (int i = 0; i < RFX_PLAYS; ++i)
		if (!g_rfx_wait[i].number) {
			w = &g_rfx_wait[i];
			break;
		}
	w->number = number;
	w->caster = caster;
	w->id = id;
	memcpy(w->at, at, sizeof(w->at));
	w->asked = osGetTime();
}

/* the files read since the last frame made, and what waits on them begun */
static void rfx_take(void)
{
	u64 now = osGetTime();

	for (int i = 0; i < RFX_ASKS; ++i) {
		u32 state =
			__atomic_load_n(&g_rfx_ask[i].state, __ATOMIC_ACQUIRE);
		int number = g_rfx_ask[i].number;
		struct rfx_spell *r = NULL;

		if (state != RFX_READ && state != RFX_MISSING &&
		    state != RFX_SHORT)
			continue;
		if (state == RFX_READ)
			r = rfx_make(number, g_rfx_ask[i].file,
				     g_rfx_ask[i].size);
		else if (state == RFX_MISSING)
			g_rfx_none[g_rfx_nones++ % RFX_NONE] = number;
		else
			rfx_short(number, g_rfx_ask[i].size);
		free(g_rfx_ask[i].file);
		g_rfx_ask[i].file = NULL;
		__atomic_store_n(&g_rfx_ask[i].state, RFX_FREE,
				 __ATOMIC_RELEASE);
		for (int k = 0; k < RFX_PLAYS; ++k) {
			struct rfx_wait *w = &g_rfx_wait[k];

			if (w->number != number)
				continue;
			w->number = 0;
			if (r && now - w->asked >= RFX_LATE_MS)
				log_line(
					"recorded effect %d: read %lu ms late, not played\n",
					number,
					(unsigned long)(now - w->asked));
			if (r && now - w->asked < RFX_LATE_MS) {
				rfx_start(r, w->caster, w->id, w->at,
					  (now - w->asked) / 1000.0f);
				log_line("recorded effect %d: %lu ms late\n",
					 number,
					 (unsigned long)(now - w->asked));
			}
		}
	}
}

/*
 * The sounds an animation plays where the spell lands, recorded from the
 * PC client with its effect (fxrec3ds.py's spells/sounds.bin): each
 * sound's milliseconds after it lands. SOUNDS_DUE wait at once.
 */
#define SOUNDS_DUE 16
static struct {
	u64 due;
	u32 se; /* 0: none waiting */
} g_sound_due[SOUNDS_DUE];
static void effect(int number);

/*
 * A player's melee miss, or a hit by a weapon with no recorded sounds:
 * the swing as it lands. A recorded hit plays its weapon's sounds.
 */
#define SWING_SOUND 5054
#define SWING_MS 200
/* monsters nearer than this are heard */
#define MONSTER_HEARD 30.0f

static void sound_later(u32 se, u32 ms)
{
	for (int j = 0; j < SOUNDS_DUE; ++j)
		if (!g_sound_due[j].se) {
			g_sound_due[j].due = osGetTime() + ms;
			g_sound_due[j].se = se;
			return;
		}
}

/*
 * A monster's own sounds (tools/sounds3ds.py's monster_sounds.bin, rows
 * by model) as it attacks, is hit or dies (MONSTER_*): for each of the
 * model's rows of that, one of its choices, as the game picks, its start
 * after (in sixtieths). A choice of 0 is no sound.
 */
enum { MONSTER_ATTACKS, MONSTER_IS_HIT, MONSTER_DIES };
#define MSOUND_ROW 40
#define MSOUND_CHOICES 8

static void monster_sound(u16 model, int action)
{
	static u8 *table;
	static size_t size;
	static int loaded;
	u32 n, lo = 0, hi;

	if (!loaded) {
		loaded = 1;
		table = read_all(DATA_FILE("monster_sounds.bin"), &size, 0);
		if (table && (size < 12 || memcmp(table, "XM3S0001", 8))) {
			free(table);
			table = NULL;
		}
	}
	if (!table)
		return;
	memcpy(&n, table + 8, 4);
	if (12 + (size_t)n * MSOUND_ROW > size)
		return;
	/* the model's first row */
	hi = n;
	while (lo < hi) {
		u32 mid = (lo + hi) / 2;
		u16 m;

		memcpy(&m, table + 12 + mid * MSOUND_ROW, 2);
		if (m < model)
			lo = mid + 1;
		else
			hi = mid;
	}
	for (; lo < n; ++lo) {
		const u8 *row = table + 12 + lo * MSOUND_ROW;
		u16 m, start;
		u32 se;

		memcpy(&m, row, 2);
		if (m != model)
			break;
		if (row[2] != action || !row[3] || row[3] > MSOUND_CHOICES)
			continue;
		memcpy(&start, row + 4, 2);
		memcpy(&se, row + 8 + 4 * (rand() % row[3]), 4);
		if (se)
			sound_later(se, start * 1000u / 60u);
	}
}

/*
 * Entity id's sounds, if it is near enough to hear: a monster's own, a
 * player's its race's and face's voice (as tools/sounds3ds.py numbers it)
 */
#define VOICE 0x8000
#define VOICE_FACES 32
static float distance_to(int i);

static void monster_heard(u32 id, int action)
{
	for (int i = 0; i < XI_ENTITIES; ++i) {
		const struct xi_entity *e = &g_zone.entity[i];

		if (!e->seen || e->id != id)
			continue;
		if (id != g_zone.login->character &&
		    distance_to(i) >= MONSTER_HEARD)
			return;
		if (e->kind == XI_MODEL) {
			monster_sound(e->model, action);
		} else if ((e->kind == XI_PLAYER || e->kind == XI_DRESSED) &&
			   e->race >= 1 && e->race <= 8) {
			u16 voice = e->race * VOICE_FACES +
				    e->look[0] % VOICE_FACES;

			monster_sound(VOICE | voice, action);
		}
		return;
	}
}

static void spell_sounds(int number)
{
	static u8 *table;
	static size_t size;
	static int loaded;
	size_t at = 12;
	u32 n;

	if (!loaded) {
		loaded = 1;
		table = read_all(DATA_FILE("spells/sounds.bin"), &size, 0);
		if (table && (size < 12 || memcmp(table, "XS3S0001", 8))) {
			free(table);
			table = NULL;
		}
	}
	if (!table)
		return;
	memcpy(&n, table + 8, 4);
	for (u32 i = 0; i < n && at + 4 <= size; ++i) {
		u16 head[2];

		memcpy(head, table + at, 4);
		at += 4;
		if (head[0] != number) {
			at += head[1] * 8u;
			continue;
		}
		for (u32 k = 0; k < head[1] && at + 8 <= size; ++k, at += 8) {
			u32 s[2];

			memcpy(s, table + at, 8);
			sound_later(s[1], s[0]);
		}
		return;
	}
}

static void play_due_sounds(void)
{
	u64 now = osGetTime();

	for (int i = 0; i < SOUNDS_DUE; ++i)
		if (g_sound_due[i].se && now >= g_sound_due[i].due) {
			effect((int)g_sound_due[i].se);
			g_sound_due[i].se = 0;
		}
}

/*
 * A recorded batch's blending as the PC's: light added, blended, or none
 * (its texture's alpha then not the PC's to use)
 */
static void rfx_blend(u32 flags)
{
	if (flags & RFX_ADDED)
		C3D_AlphaBlend(GPU_BLEND_ADD, GPU_BLEND_ADD, GPU_SRC_ALPHA,
			       GPU_ONE, GPU_SRC_ALPHA, GPU_ONE);
	else if (flags & RFX_BLENDED)
		C3D_AlphaBlend(GPU_BLEND_ADD, GPU_BLEND_ADD, GPU_SRC_ALPHA,
			       GPU_ONE_MINUS_SRC_ALPHA, GPU_SRC_ALPHA,
			       GPU_ONE_MINUS_SRC_ALPHA);
	else
		C3D_AlphaBlend(GPU_BLEND_ADD, GPU_BLEND_ADD, GPU_ONE, GPU_ZERO,
			       GPU_ONE, GPU_ZERO);
}

/*
 * Models whose drawing was recorded from the PC client (a Home Point
 * crystal with its glow, made by tools/fxrec3ds.py into
 * world/<model>.rfx): the recording loops in the model's place. Whether
 * a model has one is looked for once.
 */
#define WORLD_MODELS 4500
#define WORLD_FX_RANGE 40.0f
static u8 g_world_fx[WORLD_MODELS]; /* 0 not looked for, 1 has, 2 not */

static int world_fx(u16 model)
{
	char path[64];
	FILE *f;

	if (model >= WORLD_MODELS)
		return 0;
	if (!g_world_fx[model]) {
		data_path(path, sizeof(path), "world/%u.rfx", model);
		f = fopen(path, "rb");
		g_world_fx[model] = f ? 1 : 2;
		if (f)
			fclose(f);
	}
	return g_world_fx[model] == 1;
}

static float distance_to(int i);

/* where each entity is drawn, once it has been placed: see glide() */
static float g_shown[XI_ENTITIES][3];
static u8 g_shown_ok[XI_ENTITIES];

static void draw_world_fx(const C3D_Mtx *view, u32 *tris)
{
	u64 now = osGetTime();
	int drew = 0;

	for (int i = 0; i < XI_ENTITIES; ++i) {
		const struct xi_entity *e = &g_zone.entity[i];
		struct rfx_spell *r;
		C3D_Mtx mv = *view;
		u32 fr;

		if (!e->seen || e->hidden || e->kind != XI_MODEL ||
		    !g_shown_ok[i] || !world_fx(e->model) ||
		    distance_to(i) > WORLD_FX_RANGE)
			continue;
		r = rfx_spell(WORLD_RFX + e->model);
		if (!r || !r->nframes || !r->fps)
			continue;
		fr = (u32)(now * r->fps / 1000u % r->nframes);
		Mtx_Translate(&mv, g_shown[i][0], g_shown[i][1], g_shown[i][2],
			      true);
		for (u32 k = r->first[fr]; k < r->first[fr + 1]; ++k) {
			const struct rfx_batch *x = &r->batch[k];

			rfx_blend(x->flags);
			draw_with(&x->b, r->geo, &mv,
				  x->tex < r->ntex ? &r->tex[x->tex] : NULL,
				  tris);
			drew = 1;
		}
	}
	if (drew)
		set_pass(1);
}

/*
 * Where an entity is drawn (on the ground under the server's word: see
 * glide()), as the PC client puts effects on it; NULL for none
 */
static const float *drawn_place(u32 id)
{
	if (id == g_zone.login->character)
		return g_me;
	for (int i = 0; i < XI_ENTITIES; ++i)
		if (g_zone.entity[i].seen && g_zone.entity[i].id == id)
			return g_shown_ok[i] ? g_shown[i] :
					       g_zone.entity[i].pos;
	return NULL;
}

/*
 * A batch's place: on the target, or on the line from the caster to it
 * (RFX_ON_LINE), turned as the line runs
 */
static void rfx_place(C3D_Mtx *mv, u32 flags, const float from[3],
		      const float to[3])
{
	float d[3], f;

	if (!(flags & RFX_ON_LINE)) {
		Mtx_Translate(mv, to[0], to[1], to[2], true);
		return;
	}
	f = (float)((flags >> 8) & 0xFF) / RFX_LINE_STEPS;
	for (int j = 0; j < 3; ++j)
		d[j] = to[j] - from[j];
	Mtx_Translate(mv, from[0] + f * d[0], from[1] + f * d[1],
		      from[2] + f * d[2], true);
	/*
	 * the PC's sprites faced its camera, which looked along the line (+x
	 * as recorded): they turn to face ours; the rest turns with the line
	 */
	if (flags & RFX_FACES_CAMERA) {
		float cam[3];

		forward(cam);
		Mtx_RotateY(mv, -atan2f(cam[2], cam[0]), true);
	} else if (d[0] * d[0] + d[2] * d[2] > 0.01f) {
		Mtx_RotateY(mv, -atan2f(d[2], d[0]), true);
	}
}

static void draw_rfx(const C3D_Mtx *view, u32 *tris)
{
	int drew = 0;

	for (int i = 0; i < RFX_PLAYS; ++i) {
		struct rfx_play *pl = &g_rfx_play[i];
		struct rfx_spell *r = pl->s;
		u32 fr;
		C3D_Mtx mv = *view;

		if (!r)
			continue;
		pl->t += g_dt;
		fr = (u32)(pl->t * r->fps);
		if (drawn_place(pl->id))
			memcpy(pl->at, drawn_place(pl->id), sizeof(pl->at));
		if (drawn_place(pl->caster))
			memcpy(pl->from, drawn_place(pl->caster),
			       sizeof(pl->from));
		if (fr >= r->nframes) {
			pl->s = NULL;
			continue;
		}
		for (u32 k = r->first[fr]; k < r->first[fr + 1]; ++k) {
			const struct rfx_batch *x = &r->batch[k];

			mv = *view;
			rfx_place(&mv, x->flags, pl->from, pl->at);
			rfx_blend(x->flags);
			draw_with(&x->b, r->geo, &mv,
				  x->tex < r->ntex ? &r->tex[x->tex] : NULL,
				  tris);
			drew = 1;
		}
	}
	if (drew)
		set_pass(1);
}

/* each flock's birds where they are now */
static void draw_flocks(const C3D_Mtx *view, u32 *tris)
{
	g_fx_time += g_dt;
	for (u32 i = 0; i < g_nflocks; ++i) {
		struct flock *f = &g_flock[i];

		for (u32 r = 0; r < f->nroutes; ++r) {
			for (int k = 0; k < FLOCK_BIRDS && f->length[r] > 0;
			     ++k) {
				float d = fmodf(g_fx_time * FLOCK_SPEED +
							k * f->length[r] /
								FLOCK_BIRDS,
						f->length[r]);
				u32 n = f->npoints[r];
				const float *p = f->route[r];
				C3D_Mtx mv = *view;

				for (u32 s = 0; s < n; ++s) {
					const float *a = p + 3 * s;
					const float *c = p + 3 * ((s + 1) % n);
					float dx = c[0] - a[0];
					float dy = c[1] - a[1];
					float dz = c[2] - a[2];
					float l = sqrtf(dx * dx + dy * dy +
							dz * dz);
					float u;

					if (d > l && s + 1 < n) {
						d -= l;
						continue;
					}
					u = l > 0 ? fminf(1.0f, d / l) : 0;
					Mtx_Translate(&mv, a[0] + dx * u,
						      a[1] + dy * u,
						      a[2] + dz * u, true);
					Mtx_RotateY(&mv, atan2f(-dz, dx), true);
					break;
				}
				draw_with(&f->batch, f->geo, &mv, &f->tex,
					  tris);
			}
		}
	}
}

/*
 * The Mog House's furniture (tools/furniture3ds.py's furniture.pak):
 * each piece installed in a Mog Safe, ours or, when we visit, the
 * host's, where the game puts it (FFXiMain 0x101cc4f0). The pack's head
 * and index are read once, and a piece's model when it is first drawn.
 * The models stay until the room changes, as the GPU may be drawing
 * them: past FURN_MODELS, more pieces are not drawn.
 */
#define FURN_PAK DATA_FILE("furniture.pak")
#define FURN_MODELS 48
#define FURN_TEXTURES 8
#define FURN_CELL 0.6f
#define FURN_LEVEL 0.1f
#define FURN_WALL 1
#define FURN_SURFACE 2
#define FURN_ON_TABLE 4
#define FURN_POT 8
#define FURN_INSTALLED 0x40
#define FURN_UPSTAIRS 1
/* the room whose downstairs wall places are its own */
#define FURN_OWN_WALLS 289
#define MOG_SAFE 1
#define MOG_SAFE2 9
enum { FURN_DOWN, FURN_DOWN_OWN, FURN_UP, FURN_FLOORS };
struct furn_entry {
	u16 item;
	u8 flags, width, depth, skinned;
	u16 height;
	u32 pad, at, size;
} __attribute__((packed));
struct furn_wall {
	float p[3];
	u32 turn;
};
static struct {
	int tried;
	u32 n, nwalls[FURN_FLOORS];
	float middle[2][2];
	struct furn_wall *wall[FURN_FLOORS];
	struct furn_entry *index;
	u8 *head;
} g_furn;
static struct furn_model {
	u16 item;
	u32 ntex, nbatch;
	C3D_Tex tex[FURN_TEXTURES];
	struct pack_batch *batch;
	u8 *geo;
} g_furn_model[FURN_MODELS];
static u32 g_nfurn_models;

static void furn_free(void)
{
	for (u32 i = 0; i < g_nfurn_models; ++i) {
		struct furn_model *m = &g_furn_model[i];

		for (u32 t = 0; t < m->ntex; ++t)
			C3D_TexDelete(&m->tex[t]);
		free(m->batch);
		linearFree(m->geo);
	}
	memset(g_furn_model, 0, sizeof(g_furn_model));
	g_nfurn_models = 0;
}

static int furn_open(void)
{
	FILE *f;
	u32 n[5], size;

	if (g_furn.tried)
		return g_furn.index != NULL;
	g_furn.tried = 1;
	f = fopen(FURN_PAK, "rb");
	if (!f)
		return 0;
	if (fread(n, 4, 2, f) != 2 || memcmp(n, "XF3F0002", 8) ||
	    fread(n, 4, 4, f) != 4) {
		fclose(f);
		return 0;
	}
	size = 16 + (n[1] + n[2] + n[3]) * sizeof(struct furn_wall) +
	       n[0] * sizeof(struct furn_entry);
	g_furn.head = malloc(size);
	if (!g_furn.head || fread(g_furn.head, 1, size, f) != size) {
		free(g_furn.head);
		g_furn.head = NULL;
		fclose(f);
		return 0;
	}
	fclose(f);
	g_furn.n = n[0];
	memcpy(g_furn.nwalls, n + 1, sizeof(g_furn.nwalls));
	memcpy(g_furn.middle, g_furn.head, 16);
	g_furn.wall[FURN_DOWN] = (struct furn_wall *)(g_furn.head + 16);
	g_furn.wall[FURN_DOWN_OWN] = g_furn.wall[FURN_DOWN] + n[1];
	g_furn.wall[FURN_UP] = g_furn.wall[FURN_DOWN_OWN] + n[2];
	g_furn.index = (struct furn_entry *)(g_furn.wall[FURN_UP] + n[3]);
	log_line("furniture: %lu pieces\n", (unsigned long)n[0]);
	return 1;
}

static const struct furn_entry *furn_entry(u16 item)
{
	u32 lo = 0, hi = g_furn.n;

	while (lo < hi) {
		u32 mid = (lo + hi) / 2;

		if (g_furn.index[mid].item == item)
			return &g_furn.index[mid];
		if (g_furn.index[mid].item < item)
			lo = mid + 1;
		else
			hi = mid;
	}
	return NULL;
}

/* a model as furniture.pak has it: its textures, then its batches */
static int furn_read(struct furn_model *m, const u8 *b, u32 size)
{
	u32 at = 8, geo = 0;

	memcpy(&m->ntex, b, 4);
	memcpy(&m->nbatch, b + 4, 4);
	if (m->ntex > FURN_TEXTURES || !m->nbatch)
		return 0;
	for (u32 t = 0; t < m->ntex; ++t) {
		u32 h[5];

		if (at + 20 > size)
			return 0;
		memcpy(h, b + at, 20);
		at += 20;
		if (at + h[4] > size)
			return 0;
		if (h[3] > 1 ?
			    C3D_TexInitMipmap(&m->tex[t], h[1], h[2],
					      h[0] ? GPU_RGBA4 : GPU_RGB565) :
			    C3D_TexInit(&m->tex[t], h[1], h[2],
					h[0] ? GPU_RGBA4 : GPU_RGB565)) {
			u32 room = C3D_TexCalcTotalSize(m->tex[t].size,
							m->tex[t].maxLevel);

			memcpy(m->tex[t].data, b + at,
			       h[4] < room ? h[4] : room);
			C3D_TexFlush(&m->tex[t]);
			C3D_TexSetFilter(&m->tex[t], GPU_LINEAR, GPU_LINEAR);
		}
		at += (h[4] + 3) & ~3u;
	}
	m->batch = calloc(m->nbatch, sizeof(*m->batch));
	if (!m->batch)
		return 0;
	for (u32 k = 0, scan = at; k < m->nbatch; ++k) {
		u32 h[4];

		if (scan + 48 > size)
			return 0;
		memcpy(h, b + scan, 16);
		scan += 48 + 16 * h[2] + ((2 * h[3] + 3) & ~3u);
		geo += 16 * h[2] + ((2 * h[3] + 3) & ~3u);
		if (scan > size)
			return 0;
	}
	m->geo = linearAlloc(geo);
	if (!m->geo)
		return 0;
	geo = 0;
	for (u32 k = 0; k < m->nbatch; ++k) {
		struct pack_batch *p = &m->batch[k];
		u32 h[4], vb, ib;

		memcpy(h, b + at, 16);
		p->tex = h[0];
		p->flags = h[1] & B_ATEST;
		p->verts = h[2];
		p->indices = h[3];
		memcpy(p->org, b + at + 16, 32);
		at += 48;
		vb = 16 * h[2];
		ib = 2 * h[3];
		memcpy(m->geo + geo, b + at, vb + ib);
		p->voff = geo;
		p->ioff = geo + vb;
		at += vb + ((ib + 3) & ~3u);
		geo += vb + ((ib + 3) & ~3u);
	}
	GSPGPU_FlushDataCache(m->geo, geo);
	return 1;
}

/* an item's model, read the first time; NULL for none */
static struct furn_model *furn_model(const struct furn_entry *e)
{
	struct furn_model *m;
	FILE *f;
	u8 *b;
	int ok;

	for (u32 i = 0; i < g_nfurn_models; ++i)
		if (g_furn_model[i].item == e->item)
			return g_furn_model[i].nbatch ? &g_furn_model[i] : NULL;
	if (g_nfurn_models == FURN_MODELS)
		return NULL;
	m = &g_furn_model[g_nfurn_models++];
	m->item = e->item;
	if (!e->size)
		return NULL;
	b = malloc(e->size);
	f = fopen(FURN_PAK, "rb");
	ok = b && f && !fseek(f, (long)e->at, SEEK_SET) &&
	     fread(b, 1, e->size, f) == e->size && furn_read(m, b, e->size);
	if (f)
		fclose(f);
	free(b);
	if (!ok) {
		log_line("furniture: item %u not read\n", e->item);
		m->nbatch = 0;
		return NULL;
	}
	log_line("furniture: item %u, %lu batches\n", e->item,
		 (unsigned long)m->nbatch);
	return m;
}
