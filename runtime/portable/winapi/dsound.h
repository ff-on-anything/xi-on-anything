/* DirectSound 8 on SDL3 audio (dsound.c). */
#pragma once
#include <stdint.h>

/* Registers the shims (before the images are mapped). */
void dsound_init(void);
/* Builds the COM vtables in guest memory (once the guest heap is up). */
void dsound_setup(void);

/* What the game has done with DirectSound, for the log: plain counters, updated where it happens. */
typedef struct DsStats {
	unsigned made, failed, live, peak_live, dups;
	unsigned plays, peak_playing, lock_failed, notifies, notify_refused;
	unsigned int limited; /* output frames the limiter turned down */
	/* Play to the mixer's first read: total ms, plays, the most ms. */
	unsigned int start_ms, starts, start_ms_max;
	unsigned qi_missed,
		qi_last; /* QueryInterface asked for something we lack: the IID's first dword */
	unsigned fail_tag, fail_ch, fail_bits, fail_rate,
		fail_flags; /* the last buffer refused */
#if defined(FFXI_WII) || defined(XI_WII_HOST_TEST)
	/* The sample memory: live bytes, and the largest buffer made. */
	unsigned int live_bytes, largest;
	/*
	 * The direct output: buffers playing at the last block; buffer pages
	 * pinned now and at most; pins and unpins; plays left unpinned (over
	 * FFXI_WII_AUDIO_PIN_KB, or a pin failed); buffer-blocks played as
	 * silence (not pinned); frames walked owed (g_mix was busy);
	 * notifications deferred.
	 */
	unsigned int playing_now, pinned_bytes, pinned_peak, pins, unpins,
		pin_refused, silent, owed, deferred;
#endif
} DsStats;
void dsound_stats(DsStats *out);
/*
 * The effects' reverb: reverb time in seconds, damping 0 to 1, pre-delay
 * in ms, wet level (0 off). Music never feeds it. Any thread.
 */
void dsound_set_reverb(float rt60, float damp, float pre_ms, float wet);
/*
 * Places an effect for the spatial panner. buf is its IDirectSoundBuffer8
 * (guest COM pointer). x, y, z: its direction from the listener, x right,
 * y up, z ahead. occl, 0 to 1, muffles it as behind a wall. on 0 gives it
 * back the game's own pan. Any thread.
 */
void dsound_set_spatial(uint32_t buf, int on, float x, float y, float z,
			float occl);
/*
 * The output: speakers 1 uses every channel of a 5.1 or 7.1 device;
 * headphones 1 places positional effects with head responses on a stereo
 * one. A change opens the device again, from the main thread's pump.
 */
void dsound_set_output(int speakers, int headphones);
/*
 * Mix options, each 0 or 1: vary each effect's pitch and gain a little as
 * it starts; night mode (compress the mix); mono; fade a track out under
 * the next. Any thread.
 */
void dsound_set_mix(int vary, int night, int mono, int crossfade);
/*
 * As in DirectSound, a buffer made without GLOBALFOCUS is silent while the
 * window is behind another app. on 1 plays every buffer then. Any thread.
 */
void dsound_set_background(int on);
#if defined(FFXI_WII) || defined(XI_WII_HOST_TEST)
/* The direct output: blocks its thread found g_mix busy for. */
unsigned int dsound_missed(void);
/*
 * The direct output, from a game thread: the playing buffers' cursors walk
 * frames output frames with nothing mixed, notifications and stops as the
 * mixer's. sdl_wii.c calls it while its output gives no blocks.
 */
void dsound_direct_walk(uint32_t frames);
/* The platform's (sdl_wii.c): what the output is given is dropped. */
int xi_audio_output_dropped(void);
#endif
/* From the main thread (user32's pump, user32_pump_hook): a [dsound] line every 10 s when something changed. On the Switch
 * always, elsewhere with FFXI_AUDIO_STATS=1. */
void dsound_report(void);
