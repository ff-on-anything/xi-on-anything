/* Light cache keys for GX. */
#pragma once

#include <stdint.h>
#include <string.h>

#include "../gfx.h"

static inline float gx_sun_channel(float f)
{
	/* Near 49152, adjacent floats differ by 1/256. */
	return (f + 49152.0f) - 49152.0f;
}

static inline uint32_t zgx_light_word(const uint32_t *v, unsigned int k)
{
	uint32_t u = v[k];

#ifdef FFXI_WII_SUN_CACHE
	/*
	 * Round only directional RGB and direction in the cache key.
	 * A miss still sends the original light to GX.
	 */
	if (v[0] == 3 && ((k >= 1 && k <= 3) || (k >= 16 && k <= 18)) &&
	    (u & 0x7fffffffu) <= 0x40800000u) {
		uint32_t rounded;
		float f;

		memcpy(&f, &u, sizeof(f));
		f = gx_sun_channel(f);
		memcpy(&rounded, &f, sizeof(rounded));
		return rounded;
	}
#endif
	return u;
}

#if defined(FFXI_WII_SUN_CACHE) && FFXI_WII_SUN_CACHE == 2
static inline void cq_sun_key(GfxLight *key, const GfxLight *light)
{
	*key = *light;
	for (int i = 0; i < 3; i++) {
		float d = light->diffuse[i], a = light->dir[i];

		if (d >= -4 && d <= 4)
			key->diffuse[i] = gx_sun_channel(d);
		if (a >= -4 && a <= 4)
			key->dir[i] = gx_sun_channel(a);
	}
}
#endif
