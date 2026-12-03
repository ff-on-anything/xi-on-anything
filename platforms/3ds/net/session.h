/*
 * The 3DS's sign-in and zone (session.c), shared by xinet.3dsx and the
 * zone viewer: the settings and files in NET_DIR (net_main.c lists them).
 */
#pragma once

#include "xinet.h"

#define NET_DIR "sdmc:/3ds/xinet"

struct net_settings {
	char server[128];
	char version[16];
	int loader[3];
};

/* NET_DIR/net.txt, written with CatsEyeXI's settings when there is none */
void net_settings(struct net_settings *s);
/* The server's address and ports; 0 when its name does not resolve */
int net_server(struct xi_server *server, const struct net_settings *s);
/* NET_DIR/compress.dat; 0 when it is not there */
int net_huffman(struct xi_huffman *h);

/*
 * Signs in with the sign-in remembered on this console (account.c), or
 * one typed on the keyboard when there is none, picks the first character
 * and enters its zone. 1, or 0 with a message in err.
 */
int net_join(struct xi_login *l, struct xi_zone *z, const struct xi_huffman *h,
	     char *err, size_t errn);
