/*
 * The addon host's entry points (host/addons/addons.h) for builds without
 * LuaJIT: the browser, the Switch and the Wii. No Lua addon loads and
 * Config > Addons has no page. The services (host/svc) still run: game
 * state, DATs, chat and packets. The browser gets its own addons (HTML and
 * JS over the canvas).
 */
#include <stdint.h>
#include <string.h>

#include "addons/addons.h"
#include "addons/d3d_ffi.h"
#include "mods/mods.h"
#include "mods/padset.h"
#include "svc/look.h"

#ifdef FFXI_WII
#include <stdlib.h>

#include "build.h"
#include "gwin.h"
#include "host_wii.h"
#include "input.h"
#include "mmu_wii.h"
#include "runtime.h"
#include "zone_time.h"
#include "svc/packets.h"

#pragma weak xi_mmu_lend /* the PC test build has no pager */

/*
 * Test aids for runs with nobody at the controls. FFXI_AUTO_LOBBY=1
 * presses Enter every 2 s until the first zone-in. FFXI_PACKET_LOG=1 logs
 * each packet received and FFXI_FRAME_LOG=<n> every n-th frame.
 */
static int g_zoned; /* a zone-in (0x00A) seen */
/*
 * The last zone-in's time (ms, the low 32 bits: the Wii has no 64-bit
 * atomics), or 0 from a zone-out (0x00B) on.
 */
static uint32_t g_zone_in_ms;
static uint32_t g_zone; /* its number */

/* Each packet received (svc/packets.h). */
static void packet_seen(const uint8_t *p, size_t len)
{
	static int log = -1;
	uint16_t id = (uint16_t)((p[0] | p[1] << 8) & 0x1FF);

	if (log < 0) {
		const char *e = getenv("FFXI_PACKET_LOG");

		log = e && *e && *e != '0';
	}
	/* the first zone: every driver has its memory by now */
	if (id == 0x00a && xi_mmu_lend)
		xi_mmu_lend(1, XI_MMU_LEND_MAX);
	if (xi_zone_time_on && (id == 0x00a || id == 0x00b))
		xi_zone_time_packet(id, p, len, rt_monotonic_ns() / 1000000ull);
	if (log)
		rt_log("[packets] in 0x%03X %u bytes\n", id, (unsigned int)len);
	if (id == 0x00A && len > 0x32)
		__atomic_store_n(&g_zone, (uint32_t)(p[0x30] | p[0x31] << 8),
				 __ATOMIC_RELAXED);
	if (id == 0x00A || id == 0x00B)
		__atomic_store_n(&g_zone_in_ms,
				 id == 0x00A ? (uint32_t)(rt_monotonic_ns() /
							  1000000ull) |
						       1u :
					       0u,
				 __ATOMIC_RELAXED);
	if (id == 0x00A && !__atomic_load_n(&g_zoned, __ATOMIC_RELAXED)) {
		__atomic_store_n(&g_zoned, 1, __ATOMIC_RELAXED);
		rt_log("[recomp] zone-in: zone %u\n",
		       len > 0x32 ? (unsigned int)(p[0x30] | p[0x31] << 8) :
				    0u);
	}
}

void addons_init(const AddonsSetup *s)
{
	const char *e = getenv("FFXI_WII_ZONE_TIME");
	const char *zone = getenv("FFXI_WII_PROFILE_ZONE");
	const char *only = getenv("FFXI_WII_ZONE_ONLY");

	(void)s;
	xi_zone_sample_only = only ? atoi(only) : 0;
	xi_zone_time_on = (e && !strcmp(e, "1")) || (zone && atoi(zone) > 0) ||
			  xi_zone_sample_only > 0;
	xi_packet_tap(packet_seen);
}

/* Frames presented, for the Wii's watchdog (platforms/wii/main_wii.c). */
unsigned long xi_addons_frames;

static void frame_log(void)
{
	static long every = -1, frames;
	static uint64_t since;

	if (every < 0)
		every = getenv("FFXI_FRAME_LOG") ?
				atol(getenv("FFXI_FRAME_LOG")) :
				0;
	if (every > 0 && ++frames % every == 0) {
		uint64_t now = rt_monotonic_ns() / 1000000ull;

		rt_log("[frames] %ld (%llu ms for the last %ld)\n", frames,
		       (unsigned long long)(since ? now - since : 0), every);
		since = now;
	}
}

/* Enter, every 2 s from 5 s in, until the first zone-in. */
static void auto_lobby(void)
{
	static int on = -1, held;
	static uint64_t next;
	uint64_t now;

	if (on < 0) {
		const char *e = getenv("FFXI_AUTO_LOBBY");

		on = e && *e && *e != '0';
	}
	if (!on)
		return;
	if (held) {
		input_inject_key(0x1C, 0);
		held = 0;
		return;
	}
	now = rt_monotonic_ns() / 1000000ull;
	if (__atomic_load_n(&g_zoned, __ATOMIC_RELAXED)) {
		rt_log("[recomp] auto lobby: in a zone, done\n");
		on = 0;
		return;
	}
	if (!next)
		next = now + 5000;
	if (now >= next) {
		input_inject_key(0x1C, 1);
		held = 1;
		next = now + 2000;
	}
}

/*
 * FFXI_AUTO_WALK=1: 20 s after each zone-in, walk forward for 6 s, then
 * turn for 2 s while walking, over and over, until the zone-out. It keeps
 * the view and the characters near the player changing, as play does, for
 * tests that measure loads and memory while moving. No key is held while a
 * zone loads. The keys are the default numpad 8 (forward) and numpad 6
 * (turn right).
 */
static void auto_walk(void)
{
	enum {
		FORWARD = 0x48,
		TURN = 0x4D,
		SETTLE_MS = 20000,
		WALK_MS = 6000,
		CYCLE_MS = 8000
	};
	static int on = -1, walking, turning;
	uint32_t in, t;

	if (on < 0) {
		const char *e = getenv("FFXI_AUTO_WALK");

		on = e && *e && *e != '0';
		if (on)
			rt_log("[recomp] auto walk: on (FFXI_AUTO_WALK)\n");
	}
	if (!on)
		return;
	in = __atomic_load_n(&g_zone_in_ms, __ATOMIC_RELAXED);
	t = (uint32_t)(rt_monotonic_ns() / 1000000ull);
	if (!in || t - in < SETTLE_MS) {
		if (walking)
			input_inject_key(FORWARD, 0);
		if (turning)
			input_inject_key(TURN, 0);
		walking = turning = 0;
		return;
	}
	t = (t - in - SETTLE_MS) % CYCLE_MS;
	if (!walking) {
		input_inject_key(FORWARD, 1);
		walking = 1;
	}
	if ((t >= WALK_MS) != turning) {
		turning = !turning;
		input_inject_key(TURN, turning);
	}
}

/*
 * FFXI_AUTO_KEYS=200:15:18,205:20:22 holds keys by themselves, for tests that
 * need the camera moved: each is a DirectInput key code and the seconds after
 * a zone-in between which it is held (200 and 208 tilt the camera, 203 and
 * 205 turn it).
 */
static void auto_keys(void)
{
	static struct AutoKey {
		uint8_t key, held;
		uint32_t from, to;
	} keys[16];
	static int n = -1;
	uint32_t in, t;

	if (n < 0) {
		const char *e = getenv("FFXI_AUTO_KEYS");
		unsigned int key, from, to;

		n = 0;
		while (e && n < 16 &&
		       sscanf(e, "%u:%u:%u", &key, &from, &to) == 3) {
			keys[n++] = (struct AutoKey){ (uint8_t)key, 0,
						      from * 1000, to * 1000 };
			e = strchr(e, ',');
			e = e ? e + 1 : NULL;
		}
	}
	in = __atomic_load_n(&g_zone_in_ms, __ATOMIC_RELAXED);
	t = (uint32_t)(rt_monotonic_ns() / 1000000ull) - in;
	for (int i = 0; i < n; i++) {
		int down = in && t >= keys[i].from && t < keys[i].to;

		if (down == keys[i].held)
			continue;
		input_inject_key(keys[i].key, down);
		keys[i].held = (uint8_t)down;
	}
}

#include "auto_route.h"

void addons_frame(void)
{
	const uint32_t in = __atomic_load_n(&g_zone_in_ms, __ATOMIC_RELAXED);
	const uint32_t zone = __atomic_load_n(&g_zone, __ATOMIC_RELAXED);

	__atomic_add_fetch(&xi_addons_frames, 1, __ATOMIC_RELAXED);
	frame_log();
	auto_lobby();
	auto_walk();
	auto_keys();
	auto_route(zone, in);
	auto_map_dump(zone, in);
}
#else
void addons_init(const AddonsSetup *s)
{
	(void)s;
}
void addons_frame(void)
{
}
#endif
/*
 * host/svc/draw.c draws through the addon host's Direct3D overlay. With no
 * overlay, its draws do nothing and its textures cannot be made.
 */
void xi_gui_d3d_layer(int layer)
{
	(void)layer;
}
void xi_gui_d3d_triangles(uint32_t tex, const XiD3DVert *v, uint32_t n,
			  int blend, int src, int dst)
{
	(void)tex;
	(void)v;
	(void)n;
	(void)blend;
	(void)src;
	(void)dst;
}
int xi_gui_d3d_text(const char *family, float size, int bold, int italic,
		    const char *utf8, size_t len, float x, float y,
		    uint32_t argb, float *w, float *h, int draw)
{
	(void)family;
	(void)size;
	(void)bold;
	(void)italic;
	(void)utf8;
	(void)len;
	(void)x;
	(void)y;
	(void)argb;
	(void)draw;
	if (w)
		*w = 0;
	if (h)
		*h = 0;
	return 0;
}
int xi_gui_d3d_texture_new(uint32_t id, int w, int h)
{
	(void)id;
	(void)w;
	(void)h;
	return 0;
}
void xi_gui_d3d_texture_upload(uint32_t id, const uint8_t *bgra, int x, int y,
			       int w, int h, int pitch)
{
	(void)id;
	(void)bgra;
	(void)x;
	(void)y;
	(void)w;
	(void)h;
	(void)pitch;
}
void xi_gui_d3d_texture_free(uint32_t id)
{
	(void)id;
}
uint8_t *xi_image_decode(const uint8_t *p, size_t n, XiImageInfo *info)
{
	(void)p;
	(void)n;
	(void)info;
	return NULL;
}
/* The touch UI's look (svc/look.h), which draws the same way. */
void look_window(float x0, float y0, float x1, float y1, const char *title)
{
	(void)x0;
	(void)y0;
	(void)x1;
	(void)y1;
	(void)title;
}
void look_gauge(float x0, float y0, float x1, float y1, float full)
{
	(void)x0;
	(void)y0;
	(void)x1;
	(void)y1;
	(void)full;
}
void look_label(float x, float y, float size, uint32_t argb, const char *utf8,
		float room)
{
	(void)x;
	(void)y;
	(void)size;
	(void)argb;
	(void)utf8;
	(void)room;
}
float look_label_width(float size, const char *utf8)
{
	(void)size;
	(void)utf8;
	return 0;
}
int look_phone(void)
{
	return 0;
}
int look_list_spot(float *x, float *top, float *bottom)
{
	(void)x;
	(void)top;
	(void)bottom;
	return 0;
}
int addons_control_frame(void)
{
	return 0;
}

void addons_shutdown(void)
{
}

const struct ModernAddons *addons_menu(void)
{
	return 0;
}

int addons_harness(const char *script)
{
	(void)script;
	return 1;
}

/* Discord's presence: desktop only. */
void discord_init(const char *server)
{
	(void)server;
}

void discord_frame(void)
{
}

void discord_signin_frame(void)
{
}

/* No mods without the addon host (host/mods). */
int mods_count(void)
{
	return 0;
}

const struct mod *mods_at(int i)
{
	(void)i;
	return NULL;
}

int mods_blocks(int block)
{
	(void)block;
	return 0;
}

int mods_pointer(int id, int phase, float x, float y)
{
	(void)id;
	(void)phase;
	(void)x;
	(void)y;
	return 0;
}

int mods_pointer_held(int id)
{
	(void)id;
	return 0;
}

int mods_sheet_up(void)
{
	return 0;
}

int mods_escape(void)
{
	return 0;
}

void addons_set_cfg(const char *path)
{
	(void)path;
}

void padset_get(struct padset *out)
{
	memset(out, 0, sizeof(*out));
}

void padset_label(const struct padset *s, int i, char *out, size_t n)
{
	(void)s;
	(void)i;
	if (n)
		out[0] = 0;
}

int padset_shown(const struct padset *s, int i)
{
	(void)s;
	(void)i;
	return 0;
}

void padpage_show(void)
{
}
