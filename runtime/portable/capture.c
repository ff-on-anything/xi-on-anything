/*
 * Captures of calls to hot game functions, for the replay benchmark
 * (tests/bench/replay.c, runtime/portable/xicap.h). Windows only, in the
 * capture build: tools/build.py host64-capture wraps each function of
 * XI_CAPTURE_FNS (recomp.py --wraps cap_<address>) and lists them in
 * capture_fns.h.
 *
 * A wrapped call that is chosen runs with every committed guest page made
 * inaccessible. The first touch of a page faults: the handler saves the
 * page as it is, opens it again and lets the access go on. When the call
 * returns, the saved pages, the state before the call and the state and
 * page hashes after it are written to FFXI_CAPTURE (a folder).
 *
 * A call that reaches an import is dropped: the shim could hand a closed
 * page to the system, and the benchmark has no shims. Safepoint yields are
 * off while a call is traced, so no other guest thread runs meanwhile.
 *
 * FFXI_CAPTURE_AFTER: seconds before the first capture (default 60).
 * FFXI_CAPTURE_N: captures for each function (default 6).
 * FFXI_CAPTURE_EVERY: calls between captures of one function (default 97).
 */
#include "capture.h"

#if defined(RT_CAPTURE)
#include <windows.h>

#include <stdio.h>
#include <stdlib.h>

#include "gwin.h"
#include "plat.h"
#include "runtime.h"
#include "winapi/thunk.h"
#include "xicap.h"

#include "capture_fns.h" /* CAPTURE_FNS: X(address) for each function */
#include "funcs.h" /* rt_wrap_cap_<address> and rt_orig_cap_<address> */

#define GUEST_PAGES (1u << 20)
#define MAX_SAVED 16384u /* 64 MB of saved pages for one call */
#define ARRAY_SIZE(a) (sizeof(a) / sizeof((a)[0]))

static const char *g_dir;
static uint64_t g_start_ns, g_after_ns;
static unsigned int g_quota, g_every;
static int g_active; /* a call is being traced */
static int g_tainted; /* it reached an import */
static RtYield g_yield;

static uint8_t g_closed[GUEST_PAGES / 8]; /* pages made inaccessible */
static uint32_t *g_saved_addr;
static uint8_t *g_saved;
static uint32_t g_nsaved;
static int g_overflow;
static SRWLOCK g_fault_lock = SRWLOCK_INIT;

static int closed(uint32_t page)
{
	return (g_closed[page >> 3] >> (page & 7)) & 1;
}

static LONG CALLBACK on_fault(PEXCEPTION_POINTERS e)
{
	PEXCEPTION_RECORD r = e->ExceptionRecord;
	uintptr_t a, base = (uintptr_t)rt_guest_base;
	uint32_t page;
	DWORD old;

	if (r->ExceptionCode != EXCEPTION_ACCESS_VIOLATION ||
	    r->NumberParameters < 2)
		return EXCEPTION_CONTINUE_SEARCH;
	a = (uintptr_t)r->ExceptionInformation[1];
	if (a < base || a - base >= 0x100000000ull)
		return EXCEPTION_CONTINUE_SEARCH;
	page = (uint32_t)((a - base) >> 12);
	AcquireSRWLockExclusive(&g_fault_lock);
	if (!closed(page)) {
		MEMORY_BASIC_INFORMATION m;
		int open = VirtualQuery((void *)a, &m, sizeof(m)) &&
			   m.State == MEM_COMMIT && m.Protect == PAGE_READWRITE;

		ReleaseSRWLockExclusive(&g_fault_lock);
		/*
		 * Opened since it faulted: by another thread's fault, or by
		 * the end of the trace. A fault on a page still closed to
		 * everyone is a real one.
		 */
		return open ? EXCEPTION_CONTINUE_EXECUTION :
			      EXCEPTION_CONTINUE_SEARCH;
	}
	VirtualProtect(rt_guest_base + ((uintptr_t)page << 12), XICAP_PAGE,
		       PAGE_READWRITE, &old);
	g_closed[page >> 3] &= (uint8_t)~(1u << (page & 7));
	if (g_nsaved < MAX_SAVED) {
		g_saved_addr[g_nsaved] = page << 12;
		memcpy(g_saved + (size_t)g_nsaved * XICAP_PAGE,
		       rt_guest_base + ((uintptr_t)page << 12), XICAP_PAGE);
		g_nsaved++;
	} else {
		g_overflow = 1;
	}
	ReleaseSRWLockExclusive(&g_fault_lock);
	return EXCEPTION_CONTINUE_EXECUTION;
}

/* Close or open every committed guest page, a run at a time. */
static void protect_all(int close)
{
	DWORD old;

	for (uint32_t p = 0; p < GUEST_PAGES;) {
		uint32_t q;

		if (!gwin_is_committed(p << 12) || (!close && !closed(p))) {
			++p;
			continue;
		}
		for (q = p; q < GUEST_PAGES && gwin_is_committed(q << 12) &&
			    (close || closed(q));
		     ++q)
			if (close)
				g_closed[q >> 3] |= (uint8_t)(1u << (q & 7));
			else
				g_closed[q >> 3] &= (uint8_t)~(1u << (q & 7));
		VirtualProtect(rt_guest_base + ((uintptr_t)p << 12),
			       (size_t)(q - p) << 12,
			       close ? PAGE_NOACCESS : PAGE_READWRITE, &old);
		p = q;
	}
}

static int on_native(Guest *g, uint32_t target)
{
	if (g_active && !g_tainted) {
		g_tainted = 1;
		AcquireSRWLockExclusive(&g_fault_lock);
		protect_all(0);
		ReleaseSRWLockExclusive(&g_fault_lock);
	}
	return thunk_dispatch(g, target);
}

static void write_capture(uint32_t fn, const Guest *pre, const Guest *post,
			  uint64_t ns)
{
	static unsigned int serial;
	struct xicap_header h = { { 0 } };
	uint8_t state[2][XICAP_STATE];
	char path[600];
	FILE *f;

	memcpy(h.magic, XICAP_MAGIC, 8);
	h.fn = fn;
	h.pages = g_nsaved;
	h.pc_ns = ns;
	xicap_put_state(state[0], pre);
	xicap_put_state(state[1], post);
	snprintf(path, sizeof(path), "%s\\%08x_%03u.cap", g_dir, fn, serial++);
	f = fopen(path, "wb");
	if (!f) {
		rt_log("[capture] cannot write %s\n", path);
		return;
	}
	fwrite(&h, sizeof(h), 1, f);
	fwrite(state, sizeof(state), 1, f);
	for (uint32_t i = 0; i < g_nsaved; ++i) {
		uint32_t a = g_saved_addr[i];

		fwrite(&a, 4, 1, f);
		fwrite(g_saved + (size_t)i * XICAP_PAGE, XICAP_PAGE, 1, f);
		fwrite(GUEST_PTR(a), XICAP_PAGE, 1, f);
	}
	fclose(f);
	rt_log("[capture] %08x: %u pages, %.1f us traced\n", fn, g_nsaved,
	       ns / 1000.0);
}

struct site {
	uint32_t fn, calls, taken, tainted;
};

static void capture_call(Guest *g, struct site *s, GuestFn body)
{
	Guest pre;
	uint64_t t0, t1;

	if (g_active || !g_dir || s->taken >= g_quota ||
	    rt_monotonic_ns() - g_start_ns < g_after_ns ||
	    ++s->calls % g_every) {
		body(g);
		return;
	}
	pre = *g;
	g_active = 1;
	g_tainted = 0;
	g_nsaved = 0;
	g_overflow = 0;
	g_yield = rt_get_yield();
	rt_set_yield(NULL);
	AcquireSRWLockExclusive(&g_fault_lock);
	protect_all(1);
	ReleaseSRWLockExclusive(&g_fault_lock);

	t0 = rt_monotonic_ns();
	body(g);
	t1 = rt_monotonic_ns();

	AcquireSRWLockExclusive(&g_fault_lock);
	protect_all(0);
	ReleaseSRWLockExclusive(&g_fault_lock);
	rt_set_yield(g_yield);
	g_active = 0;
	if (g_tainted || g_overflow) {
		s->tainted++;
		if (s->tainted == 1 || s->tainted % 50 == 0)
			rt_log("[capture] %08x: a call dropped (%s), %u so far\n",
			       s->fn,
			       g_overflow ? "too many pages" :
					    "reached an import",
			       s->tainted);
		return;
	}
	s->taken++;
	write_capture(s->fn, &pre, g, t1 - t0);
}

#define X(a)                                                   \
	static struct site g_site_##a = { 0x##a##u, 0, 0, 0 }; \
	static void wrap_##a(Guest *g)                         \
	{                                                      \
		capture_call(g, &g_site_##a, rt_orig_cap_##a); \
	}
CAPTURE_FNS
#undef X

static const struct {
	GuestFn *slot;
	GuestFn wrap;
} g_wraps[] = {
#define X(a) { &rt_wrap_cap_##a, wrap_##a },
	CAPTURE_FNS
#undef X
};

void capture_init(void)
{
	const char *e;

	g_dir = getenv("FFXI_CAPTURE");
	if (!g_dir)
		return;
	CreateDirectoryA(g_dir, NULL);
	e = getenv("FFXI_CAPTURE_AFTER");
	g_after_ns = (uint64_t)(e ? atoi(e) : 60) * 1000000000ull;
	e = getenv("FFXI_CAPTURE_N");
	g_quota = e ? (unsigned int)atoi(e) : 6;
	e = getenv("FFXI_CAPTURE_EVERY");
	g_every = e ? (unsigned int)atoi(e) : 97;
	if (!g_every)
		g_every = 1;
	g_saved_addr = malloc(MAX_SAVED * sizeof(*g_saved_addr));
	g_saved = malloc((size_t)MAX_SAVED * XICAP_PAGE);
	if (!g_saved_addr || !g_saved) {
		g_dir = NULL;
		return;
	}
	g_start_ns = rt_monotonic_ns();
	AddVectoredExceptionHandler(1, on_fault);
	rt_set_native_handler(on_native);
	for (size_t i = 0; i < ARRAY_SIZE(g_wraps); ++i)
		*g_wraps[i].slot = g_wraps[i].wrap;
	rt_log("[capture] on: %s, after %llu s, %u a function, every %u calls\n",
	       g_dir, (unsigned long long)(g_after_ns / 1000000000ull), g_quota,
	       g_every);
}
#endif
