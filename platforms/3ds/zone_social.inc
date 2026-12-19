/*
 * Part of zone_main.c, which includes it:
 * map pins, co-op, Forever Offline and commands.
 */

static void chr_pins_draw(void)
{
	char rows[PIN_ROWS][PIN_CHARS], way[96];
	u32 colour[PIN_ROWS];
	const struct chr_area *way_a = NULL;
	const struct chr_entry *way_e = NULL;
	const char *way_step = NULL;
	float y = 4.0f;
	int nrows = 0;
	int pins = !g_chr_pins_off && g_chr_npins;
	struct way_place found;

	chr_kept_load();
	if (way_found() >= 0) {
		way_ready();
		if (way_place(way_found(), &found))
			pin_row(rows, colour, &nrows, found.name, PIN_TO_ROW);
	}
	if (pins && !chr_ready())
		pins = 0;
	for (int p = 0; pins && p < g_chr_npins; ++p) {
		const struct chr_area *a =
			chr_area(g_chr_pin[p].kind, g_chr_pin[p].which);
		char name[64], next[256], first[256], *rest;
		const char *step = NULL;
		size_t cut;

		for (int i = 0; a && i < a->n; ++i) {
			const struct chr_entry *e = chr_entry(a, i);

			if (e->id != g_chr_pin[p].id)
				continue;
			struct prog_sum sum;

			snprintf(name, sizeof(name), "%s", chr_text(e->name));
			if (prog_steps(&g_zone, a, e, NULL, 0, &sum) &&
			    sum.total) {
				snprintf(name + strlen(name),
					 sizeof(name) - strlen(name), "  %d/%d",
					 sum.done, sum.total);
				step = sum.next;
				snprintf(next, sizeof(next), "Next: %s %s",
					 sum.next ? chr_short(sum.next) : "-",
					 sum.count);
			} else {
				step = e->nsteps ? chr_step(e, 0) : NULL;
				snprintf(next, sizeof(next), "Next: %s",
					 step ? chr_short(step) : "-");
			}
			/* the first pin's step: the way to its place */
			if (!step && e->nsteps)
				step = chr_step(e, 0);
			if (!p && step) {
				way_a = a;
				way_e = e;
				way_step = step;
			}
			/* the name here, the next step below on two lines */
			cut = small_break(next, PIN_ROWS_W);
			rest = next + cut;
			snprintf(first, sizeof(first), "%.*s", (int)cut, next);
			while (*rest == ' ')
				++rest;
			fit_small(name, sizeof(name), PIN_TEXT_W);
			fit_small(rest, sizeof(next) - (size_t)(rest - next),
				  PIN_ROWS_W);
			ui_fill(PIN_X, y - 1, PIN_X + 4 + ui_small_width(name),
				y + 14, 0x00000070u);
			ui_print_small(PIN_X + 2, y, name, UI_GOLD);
			y += 17.0f;
			pin_row(rows, colour, &nrows, first, UI_WHITE);
			if (*rest)
				pin_row(rows, colour, &nrows, rest, UI_WHITE);
			break;
		}
	}
	/* the way: to the found place when chosen, else the first step */
	way[0] = 0;
	if (way_to_found() || way_step) {
		way_update(way_a, way_e, way_step);
		way_line(way, sizeof(way));
		fit_small(way, sizeof(way), PIN_ROWS_W);
	} else {
		g_nway = 0;
		g_way_head_ok = 0;
	}
	if (way[0])
		pin_row(rows, colour, &nrows, way, WAY_COLOUR_TEXT);
	pin_rows_set(rows, colour, nrows);
	g_pins_end = y;
}

static int chr_page_rows(void)
{
	if (g_chr_kind == CHR_KINDS && g_main == MAIN_CHR_HOME)
		return roe_home_rows();
	if (g_main == MAIN_ROE_SUBS)
		return roe_sub_rows();
	if (g_main == MAIN_ROE_OBJS)
		return roe_obj_rows();
	return g_main == MAIN_CHR_HOME	? chr_home_rows() :
	       g_main == MAIN_CHR_AREA	? g_chr_nrows :
	       g_main == MAIN_CHR_LINKS ? g_chr_nlinks + g_chr_nmaps :
					  0;
}

static void chr_open_guide(int k, int i, int back)
{
	g_chr_nhist = 0;
	chr_guide(k, i);
	g_chr_back = back;
	page_leave();
	page_enter(MAIN_CHR_GUIDE);
}

/* the guide's link k followed, B coming back: 1 when it opened */
static int chr_open_link(int k)
{
	if (g_chr_nhist == CHR_HISTORY)
		memmove(g_chr_hist, g_chr_hist + 1,
			sizeof(g_chr_hist) - sizeof(*g_chr_hist));
	if (g_chr_nhist < CHR_HISTORY)
		++g_chr_nhist;
	g_chr_hist[g_chr_nhist - 1] = g_chr_here;
	if (chr_go(g_chr_link[k]))
		return 1;
	--g_chr_nhist;
	return 0;
}

/* the guide of entry to, on the guide's page: 0 when there is none */
static int chr_go(struct chr_to to)
{
	const struct chr_area *a = chr_area(to.kind, to.which);

	for (int i = 0; a && i < a->n; ++i)
		if (chr_entry(a, i)->id == to.id) {
			g_chr_kind = to.kind;
			chr_guide(to.which, i);
			page_leave();
			page_enter(MAIN_CHR_GUIDE);
			return 1;
		}
	return 0;
}

/* the buttons on Chronicle's pages, after list_move */
static void chr_pad(u32 down)
{
	int n = chr_areas(g_chr_kind);

	if (g_main == MAIN_CHR_GUIDE && g_roe_id >= 0) {
		int most = g_chr_nlines > CHR_SEEN ? g_chr_nlines - CHR_SEEN :
						     0;

		g_chr_top += down & KEY_DDOWN ? 1 : down & KEY_DUP ? -1 : 0;
		g_chr_top = g_chr_top < 0    ? 0 :
			    g_chr_top > most ? most :
					       g_chr_top;
		if (down & KEY_A && roe_status(g_roe_id, NULL, NULL) == ROE_NOT)
			xi_zone_roe(&g_zone, (u16)g_roe_id, 1);
		else if (down & KEY_A && roe_claimable(g_roe_id))
			xi_zone_roe_claim(&g_zone, (u16)g_roe_id);
		else if (down & KEY_Y && roe_slot(g_roe_id) >= 0)
			xi_zone_roe(&g_zone, (u16)g_roe_id, 0);
		else if (down & KEY_B) {
			g_roe_id = -1;
			page_leave();
			page_enter(g_chr_back);
		}
		return;
	}
	if (g_main == MAIN_ROE_SUBS || g_main == MAIN_ROE_OBJS ||
	    (g_main == MAIN_CHR_HOME && g_chr_kind == CHR_KINDS)) {
		int at = g_main_at, back = g_main;

		if (down & KEY_B) {
			page_leave();
			page_enter(g_main == MAIN_ROE_OBJS ? MAIN_ROE_SUBS :
				   g_main == MAIN_ROE_SUBS ? MAIN_CHR_HOME :
							     MAIN_TOP);
		} else if (down & KEY_Y && g_main == MAIN_CHR_HOME) {
			g_chr_kind = CHR_MISSIONS;
			chr_find_now();
			g_main_at = g_main_top = 0;
		} else if (down & KEY_A && g_main == MAIN_CHR_HOME &&
			   at < g_roe_ncats) {
			g_roe_cat = at;
			page_leave();
			page_enter(MAIN_ROE_SUBS);
			g_main_at = g_main_top = 0;
		} else if (down & KEY_A && g_main == MAIN_ROE_SUBS) {
			u16 first;

			memcpy(&first, roe_cat(g_roe_cat) + 4, 2);
			g_roe_sub = first + at;
			page_leave();
			page_enter(MAIN_ROE_OBJS);
			g_main_at = g_main_top = 0;
		} else if (down & KEY_A &&
			   (g_main == MAIN_ROE_OBJS || at > g_roe_ncats)) {
			roe_guide(g_main == MAIN_ROE_OBJS ?
					  roe_obj_at(at) :
					  g_roe_current[at - g_roe_ncats - 1]);
			g_chr_back = back;
			page_leave();
			page_enter(MAIN_CHR_GUIDE);
		}
		return;
	}

	if (g_main == MAIN_CHR_LINKS) {
		if (down & KEY_A && g_main_at < g_chr_nlinks) {
			chr_open_link(g_main_at);
		} else if (down & KEY_A && g_main_at >= g_chr_nlinks &&
			   g_main_at < g_chr_nlinks + g_chr_nmaps) {
			chr_open_map(g_main_at - g_chr_nlinks);
		} else if (down & KEY_B) {
			page_leave();
			page_enter(MAIN_CHR_GUIDE);
		}
		return;
	}
	if (g_main == MAIN_CHR_GUIDE && down & KEY_Y &&
	    g_chr_nlinks + g_chr_nmaps) {
		page_leave();
		page_enter(MAIN_CHR_LINKS);
		g_main_at = g_main_top = 0;
		return;
	}
	if (g_main == MAIN_CHR_GUIDE &&
	    down & (KEY_SELECT | KEY_START | KEY_DRIGHT | KEY_DLEFT)) {
		const struct chr_area *a =
			chr_area(g_chr_here.kind, g_chr_here.which);

		for (int i = 0; a && i < a->n; ++i)
			if (chr_entry(a, i)->id == g_chr_here.id) {
				int top = g_chr_top;

				if (down & KEY_DRIGHT)
					prog_tick_next(&g_zone, a,
						       chr_entry(a, i));
				else if (down & KEY_DLEFT)
					prog_untick(a, chr_entry(a, i));
				else if (down & KEY_SELECT)
					chr_toggle(g_chr_pin, &g_chr_npins,
						   CHR_PINS, g_chr_here);
				else
					chr_toggle(g_chr_hide, &g_chr_nhides,
						   CHR_HIDES, g_chr_here);
				chr_guide(g_chr_here.which, i);
				g_chr_top = top;
				break;
			}
		return;
	}
	if (g_main == MAIN_CHR_GUIDE && down & KEY_B && g_chr_nhist) {
		chr_go(g_chr_hist[--g_chr_nhist]);
		return;
	}
	if (g_main == MAIN_CHR_GUIDE) {
		int most = g_chr_nlines > CHR_SEEN ? g_chr_nlines - CHR_SEEN :
						     0;

		g_chr_top += down & KEY_DDOWN ? 1 : down & KEY_DUP ? -1 : 0;
		g_chr_top += down & KEY_R ? CHR_SEEN :
			     down & KEY_L ? -CHR_SEEN :
					    0;
		g_chr_top = g_chr_top < 0    ? 0 :
			    g_chr_top > most ? most :
					       g_chr_top;
		if (down & KEY_B) {
			page_leave();
			page_enter(g_chr_back);
		}
		return;
	}
	if (down & KEY_B) {
		g_chr_query[0] = 0;
		page_leave();
		page_enter(g_main == MAIN_CHR_AREA ? MAIN_CHR_HOME : MAIN_TOP);
		if (g_main == MAIN_CHR_HOME)
			chr_find_now();
		return;
	}
	if (g_main == MAIN_CHR_HOME && down & KEY_Y) {
		/* Missions, Quests, then the Records when they are here */
		g_chr_kind = g_chr_kind == CHR_MISSIONS ? CHR_QUESTS :
			     roe_ready()		? CHR_KINDS :
							  CHR_MISSIONS;
		chr_find_now();
		g_main_at = g_main_top = 0;
	} else if (g_main == MAIN_CHR_HOME && down & KEY_A && g_main_at < n) {
		g_chr_area = g_main_at;
		g_chr_show = CHR_ALL;
		chr_list();
		page_leave();
		page_enter(MAIN_CHR_AREA);
		g_main_at = g_main_top = 0;
	} else if (g_main == MAIN_CHR_HOME && down & KEY_A && g_main_at > n) {
		chr_open_guide(g_chr_now[g_main_at - n - 1].area,
			       g_chr_now[g_main_at - n - 1].at, MAIN_CHR_HOME);
	} else if (g_main == MAIN_CHR_AREA && down & KEY_SELECT) {
		/* a search, typed with the keyboard over the list */
		g_chr_searching = 1;
		kb_open(1);
	} else if (g_main == MAIN_CHR_AREA && down & KEY_Y) {
		g_chr_show = (g_chr_show + 1) % CHR_FILTERS;
		chr_list();
		g_main_at = g_main_top = 0;
	} else if (g_main == MAIN_CHR_AREA && down & KEY_A &&
		   g_main_at < g_chr_nrows) {
		chr_open_guide(g_chr_area, g_chr_rows[g_main_at],
			       MAIN_CHR_AREA);
	}
}

/*
 * The Main Menu's Forever Offline page: the squad, through the server's
 * own !squad commands, as the kit's menu addon sends them. They go as
 * chat a second apart, each followed by "!squad panel", whose answer
 * comes as "squadpanel:" lines (squad.lua). Those are read here and
 * never reach the log.
 */
enum {
	XC_STATE,
	XC_SET,
	XC_START,
	XC_PAUSE,
	XC_OFF,
	XC_PULLER,
	XC_RANGE,
	XC_REST,
	XC_WANT,
	XC_ROWS
};
/* the camp, as the panel says it */
static int g_camp_on, g_camp_puller, g_camp_paused, g_camp_pulls;
static int g_camp_range = 30, g_camp_rest = 1;
static char g_camp_state[12] = "off";
/* the camp page's choices, sent with A: a mate's place (0: us), yalms */
static int g_xc_puller, g_xc_range = 30;
#define CAMP_RANGE_MIN 10 /* squad.lua CAMP_RANGE_LIMITS */
#define CAMP_RANGE_MAX 500

/*
 * !help's topics (help_command.lua). A topic's lines come as chat in
 * the moment after it is asked for; they fill the text page instead of
 * the log.
 */
static const char *const g_help_topic[][2] = {
	{ "squad", "Your mates" },	  { "gear", "Dressing your squad" },
	{ "fight", "How mates fight" },	  { "camp", "Camping and pulling" },
	{ "chat", "Party chat orders" },  { "bots", "Bot players" },
	{ "me", "Your character" },	  { "addons", "Windows and addons" },
	{ "new", "New in this version" },
};
#define XT_ROWS 96
#define HELP_WAIT_MS 3000
static char g_xt[XT_ROWS][64];
static int g_nxt;
static u64 g_help_until;
static char g_help_title[32];
static int g_xt_back = MAIN_XHELP; /* where B goes from the text page */

enum {
	XM_CALL,
	XM_ROLE,
	XM_MODE,
	XM_JOB,
	XM_SUB,
	XM_GEAR,
	XM_EQUIP,
	XM_UNEQUIP,
	XM_LOCK,
	XM_ROWS
};
enum { XS_CALL, XS_DISMISS, XS_GIVE, XS_AUTO, XS_REFRESH, XS_ROWS };
#define XQ_LINES 8
#define XQ_GAP_MS 1000
static char g_xq[XQ_LINES][64];
static u8 g_xq_ask[XQ_LINES]; /* its answer goes to the text page */
static u32 g_xq_first, g_xq_end;
static u64 g_xq_sent;
static struct mate g_pm[MATES], g_pmate;
static int g_npm;
static int g_pm_fresh; /* the next mate line starts the list again */
static int g_auto_equip, g_xm_lock = 1;

static void xq_send(const char *fmt, ...)
{
	va_list ap;

	if (g_xq_end - g_xq_first >= XQ_LINES)
		return;
	g_xq_ask[g_xq_end % XQ_LINES] = 0;
	va_start(ap, fmt);
	vsnprintf(g_xq[g_xq_end++ % XQ_LINES], sizeof(g_xq[0]), fmt, ap);
	va_end(ap);
}

/* a command, then the panel again to show what it changed */
static void xq_command(const char *fmt, ...)
{
	va_list ap;

	if (g_xq_end - g_xq_first >= XQ_LINES - 1)
		return;
	g_xq_ask[g_xq_end % XQ_LINES] = 0;
	va_start(ap, fmt);
	vsnprintf(g_xq[g_xq_end++ % XQ_LINES], sizeof(g_xq[0]), fmt, ap);
	va_end(ap);
	xq_send("!squad panel");
}

/*
 * A command whose answer is text to read: it opens the text page, and
 * the lines that come in the moment after it is sent fill it
 */
static void xq_ask(const char *title, int back, const char *fmt, ...)
{
	va_list ap;

	if (g_xq_end - g_xq_first >= XQ_LINES)
		return;
	g_xq_ask[g_xq_end % XQ_LINES] = 1;
	va_start(ap, fmt);
	vsnprintf(g_xq[g_xq_end++ % XQ_LINES], sizeof(g_xq[0]), fmt, ap);
	va_end(ap);
	snprintf(g_help_title, sizeof(g_help_title), "%s", title);
	g_xt_back = back;
	g_nxt = 0;
	page_leave();
	page_enter(MAIN_XTEXT);
	g_main_at = g_main_top = 0;
}

/* each frame: the next command, when the last went a moment ago */
static void xifo_tick(void)
{
	const char *line;
	int ask;

	if (g_xq_first == g_xq_end || osGetTime() - g_xq_sent < XQ_GAP_MS)
		return;
	ask = g_xq_ask[g_xq_first % XQ_LINES];
	line = g_xq[g_xq_first++ % XQ_LINES];
	if (!strcmp(line, "!squad panel"))
		g_pm_fresh = 1;
	if (ask) {
		g_nxt = 0;
		g_help_until = osGetTime() + HELP_WAIT_MS;
	}
	xi_zone_say(&g_zone, 0, line);
	g_xq_sent = osGetTime();
}

static int job_of(const char *name)
{
	for (size_t j = 1; j < ARRAY_SIZE(g_jobs); ++j)
		if (!strcmp(g_jobs[j], name))
			return (int)j;
	return 0;
}

static int word_of(const char *const *words, int n, const char *w)
{
	for (int i = 0; i < n; ++i)
		if (!strcmp(words[i], w))
			return i;
	return 0;
}

/*
 * squadpanel:<slot>|<name>|<job>|<level>|<sub or ->|<sub level>|<role>|
 * <mode>|<1 when out>|<switches>, one line a mate
 */
static void panel_mate(char **f, int n)
{
	struct mate *m;

	if (n < 9)
		return;
	if (g_pm_fresh) {
		g_npm = 0;
		g_pm_fresh = 0;
	}
	if (g_npm >= MATES)
		return;
	m = &g_pm[g_npm++];
	memset(m, 0, sizeof(*m));
	m->slot = atoi(f[0]);
	snprintf(m->name, sizeof(m->name), "%s", f[1]);
	m->mjob = job_of(f[2]);
	m->level = atoi(f[3]);
	m->sub = job_of(f[4]);
	m->sjob = m->sub;
	m->sub_level = atoi(f[5]);
	m->role = word_of(g_roles, ARRAY_SIZE(g_roles), f[6]);
	m->mode = word_of(g_modes, ARRAY_SIZE(g_modes), f[7]);
	m->out = atoi(f[8]);
}

static int xifo_page(int page)
{
	return page >= MAIN_XSQUAD && page <= MAIN_XTEXT;
}

/* camp|<on>|<puller's slot, 0: us>|<paused>|<pulls> */
static void panel_camp(char **f)
{
	g_camp_on = atoi(f[1]);
	g_camp_puller = atoi(f[2]);
	g_camp_paused = atoi(f[3]);
	g_camp_pulls = atoi(f[4]);
	g_xc_puller = 0;
	for (int k = 0; k < g_npm; ++k)
		if (g_pm[k].slot == g_camp_puller)
			g_xc_puller = k + 1;
}

/* a line of a topic asked for, wrapped into the text page's rows */
static int help_line(const struct xi_chat *c)
{
	int start[8], len[8], rows;

	if (!g_help_until || osGetTime() > g_help_until)
		return 0;
	if (c->name[0] &&
	    (g_zone.self_index >= XI_ENTITIES ||
	     strncmp(c->name, g_zone.entity[g_zone.self_index].name,
		     sizeof(c->name))))
		return 0;
	/* each line keeps the window open a moment longer */
	g_help_until = osGetTime() + HELP_WAIT_MS;
	rows = wrap(c->text, LIST_W - 56, start, len, 8);
	for (int i = 0; i < rows && g_nxt < XT_ROWS; ++i)
		snprintf(g_xt[g_nxt++], sizeof(g_xt[0]), "%.*s", len[i],
			 c->text + start[i]);
	if (g_main == MAIN_XTEXT)
		show_main();
	return 1;
}

/* 1 when text is the panel's, read and not to be shown */
static int panel_line(const char *text)
{
	char line[160], *f[12], *p;
	int n = 0;

	if (strncmp(text, "squadpanel:", 11))
		return 0;
	snprintf(line, sizeof(line), "%s", text + 11);
	for (p = line; n < (int)ARRAY_SIZE(f);) {
		f[n++] = p;
		p = strchr(p, '|');
		if (!p)
			break;
		*p++ = 0;
	}
	if (isdigit((unsigned char)f[0][0]))
		panel_mate(f, n);
	else if (!strcmp(f[0], "camp") && n >= 5)
		panel_camp(f);
	else if (!strcmp(f[0], "campst") && n >= 4)
		snprintf(g_camp_state, sizeof(g_camp_state), "%s", f[3]);
	else if (!strcmp(f[0], "camprange") && n >= 2)
		g_xc_range = g_camp_range = atoi(f[1]);
	else if (!strcmp(f[0], "adv") && n >= 3)
		g_camp_rest = atoi(f[2]);
	else if (!strcmp(f[0], "auto") && n >= 2)
		g_auto_equip = atoi(f[1]);
	if (g_main == MAIN_XMATE)
		xmate_again();
	if (xifo_page(g_main))
		show_main();
	return 1;
}

/*
 * Co-op: friends visiting this world, as the launcher's CO-OP page hosts
 * them. The service runs the kit's host, for the world's own account
 * only, and answers with the invite and the visitors.
 */
struct co_visitor {
	char guest[40], name[16], state[12];
	int online;
};
static struct co_visitor g_co_v[8];
static int g_co_nv, g_co_hosting, g_co_closing;
static int g_co_doomed = -1; /* the visitor A asked to kick, once more */
static char g_co_invite[300], g_co_world[32], g_co_said[160];
/* the Hub's short code for the invite, when it keeps one */
static char g_co_short[24];
static int g_co_text; /* the invite page shows the codes as text */
enum { CO_HOST, CO_INVITE, CO_JOIN, CO_ROWS };

static void co_join(int scan);
/* the largest QR code the invite takes: 57 modules a side */
#define CO_QR_MOST 10

static int co_ask(const char *fields)
{
	static char reply[4096];
	const char *at = NULL;
	char o[256], err[160];

	g_co_doomed = -1;
	g_co_said[0] = 0;
	if (!net_xifo(&g_login, fields, reply, sizeof(reply), err,
		      sizeof(err))) {
		snprintf(g_co_said, sizeof(g_co_said), "%s", err);
		return 0;
	}
	g_co_hosting = json_true(reply, "hosting");
	g_co_closing = json_true(reply, "closing");
	json_str(reply, "invite", g_co_invite, sizeof(g_co_invite));
	g_co_short[0] = 0;
	json_str(reply, "short", g_co_short, sizeof(g_co_short));
	json_str(reply, "world", g_co_world, sizeof(g_co_world));
	g_co_nv = 0;
	while (g_co_nv < (int)ARRAY_SIZE(g_co_v) &&
	       json_each(reply, "visitors", &at, o, sizeof(o))) {
		struct co_visitor *v = &g_co_v[g_co_nv++];

		memset(v, 0, sizeof(*v));
		json_str(o, "guest", v->guest, sizeof(v->guest));
		json_str(o, "name", v->name, sizeof(v->name));
		json_str(o, "state", v->state, sizeof(v->state));
		v->online = json_true(o, "online");
	}
	at = NULL;
	if (json_find(reply, "still") &&
	    json_each(reply, "still", &at, o, sizeof(o)))
		snprintf(g_co_said, sizeof(g_co_said),
			 "Visitors still playing go home when they log out.");
	return 1;
}

static void xcoop_row(int k, struct row *r)
{
	const struct co_visitor *v = &g_co_v[k - CO_ROWS];

	switch (k) {
	case CO_HOST:
		snprintf(r->left, sizeof(r->left), "Hosting");
		snprintf(r->right, sizeof(r->right), "%s",
			 g_co_hosting ? "On" :
			 g_co_closing ? "Closing" :
					"Off");
		r->colour = UI_GOLD;
		return;
	case CO_INVITE:
		snprintf(r->left, sizeof(r->left), "Invite");
		snprintf(r->right, sizeof(r->right), "%s",
			 g_co_hosting ? "A: show the code" : "Hosting is off");
		r->colour = g_co_hosting ? UI_WHITE : UI_GREY;
		return;
	case CO_JOIN:
		snprintf(r->left, sizeof(r->left), "Join a world");
		snprintf(r->right, sizeof(r->right), "A: type  Y: scan");
		r->colour = g_xifo_away ? UI_GREY : UI_WHITE;
		return;
	default:
		break;
	}
	if (k - CO_ROWS >= g_co_nv) {
		snprintf(r->left, sizeof(r->left), "%.63s", g_co_said);
		r->colour = UI_GREY;
		return;
	}
	snprintf(r->left, sizeof(r->left), "%s", v->name);
	snprintf(r->right, sizeof(r->right), "%s",
		 k - CO_ROWS == g_co_doomed ? "A again: kick" :
		 v->online		    ? "Playing" :
		 !strcmp(v->state, "left")  ? "Going home" :
					      "Away");
	r->colour = k - CO_ROWS == g_co_doomed ? BAD_COLOUR : UI_WHITE;
}

static int xcoop_rows(void)
{
	return CO_ROWS + g_co_nv + (g_co_said[0] != 0);
}

static void xcoop_pad(u32 down)
{
	char f[96], name[16];
	int k = g_main_at - CO_ROWS;

	if (g_xifo_away)
		return;

	if (g_main_at == CO_JOIN && down & (KEY_A | KEY_Y)) {
		co_join(!!(down & KEY_Y));
	} else if (down & KEY_Y) {
		co_ask("\"do\":\"host_status\"");
	} else if (!(down & KEY_A)) {
		return;
	} else if (g_main_at == CO_HOST) {
		co_ask(g_co_hosting ? "\"do\":\"host_off\"" :
				      "\"do\":\"host_on\"");
	} else if (g_main_at == CO_INVITE) {
		/* asked again: the short code comes after hosting starts */
		if (g_co_hosting && co_ask("\"do\":\"host_status\"") &&
		    g_co_hosting) {
			page_leave();
			page_enter(MAIN_XQR);
			g_co_text = 0;
		}
	} else if (k < g_co_nv && g_co_doomed != k) {
		g_co_doomed = k;
	} else if (k < g_co_nv) {
		snprintf(f, sizeof(f),
			 "\"do\":\"host_kick\",\"guest\":\"%.40s\"",
			 g_co_v[k].guest);
		snprintf(name, sizeof(name), "%s", g_co_v[k].name);
		if (co_ask(f))
			snprintf(g_co_said, sizeof(g_co_said),
				 "%s is being kicked.", name);
	}
	show_main();
}

/* the invite as text: the short code, and the long one wrapped */
static void xqr_text(void)
{
	int start[8], len[8], n;
	char line[64];

	ui_print(12, 36, "Short code", UI_GREY);
	ui_print(12, 54, g_co_short[0] ? g_co_short : "Not made yet",
		 g_co_short[0] ? UI_GOLD : UI_GREY);
	ui_print(12, 86, "Long code", UI_GREY);
	n = wrap(g_co_invite, UI_W - 24, start, len, 7);
	for (int k = 0; k < n; ++k) {
		snprintf(line, sizeof(line), "%.*s", len[k],
			 g_co_invite + start[k]);
		ui_print(12, 104 + 16 * k, line, UI_WHITE);
	}
}

/*
 * The invite as a QR code, for a friend's 3DS or phone to read, with the
 * short code under it. Y shows both codes as text, to type in.
 */
static void page_xqr(void)
{
	static uint8_t qr[qrcodegen_BUFFER_LEN_FOR_VERSION(CO_QR_MOST)];
	uint8_t work[sizeof(qr)];
	float x0, y0, s;
	int n;

	backdrop(g_co_world, "");
	if (g_co_text) {
		xqr_text();
	} else if (!qrcodegen_encodeText(g_co_invite, work, qr,
					 qrcodegen_Ecc_LOW,
					 qrcodegen_VERSION_MIN, CO_QR_MOST,
					 qrcodegen_Mask_AUTO, true)) {
		ui_print(12, 40, "The invite is too long for a code.",
			 BAD_COLOUR);
	} else {
		n = qrcodegen_getSize(qr);
		/* whole pixels a module, with four modules of white round */
		s = (float)(150 / (n + 8));
		x0 = (UI_W - s * (n + 8)) / 2;
		y0 = 28;
		ui_fill(x0, y0, x0 + s * (n + 8), y0 + s * (n + 8),
			0xFFFFFFFFu);
		for (int y = 0; y < n; ++y)
			for (int x = 0; x < n; ++x)
				if (qrcodegen_getModule(qr, x, y))
					ui_fill(x0 + s * (x + 4),
						y0 + s * (y + 4),
						x0 + s * (x + 5),
						y0 + s * (y + 5), 0x000000FFu);
		if (g_co_short[0])
			ui_print((UI_W - ui_print_width(g_co_short)) / 2,
				 y0 + s * (n + 8) + 8, g_co_short, UI_GOLD);
	}
	ui_print(12, 218,
		 keys_named(g_co_text ? "Y: the QR code  B: back" :
					"Y: as text  B: back"),
		 UI_GREY);
	ui_show(1);
}

static const char *puller_name(int k)
{
	return k ? g_pm[k - 1].name : "You";
}

static void xcamp_row(int k, struct row *r)
{
	static const char *const what[] = {
		"Camp",	      "Set camp here", "Start pulling",
		"",	      "Lift the camp", "Who pulls",
		"Pull range", "Rest at camp",  "What to pull",
	};

	snprintf(r->left, sizeof(r->left), "%s", what[k]);
	switch (k) {
	case XC_STATE:
		if (g_camp_on)
			snprintf(r->right, sizeof(r->right), "%s, %d pulls",
				 g_camp_paused ? "paused" : g_camp_state,
				 g_camp_pulls);
		else
			snprintf(r->right, sizeof(r->right), "none");
		r->colour = UI_GOLD;
		break;
	case XC_PAUSE:
		snprintf(r->left, sizeof(r->left), "%s",
			 g_camp_paused ? "Resume pulls" : "Pause pulls");
		break;
	case XC_PULLER:
		snprintf(r->right, sizeof(r->right), "%s",
			 puller_name(g_xc_puller));
		break;
	case XC_RANGE:
		snprintf(r->right, sizeof(r->right), "%d yalms", g_xc_range);
		break;
	case XC_REST:
		snprintf(r->right, sizeof(r->right), "%s",
			 g_camp_rest ? "On" : "Off");
		break;
	case XC_WANT:
		snprintf(r->right, sizeof(r->right), "A: type a name");
		break;
	default:
		break;
	}
}

static void xhelp_row(int k, struct row *r)
{
	snprintf(r->left, sizeof(r->left), "%s", g_help_topic[k][1]);
	snprintf(r->right, sizeof(r->right), "!help %s", g_help_topic[k][0]);
}

static void xtext_row(int k, struct row *r)
{
	snprintf(r->left, sizeof(r->left), "%s", g_xt[k]);
}

static void xsquad_row(int k, struct row *r)
{
	static const char *const more[] = { "Call all", "Dismiss all",
					    "Give an item", "Auto-equip",
					    "Refresh" };
	const struct mate *m = &g_pm[k];

	if (k >= g_npm) {
		snprintf(r->left, sizeof(r->left), "%s", more[k - g_npm]);
		if (k - g_npm == XS_AUTO)
			snprintf(r->right, sizeof(r->right), "%s",
				 g_auto_equip ? "On" : "Off");
		r->colour = UI_GREY;
		return;
	}
	snprintf(r->left, sizeof(r->left), "%s%s", m->name,
		 m->out ? "  (out)" : "");
	if (m->sub)
		snprintf(r->right, sizeof(r->right), "%s%d/%s%d",
			 job_name((u8)m->mjob), m->level, job_name((u8)m->sub),
			 m->sub_level);
	else
		snprintf(r->right, sizeof(r->right), "%s%d",
			 job_name((u8)m->mjob), m->level);
	r->colour = m->out ? UI_WHITE : UI_GREY;
}

static void xmate_row(int k, struct row *r)
{
	static const char *const what[] = {
		"",
		"Role",
		"Mode",
		"Main job",
		"Support job",
		"Gear worn",
		"Equip an item",
		"Take all gear off",
		"Gear lock",
	};
	const struct mate *m = &g_pmate;

	snprintf(r->left, sizeof(r->left), "%s", what[k]);
	switch (k) {
	case XM_CALL:
		snprintf(r->left, sizeof(r->left), "%s",
			 m->out ? "Dismiss" : "Call");
		r->colour = UI_GOLD;
		break;
	case XM_ROLE:
		snprintf(r->right, sizeof(r->right), "%s", g_roles[m->role]);
		break;
	case XM_MODE:
		snprintf(r->right, sizeof(r->right), "%s", g_modes[m->mode]);
		break;
	case XM_JOB:
		snprintf(r->right, sizeof(r->right), "%s",
			 job_name((u8)m->mjob));
		break;
	case XM_SUB:
		snprintf(r->right, sizeof(r->right), "%s",
			 m->sjob ? job_name((u8)m->sjob) : "None");
		break;
	case XM_LOCK:
		snprintf(r->right, sizeof(r->right), "%s",
			 g_xm_lock ? "Lock all" : "Unlock all");
		break;
	default:
		break;
	}
}

static int xifo_rows(void)
{
	switch (g_main) {
	case MAIN_XSQUAD:
		return g_npm + XS_ROWS;
	case MAIN_XMATE:
		return XM_ROWS;
	case MAIN_XCAMP:
		return XC_ROWS;
	case MAIN_XHELP:
		return (int)ARRAY_SIZE(g_help_topic);
	case MAIN_XCOOP:
		return xcoop_rows();
	case MAIN_XQR:
		return 0;
	default:
		return g_nxt;
	}
}

static void page_xifo(void)
{
	char corner[16];
	int out = 0;

	if (g_main == MAIN_XSQUAD) {
		for (int k = 0; k < g_npm; ++k)
			out += g_pm[k].out;
		snprintf(corner, sizeof(corner), "%d out", out);
		page_list("Squad", corner, g_npm + XS_ROWS, g_main_at,
			  g_main_top, xsquad_row, "",
			  "A: open  B: back  X: close");
	} else if (g_main == MAIN_XMATE) {
		page_list(g_pmate.name, "", XM_ROWS, g_main_at, g_main_top,
			  xmate_row, "",
			  "Left/Right: change  A: send  B: back");
	} else if (g_main == MAIN_XCAMP) {
		page_list("Camp", "", XC_ROWS, g_main_at, g_main_top, xcamp_row,
			  "", "Left/Right: change  A: send  B: back");
	} else if (g_main == MAIN_XHELP) {
		page_list("Help", "", ARRAY_SIZE(g_help_topic), g_main_at,
			  g_main_top, xhelp_row, "",
			  "A: read  B: back  X: close");
	} else if (g_main == MAIN_XCOOP) {
		page_list("Co-op", g_co_world, xcoop_rows(), g_main_at,
			  g_main_top, xcoop_row, "",
			  g_main_at >= CO_ROWS ?
				  "A twice: kick  Y: refresh" :
			  g_main_at == CO_JOIN ?
				  "A: type  Y: scan  B: back" :
				  "A: choose  Y: refresh  B: back");
	} else if (g_main == MAIN_XQR) {
		page_xqr();
	} else {
		page_list(g_help_title, "", g_nxt, g_main_at, g_main_top,
			  xtext_row, "Asking the server...",
			  "Up/Down: scroll  B: back  X: close");
	}
}

static void xcamp_pad(u32 down)
{
	char want[48];
	int step = down & KEY_DLEFT ? -1 : 1;

	if (down & (KEY_DLEFT | KEY_DRIGHT)) {
		if (g_main_at == XC_PULLER)
			g_xc_puller =
				(g_xc_puller + step + g_npm + 1) % (g_npm + 1);
		else if (g_main_at == XC_RANGE)
			g_xc_range = g_xc_range + step * 5 < CAMP_RANGE_MIN ?
					     CAMP_RANGE_MIN :
				     g_xc_range + step * 5 > CAMP_RANGE_MAX ?
					     CAMP_RANGE_MAX :
					     g_xc_range + step * 5;
		return;
	}
	if (!(down & KEY_A))
		return;
	switch (g_main_at) {
	case XC_STATE:
		xq_send("!squad panel");
		break;
	case XC_SET:
		xq_command("!squad camp");
		break;
	case XC_START:
		xq_command("!squad camp start");
		break;
	case XC_PAUSE:
		xq_command("!squad camp %s",
			   g_camp_paused ? "resume" : "pause");
		break;
	case XC_OFF:
		xq_command("!squad camp off");
		break;
	case XC_PULLER:
		if (g_xc_puller)
			xq_command("!squad pull %d",
				   g_pm[g_xc_puller - 1].slot);
		else
			xq_command("!squad pull me");
		break;
	case XC_RANGE:
		xq_command("!squad camp range %d", g_xc_range);
		break;
	case XC_REST:
		xq_command("!squad camp rest %s", g_camp_rest ? "off" : "on");
		break;
	default:
		want[0] = 0;
		if (!type_text("A monster's name, or any", want, sizeof(want)))
			break;
		/* the command takes a name with _ for its spaces */
		for (char *p = want; *p; ++p)
			if (*p == ' ')
				*p = '_';
		xq_command("!squad camp want %s", want[0] ? want : "any");
		break;
	}
}

/* the mate open, as the panel last said it */
static void xmate_again(void)
{
	for (int k = 0; k < g_npm; ++k)
		if (g_pm[k].slot == g_pmate.slot)
			g_pmate.out = g_pm[k].out;
}

static void xmate_pad(u32 down)
{
	struct mate *m = &g_pmate;
	char item[40];
	int step = down & KEY_DLEFT ? -1 : 1;

	if (down & (KEY_DLEFT | KEY_DRIGHT)) {
		if (g_main_at == XM_ROLE)
			m->role = (m->role + step + 5) % 5;
		else if (g_main_at == XM_MODE)
			m->mode = (m->mode + step + 3) % 3;
		else if (g_main_at == XM_JOB)
			m->mjob = (m->mjob - 1 + 18 + step) % 18 + 1;
		else if (g_main_at == XM_SUB)
			m->sjob = (m->sjob + 19 + step) % 19;
		else if (g_main_at == XM_LOCK)
			g_xm_lock = !g_xm_lock;
		return;
	}
	if (!(down & KEY_A))
		return;
	switch (g_main_at) {
	case XM_CALL:
		xq_command("!squad %s %d", m->out ? "dismiss" : "call",
			   m->slot);
		break;
	case XM_ROLE:
		xq_command("!squad role %d %s", m->slot, g_roles[m->role]);
		break;
	case XM_MODE:
		xq_command("!squad mode %d %s", m->slot, g_modes[m->mode]);
		break;
	case XM_JOB:
		xq_command("!squad job %d %s", m->slot, job_name((u8)m->mjob));
		break;
	case XM_SUB:
		xq_command("!squad sub %d %s", m->slot,
			   m->sjob ? job_name((u8)m->sjob) : "none");
		break;
	case XM_GEAR:
		xq_ask(m->name, MAIN_XMATE, "!squad gear %d", m->slot);
		break;
	case XM_EQUIP:
		item[0] = 0;
		if (type_text("An item's name", item, sizeof(item)) && item[0])
			xq_ask(m->name, MAIN_XMATE, "!squad equip %d %s",
			       m->slot, item);
		break;
	case XM_UNEQUIP:
		xq_ask(m->name, MAIN_XMATE, "!squad unequip %d all", m->slot);
		break;
	default:
		xq_ask(m->name, MAIN_XMATE, "!squad gearlock %d all %s",
		       m->slot, g_xm_lock ? "on" : "off");
		break;
	}
}

/*
 * A Forever Offline page from its Main Menu button: Squad, Camp, Help or
 * Co-op, each asking the server for what it shows
 */
static void xifo_open(int page)
{
	page_leave();
	page_enter(page);
	if (page == MAIN_XCOOP && g_xifo_away) {
		g_co_hosting = g_co_closing = g_co_nv = 0;
		snprintf(g_co_said, sizeof(g_co_said),
			 "Co-op works at home: come home first.");
	} else if (page == MAIN_XCOOP) {
		co_ask("\"do\":\"host_status\"");
	} else if (page != MAIN_XHELP) {
		xq_send("!squad panel");
	}
}

/* the Forever Offline pages' buttons */
static void xifo_pad(u32 down)
{
	char item[40];

	if (down & KEY_B) {
		/* the buttons' pages go back to their Main Menu page */
		if (g_main == MAIN_XSQUAD || g_main == MAIN_XCAMP ||
		    g_main == MAIN_XHELP || g_main == MAIN_XCOOP)
			g_cmd_page = 1;
		page_leave();
		page_enter(g_main == MAIN_XMATE ? MAIN_XSQUAD :
			   g_main == MAIN_XTEXT ? g_xt_back :
			   g_main == MAIN_XQR	? MAIN_XCOOP :
						  MAIN_TOP);
		return;
	}
	if (g_main == MAIN_XCOOP) {
		xcoop_pad(down);
		return;
	}
	if (g_main == MAIN_XMATE) {
		xmate_pad(down);
		return;
	}
	if (g_main == MAIN_XCAMP) {
		xcamp_pad(down);
		return;
	}
	if (g_main == MAIN_XQR && down & KEY_Y) {
		g_co_text = !g_co_text;
		show_main();
		return;
	}
	if (!(down & KEY_A) || g_main == MAIN_XTEXT || g_main == MAIN_XQR)
		return;
	if (g_main == MAIN_XHELP) {
		xq_ask(g_help_topic[g_main_at][1], MAIN_XHELP, "!help %s",
		       g_help_topic[g_main_at][0]);
	} else if (g_main_at < g_npm) {
		g_pmate = g_pm[g_main_at];
		page_leave();
		page_enter(MAIN_XMATE);
		g_main_at = g_main_top = 0;
	} else if (g_main_at - g_npm == XS_CALL) {
		xq_command("!squad call all");
	} else if (g_main_at - g_npm == XS_DISMISS) {
		xq_command("!squad dismiss");
	} else if (g_main_at - g_npm == XS_GIVE) {
		item[0] = 0;
		if (type_text("An item from your bags", item, sizeof(item)) &&
		    item[0])
			xq_ask("Give an item", MAIN_XSQUAD, "!squad give %s",
			       item);
	} else if (g_main_at - g_npm == XS_AUTO) {
		xq_command("!squad autoequip %s", g_auto_equip ? "off" : "on");
	} else {
		xq_send("!squad panel");
	}
}

static void show_main(void)
{
	static const char *const top[] = { "Status", "Items", "Equipment" };

	/* a page that shut the menu (a guide's map) leaves nothing to show */
	if (g_main == MAIN_SHUT)
		return;
	if (g_ui) {
		if (g_main == MAIN_TOP)
			show_cmds();
		else if (g_main == MAIN_STATUS)
			page_status();
		else if (g_main == MAIN_ITEMS)
			page_items();
		else if (g_main == MAIN_WORN)
			page_worn();
		else if (g_main == MAIN_SYNTH)
			page_synth();
		else if (g_main == MAIN_EMOTE)
			page_emote();
		else if (g_main == MAIN_CONFIG)
			page_config();
		else if (g_main == MAIN_PARTY)
			page_party();
		else if (g_main == MAIN_SCAN)
			page_scan();
		else if (g_main == MAIN_BAZAAR)
			page_bazaar();
		else if (g_main == MAIN_SETS)
			page_sets();
		else if (g_main == MAIN_SEA)
			page_sea();
		else if (g_main == MAIN_MOUNTS)
			page_mounts();
		else if (g_main == MAIN_BLACK)
			page_black();
		else if (pf_page(g_main))
			page_pf();
		else if (xifo_page(g_main))
			page_xifo();
		else if (hotbar_page(g_main))
			page_hotbar();
		else if (g_main >= MAIN_CHR_HOME)
			page_chr();
		else if (g_main >= MAIN_STATUS_MENU)
			page_stats();
		else if (g_main >= MAIN_QUESTS)
			page_logs();
		else
			page_pick();
		return;
	}
	ui_show(0);
	consoleSelect(g_text);
	consoleClear();
	if (g_main == MAIN_TOP) {
		printf("Main menu\n\n");
		for (int i = 0; i < 3; ++i)
			printf("%c %s\n", i == g_main_at ? '>' : ' ', top[i]);
	} else if (g_main == MAIN_STATUS) {
		main_status();
	} else if (g_main == MAIN_ITEMS) {
		main_items();
	} else {
		main_worn();
	}
	printf(g_main == MAIN_ITEMS ?
		       "\x1b[27;0HA: use  Y: on target  SELECT: sort" :
		       "\x1b[27;0HA: open  B: back  X: close");
	on_tab(TAB_DEBUG);
}

static void open_main(void)
{
	if (g_tab == TAB_MAP)
		set_tab(TAB_MAIN);
	g_menu = 0;
	g_cmd_page = 0;
	if (g_cmd > CMD_XIFO)
		g_cmd = CMD_XIFO;
	page_enter(MAIN_TOP);
	show_main();
}

static void shut_main(void)
{
	page_leave();
	g_main = MAIN_SHUT;
	g_emote_tab = 0;
	g_drop_slot = -1;
	set_tab(g_tab);
}

/* the Emote tab: the Emotes page, the tabs under it */
static void open_emotes(void)
{
	if (g_tab == TAB_MAP || g_tab == TAB_DEBUG)
		set_tab(g_last_tab == TAB_DEBUG ? TAB_MAIN : g_last_tab);
	g_menu = 0;
	page_enter(MAIN_EMOTE);
	g_emote_tab = 1;
	show_main();
}

/* the Config tab: our settings, the debug log among them */
static void open_config(void)
{
	if (g_tab == TAB_MAP || g_tab == TAB_DEBUG)
		set_tab(g_last_tab == TAB_DEBUG ? TAB_MAIN : g_last_tab);
	g_menu = 0;
	page_enter(MAIN_CONFIG);
	g_config_tab = 1;
	g_cfg_section = -1;
	show_main();
}

/* a button of the first page: its page, list or tab */
static void cmd_open(void)
{
	if (g_cmd == CMD_STATUS || g_cmd == CMD_ITEMS ||
	    g_cmd == CMD_EQUIPMENT) {
		page_leave();
		page_enter(g_cmd == CMD_STATUS ? MAIN_STATUS_MENU :
			   g_cmd == CMD_ITEMS  ? MAIN_ITEMS :
						 MAIN_WORN);
	} else if (g_cmd == CMD_MAGIC || g_cmd == CMD_ABILITIES) {
		shut_main();
		open_list(g_cmd == CMD_MAGIC);
	} else if ((g_cmd == CMD_QUESTS || g_cmd == CMD_MISSIONS) &&
		   chr_ready()) {
		g_chr_kind = g_cmd == CMD_QUESTS ? CHR_QUESTS : CHR_MISSIONS;
		chr_find_now();
		page_leave();
		page_enter(MAIN_CHR_HOME);
	} else if (g_cmd == CMD_QUESTS || g_cmd == CMD_MISSIONS) {
		page_leave();
		page_enter(g_cmd == CMD_QUESTS ? MAIN_QUESTS : MAIN_MISSIONS);
	} else if (g_cmd == CMD_KEY_ITEMS) {
		page_leave();
		key_item_rows();
		page_enter(MAIN_LOG);
		g_main_at = g_main_top = 0;
	} else if (g_cmd == CMD_REGION_INFO) {
		page_leave();
		page_enter(MAIN_REGIONS);
	} else if (g_cmd == CMD_CONFIG) {
		page_leave();
		page_enter(MAIN_CONFIG);
		g_cfg_section = -1;
	} else if (g_cmd == CMD_HOTBAR) {
		page_leave();
		page_enter(MAIN_HOTBAR);
	} else if (g_cmd == CMD_SYNTHESIS) {
		page_leave();
		page_enter(MAIN_SYNTH);
	} else if (g_cmd == CMD_EMOTES) {
		page_leave();
		page_enter(MAIN_EMOTE);
	} else if (g_cmd == CMD_TIME) {
		page_leave();
		time_text();
		page_enter(MAIN_INFO_TEXT);
	} else if (g_cmd == CMD_TRADE) {
		shut_main();
		main_trade();
	} else if (g_cmd == CMD_PARTY) {
		page_leave();
		page_enter(MAIN_PARTY);
	} else if (g_cmd == CMD_BAZAAR) {
		xi_zone_bazaar_setting(&g_zone, 1);
		page_leave();
		page_enter(MAIN_BAZAAR);
		g_main_at = g_main_top = 0;
	} else if (g_cmd == CMD_PHOTO) {
		shut_main();
		photo_begin();
	} else if (g_cmd >= CMD_XIFO && !xifo_game()) {
		shut_main();
		say_long("Only on an XI: Forever Offline server.");
	} else if (g_cmd == CMD_XIFO) {
		g_cmd_page = 1;
		g_cmd = CMD_XSQUAD;
	} else if (g_cmd >= CMD_XSQUAD) {
		static const int page[] = { MAIN_XSQUAD, MAIN_XCAMP, MAIN_XHELP,
					    MAIN_XCOOP };

		xifo_open(page[g_cmd - CMD_XSQUAD]);
	} else if (g_cmd == CMD_WIDESCAN) {
		xi_zone_widescan(&g_zone);
		page_leave();
		page_enter(MAIN_SCAN);
		g_main_at = g_main_top = 0;
	} else {
		shut_main();
		/* Linkshell: the Chat tab, saying to the linkshell */
		if (g_cmd == CMD_LINKSHELL)
			g_chat_mode = 4;
		set_tab(g_cmd == CMD_LINKSHELL ? TAB_CHAT : TAB_MAP);
	}
}

/*
 * the first page's D-pad: round its rows and across its columns; L and
 * R to the other page
 */
static void cmd_pad(u32 down)
{
	int at = cmd_place_of(g_cmd);
	int col = at % CMD_COLS, row = at / CMD_COLS;
	int rows;

	if (xifo_game() && down & (KEY_L | KEY_R)) {
		g_cmd_page = (g_cmd_page + 1) % CMD_PAGES;
		g_cmd = g_cmd_page ? CMD_XSQUAD : CMD_XIFO;
		return;
	}
	rows = (cmd_count() + CMD_COLS - 1) / CMD_COLS;

	if (down & KEY_DUP)
		row = (row + rows - 1) % rows;
	if (down & KEY_DDOWN)
		row = (row + 1) % rows;
	if (down & KEY_DLEFT)
		col = (col + CMD_COLS - 1) % CMD_COLS;
	if (down & KEY_DRIGHT)
		col = (col + 1) % CMD_COLS;
	at = row * CMD_COLS + col;
	if (at >= cmd_count())
		at = cmd_count() - 1;
	g_cmd = cmd_id(at);
	if (down & KEY_A)
		cmd_open();
	else if (down & KEY_Y)
		tabpick_open(g_cmd, g_cmd_name[g_cmd]);
}

/*
 * a touch of the first page: the button under it, opened when let go,
 * or held, put on a tab (cmd_press)
 */
static void cmd_touch(int px, int py)
{
	if (tabpick_touch(px, py)) {
		config_save();
		show_main();
		return;
	}
	for (int i = 0; i < cmd_count(); ++i) {
		int x, y;

		cmd_place(i, &x, &y);
		if (px >= x && px < x + CMD_W && py >= y && py < y + CMD_H) {
			g_cmd = cmd_id(i);
			tabslots_press();
			show_main();
			return;
		}
	}
}

/* each frame: a Main Menu button pressed is opened, or put on a tab */
static void cmd_press(void)
{
	switch (tabslots_press_poll()) {
	case TAB_PRESS_OPEN:
		if (g_main != MAIN_TOP)
			return;
		cmd_open();
		if (g_main)
			show_main();
		break;
	case TAB_PRESS_HELD:
		if (g_main != MAIN_TOP)
			return;
		tabpick_open(g_cmd, g_cmd_name[g_cmd]);
		show_main();
		break;
	}
}

/* the item at slot on entity t, or on us when t is -1 */
static void item_on(int slot, int t)
{
	int us = t < 0;
	u32 who = us ? g_login.character : g_zone.entity[t].id;
	u16 index = us ? g_zone.self_index : (u16)t;

	xi_zone_item(&g_zone, who, index, 0, slot);
	log_line("item %u on %08lx\n", g_zone.bag[0][slot].id, who);
}

/* the item at slot, on us, or with on_target on the target if there is one */
static void item_use(int slot, int on_target)
{
	item_on(slot, on_target ? g_target : -1);
}

static void main_pad(u32 down)
{
	u8 slots[XI_BAG_SLOTS];
	int n;

	/* it comes each frame: the page is made again only for a button */
	if (!down)
		return;
	if (g_main == MAIN_PICK)
		list_picks();
	n = g_main == MAIN_TOP		? 3 :
	    g_main == MAIN_ITEMS	? inventory(slots) :
	    g_ui && g_main == MAIN_WORN ? 16 :
	    g_main == MAIN_PICK		? g_npick :
	    g_main == MAIN_PARTY	? party_rows() :
	    xifo_page(g_main)		? xifo_rows() :
	    g_main >= MAIN_CHR_HOME	? chr_page_rows() :
					  log_page_rows();
	if (!tabpick_is_open() &&
	    (down & KEY_X || (g_ui && g_main == MAIN_TOP && down & KEY_B))) {
		shut_main();
		return;
	}
	if (g_ui && g_main == MAIN_TOP && tabpick_pad(down)) {
		config_save();
		show_main();
		return;
	}
	if (g_ui && g_main == MAIN_TOP) {
		cmd_pad(down);
		if (g_main)
			show_main();
		return;
	}
	if (hotbar_page(g_main)) {
		hotbar_pad(down);
		show_main();
		return;
	}
	if (xifo_page(g_main)) {
		list_move(down, n, PAGE_ROWS, &g_main_at, &g_main_top);
		xifo_pad(down);
		show_main();
		return;
	}
	if (pf_page(g_main)) {
		list_move(down, pf_rows(), PAGE_ROWS, &g_main_at, &g_main_top);
		pf_pad(down);
		show_main();
		return;
	}
	if (g_ui && g_main == MAIN_WORN &&
	    down & (KEY_DUP | KEY_DDOWN | KEY_DLEFT | KEY_DRIGHT)) {
		worn_move(down);
		show_main();
		return;
	}
	if (g_main == MAIN_ITEMS &&
	    item_drop_pad(down, g_main_at < n ? slots[g_main_at] : -1)) {
		show_main();
		return;
	}
	list_move(down, n, g_ui ? PAGE_ROWS : MAIN_ROWS, &g_main_at,
		  &g_main_top);
	if (g_main == MAIN_CONFIG) {
		config_pad(down);
	} else if (g_main == MAIN_SCAN && down & (KEY_A | KEY_Y)) {
		scan_pad(down);
	} else if (g_main == MAIN_BAZAAR) {
		bazaar_pad(down);
	} else if (g_main == MAIN_SETS) {
		sets_pad(down);
	} else if (g_main == MAIN_BLACK && down & KEY_A) {
		if (g_main_at < g_zone.nblack)
			xi_zone_blacklist(&g_zone, g_zone.black[g_main_at].id,
					  g_zone.black[g_main_at].name, 0);
		return;
	} else if (g_main == MAIN_MOUNTS && down & KEY_A) {
		mount_call();
		return;
	} else if (g_main == MAIN_SEA && down & KEY_A) {
		sea_tell();
		return;
	} else if (down & KEY_Y && g_main == MAIN_WORN && g_ui) {
		page_leave();
		page_enter(MAIN_SETS);
	} else if (g_main == MAIN_PARTY) {
		party_pad(down);
	} else if (g_main == MAIN_SYNTH) {
		synth_pad(down);
	} else if (g_main == MAIN_EMOTE) {
		emote_pad(down);
	} else if (g_main >= MAIN_CHR_HOME) {
		chr_pad(down);
	} else if (g_main >= MAIN_STATUS_MENU) {
		stats_pad(down);
	} else if (g_main >= MAIN_QUESTS) {
		log_pad(down);
	} else if (down & KEY_A && g_main == MAIN_TOP) {
		int page = MAIN_STATUS + g_main_at;

		page_leave();
		page_enter(page);
	} else if (down & KEY_A && g_main == MAIN_WORN && g_ui) {
		pick_enter();
	} else if (down & KEY_A && g_main == MAIN_PICK) {
		pick_wear();
	} else if (down & (KEY_A | KEY_Y) && g_main == MAIN_ITEMS &&
		   g_main_at < n) {
		/* gear is worn or taken off with A, anything else used */
		if (!(down & KEY_A) || !item_wear(slots[g_main_at]))
			item_use(slots[g_main_at], !!(down & KEY_Y));
	} else if (down & KEY_SELECT && g_main == MAIN_ITEMS) {
		xi_zone_sort(&g_zone, 0);
	} else if (down & KEY_B && g_main == MAIN_PICK) {
		page_enter(MAIN_WORN);
	} else if (down & KEY_B && g_main == MAIN_TOP) {
		shut_main();
		return;
	} else if (down & KEY_B) {
		page_leave();
		page_enter(g_main == MAIN_STATUS ? MAIN_STATUS_MENU : MAIN_TOP);
	}
	show_main();
}

/*
 * The command menu (A), on the Main tab's rows 20 to 27: what can be
 * done, then a list of the spells, job abilities or weapon skills we
 * know (0x0AA, 0x0AC), used on the target or on us
 */
enum {
	DO_HOME,
	DO_ATTACK,
	DO_DISENGAGE,
	DO_RANGED,
	DO_BAZAAR,
	DO_FISH,
	DO_TALK,
	DO_MAGIC,
	DO_ABILITY,
	DO_SKILL,
	DO_TRADE,
	DO_CHECK,
	DO_BAGS,
	DO_TRUST,
	DO_CHAT,
	DO_INVITE,
	DO_KICK,
	DO_LEADER,
	DO_ALLIANCE,
	DO_MOUNT,
	DO_DISMOUNT,
	DO_DIG,
	DO_BLACKLIST,
	DOS
};
#define MENU_ROWS 6
static int g_menu_list; /* 0 for the first page, else DO_MAGIC... */
/* the Magic list's kind of spell (MAGIC_ALL...); -1 while choosing one */
static int g_magic_kind = -1;
static int g_menu_at, g_menu_top, g_menu_n;
static u16 g_menu_ids[1024];
/* where each list's cursor was */
static int g_list_at[DOS], g_list_top[DOS];
/*
 * in each Magic school and Abilities kind ([0] and [1]): where it was,
 * KINDS_MOST more than either has
 */
#define KINDS_MOST 16
static int g_kind_at[2][KINDS_MOST], g_kind_top[2][KINDS_MOST];

static int known(int what, u16 *ids);
static void talk_to(int i);
static void trade_ask(int i);
static void tell(int i);
static int other_player(int i);
static int npc(int i);

/*
 * What is offered in a trade: inventory slots and how many of each, kept
 * till the trade is handed over or let go
 */
static u8 g_offer_slot[XI_TRADE_SLOTS];
static u32 g_offer_count[XI_TRADE_SLOTS];
static int g_noffer;
/*
 * A trade with another player: open, with whom, asked of us and not yet
 * answered, and who has confirmed it as it stands
 */
static int g_ptrade, g_trade_prompt, g_we_ok, g_they_ok;
/* a party invite come and not yet answered */
static int g_invite_prompt;

/*
 * CatsEyeXI's Party Finder, as its partyfinder add-on (MIT,
 * github.com/CatsAndBoats/cexi-addons) speaks to the server in 0x1A2:
 * the listings by category, registering as looking for a group (LFG) or
 * for members (LFM), and join requests. The byte at +4 says what a
 * packet is. Nothing is sent until the page is opened, so other servers
 * never see it.
 */
enum { PF_REGISTER = 1, PF_WITHDRAW, PF_REFRESH, PF_JOIN = 8, PF_RESPOND };
enum {
	PF_CLEAR,
	PF_ENTRY,
	PF_END,
	PF_REGISTERED,
	PF_WITHDRAWN,
	PF_JOIN_ASKED = 11,
	PF_JOIN_RESULT,
	PF_CHANGED = 14
};
enum { PF_UNASKED, PF_ASKED, PF_ON, PF_NONE };
#define PF_MOST 64
#define PF_WAIT_MS 6000 /* the add-on's wait for an answer, three times */
#define PF_TRIES 3
#define PF_ASKS 4
static const char *const g_pf_cats[] = { "All",	 "EXP",	   "Mission",
					 "BCNM", "Mentor", "Venture" };
static const char *const g_pf_roles[] = { "Any", "Tank", "Healer", "Support",
					  "DPS" };
struct pf_entry {
	u32 id;
	u8 cat, job, level, sub, sub_level, role, kind, size;
	char name[17], comment[65];
};
static struct pf_entry g_pf[PF_MOST], g_pf_new[PF_MOST];
static int g_npf, g_npf_new, g_pf_state, g_pf_tries;
static u64 g_pf_asked;
static int g_pf_cat; /* the category shown, 0 all */
static int g_pf_registered;
static char g_pf_leader[17]; /* asked to join: this leader's invite is taken */
/* what Register sends: LFG (1) or LFM (2), and the rest */
static int g_pf_kind = 1, g_pf_reg_cat = 1, g_pf_role, g_pf_auto, g_pf_min;
static char g_pf_comment[61];
/* join requests to our listing, the first in the prompt */
static struct {
	char name[17];
	u8 job, level, role;
} g_pf_ask[PF_ASKS];
static int g_pf_asks, g_pf_prompt;
/* a Raise (1) or a Tractor (2) offered and not yet answered (0x0F9) */
static int g_res_prompt;
static u32 g_trade_with;

/* a list of the first page's, its cursor where it was */
static void list_enter(int what)
{
	g_menu_list = what;
	g_magic_kind = -1;
	if (what == DO_TRADE)
		g_noffer = 0;
	g_menu_n = known(what, g_menu_ids);
	g_menu_at = g_list_at[what];
	g_menu_top = g_list_top[what];
	list_move(0, g_menu_n, g_ui ? PAGE_ROWS : MENU_ROWS, &g_menu_at,
		  &g_menu_top);
}

/* a player not us and not of our party: one to tell, trade and check */
static int other_player(int i)
{
	return i >= 0 && i != g_zone.self_index && g_zone.entity[i].is_player &&
	       !in_party(i);
}

/* an NPC or an object: A talks to it or opens it at once */
static int npc(int i)
{
	return i >= 0 && i != g_zone.self_index && !monster(i) &&
	       !g_zone.entity[i].is_player && !in_party(i);
}

/* Trust is offered with any nation's Trust permit (key items) */
static int trust_permit(void)
{
	return have_key_item(2497) || have_key_item(2499) ||
	       have_key_item(2501);
}

/* a fishing rod in the ranged slot: its skill (equip.bin's +14) 48 */
#define SKILL_FISHING 48
static int rod_worn(void)
{
	const struct xi_worn *w = &g_zone.worn[2];
	const u8 *row;

	if (!w->slot || w->bag >= XI_BAGS || w->slot >= XI_BAG_SLOTS)
		return 0;
	row = gear_row(g_zone.bag[w->bag][w->slot].id);
	return row && g_gear_row >= 16 && row[14] == SKILL_FISHING;
}

static int menu_top(u8 *what)
{
	int n = 0;

	if (we_are_dead()) {
		what[n++] = DO_HOME;
		return n;
	}
	/*
	 * as the game's: a monster is fought, another player told and
	 * traded with, both checked; a party member (a trust too) and we
	 * have Magic, Abilities and Items. An NPC has no menu: A talks.
	 */
	if (monster(g_target))
		what[n++] = g_engaged ? DO_DISENGAGE : DO_ATTACK;
	/* with a ranged weapon or ammunition worn (slots 2 and 3) */
	if (monster(g_target) && (g_zone.worn[2].slot || g_zone.worn[3].slot))
		what[n++] = DO_RANGED;
	else if (other_player(g_target))
		what[n++] = DO_CHAT;
	what[n++] = DO_MAGIC;
	what[n++] = DO_ABILITY;
	if (trust_permit())
		what[n++] = DO_TRUST;
	what[n++] = DO_BAGS;
	if (other_player(g_target))
		what[n++] = DO_TRADE;
	/*
	 * ourselves targeted with a fishing rod worn, as the game offers
	 * Fish; the server says whether there is water to fish in
	 */
	if (g_target == g_zone.self_index && rod_worn())
		what[n++] = DO_FISH;
	/* ourselves: the mounts we know, or getting off one */
	if (g_target == g_zone.self_index && riding()) {
		if (g_zone.status == ON_CHOCOBO)
			what[n++] = DO_DIG;
		what[n++] = DO_DISMOUNT;
	} else if (g_target == g_zone.self_index && mount_count()) {
		what[n++] = DO_MOUNT;
	}
	/* a player who sells (0x00D's BazaarFlag), in a party or not */
	if (g_target >= 0 && g_target != g_zone.self_index &&
	    g_zone.entity[g_target].is_player && g_zone.entity[g_target].bazaar)
		what[n++] = DO_BAZAAR;
	if (monster(g_target) || other_player(g_target))
		what[n++] = DO_CHECK;
	if (other_player(g_target))
		what[n++] = DO_BLACKLIST;
	if (other_player(g_target) && we_lead())
		what[n++] = DO_INVITE;
	/* a party's leader may ask another party's to join an alliance */
	if (other_player(g_target) && we_lead() && g_zone.nmembers > 1)
		what[n++] = DO_ALLIANCE;
	/* a member of ours, not us, when we lead */
	if (g_target >= 0 && g_target != g_zone.self_index &&
	    g_zone.entity[g_target].is_player && in_party(g_target) &&
	    we_lead()) {
		what[n++] = DO_KICK;
		what[n++] = DO_LEADER;
	}
	return n;
}

static const char *do_name(int what)
{
	static const char *const name[] = {
		"Return to home point",
		"Attack",
		"Disengage",
		"Ranged Attack",
		"Bazaar",
		"Fish",
		"Talk",
		"Magic",
		"Abilities",
		"Weapon skills",
		"Trade",
		"Check",
		"Items",
		"Trust",
		"Chat",
		"Invite to party",
		"Kick from party",
		"Make leader",
		"Invite to alliance",
		"Mount",
		"Dismount",
		"Dig",
		"Blacklist",
	};

	return name[what];
}

/* where an inventory slot is in the offer, or -1 */
static int offered(int slot)
{
	for (int k = 0; k < g_noffer; ++k)
		if (g_offer_slot[k] == slot)
			return k;
	return -1;
}

/*
 * The kinds the Magic list is in, by the spell's skill (spellinfo.bin),
 * or for Blue Magic, Geomancy and Trusts by its number
 */
enum {
	MAGIC_ALL,
	MAGIC_HEALING,
	MAGIC_ENHANCING,
	MAGIC_ENFEEBLING,
	MAGIC_ELEMENTAL,
	MAGIC_DIVINE,
	MAGIC_DARK,
	MAGIC_SUMMONING,
	MAGIC_NINJUTSU,
	MAGIC_SONGS,
	MAGIC_BLUE,
	MAGIC_GEOMANCY,
	MAGIC_TRUST,
	MAGIC_OTHER,
	MAGIC_KINDS
};
static const char *const magic_kind_name[MAGIC_KINDS] = {
	"All",	      "Healing",  "Enhancing", "Enfeebling", "Elemental",
	"Divine",     "Dark",	  "Summoning", "Ninjutsu",   "Songs",
	"Blue Magic", "Geomancy", "Trust",     "Other",
};

/*
 * Abilities' kinds, as the game's Abilities: each a bit table of 0x0AC's
 * and its names' place in abilities.bin. A pet command is used as job
 * ability 512 and its number; traits are only read.
 */
enum { ABIL_JOB, ABIL_SKILL, ABIL_PET, ABIL_TRAIT, ABIL_KINDS };
static const char *const ability_kind_name[ABIL_KINDS] = {
	"Job Abilities", "Weapon Skills", "Pet Commands", "Job Traits"
};
static const u16 ability_names_at[ABIL_KINDS] = { 512, 0, 1024, 1536 };

static const u8 *ability_bits(int kind, int *nbits)
{
	*nbits = kind == ABIL_TRAIT ? 256 : 512;
	return kind == ABIL_JOB	  ? g_zone.job_abilities :
	       kind == ABIL_SKILL ? g_zone.weapon_skills :
	       kind == ABIL_PET	  ? g_zone.pet_abilities :
				    g_zone.traits;
}

static int magic_kind(u16 id)
{
	const u8 *r;

	if (id >= 896)
		return MAGIC_TRUST;
	if (id >= 768)
		return MAGIC_GEOMANCY;
	if (id >= 512)
		return MAGIC_BLUE;
	r = spell_row(id);
	switch (r ? r[7] : 0) {
	case 32:
		return MAGIC_DIVINE;
	case 33:
		return MAGIC_HEALING;
	case 34:
		return MAGIC_ENHANCING;
	case 35:
		return MAGIC_ENFEEBLING;
	case 36:
		return MAGIC_ELEMENTAL;
	case 37:
		return MAGIC_DARK;
	case 38:
		return MAGIC_SUMMONING;
	case 39:
		return MAGIC_NINJUTSU;
	case 40:
	case 41:
	case 42:
		return MAGIC_SONGS;
	default:
		return MAGIC_OTHER;
	}
}

/*
 * The numbers of what we know of one kind; for a trade, the inventory's
 * slots that hold something, gil's first. For magic, the spells of
 * g_magic_kind, or while it is being chosen, the kinds we know any of.
 */
static int known(int what, u16 *ids)
{
	if (what == DO_TRADE) {
		int n = 0;

		for (int i = 0; i < XI_BAG_SLOTS; ++i)
			if (g_zone.bag[0][i].id && g_zone.bag[0][i].count)
				ids[n++] = (u16)i;
		return n;
	}
	if (what == DO_ABILITY) {
		int n = 0, nbits;

		for (int k = 0; k < ABIL_KINDS; ++k) {
			const u8 *bits = ability_bits(k, &nbits);

			if (g_magic_kind >= 0 && k != g_magic_kind)
				continue;
			for (int i = 1; i < nbits; ++i) {
				if (!((bits[i / 8] >> (i % 8)) & 1))
					continue;
				/* while a kind is chosen: the kinds held */
				if (g_magic_kind < 0) {
					ids[n++] = (u16)k;
					break;
				}
				ids[n++] = (u16)i;
			}
		}
		return n;
	}
	const u8 *bits = what == DO_MAGIC ? g_zone.spells :
					    g_zone.weapon_skills;
	int nbits = what == DO_MAGIC ? 1024 : 512, n = 0;

	for (int i = 1; i < nbits; ++i)
		if ((bits[i / 8] >> (i % 8)) & 1 &&
		    (what != DO_MAGIC || g_magic_kind <= MAGIC_ALL ||
		     magic_kind((u16)i) == g_magic_kind))
			ids[n++] = (u16)i;
	if (what == DO_MAGIC && g_magic_kind < 0) {
		u8 have[MAGIC_KINDS] = { 0 };

		for (int k = 0; k < n; ++k)
			have[magic_kind(ids[k])] = 1;
		have[MAGIC_ALL] = n > 0;
		n = 0;
		for (int k = 0; k < MAGIC_KINDS; ++k)
			if (have[k])
				ids[n++] = (u16)k;
	}
	return n;
}

/*
 * The Magic or Abilities list at a kind's spells or abilities, or back
 * at the kinds (-1)
 */
static void magic_kind_enter(int kind)
{
	g_magic_kind = kind;
	g_menu_n = known(g_menu_list, g_menu_ids);
	g_menu_at = kind < 0 ? g_list_at[g_menu_list] :
			       g_kind_at[g_menu_list == DO_ABILITY][kind];
	g_menu_top = kind < 0 ? g_list_top[g_menu_list] :
				g_kind_top[g_menu_list == DO_ABILITY][kind];
	list_move(0, g_menu_n, g_ui ? PAGE_ROWS : MENU_ROWS, &g_menu_at,
		  &g_menu_top);
}
