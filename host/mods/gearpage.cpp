/* The gear rules' sheet, the rules and one rule. See gearpage.h. */
#include <stdio.h>
#include <string.h>

#include <SDL3/SDL.h>

#include "gearpage.h"
#include "gearstate.h"
#include "gearui.hpp"
#include "lineedit.h"
#include "mods.h"
#include "../svc/game.h"
#include "../svc/res.h"

namespace gearui
{

Ui U;

namespace
{

enum {
	READ_WAIT = 10, /* frames between two looks at the game */
	SET_BYTES = 40, /* of game text the input line takes for a name */
};
const float MSG_TIME = 4; /* seconds */
/* points */
const float SIDE = 58, TOP = 14, MAX_W = 900, MAX_H = 560, HEAD_H = 44,
	    ROW_H = 52, COND_H = 54, TAB_W = 72;

const char *const TABS[] = { "Rules", "Sets", "Modes", "Try it" };
enum { NTABS = SDL_arraysize(TABS) };
const char *const RULE_KEYS[] = { "Delete", "Earlier", "Later", "Done" };
enum { DELETE, EARLIER, LATER, DONE };

bool g_on;

double now_s(void)
{
	return (double)SDL_GetTicksNS() / 1e9;
}

const char *job_abbr(void)
{
	const ResJob *j = res_job((uint32_t)gear_profile_job());
	int l = xi_game_language() == 0 ? 1 : 0;

	return j && j->abbr[l] ? j->abbr[l] : "";
}

void close_sheet(void)
{
	type_end();
	U.open = false;
}

void start_over(void)
{
	type_end();
	U.serial = gear_profile_serial();
	U.screen = RULES;
	U.moment = SDL_max(gear_state_base(), (int)GEAR_IDLE);
	U.rule = U.set = 0;
	U.slot = 0;
	U.sure = 0;
	U.from_rule = U.from_try = false;
	U.msg[0] = 0;
	U.wait = 0;
	menu_list_reset(&U.list);
}

/* --- what the keys do ----------------------------------------------------- */

/* A new rule gets its own bare set, so it changes nothing until filled. */
int set_for_moment(struct gear_profile *p)
{
	const char *name = gear_moment_name(U.moment);
	int i = gear_set_find(p, name);

	if (i < 0)
		i = gear_set_add(p, name);
	return i < 0 ? 0 : i;
}

void add_rule(struct gear_profile *p)
{
	int i = gear_rule_add(p, (uint16_t)(1u << U.moment), set_for_moment(p));

	if (i < 0) {
		say("This job has as many rules as it can hold.");
		return;
	}
	U.rule = i;
	save();
	go(RULE);
}

/* From a rule to where it was opened. */
void leave_rule(void)
{
	bool from_try = U.from_try;

	U.from_try = false;
	if (from_try)
		try_return();
	else
		go(RULES);
}

void delete_rule(struct gear_profile *p)
{
	int set = p->rule[U.rule].set;

	gear_rule_delete(p, U.rule);
	/* the bare set that came with it goes too */
	if (!set_size(&p->set[set]) && gear_set_delete(p, set) == 0)
		gear_try_on(-1);
	save();
	leave_rule();
}

/* The moment that a rule's place is shown in. */
int place_moment(const struct gear_rule *r)
{
	int m = 0;

	if (r->when >> U.moment & 1)
		return U.moment;
	while (!(r->when >> m & 1))
		++m;
	return m;
}

void rule_key(struct gear_profile *p, int k)
{
	int moment = place_moment(&p->rule[U.rule]);
	int to;

	switch (k) {
	case DELETE:
		if (sure(T_RULE_KEY * KIND + DELETE))
			delete_rule(p);
		break;
	case DONE:
		U.moment = moment;
		leave_rule();
		break;
	default:
		to = gear_rule_step(p, U.rule, moment, k == EARLIER ? -1 : 1);
		if (to == U.rule) {
			say(k == EARLIER ? "It is the first here already." :
					   "It is the last here already.");
			break;
		}
		U.rule = to;
		save();
	}
}

void toggle_when(struct gear_profile *p, int moment)
{
	struct gear_rule *r = &p->rule[U.rule];
	uint16_t when = r->when ^ (uint16_t)(1u << moment);

	if (!when) {
		say("A rule needs one moment.");
		return;
	}
	r->when = when;
	save();
}

void drop_cond(struct gear_profile *p, int i)
{
	struct gear_rule *r = &p->rule[U.rule];

	if (i >= r->count)
		return;
	memmove(&r->cond[i], &r->cond[i + 1],
		sizeof(r->cond[0]) * (size_t)(r->count - i - 1));
	--r->count;
	save();
}

void back(void)
{
	bool from_equipment = U.from_equipment;

	if (U.typing) {
		type_end();
		return;
	}
	if (U.screen == MODES && modes_back())
		return;
	if (U.screen == COND || (U.screen == SETS && U.from_rule)) {
		go(RULE);
	} else if (U.screen == RULE) {
		leave_rule();
	} else if (U.screen == IMPORT) {
		sets_open(U.set);
	} else {
		close_sheet();
		if (from_equipment)
			mods_equip_open();
	}
}

void press_master(struct gear_profile *p)
{
	if (gear_yields()) {
		gear_yields_clear();
		p->on = 1;
	} else {
		p->on = !p->on;
	}
	save();
}

void tap(int spot, int part)
{
	struct gear_profile *p = gear_profile_now();
	int kind = spot / KIND, i = spot % KIND;

	if (!p)
		return;
	U.msg[0] = 0;
	if (U.sure != spot)
		U.sure = 0;
	/* any other key ends the typing */
	if (U.typing && kind != T_SHEET && kind != T_BACK && kind != T_OPTION &&
	    kind != T_FIND && kind != T_TRY_FIND)
		type_end();
	switch (kind) {
	case T_OUTSIDE:
		close_sheet();
		break;
	case T_BACK:
		back();
		break;
	case T_TAB:
		U.from_rule = U.from_try = false;
		if (i == 1)
			sets_open(U.set);
		else if (i == 2)
			modes_open();
		else if (i == 3)
			try_open();
		else
			go(RULES);
		break;
	case T_MASTER:
		press_master(p);
		break;
	case T_MOMENT:
		U.moment = i;
		menu_list_rows_top(&U.list);
		break;
	case T_RULE:
		U.rule = i;
		go(RULE);
		break;
	case T_RULE_ON:
		p->rule[i].on = !p->rule[i].on;
		save();
		break;
	case T_ADD_RULE:
		add_rule(p);
		break;
	case T_WHEN:
		toggle_when(p, i);
		break;
	case T_COND:
		cond_open(i);
		break;
	case T_COND_ADD:
		cond_open(-1);
		break;
	case T_COND_DROP:
		drop_cond(p, i);
		break;
	case T_RULE_KEY:
		rule_key(p, i);
		break;
	case T_NEXT_SET:
		p->rule[U.rule].set =
			(uint8_t)((p->rule[U.rule].set + 1) % p->sets);
		save();
		break;
	case T_EDIT_SET:
		U.from_rule = true;
		sets_open(p->rule[U.rule].set);
		break;
	default:
		if (kind >= T_IMPORT)
			import_tap(kind, i);
		else if (kind >= T_TRY)
			try_tap(kind, i);
		else if (kind >= T_MODE_VALUE)
			modes_tap(kind, i);
		else if (kind >= T_SET)
			sets_tap(kind, i);
		else if (kind >= T_GROUP)
			cond_tap(kind, i, part);
	}
}

/* --- drawing -------------------------------------------------------------- */

void draw_header(ImDrawList *dl, const struct gear_profile *p, ImVec2 a,
		 ImVec2 b)
{
	char title[96], crumb[64] = "Menu / Equipment";
	float y1 = a.y + P(HEAD_H), x, cy = (a.y + y1) / 2, kw = P(60);
	bool on = p->on && !gear_yields();
	const char *none = "";
	ImVec2 ka(a.x, a.y), kb(a.x + P(88), y1);

	menu_list_body_key(&U.list, dl, T_BACK * KIND, -1, ka, kb, none, false,
			   false);
	ImVec2 pts[3] = { ImVec2(ka.x + P(19), cy - P(5)),
			  ImVec2(ka.x + P(14), cy),
			  ImVec2(ka.x + P(19), cy + P(5)) };
	dl->AddPolyline(pts, 3, MOD_TEXT, 0, P(1.5f));
	menu_list_small(&U.list, dl, ImVec2(ka.x + P(28), cy - text_h(11) / 2),
			P(56), MOD_TEXT, "Back");

	switch (U.screen) {
	case RULE:
		snprintf(crumb, sizeof(crumb), "Equipment / Gear rules");
		snprintf(title, sizeof(title), "Rule %d \xc2\xb7 %s",
			 U.rule + 1, p->set[p->rule[U.rule].set].name);
		break;
	case COND:
		snprintf(crumb, sizeof(crumb),
			 "Equipment / Gear rules / Rule %d", U.rule + 1);
		snprintf(title, sizeof(title), "Pick a condition");
		break;
	case SETS:
		if (U.from_rule)
			snprintf(crumb, sizeof(crumb),
				 "Equipment / Gear rules / Rule %d",
				 U.rule + 1);
		snprintf(title, sizeof(title), "Gear sets \xc2\xb7 %s",
			 job_abbr());
		break;
	case MODES:
		snprintf(title, sizeof(title), "Modes and locks \xc2\xb7 %s",
			 job_abbr());
		break;
	case TRY:
		snprintf(title, sizeof(title), "Try it \xc2\xb7 %s",
			 job_abbr());
		break;
	case IMPORT:
		snprintf(crumb, sizeof(crumb), "Equipment / Gear sets");
		snprintf(title, sizeof(title), "The game's sets");
		break;
	default:
		snprintf(title, sizeof(title), "Gear rules \xc2\xb7 %s",
			 job_abbr());
	}

	menu_list_body_key(&U.list, dl, T_MASTER * KIND, -1,
			   ImVec2(b.x - kw, a.y), ImVec2(b.x, y1),
			   on ? "On" : "Off", on, p->broken != 0);
	x = b.x - kw - P(GAP) - NTABS * P(TAB_W);
	segments(dl, T_TAB * KIND, ImVec2(x, a.y),
		 ImVec2(x + NTABS * P(TAB_W), y1), TABS, NTABS,
		 U.screen == SETS || U.screen == IMPORT ? 1 :
		 U.screen == MODES			? 2 :
		 U.screen == TRY			? 3 :
							  0,
		 p->broken != 0);

	x -= kb.x + 2 * P(12);
	menu_list_small(&U.list, dl,
			ImVec2(kb.x + P(12), cy - text_h(11) - P(3)), x,
			MOD_TEXT_DIM, crumb);
	mod_text(dl, false, P(15), ImVec2(kb.x + P(12), cy + P(1)), x, MOD_TEXT,
		 title);
}

void rule_row(ImDrawList *dl, const struct gear_profile *p, int i, ImVec2 a,
	      ImVec2 b)
{
	const struct gear_rule *r = &p->rule[i];
	const struct gear_set *s = &p->set[r->set];
	ImU32 ink = r->on ? MOD_TEXT : MOD_TEXT_OFF;
	float set_x = b.x - P(8) - P(KEY_H) - P(8) - P(120);
	char t[512], n[24];
	int size = set_size(s);

	if (menu_list_body_pressed(&U.list, T_RULE * KIND + i, -1))
		mod_row(dl, a, b);
	menu_list_body_spot(&U.list, T_RULE * KIND + i, -1, a, b,
			    MENU_AREA_ROWS);
	snprintf(n, sizeof(n), "%d", i + 1);
	menu_list_small(&U.list, dl,
			ImVec2(a.x + P(PAD), (a.y + b.y - text_h(11)) / 2),
			P(22), MOD_TEXT_DIM, n);
	gear_rule_text(p, r, gear_name, t, sizeof(t));
	wrapped(dl, 13, ImVec2(a.x + P(PAD + 26), a.y + P(4)),
		ImVec2(set_x - P(8), b.y - P(4)), ink, t);
	mod_text(dl, true, P(13), ImVec2(set_x, (a.y + b.y) / 2 - text_h(13)),
		 P(120), ink, s->name);
	if (size >= GEAR_SLOTS - 1)
		snprintf(n, sizeof(n), "Whole set");
	else
		snprintf(n, sizeof(n), "%d slot%s", size, size == 1 ? "" : "s");
	menu_list_small(&U.list, dl, ImVec2(set_x, (a.y + b.y) / 2 + P(3)),
			P(120), MOD_TEXT_DIM, n);
	menu_list_body_key(&U.list, dl, T_RULE_ON * KIND + i, -1,
			   ImVec2(b.x - P(8) - P(KEY_H), a.y + P(4)),
			   ImVec2(b.x - P(8), b.y - P(5)), r->on ? "On" : "Off",
			   false, false, MENU_AREA_ROWS);
	mod_rule(dl, ImVec2(a.x, b.y - P(1)), ImVec2(b.x, b.y - P(1)));
}

/* In place of the rows: there are none, or the file can't be read. */
bool draw_no_rules(ImDrawList *dl, const struct gear_profile *p, int count,
		   ImVec2 a, ImVec2 b)
{
	char t[400];

	if (p->broken)
		snprintf(t, sizeof(t),
			 "The rules for this job can't be read, so they are "
			 "off. %s. Fix the file, then type /gear reload.",
			 gear_profile_error());
	else if (!count)
		snprintf(t, sizeof(t), "No rules here yet. Your %s",
			 GEAR_ACTING >> U.moment & 1 ?
				 "current gear stays on." :
				 "gear stays as it is.");
	else
		return false;
	mod_put(dl, mod_font(0), P(13), ImVec2(a.x + P(PAD), a.y + P(14)),
		MOD_TEXT, t, NULL, b.x - a.x - 2 * P(PAD));
	return true;
}

void draw_rules(ImDrawList *dl, const struct gear_profile *p, ImVec2 a,
		ImVec2 b)
{
	float x = a.x + P(150), y, end, scroll, kw = P(110);
	int count = 0;

	draw_moments(dl, a, ImVec2(x, b.y), (uint16_t)(1u << U.moment), true);
	a.x = x + P(GAP);
	panel(dl, a, b);
	y = bar(dl, a, b, gear_moment_help(U.moment), "Lower rules win", false);
	end = foot(dl, a, b);
	menu_list_body_key(&U.list, dl, T_ADD_RULE * KIND, -1,
			   ImVec2(b.x - P(8) - kw, end + P(6)),
			   ImVec2(b.x - P(8), b.y - P(6)), "Add rule", true,
			   p->broken != 0);
	if (gear_yields() && !U.msg[0])
		wrapped(dl, 12, ImVec2(a.x + P(PAD), end),
			ImVec2(b.x - P(24) - kw, b.y), MOD_TEXT,
			"Off: an addon is changing your gear too.");
	for (int i = 0; i < p->rules; ++i)
		count += p->rule[i].when >> U.moment & 1;
	if (draw_no_rules(dl, p, count, ImVec2(a.x, y), ImVec2(b.x, end)))
		return;
	scroll = menu_list_body_area(&U.list, MENU_AREA_ROWS, ImVec2(a.x, y),
				     ImVec2(b.x, end), (float)count * P(ROW_H),
				     false);
	dl->PushClipRect(ImVec2(a.x, y), ImVec2(b.x, end), true);
	for (int i = 0, k = 0; i < p->rules; ++i) {
		float ry;

		if (!(p->rule[i].when >> U.moment & 1))
			continue;
		ry = y + (float)k++ * P(ROW_H) - scroll;
		if (ry + P(ROW_H) > y && ry < end)
			rule_row(dl, p, i, ImVec2(a.x, ry),
				 ImVec2(b.x, ry + P(ROW_H)));
	}
	dl->PopClipRect();
	menu_list_body_scrollbar(&U.list, dl, MENU_AREA_ROWS);
}

void cond_row(ImDrawList *dl, const struct gear_profile *p, int i, ImVec2 a,
	      ImVec2 b)
{
	const struct gear_cond *c = &p->rule[U.rule].cond[i];
	bool fits = gear_cond_holds(p, c, &U.now) != 0;
	bool later = gear_key_acts(c->key) &&
		     !(U.now.known >> GEAR_K_ACTION & 1);
	float x = b.x - P(KEY_H), cx = x + P(KEY_H) / 2, cy = (a.y + b.y) / 2;
	char t[400], n[96];
	ImU32 cross =
		menu_list_body_pressed(&U.list, T_COND_DROP * KIND + i, -1) ?
			MOD_TEXT :
			MOD_TEXT;

	if (menu_list_body_pressed(&U.list, T_COND * KIND + i, -1))
		mod_row(dl, a, ImVec2(x, b.y));
	menu_list_body_spot(&U.list, T_COND * KIND + i, -1, a, ImVec2(x, b.y),
			    MENU_AREA_ROWS);
	gear_cond_text(p, c, gear_name, t, sizeof(t));
	wrapped(dl, 13, ImVec2(a.x + P(PAD), a.y + P(2)),
		ImVec2(x - P(44), b.y - P(18)), MOD_TEXT, t);
	if (later)
		snprintf(n, sizeof(n), "Looked at as you act");
	else
		gear_now_text(p, c, &U.now, gear_name, n, sizeof(n));
	menu_list_small(&U.list, dl,
			ImVec2(a.x + P(PAD), b.y - text_h(11) - P(5)),
			x - P(44) - a.x - P(PAD), MOD_TEXT_DIM, n);
	if (!later)
		menu_list_small(&U.list, dl, ImVec2(x - P(40), cy - P(7)),
				P(38), fits ? MOD_TEXT : MOD_TEXT_DIM,
				fits ? "Fits" : "No", true);
	dl->AddLine(ImVec2(cx - P(5), cy - P(5)), ImVec2(cx + P(5), cy + P(5)),
		    cross, P(1.5f));
	dl->AddLine(ImVec2(cx + P(5), cy - P(5)), ImVec2(cx - P(5), cy + P(5)),
		    cross, P(1.5f));
	menu_list_body_spot(&U.list, T_COND_DROP * KIND + i, -1, ImVec2(x, a.y),
			    b, MENU_AREA_ROWS);
	mod_rule(dl, ImVec2(a.x, b.y - P(1)), ImVec2(b.x, b.y - P(1)));
}

void draw_conds(ImDrawList *dl, const struct gear_profile *p, ImVec2 a,
		ImVec2 b)
{
	const struct gear_rule *r = &p->rule[U.rule];
	float y, end, scroll, ry, kw, none = r->count ? 0 : P(50);
	char t[128];

	panel(dl, a, b);
	y = bar(dl, a, b, "If all of these fit", "", true);
	end = foot(dl, a, b);
	kw = (b.x - a.x - 2 * P(8) - 3 * P(6)) / 4;
	for (int k = 0; k < 4; ++k) {
		float x = a.x + P(8) + (float)k * (kw + P(6));
		int spot = T_RULE_KEY * KIND + k;

		menu_list_body_key(&U.list, dl, spot, -1, ImVec2(x, end + P(6)),
				   ImVec2(x + kw, b.y - P(6)),
				   U.sure == spot ? "Sure?" : RULE_KEYS[k],
				   k == DONE, false);
	}
	scroll = menu_list_body_area(
		&U.list, MENU_AREA_ROWS, ImVec2(a.x, y), ImVec2(b.x, end),
		(float)r->count * P(COND_H) + none + P(KEY_H + 16), false);
	dl->PushClipRect(ImVec2(a.x, y), ImVec2(b.x, end), true);
	ry = y - scroll;
	for (int i = 0; i < r->count; ++i, ry += P(COND_H))
		cond_row(dl, p, i, ImVec2(a.x, ry),
			 ImVec2(b.x, ry + P(COND_H)));
	if (none > 0) {
		snprintf(t, sizeof(t),
			 "No conditions. This rule always fits its moments.");
		wrapped(dl, 13, ImVec2(a.x + P(PAD), ry),
			ImVec2(b.x - P(PAD), ry + none), MOD_TEXT, t);
		ry += none;
	}
	menu_list_body_key(&U.list, dl, T_COND_ADD * KIND, -1,
			   ImVec2(a.x + P(8), ry + P(8)),
			   ImVec2(b.x - P(8), ry + P(8 + KEY_H)),
			   "Add condition", false, r->count == GEAR_CONDS,
			   MENU_AREA_ROWS);
	dl->PopClipRect();
	menu_list_body_scrollbar(&U.list, dl, MENU_AREA_ROWS);
}

void draw_wear(ImDrawList *dl, const struct gear_profile *p, ImVec2 a, ImVec2 b)
{
	const struct gear_set *s = &p->set[p->rule[U.rule].set];
	float y, end, kw = (b.x - a.x - 2 * P(8) - P(6)) / 2;
	char n[32];

	panel(dl, a, b);
	snprintf(n, sizeof(n), "%d of %d slots", set_size(s), GEAR_SLOTS);
	y = bar(dl, a, b, "Wear", n, true) + P(8);
	end = foot(dl, a, b);
	mod_text(dl, false, P(15), ImVec2(a.x + P(8), y), b.x - a.x - 2 * P(8),
		 MOD_TEXT, s->name);
	y += text_h(15) + P(8);
	for (int k = 0; k < GEAR_SLOTS; ++k) {
		ImVec2 ca, cb;
		int slot = grid_cell(k, ImVec2(a.x + P(8), y),
				     ImVec2(b.x - P(8), end - P(8)), P(4), &ca,
				     &cb);
		bool has = s->slot[slot].kind != GEAR_LEAVE;

		mod_tile(dl, ca, cb, has ? MOD_KEY_ON : 0);
		mod_text(dl, true, P(10),
			 ImVec2(ca.x + P(2), (ca.y + cb.y - text_h(10)) / 2),
			 cb.x - ca.x - P(4), has ? MOD_TEXT_LIT : MOD_TEXT_OFF,
			 gear_slot_name(slot), true);
	}
	menu_list_body_key(&U.list, dl, T_NEXT_SET * KIND, -1,
			   ImVec2(a.x + P(8), end + P(6)),
			   ImVec2(a.x + P(8) + kw, b.y - P(6)), "Next set",
			   false, p->sets < 2);
	menu_list_body_key(&U.list, dl, T_EDIT_SET * KIND, -1,
			   ImVec2(b.x - P(8) - kw, end + P(6)),
			   ImVec2(b.x - P(8), b.y - P(6)), "Edit set", false,
			   false);
}

void draw_rule(ImDrawList *dl, const struct gear_profile *p, ImVec2 a, ImVec2 b)
{
	float x1 = a.x + P(150), x2 = b.x - P(210);

	draw_moments(dl, a, ImVec2(x1, b.y), p->rule[U.rule].when, false);
	draw_conds(dl, p, ImVec2(x1 + P(GAP), a.y), ImVec2(x2 - P(GAP), b.y));
	draw_wear(dl, p, ImVec2(x2, a.y), b);
}

/* A line over the bottom of the sheet, for a few seconds. */
void draw_message(ImDrawList *dl, ImVec2 a, ImVec2 b)
{
	float w =
		mod_font(0)->CalcTextSizeA(P(13), FLT_MAX, 0, U.msg).x + P(28);
	float x = (a.x + b.x - w) / 2, y = b.y - P(FOOT_H) - P(42);

	if (U.msg[0] && now_s() >= U.msg_until)
		U.msg[0] = 0;
	if (!U.msg[0])
		return;
	mod_window(dl, ImVec2(x, y), ImVec2(x + w, y + P(34)), nullptr,
		   MOD_WIN_DENSE);
	mod_text(dl, false, P(13), ImVec2(x, y + (P(34) - text_h(13)) / 2), w,
		 MOD_TEXT, U.msg, true);
}

void draw_sheet(ImDrawList *dl, const struct gear_profile *p, float w, float h)
{
	float cw = SDL_min(w - 2 * P(SIDE), P(MAX_W));
	float ch = SDL_min(h - 2 * P(TOP), P(MAX_H));
	ImVec2 a((w - cw) / 2, (h - ch) / 2), b(a.x + cw, a.y + ch);
	ImVec2 body(a.x, a.y + P(HEAD_H + GAP));

	dl->AddRectFilled(ImVec2(0, 0), ImVec2(w, h), MOD_SCRIM);
	mod_window(dl, ImVec2(a.x - P(12), a.y - P(8)),
		   ImVec2(b.x + P(12), b.y + P(8)), nullptr, MOD_WIN_DENSE);
	menu_list_body_spot(&U.list, T_OUTSIDE * KIND, -1, ImVec2(0, 0),
			    ImVec2(w, h), -1);
	menu_list_body_spot(&U.list, T_SHEET * KIND, -1, a, b, -1);
	draw_header(dl, p, a, b);
	switch (U.screen) {
	case RULE:
		draw_rule(dl, p, body, b);
		break;
	case COND:
		cond_draw(dl, body, b);
		break;
	case SETS:
		sets_draw(dl, body, b);
		break;
	case MODES:
		modes_draw(dl, body, b);
		break;
	case TRY:
		try_draw(dl, body, b);
		break;
	case IMPORT:
		import_draw(dl, body, b);
		break;
	default:
		draw_rules(dl, p, body, b);
	}
	draw_message(dl, a, b);
}

void poll_typing(void)
{
	char raw[256], *c;
	int r, why = U.typing;

	if (!why)
		return;
	r = le_poll(raw, sizeof(raw));
	if (r == LE_TYPING || r == LE_DONE) {
		res_utf8(raw, (size_t)-1, U.typed, sizeof(U.typed), 0);
		/* the rules' files put names in quotes */
		while ((c = strchr(U.typed, '"')))
			*c = '\'';
	}
	if (r != LE_TYPING)
		U.typing = TYPE_NONE;
	if (r == LE_CANCEL || r == LE_IDLE)
		U.typed[0] = 0;
	if (why == TYPE_SET) {
		if (r == LE_DONE)
			sets_typed(U.typed);
	} else if (why == TYPE_MODE) {
		if (r == LE_DONE)
			modes_typed(U.typed);
	} else if (why == TYPE_TRY) {
		try_typed(U.typed);
	} else {
		cond_typed(U.typed, r == LE_DONE);
	}
}

/* The profile can change under the sheet, so its indexes are checked. */
bool still_there(const struct gear_profile *p)
{
	if (U.serial != gear_profile_serial())
		return false;
	if ((U.screen == RULE || U.screen == COND) && U.rule >= p->rules)
		return false;
	return !p->broken || U.screen == RULES;
}

} // namespace

/* --- shared --------------------------------------------------------------- */

float P(float points)
{
	return menu_list_pt(&U.list, points);
}

void say(const char *text)
{
	snprintf(U.msg, sizeof(U.msg), "%s", text);
	U.msg_until = now_s() + MSG_TIME;
}

void save(void)
{
	if (gear_profile_save())
		say("The change could not be saved.");
}

void go(int screen)
{
	U.screen = screen;
	U.wait = 0;
	menu_list_reset(&U.list);
}

bool sure(int spot)
{
	bool yes = U.sure == spot;

	U.sure = yes ? 0 : spot;
	return yes;
}

bool type_begin(int why, const char *utf8)
{
	char raw[256];

	if (le_active())
		return false;
	res_sjis(utf8, raw, sizeof(raw));
	if (!le_begin(raw, SET_BYTES)) {
		say("Close the chat line first.");
		return false;
	}
	U.typing = why;
	snprintf(U.typed, sizeof(U.typed), "%s", utf8);
	return true;
}

void type_end(void)
{
	if (U.typing)
		le_end();
	U.typing = TYPE_NONE;
	U.typed[0] = 0;
}

float text_h(float size)
{
	return mod_font(1)->CalcTextSizeA(P(size), FLT_MAX, 0, "A").y;
}

void wrapped(ImDrawList *dl, float size, ImVec2 a, ImVec2 b, ImU32 col,
	     const char *t)
{
	ImFont *f = mod_font(0);
	float w = b.x - a.x, h = b.y - a.y;
	ImVec2 sz = f->CalcTextSizeA(P(size), FLT_MAX, w, t);

	if (sz.y > h) {
		size *= 0.85f;
		sz = f->CalcTextSizeA(P(size), FLT_MAX, w, t);
	}
	ImVec4 clip(a.x, a.y, b.x, b.y);
	mod_put(dl, f, P(size), ImVec2(a.x, a.y + SDL_max(0.0f, h - sz.y) / 2),
		col, t, NULL, w, &clip);
}

void panel(ImDrawList *dl, ImVec2 a, ImVec2 b)
{
	mod_field(dl, a, b);
}

float bar(ImDrawList *dl, ImVec2 a, ImVec2 b, const char *left,
	  const char *right, bool caps)
{
	float y = a.y + P(BAR_H), rw = 0;

	if (right[0]) {
		rw = mod_font(1)->CalcTextSizeA(P(11), FLT_MAX, 0, right).x +
		     P(2);
		menu_list_small(&U.list, dl,
				ImVec2(b.x - P(PAD) - rw,
				       a.y + (P(BAR_H) - text_h(11)) / 2),
				rw, MOD_TEXT_DIM, right);
		rw += P(8);
	}
	if (caps)
		menu_list_small(&U.list, dl,
				ImVec2(a.x + P(PAD),
				       a.y + (P(BAR_H) - text_h(11)) / 2),
				b.x - a.x - 2 * P(PAD) - rw, MOD_TEXT, left);
	else
		mod_text(dl, false, P(12),
			 ImVec2(a.x + P(PAD),
				a.y + (P(BAR_H) - text_h(12)) / 2),
			 b.x - a.x - 2 * P(PAD) - rw, MOD_TEXT, left);
	mod_rule(dl, ImVec2(a.x, y), ImVec2(b.x, y));
	return y + P(1);
}

float foot(ImDrawList *dl, ImVec2 a, ImVec2 b)
{
	float y = b.y - P(FOOT_H);

	mod_rule(dl, ImVec2(a.x, y), ImVec2(b.x, y));
	return y;
}

void side_row(ImDrawList *dl, int spot, ImVec2 a, ImVec2 b, const char *t,
	      const char *tag, bool lit)
{
	float tw = 0;

	if (lit || menu_list_body_pressed(&U.list, spot, -1))
		mod_row(dl, a, b);
	if (tag[0]) {
		tw = P(22);
		menu_list_small(&U.list, dl,
				ImVec2(b.x - P(6) - tw,
				       (a.y + b.y - text_h(11)) / 2),
				tw, MOD_TEXT_DIM, tag, true);
		tw += P(6);
	}
	mod_text(dl, false, P(13),
		 ImVec2(a.x + P(PAD), (a.y + b.y - text_h(13)) / 2),
		 b.x - a.x - 1.5f * P(PAD) - tw, lit ? MOD_TEXT_LIT : MOD_TEXT,
		 t);
	menu_list_body_spot(&U.list, spot, -1, a, b, MENU_AREA_SIDE);
}

void draw_moments(ImDrawList *dl, ImVec2 a, ImVec2 b, uint16_t lit, bool counts)
{
	const struct gear_profile *p = gear_profile_now();
	float y = a.y, scroll;

	panel(dl, a, b);
	if (!counts)
		y = bar(dl, a, b, "When", "", true);
	scroll = menu_list_body_area(&U.list, MENU_AREA_SIDE, ImVec2(a.x, y), b,
				     GEAR_MOMENTS * P(SIDE_H), false);
	dl->PushClipRect(ImVec2(a.x, y), b, true);
	for (int m = 0; m < GEAR_MOMENTS; ++m) {
		float ry = y + (float)m * P(SIDE_H) - scroll;
		bool on = lit >> m & 1;
		char tag[8] = "";
		int n = 0;

		for (int i = 0; counts && i < p->rules; ++i)
			n += p->rule[i].when >> m & 1;
		if (n)
			snprintf(tag, sizeof(tag), "%d", n);
		else if (!counts && on)
			snprintf(tag, sizeof(tag), "On");
		side_row(dl, (counts ? T_MOMENT : T_WHEN) * KIND + m,
			 ImVec2(a.x, ry), ImVec2(b.x, ry + P(SIDE_H)),
			 gear_moment_name(m), tag, on);
	}
	dl->PopClipRect();
	menu_list_body_scrollbar(&U.list, dl, MENU_AREA_SIDE);
}

void segments(ImDrawList *dl, int spot, ImVec2 a, ImVec2 b,
	      const char *const *names, int n, int on, bool off, int area)
{
	float w = (b.x - a.x) / (float)n;

	for (int i = 0; i < n; ++i) {
		ImVec2 ca(a.x + (float)i * w, a.y), cb(ca.x + w, b.y);

		mod_key(dl, ca, cb, names[i],
			(i == on ? MOD_KEY_ON : 0) | (off ? MOD_KEY_OFF : 0) |
				(menu_list_body_pressed(&U.list, spot + i, -1) ?
					 MOD_KEY_DOWN :
					 0));
		if (!off)
			menu_list_body_spot(&U.list, spot + i, -1, ca, cb,
					    area);
	}
}

int set_size(const struct gear_set *s)
{
	int n = 0;

	for (int i = 0; i < GEAR_SLOTS; ++i)
		n += s->slot[i].kind != GEAR_LEAVE;
	return n;
}

int grid_cell(int n, ImVec2 a, ImVec2 b, float gap, ImVec2 *ca, ImVec2 *cb)
{
	static const int GRID[GEAR_SLOTS] = { 0, 1, 2,	3,  4,	9,  11, 12,
					      5, 6, 13, 14, 15, 10, 7,	8 };
	float w = (b.x - a.x - 3 * gap) / 4, h = (b.y - a.y - 3 * gap) / 4;

	*ca = ImVec2(a.x + (float)(n % 4) * (w + gap),
		     a.y + (float)(n / 4) * (h + gap));
	*cb = ImVec2(ca->x + w, ca->y + h);
	return GRID[n];
}

} // namespace gearui

/* --- the sheet, for the mod ----------------------------------------------- */

using namespace gearui;

int gear_page_ready(void)
{
	return g_on;
}

int gear_page_open(int from_equipment)
{
	if (!g_on || !gear_profile_now())
		return 0;
	U.open = true;
	U.from_equipment = from_equipment != 0;
	mods_sheet_claim(&MOD_GEAR);
	start_over();
	return 1;
}

void gear_page_on(int on)
{
	g_on = on != 0;
	if (!on && U.open)
		close_sheet();
}

void gear_page_frame(void)
{
	const struct gear_profile *p = gear_profile_now();

	if (U.open && (!p || !xi_game_char() || !mods_sheet_held(&MOD_GEAR)))
		close_sheet();
	if (!U.open) {
		mods_sheet_release(&MOD_GEAR);
		return;
	}
	if (!still_there(p))
		start_over();
	poll_typing();
	if (--U.wait <= 0) {
		U.wait = READ_WAIT;
		gear_state_now(&U.now);
	}
	if (U.screen == SETS)
		sets_frame();
	else if (U.screen == TRY)
		try_frame();
}

void gear_page_draw(float w, float h)
{
	const struct gear_profile *p = gear_profile_now();
	struct mod_rect hit = { 0, 0, w, h };

	if (!U.open) {
		keys_draw(w, h);
		return;
	}
	if (!p || !still_there(p)) {
		mods_set_hits(&MOD_GEAR, NULL, 0);
		return;
	}
	menu_list_begin(&U.list, mod_points(w));
	draw_sheet(ImGui::GetForegroundDrawList(), p, w, h);
	mods_set_hits(&MOD_GEAR, &hit, 1);
}

void gear_page_pointer(int id, int phase, float x, float y)
{
	int i = 0;

	if (!U.open) {
		keys_pointer(id, phase, x, y);
		return;
	}
	if (menu_list_pointer(&U.list, id, phase, x, y, &i) == MENU_TAP_BODY &&
	    U.open)
		tap(i, U.list.part);
}
