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
	bench(0);
	bench(1);
	if (argc > 2 && !strcmp(argv[1], "--wav"))
		sweeps(argv[2]);
	puts(g_fail ? "FAILED" : "all passed");
	return g_fail;
}
