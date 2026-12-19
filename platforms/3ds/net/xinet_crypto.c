/*
 * The zone protocol's MD5, Blowfish and Huffman code
 * (tools/replay/staticserver.py has the same from the server's side).
 */
#include <string.h>

#include "xinet.h"

#include "blowfish_pi.inc"

/* --- MD5 (RFC 1321) --- */

static const uint32_t md5_k[64] = {
	0xd76aa478, 0xe8c7b756, 0x242070db, 0xc1bdceee, 0xf57c0faf, 0x4787c62a,
	0xa8304613, 0xfd469501, 0x698098d8, 0x8b44f7af, 0xffff5bb1, 0x895cd7be,
	0x6b901122, 0xfd987193, 0xa679438e, 0x49b40821, 0xf61e2562, 0xc040b340,
	0x265e5a51, 0xe9b6c7aa, 0xd62f105d, 0x02441453, 0xd8a1e681, 0xe7d3fbc8,
	0x21e1cde6, 0xc33707d6, 0xf4d50d87, 0x455a14ed, 0xa9e3e905, 0xfcefa3f8,
	0x676f02d9, 0x8d2a4c8a, 0xfffa3942, 0x8771f681, 0x6d9d6122, 0xfde5380c,
	0xa4beea44, 0x4bdecfa9, 0xf6bb4b60, 0xbebfbc70, 0x289b7ec6, 0xeaa127fa,
	0xd4ef3085, 0x04881d05, 0xd9d4d039, 0xe6db99e5, 0x1fa27cf8, 0xc4ac5665,
	0xf4292244, 0x432aff97, 0xab9423a7, 0xfc93a039, 0x655b59c3, 0x8f0ccc92,
	0xffeff47d, 0x85845dd1, 0x6fa87e4f, 0xfe2ce6e0, 0xa3014314, 0x4e0811a1,
	0xf7537e82, 0xbd3af235, 0x2ad7d2bb, 0xeb86d391,
};

static const uint8_t md5_r[64] = {
	7, 12, 17, 22, 7, 12, 17, 22, 7, 12, 17, 22, 7, 12, 17, 22,
	5, 9,  14, 20, 5, 9,  14, 20, 5, 9,  14, 20, 5, 9,  14, 20,
	4, 11, 16, 23, 4, 11, 16, 23, 4, 11, 16, 23, 4, 11, 16, 23,
	6, 10, 15, 21, 6, 10, 15, 21, 6, 10, 15, 21, 6, 10, 15, 21,
};

static void md5_block(uint32_t h[4], const uint8_t *b)
{
	uint32_t w[16], a = h[0], bb = h[1], c = h[2], d = h[3];

	for (int i = 0; i < 16; ++i)
		w[i] = b[4 * i] | b[4 * i + 1] << 8 | b[4 * i + 2] << 16 |
		       (uint32_t)b[4 * i + 3] << 24;
	for (int i = 0; i < 64; ++i) {
		uint32_t f, t;
		int g;

		if (i < 16) {
			f = (bb & c) | (~bb & d);
			g = i;
		} else if (i < 32) {
			f = (d & bb) | (~d & c);
			g = (5 * i + 1) % 16;
		} else if (i < 48) {
			f = bb ^ c ^ d;
			g = (3 * i + 5) % 16;
		} else {
			f = c ^ (bb | ~d);
			g = 7 * i % 16;
		}
		t = d;
		d = c;
		c = bb;
		f += a + md5_k[i] + w[g];
		bb += f << md5_r[i] | f >> (32 - md5_r[i]);
		a = t;
	}
	h[0] += a;
	h[1] += bb;
	h[2] += c;
	h[3] += d;
}

void xi_md5(const void *data, size_t n, uint8_t out[16])
{
	uint32_t h[4] = { 0x67452301, 0xefcdab89, 0x98badcfe, 0x10325476 };
	const uint8_t *p = data;
	uint8_t tail[128] = { 0 };
	size_t left = n % 64, full = n - left, tn;
	uint64_t bits = (uint64_t)n * 8;

	for (size_t i = 0; i < full; i += 64)
		md5_block(h, p + i);
	memcpy(tail, p + full, left);
	tail[left] = 0x80;
	tn = left < 56 ? 64 : 128;
	for (int i = 0; i < 8; ++i)
		tail[tn - 8 + i] = (uint8_t)(bits >> (8 * i));
	for (size_t i = 0; i < tn; i += 64)
		md5_block(h, tail + i);
	for (int i = 0; i < 16; ++i)
		out[i] = (uint8_t)(h[i / 4] >> (8 * (i % 4)));
}

/* --- Blowfish --- */

/*
 * The second and fourth S-box lookups add only their lowest bit (plus
 * 32), and nothing is XORed: the game's round function.
 */
static uint32_t bf_f(const struct xi_blowfish *bf, uint32_t x)
{
	const uint32_t *s = bf->s;

	return ((s[256 + ((x >> 8) & 255)] & 1) ^ 32) +
	       ((s[768 + (x >> 24)] & 1) ^ 32) + s[512 + ((x >> 16) & 255)] +
	       s[x & 255];
}

static void bf_encipher(const struct xi_blowfish *bf, uint32_t *l, uint32_t *r)
{
	uint32_t a = *l, b = *r, t;

	for (int i = 0; i < 16; ++i) {
		a ^= bf->p[i];
		b ^= bf_f(bf, a);
		t = a;
		a = b;
		b = t;
	}
	*l = b ^ bf->p[17];
	*r = a ^ bf->p[16];
}

static void bf_decipher(const struct xi_blowfish *bf, uint32_t *l, uint32_t *r)
{
	uint32_t a = *l, b = *r, t;

	for (int i = 17; i > 1; --i) {
		a ^= bf->p[i];
		b ^= bf_f(bf, a);
		t = a;
		a = b;
		b = t;
	}
	*l = b ^ bf->p[0];
	*r = a ^ bf->p[1];
}

static void bf_init(struct xi_blowfish *bf, const uint8_t *key, size_t n)
{
	uint32_t l = 0, r = 0;
	size_t j = 0;

	memcpy(bf->p, bf_pi, sizeof(bf->p));
	memcpy(bf->s, bf_pi + 18, sizeof(bf->s));
	for (int i = 0; i < 18; ++i) {
		uint32_t d = 0;

		/* the key is signed chars: a byte of 0x80 or more spills */
		for (int k = 0; k < 4; ++k) {
			uint32_t b = key[j];

			if (b >= 0x80)
				b |= 0xffffff00;
			d = d << 8 | b;
			j = (j + 1) % n;
		}
		bf->p[i] ^= d;
	}
	for (int i = 0; i < 18; i += 2) {
		bf_encipher(bf, &l, &r);
		bf->p[i] = l;
		bf->p[i + 1] = r;
	}
	for (int i = 0; i < 1024; i += 2) {
		bf_encipher(bf, &l, &r);
		bf->s[i] = l;
		bf->s[i + 1] = r;
	}
}

/*
 * The bytes after the MD5's first zero are zeroed, and the key schedule
 * still runs over all 16 (LandSandBoat's map server does the same).
 */
void xi_zone_cipher(struct xi_blowfish *bf, const uint8_t key[20])
{
	uint8_t h[16];

	xi_md5(key, 20, h);
	for (size_t i = 0; i < 16; ++i)
		if (!h[i]) {
			memset(h + i, 0, 16 - i);
			break;
		}
	bf_init(bf, h, 16);
}

void xi_blowfish_key(struct xi_blowfish *bf, const uint8_t *key, size_t n)
{
	bf_init(bf, key, n);
}

static uint32_t rd32(const uint8_t *p)
{
	return p[0] | p[1] << 8 | p[2] << 16 | (uint32_t)p[3] << 24;
}

static void wr32(uint8_t *p, uint32_t v)
{
	p[0] = (uint8_t)v;
	p[1] = (uint8_t)(v >> 8);
	p[2] = (uint8_t)(v >> 16);
	p[3] = (uint8_t)(v >> 24);
}

void xi_blowfish_run(const struct xi_blowfish *bf, uint8_t *p, size_t words,
		     int encipher)
{
	for (size_t i = 0; i + 2 <= words; i += 2) {
		uint32_t l = rd32(p + 4 * i), r = rd32(p + 4 * i + 4);

		if (encipher)
			bf_encipher(bf, &l, &r);
		else
			bf_decipher(bf, &l, &r);
		wr32(p + 4 * i, l);
		wr32(p + 4 * i + 4, r);
	}
}

/* --- Huffman --- */

int xi_huffman_init(struct xi_huffman *h, const uint8_t table[2048])
{
	memset(h, 0, sizeof(*h));
	h->nodes = 1;
	/* indexed by the byte as a signed char + 0x80: codes, then lengths */
	for (int b = 0; b < 256; ++b) {
		int at = (b + 128) & 255, node = 0;
		uint32_t len = rd32(table + 4 * (256 + at));

		h->code[b] = rd32(table + 4 * at);
		if (len == 0 || len > 24)
			return 0;
		h->bits[b] = (uint8_t)len;
		for (uint32_t i = 0; i < len; ++i) {
			int bit = (h->code[b] >> i) & 1;
			uint16_t *next = &h->node[2 * node + bit];

			if (i + 1 == len) {
				if (*next)
					return 0;
				*next = 0x8000 | b;
			} else {
				if (*next & 0x8000)
					return 0;
				if (!*next) {
					if (h->nodes >= 512)
						return 0;
					*next = (uint16_t)h->nodes++;
				}
				node = *next;
			}
		}
	}
	return 1;
}

size_t xi_huffman_encode(const struct xi_huffman *h, const uint8_t *in,
			 size_t n, uint8_t *out, size_t cap, uint32_t *nbits)
{
	uint64_t acc = 0;
	int have = 0;
	size_t o = 1;
	uint32_t total = 0;

	if (!cap)
		return 0;
	out[0] = 1;
	for (size_t i = 0; i < n; ++i) {
		int k = h->bits[in[i]];

		acc |= (uint64_t)(h->code[in[i]] & ((1u << k) - 1)) << have;
		have += k;
		total += k;
		while (have >= 8) {
			if (o >= cap)
				return 0;
			out[o++] = (uint8_t)acc;
			acc >>= 8;
			have -= 8;
		}
	}
	if (have) {
		if (o >= cap)
			return 0;
		out[o++] = (uint8_t)acc;
	}
	*nbits = total + 8;
	return o;
}

long xi_huffman_decode(const struct xi_huffman *h, const uint8_t *in, size_t n,
		       uint32_t nbits, uint8_t *out, size_t cap)
{
	size_t o = 0;
	uint32_t limit;
	int node = 0;

	if (!n || nbits < 8)
		return -1;
	/*
	 * A leading 0: the bytes as they are, for a packet that would not
	 * fit compressed (LandSandBoat src/common/huffman.cpp)
	 */
	if (in[0] == 0) {
		size_t raw = nbits / 8 - 1;

		if (raw > n - 1 || raw > cap)
			return -1;
		memcpy(out, in + 1, raw);
		return (long)raw;
	}
	if (in[0] != 1)
		return -1;
	limit = nbits - 8;
	if (limit > (n - 1) * 8)
		limit = (uint32_t)(n - 1) * 8;
	for (uint32_t i = 0; i < limit; ++i) {
		uint16_t next =
			h->node[2 * node + ((in[1 + (i >> 3)] >> (i & 7)) & 1)];

		if (!next)
			return -1;
		if (next & 0x8000) {
			if (o >= cap)
				return -1;
			out[o++] = (uint8_t)next;
			node = 0;
		} else {
			node = next;
		}
	}
	return (long)o;
}
