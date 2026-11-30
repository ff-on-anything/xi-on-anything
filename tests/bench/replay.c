/*
 * The replay benchmark: each captured call (runtime/portable/xicap.h) runs
 * again from the state it began in, through this machine's translation.
 * Its pages are put back before every run, so every run does the same
 * work.
 *
 * The first run is checked against the capture: every byte of its pages
 * must end as it did on the PC, except the dead stack below esp. Then the
 * call is timed. Most hot calls take well under a microsecond, so runs are
 * timed in batches, and the time to put the pages back, measured the same
 * way, is taken off.
 *
 * A call that reaches an import or a runtime fatal error is stopped and
 * reported. The benchmark links the translation, table.c and runtime.c,
 * and nothing of the game's shims.
 */
#include "replay.h"

#include <setjmp.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "runtime.h"
#include "xicap.h"

#define ROUNDS 5
#define BATCH_NS 2000000ull /* a batch runs at least this long */
#define MAX_BATCH (1u << 16)

unsigned char *rt_guest_base;

static jmp_buf g_stop;
static const char *g_why;
static uint32_t g_why_at;

static int on_native(Guest *g, uint32_t target)
{
	(void)g;
	g_why = "reached an import";
	g_why_at = target;
	longjmp(g_stop, 1);
}

static void on_fatal(uint32_t addr, const char *what)
{
	g_why = what;
	g_why_at = addr;
	longjmp(g_stop, 1);
}

struct capture {
	struct xicap_header h;
	const uint8_t *pre, *post; /* states */
	uint32_t *addr;
	const uint8_t **before, **after;
};

static int parse(struct capture *c, const uint8_t *d, size_t size)
{
	size_t at = sizeof(c->h) + 2 * XICAP_STATE;
	const size_t rec = 4 + 2 * XICAP_PAGE;

	if (size < at)
		return 0;
	memcpy(&c->h, d, sizeof(c->h));
	if (memcmp(c->h.magic, XICAP_MAGIC, 8) ||
	    size != at + (size_t)c->h.pages * rec)
		return 0;
	c->pre = d + sizeof(c->h);
	c->post = c->pre + XICAP_STATE;
	c->addr = malloc(c->h.pages * sizeof(*c->addr));
	c->before = malloc(c->h.pages * sizeof(*c->before));
	c->after = malloc(c->h.pages * sizeof(*c->after));
	if (!c->addr || !c->before || !c->after)
		return 0;
	for (uint32_t i = 0; i < c->h.pages; ++i, at += rec) {
		memcpy(&c->addr[i], d + at, 4);
		c->before[i] = d + at + 4;
		c->after[i] = d + at + 4 + XICAP_PAGE;
	}
	return 1;
}

static void restore(const struct capture *c, Guest *g)
{
	for (uint32_t i = 0; i < c->h.pages; ++i)
		memcpy(GUEST_PTR(c->addr[i]), c->before[i], XICAP_PAGE);
	memset(g, 0, sizeof(*g));
	xicap_get_state(g, c->pre);
}

/* One run; 1 when it returned. */
static int run(GuestFn fn, Guest *g)
{
	if (setjmp(g_stop))
		return 0;
	fn(g);
	return 1;
}

/* Bytes that end other than on the PC, the dead stack left out. */
static uint32_t differ(const struct capture *c, uint32_t esp, uint32_t *first)
{
	uint32_t n = 0;

	for (uint32_t i = 0; i < c->h.pages; ++i) {
		const uint8_t *now = GUEST_PTR(c->addr[i]);

		for (uint32_t k = 0; k < XICAP_PAGE; ++k) {
			uint32_t a = c->addr[i] + k;

			if (a < esp && esp - a <= XICAP_DEAD_STACK)
				continue;
			if (now[k] != c->after[i][k] && !n++)
				*first = a;
		}
	}
	return n;
}

/* ns for `count` runs, with the pages put back before each, or without */
static uint64_t batch(const struct bench_plat *p, const struct capture *c,
		      GuestFn fn, unsigned int count, int call)
{
	Guest g;
	uint64_t t0 = p->ns();

	for (unsigned int i = 0; i < count; ++i) {
		restore(c, &g);
		if (call)
			run(fn, &g);
	}
	return p->ns() - t0;
}

static int one(const struct bench_plat *p, const char *name, const uint8_t *d,
	       size_t size)
{
	struct capture c = { { { 0 } } };
	char line[200], check[48];
	GuestFn fn;
	Guest g, want;
	uint32_t first = 0, n_differ;
	unsigned int count = 16;
	uint64_t with = ~0ull, without = ~0ull;
	int bad = 1;

	if (!parse(&c, d, size)) {
		snprintf(line, sizeof(line), "%s: not a capture", name);
		p->say(line);
		goto out;
	}
	fn = rt_lookup(c.h.fn);
	if (!fn) {
		snprintf(line, sizeof(line), "%08x: no translation", c.h.fn);
		p->say(line);
		goto out;
	}
	if (!p->map(c.addr, c.h.pages)) {
		snprintf(line, sizeof(line), "%08x: %u pages do not fit",
			 c.h.fn, c.h.pages);
		p->say(line);
		goto out;
	}

	restore(&c, &g);
	if (!run(fn, &g)) {
		snprintf(line, sizeof(line), "%08x: stopped, %s at %08x",
			 c.h.fn, g_why, g_why_at);
		p->say(line);
		goto unmap;
	}
	memset(&want, 0, sizeof(want));
	xicap_get_state(&want, c.post);
	n_differ = differ(&c, want.esp, &first);
	bad = n_differ || g.eax != want.eax || g.esp != want.esp;
	if (n_differ)
		snprintf(check, sizeof(check), "%u bytes differ from %08x",
			 n_differ, first);
	else
		snprintf(check, sizeof(check), "%s",
			 bad ? "registers differ" : "ok");

	while (count < MAX_BATCH && batch(p, &c, fn, count, 1) < BATCH_NS)
		count *= 2;
	for (int r = 0; r < ROUNDS; ++r) {
		uint64_t a = batch(p, &c, fn, count, 1);
		uint64_t b = batch(p, &c, fn, count, 0);

		if (a < with)
			with = a;
		if (b < without)
			without = b;
	}
	snprintf(line, sizeof(line), "%08x\t%u\t%s\t%.3f\t%.3f\t%u\t%.2f",
		 c.h.fn, c.h.pages, check,
		 with > without ? (with - without) / 1000.0 / count : 0.0,
		 without / 1000.0 / count, count, c.h.pc_ns / 1000.0);
	p->say(line);
unmap:
	p->unmap(c.addr, c.h.pages);
out:
	free(c.addr);
	free(c.before);
	free(c.after);
	return bad;
}

int bench_run(const struct bench_plat *p)
{
	char name[256], line[200];
	uint8_t *data;
	size_t size;
	int bad = 0, total = 0;

	rt_set_image(rt_image_base);
	rt_set_native_handler(on_native);
	rt_set_fatal_hook(on_fatal);
	snprintf(line, sizeof(line), "replay benchmark on %s", p->name);
	p->say(line);
	p->say("function\tpages\tcheck\tcall us\trestore us\tbatch\tPC traced us");
	while (p->next(name, sizeof(name), &data, &size)) {
		bad += one(p, name, data, size);
		total++;
		free(data);
	}
	snprintf(line, sizeof(line), "%d captures, %d not as captured", total,
		 bad);
	p->say(line);
	return bad;
}
