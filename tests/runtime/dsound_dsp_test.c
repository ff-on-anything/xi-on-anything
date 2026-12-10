/*
 * runtime/portable/winapi/dsound_dsp.h on this host, without the game.
 *
 *   python3 tools/build_posix.py dsptest [--wav <dir>]
 *
 * Checks the resampler against the linear one it replaced: the level of a
 * tone, and of the images it leaves above the source's Nyquist frequency.
 * Plays a streaming ring whose frames behind the cursor are refilled, as
 * the game does, and checks the output matches one long buffer. Checks the
 * limiter, and times a busy mix. With --wav it writes a sweep through both
 * resamplers to <dir>/sweep_linear.wav and <dir>/sweep_sinc.wav.
 */
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

#include "../../runtime/portable/winapi/dsound_dsp.h"

#define PI 3.14159265358979323846
#define OUT 48000

static int g_fail;

static void check(int ok, const char *what)
{
	printf("%s: %s\n", ok ? "ok  " : "FAIL", what);
	if (!ok)
		g_fail = 1;
}

/* The mixer before dsound_dsp.h: linear between the two nearest frames. */
static float linear(const int16_t *s, uint32_t n, uint64_t pos)
{
	uint32_t fr = (uint32_t)(pos >> 32), nx = fr + 1 < n ? fr + 1 : fr;
	float t = (float)(uint32_t)pos / 4294967296.0f;

	return (s[fr] * (1 - t) + s[nx] * t) / 32768.0f;
}

/* Mono source at rate in, resampled to OUT: out gets n frames. */
static void resample(const int16_t *s, uint32_t frames, uint32_t in, int sinc,
		     float *out, int n)
{
	struct DspSrc src = { (const uint8_t *)s, frames, 2, 1, 16, 0 };
	struct DspHist h;
	uint64_t pos = 0, step = ((uint64_t)in << 32) / OUT;
	float c = dsp_cutoff(step), r;

	memset(&h, 0, sizeof(h));
	for (int f = 0; f < n; ++f) {
		if (sinc) {
			dsp_frame(&src, &h, pos, c, &out[f], &r);
			dsp_pass(&src, &h, pos, step);
		} else {
			out[f] = linear(s, frames, pos);
		}
		pos += step;
	}
}

/* The level of a tone at hz in x, in dB against a full-scale sine. */
static double level(const float *x, int n, double hz)
{
	double re = 0, im = 0, wsum = 0;

	for (int i = 0; i < n; ++i) {
		double w = 0.5 - 0.5 * cos(2 * PI * i / (n - 1));

		re += w * x[i] * cos(2 * PI * hz * i / OUT);
		im -= w * x[i] * sin(2 * PI * hz * i / OUT);
		wsum += w;
	}
	return 20 * log10(2 * sqrt(re * re + im * im) / wsum + 1e-12);
}

static void tones(void)
{
	const uint32_t in = 22050, frames = in;
	int16_t *s = malloc(frames * sizeof(*s));
	int n = 40000;
	float *lin = malloc(n * sizeof(float)),
	      *snc = malloc(n * sizeof(float));
	static const double hz[] = { 1000, 4000, 8000, 9500 };

	printf("22050 Hz tone at 48 kHz: tone dB, image dB (linear | sinc)\n");
	for (size_t k = 0; k < sizeof(hz) / sizeof(*hz); ++k) {
		for (uint32_t i = 0; i < frames; ++i)
			s[i] = (int16_t)(32767 * 0.5 *
					 sin(2 * PI * hz[k] * i / in));
		resample(s, frames, in, 0, lin, n);
		resample(s, frames, in, 1, snc, n);
		/* The skip leaves out the start, where the history is empty. */
		const float *a = lin + 1000, *b = snc + 1000;
		int m = n - 2000;
		double img = in - hz[k];
		double ta = level(a, m, hz[k]), tb = level(b, m, hz[k]);
		double ia = level(a, m, img), ib = level(b, m, img);

		printf("  %5.0f Hz: tone %6.2f | %6.2f   image %5.0f Hz %7.1f | %7.1f\n",
		       hz[k], ta, tb, img, ia, ib);
		if (hz[k] <= 8000) {
			/* The source tone is at half scale: -6.02 dB. */
			check(fabs(tb + 6.02) < 1.0,
			      "sinc keeps the tone's level within 1 dB");
			check(ib < -50.0 && ib < ia - 20.0,
			      "sinc's image is 20 dB under linear's and under -50 dB");
		}
	}
	free(s);
	free(lin);
	free(snc);
}

/*
 * A looping ring the game refills: each time the cursor passes the middle
 * or the end, the half it left holds the stream's next frames. The output
 * must match the same stream played from one long buffer.
 */
static void stream(void)
{
	const uint32_t in = 22050, ring = 2048, total = in * 2;
	int16_t *full = malloc(total * sizeof(*full));
	int16_t buf[2048];
	struct DspSrc src = { (const uint8_t *)buf, ring, 2, 1, 16, 1 };
	struct DspHist h;
	int n = (int)((uint64_t)total * OUT / in) - 2 * ring;
	float *got = malloc(n * sizeof(float)),
	      *want = malloc(n * sizeof(float));
	uint64_t pos = 0, step = ((uint64_t)in << 32) / OUT,
		 end = (uint64_t)ring << 32;
	uint32_t next = ring; /* the next stream frame to write */
	float c = dsp_cutoff(step), r;
	double worst = 0;

	srand(1);
	for (uint32_t i = 0; i < total; ++i)
		full[i] = (int16_t)(rand() % 20000 - 10000);
	memcpy(buf, full, sizeof(buf));
	memset(&h, 0, sizeof(h));
	for (int f = 0; f < n; ++f) {
		uint32_t half = (uint32_t)(pos >> 32) / (ring / 2);

		dsp_frame(&src, &h, pos, c, &got[f], &r);
		dsp_pass(&src, &h, pos, step);
		pos += step;
		if (pos >= end)
			pos -= end;
		if ((uint32_t)(pos >> 32) / (ring / 2) != half) {
			memcpy(buf + half * (ring / 2), full + next,
			       ring / 2 * sizeof(*buf));
			next += ring / 2;
		}
	}
	resample(full, total, in, 1, want, n);
	for (int f = 0; f < n; ++f)
		if (fabs(got[f] - want[f]) > worst)
			worst = fabs(got[f] - want[f]);
	printf("streaming ring against one buffer: worst difference %.2g\n",
	       worst);
	check(worst < 1e-5, "a refilled ring plays as one long buffer");
	free(full);
	free(got);
	free(want);
}

/* At the output's own rate the frames pass through unchanged. */
static void same_rate(void)
{
	int16_t s[256];
	float out[256];

	for (int i = 0; i < 256; ++i)
		s[i] = (int16_t)(rand() % 20000 - 10000);
	resample(s, 256, OUT, 1, out, 256);
	int same = 1;

	for (int i = 0; i < 256; ++i)
		same &= out[i] == s[i] / 32768.0f;
	check(same, "a buffer at the output's rate passes through unchanged");
}

static void limiter(void)
{
	struct DspLimit lim;
	int n = OUT;
	float *x = malloc(2 * n * sizeof(float));
	float peak = 0;

	dsp_limit_init(&lim, OUT);
	for (int i = 0; i < n; ++i) {
		float v = 0;

		for (int k = 1; k <= 4; ++k)
			v += 0.6f * (float)sin(2 * PI * 110 * k * i / OUT + k);
		x[2 * i] = x[2 * i + 1] = v;
	}
	dsp_limit(&lim, x, n);
	for (int i = 0; i < 2 * n; ++i)
		if (fabsf(x[i]) > peak)
			peak = fabsf(x[i]);
	printf("four loud tones: peak %.3f limited\n", peak);
	check(peak <= lim.thresh + 1e-6f, "peaks stay under -1 dBFS");

	dsp_limit_init(&lim, OUT);
	for (int i = 0; i < n; ++i)
		x[2 * i] = x[2 * i + 1] =
			0.5f * (float)sin(2 * PI * 440 * i / OUT);
	check(dsp_limit(&lim, x, n) == 0 &&
		      fabsf(x[2 * 100] - 0.5f * (float)sin(2 * PI * 440 * 100 /
							   OUT)) < 1e-6f,
	      "quiet sound is left alone");
	free(x);
}

/*
 * The time the reverb's impulse response takes to fall 60 dB, by
 * Schroeder's backward integral (from -5 dB to -35 dB, doubled).
 */
static double rt60_of(float rt60, float damp)
{
	static struct DspReverb rv;
	enum { N = OUT * 6, BLOCK = 128 };
	float *in = calloc(N, sizeof(float)),
	      *out = calloc(2 * N, sizeof(float));
	double *e = calloc(N + 1, sizeof(double));
	int t5 = -1, t35 = -1;

	dsp_reverb_init(&rv, OUT);
	dsp_reverb_set(&rv, rt60, damp, 10.0f, 1.0f);
	rv.wet = 1.0f;
	in[0] = 1.0f;
	for (int f = 0; f < N; f += BLOCK)
		dsp_reverb_run(&rv, in + f, out + 2 * f, BLOCK);
	for (int i = N - 1; i >= 0; --i)
		e[i] = e[i + 1] + (double)out[2 * i] * out[2 * i] +
		       (double)out[2 * i + 1] * out[2 * i + 1];
	for (int i = 0; i < N && t35 < 0; ++i) {
		double db = 10 * log10(e[i] / e[0] + 1e-30);

		if (t5 < 0 && db <= -5)
			t5 = i;
		if (db <= -35)
			t35 = i;
	}
	free(in);
	free(out);
	free(e);
	return t5 < 0 || t35 < 0 ? -1 : 2.0 * (t35 - t5) / OUT;
}

static void test_reverb(void)
{
	static struct DspReverb rv;
	enum { N = OUT * 10, BLOCK = 128 };
	float *in = malloc(N * sizeof(float)),
	      *out = calloc(2 * N, sizeof(float));
	double rt1 = rt60_of(1.0f, 0.0f), rt2 = rt60_of(2.0f, 0.0f), peak = 0;
	double ll = 0, rr = 0, lr = 0;

	printf("reverb time asked 1.0 s: %.2f s; asked 2.0 s: %.2f s\n", rt1,
	       rt2);
	check(rt1 > 0.8 && rt1 < 1.25 && rt2 > 1.6 && rt2 < 2.5,
	      "the reverb dies away in about the time asked");

	/* Ten seconds of loud noise into the longest, brightest room. */
	srand(2);
	for (int i = 0; i < N; ++i)
		in[i] = (float)(rand() % 20001 - 10000) / 10000.0f;
	dsp_reverb_init(&rv, OUT);
	dsp_reverb_set(&rv, 10.0f, 0.0f, 0.0f, 1.0f);
	rv.wet = 1.0f;
	for (int f = 0; f < N; f += BLOCK)
		dsp_reverb_run(&rv, in + f, out + 2 * f, BLOCK);
	for (int i = N / 2; i < N; ++i) {
		float l = out[2 * i], r = out[2 * i + 1];

		peak = fmax(peak, fmax(fabs(l), fabs(r)));
		ll += (double)l * l;
		rr += (double)r * r;
		lr += (double)l * r;
	}
	double corr = lr / sqrt(ll * rr);

	printf("reverb on noise: peak %.2f, left-right correlation %.2f\n",
	       peak, corr);
	check(isfinite(peak) && peak < 20.0, "the reverb stays stable");
	check(fabs(corr) < 0.5, "the reverb's two sides differ");

	/* Silence with the wet level at 0 stays exactly silent. */
	memset(in, 0, N * sizeof(float));
	memset(out, 0, 2 * N * sizeof(float));
	dsp_reverb_init(&rv, OUT);
	dsp_reverb_set(&rv, 1.5f, 0.5f, 10.0f, 0.0f);
	int silent = 1;

	for (int f = 0; f < OUT; f += BLOCK)
		dsp_reverb_run(&rv, in + f, out + 2 * f, BLOCK);
	for (int i = 0; i < 2 * OUT; ++i)
		silent &= out[i] == 0.0f;
	check(silent && rv.idle, "an unused reverb stays silent and idle");
	free(in);
	free(out);
}

/* The panner's output for an impulse from (x, y, z). */
static void pan_impulse(float x, float z, float *l, float *r, int n)
{
	struct DspSpatial sp;

	memset(&sp, 0, sizeof(sp));
	dsp_spatial_aim(&sp, x, 0.0f, z, OUT);
	for (int i = 0; i < n; ++i)
		dsp_spatial_frame(&sp, i == 0 ? 1.0f : 0.0f, &l[i], &r[i]);
}

static int peak_at(const float *x, int n)
{
	int at = 0;

	for (int i = 1; i < n; ++i)
		if (fabsf(x[i]) > fabsf(x[at]))
			at = i;
	return at;
}

/* Energy above about 6 kHz: a first difference's, against the input's. */
static double highs(const float *x, int n)
{
	double e = 0;

	for (int i = 1; i < n; ++i)
		e += (double)(x[i] - x[i - 1]) * (x[i] - x[i - 1]);
	return e;
}

static void test_spatial(void)
{
	enum { N = 256 };
	float l[N], r[N];
	double el = 0, er = 0;

	pan_impulse(1.0f, 0.0f, l, r, N);
	for (int i = 0; i < N; ++i)
		el += (double)l[i] * l[i], er += (double)r[i] * r[i];
	int dl = peak_at(l, N), dr = peak_at(r, N);

	printf("a sound to the right: left %.1f dB, right %.1f dB; left %d samples late\n",
	       10 * log10(el), 10 * log10(er), dl - dr);
	check(er > el * 4 && el > er / 100,
	      "a sound to the side is louder in the near ear, still heard in the far one");
	check(dl - dr >= 28 && dl - dr <= 33,
	      "the far ear hears it about 0.65 ms later");

	pan_impulse(0.0f, 1.0f, l, r, N);
	check(peak_at(l, N) == peak_at(r, N) && fabsf(l[0] - 1.0f) < 1e-6f &&
		      fabsf(r[0] - 1.0f) < 1e-6f,
	      "a sound ahead reaches both ears at once, at full gain, as the game's centre");

	float fl[N], fr[N], bl[N], br[N];

	pan_impulse(0.0f, 1.0f, fl, fr, N);
	pan_impulse(0.0f, -1.0f, bl, br, N);
	double hf = highs(fl, N), hb = highs(bl, N);

	printf("highs behind against ahead: %.1f dB\n", 10 * log10(hb / hf));
	check(hb < hf * 0.5, "a sound behind is duller than one ahead");
}

/* The reverb and 16 panned voices on one 512-frame callback. */
static void bench_fx(void)
{
	enum { VOICES = 16, FRAMES = 512, RUNS = 2000 };
	static struct DspReverb rv;
	static struct DspSpatial sp[VOICES];
	float in[FRAMES], out[2 * FRAMES];
	struct timespec t0, t1;

	for (int i = 0; i < FRAMES; ++i)
		in[i] = (float)(rand() % 2001 - 1000) / 1000.0f;
	dsp_reverb_init(&rv, OUT);
	dsp_reverb_set(&rv, 1.6f, 0.5f, 15.0f, 0.2f);
	for (int v = 0; v < VOICES; ++v) {
		memset(&sp[v], 0, sizeof(sp[v]));
		dsp_spatial_aim(&sp[v], (float)v - 8.0f, 0.0f, 3.0f, OUT);
	}
	clock_gettime(CLOCK_MONOTONIC, &t0);
	for (int run = 0; run < RUNS; ++run) {
		memset(out, 0, sizeof(out));
		for (int v = 0; v < VOICES; ++v)
			for (int f = 0; f < FRAMES; ++f) {
				float l, r;

				dsp_spatial_frame(&sp[v], in[f], &l, &r);
				out[2 * f] += l;
				out[2 * f + 1] += r;
			}
		dsp_reverb_run(&rv, in, out, FRAMES);
	}
	clock_gettime(CLOCK_MONOTONIC, &t1);
	double us =
		((t1.tv_sec - t0.tv_sec) * 1e9 + (t1.tv_nsec - t0.tv_nsec)) /
		1e3 / RUNS;
	printf("reverb + %d panned voices, %d frames: %.1f us a mix; out %g\n",
	       VOICES, FRAMES, us, out[0]);
}

/*
 * Sixteen stereo 22,050 Hz voices, 512 output frames, as one callback:
 * the sinc mix, or the linear one it replaced.
 */
static void bench(int sinc)
{
	enum { VOICES = 16, FRAMES = 512, RUNS = 2000 };
	const uint32_t in = 22050, len = 4096;
	int16_t *s = malloc(len * 2 * sizeof(*s));
	struct DspSrc src = { (const uint8_t *)s, len, 4, 2, 16, 1 };
	struct DspHist h[VOICES];
	uint64_t pos[VOICES], step = ((uint64_t)in << 32) / OUT;
	float out[2 * FRAMES], c = dsp_cutoff(step);
	struct timespec t0, t1;

	for (uint32_t i = 0; i < len * 2; ++i)
		s[i] = (int16_t)(rand() % 20000 - 10000);
	memset(h, 0, sizeof(h));
	for (int v = 0; v < VOICES; ++v)
		pos[v] = (uint64_t)(v * 97) << 32;
	clock_gettime(CLOCK_MONOTONIC, &t0);
	for (int run = 0; run < RUNS; ++run) {
		memset(out, 0, sizeof(out));
		for (int v = 0; v < VOICES; ++v)
			for (int f = 0; f < FRAMES; ++f) {
				float l, r;

				if (sinc) {
					dsp_frame(&src, &h[v], pos[v], c, &l,
						  &r);
					dsp_pass(&src, &h[v], pos[v], step);
				} else {
					uint32_t fr = (uint32_t)(pos[v] >> 32),
						 nx = fr + 1 < len ? fr + 1 : 0;
					float t = (float)(uint32_t)pos[v] /
						  4294967296.0f;

					l = (s[2 * fr] * (1 - t) +
					     s[2 * nx] * t) /
					    32768.0f;
					r = (s[2 * fr + 1] * (1 - t) +
					     s[2 * nx + 1] * t) /
					    32768.0f;
				}
				out[2 * f] += l;
				out[2 * f + 1] += r;
				pos[v] += step;
				if (pos[v] >= (uint64_t)len << 32)
					pos[v] -= (uint64_t)len << 32;
			}
	}
	clock_gettime(CLOCK_MONOTONIC, &t1);
	double us =
		((t1.tv_sec - t0.tv_sec) * 1e9 + (t1.tv_nsec - t0.tv_nsec)) /
		1e3 / RUNS;
	printf("%s: %d voices, %d frames: %.1f us a mix (%.2f%% of a core at 48 kHz); out %g\n",
	       sinc ? "sinc  " : "linear", VOICES, FRAMES, us,
	       us / (FRAMES * 1e6 / OUT) * 100, out[0]);
	free(s);
}

static void wav(const char *path, const float *x, int n)
{
	FILE *f = fopen(path, "wb");
	/* 16-bit mono PCM at OUT; the sizes are filled in below. */
	uint8_t head[44] = "RIFF\0\0\0\0WAVEfmt \x10\0\0\0\x01\0\x01\0"
			   "\x80\xbb\0\0\0\x77\x01\0\x02\0\x10\0data";
	uint32_t bytes = (uint32_t)n * 2, riff = 36 + bytes;

	if (!f) {
		perror(path);
		g_fail = 1;
		return;
	}
	memcpy(head + 4, &riff, 4);
	memcpy(head + 40, &bytes, 4);
	fwrite(head, 1, sizeof(head), f);
	for (int i = 0; i < n; ++i) {
		float v = x[i] > 1 ? 1 : x[i] < -1 ? -1 : x[i];
		int16_t s = (int16_t)lrintf(v * 32767);

		fwrite(&s, 2, 1, f);
	}
	fclose(f);
	printf("wrote %s\n", path);
}

/* A 22,050 Hz sweep from 100 Hz to 10 kHz over 8 seconds. */
static void sweeps(const char *dir)
{
	const uint32_t in = 22050, frames = in * 8;
	int16_t *s = malloc(frames * sizeof(*s));
	int n = (int)((uint64_t)frames * OUT / in) - 64;
	float *x = malloc(n * sizeof(float));
	char path[1024];
	double ph = 0;

	for (uint32_t i = 0; i < frames; ++i) {
		double hz = 100 * pow(100, (double)i / frames);

		s[i] = (int16_t)(32767 * 0.4 * sin(ph));
		ph += 2 * PI * hz / in;
	}
	resample(s, frames, in, 0, x, n);
	snprintf(path, sizeof(path), "%s/sweep_linear.wav", dir);
	wav(path, x, n);
	resample(s, frames, in, 1, x, n);
	snprintf(path, sizeof(path), "%s/sweep_sinc.wav", dir);
	wav(path, x, n);
	free(s);
	free(x);
}

int main(int argc, char **argv)
{
	dsp_init();
	tones();
	stream();
	same_rate();
	limiter();
	test_reverb();
	test_spatial();
	bench(0);
	bench(1);
	bench_fx();
	if (argc > 2 && !strcmp(argv[1], "--wav"))
		sweeps(argv[2]);
	puts(g_fail ? "FAILED" : "all passed");
	return g_fail;
}
