/*
 * dsound.c's float mixer: the resampler and the output limiter.
 * Header-only, so tests can include it.
 *
 * The resampler is a windowed sinc. Each output frame is a weighted sum of
 * the source frames around the play cursor. Its cutoff sits a little below
 * the lower of the two rates' Nyquist frequencies, so a 22,050 Hz effect
 * played at 48 kHz gets no images above 11 kHz.
 *
 * Frames ahead of the cursor are read from the buffer. Frames behind it
 * come from a short history the mixer keeps as the cursor passes them. The
 * game refills a streaming buffer right behind the cursor, so those frames
 * may already hold newer sound.
 */
#pragma once

#include <math.h>
#include <stdint.h>
#include <string.h>

/* Zero crossings each side of the kernel: 16 taps at full cutoff. */
#define DSP_HALF 8
/* Kernel table points per zero crossing. */
#define DSP_RES 256
/* The cutoff as a share of the lower Nyquist frequency. */
#define DSP_CUT 0.9f
/* The lowest cutoff; steps above 2 source frames an output frame alias. */
#define DSP_CUT_MIN (DSP_CUT * 0.5f)
/* Taps each side at the lowest cutoff: ceil(DSP_HALF / DSP_CUT_MIN). */
#define DSP_REACH 18
/* History frames kept: a power of two above DSP_REACH. */
#define DSP_HIST 32
/* Taps each side at the full cutoff: ceil(DSP_HALF / DSP_CUT). */
#define DSP_NEAR 9
/* The Kaiser window's beta. */
#define DSP_BETA 7.0
/* Phases of the full cutoff's table. */
#define DSP_PHASES 256

/* The kernel from 0 to DSP_HALF crossings, and a zero past its end. */
static float dsp_kernel[DSP_HALF * DSP_RES + 2];
/*
 * The weights at the full cutoff, for a cursor between frames: row p is
 * p / DSP_PHASES of the way. Each row sums to 1. Most voices play at or
 * below the output's rate and use this.
 */
static float dsp_rows[DSP_PHASES + 1][2 * DSP_NEAR];

static double dsp_i0(double x)
{
	double sum = 1.0, term = 1.0;

	for (int k = 1; k < 32; ++k) {
		term *= (x / (2.0 * k)) * (x / (2.0 * k));
		sum += term;
	}
	return sum;
}

static void dsp_init_kernel(void)
{
	const double pi = 3.14159265358979323846;

	for (int i = 0; i <= DSP_HALF * DSP_RES; ++i) {
		double x = (double)i / DSP_RES, r = x / DSP_HALF;
		double s = i ? sin(pi * x) / (pi * x) : 1.0;
		double w =
			dsp_i0(DSP_BETA * sqrt(1.0 - r * r)) / dsp_i0(DSP_BETA);

		dsp_kernel[i] = (float)(s * w);
	}
	dsp_kernel[DSP_HALF * DSP_RES + 1] = 0.0f;
}

static inline float dsp_tap(float x)
{
	x = fabsf(x) * DSP_RES;
	if (x >= DSP_HALF * DSP_RES)
		return 0.0f;
	int i = (int)x;
	float f = x - (float)i;

	return dsp_kernel[i] + f * (dsp_kernel[i + 1] - dsp_kernel[i]);
}

static void dsp_init(void)
{
	dsp_init_kernel();
	for (int p = 0; p <= DSP_PHASES; ++p) {
		float t = (float)p / DSP_PHASES, sum = 0.0f;

		for (int j = 0; j < 2 * DSP_NEAR; ++j) {
			float x = (float)(j - DSP_NEAR + 1) - t;

			dsp_rows[p][j] = dsp_tap(DSP_CUT * x);
			sum += dsp_rows[p][j];
		}
		for (int j = 0; j < 2 * DSP_NEAR; ++j)
			dsp_rows[p][j] /= sum;
	}
}

/*
 * The cutoff for a cursor step (source frames an output frame, 32.32). At
 * the output's own rate it is 1, and the frames pass through as they are.
 */
static inline float dsp_cutoff(uint64_t step)
{
	if (step == 1ull << 32)
		return 1.0f;
	float c = step > (1ull << 32) ?
			  DSP_CUT * (float)(1ull << 32) / (float)step :
			  DSP_CUT;

	return c < DSP_CUT_MIN ? DSP_CUT_MIN : c;
}

/* A buffer's samples: little-endian PCM, 8 or 16 bits, 1 or 2 channels. */
struct DspSrc {
	const uint8_t *mem;
	uint32_t nframes, block, chans, bits;
	int looping;
};

/* The frames the cursor has passed. The newest is s[][at - 1]. */
struct DspHist {
	float s[2][DSP_HIST];
	uint32_t at;
};

/*
 * Frame i of the buffer. Past the end a looping buffer wraps and a one-shot
 * is silent.
 */
static inline void dsp_read(const struct DspSrc *s, uint32_t i, float *l,
			    float *r)
{
	if (i >= s->nframes) {
		if (!s->looping) {
			*l = *r = 0.0f;
			return;
		}
		i %= s->nframes;
	}
	const uint8_t *p = s->mem + (size_t)i * s->block;

	if (s->bits == 8) {
		*l = ((float)p[0] - 128.0f) / 128.0f;
		*r = s->chans > 1 ? ((float)p[1] - 128.0f) / 128.0f : *l;
	} else {
		*l = (float)(int16_t)(p[0] | p[1] << 8) / 32768.0f;
		*r = s->chans > 1 ?
			     (float)(int16_t)(p[2] | p[3] << 8) / 32768.0f :
			     *l;
	}
}

/*
 * The cursor moves from pos to pos + step: the frames it passes go into
 * the history. Call before the cursor wraps.
 */
static inline void dsp_pass(const struct DspSrc *s, struct DspHist *h,
			    uint64_t pos, uint64_t step)
{
	uint32_t from = (uint32_t)(pos >> 32);
	uint32_t to = (uint32_t)((pos + step) >> 32);

	if (to - from > DSP_HIST)
		from = to - DSP_HIST;
	for (uint32_t i = from; i != to; ++i) {
		uint32_t k = h->at++ & (DSP_HIST - 1);

		dsp_read(s, i, &h->s[0][k], &h->s[1][k]);
	}
}

/* The output frame at pos, with cutoff c from dsp_cutoff. */
static inline void dsp_frame(const struct DspSrc *s, const struct DspHist *h,
			     uint64_t pos, float c, float *l, float *r)
{
	uint32_t fr = (uint32_t)(pos >> 32);
	float w[2 * DSP_REACH], sum = 1.0f, al = 0.0f, ar = 0.0f;
	int reach;

	if (c >= 1.0f && !(uint32_t)pos) {
		dsp_read(s, fr, l, r);
		return;
	}
	/* Tap j is the frame fr + j - reach + 1. */
	if (c >= DSP_CUT) {
		uint32_t q = (uint32_t)pos >> (32 - 8 - 16);
		const float *a = dsp_rows[q >> 16],
			    *b = dsp_rows[(q >> 16) + 1];
		float f = (float)(q & 0xffff) / 65536.0f;

		reach = DSP_NEAR;
		for (int j = 0; j < 2 * DSP_NEAR; ++j)
			w[j] = a[j] + f * (b[j] - a[j]);
	} else {
		float t = (float)(uint32_t)pos / 4294967296.0f;

		reach = (int)ceilf(DSP_HALF / c);
		if (reach > DSP_REACH)
			reach = DSP_REACH;
		sum = 0.0f;
		for (int j = 0; j < 2 * reach; ++j) {
			w[j] = dsp_tap(c * ((float)(j - reach + 1) - t));
			sum += w[j];
		}
	}
	for (int j = 0; j < reach - 1; ++j) {
		uint32_t k = (h->at - (uint32_t)(reach - 1 - j)) &
			     (DSP_HIST - 1);

		al += w[j] * h->s[0][k];
		ar += w[j] * h->s[1][k];
	}
	const float *wf = w + reach - 1;
	int n = reach + 1;

	if (s->bits == 16 && fr + (uint32_t)n <= s->nframes) {
		const uint8_t *p = s->mem + (size_t)fr * s->block;

		for (int j = 0; j < n; ++j, p += s->block) {
			float sl = (float)(int16_t)(p[0] | p[1] << 8);
			float sr = s->chans > 1 ?
					   (float)(int16_t)(p[2] | p[3] << 8) :
					   sl;

			al += wf[j] * sl * (1.0f / 32768.0f);
			ar += wf[j] * sr * (1.0f / 32768.0f);
		}
	} else {
		for (int j = 0; j < n; ++j) {
			float sl, sr;

			dsp_read(s, fr + (uint32_t)j, &sl, &sr);
			al += wf[j] * sl;
			ar += wf[j] * sr;
		}
	}
	/* The kernel's sum is a little off 1 between table points. */
	*l = al / sum;
	*r = ar / sum;
}

/*
 * The output limiter. Peaks over the threshold pull the gain down at once.
 * The gain then comes back over the release time. Busy fights stack many
 * effects, and this keeps them from clipping.
 */
struct DspLimit {
	float gain, thresh, release;
};

static void dsp_limit_init(struct DspLimit *lim, uint32_t rate)
{
	lim->gain = 1.0f;
	lim->thresh = 0.891f; /* -1 dBFS */
	lim->release = 1.0f - expf(-1.0f / (0.15f * (float)rate));
}

/*
 * Limits interleaved audio of ch channels in place. Returns the frames it
 * turned down.
 */
static int dsp_limit(struct DspLimit *lim, float *out, int frames, int ch)
{
	int limited = 0;

	for (int f = 0; f < frames; ++f) {
		float *o = out + f * ch, peak = 0.0f;

		for (int c = 0; c < ch; ++c)
			if (fabsf(o[c]) > peak)
				peak = fabsf(o[c]);
		float target = peak > lim->thresh ? lim->thresh / peak : 1.0f;

		if (target < lim->gain)
			lim->gain = target;
		else
			lim->gain += (target - lim->gain) * lim->release;
		if (lim->gain < 0.999f)
			limited++;
		for (int c = 0; c < ch; ++c)
			o[c] *= lim->gain;
	}
	return limited;
}

/*
 * Night mode: a compressor on the whole mix. Over the threshold the level
 * rises a quarter as fast as the input's, and a make-up gain brings quiet
 * sound up. Its level is an RMS one (10 ms attack, 300 ms release), so it
 * follows loudness, not single peaks; the limiter after it takes those.
 */
struct DspComp {
	float env, attack, release;
	float thresh_db, ratio, makeup_db;
};

static void dsp_comp_init(struct DspComp *c, uint32_t rate)
{
	c->env = 0.0f;
	c->attack = 1.0f - expf(-1.0f / (0.01f * (float)rate));
	c->release = 1.0f - expf(-1.0f / (0.3f * (float)rate));
	c->thresh_db = -30.0f;
	c->ratio = 4.0f;
	c->makeup_db = 12.0f;
}

/* The gain, as a factor, for a mean square level ms. */
static float dsp_comp_gain(const struct DspComp *c, float ms)
{
	float db = 10.0f * log10f(ms + 1e-12f), over = db - c->thresh_db;
	float cut = over > 0.0f ? over * (1.0f - 1.0f / c->ratio) : 0.0f;

	return powf(10.0f, (c->makeup_db - cut) / 20.0f);
}

/*
 * Compresses interleaved audio of ch channels in place. The gain is worked
 * out every 16 frames, which is plenty for an RMS level.
 */
static void dsp_comp(struct DspComp *c, float *out, int frames, int ch)
{
	float g = dsp_comp_gain(c, c->env);

	for (int f = 0; f < frames; ++f) {
		float *o = out + f * ch, ms = 0.0f;

		for (int k = 0; k < ch; ++k)
			ms += o[k] * o[k];
		ms /= (float)ch;
		c->env +=
			(ms - c->env) * (ms > c->env ? c->attack : c->release);
		if (!(f & 15))
			g = dsp_comp_gain(c, c->env);
		for (int k = 0; k < ch; ++k)
			o[k] *= g;
	}
}

/*
 * The reverb: an 8-line feedback delay network. The input passes a
 * pre-delay and four allpass diffusers, then feeds every line. The lines
 * mix through a Householder matrix, lose high frequencies in a one-pole
 * low-pass, and decay at a rate set by the reverb time. Even lines make the
 * left output and odd lines the right, so the two sides differ. Surround
 * speakers get another sign pattern of the same lines.
 */
#define DSP_REV_LINES 8
/* Samples a line holds: a power of two over the longest line at 48 kHz. */
#define DSP_REV_MAX 8192
#define DSP_REV_AP 4
#define DSP_REV_AP_MAX 1024
#define DSP_REV_PRE_MAX 4096

struct DspReverb {
	float line[DSP_REV_LINES][DSP_REV_MAX];
	float ap[DSP_REV_AP][DSP_REV_AP_MAX];
	float pre[DSP_REV_PRE_MAX];
	uint32_t len[DSP_REV_LINES], ap_len[DSP_REV_AP], pre_len, at;
	float lp[DSP_REV_LINES], gain[DSP_REV_LINES];
	/* Damping: the low-pass's pole, 0 for none. */
	float damp;
	/* The wet level, eased toward its target so changes do not click. */
	float wet, wet_target, ease;
	uint32_t rate;
	/* Frames of silent input; the network stops once it has died out. */
	uint32_t quiet;
	/* The network is stopped and its lines cleared. */
	int idle;
};

static void dsp_reverb_init(struct DspReverb *rv, uint32_t rate)
{
	/* Mutually prime lengths in ms, so the echoes do not line up. */
	static const float LINE_MS[DSP_REV_LINES] = { 29.7f, 37.1f, 41.1f,
						      43.7f, 53.3f, 59.9f,
						      67.1f, 73.9f };
	static const float AP_MS[DSP_REV_AP] = { 4.77f, 3.59f, 12.7f, 9.31f };

	memset(rv, 0, sizeof(*rv));
	rv->rate = rate;
	for (int i = 0; i < DSP_REV_LINES; ++i)
		rv->len[i] = (uint32_t)(LINE_MS[i] * (float)rate / 1000.0f);
	for (int i = 0; i < DSP_REV_AP; ++i)
		rv->ap_len[i] = (uint32_t)(AP_MS[i] * (float)rate / 1000.0f);
	rv->pre_len = 1;
	rv->ease = 1.0f - expf(-1.0f / (0.5f * (float)rate));
}

/*
 * The room: reverb time in seconds (to -60 dB), damping 0 to 1 (how much
 * faster the highs die), pre-delay in ms and the wet level.
 */
static void dsp_reverb_set(struct DspReverb *rv, float rt60, float damp,
			   float pre_ms, float wet)
{
	if (rt60 < 0.1f)
		rt60 = 0.1f;
	for (int i = 0; i < DSP_REV_LINES; ++i)
		rv->gain[i] = powf(10.0f, -3.0f * (float)rv->len[i] /
						  (rt60 * (float)rv->rate));
	rv->damp = damp < 0.0f ? 0.0f : damp > 0.95f ? 0.95f : damp;
	uint32_t pre = (uint32_t)(pre_ms * (float)rv->rate / 1000.0f);

	rv->pre_len = pre < 1		     ? 1 :
		      pre >= DSP_REV_PRE_MAX ? DSP_REV_PRE_MAX - 1 :
					       pre;
	rv->wet_target = wet < 0.0f ? 0.0f : wet;
}

/*
 * Runs the reverb on mono input in[] and adds its output to out[], which
 * interleaves ch channels: left and right to channels 0 and 1, and the rear
 * pair to channels rear and rear + 1 when rear is over 0. The network stops,
 * cleared, once the input has been silent for 8 seconds or the wet level has
 * eased to 0 with no input.
 */
static void dsp_reverb_run(struct DspReverb *rv, const float *in, float *out,
			   int frames, int ch, int rear)
{
	int loud = 0;

	for (int f = 0; f < frames && !loud; ++f)
		loud = in[f] != 0.0f;
	if (loud)
		rv->quiet = 0;
	else if (rv->quiet < 8 * rv->rate)
		rv->quiet += (uint32_t)frames;
	if (!loud && (rv->quiet >= 8 * rv->rate ||
		      (rv->wet < 1e-4f && rv->wet_target == 0.0f))) {
		if (!rv->idle) {
			memset(rv->line, 0, sizeof(rv->line));
			memset(rv->ap, 0, sizeof(rv->ap));
			memset(rv->pre, 0, sizeof(rv->pre));
			memset(rv->lp, 0, sizeof(rv->lp));
			rv->idle = 1;
		}
		return;
	}
	rv->idle = 0;

	const float mix = 2.0f / DSP_REV_LINES;
	/* Four speakers share what two would play. */
	const float scale = rear > 0 ? 0.25f : 0.35f;

	for (int f = 0; f < frames; ++f) {
		uint32_t at = rv->at;
		/* A tiny offset keeps the decaying tail out of denormals. */
		float x = in[f] + 1e-18f, y[DSP_REV_LINES], sum = 0.0f;

		rv->pre[at & (DSP_REV_PRE_MAX - 1)] = x;
		x = rv->pre[(at - rv->pre_len) & (DSP_REV_PRE_MAX - 1)];
		for (int i = 0; i < DSP_REV_AP; ++i) {
			float *b = rv->ap[i];
			float d =
				b[(at - rv->ap_len[i]) & (DSP_REV_AP_MAX - 1)];
			float v = x + 0.6f * d;

			b[at & (DSP_REV_AP_MAX - 1)] = v;
			x = d - 0.6f * v;
		}
		for (int i = 0; i < DSP_REV_LINES; ++i) {
			float d = rv->line[i][(at - rv->len[i]) &
					      (DSP_REV_MAX - 1)];

			rv->lp[i] = d + rv->damp * (rv->lp[i] - d);
			y[i] = rv->lp[i] * rv->gain[i];
			sum += y[i];
		}
		sum *= mix;
		float o[4] = { 0.0f, 0.0f, 0.0f, 0.0f };

		for (int i = 0; i < DSP_REV_LINES; ++i) {
			rv->line[i][at & (DSP_REV_MAX - 1)] =
				y[i] - sum + (i & 2 ? -x : x);
			o[i & 1] += i & 4 ? -y[i] : y[i];
			o[2 + (i & 1)] += (i ^ (i >> 1)) & 2 ? -y[i] : y[i];
		}
		rv->wet += (rv->wet_target - rv->wet) * rv->ease;

		float g = scale * rv->wet, *dst = out + f * ch;

		dst[0] += o[0] * g;
		dst[1] += o[1] * g;
		if (rear > 0) {
			dst[rear] += o[2] * g;
			dst[rear + 1] += o[3] * g;
		}
		rv->at = at + 1;
	}
}

/*
 * The spatial panner, one per positional sound. It replaces the game's
 * pan, which only knows left from right and is silent on the far side at
 * full pan. Mono in. It has three outputs:
 *
 * - Stereo: as in the game, the ear facing the sound stays at full gain.
 *   The far ear falls to -7 dB at full side, hears it up to 0.65 ms later
 *   and duller (head shadow), and both ears hear a sound behind duller.
 * - Headphones: measured head responses (dsound_hrtf.h) and the delay
 *   between the ears, which place a sound in front, behind, above or below.
 * - Speakers: 5.1 or 7.1, each speaker's share from the sound's direction,
 *   between the two speakers either side of it.
 *
 * In all three a far sound is duller, as air takes the highs first.
 */
#include "dsound_hrtf.h"

#define DSP_ITD_MAX 64
#define DSP_OUT_MAX 8

enum { DSP_STEREO, DSP_HEADPHONES, DSP_SPEAKERS };

/* The output's layout, set once by dsp_layout. */
static struct {
	int mode, ch;
	/* Speakers: each channel's direction in degrees, right of ahead. */
	float az[DSP_OUT_MAX];
	int on[DSP_OUT_MAX];
	/* Headphones: the head responses at the output's rate. */
	float ir[DSP_HRTF_ELEVS][DSP_HRTF_AZS][2][DSP_HRTF_TAPS];
	float delay_scale;
} g_dsp_out = { DSP_STEREO, 2 };

struct DspSpatial {
	/* Targets, from dsp_spatial_aim. */
	float gain[DSP_OUT_MAX], pole, delay[2];
	/* Current values, eased toward the targets each frame. */
	float cgain[DSP_OUT_MAX], cpole, cdelay[2];
	float lp[2];
	float hist[DSP_ITD_MAX];
	/* Headphones: the responses, and each ear's delayed input. */
	float ir[2][DSP_HRTF_TAPS], cir[2][DSP_HRTF_TAPS];
	float ear[2][DSP_HRTF_TAPS];
	/* Stereo: each ear's own low-pass (head shadow, behind). */
	float epole[2], cepole[2];
	uint32_t at;
	int primed;
};

/*
 * Sets the output: DSP_STEREO or DSP_HEADPHONES with 2 channels, or
 * DSP_SPEAKERS with SDL's 6 (5.1) or 8 (7.1) channel order. Returns the
 * first rear channel for the reverb, 0 for none.
 */
static int dsp_layout(int mode, int ch, uint32_t rate)
{
	/* FL FR FC LFE BL BR (SL SR); the LFE gets nothing. */
	static const float AZ6[6] = { -30, 30, 0, 0, -110, 110 };
	static const float AZ8[8] = { -30, 30, 0, 0, -150, 150, -90, 90 };

	memset(&g_dsp_out, 0, sizeof(g_dsp_out));
	g_dsp_out.mode = mode;
	g_dsp_out.ch = mode == DSP_SPEAKERS ? ch : 2;
	if (mode == DSP_SPEAKERS) {
		for (int c = 0; c < ch; ++c) {
			g_dsp_out.az[c] = ch == 8 ? AZ8[c] : AZ6[c];
			g_dsp_out.on[c] = c != 3;
		}
		return ch == 8 ? 6 : 4;
	}
	if (mode == DSP_HEADPHONES) {
		/* The 48 kHz responses, read at this rate. */
		float k = (float)DSP_HRTF_RATE / (float)rate;

		g_dsp_out.delay_scale = (float)rate / (16.0f * DSP_HRTF_RATE);
		for (int i = 0; i < DSP_HRTF_ELEVS; ++i)
			for (int j = 0; j < DSP_HRTF_AZS; ++j)
				for (int e = 0; e < 2; ++e)
					for (int t = 0; t < DSP_HRTF_TAPS;
					     ++t) {
						const int16_t *h =
							dsp_hrtf_ir[i][j][e];
						float x = (float)t * k;
						int n = (int)x;
						float a = n < DSP_HRTF_TAPS ?
								  h[n] :
								  0.0f;
						float b =
							n + 1 < DSP_HRTF_TAPS ?
								h[n + 1] :
								0.0f;

						g_dsp_out.ir[i][j][e][t] =
							(a + (x - (float)n) *
								     (b - a)) *
							DSP_HRTF_SCALE * k;
					}
	}
	return 0;
}

/* A one-pole low-pass's pole for hz; 0 passes everything from 18 kHz up. */
static float dsp_pole(float hz, uint32_t rate)
{
	const float pi = 3.14159265f;

	if (hz >= 18000.0f || hz >= 0.45f * (float)rate)
		return 0.0f;
	return expf(-2.0f * pi * hz / (float)rate);
}

/*
 * How far the highs reach at distance d, in the game's units (about a
 * yalm): everything up to 10, then an octave less every 20 more.
 */
static float dsp_air_hz(float d)
{
	float hz = d > 10.0f ? 20000.0f * powf(0.5f, (d - 10.0f) / 20.0f) :
			       20000.0f;

	return hz < 2500.0f ? 2500.0f : hz;
}

static void dsp_aim_stereo(struct DspSpatial *sp, float side, float ahead,
			   float air_hz, uint32_t rate)
{
	float back_hz = ahead < 0.0f ? 20000.0f * powf(0.3f, -ahead) : 20000.0f;

	if (air_hz < back_hz)
		back_hz = air_hz;
	for (int e = 0; e < 2; ++e) {
		/* e 0 left, 1 right; near is how much this ear faces it. */
		float near = e ? side : -side;
		float shadow_hz = near < 0.0f ? 20000.0f * powf(0.15f, -near) :
						20000.0f;

		sp->gain[e] = near < 0.0f ? sqrtf(1.0f + 0.8f * near) : 1.0f;
		sp->epole[e] = dsp_pole(
			shadow_hz < back_hz ? shadow_hz : back_hz, rate);
		sp->delay[e] = near < 0.0f ? -near * 0.00065f * (float)rate :
					     0.0f;
	}
	sp->pole = 0.0f;
}

/* Bilinear between the four measured directions around (az, el). */
static void dsp_aim_head(struct DspSpatial *sp, float az, float el)
{
	float fa = az / (360.0f / DSP_HRTF_AZS);
	float fe = (el - DSP_HRTF_ELEV0) / DSP_HRTF_ELEV_STEP;
	int a0 = (int)floorf(fa), e0 = (int)floorf(fe);
	float ta = fa - (float)a0, te = fe - (float)e0;

	if (e0 < 0) {
		e0 = 0;
		te = 0.0f;
	}
	if (e0 >= DSP_HRTF_ELEVS - 1) {
		e0 = DSP_HRTF_ELEVS - 2;
		te = 1.0f;
	}
	a0 = ((a0 % DSP_HRTF_AZS) + DSP_HRTF_AZS) % DSP_HRTF_AZS;
	int a1 = (a0 + 1) % DSP_HRTF_AZS;
	const float w[4] = { (1 - ta) * (1 - te), ta * (1 - te), (1 - ta) * te,
			     ta * te };
	const int ai[4] = { a0, a1, a0, a1 },
		  ei[4] = { e0, e0, e0 + 1, e0 + 1 };

	for (int e = 0; e < 2; ++e) {
		float d = 0.0f;

		for (int t = 0; t < DSP_HRTF_TAPS; ++t)
			sp->ir[e][t] = 0.0f;
		for (int k = 0; k < 4; ++k) {
			const float *h = g_dsp_out.ir[ei[k]][ai[k]][e];

			for (int t = 0; t < DSP_HRTF_TAPS; ++t)
				sp->ir[e][t] += w[k] * h[t];
			d += w[k] * (float)dsp_hrtf_delay[ei[k]][ai[k]][e];
		}
		sp->delay[e] = d * g_dsp_out.delay_scale;
		sp->gain[e] = 1.0f;
	}
}

/* Constant power between the two speakers either side of az. */
static void dsp_aim_speakers(struct DspSpatial *sp, float az)
{
	int lo = -1, hi = -1;
	float dlo = 1e9f, dhi = 1e9f;

	for (int c = 0; c < g_dsp_out.ch; ++c) {
		sp->gain[c] = 0.0f;
		if (!g_dsp_out.on[c])
			continue;
		/* Degrees clockwise from az to the speaker, 0 to 360. */
		float d = fmodf(g_dsp_out.az[c] - az + 720.0f, 360.0f);

		if (d < dhi) {
			dhi = d;
			hi = c;
		}
		if (360.0f - d < dlo || d == 0.0f) {
			dlo = d == 0.0f ? 0.0f : 360.0f - d;
			lo = c;
		}
	}
	if (lo < 0 || hi < 0)
		return;
	if (lo == hi || dlo + dhi <= 0.0f) {
		sp->gain[lo] = 1.0f;
		return;
	}
	float t = dlo / (dlo + dhi) * 1.5707963f;

	sp->gain[lo] = cosf(t);
	sp->gain[hi] = sinf(t);
}

/*
 * Aims the panner. x is to the listener's right, z ahead, y up, in the
 * game's units. occl, 0 to 1, is how much a wall stands between: at 1 the
 * sound loses everything over about 1.5 kHz and 6 dB.
 */
static void dsp_spatial_aim(struct DspSpatial *sp, float x, float y, float z,
			    float occl, uint32_t rate)
{
	float n = sqrtf(x * x + y * y + z * z);
	float side = n > 1e-6f ? x / n : 0.0f;
	float ahead = n > 1e-6f ? z / n : 1.0f;
	float az = n > 1e-6f ? atan2f(x, z) * 57.29578f : 0.0f;
	float air_hz = dsp_air_hz(n);

	occl = occl < 0.0f ? 0.0f : occl > 1.0f ? 1.0f : occl;
	if (occl > 0.0f) {
		float wall_hz = 20000.0f * powf(0.075f, occl);

		if (wall_hz < air_hz)
			air_hz = wall_hz;
	}

	if (az < 0.0f)
		az += 360.0f;
	switch (g_dsp_out.mode) {
	case DSP_HEADPHONES:
		dsp_aim_head(sp, az,
			     n > 1e-6f ? asinf(y / n) * 57.29578f : 0.0f);
		sp->pole = dsp_pole(air_hz, rate);
		break;
	case DSP_SPEAKERS:
		dsp_aim_speakers(sp, az);
		sp->delay[0] = sp->delay[1] = 0.0f;
		sp->pole = dsp_pole(air_hz, rate);
		break;
	default:
		dsp_aim_stereo(sp, side, ahead, air_hz, rate);
		break;
	}
	for (int c = 0; c < DSP_OUT_MAX; ++c)
		sp->gain[c] *= 1.0f - 0.5f * occl;
	if (!sp->primed) {
		memcpy(sp->cgain, sp->gain, sizeof(sp->gain));
		memcpy(sp->cdelay, sp->delay, sizeof(sp->delay));
		memcpy(sp->cir, sp->ir, sizeof(sp->ir));
		memcpy(sp->cepole, sp->epole, sizeof(sp->epole));
		sp->cpole = sp->pole;
		sp->primed = 1;
	}
}

/* in, read d samples back, between stored samples. */
static inline float dsp_spatial_tap(const struct DspSpatial *sp, float d)
{
	uint32_t i = (uint32_t)d;
	float t = d - (float)i;
	float a = sp->hist[(sp->at - i) & (DSP_ITD_MAX - 1)];
	float b = sp->hist[(sp->at - i - 1) & (DSP_ITD_MAX - 1)];

	return a + t * (b - a);
}

/* Pans one mono frame and adds it to out, g_dsp_out.ch channels. */
static inline void dsp_spatial_frame(struct DspSpatial *sp, float in,
				     float *out)
{
	const float ease = 0.002f;

	sp->hist[sp->at & (DSP_ITD_MAX - 1)] = in;
	if (g_dsp_out.mode == DSP_SPEAKERS) {
		sp->cpole += (sp->pole - sp->cpole) * ease;
		sp->lp[0] = in + sp->cpole * (sp->lp[0] - in);
		for (int c = 0; c < g_dsp_out.ch; ++c) {
			sp->cgain[c] += (sp->gain[c] - sp->cgain[c]) * ease;
			out[c] += sp->lp[0] * sp->cgain[c];
		}
		sp->at++;
		return;
	}
	if (g_dsp_out.mode == DSP_HEADPHONES) {
		uint32_t k = sp->at & (DSP_HRTF_TAPS - 1);

		/* The responses move a step every 32 frames. */
		if (!k)
			for (int e = 0; e < 2; ++e)
				for (int t = 0; t < DSP_HRTF_TAPS; ++t)
					sp->cir[e][t] +=
						(sp->ir[e][t] - sp->cir[e][t]) *
						0.25f;
		sp->cpole += (sp->pole - sp->cpole) * ease;
		for (int e = 0; e < 2; ++e) {
			sp->cdelay[e] += (sp->delay[e] - sp->cdelay[e]) * ease;
			float x = dsp_spatial_tap(sp, sp->cdelay[e]), y = 0.0f;

			sp->lp[e] = x + sp->cpole * (sp->lp[e] - x);
			sp->ear[e][k] = sp->lp[e];
			for (int t = 0; t < DSP_HRTF_TAPS; ++t)
				y += sp->cir[e][t] *
				     sp->ear[e][(k - (uint32_t)t) &
						(DSP_HRTF_TAPS - 1)];
			sp->cgain[e] += (sp->gain[e] - sp->cgain[e]) * ease;
			out[e] += y * sp->cgain[e];
		}
		sp->at++;
		return;
	}
	for (int e = 0; e < 2; ++e) {
		sp->cgain[e] += (sp->gain[e] - sp->cgain[e]) * ease;
		sp->cepole[e] += (sp->epole[e] - sp->cepole[e]) * ease;
		sp->cdelay[e] += (sp->delay[e] - sp->cdelay[e]) * ease;
		float x = dsp_spatial_tap(sp, sp->cdelay[e]);

		sp->lp[e] = x + sp->cepole[e] * (sp->lp[e] - x);
		out[e] += sp->lp[e] * sp->cgain[e];
	}
	sp->at++;
}
