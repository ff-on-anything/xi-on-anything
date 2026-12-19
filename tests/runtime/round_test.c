/*
 * frnd_small (runtime/guest.h) against the C library, bit for bit, in all
 * four x87 rounding modes. The 32-bit ARM ports round with it in place of
 * trunc, floor, ceil and nearbyint, so it must give the same doubles,
 * signed zeros included. .github/workflows/tests.yml builds and runs it.
 */
#include <math.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>

#include "guest.h"

#define ARRAY_SIZE(a) (sizeof(a) / sizeof((a)[0]))

static uint64_t g_seed = 88172645463325252ull;
static long g_bad, g_checked;

static uint32_t rnd(void)
{
	g_seed ^= g_seed << 13;
	g_seed ^= g_seed >> 7;
	g_seed ^= g_seed << 17;
	return (uint32_t)g_seed;
}

static double libm(unsigned int rc, double x)
{
	switch (rc) {
	case 0:
		return nearbyint(x);
	case 1:
		return floor(x);
	case 2:
		return ceil(x);
	default:
		return trunc(x);
	}
}

static void check(double x)
{
	if (!(fabs(x) < RT_RND_SMALL))
		return;
	for (unsigned int rc = 0; rc < 4; ++rc) {
		double a = frnd_small(rc << 10, x), b = libm(rc, x);

		++g_checked;
		if (memcmp(&a, &b, sizeof(a)) && g_bad++ < 10)
			printf("mode %u, %.17g: %.17g, the C library %.17g\n",
			       rc, x, a, b);
	}
}

int main(void)
{
	static const double edge[] = {
		0.0,
		-0.0,
		0.5,
		-0.5,
		1.5,
		-1.5,
		2.5,
		-2.5,
		0.49999999999999994,
		-0.49999999999999994,
		5e-324,
		-5e-324,
		2147483646.5,
		-2147483646.5,
		2147483646.9999998,
		-2147483646.9999998,
	};

	for (unsigned int i = 0; i < ARRAY_SIZE(edge); ++i)
		check(edge[i]);
	for (long n = 0; n < 1000000; ++n) {
		uint64_t bits = ((uint64_t)rnd() << 32) | rnd();
		double x, half;

		memcpy(&x, &bits, sizeof(x));
		check(x);
		x = (double)(int32_t)rnd() / (double)(1u << (rnd() % 31));
		half = trunc(x) + 0.5;
		check(x);
		check(half);
		check(nextafter(half, 0.0));
		check(nextafter(half, 1e300));
	}
	printf("frnd_small: %ld cases, %ld differ\n", g_checked, g_bad);
	return g_bad != 0;
}
