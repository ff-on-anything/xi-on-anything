/*
 * The 3DS client's network code (xinet), tried on the PC:
 *
 *   xinet_test <server> <user> <password> <compress.dat> <version>
 *              [character] [seconds] [loader version]
 *
 * (a password of - asks for it, without showing it). The version is the
 * game's, as its patch.ver carries it once deciphered ("30251227_0",
 * tools/version/newbuild.py patch_ver_version).
 *
 * signs in, lists the characters, enters the zone with one (the first by
 * default), and prints where it is and the players the server tells of.
 * tools/build_3ds.py net-test builds it.
 */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#if defined(_WIN32)
#include <conio.h>
#endif

#include "xinet.h"

static const char USAGE[] =
	"xinet_test <server> <user> <password> <compress.dat> <version> [character] [seconds] [loader version]";

/* a password typed without echo */
static void read_secret(const char *prompt, char *out, size_t n)
{
	size_t o = 0;

	fprintf(stderr, "%s", prompt);
#if defined(_WIN32)
	for (int c; (c = _getch()) != '\r' && c != '\n' && c != EOF;) {
		if (c == '\b') {
			o -= o > 0;
			continue;
		}
		if (o + 1 < n)
			out[o++] = (char)c;
	}
	out[o] = 0;
#else
	if (!fgets(out, (int)n, stdin))
		out[0] = 0;
	out[strcspn(out, "\r\n")] = 0;
#endif
	fprintf(stderr, "\n");
}

static int read_file(const char *path, void *p, size_t n)
{
	FILE *f = fopen(path, "rb");
	size_t got;

	if (!f)
		return -1;
	got = fread(p, 1, n, f);
	fclose(f);
	return (int)got;
}

/*
 * XI_MENUS=1: asks the static server for each kind of menu
 * (tools/replay/menutest3ds.py) and works each one as a player would,
 * printing what came
 */
static void try_menus(struct xi_zone *z, const struct xi_login *l)
{
	static uint32_t menus, opens, results, sales, chats, unread, shops;
	static int asked, sold;
	struct xi_ah_item items[32];
	struct xi_ah_sold last[10];
	char err[96];
	int n;

	if (!asked && z->logged_in) {
		xi_zone_say(z, 0, "!menu all");
		asked = 1;
	}
	for (; unread != z->nunhandled; ++unread)
		printf("not read: %03X, %u bytes\n",
		       z->unhandled[unread % XI_UNHANDLED].type,
		       z->unhandled[unread % XI_UNHANDLED].size);
	for (; chats != z->nchats; ++chats)
		printf("chat %u %s: %s\n", z->chat[chats % XI_CHATS].kind,
		       z->chat[chats % XI_CHATS].name,
		       z->chat[chats % XI_CHATS].text);
	if (z->shop_opens != shops) {
		shops = z->shop_opens;
		printf("shop: %u items\n", z->nshop);
	}
	if (z->menus != menus) {
		menus = z->menus;
		printf("custom menu \"%s\":", z->menu_title);
		for (int i = 0; i < z->nmenu_options; ++i)
			printf(" \"%s\"", z->menu_option[i]);
		printf("\n");
		xi_zone_menu_answer(z, z->nmenu_options ? z->menu_option[1] :
							  NULL);
	}
	if (z->auc.opens != opens) {
		opens = z->auc.opens;
		printf("auction: open\n");
		xi_zone_auction(z, XI_AUC_OPEN, -1, 0, 0, 0, 0);
		n = xi_search_ah_items(l, 3, items, 32, err, sizeof(err));
		printf("auction: category 3, %d items%s%s\n", n,
		       n < 0 ? ": " : "", n < 0 ? err : "");
		for (int i = 0; i < n; ++i)
			printf("  item %u: %lu single, %lu stacks\n",
			       items[i].item, (unsigned long)items[i].singles,
			       (unsigned long)items[i].stacks);
		if (n > 0) {
			int k = xi_search_ah_sold(l, items[0].item, 1, last, 10,
						  err, sizeof(err));

			printf("auction: %d sales of %u%s%s\n", k,
			       items[0].item, k < 0 ? ": " : "",
			       k < 0 ? err : "");
			for (int i = 0; i < k; ++i)
				printf("  %lu gil, %s to %s\n",
				       (unsigned long)last[i].price,
				       last[i].seller, last[i].buyer);
		}
		/* each step waits for the answer to the one before */
		xi_zone_auction(z, XI_AUC_BID, 0, 150, 4509, 0, 0);
	}
	if (z->auc.results != results) {
		results = z->auc.results;
		printf("auction: command %02X slot %d result %u item %u price %lu fee %lu\n",
		       z->auc.command, z->auc.slot, z->auc.result, z->auc.item,
		       (unsigned long)z->auc.price, (unsigned long)z->auc.fee);
		if (z->auc.command == XI_AUC_BID)
			xi_zone_auction(z, XI_AUC_ASK_FEE, -1, 500, 4509, 1, 0);
		if (z->auc.command == XI_AUC_ASK_FEE && z->auc.result == 1 &&
		    !sold) {
			sold = 1;
			xi_zone_auction(z, XI_AUC_SELL, 1, 500, 4509, 1, 0);
		}
		if (z->auc.command == XI_AUC_SELL)
			xi_zone_auction(z, XI_AUC_CANCEL, 0, 0, 0, 0, 0);
	}
	if (z->auc.sales != sales) {
		sales = z->auc.sales;
		for (int i = 0; i < XI_SALE_SLOTS; ++i)
			if (z->auc.sale[i].stat)
				printf("  on sale in %d: %u for %lu (%u)\n", i,
				       z->auc.sale[i].item,
				       (unsigned long)z->auc.sale[i].price,
				       z->auc.sale[i].count);
	}
}

int main(int argc, char **argv)
{
	static struct xi_login l;
	static struct xi_zone z;
	static struct xi_huffman h;
	uint8_t table[2048];
	char err[300], ver[32] = { 0 }, password[128];
	int which = argc > 6 ? atoi(argv[6]) : 0;
	int seconds = argc > 7 ? atoi(argv[7]) : 20;
	uint64_t until;

	if (argc < 6) {
		fprintf(stderr, "usage: %s\n", USAGE);
		return 2;
	}
	if (read_file(argv[4], table, sizeof(table)) != 2048 ||
	    !xi_huffman_init(&h, table)) {
		fprintf(stderr, "%s: not a 2048-byte Huffman table\n", argv[4]);
		return 1;
	}
	if (strlen(argv[5]) < 8 || strlen(argv[5]) >= sizeof(ver)) {
		fprintf(stderr, "%s: not a version like 30251227_0\n", argv[5]);
		return 1;
	}
	snprintf(ver, sizeof(ver), "%s", argv[5]);
	if (!xi_resolve(argv[1], &l.server.ip)) {
		fprintf(stderr, "%s: no such server\n", argv[1]);
		return 1;
	}
	l.server.auth_port = 54231;
	l.server.data_port = 54230;
	l.server.view_port = 54001;
	l.server.loader[0] = 2;
	l.server.loader[1] = 2;
	if (argc > 8)
		sscanf(argv[8], "%d.%d.%d", &l.server.loader[0],
		       &l.server.loader[1], &l.server.loader[2]);
	snprintf(l.server.client_version, sizeof(l.server.client_version), "%s",
		 ver);

	if (!strcmp(argv[3], "-"))
		read_secret("password: ", password, sizeof(password));
	else
		snprintf(password, sizeof(password), "%s", argv[3]);
	if (!xi_signin(&l, argv[2], password, err, sizeof(err))) {
		fprintf(stderr, "sign-in: %s\n", err);
		return 1;
	}
	printf("signed in: account %u, loader %d.%d.%d, %d characters\n",
	       l.account, l.server.loader[0], l.server.loader[1],
	       l.server.loader[2], l.ncharacters);
	for (int i = 0; i < l.ncharacters; ++i) {
		const struct xi_character *c = &l.characters[i];

		printf("  %d: %s (id %u), race %u, zone %u, look", i, c->name,
		       c->id, c->race, c->zone);
		for (int k = 0; k < 8; ++k)
			printf(" %x", c->look[k]);
		printf("\n");
	}
	if (!xi_select(&l, which, err, sizeof(err))) {
		fprintf(stderr, "select: %s\n", err);
		return 1;
	}
	if (getenv("XI_DEBUG")) {
		fprintf(stderr, "zone key ");
		for (int i = 0; i < 20; ++i)
			fprintf(stderr, "%02x", l.zone_key[i]);
		fprintf(stderr, "\n");
	}
	printf("zone server %u.%u.%u.%u:%u\n", l.zone_ip >> 24,
	       (l.zone_ip >> 16) & 255, (l.zone_ip >> 8) & 255, l.zone_ip & 255,
	       l.zone_port);
	if (!xi_zone_start(&z, &l, &h)) {
		fprintf(stderr, "zone: %s\n", z.err);
		return 1;
	}
	until = xi_ms() + (uint64_t)seconds * 1000;
	while (xi_ms() < until) {
		int logged = z.logged_in;

		if (!xi_zone_poll(&z, 100)) {
			fprintf(stderr,
				"zone: %s (%u packets, %u unreadable)\n", z.err,
				z.received, z.unreadable);
			return 1;
		}
		if (getenv("XI_MENUS"))
			try_menus(&z, &l);
		if (z.logged_in && !logged)
			printf("in zone %u at %.2f %.2f %.2f\n", z.zone,
			       z.pos[0], z.pos[1], z.pos[2]);
	}
	for (int i = 0; i < XI_ENTITIES; ++i) {
		const struct xi_entity *e = &z.entity[i];

		if (!e->seen || !e->is_player)
			continue;
		printf("  player %d %s race %u at %.2f %.2f %.2f look", i,
		       e->name, e->race, e->pos[0], e->pos[1], e->pos[2]);
		for (int k = 0; k < 9; ++k)
			printf(" %x", e->look[k]);
		printf("\n");
	}
	printf("we are job %u level %u / %u %u: HP %lu of %ld, MP %lu, TP %lu\n",
	       z.stats.job, z.stats.level, z.stats.sub_job, z.stats.sub_level,
	       (unsigned long)z.hp, (long)z.stats.hp_max, (unsigned long)z.mp,
	       (unsigned long)z.tp);
	printf("%u packets from the zone server, %u our key could not open%s\n",
	       z.received, z.unreadable,
	       z.logged_in ? "" : "; never in the zone");
	xi_zone_stop(&z);
	return 0;
}
