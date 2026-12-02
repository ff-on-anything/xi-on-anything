/*
 * A zone viewer for the New 3DS: one FFXI zone, converted on the PC
 * (tools/zone3ds.py), drawn with citro3d. It answers one question: can a
 * client written for the 3DS draw FFXI's zones fast enough.
 *
 * The pack is read whole into linear memory, where the GPU draws its
 * vertices and indices in place. It comes from sdmc:/3ds/xizone/zone.xz3
 * if there is one, else from the RomFS. Signed in, each zone the server
 * puts us in reads its own (zone_pack()). Each batch's 16-bit positions and
 * texture coordinates are scaled back by uniforms. A cell past the far
 * distance draws its far models.
 *
 * Controls: circle pad moves, C-stick (or ABXY) looks, L and R go down
 * and up, D-pad up and down change speed, D-pad left and right change the
 * far models' distance, ZL turns the characters on and off, ZR brings the
 * animated characters (anim.c) in front of the camera, START logs out
 * (a second START quits at once). A touch of the bottom screen's top
 * strip asks a local server for a zone
 * (ask_zone()), of the rest of its left half turns the characters' far
 * versions on and off, of its right half changes the draw distance. The
 * bottom screen shows the frame's cost.
 *
 * Signed in, walking our character, the buttons are the game's (pad()):
 * the circle pad runs, the C-stick looks, A confirms, B cancels, the
 * D-pad goes from target to target, L autoruns, R opens the keyboard
 * to say a line, SELECT hides the numbers, START logs out.
 */
#include <3ds.h>
#include <citro2d.h>
#include <citro3d.h>

#include <math.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include <malloc.h>

#include "anim.h"
#include "chars.h"
#include "collide.h"
#include "audio.h"
#include "sky.h"
#include "event.h"
#include "gear.h"
#include "homepoint.h"
#include "net/session.h"
#include "ui.h"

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
#define ARRAY_SIZE(a) (sizeof(a) / sizeof((a)[0]))

/*
 * The heap holds the models' motions and the characters' frames; linear
 * memory, for the GPU, the zone's textures and the cells near (as many
 * as fit) and the characters' meshes
 */
u32 __ctru_heap_size = 20u << 20;
u32 __ctru_linear_heap_size = 40u << 20;

static unsigned long heap_free_kb(void)
{
	return (unsigned long)((__ctru_heap_size - mallinfo().uordblks) >> 10);
}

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
/*
 * A leaf of a door the server opens (XZ3P0003): its tag, its hinge, the
 * way it turns, and its batches, which no cell lists
 */
struct pack_door {
	char tag[4];
	float hinge[3], turn;
	u32 first, count;
};

static const struct pack_head *g_head;
static const struct pack_tex *g_tex_table;
static const struct pack_cell *g_cells;
static const struct pack_batch *g_batches;
static const struct pack_door *g_doors;
static u32 g_ndoor;
/* the doors' geometry, read with the pack, from g_door_lo on */
static u8 *g_door_mem;
static u32 g_door_lo;
#define DOOR_LEAVES 256
static float g_door_angle[DOOR_LEAVES];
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

/* texture i, from the pack's texture data */
static void load_texture(u32 i, const u8 *data)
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

	memcpy(tex->data, data + t->offset, t->bytes < room ? t->bytes : room);
	C3D_TexFlush(tex);
	C3D_TexSetFilter(tex, GPU_LINEAR, GPU_LINEAR);
	if (t->levels > 1)
		C3D_TexSetFilterMipmap(tex, GPU_LINEAR);
	C3D_TexSetWrap(tex, GPU_REPEAT, GPU_REPEAT);
}

/* no zone drawn: no cells, no textures */
static const struct pack_head g_no_pack = { .fwd = { 0.0f, 0.0f, 1.0f },
					    .up = { 0.0f, -1.0f, 0.0f } };

/*
 * Each cell's geometry is read from the pack's file when the cell comes
 * near (stream_cells()), and dropped when linear memory runs short: the
 * largest packs (zone 35's 86 MB of geometry) do not fit whole. The pack
 * keeps a cell's batches, and so its geometry, in one run. A thread of
 * its own reads, as the card is slow; the main thread alone allocates
 * and frees.
 */
enum { GEO_OUT, GEO_ASKED, GEO_IN, GEO_FAILED };

struct cell_geo {
	u32 lo, size; /* its bytes in the pack's geometry */
	u8 *mem; /* those bytes in linear memory, once asked for */
	u32 state; /* shared with the reader: state_of(), set_state() */
	u32 used; /* the frame it was last drawn in */
	float d; /* how far from the camera, this frame */
};

#define ASK_MAX 8
/* linear memory kept for the characters and the GPU */
#define GEO_RESERVE (6u << 20)
/* cells this far past the draw distance are read too, before they show */
#define PRELOAD 16.0f
/* the cells read around a character placed, this far from it */
#define NEAR_CELLS 8.0f

static struct cell_geo *g_geo;
static FILE *g_geo_file;
static u32 g_frame, g_geo_bytes;
static u32 g_asked_bytes; /* the bytes asked for since the last log line */
static LightLock g_ask_lock;
static LightEvent g_ask_event;
static u32 g_ask[ASK_MAX], g_asks; /* the cells for the reader, in order */
static int g_reading, g_quit; /* __atomic, as the reader shares them */
static Thread g_reader;

/* the state, seen by the main thread after the bytes the reader read */
static u32 state_of(const struct cell_geo *c)
{
	return __atomic_load_n(&c->state, __ATOMIC_ACQUIRE);
}

static void set_state(struct cell_geo *c, u32 state)
{
	__atomic_store_n(&c->state, state, __ATOMIC_RELEASE);
}

static void reader(void *arg)
{
	(void)arg;
	while (!__atomic_load_n(&g_quit, __ATOMIC_ACQUIRE)) {
		LightEvent_Wait(&g_ask_event);
		for (;;) {
			struct cell_geo *c = NULL;
			int ok;

			LightLock_Lock(&g_ask_lock);
			if (g_asks) {
				c = &g_geo[g_ask[0]];
				memmove(g_ask, g_ask + 1,
					--g_asks * sizeof(g_ask[0]));
				__atomic_store_n(&g_reading, 1,
						 __ATOMIC_RELEASE);
			}
			LightLock_Unlock(&g_ask_lock);
			if (!c)
				break;
			ok = !fseek(g_geo_file, g_head->geo_start + c->lo,
				    SEEK_SET) &&
			     fread(c->mem, 1, c->size, g_geo_file) == c->size;
			GSPGPU_FlushDataCache(c->mem, c->size);
			set_state(c, ok ? GEO_IN : GEO_FAILED);
			__atomic_store_n(&g_reading, 0, __ATOMIC_RELEASE);
		}
	}
}

static void start_reader(void)
{
	s32 prio = 0x30;

	LightLock_Init(&g_ask_lock);
	LightEvent_Init(&g_ask_event, RESET_ONESHOT);
	svcGetThreadPriority(&prio, CUR_THREAD_HANDLE);
	/* below the main thread, on its core: it runs while that waits */
	g_reader = threadCreate(reader, NULL, 16 * 1024, prio + 1, -2, false);
}

static void stop_reader(void)
{
	if (!g_reader)
		return;
	__atomic_store_n(&g_quit, 1, __ATOMIC_RELEASE);
	LightEvent_Signal(&g_ask_event);
	threadJoin(g_reader, U64_MAX);
	threadFree(g_reader);
	g_reader = NULL;
}

/* the reader's cells forgotten, and the one it has finished */
static void stop_reading(void)
{
	LightLock_Lock(&g_ask_lock);
	g_asks = 0;
	LightLock_Unlock(&g_ask_lock);
	while (__atomic_load_n(&g_reading, __ATOMIC_ACQUIRE))
		svcSleepThread(1000000);
}

static void drop_cell(struct cell_geo *c)
{
	linearFree(c->mem);
	g_geo_bytes -= c->size;
	c->mem = NULL;
	c->state = GEO_OUT;
}

/*
 * Room in linear memory for size more bytes: the cells farther than d
 * that the GPU is done with (none drawn in the last two frames) dropped,
 * the farthest first
 */
static int make_room(u32 size, float d)
{
	while (linearSpaceFree() < GEO_RESERVE + size) {
		struct cell_geo *far = NULL;

		for (u32 i = 0; i < g_head->ncell; ++i) {
			struct cell_geo *c = &g_geo[i];

			if (state_of(c) == GEO_IN && c->d > d &&
			    c->used + 2 <= g_frame && (!far || c->d > far->d))
				far = c;
		}
		if (!far)
			return 0;
		drop_cell(far);
	}
	return 1;
}

/* cell i for the reader; 0 when there is no room for it yet */
static int ask(u32 i)
{
	struct cell_geo *c = &g_geo[i];
	int queued = 0;

	if (g_asks >= ASK_MAX || !make_room(c->size, c->d))
		return 0;
	c->mem = linearAlloc(c->size);
	if (!c->mem)
		return 0;
	g_geo_bytes += c->size;
	g_asked_bytes += c->size;
	c->state = GEO_ASKED;
	LightLock_Lock(&g_ask_lock);
	if (g_asks < ASK_MAX) {
		g_ask[g_asks++] = i;
		queued = 1;
	}
	LightLock_Unlock(&g_ask_lock);
	if (!queued) {
		drop_cell(c);
		return 0;
	}
	LightEvent_Signal(&g_ask_event);
	return 1;
}

static void free_pack(void)
{
	stop_reading();
	if (g_door_mem)
		linearFree(g_door_mem);
	g_door_mem = NULL;
	g_ndoor = 0;
	if (g_geo) {
		for (u32 i = 0; i < g_head->ncell; ++i)
			if (g_geo[i].mem)
				drop_cell(&g_geo[i]);
		free(g_geo);
	}
	if (g_geo_file)
		fclose(g_geo_file);
	if (g_pack) {
		for (u32 i = 0; i < g_head->ntex; ++i)
			if (g_tex[i].data)
				C3D_TexDelete(&g_tex[i]);
		free(g_tex);
		free(g_pack);
	}
	g_geo = NULL;
	g_geo_file = NULL;
	g_geo_bytes = 0;
	g_pack = NULL;
	g_tex = NULL;
	g_head = &g_no_pack;
}

/* where each cell's geometry is: from its first batch to its last */
static void find_cells(void)
{
	g_geo = calloc(g_head->ncell, sizeof(*g_geo));
	for (u32 i = 0; i < g_head->ncell; ++i) {
		const struct pack_cell *c = &g_cells[i];
		u32 first = c->near_first;
		u32 end = c->far_first + c->far_count;
		u32 lo = ~0u, hi = 0;

		if (c->near_first + c->near_count > end)
			end = c->near_first + c->near_count;
		for (u32 k = first; k < end; ++k) {
			const struct pack_batch *b = &g_batches[k];

			lo = b->voff < lo ? b->voff : lo;
			if (b->ioff + 2 * b->indices > hi)
				hi = b->ioff + 2 * b->indices;
		}
		g_geo[i].lo = hi ? lo : 0;
		g_geo[i].size = hi ? hi - lo : 0;
		g_geo[i].state = hi ? GEO_OUT : GEO_IN;
	}
}

/*
 * The doors' leaves, after the batches, and their geometry, which is the
 * last of the pack's: read whole, as no cell streams it
 */
static void load_doors(FILE *f)
{
	const u32 *n = (const u32 *)(g_batches + g_head->nbatch);
	u32 lo = ~0u, hi = 0;

	g_ndoor = *n < DOOR_LEAVES ? *n : DOOR_LEAVES;
	g_doors = (const struct pack_door *)(n + 1);
	for (u32 d = 0; d < g_ndoor; ++d) {
		g_door_angle[d] = 0.0f;
		for (u32 k = 0; k < g_doors[d].count; ++k) {
			const struct pack_batch *b =
				&g_batches[g_doors[d].first + k];
			u32 end = b->ioff + 2 * b->indices;

			lo = b->voff < lo ? b->voff : lo;
			hi = end > hi ? end : hi;
		}
	}
	if (hi <= lo) {
		g_ndoor = 0;
		return;
	}
	g_door_lo = lo;
	g_door_mem = linearAlloc(hi - lo);
	if (!g_door_mem || fseek(f, g_head->geo_start + lo, SEEK_SET) ||
	    fread(g_door_mem, 1, hi - lo, f) != hi - lo) {
		if (g_door_mem)
			linearFree(g_door_mem);
		g_door_mem = NULL;
		g_ndoor = 0;
	}
}

/*
 * 1 with path's pack in place of the last one, or 0 with none. Its index
 * and textures are read now, its geometry as it is needed.
 */
static int load_pack(const char *path)
{
	struct pack_head head;
	u8 *tex = NULL;
	u32 tex_bytes;
	FILE *f;

	free_pack();
	f = fopen(path, "rb");
	if (!f || fread(&head, sizeof(head), 1, f) != 1 ||
	    (memcmp(head.magic, "XZ3P0002", 8) &&
	     memcmp(head.magic, "XZ3P0003", 8)) ||
	    head.geo_start < head.tex_start) {
		printf("no zone pack %s\n", path);
		if (f)
			fclose(f);
		return 0;
	}
	tex_bytes = head.geo_start - head.tex_start;
	g_pack = malloc(head.tex_start);
	/* the textures pass through linear memory, where they go */
	tex = linearAlloc(tex_bytes);
	if (!g_pack || !tex || fseek(f, 0, SEEK_SET) ||
	    fread(g_pack, 1, head.tex_start, f) != head.tex_start ||
	    fread(tex, 1, tex_bytes, f) != tex_bytes) {
		printf("zone pack %s: not read\n", path);
		if (tex)
			linearFree(tex);
		free(g_pack);
		g_pack = NULL;
		fclose(f);
		return 0;
	}
	g_head = (const struct pack_head *)g_pack;
	g_tex_table = (const struct pack_tex *)(g_head + 1);
	g_cells = (const struct pack_cell *)(g_tex_table + g_head->ntex);
	g_batches = (const struct pack_batch *)(g_cells + g_head->ncell);
	g_tex = calloc(g_head->ntex, sizeof(*g_tex));
	for (u32 i = 0; i < g_head->ntex; ++i)
		load_texture(i, tex);
	linearFree(tex);
	find_cells();
	if (!memcmp(head.magic, "XZ3P0003", 8))
		load_doors(f);
	g_geo_file = f;
	printf("zone: %lu cells, %lu batches, %lu textures, %lu KB\n",
	       g_head->ncell, g_head->nbatch, g_head->ntex,
	       (unsigned long)(g_head->geo_bytes >> 10));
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

/*
 * The free camera. Left and right take up's sign: a zone whose up is -y
 * (FFXI's) shows +x on the left.
 */
static void move(float dt)
{
	circlePosition cp, cs;
	u32 held = hidKeysHeld();
	float f[3], step = g_speed * dt, look = 1.6f * dt;

	hidCircleRead(&cp);
	hidCstickRead(&cs);
	if (abs(cs.dx) > 15)
		g_yaw += g_up * look * cs.dx / 150.0f;
	if (abs(cs.dy) > 15)
		g_pitch += look * cs.dy / 150.0f;
	if (held & KEY_X)
		g_pitch += look;
	if (held & KEY_B)
		g_pitch -= look;
	if (held & KEY_Y)
		g_yaw -= g_up * look;
	if (held & KEY_A)
		g_yaw += g_up * look;
	g_pitch = fmaxf(-1.5f, fminf(1.5f, g_pitch));
	forward(f);
	if (abs(cp.dy) > 15) {
		for (int i = 0; i < 3; ++i)
			g_pos[i] += f[i] * step * cp.dy / 150.0f;
	}
	if (abs(cp.dx) > 15) {
		g_pos[0] += g_up * cosf(g_yaw) * step * cp.dx / 150.0f;
		g_pos[2] -= g_up * sinf(g_yaw) * step * cp.dx / 150.0f;
	}
	if (held & KEY_R)
		g_pos[1] += g_up * step;
	if (held & KEY_L)
		g_pos[1] -= g_up * step;
}

/*
 * Walking our character (in the zone server's hands): where it stands and
 * which way it faces, the zone server told as it changes (xinet_zone.c
 * sends our place every 400 ms)
 */
static float g_me[3], g_me_yaw;
static int g_walking, g_me_moving;
/* the entity we target (its index, -1 for none), and whether we fight it */
static int g_target = -1, g_engaged;
static int we_are_dead(void);
static void show_health(void);
/* the command menu open, autorun */
static int g_menu, g_autorun;
/* when START asked to log out (0 if not), and the server's logout */
static u64 g_logout_ms;
static int g_leave;
#define LOGOUT_MS 40000
static struct xi_zone g_zone;

/*
 * How fast a character moves and its motion plays, from the server's
 * Speed and SpeedBase (0x00A, 0x00D): Speed tenths of a unit a second,
 * the motion Speed / SpeedBase times its own rate. CatsEyeXI sends 50 and
 * 50; 40 is kept until the server sends any.
 */
static u8 g_me_speed = 40, g_me_speed_base = 40;

static const char NET_STATUS[] =
	"\x1b[11;0Hzone %u: %lu pc %lu npc %lu/%lu mob, speed %u/%u\x1b[K\n";

static float units_a_second(u8 speed)
{
	return (speed ? speed : 40) * 0.1f;
}

static float motion_rate(u8 speed, u8 base)
{
	return speed && base ? (float)speed / base : 1.0f;
}
#define MAX_STEP 2.0f
/*
 * the camera this far behind at first, and the point it looks at this
 * high; L held and the C-stick up and down bring it from NEAREST to
 * FARTHEST; it stays CLEAR above the ground under it
 */
#define FOLLOW 4.5f
#define NEAREST 1.5f
#define FARTHEST 12.0f
#define CLEAR 0.4f
#define CHEST 1.2f
/*
 * ground rising more than CLIMB in the FAR_AHEAD after us is too steep
 * to walk up: stairs rise about as much as they go, cliffs more. Nor is
 * a rise of more than a little onto a face steeper than STEEPEST (its
 * normal's up part) in the AHEAD after us.
 */
#define AHEAD 0.5f
/* with the collision mesh: the most a step goes up, and the knee's height */
#define STEP_UP 0.6f
#define KNEE 0.8f
/* how far ahead a stair's next tread is looked for */
#define STAIR_AHEAD 0.5f
#define STAIR_SLOPE 1.2f
#define FAR_AHEAD 1.0f
#define CLIMB 1.4f
#define STEEPEST 0.5f
/* walls stop us this far off, and are not walls this near a door */
#define BODY 0.5f
#define DOOR_REACH 3.0f
/* a closed door (status 9; 8 is open) fills this much of its doorway */
#define DOOR_WIDTH 1.2f
#define DOOR_CLOSED 9
static float g_follow = FOLLOW;
static int g_zoomed; /* L was held to zoom, so its letting go is not autorun */

static float ground(float x, float y, float z);
static float ray(const float a[3], const float b[3]);
static int near_door(float x, float z);
static float g_flat;

/*
 * The circle pad walks the character the way the camera looks, the
 * C-stick (or ABXY) turns the camera around it, and the camera follows.
 * A step onto ground more than MAX_STEP up or down is not taken: a wall
 * or a cliff. The heading is LandSandBoat's: (cos h, -sin h) in x, z
 * (its worldAngle). Left and right take up's sign, as in move(): FFXI's
 * up is -y, which mirrors them.
 */
/*
 * A step to x, y, z, heading dx, dz, that the zone stops: a wall at
 * chest height within BODY of it (but by a door, which may be open), or
 * ground ahead steeper than stairs. Going down is the MAX_STEP's alone.
 */
static int shut_door(float x, float y, float z);
static void log_line(const char *fmt, ...);

/* where a step was stopped, once a place: to find what stops us */
static void block_log(const char *why, float x, float z, int k, float rise)
{
	static float at[2];

	if (fabsf(x - at[0]) + fabsf(z - at[1]) < 2.0f)
		return;
	at[0] = x;
	at[1] = z;
	log_line("stopped (%s) at %.1f %.1f %.1f, %d ahead rise %.2f\n", why, x,
		 g_me[1], z, k, rise);
}

/*
 * A step at x, z onto ground h steeper than a floor is let on stairs
 * but not up or down a cliff. Both are steep in places, but stairs rise
 * no more than STAIR_SLOPE on the whole: the ground ahead of them is
 * looked at twice, STAIR_AHEAD and twice that further on.
 */
static int cliff(float x, float z, float dx, float dz, float h)
{
	float w = h;

	if (col_floor(x, g_me[1], z, STEP_UP, 0, &w) && fabsf(w - h) < 0.05f)
		return 0;
	for (int k = 1; k <= 2; ++k) {
		float d = k * STAIR_AHEAD, most = d * STAIR_SLOPE;

		if (!col_floor(x + dx * d, h, z + dz * d, most + 0.1f, 1, &w) ||
		    fabsf(w - h) > most) {
			block_log("cliff", x, z, k, (w - h) * g_up);
			return 1;
		}
	}
	return 0;
}

static int blocked(float x, float y, float z, float dx, float dz)
{
	float a[3] = { g_me[0], g_me[1] + CHEST * g_up, g_me[2] };
	float b[3] = { x + dx * BODY, y + CHEST * g_up, z + dz * BODY };

	if (g_zone.in_mog_house)
		return 0;
	/*
	 * the game's collision mesh: no floor within a step up is a wall
	 * or a cliff, and so is what the body meets at the knee or chest
	 */
	if (col_ready()) {
		float h, knee = KNEE * g_up;

		if (!col_floor(x, g_me[1], z, STEP_UP, 1, &h)) {
			block_log("no floor", x, z, 0, 0.0f);
			return 1;
		}
		if (shut_door(x, h, z) || cliff(x, z, dx, dz, h))
			return 1;
		a[1] = g_me[1] + knee;
		b[1] = h + knee;
		if (col_ray(a, b, 0) < 1.0f) {
			block_log("knee", x, z, 0, (h - g_me[1]) * g_up);
			return 1;
		}
		a[1] = g_me[1] + CHEST * g_up;
		b[1] = h + CHEST * g_up;
		if (col_ray(a, b, 0) < 1.0f) {
			block_log("chest", x, z, 0, (h - g_me[1]) * g_up);
			return 1;
		}
		return 0;
	}
	float rise =
		(ground(g_me[0] + dx * AHEAD, g_me[1], g_me[2] + dz * AHEAD) -
		 g_me[1]) *
		g_up;
	float far_rise;

	if (rise > 0.2f && g_flat < STEEPEST)
		return 1;
	far_rise = (ground(g_me[0] + dx * FAR_AHEAD, g_me[1],
			   g_me[2] + dz * FAR_AHEAD) -
		    g_me[1]) *
		   g_up;
	if (far_rise > CLIMB)
		return 1;
	(void)y;
	return !near_door(x, z) && ray(a, b) < 1.0f;
}

static void walk(float dt)
{
	circlePosition cp, cs;
	float f[3], look = 1.6f * dt;

	hidCircleRead(&cp);
	hidCstickRead(&cs);
	if (hidKeysHeld() & KEY_L) {
		if (abs(cs.dy) > 15) {
			g_follow -= 6.0f * dt * cs.dy / 150.0f;
			g_follow = fmaxf(NEAREST, fminf(FARTHEST, g_follow));
			g_zoomed = 1;
		}
	} else {
		float was = g_pitch;

		if (abs(cs.dx) > 15)
			g_yaw += g_up * look * cs.dx / 150.0f;
		if (abs(cs.dy) > 15)
			g_pitch += look * cs.dy / 150.0f;
		g_pitch = fmaxf(-1.2f, fminf(1.2f, g_pitch));
		/*
		 * looking up lowers the camera: into the ground, it stops
		 * there. Looking down lifts it, so that is always let.
		 */
		forward(f);
		if (g_pitch > was) {
			float y = g_me[1] - g_follow * f[1] + CHEST * g_up;
			float h = ground(g_me[0] - g_follow * f[0], g_me[1],
					 g_me[2] - g_follow * f[2]);

			if ((y - h) * g_up < CLEAR)
				g_pitch = was;
		}
	}
	g_pitch = fmaxf(-1.2f, fminf(1.2f, g_pitch));
	/* autorun: straight ahead, until the stick is pushed */
	if (g_autorun && (abs(cp.dx) > 15 || abs(cp.dy) > 15))
		g_autorun = 0;
	else if (g_autorun)
		cp.dy = 150;
	/*
	 * running while the stick is pushed, standing when let go, and
	 * while logging out, which moving cancels
	 */
	g_me_moving = !g_logout_ms && !we_are_dead() &&
		      (abs(cp.dx) > 15 || abs(cp.dy) > 15);
	if (g_me_moving) {
		float dx = cp.dx / 150.0f, dy = cp.dy / 150.0f;
		float vx = sinf(g_yaw) * dy + g_up * cosf(g_yaw) * dx;
		float vz = cosf(g_yaw) * dy - g_up * sinf(g_yaw) * dx;
		float n = sqrtf(vx * vx + vz * vz), step, x, z, y;

		step = units_a_second(g_me_speed) * dt *
		       fminf(1.0f, sqrtf(dx * dx + dy * dy));
		x = g_me[0] + vx / n * step;
		z = g_me[2] + vz / n * step;
		y = ground(x, g_me[1], z);
		if (col_ready())
			col_floor(x, g_me[1], z, STEP_UP, 1, &y);
		if (fabsf(y - g_me[1]) <= MAX_STEP &&
		    !blocked(x, y, z, vx / n, vz / n)) {
			g_me[0] = x;
			g_me[1] = y;
			g_me[2] = z;
		}
		g_me_yaw = atan2f(-vz, vx);
		memcpy(g_zone.pos, g_me, sizeof(g_me));
		g_zone.yaw = g_me_yaw;
	} else if (g_engaged && g_target >= 0) {
		/* facing what we fight: the server hits only what we face */
		const float *t = g_zone.entity[g_target].pos;

		g_me_yaw = atan2f(-(t[2] - g_me[2]), t[0] - g_me[0]);
		g_zone.yaw = g_me_yaw;
	}
	/* the camera behind, looking at the character's chest */
	forward(f);
	for (int i = 0; i < 3; ++i)
		g_pos[i] = g_me[i] - g_follow * f[i];
	g_pos[1] += CHEST * g_up;
	/* in front of what stands between it and us */
	{
		float chest[3] = { g_me[0], g_me[1] + CHEST * g_up, g_me[2] };
		float k = col_ready() ? col_ray(chest, g_pos, 1) :
					ray(chest, g_pos);

		if (k < 1.0f) {
			k = fmaxf(0.1f, k * g_follow - CLEAR) / g_follow;
			for (int i = 0; i < 3; ++i)
				g_pos[i] = chest[i] + (g_pos[i] - chest[i]) * k;
		}
	}
	/* never under the ground it is over */
	{
		float h = ground(g_pos[0], g_me[1], g_pos[2]);

		if ((g_pos[1] - h) * g_up < CLEAR)
			g_pos[1] = h + CLEAR * g_up;
	}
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

/* where the pack's geometry would start in memory, for cell i's batches */
static const u8 *cell_base(u32 i)
{
	return g_geo[i].mem - g_geo[i].lo;
}

/* the nearest cells not read yet, for the reader, nearest first */
static void stream_cells(void)
{
	u32 want[ASK_MAX];
	int n = 0;

	++g_frame;
	for (u32 i = 0; i < g_head->ncell; ++i) {
		struct cell_geo *c = &g_geo[i];
		int k;

		c->d = box_distance(&g_cells[i]);
		if (state_of(c) != GEO_OUT || c->d > g_far + PRELOAD)
			continue;
		for (k = n; k > 0 && g_geo[want[k - 1]].d > c->d; --k)
			if (k < ASK_MAX)
				want[k] = want[k - 1];
		if (k < ASK_MAX) {
			want[k] = i;
			n += n < ASK_MAX;
		}
	}
	for (int k = 0; k < n && ask(want[k]); ++k)
		;
}

/*
 * The cells around x, z read before going on, at most 3 s: the ground
 * under a character placed there is in them
 */
static void read_near(float x, float z)
{
	u64 until = osGetTime() + 3000;
	int waiting = 1;

	while (waiting && osGetTime() < until) {
		waiting = 0;
		for (u32 i = 0; i < g_head->ncell; ++i) {
			const struct pack_cell *c = &g_cells[i];
			struct cell_geo *g = &g_geo[i];

			if (x < c->lo[0] - NEAR_CELLS ||
			    x > c->hi[0] + NEAR_CELLS ||
			    z < c->lo[2] - NEAR_CELLS ||
			    z > c->hi[2] + NEAR_CELLS)
				continue;
			g->d = 0.0f;
			if (state_of(g) == GEO_OUT)
				ask(i);
			if (state_of(g) == GEO_OUT || state_of(g) == GEO_ASKED)
				waiting = 1;
		}
		if (waiting)
			svcSleepThread(5000000);
	}
}

/* geo: where the pack's geometry would start, for the batch's cell */
static void draw_batch(const struct pack_batch *b, const u8 *geo,
		       const C3D_Mtx *view, u32 *tris)
{
	C3D_BufInfo *buf = C3D_GetBufInfo();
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

/*
 * The GPU draws about 6000 of the zone's triangles a millisecond. Past
 * TRI_BUDGET a frame, the far models' distance and the draw distance
 * shrink by g_scale, and grow back when there is room. The cells are
 * still read out to the full distance.
 */
#define TRI_BUDGET 110000
#define SCALE_MIN 0.3f
static float g_scale = 1.0f;

static void fit_budget(u32 tris)
{
	if (tris > TRI_BUDGET)
		g_scale = fmaxf(SCALE_MIN, g_scale * 0.93f);
	else if (tris < TRI_BUDGET * 4 / 5)
		g_scale = fminf(1.0f, g_scale * 1.02f);
}

static void standins(const C3D_Mtx *view);

/*
 * A door's leaves turn on their hinges as the server opens it (status 8)
 * and shuts it: its entity is the one between them. A leaf turns
 * DOOR_OPEN in DOOR_SECONDS.
 */
#define DOOR_OPEN 1.5707963f
#define DOOR_SECONDS 0.6f
#define DOOR_OPENED 8
#define LEAF_REACH 2.0f
static void draw_doors(const C3D_Mtx *view, int pass, u32 *tris)
{
	for (u32 d = 0; d < g_ndoor; ++d) {
		const struct pack_door *door = &g_doors[d];
		const float *h = door->hinge;
		float *a = &g_door_angle[d], dx, dz;
		int open = 0;
		C3D_Mtx mv = *view;

		for (int i = 0; i < XI_ENTITIES && !pass; ++i) {
			const struct xi_entity *e = &g_zone.entity[i];

			if (!e->seen || e->kind != XI_OTHER ||
			    fabsf(e->pos[1] - h[1]) > 3.0f)
				continue;
			dx = e->pos[0] - h[0];
			dz = e->pos[2] - h[2];
			if (dx * dx + dz * dz < LEAF_REACH * LEAF_REACH) {
				open = e->status == DOOR_OPENED;
				break;
			}
		}
		if (!pass) {
			float step = g_dt * DOOR_OPEN / DOOR_SECONDS;

			*a = open ? fminf(DOOR_OPEN, *a + step) :
				    fmaxf(0.0f, *a - step);
		}
		dx = h[0] - g_pos[0];
		dz = h[2] - g_pos[2];
		if (dx * dx + dz * dz > g_far * g_far)
			continue;
		Mtx_Translate(&mv, h[0], h[1], h[2], true);
		Mtx_RotateY(&mv, door->turn * *a, true);
		Mtx_Translate(&mv, -h[0], -h[1], -h[2], true);
		for (u32 k = 0; k < door->count; ++k) {
			const struct pack_batch *b =
				&g_batches[door->first + k];

			if (!(b->flags & B_BLEND) != !pass)
				continue;
			draw_batch(b, g_door_mem - g_door_lo, &mv, tris);
		}
	}
}

/* Vana'diel's hour, 0 to 24: an hour is 144 Earth seconds from its epoch */
static float vana_hour(void)
{
	double s = g_zone.vana_seconds +
		   (double)(xi_ms() - g_zone.vana_ms) / 1000.0;

	return (float)fmod(s / 144.0, 24.0);
}

static u8 mix(unsigned int a, unsigned int b, int shift, float k)
{
	int x = a >> shift & 0xFF, y = b >> shift & 0xFF;

	return (u8)(x + (y - x) * k);
}

/* the sky's colour up of the way overhead (0 at the horizon, 1 above) */
static u32 sky_colour(const unsigned int *c, const float *h, float up)
{
	unsigned int a = c[0], b = c[0];
	float k = 0.0f;

	for (int i = 0; i + 1 < SKY_COLOURS; ++i) {
		if (up < h[i])
			break;
		a = c[i];
		b = c[i + 1];
		k = h[i + 1] > h[i] ? (up - h[i]) / (h[i + 1] - h[i]) : 1.0f;
	}
	k = fminf(1.0f, k);
	return C2D_Color32(mix(a, b, 16, k), mix(a, b, 8, k), mix(a, b, 0, k),
			   255);
}

/*
 * The sky behind the zone, in bands across the screen: each row looks
 * as far up as the camera's pitch and its place on the screen make it
 * (55 degrees from the top row to the bottom). Nothing is written to
 * the depth buffer, so the zone draws over it all.
 */
#define SKY_BANDS 16

static void sky(C3D_RenderTarget *target)
{
	unsigned int c[SKY_COLOURS];
	float h[SKY_COLOURS], half = tanf(C3D_AngleFromDegrees(27.5f));
	float band = 240.0f / SKY_BANDS;

	if (!g_zone.vana_ms || !sky_at(vana_hour(), "fine", c, h))
		return;
	C2D_Prepare();
	C2D_SceneBegin(target);
	C3D_DepthTest(false, GPU_ALWAYS, GPU_WRITE_COLOR);
	for (int k = 0; k < SKY_BANDS; ++k) {
		float y0 = k * band, y1 = y0 + band;
		float e0 = g_pitch + atanf((120.0f - y0) / 120.0f * half);
		float e1 = g_pitch + atanf((120.0f - y1) / 120.0f * half);
		u32 top = sky_colour(c, h, e0 / 1.5707963f);
		u32 bottom = sky_colour(c, h, e1 / 1.5707963f);

		C2D_DrawRectangle(0.0f, y0, 0.0f, 400.0f, band, top, top,
				  bottom, bottom);
	}
	C2D_Flush();
	C3D_BindProgram(&g_prog);
	set_attributes();
	for (int i = 1; i < 6; ++i)
		C3D_TexEnvInit(C3D_GetTexEnv(i));
}

static void render(C3D_RenderTarget *target, const C3D_Mtx *pproj,
		   const C3D_Mtx *pview, u32 *cells, u32 *batches, u32 *tris)
{
	C3D_Mtx proj = *pproj, view = *pview, vp;
	float lod = g_lod * g_scale, draw = g_far * g_scale;

	Mtx_Multiply(&vp, &proj, &view);

	C3D_RenderTargetClear(target, C3D_CLEAR_ALL, CLEAR_COLOR, 0);
	C3D_FrameDrawOn(target);
	sky(target);
	C3D_FVUnifMtx4x4(GPU_VERTEX_SHADER, g_u_proj, &proj);
	C3D_CullFace(GPU_CULL_NONE);
	g_comb = -1;

	*cells = 0;
	*batches = 0;
	*tris = 0;
	for (int pass = 0; pass < 2; ++pass) {
		set_pass(pass);
		/* the Mog House's room is not in the town's pack: not drawn */
		for (u32 i = 0; !g_zone.in_mog_house && i < g_head->ncell;
		     ++i) {
			const struct pack_cell *c = &g_cells[i];
			float d = g_geo[i].d;
			u32 first = d > lod ? c->far_first : c->near_first;
			u32 count = d > lod ? c->far_count : c->near_count;

			if (d > draw || state_of(&g_geo[i]) != GEO_IN ||
			    !visible(&vp, c))
				continue;
			*cells += !pass;
			g_geo[i].used = g_frame;
			for (u32 k = 0; k < count; ++k) {
				const struct pack_batch *b =
					&g_batches[first + k];

				if (!(b->flags & B_BLEND) != !pass)
					continue;
				draw_batch(b, cell_base(i), &view, tris);
				++*batches;
			}
		}
		if (!g_zone.in_mog_house)
			draw_doors(&view, pass, tris);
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
			set_pass(0);
			standins(&view);
			g_comb = -1;
		}
	}
}

/*
 * The map on the bottom screen (Y, the game's Map): the zone seen from
 * just above our character's head, so that roofs and ceilings are left
 * out, north up, and a marker for each character. It is
 * drawn every MAP_EVERY frames, from the far models. While it shows, the
 * text goes to a console of its own that no screen shows.
 */
#define MAP_HALF 24.0f /* half the map's height, in units */
#define MAP_ABOVE 4.0f /* how far above our feet it is seen from */
#define MAP_RANGE 50.0f /* the cells drawn on it, this near the camera */
#define MAP_EVERY 3
#define MAP_TRANSFER_FLAGS                                     \
	(GX_TRANSFER_FLIP_VERT(0) | GX_TRANSFER_OUT_TILED(0) | \
	 GX_TRANSFER_RAW_COPY(0) |                             \
	 GX_TRANSFER_IN_FORMAT(GX_TRANSFER_FMT_RGBA8) |        \
	 GX_TRANSFER_OUT_FORMAT(GX_TRANSFER_FMT_RGB565) |      \
	 GX_TRANSFER_SCALING(GX_TRANSFER_SCALE_NO))
/* the markers' colours, as the GPU's constant takes them: 0xAABBGGRR */
#define MAP_ME 0xFFFFFFFF
#define MAP_PLAYER 0xFFFFA040
#define MAP_NPC 0xFF40E040
#define MAP_MONSTER 0xFF3030F0
#define MAP_TARGET 0xFF00FFFF
#define MAP_CRYSTAL 0xFFFFE020

static C3D_RenderTarget *g_map_target;
static PrintConsole *g_text, g_hidden;
static int g_map;
static u8 *g_marker; /* a triangle pointing along x, as zone vertices */

/* a few vertices of one colour, at a place, turned and scaled */
static void shape(const C3D_Mtx *view, const u8 *vertices, int n,
		  const float at[3], float yaw, float size, u32 colour)
{
	C3D_BufInfo *buf = C3D_GetBufInfo();
	C3D_TexEnv *env = C3D_GetTexEnv(0);
	C3D_Mtx mv = *view;

	Mtx_Translate(&mv, at[0], at[1], at[2], true);
	Mtx_RotateY(&mv, yaw, true);
	Mtx_Scale(&mv, size, size, size);
	C3D_FVUnifMtx4x4(GPU_VERTEX_SHADER, g_u_view, &mv);
	C3D_TexEnvInit(env);
	C3D_TexEnvSrc(env, C3D_Both, GPU_CONSTANT, 0, 0);
	C3D_TexEnvFunc(env, C3D_Both, GPU_REPLACE);
	C3D_TexEnvColor(env, colour);
	BufInfo_Init(buf);
	BufInfo_Add(buf, vertices, VERTEX, 3, 0x210);
	C3D_DrawArrays(GPU_TRIANGLES, 0, n);
}

static void marker(const C3D_Mtx *view, const float at[3], float yaw,
		   float size, u32 colour)
{
	shape(view, g_marker, 3, at, yaw, size, colour);
}

/*
 * A home point's crystal is an effect, which is not drawn here: a
 * turning diamond stands in for it, by the NPC's name
 */
static int crystal(const struct xi_entity *e)
{
	return !strncmp(e->name, "Home Point", 10) ||
	       !strncmp(e->name, "HomePoint", 9);
}

static void standins(const C3D_Mtx *view)
{
	static u8 *diamond;
	/* its top and bottom, then the four round its middle */
	static const short tip[6][3] = {
		{ 0, 2, 0 }, { 0, -2, 0 }, { 1, 0, 0 },
		{ 0, 0, 1 }, { -1, 0, 0 }, { 0, 0, -1 },
	};
	float spin = (float)(osGetTime() % 4000) * 6.2831853f / 4000.0f;

	if (!diamond) {
		short (*v)[8] = linearAlloc(24 * 16);

		if (!v)
			return;
		memset(v, 0, 24 * 16);
		for (int k = 0; k < 8; ++k) {
			int side = k >> 1;
			int corner[3] = { k & 1, 2 + side, 2 + (side + 1) % 4 };

			for (int c = 0; c < 3; ++c)
				memcpy(v[3 * k + c], tip[corner[c]], 6);
		}
		GSPGPU_FlushDataCache(v, 24 * 16);
		diamond = (u8 *)v;
	}
	for (int i = 0; i < XI_ENTITIES; ++i) {
		const struct xi_entity *e = &g_zone.entity[i];
		float at[3] = { e->pos[0], e->pos[1] + 1.6f * g_up, e->pos[2] };

		if (e->seen && !e->hidden && crystal(e))
			shape(view, diamond, 24, at, spin, 0.4f, MAP_CRYSTAL);
	}
}

/*
 * Names over heads on the top screen (citro2d, the system's font): of
 * the characters within NAME_RANGE, and always of the target, with a
 * marker over it. Positions go through the projection the top screen's
 * is (Mtx_PerspTilt) before its turn for the screen.
 */
#define NAME_RANGE 20.0f
#define NAME_HEIGHT 2.2f /* above the feet, when its model is not posed */
/* above or below us by more, on another floor: no name */
#define NAME_FLOOR 4.0f
static C2D_TextBuf g_names;
static const char *npc_name(u32 id);

/*
 * Whether a character other than skip stands between the camera and
 * head: the line passes through its body, BODY_WIDE across, from its
 * feet to the top of its model. Only characters with a model count.
 */
#define BODY_WIDE 0.35f
static int behind_someone(const float *head, int skip)
{
	float d[3], across;

	for (int i = 0; i < 3; ++i)
		d[i] = head[i] - g_pos[i];
	across = d[0] * d[0] + d[2] * d[2];
	if (across < 1e-4f)
		return 0;
	for (int j = 0; j < XI_ENTITIES; ++j) {
		const struct xi_entity *e = &g_zone.entity[j];
		const float *b = j == g_zone.self_index ? g_me : e->pos;
		float top, t, px, py, pz;

		if (j == skip || !e->seen || e->hidden)
			continue;
		top = gear_top(e->id);
		if (!top)
			continue;
		t = ((b[0] - g_pos[0]) * d[0] + (b[2] - g_pos[2]) * d[2]) /
		    across;
		if (t <= 0.02f || t >= 0.95f)
			continue;
		px = g_pos[0] + t * d[0] - b[0];
		pz = g_pos[2] + t * d[2] - b[2];
		py = (g_pos[1] + t * d[1] - b[1]) / top;
		if (px * px + pz * pz < BODY_WIDE * BODY_WIDE && py >= 0.0f &&
		    py <= 1.0f)
			return 1;
	}
	return 0;
}

static void names(C3D_RenderTarget *target, const C3D_Mtx *view)
{
	C3D_Mtx proj, vp;
	u32 me = g_zone.login ? g_zone.login->character : 0;

	if (!g_names)
		g_names = C2D_TextBufNew(1024);
	if (!g_names)
		return;
	Mtx_Persp(&proj, C3D_AngleFromDegrees(55.0f), C3D_AspectRatioTop, 0.5f,
		  g_far, true);
	Mtx_Multiply(&vp, &proj, view);
	C2D_TextBufClear(g_names);
	C2D_Prepare();
	C2D_SceneBegin(target);
	for (int i = 0; i < XI_ENTITIES; ++i) {
		const struct xi_entity *e = &g_zone.entity[i];
		float dx = e->pos[0] - g_me[0], dz = e->pos[2] - g_me[2];
		C3D_FVec p;
		u32 colour = i == g_target ? C2D_Color32(255, 240, 60, 255) :
			     crystal(e)	   ? C2D_Color32(80, 230, 255, 255) :
			     e->is_player  ? C2D_Color32(140, 190, 255, 255) :
			     e->monster	   ? C2D_Color32(255, 110, 90, 255) :
					     C2D_Color32(140, 255, 140, 255);
		float x, y, top;
		C2D_Text text;
		/*
		 * the server's name, else the zone's list's; doors and such
		 * show theirs only when targeted, as the target's cursor
		 * shows whether there is a name or not
		 */
		const char *name = e->name[0] ? e->name : npc_name(e->id);

		if (!name || (e->kind == XI_OTHER && i != g_target))
			name = "";
		if (!e->seen || e->hidden || e->id == me ||
		    (!name[0] && i != g_target) ||
		    (i != g_target &&
		     (dx * dx + dz * dz > NAME_RANGE * NAME_RANGE ||
		      fabsf(e->pos[1] - g_me[1]) > NAME_FLOOR)))
			continue;
		top = gear_top(e->id);
		top = top ? top + 0.3f * (top > 0 ? 1.0f : -1.0f) :
			    NAME_HEIGHT * g_up;
		/*
		 * behind a wall or a floor of the zone's, as the camera sees
		 * it: no name, and only the target's cursor
		 */
		if (col_ready() && !g_zone.in_mog_house) {
			float head[3] = { e->pos[0], e->pos[1] + top,
					  e->pos[2] };

			if (col_ray(g_pos, head, 1) < 0.98f) {
				if (i != g_target)
					continue;
				name = "";
			}
		}
		{
			float head[3] = { e->pos[0], e->pos[1] + top,
					  e->pos[2] };

			if (behind_someone(head, i)) {
				if (i != g_target)
					continue;
				name = "";
			}
		}
		p = Mtx_MultiplyFVec4(&vp, FVec4_New(e->pos[0], e->pos[1] + top,
						     e->pos[2], 1.0f));
		if (p.w <= 0.1f)
			continue;
		x = (p.x / p.w + 1.0f) * 200.0f;
		y = (1.0f - p.y / p.w) * 120.0f;
		if (x < -50.0f || x > 450.0f || y < -20.0f || y > 260.0f)
			continue;
		if (name[0]) {
			C2D_TextParse(&text, g_names, name);
			C2D_TextOptimize(&text);
			C2D_DrawText(&text, C2D_WithColor | C2D_AlignCenter, x,
				     y - 14.0f, 0.5f, 0.45f, 0.45f, colour);
		}
		if (i == g_target)
			C2D_DrawTriangle(x - 6.0f, y - 26.0f, colour, x + 6.0f,
					 y - 26.0f, colour, x, y - 18.0f,
					 colour, 0.5f);
	}
	C2D_Flush();
	/*
	 * the zone's shader and its state back, for the map: its combiner
	 * has one stage, and passes the others by
	 */
	C3D_BindProgram(&g_prog);
	set_attributes();
	C3D_CullFace(GPU_CULL_NONE);
	for (int i = 1; i < 6; ++i)
		C3D_TexEnvInit(C3D_GetTexEnv(i));
	g_comb = -1;
}

static void render_map(void)
{
	C3D_Mtx proj, view, vp;
	float w = MAP_HALF * 320.0f / 240.0f;
	C3D_FVec eye, at, up;
	u32 tris = 0;

	eye = FVec3_New(g_me[0], g_me[1] + MAP_ABOVE * g_up, g_me[2]);
	at = FVec3_New(g_me[0], g_me[1] - 100.0f * g_up, g_me[2]);
	/* north (+z) up, as the game's maps */
	up = FVec3_New(0.0f, 0.0f, 1.0f);
	Mtx_LookAt(&view, eye, at, up, true);
	Mtx_OrthoTilt(&proj, -w, w, -MAP_HALF, MAP_HALF, 0.0f, 200.0f, true);
	Mtx_Multiply(&vp, &proj, &view);

	C3D_RenderTargetClear(g_map_target, C3D_CLEAR_ALL, 0x202830FF, 0);
	C3D_FrameDrawOn(g_map_target);
	C3D_FVUnifMtx4x4(GPU_VERTEX_SHADER, g_u_proj, &proj);
	g_comb = -1;
	for (int pass = 0; pass < 2; ++pass) {
		set_pass(pass);
		for (u32 i = 0; i < g_head->ncell; ++i) {
			const struct pack_cell *c = &g_cells[i];

			if (g_geo[i].d > MAP_RANGE ||
			    state_of(&g_geo[i]) != GEO_IN || !visible(&vp, c))
				continue;
			g_geo[i].used = g_frame;
			for (u32 k = 0; k < c->far_count; ++k) {
				const struct pack_batch *b =
					&g_batches[c->far_first + k];

				if (!(b->flags & B_BLEND) == !pass)
					draw_batch(b, cell_base(i), &view,
						   &tris);
			}
		}
	}
	/* the markers over all, ours last */
	C3D_DepthTest(false, GPU_ALWAYS, GPU_WRITE_COLOR);
	C3D_AlphaTest(false, GPU_ALWAYS, 0);
	C3D_AlphaBlend(GPU_BLEND_ADD, GPU_BLEND_ADD, GPU_ONE, GPU_ZERO, GPU_ONE,
		       GPU_ZERO);
	for (int i = 0; i < XI_ENTITIES; ++i) {
		const struct xi_entity *e = &g_zone.entity[i];
		u32 colour = i == g_target ? MAP_TARGET :
			     crystal(e)	   ? MAP_CRYSTAL :
			     e->is_player  ? MAP_PLAYER :
			     e->monster	   ? MAP_MONSTER :
					     MAP_NPC;

		if (!e->seen || e->hidden || e->kind == XI_NONE ||
		    e->id == g_zone.login->character)
			continue;
		marker(&view, e->pos, e->yaw,
		       i == g_target || crystal(e) ? 1.4f : 0.9f, colour);
	}
	marker(&view, g_me, g_me_yaw, 1.4f, MAP_ME);
	g_comb = -1;
}

/* the map on the bottom screen in place of the text, or the text back */
static void map_on(int on)
{
	static const short tri[3][8] = { { 2, 0, 0, 0, 0, 0, 0, 0 },
					 { -1, 0, 1, 0, 0, 0, 0, 0 },
					 { -1, 0, -1, 0, 0, 0, 0, 0 } };

	if (!g_map_target) {
		g_map_target = C3D_RenderTargetCreate(240, 320, GPU_RB_RGBA8,
						      GPU_RB_DEPTH24_STENCIL8);
		g_marker = linearAlloc(sizeof(tri));
		if (!g_map_target || !g_marker)
			return;
		memcpy(g_marker, tri, sizeof(tri));
		GSPGPU_FlushDataCache(g_marker, sizeof(tri));
	}
	if (on == g_map)
		return;
	if (on)
		ui_show(0);
	g_map = on;
	if (g_map)
		C3D_RenderTargetSetOutput(g_map_target, GFX_BOTTOM, GFX_LEFT,
					  MAP_TRANSFER_FLAGS);
	else
		C3D_RenderTargetSetOutput(NULL, GFX_BOTTOM, GFX_LEFT, 0);
}

/*
 * The bottom screen's tabs, named on its last row: one touched, SELECT
 * for the next, Y for the map and back. A tab's text goes to the screen
 * only while it shows (on_tab()), else to the console no screen shows;
 * text of no tab goes to the Debug tab's.
 */
enum { TAB_MAIN, TAB_MAP, TAB_CHAT, TAB_PARTY, TAB_LS, TAB_DEBUG, TABS };
static int g_tab, g_last_tab, g_main;

static void on_tab(int tab)
{
	consoleSelect(g_tab == tab && !g_main && !g_map && !ui_shown() ?
			      g_text :
			      &g_hidden);
}

static void set_tab(int tab);

/*
 * Characters put together from their race and Look (gear.c), when
 * sdmc:/3ds/xinet has tools/gear3ds.py's files and a crowd.txt: a line
 * each, the race, the Look's 9 words, x, y, z and yaw
 * (gear3ds.py --crowd).
 */
/*
 * The players the zone server tells of, put together from their race and
 * Look (gear.c) and moved to where it says they are. Each frame, what the
 * server sent is taken without waiting. The sign-in is the one xinet.3dsx
 * remembered on this console (platforms/3ds/net/session.c).
 */
static struct xi_login g_login;
static struct xi_huffman g_huffman;
static u32 g_player[XI_ENTITIES]; /* the id each entity was drawn as */
static u32 g_logged[XI_ENTITIES]; /* the id each entity was logged as */
/* the model each was drawn with, and whether its not being drawn is logged */
static u16 g_model_was[XI_ENTITIES];
static u8 g_unmade[XI_ENTITIES];
static FILE *g_log;

/* a line in sdmc:/3ds/xinet/zone_log.txt, which is kept short */
static void log_line(const char *fmt, ...)
{
	static u32 lines;
	va_list ap;

	/* the run before's log is kept beside this one's */
	if (!g_log) {
		remove("sdmc:/3ds/xinet/zone_log_prev.txt");
		rename("sdmc:/3ds/xinet/zone_log.txt",
		       "sdmc:/3ds/xinet/zone_log_prev.txt");
		g_log = fopen("sdmc:/3ds/xinet/zone_log.txt", "w");
	}
	if (!g_log || ++lines > 8000)
		return;
	va_start(ap, fmt);
	vfprintf(g_log, fmt, ap);
	va_end(ap);
	fflush(g_log);
}
/* characters drawn, and of the NPCs those in player gear and the others */
static u32 g_players, g_dressed, g_modelled, g_models_drawn;
static int g_net, g_placed;
static u32 g_changes; /* the zone changes taken */
static u64 g_waited; /* when the wait for a zone was last logged */
static u32 g_moved; /* the times the server put us somewhere (0x065) */
static int g_pack_zone = -1; /* the zone the pack is for */

/* where each entity was told to stand, and the height it is drawn at */
/*
 * Where each other entity is drawn: it walks to where the server last
 * said, on the ground under it (ground()). The server's word comes in
 * steps, one each time we send (SEND_EVERY_MS in net/xinet_zone.c), so
 * it goes at its own speed to keep moving between them, faster when it
 * is more than BEHIND seconds away. A step longer than SNAP goes at once.
 */
static float g_shown[XI_ENTITIES][3];
static u8 g_shown_ok[XI_ENTITIES];

#define BEHIND 0.6f
#define SNAP 15.0f

/*
 * How long each entity has stood where it was told: it runs until STILL
 * seconds of it, as it may reach its place a moment before the next one
 * comes, and a motion changed starts over.
 */
static float g_still[XI_ENTITIES];
/* each entity's status (xi_entity's) when last drawn, to see it die */
static u8 g_status[XI_ENTITIES];
/* doors and such, which are not drawn */
static u8 g_other_status[XI_ENTITIES];
#define STILL 0.25f

/*
 * The way each entity is drawn facing: it turns to the server's, most
 * of the way in about 1 / TURN seconds, the shorter way round.
 */
static float g_shown_yaw[XI_ENTITIES];
#define TURN 10.0f

static void turn(int i, float to, int fresh, float dt)
{
	float d = remainderf(to - g_shown_yaw[i], 6.2831853f);

	if (fresh)
		g_shown_yaw[i] = to;
	else
		g_shown_yaw[i] += d * fminf(1.0f, TURN * dt);
}

/* 1 while the player moves toward its place */
static int glide(int i, const struct xi_entity *e, float dt)
{
	float *s = g_shown[i], dx, dz, d, step, rate;

	if (!g_shown_ok[i]) {
		s[0] = e->pos[0];
		s[2] = e->pos[2];
		s[1] = ground(s[0], e->pos[1], s[2]);
		g_shown_ok[i] = 1;
		return 0;
	}
	dx = e->pos[0] - s[0];
	dz = e->pos[2] - s[2];
	d = sqrtf(dx * dx + dz * dz);
	if (d < 0.05f)
		return 0;
	if (d > SNAP) {
		s[0] = e->pos[0];
		s[2] = e->pos[2];
		s[1] = ground(s[0], e->pos[1], s[2]);
		return 0;
	}
	rate = units_a_second(e->speed);
	if (d > rate * BEHIND)
		rate = d / BEHIND;
	step = fminf(d, rate * dt);
	s[0] += dx / d * step;
	s[2] += dz / d * step;
	s[1] = ground(s[0], s[1], s[2]);
	return 1;
}

/*
 * The zone's surface under x, z nearest the height y, from the near
 * models of the cells around it; y itself when there is none. The game
 * stands its own character on the ground, and the server's height may
 * be off it.
 */
/* the height of triangle p over x, z, seen from above; 0 when not over */
static int over(float p[3][3], float x, float z, float *h)
{
	float d = (p[1][2] - p[2][2]) * (p[0][0] - p[2][0]) +
		  (p[2][0] - p[1][0]) * (p[0][2] - p[2][2]);
	float a, e;

	if (fabsf(d) < 1e-9f)
		return 0;
	a = ((p[1][2] - p[2][2]) * (x - p[2][0]) +
	     (p[2][0] - p[1][0]) * (z - p[2][2])) /
	    d;
	e = ((p[2][2] - p[0][2]) * (x - p[2][0]) +
	     (p[0][0] - p[2][0]) * (z - p[2][2])) /
	    d;
	if (a < 0.0f || e < 0.0f || a + e > 1.0f)
		return 0;
	*h = a * p[0][1] + e * p[1][1] + (1.0f - a - e) * p[2][1];
	return 1;
}

/* how flat the last ground() found is: 1 level, 0 a wall */
static float g_flat = 1.0f;

/* the up part of triangle p's unit normal, either way up */
static float flatness(float p[3][3])
{
	float u[3], v[3], n[3], l;

	for (int j = 0; j < 3; ++j) {
		u[j] = p[1][j] - p[0][j];
		v[j] = p[2][j] - p[0][j];
	}
	n[0] = u[1] * v[2] - u[2] * v[1];
	n[1] = u[2] * v[0] - u[0] * v[2];
	n[2] = u[0] * v[1] - u[1] * v[0];
	l = sqrtf(n[0] * n[0] + n[1] * n[1] + n[2] * n[2]);
	return l > 0.0f ? fabsf(n[1]) / l : 1.0f;
}

/* the surface nearest the height y over x, z of one batch */
static void batch_ground(const struct pack_batch *b, const u8 *geo, float x,
			 float y, float z, float *best, float *gap)
{
	const s16 *v = (const s16 *)(geo + b->voff);
	const u16 *ix = (const u16 *)(geo + b->ioff);

	for (u32 t = 0; t + 2 < b->indices; t += 3) {
		float p[3][3], h;

		for (int n = 0; n < 3; ++n)
			for (int j = 0; j < 3; ++j)
				p[n][j] = b->org[j] +
					  b->scale * v[8 * ix[t + n] + j];
		if (over(p, x, z, &h) && fabsf(h - y) < *gap) {
			*gap = fabsf(h - y);
			*best = h;
			g_flat = flatness(p);
		}
	}
}

static float ground(float x, float y, float z)
{
	float best = y, gap = 1e30f;

	g_flat = 1.0f;
	/* the Mog House's room is not in the town's pack: flat ground */
	if (g_zone.in_mog_house)
		return y;
	/* the game's own collision mesh, when the card has it */
	if (col_ready()) {
		col_floor(x, y, z, MAX_STEP, 1, &best);
		return best;
	}
	for (u32 i = 0; i < g_head->ncell; ++i) {
		const struct pack_cell *c = &g_cells[i];

		if (x < c->lo[0] || x > c->hi[0] || z < c->lo[2] ||
		    z > c->hi[2] || state_of(&g_geo[i]) != GEO_IN)
			continue;
		for (u32 k = 0; k < c->near_count; ++k) {
			const struct pack_batch *b =
				&g_batches[c->near_first + k];

			if (!(b->flags & B_BLEND))
				batch_ground(b, cell_base(i), x, y, z, &best,
					     &gap);
		}
	}
	return best;
}

/*
 * The first of a batch's triangles the segment a to a + d crosses, as a
 * part of d in *hit (Moller and Trumbore's test)
 */
static void batch_ray(const struct pack_batch *b, const u8 *geo,
		      const float a[3], const float d[3], float *hit)
{
	const s16 *v = (const s16 *)(geo + b->voff);
	const u16 *ix = (const u16 *)(geo + b->ioff);

	for (u32 t = 0; t + 2 < b->indices; t += 3) {
		float p[3][3], e1[3], e2[3], q[3], r[3], o[3], det, u, w, k;

		for (int n = 0; n < 3; ++n)
			for (int j = 0; j < 3; ++j)
				p[n][j] = b->org[j] +
					  b->scale * v[8 * ix[t + n] + j];
		for (int j = 0; j < 3; ++j) {
			e1[j] = p[1][j] - p[0][j];
			e2[j] = p[2][j] - p[0][j];
			o[j] = a[j] - p[0][j];
		}
		q[0] = d[1] * e2[2] - d[2] * e2[1];
		q[1] = d[2] * e2[0] - d[0] * e2[2];
		q[2] = d[0] * e2[1] - d[1] * e2[0];
		det = e1[0] * q[0] + e1[1] * q[1] + e1[2] * q[2];
		if (fabsf(det) < 1e-9f)
			continue;
		u = (o[0] * q[0] + o[1] * q[1] + o[2] * q[2]) / det;
		if (u < 0.0f || u > 1.0f)
			continue;
		r[0] = o[1] * e1[2] - o[2] * e1[1];
		r[1] = o[2] * e1[0] - o[0] * e1[2];
		r[2] = o[0] * e1[1] - o[1] * e1[0];
		w = (d[0] * r[0] + d[1] * r[1] + d[2] * r[2]) / det;
		if (w < 0.0f || u + w > 1.0f)
			continue;
		k = (e2[0] * r[0] + e2[1] * r[1] + e2[2] * r[2]) / det;
		if (k >= 0.0f && k < *hit)
			*hit = k;
	}
}

/*
 * How far from a to b the zone's solid surfaces let a line go, from 0
 * to 1: the near models of the cells whose boxes it passes through
 */
static float ray(const float a[3], const float b[3])
{
	float d[3], lo[3], hi[3], hit = 1.0f;

	for (int j = 0; j < 3; ++j) {
		d[j] = b[j] - a[j];
		lo[j] = fminf(a[j], b[j]);
		hi[j] = fmaxf(a[j], b[j]);
	}
	for (u32 i = 0; i < g_head->ncell; ++i) {
		const struct pack_cell *c = &g_cells[i];

		if (hi[0] < c->lo[0] || lo[0] > c->hi[0] || hi[1] < c->lo[1] ||
		    lo[1] > c->hi[1] || hi[2] < c->lo[2] || lo[2] > c->hi[2] ||
		    state_of(&g_geo[i]) != GEO_IN)
			continue;
		for (u32 k = 0; k < c->near_count; ++k) {
			const struct pack_batch *b =
				&g_batches[c->near_first + k];

			if (!(b->flags & B_BLEND))
				batch_ray(b, cell_base(i), a, d, &hit);
		}
	}
	return hit;
}

/*
 * A closed door that x, y, z steps into. The mesh has the doorway open,
 * so the door's place stands in for it. Steps away from it are let.
 */
static int shut_door(float x, float y, float z)
{
	for (int i = 0; i < XI_ENTITIES; ++i) {
		const struct xi_entity *e = &g_zone.entity[i];
		float dx = e->pos[0] - x, dz = e->pos[2] - z;
		float mx = e->pos[0] - g_me[0], mz = e->pos[2] - g_me[2];
		float d = dx * dx + dz * dz;

		if (e->seen && e->kind == XI_OTHER &&
		    e->status == DOOR_CLOSED && fabsf(e->pos[1] - y) < 3.0f &&
		    d < DOOR_WIDTH * DOOR_WIDTH && d < mx * mx + mz * mz)
			return 1;
	}
	return 0;
}

/* a door (an entity of XI_OTHER's, named so) within reach of x, z */
static int near_door(float x, float z)
{
	for (int i = 0; i < XI_ENTITIES; ++i) {
		const struct xi_entity *e = &g_zone.entity[i];
		float dx = e->pos[0] - x, dz = e->pos[2] - z;

		if (e->seen && e->kind == XI_OTHER &&
		    dx * dx + dz * dz < DOOR_REACH * DOOR_REACH)
			return 1;
	}
	return 0;
}

/*
 * The camera behind our character, looking the way it faces. The
 * facing is (cos h, -sin h) in x, z, the camera's (sin yaw, cos yaw).
 */
static void camera_at(const float *at)
{
	float f[3];

	g_yaw = atan2f(cosf(g_me_yaw), -sinf(g_me_yaw));
	g_pitch = -0.3f;
	forward(f);
	for (int i = 0; i < 3; ++i)
		g_pos[i] = at[i] - g_follow * f[i];
	g_pos[1] += CHEST * g_up;
}

/* the camera to our character, once the server has said where it is */
static void to_self(void)
{
	u16 i = g_zone.self_index;
	float at[3];

	if (!g_zone.logged_in || i >= XI_ENTITIES)
		return;
	at[0] = g_zone.pos[0];
	at[1] = ground(g_zone.pos[0], g_zone.pos[1], g_zone.pos[2]);
	at[2] = g_zone.pos[2];
	camera_at(at);
}

static int net_start(void)
{
	static u32 *soc;
	char err[300];

	if (R_FAILED(psInit()))
		return 0;
	soc = memalign(0x1000, 0x100000);
	if (!soc || R_FAILED(socInit(soc, 0x100000)) ||
	    !net_huffman(&g_huffman))
		return 0;
	printf("signing in...\n");
	if (!net_join(&g_login, &g_zone, &g_huffman, err, sizeof(err))) {
		printf("network: %s\n", err);
		return 0;
	}
	printf("in the zone server's hands\n");
	return 1;
}

/*
 * The zone's pack, sdmc:/3ds/xinet/zones/z<zone>.xz3 (tools/zone3ds.py),
 * read when the server puts us in a zone. The pack the viewer started
 * with stays for the first zone when there is none for it.
 */
/*
 * The zone lines (tools/lines3ds.py's lines.bin): walking into one asks
 * the server to go through it, once until we are out of them all
 */
struct zone_line {
	char name[4];
	float at[3], turn, half[3];
};

static u8 *g_lines_bin;
static const struct zone_line *g_zlines; /* this zone's */
static u32 g_nzlines;
static int g_in_line;

static void load_lines(void)
{
	FILE *f = fopen("sdmc:/3ds/xinet/zones/lines.bin", "rb");
	long size;

	if (!f)
		return;
	fseek(f, 0, SEEK_END);
	size = ftell(f);
	rewind(f);
	g_lines_bin = size > 12 ? malloc(size) : NULL;
	if (g_lines_bin && (fread(g_lines_bin, 1, size, f) != (size_t)size ||
			    memcmp(g_lines_bin, "XL3L0001", 8))) {
		free(g_lines_bin);
		g_lines_bin = NULL;
	}
	fclose(f);
}

static void lines_for(u16 zone)
{
	u32 n, *index;

	g_nzlines = 0;
	if (!g_lines_bin)
		return;
	memcpy(&n, g_lines_bin + 8, 4);
	index = (u32 *)(g_lines_bin + 12);
	for (u32 i = 0; i < n; ++i)
		if (index[3 * i] == zone) {
			g_zlines = (const struct zone_line *)(index + 3 * n) +
				   index[3 * i + 1];
			g_nzlines = index[3 * i + 2];
		}
}

static void check_lines(void)
{
	int in = 0;

	for (u32 i = 0; i < g_nzlines && !in; ++i) {
		const struct zone_line *l = &g_zlines[i];
		float dx = g_me[0] - l->at[0], dz = g_me[2] - l->at[2];
		float c = cosf(l->turn), s = sinf(l->turn);

		in = fabsf(dx * c - dz * s) <= l->half[0] &&
		     fabsf(g_me[1] - l->at[1]) <= l->half[1] &&
		     fabsf(dx * s + dz * c) <= l->half[2];
		if (in && !g_in_line) {
			xi_zone_line(&g_zone, l->name);
			log_line("zone line %.4s\n", l->name);
		}
	}
	g_in_line = in;
}

static void load_npc_names(u16 zone);

static void zone_pack(u16 zone)
{
	char path[64];
	FILE *f;

	lines_for(zone);
	load_npc_names(zone);
	log_line("zone %u: %s\n", zone,
		 ev_zone("sdmc:/3ds/xinet", zone) ? "events" : "no events");
	snprintf(path, sizeof(path), "sdmc:/3ds/xinet/zones/z%u.xz3", zone);
	f = fopen(path, "rb");
	if (f)
		fclose(f);
	if (!f && g_pack_zone < 0) {
		g_pack_zone = zone;
		return;
	}
	g_pack_zone = zone;
	/*
	 * the GPU done with the last frame, which draws the old pack and the
	 * old zone's characters: theirs are made again as they come
	 */
	C3D_FrameBegin(C3D_FRAME_SYNCDRAW);
	C3D_FrameEnd(0);
	gear_clear();
	memset(g_player, 0, sizeof(g_player));
	if (load_pack(path)) {
		read_near(g_zone.pos[0], g_zone.pos[2]);
		log_line("zone %u: %s\n", zone,
			 col_zone("sdmc:/3ds/xinet", zone, g_up) ?
				 "collision" :
				 "no collision");
		log_line("zone %u: %s\n", zone,
			 sky_zone("sdmc:/3ds/xinet", zone) ? "sky" : "no sky");
		log_line(
			"zone %u: %lu cells, %lu KB of %lu read near us, %lu KB linear, %lu KB heap free\n",
			zone, g_head->ncell, (unsigned long)(g_geo_bytes >> 10),
			(unsigned long)(g_head->geo_bytes >> 10),
			(unsigned long)(linearSpaceFree() / 1024),
			heap_free_kb());
	} else {
		log_line("zone %u: no pack (%s)\n", zone,
			 f ? "not read" : "not on the card");
	}
}

/*
 * Names by number: the items' (tools/items3ds.py's items.bin), the
 * spells' and the abilities' (tools/skills3ds.py's). Each one's number
 * and where its name starts, by number, then the names.
 */
struct names {
	u8 *bin;
	u32 n;
};

static struct names g_item_names, g_spell_names, g_ability_names;
static struct names g_key_item_names, g_zone_names, g_item_descs;
static struct names g_spell_descs, g_ability_descs;

static void load_names(struct names *t, const char *path)
{
	FILE *f = fopen(path, "rb");
	long size;

	if (!f)
		return;
	fseek(f, 0, SEEK_END);
	size = ftell(f);
	rewind(f);
	t->bin = size > 12 ? malloc(size) : NULL;
	if (t->bin && (fread(t->bin, 1, size, f) != (size_t)size ||
		       memcmp(t->bin, "XI3I0001", 8))) {
		free(t->bin);
		t->bin = NULL;
	}
	fclose(f);
	if (t->bin)
		memcpy(&t->n, t->bin + 8, 4);
}

static const char *name_in(const struct names *t, u16 id)
{
	u32 lo = 0, hi = t->n;

	while (t->bin && lo < hi) {
		u32 mid = (lo + hi) / 2, at;
		u16 number;

		memcpy(&number, t->bin + 12 + 8 * mid, 2);
		if (number == id) {
			memcpy(&at, t->bin + 12 + 8 * mid + 4, 4);
			return (const char *)t->bin + 12 + 8 * t->n + at;
		}
		if (number < id)
			lo = mid + 1;
		else
			hi = mid;
	}
	return "?";
}

/*
 * What each piece of gear fits (tools/items3ds.py's equip.bin, "XE3E0001",
 * by number): the slots (bit n slot n), races (bit n race n, 0 any),
 * level and jobs (bit n job n)
 */
#define GEAR_ROW 12
static u8 *g_gear_bin;
static u32 g_ngear;

static void load_gear(const char *path)
{
	FILE *f = fopen(path, "rb");
	long size;

	if (!f)
		return;
	fseek(f, 0, SEEK_END);
	size = ftell(f);
	rewind(f);
	g_gear_bin = size >= 12 ? malloc(size) : NULL;
	if (g_gear_bin && (fread(g_gear_bin, 1, size, f) != (size_t)size ||
			   memcmp(g_gear_bin, "XE3E0001", 8))) {
		free(g_gear_bin);
		g_gear_bin = NULL;
	}
	fclose(f);
	if (g_gear_bin)
		memcpy(&g_ngear, g_gear_bin + 8, 4);
	if (g_gear_bin && 12 + (long)g_ngear * GEAR_ROW > size)
		g_ngear = 0;
}

/* the slots an item fits, 0 for one that is not gear */
static u16 gear_slots(u16 id, u16 *races, u16 *level, u32 *jobs)
{
	u32 lo = 0, hi = g_ngear;

	while (g_gear_bin && lo < hi) {
		u32 mid = (lo + hi) / 2;
		const u8 *r = g_gear_bin + 12 + GEAR_ROW * mid;
		u16 number, slots;

		memcpy(&number, r, 2);
		if (number == id) {
			memcpy(&slots, r + 2, 2);
			memcpy(races, r + 4, 2);
			memcpy(level, r + 6, 2);
			memcpy(jobs, r + 8, 4);
			return slots;
		}
		if (number < id)
			lo = mid + 1;
		else
			hi = mid;
	}
	return 0;
}

/* whether we can wear the item in the equipment slot, as we are */
static int we_can_wear(u16 id, int slot)
{
	const struct xi_stats *s = &g_zone.stats;
	u8 race = g_zone.self_index < XI_ENTITIES ?
			  g_zone.entity[g_zone.self_index].race :
			  0;
	u16 races, level;
	u32 jobs;
	u16 slots = gear_slots(id, &races, &level, &jobs);

	return (slots >> slot & 1) && (jobs >> s->job & 1) &&
	       level <= s->level && (!races || (races >> race & 1));
}

static const char *item_name(u16 id)
{
	return name_in(&g_item_names, id);
}

/*
 * What was done (0x028) and said (0x017), on the Main tab's rows 5 to 16: an
 * attack plays the actor's attack motion, a hit the target's
 */
#define DONE_LINES 12
#define LOG_ROW 5
static char g_done[DONE_LINES][41];
static u32 g_ndone, g_actions_seen;

/*
 * Each log's lines whole, for the pages that wrap them to their width
 * (ui.pak): the Main tab's log, then the Chat, Party and LS tabs'
 */
#define HIST 40
#define LOG_COLOUR 0xE8E8F0FFu
static struct {
	char text[160];
	u32 colour;
} g_hist[4][HIST];
static u32 g_nhist[4];
static int g_tab_dirty; /* a tab's page to be made again */
static u32 g_bags_shown; /* the bag changes the Items page shows */

static void hist_add(int which, const char *line, u32 colour)
{
	u32 k = g_nhist[which]++ % HIST;

	snprintf(g_hist[which][k].text, sizeof(g_hist[which][k].text), "%s",
		 line);
	g_hist[which][k].colour = colour;
	g_tab_dirty = 1;
}
static u32 g_foe; /* the last we hit or were hit by */

/*
 * The zone's NPCs' names (tools/events3ds.py's <zone>.npc), for those
 * the server has not named yet: 32 bytes each, the name then the id
 */
#define NPC_RECORD 32
static u8 *g_npc_names;
static u32 g_nnpc_names;

static void load_npc_names(u16 zone)
{
	char path[64];
	FILE *f;
	long size;

	free(g_npc_names);
	g_npc_names = NULL;
	g_nnpc_names = 0;
	snprintf(path, sizeof(path), "sdmc:/3ds/xinet/zones/%u.npc", zone);
	f = fopen(path, "rb");
	if (!f)
		return;
	fseek(f, 0, SEEK_END);
	size = ftell(f);
	fseek(f, 0, SEEK_SET);
	g_npc_names = size > 0 ? malloc(size) : NULL;
	if (g_npc_names && fread(g_npc_names, size, 1, f) == 1)
		g_nnpc_names = size / NPC_RECORD;
	fclose(f);
}

static const char *npc_name(u32 id)
{
	for (u32 k = 0; k < g_nnpc_names; ++k) {
		u8 *r = g_npc_names + k * NPC_RECORD;

		if ((r[28] | r[29] << 8 | r[30] << 16 | (u32)r[31] << 24) ==
		    id) {
			r[27] = 0;
			return (const char *)r;
		}
	}
	return NULL;
}

static const char *name_of(u32 id)
{
	const char *name;

	if (id == g_login.character)
		return "you";
	for (int i = 0; i < XI_ENTITIES; ++i) {
		const struct xi_entity *e = &g_zone.entity[i];

		if (e->seen && e->id == id && e->name[0])
			return e->name;
	}
	name = npc_name(id);
	return name && name[0] ? name : "someone";
}

/* an entity's name: the server's, else the zone's list's (doors) */
static const char *shown_name(const struct xi_entity *e)
{
	const char *name = e->name[0] ? e->name : npc_name(e->id);

	return name && name[0] ? name : "Target";
}

static void show_done(void)
{
	g_tab_dirty = 1;
	on_tab(TAB_MAIN);
	for (u32 k = 0; k < DONE_LINES; ++k) {
		u32 n = g_ndone > DONE_LINES ? g_ndone - DONE_LINES + k : k;

		printf("\x1b[%lu;0H%s\x1b[K\n", LOG_ROW + k,
		       n < g_ndone ? g_done[n % DONE_LINES] : "");
	}
	on_tab(TAB_DEBUG);
}

static void say_done(const char *line)
{
	/* a line of the 40 columns the screen has */
	snprintf(g_done[g_ndone++ % DONE_LINES], sizeof(g_done[0]), "%.40s",
		 line);
	show_done();
}

/*
 * A line on the Main tab's log: on the console on as many lines of its
 * 40 columns as it takes, and whole for its page
 */
static void say_coloured(const char *line, u32 colour)
{
	size_t n = strlen(line);

	hist_add(0, line, colour);
	for (size_t at = 0; at < n; at += 40)
		say_done(line + at);
}

static void say_long(const char *line)
{
	say_coloured(line, LOG_COLOUR);
}

/* monsters this near can be targeted */
#define TARGET_REACH 30.0f

static int targetable(int i)
{
	const struct xi_entity *e = &g_zone.entity[i];

	/* a monster alive, or an NPC to talk to */
	return e->seen && !e->hidden && !e->is_player && e->kind != XI_NONE &&
	       e->status != 2 && e->status != 3;
}

static int monster(int i)
{
	return i >= 0 && g_zone.entity[i].monster;
}

static float distance_to(int i)
{
	const float *p = g_zone.entity[i].pos;
	float dx = p[0] - g_me[0], dz = p[2] - g_me[2];

	return sqrtf(dx * dx + dz * dz);
}

/*
 * The next monster to target, by distance: dir 1 the nearest farther
 * than the target, -1 the farthest nearer, going round at either end
 */
static void step_target(int dir)
{
	float now = g_target >= 0 ? distance_to(g_target) : -1.0f;
	float best = 0.0f, end = 0.0f;
	int pick = -1, first = -1;

	for (int i = 0; i < XI_ENTITIES; ++i) {
		float d;

		if (i == g_target || !targetable(i))
			continue;
		d = distance_to(i);
		if (d > TARGET_REACH)
			continue;
		/* the end it starts again from: the nearest, or the farthest */
		if (first < 0 || (dir > 0 ? d < end : d > end)) {
			end = d;
			first = i;
		}
		if ((dir > 0 ? d >= now : d <= now) &&
		    (pick < 0 || (dir > 0 ? d < best : d > best))) {
			best = d;
			pick = i;
		}
	}
	if (g_target < 0 || pick < 0)
		pick = first;
	if (pick >= 0)
		g_target = pick;
}

/*
 * Us and our party (0x0DD, trusts too) in turn, as the D-pad's up and
 * down go through them: dir 1 down the list, -1 up it
 */
static void step_party(int dir)
{
	int list[XI_MEMBERS + 1], n = 0, at = -1;

	if (g_zone.self_index < XI_ENTITIES)
		list[n++] = g_zone.self_index;
	for (int i = 0; i < g_zone.nmembers; ++i) {
		const struct xi_member *p = &g_zone.member[i];

		if (p->id != g_login.character && p->index < XI_ENTITIES &&
		    p->zone == g_zone.zone && g_zone.entity[p->index].seen &&
		    g_zone.entity[p->index].id == p->id)
			list[n++] = p->index;
	}
	if (!n)
		return;
	for (int k = 0; k < n; ++k)
		if (list[k] == g_target)
			at = k;
	at = at < 0 ? 0 : (at + dir + n) % n;
	g_target = list[at];
}

static int we_are_dead(void)
{
	return g_zone.status == 2 || g_zone.status == 3;
}

/* the target attacked (0x01A), or let go of */
static void fight(int on)
{
	if (on && g_target < 0)
		step_target(1);
	if (on && g_target >= 0)
		xi_zone_act(&g_zone, g_zone.entity[g_target].id, (u16)g_target,
			    XI_ATTACK);
	else if (!on)
		xi_zone_act(&g_zone, g_login.character, g_zone.self_index,
			    XI_DISENGAGE);
	g_engaged = on && g_target >= 0;
	log_line("%s %d\n", g_engaged ? "attack" : "disengage", g_target);
}

static void show_menu(void);

/*
 * A list's cursor moved by the D-pad, from the last row to the first
 * and back, or a page by L and R, with its top row kept so that the
 * cursor shows
 */
static void list_move(u32 down, int n, int rows, int *at, int *top)
{
	if (n <= 0) {
		*at = *top = 0;
		return;
	}
	if (down & KEY_DUP)
		*at = *at > 0 ? *at - 1 : n - 1;
	if (down & KEY_DDOWN)
		*at = *at + 1 < n ? *at + 1 : 0;
	/* L and R a page up and down, stopping at the ends */
	if (down & KEY_L)
		*at = *at > rows ? *at - rows : 0;
	if (down & KEY_R)
		*at = *at + rows < n ? *at + rows : n - 1;
	if (*at >= n)
		*at = n - 1;
	if (*at < *top)
		*top = *at;
	if (*at >= *top + rows)
		*top = *at - rows + 1;
}

/*
 * A list on the bottom screen in the game's art (ui.c), with ui.pak: a
 * title and a word in its corner, a window of PAGE_ROWS rows with the
 * cursor's lit and the hand on it, a bar where more rows are than show,
 * and a line of what the buttons do. Each row is a left and a right text.
 */
#define PAGE_ROWS 8
#define ROW_H 22
#define LIST_X 8
#define LIST_Y 30
#define LIST_W 304
#define TEXT_X (LIST_X + 30)
#define LIT 0xFFD87038u
#define BACKDROP 0x18203CFFu
static int g_ui;

struct row {
	char left[64], right[32];
	u32 colour;
};

typedef void (*row_of)(int k, struct row *r);

/* the game's windows are mostly clear over the world: a backdrop here */
static void backdrop(const char *title, const char *corner)
{
	ui_screen(UI_BOTTOM);
	ui_clear();
	ui_fill(0, 0, UI_W, UI_H, BACKDROP);
	ui_frame(0, 0, UI_W, UI_H, 1.0f, 0);
	ui_print(12, 8, title, UI_GOLD);
	if (corner && corner[0])
		ui_print(UI_W - 12 - ui_print_width(corner), 8, corner,
			 UI_WHITE);
}

/* s, cut short with ".." to fit w pixels */
static void fit(char *s, size_t size, float w)
{
	size_t n = strlen(s);

	if (ui_print_width(s) <= w)
		return;
	while (n > 0) {
		s[--n] = 0;
		if (n + 3 > size)
			continue;
		memcpy(s + n, "..", 3);
		if (ui_print_width(s) <= w)
			return;
		s[n] = 0;
	}
}

static void page_list(const char *title, const char *corner, int n, int at,
		      int top, row_of row, const char *empty, const char *keys)
{
	float bar_h = PAGE_ROWS * ROW_H - 4;

	backdrop(title, corner);
	ui_frame(LIST_X, LIST_Y, LIST_W, PAGE_ROWS * ROW_H + 8, 1.0f, 1);
	if (!n)
		ui_print(TEXT_X, LIST_Y + 7, empty, UI_GREY);
	for (int r = 0; r < PAGE_ROWS && top + r < n; ++r) {
		int k = top + r;
		float y = LIST_Y + 4 + r * ROW_H, rw;
		struct row w = { "", "", UI_WHITE };
		u32 c;

		row(k, &w);
		c = k == at ? UI_GOLD : w.colour;
		fit(w.right, sizeof(w.right), LIST_W / 2);
		rw = ui_print_width(w.right);
		fit(w.left, sizeof(w.left), LIST_X + LIST_W - 24 - rw - TEXT_X);
		if (k == at)
			ui_fill(LIST_X + 4, y, LIST_X + LIST_W - 14, y + ROW_H,
				LIT);
		ui_print(TEXT_X, y + 3, w.left, c);
		ui_print(LIST_X + LIST_W - 18 - rw, y + 3, w.right, c);
		if (k == at)
			ui_hand(TEXT_X - 4, y, ROW_H);
	}
	if (n > PAGE_ROWS) {
		float x = LIST_X + LIST_W - 11, y = LIST_Y + 6;

		ui_fill(x, y, x + 4, y + bar_h, 0x00000060u);
		ui_fill(x, y + bar_h * top / n, x + 4,
			y + bar_h * (top + PAGE_ROWS) / n, UI_GOLD);
	}
	ui_print(12, 218, keys, UI_GREY);
	ui_show(1);
}

/* the row of page_list's under a touch, or -1 */
static int page_row_at(int px, int py, int n, int top)
{
	int r = (py - (LIST_Y + 4)) / ROW_H;

	if (px < LIST_X || px >= LIST_X + LIST_W || py < LIST_Y + 4 ||
	    r >= PAGE_ROWS || top + r >= n)
		return -1;
	return top + r;
}

/*
 * A home point crystal's menu (HP_EVENT), on rows 21 to 28: setting our
 * home point, or going to another we have been to. Its numbers: 1 when
 * travel is on, then four words of bits, the home points we have been
 * to, then our gil, and last the crystal's own index (bits 0-15) and
 * 0x20000 when we hold Rhapsody in White.
 */
#define HP_ROWS 6
static int g_hp_page; /* 0 shut, 1 its first page, 2 where to go */
/* a shop's page: 0 shut, SHOP_BUY or SHOP_SELL */
static int g_shop;
#define SHOP_BUY 1
#define SHOP_SELL 2
/* our bags' page: 0 shut, else 1 and the bag shown in g_bag */
static int g_bags;
static int g_hp_at, g_hp_top, g_hp_n;
static u8 g_hp_list[128];
static u32 g_events_seen;
/* an event's choices on the bottom screen (event.c), and its cursor */
static int g_ev_page, g_ev_at, g_ev_top;

static const char *const g_hp_first[] = { "Set as home point", "Travel",
					  "Leave" };

static void hp_row(int k, struct row *r)
{
	const struct xi_event *ev = &g_zone.event;
	int from = ev->num[7] & 0xffff, rhapsody = !!(ev->num[7] & 0x20000);

	if (g_hp_page == 1) {
		snprintf(r->left, sizeof(r->left), "%s", g_hp_first[k]);
		return;
	}
	snprintf(r->left, sizeof(r->left), "%s", hp_name(g_hp_list[k]));
	snprintf(r->right, sizeof(r->right), "%u gil",
		 hp_cost(from, g_hp_list[k], rhapsody));
}

/* a page of ours closed: the tab's text back, if no other page shows */
static void page_closed(void)
{
	if (g_ui && !g_main && !g_menu && !g_hp_page && !g_ev_page && !g_shop &&
	    !g_bags)
		set_tab(g_tab);
}

static void show_hp(void)
{
	const struct xi_event *ev = &g_zone.event;
	const char *const *first = g_hp_first;
	int from = ev->num[7] & 0xffff, rhapsody = !!(ev->num[7] & 0x20000);
	char gil[24];

	if (g_ui && g_hp_page) {
		snprintf(gil, sizeof(gil), "%ld gil", (long)ev->num[5]);
		page_list(g_hp_page == 1 ? "Home Point" : "Travel",
			  g_hp_page == 2 ? gil : "",
			  g_hp_page == 1 ? 3 : g_hp_n, g_hp_at, g_hp_top,
			  hp_row, "Nowhere else yet.",
			  g_hp_page == 1 ? "A: choose  B: leave" :
					   "A: go  B: back");
		return;
	}
	if (g_ui) {
		page_closed();
		return;
	}
	if (g_hp_page && g_tab != TAB_MAIN)
		set_tab(TAB_MAIN);

	on_tab(TAB_MAIN);
	printf("\x1b[20;0H");
	for (int r = 0; r < HP_ROWS + 2; ++r) {
		int k = g_hp_top + r;

		if (g_hp_page == 1 && r < 3)
			printf("%c %s", r == g_hp_at ? '>' : ' ', first[r]);
		else if (g_hp_page == 2 && r < HP_ROWS && k < g_hp_n)
			printf("%c %.26s %u", k == g_hp_at ? '>' : ' ',
			       hp_name(g_hp_list[k]),
			       hp_cost(from, g_hp_list[k], rhapsody));
		else if (g_hp_page == 2 && r == HP_ROWS)
			printf("%ld gil. A: go, B: back", (long)ev->num[5]);
		else if (g_hp_page == 2 && !g_hp_n && !r)
			printf("  nowhere else yet");
		printf("\x1b[K\n");
	}
	on_tab(TAB_DEBUG);
}

/* the crystal answered, and its menu shut */
static void hp_reply(u32 option)
{
	if (option >> 16)
		xi_zone_event_reply(&g_zone, option, 1);
	xi_zone_event_reply(&g_zone, option, 0);
	log_line("home point option %08lx\n", option);
	g_hp_page = 0;
	show_hp();
}

static void hp_pad(u32 down)
{
	const struct xi_event *ev = &g_zone.event;
	int n = g_hp_page == 1 ? 3 : g_hp_n;

	/* as main_pad: made again only for a button */
	if (!down)
		return;
	list_move(down, n, g_ui ? PAGE_ROWS : HP_ROWS, &g_hp_at, &g_hp_top);
	if (down & KEY_A && g_hp_page == 1) {
		if (g_hp_at == 0) {
			hp_reply(1);
			return;
		}
		if (g_hp_at == 2) {
			hp_reply(0);
			return;
		}
		/* the places been to, this zone's too */
		g_hp_n = 0;
		for (int i = 0; ev->num[0] && i < hp_count() && i < 128; ++i)
			if ((ev->num[1 + i / 32] >> (i % 32)) & 1)
				g_hp_list[g_hp_n++] = (u8)i;
		g_hp_page = 2;
		g_hp_at = g_hp_top = 0;
	} else if (down & KEY_A && g_hp_page == 2 && g_hp_n) {
		hp_reply(2u | (u32)g_hp_list[g_hp_at] << 16);
		return;
	}
	if (down & KEY_B) {
		if (g_hp_page == 2) {
			g_hp_page = 1;
			g_hp_at = 1;
			g_hp_top = 0;
		} else {
			hp_reply(0);
			return;
		}
	}
	show_hp();
}

/* our own entity, or NULL */
static const struct xi_entity *me(void)
{
	return g_zone.self_index < XI_ENTITIES ?
		       &g_zone.entity[g_zone.self_index] :
		       NULL;
}

const char *ev_name_of(uint32_t id)
{
	if (id == g_login.character && me() && me()->name[0])
		return me()->name;
	return name_of(id);
}

const char *ev_name_in(int table, long number)
{
	/*
	 * 0x25 names items too, in the lines that count them, and 0x23 in
	 * the lists of 0xD4's
	 */
	if (table >= EV_ITEMS - 1 && table <= EV_ITEMS + 1 && number > 0 &&
	    number < 0x10000)
		return name_in(&g_item_names, (u16)number);
	if (table == EV_KEY_ITEMS && number >= 0 && number < 0x10000)
		return name_in(&g_key_item_names, (u16)number);
	if (table == EV_ZONES && number >= 0 && number < 0x10000)
		return name_in(&g_zone_names, (u16)number);
	return "";
}

static void chat_line(u8 kind, const char *line);

static u32 g_ev_nums, g_ev_answers;
static int g_ev_shown = EV_OFF;
static char g_ev_logged[1024];

/* the event's choices, as rows: line k of ev_choice()'s list */
static void ev_row(int k, struct row *r)
{
	const char *list, *s;
	int n, at;

	ev_choice(&list, &n, &at);
	s = list;
	for (int i = 0; i < k && s; ++i) {
		s = strchr(s, '\n');
		if (s)
			++s;
	}
	if (!s)
		return;
	while (*s == ' ')
		++s;
	snprintf(r->left, sizeof(r->left), "%.*s",
		 (int)(strchr(s, '\n') ? strchr(s, '\n') - s : strlen(s)), s);
}

static void show_ev_page(void)
{
	const char *list;
	int n, at;

	ev_choice(&list, &n, &at);
	if (g_ui) {
		page_list(ev_speaker() ? ev_name_of(ev_speaker()) : "Choose",
			  "", n, g_ev_at, g_ev_top, ev_row, "",
			  "A: choose  B: cancel");
		return;
	}
	on_tab(TAB_MAIN);
	printf("\x1b[20;0H");
	for (int r = 0; r < HP_ROWS + 2; ++r) {
		struct row w = { "", "", 0 };

		if (g_ev_top + r < n)
			ev_row(g_ev_top + r, &w);
		printf("%c %.36s\x1b[K\n", g_ev_top + r == g_ev_at ? '>' : ' ',
		       w.left);
	}
	on_tab(TAB_DEBUG);
}

/* the script's state shown: its choices page opened or shut */
static void ev_shown(int state)
{
	static char shown[256];
	const size_t half = sizeof(shown) / 2;
	int n, at;
	const char *list = NULL, *question;

	/* the next choices can follow the last at once: they show too */
	question = state == EV_ASK ? ev_choice(&list, &n, &at) : "";
	if (!list)
		list = "";
	if (state == g_ev_shown &&
	    (state != EV_ASK || (!strncmp(shown, question, half - 1) &&
				 !strncmp(shown + half, list, half - 1))))
		return;
	g_ev_shown = state;
	if (state == EV_ASK) {
		snprintf(shown, half, "%s", question);
		snprintf(shown + half, half, "%s", list);
		ev_choice(&list, &n, &g_ev_at);
		g_ev_top = g_ev_at >= PAGE_ROWS ? g_ev_at - PAGE_ROWS + 1 : 0;
		g_ev_page = 1;
		show_ev_page();
	} else if (g_ev_page) {
		g_ev_page = 0;
		page_closed();
		if (!g_ui)
			set_tab(g_tab);
	}
}

/*
 * The event's script, each frame: the server's numbers and answers in,
 * its replies out
 */
static void forget_said(void);

static void run_event(void)
{
	u32 option;
	int update;

	if (ev_state() == EV_OFF && g_ev_shown == EV_OFF)
		return;
	if (g_zone.event_nums != g_ev_nums) {
		const s32 *n = g_zone.event_num;

		g_ev_nums = g_zone.event_nums;
		ev_numbers(n);
		log_line("event numbers %ld %ld %ld %ld %ld %ld %ld %ld\n",
			 (long)n[0], (long)n[1], (long)n[2], (long)n[3],
			 (long)n[4], (long)n[5], (long)n[6], (long)n[7]);
	}
	if (g_zone.event_answers != g_ev_answers) {
		g_ev_answers = g_zone.event_answers;
		ev_answered();
	}
	ev_run();
	if (ev_state() == EV_TEXT && strcmp(ev_text(), g_ev_logged)) {
		char line[600];

		snprintf(g_ev_logged, sizeof(g_ev_logged), "%s", ev_text());
		snprintf(line, sizeof(line), "%s%s%s",
			 ev_speaker() ? ev_name_of(ev_speaker()) : "",
			 ev_speaker() ? ": " : "", ev_text());
		for (char *c = line; *c; ++c)
			if (*c == '\n')
				*c = ' ';
		chat_line(0, line);
		log_line("event text: %.300s\n", line);
	}
	while (ev_reply(&option, &update)) {
		xi_zone_event_reply(&g_zone, option, update);
		log_line("event %u %s, option %lu\n", g_zone.event.id,
			 update ? "update" : "end", (unsigned long)option);
		if (!update)
			forget_said();
	}
	ev_shown(ev_state());
}

/* the line that shows, page by page, and the choices: the game's buttons */
static int g_talk_page;

static void ev_pad(u32 down)
{
	const char *list;
	int n, at;

	if (!down)
		return;
	if (ev_state() == EV_TEXT && down & (KEY_A | KEY_B)) {
		/* without ui.pak, the line is in the log: on at once */
		if (!g_ui)
			ev_next();
		++g_talk_page;
		return;
	}
	if (ev_state() != EV_ASK)
		return;
	ev_choice(&list, &n, &at);
	list_move(down, n, PAGE_ROWS, &g_ev_at, &g_ev_top);
	if (down & (KEY_A | KEY_B))
		log_line("event choice %d of %d%s: %.200s\n", g_ev_at, n,
			 down & KEY_A ? "" : " (cancelled)", list ? list : "");
	if (down & KEY_A)
		ev_pick(g_ev_at);
	else if (down & KEY_B)
		ev_pick(-1);
	else
		show_ev_page();
	if (down & (KEY_A | KEY_B))
		run_event();
}

static int start_event(const struct xi_event *ev)
{
	const struct xi_entity *m = me();

	ev_player(g_login.character, m ? m->name : "", g_zone.stats.job,
		  g_zone.stats.level, m ? m->race : 0);
	g_ev_nums = g_zone.event_nums;
	g_ev_answers = g_zone.event_answers;
	g_talk_page = 0;
	if (!ev_start(ev->npc, ev->index, ev->id, ev->num))
		return 0;
	run_event();
	return 1;
}

/*
 * An event begun: a crystal's opens its menu, any other runs its
 * script (event.c). One with no script found is ended at once.
 */
static void events(void)
{
	const struct xi_event *ev = &g_zone.event;
	char line[64];

	if (g_zone.events == g_events_seen)
		return;
	g_events_seen = g_zone.events;
	log_line(
		"event %u from %08lx, numbers %ld %ld %ld %ld %ld %ld %ld %08lx\n",
		ev->id, ev->npc, (long)ev->num[0], (long)ev->num[1],
		(long)ev->num[2], (long)ev->num[3], (long)ev->num[4],
		(long)ev->num[5], (long)ev->num[6], (unsigned long)ev->num[7]);
	if (ev->id >= HP_EVENT && ev->id < HP_EVENT + HP_EVENTS) {
		g_hp_page = 1;
		g_hp_at = g_hp_top = 0;
		show_hp();
		return;
	}
	if (start_event(ev))
		return;
	log_line("event %u: no script\n", ev->id);
	xi_zone_event_reply(&g_zone, 0, 0);
	snprintf(line, sizeof(line), "event %u: not done here", ev->id);
	say_long(line);
}

/*
 * The Chat, Party and LS tabs' lines: all chat, the party's, the
 * linkshells', each on rows 0 to CHAT_ROWS - 1
 */
#define CHAT_ROWS 27
static struct {
	char line[CHAT_ROWS][41];
	u32 n;
} g_logs[3];

static void show_log(int which)
{
	u32 n = g_logs[which].n;

	g_tab_dirty = 1;
	on_tab(TAB_CHAT + which);
	for (u32 r = 0; r < CHAT_ROWS; ++r) {
		u32 k = n > CHAT_ROWS ? n - CHAT_ROWS + r : r;

		printf("\x1b[%lu;0H%s\x1b[K", r,
		       k < n ? g_logs[which].line[k % CHAT_ROWS] : "");
	}
	on_tab(TAB_DEBUG);
}

static void add_log(int which, const char *line, u32 colour)
{
	size_t len = strlen(line);

	hist_add(1 + which, line, colour);
	for (size_t at = 0; at < len; at += 40)
		snprintf(g_logs[which].line[g_logs[which].n++ % CHAT_ROWS],
			 sizeof(g_logs[which].line[0]), "%.40s", line + at);
	show_log(which);
}

/* the game's colours of chat by its kind: say, shout, tell... */
static u32 chat_colour(u8 kind)
{
	return kind == 1  ? 0xFFA868FFu :
	       kind == 3  ? 0xFF98D8FFu :
	       kind == 4  ? 0x78E0FFFFu :
	       kind == 5  ? 0x98FF98FFu :
	       kind == 27 ? 0x98FFC8FFu :
	       kind == 26 ? 0xFFD848FFu :
			    UI_WHITE;
}

/* a line said, on the Main tab's log and the chat tabs it belongs to */
static void chat_line(u8 kind, const char *line)
{
	u32 c = chat_colour(kind);

	say_coloured(line, c);
	add_log(0, line, c);
	if (kind == 4)
		add_log(1, line, c);
	if (kind == 5 || kind == 27)
		add_log(2, line, c);
}

/* the lines of chat come, with who said them and how */
static void chats(void)
{
	static u32 seen;

	if (g_zone.nchats - seen > XI_CHATS)
		seen = g_zone.nchats - XI_CHATS;
	for (; seen < g_zone.nchats; ++seen) {
		const struct xi_chat *c = &g_zone.chat[seen % XI_CHATS];
		const char *how = c->kind == 1	? "(shout) " :
				  c->kind == 3	? "(tell) " :
				  c->kind == 4	? "(party) " :
				  c->kind == 5	? "(ls) " :
				  c->kind == 26 ? "(yell) " :
						  "";
		char line[200];

		snprintf(line, sizeof(line), "%s%s: %s", how, c->name, c->text);
		chat_line(c->kind, line);
	}
}

/*
 * What NPCs said outside an event, waiting over the world in turn
 * (talk_window) until A reads each through or B lets them all go
 */
#define SAID_LINES 8
#define FIRST_NPC 0x01000000 /* ids below are players' */
static struct said {
	char text[512], by[24];
} g_said[SAID_LINES];
static u32 g_said_first, g_said_end;
static int g_said_page, g_said_pages;

/* what NPCs said, let go when an event ends or a shop opens */
static void forget_said(void)
{
	g_said_first = g_said_end;
	g_said_page = 0;
}
static void shops(void);

/*
 * The zone's music for what goes on: dead, fighting (with a party or
 * alone), or the day's or the night's (night from 18:00 to 6:00)
 */
static void music(void)
{
	const u16 *m = g_zone.music;
	float hour = vana_hour();
	int slot = we_are_dead()		    ? XI_MUSIC_DEATH :
		   g_engaged && g_zone.nmembers > 1 ? XI_MUSIC_PARTY_BATTLE :
		   g_engaged			    ? XI_MUSIC_SOLO_BATTLE :
		   hour >= 6.0f && hour < 18.0f	    ? XI_MUSIC_DAY :
						      XI_MUSIC_NIGHT;

	audio_music(m[slot] ? m[slot] : m[XI_MUSIC_DAY]);
}

static void talks(void)
{
	static u32 seen;

	if (g_zone.ntalks - seen > XI_TALKS)
		seen = g_zone.ntalks - XI_TALKS;
	for (; seen < g_zone.ntalks; ++seen) {
		const struct xi_talk *t = &g_zone.talk[seen % XI_TALKS];
		struct said *s = &g_said[g_said_end % SAID_LINES];
		char line[600];

		ev_line(t->message, t->num, s->text, sizeof(s->text));
		if (!s->text[0])
			snprintf(s->text, sizeof(s->text), "(line %u)",
				 t->message);
		snprintf(s->by, sizeof(s->by), "%s",
			 t->named ? ev_name_of(t->npc) : "");
		snprintf(line, sizeof(line), "%s%s%s", s->by,
			 s->by[0] ? ": " : "", s->text);
		for (char *c = line; *c; ++c)
			if (*c == '\n' || *c == '\v')
				*c = ' ';
		chat_line(0, line);
		log_line("talk %08lx %u: %s\n", t->npc, t->message, line);
		/* the server's own notices come as from us: the log's alone */
		if (t->npc < FIRST_NPC)
			continue;
		/* said again as it still shows: once */
		if (g_said_end != g_said_first) {
			const struct said *last =
				&g_said[(g_said_end - 1) % SAID_LINES];

			if (last != s && !strcmp(last->text, s->text) &&
			    !strcmp(last->by, s->by))
				continue;
		}
		if (++g_said_end - g_said_first > SAID_LINES)
			g_said_first = g_said_end - SAID_LINES;
	}
}

/* A: the shown line's next page, or the next line; B: none */
static int said_pad(u32 down)
{
	if (g_said_first == g_said_end || !(down & (KEY_A | KEY_B)))
		return 0;
	if (down & KEY_A && g_said_page + 1 < g_said_pages) {
		++g_said_page;
		return 1;
	}
	g_said_first = down & KEY_B ? g_said_end : g_said_first + 1;
	g_said_page = 0;
	return 1;
}

/*
 * Each entity's casting, till when at the most (a spell's end comes as
 * its own action); a start plays its first motion, then the casting
 */
#define CAST_MS 15000
static u64 g_cast_until[XI_ENTITIES];

static int casting(u32 id, int begun)
{
	for (int i = 0; i < XI_ENTITIES; ++i)
		if (g_zone.entity[i].seen && g_zone.entity[i].id == id) {
			g_cast_until[i] = begun ? osGetTime() + CAST_MS : 0;
			return begun ? gear_play(id, GEAR_CAST_START) : 1;
		}
	return -1;
}

/* us or a party member's, as targets the D-pad's up and down reach */
static int in_party(int i)
{
	if (i == g_zone.self_index)
		return 1;
	for (int k = 0; k < g_zone.nmembers; ++k)
		if (g_zone.member[k].index == i &&
		    g_zone.entity[i].id == g_zone.member[k].id &&
		    g_zone.entity[i].seen)
			return 1;
	return 0;
}

static void battle(void)
{
	static int was_dead;
	u32 me = g_login.character;

	/* a target dead or gone, or we are: the server stops the fight */
	if (we_are_dead())
		g_engaged = 0;
	if (we_are_dead() != was_dead) {
		was_dead = we_are_dead();
		say_long(was_dead ? "You were defeated. A, A: return home." :
				    "You are back on your feet.");
		add_log(0, was_dead ? "You were defeated." : "You got up.",
			LOG_COLOUR);
		show_health();
	}
	if (g_target >= 0 && !targetable(g_target) && !in_party(g_target)) {
		g_target = -1;
		g_engaged = 0;
		g_menu = 0;
		show_menu();
	}

	if (g_zone.nactions - g_actions_seen > XI_ACTIONS)
		g_actions_seen = g_zone.nactions - XI_ACTIONS;
	for (; g_actions_seen < g_zone.nactions; ++g_actions_seen) {
		const struct xi_action *a =
			&g_zone.actions[g_actions_seen % XI_ACTIONS];
		int hit = a->message == 1 || a->message == 67;
		char line[96];

		int played = -1, flinched = -1;

		/*
		 * a melee round (1) or a monster's skill (11); a spell begun
		 * (8, "starts casting" 3 on itself or 327 on another, else
		 * stopped) and finished (4)
		 */
		if (a->category == 1)
			played = gear_play(a->actor,
					   GEAR_ATTACK + g_actions_seen % 3);
		else if (a->category == 11)
			played = gear_play(a->actor, GEAR_ATTACK3);
		else if (a->category == 8)
			played = casting(a->actor,
					 a->message == 3 || a->message == 327);
		else if (a->category == 4 && casting(a->actor, 0) >= 0)
			played = gear_play(a->actor, GEAR_CAST_END);
		if (hit && a->target)
			flinched = gear_play(a->target, GEAR_HIT);
		log_line("action %08lx %u/%u on %08lx: %lu, played %d %d\n",
			 a->actor, a->category, a->message, a->target, a->value,
			 played, flinched);
		if (a->actor == me && a->target)
			g_foe = a->target;
		else if (a->target == me)
			g_foe = a->actor;
		if (a->category == 1 && hit)
			snprintf(line, sizeof(line), "%s %s %s: %lu",
				 name_of(a->actor),
				 a->message == 67 ? "crits" : "hits",
				 name_of(a->target), a->value);
		else if (a->category == 1)
			snprintf(line, sizeof(line), "%s misses %s",
				 name_of(a->actor), name_of(a->target));
		/*
		 * a spell finished (4: its number the argument; 8 began it,
		 * its number the value), a weapon skill (3), a job ability (6)
		 */
		else if (a->category == 4)
			snprintf(line, sizeof(line), "%s: %s on %s: %lu",
				 name_of(a->actor),
				 name_in(&g_spell_names, (u16)a->arg),
				 name_of(a->target), a->value);
		else if (a->category == 8)
			snprintf(line, sizeof(line), "%s casts %s",
				 name_of(a->actor),
				 name_in(&g_spell_names, (u16)a->value));
		else if (a->category == 3)
			snprintf(line, sizeof(line), "%s: %s on %s: %lu",
				 name_of(a->actor),
				 name_in(&g_ability_names, (u16)a->arg),
				 name_of(a->target), a->value);
		else if (a->category == 6)
			snprintf(line, sizeof(line), "%s: %s on %s",
				 name_of(a->actor),
				 name_in(&g_ability_names, (u16)(512 + a->arg)),
				 name_of(a->target));
		else
			snprintf(line, sizeof(line), "%s: %u/%u on %s: %lu",
				 name_of(a->actor), a->category, a->message,
				 name_of(a->target), a->value);
		say_long(line);
	}
}

/* the target on row 12, our HP and the last we fought on row 13 */
static void show_health(void)
{
	const struct xi_entity *foe = NULL;

	g_tab_dirty = 1;
	on_tab(TAB_MAIN);
	if (we_are_dead())
		printf("\x1b[2;0Hyou are dead: A, A returns home\x1b[K\n");
	else if (g_target >= 0)
		printf("\x1b[2;0H%s %.15s %u%%, %.1f away\x1b[K\n",
		       g_engaged ? "fighting" : "target",
		       g_zone.entity[g_target].name[0] ?
			       g_zone.entity[g_target].name :
			       "a monster",
		       g_zone.entity[g_target].hpp, distance_to(g_target));
	else
		printf("\x1b[2;0HA: target, L: autorun, R: say\x1b[K\n");

	for (int i = 0; g_foe && i < XI_ENTITIES; ++i)
		if (g_zone.entity[i].seen && g_zone.entity[i].id == g_foe)
			foe = &g_zone.entity[i];
	printf("\x1b[3;0HHP %lu (%u%%) MP %lu TP %lu", g_zone.hp, g_zone.hpp,
	       g_zone.mp, g_zone.tp);
	if (foe)
		printf(", %.12s %u%%", foe->name[0] ? foe->name : "foe",
		       foe->hpp);
	printf("\x1b[K\n");
	on_tab(TAB_DEBUG);
}

static void net_frame(float dt)
{
	if (!xi_zone_poll(&g_zone, 0)) {
		on_tab(TAB_MAIN);
		printf("\x1b[18;0Hnetwork: %s\x1b[K\n", g_zone.err);
		on_tab(TAB_DEBUG);
		log_line("network: %s\n", g_zone.err);
		g_net = 0;
		g_leave = g_zone.logged_out;
		return;
	}
	/* a new zone: our character placed again, and the others logged */
	/* put somewhere in the zone: our character placed again there */
	if (g_zone.moved != g_moved) {
		g_moved = g_zone.moved;
		g_placed = 0;
		g_in_line = 1;
	}
	if (g_zone.changes != g_changes) {
		u32 ip = g_zone.ip;

		log_line("zone change %lu: to %lu.%lu.%lu.%lu:%u\n",
			 g_zone.changes, ip >> 24, (ip >> 16) & 255,
			 (ip >> 8) & 255, ip & 255, g_zone.port);
		g_changes = g_zone.changes;
		g_placed = 0;
		g_walking = 0;
		memset(g_logged, 0, sizeof(g_logged));
		memset(g_status, 0, sizeof(g_status));
		memset(g_cast_until, 0, sizeof(g_cast_until));
		g_foe = 0;
		g_target = -1;
		g_engaged = 0;
		/* arrived: in a line there, it is not taken until left */
		g_in_line = 1;
	}
	/* until the zone answers: what comes, and what our key opens */
	if (!g_zone.logged_in && osGetTime() - g_waited >= 2000) {
		g_waited = osGetTime();
		log_line("waiting: %lu packets, %lu unreadable, %lu not sent\n",
			 g_zone.received, g_zone.unreadable, g_zone.not_sent);
	}
	if (g_zone.logged_in && (int)g_zone.zone != g_pack_zone)
		zone_pack(g_zone.zone);
	/* the camera to our character once, when the server first says where */
	if (!g_placed && g_zone.logged_in) {
		/*
		 * standing on the ground, which the server is told with our
		 * next place, as the game does
		 */
		g_me[0] = g_zone.pos[0];
		g_me[1] = ground(g_zone.pos[0], g_zone.pos[1], g_zone.pos[2]);
		g_me[2] = g_zone.pos[2];
		g_me_yaw = g_zone.yaw;
		if (g_zone.speed) {
			g_me_speed = g_zone.speed;
			g_me_speed_base = g_zone.speed_base;
		}
		memcpy(g_zone.pos, g_me, sizeof(g_me));
		to_self();
		g_placed = 1;
		log_line("we are %u, status %u, hp %u%%\n", g_zone.self_index,
			 g_zone.status, g_zone.hpp);
		{
			const char *area = name_in(&g_zone_names, g_zone.zone);
			char line[64];

			if (strcmp(area, "?")) {
				snprintf(line, sizeof(line), "Entering %s.",
					 area);
				chat_line(0, line);
			}
		}
		g_walking = 1;
	}
	g_players = g_dressed = g_modelled = g_models_drawn = 0;
	gear_focus(g_me);
	for (int i = 0; i < XI_ENTITIES; ++i) {
		const struct xi_entity *e = &g_zone.entity[i];
		/* players, dressed NPCs and models: what gear.c draws */
		int dressed = (e->kind == XI_PLAYER || e->kind == XI_DRESSED) &&
			      e->race >= 1 && e->race <= 8;
		int here = e->seen && !e->hidden &&
			   (dressed || (e->kind == XI_MODEL && e->model));
		/*
		 * the server does not say we fight in our own updates: we
		 * know, from what we sent
		 */
		u8 status = e->id == g_login.character && g_engaged &&
					    e->status != 2 && e->status != 3 ?
				    1 :
				    e->status;
		int motion = GEAR_IDLE, ok;
		int dead = status == 2 || status == 3;
		int run = status == 1 ? GEAR_BATTLE_RUN : GEAR_RUN;
		int log = e->seen && e->kind != XI_PLAYER &&
			  e->id != g_logged[i];

		if (log) {
			g_logged[i] = e->id;
			log_line(
				"%u: %08lx kind %u model %u race %u hide %u status %u %.1f %.1f %.1f %s\n",
				i, e->id, e->kind, e->model, e->race, e->hidden,
				e->status, e->pos[0], e->pos[1], e->pos[2],
				name_of(e->id));
		}
		if (e->seen && !e->hidden && e->kind == XI_DRESSED)
			++g_dressed;
		else if (e->seen && !e->hidden && e->kind == XI_MODEL)
			++g_modelled;
		if (e->kind == XI_OTHER && !log &&
		    e->status != g_other_status[i])
			log_line("%u: %s: status %u to %u\n", i, name_of(e->id),
				 g_other_status[i], e->status);
		g_other_status[i] = e->status;

		if (!here) {
			if (g_player[i]) {
				gear_remove(g_player[i]);
				log_line(
					"%u: gone: seen %u hide %u kind %u model %u, %lu KB heap free\n",
					i, e->seen, e->hidden, e->kind,
					e->model, heap_free_kb());
			}
			g_player[i] = 0;
			g_shown_ok[i] = 0;
			g_still[i] = STILL;
			g_status[i] = 0;
			continue;
		}
		/* standing in battle, or dead: dying first, once */
		if (dead)
			motion = GEAR_DEAD;
		else if (g_cast_until[i] > osGetTime())
			motion = GEAR_CAST;
		else if (status == 1)
			motion = GEAR_BATTLE;
		/* our own character where we walk it, not the server's word */
		if (g_walking && e->id == g_login.character) {
			if (e->speed) {
				g_me_speed = e->speed;
				g_me_speed_base = e->speed_base;
			}
			ok = gear_set(e->id, e->race, e->look, g_me, g_me_yaw,
				      g_me_moving ? run : motion,
				      g_me_moving ?
					      motion_rate(g_me_speed,
							  g_me_speed_base) :
					      1.0f);
		} else {
			turn(i, e->yaw, !g_shown_ok[i], dt);
			if (glide(i, e, dt))
				g_still[i] = 0.0f;
			else
				g_still[i] += dt;
			if (g_still[i] < STILL && !dead)
				motion = run;
			float rate =
				motion == run ?
					motion_rate(e->speed, e->speed_base) :
					1.0f;

			ok = dressed ?
				     gear_set(e->id, e->race, e->look,
					      g_shown[i], g_shown_yaw[i],
					      motion, rate) :
				     gear_set_model(e->id, e->model, g_shown[i],
						    g_shown_yaw[i], motion,
						    rate);
		}
		if (log)
			log_line("%u: %s, %lu KB linear free\n", i,
				 ok ? "drawn" : "not made",
				 (unsigned long)(linearSpaceFree() / 1024));
		/* one drawn before and not now, or its model changed: once */
		if (!log && g_player[i] == e->id &&
		    (!ok || e->model != g_model_was[i]) && !g_unmade[i]) {
			g_unmade[i] = 1;
			log_line(
				"%u: %s: kind %u model %u (was %u) motion %d, %lu KB heap, %lu KB linear free\n",
				i, ok ? "model changed" : "not drawn now",
				e->kind, e->model, g_model_was[i], motion,
				heap_free_kb(),
				(unsigned long)(linearSpaceFree() / 1024));
		}
		if (log || ok)
			g_model_was[i] = e->model;
		if (log)
			g_unmade[i] = 0;
		/* dying, drawing the weapon to fight, sheathing it after */
		if (ok && g_player[i] == e->id && status != g_status[i]) {
			if (dead && g_status[i] != 2 && g_status[i] != 3)
				gear_play(e->id, GEAR_DIE);
			else if (status == 1 && !g_status[i])
				gear_play(e->id, GEAR_DRAW);
			else if (!status && g_status[i] == 1)
				gear_play(e->id, GEAR_SHEATHE);
		}
		if (ok && status != g_status[i])
			log_line("%u: status %u to %u, hp %u%%, motion %d\n", i,
				 g_status[i], status, e->hpp, motion);
		g_status[i] = status;
		if (ok) {
			g_player[i] = e->id;
			if (dressed)
				++g_players;
			else
				++g_models_drawn;
		}
	}
	if (g_placed && g_walking && !g_logout_ms)
		check_lines();
	battle();
	events();
	run_event();
	talks();
	shops();
	music();
	chats();
}

static void gear_crowd(void)
{
	FILE *f;
	char line[256];
	u32 id = 0, n = 0, kinds = 0;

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
		gear_set(++id, (int)race, w, at, yaw, GEAR_IDLE, 1.0f);
	}
	fclose(f);
	gear_counts(&n, &kinds);
	printf("gear crowd: %lu characters, %lu kinds\n", n, kinds);
}

/*
 * A server on a private network: ours, the static server
 * (tools/replay/staticserver.py), which takes !zone. To a public one the
 * line would be said aloud.
 */
static int local_server(void)
{
	u32 ip = g_login.server.ip;

	return ip >> 24 == 10 || ip >> 24 == 127 || ip >> 16 == 0xc0a8 ||
	       ip >> 20 == 0xac1;
}

/* the static server's !zone, for a zone number typed on the keyboard */
/*
 * The keyboard's touch goes on after it shuts (its OK is over the Debug
 * tab): touches wait until that one is let go
 */
static int g_touch_held;

static void ask_zone(void)
{
	SwkbdState kb;
	char text[8], line[24];

	if (!g_net || !local_server())
		return;
	swkbdInit(&kb, SWKBD_TYPE_NUMPAD, 2, 3);
	swkbdSetHintText(&kb, "zone number");
	g_touch_held = 1;
	if (swkbdInputText(&kb, text, sizeof(text)) != SWKBD_BUTTON_CONFIRM ||
	    !text[0])
		return;
	snprintf(line, sizeof(line), "!zone %s", text);
	xi_zone_say(&g_zone, line);
	log_line("asked for zone %s\n", text);
}

/* a line of chat said, from the keyboard (the game's Soft Keyboard) */
static void say_line(void)
{
	SwkbdState kb;
	char text[100], line[120];

	swkbdInit(&kb, SWKBD_TYPE_NORMAL, 2, sizeof(text) - 1);
	swkbdSetHintText(&kb, "say");
	g_touch_held = 1;
	if (swkbdInputText(&kb, text, sizeof(text)) == SWKBD_BUTTON_CONFIRM &&
	    text[0]) {
		xi_zone_say(&g_zone, text);
		/* the server does not send our own lines back */
		snprintf(line, sizeof(line), "you: %s", text);
		chat_line(0, line);
	}
}

/*
 * The main menu (X, the game's Main Menu), over the whole bottom screen:
 * its first page, then our status, the inventory, what we wear. While it
 * shows, the other text goes to the console no screen shows, as for the
 * map. Each page keeps where its cursor was.
 */
enum {
	MAIN_SHUT,
	MAIN_TOP,
	MAIN_STATUS,
	MAIN_ITEMS,
	MAIN_WORN,
	MAIN_PICK, /* what to wear in a slot */
	MAINS
};
#define MAIN_ROWS 24
static int g_main_at, g_main_top;
static int g_page_at[MAINS], g_page_top[MAINS];

/*
 * With ui.pak the first page is our own, in the game's art (ui.c): a
 * button for each page it opens, two to a row, for the D-pad or a touch.
 * Without it, a list of text.
 */
enum {
	CMD_STATUS,
	CMD_EQUIPMENT,
	CMD_ITEMS,
	CMD_MAGIC,
	CMD_ABILITIES,
	CMD_PARTY,
	CMD_LINKSHELL,
	CMD_MAP,
	CMDS
};
static const char *const g_cmd_name[CMDS] = {
	"Status",    "Equipment", "Items",     "Magic",
	"Abilities", "Party",	  "Linkshell", "Map",
};
#define CMD_COLS 2
#define CMD_X 10
#define CMD_Y 34
#define CMD_W 146
#define CMD_H 40
#define CMD_STEP_X 154
#define CMD_STEP_Y 46
static int g_cmd;
static void open_list(int magic);

static void page_enter(int page)
{
	g_main = page;
	g_main_at = g_page_at[page];
	g_main_top = g_page_top[page];
}

static void page_leave(void)
{
	g_page_at[g_main] = g_main_at;
	g_page_top[g_main] = g_main_top;
}

static const char *const g_jobs[] = {
	"",    "WAR", "MNK", "WHM", "BLM", "RDM", "THF", "PLD",
	"DRK", "BST", "BRD", "RNG", "SAM", "NIN", "DRG", "SMN",
	"BLU", "COR", "PUP", "DNC", "SCH", "GEO", "RUN",
};

static const char *job_name(u8 job)
{
	return job < ARRAY_SIZE(g_jobs) ? g_jobs[job] : "?";
}

/* the inventory's slots that hold an item, the first (gil) left out */
static int inventory(u8 *slots)
{
	int n = 0;

	for (int i = 1; i < XI_BAG_SLOTS; ++i)
		if (g_zone.bag[0][i].id)
			slots[n++] = (u8)i;
	return n;
}

static int worn_slot(int bag, int slot)
{
	for (int k = 0; k < 16; ++k)
		if (g_zone.worn[k].slot && g_zone.worn[k].bag == bag &&
		    g_zone.worn[k].slot == slot)
			return 1;
	return 0;
}

static void main_status(void)
{
	static const char *const stat[7] = { "STR", "DEX", "VIT", "AGI",
					     "INT", "MND", "CHR" };
	const struct xi_stats *s = &g_zone.stats;
	long hp = g_zone.hp ? (long)g_zone.hp :
			      (long)s->hp_max * g_zone.hpp / 100;

	printf("Status\n\n");
	printf("%s %u / %s %u\n\n", job_name(s->job), s->level,
	       job_name(s->sub_job), s->sub_level);
	printf("HP %ld / %ld\nMP %ld\nTP %lu\n\n", hp, (long)s->hp_max,
	       (long)s->mp_max, (unsigned long)g_zone.tp);
	for (int i = 0; i < 7; ++i)
		printf("%s %4u %+d\n", stat[i], s->base[i], s->bonus[i]);
	printf("\nAttack %d  Defence %d\n", s->attack, s->defence);
	printf("Gil %lu\n", (unsigned long)g_zone.bag[0][0].count);
}

static void main_items(void)
{
	u8 slots[XI_BAG_SLOTS];
	int n = inventory(slots);

	printf("Items %d/80\n\n", n);
	for (int r = 0; r < MAIN_ROWS && g_main_top + r < n; ++r) {
		const struct xi_item *it =
			&g_zone.bag[0][slots[g_main_top + r]];

		printf("%c%c%.30s", g_main_top + r == g_main_at ? '>' : ' ',
		       worn_slot(0, slots[g_main_top + r]) ? '*' : ' ',
		       item_name(it->id));
		if (it->count > 1)
			printf(" x%lu", (unsigned long)it->count);
		printf("\n");
	}
}

static const char *const g_slot_name[16] = {
	"Main", "Sub",	"Range", "Ammo", "Head", "Body", "Hands", "Legs",
	"Feet", "Neck", "Waist", "Ear",	 "Ear",	 "Ring", "Ring",  "Back",
};

static void main_worn(void)
{
	printf("Equipment\n\n");
	for (int k = 0; k < 16; ++k) {
		const struct xi_worn *w = &g_zone.worn[k];
		const struct xi_item *it =
			w->slot && w->bag < XI_BAGS && w->slot < XI_BAG_SLOTS ?
				&g_zone.bag[w->bag][w->slot] :
				NULL;

		printf("%-6s %.32s\n", g_slot_name[k],
		       it && it->id ? item_name(it->id) : "-");
	}
}

static void cmd_place(int i, int *x, int *y)
{
	*x = CMD_X + (i % CMD_COLS) * CMD_STEP_X;
	*y = CMD_Y + (i / CMD_COLS) * CMD_STEP_Y;
}

/* our jobs and levels ("WAR75/NIN37"), or "" before the server says */
static void jobs_text(char *out, size_t size)
{
	const struct xi_stats *s = &g_zone.stats;

	out[0] = 0;
	if (s->level)
		snprintf(out, size, "%s%u/%s%u", job_name(s->job), s->level,
			 job_name(s->sub_job), s->sub_level);
}

/* the first page with ui.pak: our job and level over the buttons */
static void show_cmds(void)
{
	char jobs[32];

	jobs_text(jobs, sizeof(jobs));
	backdrop("Main Menu", jobs);
	for (int i = 0; i < CMDS; ++i) {
		int x, y;

		cmd_place(i, &x, &y);
		ui_frame(x, y, CMD_W, CMD_H, 1.0f, i == g_cmd);
		if (i == g_cmd)
			ui_fill(x + 3, y + 3, x + CMD_W - 3, y + CMD_H - 3,
				LIT);
		ui_print(x + 36, y + 12, g_cmd_name[i],
			 i == g_cmd ? UI_GOLD : UI_WHITE);
		if (i == g_cmd)
			ui_hand(x + 32, y, CMD_H);
	}
	ui_print(12, 218, "A: open  B: close  or touch one", UI_GREY);
	ui_show(1);
}

/* our HP: the server's, else from its percent of the most */
static long our_hp(void)
{
	return g_zone.hp ? (long)g_zone.hp :
			   (long)g_zone.stats.hp_max * g_zone.hpp / 100;
}

#define HP_COLOUR 0xE8705AFFu
#define MP_COLOUR 0x70D068FFu
#define TP_COLOUR 0x78B0F0FFu
#define TP_MOST 3000

/* a gauge w wide at x, y, part of it full */
static void gauge(float x, float y, float w, float h, long part, long most,
		  u32 colour)
{
	float full = most > 0 ? w * (part > most ? most : part) / most : 0;

	ui_fill(x, y, x + w, y + h, 0x00000080u);
	if (full > 0)
		ui_fill(x, y, x + full, y + h, colour);
}

/* a label and its value at the right of a column, x to x + w */
static void labelled(float x, float y, float w, const char *label,
		     const char *value)
{
	ui_print(x, y, label, UI_GREY);
	ui_print(x + w - ui_print_width(value), y, value, UI_WHITE);
}

static void page_status(void)
{
	static const char *const stat[7] = { "STR", "DEX", "VIT", "AGI",
					     "INT", "MND", "CHR" };
	const struct xi_stats *s = &g_zone.stats;
	char jobs[32], v[32];

	jobs_text(jobs, sizeof(jobs));
	backdrop("Status", jobs);
	ui_frame(LIST_X, LIST_Y, LIST_W, 184, 1.0f, 1);
	snprintf(v, sizeof(v), "%ld/%ld", our_hp(), (long)s->hp_max);
	labelled(20, 40, 132, "HP", v);
	gauge(20, 58, 132, 4, our_hp(), s->hp_max, HP_COLOUR);
	snprintf(v, sizeof(v), "%ld/%ld", (long)g_zone.mp, (long)s->mp_max);
	labelled(20, 66, 132, "MP", v);
	gauge(20, 84, 132, 4, (long)g_zone.mp, s->mp_max, MP_COLOUR);
	snprintf(v, sizeof(v), "%lu", (unsigned long)g_zone.tp);
	labelled(20, 92, 132, "TP", v);
	gauge(20, 110, 132, 4, (long)g_zone.tp, TP_MOST, TP_COLOUR);
	snprintf(v, sizeof(v), "%d", s->attack);
	labelled(20, 126, 132, "Attack", v);
	snprintf(v, sizeof(v), "%d", s->defence);
	labelled(20, 148, 132, "Defence", v);
	snprintf(v, sizeof(v), "%lu", (unsigned long)g_zone.bag[0][0].count);
	labelled(20, 170, 132, "Gil", v);
	for (int i = 0; i < 7; ++i) {
		snprintf(v, sizeof(v), s->bonus[i] ? "%u%+d" : "%u", s->base[i],
			 s->bonus[i]);
		labelled(172, 40 + 22 * i, 128, stat[i], v);
	}
	ui_print(12, 218, "B: back  X: close", UI_GREY);
	ui_show(1);
}

#define WORN_COLOUR 0xA0D8FFFFu

static void item_row(int k, struct row *r)
{
	u8 slots[XI_BAG_SLOTS];
	const struct xi_item *it;

	inventory(slots);
	it = &g_zone.bag[0][slots[k]];
	snprintf(r->left, sizeof(r->left), "%s", item_name(it->id));
	if (it->count > 1)
		snprintf(r->right, sizeof(r->right), "x%lu",
			 (unsigned long)it->count);
	if (worn_slot(0, slots[k]))
		r->colour = WORN_COLOUR;
}

static void worn_row(int k, struct row *r)
{
	const struct xi_worn *w = &g_zone.worn[k];
	const struct xi_item *it = w->slot && w->bag < XI_BAGS &&
						   w->slot < XI_BAG_SLOTS ?
					   &g_zone.bag[w->bag][w->slot] :
					   NULL;

	snprintf(r->left, sizeof(r->left), "%s",
		 it && it->id ? item_name(it->id) : "-");
	snprintf(r->right, sizeof(r->right), "%s", g_slot_name[k]);
	if (!it || !it->id)
		r->colour = UI_GREY;
}

static void page_items(void)
{
	u8 slots[XI_BAG_SLOTS];
	int n = inventory(slots);
	char count[16];

	snprintf(count, sizeof(count), "%d/%d", n,
		 g_zone.bag_size[0] ? g_zone.bag_size[0] - 1 : 80);
	page_list("Items", count, n, g_main_at, g_main_top, item_row,
		  "No items.", "A: use or wear  Y: on target  B: back");
}

static void page_worn(void)
{
	page_list("Equipment", "", 16, g_main_at, g_main_top, worn_row, "",
		  "A: change  B: back  X: close");
}

/*
 * The pieces we could wear in an equipment slot (Equipment's A): first
 * taking off what is there, then the gear in the inventory and the
 * wardrobes that the slot, our main job, level and race allow
 */
#define PICKS (5 * XI_BAG_SLOTS + 1)
#define PICK_REMOVE 0xff
static const u8 g_gear_bags[] = { 0, 8, 10, 11, 12 };
static struct {
	u8 bag, slot;
} g_pick[PICKS];
static int g_npick, g_pick_slot;

/* the equipment slot an item in a bag is worn in, or -1 */
static int worn_in(int bag, int slot)
{
	for (int k = 0; k < 16; ++k)
		if (g_zone.worn[k].slot && g_zone.worn[k].bag == bag &&
		    g_zone.worn[k].slot == slot)
			return k;
	return -1;
}

static void list_picks(void)
{
	g_npick = 0;
	g_pick[g_npick].bag = PICK_REMOVE;
	g_pick[g_npick++].slot = 0;
	for (u32 b = 0; b < ARRAY_SIZE(g_gear_bags); ++b)
		for (int i = 1; i < XI_BAG_SLOTS && g_npick < PICKS; ++i) {
			u8 bag = g_gear_bags[b];

			if (!g_zone.bag[bag][i].id ||
			    !we_can_wear(g_zone.bag[bag][i].id, g_pick_slot))
				continue;
			g_pick[g_npick].bag = bag;
			g_pick[g_npick++].slot = (u8)i;
		}
}

/* what the picks were made of, to the log */
static void log_picks(void)
{
	const struct xi_stats *s = &g_zone.stats;
	int logged = 0;
	u8 race = g_zone.self_index < XI_ENTITIES ?
			  g_zone.entity[g_zone.self_index].race :
			  0;

	log_line(
		"picks for slot %d: job %u level %u race %u, %lu gear, %d picks\n",
		g_pick_slot, s->job, s->level, race, (unsigned long)g_ngear,
		g_npick - 1);
	for (u32 b = 0; b < ARRAY_SIZE(g_gear_bags); ++b)
		for (int i = 1; i < XI_BAG_SLOTS && logged < 24; ++i) {
			u16 id = g_zone.bag[g_gear_bags[b]][i].id, races = 0;
			u16 level = 0, slots;
			u32 jobs = 0;

			if (!id)
				continue;
			slots = gear_slots(id, &races, &level, &jobs);
			log_line(
				"  %u/%d: %u slots %x races %x level %u jobs %lx\n",
				g_gear_bags[b], i, id, slots, races, level,
				(unsigned long)jobs);
			++logged;
		}
}

static void pick_row(int k, struct row *r)
{
	int at;

	if (g_pick[k].bag == PICK_REMOVE) {
		snprintf(r->left, sizeof(r->left), "Remove");
		r->colour = UI_GREY;
		return;
	}
	at = worn_in(g_pick[k].bag, g_pick[k].slot);
	snprintf(r->left, sizeof(r->left), "%s",
		 item_name(g_zone.bag[g_pick[k].bag][g_pick[k].slot].id));
	if (at == g_pick_slot) {
		snprintf(r->right, sizeof(r->right), "Now");
	} else if (at >= 0) {
		snprintf(r->right, sizeof(r->right), "%s", g_slot_name[at]);
		r->colour = WORN_COLOUR;
	} else if (g_pick[k].bag) {
		snprintf(r->right, sizeof(r->right), "Wardrobe");
	}
}

static void page_pick(void)
{
	const char *why = !g_ngear	      ? "No gear data (equip.bin)" :
			  !g_zone.stats.level ? "Job and level not known yet" :
						"Nothing else fits";

	list_picks();
	page_list(g_slot_name[g_pick_slot], g_npick > 1 ? "" : why, g_npick,
		  g_main_at, g_main_top, pick_row, "",
		  "A: wear  B: back  X: close");
}

/* the picks for the slot at the Equipment page's cursor, it on what is worn */
static void pick_enter(void)
{
	const struct xi_worn *w;

	page_leave();
	g_pick_slot = g_main_at;
	w = &g_zone.worn[g_pick_slot];
	g_main = MAIN_PICK;
	g_main_at = g_main_top = 0;
	list_picks();
	log_picks();
	for (int k = 1; k < g_npick && w->slot; ++k)
		if (g_pick[k].bag == w->bag && g_pick[k].slot == w->slot)
			g_main_at = k;
	list_move(0, g_npick, PAGE_ROWS, &g_main_at, &g_main_top);
}

/* the pick at the cursor worn, or what is there taken off, and back */
static void pick_wear(void)
{
	if (g_main_at < g_npick) {
		if (g_pick[g_main_at].bag == PICK_REMOVE)
			xi_zone_equip(&g_zone, 0, 0, g_pick_slot);
		else
			xi_zone_equip(&g_zone, g_pick[g_main_at].bag,
				      g_pick[g_main_at].slot, g_pick_slot);
		log_line("equip %d from %u/%u\n", g_pick_slot,
			 g_pick[g_main_at].bag, g_pick[g_main_at].slot);
	}
	page_enter(MAIN_WORN);
}

/*
 * Gear from the Items page: taken off if worn, else worn in the first
 * slot it fits, the empty one of a pair of ears or rings first. 0 when
 * it is not gear we can wear.
 */
static int item_wear(int slot)
{
	u16 id = g_zone.bag[0][slot].id;
	int at = worn_in(0, slot), to = -1;

	if (at >= 0) {
		xi_zone_equip(&g_zone, 0, 0, at);
		return 1;
	}
	/* ears are slots 11 and 12, rings 13 and 14 */
	for (int k = 0; k < 16; ++k)
		if (we_can_wear(id, k) &&
		    (to < 0 || ((k == 12 || k == 14) && k == to + 1 &&
				g_zone.worn[to].slot && !g_zone.worn[k].slot)))
			to = k;
	if (to < 0)
		return 0;
	xi_zone_equip(&g_zone, 0, slot, to);
	log_line("equip %d from 0/%d\n", to, slot);
	return 1;
}

static void show_main(void)
{
	static const char *const top[] = { "Status", "Items", "Equipment" };

	if (g_ui) {
		if (g_main == MAIN_TOP)
			show_cmds();
		else if (g_main == MAIN_STATUS)
			page_status();
		else if (g_main == MAIN_ITEMS)
			page_items();
		else if (g_main == MAIN_WORN)
			page_worn();
		else
			page_pick();
		return;
	}
	ui_show(0);
	consoleSelect(g_text);
	consoleClear();
	if (g_main == MAIN_TOP) {
		printf("Main menu\n\n");
		for (int i = 0; i < 3; ++i)
			printf("%c %s\n", i == g_main_at ? '>' : ' ', top[i]);
	} else if (g_main == MAIN_STATUS) {
		main_status();
	} else if (g_main == MAIN_ITEMS) {
		main_items();
	} else {
		main_worn();
	}
	printf(g_main == MAIN_ITEMS ?
		       "\x1b[27;0HA: use  Y: on target  B: back  X: close" :
		       "\x1b[27;0HA: open  B: back  X: close");
	on_tab(TAB_DEBUG);
}

static void open_main(void)
{
	if (g_tab == TAB_MAP)
		set_tab(TAB_MAIN);
	g_menu = 0;
	page_enter(MAIN_TOP);
	show_main();
}

static void shut_main(void)
{
	page_leave();
	g_main = MAIN_SHUT;
	set_tab(g_tab);
}

/* a button of the first page: its page, list or tab */
static void cmd_open(void)
{
	if (g_cmd == CMD_STATUS || g_cmd == CMD_ITEMS ||
	    g_cmd == CMD_EQUIPMENT) {
		page_leave();
		page_enter(g_cmd == CMD_STATUS ? MAIN_STATUS :
			   g_cmd == CMD_ITEMS  ? MAIN_ITEMS :
						 MAIN_WORN);
	} else if (g_cmd == CMD_MAGIC || g_cmd == CMD_ABILITIES) {
		shut_main();
		open_list(g_cmd == CMD_MAGIC);
	} else {
		shut_main();
		set_tab(g_cmd == CMD_PARTY     ? TAB_PARTY :
			g_cmd == CMD_LINKSHELL ? TAB_LS :
						 TAB_MAP);
	}
}

/* the first page's D-pad: round its rows and across its columns */
static void cmd_pad(u32 down)
{
	int col = g_cmd % CMD_COLS, row = g_cmd / CMD_COLS;
	int rows = CMDS / CMD_COLS;

	if (down & KEY_DUP)
		row = (row + rows - 1) % rows;
	if (down & KEY_DDOWN)
		row = (row + 1) % rows;
	if (down & KEY_DLEFT)
		col = (col + CMD_COLS - 1) % CMD_COLS;
	if (down & KEY_DRIGHT)
		col = (col + 1) % CMD_COLS;
	g_cmd = row * CMD_COLS + col;
	if (down & KEY_A)
		cmd_open();
}

/* a touch of the first page: the button under it, opened */
static void cmd_touch(int px, int py)
{
	for (int i = 0; i < CMDS; ++i) {
		int x, y;

		cmd_place(i, &x, &y);
		if (px >= x && px < x + CMD_W && py >= y && py < y + CMD_H) {
			g_cmd = i;
			cmd_open();
			if (g_main)
				show_main();
			return;
		}
	}
}

/* the item at slot, on us, or with on_target on the target if there is one */
static void item_use(int slot, int on_target)
{
	int us = !on_target || g_target < 0;
	u32 who = us ? g_login.character : g_zone.entity[g_target].id;
	u16 index = us ? g_zone.self_index : (u16)g_target;

	xi_zone_item(&g_zone, who, index, 0, slot);
	log_line("item %u on %08lx\n", g_zone.bag[0][slot].id, who);
}

static void main_pad(u32 down)
{
	u8 slots[XI_BAG_SLOTS];
	int n;

	/* it comes each frame: the page is made again only for a button */
	if (!down)
		return;
	if (g_main == MAIN_PICK)
		list_picks();
	n = g_main == MAIN_TOP		? 3 :
	    g_main == MAIN_ITEMS	? inventory(slots) :
	    g_ui && g_main == MAIN_WORN ? 16 :
	    g_main == MAIN_PICK		? g_npick :
					  0;
	if (down & KEY_X || (g_ui && g_main == MAIN_TOP && down & KEY_B)) {
		shut_main();
		return;
	}
	if (g_ui && g_main == MAIN_TOP) {
		cmd_pad(down);
		if (g_main)
			show_main();
		return;
	}
	list_move(down, n, g_ui ? PAGE_ROWS : MAIN_ROWS, &g_main_at,
		  &g_main_top);
	if (down & KEY_A && g_main == MAIN_TOP) {
		int page = MAIN_STATUS + g_main_at;

		page_leave();
		page_enter(page);
	} else if (down & KEY_A && g_main == MAIN_WORN && g_ui) {
		pick_enter();
	} else if (down & KEY_A && g_main == MAIN_PICK) {
		pick_wear();
	} else if (down & (KEY_A | KEY_Y) && g_main == MAIN_ITEMS &&
		   g_main_at < n) {
		/* gear is worn or taken off with A, anything else used */
		if (!(down & KEY_A) || !item_wear(slots[g_main_at]))
			item_use(slots[g_main_at], !!(down & KEY_Y));
	} else if (down & KEY_B && g_main == MAIN_PICK) {
		page_enter(MAIN_WORN);
	} else if (down & KEY_B && g_main == MAIN_TOP) {
		shut_main();
		return;
	} else if (down & KEY_B) {
		page_leave();
		page_enter(MAIN_TOP);
	}
	show_main();
}

/*
 * The command menu (A), on the Main tab's rows 20 to 27: what can be
 * done, then a list of the spells, job abilities or weapon skills we
 * know (0x0AA, 0x0AC), used on the target or on us
 */
enum {
	DO_HOME,
	DO_ATTACK,
	DO_DISENGAGE,
	DO_TALK,
	DO_MAGIC,
	DO_ABILITY,
	DO_SKILL,
	DO_TRADE,
	DO_LEAVE,
	DO_BAGS
};
#define MENU_ROWS 6
static int g_menu_list; /* 0 for the first page, else DO_MAGIC... */
static int g_menu_at, g_menu_top, g_menu_n;
static u16 g_menu_ids[1024];
/* where each list's cursor was */
static int g_list_at[DO_BAGS + 1], g_list_top[DO_BAGS + 1];

static int known(int what, u16 *ids);

/*
 * What is offered in a trade: inventory slots and how many of each, kept
 * till the trade is handed over or let go
 */
static u8 g_offer_slot[XI_TRADE_SLOTS];
static u32 g_offer_count[XI_TRADE_SLOTS];
static int g_noffer;

/* a list of the first page's, its cursor where it was */
static void list_enter(int what)
{
	g_menu_list = what;
	if (what == DO_TRADE)
		g_noffer = 0;
	g_menu_n = known(what, g_menu_ids);
	g_menu_at = g_list_at[what];
	g_menu_top = g_list_top[what];
	list_move(0, g_menu_n, g_ui ? PAGE_ROWS : MENU_ROWS, &g_menu_at,
		  &g_menu_top);
}

static int menu_top(u8 *what)
{
	int n = 0;

	if (we_are_dead()) {
		what[n++] = DO_HOME;
		return n;
	}
	/* out of the Mog House the way we came in ("zmrq", 0x05E) */
	if (g_zone.in_mog_house)
		what[n++] = DO_LEAVE;
	if (monster(g_target))
		what[n++] = g_engaged ? DO_DISENGAGE : DO_ATTACK;
	else if (g_target >= 0)
		what[n++] = DO_TALK;
	if (g_target >= 0 && !monster(g_target) &&
	    !g_zone.entity[g_target].is_player)
		what[n++] = DO_TRADE;
	what[n++] = DO_MAGIC;
	what[n++] = DO_ABILITY;
	if (!g_engaged)
		what[n++] = DO_BAGS;
	if (g_engaged)
		what[n++] = DO_SKILL;
	return n;
}

static const char *do_name(int what)
{
	static const char *const name[] = {
		"Return to home point",
		"Attack",
		"Disengage",
		"Talk",
		"Magic",
		"Abilities",
		"Weapon skills",
		"Trade",
		"Leave Mog House",
		"Bags",
	};

	return name[what];
}

/* where an inventory slot is in the offer, or -1 */
static int offered(int slot)
{
	for (int k = 0; k < g_noffer; ++k)
		if (g_offer_slot[k] == slot)
			return k;
	return -1;
}

/*
 * The numbers of what we know of one kind; for a trade, the inventory's
 * slots that hold something, gil's first
 */
static int known(int what, u16 *ids)
{
	if (what == DO_TRADE) {
		int n = 0;

		for (int i = 0; i < XI_BAG_SLOTS; ++i)
			if (g_zone.bag[0][i].id && g_zone.bag[0][i].count)
				ids[n++] = (u16)i;
		return n;
	}
	const u8 *bits = what == DO_MAGIC   ? g_zone.spells :
			 what == DO_ABILITY ? g_zone.job_abilities :
					      g_zone.weapon_skills;
	int nbits = what == DO_MAGIC ? 1024 : 512, n = 0;

	for (int i = 1; i < nbits; ++i)
		if ((bits[i / 8] >> (i % 8)) & 1)
			ids[n++] = (u16)i;
	return n;
}

/* a job ability's name is the ability table's 512 on */
static const char *known_name(int what, u16 id)
{
	if (what == DO_TRADE)
		return id == 0 ? "Gil" : item_name(g_zone.bag[0][id].id);
	return what == DO_MAGIC ? name_in(&g_spell_names, id) :
				  name_in(&g_ability_names,
					  what == DO_ABILITY ? 512 + id : id);
}

static void menu_row(int k, struct row *r)
{
	u8 top[8];

	if (g_menu_list) {
		snprintf(r->left, sizeof(r->left), "%s",
			 known_name(g_menu_list, g_menu_ids[k]));
		if (g_menu_list == DO_TRADE) {
			int slot = g_menu_ids[k], o = offered(slot);
			unsigned long have = g_zone.bag[0][slot].count;

			if (o >= 0) {
				snprintf(r->right, sizeof(r->right),
					 "%lu of %lu",
					 (unsigned long)g_offer_count[o], have);
				r->colour = UI_GOLD;
			} else if (have > 1) {
				snprintf(r->right, sizeof(r->right), "%lu",
					 have);
			}
		}
		return;
	}
	menu_top(top);
	snprintf(r->left, sizeof(r->left), "%s", do_name(top[k]));
}

/* the command menu as a page of ours: the target's name and HP above */
static void page_menu(int n)
{
	static const char *const list_name[] = {
		[DO_MAGIC] = "Magic",
		[DO_ABILITY] = "Abilities",
		[DO_SKILL] = "Weapon Skills",
		[DO_TRADE] = "Trade",
	};
	const struct xi_entity *t = g_target >= 0 ? &g_zone.entity[g_target] :
						    NULL;
	char title[32], hp[16] = "";

	if (g_menu_list)
		snprintf(title, sizeof(title), "%s", list_name[g_menu_list]);
	else
		snprintf(title, sizeof(title), "%s",
			 t ? shown_name(t) : "Commands");
	if (t)
		snprintf(hp, sizeof(hp), "HP %u%%", t->hpp);
	page_list(title, hp, g_menu_list ? g_menu_n : n, g_menu_at, g_menu_top,
		  menu_row, "None known.",
		  g_menu_list == DO_TRADE ?
			  "A: offer  Left/Right: how many  Y: hand over" :
		  g_menu_list ? "A: on target  Y: on you  B: back" :
				"A: choose  B: back");
}

static void show_menu(void)
{
	u8 top[8];
	int n = menu_top(top);

	if (g_ui) {
		if (g_menu)
			page_menu(n);
		else
			page_closed();
		return;
	}
	/* a menu shows over the map's place: the text back */
	if (g_menu && g_tab != TAB_MAIN)
		set_tab(TAB_MAIN);
	on_tab(TAB_MAIN);
	printf("\x1b[20;0H");
	for (int r = 0; r < MENU_ROWS + 2; ++r) {
		int k = g_menu_top + r;

		if (g_menu && !g_menu_list && r < n)
			printf("%c %s", r == g_menu_at ? '>' : ' ',
			       do_name(top[r]));
		else if (g_menu && g_menu_list && r < MENU_ROWS && k < g_menu_n)
			printf("%c %.36s", k == g_menu_at ? '>' : ' ',
			       known_name(g_menu_list, g_menu_ids[k]));
		else if (g_menu && g_menu_list && !g_menu_n && !r)
			printf("  none known");
		else if (g_menu && r == MENU_ROWS + 1)
			printf(g_menu_list ?
				       "A: on target  Y: on you  B: back" :
				       "A: choose  B: back");
		printf("\x1b[K\n");
	}
	on_tab(TAB_DEBUG);
}

/*
 * The command chosen last (a DO_ value, attacking and letting go as
 * one), where the menu opens again; -1 for none yet
 */
static int g_menu_last = -1;

static int same_command(int a, int b)
{
	int fight_a = a == DO_ATTACK || a == DO_DISENGAGE;
	int fight_b = b == DO_ATTACK || b == DO_DISENGAGE;

	return a == b || (fight_a && fight_b);
}

static void open_menu(void)
{
	u8 top[8];
	int n = menu_top(top);

	g_menu = 1;
	g_menu_list = 0;
	g_menu_at = g_menu_top = 0;
	for (int k = 0; k < n; ++k)
		if (same_command(top[k], g_menu_last))
			g_menu_at = k;
}

/* the spell, ability or skill chosen, on the target, or on us */
static void menu_use(int on_us)
{
	int us = on_us || g_target < 0;
	u32 who = us ? g_login.character : g_zone.entity[g_target].id;
	u16 index = us ? g_zone.self_index : (u16)g_target;
	int action = g_menu_list == DO_MAGIC   ? XI_MAGIC :
		     g_menu_list == DO_ABILITY ? XI_JOB_ABILITY :
						 XI_WEAPON_SKILL;

	xi_zone_use(&g_zone, who, index, action, g_menu_ids[g_menu_at]);
	log_line("use %d %u on %08lx\n", action, g_menu_ids[g_menu_at], who);
}

/* a count's step: 1 to 9 by one, then 10 to 90 by ten, and so on */
static u32 count_step(u32 count, int up)
{
	u32 step = 1;

	while (step * 10 <= (up ? count : count - 1))
		step *= 10;
	return step;
}

/*
 * The trade's list: A puts the slot's item in the offer or takes it out,
 * left and right change how many, Y hands the offer to the target
 */
static int trade_pad(u32 down)
{
	int slot = g_menu_n ? g_menu_ids[g_menu_at] : -1;
	int o = slot >= 0 ? offered(slot) : -1;
	u32 have = slot >= 0 ? g_zone.bag[0][slot].count : 0;

	if (down & KEY_A && slot >= 0) {
		if (o >= 0) {
			--g_noffer;
			memmove(g_offer_slot + o, g_offer_slot + o + 1,
				g_noffer - o);
			memmove(g_offer_count + o, g_offer_count + o + 1,
				(g_noffer - o) * sizeof(*g_offer_count));
		} else if (g_noffer < XI_TRADE_SLOTS) {
			g_offer_slot[g_noffer] = (u8)slot;
			g_offer_count[g_noffer++] = slot == 0 ? 1 : have;
		}
		return 1;
	}
	if (down & (KEY_DLEFT | KEY_DRIGHT) && o >= 0) {
		u32 c = g_offer_count[o];

		if (down & KEY_DRIGHT)
			c += count_step(c, 1);
		else if (c > 1)
			c -= count_step(c, 0);
		g_offer_count[o] = c > have ? have : c;
		return 1;
	}
	if (down & KEY_Y) {
		if (g_noffer && g_target >= 0) {
			xi_zone_trade(&g_zone, g_zone.entity[g_target].id,
				      (u16)g_target, g_offer_slot,
				      g_offer_count, g_noffer);
			log_line("trade %d to %u: %s\n", g_noffer, g_target,
				 name_of(g_zone.entity[g_target].id));
		}
		g_noffer = 0;
		g_menu = 0;
		return 1;
	}
	if (down & KEY_B)
		g_noffer = 0;
	return 0;
}

/*
 * A shop's page, which the server opens (0x03E) after its list (0x03C):
 * what it sells and its prices, or what we hold. Y goes from one to the
 * other, left and right choose how many, A buys, or asks the price and
 * then, A again, sells.
 */
static int g_shop_at, g_shop_top;
static u32 g_shop_count = 1;
static u32 g_shop_opens, g_shop_bought, g_shop_bag;
static u32 g_appraisals;
static int g_asked; /* a price asked for, not yet come */
static int g_priced; /* a price come: A sells, B does not */
static u8 g_sell_slots[XI_BAG_SLOTS];
static int g_nsell;

static void sell_list(void)
{
	g_nsell = 0;
	for (int i = 1; i < XI_BAG_SLOTS; ++i)
		if (g_zone.bag[0][i].id && g_zone.bag[0][i].count)
			g_sell_slots[g_nsell++] = (u8)i;
}

static int shop_rows(void)
{
	return g_shop == SHOP_BUY ? g_zone.nshop : g_nsell;
}

static void shop_row(int k, struct row *r)
{
	if (g_shop == SHOP_BUY) {
		const struct xi_shop_item *it = &g_zone.shop[k];

		snprintf(r->left, sizeof(r->left), "%s", item_name(it->item));
		snprintf(r->right, sizeof(r->right), "%lu gil",
			 (unsigned long)it->price);
		return;
	}
	snprintf(r->left, sizeof(r->left), "%s",
		 item_name(g_zone.bag[0][g_sell_slots[k]].id));
	if (g_zone.bag[0][g_sell_slots[k]].count > 1)
		snprintf(r->right, sizeof(r->right), "%lu",
			 (unsigned long)g_zone.bag[0][g_sell_slots[k]].count);
}

static void show_shop(void)
{
	char gil[24], keys[64];

	if (!g_ui || !g_shop) {
		page_closed();
		return;
	}
	snprintf(gil, sizeof(gil), "%lu gil",
		 (unsigned long)g_zone.bag[0][0].count);
	if (g_priced)
		snprintf(keys, sizeof(keys), "Sell for %lu gil?  A: yes  B: no",
			 (unsigned long)g_zone.appraise_price);
	else if (g_asked)
		snprintf(keys, sizeof(keys), "Asking the price...");
	else
		snprintf(keys, sizeof(keys),
			 "%s %lu  Left/Right: how many  Y: %s",
			 g_shop == SHOP_BUY ? "A: buy" : "A: sell",
			 (unsigned long)g_shop_count,
			 g_shop == SHOP_BUY ? "sell" : "buy");
	page_list(g_shop == SHOP_BUY ? "Buy" : "Sell", gil, shop_rows(),
		  g_shop_at, g_shop_top, shop_row,
		  g_shop == SHOP_BUY ? "Nothing for sale." : "Nothing to sell.",
		  keys);
}

static void shop_set(int page)
{
	g_shop = page;
	g_shop_at = g_shop_top = 0;
	g_shop_count = 1;
	g_asked = g_priced = 0;
	sell_list();
	show_shop();
}

/* the server's shop: opened, a price, a purchase, the inventory changed */
static void shops(void)
{
	if (g_zone.shop_opens != g_shop_opens) {
		g_shop_opens = g_zone.shop_opens;
		log_line("shop: %u items\n", g_zone.nshop);
		forget_said();
		g_menu = 0;
		shop_set(SHOP_BUY);
	}
	if (!g_shop)
		return;
	if (g_zone.appraisals != g_appraisals) {
		g_appraisals = g_zone.appraisals;
		if (g_asked) {
			g_asked = 0;
			g_priced = 1;
			show_shop();
		}
	}
	if (g_zone.bought != g_shop_bought) {
		u16 at = g_zone.bought_index;
		char line[96];

		g_shop_bought = g_zone.bought;
		for (int k = 0; k < g_zone.nshop; ++k)
			if (g_zone.shop[k].index == at) {
				snprintf(line, sizeof(line),
					 "You bought %lu %s.",
					 (unsigned long)g_zone.bought_count,
					 item_name(g_zone.shop[k].item));
				chat_line(0, line);
			}
	}
	if (g_zone.bag_changes != g_shop_bag) {
		g_shop_bag = g_zone.bag_changes;
		if (g_shop == SHOP_SELL && !g_priced) {
			sell_list();
			if (g_shop_at >= g_nsell)
				g_shop_at = g_nsell ? g_nsell - 1 : 0;
		}
		show_shop();
	}
}

static void shop_pad(u32 down)
{
	int n = shop_rows();
	u32 most;

	if (!down)
		return;
	if (g_priced || g_asked) {
		if (g_priced && down & KEY_A) {
			xi_zone_shop_sell(&g_zone);
			log_line("shop: sold slot %u for %lu\n",
				 g_zone.appraise_slot,
				 (unsigned long)g_zone.appraise_price);
		}
		if (down & (KEY_A | KEY_B))
			g_asked = g_priced = 0;
		show_shop();
		return;
	}
	if (down & (KEY_DUP | KEY_DDOWN | KEY_L | KEY_R)) {
		list_move(down, n, PAGE_ROWS, &g_shop_at, &g_shop_top);
		g_shop_count = 1;
	}
	most = g_shop == SHOP_BUY ? 99 :
	       n ? g_zone.bag[0][g_sell_slots[g_shop_at]].count :
		   1;
	if (down & KEY_DRIGHT)
		g_shop_count += count_step(g_shop_count, 1);
	else if (down & KEY_DLEFT && g_shop_count > 1)
		g_shop_count -= count_step(g_shop_count, 0);
	if (g_shop_count > most)
		g_shop_count = most;
	if (down & KEY_A && n && g_shop == SHOP_BUY) {
		xi_zone_shop_buy(&g_zone, g_zone.shop[g_shop_at].index,
				 g_shop_count);
		log_line("shop: buy %lu of %u\n", (unsigned long)g_shop_count,
			 g_zone.shop[g_shop_at].item);
	} else if (down & KEY_A && n) {
		u8 slot = g_sell_slots[g_shop_at];

		xi_zone_shop_appraise(&g_zone, slot, g_zone.bag[0][slot].id,
				      g_shop_count);
		g_asked = 1;
	}
	if (down & KEY_Y) {
		shop_set(g_shop == SHOP_BUY ? SHOP_SELL : SHOP_BUY);
		return;
	}
	if (down & KEY_B) {
		g_shop = 0;
		page_closed();
		return;
	}
	show_shop();
}

/*
 * Our bags: Y goes from bag to bag (those we have), A moves the stack
 * under the cursor out to the inventory, or from the inventory into the
 * bag shown last. The server says where we may: the Mog Safe and the
 * Storage in our Mog House, the others anywhere.
 */
static const char *const g_bag_name[] = {
	"Inventory",  "Mog Safe",    "Storage",	 "",
	"Mog Locker", "Mog Satchel", "Mog Sack", "Mog Case",
};
#define BAGS_SHOWN 8
static int g_bag, g_bag_other = 1, g_bag_at, g_bag_top;
static u8 g_bag_slots[XI_BAG_SLOTS];
static int g_nbag;
static u32 g_bag_seen;

static void bag_list(void)
{
	g_nbag = 0;
	for (int i = 1; i < XI_BAG_SLOTS; ++i)
		if (g_zone.bag[g_bag][i].id && g_zone.bag[g_bag][i].count)
			g_bag_slots[g_nbag++] = (u8)i;
	if (g_bag_at >= g_nbag)
		g_bag_at = g_nbag ? g_nbag - 1 : 0;
}

static void bag_row(int k, struct row *r)
{
	const struct xi_item *it = &g_zone.bag[g_bag][g_bag_slots[k]];

	snprintf(r->left, sizeof(r->left), "%s", item_name(it->id));
	if (it->count > 1)
		snprintf(r->right, sizeof(r->right), "%lu",
			 (unsigned long)it->count);
}

static void show_bags(void)
{
	char corner[16], keys[64];

	if (!g_ui || !g_bags) {
		page_closed();
		return;
	}
	snprintf(corner, sizeof(corner), "%d/%u", g_nbag,
		 g_zone.bag_size[g_bag] ? g_zone.bag_size[g_bag] - 1u : 0u);
	snprintf(keys, sizeof(keys), "A: to %s  Y: next bag  B: close",
		 g_bag ? "Inventory" : g_bag_name[g_bag_other]);
	page_list(g_bag_name[g_bag], corner, g_nbag, g_bag_at, g_bag_top,
		  bag_row, "Empty.", keys);
}

/* the next bag we have after g_bag, round to the inventory */
static int next_bag(int from)
{
	for (int k = 1; k <= BAGS_SHOWN; ++k) {
		int b = (from + k) % BAGS_SHOWN;

		if (b == 0 || (g_bag_name[b][0] && g_zone.bag_size[b]))
			return b;
	}
	return 0;
}

static void bags_open(void)
{
	g_bags = 1;
	g_bag = 0;
	g_bag_at = g_bag_top = 0;
	g_bag_seen = g_zone.bag_changes;
	bag_list();
	show_bags();
}

static void bags_pad(u32 down)
{
	if (g_zone.bag_changes != g_bag_seen) {
		g_bag_seen = g_zone.bag_changes;
		bag_list();
		show_bags();
	}
	if (!down)
		return;
	list_move(down, g_nbag, PAGE_ROWS, &g_bag_at, &g_bag_top);
	if (down & KEY_A && g_nbag) {
		u8 slot = g_bag_slots[g_bag_at];
		int to = g_bag ? 0 : g_bag_other;

		xi_zone_move(&g_zone, g_zone.bag[g_bag][slot].count, (u8)g_bag,
			     slot, (u8)to, XI_ANY_SLOT);
		log_line("move bag %d slot %u to bag %d\n", g_bag, slot, to);
	}
	if (down & KEY_Y) {
		g_bag = next_bag(g_bag);
		if (g_bag)
			g_bag_other = g_bag;
		g_bag_at = g_bag_top = 0;
		bag_list();
	}
	if (down & KEY_B) {
		g_bags = 0;
		page_closed();
		return;
	}
	show_bags();
}

static void menu_pad(u32 down)
{
	u8 top[8];
	int n = g_menu_list ? g_menu_n : menu_top(top);

	/* as main_pad: made again only for a button */
	if (!down)
		return;
	list_move(down, n, g_ui ? PAGE_ROWS : MENU_ROWS, &g_menu_at,
		  &g_menu_top);
	if (g_menu_list == DO_TRADE && trade_pad(down)) {
		show_menu();
		return;
	}
	if (g_menu_list) {
		g_list_at[g_menu_list] = g_menu_at;
		g_list_top[g_menu_list] = g_menu_top;
	}
	if (down & KEY_B) {
		if (g_menu_list)
			g_menu_at = g_menu_top = g_menu_list = 0;
		else
			g_menu = 0;
	} else if (g_menu_list && down & (KEY_A | KEY_Y)) {
		if (g_menu_n)
			menu_use(!!(down & KEY_Y));
		g_menu = 0;
	} else if (down & KEY_A && g_menu_at < n) {
		int what = top[g_menu_at];

		g_menu_last = what;
		if (what == DO_HOME) {
			xi_zone_act(&g_zone, g_login.character,
				    g_zone.self_index, XI_HOME_POINT);
			g_menu = 0;
		} else if (what == DO_ATTACK || what == DO_DISENGAGE) {
			fight(what == DO_ATTACK);
			g_menu = 0;
		} else if (what == DO_BAGS) {
			g_menu = 0;
			bags_open();
		} else if (what == DO_LEAVE) {
			xi_zone_line(&g_zone, "zmrq");
			log_line("leave the Mog House\n");
			g_menu = 0;
		} else if (what == DO_TALK) {
			log_line("talk to %u: %s\n", g_target,
				 name_of(g_zone.entity[g_target].id));
			xi_zone_act(&g_zone, g_zone.entity[g_target].id,
				    (u16)g_target, XI_TALK);
			g_menu = 0;
		} else {
			list_enter(what);
		}
	}
	show_menu();
	show_health();
}

/* the command menu at once at the spells or the job abilities we know */
static void open_list(int magic)
{
	g_menu = 1;
	list_enter(magic ? DO_MAGIC : DO_ABILITY);
	show_menu();
}

/* the tabs' names on the last row, the one showing lit, a rule above */
#define TAB_WIDTH 6
static void show_tabs(void)
{
	static const char *const name[TABS] = { "Main",	 "Map", "Chat",
						"Party", "LS",	"Debug" };

	printf("\x1b[28;0H----------------------------------------");
	printf("\x1b[29;0H");
	for (int t = 0; t < TABS; ++t)
		printf("%s%-*s\x1b[0m", t == g_tab ? "\x1b[33;1m" : "",
		       TAB_WIDTH, name[t]);
}

/*
 * The Main, Chat, Party and LS tabs as pages of ours (ui.pak): the Main
 * tab's two lines of how we are over its log, the others' log under
 * their names, each log in a window with its newest lines at the foot,
 * wrapped to its width, and the tabs' names along the foot of the
 * screen, touched to change tab. The Debug tab stays text, the map its
 * own.
 */
#define TABS_Y 216
#define TAB_BUTTON_W (UI_W / TABS)
#define LOG_ROW_H 17
#define LOG_ROWS_MAX 16
#define WRAP_ROWS 8

static int tab_page(int tab)
{
	return tab == TAB_MAIN || (tab >= TAB_CHAT && tab <= TAB_LS);
}

/*
 * The rows a line takes w pixels wide, broken at a space where one
 * fits: where each starts and how long it is
 */
static int wrap(const char *s, float w, int *start, int *len, int max)
{
	int n = 0, at = 0;

	while (s[at] && n < max) {
		float x = 0.0f;
		int k = 0, space = -1;

		while (s[at + k] && x + ui_char_width(s[at + k]) <= w) {
			if (s[at + k] == ' ')
				space = k;
			x += ui_char_width(s[at + k++]);
		}
		if (s[at + k] && space > 0)
			k = space;
		if (!k)
			k = 1;
		start[n] = at;
		len[n++] = k;
		at += k;
		while (s[at] == ' ')
			++at;
	}
	return n;
}

/* a log's newest lines, wrapped, filling rows from the foot up */
static void draw_log(int which, float x, float y, float w, int rows)
{
	struct {
		u32 line;
		int start, len;
	} row[LOG_ROWS_MAX];
	int nrow = 0;

	for (u32 back = 0; back < HIST && back < g_nhist[which] &&
			   nrow < rows && nrow < LOG_ROWS_MAX;
	     ++back) {
		u32 k = (g_nhist[which] - 1 - back) % HIST;
		int start[WRAP_ROWS], len[WRAP_ROWS];
		int n = wrap(g_hist[which][k].text, w, start, len, WRAP_ROWS);

		for (int i = n - 1; i >= 0 && nrow < rows; --i) {
			row[nrow].line = k;
			row[nrow].start = start[i];
			row[nrow++].len = len[i];
		}
	}
	for (int r = 0; r < nrow; ++r) {
		char text[160];

		snprintf(text, sizeof(text), "%.*s", row[r].len,
			 g_hist[which][row[r].line].text + row[r].start);
		ui_print(x, y + (rows - 1 - r) * LOG_ROW_H, text,
			 g_hist[which][row[r].line].colour);
	}
}

/* the Main tab's two lines: what is targeted, then our HP, MP and TP */
static void health_lines(char *first, char *second, size_t size)
{
	if (we_are_dead())
		snprintf(first, size, "You are dead: A, A returns home");
	else if (g_target >= 0)
		snprintf(first, size, "%s %.15s %u%%, %.1f away",
			 g_engaged ? "Fighting" : "Target",
			 g_zone.entity[g_target].name[0] ?
				 g_zone.entity[g_target].name :
				 "a monster",
			 g_zone.entity[g_target].hpp, distance_to(g_target));
	else
		snprintf(first, size, "A: target  L: autorun  R: say");
	snprintf(second, size, "HP %ld  MP %lu  TP %lu", our_hp(),
		 (unsigned long)g_zone.mp, (unsigned long)g_zone.tp);
}

static void show_tab_page(void)
{
	static const char *const name[TABS] = { "Main",	 "Map", "Chat",
						"Party", "LS",	"Debug" };
	static const char *const title[] = { "Chat", "Party", "Linkshell" };
	char first[64], second[64];
	float top;

	g_tab_dirty = 0;
	ui_screen(UI_BOTTOM);
	ui_clear();
	ui_fill(0, 0, UI_W, UI_H, BACKDROP);
	if (g_tab == TAB_MAIN) {
		health_lines(first, second, sizeof(first));
		ui_print(10, 6, first, UI_WHITE);
		ui_print(10, 24, second, UI_GREY);
		top = 44;
	} else {
		ui_print(10, 6, title[g_tab - TAB_CHAT], UI_GOLD);
		top = 26;
	}
	ui_frame(4, top, UI_W - 8, TABS_Y - 2 - top, 1.0f, 0);
	draw_log(g_tab == TAB_MAIN ? 0 : 1 + g_tab - TAB_CHAT, 12, top + 5,
		 UI_W - 24, (int)((TABS_Y - 12 - top) / LOG_ROW_H));
	for (int t = 0; t < TABS; ++t) {
		float x = t * TAB_BUTTON_W;

		ui_frame(x + 1, TABS_Y + 1, TAB_BUTTON_W - 2, UI_H - TABS_Y - 2,
			 1.0f, t == g_tab);
		if (t == g_tab)
			ui_fill(x + 4, TABS_Y + 4, x + TAB_BUTTON_W - 4,
				UI_H - 4, LIT);
		ui_print(x + (TAB_BUTTON_W - ui_print_width(name[t])) / 2,
			 TABS_Y + 3, name[t], t == g_tab ? UI_GOLD : UI_WHITE);
	}
	ui_show(1);
}

static void set_tab(int tab)
{
	if (tab != TAB_MAP)
		g_last_tab = tab;
	g_tab = tab;
	map_on(tab == TAB_MAP);
	/* a tab of ours shows now, or once the page over it closes */
	if (g_ui && tab_page(tab)) {
		if (!g_main && !g_menu && !g_hp_page && !g_ev_page && !g_shop &&
		    !g_bags)
			show_tab_page();
		else
			g_tab_dirty = 1;
		on_tab(TAB_DEBUG);
		return;
	}
	if (g_ui && !g_main && tab != TAB_MAP)
		ui_show(0);
	if (tab != TAB_MAP && !g_main) {
		consoleSelect(g_text);
		consoleClear();
		show_tabs();
		if (tab == TAB_MAIN) {
			show_health();
			show_done();
			show_menu();
			if (g_hp_page)
				show_hp();
		} else if (tab >= TAB_CHAT && tab <= TAB_LS) {
			show_log(tab - TAB_CHAT);
		}
	}
	on_tab(TAB_DEBUG);
}

/* the number an event asks for, on the keyboard's number pad */
static void ask_number(void)
{
	SwkbdState kb;
	char text[16] = "";
	int digits = ev_number_digits();
	long n = -1;

	swkbdInit(&kb, SWKBD_TYPE_NUMPAD, 2, digits);
	swkbdSetHintText(&kb, "how many");
	if (swkbdInputText(&kb, text, sizeof(text)) == SWKBD_BUTTON_CONFIRM &&
	    text[0])
		n = strtol(text, NULL, 10);
	log_line("event number: %ld\n", n);
	ev_give_number(n);
	run_event();
}

/*
 * The game's controller functions, by the buttons' names as on the
 * Switch: A confirms (a target, then the command menu, then its item),
 * B cancels, the D-pad's left and right go from target to target, L is
 * Autorun, R the Soft Keyboard, X the Main Menu, SELECT the next tab, Y
 * the Map
 */
/*
 * Holding B a second gets out of anything: the event ends as if
 * cancelled, every page and box shuts and the screen is made again. What
 * was open goes to the log, to find what held it.
 */
#define ESCAPE_MS 1000
static void escape(void)
{
	log_line("held B: %d %d %d %d %d %d %d, %d %d, %lu, %d\n", g_main,
		 g_menu, g_menu_list, g_hp_page, g_ev_page, g_shop, g_bags,
		 ev_state(), ev_waiting(),
		 (unsigned long)(g_said_end - g_said_first), g_tab);
	ev_abort();
	run_event();
	if (g_main)
		shut_main();
	g_menu = g_menu_list = 0;
	g_hp_page = g_ev_page = 0;
	g_shop = g_bags = 0;
	g_noffer = 0;
	g_asked = g_priced = 0;
	forget_said();
	set_tab(g_tab);
	show_menu();
	show_health();
}

static int held_b(void)
{
	static u64 since;
	static int done;

	if (!(hidKeysHeld() & KEY_B)) {
		since = 0;
		done = 0;
		return 0;
	}
	if (!since)
		since = osGetTime();
	if (done || osGetTime() - since < ESCAPE_MS)
		return 0;
	done = 1;
	return 1;
}

static void pad(u32 down)
{
	if (held_b()) {
		escape();
		return;
	}
	/* in a menu, the D-pad held goes on (hidSetRepeatParameters) */
	if (g_hp_page || g_main || g_menu || g_ev_page || g_shop || g_bags)
		down |= hidKeysDownRepeat() &
			(KEY_DUP | KEY_DDOWN | KEY_DLEFT | KEY_DRIGHT);
	/* an event asking for a number: the keyboard's number pad */
	if (ev_state() == EV_NUMBER) {
		ask_number();
		return;
	}
	/* an event waiting on the server: the buttons wait too */
	if (ev_waiting())
		return;
	/* an event waiting on us takes the buttons */
	if (ev_state() == EV_TEXT || ev_state() == EV_ASK) {
		ev_pad(down);
		return;
	}
	if (!g_hp_page && !g_main && !g_menu && !g_shop && !g_bags &&
	    said_pad(down))
		return;
	if (g_shop) {
		shop_pad(down);
		return;
	}
	if (g_bags) {
		bags_pad(down);
		return;
	}
	if (g_hp_page) {
		hp_pad(down);
		return;
	}
	if (g_main) {
		main_pad(down);
		return;
	}
	if (down & KEY_X) {
		open_main();
		return;
	}
	if (g_menu) {
		menu_pad(down);
		return;
	}
	/* A targets the nearest, then opens the menu: at once with none near */
	if (down & KEY_A) {
		int had = g_target >= 0 || we_are_dead();

		if (!had)
			step_target(1);
		if (had || g_target < 0)
			open_menu();
	}
	if (down & KEY_B && !g_engaged)
		g_target = -1;
	if ((down & (KEY_DLEFT | KEY_DRIGHT)) && !g_engaged)
		step_target(down & KEY_DRIGHT ? 1 : -1);
	if ((down & (KEY_DUP | KEY_DDOWN)) && !g_engaged)
		step_party(down & KEY_DDOWN ? 1 : -1);
	/* L let go, when it was not held to zoom: autorun */
	if (hidKeysUp() & KEY_L) {
		if (!g_zoomed)
			g_autorun = !g_autorun;
		g_zoomed = 0;
	}
	if (down & KEY_R)
		say_line();
	if (down & KEY_SELECT)
		set_tab((g_tab + 1) % TABS);
	if (down & KEY_Y)
		set_tab(g_tab == TAB_MAP ? g_last_tab : TAB_MAP);
	if (down &
	    (KEY_A | KEY_B | KEY_DUP | KEY_DDOWN | KEY_DLEFT | KEY_DRIGHT)) {
		show_menu();
		show_health();
	}
}

/*
 * A touch of a page of ours: a row is the cursor's, and touched again,
 * chosen, as A chooses it
 */
static void ui_touch(int px, int py)
{
	u8 top[8], slots[XI_BAG_SLOTS];
	int k;

	if (!g_main && !g_menu && !g_hp_page && !g_ev_page && !g_shop &&
	    !g_bags) {
		if (py >= TABS_Y)
			set_tab(px / TAB_BUTTON_W < TABS ? px / TAB_BUTTON_W :
							   TABS - 1);
	} else if (g_main == MAIN_TOP) {
		cmd_touch(px, py);
	} else if (g_main == MAIN_ITEMS || g_main == MAIN_WORN ||
		   g_main == MAIN_PICK) {
		k = page_row_at(px, py,
				g_main == MAIN_ITEMS ? inventory(slots) :
				g_main == MAIN_WORN  ? 16 :
						       g_npick,
				g_main_top);
		if (k >= 0 && k == g_main_at) {
			main_pad(KEY_A);
		} else if (k >= 0) {
			g_main_at = k;
			show_main();
		}
	} else if (g_ev_page) {
		const char *list;
		int n, at;

		ev_choice(&list, &n, &at);
		k = page_row_at(px, py, n, g_ev_top);
		if (k >= 0 && k == g_ev_at) {
			ev_pad(KEY_A);
		} else if (k >= 0) {
			g_ev_at = k;
			show_ev_page();
		}
	} else if (g_hp_page) {
		k = page_row_at(px, py, g_hp_page == 1 ? 3 : g_hp_n, g_hp_top);
		if (k >= 0 && k == g_hp_at) {
			hp_pad(KEY_A);
		} else if (k >= 0) {
			g_hp_at = k;
			show_hp();
		}
	} else if (g_menu) {
		k = page_row_at(px, py, g_menu_list ? g_menu_n : menu_top(top),
				g_menu_top);
		if (k >= 0 && k == g_menu_at) {
			menu_pad(KEY_A);
		} else if (k >= 0) {
			g_menu_at = k;
			if (g_menu_list)
				g_list_at[g_menu_list] = k;
			show_menu();
		}
	}
}

static void keys(u32 down)
{
	if (g_net && g_walking)
		pad(down);
	if (g_touch_held && !(hidKeysHeld() & KEY_TOUCH))
		g_touch_held = 0;
	if (down & KEY_TOUCH && !g_touch_held) {
		touchPosition t;

		hidTouchRead(&t);
		int tab = t.px / 8 / TAB_WIDTH;
		/* signed in, the tabs' row, and elsewhere on the Debug tab: */
		int debug = !g_net || g_tab == TAB_DEBUG;

		if (ui_shown())
			ui_touch(t.px, t.py);
		else if (g_net && t.py >= 28 * 8 && !g_main)
			set_tab(tab < TABS ? tab : TABS - 1);
		else if (debug && t.py < 40)
			ask_zone();
		else if (debug && t.px < 160)
			anim_far_on = !anim_far_on;
		else if (debug)
			g_far = g_far >= 240.0f ? 60.0f : g_far * 2.0f;
	}
	/* the D-pad is the game's while we walk our character */
	if (g_net && g_walking)
		down &= ~(u32)(KEY_DUP | KEY_DDOWN | KEY_DLEFT | KEY_DRIGHT);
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
	/* in the zone server's hands: back to our character */
	if ((down & KEY_ZR) && g_net) {
		to_self();
	} else if (down & KEY_ZR) {
		/* the animated characters, around a point ten units ahead */
		float f[3], at[3];

		forward(f);
		for (int i = 0; i < 3; ++i)
			at[i] = g_pos[i] + 10.0f * f[i];
		anim_place(at);
	}
}

/*
 * Over the world on the top screen, as the game's own windows are: ours
 * at the foot of its right side (name, HP, MP and TP) and the target's
 * above it, lit while we fight it. Made each frame, as the world under
 * them is drawn each frame.
 */
#define HUD_X 244
#define HUD_W 150
#define HUD_Y 176
#define HUD_H 58
#define TARGET_H 40
#define HUD_SHADE 0x10182890u

static void hud_window(float x, float y, float h, int lit)
{
	ui_fill(x + 2, y + 2, x + HUD_W - 2, y + h - 2, HUD_SHADE);
	ui_frame(x, y, HUD_W, h, 1.0f, lit);
}

static u32 name_colour(int i)
{
	const struct xi_entity *e = &g_zone.entity[i];

	return crystal(e)   ? 0x50E6FFFFu :
	       e->is_player ? 0x8CBEFFFFu :
	       e->monster   ? 0xFF6E5AFFu :
			      0x8CFF8CFFu;
}

/*
 * What is said, in a window across the foot of the top screen as the
 * game's: who says it, then TALK_LINES lines a page, wrapped to fit
 */
#define TALK_LINES 4
#define TALK_LINE_H 15
#define TALK_W (UI_TOP_W - 8)
#define TALK_H (24 + TALK_LINES * TALK_LINE_H)
#define TALK_MOST 48
static char g_wrapped[TALK_MOST][96], g_wrapped_of[1024];
static int g_nwrapped;

/* s in lines of at most w pixels, broken at spaces and at '\n' */
static void wrap_talk(const char *s, float w)
{
	char line[96];
	int n = 0;

	if (!strcmp(s, g_wrapped_of))
		return;
	snprintf(g_wrapped_of, sizeof(g_wrapped_of), "%s", s);
	g_nwrapped = 0;
	line[0] = 0;
	while (g_nwrapped < TALK_MOST) {
		const char *end = s + strcspn(s, "\n ");
		char word[96];

		snprintf(word, sizeof(word), "%.*s", (int)(end - s), s);
		if (n && ui_print_width(line) + ui_char_width(' ') +
					 ui_print_width(word) >
				 w) {
			snprintf(g_wrapped[g_nwrapped++], 96, "%s", line);
			n = 0;
			line[0] = 0;
		}
		n += snprintf(line + n, sizeof(line) - n, "%s%s", n ? " " : "",
			      word);
		if (n >= (int)sizeof(line))
			n = sizeof(line) - 1;
		if (!*end || *end == '\n') {
			if (g_nwrapped < TALK_MOST)
				snprintf(g_wrapped[g_nwrapped++], 96, "%s",
					 line);
			n = 0;
			line[0] = 0;
			if (!*end)
				break;
		}
		s = end + 1;
	}
}

/* 1 when a line shows, drawn over the world */
static int talk_window(void)
{
	const char *text, *list, *by = "";
	int n, at, page = 0, pages;
	float y = UI_H - TALK_H - 4;

	if (ev_state() == EV_TEXT) {
		text = ev_text();
		page = g_talk_page;
		if (ev_speaker())
			by = ev_name_of(ev_speaker());
	} else if (ev_state() == EV_ASK) {
		text = ev_choice(&list, &n, &at);
		if (ev_speaker())
			by = ev_name_of(ev_speaker());
	} else if (ev_waiting()) {
		text = "Please wait...";
		if (ev_speaker())
			by = ev_name_of(ev_speaker());
	} else if (g_said_first != g_said_end) {
		text = g_said[g_said_first % SAID_LINES].text;
		by = g_said[g_said_first % SAID_LINES].by;
		page = g_said_page;
	} else {
		return 0;
	}
	wrap_talk(text, TALK_W - 20);
	pages = (g_nwrapped + TALK_LINES - 1) / TALK_LINES;
	if (ev_state() == EV_TEXT && page >= pages) {
		/* the last page read: the script goes on */
		g_talk_page = 0;
		ev_next();
		return 1;
	}
	if (page >= pages)
		page = pages ? pages - 1 : 0;
	if (ev_state() != EV_TEXT && ev_state() != EV_ASK)
		g_said_pages = pages;
	ui_fill(4, y, 4 + TALK_W, y + TALK_H, HUD_SHADE);
	ui_frame(4, y, TALK_W, TALK_H, 1.0f, 1);
	if (by[0])
		ui_print(14, y + 4, by, UI_GOLD);
	for (int k = 0; k < TALK_LINES; ++k) {
		int line = page * TALK_LINES + k;

		if (line < g_nwrapped)
			ui_print(14, y + 20 + k * TALK_LINE_H, g_wrapped[line],
				 UI_WHITE);
	}
	if (ev_state() != EV_ASK)
		ui_print(TALK_W - 10, y + TALK_H - 18,
			 page + 1 < pages ? "v" : "A", UI_GREY);
	return 1;
}

/*
 * The item under the cursor of the page that shows: a shop's, our bags',
 * a trade's, the items' or what to wear; 0 for none
 */
static u16 detail_item(void)
{
	u8 slots[XI_BAG_SLOTS];
	int n;

	if (g_shop == SHOP_BUY && g_shop_at < g_zone.nshop)
		return g_zone.shop[g_shop_at].item;
	if (g_shop == SHOP_SELL && g_shop_at < g_nsell)
		return g_zone.bag[0][g_sell_slots[g_shop_at]].id;
	if (g_bags && g_bag_at < g_nbag)
		return g_zone.bag[g_bag][g_bag_slots[g_bag_at]].id;
	if (g_menu && g_menu_list == DO_TRADE && g_menu_at < g_menu_n &&
	    g_menu_ids[g_menu_at])
		return g_zone.bag[0][g_menu_ids[g_menu_at]].id;
	if (g_main == MAIN_ITEMS) {
		n = inventory(slots);
		return g_main_at < n ? g_zone.bag[0][slots[g_main_at]].id : 0;
	}
	if (g_main == MAIN_PICK && g_main_at < g_npick &&
	    g_pick[g_main_at].bag != PICK_REMOVE)
		return g_zone.bag[g_pick[g_main_at].bag][g_pick[g_main_at].slot]
			.id;
	return 0;
}

/*
 * An item's name, what gear it is (its level and jobs) and its
 * description (tools/items3ds.py's descs.bin), where the talk shows
 */
/*
 * What each spell costs and who learns it (tools/skills3ds.py's
 * spellinfo.bin, "XS3S0001"): records of SPELL_ROW bytes by number, its
 * number and MP (16 bits each), casting time and recast in quarter
 * seconds, element and skill (a byte each), then each job's level
 * (0xFF: never)
 */
#define SPELL_ROW 32
#define SPELL_JOBS 24
static u8 *g_spell_info;
static size_t g_spell_info_size;

static const u8 *spell_row(u16 id)
{
	u32 n, lo = 0, hi;

	if (!g_spell_info || g_spell_info_size < 12 ||
	    memcmp(g_spell_info, "XS3S0001", 8))
		return NULL;
	memcpy(&n, g_spell_info + 8, 4);
	if (12 + (size_t)n * SPELL_ROW > g_spell_info_size)
		return NULL;
	hi = n;
	while (lo < hi) {
		u32 mid = (lo + hi) / 2;
		const u8 *r = g_spell_info + 12 + SPELL_ROW * mid;
		u16 number;

		memcpy(&number, r, 2);
		if (number == id)
			return r;
		if (number < id)
			lo = mid + 1;
		else
			hi = mid;
	}
	return NULL;
}

/* the spell under the Magic list's cursor, or 0 */
static u16 detail_spell(void)
{
	if (g_menu && g_menu_list == DO_MAGIC && g_menu_at < g_menu_n)
		return g_menu_ids[g_menu_at];
	return 0;
}

/* a spell's name, cost, times, element, who learns it and description */
static int spell_window(u16 id, float y)
{
	static const char *const element[] = {
		"Fire",	   "Ice",   "Wind",  "Earth",
		"Thunder", "Water", "Light", "Dark",
	};
	const u8 *r = id ? spell_row(id) : NULL;
	const char *desc = name_in(&g_spell_descs, id);
	char text[512];
	int at = 0;

	if (!id)
		return 0;
	if (r) {
		u16 mp;

		memcpy(&mp, r + 2, 2);
		at = snprintf(text, sizeof(text),
			      "MP %u  Cast %.1fs  Recast %.1fs%s%s\n", mp,
			      r[4] / 4.0f, r[5] / 4.0f, r[6] < 8 ? "  " : "",
			      r[6] < 8 ? element[r[6]] : "");
		for (int j = 1; j < SPELL_JOBS && at < (int)sizeof(text) - 12;
		     ++j)
			if (r[8 + j] != 0xFF)
				at += snprintf(text + at, sizeof(text) - at,
					       "%s%u ", job_name((u8)j),
					       r[8 + j]);
		if (at < (int)sizeof(text) - 2)
			text[at++] = '\n';
	}
	snprintf(text + at, sizeof(text) - at, "%s",
		 strcmp(desc, "?") ? desc : "");
	wrap_talk(text, TALK_W - 20);
	ui_fill(4, y, 4 + TALK_W, y + TALK_H, HUD_SHADE);
	ui_frame(4, y, TALK_W, TALK_H, 1.0f, 1);
	ui_print(14, y + 4, name_in(&g_spell_names, id), UI_GOLD);
	for (int k = 0; k < TALK_LINES && k < g_nwrapped; ++k)
		ui_print(14, y + 20 + k * TALK_LINE_H, g_wrapped[k], UI_WHITE);
	return 1;
}

/*
 * The ability or weapon skill under the list's cursor, by its number in
 * abilities.bin (512 and a job ability's), or 0
 */
static int detail_ability(void)
{
	if (!g_menu || g_menu_at >= g_menu_n)
		return 0;
	if (g_menu_list == DO_ABILITY)
		return 512 + g_menu_ids[g_menu_at];
	if (g_menu_list == DO_SKILL)
		return g_menu_ids[g_menu_at];
	return 0;
}

static int ability_window(int key, float y)
{
	const char *desc = name_in(&g_ability_descs, (u16)key);

	if (!key)
		return 0;
	wrap_talk(strcmp(desc, "?") ? desc : "", TALK_W - 20);
	ui_fill(4, y, 4 + TALK_W, y + TALK_H, HUD_SHADE);
	ui_frame(4, y, TALK_W, TALK_H, 1.0f, 1);
	ui_print(14, y + 4, name_in(&g_ability_names, (u16)key), UI_GOLD);
	for (int k = 0; k < TALK_LINES && k < g_nwrapped; ++k)
		ui_print(14, y + 20 + k * TALK_LINE_H, g_wrapped[k], UI_WHITE);
	return 1;
}

static int item_window(u16 id, float y)
{
	char text[512], jobs[160] = "";
	const char *desc = name_in(&g_item_descs, id);

	u16 races, level;
	u32 job_bits;

	if (!id || id == 0xFFFF)
		return 0;
	if (gear_slots(id, &races, &level, &job_bits)) {
		int all = 1, at;

		for (int j = 1; j < 23; ++j)
			all &= (job_bits >> j) & 1;
		at = snprintf(jobs, sizeof(jobs), "Lv.%u ", level);
		for (int j = 1; j < 23 && !all && at < (int)sizeof(jobs) - 5;
		     ++j)
			if ((job_bits >> j) & 1)
				at += snprintf(jobs + at, sizeof(jobs) - at,
					       "%s ", job_name((u8)j));
		if (all)
			snprintf(jobs + at, sizeof(jobs) - at, "All Jobs");
	}
	snprintf(text, sizeof(text), "%s%s%s", jobs, jobs[0] ? "\n" : "",
		 strcmp(desc, "?") ? desc : "");
	wrap_talk(text, TALK_W - 20);
	ui_fill(4, y, 4 + TALK_W, y + TALK_H, HUD_SHADE);
	ui_frame(4, y, TALK_W, TALK_H, 1.0f, 1);
	ui_print(14, y + 4, item_name(id), UI_GOLD);
	for (int k = 0; k < TALK_LINES && k < g_nwrapped; ++k)
		ui_print(14, y + 20 + k * TALK_LINE_H, g_wrapped[k], UI_WHITE);
	return 1;
}

static void hud(void)
{
	const struct xi_stats *s = &g_zone.stats;
	const struct xi_entity *me = g_zone.self_index < XI_ENTITIES ?
					     &g_zone.entity[g_zone.self_index] :
					     NULL;
	float x = HUD_X, y = HUD_Y, w;
	char name[24], v[24];

	ui_screen(UI_TOP);
	ui_clear();
	/* an event's item (0x93) shows over its talk */
	if (talk_window()) {
		item_window((u16)ev_item(), 4);
		ui_screen(UI_BOTTOM);
		return;
	}
	if (item_window(detail_item(), UI_H - TALK_H - 4) ||
	    spell_window(detail_spell(), UI_H - TALK_H - 4) ||
	    ability_window(detail_ability(), UI_H - TALK_H - 4)) {
		ui_screen(UI_BOTTOM);
		return;
	}
	hud_window(x, y, HUD_H, 0);
	snprintf(v, sizeof(v), "%ld", our_hp());
	w = ui_print_width(v);
	ui_print(x + HUD_W - 8 - w, y + 4, v, UI_WHITE);
	snprintf(name, sizeof(name), "%s", me ? me->name : "");
	fit(name, sizeof(name), HUD_W - 24 - w);
	ui_print(x + 8, y + 4, name, UI_WHITE);
	gauge(x + 8, y + 22, HUD_W - 16, 4, our_hp(), s->hp_max, HP_COLOUR);
	gauge(x + 8, y + 28, HUD_W - 16, 3, (long)g_zone.mp, s->mp_max,
	      MP_COLOUR);
	gauge(x + 8, y + 33, HUD_W - 16, 3, (long)g_zone.tp, TP_MOST,
	      TP_COLOUR);
	snprintf(v, sizeof(v), "%lu", (unsigned long)g_zone.mp);
	w = ui_print(x + 8, y + 38, "MP", UI_GREY);
	ui_print(x + 8 + w + 4, y + 38, v, UI_WHITE);
	snprintf(v, sizeof(v), "%lu", (unsigned long)g_zone.tp);
	w = ui_print_width(v);
	ui_print(x + HUD_W - 8 - w, y + 38, v, UI_WHITE);
	ui_print(x + HUD_W - 12 - w - ui_print_width("TP"), y + 38, "TP",
		 UI_GREY);

	if (g_target >= 0) {
		const struct xi_entity *t = &g_zone.entity[g_target];

		y -= TARGET_H + 4;
		hud_window(x, y, TARGET_H, g_engaged);
		snprintf(v, sizeof(v), "%u%%", t->hpp);
		w = ui_print_width(v);
		ui_print(x + HUD_W - 8 - w, y + 4, v, UI_WHITE);
		snprintf(name, sizeof(name), "%s", shown_name(t));
		fit(name, sizeof(name), HUD_W - 24 - w);
		ui_print(x + 8, y + 4, name, name_colour(g_target));
		gauge(x + 8, y + 26, HUD_W - 16, 5, t->hpp, 100, HP_COLOUR);
	}
	ui_screen(UI_BOTTOM);
}

int main(void)
{
	bool fast = false;
	int geared;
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
	/* the D-pad held in a menu: after a third of a second, 12 a second */
	hidSetRepeatParameters(20, 5);
	g_text = consoleInit(GFX_BOTTOM, NULL);
	/* the console the text goes to while the map shows: drawn nowhere */
	g_hidden = *g_text;
	g_hidden.frameBuffer = malloc(320 * 240 * sizeof(u16));
	APT_CheckNew3DS(&fast);
	if (fast)
		osSetSpeedupEnable(true);
	romfsInit();
	log_line("audio: %s\n", audio_open("sdmc:/3ds/xinet") ?
					"on" :
					"off (no sdmc:/3ds/dspfirm.cdc?)");
	/*
	 * A crowd's every draw carries up to 84 uniform vectors of bones:
	 * about 1.4 KB of commands each, past citro3d's default buffer.
	 */
	C3D_Init(4u << 20);
	C2D_Init(C2D_DEFAULT_MAX_OBJECTS);
	target = C3D_RenderTargetCreate(240, 400, GPU_RB_RGBA8,
					GPU_RB_DEPTH24_STENCIL8);
	C3D_RenderTargetSetOutput(target, GFX_TOP, GFX_LEFT,
				  DISPLAY_TRANSFER_FLAGS);
	start_reader();
	if (!load_shader() || (!load_pack("sdmc:/3ds/xizone/zone.xz3") &&
			       !load_pack("romfs:/zone.xz3"))) {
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
	geared = gear_open("sdmc:/3ds/xinet");
	log_line("gear %s, %lu models, %lu KB linear free\n",
		 geared ? "open" : "not open", gear_models(),
		 (unsigned long)(linearSpaceFree() / 1024));
	if (geared) {
		g_net = net_start();
		load_lines();
		load_names(&g_item_names, "sdmc:/3ds/xinet/items.bin");
		load_names(&g_spell_names, "sdmc:/3ds/xinet/spells.bin");
		load_names(&g_ability_names, "sdmc:/3ds/xinet/abilities.bin");
		load_names(&g_key_item_names, "sdmc:/3ds/xinet/keyitems.bin");
		load_names(&g_zone_names, "sdmc:/3ds/xinet/zones.bin");
		load_names(&g_item_descs, "sdmc:/3ds/xinet/descs.bin");
		load_names(&g_spell_descs, "sdmc:/3ds/xinet/spelldescs.bin");
		load_names(&g_ability_descs,
			   "sdmc:/3ds/xinet/abilitydescs.bin");
		g_spell_info = read_all("sdmc:/3ds/xinet/spellinfo.bin",
					&g_spell_info_size, 0);
		load_gear("sdmc:/3ds/xinet/equip.bin");
		g_ui = ui_open("sdmc:/3ds/xinet/ui.pak", g_u_proj, g_u_view,
			       g_u_uv);
		log_line("ui %s\n", g_ui ? "open" : "not open");
		if (!g_net)
			gear_crowd();
		else
			set_tab(TAB_MAIN);
	}
	set_attributes();
	start_camera();

	while (aptMainLoop()) {
		u32 down;
		u64 now = osGetTime();
		float dt = (now - last) / 1000.0f;

		last = now;
		hidScanInput();
		down = hidKeysDown();
		/*
		 * START logs out first, and a second START, or a server
		 * that does not answer, quits at once
		 */
		if (down & KEY_START) {
			if (!g_net || !g_zone.logged_in || g_logout_ms)
				break;
			xi_zone_logout(&g_zone);
			g_logout_ms = now;
			on_tab(TAB_MAIN);
			printf("\x1b[18;0Hlogging out: START quits now\x1b[K\n");
			on_tab(TAB_DEBUG);
		}
		if (g_leave || (g_logout_ms && now - g_logout_ms > LOGOUT_MS))
			break;
		keys(down);
		g_dt = dt > 0.1f ? 0.1f : dt;
		if (g_walking)
			walk(g_dt);
		else
			move(g_dt);

		/*
		 * The characters are posed before the frame begins, while the
		 * GPU still draws the last one.
		 */
		u64 t0 = svcGetSystemTick();

		camera(&proj, &view);
		if (g_net)
			net_frame(g_dt);
		stream_cells();
		if (g_chars_on)
			anim_pose(&proj, &view, g_dt),
				gear_pose(&proj, &view, g_dt);
		u64 t1 = svcGetSystemTick();

		C3D_FrameBegin(C3D_FRAME_SYNCDRAW);
		u64 t2 = svcGetSystemTick();

		render(target, &proj, &view, &cells, &batches, &tris);
		if (g_net && g_chars_on)
			names(target, &view);
		if (g_ui && g_net && g_tab_dirty && tab_page(g_tab) &&
		    !g_main && !g_menu && !g_hp_page && !g_ev_page && !g_shop &&
		    !g_bags)
			show_tab_page();
		/* the pages of what we hold and wear, as the server changes */
		if (g_ui &&
		    (g_main == MAIN_ITEMS || g_main == MAIN_WORN ||
		     g_main == MAIN_PICK) &&
		    g_zone.bag_changes != g_bags_shown) {
			g_bags_shown = g_zone.bag_changes;
			show_main();
		}
		if (g_ui && g_net && g_placed) {
			hud();
			ui_render_top(target);
			g_comb = -1;
		}
		if (g_map && g_frame % MAP_EVERY == 0)
			render_map();
		if (ui_shown()) {
			ui_render();
			g_comb = -1;
		}
		fit_budget(tris + g_ctris);
		u64 t3 = svcGetSystemTick();

		C3D_FrameEnd(0);
		part[3] += t1 - t0;
		part[0] += t2 - t1;
		part[1] += t3 - t2;
		part[2] += svcGetSystemTick() - t3;
		ms += dt * 1000.0f;
		if (++frames == 30) {
			on_tab(TAB_DEBUG);
			printf("\x1b[2;0H%5.1f fps  %5.1f ms a frame\x1b[K\n"
			       "CPU %5.1f ms  GPU %5.1f ms\x1b[K\n"
			       "%lu cells, %lu draws, %lu triangles\x1b[K\n"
			       "draw distance %.0f, far models %.0f (%.0f%%)\x1b[K\n"
			       "speed %.0f, at %.1f %.1f %.1f\x1b[K\n"
			       "pose %.1f begin %.1f draw %.1f end %.1f\x1b[K\n"
			       "chars %s, far %s: %lu draws, %lu tris\x1b[K\n"
			       "\ntouch left: far on/off, right: distance\x1b[K\n",
			       1000.0f * frames / ms, ms / frames,
			       C3D_GetProcessingTime(), C3D_GetDrawingTime(),
			       cells, batches, tris, g_far, g_lod,
			       g_scale * 100.0f, g_speed, g_pos[0], g_pos[1],
			       g_pos[2],
			       part[3] * 1000.0f / SYSCLOCK_ARM11 / frames,
			       part[0] * 1000.0f / SYSCLOCK_ARM11 / frames,
			       part[1] * 1000.0f / SYSCLOCK_ARM11 / frames,
			       part[2] * 1000.0f / SYSCLOCK_ARM11 / frames,
			       g_chars_on ? "on" : "off",
			       anim_far_on ? "on" : "off", g_cdraws, g_ctris);
			log_line(
				"z%u %.1f fps, %lu cells %lu tris, scale %.2f, GPU %.1f, pose %.1f begin %.1f draw %.1f end %.1f ms, read %lu KB, %lu KB in, %lu KB linear, %lu KB heap free\n",
				g_pack_zone < 0 ? 0 : g_pack_zone,
				1000.0f * frames / ms, cells, tris, g_scale,
				C3D_GetDrawingTime(),
				part[3] * 1000.0f / SYSCLOCK_ARM11 / frames,
				part[0] * 1000.0f / SYSCLOCK_ARM11 / frames,
				part[1] * 1000.0f / SYSCLOCK_ARM11 / frames,
				part[2] * 1000.0f / SYSCLOCK_ARM11 / frames,
				(unsigned long)(g_asked_bytes >> 10),
				(unsigned long)(g_geo_bytes >> 10),
				(unsigned long)(linearSpaceFree() >> 10),
				heap_free_kb());
			g_asked_bytes = 0;
			if (g_net) {
				printf(NET_STATUS, g_zone.zone,
				       g_players - g_dressed, g_dressed,
				       g_models_drawn, g_modelled, g_me_speed,
				       g_me_speed_base);
				show_health();
			}
			frames = 0;
			ms = 0.0f;
			memset(part, 0, sizeof(part));
		}
	}
	if (g_net)
		xi_zone_stop(&g_zone);
out:
	free_pack();
	stop_reader();
	C3D_Fini();
	romfsExit();
	gfxExit();
	return 0;
}
