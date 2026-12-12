/*
 * Room and positional sound for the game's effects (host/sndfx.h).
 *
 * Reverb: the zone's kind (a town, the open field or a dungeon, by zone id)
 * and whether its weather record has a sky pick a room. A dungeon with no
 * sky is a cave, a town with none a hall. Only effects feed the reverb
 * (dsound.c); music stays dry.
 *
 * Spatial: the game reduces a sound's position to a volume and a left-right
 * pan before the sound driver sees it (YmSepRes::Calc3D). Wrapping Calc3D
 * gives the position. The engine calls one of three driver bridges right
 * after it, with the sound's handle, which ties the two together. Each frame
 * the driver's voices give each handle's DirectSound buffer, and the camera's
 * view matrix turns the position into a direction for dsound.c's panner.
 *
 * Walls: a wall between the camera and an effect muffles it, and the
 * walls around the camera size the reverb's room (host/sndgeo.c).
 *
 * Priority: once as many effects play as the game allows, it drops every
 * new one. Instead a new effect louder than the quietest playing one takes
 * its voice, stopped the way the driver steals a voice.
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
#include "sndfx_zones.h"
#include "sndgeo.h"
#include "addons/host.h"
#include "gthread.h"

#define D3DTS_VIEW 2u
#define D3DTS_PROJECTION 3u
/* The sound driver's effect voices (docs/sound.md). */
#define VOICES 20u
#define VOICE_SIZE 0xf4u
#define VOICE_BUF 0x04u
#define VOICE_THREAD 0x3cu
#define VOICE_PLAYING 0x48u
#define VOICE_VOL_TICKS 0x6cu
#define VOICE_VOL 0x70u
#define VOICE_PAN 0x80u
#define VOICE_HANDLE 0xc0u
#define VOICE_PRIORITY 0xccu
#define VOICE_FLAGS 0xd0u
/* How much louder (of the game's 0-127) a new effect must be to steal. */
#define STEAL_MARGIN 8
/* Positions kept: well over the 20 voices, for sounds about to start. */
#define POS_MAX 64

/* Rooms: reverb time (s), damping, pre-delay (ms), wet level at 50. */
static const struct Room {
	const char *name;
	float rt60, damp, pre_ms, wet;
} g_rooms[] = {
	{ "open", 0.7f, 0.65f, 6.0f, 0.06f },
	{ "town", 1.0f, 0.55f, 10.0f, 0.09f },
	{ "ruins", 1.3f, 0.55f, 12.0f, 0.13f },
	{ "hall", 1.2f, 0.5f, 12.0f, 0.16f },
	{ "enclosed", 1.6f, 0.5f, 15.0f, 0.22f },
	{ "cave", 2.0f, 0.42f, 20.0f, 0.24f },
};
enum { ROOM_OPEN, ROOM_TOWN, ROOM_RUINS, ROOM_HALL, ROOM_ENCLOSED, ROOM_CAVE };
#define ARRAY_SIZE(a) (sizeof(a) / sizeof((a)[0]))
#define ROOMS ((int)ARRAY_SIZE(g_rooms))

static struct ModernSound g_set = { .reverb = 50,
				    .spatial = 1,
				    .surround = 1,
				    .crossfade = 1,
				    .occlusion = 1 };
/* g_room: -1 from the zone, else FFXI_REVERB_ROOM's room. */
static int g_room = -1, g_priority = 1;

/*
 * The zone's room, shaped by the walls around the camera: walls 0 (open
 * ground) to 1 (closed in), or -1 unknown, and size their mean distance in
 * units. Close walls ring longer and louder; the first echo comes sooner.
 */
static void set_room(int room, float walls, float size)
{
	const struct Room *r = &g_rooms[room];
	float k = (float)g_set.reverb / 50.0f;
	float rt60 = r->rt60, wet = r->wet * k, pre = r->pre_ms;

	if (walls >= 0.0f) {
		float s = size / 25.0f;

		rt60 *= (0.75f + 0.5f * walls) * (s < 0.6f ? 0.6f :
						  s > 1.3f ? 1.3f :
							     s);
		wet *= 0.7f + 0.6f * walls;
		pre = size * 1.2f < 3.0f  ? 3.0f :
		      size * 1.2f > 30.0f ? 30.0f :
					    size * 1.2f;
	}
	dsound_set_reverb(rt60, r->damp, pre, wet);
}

/* The camera's position: the view matrix's translation brought back. */
static int camera_eye(float eye[3])
{
	float m[16];

	if (!d3d8_get_transform(D3DTS_VIEW, m))
		return 0;
	for (int i = 0; i < 3; ++i)
		eye[i] = -(m[12] * m[4 * i] + m[13] * m[4 * i + 1] +
			   m[14] * m[4 * i + 2]);
	return 1;
}

static void set_level(const char *v)
{
	int level = atoi(v);

	g_set.reverb = level < 0 ? 0 : level > 100 ? 100 : level;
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
			g_set.spatial = atoi(v) != 0;
		else if (!strcmp(line, "headphones"))
			g_set.headphones = atoi(v) != 0;
		else if (!strcmp(line, "surround"))
			g_set.surround = atoi(v) != 0;
		else if (!strcmp(line, "background_sound"))
			g_set.background = atoi(v) != 0;
		else if (!strcmp(line, "sound_variation"))
			g_set.variation = atoi(v) != 0;
		else if (!strcmp(line, "night_mode"))
			g_set.night = atoi(v) != 0;
		else if (!strcmp(line, "mono"))
			g_set.mono = atoi(v) != 0;
		else if (!strcmp(line, "music_crossfade"))
			g_set.crossfade = atoi(v) != 0;
		else if (!strcmp(line, "occlusion"))
			g_set.occlusion = atoi(v) != 0;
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

/* The zone's id, from the last zone-in packet (0x00A), or -1. */
static int zone_id(void)
{
	uint8_t b[0x40];

	if (xi_packet_last(0, 0x00A, b, sizeof(b), NULL) < 0x32)
		return -1;
	return b[0x30] | b[0x31] << 8;
}

static int zone_room(void)
{
	int id = zone_id(), enclosed = zone_enclosed();
	char kind = id >= 0 && id < (int)sizeof(g_zone_kind) - 1 ?
			    g_zone_kind[id] :
			    '.';

	switch (kind) {
	case 'c':
		return enclosed ? ROOM_HALL : ROOM_TOWN;
	case 'd':
		return enclosed ? ROOM_CAVE : ROOM_RUINS;
	case 'o':
		return enclosed ? ROOM_ENCLOSED : ROOM_OPEN;
	default:
		return enclosed ? ROOM_ENCLOSED : ROOM_OPEN;
	}
}
#endif

#if defined(FFXI_WRAP_SND_CALC3D) && defined(FFXI_WRAP_SND_SE_PLAY) &&       \
	defined(FFXI_WRAP_SND_SE_PAN) && defined(FFXI_WRAP_SND_SE_VOLUME) && \
	defined(FFXI_WRAP_SND_SE_UPDATE) && defined(FFXI_SND_VOICES)
#define HAVE_SPATIAL 1

static struct {
	uint32_t handle, seen;
	float at[3];
	/* A wall stood between at the last test; occl eases toward it. */
	int wall;
	float occl;
} g_pos[POS_MAX];

/* The last audible Calc3D's position, until a bridge call claims it. */
static float g_last[3];
static int g_fresh;
static uint32_t g_frame;

static struct {
	uint32_t placed, agree, disagree, stolen, walled;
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
	if (g_pos[slot].handle != handle) {
		g_pos[slot].wall = 0;
		g_pos[slot].occl = 0.0f;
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

#if defined(FFXI_SND_SE_LIMIT) && defined(FFXI_SND_SYSTEM) && \
	defined(FFXI_SND_VOLUME_TABLE)
#define HAVE_PRIORITY 1
static int g_retry;

/*
 * The driver stores table[volume] in 20.12 fixed point. Apply the margin
 * before the lookup, since the table is nonlinear.
 */
static void make_room(Guest *g, uint32_t sound, uint32_t vol_at, uint32_t pan)
{
	uint32_t base = rd32(FFXI_SND_VOICES), limit = rd32(FFXI_SND_SE_LIMIT);
	uint32_t quiet = 0, busy = 0, least, handle, priority;
	float vol = vol_at ? rdf32(vol_at) : 0.0f;

	if (!base || !rd32(FFXI_SND_SYSTEM) || !limit ||
	    !(vol >= STEAL_MARGIN && vol < 128.0f))
		return;
	least = rd32(FFXI_SND_VOLUME_TABLE +
		     4u * ((uint32_t)vol - STEAL_MARGIN))
		<< 12;
	priority = rd32(FFXI_SND_VOLUME_TABLE + 4u * (uint32_t)vol);
	for (uint32_t i = 0; i < VOICES; ++i) {
		uint32_t v = base + i * VOICE_SIZE;
		uint32_t cur = rd32(v + VOICE_VOL);

		busy += rd32(v + VOICE_THREAD) != 0;
		if (!rd32(v + VOICE_HANDLE) || !rd32(v + VOICE_PLAYING) ||
		    rd32(v + VOICE_FLAGS) ||
		    rd32(v + VOICE_PRIORITY) > priority)
			continue;
		if (cur <= least) {
			least = cur;
			quiet = v;
		}
	}
	if (busy != limit || !quiet)
		return;
	/* The bridge queues playback. Keep the old voice if it refuses. */
	handle = rd32(quiet + VOICE_HANDLE);
	wr32(FFXI_SND_SE_LIMIT, limit + 1);
	g_retry = 1;
	g->eax = guest_call(FFXI_WRAP_SND_SE_PLAY, 3,
			    (uint32_t[]){ sound, vol_at, pan });
	g_retry = 0;
	wr32(FFXI_SND_SE_LIMIT, limit);
	if (!g->eax || g->eax == 0xffffffffu || rd32(FFXI_SND_VOICES) != base ||
	    rd32(quiet + VOICE_HANDLE) != handle ||
	    !rd32(quiet + VOICE_PLAYING))
		return;
	wr32(quiet + VOICE_PLAYING, 0);
	wr32(quiet + VOICE_VOL_TICKS, 0);
	wr32(quiet + VOICE_VOL, 0);
	g_st.stolen++;
}
#endif

/* (sound, float *volume, pan): plays an effect and returns its handle. */
static void se_play_wrap(Guest *g)
{
	uint32_t sound = rt_arg(g, 0), vol_at = rt_arg(g, 1),
		 pan = rt_arg(g, 2);

	rt_orig_snd_se_play(g);
#ifdef HAVE_PRIORITY
	/* make_room's own call: make_room's caller binds the handle. */
	if (g_retry)
		return;
	if (g->eax == 0xffffffffu && g_priority)
		make_room(g, sound, vol_at, pan);
#else
	(void)sound, (void)vol_at, (void)pan;
#endif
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

static int find(uint32_t handle)
{
	for (int i = 0; i < POS_MAX; ++i)
		if (g_pos[i].handle == handle) {
			g_pos[i].seen = g_frame;
			return i;
		}
	return -1;
}

/* Places every playing effect the game gave a position. */
static void place(int on)
{
	static int logged;
	uint32_t base = rd32(FFXI_SND_VOICES);
	float m[16], pr[16], eye[3];
	int view = on && d3d8_get_transform(D3DTS_VIEW, m);
	int walls = view && g_set.occlusion && camera_eye(eye);
	/* A right-handed projection (_34 -1) looks down -z. */
	float ahead = view && d3d8_get_transform(D3DTS_PROJECTION, pr) &&
				      pr[11] < 0.0f ?
			      -1.0f :
			      1.0f;

	if (!base)
		return;
	if (view && !logged) {
		rt_log("[sndfx] the camera looks down %sz\n",
		       ahead < 0.0f ? "-" : "+");
		logged = 1;
	}
	for (uint32_t i = 0; i < VOICES; ++i) {
		uint32_t v = base + i * VOICE_SIZE;
		uint32_t handle = rd32(v + VOICE_HANDLE),
			 buf = rd32(v + VOICE_BUF);
		int k = handle && buf ? find(handle) : -1;

		if (k < 0)
			continue;
		const float *p = g_pos[k].at;

		if (!view) {
			dsound_set_spatial(buf, 0, 0.0f, 0.0f, 0.0f, 0.0f);
			continue;
		}
		/* D3D's row vectors: the position times the view matrix. */
		float x = p[0] * m[0] + p[1] * m[4] + p[2] * m[8] + m[12];
		float y = p[0] * m[1] + p[1] * m[5] + p[2] * m[9] + m[13];
		float z = (p[0] * m[2] + p[1] * m[6] + p[2] * m[10] + m[14]) *
			  ahead;
		float n = sqrtf(x * x + y * y + z * z);
		int pan = (int)(rd32(v + VOICE_PAN) >> 12);

		/* Each voice's wall test every fourth frame, five a frame. */
		if (!walls)
			g_pos[k].wall = 0;
		else if ((i + g_frame) % 4 == 0) {
			/*
			 * A position is at the sound's feet, where the ground
			 * would block the ray: aim 2 units up (up is -y).
			 */
			float at[3] = { p[0], p[1] - 2.0f, p[2] };

			g_pos[k].wall = sndgeo_blocked(eye, at) == 1;
		}
		g_pos[k].occl += ((float)g_pos[k].wall - g_pos[k].occl) * 0.2f;
		dsound_set_spatial(buf, 1, x, y, z, g_pos[k].occl);
		g_st.placed++;
		g_st.walled += g_pos[k].wall;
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

struct ModernSound *sndfx_settings(void)
{
	return &g_set;
}

static void apply_mix(void)
{
	static struct ModernSound last;
	static int applied;

	if (applied && !memcmp(&last, &g_set, sizeof(last)))
		return;
	last = g_set;
	applied = 1;
	dsound_set_output(last.surround, last.headphones);
	dsound_set_mix(last.variation, last.night, last.mono, last.crossfade,
		       last.background);
}

void sndfx_setup(const char *data_dir)
{
	const char *e = getenv("FFXI_REVERB");

	read_cfg(data_dir);
	if (e && *e)
		set_level(e);
	e = getenv("FFXI_SPATIAL");
	if (e && *e)
		g_set.spatial = atoi(e) != 0;
	e = getenv("FFXI_REVERB_ROOM");
	for (int i = 0; e && i < ROOMS; ++i)
		if (!strcmp(e, g_rooms[i].name))
			g_room = i;
	e = getenv("FFXI_HEADPHONES");
	if (e && *e)
		g_set.headphones = atoi(e) != 0;
	e = getenv("FFXI_SURROUND");
	if (e && *e)
		g_set.surround = atoi(e) != 0;
	e = getenv("FFXI_OCCLUSION");
	if (e && *e)
		g_set.occlusion = atoi(e) != 0;
	e = getenv("FFXI_SE_PRIORITY");
	if (e && *e)
		g_priority = atoi(e) != 0;
	apply_mix();
#ifdef HAVE_SPATIAL
	rt_wrap_snd_calc3d = calc3d_wrap;
	rt_wrap_snd_se_play = se_play_wrap;
	rt_wrap_snd_se_pan = se_pan_wrap;
	rt_wrap_snd_se_volume = se_volume_wrap;
	rt_wrap_snd_se_update = se_update_wrap;
#endif
	rt_log("[sndfx] reverb %d, spatial %s%s\n", g_set.reverb,
#ifdef HAVE_SPATIAL
	       g_set.spatial ? "on" : "off",
#else
	       "not in this build",
#endif
	       g_set.headphones ? ", headphones" : "");
}

void sndfx_frame(void)
{
	apply_mix();
#ifdef FFXI_SCENE_ENV
	static int room = -1, level = -1, walls = -2, size = -1;
	static uint32_t frames;

	if (++frames % 30 == 0 || level != g_set.reverb) {
		int r = g_room >= 0 ? g_room : zone_room();
		struct sndgeo_room geo;
		float eye[3];
		/* In tenths and 2-unit steps: small moves change nothing. */
		int w = -1, sz = -1;

		if (g_set.occlusion && camera_eye(eye) &&
		    sndgeo_room(eye, &geo) >= 0.0f) {
			/* The 4 upward rays never hit: no ceilings. */
			float e = geo.hit / 0.75f;

			w = (int)((e > 1.0f ? 1.0f : e) * 10.0f + 0.5f);
			sz = (int)(geo.size / 2.0f + 0.5f);
		}
		if (r != room || level != g_set.reverb || w != walls ||
		    sz != size) {
			if (r != room && g_set.reverb)
				rt_log("[sndfx] room: %s (zone %d)\n",
				       g_rooms[r].name, zone_id());
			room = r;
			level = g_set.reverb;
			walls = w;
			size = sz;
			set_room(r, w < 0 ? -1.0f : (float)w / 10.0f,
				 (float)sz * 2.0f);
		}
	}
#endif
#ifdef HAVE_SPATIAL
	static int was_on;

	g_frame++;
	if (g_set.spatial || was_on)
		place(g_set.spatial);
	was_on = g_set.spatial;
	if (g_frame % 600 == 0 && g_st.placed && getenv("FFXI_AUDIO_STATS")) {
		rt_log("[sndfx] spatial: %u placements, %u behind a wall; the game's pan agrees %u, disagrees %u; %u effects took a quieter one's voice\n",
		       g_st.placed, g_st.walled, g_st.agree, g_st.disagree,
		       g_st.stolen);
		memset(&g_st, 0, sizeof(g_st));
	}
#endif
}
