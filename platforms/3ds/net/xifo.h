/*
 * XI: Forever Offline's service for the 3DS (tools/forever_offline_menu.py
 * on the PC): the launcher's Squad and Hardcore pages. One JSON object a
 * line each way over TCP, each request carrying the account's name and
 * password.
 */
#pragma once

#include <stddef.h>
#include <stdint.h>

#define XIFO_PORT 54290

/* whether the server at ip runs the service, asked within wait_ms */
int xifo_hello(uint32_t ip, int wait_ms);
/* which step of the last request failed, for the log */
const char *xifo_why(void);
/*
 * One request: fields is the JSON object's inside past the sign-in, such
 * as "\"do\":\"squad\",\"char\":4". 1 with the answer in reply, or 0 with
 * the service's words (or why there was no answer) in err.
 */
int xifo_ask(uint32_t ip, const char *user, const char *password,
	     const char *fields, char *reply, size_t n, char *err, size_t errn);
