/*
 * The zone viewer's animated character: a pack from tools/char3ds.py,
 * built from the game's files. Each frame the motion's keys are blended
 * between its two nearest frames, every bone's matrix is built from its
 * rotation, offset and scale, parents first, and each batch's bones go
 * to the character shader (chars.v.pica) as uniforms.
 *
 * The pack is read whole into linear memory and drawn in place. It comes
 * from sdmc:/3ds/xizone/char.xc3 if there is one, else from the RomFS.
 */
#include "anim.h"

#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

/* a[4], b[4], u, v (floats), then the two bones' first uniform as bytes */
#define VERTEX 44
#define MAX_BONES 128
/* motion frames a second at speed 1: the game's 30 a second */
#define TICKS 30.0f

struct anim_head {
	char magic[8];
	u32 ntex, nbatch, nbones, frames;
	float speed, root[16];
	u32 tex_start, geo_start, geo_bytes, parents_at, frames_at;
};

struct anim_tex {
	u32 format, width, height, levels, offset, bytes;
};

struct anim_batch {
	u32 tex, flags, verts, indices, voff, ioff, slots, soff;
};

static u8 *g_pack;
static const struct anim_head *g_head;
static const struct anim_batch *g_batches;
static const u32 *g_parents;
static const float *g_frames;
static C3D_Tex *g_tex;
static DVLB_s *g_dvlb;
static shaderProgram_s g_prog;
static int g_u_proj, g_u_view, g_u_bones;
static float g_time; /* in frames */
static float g_world[MAX_BONES][16]; /* D3D row-major, row vectors */
static float g_root[16]; /* where the character stands */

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
	*size = n;
	return p;
}

static void load_texture(C3D_Tex *tex, const struct anim_tex *t)
{
	GPU_TEXCOLOR fmt = t->format ? GPU_RGBA4 : GPU_RGB565;
	u32 room;
	bool ok;

	if (t->levels > 1)
		ok = C3D_TexInitMipmap(tex, t->width, t->height, fmt);
	else
		ok = C3D_TexInit(tex, t->width, t->height, fmt);
	if (!ok)
		return;
	room = C3D_TexCalcTotalSize(tex->size, tex->maxLevel);
	memcpy(tex->data, g_pack + g_head->tex_start + t->offset,
	       t->bytes < room ? t->bytes : room);
	C3D_TexFlush(tex);
	C3D_TexSetFilter(tex, GPU_LINEAR, GPU_LINEAR);
	if (t->levels > 1)
		C3D_TexSetFilterMipmap(tex, GPU_LINEAR);
	C3D_TexSetWrap(tex, GPU_REPEAT, GPU_REPEAT);
}

int anim_load(void)
{
	const struct anim_tex *tt;
	const u8 *geo;
	size_t size = 0;
	u32 *bin;

	g_pack = read_all("sdmc:/3ds/xizone/char.xc3", &size, 1);
	if (!g_pack)
		g_pack = read_all("romfs:/char.xc3", &size, 1);
	bin = read_all("romfs:/chars.shbin", &size, 0);
	if (!g_pack || !bin)
		return 0;
	g_head = (const struct anim_head *)g_pack;
	if (memcmp(g_head->magic, "XC3A0001", 8) ||
	    g_head->nbones > MAX_BONES) {
		printf("not an animated character (XC3A0001)\n");
		g_head = NULL;
		return 0;
	}
	tt = (const struct anim_tex *)(g_head + 1);
	g_batches = (const struct anim_batch *)(tt + g_head->ntex);
	geo = g_pack + g_head->geo_start;
	g_parents = (const u32 *)(geo + g_head->parents_at);
	g_frames = (const float *)(geo + g_head->frames_at);
	memcpy(g_root, g_head->root, sizeof(g_root));
	g_tex = calloc(g_head->ntex, sizeof(*g_tex));
	for (u32 i = 0; i < g_head->ntex; ++i)
		load_texture(&g_tex[i], &tt[i]);

	g_dvlb = DVLB_ParseFile(bin, size);
	shaderProgramInit(&g_prog);
	shaderProgramSetVsh(&g_prog, &g_dvlb->DVLE[0]);
	g_u_proj = shaderInstanceGetUniformLocation(g_prog.vertexShader,
						    "projection");
	g_u_view = shaderInstanceGetUniformLocation(g_prog.vertexShader,
						    "modelView");
	g_u_bones =
		shaderInstanceGetUniformLocation(g_prog.vertexShader, "bones");
	printf("character: %lu bones, %lu frames, %lu batches\n",
	       g_head->nbones, g_head->frames, g_head->nbatch);
	return 1;
}

/* a times b, D3D row-major (a first) */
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

/*
 * A bone's local matrix from its rotation (x, y, z, w), offset and scale,
 * blended between two frames by a: the rotation by normalized lerp.
 */
static void local_of(float *m, const float *f0, const float *f1, float a)
{
	float q[4], t[3], s[3], n = 0.0f, dot = 0.0f, x, y, z, w;

	for (int i = 0; i < 4; ++i)
		dot += f0[i] * f1[i];
	for (int i = 0; i < 4; ++i) {
		q[i] = f0[i] + a * ((dot < 0.0f ? -f1[i] : f1[i]) - f0[i]);
		n += q[i] * q[i];
	}
	n = n > 0.0f ? 1.0f / sqrtf(n) : 1.0f;
	x = q[0] * n;
	y = q[1] * n;
	z = q[2] * n;
	w = q[3] * n;
	for (int i = 0; i < 3; ++i) {
		t[i] = f0[4 + i] + a * (f1[4 + i] - f0[4 + i]);
		s[i] = f0[7 + i] + a * (f1[7 + i] - f0[7 + i]);
	}
	m[0] = (1 - 2 * (y * y + z * z)) * s[0];
	m[1] = 2 * (x * y + z * w) * s[0];
	m[2] = 2 * (x * z - y * w) * s[0];
	m[3] = 0.0f;
	m[4] = 2 * (x * y - z * w) * s[1];
	m[5] = (1 - 2 * (x * x + z * z)) * s[1];
	m[6] = 2 * (y * z + x * w) * s[1];
	m[7] = 0.0f;
	m[8] = 2 * (x * z + y * w) * s[2];
	m[9] = 2 * (y * z - x * w) * s[2];
	m[10] = (1 - 2 * (x * x + y * y)) * s[2];
	m[11] = 0.0f;
	m[12] = t[0];
	m[13] = t[1];
	m[14] = t[2];
	m[15] = 1.0f;
}

static void pose(float dt)
{
	u32 nb = g_head->nbones, frames = g_head->frames, f0, f1;
	float a, local[16];

	g_time += dt * g_head->speed * TICKS;
	g_time = fmodf(g_time, (float)frames);
	f0 = (u32)g_time;
	f1 = (f0 + 1) % frames;
	a = g_time - (float)f0;
	for (u32 k = 0; k < nb; ++k) {
		local_of(local, g_frames + 10 * (f0 * nb + k),
			 g_frames + 10 * (f1 * nb + k), a);
		mat_mul(g_world[k], local, k ? g_world[g_parents[k]] : g_root);
	}
}

static void set_combiner(int textured)
{
	C3D_TexEnv *env = C3D_GetTexEnv(0);

	C3D_TexEnvInit(env);
	C3D_TexEnvSrc(env, C3D_Both,
		      textured ? GPU_TEXTURE0 : GPU_PRIMARY_COLOR, 0, 0);
	C3D_TexEnvFunc(env, C3D_Both, GPU_REPLACE);
}

static void draw_batch(const struct anim_batch *b, u32 *tris)
{
	const u8 *geo = g_pack + g_head->geo_start;
	const u8 *slot = geo + b->soff;
	C3D_FVec *u =
		C3D_FVUnifWritePtr(GPU_VERTEX_SHADER, g_u_bones, 3 * b->slots);
	C3D_BufInfo *buf = C3D_GetBufInfo();
	int textured = b->tex < g_head->ntex && g_tex[b->tex].data;

	/* a slot is 3 rows, one each for world x, y and z */
	for (u32 i = 0; i < b->slots; ++i) {
		const float *m =
			g_world[slot[i] < g_head->nbones ? slot[i] : 0];

		for (int c = 0; c < 3; ++c)
			u[3 * i + c] =
				FVec4_New(m[c], m[4 + c], m[8 + c], m[12 + c]);
	}
	if (textured)
		C3D_TexBind(0, &g_tex[b->tex]);
	set_combiner(textured);
	BufInfo_Init(buf);
	BufInfo_Add(buf, geo + b->voff, VERTEX, 4, 0x3210);
	C3D_DrawElements(GPU_TRIANGLES, b->indices, C3D_UNSIGNED_SHORT,
			 geo + b->ioff);
	*tris += b->indices / 3;
}

void anim_place(const float *at)
{
	if (!g_head)
		return;
	g_root[12] = at[0];
	g_root[14] = at[2];
}

void anim_draw(const C3D_Mtx *proj, const C3D_Mtx *view, float dt, u32 *draws,
	       u32 *tris)
{
	if (!g_head)
		return;
	pose(dt);
	C3D_BindProgram(&g_prog);
	C3D_AttrInfo *a = C3D_GetAttrInfo();

	AttrInfo_Init(a);
	AttrInfo_AddLoader(a, 0, GPU_FLOAT, 4);
	AttrInfo_AddLoader(a, 1, GPU_FLOAT, 4);
	AttrInfo_AddLoader(a, 2, GPU_FLOAT, 2);
	AttrInfo_AddLoader(a, 3, GPU_UNSIGNED_BYTE, 4);
	C3D_FVUnifMtx4x4(GPU_VERTEX_SHADER, g_u_proj, proj);
	C3D_FVUnifMtx4x4(GPU_VERTEX_SHADER, g_u_view, view);
	C3D_AlphaTest(true, GPU_GREATER, 0x45);
	for (u32 i = 0; i < g_head->nbatch; ++i) {
		draw_batch(&g_batches[i], tris);
		++*draws;
	}
}
