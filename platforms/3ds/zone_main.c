/*
 * A zone viewer for the New 3DS: one FFXI zone, converted on the PC
 * (tools/zone3ds.py), drawn with citro3d. It answers one question: can a
 * client written for the 3DS draw FFXI's zones fast enough.
 *
 * The pack is read whole into linear memory, where the GPU draws its
 * vertices and indices in place. It comes from sdmc:/3ds/xizone/zone.xz3
 * if there is one, else from the RomFS. Each batch's 16-bit positions and
 * texture coordinates are scaled back by uniforms. A cell past the far
 * distance draws its far models.
 *
 * Controls: circle pad moves, C-stick (or ABXY) looks, L and R go down
 * and up, D-pad up and down change speed, D-pad left and right change the
 * far models' distance, ZL turns the characters on and off, ZR brings the
 * animated characters (anim.c) in front of the camera, START quits. A
 * touch of the bottom screen's left half turns the characters' far
 * versions on and off, of its right half changes the draw distance. The
 * bottom screen shows the frame's cost.
 */
#include <3ds.h>
#include <citro3d.h>

#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "anim.h"
#include "chars.h"
#include "gear.h"

#define CLEAR_COLOR 0x8AB4E0FF
#define DISPLAY_TRANSFER_FLAGS                                 \
	(GX_TRANSFER_FLIP_VERT(0) | GX_TRANSFER_OUT_TILED(0) | \
	 GX_TRANSFER_RAW_COPY(0) |                             \
	 GX_TRANSFER_IN_FORMAT(GX_TRANSFER_FMT_RGBA8) |        \
	 GX_TRANSFER_OUT_FORMAT(GX_TRANSFER_FMT_RGB8) |        \
	 GX_TRANSFER_SCALING(GX_TRANSFER_SCALE_NO))
/*
 * 16-bit x, y, z and an unused fourth, 16-bit u, v, then RGBA bytes. The
 * attributes fill the stride exactly: the PICA200 finds each one from the
 * sizes of those before it.
 */
#define VERTEX 16

u32 __ctru_heap_size = 12u << 20;
u32 __ctru_linear_heap_size = 48u << 20;

struct pack_head {
	char magic[8];
	float cam[3], fwd[3], up[3];
	u32 ntex, ncell, nbatch, tex_start, geo_start, geo_bytes;
};

struct pack_tex {
	u32 format, width, height, levels, offset, bytes;
};

struct pack_cell {
	float lo[3], hi[3];
	u32 near_first, near_count, far_first, far_count;
};

struct pack_batch {
	u32 tex, flags, verts, indices, voff, ioff;
	float org[3], scale, uvs[2], uvo[2];
};

enum { B_ATEST = 1, B_BLEND = 2, B_CLAMP = 4 };

static u8 *g_pack;
static const struct pack_head *g_head;
static const struct pack_tex *g_tex_table;
static const struct pack_cell *g_cells;
static const struct pack_batch *g_batches;
static C3D_Tex *g_tex;

static DVLB_s *g_dvlb;
static shaderProgram_s g_prog;
static int g_u_proj, g_u_view, g_u_uv;

static float g_pos[3], g_yaw, g_pitch, g_up; /* g_up: +1 or -1 on y */
static float g_far = 120.0f, g_lod = 64.0f, g_speed = 8.0f;
static int g_chars_on = 1;
static int g_comb; /* the combiner set: 1 textured, 0 not, -1 not known */
static u32 g_cdraws, g_ctris; /* the characters' draws and triangles */
static float g_dt; /* this frame's seconds, for the animated characters */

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

static void load_texture(u32 i)
{
	const struct pack_tex *t = &g_tex_table[i];
	GPU_TEXCOLOR fmt = t->format ? GPU_RGBA4 : GPU_RGB565;
	C3D_Tex *tex = &g_tex[i];
	bool ok;

	if (t->levels > 1)
		ok = C3D_TexInitMipmap(tex, t->width, t->height, fmt);
	else
		ok = C3D_TexInit(tex, t->width, t->height, fmt);
	if (!ok)
		return;
	u32 room = C3D_TexCalcTotalSize(tex->size, tex->maxLevel);

	memcpy(tex->data, g_pack + g_head->tex_start + t->offset,
	       t->bytes < room ? t->bytes : room);
	C3D_TexFlush(tex);
	C3D_TexSetFilter(tex, GPU_LINEAR, GPU_LINEAR);
	if (t->levels > 1)
		C3D_TexSetFilterMipmap(tex, GPU_LINEAR);
	C3D_TexSetWrap(tex, GPU_REPEAT, GPU_REPEAT);
}

static int load_pack(void)
{
	size_t size = 0;

	g_pack = read_all("sdmc:/3ds/xizone/zone.xz3", &size, 1);
	if (!g_pack)
		g_pack = read_all("romfs:/zone.xz3", &size, 1);
	if (!g_pack) {
		printf("no zone pack (%u bytes wanted)\n", (unsigned int)size);
		return 0;
	}
	g_head = (const struct pack_head *)g_pack;
	if (memcmp(g_head->magic, "XZ3P0002", 8)) {
		printf("not a zone pack (XZ3P0002)\n");
		return 0;
	}
	g_tex_table = (const struct pack_tex *)(g_head + 1);
	g_cells = (const struct pack_cell *)(g_tex_table + g_head->ntex);
	g_batches = (const struct pack_batch *)(g_cells + g_head->ncell);
	g_tex = calloc(g_head->ntex, sizeof(*g_tex));
	for (u32 i = 0; i < g_head->ntex; ++i)
		load_texture(i);
	printf("zone: %lu cells, %lu batches, %lu textures, %lu KB\n",
	       g_head->ncell, g_head->nbatch, g_head->ntex,
	       (unsigned long)(size >> 10));
	return 1;
}

static int load_shader(void)
{
	size_t size;
	u32 *bin = read_all("romfs:/zone.shbin", &size, 0);

	if (!bin)
		return 0;
	g_dvlb = DVLB_ParseFile(bin, size);
	shaderProgramInit(&g_prog);
	shaderProgramSetVsh(&g_prog, &g_dvlb->DVLE[0]);
	C3D_BindProgram(&g_prog);
	g_u_proj = shaderInstanceGetUniformLocation(g_prog.vertexShader,
						    "projection");
	g_u_view = shaderInstanceGetUniformLocation(g_prog.vertexShader,
						    "modelView");
	g_u_uv = shaderInstanceGetUniformLocation(g_prog.vertexShader, "uvxf");
	return 1;
}

static void set_attributes(void)
{
	C3D_AttrInfo *a = C3D_GetAttrInfo();

	AttrInfo_Init(a);
	AttrInfo_AddLoader(a, 0, GPU_SHORT, 4);
	AttrInfo_AddLoader(a, 1, GPU_SHORT, 2);
	AttrInfo_AddLoader(a, 2, GPU_UNSIGNED_BYTE, 4);
}

/*
 * Texture times vertex colour, twice over: FFXI's vertex colours hold 0.5
 * for full light.
 */
static void set_combiner(int textured)
{
	C3D_TexEnv *env = C3D_GetTexEnv(0);

	C3D_TexEnvInit(env);
	if (textured) {
		C3D_TexEnvSrc(env, C3D_RGB, GPU_TEXTURE0, GPU_PRIMARY_COLOR, 0);
		C3D_TexEnvFunc(env, C3D_RGB, GPU_MODULATE);
		C3D_TexEnvSrc(env, C3D_Alpha, GPU_TEXTURE0, 0, 0);
		C3D_TexEnvFunc(env, C3D_Alpha, GPU_REPLACE);
	} else {
		C3D_TexEnvSrc(env, C3D_Both, GPU_PRIMARY_COLOR, 0, 0);
		C3D_TexEnvFunc(env, C3D_Both, GPU_REPLACE);
	}
	C3D_TexEnvScale(env, C3D_RGB, GPU_TEVSCALE_2);
}

static void start_camera(void)
{
	const float *f = g_head->fwd;

	memcpy(g_pos, g_head->cam, sizeof(g_pos));
	g_up = g_head->up[1] >= 0.0f ? 1.0f : -1.0f;
	g_yaw = atan2f(f[0], f[2]);
	g_pitch = asinf(fmaxf(-1.0f, fminf(1.0f, f[1] * g_up)));
}

static void forward(float *f)
{
	f[0] = cosf(g_pitch) * sinf(g_yaw);
	f[1] = sinf(g_pitch) * g_up;
	f[2] = cosf(g_pitch) * cosf(g_yaw);
}

static void move(float dt)
{
	circlePosition cp, cs;
	u32 held = hidKeysHeld();
	float f[3], step = g_speed * dt, look = 1.6f * dt;

	hidCircleRead(&cp);
	hidCstickRead(&cs);
	if (abs(cs.dx) > 15)
		g_yaw += look * cs.dx / 150.0f;
	if (abs(cs.dy) > 15)
		g_pitch += look * cs.dy / 150.0f;
	if (held & KEY_X)
		g_pitch += look;
	if (held & KEY_B)
		g_pitch -= look;
	if (held & KEY_Y)
		g_yaw -= look;
	if (held & KEY_A)
		g_yaw += look;
	g_pitch = fmaxf(-1.5f, fminf(1.5f, g_pitch));
	forward(f);
	if (abs(cp.dy) > 15) {
		for (int i = 0; i < 3; ++i)
			g_pos[i] += f[i] * step * cp.dy / 150.0f;
	}
	if (abs(cp.dx) > 15) {
		g_pos[0] += cosf(g_yaw) * step * cp.dx / 150.0f;
		g_pos[2] -= sinf(g_yaw) * step * cp.dx / 150.0f;
	}
	if (held & KEY_R)
		g_pos[1] += g_up * step;
	if (held & KEY_L)
		g_pos[1] -= g_up * step;
}

/* a cell's box against the frustum, in clip space; 1 if it may be seen */
static int visible(const C3D_Mtx *vp, const struct pack_cell *c)
{
	int out[5] = { 0 };

	for (int k = 0; k < 8; ++k) {
		C3D_FVec p = FVec4_New(k & 1 ? c->hi[0] : c->lo[0],
				       k & 2 ? c->hi[1] : c->lo[1],
				       k & 4 ? c->hi[2] : c->lo[2], 1.0f);
		C3D_FVec q = Mtx_MultiplyFVec4(vp, p);

		out[0] += q.x < -q.w;
		out[1] += q.x > q.w;
		out[2] += q.y < -q.w;
		out[3] += q.y > q.w;
		out[4] += q.w < 0.0f; /* behind the eye; far is box_distance */
	}
	for (int i = 0; i < 5; ++i)
		if (out[i] == 8)
			return 0;
	return 1;
}

static float box_distance(const struct pack_cell *c)
{
	float d2 = 0.0f;

	for (int i = 0; i < 3; ++i) {
		float v = g_pos[i] < c->lo[i] ? c->lo[i] - g_pos[i] :
			  g_pos[i] > c->hi[i] ? g_pos[i] - c->hi[i] :
						0.0f;
		d2 += v * v;
	}
	return sqrtf(d2);
}

static void draw_batch(const struct pack_batch *b, const C3D_Mtx *view,
		       u32 *tris)
{
	C3D_BufInfo *buf = C3D_GetBufInfo();
	const u8 *geo = g_pack + g_head->geo_start;
	int textured = b->tex < g_head->ntex && g_tex[b->tex].data;
	GPU_TEXTURE_WRAP_PARAM wrap = b->flags & B_CLAMP ? GPU_CLAMP_TO_EDGE :
							   GPU_REPEAT;
	C3D_Mtx mv = *view;

	Mtx_Translate(&mv, b->org[0], b->org[1], b->org[2], true);
	Mtx_Scale(&mv, b->scale, b->scale, b->scale);
	C3D_FVUnifMtx4x4(GPU_VERTEX_SHADER, g_u_view, &mv);
	C3D_FVUnifSet(GPU_VERTEX_SHADER, g_u_uv, b->uvs[0], b->uvs[1],
		      b->uvo[0], b->uvo[1]);
	if (textured) {
		C3D_TexSetWrap(&g_tex[b->tex], wrap, wrap);
		C3D_TexBind(0, &g_tex[b->tex]);
	}
	if (textured != g_comb) {
		set_combiner(textured);
		g_comb = textured;
	}
	C3D_AlphaTest(b->flags & B_ATEST ? true : false, GPU_GREATER, 0x60);
	BufInfo_Init(buf);
	BufInfo_Add(buf, geo + b->voff, VERTEX, 3, 0x210);
	C3D_DrawElements(GPU_TRIANGLES, b->indices, C3D_UNSIGNED_SHORT,
			 geo + b->ioff);
	*tris += b->indices / 3;
}

static void set_pass(int blended)
{
	if (blended) {
		C3D_DepthTest(true, GPU_GREATER, GPU_WRITE_COLOR);
		C3D_AlphaBlend(GPU_BLEND_ADD, GPU_BLEND_ADD, GPU_SRC_ALPHA,
			       GPU_ONE_MINUS_SRC_ALPHA, GPU_SRC_ALPHA,
			       GPU_ONE_MINUS_SRC_ALPHA);
	} else {
		C3D_DepthTest(true, GPU_GREATER, GPU_WRITE_ALL);
		C3D_AlphaBlend(GPU_BLEND_ADD, GPU_BLEND_ADD, GPU_ONE, GPU_ZERO,
			       GPU_ONE, GPU_ZERO);
	}
}

static void camera(C3D_Mtx *proj, C3D_Mtx *view)
{
	float f[3];
	C3D_FVec eye, at, up;

	forward(f);
	eye = FVec3_New(g_pos[0], g_pos[1], g_pos[2]);
	at = FVec3_New(g_pos[0] + f[0], g_pos[1] + f[1], g_pos[2] + f[2]);
	up = FVec3_New(0.0f, g_up, 0.0f);
	Mtx_LookAt(view, eye, at, up, true);
	Mtx_PerspTilt(proj, C3D_AngleFromDegrees(55.0f), C3D_AspectRatioTop,
		      0.5f, g_far, true);
}

static void render(C3D_RenderTarget *target, const C3D_Mtx *pproj,
		   const C3D_Mtx *pview, u32 *cells, u32 *batches, u32 *tris)
{
	C3D_Mtx proj = *pproj, view = *pview, vp;

	Mtx_Multiply(&vp, &proj, &view);

	C3D_RenderTargetClear(target, C3D_CLEAR_ALL, CLEAR_COLOR, 0);
	C3D_FrameDrawOn(target);
	C3D_FVUnifMtx4x4(GPU_VERTEX_SHADER, g_u_proj, &proj);
	C3D_CullFace(GPU_CULL_NONE);
	g_comb = -1;

	*cells = 0;
	*batches = 0;
	*tris = 0;
	for (int pass = 0; pass < 2; ++pass) {
		set_pass(pass);
		for (u32 i = 0; i < g_head->ncell; ++i) {
			const struct pack_cell *c = &g_cells[i];
			float d = box_distance(c);
			u32 first = d > g_lod ? c->far_first : c->near_first;
			u32 count = d > g_lod ? c->far_count : c->near_count;

			if (d > g_far || !visible(&vp, c))
				continue;
			*cells += !pass;
			for (u32 k = 0; k < count; ++k) {
				const struct pack_batch *b =
					&g_batches[first + k];

				if (!(b->flags & B_BLEND) != !pass)
					continue;
				draw_batch(b, &view, tris);
				++*batches;
			}
		}
		/*
		 * The characters, after the zone's opaque pass. citro3d keeps
		 * each split part until C3D_FrameEnd, so the GPU starts on the
		 * frame only when it ends.
		 */
		if (pass)
			continue;
		C3D_FrameSplit(0);
		g_cdraws = 0;
		g_ctris = 0;
		if (g_chars_on) {
			chars_draw(&proj, &view, &g_cdraws, &g_ctris);
			anim_draw(&proj, &view, &g_cdraws, &g_ctris);
			gear_draw(&proj, &view, &g_cdraws, &g_ctris);
			C3D_FrameSplit(0);
			C3D_BindProgram(&g_prog);
			set_attributes();
			C3D_FVUnifMtx4x4(GPU_VERTEX_SHADER, g_u_proj, &proj);
			g_comb = -1;
		}
	}
}

/*
 * Characters put together from their race and Look (gear.c), when
 * sdmc:/3ds/xinet has tools/gear3ds.py's files and a crowd.txt: a line
 * each, the race, the Look's 9 words, x, y, z and yaw
 * (gear3ds.py --crowd).
 */
static void gear_crowd(void)
{
	FILE *f;
	char line[256];
	u32 id = 0, n = 0, kinds = 0;

	if (!gear_open("sdmc:/3ds/xinet"))
		return;
	f = fopen("sdmc:/3ds/xinet/crowd.txt", "r");
	if (!f)
		return;
	while (fgets(line, sizeof(line), f)) {
		unsigned int race, look[9];
		u16 w[9];
		float at[3], yaw;

		if (sscanf(line, "%u %u %u %u %u %u %u %u %u %u %f %f %f %f",
			   &race, &look[0], &look[1], &look[2], &look[3],
			   &look[4], &look[5], &look[6], &look[7], &look[8],
			   &at[0], &at[1], &at[2], &yaw) != 14)
			continue;
		for (int k = 0; k < 9; ++k)
			w[k] = (u16)look[k];
		gear_set(++id, (int)race, w, at, yaw);
	}
	fclose(f);
	gear_counts(&n, &kinds);
	printf("gear crowd: %lu characters, %lu kinds\n", n, kinds);
}

static void keys(u32 down)
{
	/*
	 * The bottom screen's left half turns the characters' far versions
	 * on and off, its right half changes the draw distance. Neither is
	 * on a button, so Rosalina's menu (L, D-pad down, SELECT) changes
	 * nothing.
	 */
	if (down & KEY_TOUCH) {
		touchPosition t;

		hidTouchRead(&t);
		if (t.px < 160)
			anim_far_on = !anim_far_on;
		else
			g_far = g_far >= 240.0f ? 60.0f : g_far * 2.0f;
	}
	if (down & KEY_DUP)
		g_speed *= 2.0f;
	if (down & KEY_DDOWN)
		g_speed = fmaxf(1.0f, g_speed / 2.0f);
	if (down & KEY_DLEFT)
		g_lod = fmaxf(8.0f, g_lod / 2.0f);
	if (down & KEY_DRIGHT)
		g_lod = fminf(1024.0f, g_lod * 2.0f);
	if (down & KEY_ZL)
		g_chars_on = !g_chars_on;
	if (down & KEY_ZR) {
		/* the animated characters, around a point ten units ahead */
		float f[3], at[3];

		forward(f);
		for (int i = 0; i < 3; ++i)
			at[i] = g_pos[i] + 10.0f * f[i];
		anim_place(at);
	}
}

int main(void)
{
	bool fast = false;
	C3D_RenderTarget *target;
	u64 last = osGetTime();
	u32 frames = 0, cells = 0, batches = 0, tris = 0;
	float ms = 0.0f;
	/*
	 * ticks spent waiting to begin a frame, drawing it, ending it and
	 * posing the characters before it
	 */
	u64 part[4] = { 0 };
	C3D_Mtx proj, view;

	gfxInitDefault();
	consoleInit(GFX_BOTTOM, NULL);
	APT_CheckNew3DS(&fast);
	if (fast)
		osSetSpeedupEnable(true);
	romfsInit();
	/*
	 * A crowd's every draw carries up to 84 uniform vectors of bones:
	 * about 1.4 KB of commands each, past citro3d's default buffer.
	 */
	C3D_Init(4u << 20);
	target = C3D_RenderTargetCreate(240, 400, GPU_RB_RGBA8,
					GPU_RB_DEPTH24_STENCIL8);
	C3D_RenderTargetSetOutput(target, GFX_TOP, GFX_LEFT,
				  DISPLAY_TRANSFER_FLAGS);
	if (!load_shader() || !load_pack()) {
		printf("START quits\n");
		while (aptMainLoop()) {
			hidScanInput();
			if (hidKeysDown() & KEY_START)
				break;
			gspWaitForVBlank();
		}
		goto out;
	}
	chars_load();
	anim_load();
	gear_crowd();
	set_attributes();
	start_camera();

	while (aptMainLoop()) {
		u32 down;
		u64 now = osGetTime();
		float dt = (now - last) / 1000.0f;

		last = now;
		hidScanInput();
		down = hidKeysDown();
		if (down & KEY_START)
			break;
		keys(down);
		g_dt = dt > 0.1f ? 0.1f : dt;
		move(g_dt);

		/*
		 * The characters are posed before the frame begins, while the
		 * GPU still draws the last one.
		 */
		u64 t0 = svcGetSystemTick();

		camera(&proj, &view);
		if (g_chars_on)
			anim_pose(&proj, &view, g_dt),
				gear_pose(&proj, &view, g_dt);
		u64 t1 = svcGetSystemTick();

		C3D_FrameBegin(C3D_FRAME_SYNCDRAW);
		u64 t2 = svcGetSystemTick();

		render(target, &proj, &view, &cells, &batches, &tris);
		u64 t3 = svcGetSystemTick();

		C3D_FrameEnd(0);
		part[3] += t1 - t0;
		part[0] += t2 - t1;
		part[1] += t3 - t2;
		part[2] += svcGetSystemTick() - t3;
		ms += dt * 1000.0f;
		if (++frames == 30) {
			printf("\x1b[2;0H%5.1f fps  %5.1f ms a frame\x1b[K\n"
			       "CPU %5.1f ms  GPU %5.1f ms\x1b[K\n"
			       "%lu cells, %lu draws, %lu triangles\x1b[K\n"
			       "draw distance %.0f, far models %.0f\x1b[K\n"
			       "speed %.0f, at %.1f %.1f %.1f\x1b[K\n"
			       "pose %.1f begin %.1f draw %.1f end %.1f\x1b[K\n"
			       "chars %s, far %s: %lu draws, %lu tris\x1b[K\n"
			       "\ntouch left: far on/off, right: distance\x1b[K\n",
			       1000.0f * frames / ms, ms / frames,
			       C3D_GetProcessingTime(), C3D_GetDrawingTime(),
			       cells, batches, tris, g_far, g_lod, g_speed,
			       g_pos[0], g_pos[1], g_pos[2],
			       part[3] * 1000.0f / SYSCLOCK_ARM11 / frames,
			       part[0] * 1000.0f / SYSCLOCK_ARM11 / frames,
			       part[1] * 1000.0f / SYSCLOCK_ARM11 / frames,
			       part[2] * 1000.0f / SYSCLOCK_ARM11 / frames,
			       g_chars_on ? "on" : "off",
			       anim_far_on ? "on" : "off", g_cdraws, g_ctris);
			frames = 0;
			ms = 0.0f;
			memset(part, 0, sizeof(part));
		}
	}
out:
	C3D_Fini();
	romfsExit();
	gfxExit();
	return 0;
}
