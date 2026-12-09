/* The Forever Offline service's client (xifo.h) */
#include <stdio.h>
#include <string.h>

#include "json.h"
#include "xifo.h"
#include "xinet_sock.h"

/*
 * A request's answer. Most only read the database, but a visit waits for
 * the friend's world: up to a minute to arrive, and more to come home.
 */
#define XIFO_WAIT_MS 120000
/* the service answered hello at sign-in, so it takes a connection fast */
#define XIFO_CONNECT_MS 3000

/* one line of answer into reply; 1 when it came whole */
static int read_line(struct xi_conn *c, char *reply, size_t n, int wait_ms)
{
	size_t got = 0;

	while (got + 1 < n) {
		long r = xi_conn_recv(c, reply + got, n - 1 - got, wait_ms);
		char *end;

		if (r <= 0)
			return 0;
		got += (size_t)r;
		reply[got] = 0;
		end = strchr(reply, '\n');
		if (end) {
			*end = 0;
			return 1;
		}
	}
	return 0;
}

static int ask(uint32_t ip, const char *request, char *reply, size_t n,
	       int wait_ms)
{
	struct xi_conn c;
	int ok;

	if (!xi_conn_try(&c, ip, XIFO_PORT,
			 wait_ms < XIFO_CONNECT_MS ? wait_ms : XIFO_CONNECT_MS))
		return 0;
	ok = xi_conn_send(&c, request, strlen(request)) &&
	     read_line(&c, reply, n, wait_ms);
	xi_conn_close(&c);
	return ok;
}

int xifo_hello(uint32_t ip, int wait_ms)
{
	char reply[256];

	return ask(ip, "{\"do\":\"hello\"}\n", reply, sizeof(reply), wait_ms) &&
	       json_true(reply, "ok");
}

int xifo_ask(uint32_t ip, const char *user, const char *password,
	     const char *fields, char *reply, size_t n, char *err, size_t errn)
{
	char u[80], p[160], request[1024];
	int ok;

	json_string(u, sizeof(u), user);
	json_string(p, sizeof(p), password);
	snprintf(request, sizeof(request),
		 "{\"v\":1,\"user\":%s,\"password\":%s,%s}\n", u, p, fields);
	ok = ask(ip, request, reply, n, XIFO_WAIT_MS);
	memset(p, 0, sizeof(p));
	memset(request, 0, sizeof(request));
	if (!ok) {
		snprintf(err, errn,
			 "The Forever Offline service did not answer.");
		return 0;
	}
	if (json_true(reply, "ok"))
		return 1;
	if (!json_str(reply, "error", err, errn))
		snprintf(err, errn, "The service refused.");
	return 0;
}
