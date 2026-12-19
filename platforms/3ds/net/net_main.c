/*
 * The network client on the 3DS (xinet.3dsx): signs in to a LandSandBoat
 * server, enters the zone with a character and lists the players there,
 * on the top screen.
 *
 * Its files are in sdmc:/3ds/xinet/:
 *   net.txt       the server, the game's version and the loader version
 *                 (written with CatsEyeXI's the first time)
 *   compress.dat  the zone protocol's Huffman table (a LandSandBoat
 *                 install's res/compress.dat)
 *   account.bin   the sign-in, when it is remembered (account.c: sealed
 *                 to this console)
 *   log.txt       this run's messages, and every 5 seconds in the zone
 *                 where we are and who is there (never the password)
 *
 * The first time, the keyboard asks for the name and the password, and A
 * remembers them. In the zone, X and Y together forget them, START quits.
 * Neither L, R, SELECT nor the D-pad's down is used: they open Rosalina.
 */
#include <malloc.h>
#include <stdarg.h>
#include <sys/stat.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include <3ds.h>

#include "account.h"
#include "session.h"
#include "xinet.h"

#define DIR NET_DIR
#define SOC_SIZE 0x100000

static const char NO_TABLE[] =
	"No " DIR "/compress.dat (a LandSandBoat install's res/compress.dat).";

static FILE *g_log;
static uint64_t g_start;

/* a line to the log only, after the seconds since the start */
static void note(const char *fmt, ...)
{
	va_list a;

	if (!g_log)
		return;
	fprintf(g_log, "%7.2f ", (xi_ms() - g_start) / 1000.0);
	va_start(a, fmt);
	vfprintf(g_log, fmt, a);
	va_end(a);
	fputc('\n', g_log);
	fflush(g_log);
}

/* a line to the screen and the log */
static void say(const char *fmt, ...)
{
	char line[400];
	va_list a;

	va_start(a, fmt);
	vsnprintf(line, sizeof(line), fmt, a);
	va_end(a);
	printf("%s\n", line);
	note("%s", line);
}

static void wait_start(const char *msg)
{
	say("");
	say("%s", msg);
	printf("START quits.\n");
	while (aptMainLoop()) {
		hidScanInput();
		if (hidKeysDown() & KEY_START)
			break;
		gspWaitForVBlank();
	}
}

/* A or B: 1 for A */
static int ask(const char *question)
{
	printf("%s (A yes, B no)\n", question);
	while (aptMainLoop()) {
		u32 down;

		hidScanInput();
		down = hidKeysDown();
		if (down & KEY_A)
			return 1;
		if (down & KEY_B)
			return 0;
		gspWaitForVBlank();
	}
	return 0;
}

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

static int pick(const struct xi_login *l)
{
	int which = 0;

	if (l->ncharacters == 1)
		return 0;
	printf("Left and right choose, A enters.\n");
	while (aptMainLoop()) {
		u32 down;

		hidScanInput();
		down = hidKeysDown();
		if (down & KEY_DLEFT)
			which = (which + l->ncharacters - 1) % l->ncharacters;
		if (down & KEY_DRIGHT)
			which = (which + 1) % l->ncharacters;
		if (down & KEY_A)
			return which;
		if (down & KEY_START)
			return -1;
		printf("\x1b[30;0H> %-16s\x1b[K", l->characters[which].name);
		gspWaitForVBlank();
	}
	return -1;
}

/* where we are and who is there, to the log */
static void log_zone(const struct xi_zone *z)
{
	note("zone %u at %.2f %.2f %.2f", z->zone, z->pos[0], z->pos[1],
	     z->pos[2]);
	note("%lu packets, %lu unreadable, %lu of ours lost (error %d)",
	     z->received, z->unreadable, z->not_sent, z->send_error);
	for (int i = 0; i < XI_ENTITIES; ++i) {
		const struct xi_entity *e = &z->entity[i];
		char look[64];
		size_t o = 0;

		if (!e->seen || !e->is_player)
			continue;
		for (int k = 0; k < 9; ++k)
			o += snprintf(look + o, sizeof(look) - o, " %x",
				      e->look[k]);
		note("  player %d %s race %u at %.2f %.2f %.2f look%s", i,
		     e->name, e->race, e->pos[0], e->pos[1], e->pos[2], look);
	}
}

static void show(const struct xi_zone *z)
{
	int shown = 0, players = 0;

	printf("\x1b[2J\x1b[0;0H");
	printf("zone %u at %.1f %.1f %.1f\n", z->zone, z->pos[0], z->pos[1],
	       z->pos[2]);
	printf("%lu packets, %lu unreadable, %lu of ours lost (error %d)\n\n",
	       z->received, z->unreadable, z->not_sent, z->send_error);
	for (int i = 0; i < XI_ENTITIES; ++i)
		players += z->entity[i].seen && z->entity[i].is_player;
	printf("%d players:\n", players);
	for (int i = 0; i < XI_ENTITIES && shown < 22; ++i) {
		const struct xi_entity *e = &z->entity[i];

		if (!e->seen || !e->is_player)
			continue;
		printf(" %-15s race %u at %.0f %.0f %.0f\n", e->name, e->race,
		       e->pos[0], e->pos[1], e->pos[2]);
		++shown;
	}
	printf("\x1b[29;0HX and Y forget the sign-in, START quits.");
}

static void run(void)
{
	static struct xi_login l;
	static struct xi_zone z;
	static struct xi_huffman h;
	struct net_settings s;
	char user[64] = { 0 }, password[64] = { 0 }, err[300];
	int remembered, which;
	uint64_t drawn = 0, logged = 0;

	net_settings(&s);
	if (!net_huffman(&h)) {
		wait_start(NO_TABLE);
		return;
	}
	remembered = account_load(DIR "/account.bin", user, sizeof(user),
				  password, sizeof(password));
	if (!remembered) {
		if (!type_in("Name", 0, user, sizeof(user)) ||
		    !type_in("Password", 1, password, sizeof(password)))
			return;
		if (ask("Remember the sign-in on this console?") &&
		    !account_save(DIR "/account.bin", user, password))
			say("It could not be saved.");
	}
	say("Signing in to %s as %s...", s.server, user);
	if (!net_server(&l.server, &s)) {
		wait_start("The server's name does not resolve.");
		return;
	}
	if (!xi_signin(&l, user, password, err, sizeof(err))) {
		memset(password, 0, sizeof(password));
		wait_start(err);
		return;
	}
	memset(password, 0, sizeof(password));
	for (int i = 0; i < l.ncharacters; ++i)
		say("  %s (race %u, zone %u)", l.characters[i].name,
		    l.characters[i].race, l.characters[i].zone);
	which = pick(&l);
	if (which < 0)
		return;
	if (!xi_select(&l, which, err, sizeof(err))) {
		wait_start(err);
		return;
	}
	say("Entering the zone...");
	if (!xi_zone_start(&z, &l, &h)) {
		wait_start(z.err);
		return;
	}
	while (aptMainLoop()) {
		u32 down;

		hidScanInput();
		down = hidKeysDown();
		if (down & KEY_START)
			break;
		/* X and Y together: not a button Rosalina's menu uses */
		if ((hidKeysHeld() & (KEY_X | KEY_Y)) == (KEY_X | KEY_Y)) {
			remove(DIR "/account.bin");
			break;
		}
		if (!xi_zone_poll(&z, 30)) {
			wait_start(z.err);
			break;
		}
		if (z.logged_in && xi_ms() - drawn > 1000) {
			show(&z);
			drawn = xi_ms();
		}
		if (z.logged_in && xi_ms() - logged > 5000) {
			log_zone(&z);
			logged = xi_ms();
		}
		gfxFlushBuffers();
		gfxSwapBuffers();
	}
	xi_zone_stop(&z);
}

int main(void)
{
	u32 *soc = memalign(0x1000, SOC_SIZE);

	gfxInitDefault();
	consoleInit(GFX_TOP, NULL);
	mkdir(DIR, 0777);
	g_log = fopen(DIR "/log.txt", "w");
	g_start = xi_ms();
	say("xi-on-anything network client");
	if (R_FAILED(psInit())) {
		wait_start("The ps:ps service is not reachable.");
	} else if (!soc || R_FAILED(socInit(soc, SOC_SIZE))) {
		wait_start("The network service did not start.");
	} else {
		run();
		socExit();
	}
	psExit();
	gfxExit();
	return 0;
}
