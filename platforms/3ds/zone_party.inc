/*
 * Part of zone_main.c, which includes it:
 * the pool, fishing, party cards and tabs.
 */

/* the pool's slots that hold an item, in order */
static int pool_slots(u8 *slots)
{
	int n = 0;

	for (int i = 0; i < XI_POOL; ++i)
		if (g_zone.pool[i].item)
			slots[n++] = (u8)i;
	return n;
}

/* whether our party is in an alliance: a member in another party */
static int in_alliance(void)
{
	for (int i = 0; i < g_zone.nmembers; ++i)
		if (g_zone.member[i].party != our_party())
			return 1;
	return 0;
}

/* the Party page's Leave Alliance row: its leader may take it out */
static int leave_alliance_row(void)
{
	return in_alliance() && we_lead();
}

/*
 * what row k is: 0 Seek, 1 Leave, 2 a pool item, 3 a member, 4 Leave
 * Alliance; and which
 */
static int party_kind(int k, int *which)
{
	u8 slots[XI_POOL];
	int in_party = g_zone.nmembers > 1, npool = pool_slots(slots);

	*which = 0;
	if (k == 0)
		return 0;
	if (k == 1)
		return 5;
	if (in_party && k == 2)
		return 1;
	k -= 2 + in_party;
	if (leave_alliance_row() && k-- == 0)
		return 4;
	if (k < npool) {
		*which = slots[k];
		return 2;
	}
	*which = k - npool;
	return 3;
}

static void pf_ask_list(void)
{
	u8 m[XI_PF_ASK] = { 0 };

	m[4] = PF_REFRESH;
	xi_zone_pf(&g_zone, m);
	if (g_pf_state != PF_ON) {
		g_pf_state = PF_ASKED;
		g_pf_asked = osGetTime();
	}
}

/* the listings' page, the server asked for them again */
static void pf_open(void)
{
	g_pf_tries = 0;
	pf_ask_list();
	page_leave();
	page_enter(MAIN_PF);
}

static int pf_page(int page)
{
	return page == MAIN_PF || page == MAIN_PF_REG;
}

static int pf_shown(const struct pf_entry *e)
{
	return !g_pf_cat || e->cat == g_pf_cat;
}

/* the k-th listing of the category shown, or NULL */
static const struct pf_entry *pf_nth(int k)
{
	for (int i = 0; i < g_npf; ++i)
		if (pf_shown(&g_pf[i]) && k-- == 0)
			return &g_pf[i];
	return NULL;
}

enum { PFL_SHOW, PFL_LISTING, PFL_REFRESH, PFL_ROWS };
enum {
	PFR_KIND,
	PFR_CAT,
	PFR_ROLE,
	PFR_AUTO,
	PFR_MIN,
	PFR_COMMENT,
	PFR_GO,
	PFR_ROWS
};

static int pf_rows(void)
{
	int n = 0;

	if (g_main == MAIN_PF_REG)
		return PFR_ROWS;
	for (int i = 0; i < g_npf; ++i)
		n += pf_shown(&g_pf[i]);
	/* none: a row saying why */
	return PFL_ROWS + (n ? n : 1);
}

static void pf_row(int k, struct row *r)
{
	const struct pf_entry *e = pf_nth(k - PFL_ROWS);

	if (k == PFL_SHOW) {
		snprintf(r->left, sizeof(r->left), "Show");
		snprintf(r->right, sizeof(r->right), "< %s >",
			 g_pf_cats[g_pf_cat]);
	} else if (k == PFL_LISTING) {
		snprintf(r->left, sizeof(r->left), "%s",
			 g_pf_registered ? "Withdraw my listing" :
					   "Register...");
		r->colour = UI_GOLD;
	} else if (k == PFL_REFRESH) {
		snprintf(r->left, sizeof(r->left), "Refresh");
	} else if (!e) {
		snprintf(r->left, sizeof(r->left), "%s",
			 g_pf_state == PF_NONE ?
				 "This server has no Party Finder." :
			 g_pf_state == PF_ON ? "No one is listed." :
					       "Asking the server...");
		r->colour = UI_GREY;
	} else {
		snprintf(r->left, sizeof(r->left), "%s", e->name);
		if (e->kind == 2)
			snprintf(r->right, sizeof(r->right), "LFM %s%u %u/6",
				 job_name(e->job), e->level, e->size);
		else if (e->sub)
			snprintf(r->right, sizeof(r->right), "LFG %s%u/%s%u",
				 job_name(e->job), e->level, job_name(e->sub),
				 e->sub_level);
		else
			snprintf(r->right, sizeof(r->right), "LFG %s%u",
				 job_name(e->job), e->level);
		r->colour = e->kind == 2 ? UI_GOLD : UI_WHITE;
	}
}

static void pf_reg_row(int k, struct row *r)
{
	int lfm = g_pf_kind == 2;

	switch (k) {
	case PFR_KIND:
		snprintf(r->left, sizeof(r->left), "Looking for");
		snprintf(r->right, sizeof(r->right), "%s",
			 lfm ? "Members (LFM)" : "A group (LFG)");
		break;
	case PFR_CAT:
		snprintf(r->left, sizeof(r->left), "Category");
		snprintf(r->right, sizeof(r->right), "%s",
			 g_pf_cats[g_pf_reg_cat]);
		break;
	case PFR_ROLE:
		snprintf(r->left, sizeof(r->left), "Role");
		snprintf(r->right, sizeof(r->right), "%s",
			 g_pf_roles[g_pf_role]);
		break;
	case PFR_AUTO:
		snprintf(r->left, sizeof(r->left), "Accept requests at once");
		snprintf(r->right, sizeof(r->right), "%s",
			 g_pf_auto ? "On" : "Off");
		r->colour = lfm ? UI_WHITE : UI_GREY;
		break;
	case PFR_MIN:
		snprintf(r->left, sizeof(r->left), "Lowest level");
		if (g_pf_min)
			snprintf(r->right, sizeof(r->right), "%d", g_pf_min);
		else
			snprintf(r->right, sizeof(r->right), "Any");
		r->colour = lfm && g_pf_auto ? UI_WHITE : UI_GREY;
		break;
	case PFR_COMMENT:
		snprintf(r->left, sizeof(r->left), "Comment");
		snprintf(r->right, sizeof(r->right), "%.31s",
			 g_pf_comment[0] ? g_pf_comment : "(A: type it)");
		break;
	default:
		snprintf(r->left, sizeof(r->left), "Register");
		r->colour = UI_GOLD;
		break;
	}
}

static void page_pf(void)
{
	const char *keys = "A: choose  B: back  X: close";

	if (g_main == MAIN_PF_REG) {
		page_list("Register", "Party Finder", PFR_ROWS, g_main_at,
			  g_main_top, pf_reg_row, "",
			  "Left/Right: change  A: choose  B: back");
		return;
	}
	if (g_main_at == PFL_SHOW)
		keys = "Left/Right: category  B: back";
	else if (pf_nth(g_main_at - PFL_ROWS))
		keys = pf_nth(g_main_at - PFL_ROWS)->kind == 2 ?
			       "A: ask to join  Y: comment  B: back" :
			       "A: invite  Y: comment  B: back";
	page_list("Party Finder", g_pf_registered ? "Listed" : "", pf_rows(),
		  g_main_at, g_main_top, pf_row, "", keys);
}

static void pf_register(void)
{
	u8 m[XI_PF_ASK] = { 0 };
	int fast = g_pf_kind == 2 && g_pf_auto;

	m[4] = PF_REGISTER;
	m[5] = (u8)g_pf_reg_cat;
	m[8] = (u8)g_pf_role;
	m[9] = (u8)g_pf_kind;
	m[10] = (u8)fast;
	m[11] = (u8)(fast ? g_pf_min : 0);
	memcpy(m + 12, g_pf_comment, strnlen(g_pf_comment, 60));
	xi_zone_pf(&g_zone, m);
}

/* A on a listing: ask to join a group, or invite a player */
static void pf_choose(const struct pf_entry *e)
{
	u8 m[XI_PF_ASK] = { 0 };
	char line[64];

	if (!strcasecmp(e->name, name_of(g_login.character))) {
		say_long("That is your own listing.");
		return;
	}
	if (e->kind == 2) {
		m[4] = PF_JOIN;
		m[5] = (u8)g_pf_role;
		memcpy(m + 8, e->name, strnlen(e->name, 16));
		xi_zone_pf(&g_zone, m);
		snprintf(g_pf_leader, sizeof(g_pf_leader), "%s", e->name);
		snprintf(line, sizeof(line), "You ask to join %s's party.",
			 e->name);
	} else {
		/* by its id: the server finds a player in another zone too */
		xi_zone_invite(&g_zone, e->id, 0, 0);
		snprintf(line, sizeof(line), "You invite %s to your party.",
			 e->name);
	}
	say_long(line);
}

static void pf_pad(u32 down)
{
	const struct pf_entry *e = pf_nth(g_main_at - PFL_ROWS);
	int step = down & KEY_DLEFT ? -1 : 1;

	if (down & KEY_B) {
		page_leave();
		page_enter(g_main == MAIN_PF_REG ? MAIN_PF : MAIN_PARTY);
		return;
	}
	if (g_main == MAIN_PF && down & (KEY_DLEFT | KEY_DRIGHT) &&
	    g_main_at == PFL_SHOW) {
		g_pf_cat = (g_pf_cat + step + 6) % 6;
	} else if (g_main == MAIN_PF && down & KEY_A) {
		if (g_main_at == PFL_LISTING && g_pf_registered) {
			u8 m[XI_PF_ASK] = { 0 };

			m[4] = PF_WITHDRAW;
			xi_zone_pf(&g_zone, m);
		} else if (g_main_at == PFL_LISTING) {
			page_leave();
			page_enter(MAIN_PF_REG);
		} else if (g_main_at == PFL_REFRESH) {
			g_pf_tries = 0;
			pf_ask_list();
		} else if (e) {
			pf_choose(e);
		}
	} else if (g_main == MAIN_PF && down & KEY_Y && e) {
		char line[120];

		snprintf(line, sizeof(line), "%s (%s): %s", e->name,
			 g_pf_roles[e->role < 5 ? e->role : 0],
			 e->comment[0] ? e->comment : "no comment");
		say_long(line);
	} else if (g_main == MAIN_PF_REG && down & (KEY_DLEFT | KEY_DRIGHT)) {
		if (g_main_at == PFR_KIND)
			g_pf_kind = 3 - g_pf_kind;
		else if (g_main_at == PFR_CAT)
			g_pf_reg_cat = (g_pf_reg_cat + step + 4) % 5 + 1;
		else if (g_main_at == PFR_ROLE)
			g_pf_role = (g_pf_role + step + 5) % 5;
		else if (g_main_at == PFR_AUTO)
			g_pf_auto = !g_pf_auto;
		else if (g_main_at == PFR_MIN)
			g_pf_min = (g_pf_min + 5 * step + 100) % 100;
	} else if (g_main == MAIN_PF_REG && down & KEY_A) {
		if (g_main_at == PFR_COMMENT) {
			type_text("A short comment", g_pf_comment,
				  sizeof(g_pf_comment));
		} else if (g_main_at == PFR_GO) {
			pf_register();
			page_leave();
			page_enter(MAIN_PF);
		}
	}
}

/* the page made again for new listings */
static void pf_redraw(void)
{
	if (g_main != MAIN_PF)
		return;
	list_move(0, pf_rows(), PAGE_ROWS, &g_main_at, &g_main_top);
	show_main();
}

static void pf_text(char *out, const u8 *in, size_t n)
{
	memcpy(out, in, n);
	out[n] = 0;
}

static void pf_listing(const u8 *p)
{
	struct pf_entry e;
	int k;

	memset(&e, 0, sizeof(e));
	e.cat = p[5];
	e.job = p[6];
	e.level = p[7];
	e.id = p[0x0C] | p[0x0D] << 8 | p[0x0E] << 16 | (u32)p[0x0F] << 24;
	pf_text(e.name, p + 0x10, 16);
	pf_text(e.comment, p + 0x20, 64);
	e.role = p[0x60];
	e.kind = p[0x61];
	e.size = p[0x62];
	e.sub = p[0x65];
	e.sub_level = p[0x66];
	/* a listing sent twice is kept once */
	for (k = 0; k < g_npf_new && g_pf_new[k].id != e.id; ++k)
		;
	if (k == PF_MOST)
		return;
	g_pf_new[k] = e;
	if (k == g_npf_new)
		++g_npf_new;
}

static void pf_read(const u8 *p)
{
	char line[100], who[17], why[49];

	switch (p[4]) {
	case PF_CLEAR:
		g_npf_new = 0;
		break;
	case PF_ENTRY:
		pf_listing(p);
		break;
	case PF_END:
		memcpy(g_pf, g_pf_new, sizeof(g_pf));
		g_npf = g_npf_new;
		g_npf_new = 0;
		g_pf_registered = 0;
		for (int k = 0; k < g_npf; ++k)
			if (!strcasecmp(g_pf[k].name,
					name_of(g_login.character)))
				g_pf_registered = 1;
		pf_redraw();
		break;
	case PF_REGISTERED:
	case PF_WITHDRAWN:
		g_pf_registered = p[4] == PF_REGISTERED;
		say_long(g_pf_registered ?
				 "You are listed in the Party Finder." :
				 "Your listing is withdrawn.");
		pf_ask_list();
		break;
	case PF_CHANGED:
		if (g_main == MAIN_PF)
			pf_ask_list();
		break;
	case PF_JOIN_ASKED:
		if (!p[8] || g_pf_asks == PF_ASKS)
			break;
		pf_text(g_pf_ask[g_pf_asks].name, p + 8, 16);
		g_pf_ask[g_pf_asks].job = p[5];
		g_pf_ask[g_pf_asks].level = p[6];
		g_pf_ask[g_pf_asks].role = p[7];
		++g_pf_asks;
		g_pf_prompt = 1;
		g_menu = 0;
		show_menu();
		break;
	case PF_JOIN_RESULT:
		pf_text(who, p + 8, 16);
		pf_text(why, p + 0x18, 48);
		if (p[5] == 1) {
			snprintf(line, sizeof(line), "%s accepts your request.",
				 who);
		} else {
			snprintf(line, sizeof(line), "%s declines: %s", who,
				 why[0] ? why : "no reason given");
			g_pf_leader[0] = 0;
		}
		say_long(line);
		break;
	default:
		break;
	}
}

/* the answer to the first join request: the server invites them */
static void pf_answer(int yes)
{
	u8 m[XI_PF_ASK] = { 0 };
	char line[64];

	m[4] = PF_RESPOND;
	m[5] = (u8)yes;
	memcpy(m + 8, g_pf_ask[0].name, strnlen(g_pf_ask[0].name, 16));
	xi_zone_pf(&g_zone, m);
	snprintf(line, sizeof(line), "You %s %s.", yes ? "accept" : "decline",
		 g_pf_ask[0].name);
	say_long(line);
	memmove(g_pf_ask, g_pf_ask + 1, sizeof(g_pf_ask) - sizeof(g_pf_ask[0]));
	--g_pf_asks;
	g_pf_prompt = g_pf_asks > 0;
}

/*
 * The server's Party Finder packets in turn. One not answered in
 * PF_WAIT_MS is asked again, PF_TRIES times, then the server has none.
 */
static void pf_news(void)
{
	static u32 seen;

	/* a new session counts from 0 */
	if (g_zone.npf < seen)
		seen = 0;
	if (g_zone.npf - seen > XI_PF_RING)
		seen = g_zone.npf - XI_PF_RING;
	while (seen != g_zone.npf) {
		g_pf_state = PF_ON;
		pf_read(g_zone.pf[seen++ % XI_PF_RING]);
	}
	if (g_pf_state == PF_ASKED && osGetTime() - g_pf_asked > PF_WAIT_MS) {
		if (++g_pf_tries < PF_TRIES) {
			pf_ask_list();
		} else {
			g_pf_state = PF_NONE;
			pf_redraw();
		}
	}
}

static int party_rows(void)
{
	u8 slots[XI_POOL];
	int in_party = g_zone.nmembers > 1;

	return 2 + in_party + leave_alliance_row() + pool_slots(slots) +
	       (in_party ? g_zone.nmembers : 0);
}

static void pool_row(int slot, struct row *r)
{
	const struct xi_trophy *t = &g_zone.pool[slot];

	if (t->count > 1)
		snprintf(r->left, sizeof(r->left), "%s x%lu",
			 item_name(t->item), (unsigned long)t->count);
	else
		snprintf(r->left, sizeof(r->left), "%s", item_name(t->item));
	r->icon = t->item;
	if (t->my_lot == XI_PASSED)
		snprintf(r->right, sizeof(r->right), "passed");
	else if (t->my_lot)
		snprintf(r->right, sizeof(r->right), "lot %u", t->my_lot);
	else if (t->best_lot && t->best_lot != XI_PASSED)
		snprintf(r->right, sizeof(r->right), "%.10s %u", t->best_name,
			 t->best_lot);
	if (t->my_lot)
		r->colour = UI_GREY;
}

static void party_row(int k, struct row *r)
{
	const struct xi_member *p;
	int which, kind = party_kind(k, &which);

	if (kind == 0) {
		snprintf(r->left, sizeof(r->left), "Seek Party");
		snprintf(r->right, sizeof(r->right), "%s",
			 g_seeking ? "On" : "Off");
	} else if (kind == 5) {
		snprintf(r->left, sizeof(r->left), "Party Finder");
		snprintf(r->right, sizeof(r->right), "%s",
			 g_pf_registered ? "Listed" : "");
	} else if (kind == 1) {
		snprintf(r->left, sizeof(r->left), "Leave Party");
	} else if (kind == 4) {
		snprintf(r->left, sizeof(r->left), "Leave Alliance");
	} else if (kind == 2) {
		pool_row(which, r);
	} else {
		p = &g_zone.member[which];
		snprintf(r->left, sizeof(r->left), "%s", p->name);
		if (p->level && p->sub_level)
			snprintf(r->right, sizeof(r->right), "%s%u/%s%u",
				 job_name(p->job), p->level,
				 job_name(p->sub_job), p->sub_level);
		else if (p->level)
			snprintf(r->right, sizeof(r->right), "%s%u",
				 job_name(p->job), p->level);
		r->colour = UI_GREY;
		if (p->leader)
			r->colour = UI_GOLD;
		/* the alliance's other parties: their number and HP */
		if (p->party != our_party()) {
			snprintf(r->right, sizeof(r->right), "party %d  %u%%",
				 p->party + 1, p->hpp);
			r->colour = ALLIANCE_COLOUR;
		}
	}
}

static void page_party(void)
{
	int which;

	page_list("Party", "", party_rows(), g_main_at, g_main_top, party_row,
		  "",
		  party_kind(g_main_at, &which) == 2 ?
			  "A: lot  Y: pass  B: back" :
			  "A: choose  B: back  X: close");
}

static void party_pad(u32 down)
{
	int which, kind = party_kind(g_main_at, &which);

	if (down & KEY_B) {
		page_leave();
		page_enter(MAIN_TOP);
	} else if (down & KEY_A && kind == 0) {
		g_seeking = !g_seeking;
		xi_zone_seek_party(&g_zone, g_seeking);
		say_long(g_seeking ? "You are seeking a party." :
				     "You are no longer seeking a party.");
	} else if (down & KEY_A && kind == 5) {
		pf_open();
	} else if (down & KEY_A && (kind == 1 || kind == 4)) {
		xi_zone_leave_party(&g_zone, kind == 4);
		say_long(kind == 4 ? "Your party leaves the alliance." :
				     "You leave the party.");
		shut_main();
	} else if (down & (KEY_A | KEY_Y) && kind == 2 &&
		   !g_zone.pool[which].my_lot) {
		if (down & KEY_A)
			xi_zone_lot(&g_zone, (u8)which);
		else
			xi_zone_pass(&g_zone, (u8)which);
		log_line("%s pool slot %d\n", down & KEY_A ? "lot" : "pass",
			 which);
	}
}

/* the Party page made again as the treasure pool changes (0x0D2, 0x0D3) */
static void pool_news(void)
{
	static u32 seen;

	if (g_zone.pool_changes == seen)
		return;
	seen = g_zone.pool_changes;
	if (g_main == MAIN_PARTY) {
		list_move(0, party_rows(), PAGE_ROWS, &g_main_at, &g_main_top);
		show_main();
	}
}

/*
 * a Raise or a Tractor offered while we are dead (0x0F9): a prompt, A
 * accepts and B declines. Getting up ends it.
 */
static void res_offers(void)
{
	static u32 seen;

	if (g_res_prompt && !we_are_dead()) {
		g_res_prompt = 0;
		show_menu();
	}
	if (g_zone.res_offers == seen)
		return;
	seen = g_zone.res_offers;
	if (!we_are_dead() || (g_zone.res_type != 1 && g_zone.res_type != 2))
		return;
	g_res_prompt = g_zone.res_type;
	g_menu = 0;
	say_long(g_res_prompt == 1 ? "You are offered a Raise." :
				     "You are offered a Tractor.");
	show_menu();
}

/*
 * Fishing (LandSandBoat's fishingutils, XiPackets 0x0110 and 0x0115).
 * /fish casts (0x01A 0x0E) and our status goes to 56 (50 for the old
 * game). The PC client waits HOOK_MS, then asks whether anything bit
 * (0x110 mode 2): the server sends the fish (0x115) and the fight is
 * fish.c's, D-pad left and right to meet its arrows, A to reel in and B
 * to let go. The outcome is a status of 58 to 62 (39 to 43); its motion
 * played, we ask to be let go (mode 4).
 */
#define HOOK_MS 13000 /* LandSandBoat's longest wait for a bite */
#define RELEASE_MS 4000
#define FISH_W 200

static int fish_cast(int status)
{
	return status == 56 || status == 50;
}

static int fish_outcome(int status)
{
	return (status >= 58 && status <= 62) || (status >= 39 && status <= 43);
}

static int fish_fighting(void)
{
	struct fish_view v;

	fish_state(&v);
	return v.on;
}

/*
 * A cast, where the client allows one (FFXiMain 0x10180090): a point
 * FISH_AHEAD before us and FISH_UP over our feet, which nothing stands
 * between us and, over water (collide.h's COL_WATER) no more than
 * FISH_BELOW down. Collision from before the surfaces' kinds were kept
 * lets any cast go.
 */
#define FISH_AHEAD 4.0f
#define FISH_UP 1.0f
#define FISH_BELOW 100.0f
static void fish_try_cast(void)
{
	float from[3] = { g_me[0], g_me[1] + FISH_UP * g_up, g_me[2] };
	float at[3] = { g_me[0] + FISH_AHEAD * cosf(g_me_yaw), from[1],
			g_me[2] - FISH_AHEAD * sinf(g_me_yaw) };
	float below[3] = { at[0], at[1] - FISH_BELOW * g_up, at[2] };
	int kind = col_surface(at[0], at[1], at[2]);

	if (kind != -2 && (kind != COL_WATER || col_ray(from, at, 0) < 1.0f ||
			   col_ray(at, below, 0) >= 1.0f)) {
		say_long("You cannot fish here.");
		log_line("fishing: no water ahead (%d)\n", kind);
		return;
	}
	xi_zone_act(&g_zone, g_login.character, g_zone.self_index, XI_FISH);
	log_line("fishing: cast\n");
}

static void fish_game(void)
{
	static int was, asked, release;
	static u32 bites;
	static u64 cast_at, done_at;
	int st = g_zone.status;
	u64 now = osGetTime();
	int32_t para, para2;
	int ask;

	if (fish_cast(st) && !fish_cast(was)) {
		cast_at = now;
		asked = 0;
	}
	if (fish_cast(st) && !asked && now - cast_at >= HOOK_MS) {
		xi_zone_fishing(&g_zone, 2, 0, 0);
		asked = 1;
		log_line("fishing: anything biting?\n");
	}
	if (g_zone.bites != bites) {
		struct fish_params p = {
			g_zone.fish[0], g_zone.fish[1],	   g_zone.fish[2],
			g_zone.fish[3], g_zone.fish[4],	   g_zone.fish[5],
			g_zone.fish[6], g_zone.fish_sense, g_zone.fish_intuition
		};

		bites = g_zone.bites;
		fish_start(&p, (u32)now);
		g_menu = 0;
		log_line("fishing: a fish, stamina %u, %u s\n", p.stamina,
			 p.time);
	}
	if (fish_fighting()) {
		u32 down = keys_down();

		ask = fish_step(!!(down & KEY_DLEFT), !!(down & KEY_DRIGHT),
				!!(down & KEY_A), !!(down & KEY_B), &para,
				&para2);
		if (ask == FISH_END) {
			xi_zone_fishing(&g_zone, 3, para, para2);
			log_line("fishing: the end, %ld\n", (long)para);
		} else if (ask == FISH_WARN) {
			xi_zone_fishing(&g_zone, 5, para, 0);
		}
	}
	if (fish_outcome(st) && !fish_outcome(was)) {
		fish_stop();
		done_at = now;
		release = 1;
	}
	if (release && now - done_at >= RELEASE_MS) {
		xi_zone_fishing(&g_zone, 4, 0, 0);
		release = 0;
		log_line("fishing: let go\n");
	}
	was = st;
}

/*
 * The fight on the top screen: the fish's stamina, the time left, the
 * arrow to press (gold for a golden one), and when to reel in
 */
static void fish_draw(void)
{
	struct fish_view v;
	float x = (UI_TOP_W - FISH_W) / 2, y = 52;
	char s[24];

	fish_state(&v);
	if (!v.on)
		return;
	hud_box(x, y, FISH_W, 44, v.reel);
	ui_print_small(x + 6, y + 4, "Fish", UI_WHITE);
	snprintf(s, sizeof(s), "%d s", v.seconds);
	ui_print_small(x + FISH_W - 6 - ui_small_width(s), y + 4, s,
		       v.seconds <= 10 ? HURT_COLOUR : UI_WHITE);
	gauge(x + 6, y + 18, FISH_W - 12, 4, v.percent, 100, HP_COLOUR);
	if (v.arrow != FISH_NO_ARROW) {
		const char *a = v.arrow == FISH_LEFT ? "<<<" : ">>>";

		ui_print(x + (FISH_W - ui_print_width(a)) / 2, y + 24, a,
			 v.golden ? UI_GOLD : UI_WHITE);
	} else if (v.reel) {
		ui_print_small(x + (FISH_W - ui_small_width("A: reel in")) / 2,
			       y + 26, "A: reel in", UI_GOLD);
	}
}

/* an invite come: a prompt, A joins and B declines */
static void invites(void)
{
	static u32 seen;
	char line[64];

	if (g_zone.invites == seen)
		return;
	seen = g_zone.invites;
	if (g_pf_leader[0] && !strcasecmp(g_zone.invite_name, g_pf_leader)) {
		g_pf_leader[0] = 0;
		xi_zone_invite_answer(&g_zone, 1);
		snprintf(line, sizeof(line), "You join %s's party.",
			 g_zone.invite_name);
		say_long(line);
		return;
	}
	g_invite_prompt = 1;
	snprintf(line, sizeof(line), "%s asks you to join a party.",
		 g_zone.invite_name);
	say_long(line);
	show_menu();
}

/* the main menu's Trade: an NPC's trade window, a player asked, or no one */
static void main_trade(void)
{
	if (npc(g_target)) {
		g_menu = 1;
		list_enter(DO_TRADE);
		show_menu();
	} else if (other_player(g_target)) {
		trade_ask(g_target);
	} else {
		say_long("Select target to trade with.");
	}
}

/* the command menu at once at the spells or the job abilities we know */
static void open_list(int magic)
{
	g_menu = 1;
	list_enter(magic ? DO_MAGIC : DO_ABILITY);
	show_menu();
}

/* the tabs' names on the last row, the one showing lit, a rule above */
#define TAB_WIDTH 6
static void show_tabs(void)
{
	static const char *const name[TABS] = { "Main",	 "Map", "Chat",
						"Party", "LS",	"Config" };

	printf("\x1b[28;0H----------------------------------------");
	printf("\x1b[29;0H");
	for (int t = 0; t < TABS; ++t)
		printf("%s%-*s\x1b[0m", t == g_tab ? "\x1b[33;1m" : "",
		       TAB_WIDTH, name[t]);
}

/*
 * The Main, Chat, Party and LS tabs as pages of ours (ui.pak): the Main
 * tab's two lines of how we are over its log, the others' log under
 * their names, each log in a window with its newest lines at the foot,
 * wrapped to its width, and the tabs' names along the foot of the
 * screen, touched to change tab. The Debug tab stays text, the map its
 * own.
 */
#define TABS_Y 216
/*
 * the tabs along the foot (tabslots.h): Main, then the slots, each a
 * Main Menu button (CMD_*) or the Chat tab, which holds the party's and
 * the linkshells' lines too
 */
#define ROW_TABS TAB_SLOTS
#define TAB_BUTTON_W (UI_W / ROW_TABS)
/* what a slot holds, short enough for its button; Main's is -1 */
static const char *const g_tab_label[CMDS] = {
	"Status", "Equip", "Items",  "Magic",  "Abils",	 "Hotbar", "Party",
	"LS",	  "Map",   "Quests", "Missn",  "KeyItm", "Region", "Time",
	"Synth",  "Emote", "Trade",  "Config", "Scan",	 "Bazaar", "Photo",
	"XIFO",	  "Squad", "Camp",   "Help",   "Co-op",
};

/* what the slot whose button is at px holds */
static int tab_at(int px)
{
	int k = px / TAB_BUTTON_W;

	return tabslot(k < ROW_TABS ? k : ROW_TABS - 1);
}

static const char *tab_label(int slot)
{
	int what = tabslot(slot);

	return slot == 0	 ? "Main" :
	       what == SLOT_CHAT ? "Chat" :
	       what >= 0 && what < CMDS && g_tab_label[what] ?
				   g_tab_label[what] :
				   "?";
}
#define LOG_ROW_H 17
#define LOG_ROWS_MAX 16
#define WRAP_ROWS 8

static int tab_page(int tab)
{
	return tab == TAB_MAIN || (tab >= TAB_CHAT && tab <= TAB_LS);
}

/*
 * The rows a line takes w pixels wide, broken at a space where one
 * fits: where each starts and how long it is
 */
static int wrap(const char *s, float w, int *start, int *len, int max)
{
	int n = 0, at = 0;

	while (s[at] && n < max) {
		float x = 0.0f;
		int k = 0, space = -1;

		while (s[at + k] && x + ui_char_width(s[at + k]) <= w) {
			if (s[at + k] == ' ')
				space = k;
			x += ui_char_width(s[at + k++]);
		}
		if (s[at + k] && space > 0)
			k = space;
		if (!k)
			k = 1;
		start[n] = at;
		len[n++] = k;
		at += k;
		while (s[at] == ' ')
			++at;
	}
	return n;
}

/* a log's newest lines, wrapped, filling rows from the foot up */
/*
 * A log line's icon, LOG_ICON square at x, y: a spell's element, an
 * item's, a status effect's, or a badge of two letters on a colour
 */
#define LOG_ICON 14
static void status_icon(u16 status, float x, float y, float size);
static const struct {
	char text[3];
	u32 colour;
} g_badge[] = {
	{ "", 0 },
	{ "At", 0x8C5A28FFu },
	{ "Mi", 0x505A6EFFu },
	{ "Cr", 0xB48C28FFu },
	{ "JA", 0xB4783CFFu },
	{ "WS", 0xB43C3CFFu },
	{ "KO", 0x6E2828FFu },
	{ "XP", 0x3C8C64FFu },
	{ "Sk", 0x3C64B4FFu },
	{ "RA", 0x8C6E28FFu },
};

static void log_icon(const struct log_mark *m, float x, float y)
{
	static const char *const element[8] = {
		"elfire",   "elice",   "elwind", "elearth",
		"elthunde", "elwater", "elholy", "eldark",
	};

	if (m->icon == LOG_ELEMENT && m->id < 8) {
		ui_image(x, y, x + LOG_ICON, y + LOG_ICON, element[m->id], 0, 0,
			 16, 16);
	} else if (m->icon == LOG_ITEM) {
		item_icon(m->id, x - 1, y - 1);
	} else if (m->icon == LOG_STATUS) {
		status_icon(m->id, x, y, LOG_ICON);
	} else if (m->icon == LOG_BADGE && m->id < ARRAY_SIZE(g_badge)) {
		ui_fill(x, y, x + LOG_ICON, y + LOG_ICON,
			g_badge[m->id].colour);
		ui_print_small(
			x + (LOG_ICON - ui_small_width(g_badge[m->id].text)) /
					2,
			y, g_badge[m->id].text, UI_WHITE);
	}
}

static void draw_log(int which, float x, float y, float w, int rows)
{
	struct {
		u32 line;
		int start, len;
	} row[LOG_ROWS_MAX];
	static char shown[HIST][180];
	int nrow = 0;

	for (u32 back = 0; back < HIST && back < g_nhist[which] &&
			   nrow < rows && nrow < LOG_ROWS_MAX;
	     ++back) {
		u32 k = (g_nhist[which] - 1 - back) % HIST;
		int start[WRAP_ROWS], len[WRAP_ROWS], n;
		float iw = g_hist[which][k].mark.icon ? LOG_ICON + 3 : 0;

		snprintf(shown[k], sizeof(shown[k]),
			 g_hist[which][k].count > 1 ? "%s  x%u" : "%s",
			 g_hist[which][k].text, g_hist[which][k].count);
		n = wrap(shown[k], w - iw, start, len, WRAP_ROWS);
		for (int i = n - 1; i >= 0 && nrow < rows; --i) {
			row[nrow].line = k;
			row[nrow].start = start[i];
			row[nrow++].len = len[i];
		}
	}
	for (int r = 0; r < nrow; ++r) {
		const struct log_mark *m = &g_hist[which][row[r].line].mark;
		float ry = y + (rows - 1 - r) * LOG_ROW_H;
		float iw = m->icon ? LOG_ICON + 3 : 0;
		char text[180];

		if (m->icon && !row[r].start)
			log_icon(m, x, ry + 1);
		snprintf(text, sizeof(text), "%.*s", row[r].len,
			 shown[row[r].line] + row[r].start);
		ui_print(x + iw, ry, text, g_hist[which][row[r].line].colour);
	}
}

/* the Main tab's two lines: what is targeted, then our HP, MP and TP */
/* the Main tab's top rows without a party (strip.h) */
static void health_strip(float h)
{
	const struct xi_entity *t = g_target >= 0 ? &g_zone.entity[g_target] :
						    NULL;
	struct strip s = {
		.hp = our_hp(),
		.hp_max = g_zone.stats.hp_max,
		.mp = (long)g_zone.mp,
		.mp_max = g_zone.stats.mp_max,
		.tp = (long)g_zone.tp,
		.dead = we_are_dead(),
		.target = t ? shown_name(t) : NULL,
		.target_hpp = t ? t->hpp : 0,
		.engaged = g_engaged,
		.away = t ? distance_to(g_target) : 0.0f,
		.zone = map_zone_name(g_zone.zone),
		.vana_seconds = vana_now(),
	};

	strip_draw(&s, h);
}

/*
 * The party on the Main tab, in place of its two lines, for a support job
 * to target from: us and each member, three cards a row, each its name,
 * HP and its HP and MP bars, the target's lit. A touch targets one, and
 * touched again opens the menu, as A does. Members in other zones are
 * dimmed.
 */
#define CARD_W 104
#define CARD_H 20
#define CARDS 6
#define CARD_SHADE 0x10182890u
#define CARDS_H 44

struct card {
	const char *name;
	long hp;
	int hpp, mpp, index; /* index: the entity, -1 not here */
};

/* a party or alliance member's entity, or -1 when not in sight */
static int member_at(const struct xi_member *p)
{
	int at = p->index < XI_ENTITIES && p->zone == g_zone.zone &&
				 g_zone.entity[p->index].seen &&
				 g_zone.entity[p->index].id == p->id ?
			 p->index :
			 -1;

	/* a trust's 0x0DD may not give its index or zone: by its id */
	for (int k = 0; at < 0 && k < XI_ENTITIES; ++k)
		if (g_zone.entity[k].seen && g_zone.entity[k].id == p->id)
			at = k;
	return at;
}

/*
 * the cards: us, then our party's members; the alliance's others are on
 * the top screen (alliance_cards()) and the Party page
 */
static int party_cards(struct card *c)
{
	const struct xi_stats *st = &g_zone.stats;
	int n = 0;

	if (g_zone.self_index < XI_ENTITIES) {
		c[n].name = g_zone.entity[g_zone.self_index].name;
		c[n].hp = our_hp();
		c[n].hpp = st->hp_max ? (int)(100 * our_hp() / st->hp_max) : 0;
		c[n].mpp = st->mp_max ? (int)(100 * g_zone.mp / st->mp_max) : 0;
		c[n++].index = g_zone.self_index;
	}
	for (int i = 0; i < g_zone.nmembers && n < CARDS; ++i) {
		const struct xi_member *p = &g_zone.member[i];
		int at = member_at(p);

		if (p->id == g_login.character || p->party != our_party())
			continue;
		c[n].name = p->name;
		c[n].hp = (long)p->hp;
		c[n].hpp = p->hpp;
		c[n].mpp = p->mpp;
		c[n++].index = at;
	}
	return n > 1 ? n : 0;
}

static void draw_cards(const struct card *c, int n)
{
	for (int k = 0; k < n; ++k) {
		float x = 4 + k % 3 * CARD_W, y = 2 + k / 3 * (CARD_H + 1);
		int lit = c[k].index >= 0 && c[k].index == g_target;
		u32 ink = c[k].index < 0 ? UI_GREY :
			  k == 0	 ? UI_WHITE :
					   0x8CBEFFFFu;
		char name[20], hp[12];
		float w;

		ui_fill(x + 1, y, x + CARD_W - 1, y + CARD_H,
			lit ? LIT : CARD_SHADE);
		ui_fill(x + 1, y, x + CARD_W - 1, y + 1, 0xFFFFFF40u);
		snprintf(hp, sizeof(hp), "%ld", c[k].hp);
		w = ui_small_width(hp);
		ui_print_small(x + CARD_W - 5 - w, y + 1, hp,
			       c[k].hpp < 25 ? 0xFF8C3CFFu :
			       c[k].hpp < 50 ? 0xFFE650FFu :
					       UI_WHITE);
		snprintf(name, sizeof(name), "%s", c[k].name);
		fit_small(name, sizeof(name), CARD_W - 14 - w);
		ui_print_small(x + 4, y + 1, name, lit ? UI_GOLD : ink);
		gauge(x + 4, y + 15, 64, 3, c[k].hpp, 100, HP_COLOUR);
		gauge(x + 72, y + 15, CARD_W - 77, 3, c[k].mpp, 100, MP_COLOUR);
	}
}

/* a touch of the party's cards: 1 if it was one */
static int party_touch(int px, int py)
{
	struct card c[CARDS];
	int n = party_cards(c), k;

	if (!tab_page(g_tab) || !n || py >= CARDS_H || px < 4)
		return 0;
	k = (px - 4) / CARD_W + (py - 2) / (CARD_H + 1) * 3;
	if (k < 0 || k >= n || c[k].index < 0)
		return 1;
	if (c[k].index == g_target) {
		open_menu();
		show_menu();
		return 1;
	}
	g_target = c[k].index;
	g_tab_dirty = 1;
	show_health();
	return 1;
}

/* what the cards show, to make the page again when it changes */
static u32 cards_seen(void)
{
	struct card c[CARDS];
	int n = party_cards(c);
	u32 h = (u32)n * 31u + (u32)g_target;

	for (int k = 0; k < n; ++k)
		h = h * 131u + (u32)c[k].hp * 7u + (u32)c[k].mpp +
		    (u32)c[k].index;
	return h;
}

/* the flick keys' left edge: the log's right third */
#define KB_X (UI_W * 2 / 3)

/* what the keyboard has typed, after where it goes, its end in w */
/*
 * The line being typed, where it goes before it: touched there (or L),
 * it goes to the next kind (chat_mode_next). Where it was drawn, for the
 * touch.
 */
static float g_typed_x, g_typed_y, g_typed_w;

static void typed_line(float x, float y, float w)
{
	char line[160];
	const char *from = line;

	g_typed_x = x;
	g_typed_y = y;
	g_typed_w = w;
	snprintf(line, sizeof(line), "<%s> %s_", say_name(say_kind()),
		 kb_text());
	while (*from && ui_print_width(from) > w)
		++from;
	ui_print(x, y, from, chat_colour((u8)say_kind()));
}

/*
 * A row over Main's log (stick_buttons): L3 at its left, R3 at its
 * right but while the flick keys cover it, and between them Bar (the
 * crossbar always shown, or only with ZL or ZR held), then, while
 * something is pinned, Pin (the pins on the top screen shown or hidden)
 * and Guide (the first pin's walkthrough)
 */
#define STICK_W 52
#define STICK_H 16
#define PIN_BUTTON_X (UI_W / 2 - STICK_W - 3)
#define GUIDE_BUTTON_X (UI_W / 2 + 3)
#define BAR_W 40
#define BAR_BUTTON_X (PIN_BUTTON_X - 3 - BAR_W)

/* R3's button, but where the flick keys cover it */
static int r3_shown(void)
{
	return !kb_is_open() || kb_is_full();
}

static int stick_at(int px, int py)
{
	if (g_tab != TAB_MAIN || py < CARDS_H || py >= CARDS_H + STICK_H + 4)
		return 0;
	if (px >= BAR_BUTTON_X && px < BAR_BUTTON_X + BAR_W)
		return 7;
	if (g_chr_npins && px >= PIN_BUTTON_X && px < PIN_BUTTON_X + STICK_W)
		return 5;
	if (g_chr_npins && px >= GUIDE_BUTTON_X &&
	    px < GUIDE_BUTTON_X + STICK_W)
		return 6;
	if (px >= UI_W - 6 - STICK_W)
		return r3_shown() ? 4 : 0;
	return px < 6 + STICK_W ? 3 : 0;
}

static void stick_button_w(float x, float w, const char *label, int lit)
{
	ui_fill(x, CARDS_H + 2, x + w, CARDS_H + 2 + STICK_H,
		lit ? 0x806020D0u : 0x00000090u);
	ui_print_small(x + (w - ui_small_width(label)) / 2, CARDS_H + 3, label,
		       lit ? UI_GOLD : UI_WHITE);
}

static void stick_button(float x, const char *label, int lit)
{
	stick_button_w(x, STICK_W, label, lit);
}

static void stick_buttons(void)
{
	stick_button(6, g_target >= 0 ? "L3 Lock" : "L3 Heal", g_lock);
	stick_button_w(BAR_BUTTON_X, BAR_W, "Bar", g_xb_shown);
	if (r3_shown())
		stick_button(UI_W - 6 - STICK_W, "R3 View", g_first);
	if (g_chr_npins) {
		stick_button(PIN_BUTTON_X, "Pin", !g_chr_pins_off);
		stick_button(GUIDE_BUTTON_X, "Guide", 0);
	}
}

/*
 * The Chat tab's button at its log's top right (g_log_top): where R's
 * line goes, the next kind for each touch. A tell asks whom.
 */
#define MODE_W 84
static float g_log_top;
/* where the log's lines start: a touch below opens the keyboard */
static float g_log_y = UI_H;

static int chat_mode_at(int px, int py)
{
	return g_tab == TAB_CHAT && px >= UI_W - 6 - MODE_W &&
	       py >= g_log_top && py < g_log_top + STICK_H + 4;
}

static void chat_mode_button(void)
{
	char label[32];
	int kind = say_kind();

	snprintf(label, sizeof(label), "To: %.14s", say_name(kind));
	ui_fill(UI_W - 6 - MODE_W, g_log_top + 2, UI_W - 6,
		g_log_top + 2 + STICK_H, 0x00000090u);
	ui_print_small(UI_W - 6 - MODE_W + 4, g_log_top + 3, label,
		       chat_colour((u8)kind));
}

static void chat_mode_next(void)
{
	/* a tell begun from the target menu gives way to the kind chosen */
	g_tell_to[0] = 0;
	g_chat_mode = (g_chat_mode + 1) % CHAT_MODES;
	if (g_chat_modes[g_chat_mode] == 3) {
		SwkbdState kb;
		char name[16];

		swkbdInit(&kb, SWKBD_TYPE_NORMAL, 2, sizeof(name) - 1);
		swkbdSetHintText(&kb, "Tell whom?");
		swkbdSetInitialText(&kb, g_tell_name);
		g_touch_held = 1;
		if (swkbdInputText(&kb, name, sizeof(name)) ==
			    SWKBD_BUTTON_CONFIRM &&
		    name[0])
			snprintf(g_tell_name, sizeof(g_tell_name), "%s", name);
		else
			g_chat_mode = 0;
	}
	g_tab_dirty = 1;
}

/* the first pin's walkthrough, its next step near the top */
static void pin_guide(void)
{
	int most;

	if (!chr_ready() || !chr_go(g_chr_pin[0]))
		return;
	g_chr_nhist = 0;
	g_chr_back = MAIN_CHR_HOME;
	most = g_chr_nlines > CHR_SEEN ? g_chr_nlines - CHR_SEEN : 0;
	for (int k = 0; k < g_chr_nlines; ++k)
		if (g_chr_line[k].mark == STEP_NEXT) {
			g_chr_top = k > 2 ? k - 2 : 0;
			break;
		}
	if (g_chr_top > most)
		g_chr_top = most;
	g_menu = 0;
	show_main();
}

static void stick_press(int which)
{
	const struct xi_entity *self =
		g_zone.self_index < XI_ENTITIES ?
			&g_zone.entity[g_zone.self_index] :
			NULL;

	if (which == 6) {
		pin_guide();
		return;
	}
	if (which == 7) {
		g_xb_shown = !g_xb_shown;
		config_save();
	} else if (which == 5) {
		g_chr_pins_off = !g_chr_pins_off;
	} else if (which == 4) {
		g_first = !g_first;
	} else if (g_target >= 0) {
		g_lock = !g_lock;
		say_long(g_lock ? "Target locked." : "Lock released.");
	} else if (self && self->status == RESTING) {
		xi_zone_stand(&g_zone);
	} else {
		xi_zone_rest(&g_zone);
	}
	g_tab_dirty = 1;
}

static void show_tab_page(void)
{
	static const char *const title[] = { "Chat", "Party", "Linkshell" };
	struct card cards[CARDS];
	int ncards, rows, which;
	float top, log_y;

	g_tab_dirty = 0;
	ui_screen(UI_BOTTOM);
	ui_clear();
	ui_fill(0, 0, UI_W, UI_H, BACKDROP);
	/* the party stays over every tab's page, in place of its title */
	ncards = party_cards(cards);
	if (ncards) {
		draw_cards(cards, ncards);
		top = CARDS_H;
	} else if (g_tab == TAB_MAIN) {
		health_strip(CARDS_H);
		top = CARDS_H;
	} else {
		ui_print(10, 6, title[g_tab - TAB_CHAT], UI_GOLD);
		top = 26;
	}
	ui_frame(4, top, UI_W - 8, TABS_Y - 2 - top, 1.0f, 0);
	/*
	 * Main's log starts under its row of L3, Pin, Guide and R3, and
	 * the pins' lines under that, while the keyboard is shut
	 */
	log_y = top + 5 + (g_tab == TAB_MAIN ? STICK_H + 2 : 0);
	g_pin_to_y = -1.0f;
	if (g_tab == TAB_MAIN && !kb_is_open() && g_npin_rows) {
		float h = g_npin_rows * PIN_ROW_H + 2 * PIN_FRAME_IN;

		ui_frame(PIN_FRAME_X, log_y, UI_W - 2 * PIN_FRAME_X, h, 1.0f,
			 0);
		for (int r = 0; r < g_npin_rows; ++r) {
			float x = PIN_FRAME_X + PIN_FRAME_IN;
			float ry = log_y + PIN_FRAME_IN + r * PIN_ROW_H;

			if (g_pin_colour[r] != PIN_TO_ROW) {
				ui_print_small(x, ry, g_pin_row[r],
					       g_pin_colour[r]);
				continue;
			}
			g_pin_to_y = ry;
			x += ui_print_small(x, ry, "To: ", UI_GOLD);
			x += ui_print_small(x, ry, "Quest",
					    way_to_found() ? UI_GREY :
							     UI_WHITE);
			x += ui_print_small(x, ry, "  |  ", UI_GREY);
			ui_print_small(x, ry, g_pin_row[r],
				       way_to_found() ? UI_WHITE : UI_GREY);
			ui_print_small(UI_W - PIN_FRAME_X - PIN_FRAME_IN - 8,
				       ry, "x", UI_GOLD);
		}
		log_y += h + 3;
	}
	rows = (int)((TABS_Y - 7 - log_y) / LOG_ROW_H);
	g_log_y = log_y;
	which = g_tab == TAB_MAIN ? 0 : 1 + g_tab - TAB_CHAT;
	if (kb_is_open() && kb_is_full()) {
		/* QWERTY across the log, what is typed over it */
		typed_line(12, log_y, UI_W - 24);
		kb_draw(8, log_y + LOG_ROW_H + 2, UI_W - 16,
			TABS_Y - 8 - (log_y + LOG_ROW_H + 2));
	} else if (kb_is_open()) {
		/* flick keys at the log's right, for the right thumb */
		draw_log(which, 12, log_y, KB_X - 16, rows - 1);
		typed_line(12, log_y + (rows - 1) * LOG_ROW_H, KB_X - 16);
		kb_draw(KB_X, top + 4, UI_W - 8 - KB_X, TABS_Y - 6 - top - 4);
	} else {
		draw_log(which, 12, log_y, UI_W - 24, rows);
	}
	if (g_tab == TAB_MAIN)
		stick_buttons();
	g_log_top = top;
	if (g_tab == TAB_CHAT)
		chat_mode_button();
	draw_tab_row();
	ui_show(1);
}

/* the tabs' names along the foot, the one showing lit (Config's, open) */
static void draw_tab_row(void)
{
	for (int i = 0; i < ROW_TABS; ++i) {
		int t = tabslot(i);
		float x = i * TAB_BUTTON_W;
		int on = g_config_tab	? t == CMD_CONFIG :
			 g_emote_tab	? t == CMD_EMOTES :
			 i == 0		? g_tab == TAB_MAIN :
			 t == SLOT_CHAT ? g_tab == TAB_CHAT :
					  t == CMD_MAP && g_tab == TAB_MAP;
		const char *label = tab_label(i);

		ui_frame(x + 1, TABS_Y + 1, TAB_BUTTON_W - 2, UI_H - TABS_Y - 2,
			 1.0f, on);
		if (on)
			ui_fill(x + 4, TABS_Y + 4, x + TAB_BUTTON_W - 4,
				UI_H - 4, LIT);
		ui_print(x + (TAB_BUTTON_W - ui_print_width(label)) / 2,
			 TABS_Y + 3, label, on ? UI_GOLD : UI_WHITE);
	}
}

static void set_tab(int tab)
{
	if (tab != TAB_MAP) {
		g_last_tab = tab;
		g_map_from_guide = 0;
		if (g_wf)
			wf_shut();
	}
	g_tab = tab;
	map_on(tab == TAB_MAP);
	/* a tab of ours shows now, or once the page over it closes */
	if (g_ui && tab_page(tab)) {
		if (!g_main && !g_menu && !g_hp_page && !g_ev_page && !g_shop &&
		    !g_bags && !g_mog)
			show_tab_page();
		else
			g_tab_dirty = 1;
		on_tab(TAB_DEBUG);
		return;
	}
	if (g_ui && !g_main && tab != TAB_MAP)
		ui_show(0);
	if (tab != TAB_MAP && !g_main) {
		consoleSelect(g_text);
		consoleClear();
		show_tabs();
		if (tab == TAB_MAIN) {
			show_health();
			show_done();
			show_menu();
			if (g_hp_page)
				show_hp();
		} else if (tab >= TAB_CHAT && tab <= TAB_LS) {
			show_log(tab - TAB_CHAT);
		}
	}
	on_tab(TAB_DEBUG);
}

/* the number an event asks for, on the keyboard's number pad */
/*
 * An event asking for text (a password, a partner's name): the system
 * keyboard, 15 letters at most. Cancelled, it sends nothing typed, as
 * the PC client does.
 */
static void ask_text(void)
{
	SwkbdState kb;
	char text[16] = "";

	swkbdInit(&kb, SWKBD_TYPE_QWERTY, 2, 15);
	swkbdSetHintText(&kb, "Password");
	if (swkbdInputText(&kb, text, sizeof(text)) != SWKBD_BUTTON_CONFIRM)
		text[0] = 0;
	log_line("event text: %s\n", text);
	ev_give_string(text);
	run_event();
}

static void ask_number(void)
{
	SwkbdState kb;
	char text[16] = "";
	int digits = ev_number_digits();
	long n = -1;

	swkbdInit(&kb, SWKBD_TYPE_NUMPAD, 2, digits);
	swkbdSetHintText(&kb, "how many");
	if (swkbdInputText(&kb, text, sizeof(text)) == SWKBD_BUTTON_CONFIRM &&
	    text[0])
		n = strtol(text, NULL, 10);
	log_line("event number: %ld\n", n);
	ev_give_number(n);
	run_event();
}

/*
 * The game's controller functions, by the buttons' names as on the
 * Switch: A confirms (a target, then the command menu, then its item),
 * B cancels, the D-pad's left and right go from target to target, L is
 * Autorun, R the Soft Keyboard, X the Main Menu, SELECT the next tab, Y
 * the Map
 */
/*
 * Holding B a second gets out of anything: the event ends as if
 * cancelled, every page and box shuts and the screen is made again. What
 * was open goes to the log, to find what held it.
 */
#define ESCAPE_MS 1000
static void escape(void)
{
	log_line("held B: %d %d %d %d %d %d %d, %d %d, %lu, %d\n", g_main,
		 g_menu, g_menu_list, g_hp_page, g_ev_page, g_shop, g_bags,
		 ev_state(), ev_waiting(),
		 (unsigned long)(g_said_end - g_said_first), g_tab);
	ev_abort();
	run_event();
	if (g_main)
		shut_main();
	g_menu = g_menu_list = 0;
	g_hp_page = g_ev_page = g_sg = 0;
	if (g_shop == SHOP_MENUS)
		menus_close();
	g_shop = g_bags = g_mog = 0;
	g_noffer = 0;
	g_asked = g_priced = 0;
	macro_stop();
	g_follow_i = -1;
	forget_said();
	set_tab(g_tab);
	show_menu();
	show_health();
}

static int held_b(void)
{
	static u64 since;
	static int done;

	if (!(keys_held() & KEY_B)) {
		since = 0;
		done = 0;
		return 0;
	}
	if (!since)
		since = osGetTime();
	if (done || osGetTime() - since < ESCAPE_MS)
		return 0;
	done = 1;
	return 1;
}

/* the music's gaps, when it ran out while the card was busy */
static void log_music(void)
{
	u32 gaps, slowest;

	audio_gaps(&gaps, &slowest);
	if (gaps || slowest >= 100)
		log_line("  music: %lu gaps, slowest refill %lu ms\n",
			 (unsigned long)gaps, (unsigned long)slowest);
}

/* an effect played, the first few results logged */
static void effect(int number)
{
	static int logged;
	u64 from = svcGetSystemTick();
	int why = audio_effect(number);
	u32 ms = (u32)((svcGetSystemTick() - from) / (SYSCLOCK_ARM11 / 1000));

	if (ms > 5)
		log_line("sound %d: asked for in %lu ms\n", number,
			 (unsigned long)ms);
	if (logged < 8) {
		++logged;
		log_line("sound %d: %s\n", number,
			 !why		      ? "played" :
			 why == AUDIO_OFF     ? "no DSP" :
			 why == AUDIO_NO_FILE ? "not on the card" :
						"not decoded");
	}
}

/*
 * The zone's counts of what came (events, lines, actions...), which the
 * viewer keeps its own of. A new session starts them at 0, so they go on
 * from the last session's, and all the viewer has seen of them holds.
 * Kept once when a session ends, as a sign-in that fails may start the
 * zone again before it does.
 */
static struct zone_counts {
	u32 changes, nactions, shop_opens, appraisals, bought;
	u32 bag_changes, nchats, events, event_nums, event_answers;
	u32 ntalks, moved, mog_menus;
} g_counts;
static int g_counts_kept;

static void counts_keep(void)
{
	struct zone_counts c = {
		g_zone.changes,	      g_zone.nactions, g_zone.shop_opens,
		g_zone.appraisals,    g_zone.bought,   g_zone.bag_changes,
		g_zone.nchats,	      g_zone.events,   g_zone.event_nums,
		g_zone.event_answers, g_zone.ntalks,   g_zone.moved,
		g_zone.mog_menus,
	};

	if (g_counts_kept)
		return;
	g_counts = c;
	g_counts_kept = 1;
}

/* in the new session, the counts go on: the viewer is in the zone again */
static void counts_again(void)
{
	const struct zone_counts *c = &g_counts;

	if (g_counts_kept) {
		g_zone.changes = c->changes;
		g_zone.nactions = c->nactions;
		g_zone.shop_opens = c->shop_opens;
		g_zone.appraisals = c->appraisals;
		g_zone.bought = c->bought;
		g_zone.bag_changes = c->bag_changes;
		g_zone.nchats = c->nchats;
		g_zone.events = c->events;
		g_zone.event_nums = c->event_nums;
		g_zone.event_answers = c->event_answers;
		g_zone.ntalks = c->ntalks;
		g_zone.moved = c->moved;
		g_zone.mog_menus = c->mog_menus;
	}
	g_counts_kept = 0;
	g_net = 1;
	g_placed = 0;
	g_logout_ms = 0;
	g_rising = 0;
	g_leave = 0;
	g_retry_at = 0;
	g_retries = 0;
}

/* the session over: its counts kept, every page and box shut */
static void session_end(void)
{
	if (g_net)
		counts_keep();
	escape();
	if (g_net)
		xi_zone_stop(&g_zone);
	g_net = 0;
	g_lost = 0;
	g_signing = 0;
	g_retry_at = 0;
}

/* Signs in again where the connection was lost, as the title does */
static void reconnect(void)
{
	session_end();
	log_line("signing in again, try %d\n", g_retries + 1);
	if (!net_start()) {
		if (++g_retries < RETRIES)
			g_retry_at = osGetTime() + RETRY_MS;
		return;
	}
	counts_again();
}

static void pad(u32 down)
{
	/* a fish on the line takes the buttons (fishing()) */
	if (fish_fighting())
		return;
	int paged = g_hp_page || g_main || g_menu || g_ev_page || g_shop ||
		    g_bags || g_mog || ev_state() == EV_ASK;

	if (held_b()) {
		escape();
		return;
	}
	/* L on the chat keyboard: where the line goes, not autorun */
	if (kb_is_open() && !g_chr_searching && !g_wf && down & KEY_L) {
		g_zoomed = 1;
		chat_mode_next();
		return;
	}
	if (kb_is_open() && down & KEY_B && g_wf) {
		wf_shut();
		return;
	}
	if (kb_is_open() && down & KEY_B) {
		kb_close();
		g_tell_to[0] = 0;
		g_tab_dirty = 1;
		if (g_chr_searching) {
			g_chr_searching = 0;
			show_main();
		}
		return;
	}
	/* a macro's sub-target being picked takes the D-pad, A and B */
	if (g_st_open) {
		subtarget_pad(down);
		return;
	}
	/* ZL or ZR held: the D-pad and face buttons are the hotbar's */
	if (g_hb_layer >= 0) {
		if (hotbar_press(down))
			return;
		down &= ~(u32)(KEY_DUP | KEY_DDOWN | KEY_DLEFT | KEY_DRIGHT |
			       KEY_A | KEY_B | KEY_X | KEY_Y);
	}
	/* the game's map shown: the D-pad (and A and B in its list) is its */
	if (!paged && g_tab == TAB_MAP && g_map && g_gmap && g_hb_layer < 0) {
		int list = g_gmap_list || g_wf;

		if (gmap_pad(down, keys_held()))
			down &= ~(u32)(KEY_DUP | KEY_DDOWN | KEY_DLEFT |
				       KEY_DRIGHT | (list ? KEY_A | KEY_B : 0));
	}
	/* the menus' sounds, as the game's */
	if (paged && down & (KEY_DUP | KEY_DDOWN))
		effect(EFFECT_MOVE);
	else if (paged && down & KEY_A)
		effect(EFFECT_CONFIRM);
	else if (paged && down & KEY_B)
		effect(EFFECT_CANCEL);
	else if (down & KEY_X)
		effect(EFFECT_CONFIRM);
	/* in a menu, the D-pad held goes on (hidSetRepeatParameters) */
	if ((g_hp_page || g_main || g_menu || g_ev_page || g_shop || g_bags ||
	     g_mog) &&
	    g_hb_layer < 0)
		down |= hidKeysDownRepeat() &
			(KEY_DUP | KEY_DDOWN | KEY_DLEFT | KEY_DRIGHT);
	/* an event asking for a number: the keyboard's number pad */
	if (ev_state() == EV_NUMBER) {
		ask_number();
		return;
	}
	if (ev_state() == EV_STRING) {
		ask_text();
		return;
	}
	/* an event waiting on the server: the buttons wait too */
	if (ev_waiting())
		return;
	/* an event waiting on us takes the buttons */
	if (ev_state() == EV_TEXT || ev_state() == EV_ASK) {
		ev_pad(down);
		return;
	}
	/* a prompt's answer comes before the lines said about it */
	if (g_res_prompt && down & (KEY_A | KEY_B)) {
		/* 0 accepts, 1 declines (0x01A's RaiseMenu, TractorMenu) */
		xi_zone_use(&g_zone, g_login.character, g_zone.self_index,
			    g_res_prompt == 1 ? XI_RAISE : XI_TRACTOR,
			    down & KEY_A ? 0 : 1);
		say_long(down & KEY_A ? "You accept." : "You decline.");
		g_res_prompt = 0;
		show_menu();
		return;
	}
	if (g_pf_prompt && down & (KEY_A | KEY_B)) {
		pf_answer(!!(down & KEY_A));
		show_menu();
		return;
	}
	if (g_invite_prompt && down & (KEY_A | KEY_B)) {
		xi_zone_invite_answer(&g_zone, !!(down & KEY_A));
		say_long(down & KEY_A ? "You join the party." :
					"You decline the invite.");
		g_invite_prompt = 0;
		show_menu();
		return;
	}
	if (g_trade_prompt && down & (KEY_A | KEY_B)) {
		xi_zone_trade_answer(&g_zone, down & KEY_A ? XI_TRADE_OPEN :
							     XI_TRADE_CANCEL);
		g_trade_prompt = 0;
		show_menu();
		return;
	}
	if (!g_hp_page && !g_main && !g_menu && !g_shop && !g_bags && !g_mog &&
	    said_pad(down))
		return;
	if (g_shop) {
		shop_pad(down);
		return;
	}
	if (g_bags) {
		bags_pad(down);
		return;
	}
	if (g_mog) {
		mog_pad(down);
		return;
	}
	if (g_hp_page) {
		hp_pad(down);
		return;
	}
	if (g_main) {
		main_pad(down);
		return;
	}
	if (down & KEY_X) {
		open_main();
		return;
	}
	if (g_menu) {
		menu_pad(down);
		return;
	}
	/* A targets the nearest, then opens the menu: at once with none near */
	if (down & KEY_A) {
		int had = g_target >= 0 || we_are_dead();

		if (!had)
			step_target(1);
		if (had && g_target == MH_DOOR && g_zone.in_mog_house)
			door_open();
		else if (had && npc(g_target))
			talk_to(g_target);
		else if (had || g_target < 0)
			open_menu();
	}
	if (down & KEY_B && g_map_from_guide && g_tab == TAB_MAP) {
		g_map_from_guide = 0;
		set_tab(TAB_MAIN);
		g_menu = 0;
		page_enter(MAIN_CHR_GUIDE);
		show_main();
		return;
	}
	if (down & KEY_B && !g_engaged)
		g_target = -1;
	else if (down & KEY_B)
		for (int i = 0; i < XI_ENTITIES; ++i)
			if (g_zone.entity[i].seen &&
			    g_zone.entity[i].id == g_fought)
				g_target = i;
	if ((down & (KEY_DLEFT | KEY_DRIGHT)) && !g_engaged)
		step_target(down & KEY_DRIGHT ? 1 : -1);
	if ((down & (KEY_DUP | KEY_DDOWN)) && !g_engaged)
		step_party(down & KEY_DDOWN ? 1 : -1);
	/* L let go, when it was not held to zoom: autorun */
	if (keys_up() & KEY_L) {
		if (!g_zoomed)
			g_autorun = !g_autorun;
		g_zoomed = 0;
	}
	/* SELECT: Main, Map and Chat in turn */
	if (down & KEY_SELECT)
		set_tab(g_tab == TAB_MAIN ? TAB_MAP :
			g_tab == TAB_MAP  ? TAB_CHAT :
					    TAB_MAIN);
	if (down & KEY_Y)
		set_tab(g_tab == TAB_MAP ? g_last_tab : TAB_MAP);
	if (down &
	    (KEY_A | KEY_B | KEY_DUP | KEY_DDOWN | KEY_DLEFT | KEY_DRIGHT)) {
		show_menu();
		show_health();
	}
}

/*
 * A touch of a page of ours: a row is the cursor's, and touched again,
 * chosen, as A chooses it
 */
/*
 * a tab touched: Config's or Emote's page opened with the tabs under
 * it, a tab shown, or any other menu opened as the Main Menu opens it
 */
static void tab_touch(int px)
{
	int what = tab_at(px);

	if (what < 0)
		set_tab(TAB_MAIN);
	else if (what == CMD_CONFIG)
		open_config();
	else if (what == CMD_EMOTES)
		open_emotes();
	else if (what == SLOT_CHAT)
		set_tab(TAB_CHAT);
	else if (what == CMD_MAP)
		set_tab(TAB_MAP);
	else {
		open_main();
		g_cmd = what;
		g_cmd_page = what >= CMD_XSQUAD;
		cmd_open();
		if (g_main)
			show_main();
	}
}

static void ui_touch(int px, int py)
{
	u8 top[DOS], slots[XI_BAG_SLOTS];
	int k;

	if (!g_main && !g_menu && !g_hp_page && !g_ev_page && !g_shop &&
	    !g_bags && !g_mog) {
		if (py >= TABS_Y)
			tab_touch(px);
		else if (stick_at(px, py))
			stick_press(stick_at(px, py));
		else if (g_tab == TAB_MAIN && pin_to_touch(px, py))
			;
		else if (chat_mode_at(px, py))
			chat_mode_next();
		/* the log touched: the keyboard, to say a line */
		else if (!party_touch(px, py) && py >= g_log_y &&
			 tab_page(g_tab) && !kb_is_open())
			say_line();
	} else if (py >= TABS_Y && ((g_main == MAIN_CONFIG && g_config_tab) ||
				    (g_main == MAIN_EMOTE && g_emote_tab))) {
		/* the tabs under Config or Emotes: another one shuts it */
		k = tab_at(px);
		if (k != (g_main == MAIN_CONFIG ? CMD_CONFIG : CMD_EMOTES)) {
			g_config_tab = 0;
			shut_main();
			tab_touch(px);
		}
	} else if (g_main == MAIN_TOP) {
		cmd_touch(px, py);
	} else if (g_main == MAIN_HOTBAR && g_hb_tab == HB_TAB_LIBRARY) {
		lib_touch(px, py);
	} else if (g_main == MAIN_WORN && g_ui) {
		k = worn_cell_at(px, py);
		if (k >= 0 && g_cell_slot[k] == g_main_at) {
			main_pad(KEY_A);
		} else if (k >= 0) {
			g_main_at = g_cell_slot[k];
			show_main();
		}
	} else if (g_main == MAIN_CHR_GUIDE) {
		if (chr_guide_tap(px, py))
			show_main();
	} else if (g_main == MAIN_ITEMS || g_main == MAIN_WORN ||
		   g_main == MAIN_PICK || g_main >= MAIN_QUESTS) {
		k = page_row_at(px, py,
				g_main == MAIN_ITEMS	? inventory(slots) :
				g_main == MAIN_WORN	? 16 :
				g_main == MAIN_PICK	? g_npick :
				g_main == MAIN_PARTY	? party_rows() :
				hotbar_page(g_main)	? hotbar_rows() :
				g_main >= MAIN_CHR_HOME ? chr_page_rows() :
							  log_page_rows(),
				g_main_top);
		if (k >= 0 && k == g_main_at) {
			main_pad(KEY_A);
		} else if (k >= 0) {
			g_main_at = k;
			show_main();
		}
	} else if (g_ev_page) {
		const char *list;
		int n, at;

		ev_choice(&list, &n, &at);
		k = page_row_at(px, py, n, g_ev_top);
		if (k >= 0 && k == g_ev_at) {
			ev_pad(KEY_A);
		} else if (k >= 0) {
			g_ev_at = k;
			show_ev_page();
		}
	} else if (g_hp_page) {
		k = page_row_at(px, py, g_hp_page == 1 ? 3 : g_hp_n, g_hp_top);
		if (k >= 0 && k == g_hp_at) {
			hp_pad(KEY_A);
		} else if (k >= 0) {
			g_hp_at = k;
			show_hp();
		}
	} else if (g_bags) {
		bags_touch(px, py);
	} else if (g_mog) {
		mog_touch(px, py);
	} else if (g_menu) {
		k = page_row_at(px, py, g_menu_list ? g_menu_n : menu_top(top),
				g_menu_top);
		if (k >= 0 && k == g_menu_at) {
			menu_pad(KEY_A);
		} else if (k >= 0) {
			g_menu_at = k;
			if (g_menu_list &&
			    !(g_menu_list == DO_MAGIC && g_magic_kind >= 0))
				g_list_at[g_menu_list] = k;
			show_menu();
		}
	}
}
