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
 * D-pad goes from target to target, L autoruns, R held is two more
 * hotbar layers, SELECT hides the numbers, START logs out.
 */
#include <3ds.h>
#include <citro2d.h>
#include <citro3d.h>

#include <ctype.h>
#include <errno.h>
#include <math.h>
#include <sys/stat.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

#include <malloc.h>

#include "anim.h"
#include "chars.h"
#include "collide.h"
#include "datadir.h"
#include "audio.h"
#include "sky.h"
#include "chronicle.h"
#include "progress.h"
#include "event.h"
#include "gear.h"
#include "homepoint.h"
#include "net/account.h"
#include "net/json.h"
#include "net/session.h"
#include "iolock.h"
#include "hotbar.h"
#include "kb.h"
#include "tags.h"
#include "ui.h"
#include "page.h"
#include "menus.h"
#include "walk.h"
#include "emote.h"
#include "fish.h"
#include "logchan.h"
#include "../../third_party/qrcodegen/qrcodegen.h"
#include "qrscan.h"
#include "tabslots.h"
#include "strip.h"
#include "notice.h"
#include "way.h"
#include "waygrid.h"
#include "perf.h"
#include "build_id.h"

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
/*
 * Its vertices' alpha counts, and with B_ALPHA2X is doubled (0x80 is
 * whole, as the game's). With B_ALPHA4X the texture's is doubled too: a
 * zone pack's blended batches, whose textures keep 0x80 for whole. The
 * grass laid over the ground hides the edges of the dirt under it so.
 */
enum { B_VALPHA = 8, B_ALPHA2X = 16, B_ALPHA4X = 32 };
/* how far toward the eye blended ground is drawn, as a share (draw_with) */
#define GROUND_PULL 0.996f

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
static int g_u_proj, g_u_view, g_u_uv, g_u_place;

static float g_pos[3], g_yaw, g_pitch, g_up; /* g_up: +1 or -1 on y */
static float g_far = 240.0f, g_lod = 64.0f, g_speed = 8.0f;
/* the characters' draw distance, apart from the zone's */
static float g_char_far = 30.0f;
static int g_chars_on = 1;
static int g_comb; /* the combiner set: 1 textured, 0 not, -1 not known */
static u32 g_cdraws, g_ctris; /* the characters' draws and triangles */
static float g_dt; /* this frame's seconds, for the animated characters */

/*
 * Config's Controls: L and R swapped with ZL and ZR, and the C-stick's
 * camera turned the other way on either axis. Every key the viewer reads
 * goes through keys_down(), keys_held() and keys_up().
 */
static int g_swap_lr, g_invert_x, g_invert_y;

static u32 swap_lr(u32 k)
{
	u32 l = k & KEY_L, r = k & KEY_R, zl = k & KEY_ZL, zr = k & KEY_ZR;

	if (!g_swap_lr)
		return k;
	k &= ~(u32)(KEY_L | KEY_R | KEY_ZL | KEY_ZR);
	return k | (l ? KEY_ZL : 0) | (r ? KEY_ZR : 0) | (zl ? KEY_L : 0) |
	       (zr ? KEY_R : 0);
}

static u32 keys_down(void)
{
	return swap_lr(hidKeysDown());
}

static u32 keys_held(void)
{
	return swap_lr(hidKeysHeld());
}

static u32 keys_up(void)
{
	return swap_lr(hidKeysUp());
}

/*
 * s with the shoulder keys' names swapped as g_swap_lr swaps the keys:
 * ZL for L, R for ZR and so on, for the hints. Four results are kept,
 * so a few may be used at once.
 */
static const char *keys_named(const char *s)
{
	static char buf[4][128];
	static int next;
	char *out = buf[next];
	size_t n = 0;

	if (!g_swap_lr || !s)
		return s;
	next = (next + 1) % 4;
	for (size_t i = 0; s[i] && n + 3 < sizeof(buf[0]); ++i) {
		int before = i > 0 && isalpha((unsigned char)s[i - 1]);

		if (s[i] == 'Z' && (s[i + 1] == 'L' || s[i + 1] == 'R') &&
		    !before && !isalpha((unsigned char)s[i + 2])) {
			out[n++] = s[++i];
		} else if ((s[i] == 'L' || s[i] == 'R') && !before &&
			   !isalpha((unsigned char)s[i + 1])) {
			out[n++] = 'Z';
			out[n++] = s[i];
		} else {
			out[n++] = s[i];
		}
	}
	out[n] = 0;
	return out;
}

/* the C-stick, as the camera turns with it */
static void cstick_read(circlePosition *cs)
{
	hidCstickRead(cs);
	if (g_invert_x)
		cs->dx = -cs->dx;
	if (g_invert_y)
		cs->dy = -cs->dy;
}

/* a file read whole into the heap from this size on is logged */
#define BIG_READ (64 << 10)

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
	/* no dirty cache lines left to land on the file later */
	if (p && linear)
		GSPGPU_FlushDataCache(p, n);
	if (p && fread(p, 1, n, f) != (size_t)n) {
		if (linear)
			linearFree(p);
		else
			free(p);
		p = NULL;
	}
	fclose(f);
	*size = n;
	if (!linear && n >= BIG_READ)
		log_line("%s: %ld KB of heap%s\n", path, n >> 10,
			 p ? "" : ", none free");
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
	u8 far; /* drawn with its far models (render()) */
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
			/*
			 * The memory may still have dirty cache lines from what
			 * held it before. Written back after the read, they
			 * would punch holes in the geometry. The console has
			 * this cache. Azahar does not.
			 */
			GSPGPU_FlushDataCache(c->mem, c->size);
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

/*
 * Characters first (a setting, off at first): a new kind of character
 * short of linear memory shrinks g_cell_cap, the reach of the cells
 * drawn and read, and the cells past it are dropped once the GPU is done
 * with them. It grows back while CAP_ROOM is free, more than the kinds
 * keep (gear.c's KIND_FLOOR), so the two do not trade memory back and
 * forth. Off, the cells reach the draw distance.
 */
#define CAP_LEAST 60.0f
#define CAP_ROOM (13u << 20)
#define NO_CAP 1e9f
static int g_chars_first = 1;
static float g_cell_cap = NO_CAP;

/* 1 when cells past a smaller reach were dropped, or will be */
static int cap_cells(void)
{
	float far = 0.0f;
	int held = 0;

	if (!g_chars_first)
		return 0;
	/* those past the reach already go first, once the GPU is done */
	for (u32 i = 0; i < g_head->ncell; ++i) {
		struct cell_geo *c = &g_geo[i];

		if (state_of(c) != GEO_IN || c->d <= g_cell_cap)
			continue;
		if (c->used + 2 <= g_frame)
			drop_cell(c);
		else
			held = 1;
	}
	if (held)
		return 1;
	for (u32 i = 0; i < g_head->ncell; ++i)
		if (state_of(&g_geo[i]) == GEO_IN)
			far = fmaxf(far, g_geo[i].d);
	if (far * 0.9f < CAP_LEAST)
		return 0;
	g_cell_cap = far * 0.9f;
	log_line("cells reach %.0f for the characters\n", g_cell_cap);
	return 1;
}

/* the reach grown back while there is room */
static void uncap_cells(void)
{
	if (!g_chars_first || linearSpaceFree() < CAP_ROOM)
		return;
	g_cell_cap *= 1.01f;
	if (g_cell_cap > g_far + PRELOAD)
		g_cell_cap = NO_CAP;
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
	for (u32 i = 0; i < g_head->nbatch; ++i) {
		struct pack_batch *b = (struct pack_batch *)&g_batches[i];

		if (b->flags & B_BLEND)
			b->flags |= B_VALPHA | B_ALPHA4X;
	}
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
	g_u_place =
		shaderInstanceGetUniformLocation(g_prog.vertexShader, "place");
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
 * for full light. Alpha is the texture's (COMB_TEXTURE), or for a
 * recorded effect times the vertex's (COMB_VALPHA), doubled for a
 * model's (COMB_ALPHA2X), doubled again for blended ground
 * (COMB_ALPHA4X). With no texture the vertex colour stands alone, not
 * doubled: the PC client draws the sea so (MODULATE2X with no texture
 * bound), which comes out as its colour times the light.
 */
enum { COMB_PLAIN, COMB_TEXTURE, COMB_VALPHA, COMB_ALPHA2X, COMB_ALPHA4X };

static void set_combiner(int mode)
{
	C3D_TexEnv *env = C3D_GetTexEnv(0);

	C3D_TexEnvInit(env);
	if (mode != COMB_PLAIN) {
		C3D_TexEnvSrc(env, C3D_RGB, GPU_TEXTURE0, GPU_PRIMARY_COLOR, 0);
		C3D_TexEnvFunc(env, C3D_RGB, GPU_MODULATE);
	}
	if (mode == COMB_TEXTURE) {
		C3D_TexEnvSrc(env, C3D_Alpha, GPU_TEXTURE0, 0, 0);
		C3D_TexEnvFunc(env, C3D_Alpha, GPU_REPLACE);
	} else if (mode != COMB_PLAIN) {
		C3D_TexEnvSrc(env, C3D_Alpha, GPU_TEXTURE0, GPU_PRIMARY_COLOR,
			      0);
		C3D_TexEnvFunc(env, C3D_Alpha, GPU_MODULATE);
		if (mode == COMB_ALPHA2X)
			C3D_TexEnvScale(env, C3D_Alpha, GPU_TEVSCALE_2);
		else if (mode == COMB_ALPHA4X)
			C3D_TexEnvScale(env, C3D_Alpha, GPU_TEVSCALE_4);
	} else {
		C3D_TexEnvSrc(env, C3D_Both, GPU_PRIMARY_COLOR, 0, 0);
		C3D_TexEnvFunc(env, C3D_Both, GPU_REPLACE);
		return;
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
 * The free camera. camera() shows +x on the right whatever the zone's up
 * (as the game shows its world), so left and right are the screen's.
 */
static void move(float dt)
{
	circlePosition cp, cs;
	u32 held = keys_held();
	float f[3], step = g_speed * dt, look = 1.6f * dt;

	hidCircleRead(&cp);
	cstick_read(&cs);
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

/*
 * Walking our character (in the zone server's hands): where it stands and
 * which way it faces, the zone server told as it changes (xinet_zone.c
 * sends our place every 400 ms)
 */
static float g_me[3], g_me_yaw;
static int g_walking, g_me_moving;
/* the entity we target (its index, -1 for none), and whether we fight it */
static int g_target = -1, g_engaged;
/* what we fight, by id: B takes the target back to it from a member's */
static u32 g_fought;
static int we_are_dead(void);
static void show_health(void);
/* the command menu open, autorun */
static int g_menu, g_autorun;
/* when START asked to log out (0 if not), and the server's logout */
static u64 g_logout_ms;
/* Co-op's Join: after this logout, Visit a world with the code */
static int g_join_next;
static u32 g_join_char; /* who travels: the character we played */
/*
 * the getting up that moving while we rest plays, which we stand still
 * for
 */
static int g_rising;
/* when we asked to stand: the server's rest may last STAND_WAIT_MS after */
static u64 g_stood_ms;
#define STAND_WAIT_MS 2000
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
static int lift_floor(float x, float y, float z, float *h);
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

/*
 * The Mog House room asked for (g_zone.mog_room, 0 out of it), and the
 * one whose pack is read (0: the town's pack)
 */
static int g_pack_room, g_room_in;

/* in the Mog House with no pack of its room: the town's is not drawn */
static int town_hidden(void)
{
	return g_zone.in_mog_house && !g_room_in;
}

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

	if (town_hidden())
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

/* whether id is a player's, ours too */
static int is_player(u32 id)
{
	if (id == g_zone.login->character)
		return 1;
	for (int i = 0; i < XI_ENTITIES; ++i)
		if (g_zone.entity[i].seen && g_zone.entity[i].id == id)
			return g_zone.entity[i].is_player;
	return 0;
}

/* an entity of the zone's by id, our own place for us; NULL for none */
static const float *place_of(u32 id)
{
	if (id == g_zone.login->character)
		return g_me;
	for (int i = 0; i < XI_ENTITIES; ++i)
		if (g_zone.entity[i].seen && g_zone.entity[i].id == id)
			return g_zone.entity[i].pos;
	return NULL;
}

/*
 * While an event holds the camera, it shows us and who we talk to from
 * over our shoulder, looking between us; let go, it is behind us facing
 * them. Each turn the script asks for, as the heading LandSandBoat keeps.
 */
/*
 * A cutscene's camera (tools/cutscenes3ds.py's cut<n>.bin): its paths
 * one after another, each its ticks long, the camera through each
 * path's keys on a Catmull-Rom curve. CUT_TICKS a second.
 */
#define CUT_TICKS 60.0f
/*
 * bytes a key: eye, look (3 floats each) and when, then from
 * "XC3T0003" the focal length (a float)
 */
#define CUT_KEY 28
#define CUT_KEY3 32
/*
 * The field of view: the camera's own, and a cutscene's from its focal
 * length, in pixels of a screen 480 high
 */
#define FOV_DEGREES 55.0f
#define CUT_HALF_HEIGHT 240.0f
static float g_fov = FOV_DEGREES;
#define CUT_FADE 8 /* bytes: start, ticks (16 bits each), colour */
#define CUT_SOUND 8 /* bytes: start, 0 (16 bits each), the sound (32) */
static u8 *g_cut;
static const u8 *g_cut_paths; /* the schedule's, in g_cut */
static u32 g_cut_npaths;
static float g_cut_time;
static u32 g_cut_ticks; /* the schedule's paths' ticks in all */
static u32 g_cut_key = CUT_KEY; /* its keys' bytes, by the file's version */
static char g_cut_name[4]; /* the schedule's */

/*
 * The screen's fades (cut<n>.bin's, since "XC3T0002"): each takes the
 * picture's colour from where it is to its own over its ticks, 0x80 a
 * channel the picture as it is, 0 black, 0xFF white. FADES_KEPT wait
 * for their start, counted in ticks from their schedule's.
 */
#define FADES_KEPT 8
static struct {
	float start, ticks;
	u8 to[3];
} g_fades[FADES_KEPT];
static int g_nfades;
static float g_fade_time; /* ticks since the fades' schedule began */
/* the fade under way: from, to, its ticks and how far it has gone */
static float g_fade_from[3], g_fade_to[3], g_fade_len, g_fade_gone;
static float g_fade_now[3] = { 128.0f, 128.0f, 128.0f };
/*
 * The schedule's sounds (cut<n>.bin's, since "XC3T0004"), played when
 * the fades' clock reaches their start: SOUNDS_KEPT at the most
 */
#define SOUNDS_KEPT 16
static struct {
	float start;
	int number;
} g_cut_sound[SOUNDS_KEPT];
static int g_ncut_sounds;

static void cut_sounds(const u8 *f, u32 n)
{
	g_ncut_sounds = 0;
	for (u32 k = 0; k < n && k < SOUNDS_KEPT; ++k, f += CUT_SOUND) {
		u16 start;
		u32 number;

		memcpy(&start, f, 2);
		memcpy(&number, f + 4, 4);
		g_cut_sound[k].start = start;
		g_cut_sound[k].number = (int)number;
		g_ncut_sounds = (int)k + 1;
	}
}

static void cut_fades(const u8 *f, u32 n)
{
	g_nfades = 0;
	g_fade_time = 0.0f;
	for (u32 k = 0; k < n && k < FADES_KEPT; ++k, f += CUT_FADE) {
		u16 start, ticks;

		memcpy(&start, f, 2);
		memcpy(&ticks, f + 2, 2);
		g_fades[k].start = start;
		g_fades[k].ticks = ticks;
		memcpy(g_fades[k].to, f + 4, 3);
		g_nfades = (int)k + 1;
	}
}

/* starts a fade from the picture as it is now to the colour to, over ticks */
static void fade_to(const float to[3], float ticks, float gone)
{
	memcpy(g_fade_from, g_fade_now, sizeof(g_fade_from));
	memcpy(g_fade_to, to, sizeof(g_fade_to));
	g_fade_len = fmaxf(1.0f, ticks);
	g_fade_gone = gone;
}

/*
 * The fades due started, and the one under way stepped. Once the event
 * is over, a picture left faded comes back over FADE_BACK ticks.
 */
#define FADE_BACK 30.0f
static void effect(int number);

static void fade_step(float dt, int running)
{
	static const float as_is[3] = { 128.0f, 128.0f, 128.0f };

	g_fade_time += dt * CUT_TICKS;
	for (int k = 0; k < g_ncut_sounds;) {
		if (g_cut_sound[k].start > g_fade_time) {
			++k;
			continue;
		}
		effect(g_cut_sound[k].number);
		g_cut_sound[k] = g_cut_sound[--g_ncut_sounds];
	}
	for (int k = 0; k < g_nfades;) {
		float to[3];

		if (g_fades[k].start > g_fade_time) {
			++k;
			continue;
		}
		for (int c = 0; c < 3; ++c)
			to[c] = g_fades[k].to[c];
		fade_to(to, g_fades[k].ticks, g_fade_time - g_fades[k].start);
		g_fades[k] = g_fades[--g_nfades];
	}
	if (!running && g_nfades == 0 &&
	    memcmp(g_fade_to, as_is, sizeof(as_is)) && g_fade_len > 0.0f)
		fade_to(as_is, FADE_BACK, 0.0f);
	if (g_fade_len <= 0.0f)
		return;
	g_fade_gone += dt * CUT_TICKS;
	for (int c = 0; c < 3; ++c)
		g_fade_now[c] = g_fade_from[c] +
				(g_fade_to[c] - g_fade_from[c]) *
					fminf(1.0f, g_fade_gone / g_fade_len);
}

/*
 * The fade over the world, under the HUD's windows: darker than 0x80 a
 * black veil, lighter a white one, by the channels' mean
 */
static void fade_draw(void)
{
	float m = (g_fade_now[0] + g_fade_now[1] + g_fade_now[2]) / 3.0f;
	float a = m < 128.0f ? 1.0f - m / 128.0f : (m - 128.0f) / 127.0f;
	u32 rgb = m < 128.0f ? 0x00000000u : 0xFFFFFF00u;

	a = fminf(1.0f, fmaxf(0.0f, a));
	if (a > 0.004f)
		ui_fill(0.0f, 0.0f, (float)UI_TOP_W, (float)UI_H,
			rgb | (u32)(a * 255.0f));
}

static void cut_start(int file, const char name[4])
{
	char path[64];
	size_t size = 0;
	u32 n, at = 12;
	int v2, v3, v4;
	u32 key_size;

	data_path(path, sizeof(path), "zones/cut%d.bin", file);
	u8 *cut = read_all(path, &size, 0);

	v4 = cut && size >= 12 && !memcmp(cut, "XC3T0004", 8);
	v3 = v4 || (cut && size >= 12 && !memcmp(cut, "XC3T0003", 8));
	v2 = v3 || (cut && size >= 12 && !memcmp(cut, "XC3T0002", 8));
	key_size = v3 ? CUT_KEY3 : CUT_KEY;
	if (!cut || size < 12 || (!v2 && memcmp(cut, "XC3T0001", 8))) {
		free(cut);
		ev_cut_done(name);
		return;
	}
	memcpy(&n, cut + 8, 4);
	for (u32 i = 0; i < n && at + 8 <= size; ++i) {
		u32 paths, fades = 0, sounds = 0, first;
		u32 end = at + (v4 ? 16 : v2 ? 12 : 8);

		memcpy(&paths, cut + at + 4, 4);
		if (v2)
			memcpy(&fades, cut + at + 8, 4);
		if (v4)
			memcpy(&sounds, cut + at + 12, 4);
		first = end;
		for (u32 k = 0; k < paths && end + 4 <= size; ++k) {
			u16 keys;

			memcpy(&keys, cut + end + 2, 2);
			end += 4 + key_size * keys;
		}
		if (end + CUT_FADE * fades + CUT_SOUND * sounds > size)
			break;
		if (memcmp(cut + at, name, 4)) {
			at = end + CUT_FADE * fades + CUT_SOUND * sounds;
			continue;
		}
		log_line("cutscene %d %.4s: %lu paths, %lu fades, %lu sounds\n",
			 file, name, (unsigned long)paths, (unsigned long)fades,
			 (unsigned long)sounds);
		cut_fades(cut + end, fades);
		cut_sounds(cut + end + CUT_FADE * fades, sounds);
		/* a schedule of fades alone leaves the camera's playing */
		if (!paths) {
			free(cut);
			ev_cut_done(name);
			return;
		}
		free(g_cut);
		g_cut = cut;
		g_cut_paths = cut + first;
		g_cut_npaths = paths;
		g_cut_time = 0.0f;
		g_cut_key = key_size;
		memcpy(g_cut_name, name, 4);
		g_cut_ticks = 0;
		for (u32 k = 0, at = first; k < paths; ++k) {
			u16 ticks, keys;

			memcpy(&ticks, cut + at, 2);
			memcpy(&keys, cut + at + 2, 2);
			g_cut_ticks += ticks;
			at += 4 + key_size * keys;
		}
		return;
	}
	free(cut);
	log_line("cutscene %d %.4s: not found\n", file, name);
	ev_cut_done(name);
}

static float catmull(float p0, float p1, float p2, float p3, float t)
{
	return 0.5f * (2 * p1 + (p2 - p0) * t +
		       (2 * p0 - 5 * p1 + 4 * p2 - p3) * t * t +
		       (3 * p1 - p0 - 3 * p2 + p3) * t * t * t);
}

/* the camera where the cutscene is now; 0 when none plays */
static int cut_camera(float dt)
{
	const u8 *p = g_cut_paths;
	float t;

	if (!p)
		return 0;
	g_cut_time += dt * CUT_TICKS;
	t = g_cut_time;
	if (t > g_cut_ticks)
		ev_cut_done(g_cut_name);
	for (u32 k = 0; k < g_cut_npaths; ++k) {
		u16 ticks, keys;
		const float *key;
		float u, f[3], eye[3], look[3], n;
		int i = 0, kf = (int)(g_cut_key / 4);

		memcpy(&ticks, p, 2);
		memcpy(&keys, p + 2, 2);
		key = (const float *)(p + 4);
		/* the last path's end holds */
		if (t > ticks && k + 1 < g_cut_npaths) {
			t -= ticks;
			p += 4 + g_cut_key * keys;
			continue;
		}
		u = ticks ? fminf(1.0f, t / ticks) : 1.0f;
		while (i + 2 < keys && key[kf * (i + 1) + 6] <= u)
			++i;
		for (int c = 0; c < 6; ++c) {
			int a = i ? i - 1 : i, b = i + 1 < keys ? i + 1 : i;
			int d = b + 1 < keys ? b + 1 : b;
			float t0 = key[kf * i + 6], t1 = key[kf * b + 6];
			float w = t1 > t0 ? (u - t0) / (t1 - t0) : 0.0f;
			float v = catmull(key[kf * a + c], key[kf * i + c],
					  key[kf * b + c], key[kf * d + c],
					  fmaxf(0.0f, fminf(1.0f, w)));

			if (c < 3)
				eye[c] = v;
			else
				look[c - 3] = v;
			/* the focal length goes straight from key to key */
			if (c == 0 && kf > 7) {
				float f0 = key[kf * i + 7],
				      f1 = key[kf * b + 7];
				float focal =
					f0 +
					(f1 - f0) * fmaxf(0.0f, fminf(1.0f, w));

				if (focal > 1.0f)
					g_fov = 2.0f *
						atanf(CUT_HALF_HEIGHT / focal) *
						180.0f / 3.14159265f;
			}
		}
		memcpy(g_pos, eye, sizeof(eye));
		for (int c = 0; c < 3; ++c)
			f[c] = look[c] - eye[c];
		n = sqrtf(f[0] * f[0] + f[1] * f[1] + f[2] * f[2]);
		if (n > 1e-4f) {
			g_yaw = atan2f(f[0], f[2]);
			g_pitch = asinf(
				fmaxf(-1.0f, fminf(1.0f, f[1] / n * g_up)));
		}
		return 1;
	}
	return 0;
}

#define TALK_BACK 2.4f
#define TALK_SIDE 1.0f
#define TALK_HIGH 1.7f
static void step_dust(float dt, int running);
#define RESTING 33 /* our status while /heal rests us */
#define SYNTHESIZING 44
#define SITTING 47 /* /sit */
#define ON_CHOCOBO 5
#define ON_MOUNT 85 /* any other mount, xi_entity's mount */
/* a rider's mount's own id for gear.c, apart from the server's ids */
#define MOUNT_ID(id) ((id) | 0x80000000u)

/* the statuses LandSandBoat's fishing goes through, old and new */
static int fishing(int status)
{
	return (status >= 38 && status <= 43) ||
	       (status >= 50 && status <= 53) || (status >= 56 && status <= 62);
}

static void keep_marks(int running);
static int status_of(u32 id);

/*
 * The actors an event hid (ev_hide()), shown again when it ends, and
 * those it showed, drawn while it runs though the server hides them
 */
#define EVENT_HIDDEN 16
static u32 g_event_hidden[EVENT_HIDDEN], g_event_shown[EVENT_HIDDEN];
static int g_nevent_hidden, g_nevent_shown, g_self_hidden;

static int event_shown(u32 id)
{
	for (int k = 0; k < g_nevent_shown; ++k)
		if (g_event_shown[k] == id)
			return 1;
	return 0;
}

static void event_hides(int running)
{
	u32 who;
	int hidden;

	while (ev_hide(&who, &hidden)) {
		int k;

		log_line("%s %lu\n", hidden ? "hide" : "show",
			 (unsigned long)who);
		if (who == g_zone.login->character) {
			g_self_hidden = hidden;
			continue;
		}
		gear_hide(who, hidden);
		for (k = 0; k < g_nevent_hidden && g_event_hidden[k] != who;
		     ++k)
			;
		if (hidden && k == g_nevent_hidden && k < EVENT_HIDDEN)
			g_event_hidden[g_nevent_hidden++] = who;
		if (!hidden && !event_shown(who) &&
		    g_nevent_shown < EVENT_HIDDEN)
			g_event_shown[g_nevent_shown++] = who;
	}
	if (running)
		return;
	for (int k = 0; k < g_nevent_hidden; ++k)
		gear_hide(g_event_hidden[k], 0);
	g_nevent_hidden = g_nevent_shown = 0;
	g_self_hidden = 0;
}

static int event_camera(float dt)
{
	static int held;
	const float *npc = place_of(g_zone.event.npc);
	u32 who, at;
	float dx, dz, n;
	int file;
	char name[4];

	while (ev_cutscene(&file, name))
		cut_start(file, name);
	keep_marks(ev_state() != EV_OFF);
	event_hides(ev_state() != EV_OFF);
	fade_step(dt, ev_state() != EV_OFF);
	if (ev_state() == EV_OFF && g_cut_paths) {
		g_cut_paths = NULL;
		held = 1;
	}

	{
		int emote, param;

		/* an actor's motion the script plays (0x63, 0x6E) */
		while (ev_emote(&who, &emote, &param)) {
			struct xi_emote m = { who, 0, (u16)emote, (u16)param,
					      2 };
			int motion = emote_motion(&m, status_of(who));

			if (motion >= 0)
				gear_play(who, motion);
		}
	}
	{
		u32 value;
		char name[4];

		/* an action the script plays on an actor (0x66, 0x2C) */
		while (ev_action(&who, &value, name)) {
			int motion = gear_action(value, name);

			log_line("action %lu: %lu %.4s%s\n", (unsigned long)who,
				 (unsigned long)value, name,
				 motion >= 0 && gear_play(who, motion) ?
					 "" :
					 " (none)");
		}
	}
	while (ev_look(&who, &at)) {
		const float *a = place_of(who), *b = place_of(at);
		float yaw;

		if (!a || !b)
			continue;
		yaw = atan2f(-(b[2] - a[2]), b[0] - a[0]);
		if (who == g_zone.login->character) {
			g_me_yaw = yaw;
			g_zone.yaw = yaw;
			continue;
		}
		for (int i = 0; i < XI_ENTITIES; ++i)
			if (g_zone.entity[i].id == who)
				g_zone.entity[i].yaw = yaw;
	}
	if (cut_camera(dt)) {
		held = 1;
		return 1;
	}
	if (!npc || g_zone.event.npc == g_zone.login->character) {
		held = 0;
		return 0;
	}
	dx = npc[0] - g_me[0];
	dz = npc[2] - g_me[2];
	n = sqrtf(dx * dx + dz * dz);
	if (n < 0.1f)
		return 0;
	dx /= n;
	dz /= n;
	if (!ev_camera_held()) {
		/* let go: behind us, looking their way */
		if (held)
			g_yaw = atan2f(dx, dz);
		held = 0;
		return 0;
	}
	held = 1;
	{
		float at3[3] = { (g_me[0] + npc[0]) / 2,
				 (g_me[1] + npc[1]) / 2 + CHEST * g_up,
				 (g_me[2] + npc[2]) / 2 };
		float f[3];

		g_pos[0] = g_me[0] - dx * TALK_BACK + dz * TALK_SIDE;
		g_pos[1] = g_me[1] + TALK_HIGH * g_up;
		g_pos[2] = g_me[2] - dz * TALK_BACK - dx * TALK_SIDE;
		for (int i = 0; i < 3; ++i)
			f[i] = at3[i] - g_pos[i];
		n = sqrtf(f[0] * f[0] + f[1] * f[1] + f[2] * f[2]);
		g_yaw = atan2f(f[0], f[2]);
		g_pitch = asinf(fmaxf(-1.0f, fminf(1.0f, f[1] / n * g_up)));
	}
	return 1;
}

static void fish_try_cast(void);
static void say_long(const char *line);
static void chr_watch(void);

/*
 * The game's L3 and R3, as buttons over the Main tab's log: L3 locks the
 * camera and us on the target (with none, rests, as /heal), R3 looks
 * from our own eyes (EYE high) and back
 */
#define EYE 1.5f
static int g_lock, g_first;
/*
 * the battle camera (Config). Pulls back: while we fight, the camera
 * eases back BATTLE_PULL further, BATTLE_EASE a second, to show us and
 * the foe. Game: as the PC client, it keeps its distance and turns
 * BATTLE_TURN radians a second until it is behind us facing the foe.
 */
#define BATTLE_PULL 3.0f
#define BATTLE_EASE 2.0f
#define BATTLE_TURN 1.5f
#define BATTLE_OFF 0
#define BATTLE_BACK 1
#define BATTLE_GAME 2
static int g_battle_cam = 1;
static float g_pull;

/*
 * /follow's one followed (an entity, -1 for none): walk() turns the
 * stick toward it, and we stand within FOLLOW_NEAR of it
 */
#define FOLLOW_NEAR 2.5f
static int g_follow_i = -1;
static u32 g_follow_id;

/* the stick that walks toward the one followed; 0 when it is gone */
static int follow_stick(circlePosition *cp)
{
	const struct xi_entity *e = &g_zone.entity[g_follow_i];
	float dx, dz, d;

	if (!e->seen || e->id != g_follow_id)
		return 0;
	dx = e->pos[0] - g_me[0];
	dz = e->pos[2] - g_me[2];
	d = sqrtf(dx * dx + dz * dz);
	cp->dx = cp->dy = 0;
	if (d < FOLLOW_NEAR)
		return 1;
	/* walk() turns the stick by the camera's yaw: this turns it back */
	cp->dx = (s16)(150.0f * (dx * cosf(g_yaw) - dz * sinf(g_yaw)) / d);
	cp->dy = (s16)(150.0f * (dx * sinf(g_yaw) + dz * cosf(g_yaw)) / d);
	return 1;
}

static void walk(float dt)
{
	/* a cutscene's camera sets its own, for this frame */
	g_fov = FOV_DEGREES;
	if (event_camera(dt)) {
		gear_hide(g_zone.login->character, g_self_hidden);
		return;
	}
	gear_hide(g_zone.login->character, g_first);
	circlePosition cp, cs;
	float f[3], look = 1.6f * dt;

	hidCircleRead(&cp);
	cstick_read(&cs);
	if (keys_held() & KEY_L) {
		if (abs(cs.dy) > 15) {
			g_follow -= 6.0f * dt * cs.dy / 150.0f;
			g_follow = fmaxf(NEAREST, fminf(FARTHEST, g_follow));
			g_zoomed = 1;
		}
	} else {
		float was = g_pitch;

		if (abs(cs.dx) > 15)
			g_yaw += look * cs.dx / 150.0f;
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
	/* /follow, until the stick is pushed or the one followed goes */
	if (g_follow_i >= 0 &&
	    (abs(cp.dx) > 15 || abs(cp.dy) > 15 || !follow_stick(&cp)))
		g_follow_i = -1;
	/* autorun: straight ahead, until the stick is pushed */
	if (g_autorun && (abs(cp.dx) > 15 || abs(cp.dy) > 15))
		g_autorun = 0;
	else if (g_autorun)
		cp.dy = 150;
	/* running while the stick is pushed, standing when let go */
	g_me_moving = !we_are_dead() && (abs(cp.dx) > 15 || abs(cp.dy) > 15);
	/*
	 * moving while logging out cancels it: standing up (below) ends
	 * the rest the server logs us out from, as the game's stick does
	 */
	if (g_me_moving && g_logout_ms) {
		g_logout_ms = 0;
		g_join_next = 0;
		say_long("Logout cancelled.");
		log_line("logout cancelled\n");
	}
	/*
	 * resting (33, /heal or logging out): moving stands us up, as the
	 * game's stick does, and we wait out the getting up
	 */
	{
		const struct xi_entity *self =
			g_zone.self_index < XI_ENTITIES ?
				&g_zone.entity[g_zone.self_index] :
				NULL;

		if (g_me_moving && self && self->status == RESTING &&
		    !g_rising && osGetTime() - g_stood_ms > STAND_WAIT_MS) {
			gear_play(g_zone.login->character, GEAR_LOGOUT_END);
			xi_zone_stand(&g_zone);
			g_rising = 1;
			g_stood_ms = osGetTime();
			log_line("resting: asked to stand\n");
		}
	}
	if (g_rising && gear_busy(g_zone.login->character))
		g_me_moving = 0;
	else if (g_rising)
		g_rising = 0;
	step_dust(dt, g_me_moving && !g_zone.in_mog_house);
	if (g_me_moving) {
		float dx = cp.dx / 150.0f, dy = cp.dy / 150.0f;
		float vx = sinf(g_yaw) * dy + cosf(g_yaw) * dx;
		float vz = cosf(g_yaw) * dy - sinf(g_yaw) * dx;
		float n = sqrtf(vx * vx + vz * vz), step, x, z, y;

		step = units_a_second(g_me_speed) * dt *
		       fminf(1.0f, sqrtf(dx * dx + dy * dy));
		x = g_me[0] + vx / n * step;
		z = g_me[2] + vz / n * step;
		y = ground(x, g_me[1], z);
		if (!lift_floor(x, g_me[1], z, &y) && col_ready())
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
	if (g_lock && (g_target < 0 || !g_zone.entity[g_target].seen))
		g_lock = 0;
	if (g_lock) {
		/* the camera behind us looking at it, and we face it */
		const float *t = g_zone.entity[g_target].pos;
		float dx = t[0] - g_me[0], dz = t[2] - g_me[2];

		if (dx * dx + dz * dz > 0.01f) {
			g_yaw = atan2f(dx, dz);
			if (!g_me_moving) {
				g_me_yaw = atan2f(-dz, dx);
				g_zone.yaw = g_me_yaw;
			}
		}
	} else if (g_battle_cam == BATTLE_GAME && g_engaged && g_target >= 0) {
		const float *t = g_zone.entity[g_target].pos;
		float dx = t[0] - g_me[0], dz = t[2] - g_me[2];

		if (dx * dx + dz * dz > 0.01f) {
			float d = remainderf(atan2f(dx, dz) - g_yaw, 2 * M_PI);
			float step = BATTLE_TURN * dt;

			g_yaw += fmaxf(-step, fminf(step, d));
		}
	}
	if (g_first) {
		g_pos[0] = g_me[0];
		g_pos[1] = g_me[1] + EYE * g_up;
		g_pos[2] = g_me[2];
		return;
	}
	{
		float want = g_battle_cam == BATTLE_BACK && g_engaged ?
				     BATTLE_PULL :
				     0.0f;
		float ease = BATTLE_EASE * dt;

		g_pull = g_pull < want ? fminf(want, g_pull + ease) :
					 fmaxf(want, g_pull - ease);
	}
	/* the camera behind, looking at the character's chest */
	forward(f);
	for (int i = 0; i < 3; ++i)
		g_pos[i] = g_me[i] - (g_follow + g_pull) * f[i];
	g_pos[1] += CHEST * g_up;
	/* in front of what stands between it and us */
	{
		float chest[3] = { g_me[0], g_me[1] + CHEST * g_up, g_me[2] };
		float k = col_ready() ? col_ray(chest, g_pos, 1) :
					ray(chest, g_pos);

		if (k < 1.0f) {
			k = fmaxf(0.1f, k * (g_follow + g_pull) - CLEAR) /
			    (g_follow + g_pull);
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
		if (state_of(c) != GEO_OUT ||
		    c->d > fminf(g_far + PRELOAD, g_cell_cap))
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

/*
 * Where the zone's cells are drawn from, or NULL. The GPU works in 24-bit
 * floats. A cell drawn through a matrix of its own rounds apart from its
 * neighbour by a fraction of a pixel, and the sky shows through the
 * seam as flickering dots. So the cells share one matrix, moved to the
 * anchor, and the shader adds each cell's origin (less the anchor). The
 * pack puts every cell's vertices on one grid, so within 2^17 grid steps
 * of the anchor (128 units for a step of 1/1024) the sum is exact, and
 * neighbours meet on the same pixel.
 */
static const float *g_anchor;
#define ANCHOR_STEP 16.0f

/* geo: where the pack's geometry would start, for the batch's cell */
/* a batch with its own texture (NULL for none) */
static void draw_with(const struct pack_batch *b, const u8 *geo,
		      const C3D_Mtx *view, C3D_Tex *tex, u32 *tris)
{
	C3D_BufInfo *buf = C3D_GetBufInfo();
	int textured = tex && tex->data;
	GPU_TEXTURE_WRAP_PARAM wrap = b->flags & B_CLAMP ? GPU_CLAMP_TO_EDGE :
							   GPU_REPEAT;
	C3D_Mtx mv = *view;

	/*
	 * blended ground a share of its distance nearer the eye, which
	 * moves it on no pixel: seen low along the ground, the bias alone
	 * is too little for it
	 */
	if (b->flags & B_ALPHA4X) {
		C3D_Mtx pulled;

		Mtx_Identity(&pulled);
		Mtx_Scale(&pulled, GROUND_PULL, GROUND_PULL, GROUND_PULL);
		Mtx_Multiply(&mv, &pulled, view);
	}
	if (g_anchor) {
		Mtx_Translate(&mv, g_anchor[0], g_anchor[1], g_anchor[2], true);
		C3D_FVUnifSet(GPU_VERTEX_SHADER, g_u_place,
			      b->org[0] - g_anchor[0], b->org[1] - g_anchor[1],
			      b->org[2] - g_anchor[2], b->scale);
	} else {
		Mtx_Translate(&mv, b->org[0], b->org[1], b->org[2], true);
		Mtx_Scale(&mv, b->scale, b->scale, b->scale);
		C3D_FVUnifSet(GPU_VERTEX_SHADER, g_u_place, 0, 0, 0, 1);
	}
	C3D_FVUnifMtx4x4(GPU_VERTEX_SHADER, g_u_view, &mv);
	C3D_FVUnifSet(GPU_VERTEX_SHADER, g_u_uv, b->uvs[0], b->uvs[1],
		      b->uvo[0], b->uvo[1]);
	if (textured) {
		C3D_TexSetWrap(tex, wrap, wrap);
		C3D_TexBind(0, tex);
	}
	int mode = !textured		? COMB_PLAIN :
		   b->flags & B_ALPHA4X ? COMB_ALPHA4X :
		   b->flags & B_ALPHA2X ? COMB_ALPHA2X :
		   b->flags & B_VALPHA	? COMB_VALPHA :
					  COMB_TEXTURE;

	if (mode != g_comb) {
		set_combiner(mode);
		g_comb = mode;
	}
	C3D_AlphaTest(b->flags & B_ATEST ? true : false, GPU_GREATER, 0x60);
	BufInfo_Init(buf);
	BufInfo_Add(buf, geo + b->voff, VERTEX, 3, 0x210);
	C3D_DrawElements(GPU_TRIANGLES, b->indices, C3D_UNSIGNED_SHORT,
			 geo + b->ioff);
	*tris += b->indices / 3;
}

static void draw_batch(const struct pack_batch *b, const u8 *geo,
		       const C3D_Mtx *view, u32 *tris)
{
	draw_with(b, geo, view, b->tex < g_head->ntex ? &g_tex[b->tex] : NULL,
		  tris);
}

/*
 * The zone's flocks (tools/effects3ds.py's <zone>.fx): a mesh, its
 * texture and the routes it flies. FLOCK_BIRDS fly each route, apart,
 * FLOCK_SPEED units a second, round from its end to its start, facing
 * the way they go (the mesh's +x).
 */
#define FLOCKS 4
#define FLOCK_ROUTES 8
#define FLOCK_BIRDS 3
#define FLOCK_SPEED 6.0f
static struct flock {
	C3D_Tex tex;
	struct pack_batch batch;
	u8 *geo;
	u32 nroutes, npoints[FLOCK_ROUTES];
	const float *route[FLOCK_ROUTES];
	float length[FLOCK_ROUTES];
} g_flock[FLOCKS];
static u32 g_nflocks;
static u8 *g_fx;
static size_t g_fx_size;
static float g_fx_time;

static void free_flocks(void)
{
	for (u32 i = 0; i < g_nflocks; ++i) {
		C3D_TexDelete(&g_flock[i].tex);
		linearFree(g_flock[i].geo);
	}
	memset(g_flock, 0, sizeof(g_flock));
	g_nflocks = 0;
	free(g_fx);
	g_fx = NULL;
}

#include "zone_fx.inc"
#include "zone_world.inc"
#include "zone_map.inc"
#include "zone_play.inc"
#include "zone_actions.inc"
#include "zone_pages.inc"
#include "zone_log.inc"
#include "zone_social.inc"
#include "zone_macro.inc"
#include "zone_bags.inc"
#include "zone_mog.inc"
#include "zone_party.inc"
#include "zone_hud.inc"
#include "zone_title.inc"
