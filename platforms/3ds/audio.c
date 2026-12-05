/*
 * The music (audio.h). A file is a head (tools/audio3ds.py), then ADPCM
 * frames: for each frame, each channel's in turn, a byte of filter (high
 * nibble) and shift (low), then its samples, 4 bits each, low nibble
 * first, as the PS2's ADPCM (host/sewave.c). How many samples a frame
 * holds is the head's byte at +0x2F: 16 or 64. A thread decodes the playing one
 * into the DSP's buffers as they come back, and goes to its loop's
 * start at its end.
 */
#include <3ds.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "audio.h"
#include "iolock.h"

/*
 * About a second of music queued on the DSP, and the file read 64 KB at
 * a time: a card busy with a spell's effect or a battle motion (other
 * threads) can keep a read waiting for most of a second.
 */
#define BUFFERS 12
#define BUFFER_SAMPLES 4096 /* a channel's, a buffer */
#define READ_AHEAD (64 * 1024)
#define MAX_SAMPLES 64 /* a frame's */
#define MAX_CHANNELS 2
#define CHANNEL 0
#define VOLUME 0.7f
static float g_music_volume = VOLUME;

static char g_dir[128];
static int g_open;
static Thread g_thread;
static int g_quit;
static LightLock g_lock;
static int g_wanted, g_playing;
/* the effects' loader (audio_effect) and what wakes it */
static Thread g_loader;
static LightEvent g_ask_event;
static void load(void *arg);

static ndspWaveBuf g_wave[BUFFERS];
static s16 *g_pcm;

/* the file playing, and where it is */
static FILE *g_file;
static char g_read_ahead[READ_AHEAD];
/* times the DSP ran out of music, and the longest refill (audio_gaps) */
static u32 g_gaps, g_slowest, g_primed;
static u32 g_length, g_loop, g_data, g_at;
static int g_channels, g_samples, g_frame_bytes;
static int g_h1[MAX_CHANNELS], g_h2[MAX_CHANNELS];

static u32 rd32(const u8 *p)
{
	return p[0] | p[1] << 8 | p[2] << 16 | (u32)p[3] << 24;
}

static void stop_file(void)
{
	if (g_file)
		fclose(g_file);
	g_file = NULL;
	ndspChnWaveBufClear(CHANNEL);
}

static int start_file(int number)
{
	char path[160];
	u8 head[0x30];
	u32 rate;

	stop_file();
	if (!number)
		return 0;
	snprintf(path, sizeof(path), "%s/music/%d.bgw", g_dir, number);
	g_file = fopen(path, "rb");
	if (g_file)
		setvbuf(g_file, g_read_ahead, _IOFBF, READ_AHEAD);
	if (!g_file || fread(head, sizeof(head), 1, g_file) != 1 ||
	    memcmp(head, "BGMStream", 9)) {
		stop_file();
		return 0;
	}
	g_length = rd32(head + 0x18);
	g_loop = rd32(head + 0x1C);
	rate = rd32(head + 0x20) + rd32(head + 0x24);
	g_data = rd32(head + 0x28);
	g_channels = head[0x2E];
	g_samples = head[0x2F] ? head[0x2F] : 16;
	g_frame_bytes = 1 + g_samples / 2;
	if (g_channels < 1 || g_channels > MAX_CHANNELS || !rate ||
	    g_samples > MAX_SAMPLES || g_samples & 1 ||
	    BUFFER_SAMPLES % g_samples || g_loop >= g_length ||
	    fseek(g_file, g_data, SEEK_SET)) {
		stop_file();
		return 0;
	}
	g_at = 0;
	memset(g_h1, 0, sizeof(g_h1));
	memset(g_h2, 0, sizeof(g_h2));
	ndspChnReset(CHANNEL);
	ndspChnSetInterp(CHANNEL, NDSP_INTERP_LINEAR);
	ndspChnSetRate(CHANNEL, (float)rate);
	ndspChnSetFormat(CHANNEL, g_channels == 2 ? NDSP_FORMAT_STEREO_PCM16 :
						    NDSP_FORMAT_MONO_PCM16);
	{
		float mix[12] = { g_music_volume, g_music_volume };

		ndspChnSetMix(CHANNEL, mix);
	}
	for (int i = 0; i < BUFFERS; ++i)
		g_wave[i].status = NDSP_WBUF_DONE;
	g_primed = 0;
	return 1;
}

/* the next frames into a buffer: the samples a channel it holds */
static u32 decode(s16 *out)
{
	static const int c0[5] = { 0, 60, 115, 98, 122 };
	static const int c1[5] = { 0, 0, -52, -55, -60 };
	u8 frame[MAX_CHANNELS * (1 + MAX_SAMPLES / 2)];
	u32 n = 0;

	while (n < BUFFER_SAMPLES) {
		if (g_at >= g_length) {
			g_at = g_loop;
			fseek(g_file,
			      g_data + g_loop * g_frame_bytes * g_channels,
			      SEEK_SET);
		}
		if (fread(frame, g_frame_bytes, g_channels, g_file) !=
		    (size_t)g_channels)
			break;
		++g_at;
		for (int c = 0; c < g_channels; ++c) {
			const u8 *p = frame + c * g_frame_bytes;
			int filter = p[0] >> 4, shift = p[0] & 15;
			int a = filter < 5 ? c0[filter] : 0;
			int b = filter < 5 ? c1[filter] : 0;

			for (int i = 0; i < g_samples; ++i) {
				int nibble = i & 1 ? p[1 + i / 2] >> 4 :
						     p[1 + i / 2] & 15;
				int s = ((s16)(nibble << 12) >> shift) +
					((a * g_h1[c] + b * g_h2[c]) >> 6);

				g_h2[c] = g_h1[c];
				g_h1[c] = s;
				out[(n + i) * g_channels + c] = (s16)s;
			}
		}
		n += g_samples;
	}
	return n;
}

/* the buffers the DSP has played filled again, in the order they play */
static void refill(void)
{
	u64 from = svcGetSystemTick();
	int done = 0;
	u32 ms;

	for (int i = 0; i < BUFFERS; ++i)
		done += g_wave[i].status == NDSP_WBUF_DONE ||
			g_wave[i].status == NDSP_WBUF_FREE;
	if (g_file && g_primed && done == BUFFERS)
		__atomic_add_fetch(&g_gaps, 1, __ATOMIC_RELAXED);
	for (int i = 0; g_file && i < BUFFERS; ++i) {
		ndspWaveBuf *w = &g_wave[i];
		s16 *pcm = g_pcm + i * BUFFER_SAMPLES * MAX_CHANNELS;

		if (w->status != NDSP_WBUF_DONE && w->status != NDSP_WBUF_FREE)
			continue;
		w->nsamples = decode(pcm);
		if (!w->nsamples) {
			stop_file();
			return;
		}
		w->data_vaddr = pcm;
		DSP_FlushDataCache(pcm, w->nsamples * g_channels * 2);
		ndspChnWaveBufAdd(CHANNEL, w);
		g_primed = 1;
	}
	ms = (u32)((svcGetSystemTick() - from) / (SYSCLOCK_ARM11 / 1000));
	if (ms > __atomic_load_n(&g_slowest, __ATOMIC_RELAXED))
		__atomic_store_n(&g_slowest, ms, __ATOMIC_RELAXED);
}

void audio_gaps(u32 *gaps, u32 *slowest_ms)
{
	*gaps = __atomic_exchange_n(&g_gaps, 0, __ATOMIC_RELAXED);
	*slowest_ms = __atomic_exchange_n(&g_slowest, 0, __ATOMIC_RELAXED);
}

static void run(void *arg)
{
	(void)arg;
	while (!__atomic_load_n(&g_quit, __ATOMIC_ACQUIRE)) {
		int wanted;

		LightLock_Lock(&g_lock);
		wanted = g_wanted;
		LightLock_Unlock(&g_lock);
		if (wanted != g_playing) {
			g_playing = wanted;
			start_file(wanted);
		}
		refill();
		svcSleepThread(10 * 1000 * 1000);
	}
}

int audio_open(const char *dir)
{
	s32 prio = 0x30;

	if (g_open)
		return 1;
	if (R_FAILED(ndspInit()))
		return 0;
	snprintf(g_dir, sizeof(g_dir), "%s", dir);
	g_pcm = linearAlloc(BUFFERS * BUFFER_SAMPLES * MAX_CHANNELS *
			    sizeof(s16));
	if (!g_pcm) {
		ndspExit();
		return 0;
	}
	memset(g_wave, 0, sizeof(g_wave));
	ndspSetOutputMode(NDSP_OUTPUT_STEREO);
	LightLock_Init(&g_lock);
	__atomic_store_n(&g_quit, 0, __ATOMIC_RELEASE);
	svcGetThreadPriority(&prio, CUR_THREAD_HANDLE);
	/*
	 * the music's decoding above everything else of ours: it is light,
	 * and the readers' work would starve it into silence
	 */
	g_thread = threadCreate(run, NULL, 16 * 1024, prio - 2, -2, false);
	if (!g_thread) {
		linearFree(g_pcm);
		ndspExit();
		return 0;
	}
	LightEvent_Init(&g_ask_event, RESET_ONESHOT);
	/* the New 3DS's third core when there is one, else ours */
	g_loader = threadCreate(load, NULL, 32 * 1024, prio + 1, 2, false);
	if (!g_loader)
		g_loader = threadCreate(load, NULL, 32 * 1024, prio + 1, -2,
					false);
	g_open = 1;
	return 1;
}

void audio_music(int number)
{
	if (!g_open)
		return;
	LightLock_Lock(&g_lock);
	g_wanted = number;
	LightLock_Unlock(&g_lock);
}

/*
 * The effects: a file's head (host/sewave.h) gives its codec at +0x0C
 * (0 ADPCM, 1 16-bit PCM), length at +0x14 (ADPCM frames a channel, or
 * PCM frames), rate as the words at +0x1C and +0x20 added, data at
 * +0x24, channels at +0x2A and samples an ADPCM frame at +0x2C (16 when
 * 0). Each is decoded whole the first time, kept in EFFECTS slots (the
 * least lately played let go), and played on the DSP's channels from
 * FIRST_EFFECT on in turn.
 */
#define EFFECTS 16
#define EFFECT_CHANNELS 4
#define FIRST_EFFECT 1
#define EFFECT_VOLUME 0.8f
static float g_effect_volume = EFFECT_VOLUME;
#define EFFECT_MOST (4u << 20) /* bytes of samples */

static struct effect {
	int number;
	s16 *pcm;
	u32 frames, rate, used;
	int channels;
} g_effect[EFFECTS];
static ndspWaveBuf g_effect_wave[EFFECT_CHANNELS];
static u32 g_effect_tick;
static int g_next_channel;

/*
 * The effects asked for, waiting for the loader: a hit asks for several
 * at once, and reading one from the card takes long enough to be seen
 * if the game's thread did it. The loader runs below the game's
 * priority on its core, in the time the game waits for the screen.
 */
#define ASKED 16
static int g_asked[ASKED];
static u32 g_asked_in, g_asked_out;

static int decode_effect(struct effect *e, const u8 *d, size_t size)
{
	static const int c0[5] = { 0, 60, 115, 98, 122 };
	static const int c1[5] = { 0, 0, -52, -55, -60 };
	u32 codec, length, off, frames, need;
	int ch, spf, h1[2] = { 0 }, h2[2] = { 0 };
	const u8 *p;

	if (size < 0x30 || memcmp(d, "SeWave", 6))
		return 0;
	codec = rd32(d + 0x0C);
	length = rd32(d + 0x14);
	off = rd32(d + 0x24);
	e->rate = (rd32(d + 0x1C) + rd32(d + 0x20)) & 0x7FFFFFFF;
	ch = d[0x2A];
	spf = d[0x2C] ? d[0x2C] : 16;
	if (codec > 1 || ch < 1 || ch > 2 || !e->rate || off > size)
		return 0;
	frames = codec == 1 ? length : length * spf;
	need = codec == 1 ? frames * ch * 2 : length * ch * (1 + spf / 2);
	if (need > size - off || frames * ch * 2 > EFFECT_MOST)
		return 0;
	e->pcm = linearAlloc(frames * ch * sizeof(s16));
	if (!e->pcm)
		return 0;
	p = d + off;
	if (codec == 1) {
		memcpy(e->pcm, p, frames * ch * 2);
	} else {
		for (u32 f = 0; f < length; ++f)
			for (int c = 0; c < ch; ++c, p += 1 + spf / 2) {
				int filter = p[0] >> 4, shift = p[0] & 15;
				int a = filter < 5 ? c0[filter] : 0;
				int b = filter < 5 ? c1[filter] : 0;

				for (int i = 0; i < spf; ++i) {
					int nib = i & 1 ? p[1 + i / 2] >> 4 :
							  p[1 + i / 2] & 15;
					int s = ((s16)(nib << 12) >> shift) +
						((a * h1[c] + b * h2[c]) >> 6);

					h2[c] = h1[c];
					h1[c] = s;
					e->pcm[(f * spf + i) * ch + c] = (s16)s;
				}
			}
	}
	DSP_FlushDataCache(e->pcm, frames * ch * sizeof(s16));
	e->frames = frames;
	e->channels = ch;
	return 1;
}

/*
 * effect number decoded, kept or read now; NULL when it cannot be, with
 * why in *why
 */
static struct effect *effect_of(int number, int *why)
{
	struct effect *old = &g_effect[0];
	char path[160];
	FILE *f;
	long size;
	u8 *d;

	for (int i = 0; i < EFFECTS; ++i) {
		if (g_effect[i].pcm && g_effect[i].number == number) {
			g_effect[i].used = ++g_effect_tick;
			return &g_effect[i];
		}
		if (g_effect[i].used < old->used)
			old = &g_effect[i];
	}
	snprintf(path, sizeof(path), "%s/se/%d.spw", g_dir, number);
	io_lock();
	f = fopen(path, "rb");
	*why = AUDIO_NO_FILE;
	if (!f) {
		io_unlock();
		return NULL;
	}
	*why = AUDIO_UNREADABLE;
	fseek(f, 0, SEEK_END);
	size = ftell(f);
	fseek(f, 0, SEEK_SET);
	d = size > 0 ? malloc(size) : NULL;
	if (!d || fread(d, 1, size, f) != (size_t)size) {
		free(d);
		fclose(f);
		io_unlock();
		return NULL;
	}
	fclose(f);
	io_unlock();
	/* the one let go may still play: its channel stopped first */
	for (int c = 0; c < EFFECT_CHANNELS; ++c)
		if (old->pcm && g_effect_wave[c].data_vaddr == old->pcm)
			ndspChnWaveBufClear(FIRST_EFFECT + c);
	if (old->pcm)
		linearFree(old->pcm);
	memset(old, 0, sizeof(*old));
	if (!decode_effect(old, d, (size_t)size)) {
		free(d);
		if (old->pcm)
			linearFree(old->pcm);
		memset(old, 0, sizeof(*old));
		return NULL;
	}
	free(d);
	old->number = number;
	old->used = ++g_effect_tick;
	return old;
}

void audio_volume(float music, float effects)
{
	float mix[12] = { 0 };

	g_music_volume = music * VOLUME;
	g_effect_volume = effects * EFFECT_VOLUME;
	mix[0] = mix[1] = g_music_volume;
	if (g_open)
		ndspChnSetMix(CHANNEL, mix);
}

static void play_effect(int number);

int audio_effects_queued(void)
{
	return g_loader != NULL;
}

int audio_effect(int number)
{
	if (!g_open)
		return AUDIO_OFF;
	if (g_effect_volume <= 0.0f)
		return 0;
	if (!g_loader) {
		play_effect(number);
		return 0;
	}
	LightLock_Lock(&g_lock);
	/* a full queue drops this one: the hit's other sounds still play */
	if (g_asked_in - g_asked_out < ASKED)
		g_asked[g_asked_in++ % ASKED] = number;
	LightLock_Unlock(&g_lock);
	LightEvent_Signal(&g_ask_event);
	return 0;
}

/* the loader's: an effect read, decoded and played */
static void play_effect(int number)
{
	struct effect *e;
	int c, why = 0;
	float mix[12] = { g_effect_volume, g_effect_volume };

	e = effect_of(number, &why);
	if (!e)
		return;
	c = g_next_channel;
	g_next_channel = (g_next_channel + 1) % EFFECT_CHANNELS;
	ndspChnWaveBufClear(FIRST_EFFECT + c);
	ndspChnReset(FIRST_EFFECT + c);
	ndspChnSetInterp(FIRST_EFFECT + c, NDSP_INTERP_LINEAR);
	ndspChnSetRate(FIRST_EFFECT + c, (float)e->rate);
	ndspChnSetFormat(FIRST_EFFECT + c, e->channels == 2 ?
						   NDSP_FORMAT_STEREO_PCM16 :
						   NDSP_FORMAT_MONO_PCM16);
	ndspChnSetMix(FIRST_EFFECT + c, mix);
	memset(&g_effect_wave[c], 0, sizeof(g_effect_wave[c]));
	g_effect_wave[c].data_vaddr = e->pcm;
	g_effect_wave[c].nsamples = e->frames;
	ndspChnWaveBufAdd(FIRST_EFFECT + c, &g_effect_wave[c]);
}

static void load(void *arg)
{
	(void)arg;
	while (!__atomic_load_n(&g_quit, __ATOMIC_ACQUIRE)) {
		int number = 0, have;

		LightEvent_Wait(&g_ask_event);
		do {
			LightLock_Lock(&g_lock);
			have = g_asked_out != g_asked_in;
			if (have)
				number = g_asked[g_asked_out++ % ASKED];
			LightLock_Unlock(&g_lock);
			if (have)
				play_effect(number);
		} while (have);
	}
}

void audio_close(void)
{
	if (!g_open)
		return;
	__atomic_store_n(&g_quit, 1, __ATOMIC_RELEASE);
	threadJoin(g_thread, U64_MAX);
	threadFree(g_thread);
	if (g_loader) {
		LightEvent_Signal(&g_ask_event);
		threadJoin(g_loader, U64_MAX);
		threadFree(g_loader);
		g_loader = NULL;
	}
	stop_file();
	ndspExit();
	linearFree(g_pcm);
	g_open = 0;
}
