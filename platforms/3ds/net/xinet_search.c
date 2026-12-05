/*
 * The search server (LandSandBoat's xi_search, over TCP), for the auction
 * house's lists: what is on sale in a category, and an item's last sales.
 * Each request has a connection of its own, as the server times out idle
 * ones.
 *
 * A packet is its size (16 bits) at 0, "IXFF" at 4 and its type at 0x0B,
 * then what it says, the MD5 of the bytes from 8 up to the MD5 itself,
 * and last a key word sent as it is. Blowfish runs over the words from 8
 * to the key word. Its key is the MD5 of base_key and the key word. The
 * answers' key adds the 4 bytes of the request just before its MD5.
 */
#include <stdio.h>
#include <string.h>

#include "xinet.h"
#include "xinet_sock.h"

#define TRAILER 0x14 /* the MD5 and the key word */
#define WAIT_MS 4000

static const uint8_t base_key[16] = { 0x30, 0x73, 0x3D, 0x6D, 0x3C, 0x31,
				      0x49, 0x5A, 0x32, 0x7A, 0x42, 0x43,
				      0x63, 0x38, 0x7B, 0x7E };

/* the server's answer types */
enum { AH_ITEMS = 0x95, AH_SOLD = 0x85 };

static uint16_t rd16(const uint8_t *p)
{
	return (uint16_t)(p[0] | p[1] << 8);
}

static uint32_t rd32(const uint8_t *p)
{
	return p[0] | p[1] << 8 | p[2] << 16 | (uint32_t)p[3] << 24;
}

static void wr32(uint8_t *p, uint32_t v)
{
	for (int i = 0; i < 4; ++i)
		p[i] = (uint8_t)(v >> 8 * i);
}

static void run(uint8_t *p, size_t n, const uint8_t *key, size_t keyn,
		int encipher)
{
	/* 4 KB of tables: static, as the 3DS's stack is small */
	static struct xi_blowfish bf;
	uint8_t h[16];

	xi_md5(key, keyn, h);
	xi_blowfish_key(&bf, h, 16);
	xi_blowfish_run(&bf, p + 8, ((n - 12) / 4) & ~(size_t)1, encipher);
}

/*
 * One answer to take: 1 when it was the last, 0 when more come, -1 when
 * it is not one
 */
typedef int (*take_fn)(const uint8_t *p, size_t n, void *to);

/*
 * Sends the request p, n bytes laid out up to its trailer, and gives each
 * answer to take. 1, or 0 with err.
 */
static int ask(const struct xi_login *l, uint8_t *p, size_t n, take_fn take,
	       void *to, char *err, size_t errn)
{
	static uint8_t in[8192];
	struct xi_conn c;
	uint8_t key[24], sum[16];
	uint64_t until = xi_ms() + WAIT_MS;
	size_t have = 0;
	int done = 0;

	p[0] = (uint8_t)n;
	p[1] = (uint8_t)(n >> 8);
	memcpy(p + 4, "IXFF", 4);
	xi_md5(p + 8, n - 8 - TRAILER, p + n - TRAILER);
	memcpy(key, base_key, 16);
	wr32(key + 16, (uint32_t)xi_ms() | 1);
	memcpy(key + 20, p + n - TRAILER - 4, 4);
	memcpy(p + n - 4, key + 16, 4);
	run(p, n, key, 20, 1);
	if (!xi_conn_open(&c, l->server.ip, l->search_port, 0, err, errn))
		return 0;
	if (!xi_conn_send(&c, p, n)) {
		snprintf(err, errn, "the search server took nothing");
		xi_conn_close(&c);
		return 0;
	}
	while (!done && xi_ms() < until) {
		long got = xi_conn_recv(&c, in + have, sizeof(in) - have, 100);
		size_t size;

		if (got < 0)
			break;
		have += (size_t)got;
		while (!done && have >= 2 && (size = rd16(in)) <= have) {
			if (size < 0x18 + TRAILER || size > sizeof(in))
				goto bad;
			run(in, size, key, 24, 0);
			xi_md5(in + 8, size - 8 - TRAILER, sum);
			if (memcmp(sum, in + size - TRAILER, 16))
				goto bad;
			done = take(in, size, to);
			if (done < 0)
				goto bad;
			memmove(in, in + size, have - size);
			have -= size;
		}
		if (have == sizeof(in))
			goto bad;
	}
	xi_conn_close(&c);
	if (!done)
		snprintf(err, errn, "the search server did not answer");
	return done;
bad:
	xi_conn_close(&c);
	snprintf(err, errn, "the search server's answer did not read");
	return 0;
}

struct items_to {
	struct xi_ah_item *out;
	int max, n;
};

/*
 * 0x95: the category's items from 0x18, 20 at the most a packet, 10
 * bytes each (the item, then how many single ones and stacks are on
 * sale); 0x08 is where they end, and 0x0A has 0x80 on the last packet
 */
static int take_items(const uint8_t *p, size_t n, void *to)
{
	struct items_to *t = to;
	size_t end = rd16(p + 8);

	if (p[0x0B] != AH_ITEMS || end > n - TRAILER)
		return -1;
	for (size_t at = 0x18; at + 10 <= end && t->n < t->max; at += 10) {
		struct xi_ah_item *it = &t->out[t->n++];

		it->item = rd16(p + at);
		it->singles = rd32(p + at + 2);
		it->stacks = rd32(p + at + 6);
	}
	return !!(p[0x0A] & 0x80);
}

int xi_search_ah_items(const struct xi_login *l, int category,
		       struct xi_ah_item *out, int max, char *err, size_t errn)
{
	uint8_t p[0x18 + 4 + TRAILER] = { 0 };
	struct items_to t = { out, max, 0 };

	/* no sort keys (+0x12), the category at +0x16 */
	p[0x0B] = 0x15;
	p[0x16] = (uint8_t)category;
	return ask(l, p, sizeof(p), take_items, &t, err, errn) ? t.n : -1;
}

struct sold_to {
	struct xi_ah_sold *out;
	int max, n;
};

/*
 * 0x85: an item's last sales from 0x20, 40 bytes each: the price, the
 * time (Unix seconds), the seller's name at +8 and the buyer's at +0x18
 */
static int take_sold(const uint8_t *p, size_t n, void *to)
{
	struct sold_to *t = to;
	size_t end = rd16(p + 8);

	if (p[0x0B] != AH_SOLD || end > n - TRAILER)
		return -1;
	for (size_t at = 0x20; at + 40 <= end && t->n < t->max; at += 40) {
		struct xi_ah_sold *s = &t->out[t->n++];

		s->price = rd32(p + at);
		s->date = rd32(p + at + 4);
		memcpy(s->seller, p + at + 8, 15);
		s->seller[15] = 0;
		memcpy(s->buyer, p + at + 0x18, 15);
		s->buyer[15] = 0;
	}
	return 1;
}

int xi_search_ah_sold(const struct xi_login *l, uint16_t item, int stack,
		      struct xi_ah_sold *out, int max, char *err, size_t errn)
{
	uint8_t p[0x18 + 4 + TRAILER] = { 0 };
	struct sold_to t = { out, max, 0 };

	/* the item at +0x12, a stack's or one's sales by +0x15 */
	p[0x0B] = stack ? 0x06 : 0x05;
	p[0x12] = (uint8_t)item;
	p[0x13] = (uint8_t)(item >> 8);
	p[0x15] = (uint8_t)!!stack;
	return ask(l, p, sizeof(p), take_sold, &t, err, errn) ? t.n : -1;
}
