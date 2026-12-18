/*
 * The effect recorder, built into the dump tools only (XI_DUMP_TOOLS,
 * tools/build.py host64-dump). It is included by d3d8.c, which owns the
 * state it reads.
 */
/*
 * The effect recorder (FFXI_FXREC=<folder>): while <folder>/rec.go
 * exists, every frame's small 3D draws go to <folder>/rec.bin, for the
 * 3DS port's spell effects, which tools/fxrec3ds.py makes from it.
 * Little-endian:
 *   "FRAM", the frame, its time in milliseconds from the recording's
 *     start, the view and the projection (16 floats each)
 *   "DRAW", the texture (its handle, 0 for none), alpha blend on, its
 *     source and destination, alpha test on and its reference, z write,
 *     texture stage 0's colour and alpha operations, 1 when a vertex
 *     shader placed it (its corners then on the screen: x, y, z over w,
 *     which the frame's view and projection undo), the triangles, then
 *     each corner: x, y, z in the world, u, v (floats), its colour
 *     (D3DCOLOR, 0xFFFFFFFF when the draw has none)
 * and each texture once, the first time it is drawn:
 * <folder>/tex_<handle>.bin, its D3D format, width, height, bytes and its
 * top level's bytes as the game gave them. Draws past FXR_MOST triangles
 * are not effects and are left out, and so are those with a texture the
 * first FXR_BEFORE frames drew: the zone and the characters, there
 * before the effect.
 */
#define FXR_MOST 4096
#define FXR_TEXTURES 4096
#define FXR_BEFORE 30
static const char *g_fxr_dir;
static FILE *g_fxr;
static uint32_t g_fxr_frame, g_fxr_tex[FXR_TEXTURES], g_fxr_ntex;
static uint32_t g_fxr_before[FXR_TEXTURES], g_fxr_nbefore;
static uint64_t g_fxr_start;

static void fxr_word(uint32_t v)
{
	fwrite(&v, 4, 1, g_fxr);
}

static void fxr_present(void)
{
	static int init;
	char path[1024];
	FILE *go;
	int want;

	if (!init)
		init = 1, g_fxr_dir = getenv("FFXI_FXREC");
	if (!g_fxr_dir || !*g_fxr_dir)
		return;
	snprintf(path, sizeof(path), "%s/rec.go", g_fxr_dir);
	go = fopen(path, "rb");
	want = go != NULL;
	if (go)
		fclose(go);
	if (!want) {
		if (g_fxr)
			fclose(g_fxr), g_fxr = NULL;
		return;
	}
	if (!g_fxr) {
		snprintf(path, sizeof(path), "%s/rec.bin", g_fxr_dir);
		g_fxr = fopen(path, "wb");
		g_fxr_frame = 0;
		g_fxr_ntex = 0;
		g_fxr_nbefore = 0;
		g_fxr_start = gfx_now_ns();
		if (!g_fxr)
			return;
	}
	fwrite("FRAM", 4, 1, g_fxr);
	fxr_word(g_fxr_frame++);
	fxr_word((uint32_t)((gfx_now_ns() - g_fxr_start) / 1000000u));
	fwrite(g_dev.cur.xf[2], 4, 16, g_fxr);
	fwrite(g_dev.cur.xf[3], 4, 16, g_fxr);
}

/* a texture's top level, once */
static void fxr_texture(uint32_t handle)
{
	Obj *t = obj(handle), *s0;
	char path[1024];
	uint32_t head[4];
	FILE *f;

	if (!t || !t->nsubs || g_fxr_ntex >= FXR_TEXTURES)
		return;
	for (uint32_t i = 0; i < g_fxr_ntex; ++i)
		if (g_fxr_tex[i] == handle)
			return;
	g_fxr_tex[g_fxr_ntex++] = handle;
	s0 = obj(t->subs[0]);
	if (!s0 || !s0->mem || !s0->size)
		return;
	snprintf(path, sizeof(path), "%s/tex_%08x.bin", g_fxr_dir, handle);
	f = fopen(path, "wb");
	if (!f)
		return;
	head[0] = t->format;
	head[1] = t->width;
	head[2] = t->height;
	head[3] = s0->size;
	fwrite(head, 4, 4, f);
	fwrite(GUEST_PTR(s0->mem), 1, s0->size, f);
	fclose(f);
}

/*
 * A vs.1.1 vertex shader run on the CPU for the recorder, reading its
 * tokens as the back ends' translation does (gfx_hlsl_shaders.c): a
 * register's type in bits 28-30 and number in 0-10, a source's swizzle in
 * 16-23 and modifier in 24-27, a constant relative to a0.x by bit 13, and
 * a destination's mask in 16-19. Scalar operations take their source's w.
 */
enum {
	FXR_TEMP,
	FXR_INPUT,
	FXR_CONST,
	FXR_ADDR,
	FXR_RASTOUT,
	FXR_ATTROUT,
	FXR_TEXCRDOUT
};

struct fxr_vs {
	float r[12][4], v[16][4], pos[4], d[2][4], t[8][4];
	int a0;
	const float (*c)[4];
};

static int fxr_vs_params(uint32_t op)
{
	switch (op) {
	case 0:
		return 0;
	case 1:
	case 6:
	case 7:
	case 14:
	case 15:
	case 16:
	case 19:
	case 78:
	case 79:
		return 2;
	case 2:
	case 3:
	case 5:
	case 8:
	case 9:
	case 10:
	case 11:
	case 12:
	case 13:
	case 17:
	case 20:
	case 21:
	case 22:
	case 23:
	case 24:
		return 3;
	case 4:
		return 4;
	case 81:
		return 5;
	default:
		return -1;
	}
}

static void fxr_vs_src(const struct fxr_vs *m, uint32_t t, int offset,
		       float out[4])
{
	uint32_t type = (t >> 28) & 7, num = (t & 0x7FF) + (uint32_t)offset;
	uint32_t sw = (t >> 16) & 0xFF, mod = (t >> 24) & 0xF;
	const float *reg;
	static const float zero[4];

	if (type == FXR_TEMP && num < 12)
		reg = m->r[num];
	else if (type == FXR_INPUT && num < 16)
		reg = m->v[num];
	else if (type == FXR_CONST) {
		int k = (int)num + (t & 0x2000 ? m->a0 : 0);

		reg = m->c[k < 0 ? 0 : k > 95 ? 95 : k];
	} else
		reg = zero;
	for (int i = 0; i < 4; ++i) {
		float v = reg[(sw >> (2 * i)) & 3];

		out[i] = mod == 1 ? -v : v;
	}
}

static void fxr_vs_dst(struct fxr_vs *m, uint32_t t, const float v[4])
{
	uint32_t type = (t >> 28) & 7, num = t & 0x7FF, mask = (t >> 16) & 0xF;
	float *reg = type == FXR_TEMP && num < 12     ? m->r[num] :
		     type == FXR_RASTOUT && num == 0  ? m->pos :
		     type == FXR_ATTROUT	      ? m->d[num & 1] :
		     type == FXR_TEXCRDOUT && num < 8 ? m->t[num] :
							NULL;

	if (type == FXR_ADDR) {
		m->a0 = (int)v[0];
		return;
	}
	for (int i = 0; reg && i < 4; ++i)
		if (!mask || mask & (1u << i))
			reg[i] = v[i];
}

static void fxr_vs_run(struct fxr_vs *m, const uint32_t *tok, uint32_t ntok)
{
	uint32_t i = 1; /* past the version */

	while (i < ntok && tok[i] != 0x0000FFFFu) {
		uint32_t op = tok[i] & 0xFFFF;
		float a[4], b[4], c[4], out[4] = { 0 };
		const uint32_t *p;
		int n;

		if (op == 0xFFFE) { /* a comment */
			i += 1 + ((tok[i] >> 16) & 0x7FFF);
			continue;
		}
		n = fxr_vs_params(op);
		if (n < 0)
			return;
		if (op == 81 || op == 0) {
			i += 1 + (uint32_t)n;
			continue;
		}
		p = tok + i + 1;
		if (op >= 20 && op <= 24) {
			int rows = op == 20 || op == 22 ? 4 : op == 24 ? 2 : 3;
			int dot3 = op >= 22;

			fxr_vs_src(m, p[1], 0, a);
			for (int r = 0; r < rows; ++r) {
				fxr_vs_src(m, p[2], r, b);
				out[r] = a[0] * b[0] + a[1] * b[1] +
					 a[2] * b[2] +
					 (dot3 ? 0.0f : a[3] * b[3]);
			}
			fxr_vs_dst(m, p[0], out);
			i += 1 + (uint32_t)n;
			continue;
		}
		if (n >= 2)
			fxr_vs_src(m, p[1], 0, a);
		if (n >= 3)
			fxr_vs_src(m, p[2], 0, b);
		if (n >= 4)
			fxr_vs_src(m, p[3], 0, c);
		for (int k = 0; k < 4; ++k)
			switch (op) {
			case 1:
				out[k] = a[k];
				break;
			case 2:
				out[k] = a[k] + b[k];
				break;
			case 3:
				out[k] = a[k] - b[k];
				break;
			case 4:
				out[k] = a[k] * b[k] + c[k];
				break;
			case 5:
				out[k] = a[k] * b[k];
				break;
			case 6:
				out[k] = a[3] == 0.0f ? 1e30f : 1.0f / a[3];
				break;
			case 7:
				out[k] = a[3] == 0.0f ?
						 1e30f :
						 1.0f / sqrtf(fabsf(a[3]));
				break;
			case 8:
				out[k] =
					a[0] * b[0] + a[1] * b[1] + a[2] * b[2];
				break;
			case 9:
				out[k] = a[0] * b[0] + a[1] * b[1] +
					 a[2] * b[2] + a[3] * b[3];
				break;
			case 10:
				out[k] = a[k] < b[k] ? a[k] : b[k];
				break;
			case 11:
				out[k] = a[k] > b[k] ? a[k] : b[k];
				break;
			case 12:
				out[k] = a[k] < b[k] ? 1.0f : 0.0f;
				break;
			case 13:
				out[k] = a[k] >= b[k] ? 1.0f : 0.0f;
				break;
			case 14:
			case 78:
				out[k] = exp2f(a[3]);
				break;
			case 15:
			case 79:
				out[k] = a[3] == 0.0f ? -1e30f :
							log2f(fabsf(a[3]));
				break;
			case 16:
				out[0] = 1.0f,
				out[1] = a[0] > 0.0f ? a[0] : 0.0f,
				out[2] = a[0] > 0.0f && a[1] > 0.0f ?
						 powf(a[1], a[3]) :
						 0.0f,
				out[3] = 1.0f;
				break;
			case 17:
				out[0] = 1.0f, out[1] = a[1] * b[1],
				out[2] = a[2], out[3] = b[3];
				break;
			case 19:
				out[k] = a[k] - floorf(a[k]);
				break;
			default:
				break;
			}
		fxr_vs_dst(m, p[0], out);
		i += 1 + (uint32_t)n;
	}
}

/* where vertex v's element k is in the guest, or 0 */
static uint32_t fxr_at(const GfxDraw *d, int k, uint32_t v, uint32_t up_data,
		       uint32_t up_stride)
{
	if (up_data)
		return up_data + v * up_stride + (uint32_t)d->u.offset[k];
	Obj *b = obj(g_dev.cur.stream[d->vs.el[k].stream]);
	uint32_t stride = g_dev.cur.stride[d->vs.el[k].stream];
	uint32_t at = v * stride + (uint32_t)d->u.offset[k];
	/* what is read there: a colour, a texture's u and v, or x, y, z */
	uint32_t size = k == GFX_R_DIFFUSE ? 4 : k == GFX_R_TEXCOORD0 ? 8 : 12;

	if (!b || !b->mem || !stride || at + size > b->size)
		return 0;
	return b->mem + at;
}

/* the shader's inputs for vertex v, as its registers are declared */
static void fxr_vs_inputs(struct fxr_vs *m, const GfxDraw *d, uint32_t v,
			  uint32_t up_data, uint32_t up_stride)
{
	memset(m, 0, sizeof(*m));
	m->c = (const float (*)[4])d->u.vsc;
	for (int r = 0; r < 16; ++r) {
		uint32_t a = 0, c;

		m->v[r][3] = 1.0f;
		if (d->vs.el[r].used)
			a = fxr_at(d, r, v, up_data, up_stride);
		if (!a)
			continue;
		switch (d->vs.el[r].type) {
		case 0:
		case 1:
		case 2:
		case 3:
			for (int k = 0; k <= d->vs.el[r].type; ++k)
				m->v[r][k] = u2f(rd32(a + 4 * k));
			break;
		case 4:
			c = rd32(a);
			m->v[r][0] = (c >> 16 & 0xFF) / 255.0f;
			m->v[r][1] = (c >> 8 & 0xFF) / 255.0f;
			m->v[r][2] = (c & 0xFF) / 255.0f;
			m->v[r][3] = (c >> 24) / 255.0f;
			break;
		case 5:
			for (int k = 0; k < 4; ++k)
				m->v[r][k] = (float)rd8(a + k);
			break;
		default:
			break;
		}
	}
}

/*
 * the shader run: its corner on the screen (x, y, z over w, u, v) into
 * out, and its colour
 */
static uint32_t fxr_vs_corner(struct fxr_vs *m, const GfxDraw *d, float out[5])
{
	uint32_t cc[4];
	float w;

	fxr_vs_run(m, d->vs_tokens, d->vs_token_count);
	w = m->pos[3] != 0.0f ? m->pos[3] : 1.0f;
	out[0] = m->pos[0] / w;
	out[1] = m->pos[1] / w;
	out[2] = m->pos[2] / w;
	out[3] = m->t[0][0];
	out[4] = m->t[0][1];
	for (int k = 0; k < 4; ++k) {
		float f = m->d[0][k] < 0.0f ? 0.0f :
			  m->d[0][k] > 1.0f ? 1.0f :
					      m->d[0][k];

		cc[k] = (uint32_t)(f * 255.0f + 0.5f);
	}
	return cc[3] << 24 | cc[0] << 16 | cc[1] << 8 | cc[2];
}

/*
 * a corner's colour with the second texture stage's factor taken in: the
 * game tints an effect there (CURRENT times TFACTOR, doubled or more), as
 * its dark smoke; the recording keeps the first stage's only
 */
static uint32_t fxr_tint(uint32_t colour)
{
	const uint32_t *t = g_dev.cur.tss[1];
	uint32_t f = g_dev.cur.rs[60]; /* TFACTOR */
	uint32_t out = 0;

	for (int k = 0; k < 4; ++k) {
		/* D3DTSS_COLOROP and its args, or the alpha's */
		uint32_t op = t[k == 3 ? 4 : 1], a1 = t[k == 3 ? 5 : 2],
			 a2 = t[k == 3 ? 6 : 3];
		uint32_t c = colour >> (8 * k) & 0xFF, x = f >> (8 * k) & 0xFF;

		/* MODULATE, 2X, 4X of CURRENT (1) and TFACTOR (3) */
		int tinted = (a1 == 1 && a2 == 3) || (a1 == 3 && a2 == 1);

		if (op >= 4 && op <= 6 && tinted) {
			c = c * x * (1u << (op - 4)) / 255;
			c = c > 255 ? 255 : c;
		}
		out |= c << (8 * k);
	}
	return out;
}

static void fxr_draw(const GfxDraw *d, uint32_t prim, uint32_t count,
		     uint32_t start, uint32_t indices, uint32_t index_size,
		     uint32_t up_data, uint32_t up_stride)
{
	const float *W = g_dev.cur.xf[24];
	const uint32_t *rs = g_dev.cur.rs;
	int tex = d->vs.el[GFX_R_TEXCOORD0].used &&
		  d->vs.el[GFX_R_TEXCOORD0].type == 1;
	int col = d->vs.el[GFX_R_DIFFUSE].used &&
		  d->vs.el[GFX_R_DIFFUSE].type == 4;
	uint32_t ntri = prim == 4 ? count : prim == 5 || prim == 6 ? count : 0;
	int shader = d->vs.prog && d->vs_tokens;

	if (!g_fxr || d->vs.rhw || !ntri || ntri > FXR_MOST ||
	    (!shader && (!d->vs.el[GFX_R_POSITION].used ||
			 d->vs.el[GFX_R_POSITION].type != 2)))
		return;
	/*
	 * what was there before the effect: noted, not kept (FFXI_FXREC_ALL
	 * keeps it, to study)
	 */
	static int all = -1;

	if (all < 0)
		all = getenv("FFXI_FXREC_ALL") && *getenv("FFXI_FXREC_ALL");
	for (uint32_t i = 0; !all && i < g_fxr_nbefore; ++i)
		if (g_fxr_before[i] == g_dev.cur.tex[0])
			return;
	if (!all && g_fxr_frame <= FXR_BEFORE) {
		if (g_fxr_nbefore < FXR_TEXTURES)
			g_fxr_before[g_fxr_nbefore++] = g_dev.cur.tex[0];
		return;
	}
	if (g_dev.cur.tex[0])
		fxr_texture(g_dev.cur.tex[0]);
	fwrite("DRAW", 4, 1, g_fxr);
	uint32_t head[11] = { g_dev.cur.tex[0],
			      rs[27],
			      rs[19],
			      rs[20],
			      rs[15],
			      rs[24],
			      d->depth.zwrite,
			      g_dev.cur.tss[0][1],
			      g_dev.cur.tss[0][4],
			      (uint32_t)shader,
			      ntri };
	fwrite(head, 4, 11, g_fxr);
	for (uint32_t t = 0; t < ntri; ++t)
		for (int c = 0; c < 3; ++c) {
			/* list, strip (its turns), fan (round its first) */
			uint32_t i = prim == 4 ? 3 * t + c :
				     prim == 5 ? t + c :
				     c	       ? t + c :
						 0;
			uint32_t v = start + i;
			float out[5] = { 0 };
			uint32_t colour = 0xFFFFFFFFu, at;

			if (indices) {
				uint32_t ia = indices + i * index_size;

				v = index_size == 4 ? rd32(ia) : rd16(ia);
				if (!up_data)
					v += g_dev.cur.base_vertex;
			}
			if (shader) {
				static struct fxr_vs m;

				fxr_vs_inputs(&m, d, v, up_data, up_stride);
				colour = fxr_vs_corner(&m, d, out);
				fwrite(out, 4, 5, g_fxr);
				fxr_word(fxr_tint(colour));
				continue;
			}
			at = fxr_at(d, GFX_R_POSITION, v, up_data, up_stride);
			if (at) {
				float x = u2f(rd32(at)), y = u2f(rd32(at + 4));
				float z = u2f(rd32(at + 8));

				out[0] = x * W[0] + y * W[4] + z * W[8] + W[12];
				out[1] = x * W[1] + y * W[5] + z * W[9] + W[13];
				out[2] =
					x * W[2] + y * W[6] + z * W[10] + W[14];
			}
			at = tex ? fxr_at(d, GFX_R_TEXCOORD0, v, up_data,
					  up_stride) :
				   0;
			if (at) {
				out[3] = u2f(rd32(at));
				out[4] = u2f(rd32(at + 4));
			}
			at = col ? fxr_at(d, GFX_R_DIFFUSE, v, up_data,
					  up_stride) :
				   0;
			if (at)
				colour = rd32(at);
			/*
			 * lit, the alpha is the material's diffuse, unless the
			 * vertex colour is its source (COLORVERTEX, COLOR1)
			 */
			if (d->vs.lighting &&
			    !(rs[141] && d->vs.src_diffuse == 1)) {
				float a = u2f(g_dev.cur.mat[3]);

				a = a < 0.0f ? 0.0f : a > 1.0f ? 1.0f : a;
				colour = (colour & 0x00FFFFFFu) |
					 (uint32_t)(a * 255.0f + 0.5f) << 24;
			}
			fwrite(out, 4, 5, g_fxr);
			fxr_word(fxr_tint(colour));
		}
}
