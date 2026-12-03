/* The 3DS's sign-in and zone, shared by xinet.3dsx and the zone viewer. */
#include <stdio.h>
#include <string.h>
#include <sys/stat.h>

#include <3ds.h>

#include "account.h"
#include "session.h"

static const char NO_SIGNIN[] = "no sign-in given";

/* text from the keyboard; 0 when cancelled */
static int type_in(const char *hint, int secret, char *out, size_t n)
{
	SwkbdState k;

	swkbdInit(&k, SWKBD_TYPE_NORMAL, 2, (int)n - 1);
	swkbdSetHintText(&k, hint);
	if (secret)
		swkbdSetPasswordMode(&k, SWKBD_PASSWORD_HIDE_DELAY);
	swkbdSetValidation(&k, SWKBD_NOTEMPTY_NOTBLANK, 0, 0);
	return swkbdInputText(&k, out, n) == SWKBD_BUTTON_CONFIRM;
}

/* a yes or no on the keyboard's two buttons, nothing typed */
static int ask_remember(void)
{
	SwkbdState k;
	char none[2];

	swkbdInit(&k, SWKBD_TYPE_NORMAL, 2, 1);
	swkbdSetHintText(&k, "Remember the sign-in on this console?");
	swkbdSetButton(&k, SWKBD_BUTTON_LEFT, "No", false);
	swkbdSetButton(&k, SWKBD_BUTTON_RIGHT, "Yes", true);
	return swkbdInputText(&k, none, sizeof(none)) == SWKBD_BUTTON_RIGHT;
}

void net_settings(struct net_settings *s)
{
	FILE *f;
	char line[200];

	mkdir(NET_DIR, 0777);
	f = fopen(NET_DIR "/net.txt", "r");
	snprintf(s->server, sizeof(s->server), "play.catseyexi.com");
	snprintf(s->version, sizeof(s->version), "30251227_0");
	s->loader[0] = 2;
	s->loader[1] = 0;
	s->loader[2] = 0;
	if (!f) {
		f = fopen(NET_DIR "/net.txt", "w");
		if (f) {
			fprintf(f, "server=%s\nversion=%s\nloader=2.0.0\n",
				s->server, s->version);
			fclose(f);
		}
		return;
	}
	while (fgets(line, sizeof(line), f)) {
		line[strcspn(line, "\r\n")] = 0;
		if (!strncmp(line, "server=", 7))
			snprintf(s->server, sizeof(s->server), "%.127s",
				 line + 7);
		else if (!strncmp(line, "version=", 8))
			snprintf(s->version, sizeof(s->version), "%.15s",
				 line + 8);
		else if (!strncmp(line, "loader=", 7))
			sscanf(line + 7, "%d.%d.%d", &s->loader[0],
			       &s->loader[1], &s->loader[2]);
	}
	fclose(f);
}

int net_server(struct xi_server *server, const struct net_settings *s)
{
	if (!xi_resolve(s->server, &server->ip))
		return 0;
	server->auth_port = 54231;
	server->data_port = 54230;
	server->view_port = 54001;
	memcpy(server->loader, s->loader, sizeof(s->loader));
	snprintf(server->client_version, sizeof(server->client_version), "%s",
		 s->version);
	return 1;
}

int net_huffman(struct xi_huffman *h)
{
	static uint8_t table[2048];
	FILE *f = fopen(NET_DIR "/compress.dat", "rb");
	int ok;

	if (!f)
		return 0;
	ok = fread(table, 1, sizeof(table), f) == sizeof(table) &&
	     xi_huffman_init(h, table);
	fclose(f);
	return ok;
}

int net_join(struct xi_login *l, struct xi_zone *z, const struct xi_huffman *h,
	     char *err, size_t errn)
{
	struct net_settings s;
	/* one typed in, kept until the app closes for signing in again */
	static char typed_user[64], typed_password[64];
	char user[64] = { 0 }, password[64] = { 0 };
	int ok, remembered, typed = 0;

	net_settings(&s);
	/* none here, or sealed to another console (an emulator's): ask */
	remembered = account_load(NET_DIR "/account.bin", user, sizeof(user),
				  password, sizeof(password));
	if (!remembered && typed_user[0]) {
		memcpy(user, typed_user, sizeof(user));
		memcpy(password, typed_password, sizeof(password));
		remembered = 1;
	} else if (!remembered) {
		typed = 1;
	}
	if (typed && (!type_in("Name", 0, user, sizeof(user)) ||
		      !type_in("Password", 1, password, sizeof(password)))) {
		memset(password, 0, sizeof(password));
		snprintf(err, errn, "%s", NO_SIGNIN);
		return 0;
	}
	memset(l, 0, sizeof(*l));
	if (!net_server(&l->server, &s)) {
		memset(password, 0, sizeof(password));
		snprintf(err, errn, "%s does not resolve", s.server);
		return 0;
	}
	ok = xi_signin(l, user, password, err, errn);
	if (ok && typed) {
		memcpy(typed_user, user, sizeof(user));
		memcpy(typed_password, password, sizeof(password));
		if (ask_remember())
			account_save(NET_DIR "/account.bin", user, password);
	}
	memset(password, 0, sizeof(password));
	if (!ok || !xi_select(l, 0, err, errn))
		return 0;
	if (!xi_zone_start(z, l, h)) {
		snprintf(err, errn, "%s", z->err);
		return 0;
	}
	return 1;
}
