/*
 * Room and positional sound for the game's effects (host/sndfx.h).
 *
 * Reverb: a zone whose weather record says it has no sky (a dungeon, a cave
 * or a room) gets an enclosed room's reverb. Every other zone gets a faint
 * open-air one. Only effects feed it (dsound.c); music stays dry.
 *
 * Spatial: the game reduces a sound's position to a volume and a left-right
 * pan before the sound driver sees it (YmSepRes::Calc3D). Wrapping Calc3D
 * gives the position. The engine calls one of three driver bridges right
 * after it, with the sound's handle, which ties the two together. Each frame
 * the driver's voices give each handle's DirectSound buffer, and the camera's
 * view matrix turns the position into a direction for dsound.c's panner.
 */
#include "sndfx.h"

#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "build.h"
#include "../runtime/portable/winapi/d3d8.h"
#include "../runtime/portable/winapi/dsound.h"
#include "runtime.h"

#define D3DTS_VIEW 2u
/* The sound driver's effect voices (docs/sound.md). */
#define VOICES 20u
#define VOICE_SIZE 0xf4u
#define VOICE_BUF 0x04u
#define VOICE_PAN 0x80u
#define VOICE_HANDLE 0xc0u
/* Positions kept: well over the 20 voices, for sounds about to start. */
#define POS_MAX 64

/* g_room: -1 from the zone, else FFXI_REVERB_ROOM's 1 enclosed or 0 open. */
static int g_level = 50, g_spatial = 1, g_room = -1;

static void set_room(int enclosed)
{
	float k = (float)g_level / 50.0f;

	if (enclosed)
		dsound_set_reverb(1.6f, 0.5f, 15.0f, 0.22f * k);
	else
		dsound_set_reverb(0.7f, 0.65f, 6.0f, 0.06f * k);
}

static void set_level(const char *v)
{
	int level = atoi(v);

	g_level = level < 0 ? 0 : level > 100 ? 100 : level;
}

/* modern.cfg's lines are key=value. */
static void read_cfg(const char *data_dir)
{
	char path[1100], line[256];
	FILE *f;

	snprintf(path, sizeof(path), "%s/modern.cfg",
		 data_dir ? data_dir : ".");
	f = fopen(path, "r");
	if (!f)
		return;
	while (fgets(line, sizeof(line), f)) {
		char *v = strchr(line, '=');

		if (!v)
			continue;
		*v++ = 0;
		if (!strcmp(line, "reverb"))
			set_level(v);
		else if (!strcmp(line, "spatial_audio"))
			g_spatial = atoi(v) != 0;
	}
	fclose(f);
}

#ifdef FFXI_SCENE_ENV
/* The zone has no sky. */
static int zone_enclosed(void)
{
	uint32_t env = rd32(FFXI_SCENE_ENV);
	uint32_t rec = env ? rd32(env + 0x18) : 0;

	return rec && (rd8(rec) & 1);
}
#endif

#if defined(FFXI_WRAP_SND_CALC3D) && defined(FFXI_WRAP_SND_SE_PLAY) &&       \
	defined(FFXI_WRAP_SND_SE_PAN) && defined(FFXI_WRAP_SND_SE_VOLUME) && \
	defined(FFXI_WRAP_SND_SE_UPDATE) && defined(FFXI_SND_VOICES)
#define HAVE_SPATIAL 1

static struct {
	uint32_t handle, seen;
	float at[3];
} g_pos[POS_MAX];

/* The last audible Calc3D's position, until a bridge call claims it. */
static float g_last[3];
static int g_fresh;
static uint32_t g_frame;

static struct {
	uint32_t placed, agree, disagree;
} g_st;

static void bind(uint32_t handle)
{
	int slot = 0;

	if (!g_fresh || !handle || handle == 0xffffffffu)
		return;
	for (int i = 0; i < POS_MAX; ++i) {
		if (g_pos[i].handle == handle) {
			slot = i;
			break;
		}
		if (g_pos[i].seen < g_pos[slot].seen)
			slot = i;
	}
	g_pos[slot].handle = handle;
	g_pos[slot].seen = g_frame;
	memcpy(g_pos[slot].at, g_last, sizeof(g_last));
}

/* (float *pan, int *volume, float *at, near, far, width, flag, mode) */
static void calc3d_wrap(Guest *g)
{
	uint32_t at = rt_arg(g, 2);

	rt_orig_snd_calc3d(g);
	g_fresh = g->eax && at;
	if (g_fresh)
		for (int i = 0; i < 3; ++i)
			g_last[i] = rdf32(at + 4u * i);
}

/* Plays an effect and returns its handle. */
static void se_play_wrap(Guest *g)
{
	rt_orig_snd_se_play(g);
	bind(g->eax);
	g_fresh = 0;
}

/* (handle, ...): a playing effect's new pan or volume. */
static void se_set_wrap(Guest *g, GuestFn orig)
{
	uint32_t handle = rt_arg(g, 0);

	orig(g);
	bind(handle);
	g_fresh = 0;
}

static void se_pan_wrap(Guest *g)
{
	se_set_wrap(g, rt_orig_snd_se_pan);
}

static void se_volume_wrap(Guest *g)
{
	se_set_wrap(g, rt_orig_snd_se_volume);
}

/* A playing effect's update: a position it did not pass on is stale. */
static void se_update_wrap(Guest *g)
{
	rt_orig_snd_se_update(g);
	g_fresh = 0;
}

static const float *find(uint32_t handle)
{
	for (int i = 0; i < POS_MAX; ++i)
		if (g_pos[i].handle == handle) {
			g_pos[i].seen = g_frame;
			return g_pos[i].at;
		}
	return NULL;
}

/* Places every playing effect the game gave a position. */
static void place(int on)
{
	uint32_t base = rd32(FFXI_SND_VOICES);
	float m[16];
	int view = on && d3d8_get_transform(D3DTS_VIEW, m);

	if (!base)
		return;
	for (uint32_t i = 0; i < VOICES; ++i) {
		uint32_t v = base + i * VOICE_SIZE;
		uint32_t handle = rd32(v + VOICE_HANDLE),
			 buf = rd32(v + VOICE_BUF);
		const float *p = handle && buf ? find(handle) : NULL;

		if (!p)
			continue;
		if (!view) {
			dsound_set_spatial(buf, 0, 0.0f, 0.0f, 0.0f);
			continue;
		}
		/* D3D's row vectors: the position times the view matrix. */
		float x = p[0] * m[0] + p[1] * m[4] + p[2] * m[8] + m[12];
		float y = p[0] * m[1] + p[1] * m[5] + p[2] * m[9] + m[13];
		float z = p[0] * m[2] + p[1] * m[6] + p[2] * m[10] + m[14];
		float n = sqrtf(x * x + y * y + z * z);
		int pan = (int)(rd32(v + VOICE_PAN) >> 12);

		dsound_set_spatial(buf, 1, x, y, z);
		g_st.placed++;
		/* The game's pan, 64 centre, should lean the same way. */
		if (n > 0.0f && fabsf(x / n) > 0.3f && abs(pan - 64) > 8) {
			if ((x > 0.0f) == (pan > 64))
				g_st.agree++;
			else
				g_st.disagree++;
		}
	}
}
#endif

void sndfx_setup(const char *data_dir)
{
	const char *e = getenv("FFXI_REVERB");

	read_cfg(data_dir);
	if (e && *e)
		set_level(e);
	e = getenv("FFXI_SPATIAL");
	if (e && *e)
		g_spatial = atoi(e) != 0;
	e = getenv("FFXI_REVERB_ROOM");
	if (e && !strcmp(e, "enclosed"))
		g_room = 1;
	else if (e && !strcmp(e, "open"))
		g_room = 0;
#ifdef HAVE_SPATIAL
	rt_wrap_snd_calc3d = calc3d_wrap;
	rt_wrap_snd_se_play = se_play_wrap;
	rt_wrap_snd_se_pan = se_pan_wrap;
	rt_wrap_snd_se_volume = se_volume_wrap;
	rt_wrap_snd_se_update = se_update_wrap;
#endif
	rt_log("[sndfx] reverb %d, spatial %s\n", g_level,
#ifdef HAVE_SPATIAL
	       g_spatial ? "on" : "off"
#else
	       "not in this build"
#endif
	);
}

void sndfx_frame(void)
{
#ifdef FFXI_SCENE_ENV
	static int room = -1, level = -1;
	static uint32_t frames;

	if (++frames % 30 == 0 || level != g_level) {
		int r = g_room >= 0 ? g_room : zone_enclosed();

		if (r != room || level != g_level) {
			if (r != room && g_level)
				rt_log("[sndfx] room: %s\n",
				       r ? "enclosed" : "open");
			room = r;
			level = g_level;
			set_room(r);
		}
	}
#endif
#ifdef HAVE_SPATIAL
	static int was_on;

	g_frame++;
	if (g_spatial || was_on)
		place(g_spatial);
	was_on = g_spatial;
	if (g_frame % 600 == 0 && g_st.placed && getenv("FFXI_AUDIO_STATS")) {
		rt_log("[sndfx] spatial: %u placements; the game's pan agrees %u, disagrees %u\n",
		       g_st.placed, g_st.agree, g_st.disagree);
		memset(&g_st, 0, sizeof(g_st));
	}
#endif
}
