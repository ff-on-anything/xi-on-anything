/*
 * Part of zone_main.c, which includes it:
 * names, macros and the macro library.
 */

/* a job ability's name is the ability table's 512 on */
static const char *known_name(int what, u16 id)
{
	if (what == DO_TRADE)
		return id == 0 ? "Gil" : item_name(g_zone.bag[0][id].id);
	if (what == DO_MAGIC && g_magic_kind < 0)
		return id < MAGIC_KINDS ? magic_kind_name[id] : "";
	if (what == DO_ABILITY && g_magic_kind < 0)
		return id < ABIL_KINDS ? ability_kind_name[id] : "";
	if (what == DO_ABILITY)
		return name_in(&g_ability_names,
			       ability_names_at[g_magic_kind] + id);
	return what == DO_MAGIC ? name_in(&g_spell_names, id) :
				  name_in(&g_ability_names, id);
}

static int choosing_kind(void);

/* a spell's element's picture in ui.pak (spellinfo.bin), or NULL */
static const char *element_image(u16 spell)
{
	static const char *const element[8] = {
		"elfire",   "elice",   "elwind", "elearth",
		"elthunde", "elwater", "elholy", "eldark",
	};
	const u8 *r = spell_row(spell);

	return r && r[6] < 8 ? element[r[6]] : NULL;
}

static void menu_row(int k, struct row *r)
{
	u8 top[DOS];

	if (g_menu_list) {
		snprintf(r->left, sizeof(r->left), "%s",
			 known_name(g_menu_list, g_menu_ids[k]));
		if (g_menu_list == DO_ABILITY && !choosing_kind()) {
			snprintf(r->tag, sizeof(r->tag), "%s",
				 g_magic_kind == ABIL_SKILL ? "WS" :
				 g_magic_kind == ABIL_TRAIT ? "JT" :
							      "JA");
			r->tag_colour =
				g_magic_kind == ABIL_SKILL ? 0xB43C3CFFu :
				g_magic_kind == ABIL_TRAIT ? 0x3C8C64FFu :
							     0xB4783CFFu;
		}
		if (g_menu_list == DO_ABILITY && !choosing_kind()) {
			u32 wait = g_magic_kind == ABIL_JOB ?
					   ability_wait(g_menu_ids[k]) :
					   0;

			if (wait)
				snprintf(r->right, sizeof(r->right),
					 "%lu:%02lu",
					 (unsigned long)(wait / 60000),
					 (unsigned long)(wait / 1000 % 60));
			if (wait || g_magic_kind == ABIL_TRAIT ||
			    (g_magic_kind == ABIL_SKILL &&
			     (g_zone.tp < 1000 || !g_engaged)))
				r->colour = UI_GREY;
		}
		/* a spell: its MP, or how long till it can be cast again */
		if (g_menu_list == DO_MAGIC && !choosing_kind()) {
			const u8 *sr = spell_row(g_menu_ids[k]);
			u32 wait = spell_wait(g_menu_ids[k]);
			u16 mp = 0;

			r->image = element_image(g_menu_ids[k]);
			if (sr)
				memcpy(&mp, sr + 2, 2);
			if (wait)
				snprintf(r->right, sizeof(r->right),
					 "%lu:%02lu",
					 (unsigned long)(wait / 60000),
					 (unsigned long)(wait / 1000 % 60));
			else if (mp)
				snprintf(r->right, sizeof(r->right), "%u MP",
					 mp);
			if (wait || mp > g_zone.mp)
				r->colour = UI_GREY;
		}
		if (g_menu_list == DO_TRADE) {
			int slot = g_menu_ids[k], o = offered(slot);
			unsigned long have = g_zone.bag[0][slot].count;

			if (slot)
				r->icon = g_zone.bag[0][slot].id;

			if (o >= 0) {
				snprintf(r->right, sizeof(r->right),
					 "%lu of %lu",
					 (unsigned long)g_offer_count[o], have);
				r->colour = UI_GOLD;
			} else if (have > 1) {
				snprintf(r->right, sizeof(r->right), "%lu",
					 have);
			}
		}
		return;
	}
	menu_top(top);
	snprintf(r->left, sizeof(r->left), "%s", do_name(top[k]));
}

/* the Magic or Abilities list showing its kinds */
static int choosing_kind(void)
{
	return (g_menu_list == DO_MAGIC || g_menu_list == DO_ABILITY) &&
	       g_magic_kind < 0;
}

/* the command menu as a page of ours: the target's name and HP above */
static void page_menu(int n)
{
	static const char *const list_name[] = {
		[DO_MAGIC] = "Magic",
		[DO_ABILITY] = "Abilities",
		[DO_SKILL] = "Weapon Skills",
		[DO_TRADE] = "Trade",
	};
	const struct xi_entity *t = g_target >= 0 ? &g_zone.entity[g_target] :
						    NULL;
	char title[32], hp[16] = "";

	if (g_menu_list == DO_MAGIC && g_magic_kind >= 0)
		snprintf(title, sizeof(title), "%s",
			 magic_kind_name[g_magic_kind]);
	else if (g_menu_list == DO_ABILITY && g_magic_kind >= 0)
		snprintf(title, sizeof(title), "%s",
			 ability_kind_name[g_magic_kind]);
	else if (g_menu_list)
		snprintf(title, sizeof(title), "%s", list_name[g_menu_list]);
	else
		snprintf(title, sizeof(title), "%s",
			 t ? shown_name(t) : "Commands");
	if (t)
		snprintf(hp, sizeof(hp), "HP %u%%", t->hpp);
	if (g_ptrade && g_menu_list == DO_TRADE)
		snprintf(title, sizeof(title), "Trade: %s",
			 name_of(g_trade_with));
	page_list(title, hp, g_menu_list ? g_menu_n : n, g_menu_at, g_menu_top,
		  menu_row, "None known.",
		  g_ptrade && g_menu_list == DO_TRADE ?
			  "A: offer  L/R: count  Y: confirm  B: cancel" :
		  g_menu_list == DO_TRADE ?
			  "A: offer  Left/Right: how many  Y: hand over" :
		  g_menu_list == DO_ABILITY && g_magic_kind == ABIL_TRAIT ?
			  "B: back" :
		  g_menu_list && !choosing_kind() ?
			  "A: on target  Y: on you  B: back" :
			  "A: choose  B: back");
}

static void show_menu(void)
{
	u8 top[DOS];
	int n = menu_top(top);

	if (g_ui && g_res_prompt && !g_menu) {
		page_list(g_res_prompt == 1 ? "Raise" : "Tractor", "", 0, 0, 0,
			  menu_row,
			  g_res_prompt == 1 ? "Accept revival?" :
					      "Accept Tractor?",
			  "A: yes  B: no");
		return;
	}
	if (g_ui && g_pf_prompt && !g_menu) {
		char line[64];
		int role = g_pf_ask[0].role < 5 ? g_pf_ask[0].role : 0;

		snprintf(line, sizeof(line), "%s (%s%u, %s) asks to join.",
			 g_pf_ask[0].name, job_name(g_pf_ask[0].job),
			 g_pf_ask[0].level, g_pf_roles[role]);
		page_list("Party Finder", "", 0, 0, 0, menu_row, line,
			  "A: accept  B: decline");
		return;
	}
	if (g_ui && g_invite_prompt && !g_menu) {
		char line[48];

		snprintf(line, sizeof(line), "%s invites you.",
			 g_zone.invite_name);
		page_list("Party", "", 0, 0, 0, menu_row, line,
			  "A: join  B: decline");
		return;
	}
	if (g_ui && g_trade_prompt && !g_menu) {
		char line[48];

		snprintf(line, sizeof(line), "%s wishes to trade.",
			 name_of(g_trade_with));
		page_list("Trade", "", 0, 0, 0, menu_row, line,
			  "A: accept  B: decline");
		return;
	}
	if (g_ui) {
		if (g_menu)
			page_menu(n);
		else
			page_closed();
		return;
	}
	/* a menu shows over the map's place: the text back */
	if (g_menu && g_tab != TAB_MAIN)
		set_tab(TAB_MAIN);
	on_tab(TAB_MAIN);
	printf("\x1b[20;0H");
	for (int r = 0; r < MENU_ROWS + 2; ++r) {
		int k = g_menu_top + r;

		if (g_menu && !g_menu_list && r < n)
			printf("%c %s", r == g_menu_at ? '>' : ' ',
			       do_name(top[r]));
		else if (g_menu && g_menu_list && r < MENU_ROWS && k < g_menu_n)
			printf("%c %.36s", k == g_menu_at ? '>' : ' ',
			       known_name(g_menu_list, g_menu_ids[k]));
		else if (g_menu && g_menu_list && !g_menu_n && !r)
			printf("  none known");
		else if (g_menu && r == MENU_ROWS + 1)
			printf(g_menu_list && !choosing_kind() ?
				       "A: on target  Y: on you  B: back" :
				       "A: choose  B: back");
		printf("\x1b[K\n");
	}
	on_tab(TAB_DEBUG);
}

/*
 * The command chosen last (a DO_ value, attacking and letting go as
 * one), where the menu opens again; -1 for none yet
 */
static int g_menu_last = -1;

static int same_command(int a, int b)
{
	int fight_a = a == DO_ATTACK || a == DO_DISENGAGE;
	int fight_b = b == DO_ATTACK || b == DO_DISENGAGE;

	return a == b || (fight_a && fight_b);
}

static void open_menu(void)
{
	u8 top[DOS];
	int n = menu_top(top);

	g_menu = 1;
	g_menu_list = 0;
	g_menu_at = g_menu_top = 0;
	for (int k = 0; k < n; ++k)
		if (same_command(top[k], g_menu_last))
			g_menu_at = k;
}

/*
 * A spell (XI_MAGIC), weapon skill or job ability on entity t, or on us:
 * on us too with no t, and, as the game's, when it may not be used on t
 * but may on us (Enaero on a monster). A pet command is job ability 512
 * and its number.
 */
static void use_on(int action, u16 id, int t, int on_us)
{
	int us = on_us || t < 0 ||
		 (action == XI_MAGIC && magic_kind(id) == MAGIC_TRUST);

	if (!us && action != XI_WEAPON_SKILL) {
		u16 can = action == XI_MAGIC ? spell_targets(id) :
					       ability_targets(id);
		int fits = monster(t) ? can & TARGETS_ENEMY :
					can & ~TARGETS_US & ~TARGETS_ENEMY;

		us = can && !fits && (can & TARGETS_US);
	}
	u32 who = us ? g_login.character : g_zone.entity[t].id;
	u16 index = us ? g_zone.self_index : (u16)t;

	if (action == XI_JOB_ABILITY)
		ability_used(id);
	xi_zone_use(&g_zone, who, index, action, id);
	log_line("use %d %u on %08lx\n", action, id, who);
}

/* the list's entry at the cursor as a hotbar slot; HB_EMPTY for none */
static struct hb_slot menu_slot(void)
{
	struct hb_slot s = { HB_EMPTY, 0 };

	if (!g_menu || !g_menu_list || choosing_kind() || !g_menu_n)
		return s;
	s.id = g_menu_ids[g_menu_at];
	if (g_menu_list == DO_MAGIC)
		s.kind = HB_MAGIC;
	else if (g_menu_list == DO_SKILL)
		s.kind = HB_SKILL;
	else if (g_menu_list == DO_ABILITY)
		s.kind = g_magic_kind == ABIL_JOB   ? HB_ABILITY :
			 g_magic_kind == ABIL_SKILL ? HB_SKILL :
			 g_magic_kind == ABIL_PET   ? HB_PET :
						      HB_EMPTY;
	return s;
}

/*
 * The cross hotbar (hotbar.c): ZL or ZR held and a D-pad or face button
 * uses a slot, or, over a list of what can go in one, sets it. R held
 * uses R's two layers, set on the Hotbar page only. The slots show over
 * the world (crossbar(), rbar()) and are kept in HOTBAR_FILE.
 */
#define HOTBAR_FILE "sdmc:/3ds/xinet/hotbar.cfg"
static struct hotbar g_hb;
static int g_hb_layer = -1; /* the layer held, or -1 */
/* the Hotbar page's tab, and the macro its Edit page shows */
enum { HB_TAB_BARS, HB_TAB_MACROS, HB_TAB_PRESETS, HB_TAB_LIBRARY, HB_TABS };
static int g_hb_tab, g_hb_bar, g_hb_edit, g_hb_moving = -1;

static void hotbar_save(void)
{
	if (!hb_save(&g_hb, HOTBAR_FILE))
		log_line("hotbar: %s not written\n", HOTBAR_FILE);
}

static int bit_of(const u8 *bits, int nbits, int id)
{
	return id > 0 && id < nbits && (bits[id / 8] >> (id % 8)) & 1;
}

/* the first inventory slot that holds item id, or -1 */
static int item_slot(u16 id)
{
	for (int i = 1; i < XI_BAG_SLOTS; ++i)
		if (g_zone.bag[0][i].id == id && g_zone.bag[0][i].count)
			return i;
	return -1;
}

static const char *slot_name(const struct hb_slot *s)
{
	switch (s->kind) {
	case HB_MAGIC:
		return name_in(&g_spell_names, s->id);
	case HB_ABILITY:
		return name_in(&g_ability_names, 512 + s->id);
	case HB_PET:
		return name_in(&g_ability_names, 1024 + s->id);
	case HB_SKILL:
		return name_in(&g_ability_names, s->id);
	case HB_ITEM:
		return item_name(s->id);
	case HB_MACRO:
		return s->id < g_hb.nmacros ? g_hb.macro[s->id].name : "?";
	default:
		return "";
	}
}

/*
 * Whether a slot's action may be used now, as the lists grey theirs:
 * known, off its recast, with the MP or TP for it. *wait is the recast's
 * milliseconds left.
 */
static int slot_ready(const struct hb_slot *s, u32 *wait)
{
	const u8 *r;
	u16 mp = 0;

	*wait = 0;
	switch (s->kind) {
	case HB_MAGIC:
		*wait = spell_wait(s->id);
		r = spell_row(s->id);
		if (r)
			memcpy(&mp, r + 2, 2);
		return bit_of(g_zone.spells, 1024, s->id) && !*wait &&
		       mp <= g_zone.mp;
	case HB_ABILITY:
		*wait = ability_wait(s->id);
		return bit_of(g_zone.job_abilities, 512, s->id) && !*wait;
	case HB_PET:
		*wait = ability_wait(s->id + 512);
		return bit_of(g_zone.pet_abilities, 512, s->id) && !*wait;
	case HB_SKILL:
		return bit_of(g_zone.weapon_skills, 512, s->id) &&
		       g_zone.tp >= 1000 && g_engaged;
	case HB_ITEM:
		return item_slot(s->id) >= 0;
	case HB_MACRO:
		return s->id < g_hb.nmacros;
	default:
		return 0;
	}
}

static void macro_start(int m);

/*
 * A slot's action on entity t, or on us. An item goes on us, unless the
 * target is one of our party.
 */
static void slot_use(const struct hb_slot *s, int t, int on_us)
{
	char line[64];
	int slot;

	switch (s->kind) {
	case HB_MAGIC:
		use_on(XI_MAGIC, s->id, t, on_us);
		break;
	case HB_ABILITY:
		use_on(XI_JOB_ABILITY, s->id, t, on_us);
		break;
	case HB_PET:
		use_on(XI_JOB_ABILITY, s->id + 512, t, on_us);
		break;
	case HB_SKILL:
		use_on(XI_WEAPON_SKILL, s->id, t, on_us);
		break;
	case HB_ITEM:
		slot = item_slot(s->id);
		if (slot >= 0) {
			item_on(slot, !on_us && t >= 0 && in_party(t) ? t : -1);
		} else {
			snprintf(line, sizeof(line), "You have no %s.",
				 item_name(s->id));
			say_coloured(line, BAD_COLOUR);
		}
		break;
	case HB_MACRO:
		macro_start(s->id);
		break;
	}
}

/* the spell, ability or skill chosen, on the target, or on us */
static void menu_use(int on_us)
{
	struct hb_slot s = menu_slot();

	slot_use(&s, g_target, on_us);
}

/*
 * A macro being run (g_run, -1 for none): its next line, and when that
 * may go. A zone change stops it.
 */
static int g_run = -1, g_run_line;
static u64 g_run_at;
static u16 g_run_zone;

/*
 * A sub-target (<stpc>, <stnpc>, <stpt>, <stal>, <st>), picked as the
 * game's: the first a run of a macro meets pauses it, and the D-pad goes
 * through who may be picked, shown as the target. A picks, and the
 * run's later sub-targets are that one. B skips the run's sub-target
 * lines, so a line after them can fall back (Cure <stpc>, Cure <me>).
 * g_run_st is the pick: ST_UNSET, ST_SKIP, -1 us, or an entity.
 */
#define ST_ASK -3
#define ST_UNSET -4
#define ST_SKIP -5
#define ST_MOST 32
static int g_st_open, g_st_at, g_st_n, g_st_was, g_run_st = ST_UNSET;
static int g_st_list[ST_MOST];
static char g_st_what[HB_LINE];

static void macro_start(int m)
{
	if (m < 0 || m >= g_hb.nmacros)
		return;
	g_run = m;
	g_run_line = 0;
	g_run_at = 0;
	g_run_zone = g_zone.zone;
	g_run_st = ST_UNSET;
}

static void macro_stop(void)
{
	if (g_st_open)
		g_target = g_st_was;
	g_st_open = 0;
	g_run = -1;
}

/* entity i may be picked for a sub-target of kind ("stpc"...) */
static int st_fits(const char *kind, int i)
{
	const struct xi_entity *e = &g_zone.entity[i];
	int party = in_party(i);

	if (!e->seen ||
	    (i != g_zone.self_index &&
	     (distance_to(i) > TARGET_REACH || (!party && !targetable(i)))))
		return 0;
	if (!strcmp(kind, "stpc"))
		return e->is_player || party;
	if (!strcmp(kind, "stpt") || !strcmp(kind, "stal"))
		return party;
	if (!strcmp(kind, "stnpc"))
		return !e->is_player && !party;
	return 1;
}

static float st_distance(int i)
{
	return i == g_zone.self_index ? 0.0f : distance_to(i);
}

static void subtarget_open(const char *kind, const char *what)
{
	g_st_n = 0;
	for (int i = 0; i < XI_ENTITIES; ++i) {
		float d;
		int k;

		if (!st_fits(kind, i))
			continue;
		d = st_distance(i);
		/* nearest first */
		for (k = g_st_n; k > 0; --k) {
			if (k >= ST_MOST || st_distance(g_st_list[k - 1]) <= d)
				break;
			g_st_list[k] = g_st_list[k - 1];
		}
		if (k < ST_MOST)
			g_st_list[k] = i;
		if (g_st_n < ST_MOST)
			++g_st_n;
	}
	if (!g_st_n) {
		say_coloured("Macro: no one to pick.", BAD_COLOUR);
		g_run_st = ST_SKIP;
		return;
	}
	snprintf(g_st_what, sizeof(g_st_what), "%s", what);
	g_st_open = 1;
	g_st_at = 0;
	g_st_was = g_target;
	g_target = g_st_list[0];
	show_health();
}

static void subtarget_pad(u32 down)
{
	int pick = g_st_list[g_st_at];

	if (down & (KEY_DRIGHT | KEY_DDOWN))
		g_st_at = (g_st_at + 1) % g_st_n;
	if (down & (KEY_DLEFT | KEY_DUP))
		g_st_at = (g_st_at + g_st_n - 1) % g_st_n;
	g_target = g_st_list[g_st_at];
	if (down & (KEY_A | KEY_B)) {
		g_run_st = down & KEY_B		     ? ST_SKIP :
			   pick == g_zone.self_index ? -1 :
						       pick;
		g_target = g_st_was;
		g_st_open = 0;
	}
	show_health();
}

static const char *st_name(int t)
{
	return t < 0 ? name_of(g_login.character) :
		       shown_name(&g_zone.entity[t]);
}

static void hud_box(float x, float y, float w, float h, int lit);

/* the picker's line over the top of the top screen */
static void subtarget_draw(void)
{
	int t = g_st_list[g_st_at];
	char text[96];
	float w, x;

	snprintf(text, sizeof(text), "%s  < %s >", g_st_what,
		 st_name(t == g_zone.self_index ? -1 : t));
	w = fmaxf(ui_print_width(text), ui_small_width("A: pick  B: skip")) +
	    24;
	x = (UI_TOP_W - w) / 2;
	hud_box(x, 4, w, 38, 1);
	ui_print(x + 12, 8, text, UI_WHITE);
	ui_print_small(x + 12, 25, "A: pick  B: skip", UI_GREY);
}

/*
 * A macro's target as an entity: "t" the target, "bt" the monster we
 * fight, "me" and "p0" us (-1), "p1" to "p5" the party in the order the
 * D-pad goes through it, "st..." the run's sub-target (ST_ASK while not
 * picked, ST_SKIP when not). -2 for none there.
 */
static int macro_target(const char *t)
{
	int n = 0;

	if (!strncmp(t, "st", 2))
		return g_run < 0	    ? g_target :
		       g_run_st == ST_UNSET ? ST_ASK :
					      g_run_st;
	if (!t[0] || t[0] == 't')
		return g_target;
	if (!strcmp(t, "me") || !strcmp(t, "p0"))
		return -1;
	if (!strcmp(t, "bt")) {
		for (int i = 0; i < XI_ENTITIES; ++i)
			if (g_fought && g_zone.entity[i].seen &&
			    g_zone.entity[i].id == g_fought)
				return i;
		return -2;
	}
	if (t[0] != 'p' || t[1] < '1' || t[1] > '5' || t[2])
		return -2;
	for (int i = 0; i < g_zone.nmembers; ++i) {
		const struct xi_member *p = &g_zone.member[i];

		if (p->id == g_login.character || p->index >= XI_ENTITIES ||
		    !g_zone.entity[p->index].seen ||
		    g_zone.entity[p->index].id != p->id)
			continue;
		if (++n == t[1] - '0')
			return p->index;
	}
	return -2;
}

/* among the ids we know (bits), the one named name in any case; or -1 */
static int known_named(const u8 *bits, int nbits, const struct names *t,
		       u16 names_at, const char *name)
{
	for (int i = 1; i < nbits; ++i)
		if (bit_of(bits, nbits, i) &&
		    !strcasecmp(name_in(t, (u16)(names_at + i)), name))
			return i;
	return -1;
}

/* the first inventory slot of the item named name, or -1 */
static int item_named(const char *name)
{
	for (int i = 1; i < XI_BAG_SLOTS; ++i)
		if (g_zone.bag[0][i].id && g_zone.bag[0][i].count &&
		    !strcasecmp(item_name(g_zone.bag[0][i].id), name))
			return i;
	return -1;
}

/* a sub-target's tag in chat ("stpc" of "Raising <stpc>"), or "" */
static void chat_tag(const char *s, char *tag, size_t size)
{
	const char *a = strstr(s, "<st"), *b = a ? strchr(a, '>') : NULL;

	tag[0] = 0;
	if (a && b && (size_t)(b - a) < size)
		snprintf(tag, size, "%.*s", (int)(b - a - 1), a + 1);
}

/*
 * The manual's Special Commands in chat, the n letters at s: <hp>, <mp>,
 * <hpp>, <mpp>, <tp>, <job>, <mjob>, <sjob>. NULL for another.
 */
static const char *special_token(const char *s, int n)
{
	static char v[32];
	const struct xi_stats *st = &g_zone.stats;
	long mp_max = st->mp_max > 0 ? st->mp_max : 1;

	if (n == 4 && !strncasecmp(s, "<hp>", 4))
		snprintf(v, sizeof(v), "%ld/%ld", our_hp(), (long)st->hp_max);
	else if (n == 4 && !strncasecmp(s, "<mp>", 4))
		snprintf(v, sizeof(v), "%lu/%ld", (unsigned long)g_zone.mp,
			 (long)st->mp_max);
	else if (n == 5 && !strncasecmp(s, "<hpp>", 5))
		snprintf(v, sizeof(v), "%u", g_zone.hpp);
	else if (n == 5 && !strncasecmp(s, "<mpp>", 5))
		snprintf(v, sizeof(v), "%ld", (long)g_zone.mp * 100 / mp_max);
	else if (n == 4 && !strncasecmp(s, "<tp>", 4))
		snprintf(v, sizeof(v), "%lu", (unsigned long)g_zone.tp);
	else if (n == 6 && !strncasecmp(s, "<mjob>", 6))
		snprintf(v, sizeof(v), "%s%u", job_name(st->job), st->level);
	else if (n == 6 && !strncasecmp(s, "<sjob>", 6))
		snprintf(v, sizeof(v), "%s%u", job_name(st->sub_job),
			 st->sub_level);
	else if (n == 5 && !strncasecmp(s, "<job>", 5))
		snprintf(v, sizeof(v), "%s%u/%s%u", job_name(st->job),
			 st->level, job_name(st->sub_job), st->sub_level);
	else
		return NULL;
	return v;
}

/* chat's "<t>", "<me>" and "<st...>" as the names they stand for */
static void chat_names(const char *s, char *out, size_t size)
{
	size_t n = 0;

	while (*s && n + 1 < size) {
		const char *name = NULL, *end = strchr(s, '>');
		int skip = 0;

		if (!strncasecmp(s, "<t>", 3) && g_target >= 0) {
			name = shown_name(&g_zone.entity[g_target]);
			skip = 3;
		} else if (!strncasecmp(s, "<me>", 4)) {
			name = name_of(g_login.character);
			skip = 4;
		} else if (!strncasecmp(s, "<st", 3) && end && g_run_st >= -1) {
			name = st_name(g_run_st);
			skip = (int)(end - s) + 1;
		} else if (*s == '<' && end) {
			name = special_token(s, (int)(end - s) + 1);
			skip = name ? (int)(end - s) + 1 : 0;
		}
		if (!name) {
			out[n++] = *s++;
			continue;
		}
		n += snprintf(out + n, size - n, "%s", name);
		if (n >= size)
			n = size - 1;
		s += skip;
	}
	out[n] = 0;
}

static void macro_say(const struct hb_cmd *c)
{
	char text[160], was[sizeof(g_tell_to)];
	int kind = c->chat;

	chat_names(c->what, text, sizeof(text));
	if (!text[0])
		return;
	/* a line of no command goes where R's would, but never as a tell */
	if (kind < 0)
		kind = say_kind() == 3 ? 0 : say_kind();
	if (kind != 3) {
		say_to(kind, text);
		return;
	}
	snprintf(was, sizeof(was), "%s", g_tell_to);
	snprintf(g_tell_to, sizeof(g_tell_to), "%s", c->tell_to);
	say_to(3, text);
	snprintf(g_tell_to, sizeof(g_tell_to), "%s", was);
}

static void macro_bad(const char *fmt, const char *what)
{
	char line[96];

	snprintf(line, sizeof(line), fmt, what);
	say_coloured(line, BAD_COLOUR);
}

/* one action line of a macro on t: its name found among what we know */
static void macro_act(const struct hb_cmd *c, int t)
{
	static const struct {
		int verb, action;
		u16 names_at, add;
	} how[] = {
		{ HB_CAST, XI_MAGIC, 0, 0 },
		{ HB_JA, XI_JOB_ABILITY, 512, 0 },
		{ HB_PETV, XI_JOB_ABILITY, 1024, 512 },
		{ HB_WS, XI_WEAPON_SKILL, 0, 0 },
	};
	const u8 *bits = c->verb == HB_JA   ? g_zone.job_abilities :
			 c->verb == HB_PETV ? g_zone.pet_abilities :
					      g_zone.weapon_skills;
	int id = -1, k = 0;

	if (c->verb == HB_USE) {
		id = item_named(c->what);
		if (id >= 0)
			item_on(id, t);
	} else {
		while (how[k].verb != c->verb)
			++k;
		if (c->verb == HB_CAST)
			id = known_named(g_zone.spells, 1024, &g_spell_names, 0,
					 c->what);
		else
			id = known_named(bits, 512, &g_ability_names,
					 how[k].names_at, c->what);
		if (id >= 0)
			use_on(how[k].action, (u16)(id + how[k].add), t, t < 0);
	}
	if (id < 0)
		macro_bad("Macro: you have no \"%s\".", c->what);
}

/*
 * /equip's slot words, as the game's, to the equipment slots 0x050
 * numbers (g_slot_name's order)
 */
static const struct {
	const char *word;
	u8 slot;
} g_equip_word[] = {
	{ "main", 0 },	 { "sub", 1 },	  { "range", 2 },
	{ "ranged", 2 }, { "ammo", 3 },	  { "head", 4 },
	{ "body", 5 },	 { "hands", 6 },  { "legs", 7 },
	{ "feet", 8 },	 { "neck", 9 },	  { "waist", 10 },
	{ "ear1", 11 },	 { "lear", 11 },  { "left_ear", 11 },
	{ "ear2", 12 },	 { "rear", 12 },  { "right_ear", 12 },
	{ "ring1", 13 }, { "lring", 13 }, { "left_ring", 13 },
	{ "ring2", 14 }, { "rring", 14 }, { "right_ring", 14 },
	{ "back", 15 },
};

/* /equip: the named gear from the inventory or a wardrobe */
static void macro_equip(const struct hb_cmd *c)
{
	int to = -1;

	for (u32 k = 0; k < ARRAY_SIZE(g_equip_word); ++k)
		if (!strcmp(c->slot, g_equip_word[k].word))
			to = g_equip_word[k].slot;
	if (to < 0) {
		macro_bad("Macro: no slot \"%s\".", c->slot);
		return;
	}
	for (u32 b = 0; b < ARRAY_SIZE(g_gear_bags); ++b)
		for (int i = 1; i < XI_BAG_SLOTS; ++i) {
			u16 id = g_zone.bag[g_gear_bags[b]][i].id;

			if (id && !strcasecmp(item_name(id), c->what)) {
				xi_zone_equip(&g_zone, g_gear_bags[b], i, to);
				log_line("macro: equip %d from %u/%d\n", to,
					 g_gear_bags[b], i);
				return;
			}
		}
	macro_bad("You have no %s.", c->what);
}

/* /recast: how long till a spell or ability can be used, to the log */
static void macro_recast(const char *name)
{
	int id = known_named(g_zone.spells, 1024, &g_spell_names, 0, name);
	char line[96];
	u32 wait = 0;

	if (id >= 0) {
		wait = spell_wait((u16)id);
	} else {
		id = known_named(g_zone.job_abilities, 512, &g_ability_names,
				 512, name);
		if (id >= 0)
			wait = ability_wait((u16)id);
	}
	if (id < 0) {
		id = known_named(g_zone.pet_abilities, 512, &g_ability_names,
				 1024, name);
		if (id >= 0)
			wait = ability_wait((u16)(id + 512));
	}
	if (id < 0) {
		macro_bad("Macro: you have no \"%s\".", name);
		return;
	}
	if (wait)
		snprintf(line, sizeof(line), "%s: %lu:%02lu", name,
			 (unsigned long)(wait / 60000),
			 (unsigned long)(wait / 1000 % 60));
	else
		snprintf(line, sizeof(line), "%s: ready", name);
	say_long(line);
}

/* /assist: the monster that one (t, -1 us) has claimed, as our target */
static void macro_assist(int t)
{
	u32 id = t < 0 ? g_login.character : g_zone.entity[t].id;

	for (int i = 0; i < XI_ENTITIES; ++i)
		if (monster(i) && g_zone.entity[i].seen &&
		    g_zone.entity[i].claim == id) {
			g_target = i;
			show_health();
			return;
		}
	say_coloured("Nothing to assist.", BAD_COLOUR);
}

/* /heal: rest (mode 1), stand (2), or the other of what we do (0) */
static void macro_heal(int mode)
{
	const struct xi_entity *self =
		g_zone.self_index < XI_ENTITIES ?
			&g_zone.entity[g_zone.self_index] :
			NULL;
	int resting = self && self->status == RESTING;

	if (mode == 1 || (!mode && !resting))
		xi_zone_rest(&g_zone);
	else if (resting)
		xi_zone_stand(&g_zone);
}

/* /targetnpc (players 0) or /targetpc (1): the nearest one as target */
static void macro_nearest(int players)
{
	int best = -1;
	float d = 1e30f;

	for (int i = 0; i < XI_ENTITIES; ++i) {
		if (!targetable(i) || !g_zone.entity[i].is_player != !players)
			continue;
		if (distance_to(i) < d) {
			d = distance_to(i);
			best = i;
		}
	}
	if (best < 0) {
		say_coloured("Nothing near to target.", BAD_COLOUR);
		return;
	}
	g_target = best;
	show_health();
}

/* /macro book N or set N: our preset N, the nearest thing we have */
static void macro_book(int n)
{
	char line[64];

	if (n < 1 || n > g_hb.npresets) {
		macro_bad("Macro: no preset %s.", n < 1 ? "0" : "that far");
		return;
	}
	g_hb.current = n - 1;
	hotbar_save();
	snprintf(line, sizeof(line), "Hotbar: %s.", g_hb.preset[n - 1].name);
	say_long(line);
}

/*
 * A macro's line done: how long to wait before the next. A line that
 * meets a sub-target not yet picked opens the picker and is done again
 * once it shuts.
 */
static u32 macro_line(const char *text)
{
	struct hb_cmd c;
	char tag[16];
	int t;

	hb_parse(text, &c);
	snprintf(tag, sizeof(tag), "%s", c.target);
	if (c.verb == HB_SAY)
		chat_tag(c.what, tag, sizeof(tag));
	t = macro_target(tag);
	if (t == ST_ASK) {
		subtarget_open(tag, c.verb == HB_SAY ? "Say to" : c.what);
		return 0;
	}
	if (t == ST_SKIP)
		return c.ms;
	switch (c.verb) {
	case HB_NONE:
	case HB_WAIT:
		break;
	case HB_BAD:
		macro_bad("Macro: no command /%s.", c.what);
		break;
	case HB_ECHO:
		say_long(c.what);
		break;
	case HB_SAY:
		macro_say(&c);
		break;
	case HB_TARGET:
	case HB_ATTACK:
		if (t >= 0)
			g_target = t;
		else if (t == -1 && c.verb == HB_TARGET)
			g_target = g_zone.self_index;
		if (c.verb == HB_ATTACK)
			fight(!g_engaged);
		show_health();
		break;
	case HB_EQUIP:
		macro_equip(&c);
		break;
	case HB_RECAST:
		macro_recast(c.what);
		break;
	case HB_CHECK:
		if (t >= 0 && t != g_zone.self_index)
			xi_zone_check(&g_zone, g_zone.entity[t].id, (u16)t);
		else
			say_coloured("Macro: nothing to check.", BAD_COLOUR);
		break;
	case HB_FOLLOW:
		if (t >= 0 && t != g_zone.self_index) {
			g_follow_i = t;
			g_follow_id = g_zone.entity[t].id;
		}
		break;
	case HB_ASSIST:
		if (t >= -1)
			macro_assist(t);
		break;
	case HB_BOOK:
		macro_book(c.number);
		break;
	case HB_EMOTE:
		if (t >= 0)
			xi_zone_emote(&g_zone, g_zone.entity[t].id, (u16)t,
				      (u8)c.number, 0);
		else
			xi_zone_emote(&g_zone, g_login.character,
				      g_zone.self_index, (u8)c.number, 0);
		break;
	case HB_HEAL:
		macro_heal(c.number);
		break;
	case HB_LOCKON:
		g_lock = c.number ? c.number == 1 : !g_lock;
		if (g_target < 0)
			g_lock = 0;
		g_tab_dirty = 1;
		break;
	case HB_ATTACKOFF:
		if (g_engaged)
			fight(0);
		break;
	case HB_RANGED:
		shoot(t >= 0 ? t : g_target);
		break;
	case HB_SEARCH:
		search_players(c.what);
		break;
	case HB_MOUNT:
		mount_named(c.what);
		break;
	case HB_DISMOUNT:
	case HB_DIG:
		xi_zone_act(&g_zone, g_login.character, g_zone.self_index,
			    c.verb == HB_DIG ? XI_DIG : XI_DISMOUNT);
		break;
	case HB_BLACKLIST:
		blacklist_command(c.what);
		break;
	case HB_LSMES:
		if (c.what[0])
			xi_zone_lsmes_set(&g_zone, c.what);
		else
			xi_zone_lsmes_get(&g_zone);
		break;
	case HB_FISH:
		fish_try_cast();
		break;
	case HB_MAP:
		set_tab(TAB_MAP);
		break;
	case HB_NEAREST:
		macro_nearest(c.number);
		break;
	default:
		if (t == -2)
			macro_bad("Macro: no <%s> to target.", c.target);
		else
			macro_act(&c, t);
		break;
	}
	return c.ms;
}

/* each frame: the running macro's lines that are due */
static void macro_tick(void)
{
	u64 now = osGetTime();
	u32 ms;

	while (g_run >= 0 && !g_st_open && now >= g_run_at) {
		if (g_run >= g_hb.nmacros || g_run_line >= HB_LINES ||
		    g_zone.zone != g_run_zone) {
			macro_stop();
			return;
		}
		ms = macro_line(g_hb.macro[g_run].line[g_run_line]);
		if (g_st_open)
			return;
		++g_run_line;
		g_run_at = now + ms;
	}
}

/* a job come in: the preset linked to it, if the current one is not */
static void hotbar_job(void)
{
	static u8 job;
	char line[64];

	if (g_zone.stats.job == job)
		return;
	job = g_zone.stats.job;
	if (!job || g_hb.preset[g_hb.current].job == job)
		return;
	for (int k = 0; k < g_hb.npresets; ++k)
		if (g_hb.preset[k].job == job) {
			g_hb.current = k;
			hotbar_save();
			snprintf(line, sizeof(line), "Hotbar: %s.",
				 g_hb.preset[k].name);
			say_long(line);
			return;
		}
}

static void show_shop(void);
static void show_bags(void);
static void show_mog(void);

static int page_is_open(void)
{
	/* Find's keyboard is over the map, not a page over it */
	return g_hp_page || g_main || g_menu || g_ev_page || g_shop || g_bags ||
	       g_mog || (kb_is_open() && !g_wf) || ev_state() != EV_OFF ||
	       g_trade_prompt || g_invite_prompt || g_res_prompt || g_pf_prompt;
}

/*
 * A page opened over the Map tab: the map shuts and the page is made
 * again on the bottom screen. The game's map is drawn on a picture of
 * its own (UI_MAP), and a page made while it showed was made there.
 */
static void leave_map_for_page(void)
{
	set_tab(g_last_tab == TAB_DEBUG ? TAB_MAIN : g_last_tab);
	ui_screen(UI_BOTTOM);
	if (g_main)
		show_main();
	else if (g_menu)
		show_menu();
	else if (g_hp_page)
		show_hp();
	else if (g_ev_page)
		show_ev_page();
	else if (g_shop)
		show_shop();
	else if (g_bags)
		show_bags();
	else if (g_mog)
		show_mog();
	else
		g_tab_dirty = 1;
}

/*
 * The macro library (tools/macros3ds.py's macrolib.txt), read at the
 * start. Its pages: a grid of jobs (the Hotbar page's Library tab), a
 * job's macros, then one to read. A macro is used by being copied among
 * ours.
 */
#define LIB_BASICS 23 /* the grid's last cell: Commands, by type */
#define LIB_CMD 24 /* a command's job: LIB_CMD and its type */
#define CMD_TYPES 6
/* the manual's command types (Commands > Command Types) */
enum { CMD_SYSTEM, CMD_MENU, CMD_CHAT, CMD_BATTLE, CMD_EMOTE, CMD_SPECIAL };
static const char *const g_cmd_type[CMD_TYPES] = {
	"System", "Main Menu", "Chat", "Battle", "Emote", "Special",
};
static int lib_count(int job);
static struct hb_lib g_lib[HB_LIB_MOST];
static int g_nlib, g_lib_job, g_lib_at;
static u16 g_lib_rows[HB_LIB_MOST];
static int g_nlib_rows;

/* the library macro the page shows or its cursor is on, or -1 */
static int lib_shown(void)
{
	if (g_main == MAIN_LIB_TEXT)
		return g_lib_at;
	if (g_main == MAIN_LIB_JOB && g_main_at < g_nlib_rows)
		return g_lib_rows[g_main_at];
	return -1;
}

/* what the page open offers to set a slot to: HB_EMPTY for nothing */
static struct hb_slot bind_source(void)
{
	struct hb_slot s = menu_slot();
	u8 slots[XI_BAG_SLOTS];

	if (g_main == MAIN_ITEMS && g_main_at < inventory(slots)) {
		s.kind = HB_ITEM;
		s.id = g_zone.bag[0][slots[g_main_at]].id;
	} else if (g_main == MAIN_HOTBAR && g_hb_tab == HB_TAB_MACROS &&
		   g_main_at < g_hb.nmacros) {
		s.kind = HB_MACRO;
		s.id = (u16)g_main_at;
	} else if (lib_shown() >= 0) {
		int k = hb_macro_from_lib(&g_hb, &g_lib[lib_shown()]);

		if (k >= 0) {
			hotbar_save();
			s.kind = HB_MACRO;
			s.id = (u16)k;
		}
	}
	return s;
}

/*
 * A button pressed with a layer held: the slot used, or set from the
 * page open. 1 when the buttons were the hotbar's.
 */
static int hotbar_press(u32 down)
{
	int slot = hb_button_slot(down);
	struct hb_slot s;
	char line[80];

	if (slot < 0)
		return 0;
	s = bind_source();
	if (s.kind) {
		*hb_slot(&g_hb, g_hb_layer, slot) = s;
		hotbar_save();
		snprintf(line, sizeof(line), "%s set to %s+%s.", slot_name(&s),
			 keys_named(hb_layer_name(g_hb_layer)),
			 hb_button_name(slot));
		say_long(line);
		effect(EFFECT_CONFIRM);
		if (g_main)
			show_main();
		return 1;
	}
	if (!page_is_open())
		slot_use(hb_slot(&g_hb, g_hb_layer, slot), g_target, 0);
	return 1;
}

/*
 * The Hotbar page (Main Menu): Bars, one layer's eight slots, to move
 * and empty; Macros, to write and delete, and set with ZL or ZR held;
 * Presets, to load, copy, link to a job and delete. SELECT goes through
 * them.
 */
static const char *const hb_tab_name[HB_TABS] = { "Bars", "Macros", "Presets",
						  "Library" };

static int hotbar_rows(void)
{
	return g_main == MAIN_LINE	  ? lb_rows() :
	       g_main == MAIN_LIB_TYPES	  ? CMD_TYPES :
	       g_main == MAIN_LIB_JOB	  ? g_nlib_rows :
	       g_main == MAIN_LIB_TEXT	  ? 0 :
	       g_hb_tab == HB_TAB_LIBRARY ? 0 :
	       g_main == MAIN_MACRO	  ? HB_LINES + 2 :
	       g_hb_tab == HB_TAB_BARS	  ? HB_SLOTS :
	       g_hb_tab == HB_TAB_MACROS  ? g_hb.nmacros + 1 :
					    g_hb.npresets + 1;
}

static const char *const hb_kind_name[HB_KINDS] = {
	"", "Magic", "Ability", "Pet", "Weapon skill", "Item", "Macro",
};

static void hotbar_row(int k, struct row *r)
{
	struct hb_preset *p = &g_hb.preset[k < g_hb.npresets ? k : 0];

	if (g_main == MAIN_LIB_TYPES) {
		snprintf(r->left, sizeof(r->left), "%s", g_cmd_type[k]);
		snprintf(r->right, sizeof(r->right), "%d",
			 lib_count(LIB_CMD + k));
		return;
	}
	if (g_main == MAIN_LIB_JOB) {
		const struct hb_lib *l = &g_lib[g_lib_rows[k]];
		int lines = 0;

		for (int i = 0; i < HB_LINES; ++i)
			lines += !!l->line[i][0];
		snprintf(r->left, sizeof(r->left), "%s", l->title);
		snprintf(r->right, sizeof(r->right), "%s",
			 hb_macro_has_lib(&g_hb, l) >= 0 ? "added" : "");
		if (!r->right[0])
			snprintf(r->right, sizeof(r->right), "%d lines", lines);
		r->job = (u8)(l->job >= LIB_BASICS ? 1 : l->job + 1);
		return;
	}
	if (g_main == MAIN_MACRO) {
		struct hb_macro *m = &g_hb.macro[g_hb_edit];

		if (k == 0)
			snprintf(r->left, sizeof(r->left), "Name: %s", m->name);
		else if (k <= HB_LINES)
			snprintf(r->left, sizeof(r->left), "%d %s", k,
				 m->line[k - 1]);
		else
			snprintf(r->left, sizeof(r->left), "Run it");
		return;
	}
	if (g_hb_tab == HB_TAB_BARS) {
		struct hb_slot *s = hb_slot(&g_hb, g_hb_bar, k);

		snprintf(r->left, sizeof(r->left), "%-5s %s", hb_button_name(k),
			 s->kind ? slot_name(s) : "-");
		snprintf(r->right, sizeof(r->right), "%s",
			 hb_kind_name[s->kind < HB_KINDS ? s->kind : 0]);
		if (s->kind == HB_ITEM)
			r->icon = s->id;
		if (k == g_hb_moving)
			r->colour = UI_GOLD;
		return;
	}
	if (g_hb_tab == HB_TAB_MACROS) {
		if (k < g_hb.nmacros) {
			snprintf(r->left, sizeof(r->left), "%s",
				 g_hb.macro[k].name);
			snprintf(r->right, sizeof(r->right), "%s",
				 g_hb.macro[k].line[0]);
			r->job = g_hb.macro[k].icon;
		} else {
			snprintf(r->left, sizeof(r->left), "New macro");
			r->colour = UI_GREY;
		}
		return;
	}
	if (k >= g_hb.npresets) {
		snprintf(r->left, sizeof(r->left), "New, a copy of this one");
		r->colour = UI_GREY;
		return;
	}
	snprintf(r->left, sizeof(r->left), "%s%s",
		 k == g_hb.current ? "* " : "", p->name);
	snprintf(r->right, sizeof(r->right), "< %s >",
		 p->job ? job_name(p->job) : "any job");
	if (p->job)
		r->job = (u8)(p->job + 1);
}

/*
 * The line builder (Y on a macro's line): what the line does, then
 * which spell, ability, item or gear (from what we know and hold), then
 * on whom. Lines typed this way always parse.
 */
static int g_lb_line, g_lb_step, g_lb_cmd;
/* a name, or chat short enough to leave room for its command */
static char g_lb_name[48];

/* the library's jobs, a grid of their icons: cell n job n, 0 for all */
#define LIB_COLS 6
#define LIB_CELLS 24
#define LIB_X 10
#define LIB_Y 30
#define LIB_W 50
#define LIB_H 46

static int lib_count(int job)
{
	int n = 0;

	for (int i = 0; i < g_nlib; ++i)
		n += g_lib[i].job == job;
	return n;
}

static void page_lib_grid(void)
{
	char corner[24], name[12];

	snprintf(corner, sizeof(corner), "%d macros", g_nlib);
	backdrop("Hotbar: Library", corner);
	for (int j = 0; j < LIB_CELLS; ++j) {
		float x = LIB_X + j % LIB_COLS * LIB_W;
		float y = LIB_Y + j / LIB_COLS * LIB_H;
		int lit = j == g_lib_job, n = lib_count(j);

		for (int t = 0; j == LIB_BASICS && t < CMD_TYPES; ++t)
			n += lib_count(LIB_CMD + t);

		ui_frame(x, y, LIB_W - 2, LIB_H - 2, 1.0f, lit);
		if (lit)
			ui_fill(x + 3, y + 3, x + LIB_W - 5, y + LIB_H - 5,
				LIT);
		job_icon(j == LIB_BASICS ? 0 : j, x + (LIB_W - 2 - 32) / 2,
			 y + 2, 32);
		snprintf(name, sizeof(name), "%s",
			 j == LIB_BASICS ? "Commands" :
			 j		 ? job_name((u8)j) :
					   "All");
		ui_print_small(x + (LIB_W - 2 - ui_small_width(name)) / 2,
			       y + 31, name,
			       lit ? UI_GOLD :
			       n   ? UI_WHITE :
				     UI_GREY);
	}
	ui_print(12, 218, "A: open  SELECT: tab  B: back", UI_GREY);
	ui_show(1);
}

/* the job's own macros: those any job can use are under All alone */
static void lib_list(int job)
{
	g_nlib_rows = 0;
	for (int i = 0; i < g_nlib; ++i)
		if (g_lib[i].job == job)
			g_lib_rows[g_nlib_rows++] = (u16)i;
}

static void page_lib_text(void)
{
	const struct hb_lib *l = &g_lib[g_lib_at];
	int start[6], len[6], rows = wrap(l->desc, LIST_W - 24, start, len, 6);
	float y = LIST_Y + 6;
	char part[sizeof(l->desc)];

	backdrop(l->title, "");
	job_icon(l->job >= LIB_BASICS ? 0 : l->job, UI_W - 12 - 20, 4, 20);
	ui_frame(LIST_X, LIST_Y, LIST_W, PAGE_ROWS * ROW_H + 8, 1.0f, 1);
	for (int i = 0; i < rows; ++i, y += 13) {
		snprintf(part, sizeof(part), "%.*s", len[i],
			 l->desc + start[i]);
		ui_print_small(LIST_X + 10, y, part, UI_WHITE);
	}
	y += 6;
	for (int i = 0; i < HB_LINES; ++i)
		if (l->line[i][0]) {
			ui_print(LIST_X + 16, y, l->line[i], UI_GOLD);
			y += 17;
		}
	ui_print(12, 218, keys_named("Y: add  ZL/ZR+button: set  B: back"),
		 UI_GREY);
	ui_show(1);
}

/*
 * Commands: macros of one line for the game's text commands, by the
 * manual's command types (Commands > Command Types), as the runner does
 * them. Kept in the library under job LIB_CMD + their type.
 */
static const struct {
	u8 type;
	const char *title, *desc, *line;
} g_commands[] = {
	{ CMD_SYSTEM, "Lock on",
	  "Holds the camera on the target. Again to let go.", "/lockon" },
	{ CMD_SYSTEM, "Follow",
	  "Walks after the target. Push the stick to stop.", "/follow <t>" },
	{ CMD_SYSTEM, "Echo", "A line in your own log, seen by you alone.",
	  "/echo Ready." },
	{ CMD_SYSTEM, "Take off weapon", "Takes off what is in the main hand.",
	  "/equip main" },
	{ CMD_SYSTEM, "Macro set 1", "Changes to your first hotbar preset.",
	  "/macro set 1" },
	{ CMD_MENU, "Map", "Opens the map.", "/map" },
	{ CMD_MENU, "Use an item", "Uses an item on yourself. Change its name.",
	  "/item \"Potion\" <me>" },
	{ CMD_CHAT, "Say", "Said to those near.", "/say Hello!" },
	{ CMD_CHAT, "Shout", "Said to the whole area.", "/shout Hello!" },
	{ CMD_CHAT, "Yell", "Said to the town's yell channel.",
	  "/yell Hello!" },
	{ CMD_CHAT, "Tell", "Said to one player. Change the name.",
	  "/tell Name Hello!" },
	{ CMD_CHAT, "Party", "Said to the party.", "/party Hello!" },
	{ CMD_CHAT, "Linkshell", "Said to the linkshell.",
	  "/linkshell Hello!" },
	{ CMD_CHAT, "Linkshell 2", "Said to the second linkshell.",
	  "/linkshell2 Hello!" },
	{ CMD_BATTLE, "Attack", "Fights the target, or lets go of the fight.",
	  "/attack <t>" },
	{ CMD_BATTLE, "Stop attacking", "Lets go of the fight.", "/attackoff" },
	{ CMD_BATTLE, "Check", "How strong the target is, in the log.",
	  "/check <t>" },
	{ CMD_BATTLE, "Assist", "Targets what party member 1 fights.",
	  "/assist <p1>" },
	{ CMD_BATTLE, "Target me", "Targets yourself.", "/target <me>" },
	{ CMD_BATTLE, "Target my foe", "Targets the monster you fight.",
	  "/target <bt>" },
	{ CMD_BATTLE, "Pick a member", "Picks a party member as the target.",
	  "/target <stpt>" },
	{ CMD_BATTLE, "Pick a player", "Picks any player near as the target.",
	  "/target <stpc>" },
	{ CMD_BATTLE, "Nearest monster", "Targets the nearest monster or NPC.",
	  "/targetnpc" },
	{ CMD_BATTLE, "Nearest player", "Targets the nearest player.",
	  "/targetpc" },
	{ CMD_BATTLE, "Magic", "Casts a spell. Change the name to yours.",
	  "/ma \"Cure\" <stpt>" },
	{ CMD_BATTLE, "Job ability", "Uses a job ability. Change the name.",
	  "/ja \"Provoke\" <t>" },
	{ CMD_BATTLE, "Weapon skill", "Uses a weapon skill. Change the name.",
	  "/ws \"Fast Blade\" <t>" },
	{ CMD_BATTLE, "Pet", "Gives your pet a command.",
	  "/pet \"Fight\" <t>" },
	{ CMD_BATTLE, "Recast", "How long till it can be used again.",
	  "/recast \"Provoke\"" },
	{ CMD_BATTLE, "Heal", "Kneels to rest. Again, or moving, to stand.",
	  "/heal" },
	{ CMD_EMOTE, "Point", "Points at the target.", "/point <t>" },
	{ CMD_EMOTE, "Bow", "Bows.", "/bow <t>" },
	{ CMD_EMOTE, "Salute", "Your nation's salute.", "/salute" },
	{ CMD_EMOTE, "Kneel", "Kneels as a show of respect.", "/kneel" },
	{ CMD_EMOTE, "Laugh", "A hearty laugh.", "/laugh" },
	{ CMD_EMOTE, "Cry", "Breaks into tears.", "/cry" },
	{ CMD_EMOTE, "No", "Shows disapproval.", "/no" },
	{ CMD_EMOTE, "Yes", "Nods once.", "/yes" },
	{ CMD_EMOTE, "Wave", "Waves.", "/wave <t>" },
	{ CMD_EMOTE, "Goodbye", "Waves goodbye.", "/goodbye <t>" },
	{ CMD_EMOTE, "Welcome", "Shows welcome.", "/welcome <t>" },
	{ CMD_EMOTE, "Joy", "Shows happiness.", "/joy" },
	{ CMD_EMOTE, "Cheer", "Cheers someone on.", "/cheer <t>" },
	{ CMD_EMOTE, "Clap", "Applauds.", "/clap" },
	{ CMD_EMOTE, "Praise", "Praises someone.", "/praise <t>" },
	{ CMD_EMOTE, "Smile", "Smiles.", "/smile" },
	{ CMD_EMOTE, "Poke", "Pokes the target twice.", "/poke <t>" },
	{ CMD_EMOTE, "Slap", "Slaps the target.", "/slap <t>" },
	{ CMD_EMOTE, "Stagger", "Staggers for a moment.", "/stagger" },
	{ CMD_EMOTE, "Sigh", "Sighs.", "/sigh" },
	{ CMD_EMOTE, "Comfort", "Comforts someone.", "/comfort <t>" },
	{ CMD_EMOTE, "Surprised", "Acts surprised.", "/surprised" },
	{ CMD_EMOTE, "Amazed", "Looks amazed.", "/amazed" },
	{ CMD_EMOTE, "Stare", "Stares at the target.", "/stare <t>" },
	{ CMD_EMOTE, "Blush", "Goes red in the face.", "/blush" },
	{ CMD_EMOTE, "Angry", "Gets upset.", "/angry" },
	{ CMD_EMOTE, "Disgusted", "Shows disgust.", "/disgusted" },
	{ CMD_EMOTE, "Muted", "Keeps quiet.", "/muted" },
	{ CMD_EMOTE, "Doze", "Dozes off.", "/doze" },
	{ CMD_EMOTE, "Panic", "Panics.", "/panic" },
	{ CMD_EMOTE, "Grin", "A little grin.", "/grin" },
	{ CMD_EMOTE, "Dance", "Dances.", "/dance" },
	{ CMD_EMOTE, "Think", "Stops to think.", "/think" },
	{ CMD_EMOTE, "Fume", "Stomps with rage.", "/fume" },
	{ CMD_EMOTE, "Doubt", "Doubts someone.", "/doubt <t>" },
	{ CMD_EMOTE, "Sulk", "Sulks.", "/sulk" },
	{ CMD_EMOTE, "Psych", "Gets psyched up.", "/psych" },
	{ CMD_EMOTE, "Huh", "Looks confused.", "/huh" },
	{ CMD_EMOTE, "Shocked", "Looks shocked.", "/shocked" },
	{ CMD_EMOTE, "Hurray", "Raises the weapon with a cry.", "/hurray" },
	{ CMD_EMOTE, "Toss", "Tosses something.", "/toss" },
	{ CMD_EMOTE, "Samba", "A passionate samba.", "/dance1" },
	{ CMD_EMOTE, "Waltz", "An elegant waltz.", "/dance2" },
	{ CMD_EMOTE, "Spectral Jig", "The Spectral Jig.", "/dance3" },
	{ CMD_EMOTE, "Chocobo Jig", "The Chocobo Jig.", "/dance4" },
	{ CMD_SPECIAL, "HP to party",
	  "<hp> and <hpp>: your HP, and in percent.", "/p HP <hp> (<hpp>%)" },
	{ CMD_SPECIAL, "MP to party",
	  "<mp> and <mpp>: your MP, and in percent.", "/p MP <mp> (<mpp>%)" },
	{ CMD_SPECIAL, "TP to party", "<tp>: your TP.", "/p TP <tp>" },
	{ CMD_SPECIAL, "Job to party",
	  "<job>: both jobs and levels; <mjob>, <sjob> one.",
	  "/p I am <job>." },
	{ CMD_SPECIAL, "Wait",
	  "<wait N> at a line's end: N seconds till the next.",
	  "/echo Wait two seconds. <wait 2>" },
};

static void lib_commands(void)
{
	for (u32 k = 0; k < ARRAY_SIZE(g_commands) && g_nlib < HB_LIB_MOST;
	     ++k) {
		struct hb_lib *l = &g_lib[g_nlib++];

		memset(l, 0, sizeof(*l));
		l->job = (u8)(LIB_CMD + g_commands[k].type);
		snprintf(l->title, sizeof(l->title), "%s", g_commands[k].title);
		snprintf(l->desc, sizeof(l->desc), "%s", g_commands[k].desc);
		snprintf(l->line[0], HB_LINE, "%s", g_commands[k].line);
	}
}

static void lib_add(int i)
{
	char line[64];

	if (hb_macro_from_lib(&g_hb, &g_lib[i]) < 0) {
		say_coloured("No room for more macros.", BAD_COLOUR);
		return;
	}
	hotbar_save();
	snprintf(line, sizeof(line), "%s added to your macros.",
		 g_lib[i].title);
	say_long(line);
	effect(EFFECT_CONFIRM);
}

static void lib_open(int job)
{
	/* Commands: their types first */
	if (job == LIB_BASICS) {
		g_lib_job = job;
		page_leave();
		page_enter(MAIN_LIB_TYPES);
		return;
	}
	if (!lib_count(job))
		return;
	g_lib_job = job;
	lib_list(job);
	page_leave();
	page_enter(MAIN_LIB_JOB);
	g_main_at = g_main_top = 0;
}

static void lib_grid_pad(u32 down)
{
	int col = g_lib_job % LIB_COLS, row = g_lib_job / LIB_COLS;
	int rows = (LIB_CELLS + LIB_COLS - 1) / LIB_COLS;

	if (down & KEY_DLEFT)
		col = (col + LIB_COLS - 1) % LIB_COLS;
	if (down & KEY_DRIGHT)
		col = (col + 1) % LIB_COLS;
	if (down & KEY_DUP)
		row = (row + rows - 1) % rows;
	if (down & KEY_DDOWN)
		row = (row + 1) % rows;
	g_lib_job = row * LIB_COLS + col;
	if (g_lib_job >= LIB_CELLS)
		g_lib_job = LIB_CELLS - 1;
	if (down & KEY_A)
		lib_open(g_lib_job);
}

/* the grid touched: the job under it, opened when touched again */
static void lib_touch(int px, int py)
{
	int col = (px - LIB_X) / LIB_W, row = (py - LIB_Y) / LIB_H;
	int j = row * LIB_COLS + col;

	if (px < LIB_X || py < LIB_Y || col >= LIB_COLS || j >= LIB_CELLS)
		return;
	if (j == g_lib_job)
		lib_open(j);
	else
		g_lib_job = j;
	show_main();
}

/* the Commands' types: A opens one's commands, B the grid again */
static void lib_types_pad(u32 down)
{
	if (down & KEY_B) {
		page_leave();
		page_enter(MAIN_HOTBAR);
	} else if (down & KEY_A && g_main_at < CMD_TYPES) {
		g_lib_job = LIB_CMD + g_main_at;
		lib_list(g_lib_job);
		page_leave();
		page_enter(MAIN_LIB_JOB);
		g_main_at = g_main_top = 0;
	}
}

/* B, A and Y on a job's macros and on one macro */
static void lib_pad(u32 down)
{
	int i = lib_shown();

	if (down & KEY_B) {
		page_leave();
		page_enter(g_main == MAIN_LIB_TEXT ? MAIN_LIB_JOB :
			   g_lib_job >= LIB_CMD	   ? MAIN_LIB_TYPES :
						     MAIN_HOTBAR);
	} else if (down & KEY_Y && i >= 0) {
		lib_add(i);
	} else if (down & KEY_A && g_main == MAIN_LIB_JOB && i >= 0) {
		g_lib_at = i;
		page_leave();
		page_enter(MAIN_LIB_TEXT);
	}
}

static void page_hotbar(void)
{
	char title[40], corner[24];
	const char *keys;

	if (g_main == MAIN_LIB_TEXT) {
		page_lib_text();
		return;
	}
	if (g_main == MAIN_LINE) {
		snprintf(title, sizeof(title), "Line %d: %s", g_lb_line + 1,
			 g_lb_step == 0 ? "what it does" :
			 g_lb_step == 1 ? "which" :
					  "on whom");
		page_list(title, "", hotbar_rows(), g_main_at, g_main_top,
			  lb_row, "None known.", "A: choose  B: back");
		return;
	}
	if (g_main == MAIN_LIB_TYPES) {
		page_list("Library: Commands", "", CMD_TYPES, g_main_at,
			  g_main_top, hotbar_row, "", "A: open  B: back");
		return;
	}
	if (g_main == MAIN_LIB_JOB) {
		snprintf(title, sizeof(title), "Library: %s",
			 g_lib_job >= LIB_CMD ?
				 g_cmd_type[(g_lib_job - LIB_CMD) % CMD_TYPES] :
			 g_lib_job ? job_name((u8)g_lib_job) :
				     "All jobs");
		page_list(title, "", hotbar_rows(), g_main_at, g_main_top,
			  hotbar_row, "None.",
			  "A: read  Y: add  ZL/ZR+button: set  B: back");
		job_icon(g_lib_job >= LIB_BASICS ? 0 : g_lib_job,
			 UI_W - 12 - 20, 4, 20);
		return;
	}
	if (g_hb_tab == HB_TAB_LIBRARY) {
		page_lib_grid();
		return;
	}

	if (g_main == MAIN_MACRO) {
		snprintf(title, sizeof(title), "Macro: %s",
			 g_hb.macro[g_hb_edit].name);
		page_list(title, "", hotbar_rows(), g_main_at, g_main_top,
			  hotbar_row, "",
			  "A: type  Y: build from lists  B: back");
		return;
	}
	snprintf(title, sizeof(title), "Hotbar: %s", hb_tab_name[g_hb_tab]);
	corner[0] = 0;
	if (g_hb_tab == HB_TAB_BARS)
		snprintf(corner, sizeof(corner), "< %s >",
			 keys_named(hb_layer_name(g_hb_bar)));
	else if (g_hb_tab == HB_TAB_PRESETS)
		snprintf(corner, sizeof(corner), "%d of %d", g_hb.npresets,
			 HB_PRESETS);
	else
		snprintf(corner, sizeof(corner), "%d of %d", g_hb.nmacros,
			 HB_MACROS);
	keys = g_hb_tab == HB_TAB_BARS ?
		       "A: move  Y: empty  L/R: bar  SELECT: tab" :
	       g_hb_tab == HB_TAB_MACROS ?
		       "A: edit  Y: delete  ZL/ZR+: set  SELECT: tab" :
		       "A: load or name  Y: delete  Left/Right: job";
	page_list(title, corner, hotbar_rows(), g_main_at, g_main_top,
		  hotbar_row, "", keys);
}

/* the system keyboard for a name or a macro line: 1 when one was typed */
static int type_text(const char *hint, char *text, size_t size)
{
	SwkbdState kb;
	char typed[HB_LINE];

	swkbdInit(&kb, SWKBD_TYPE_NORMAL, 2, (int)size - 1);
	swkbdSetHintText(&kb, hint);
	swkbdSetInitialText(&kb, text);
	g_touch_held = 1;
	if (swkbdInputText(&kb, typed, sizeof(typed)) != SWKBD_BUTTON_CONFIRM)
		return 0;
	snprintf(text, size, "%s", typed);
	return 1;
}

static void macro_page_pad(u32 down)
{
	struct hb_macro *m = &g_hb.macro[g_hb_edit];

	if (down & KEY_B) {
		page_enter(MAIN_HOTBAR);
		return;
	}
	if (down & KEY_Y && g_main_at > 0 && g_main_at <= HB_LINES) {
		g_lb_line = g_main_at - 1;
		g_lb_step = 0;
		page_leave();
		page_enter(MAIN_LINE);
		g_main_at = g_main_top = 0;
		return;
	}
	if (!(down & KEY_A))
		return;
	if (g_main_at == 0 && type_text("macro name", m->name, sizeof(m->name)))
		hotbar_save();
	else if (g_main_at > 0 && g_main_at <= HB_LINES &&
		 type_text("/ma \"Dia\" <t>", m->line[g_main_at - 1], HB_LINE))
		hotbar_save();
	else if (g_main_at > HB_LINES)
		macro_start(g_hb_edit);
}

static void bars_pad(u32 down)
{
	struct hb_slot *s = hb_slot(&g_hb, g_hb_bar, g_main_at), t;

	if (down & (KEY_L | KEY_R)) {
		g_hb_bar = (g_hb_bar + (down & KEY_R ? 1 : HB_LAYERS - 1)) %
			   HB_LAYERS;
		g_hb_moving = -1;
	}
	if (down & KEY_Y) {
		s->kind = HB_EMPTY;
		g_hb_moving = -1;
		hotbar_save();
	}
	/* A picks a slot up, and A on another puts it there, swapping */
	if (down & KEY_A && g_hb_moving < 0) {
		g_hb_moving = g_main_at;
	} else if (down & KEY_A) {
		t = *hb_slot(&g_hb, g_hb_bar, g_hb_moving);
		*hb_slot(&g_hb, g_hb_bar, g_hb_moving) = *s;
		*s = t;
		g_hb_moving = -1;
		hotbar_save();
	}
}

static void macros_pad(u32 down)
{
	char name[HB_NAME];
	int k;

	if (down & KEY_Y && g_main_at < g_hb.nmacros) {
		if (g_run == g_main_at)
			g_run = -1;
		hb_macro_delete(&g_hb, g_main_at);
		hotbar_save();
	}
	if (!(down & KEY_A))
		return;
	if (g_main_at >= g_hb.nmacros) {
		snprintf(name, sizeof(name), "Macro %d", g_hb.nmacros + 1);
		k = hb_macro_new(&g_hb, name);
		if (k < 0)
			return;
		hotbar_save();
		g_main_at = k;
	}
	g_hb_edit = g_main_at;
	page_leave();
	page_enter(MAIN_MACRO);
	g_main_at = g_main_top = 0;
}

static void presets_pad(u32 down)
{
	struct hb_preset *p = &g_hb.preset[g_main_at];
	char name[HB_NAME];
	int dir = down & KEY_DLEFT ? -1 : down & KEY_DRIGHT ? 1 : 0;

	if (g_main_at >= g_hb.npresets) {
		snprintf(name, sizeof(name), "Hotbar %d", g_hb.npresets + 1);
		if (down & KEY_A && type_text("preset name", name, HB_NAME) &&
		    hb_preset_copy(&g_hb, name) >= 0)
			hotbar_save();
		return;
	}
	if (dir) {
		p->job = (u8)((p->job + ARRAY_SIZE(g_jobs) + dir) %
			      ARRAY_SIZE(g_jobs));
		hotbar_save();
	} else if (down & KEY_Y) {
		hb_preset_delete(&g_hb, g_main_at);
		hotbar_save();
	} else if (down & KEY_A && g_main_at != g_hb.current) {
		g_hb.current = g_main_at;
		hotbar_save();
	} else if (down & KEY_A &&
		   type_text("preset name", p->name, sizeof(p->name))) {
		hotbar_save();
	}
}

enum {
	LBN_NONE,
	LBN_SPELL,
	LBN_JA,
	LBN_WS,
	LBN_PET,
	LBN_ITEM,
	LBN_GEAR,
	LBN_SECONDS,
	LBN_PRESET,
	LBN_RECAST,
	LBN_TEXT
};
enum { LBT_NONE, LBT_ALL, LBT_FOE, LBT_PARTY, LBT_SLOT };

static const struct {
	const char *label, *word;
	u8 names, targets;
} g_lb[] = {
	{ "Cast a spell", "/ma", LBN_SPELL, LBT_ALL },
	{ "Job ability", "/ja", LBN_JA, LBT_ALL },
	{ "Weapon skill", "/ws", LBN_WS, LBT_FOE },
	{ "Pet command", "/pet", LBN_PET, LBT_ALL },
	{ "Use an item", "/item", LBN_ITEM, LBT_ALL },
	{ "Equip gear", "/equip", LBN_GEAR, LBT_SLOT },
	{ "Wait", "/wait", LBN_SECONDS, LBT_NONE },
	{ "Say to the party", "/p", LBN_TEXT, LBT_NONE },
	{ "Say", "/s", LBN_TEXT, LBT_NONE },
	{ "Say to the linkshell", "/l", LBN_TEXT, LBT_NONE },
	{ "A note to yourself", "/echo", LBN_TEXT, LBT_NONE },
	{ "Target", "/target", LBN_NONE, LBT_ALL },
	{ "Attack", "/attack", LBN_NONE, LBT_FOE },
	{ "Check", "/check", LBN_NONE, LBT_FOE },
	{ "Follow", "/follow", LBN_NONE, LBT_ALL },
	{ "Assist", "/assist", LBN_NONE, LBT_PARTY },
	{ "Show a recast", "/recast", LBN_RECAST, LBT_NONE },
	{ "Change preset", "/macro book", LBN_PRESET, LBT_NONE },
	{ "Erase the line", "", LBN_NONE, LBT_NONE },
};

static const struct {
	const char *tag, *label;
} g_lb_target[] = {
	{ "t", "Your target" },
	{ "me", "You" },
	{ "stpc", "Pick a player" },
	{ "stnpc", "Pick a monster or NPC" },
	{ "stpt", "Pick a party member" },
	{ "bt", "The monster you fight" },
	{ "p1", "Party member 2" },
	{ "p2", "Party member 3" },
	{ "p3", "Party member 4" },
	{ "p4", "Party member 5" },
	{ "p5", "Party member 6" },
};

static const char *const g_lb_slot[] = {
	"main", "sub",	"range", "ammo", "head", "body",  "hands", "legs",
	"feet", "neck", "waist", "lear", "rear", "lring", "rring", "back",
};

/* the targets offered for a kind (LBT_...): where they start in the list */
static int lb_targets(int kind, int *from)
{
	*from = kind == LBT_PARTY ? 6 : 0;
	return kind == LBT_SLOT	 ? (int)ARRAY_SIZE(g_lb_slot) :
	       kind == LBT_FOE	 ? 1 :
	       kind == LBT_PARTY ? 5 :
				   (int)ARRAY_SIZE(g_lb_target);
}

/* the target list's row k as a tag (LBT_FOE offers <t>, <bt>, <stnpc>) */
static const char *lb_target_tag(int kind, int k)
{
	static const int foe[] = { 0, 5, 3 };
	int from;

	lb_targets(kind, &from);
	if (kind == LBT_SLOT)
		return g_lb_slot[k];
	if (kind == LBT_FOE)
		return g_lb_target[foe[k]].tag;
	return g_lb_target[from + k].tag;
}

static const char *lb_target_label(int kind, int k)
{
	static const int foe[] = { 0, 5, 3 };
	int from;

	lb_targets(kind, &from);
	if (kind == LBT_SLOT)
		return g_lb_slot[k];
	if (kind == LBT_FOE)
		return g_lb_target[foe[k]].label;
	return g_lb_target[from + k].label;
}

static int lb_target_rows(int kind)
{
	int from;

	return kind == LBT_FOE ? 3 : lb_targets(kind, &from);
}

/* the ids a name list offers: what we know or hold of the kind */
static u16 g_lb_ids[1536];
static int g_lb_n;

static void lb_bits(const u8 *bits, int nbits, u16 add)
{
	for (int i = 1; i < nbits && g_lb_n < (int)ARRAY_SIZE(g_lb_ids); ++i)
		if (bit_of(bits, nbits, i))
			g_lb_ids[g_lb_n++] = (u16)(i + add);
}

static void lb_items(int gear)
{
	u16 races, level;
	u32 jobs;

	for (u32 b = 0; b < (gear ? ARRAY_SIZE(g_gear_bags) : 1); ++b)
		for (int i = 1; i < XI_BAG_SLOTS; ++i) {
			u16 id = g_zone.bag[gear ? g_gear_bags[b] : 0][i].id;
			int seen = 0;

			if (!id ||
			    (gear && !gear_slots(id, &races, &level, &jobs)))
				continue;
			for (int k = 0; k < g_lb_n; ++k)
				seen |= g_lb_ids[k] == id;
			if (!seen && g_lb_n < (int)ARRAY_SIZE(g_lb_ids))
				g_lb_ids[g_lb_n++] = id;
		}
}
