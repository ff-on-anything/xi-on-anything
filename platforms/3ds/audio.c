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
#include <string.h>

#include "audio.h"

#define BUFFERS 4
#define BUFFER_SAMPLES 4096 /* a channel's, a buffer */
#define MAX_SAMPLES 64 /* a frame's */
#define MAX_CHANNELS 2
#define CHANNEL 0
#define VOLUME 0.7f

static char g_dir[128];
static int g_open;
static Thread g_thread;
static int g_quit;
static LightLock g_lock;
static int g_wanted, g_playing;

static ndspWaveBuf g_wave[BUFFERS];
static s16 *g_pcm;

/* the file playing, and where it is */
static FILE *g_file;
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
		float mix[12] = { VOLUME, VOLUME };

		ndspChnSetMix(CHANNEL, mix);
	}
	for (int i = 0; i < BUFFERS; ++i)
		g_wave[i].status = NDSP_WBUF_DONE;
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
		for (int i = 0; g_file && i < BUFFERS; ++i) {
			ndspWaveBuf *w = &g_wave[i];
			s16 *pcm = g_pcm + i * BUFFER_SAMPLES * MAX_CHANNELS;

			if (w->status != NDSP_WBUF_DONE &&
			    w->status != NDSP_WBUF_FREE)
				continue;
			w->nsamples = decode(pcm);
			if (!w->nsamples) {
				stop_file();
				break;
			}
			w->data_vaddr = pcm;
			DSP_FlushDataCache(pcm, w->nsamples * g_channels * 2);
			ndspChnWaveBufAdd(CHANNEL, w);
		}
		svcSleepThread(10 * 1000 * 1000);
	}
}

int audio_open(const char *dir)
{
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
	g_thread = threadCreate(run, NULL, 16 * 1024, 0x30, -2, false);
	if (!g_thread) {
		linearFree(g_pcm);
		ndspExit();
		return 0;
	}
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

void audio_close(void)
{
	if (!g_open)
		return;
	__atomic_store_n(&g_quit, 1, __ATOMIC_RELEASE);
	threadJoin(g_thread, U64_MAX);
	threadFree(g_thread);
	stop_file();
	ndspExit();
	linearFree(g_pcm);
	g_open = 0;
}
