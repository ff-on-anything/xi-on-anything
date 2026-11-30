/*
 * Watermarks for sizing other targets: how deep the host stack gets under
 * translated code, how much guest stack the game uses, and how much guest
 * memory it commits and really touches. Only built in with -DRT_WATERMARK
 * (tools/build.py host64-watermark, or XI_CFLAGS=-DRT_WATERMARK). The stack
 * probe sits on rt_call_indirect, the hottest call in the game. host64 calls
 * watermark_frame at every Present.
 *
 * Guest memory is also split by the site that made each reservation
 * (gwin_tag). Each time the resident guest memory sets a new peak, the
 * largest sites are logged.
 */
#include "watermark.h"

#if defined(RT_WATERMARK)
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "gwin.h"
#include "plat.h"

#if defined(_WIN32)
#include <windows.h>
#include <psapi.h>
#else
#include <pthread.h>
#include <sys/mman.h>
#include <unistd.h>
#endif

#define PAGE 0x1000u

static RT_TLS uintptr_t t_top; /* this host thread's stack top */
static RT_TLS uint32_t t_esp_hi; /* the guest esp at its first probe */
static volatile uint32_t g_host_max, g_guest_max, g_host_where, g_guest_where;

static uintptr_t stack_top(void)
{
#if defined(_WIN32)
	ULONG_PTR lo, hi;

	GetCurrentThreadStackLimits(&lo, &hi);
	return (uintptr_t)hi;
#elif defined(__APPLE__)
	return (uintptr_t)pthread_get_stackaddr_np(pthread_self());
#else
	pthread_attr_t a;
	void *lo = 0;
	size_t size = 0;
	if (pthread_getattr_np(pthread_self(), &a) == 0) {
		pthread_attr_getstack(&a, &lo, &size);
		pthread_attr_destroy(&a);
	}
	return (uintptr_t)lo + size;
#endif
}

static int raise_max(volatile uint32_t *max, uint32_t v)
{
	uint32_t old;
	while ((old = *max) < v)
		if (plat_atomic_cas32(max, old, v) == old)
			return 1;
	return 0;
}

void watermark_probe(Guest *g, uint32_t target)
{
	char here;
	if (!t_top)
		t_top = stack_top(), t_esp_hi = g->esp;
	if (raise_max(&g_host_max, (uint32_t)(t_top - (uintptr_t)&here)))
		g_host_where = target;
	if (t_esp_hi > g->esp && raise_max(&g_guest_max, t_esp_hi - g->esp))
		g_guest_where = target;
}

/* --- the game's call chains ------------------------------------------- */

#define CHAIN 6
#define CHAINS 4096
#define SCAN 256 /* stack words searched for return addresses */
#define HEAP_RUN_MAX (32768u - 8u) /* gwin.c's largest small block */

static uint32_t g_chain[CHAINS][CHAIN];
static uint32_t g_chains;
static uint32_t g_chain_lock;

/*
 * A stack word is taken for a return address when the bytes before it
 * are a call: E8 rel32, FF /2 through a register, or FF /2 with a
 * displacement. A data word rarely looks like that.
 */
static int is_return(uint32_t v)
{
	if (v < 0x00100000u || !gwin_is_committed(v - 6) ||
	    !gwin_is_committed(v - 1))
		return 0;
	const uint8_t *p = (const uint8_t *)GUEST_PTR(v);

	if (p[-5] == 0xE8)
		return 1;
	if (p[-2] == 0xFF && (p[-1] & 0xF8) == 0xD0)
		return 1;
	if (p[-3] == 0xFF && (p[-2] & 0xF8) == 0x50)
		return 1;
	return p[-6] == 0xFF && (p[-5] == 0x15 || (p[-5] & 0xF8) == 0x90);
}

uint32_t watermark_site(Guest *g, uint32_t size)
{
	uint32_t pc[CHAIN] = { 0 };
	unsigned int n = 0;
	uint32_t i;

	if (size <= HEAP_RUN_MAX)
		return GWIN_SITE_RUNTIME;
	pc[n++] = rd32(g->esp); /* the thunk's own caller */
	for (uint32_t a = g->esp + 4; a < g->esp + 4 * SCAN && n < CHAIN;
	     a += 4) {
		if (!gwin_is_committed(a))
			break;
		uint32_t v = rd32(a);

		if (is_return(v))
			pc[n++] = v;
	}

	while (plat_atomic_cas32(&g_chain_lock, 0, 1) != 0)
		plat_yield();
	for (i = 0; i < g_chains; ++i)
		if (!memcmp(g_chain[i], pc, sizeof(pc)))
			break;
	if (i == g_chains && g_chains < CHAINS) {
		memcpy(g_chain[i], pc, sizeof(pc));
		++g_chains;
	}
	plat_atomic_cas32(&g_chain_lock, 1, 0);
	return GWIN_SITE_GUEST + (i < CHAINS ? i : CHAINS - 1);
}

/* --- pages in memory --------------------------------------------------- */

/*
 * How many of the pages from p are in memory, or ~0u if this host can't
 * say.
 */
static uint32_t resident_pages(void *p, uint32_t pages)
{
#if defined(_WIN32)
	static struct _PSAPI_WORKING_SET_EX_INFORMATION *w;
	static uint32_t cap;
	uint32_t n = 0;

	if (pages > cap) {
		free(w);
		w = malloc(pages * sizeof(*w));
		cap = w ? pages : 0;
		if (!w)
			return ~0u;
	}
	for (uint32_t i = 0; i < pages; ++i)
		w[i].VirtualAddress = (char *)p + (size_t)i * PAGE;
	if (!QueryWorkingSetEx(GetCurrentProcess(), w, pages * sizeof(*w)))
		return ~0u;
	for (uint32_t i = 0; i < pages; ++i)
		n += (uint32_t)w[i].VirtualAttributes.Valid;
	return n;
#elif defined(__linux__) || defined(__APPLE__)
	static unsigned char *v;
	static uint32_t cap;
	uint32_t n = 0;

	if (pages > cap) {
		free(v);
		v = malloc(pages);
		cap = v ? pages : 0;
		if (!v)
			return ~0u;
	}
	if (sysconf(_SC_PAGESIZE) != PAGE ||
	    mincore(p, (size_t)pages * PAGE, (void *)v) != 0)
		return ~0u;
	for (uint32_t i = 0; i < pages; ++i)
		n += v[i] & 1;
	return n;
#else
	(void)p;
	(void)pages;
	return ~0u;
#endif
}

/* The whole process's resident and private bytes (0 where unknown). */
static void process_memory(uint64_t *resident, uint64_t *priv)
{
	*resident = 0;
	*priv = 0;
#if defined(_WIN32)
	PROCESS_MEMORY_COUNTERS_EX c;

	if (GetProcessMemoryInfo(GetCurrentProcess(),
				 (PROCESS_MEMORY_COUNTERS *)&c, sizeof(c))) {
		*resident = c.WorkingSetSize;
		*priv = c.PrivateUsage;
	}
#elif defined(__linux__)
	FILE *f = fopen("/proc/self/statm", "r");
	unsigned long size, rss;

	if (f) {
		if (fscanf(f, "%lu %lu", &size, &rss) == 2)
			*resident = (uint64_t)rss * PAGE;
		fclose(f);
	}
#endif
}

/* --- the breakdown ----------------------------------------------------- */

#define SITES (GWIN_SITE_GUEST + CHAINS)
#define TOP 24

struct res {
	uint32_t addr, size, committed, site;
};

struct res_list {
	struct res *r;
	uint32_t n, cap;
};

struct site {
	uint64_t committed, resident;
	uint32_t count, largest;
};

static void collect(uint32_t addr, uint32_t size, uint32_t committed,
		    uint32_t site, void *ctx)
{
	struct res_list *v = ctx;
	struct res *r;

	if (v->n == v->cap) {
		uint32_t cap = v->cap ? v->cap * 2 : 1024;

		r = realloc(v->r, cap * sizeof(*r));
		if (!r)
			return;
		v->r = r;
		v->cap = cap;
	}
	r = &v->r[v->n++];
	r->addr = addr;
	r->size = size;
	r->committed = committed;
	r->site = site;
}

static const char *const SITE_NAME[GWIN_SITE_GUEST] = {
	"runtime", "image", "thread stacks", "heap runs", "textures",
	"buffers", "sound", "file views",    "cexi",
};

static void site_name(uint32_t s, char *out, size_t n)
{
	if (s < GWIN_SITE_GUEST) {
		snprintf(out, n, "%s", SITE_NAME[s]);
		return;
	}
	const uint32_t *pc = g_chain[s - GWIN_SITE_GUEST];
	int k = snprintf(out, n, "game");

	for (unsigned int i = 0; i < CHAIN && pc[i] && k > 0 && (size_t)k < n;
	     ++i)
		k += snprintf(out + k, n - k, " %08x", pc[i]);
}

static void log_top(struct site *site)
{
	for (int k = 0; k < TOP; ++k) {
		uint32_t best = SITES;
		char name[80];

		for (uint32_t s = 0; s < SITES; ++s)
			if (site[s].count &&
			    (best == SITES ||
			     site[s].resident > site[best].resident))
				best = s;
		if (best == SITES)
			break;
		site_name(best, name, sizeof(name));
		rt_log("[recomp]   %-48s %6.1f MB resident %6.1f MB committed in %u, largest %u KB\n",
		       name, site[best].resident / 1048576.0,
		       site[best].committed / 1048576.0, site[best].count,
		       site[best].largest >> 10);
		site[best].count = 0;
	}
}

/* Guest bytes resident now, and the breakdown logged when `say`. */
static uint64_t breakdown(int say)
{
	static struct site site[SITES];
	struct res_list v = { 0 };
	uint64_t committed = 0, resident = 0;
	int known = 1;

	gwin_each(collect, &v);
	memset(site, 0, sizeof(site));
	for (uint32_t i = 0; i < v.n; ++i) {
		struct res *r = &v.r[i];
		uint32_t s = r->site < SITES ? r->site : GWIN_SITE_RUNTIME;
		uint32_t pages =
			resident_pages(GUEST_PTR(r->addr), r->size / PAGE);

		if (pages == ~0u) {
			known = 0;
			pages = r->committed / PAGE;
		}
		site[s].committed += r->committed;
		site[s].resident += (uint64_t)pages * PAGE;
		site[s].count++;
		if (r->size > site[s].largest)
			site[s].largest = r->size;
		committed += r->committed;
		resident += (uint64_t)pages * PAGE;
	}
	free(v.r);
	if (!say)
		return resident;

	rt_log("[recomp] memory by site at a new peak: %llu MB resident of %llu MB committed%s, %u reservations\n",
	       (unsigned long long)(resident >> 20),
	       (unsigned long long)(committed >> 20),
	       known ? "" : " (resident unknown here: committed)", v.n);
	log_top(site);
	return resident;
}

void watermark_frame(void)
{
	static uint64_t last;
	static uint32_t host_said, guest_said;
	static uint64_t peak_said, res_peak, ws_peak, said_at_peak;
	uint64_t now = rt_monotonic_ns();
	uint64_t res, ws, priv;
	GwinStats s;

	if (now - last < 10000000000ull)
		return;
	last = now;

	res = breakdown(0);
	process_memory(&ws, &priv);
	if (ws > ws_peak)
		ws_peak = ws;
	if (res > res_peak)
		res_peak = res;
	/* a breakdown each time the peak grows by 8 MB or more */
	if (res_peak >= said_at_peak + (8u << 20)) {
		said_at_peak = res_peak;
		breakdown(1);
	}

	gwin_stats(&s);
	if (g_host_max != host_said || g_guest_max != guest_said ||
	    s.committed_peak != peak_said) {
		host_said = g_host_max;
		guest_said = g_guest_max;
		peak_said = s.committed_peak;
		rt_log("[recomp] watermark: host stack %u KB (calling %08x), guest stack %u KB (calling %08x); guest memory %llu MB committed, peak %llu MB, top %08x\n",
		       host_said >> 10, g_host_where, guest_said >> 10,
		       g_guest_where, (unsigned long long)(s.committed >> 20),
		       (unsigned long long)(s.committed_peak >> 20), s.top);
	}
	rt_log("[recomp] memory: guest %llu MB resident (peak %llu); process %llu MB resident (peak %llu), %llu MB private\n",
	       (unsigned long long)(res >> 20),
	       (unsigned long long)(res_peak >> 20),
	       (unsigned long long)(ws >> 20),
	       (unsigned long long)(ws_peak >> 20),
	       (unsigned long long)(priv >> 20));
}
#endif
