/*
 * The zone protocol (UDP), as the game speaks it to a LandSandBoat map
 * server (src/map/map_networking.cpp):
 *
 *   - A packet is a 28-byte header (our packet's number, the server's last
 *     one we took, the time) and a run of messages, each a 9-bit type, its
 *     size in words and the number of the packet it first went out in.
 *   - The login (0x00A) goes in the clear, its MD5 after it. Everything
 *     else is compressed (Huffman), followed by its size in bits and an
 *     MD5, and enciphered with the zone key's Blowfish.
 *   - A message goes again in each packet until the server's header says
 *     it took the packet the message first went in.
 *
 * The server's replies tell where we are (0x00A) and who else is there:
 * other players (0x00D) with their race and equipment.
 */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "xinet.h"
#include "xinet_sock.h"

#define HDR 28
#define MAX_PACKET 1400
/*
 * How often we send our position. The server sends what it has for us
 * only when we send, so this is also how often the others move. As the
 * game does, each frame.
 */
#define SEND_EVERY_MS 16
/* with nothing from the server this long, the zone is gone */
#define SILENCE_MS 15000

static uint16_t rd16(const uint8_t *p)
{
	return (uint16_t)(p[0] | p[1] << 8);
}

static uint32_t rd32(const uint8_t *p)
{
	return p[0] | p[1] << 8 | p[2] << 16 | (uint32_t)p[3] << 24;
}

static float rdf(const uint8_t *p)
{
	uint32_t v = rd32(p);
	float f;

	memcpy(&f, &v, 4);
	return f;
}

static void wr16(uint8_t *p, uint16_t v)
{
	p[0] = (uint8_t)v;
	p[1] = (uint8_t)(v >> 8);
}

static void wr32(uint8_t *p, uint32_t v)
{
	for (int i = 0; i < 4; ++i)
		p[i] = (uint8_t)(v >> (8 * i));
}

static void wrf(uint8_t *p, float f)
{
	uint32_t v;

	memcpy(&v, &f, 4);
	wr32(p, v);
}

/* a message's header: its type, its size in words, the packet it is in */
static void message(uint8_t *p, uint16_t type, size_t size, uint16_t sync)
{
	wr16(p, (uint16_t)(type | (size / 4) << 9));
	wr16(p + 2, sync);
}

static void header(struct xi_zone *z, uint8_t *p)
{
	memset(p, 0, HDR);
	wr16(p, z->sent);
	wr16(p + 2, z->got);
	wr32(p + 8, (uint32_t)(xi_ms() / 1000));
}

/* the login (0x00A), in the clear */
static int send_login(struct xi_zone *z)
{
	const struct xi_login *l = z->login;
	const struct xi_character *c = NULL;
	uint8_t p[HDR + 92 + 16], *b = p + HDR;
	uint8_t sum = 0;

	for (int i = 0; i < l->ncharacters; ++i)
		if (l->characters[i].id == l->character)
			c = &l->characters[i];
	z->sent = 1;
	header(z, p);
	memset(b, 0, 92);
	/*
	 * its sync is its packet's number: the server acts on a message only
	 * when that is past the last packet of ours it took (none yet)
	 */
	message(b, 0x00A, 92, z->sent);
	wr32(b + 12, l->character);
	if (c) {
		wr16(b + 16, (uint16_t)(c->look[0] | c->race << 8));
		for (int k = 1; k < 9; ++k)
			wr16(b + 16 + 2 * k, c->look[k]);
		memcpy(b + 34, c->name, 15);
	}
	wr16(b + 88, 1); /* the client's language: English */
	/* LoginPacketCheck: the bytes from +8 to the end, added */
	for (int i = 8; i < 92; ++i)
		sum += b[i];
	b[4] = sum;
	xi_md5(b, 92, b + 92);
	return xi_udp_send(z->sock, p, sizeof(p));
}

/*
 * The queue of messages not yet taken by the server: each with the number
 * of the packet it first went in.
 */
static struct {
	uint8_t data[256];
	size_t size;
	uint16_t sync; /* 0 until it first goes */
} g_queue[16];
static int g_queued;

static void queue(const uint8_t *m, size_t size)
{
	if (g_queued == 16 || size > sizeof(g_queue[0].data))
		return;
	memcpy(g_queue[g_queued].data, m, size);
	g_queue[g_queued].size = size;
	g_queue[g_queued].sync = 0;
	++g_queued;
}

/* the messages the server took (its header's acknowledgement) dropped */
static void taken(uint16_t ack)
{
	int k = 0;

	for (int i = 0; i < g_queued; ++i)
		if (!g_queue[i].sync || (int16_t)(g_queue[i].sync - ack) > 0)
			g_queue[k++] = g_queue[i];
	g_queued = k;
}

static int send_packet(struct xi_zone *z)
{
	uint8_t body[MAX_PACKET], p[MAX_PACKET + 64], pos[32];
	size_t n = 0, len;
	uint32_t nbits;

	++z->sent;
	/*
	 * our position, each time once the server has said where we are;
	 * before, the packet only acknowledges the server's
	 */
	if (z->logged_in) {
		memset(pos, 0, sizeof(pos));
		message(pos, 0x015, sizeof(pos), z->sent);
		wrf(pos + 4, z->pos[0]);
		wrf(pos + 8, z->pos[1]);
		wrf(pos + 12, z->pos[2]);
		pos[20] = (uint8_t)(int)(z->yaw * 256.0f / 6.2831853f);
		wr32(pos + 24, (uint32_t)(xi_ms() / 1000));
		memcpy(body, pos, sizeof(pos));
		n = sizeof(pos);
	}
	for (int i = 0; i < g_queued && n + g_queue[i].size < 700; ++i) {
		if (!g_queue[i].sync)
			g_queue[i].sync = z->sent;
		memcpy(body + n, g_queue[i].data, g_queue[i].size);
		wr16(body + n + 2, g_queue[i].sync);
		n += g_queue[i].size;
	}
	header(z, p);
	len = xi_huffman_encode(z->huffman, body, n, p + HDR, MAX_PACKET,
				&nbits);
	if (!len)
		return 0;
	wr32(p + HDR + len, nbits);
	xi_md5(p + HDR, len + 4, p + HDR + len + 4);
	len += 4 + 16;
	xi_blowfish_run(&z->cipher, p + HDR, (len / 4) & ~(size_t)1, 1);
	z->last_send_ms = xi_ms();
	return xi_udp_send(z->sock, p, HDR + len);
}

static void read_login(struct xi_zone *z, const uint8_t *m, size_t n)
{
	if (n < 0x34)
		return;
	z->self_index = rd16(m + 8);
	z->yaw = (float)(int8_t)m[11] * 6.2831853f / 256.0f;
	z->pos[0] = rdf(m + 12);
	z->pos[1] = rdf(m + 16);
	z->pos[2] = rdf(m + 20);
	z->speed = m[28];
	z->speed_base = m[29];
	z->zone = (uint16_t)rd32(m + 0x30);
	if (!z->logged_in) {
		uint8_t ok[12];

		/* the zone is loaded (0x00C) */
		memset(ok, 0, sizeof(ok));
		message(ok, 0x00C, sizeof(ok), 0);
		queue(ok, sizeof(ok));
	}
	z->logged_in = 1;
}

/* another player (0x00D, XiPackets world/server/0x000D) */
/*
 * The head 0x00D and 0x00E share (GP_SERV_POS_HEAD): the place when
 * SendFlg's Position is set, the HideFlag when its General is
 */
static void read_head(struct xi_entity *e, const uint8_t *m)
{
	uint8_t flags = m[10];

	if (flags & 0x01) {
		e->yaw = m[11] * 6.2831853f / 256.0f;
		e->pos[0] = rdf(m + 12);
		e->pos[1] = rdf(m + 16);
		e->pos[2] = rdf(m + 20);
		e->speed = m[28];
		e->speed_base = m[29];
	}
	if (flags & 0x04)
		e->hidden = (m[32] >> 1) & 1;
}

/*
 * An NPC or monster (0x00E, XiPackets world/server/0x000E): after the
 * head, its SubKind (3 bits at +48), then for SubKind 1 the Look it
 * wears, for 0 its model. They are read when SendFlg's Model is set, and
 * until an entity has them: LandSandBoat's monster updates carry the
 * model without setting Model.
 */
static void read_npc(struct xi_zone *z, const uint8_t *m, size_t n)
{
	uint16_t index = rd16(m + 8);
	uint8_t flags = m[10], sub;
	struct xi_entity *e;

	if (n < 52 || index >= XI_ENTITIES)
		return;
	e = &z->entity[index];
	if (flags & 0x20) {
		e->seen = 0;
		return;
	}
	/* another entity in the slot */
	if (e->id != rd32(m + 4))
		e->kind = XI_NONE;
	e->id = rd32(m + 4);
	e->is_player = 0;
	e->seen = 1;
	read_head(e, m);
	if (!(flags & 0x10) && e->kind != XI_NONE &&
	    !(e->kind == XI_MODEL && !e->model))
		return;
	sub = rd16(m + 48) & 7;
	if (sub == 1 && n >= 50 + 18) {
		e->kind = XI_DRESSED;
		for (int k = 0; k < 9; ++k)
			e->look[k] = rd16(m + 50 + 2 * k);
		e->race = (uint8_t)(e->look[0] >> 8);
		e->look[0] &= 0xff;
	} else if (sub == 0) {
		e->kind = XI_MODEL;
		e->model = rd16(m + 50);
	} else {
		e->kind = XI_OTHER;
	}
}

static void read_player(struct xi_zone *z, const uint8_t *m, size_t n)
{
	uint16_t index = rd16(m + 8);
	uint8_t flags = m[10];
	struct xi_entity *e;

	if (n < 106 || index >= XI_ENTITIES)
		return;
	e = &z->entity[index];
	if (flags & 0x20) {
		e->seen = 0;
		return;
	}
	e->id = rd32(m + 4);
	e->is_player = 1;
	e->kind = XI_PLAYER;
	e->seen = 1;
	read_head(e, m);
	if (flags & 0x10) {
		for (int k = 0; k < 9; ++k)
			e->look[k] = rd16(m + 72 + 2 * k);
		e->race = (uint8_t)(e->look[0] >> 8);
		e->look[0] &= 0xff;
	}
	if (flags & 0x08) {
		memcpy(e->name, m + 90, 15);
		e->name[15] = 0;
	}
}

/*
 * A logout or a zone change (0x00B: its kind at +4, 2 for a zone change,
 * then the next zone server's address at +8 and port at +12). Both are
 * taken up by xi_zone_poll, once this packet is acknowledged: a logout
 * ends the zone.
 */
static int read_logout(struct xi_zone *z, const uint8_t *m)
{
	if (m[4] != 2) {
		z->logged_out = 1;
		return 1;
	}
	z->next_ip = (uint32_t)m[8] << 24 | m[9] << 16 | m[10] << 8 | m[11];
	z->next_port = (uint16_t)rd32(m + 12);
	z->changing = 1;
	return 1;
}

/*
 * The next zone: its server, with the key moved on by 2 (its last word, a
 * number), and a login there as at the first
 */
static int change_zone(struct xi_zone *z)
{
	xi_udp_close(z->sock);
	wr32(z->key + 16, rd32(z->key + 16) + 2);
	xi_zone_cipher(&z->cipher, z->key);
	z->ip = z->next_ip ? z->next_ip : z->ip;
	z->port = z->next_port ? z->next_port : z->port;
	z->sent = z->got = 0;
	z->logged_in = z->answered = z->owe_ack = z->changing = 0;
	memset(z->entity, 0, sizeof(z->entity));
	g_queued = 0;
	++z->changes;
	z->sock = xi_udp_open(z->ip, z->port);
	if (z->sock < 0) {
		snprintf(z->err, sizeof(z->err), "no UDP socket to the zone");
		return 0;
	}
	z->last_send_ms = xi_ms();
	if (!send_login(z)) {
		snprintf(z->err, sizeof(z->err), "the login did not go");
		return 0;
	}
	return 1;
}

static int take(struct xi_zone *z, uint8_t *p, size_t n)
{
	uint8_t body[8192];
	uint16_t id = rd16(p);
	uint32_t nbits;
	long len;
	uint8_t sum[16];

	if (n <= HDR + 20)
		return 1;
	xi_blowfish_run(&z->cipher, p + HDR, ((n - HDR) / 4) & ~(size_t)1, 0);
	xi_md5(p + HDR, n - HDR - 16, sum);
	++z->received;
	if (memcmp(sum, p + n - 16, 16)) {
		++z->unreadable; /* another key, or damaged */
		return 1;
	}
	taken(rd16(p + 2));
	if (z->got && (int16_t)(id - z->got) <= 0)
		return 1; /* one we have, sent again */
	z->got = id;
	z->answered = 1;
	z->owe_ack = 1;
	nbits = rd32(p + n - 20);
	len = xi_huffman_decode(z->huffman, p + HDR, n - HDR - 20, nbits, body,
				sizeof(body));
	if (getenv("XI_DEBUG")) {
		fprintf(stderr, "packet %u: %ld bytes:", id, len);
		for (long o = 0; o + 4 <= len && (body[o + 1] & 0xFE);
		     o += (body[o + 1] & 0xFE) * 2)
			fprintf(stderr, " %03X", rd16(body + o) & 0x1FF);
		fprintf(stderr, "\n");
	}
	if (len < 0)
		return 1;
	for (long o = 0; o + 4 <= len;) {
		size_t size = (body[o + 1] & 0xFE) * 2;
		uint16_t type = rd16(body + o) & 0x1FF;

		if (!size || o + (long)size > len)
			break;
		if (type == 0x00A)
			read_login(z, body + o, size);
		else if (type == 0x00D)
			read_player(z, body + o, size);
		else if (type == 0x00E)
			read_npc(z, body + o, size);
		else if (type == 0x00B && !read_logout(z, body + o))
			return 0;
		o += size;
	}
	return 1;
}

int xi_zone_start(struct xi_zone *z, const struct xi_login *l,
		  const struct xi_huffman *h)
{
	memset(z, 0, sizeof(*z));
	z->login = l;
	z->huffman = h;
	z->ip = l->zone_ip;
	z->port = l->zone_port;
	memcpy(z->key, l->zone_key, 20);
	xi_zone_cipher(&z->cipher, z->key);
	g_queued = 0;
	z->sock = xi_udp_open(z->ip, z->port);
	if (z->sock < 0) {
		snprintf(z->err, sizeof(z->err), "no UDP socket to the zone");
		return 0;
	}
	z->last_send_ms = xi_ms();
	if (!send_login(z)) {
		snprintf(z->err, sizeof(z->err), "the login did not go");
		return 0;
	}
	return 1;
}

int xi_zone_poll(struct xi_zone *z, int wait_ms)
{
	static uint64_t heard;
	uint8_t p[MAX_PACKET + 64];
	uint64_t until = xi_ms() + wait_ms;
	long n;

	if (!heard)
		heard = xi_ms();
	/* with no wait, what has come is taken and nothing more waited for */
	do {
		n = xi_udp_recv(z->sock, p, sizeof(p), wait_ms ? 10 : 0);
		/* a socket that fails is as one that is quiet: see the sends */
		if (n > 0) {
			heard = xi_ms();
			if (!take(z, p, (size_t)n))
				return 0;
		}
	} while (wait_ms ? xi_ms() < until : n > 0);
	/* a logout acknowledged, which ends the zone */
	if (z->logged_out) {
		send_packet(z);
		snprintf(z->err, sizeof(z->err), "logged out");
		return 0;
	}
	/* the zone change acknowledged with the old key, then the next zone */
	if (z->changing) {
		send_packet(z);
		heard = xi_ms();
		return change_zone(z);
	}
	if (xi_ms() - heard > SILENCE_MS) {
		if (z->not_sent_in_a_row)
			snprintf(z->err, sizeof(z->err),
				 "packets do not go (error %d)", z->send_error);
		else
			snprintf(z->err, sizeof(z->err),
				 "the zone server went quiet");
		return 0;
	}
	if (z->owe_ack || xi_ms() - z->last_send_ms >= SEND_EVERY_MS) {
		z->owe_ack = 0;
		/* until the server answers, the login goes again */
		if (!z->answered)
			send_login(z), z->last_send_ms = xi_ms();
		else if (!send_packet(z)) {
			/*
			 * UDP loses packets anyway, and the next one carries
			 * what this one did. Wi-Fi that drops for a moment
			 * (ENETDOWN) leaves the socket refusing: it is opened
			 * again each second the sends fail, until the server
			 * has gone quiet (SILENCE_MS).
			 */
			++z->not_sent;
			++z->not_sent_in_a_row;
			z->send_error = xi_sock_error();
			if (xi_ms() - z->reopened_ms >= 1000) {
				z->reopened_ms = xi_ms();
				xi_udp_close(z->sock);
				z->sock = xi_udp_open(z->ip, z->port);
			}
		} else {
			z->not_sent_in_a_row = 0;
		}
	}
	return 1;
}

void xi_zone_say(struct xi_zone *z, const char *text)
{
	uint8_t m[128];
	size_t n = strlen(text), size;

	(void)z;
	if (n > sizeof(m) - 8)
		n = sizeof(m) - 8;
	/* the kind (0, say) at +4, then the text and its zero */
	size = (6 + n + 1 + 3) & ~(size_t)3;
	memset(m, 0, sizeof(m));
	message(m, 0x0B5, size, 0);
	memcpy(m + 6, text, n);
	queue(m, size);
}

void xi_zone_logout(struct xi_zone *z)
{
	uint8_t m[8];

	(void)z;
	/* the kind at +6: 1 for /logout, 3 for /shutdown */
	memset(m, 0, sizeof(m));
	message(m, 0x0E7, sizeof(m), 0);
	m[6] = 3;
	queue(m, sizeof(m));
}

void xi_zone_stop(struct xi_zone *z)
{
	xi_udp_close(z->sock);
	z->sock = -1;
}
