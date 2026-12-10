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

/*
 * The reverb: an 8-line feedback delay network. The input passes a
 * pre-delay and four allpass diffusers, then feeds every line. The lines
 * mix through a Householder matrix, lose high frequencies in a one-pole
 * low-pass, and decay at a rate set by the reverb time. Even lines make the
 * left output and odd lines the right, so the two sides differ.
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
 * Runs the reverb on mono input in[] and adds its stereo output to out[].
 * The network stops, cleared, once the input has been silent for 8 seconds
 * or the wet level has eased to 0 with no input.
 */
static void dsp_reverb_run(struct DspReverb *rv, const float *in, float *out,
			   int frames)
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

	const float scale = 0.35f, mix = 2.0f / DSP_REV_LINES;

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
		float l = 0.0f, r = 0.0f;

		for (int i = 0; i < DSP_REV_LINES; ++i) {
			rv->line[i][at & (DSP_REV_MAX - 1)] =
				y[i] - sum + (i & 2 ? -x : x);
			if (i & 1)
				r += i & 4 ? -y[i] : y[i];
			else
				l += i & 4 ? -y[i] : y[i];
		}
		rv->wet += (rv->wet_target - rv->wet) * rv->ease;
		out[2 * f] += l * scale * rv->wet;
		out[2 * f + 1] += r * scale * rv->wet;
		rv->at = at + 1;
	}
}

/*
 * The spatial panner, one per positional sound. It replaces the game's
 * pan, which only knows left from right and is silent on the far side at
 * full pan. As in the game, the ear facing the sound stays at full gain.
 * The far ear falls to -7 dB at full side, hears it up to 0.65 ms later and
 * duller (head shadow), and both ears hear a sound behind duller. Mono in,
 * stereo out.
 */
#define DSP_ITD_MAX 64

struct DspSpatial {
	/* Targets, from dsp_spatial_aim. */
	float gain[2], pole[2], delay[2];
	/* Current values, eased toward the targets each frame. */
	float cgain[2], cpole[2], cdelay[2];
	float lp[2];
	float hist[DSP_ITD_MAX];
	uint32_t at;
	int primed;
};

/* A one-pole low-pass's pole for hz; 0 passes everything from 18 kHz up. */
static float dsp_pole(float hz, uint32_t rate)
{
	const float pi = 3.14159265f;

	if (hz >= 18000.0f || hz >= 0.45f * (float)rate)
		return 0.0f;
	return expf(-2.0f * pi * hz / (float)rate);
}

/*
 * Aims the panner. x is to the listener's right, z ahead, y up, in any
 * units: only the direction counts.
 */
static void dsp_spatial_aim(struct DspSpatial *sp, float x, float y, float z,
			    uint32_t rate)
{
	float n = sqrtf(x * x + y * y + z * z);
	float side = n > 1e-6f ? x / n : 0.0f;
	float ahead = n > 1e-6f ? z / n : 1.0f;
	float back_hz = ahead < 0.0f ? 20000.0f * powf(0.3f, -ahead) : 20000.0f;

	for (int e = 0; e < 2; ++e) {
		/* e 0 left, 1 right; near is how much this ear faces it. */
		float near = e ? side : -side;
		float shadow_hz = near < 0.0f ? 20000.0f * powf(0.15f, -near) :
						20000.0f;

		sp->gain[e] = near < 0.0f ? sqrtf(1.0f + 0.8f * near) : 1.0f;
		sp->pole[e] = dsp_pole(
			shadow_hz < back_hz ? shadow_hz : back_hz, rate);
		sp->delay[e] = near < 0.0f ? -near * 0.00065f * (float)rate :
					     0.0f;
	}
	if (!sp->primed) {
		memcpy(sp->cgain, sp->gain, sizeof(sp->gain));
		memcpy(sp->cpole, sp->pole, sizeof(sp->pole));
		memcpy(sp->cdelay, sp->delay, sizeof(sp->delay));
		sp->primed = 1;
	}
}

/* Pans one mono frame into l and r. */
static inline void dsp_spatial_frame(struct DspSpatial *sp, float in, float *l,
				     float *r)
{
	const float ease = 0.002f;
	float o[2];

	sp->hist[sp->at & (DSP_ITD_MAX - 1)] = in;
	for (int e = 0; e < 2; ++e) {
		sp->cgain[e] += (sp->gain[e] - sp->cgain[e]) * ease;
		sp->cpole[e] += (sp->pole[e] - sp->cpole[e]) * ease;
		sp->cdelay[e] += (sp->delay[e] - sp->cdelay[e]) * ease;
		float d = sp->cdelay[e];
		uint32_t i = (uint32_t)d;
		float t = d - (float)i;
		float a = sp->hist[(sp->at - i) & (DSP_ITD_MAX - 1)];
		float b = sp->hist[(sp->at - i - 1) & (DSP_ITD_MAX - 1)];
		float x = a + t * (b - a);

		sp->lp[e] = x + sp->cpole[e] * (sp->lp[e] - x);
		o[e] = sp->lp[e] * sp->cgain[e];
	}
	sp->at++;
	*l = o[0];
	*r = o[1];
}
