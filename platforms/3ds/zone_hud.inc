/*
 * Part of zone_main.c, which includes it:
 * the keyboard, spells, abilities and the HUD.
 */

/*
 * The keyboard's touches: begun, moved and let go, off the tabs and the
 * party; Send says the line where the tab is. 1 if it took this one.
 */
static int kb_touches(u32 down)
{
	static int touching;
	static touchPosition last;
	struct card c[CARDS];
	int held = !!(keys_held() & KEY_TOUCH);

	/* Find's keys are over the map, which is not the UI's page */
	if (!kb_is_open() || (!ui_shown() && !g_wf) ||
	    (g_main && !g_chr_searching) || g_menu) {
		touching = 0;
		return 0;
	}
	if (down & KEY_TOUCH) {
		hidTouchRead(&last);
		if (last.py >= TABS_Y ||
		    (last.py < CARDS_H && party_cards(c)) ||
		    (g_wf && last.py < WF_KB_Y))
			return 0;
		/* the log beside the flick keys touched again: shut them */
		if (!kb_is_full() && !g_chr_searching && !g_wf &&
		    last.px < KB_X && last.py >= g_log_y &&
		    last.py < g_typed_y) {
			kb_close();
			g_tab_dirty = 1;
			return 1;
		}
		/* the typed line: where it goes, the next kind */
		if (!g_chr_searching && last.px >= g_typed_x &&
		    last.px < g_typed_x + g_typed_w && last.py >= g_typed_y &&
		    last.py < g_typed_y + LOG_ROW_H) {
			chat_mode_next();
			return 1;
		}
		touching = 1;
		kb_touch(KB_DOWN, last.px, last.py);
	} else if (touching && held) {
		hidTouchRead(&last);
		kb_touch(KB_MOVE, last.px, last.py);
	} else if (touching) {
		int sent = kb_touch(KB_UP, last.px, last.py);

		touching = 0;
		if (sent && g_chr_searching) {
			snprintf(g_chr_query, sizeof(g_chr_query), "%s",
				 kb_text());
			g_chr_searching = 0;
			kb_close();
			chr_list();
			g_main_at = g_main_top = 0;
		} else if (sent && g_wf) {
			/* the typed places listed whole, the keys put away */
			kb_close();
			g_wf = WF_LISTED;
		} else if (sent) {
			say_to(say_kind(), kb_text());
			kb_close();
		}
		if (g_main)
			show_main();
	} else {
		return 0;
	}
	g_tab_dirty = 1;
	return 1;
}

static void keys(u32 down)
{
	int hotbar = g_net && g_walking;
	/* menus and lists page with R */
	int r_ok = !g_hp_page && !g_main && !g_menu && !g_ev_page && !g_shop &&
		   !g_bags && !g_mog && ev_state() != EV_ASK && !kb_is_open() &&
		   !g_gmap_list && !g_wf && !g_st_open;

	g_hb_layer = hotbar ? hb_layer(keys_held(), down, osGetTime(), r_ok) :
			      -1;
	if (hotbar)
		pad(down);
	if (g_touch_held && !(keys_held() & KEY_TOUCH))
		g_touch_held = 0;
	cmd_press();
	if (!g_touch_held && kb_touches(down))
		down &= ~(u32)KEY_TOUCH;
	if (down & KEY_TOUCH && !g_touch_held) {
		touchPosition t;

		hidTouchRead(&t);
		int tab = t.px / 8 / TAB_WIDTH;
		/* signed in, the tabs' row, and elsewhere on the Debug tab: */
		int debug = !g_net || g_tab == TAB_DEBUG;

		if (g_tab == TAB_MAP && g_map && g_gmap && g_ui &&
		    t.py >= TABS_Y && !g_main)
			tab_touch(t.px);
		else if (ui_shown())
			ui_touch(t.px, t.py);
		else if (g_net && t.py >= 28 * 8 && !g_main && tab >= TABS - 1)
			open_config();
		else if (g_net && t.py >= 28 * 8 && !g_main)
			set_tab(tab);
		else if (g_map && g_gmap)
			; /* gmap_touch() below */
		else if (debug && t.py < 40)
			ask_zone();
		else if (debug && t.px < 160)
			anim_far_on = !anim_far_on;
		else if (debug)
			g_far = g_far >= 240.0f ? 60.0f : g_far * 2.0f;
	}
	if (g_map && g_gmap && !ui_shown() && !g_touch_held)
		gmap_touch();
	/* the D-pad is the game's while we walk our character */
	if (g_net && g_walking)
		down &= ~(u32)(KEY_DUP | KEY_DDOWN | KEY_DLEFT | KEY_DRIGHT);
	if (down & KEY_DUP)
		g_speed *= 2.0f;
	if (down & KEY_DDOWN)
		g_speed = fmaxf(1.0f, g_speed / 2.0f);
	if (down & KEY_DLEFT)
		g_lod = fmaxf(8.0f, g_lod / 2.0f);
	if (down & KEY_DRIGHT)
		g_lod = fminf(1024.0f, g_lod * 2.0f);
	if (hotbar)
		return;
	if (down & KEY_ZL)
		g_chars_on = !g_chars_on;
	/* in the zone server's hands: back to our character */
	if ((down & KEY_ZR) && g_net) {
		to_self();
	} else if (down & KEY_ZR) {
		/* the animated characters, around a point ten units ahead */
		float f[3], at[3];

		forward(f);
		for (int i = 0; i < 3; ++i)
			at[i] = g_pos[i] + 10.0f * f[i];
		anim_place(at);
	}
}

/*
 * Over the world on the top screen, as the game's own windows are, small
 * enough to keep the view clear: ours at the foot of its right side (HP,
 * MP and TP, each number over its bar; our name is on the party's card)
 * and the target's above it, lit while we fight it. Made each frame, as
 * the world under them is drawn each frame. The party is on the bottom
 * screen. The cross hotbar is in the middle.
 */
#define HUD_W 96
#define HUD_X (UI_TOP_W - 4 - HUD_W)
#define HUD_H 24
#define HUD_Y (UI_H - 4 - HUD_H)
#define TARGET_H 22
#define HUD_SHADE 0x10182890u

static void hud_box(float x, float y, float w, float h, int lit)
{
	ui_fill(x + 2, y + 2, x + w - 2, y + h - 2, HUD_SHADE);
	ui_frame(x, y, w, h, 1.0f, lit);
}

static void hud_window(float x, float y, float h, int lit)
{
	hud_box(x, y, HUD_W, h, lit);
}

/*
 * A battlefield's time left (0x075), at the top of the middle: red once
 * its warning has come
 */
/*
 * A battlefield's progress bars under the line at the top left, each its
 * name and how far along it is, and its fence's dots
 */
#define FIELD_BAR_W 110.0f

static void field_extra(void)
{
	const struct xi_zone *z = &g_zone;
	u32 dot = z->fence_blue ? 0x4C8CFFD0u : 0xFF5040D0u;

	for (int k = 0; k < g_nfence_dots; ++k)
		ui_fill(g_fence_dot[k][0] - 1.5f, g_fence_dot[k][1] - 1.5f,
			g_fence_dot[k][0] + 1.5f, g_fence_dot[k][1] + 1.5f,
			dot);
	if (!z->nfield_bars)
		return;
	hud_box(4, 28, FIELD_BAR_W + 12, 6 + 22 * z->nfield_bars, 0);
	for (int k = 0; k < z->nfield_bars; ++k) {
		const struct xi_field_bar *b = &z->field_bar[k];
		float y = 31 + 22 * k;
		u32 v = b->value > 100 ? 100 : b->value;

		ui_print_small(10, y, b->name, UI_WHITE);
		ui_fill(10, y + 15, 10 + FIELD_BAR_W, y + 18, 0x00000080u);
		ui_fill(10, y + 15, 10 + FIELD_BAR_W * v / 100.0f, y + 18,
			0x60C0E8FFu);
	}
}

static void field_timer(void)
{
	u64 now = osGetTime();
	u32 left;
	char s[24];
	float w;

	if (!g_zone.field_end || now >= g_zone.field_end)
		return;
	left = (u32)((g_zone.field_end - now + 999) / 1000);
	snprintf(s, sizeof(s), "Time %lu:%02lu", (unsigned long)(left / 60),
		 (unsigned long)(left % 60));
	w = ui_small_width(s) + 12;
	hud_box((UI_TOP_W - w) / 2, 4, w, 20, 0);
	ui_print_small((UI_TOP_W - w) / 2 + 6, 7, s,
		       g_zone.field_warn && now >= g_zone.field_warn ?
			       HURT_COLOUR :
			       UI_WHITE);
}

/*
 * Our pet (0x068), at the left of our own window as the game puts it
 * under our line: its name and HP percent, its HP bar and its TP
 */
static void pet_window(float x, float y)
{
	const struct xi_pet *p = &g_zone.pet;
	char v[12], name[20];
	float w;

	if (!p->index)
		return;
	hud_window(x, y, HUD_H, g_target == p->index);
	snprintf(v, sizeof(v), "%u%%", p->hpp);
	w = ui_small_width(v);
	ui_print_small(x + 91 - w, y + 4, v, UI_WHITE);
	snprintf(name, sizeof(name), "%s", p->name);
	fit_small(name, sizeof(name), 82 - w);
	ui_print_small(x + 5, y + 4, name, UI_WHITE);
	gauge(x + 5, y + 17, 56, 3, p->hpp, 100, HP_COLOUR);
	gauge(x + 65, y + 17, 26, 3, p->tp, TP_MOST, TP_COLOUR);
}

/*
 * The cross hotbar over the world: two pairs of diamonds, ZL's on the
 * left and ZR's on the right, each pair a D-pad's four slots and the
 * face buttons'. The layer held is lit, and its slots' names show in the
 * other pair's place, to keep the world above clear. A spell shows its
 * element, an item its icon, anything else its name's first letters.
 * R's layers show only while held, at the right over the crossbar, by
 * the R button (rbar()).
 */
#define XB_SLOT 15.0f
#define XB_DIAMOND (3 * XB_SLOT)
#define XB_PAIR (2 * XB_DIAMOND + 4)
#define XB_W (2 * XB_PAIR + 4)
#define XB_X ((UI_TOP_W - XB_W) / 2)
#define XB_Y (UI_H - 20 - XB_DIAMOND)
#define XB_LINE 13 /* the small letters' */

/* where each of a diamond's four slots is, in slots from its corner */
static const float xb_place[4][2] = { { 1, 0 }, { 2, 1 }, { 1, 2 }, { 0, 1 } };

static const u32 xb_kind_colour[HB_KINDS] = {
	0,	     0x3C64B4FFu, 0xB4783CFFu, 0x8C64B4FFu,
	0xB43C3CFFu, 0x3C8C64FFu, 0x3C9C9CFFu,
};

static void xb_slot(float x, float y, const struct hb_slot *s, int lit)
{
	static const char *const element[8] = {
		"elfire",   "elice",   "elwind", "elearth",
		"elthunde", "elwater", "elholy", "eldark",
	};
	float e = XB_SLOT - 1;
	const u8 *r;
	char text[8];
	u32 wait;

	ui_fill(x, y, x + XB_SLOT, y + XB_SLOT, lit ? UI_GOLD : 0x9090A0A0u);
	ui_fill(x + 1, y + 1, x + e, y + e, 0x101828D0u);
	if (!s->kind)
		return;
	r = s->kind == HB_MAGIC ? spell_row(s->id) : NULL;
	if (r && r[6] < 8) {
		ui_image(x + 1, y + 1, x + e, y + e, element[r[6]], 0, 0, 16,
			 16);
	} else if (s->kind == HB_ITEM && icon_cell(s->id) >= 0) {
		int cell = icon_cell(s->id);
		float u = (float)(cell % (ICON_TEX / ICON_PX) * ICON_PX);
		float v = (float)(cell / (ICON_TEX / ICON_PX) * ICON_PX);

		ui_image(x + 1, y + 1, x + e, y + e, "icons", u, v, u + ICON_PX,
			 v + ICON_PX);
	} else {
		ui_fill(x + 1, y + 1, x + e, y + e, xb_kind_colour[s->kind]);
		snprintf(text, sizeof(text), "%.2s", slot_name(s));
		ui_print_small(x + (XB_SLOT - ui_small_width(text)) / 2, y + 1,
			       text, UI_WHITE);
	}
	if (slot_ready(s, &wait))
		return;
	ui_fill(x + 1, y + 1, x + e, y + e, 0x000000A0u);
	if (wait) {
		snprintf(text, sizeof(text), "%lu",
			 (unsigned long)((wait + 999) / 1000));
		ui_print_small(x + (XB_SLOT - ui_small_width(text)) / 2, y + 1,
			       text, UI_WHITE);
	}
}

/* a D-pad slot's mark: its diamond in dots, slot k's lit */
static void xb_mark(float x, float y, int k)
{
	for (int d = 0; d < 4; ++d) {
		float dx = x + xb_place[d][0] * 2.5f,
		      dy = y + xb_place[d][1] * 2.5f;

		ui_fill(dx, dy, dx + 2, dy + 2, d == k ? UI_GOLD : 0x9090A0C0u);
	}
}

/*
 * The held layer's eight slots by name, in the place of a pair whose
 * diamonds' top left is x, top: the D-pad's in the left column, the
 * face buttons' in the right
 */
static void xb_names(int layer, float x, float top)
{
	static const char *const face[4] = { "X", "A", "B", "Y" };
	float y = top - 14, col = (XB_PAIR - 8) / 2;
	char text[24];

	hud_box(x, y, XB_PAIR, XB_DIAMOND + 14, 1);
	for (int k = 0; k < HB_SLOTS; ++k) {
		const struct hb_slot *s = hb_slot(&g_hb, layer, k);
		float cx = x + 4 + (k / 4) * col,
		      cy = y + 4 + (k % 4) * XB_LINE;
		u32 wait;

		if (k < 4)
			xb_mark(cx, cy + 3, k);
		else
			ui_print_small(cx, cy, face[k - 4], UI_GOLD);
		if (!s->kind)
			continue;
		snprintf(text, sizeof(text), "%s", slot_name(s));
		fit_small(text, sizeof(text), col - 10);
		ui_print_small(cx + 9, cy, text,
			       slot_ready(s, &wait) ? UI_WHITE : UI_GREY);
	}
}

static void crossbar(void)
{
	int held = g_hb_layer < 4 ? g_hb_layer : -1;

	if (!g_xb_shown && held < 0)
		return;
	for (int side = 0; side < 2; ++side) {
		int layer = held == side + 2 ? held : side;
		int lit = held == layer;
		float x = XB_X + side * (XB_PAIR + 4);
		const char *name = keys_named(hb_layer_name(layer));

		if (held >= 0 && !lit) {
			xb_names(held, x, XB_Y);
			continue;
		}
		ui_print_small(x + (XB_PAIR - ui_small_width(name)) / 2,
			       XB_Y - 14, name, lit ? UI_GOLD : UI_WHITE);
		for (int k = 0; k < HB_SLOTS; ++k) {
			float dx = x + (k / 4) * (XB_DIAMOND + 4);

			xb_slot(dx + xb_place[k % 4][0] * XB_SLOT,
				XB_Y + xb_place[k % 4][1] * XB_SLOT,
				hb_slot(&g_hb, layer, k), lit);
		}
	}
}

/*
 * R's layer held: its pair at the right, its names above it, over the
 * status icons while it shows
 */
static void rbar(void)
{
	float x = UI_TOP_W - 4 - XB_PAIR, y = XB_Y - 17 - XB_DIAMOND;
	const char *name = keys_named(hb_layer_name(g_hb_layer));

	if (g_hb_layer < 4)
		return;
	ui_print_small(x + (XB_PAIR - ui_small_width(name)) / 2, y - 14, name,
		       UI_GOLD);
	for (int k = 0; k < HB_SLOTS; ++k) {
		float dx = x + (k / 4) * (XB_DIAMOND + 4);

		xb_slot(dx + xb_place[k % 4][0] * XB_SLOT,
			y + xb_place[k % 4][1] * XB_SLOT,
			hb_slot(&g_hb, g_hb_layer, k), 1);
	}
	xb_names(g_hb_layer, x, y - 16 - XB_DIAMOND);
}

static u32 name_colour(int i)
{
	const struct xi_entity *e = &g_zone.entity[i];

	return crystal(e)   ? 0x50E6FFFFu :
	       e->is_player ? 0x8CBEFFFFu :
	       e->monster   ? 0xFF6E5AFFu :
			      0x8CFF8CFFu;
}

/*
 * What is said, in a window across the foot of the top screen as the
 * game's: who says it, then TALK_LINES lines a page, wrapped to fit
 */
#define TALK_LINES 4
#define TALK_LINE_H 15
#define TALK_W (UI_TOP_W - 8)
#define TALK_H (24 + TALK_LINES * TALK_LINE_H)
#define TALK_MOST 48
static char g_wrapped[TALK_MOST][96], g_wrapped_of[1024];
static int g_nwrapped;

/* s in lines of at most w pixels, broken at spaces and at '\n' */
static void wrap_talk(const char *s, float w)
{
	char line[96];
	int n = 0;

	if (!strcmp(s, g_wrapped_of))
		return;
	snprintf(g_wrapped_of, sizeof(g_wrapped_of), "%s", s);
	g_nwrapped = 0;
	line[0] = 0;
	while (g_nwrapped < TALK_MOST) {
		const char *end = s + strcspn(s, "\n ");
		char word[96];

		snprintf(word, sizeof(word), "%.*s", (int)(end - s), s);
		if (n && ui_print_width(line) + ui_char_width(' ') +
					 ui_print_width(word) >
				 w) {
			snprintf(g_wrapped[g_nwrapped++], 96, "%s", line);
			n = 0;
			line[0] = 0;
		}
		n += snprintf(line + n, sizeof(line) - n, "%s%s", n ? " " : "",
			      word);
		if (n >= (int)sizeof(line))
			n = sizeof(line) - 1;
		if (!*end || *end == '\n') {
			if (g_nwrapped < TALK_MOST)
				snprintf(g_wrapped[g_nwrapped++], 96, "%s",
					 line);
			n = 0;
			line[0] = 0;
			if (!*end)
				break;
		}
		s = end + 1;
	}
}

/*
 * A page shown long enough moves on as A would, after Config's NPC text
 * or player text time. A question waits for its answer.
 */
static void talk_moves_on(const char *text, int page, int player)
{
	static char shown[64];
	static int shown_page = -1;
	static u64 since;
	int secs = player ? g_player_text_s : g_npc_text_s;
	u64 now = osGetTime();

	if (page != shown_page || strncmp(shown, text, sizeof(shown) - 1)) {
		snprintf(shown, sizeof(shown), "%s", text);
		shown_page = page;
		since = now;
		return;
	}
	if (!secs || now - since < (u64)secs * 1000)
		return;
	shown_page = -1;
	if (ev_state() == EV_TEXT)
		++g_talk_page;
	else
		said_pad(KEY_A);
}

/* 1 when a line shows, drawn over the world */
static int talk_window(void)
{
	const char *text, *list, *by = "";
	int n, at, page = 0, pages, moves = 0, player = 0;
	float y = UI_H - TALK_H - 4;

	if (ev_state() == EV_TEXT) {
		text = ev_text();
		page = g_talk_page;
		moves = 1;
		if (ev_speaker())
			by = ev_name_of(ev_speaker());
	} else if (ev_state() == EV_ASK) {
		text = ev_choice(&list, &n, &at);
		if (ev_speaker())
			by = ev_name_of(ev_speaker());
	} else if (ev_waiting()) {
		text = "Please wait...";
		if (ev_speaker())
			by = ev_name_of(ev_speaker());
	} else if (g_said_first != g_said_end) {
		text = g_said[g_said_first % SAID_LINES].text;
		by = g_said[g_said_first % SAID_LINES].by;
		player = g_said[g_said_first % SAID_LINES].player;
		page = g_said_page;
		moves = 1;
	} else {
		return 0;
	}
	wrap_talk(text, TALK_W - 20);
	pages = (g_nwrapped + TALK_LINES - 1) / TALK_LINES;
	if (ev_state() == EV_TEXT && page >= pages) {
		/* the last page read: the script goes on */
		g_talk_page = 0;
		ev_next();
		return 1;
	}
	if (page >= pages)
		page = pages ? pages - 1 : 0;
	if (ev_state() != EV_TEXT && ev_state() != EV_ASK)
		g_said_pages = pages;
	if (moves)
		talk_moves_on(text, page, player);
	ui_fill(4, y, 4 + TALK_W, y + TALK_H, HUD_SHADE);
	ui_frame(4, y, TALK_W, TALK_H, 1.0f, 1);
	if (by[0])
		ui_print(14, y + 4, by, UI_GOLD);
	for (int k = 0; k < TALK_LINES; ++k) {
		int line = page * TALK_LINES + k;

		if (line < g_nwrapped)
			ui_print(14, y + 20 + k * TALK_LINE_H, g_wrapped[line],
				 UI_WHITE);
	}
	if (ev_state() != EV_ASK)
		ui_print(TALK_W - 10, y + TALK_H - 18,
			 page + 1 < pages ? "v" : "A", UI_GREY);
	return 1;
}

/*
 * The item under the cursor of the page that shows: a shop's, our bags',
 * a trade's, the items' or what to wear; 0 for none
 */
static u16 detail_item(void)
{
	u8 slots[XI_BAG_SLOTS];
	int n;

	if (g_shop == SHOP_BUY && g_shop_at < g_zone.nshop)
		return g_zone.shop[g_shop_at].item;
	if (g_shop == SHOP_SELL && g_shop_at < g_nsell)
		return g_zone.bag[0][g_sell_slots[g_shop_at]].id;
	if (g_bags && g_bag_at < g_nbag)
		return g_zone.bag[g_bag][g_bag_slots[g_bag_at]].id;
	if (g_menu && g_menu_list == DO_TRADE && g_menu_at < g_menu_n &&
	    g_menu_ids[g_menu_at])
		return g_zone.bag[0][g_menu_ids[g_menu_at]].id;
	if (g_main == MAIN_ITEMS) {
		n = inventory(slots);
		return g_main_at < n ? g_zone.bag[0][slots[g_main_at]].id : 0;
	}
	if (g_main == MAIN_WORN && g_main_at < 16) {
		const struct xi_worn *w = &g_zone.worn[g_main_at];

		return w->slot && w->bag < XI_BAGS && w->slot < XI_BAG_SLOTS ?
			       g_zone.bag[w->bag][w->slot].id :
			       0;
	}
	if (g_main == MAIN_PICK && g_main_at < g_npick &&
	    g_pick[g_main_at].bag != PICK_REMOVE)
		return g_zone.bag[g_pick[g_main_at].bag][g_pick[g_main_at].slot]
			.id;
	return 0;
}

/*
 * An item's name, what gear it is (its level and jobs) and its
 * description (tools/items3ds.py's descs.bin), where the talk shows
 */
/*
 * What each spell costs and who learns it (tools/skills3ds.py's
 * spellinfo.bin): records by number, its number and MP (16 bits each),
 * casting time and recast in quarter seconds, element and skill (a byte
 * each), then each job's level (0xFF: never); in "XS3S0002" then who it
 * may target (16 bits), "XS3S0001" not
 */
#define SPELL_JOBS 24
static u8 *g_spell_info;
static size_t g_spell_info_size;

/* a record's bytes: 0 when the file is not one of ours */
static size_t spell_row_size(void)
{
	if (!g_spell_info || g_spell_info_size < 12)
		return 0;
	return !memcmp(g_spell_info, "XS3S0002", 8) ? 34 :
	       !memcmp(g_spell_info, "XS3S0001", 8) ? 32 :
						      0;
}

static const u8 *spell_row(u16 id)
{
	u32 n, lo = 0, hi;
	size_t row = spell_row_size();

	if (!row)
		return NULL;
	memcpy(&n, g_spell_info + 8, 4);
	if (12 + (size_t)n * row > g_spell_info_size)
		return NULL;
	hi = n;
	while (lo < hi) {
		u32 mid = (lo + hi) / 2;
		const u8 *r = g_spell_info + 12 + row * mid;
		u16 number;

		memcpy(&number, r, 2);
		if (number == id)
			return r;
		if (number < id)
			lo = mid + 1;
		else
			hi = mid;
	}
	return NULL;
}

/* 1 when we know spell id, our job or support job has it, and MP enough */
static int may_cast(u16 id)
{
	const u8 *r = spell_row(id);
	const struct xi_stats *s = &g_zone.stats;
	u16 mp;

	if (!r || !bit_of(g_zone.spells, 1024, id))
		return 0;
	memcpy(&mp, r + 2, 2);
	return mp <= s->mp_max &&
	       ((s->job < SPELL_JOBS && r[8 + s->job] <= s->level) ||
		(s->sub_job < SPELL_JOBS && r[8 + s->sub_job] <= s->sub_level));
}

/* who spell id may target (TARGETS_ bits), 0 when it is not known */
static u16 spell_targets(u16 id)
{
	const u8 *r = spell_row_size() == 34 ? spell_row(id) : NULL;
	u16 t = 0;

	if (r)
		memcpy(&t, r + 32, 2);
	return t;
}

/*
 * Each job ability's and pet command's targets and recast timer
 * (tools/skills3ds.py's abilityinfo.bin, "XA3I0001"): records of 6 bytes
 * by the number we use it by, its targets (16 bits), its timer (a byte)
 */
static u8 *g_ability_info;
static size_t g_ability_info_size;

static const u8 *ability_row(u16 id)
{
	u32 n, lo = 0, hi;

	if (!g_ability_info || g_ability_info_size < 12 ||
	    memcmp(g_ability_info, "XA3I0001", 8))
		return NULL;
	memcpy(&n, g_ability_info + 8, 4);
	if (12 + (size_t)n * 6 > g_ability_info_size)
		return NULL;
	hi = n;
	while (lo < hi) {
		u32 mid = (lo + hi) / 2;
		const u8 *r = g_ability_info + 12 + 6 * mid;
		u16 number;

		memcpy(&number, r, 2);
		if (number == id)
			return r;
		if (number < id)
			lo = mid + 1;
		else
			hi = mid;
	}
	return NULL;
}

static u16 ability_targets(u16 id)
{
	const u8 *r = ability_row(id);
	u16 t = 0;

	if (r)
		memcpy(&t, r + 2, 2);
	return t;
}

/* the spell under the Magic list's cursor, or 0 */
static u16 detail_spell(void)
{
	if (g_menu && g_menu_list == DO_MAGIC && g_magic_kind >= 0 &&
	    g_menu_at < g_menu_n)
		return g_menu_ids[g_menu_at];
	return 0;
}

/*
 * Synthesis's window on the top screen, as the game's: the crystal, and
 * the eight slots of what goes in with it, in two rows of four
 */
#define SYNTH_CELL_W 92
#define SYNTH_CELL_H 30
static int synth_window(float y)
{
	const struct xi_item *crystal;
	float x0 = 14;

	if (g_main != MAIN_SYNTH)
		return 0;
	crystal = g_synth_crystal >= 0 ? &g_zone.bag[0][g_synth_crystal] : NULL;
	ui_fill(4, y, 4 + TALK_W, y + TALK_H, HUD_SHADE);
	ui_frame(4, y, TALK_W, TALK_H, 1.0f, 1);
	ui_print(x0, y + 4,
		 crystal && crystal->id ? item_name(crystal->id) :
					  "Choose a crystal",
		 crystal && crystal->id ? UI_GOLD : UI_GREY);
	for (int k = 0; k < SYNTH_MOST; ++k) {
		float x = x0 + (k % 4) * SYNTH_CELL_W;
		float cy = y + 24 + (k / 4) * SYNTH_CELL_H;
		char name[40] = "";

		ui_fill(x, cy, x + SYNTH_CELL_W - 4, cy + SYNTH_CELL_H - 4,
			0x10182890u);
		if (k < g_synth_n)
			snprintf(name, sizeof(name), "%s",
				 item_name(g_zone.bag[0][g_synth_slot[k]].id));
		fit_small(name, sizeof(name), SYNTH_CELL_W - 10);
		ui_print_small(x + 3, cy + 7, name, UI_WHITE);
	}
	return 1;
}

/*
 * The trade's window on the top screen: our offer, and a player's
 * beside it with who has confirmed
 */
static int trade_window(float y)
{
	float half = TALK_W / 2.0f;

	if (!g_menu || g_menu_list != DO_TRADE)
		return 0;
	ui_fill(4, y, 4 + TALK_W, y + TALK_H, HUD_SHADE);
	ui_frame(4, y, TALK_W, TALK_H, 1.0f, 1);
	ui_print_small(14, y + 4, g_we_ok ? "You: confirmed" : "You",
		       g_we_ok ? UI_GOLD : UI_WHITE);
	for (int k = 0; k < g_noffer && k < XI_TRADE_SLOTS; ++k) {
		char row[40];
		int slot = g_offer_slot[k];

		snprintf(row, sizeof(row), "%s x%lu",
			 slot == 0 ? "Gil" : item_name(g_zone.bag[0][slot].id),
			 (unsigned long)g_offer_count[k]);
		fit_small(row, sizeof(row), half - 16);
		ui_print_small(14, y + 18 + k * 12, row, UI_WHITE);
	}
	if (!g_ptrade)
		return 1;
	{
		char who[40];

		snprintf(who, sizeof(who), "%s%s", name_of(g_trade_with),
			 g_they_ok ? ": confirmed" : "");
		fit_small(who, sizeof(who), half - 16);
		ui_print_small(4 + half + 6, y + 4, who,
			       g_they_ok ? UI_GOLD : UI_WHITE);
	}
	for (int k = 0, row_at = 0; k < XI_TRADE_WINDOW; ++k) {
		char row[40];
		u16 item = g_zone.trade_item[1][k];

		if (!item || !g_zone.trade_count[1][k])
			continue;
		snprintf(row, sizeof(row), "%s x%lu",
			 item == 0xFFFF ? "Gil" : item_name(item),
			 (unsigned long)g_zone.trade_count[1][k]);
		fit_small(row, sizeof(row), half - 16);
		ui_print_small(4 + half + 6, y + 18 + row_at++ * 12, row,
			       UI_WHITE);
	}
	return 1;
}

/* a spell's name, cost, times, element, who learns it and description */
static int spell_window(u16 id, float y)
{
	static const char *const element[] = {
		"Fire",	   "Ice",   "Wind",  "Earth",
		"Thunder", "Water", "Light", "Dark",
	};
	const u8 *r = id ? spell_row(id) : NULL;
	const char *desc = name_in(&g_spell_descs, id);
	char text[512];
	int at = 0;

	if (!id)
		return 0;
	if (r) {
		u16 mp;

		memcpy(&mp, r + 2, 2);
		at = snprintf(text, sizeof(text),
			      "MP %u  Cast %.1fs  Recast %.1fs%s%s", mp,
			      r[4] / 4.0f, r[5] / 4.0f, r[6] < 8 ? "  " : "",
			      r[6] < 8 ? element[r[6]] : "");
		if (spell_wait(id))
			at += snprintf(text + at, sizeof(text) - at,
				       "  Next %.0fs",
				       spell_wait(id) / 1000.0f);
		at += snprintf(text + at, sizeof(text) - at, "\n");
		for (int j = 1; j < SPELL_JOBS && at < (int)sizeof(text) - 12;
		     ++j)
			if (r[8 + j] != 0xFF)
				at += snprintf(text + at, sizeof(text) - at,
					       "%s%u ", job_name((u8)j),
					       r[8 + j]);
		if (at < (int)sizeof(text) - 2)
			text[at++] = '\n';
	}
	snprintf(text + at, sizeof(text) - at, "%s",
		 strcmp(desc, "?") ? desc : "");
	wrap_talk(text, TALK_W - 20);
	ui_fill(4, y, 4 + TALK_W, y + TALK_H, HUD_SHADE);
	ui_frame(4, y, TALK_W, TALK_H, 1.0f, 1);
	ui_print(14, y + 4, name_in(&g_spell_names, id), UI_GOLD);
	for (int k = 0; k < TALK_LINES && k < g_nwrapped; ++k)
		ui_print(14, y + 20 + k * TALK_LINE_H, g_wrapped[k], UI_WHITE);
	return 1;
}

/*
 * The ability or weapon skill under the list's cursor, by its number in
 * abilities.bin (512 and a job ability's), or 0
 */
static int detail_ability(void)
{
	if (!g_menu || g_menu_at >= g_menu_n)
		return 0;
	if (g_menu_list == DO_ABILITY && g_magic_kind >= 0)
		return ability_names_at[g_magic_kind] + g_menu_ids[g_menu_at];
	if (g_menu_list == DO_SKILL)
		return g_menu_ids[g_menu_at];
	return 0;
}

static int ability_window(int key, float y)
{
	const char *desc = name_in(&g_ability_descs, (u16)key);

	if (!key)
		return 0;
	wrap_talk(strcmp(desc, "?") ? desc : "", TALK_W - 20);
	ui_fill(4, y, 4 + TALK_W, y + TALK_H, HUD_SHADE);
	ui_frame(4, y, TALK_W, TALK_H, 1.0f, 1);
	ui_print(14, y + 4, name_in(&g_ability_names, (u16)key), UI_GOLD);
	for (int k = 0; k < TALK_LINES && k < g_nwrapped; ++k)
		ui_print(14, y + 20 + k * TALK_LINE_H, g_wrapped[k], UI_WHITE);
	return 1;
}

/*
 * A piece of gear's kind and races as the game's details give them:
 * "(Club) All Races", a weapon by its skill, armour by its slot
 */
static const char *kind_line(u16 id)
{
	static const char *const skill[] = {
		"",	     "Hand-to-Hand", "Dagger",
		"Sword",     "Great Sword",  "Axe",
		"Great Axe", "Scythe",	     "Polearm",
		"Katana",    "Great Katana", "Club",
		"Staff",
	};
	static const char *const slot[16] = {
		"Main",	   "Sub",  "Ranged", "Ammo", "Head",  "Body",
		"Hands",   "Legs", "Feet",   "Neck", "Waist", "Earring",
		"Earring", "Ring", "Ring",   "Back",
	};
	static const char *const race[9] = {
		"",	  "Hume M", "Hume F", "Elvaan M", "Elvaan F",
		"Taru M", "Taru F", "Mithra", "Galka",
	};
	static char line[96];
	u16 races, level;
	u32 jobs;
	u8 sk;
	u16 slots = gear_slots(id, &races, &level, &jobs);
	int at, k = 0;

	line[0] = 0;
	if (!slots)
		return line;
	item_flags(id, &sk);
	while (k < 15 && !(slots >> k & 1))
		++k;
	at = snprintf(line, sizeof(line), "(%s) ",
		      sk && sk < ARRAY_SIZE(skill) ? skill[sk] :
		      sk == 25			   ? "Archery" :
		      sk == 26			   ? "Marksmanship" :
		      sk == 27			   ? "Throwing" :
						     slot[k]);
	if (!races || (races & 0x1FE) == 0x1FE) {
		snprintf(line + at, sizeof(line) - at, "All Races");
		return line;
	}
	for (int r = 1; r <= 8 && at < (int)sizeof(line) - 12; ++r)
		if (races >> r & 1)
			at += snprintf(line + at, sizeof(line) - at, "%s ",
				       race[r]);
	return line;
}

/* Rare and Ex, ending at x, as the game marks them */
static void badges(u16 id, float x, float y)
{
	u8 sk;
	u16 flags = item_flags(id, &sk);

	if (flags & 0x4000)
		x -= ui_print_small(x - ui_small_width("Ex"), y, "Ex",
				    UI_GOLD) +
		     6;
	if (flags & 0x8000)
		ui_print_small(x - ui_small_width("Rare"), y, "Rare", UI_GOLD);
}

static int item_window(u16 id, float y)
{
	char text[512], jobs[160] = "";
	const char *desc;
	u16 races, level;
	u32 job_bits;

	if (!id || id == 0xFFFF)
		return 0;
	desc = far_name(&g_item_descs, id);
	if (gear_slots(id, &races, &level, &job_bits)) {
		int all = 1, at;

		for (int j = 1; j < 23; ++j)
			all &= (job_bits >> j) & 1;
		at = snprintf(jobs, sizeof(jobs), "Lv.%u ", level);
		for (int j = 1; j < 23 && !all && at < (int)sizeof(jobs) - 5;
		     ++j)
			if ((job_bits >> j) & 1)
				at += snprintf(jobs + at, sizeof(jobs) - at,
					       "%s ", job_name((u8)j));
		if (all)
			snprintf(jobs + at, sizeof(jobs) - at, "All Jobs");
	}
	snprintf(text, sizeof(text), "%s%s%s%s%s", kind_line(id),
		 kind_line(id)[0] ? "\n" : "", jobs, jobs[0] ? "\n" : "",
		 strcmp(desc, "?") ? desc : "");
	wrap_talk(text, TALK_W - 20);
	ui_fill(4, y, 4 + TALK_W, y + TALK_H, HUD_SHADE);
	ui_frame(4, y, TALK_W, TALK_H, 1.0f, 1);
	item_icon(id, 14, y + 4);
	ui_print(14 + ICON_PX + 4, y + 4, item_name(id), UI_GOLD);
	badges(id, 4 + TALK_W - 10, y + 5);
	for (int k = 0; k < TALK_LINES && k < g_nwrapped; ++k)
		ui_print(14, y + 20 + k * TALK_LINE_H, g_wrapped[k], UI_WHITE);
	return 1;
}

/* the merit under the Merits page's cursor: its name and description */
static int merit_window(const struct xi_merit *e, float y)
{
	char text[512];

	if (!e)
		return 0;
	snprintf(text, sizeof(text), "%s",
		 name_in(&g_merit_names, (u16)(e->id + 1)));
	wrap_talk(text, TALK_W - 20);
	ui_fill(4, y, 4 + TALK_W, y + TALK_H, HUD_SHADE);
	ui_frame(4, y, TALK_W, TALK_H, 1.0f, 1);
	ui_print(14, y + 4, name_in(&g_merit_names, e->id), UI_GOLD);
	for (int k = 0; k < TALK_LINES && k < g_nwrapped; ++k)
		ui_print(14, y + 20 + k * TALK_LINE_H, g_wrapped[k], UI_WHITE);
	return 1;
}

/* the job point under the cursor: its name and description */
static int jp_window(const struct xi_job_point *p, float y)
{
	char text[512];

	if (!p)
		return 0;
	snprintf(text, sizeof(text), "%s",
		 name_in(&g_jp_names, (u16)(2 * p->id + 1)));
	wrap_talk(text, TALK_W - 20);
	ui_fill(4, y, 4 + TALK_W, y + TALK_H, HUD_SHADE);
	ui_frame(4, y, TALK_W, TALK_H, 1.0f, 1);
	ui_print(14, y + 4, name_in(&g_jp_names, (u16)(2 * p->id)), UI_GOLD);
	for (int k = 0; k < TALK_LINES && k < g_nwrapped; ++k)
		ui_print(14, y + 20 + k * TALK_LINE_H, g_wrapped[k], UI_WHITE);
	return 1;
}

/* the lost connection's box, over the top screen */
static void lost_window(void)
{
	char text[256];
	float y = UI_H / 2 - TALK_H / 2;

	if (g_signing)
		snprintf(text, sizeof(text), "%s\nSigning in again...",
			 g_lost_why);
	else if (g_retry_at)
		snprintf(text, sizeof(text),
			 "%s\nTrying again in %d s (%d of %d).\n"
			 "A: now  B: stay offline  X: sign-in menu",
			 g_lost_why,
			 (int)((g_retry_at - osGetTime() + 999) / 1000),
			 g_retries + 1, RETRIES);
	else
		snprintf(text, sizeof(text),
			 "%s\nA: sign in again  B: stay offline\n"
			 "X: sign-in menu",
			 g_lost_why);
	wrap_talk(text, TALK_W - 20);
	ui_fill(4, y, 4 + TALK_W, y + TALK_H, HUD_SHADE);
	ui_frame(4, y, TALK_W, TALK_H, 1.0f, 1);
	ui_print(14, y + 4, "Connection lost", UI_GOLD);
	for (int k = 0; k < TALK_LINES && k < g_nwrapped; ++k)
		ui_print(14, y + 20 + k * TALK_LINE_H, g_wrapped[k], UI_WHITE);
}

/*
 * The game's compass and radar at the foot of the left, over the line of
 * Vana'diel's time and the square we are in ("12:17 (I-8)", after the
 * day's element), as the game has them over its log. The compass is its
 * sheet "compass", laid flat as the game's, wider than it is tall: the
 * dial (one quarter, mirrored) and N, E, W and S
 * (news's quarters, in that order) where they lie from the camera, N
 * red. Within RADAR_RANGE the radar dots who is about: the party purple,
 * other players blue, NPCs green, and monsters red to the jobs that see
 * them (BST, BLU, NIN, RNG, SMN, THF, main or support).
 */
#define RADAR_RANGE 20.0f
#define COMPASS_RX 34.0f
#define COMPASS_RY 20.0f

static int sees_monsters(int job)
{
	return job == 6 || job == 9 || job == 11 || job == 13 || job == 15 ||
	       job == 16;
}

/* the radar's dots round the compass's middle; s, c the camera's turn */
static void radar(float cx, float cy, float s, float c)
{
	int monsters = sees_monsters(g_zone.stats.job) ||
		       sees_monsters(g_zone.stats.sub_job);

	for (int i = 0; i < XI_ENTITIES; ++i) {
		const struct xi_entity *e = &g_zone.entity[i];
		float dx = e->pos[0] - g_me[0], dz = e->pos[2] - g_me[2];
		float kx = (COMPASS_RX - 4) / RADAR_RANGE;
		float ky = (COMPASS_RY - 4) / RADAR_RANGE, x, up;
		u32 rgba;

		if (!e->seen || e->hidden || e->kind == XI_NONE ||
		    i == g_zone.self_index ||
		    dx * dx + dz * dz > RADAR_RANGE * RADAR_RANGE)
			continue;
		rgba = in_party(i)  ? 0xC070FFFFu :
		       e->is_player ? 0x50A0FFFFu :
		       !e->monster  ? 0x50E050FFu :
		       monsters	    ? 0xFF4040FFu :
				      0;
		if (!rgba)
			continue;
		x = dx * c - dz * s;
		up = dx * s + dz * c;
		ui_fill(cx + x * kx - 1.5f, cy - up * ky - 1.5f,
			cx + x * kx + 1.5f, cy - up * ky + 1.5f, rgba);
	}
}

/* the way's next turn as a mark on the compass's rim, and one inside */
static void way_on_compass(float cx, float cy, float s, float c)
{
	static int logged;
	float dx = g_way_head[0] - g_me[0], dz = g_way_head[1] - g_me[2];
	float d = sqrtf(dx * dx + dz * dz), x, up;

	if (!g_nway || !g_way_head_ok)
		return;
	/*
	 * a point that is not a number would draw quads that are not
	 * either; the HOME Menu crashed taking the GPU while this mark drew
	 */
	if (!isfinite(d) || !isfinite(s) || !isfinite(c)) {
		if (!logged)
			log_line(
				"compass: the way's point is not a number (%f %f, us %f %f)\n",
				g_way_head[0], g_way_head[1], g_me[0], g_me[2]);
		logged = 1;
		return;
	}
	if (d < 1.0f)
		return;
	dx /= d;
	dz /= d;
	x = dx * c - dz * s;
	up = dx * s + dz * c;
	for (int k = 0; k < 2; ++k) {
		float r = k ? 3.0f : 2.0f, in = k ? 3.0f : 10.0f;
		float px = cx + x * (COMPASS_RX - in),
		      py = cy - up * (COMPASS_RY - in * 0.6f);

		ui_fill(px - r - 1, py - r - 1, px + r + 1, py + r + 1,
			0x000000FFu);
		ui_fill(px - r, py - r, px + r, py + r, WAY_COLOUR);
	}
}

/*
 * The weather after the time: its element's icon and its name, as the
 * game's (0x057). Elements' weathers come two a element, the second
 * stronger, in fire, water, earth, wind, ice, thunder, light, dark's
 * order; the icons are the days', in fire, earth, water, wind, ice,
 * thunder, light, dark's.
 */
static void weather_draw(float x, float y)
{
	static const char *const name[] = {
		"",	      "Sunshine",      "Clouds",  "Fog",
		"Hot Spell",  "Heat Wave",     "Rain",	  "Squall",
		"Dust Storm", "Sand Storm",    "Wind",	  "Gales",
		"Snow",	      "Blizzards",     "Thunder", "Thunderstorms",
		"Auroras",    "Stellar Glare", "Gloom",	  "Darkness",
	};
	static const char *const icon[8] = { "elfire", "elwater", "elearth",
					     "elwind", "elice",	  "elthunde",
					     "elholy", "eldark" };
	u16 w = g_zone.weather;

	if (!w || w >= ARRAY_SIZE(name))
		return;
	if (w >= 4) {
		ui_image(x, y + 1, x + 11, y + 12, icon[(w - 4) / 2], 0, 0, 16,
			 16);
		x += 13;
	}
	ui_print_small(x, y, name[w], UI_WHITE);
}

static void compass(void)
{
	static const char *const element[8] = { "elfire", "elearth", "elwater",
						"elwind", "elice",   "elthunde",
						"elholy", "eldark" };
	static const struct {
		float u, v, dx, dz;
		u32 rgba;
	} letter[4] = {
		{ 0, 0, 0, 1, 0xFF8080FFu },
		{ 16, 0, 1, 0, 0xC0C0C0FFu },
		{ 0, 16, -1, 0, 0xC0C0C0FFu },
		{ 16, 16, 0, -1, 0xC0C0C0FFu },
	};
	float y = UI_H - 17, cx = 4 + COMPASS_RX, cy = y - 2 - COMPASS_RY;
	float s = sinf(g_yaw), c = cosf(g_yaw);
	char square[16], line[32];
	u64 minutes;

	ui_image(cx - COMPASS_RX, cy - COMPASS_RY, cx, cy, "compass", 0, 0, 32,
		 32);
	ui_image(cx, cy - COMPASS_RY, cx + COMPASS_RX, cy, "compass", 32, 0, 0,
		 32);
	ui_image(cx - COMPASS_RX, cy, cx, cy + COMPASS_RY, "compass", 0, 32, 32,
		 0);
	ui_image(cx, cy, cx + COMPASS_RX, cy + COMPASS_RY, "compass", 32, 32, 0,
		 0);
	for (int k = 0; k < 4; ++k) {
		/* across the screen and up it, from where the camera looks */
		float x = letter[k].dx * c - letter[k].dz * s;
		float up = letter[k].dx * s + letter[k].dz * c;
		float px = cx + x * (COMPASS_RX - 9),
		      py = cy - up * (COMPASS_RY - 7);

		ui_image_tint(px - 6, py - 6, px + 6, py + 6, "news",
			      letter[k].u, letter[k].v, letter[k].u + 16,
			      letter[k].v + 16, letter[k].rgba);
	}
	radar(cx, cy, s, c);
	way_on_compass(cx, cy, s, c);
	ui_image(cx - 3, cy - 3, cx + 3, cy + 3, "marker", 48, 21, 54, 27);
	if (!g_zone.vana_ms)
		return;
	minutes = (u64)(vana_now() * 25.0 / 60.0);
	if (!our_square(square, sizeof(square)))
		square[0] = 0;
	snprintf(line, sizeof(line), "%02u:%02u %s",
		 (unsigned int)(minutes % 1440 / 60),
		 (unsigned int)(minutes % 60), square);
	ui_image(4, y + 1, 15, y + 12, element[minutes / 1440 % 8], 0, 0, 16,
		 16);
	ui_print_small(17, y, line, UI_WHITE);
	weather_draw(17 + ui_small_width(line) + 6, y);
}

/*
 * Our status effects' icons along the top of the right, from its edge in
 * the order the server lists them, as the game's, with no timers (it has none):
 * tools/status3ds.py's status_icons.bin, one grid of every effect's.
 * Where they end, for the casting bar under them.
 */
#define EFFECT_ICON 14.0f
#define EFFECTS_A_ROW 9 /* clear of the pinned entries at the left */
static C3D_Tex g_effect_tex;
static u32 g_effect_icon, g_effect_grid, g_neffect_icons;

static void load_effect_icons(const char *path)
{
	size_t size = 0;
	u8 *f = read_all(path, &size, 0);
	u32 h[7];

	if (!f || size < 36 || memcmp(f, "XS3C0001", 8))
		goto done;
	memcpy(h, f + 8, sizeof(h));
	if (36 + (size_t)h[6] > size ||
	    !C3D_TexInit(&g_effect_tex, h[4], h[5],
			 h[3] ? GPU_RGBA4 : GPU_RGB565))
		goto done;
	memcpy(g_effect_tex.data, f + 36,
	       h[6] < g_effect_tex.size ? h[6] : g_effect_tex.size);
	C3D_TexFlush(&g_effect_tex);
	C3D_TexSetFilter(&g_effect_tex, GPU_LINEAR, GPU_LINEAR);
	ui_texture("effects", &g_effect_tex, h[4], h[5]);
	g_neffect_icons = h[0];
	g_effect_icon = h[1];
	g_effect_grid = h[2];
done:
	free(f);
}

/* status effect e's icon, size square, its top left at x, y */
static void status_icon(u16 e, float x, float y, float size)
{
	float u, v;

	if (!g_effect_grid || !e || e >= g_neffect_icons)
		return;
	u = (float)(e % g_effect_grid * g_effect_icon);
	v = (float)(e / g_effect_grid * g_effect_icon);
	ui_image(x, y, x + size, y + size, "effects", u, v, u + g_effect_icon,
		 v + g_effect_icon);
}

/* effect e's icon at x, y, from the right; 0 when it has none */
static int effect_icon(u16 e, float x, float y)
{
	float u, v;

	/* 0x0FF none; 0, KO, is shown as being dead instead */
	if (!g_effect_grid || e == 0x0FF || !e || e >= g_neffect_icons)
		return 0;
	u = (float)(e % g_effect_grid * g_effect_icon);
	v = (float)(e / g_effect_grid * g_effect_icon);
	ui_image(x, y, x + EFFECT_ICON, y + EFFECT_ICON, "effects", u, v,
		 u + g_effect_icon, v + g_effect_icon);
	return 1;
}

/*
 * The seconds left on our effect e (0x063 kind 9), or -1 for no end.
 * used marks the ends taken, for two of one effect.
 */
static int effect_left(u16 e, u32 *used)
{
	u64 now = osGetTime();

	for (int j = 0; j < XI_EFFECTS; ++j) {
		if (g_zone.effect_icon[j] != e || *used & 1u << j)
			continue;
		*used |= 1u << j;
		if (!g_zone.effect_end[j])
			return -1;
		return g_zone.effect_end[j] > now ?
			       (int)((g_zone.effect_end[j] - now + 999) /
				     1000) :
			       0;
	}
	return -1;
}

/*
 * Our effects' icons, at the top right; the last minute of one counts
 * down over its foot, as an effect about to wear off
 */
static float effect_icons(void)
{
	float y = 4;
	int n = 0;
	u32 used = 0;

	for (int i = 0; i < XI_EFFECTS; ++i) {
		u16 e = g_zone.effects[i];
		float x = UI_TOP_W - 4 - EFFECT_ICON -
			  n % EFFECTS_A_ROW * (EFFECT_ICON + 1);
		float at = 4 + n / EFFECTS_A_ROW * (EFFECT_ICON + 1);
		int left;
		char s[4];

		if (!effect_icon(e, x, at))
			continue;
		y = at;
		left = effect_left(e, &used);
		if (left >= 0 && left < 60) {
			snprintf(s, sizeof(s), "%d", left);
			ui_print_small(x + EFFECT_ICON - ui_small_width(s),
				       y + EFFECT_ICON - 9, s, UI_WHITE);
		}
		++n;
	}
	return n ? y + EFFECT_ICON + 4 : 4;
}

/*
 * A party member's effects (0x076), when one is targeted: a row of their
 * icons over the target window, its right edge at right
 */
static void target_effects(float right, float y)
{
	const struct xi_member *p = NULL;
	int n = 0;

	if (g_target < 0 || g_target == g_zone.self_index ||
	    !in_party(g_target))
		return;
	for (int k = 0; k < g_zone.nmembers && !p; ++k)
		if (g_zone.member[k].id == g_zone.entity[g_target].id)
			p = &g_zone.member[k];
	for (int i = 0; p && i < XI_MEMBER_EFFECTS && n < EFFECTS_A_ROW; ++i)
		n += effect_icon(p->effects[i],
				 right - EFFECT_ICON - n * (EFFECT_ICON + 1),
				 y - EFFECT_ICON - 2);
}

/*
 * The game's "Casting Time": a window at the top of the right whose bar
 * fills over the spell's own casting time (spellinfo.bin), from our
 * start (0x028 category 8) till it is cast or stopped (cast_begun())
 */
#define CAST_X (UI_TOP_W - 4 - 120)

static void cast_bar(float y)
{
	u32 gone = (u32)(osGetTime() - g_cast_from);
	int pct;
	char v[8];

	if (!g_cast_from || !g_cast_ms)
		return;
	if (gone > g_cast_ms + 500) {
		g_cast_from = 0;
		return;
	}
	pct = gone >= g_cast_ms ? 100 : (int)(gone * 100 / g_cast_ms);
	ui_fill(CAST_X + 2, y + 2, CAST_X + 120 - 2, y + 30 - 2, HUD_SHADE);
	ui_frame(CAST_X, y, 120, 30, 1.0f, 0);
	ui_print_small(CAST_X + 6, y + 3, "Casting Time", UI_WHITE);
	snprintf(v, sizeof(v), "%d%%", pct);
	ui_print_small(CAST_X + 120 - 6 - ui_small_width(v), y + 3, v,
		       UI_WHITE);
	gauge(CAST_X + 6, y + 19, 120 - 12, 4, pct, 100, 0xE8C060FFu);
}

/*
 * The alliance's other two parties on the top screen as cards. The first
 * is a column on the left under the pins. The second goes under it when
 * the two have 9 or fewer, else on the right under our status icons and
 * over the target window, its cards with no room there under the first. The
 * right keeps the icons' first row, and starts level with the left
 * under pins. A card is a member's name with HP and MP bars, lit when
 * targeted and dimmed out of sight. The hotbars are drawn after, over
 * them while held.
 */
#define AC_W 74
#define AC_H 15
/* under the status icons' first row */
#define AC_RIGHT_TOP (4 + EFFECT_ICON + 4)

/* two parties of this many in all are both on the left */
#define AC_LEFT_MOST 9
/* the left column's floor: over the compass */
#define AC_LEFT_BOTTOM (UI_H - 17 - 2 - 2 * COMPASS_RY - 6)

/*
 * Up to count of a party's cards, from its member first, down from y:
 * how many were drawn
 */
static int alliance_column(int party, int first, int count, float x, float y)
{
	int k = 0, drawn = 0;

	for (int i = 0; i < g_zone.nmembers && drawn < count; ++i) {
		const struct xi_member *p = &g_zone.member[i];
		int at = member_at(p);
		int lit = at >= 0 && at == g_target;
		char name[20];

		if (p->party != party || k++ < first)
			continue;
		++drawn;
		ui_fill(x, y, x + AC_W, y + AC_H, lit ? LIT : CARD_SHADE);
		snprintf(name, sizeof(name), "%s", p->name);
		fit_small(name, sizeof(name), AC_W - 6);
		ui_print_small(x + 3, y, name,
			       lit    ? UI_GOLD :
			       at < 0 ? UI_GREY :
					ALLIANCE_COLOUR);
		gauge(x + 3, y + AC_H - 4, 44, 2, p->hpp, 100, HP_COLOUR);
		gauge(x + 50, y + AC_H - 4, AC_W - 53, 2, p->mpp, 100,
		      MP_COLOUR);
		y += AC_H + 1;
	}
	return drawn;
}

/* how many cards fit from top to bottom */
static int cards_fit(float top, float bottom)
{
	return top < bottom ? (int)((bottom - top + 1) / (AC_H + 1)) : 0;
}

static void alliance_cards(float icons_end)
{
	int ours = our_party(), count[3] = { 0 }, party[2], n = 0, right, left;
	float bottom = HUD_Y - TARGET_H - EFFECT_ICON - 8, under;
	float left_top = g_pins_end > 4.0f ? fmaxf(g_pins_end, AC_RIGHT_TOP) :
					     4.0f;
	float right_top = fmaxf(fmaxf(icons_end, AC_RIGHT_TOP), left_top);

	for (int i = 0; i < g_zone.nmembers; ++i)
		if (g_zone.member[i].party < 3)
			++count[g_zone.member[i].party];
	for (int k = 0; k < 3 && n < 2; ++k)
		if (k != ours && count[k])
			party[n++] = k;
	if (!n)
		return;
	alliance_column(party[0], 0, count[party[0]], 4, left_top);
	if (n < 2)
		return;
	/*
	 * under the first party when the two have AC_LEFT_MOST or fewer;
	 * else on the right, what has no room there under the first;
	 * beside the first only when neither has room
	 */
	under = left_top + count[party[0]] * (AC_H + 1) + 4;
	right = cards_fit(right_top, bottom);
	left = cards_fit(under, AC_LEFT_BOTTOM);
	if (count[party[0]] + count[party[1]] <= AC_LEFT_MOST &&
	    count[party[1]] <= left) {
		alliance_column(party[1], 0, left, 4, under);
	} else if (count[party[1]] <= right + left) {
		alliance_column(party[1], 0, right, UI_TOP_W - 4 - AC_W,
				right_top);
		alliance_column(party[1], right, left, 4, under);
	} else {
		alliance_column(party[1], 0, count[party[1]], 4 + AC_W + 3,
				left_top);
	}
}

static void hud(void)
{
	const struct xi_stats *s = &g_zone.stats;
	float x = HUD_X, y = HUD_Y, w, icons_end;
	char name[24], v[24];

	ui_screen(UI_TOP);
	ui_clear();
	fade_draw();
	tag_cursors();
	chr_pins_draw();
	/* an event's item (0x93) shows over its talk */
	if (talk_window()) {
		item_window((u16)ev_item(), 4);
		ui_screen(UI_BOTTOM);
		return;
	}
	if (trade_window(UI_H - TALK_H - 4) ||
	    synth_window(UI_H - TALK_H - 4) ||
	    item_window(detail_item(), UI_H - TALK_H - 4) ||
	    spell_window(detail_spell(), UI_H - TALK_H - 4) ||
	    ability_window(detail_ability(), UI_H - TALK_H - 4) ||
	    merit_window(merit_at(), UI_H - TALK_H - 4) ||
	    jp_window(jp_at(), UI_H - TALK_H - 4)) {
		ui_screen(UI_BOTTOM);
		return;
	}
	compass();
	icons_end = effect_icons();
	alliance_cards(icons_end);
	cast_bar(icons_end);
	crossbar();
	rbar();
	fish_draw();
	field_timer();
	field_extra();
	track_draw();
	if (g_st_open)
		subtarget_draw();
	hud_window(x, y, HUD_H, 0);
	pet_window(x - HUD_W - 3, y);
	snprintf(v, sizeof(v), "%ld", our_hp());
	ui_print_small(x + 35 - ui_small_width(v), y + 4, v, UI_WHITE);
	gauge(x + 5, y + 17, 30, 3, our_hp(), s->hp_max, HP_COLOUR);
	if (s->mp_max) {
		snprintf(v, sizeof(v), "%lu", (unsigned long)g_zone.mp);
		ui_print_small(x + 61 - ui_small_width(v), y + 4, v, UI_WHITE);
	}
	gauge(x + 39, y + 17, 22, 3, (long)g_zone.mp, s->mp_max, MP_COLOUR);
	snprintf(v, sizeof(v), "%lu", (unsigned long)g_zone.tp);
	ui_print_small(x + 91 - ui_small_width(v), y + 4, v,
		       g_zone.tp >= 1000 ? TP_COLOUR : UI_WHITE);
	gauge(x + 65, y + 17, 26, 3, (long)g_zone.tp, TP_MOST, TP_COLOUR);

	if (g_target >= 0) {
		const struct xi_entity *t = &g_zone.entity[g_target];

		y -= TARGET_H + 3;
		hud_window(x, y, TARGET_H, g_engaged);
		target_effects(x + 96, y);
		/* the Mog House door has no HP to show */
		v[0] = 0;
		if (g_target != MH_DOOR)
			snprintf(v, sizeof(v), "%u%%", t->hpp);
		w = ui_small_width(v);
		ui_print_small(x + 91 - w, y + 3, v, UI_WHITE);
		snprintf(name, sizeof(name), "%s", shown_name(t));
		fit_small(name, sizeof(name), 82 - w);
		ui_print_small(x + 5, y + 3, name, name_colour(g_target));
		if (g_target != MH_DOOR)
			gauge(x + 5, y + 16, 86, 3, t->hpp, 100, HP_COLOUR);
	}
	ui_screen(UI_BOTTOM);
}

/*
 * The title screen: the profiles (session.h), each a server and a
 * sign-in. A signs in with a profile and opens its menu: the account's
 * characters, making one, and deleting one. On the characters A enters,
 * Y makes the character the profile's own. On the profiles Y types a
 * profile's versions in, X twice forgets one. It ends signed in (1),
 * offline (0), or with START to quit (-1).
 */
enum {
	TITLE_PROFILES,
	TITLE_CHARS,
	TITLE_MENU,
	TITLE_CREATE,
	TITLE_XCHARS, /* a character, for its squad */
	TITLE_SQUAD,
	TITLE_MATE,
	TITLE_MATE_NEW,
	TITLE_HARDCORE,
	TITLE_VISIT,
};
static int g_title_page, g_title_at, g_title_top;
/*
 * XI: Forever Offline's theme, the music the sign-in pages play once its
 * service answers: tools/setup_3ds.py --theme puts it in the data set
 */
#define XIFO_THEME 900
/* ui.pak's image of the game's logo (tools/ui3ds.py) */
#define TITLE_LOGO "xilogo"
static int g_forget = -1; /* the profile X asked to forget, once more */
static char g_title_said[300];
static int g_title_good; /* what was said is good news, not a failure */
static int g_title_deleting; /* the characters page deletes on A */
static int g_title_doomed = -1; /* the character A asked to delete, again */

/* the last three only on XI: Forever Offline (g_xifo) */
static const char *const g_title_menu[] = {
	"Characters", "Create character",   "Delete a character",
	"Squad",      "Hardcore character", "Visit a world",
};

/* the character being made, as the game first offers it */
static struct xi_new_character g_new = { .race = 1,
					 .size = 1,
					 .job = 1,
					 .nation = 1 };

enum { NEW_NAME, NEW_RACE, NEW_FACE, NEW_SIZE, NEW_JOB, NEW_NATION, NEW_GO };

static const char *const g_new_race[] = {
	"Hume male",	 "Hume female",	    "Elvaan male", "Elvaan female",
	"Tarutaru male", "Tarutaru female", "Mithra",	   "Galka",
};
static const char *const g_new_size[] = { "Small", "Medium", "Large" };
static const char *const g_new_job[] = {
	"Warrior", "Monk", "White Mage", "Black Mage", "Red Mage", "Thief",
};
static const char *const g_new_nation[] = { "San d'Oria", "Bastok",
					    "Windurst" };

static void new_row(int k, struct row *r)
{
	static const char *const what[] = { "Name", "Race", "Face",
					    "Size", "Job",  "Nation" };

	if (k == NEW_GO) {
		snprintf(r->left, sizeof(r->left), "Create this character");
		r->colour = UI_GOLD;
		return;
	}
	snprintf(r->left, sizeof(r->left), "%s", what[k]);
	switch (k) {
	case NEW_NAME:
		snprintf(r->right, sizeof(r->right), "%s",
			 g_new.name[0] ? g_new.name : "(A: type it)");
		break;
	case NEW_RACE:
		snprintf(r->right, sizeof(r->right), "%s",
			 g_new_race[g_new.race - 1]);
		break;
	case NEW_FACE:
		snprintf(r->right, sizeof(r->right), "%d%c", g_new.face + 1,
			 'A' + g_new.hair);
		break;
	case NEW_SIZE:
		snprintf(r->right, sizeof(r->right), "%s",
			 g_new_size[g_new.size]);
		break;
	case NEW_JOB:
		snprintf(r->right, sizeof(r->right), "%s",
			 g_new_job[g_new.job - 1]);
		break;
	default:
		snprintf(r->right, sizeof(r->right), "%s",
			 g_new_nation[g_new.nation]);
		break;
	}
}

/* Left and Right on the creation page: the row's choice, wrapping */
static void new_change(int k, int step)
{
	int face = g_new.face * 2 + g_new.hair;

	switch (k) {
	case NEW_RACE:
		g_new.race = (u8)((g_new.race - 1 + 8 + step) % 8 + 1);
		break;
	case NEW_FACE:
		face = (face + 16 + step) % 16;
		g_new.face = (u8)(face / 2);
		g_new.hair = (u8)(face % 2);
		break;
	case NEW_SIZE:
		g_new.size = (u8)((g_new.size + 3 + step) % 3);
		break;
	case NEW_JOB:
		g_new.job = (u8)((g_new.job - 1 + 6 + step) % 6 + 1);
		break;
	case NEW_NATION:
		g_new.nation = (u8)((g_new.nation + 3 + step) % 3);
		break;
	default:
		break;
	}
}

/*
 * A name typed over out, as the game takes it: 3 to 15 letters, the
 * first capital and the rest small. 0, with a reason said, when it is not.
 */
static int type_name(char *out, size_t size)
{
	char name[16];
	size_t n;

	snprintf(name, sizeof(name), "%s", out);
	if (!type_text("Name: 3 to 15 letters", name, sizeof(name)))
		return 0;
	n = strlen(name);
	for (size_t i = 0; i < n; ++i)
		if (!isalpha((unsigned char)name[i])) {
			snprintf(g_title_said, sizeof(g_title_said),
				 "A name is letters only.");
			return 0;
		}
	if (n < 3) {
		snprintf(g_title_said, sizeof(g_title_said),
			 "A name is 3 to 15 letters.");
		return 0;
	}
	for (size_t i = 0; i < n; ++i)
		name[i] = (char)(i ? tolower((unsigned char)name[i]) :
				     toupper((unsigned char)name[i]));
	snprintf(out, size, "%s", name);
	return 1;
}

/*
 * XI: Forever Offline's pages at sign-in, when the profile's server runs
 * its service (xifo.h): a character's squad, and Hardcore characters.
 * The service does the work with the kit launcher's own rules and words,
 * and refuses squad changes while the character plays.
 */
static char g_xreply[4096];

struct xchar {
	int id, mode, pending;
	char name[16];
};
static struct xchar g_xchars[16];
static int g_nxchars, g_xchar;

static struct mate g_mates[MATES], g_mate;
static int g_nmates, g_mates_most, g_mate_level_top, g_squad_online;
static u32 g_jobs_open; /* a bit for each job the character's mates may take */
static int g_mate_doomed = -1; /* the row A asked to do for good, again */

static const char *const g_hc_modes[] = { "", "Iron", "Steel", "Silver",
					  "Randomized" };

enum {
	MATE_MJOB,
	MATE_SJOB,
	MATE_ROLE,
	MATE_MODE,
	MATE_SAVE,
	MATE_RACE,
	MATE_FACE,
	MATE_LOOK,
	MATE_RENAME,
	MATE_DELETE,
	MATE_ROWS
};
enum { NM_NAME, NM_JOB, NM_LEVEL, NM_GO, NM_ROWS };
static char g_nm_name[16];
static int g_nm_job = 1, g_nm_level = 1;

enum { HC_MODE, HC_NAME, HC_PERMA, HC_GO, HC_LIST };
struct hc_char {
	char name[16], mode[12], job[4], survived[16];
	int level, dead;
};
static struct hc_char g_hcs[16];
static int g_nhcs, g_hc_mode = 1, g_hc_perma, g_hc_doomed;
static char g_hc_name[16];

/*
 * The account's visits to friends' worlds (the launcher's co-op), the
 * friends' worlds the kit keeps, and the open worlds (The Hub first), by
 * name: their codes stay on the PC
 */
struct visit {
	int id, arrived, take_back;
	char name[16], world[32], address[128], login[32], password[40];
	char pin[64]; /* the host's key, for xi_tls_pin */
};
static struct visit g_visits[8];
static int g_nvisits, g_nfriends, g_nworlds;
static char g_friends[8][32];
static struct {
	char name[32], state[32];
	int up;
} g_worlds[8];
static char g_vi_code[256]; /* an invite typed or scanned */
/* the world picked: friends', then open worlds, then vi_code_at(): the code */
static int g_vi_from;

static int vi_code_at(void)
{
	return g_nfriends + g_nworlds;
}
static int g_vi_char; /* which of g_xchars travels */
static int g_visit_doomed = -1; /* the visit Y asked to take back */
static int g_visit_force = -1; /* the visit to bring home without things */
enum { VI_FROM, VI_CHAR, VI_GO, VI_ROWS };

static void visit_row(int k, struct row *r)
{
	const struct visit *v = &g_visits[k];

	if (k < g_nvisits) {
		snprintf(r->left, sizeof(r->left), "%s in %s", v->name,
			 v->world);
		snprintf(r->right, sizeof(r->right), "%s",
			 k == g_visit_doomed ? "Y again: take back" :
			 v->arrived	     ? "Away" :
					       "Not there yet");
		r->colour = k == g_visit_doomed ? BAD_COLOUR : UI_GOLD;
		return;
	}
	switch (k - g_nvisits) {
	case VI_FROM:
		snprintf(r->left, sizeof(r->left), "World");
		if (g_vi_from >= g_nfriends && g_vi_from < vi_code_at())
			snprintf(r->right, sizeof(r->right), "%.14s, %.15s",
				 g_worlds[g_vi_from - g_nfriends].name,
				 g_worlds[g_vi_from - g_nfriends].state);
		else
			snprintf(r->right, sizeof(r->right), "%.31s",
				 g_vi_from < g_nfriends ? g_friends[g_vi_from] :
				 g_vi_code[0]		? g_vi_code :
							  "A: type  Y: scan");
		break;
	case VI_CHAR:
		snprintf(r->left, sizeof(r->left), "Character");
		snprintf(r->right, sizeof(r->right), "%s",
			 g_nxchars ? g_xchars[g_vi_char].name : "None");
		break;
	default:
		snprintf(r->left, sizeof(r->left), "Travel");
		r->colour = UI_GOLD;
		break;
	}
}

static void mate_row(int k, struct row *r)
{
	static const char *const what[] = {
		"Main job", "Support job", "Role", "Mode", "", "Race", "Face",
	};
	const struct mate *m = &g_mate;

	if (k < MATE_SAVE || k == MATE_RACE || k == MATE_FACE)
		snprintf(r->left, sizeof(r->left), "%s", what[k]);
	switch (k) {
	case MATE_MJOB:
		snprintf(r->right, sizeof(r->right), "%s",
			 job_name((u8)m->mjob));
		break;
	case MATE_SJOB:
		snprintf(r->right, sizeof(r->right), "%s",
			 m->sjob ? job_name((u8)m->sjob) : "None");
		break;
	case MATE_ROLE:
		snprintf(r->right, sizeof(r->right), "%s", g_roles[m->role]);
		break;
	case MATE_MODE:
		snprintf(r->right, sizeof(r->right), "%s", g_modes[m->mode]);
		break;
	case MATE_SAVE:
		snprintf(r->left, sizeof(r->left), "Save jobs, role and mode");
		r->colour = UI_GOLD;
		break;
	case MATE_RACE:
		snprintf(r->right, sizeof(r->right), "%s",
			 g_new_race[m->race - 1]);
		r->colour = m->fixed ? UI_GREY : UI_WHITE;
		break;
	case MATE_FACE:
		snprintf(r->right, sizeof(r->right), "%d%c", m->face / 2 + 1,
			 'A' + m->face % 2);
		r->colour = m->fixed ? UI_GREY : UI_WHITE;
		break;
	case MATE_LOOK:
		snprintf(r->left, sizeof(r->left), "%s",
			 m->fixed ? "The look is set for good" :
			 g_mate_doomed == MATE_LOOK ?
				    "A again: set it for good" :
				    "Set this look for good");
		r->colour = m->fixed		       ? UI_GREY :
			    g_mate_doomed == MATE_LOOK ? BAD_COLOUR :
							 UI_WHITE;
		break;
	case MATE_RENAME:
		snprintf(r->left, sizeof(r->left), "Rename");
		snprintf(r->right, sizeof(r->right), "%s", m->name);
		break;
	default:
		snprintf(r->left, sizeof(r->left), "%s",
			 g_mate_doomed == MATE_DELETE ? "A again: delete" :
							"Delete this mate");
		r->colour = BAD_COLOUR;
		break;
	}
}

static void squad_row(int k, struct row *r)
{
	const struct mate *m = &g_mates[k];

	if (k == g_nmates) {
		snprintf(r->left, sizeof(r->left), "New squad mate");
		r->colour = UI_GREY;
		return;
	}
	snprintf(r->left, sizeof(r->left), "%s", m->name);
	if (m->sub)
		snprintf(r->right, sizeof(r->right), "%s%d/%s%d",
			 job_name((u8)m->mjob), m->level, job_name((u8)m->sub),
			 m->sub_level);
	else
		snprintf(r->right, sizeof(r->right), "%s%d",
			 job_name((u8)m->mjob), m->level);
}

static void new_mate_row(int k, struct row *r)
{
	static const char *const what[] = { "Name", "Job", "Level" };

	if (k == NM_GO) {
		snprintf(r->left, sizeof(r->left), "Make this squad mate");
		r->colour = UI_GOLD;
		return;
	}
	snprintf(r->left, sizeof(r->left), "%s", what[k]);
	if (k == NM_NAME)
		snprintf(r->right, sizeof(r->right), "%s",
			 g_nm_name[0] ? g_nm_name : "(A: type it)");
	else if (k == NM_JOB)
		snprintf(r->right, sizeof(r->right), "%s",
			 job_name((u8)g_nm_job));
	else
		snprintf(r->right, sizeof(r->right), "%d", g_nm_level);
}

static void hardcore_row(int k, struct row *r)
{
	const struct hc_char *c = &g_hcs[k - HC_LIST];

	switch (k) {
	case HC_MODE:
		snprintf(r->left, sizeof(r->left), "Mode");
		snprintf(r->right, sizeof(r->right), "%s",
			 g_hc_modes[g_hc_mode]);
		return;
	case HC_NAME:
		snprintf(r->left, sizeof(r->left), "Name");
		snprintf(r->right, sizeof(r->right), "%s",
			 g_hc_name[0] ? g_hc_name : "(A: type it)");
		return;
	case HC_PERMA:
		snprintf(r->left, sizeof(r->left), "Falls for good");
		snprintf(r->right, sizeof(r->right), "%s",
			 g_hc_mode == 3 ? "Yes" :
			 g_hc_mode != 4 ? "No" :
			 g_hc_perma	? "Yes" :
					  "No");
		r->colour = g_hc_mode == 4 ? UI_WHITE : UI_GREY;
		return;
	case HC_GO:
		snprintf(r->left, sizeof(r->left), "%s",
			 g_hc_doomed ? "A again: begin" : "Begin");
		r->colour = g_hc_doomed ? BAD_COLOUR : UI_GOLD;
		return;
	default:
		break;
	}
	snprintf(r->left, sizeof(r->left), "%s %s", c->name, c->mode);
	if (c->dead)
		snprintf(r->right, sizeof(r->right), "fell after %s",
			 c->survived);
	else
		snprintf(r->right, sizeof(r->right), "%s%d %s", c->job,
			 c->level, c->survived);
	r->colour = c->dead ? UI_GREY : UI_WHITE;
}
