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

/* Limits interleaved stereo in place. Returns the frames it turned down. */
static int dsp_limit(struct DspLimit *lim, float *out, int frames)
{
	int limited = 0;

	for (int f = 0; f < frames; ++f) {
		float a = fabsf(out[2 * f]), b = fabsf(out[2 * f + 1]);
		float peak = a > b ? a : b;
		float target = peak > lim->thresh ? lim->thresh / peak : 1.0f;

		if (target < lim->gain)
			lim->gain = target;
		else
			lim->gain += (target - lim->gain) * lim->release;
		if (lim->gain < 0.999f)
			limited++;
		out[2 * f] *= lim->gain;
		out[2 * f + 1] *= lim->gain;
	}
	return limited;
}
