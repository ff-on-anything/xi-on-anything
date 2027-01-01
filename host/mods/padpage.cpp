/*
 * The on-screen controller's setup screen: the touch menus or the
 * controller, which of its buttons show, and its shortcuts. It opens over
 * either of the two, so it is not one of the touch mod's parts
 * (registry.c). The settings are padset.c's, and host/touch.c draws the
 * controller itself.
 */
#include <stdio.h>
#include <string.h>

#include <SDL3/SDL.h>

#include "imgui.h"

extern "C" {
#include "../modern.h"
}
#include "../svc/mods.h"
#include "../touch.h"
#include "menulist.hpp"
#include "mods.h"
#include "padset.h"
#include "ui.hpp"

namespace
{

enum {
	SIDE_BUTTONS, /* the shortcuts follow it */
	SIDES = 1 + PAD_CUTS,
	MAX_ROWS = 32,
};

enum Act {
	A_NONE,
	A_STYLE,
	A_ARRANGE,
	A_MAPPING,
	A_BUTTON, /* arg: the PadKey */
	A_CUT_ON,
	A_CUT_KEY, /* arg: the shortcut's slot */
	A_CUT_CLEAR,
	A_PICK, /* arg: the PadKey for the slot */
};

const char *const STYLES[] = { "Controller", "Touch" };

/* The buttons that can be turned off, in the list's order. */
const struct {
	int key;
	const char *help;
} BUTTONS[] = {
	{ PAD_L1, "" },
	{ PAD_L2, "" },
	{ PAD_L3, "The left stick pressed in." },
	{ PAD_R1, "" },
	{ PAD_R2, "" },
	{ PAD_R3, "The right stick pressed in." },
	{ PAD_SELECT, "" },
	{ PAD_START, "" },
	{ PAD_TRIANGLE, "" },
	{ PAD_CIRCLE, "" },
	{ PAD_CROSS, "" },
	{ PAD_SQUARE, "" },
	{ PAD_DPAD, "All four directions." },
	{ PAD_TARGET, "The key that targets what is nearest." },
};

const char *const SLOTS[PAD_CUT_KEYS] = { "First button", "Second button",
					  "Third button" };

struct {
	bool want, open;
	int side;
	int slot; /* the shortcut's slot being picked, or -1 */
	struct padset set;
	MenuList list;
	MenuRow rows[MAX_ROWS];
	struct {
		int act, arg;
	} acts[MAX_ROWS];
	int nrows;
	char label[PAD_CUTS][24];
	int held; /* the pointer on the sheet, or -1 */
	ImVec2 a, b;
} S;

int cut(void)
{
	return S.side - 1;
}

MenuRow *add(int act, int arg, int end, const char *label, const char *help)
{
	MenuRow *r = &S.rows[S.nrows];

	*r = MenuRow{};
	r->label = label;
	r->help = help;
	r->end = end;
	S.acts[S.nrows].act = act;
	S.acts[S.nrows++].arg = arg;
	return r;
}

bool touch_on(void)
{
	int i = mods_find("touch");

	return i >= 0 && mods_wanted(i);
}

void rows_buttons(void)
{
	MenuRow *r;

	if (mods_find("touch") >= 0) {
		r = add(A_STYLE, 0, MENU_END_SEGMENTS, "Interface",
			"The controller with the game's own menus, or the "
			"touch menus.");
		r->segs = STYLES;
		r->nsegs = 2;
		r->value = touch_on();
	}
	add(A_ARRANGE, 0, MENU_END_NAV, "Move the controls",
	    "Drag them where you want them, then press Done.");
	if (!touch_on())
		add(A_MAPPING, 0, MENU_END_NAV, "Button mapping",
		    "What each button does in the game: Config > Gamepad.");
	add(A_NONE, 0, MENU_END_HEAD, "Buttons on screen", "");
	for (const auto &b : BUTTONS) {
		r = add(A_BUTTON, b.key, MENU_END_SWITCH, padset_name(b.key),
			b.help);
		r->value = !(S.set.off >> b.key & 1);
	}
}

void rows_cut(int i)
{
	MenuRow *r;

	r = add(A_CUT_ON, 0, MENU_END_SWITCH, "Show on screen",
		"It appears once it has a button to press.");
	r->value = S.set.cut[i].on;
	for (int k = 0; k < PAD_CUT_KEYS; ++k) {
		r = add(A_CUT_KEY, k, MENU_END_STEP, SLOTS[k],
			k ? "" : "Tap the row for the whole list.");
		r->tag = padset_name(S.set.cut[i].key[k]);
	}
	r = add(A_CUT_CLEAR, 0, MENU_END_TAG, "Clear this shortcut", "");
	r->tag = "Clear";
	r->grey = !S.label[i][0];
}

void rows_pick(int i)
{
	for (int k = 0; k < PAD_KEYS; ++k) {
		MenuRow *r = add(A_PICK, k, MENU_END_TAG, padset_name(k), "");

		r->tag = S.set.cut[i].key[S.slot] == k ? "Chosen" : "";
	}
}

void build(void)
{
	padset_get(&S.set);
	S.nrows = 0;
	for (int i = 0; i < PAD_CUTS; ++i)
		padset_label(&S.set, i, S.label[i], sizeof(S.label[i]));
	if (S.side == SIDE_BUTTONS)
		rows_buttons();
	else if (S.slot >= 0)
		rows_pick(cut());
	else
		rows_cut(cut());
}

void close_page(void)
{
	S.open = false;
	S.held = -1;
	mods_solo(&MOD_PADPAGE, 0);
	mods_sheet_release(&MOD_PADPAGE);
	mods_set_hits(&MOD_PADPAGE, NULL, 0);
}

void show_side(int i)
{
	S.side = i;
	S.slot = -1;
	menu_list_rows_top(&S.list);
}

void tap_row(int i, int part)
{
	struct padset s = S.set;
	const int arg = S.acts[i].arg, c = cut();

	switch (S.acts[i].act) {
	case A_STYLE:
		if (part >= 0)
			mods_want(mods_find("touch"), part);
		return;
	case A_ARRANGE:
		close_page();
		touch_arrange();
		return;
	case A_MAPPING:
		close_page();
		modern_open_gamepad();
		return;
	case A_BUTTON:
		s.off ^= 1u << arg;
		break;
	case A_CUT_ON:
		s.cut[c].on = !s.cut[c].on;
		break;
	case A_CUT_KEY:
		if (part < 0) {
			S.slot = arg;
			menu_list_rows_top(&S.list);
			return;
		}
		s.cut[c].key[arg] = (uint8_t)((s.cut[c].key[arg] + PAD_KEYS +
					       (part ? 1 : -1)) %
					      PAD_KEYS);
		break;
	case A_CUT_CLEAR:
		memset(s.cut[c].key, 0, sizeof(s.cut[c].key));
		break;
	case A_PICK:
		s.cut[c].key[S.slot] = (uint8_t)arg;
		S.slot = -1;
		menu_list_rows_top(&S.list);
		break;
	default:
		return;
	}
	padset_put(&s);
}

void on(int o)
{
	if (!o && S.open)
		close_page();
}

void frame(void)
{
	if (S.want) {
		S.want = false;
		S.open = true;
		S.held = -1;
		S.side = SIDE_BUTTONS;
		S.slot = -1;
		menu_list_reset(&S.list);
		mods_sheet_claim(&MOD_PADPAGE);
		mods_solo(&MOD_PADPAGE, 1);
	}
	/* Escape, or another sheet, took it */
	if (S.open && !mods_sheet_held(&MOD_PADPAGE))
		close_page();
	if (S.open)
		build();
}

void draw(float w, float h)
{
	static const char *side[SIDES], *tags[SIDES];
	static const char *const CUTS[PAD_CUTS] = {
		"Shortcut 1", "Shortcut 2", "Shortcut 3",
		"Shortcut 4", "Shortcut 5", "Shortcut 6",
	};
	ImDrawList *dl = ImGui::GetForegroundDrawList();
	struct mod_rect all = { 0, 0, w, h };
	float pt = mod_points(w), cw, ch;
	char crumb[80];
	MenuListView v = {};

	if (!S.open)
		return;
	cw = SDL_min(w - 24 * pt, 900 * pt);
	ch = SDL_min(h - 16 * pt, 560 * pt);
	S.a = ImVec2((w - cw) / 2, (h - ch) / 2);
	S.b = ImVec2(S.a.x + cw, S.a.y + ch);
	dl->AddRectFilled(ImVec2(0, 0), ImVec2(w, h), MOD_SCRIM);
	mod_window(dl, ImVec2(S.a.x - 12 * pt, S.a.y - 8 * pt),
		   ImVec2(S.b.x + 12 * pt, S.b.y + 8 * pt), nullptr,
		   MOD_WIN_DENSE);

	side[SIDE_BUTTONS] = "Buttons";
	tags[SIDE_BUTTONS] = "";
	for (int i = 0; i < PAD_CUTS; ++i) {
		side[1 + i] = CUTS[i];
		tags[1 + i] = S.label[i];
	}
	v.title = side[S.side];
	v.side_title = "Controls";
	v.side = side;
	v.side_tags = tags;
	v.nside = SIDES;
	v.side_lit = S.side;
	v.rows = S.rows;
	v.nrows = S.nrows;
	v.count = "";
	if (S.slot >= 0) {
		snprintf(crumb, sizeof(crumb), "Controls / %s / %s", v.title,
			 SLOTS[S.slot]);
		v.title = SLOTS[S.slot];
	} else {
		snprintf(crumb, sizeof(crumb), "Controls / %s", v.title);
		if (S.side != SIDE_BUTTONS)
			v.note = "One key that presses its buttons in order "
				 "and holds them while you hold it.";
	}
	v.crumb = crumb;
	menu_list_draw(&S.list, dl, S.a, S.b, pt, &v);
	mods_set_hits(&MOD_PADPAGE, &all, 1);
}

void pointer(int id, int phase, float x, float y)
{
	int i = -1, t;

	if (!S.open)
		return;
	if (phase == MOD_DOWN) {
		if (S.held >= 0)
			return;
		if (x < S.a.x || x >= S.b.x || y < S.a.y || y >= S.b.y) {
			close_page();
			return;
		}
		S.held = id;
	}
	if (id != S.held)
		return;
	t = menu_list_pointer(&S.list, id, phase, x, y, &i);
	if (phase == MOD_UP || phase == MOD_CANCEL)
		S.held = -1;
	switch (t) {
	case MENU_TAP_BACK:
		if (S.slot >= 0) {
			S.slot = -1;
			menu_list_rows_top(&S.list);
		} else {
			close_page();
		}
		break;
	case MENU_TAP_CLOSE:
		close_page();
		break;
	case MENU_TAP_SIDE:
		if (i >= 0 && i < SIDES)
			show_side(i);
		break;
	case MENU_TAP_ROW:
		if (i >= 0 && i < S.nrows)
			tap_row(i, S.list.part);
		break;
	default:
		break;
	}
	if (S.open)
		build();
}

} // namespace

extern "C" void padpage_show(void)
{
	S.want = true;
}

extern "C" int padpage_up(void)
{
	return S.open;
}

extern "C" const struct mod MOD_PADPAGE = {
	"controls", "On-screen controller", "", 0, on, frame, draw, pointer,
	NULL,
};
