/* Stack and guest-memory watermarks (watermark.c); no-ops unless built with -DRT_WATERMARK. */
#pragma once

#include "runtime.h"

#if defined(RT_WATERMARK)
void watermark_probe(Guest *g, uint32_t target);
void watermark_frame(void);
/*
 * The gwin site for memory a thunk allocates for the game: the game's
 * call chain that asked. Small heap blocks share runs, so a size the heap
 * carves from a run gets no chain.
 */
uint32_t watermark_site(Guest *g, uint32_t size);
#else
#define watermark_probe(g, target) ((void)0)
#define watermark_frame() ((void)0)
static inline uint32_t watermark_site(Guest *g, uint32_t size)
{
	(void)g;
	(void)size;
	return 0;
}
#endif
