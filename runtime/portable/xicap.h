/*
 * A captured call to a game function: the guest's state as the call began,
 * and every guest page it touched, as the page was before the call. The
 * capture build (capture.c) writes them on Windows; the replay benchmark
 * (tests/bench/replay.c) times the same calls on another machine, through
 * that machine's translation, and checks that they end the same way.
 *
 * A file is little-endian: a 32-byte header, the state before the call and
 * after it (XICAP_STATE bytes each), then for each page its guest address
 * and its 4096 bytes before the call and after it.
 */
#pragma once

#include <stdint.h>
#include <string.h>

#include "guest.h"

#define XICAP_MAGIC "XICAP002"
#define XICAP_PAGE 4096u
#define XICAP_STATE 112u /* bytes of one state */

struct xicap_header {
	char magic[8];
	uint32_t fn; /* the guest function called */
	uint32_t pages;
	uint64_t pc_ns; /* how long the call took on the PC, while traced */
	uint32_t reserved[2];
};

/*
 * The guest stack below esp after the call is dead, and translations differ
 * there (one inlines what another calls), so pages are compared above it.
 */
#define XICAP_DEAD_STACK 0x10000u

/* The guest's registers, flags and x87 state, at fixed offsets. */
static inline void xicap_put_state(uint8_t *o, const Guest *g)
{
	const uint32_t r[10] = { g->eax, g->ecx, g->edx, g->ebx,     g->esp,
				 g->ebp, g->esi, g->edi, g->fs_base, g->top };
	const uint8_t f[12] = { g->cf, g->pf, g->af, g->zf, g->sf, g->of,
				g->df, g->c0, g->c1, g->c2, g->c3, 0 };

	memcpy(o, r, sizeof(r));
	memcpy(o + 40, f, sizeof(f));
	memcpy(o + 52, &g->fcw, 2);
	memset(o + 54, 0, 2);
	memcpy(o + 56, g->st, 8 * sizeof(double));
}

static inline void xicap_get_state(Guest *g, const uint8_t *o)
{
	uint32_t r[10];
	uint8_t f[12];

	memcpy(r, o, sizeof(r));
	memcpy(f, o + 40, sizeof(f));
	g->eax = r[0];
	g->ecx = r[1];
	g->edx = r[2];
	g->ebx = r[3];
	g->esp = r[4];
	g->ebp = r[5];
	g->esi = r[6];
	g->edi = r[7];
	g->fs_base = r[8];
	g->top = r[9];
	g->cf = f[0];
	g->pf = f[1];
	g->af = f[2];
	g->zf = f[3];
	g->sf = f[4];
	g->of = f[5];
	g->df = f[6];
	g->c0 = f[7];
	g->c1 = f[8];
	g->c2 = f[9];
	g->c3 = f[10];
	memcpy(&g->fcw, o + 52, 2);
	memcpy(g->st, o + 56, 8 * sizeof(double));
}
