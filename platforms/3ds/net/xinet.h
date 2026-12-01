/*
 * A FINAL FANTASY XI network client for the 3DS viewer, also built on the
 * PC to test it (tools/build_3ds.py net-test). It speaks to a
 * LandSandBoat server as the game does: the sign-in (xinet_lobby.c), then
 * the zone (xinet_zone.c).
 *
 * The protocol follows LandSandBoat's server (src/login, src/map),
 * xiloader and atom0s's XiPackets, as tools/replay/staticserver.py does
 * from the server's side.
 */
#pragma once

#include <stddef.h>
#include <stdint.h>

/* --- crypto (xinet_crypto.c) --- */

void xi_md5(const void *data, size_t n, uint8_t out[16]);

/* FFXI's Blowfish, whose round function differs from the standard one */
struct xi_blowfish {
	uint32_t p[18], s[1024];
};

/* The cipher of a zone key: MD5 of its 20 bytes, cut at the first zero */
void xi_zone_cipher(struct xi_blowfish *bf, const uint8_t key[20]);
/* ECB over the words (an even count) at p, in place */
void xi_blowfish_run(const struct xi_blowfish *bf, uint8_t *p, size_t words,
		     int encipher);

/*
 * The zone protocol's compression: a fixed prefix code a byte, from the
 * 2048-byte table every LandSandBoat install has as res/compress.dat
 */
struct xi_huffman {
	uint32_t code[256];
	uint8_t bits[256];
	/* the decoding trie: children at 2n and 2n + 1, a leaf 0x8000 | b */
	uint16_t node[2 * 512];
	int nodes;
};

int xi_huffman_init(struct xi_huffman *h, const uint8_t table[2048]);
/* The encoded bytes (a 1, then the bits) and their length in bits + 8 */
size_t xi_huffman_encode(const struct xi_huffman *h, const uint8_t *in,
			 size_t n, uint8_t *out, size_t cap, uint32_t *nbits);
/* The decoded length, or -1 */
long xi_huffman_decode(const struct xi_huffman *h, const uint8_t *in, size_t n,
		       uint32_t nbits, uint8_t *out, size_t cap);

/* --- the sign-in (xinet_lobby.c) --- */

struct xi_server {
	uint32_t ip; /* IPv4, host byte order */
	uint16_t auth_port, data_port, view_port; /* 54231, 54230, 54001 */
	/*
	 * the loader version signed in with, changed when the server names
	 * another; 3 and up speak TLS on the data and view ports too
	 */
	int loader[3];
	/* the game's version, as patch.ver carries it ("30251226_0") */
	char client_version[16];
};

struct xi_character {
	uint32_t id;
	uint16_t world_id;
	char name[16];
	uint8_t race;
	uint16_t zone;
	uint16_t look[9];
};

struct xi_login {
	struct xi_server server;
	uint32_t account;
	uint8_t hash[16]; /* the session hash the auth port gives */
	int ncharacters;
	struct xi_character characters[16];
	/* after xi_select: where the zone is, and its key */
	uint32_t zone_ip;
	uint16_t zone_port;
	uint8_t zone_key[20];
	uint32_t character;
	/* the lobby's key counter (xinet_lobby.c), and its connections */
	uint32_t counter;
	void *data, *view;
};

/* Signs in and lists the characters; 1, or 0 with a message in err */
int xi_signin(struct xi_login *l, const char *user, const char *password,
	      char *err, size_t errn);
/* Picks a character; 1, or 0 with a message */
int xi_select(struct xi_login *l, int which, char *err, size_t errn);

/* --- the zone (xinet_zone.c) --- */

#define XI_ENTITIES 2048

/* what an entity is (xi_entity's kind) */
enum {
	XI_NONE,
	XI_PLAYER, /* 0x00D */
	XI_DRESSED, /* 0x00E SubKind 1: an NPC in player gear (race, Look) */
	XI_MODEL, /* 0x00E SubKind 0: an NPC or monster of one model */
	XI_OTHER, /* 0x00E's other kinds: doors, ships, and the like */
};

struct xi_entity {
	uint32_t id;
	uint8_t seen; /* 1 while the server keeps sending it */
	uint8_t race;
	uint8_t is_player;
	uint8_t kind;
	uint8_t hidden; /* Flags1's HideFlag: not to be drawn */
	uint16_t model; /* XI_MODEL's */
	uint16_t look[9];
	float pos[3]; /* x, height, z */
	float yaw; /* radians */
	/* how fast it moves (units a second, times 10) and its motions play */
	uint8_t speed, speed_base;
	char name[16];
};

struct xi_zone {
	const struct xi_login *login;
	const struct xi_huffman *huffman;
	intptr_t sock;
	uint32_t ip;
	uint16_t port;
	uint8_t key[20];
	struct xi_blowfish cipher;
	uint16_t sent; /* our last packet's number */
	uint16_t got; /* the server's last packet we took */
	int logged_in;
	/*
	 * the server has answered the login: from then on, packets of ours
	 * acknowledge its packets, instead of the login going again
	 */
	int answered;
	/* a packet of the server's taken and not yet acknowledged */
	int owe_ack;
	uint64_t last_send_ms;
	/* a zone change the server asked for (0x00B), and the changes made */
	int changing;
	uint32_t next_ip;
	uint16_t next_port;
	uint32_t changes;
	int logged_out; /* the server's logout (0x00B), to acknowledge */
	/* where we are */
	uint16_t zone;
	float pos[3];
	float yaw;
	uint8_t speed, speed_base; /* as xi_entity's */
	uint16_t self_index;
	struct xi_entity entity[XI_ENTITIES];
	/* packets the server sent, and those our key could not open */
	uint32_t received, unreadable;
	/* our packets the socket refused, in all and in a row; its error */
	uint32_t not_sent, not_sent_in_a_row;
	int send_error;
	uint64_t reopened_ms; /* when the socket was last opened again */
	char err[160];
};

/* Logs in to the zone the lobby gave; 1, or 0 with z->err */
int xi_zone_start(struct xi_zone *z, const struct xi_login *l,
		  const struct xi_huffman *h);
/*
 * Takes what the server sent within wait_ms and answers it, and sends our
 * position now and then. 1 while the zone lasts, 0 with z->err when it
 * ends.
 */
int xi_zone_poll(struct xi_zone *z, int wait_ms);
/* Says a line of chat (0x0B5), with our next packet */
void xi_zone_say(struct xi_zone *z, const char *text);
/*
 * Asks to log out (0x0E7, as /shutdown). The server answers with its
 * logout, at once or after a countdown that moving cancels, and then
 * xi_zone_poll returns 0 with "logged out".
 */
void xi_zone_logout(struct xi_zone *z);
void xi_zone_stop(struct xi_zone *z);

/* --- the platform (xinet_sock.c) --- */

uint64_t xi_ms(void);
int xi_resolve(const char *name, uint32_t *ip);
