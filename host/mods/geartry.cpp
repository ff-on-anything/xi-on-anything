/*
 * Trying the gear rules: pick something you could do, and see what they
 * would wear for it and why. See gearpage.h.
 */
#include <stdio.h>
#include <string.h>

#include <SDL3/SDL.h>

#include "gearstate.h"
#include "gearui.hpp"
#include "mods.h"

namespace gearui
{

namespace
{

enum { LOOK_WAIT = 10 }; /* frames between two looks at the game */
/* points */
const float LEFT_W = 150, RIGHT_W = 226, HEADING_H = 26, WHEN_H = 36,
	    CHECK_H = 66;

/* What a row of the list is. */
enum Kind {
	HEADING,
	DONE, /* n: gear_done's number */
	NOW,
	BASE, /* n: the moment */
	RUNNING,
	LOW_MP,
	ACTION, /* n: gear_action() */
	PET_MOVE, /* n: gear_action() */
};

struct Row {
	uint8_t kind;
	int32_t n;
	char name[64];
};
enum { ROWS = GEAR_OPTIONS + 100 };

struct St {
	Row row[ROWS];
	int rows, sel;
	int part; /* the second moment of a cast or a shot */
	bool fight;
	int slot;
	char find[GEAR_NAME * 2];
	int wait;
	struct gear_state s;
	struct gear_result r;
	uint16_t missing, kept;
} T;

void add_row(int kind, int32_t n, const char *name)
{
	Row *r = &T.row[T.rows];

	if (T.rows == ROWS)
		return;
	r->kind = (uint8_t)kind;
	r->n = n;
	snprintf(r->name, sizeof(r->name), "%s", name);
	++T.rows;
}

/* Every action the condition picker would offer for a key. */
void add_actions(int key, int kind, const char *heading)
{
	static struct gear_option options[GEAR_OPTIONS];
	const struct gear_profile *p = gear_profile_now();
	struct gear_pick k = {};
	int n;

	k.key = (uint8_t)key;
	n = gear_options(p, &k, 0, &U.now, options, GEAR_OPTIONS);
	if (n)
		add_row(HEADING, 0, heading);
	for (int i = 0; i < n; ++i)
		add_row(kind, options[i].value.n, options[i].name);
}

void add_done(void)
{
	static struct gear_state s;

	for (int i = 0; i < GEAR_DONE && gear_done(i, 0, &s); ++i) {
		bool pet = s.moment == GEAR_PET_ACTS;
		int key = pet ? GEAR_K_PET_ACTION : GEAR_K_ACTION;
		char name[64];

		if (!i)
			add_row(HEADING, 0, "Done lately");
		gear_name(key, s.value[key], name, sizeof(name));
		add_row(DONE, i, name);
	}
}

void read_rows(void)
{
	T.rows = 0;
	add_done();
	add_row(HEADING, 0, "Between actions");
	add_row(NOW, 0, "Right now");
	add_row(BASE, GEAR_IDLE, "Idle");
	add_row(LOW_MP, 0, "Idle, low MP");
	add_row(RUNNING, 0, "Running");
	add_row(BASE, GEAR_FIGHTING, "Fighting");
	add_row(BASE, GEAR_RESTING, "Resting");
	add_actions(GEAR_K_ACTION, ACTION, "Actions");
	add_row(ACTION, gear_action(GEAR_ACT_SHOT, 0), "Ranged attack");
	if (U.now.known >> GEAR_K_PET & 1 && U.now.value[GEAR_K_PET])
		add_actions(GEAR_K_PET_ACTION, PET_MOVE, "Pet moves");
}

/* The moments of a row that is an action. Returns how many. */
int moments(const Row *r, int m[2])
{
	static struct gear_state s;
	int n = 0;

	if (r->kind == DONE) {
		while (n < 2 && gear_done(r->n, n, &s))
			m[n++] = s.moment;
		return n;
	}
	if (r->kind == PET_MOVE) {
		m[0] = GEAR_PET_ACTS;
		return 1;
	}
	if (r->kind != ACTION)
		return 0;
	switch (r->n >> 16) {
	case GEAR_ACT_SPELL:
		m[0] = GEAR_BEFORE_CAST;
		m[1] = GEAR_CASTING;
		return 2;
	case GEAR_ACT_SHOT:
		m[0] = GEAR_BEFORE_SHOT;
		m[1] = GEAR_SHOOTING;
		return 2;
	case GEAR_ACT_WEAPON_SKILL:
		m[0] = GEAR_WEAPON_SKILL;
		return 1;
	case GEAR_ACT_ITEM:
		m[0] = GEAR_USING_ITEM;
		return 1;
	default:
		m[0] = GEAR_JOB_ABILITY;
		return 1;
	}
}

void suppose(int moment, int base, const struct gear_doing *a)
{
	static const struct gear_doing NOTHING = {};

	gear_state_suppose(&T.s, moment, base, a ? a : &NOTHING);
}

void read_state(void)
{
	const Row *r = &T.row[T.sel];
	struct gear_doing a = {};
	int m[2] = { GEAR_IDLE, GEAR_IDLE };
	int n = moments(r, m);

	switch (r->kind) {
	case DONE:
		gear_done(r->n, SDL_min(T.part, SDL_max(n - 1, 0)), &T.s);
		break;
	case BASE:
		suppose(r->n, r->n, NULL);
		if (r->n == GEAR_IDLE)
			gear_know(&T.s, GEAR_K_MOVING, 0);
		break;
	case RUNNING:
		suppose(GEAR_IDLE, GEAR_IDLE, NULL);
		gear_know(&T.s, GEAR_K_MOVING, 1);
		break;
	case LOW_MP:
		suppose(GEAR_IDLE, GEAR_IDLE, NULL);
		gear_know(&T.s, GEAR_K_MOVING, 0);
		gear_know(&T.s, GEAR_K_MP, T.s.max_mp / 10);
		gear_know(&T.s, GEAR_K_MPP, 10);
		break;
	case ACTION:
	case PET_MOVE:
		a.on = 1;
		a.kind = (enum gear_action_kind)(r->n >> 16);
		a.id = (uint16_t)r->n;
		suppose(m[SDL_min(T.part, n - 1)],
			T.fight ? GEAR_FIGHTING : GEAR_IDLE, &a);
		break;
	default:
		gear_state_now(&T.s);
	}
}

void look(void)
{
	T.wait = LOOK_WAIT;
	read_state();
	gear_preview(&T.s, &T.r, &T.missing, &T.kept);
}

/* Picks a row, and in it what most rules are for. */
void pick_row(int i)
{
	int m[2];

	T.sel = i;
	T.part = moments(&T.row[i], m) == 2;
	look();
	/* a slot that a rule sets has more to say */
	for (int s = 0; s < GEAR_SLOTS && T.r.by[T.slot] < 0; ++s)
		if (T.r.by[s] >= 0)
			T.slot = s;
}

bool shown(const Row *r)
{
	return !T.find[0] ||
	       (r->kind != HEADING && SDL_strcasestr(r->name, T.find));
}

/* --- drawing -------------------------------------------------------------- */

void draw_rows(ImDrawList *dl, ImVec2 a, ImVec2 b)
{
	float end, scroll, y, len = 0;
	char t[GEAR_NAME * 2 + 4];

	panel(dl, a, b);
	end = foot(dl, a, b);
	if (U.typing == TYPE_TRY)
		snprintf(t, sizeof(t), "%s_", U.typed);
	else
		snprintf(t, sizeof(t), "%s", T.find[0] ? T.find : "Find");
	menu_list_body_key(&U.list, dl, T_TRY_FIND * KIND, -1,
			   ImVec2(a.x + P(8), end + P(6)),
			   ImVec2(b.x - P(8), b.y - P(6)), t,
			   U.typing == TYPE_TRY || T.find[0], false);
	b.y = end;
	for (int i = 0; i < T.rows; ++i)
		if (shown(&T.row[i]))
			len += P(T.row[i].kind == HEADING ? HEADING_H : SIDE_H);
	if (len <= 0)
		wrapped(dl, 13, ImVec2(a.x + P(PAD), a.y),
			ImVec2(b.x - P(PAD), a.y + P(60)), MOD_TEXT,
			"Nothing has that in its name.");
	scroll = menu_list_body_area(&U.list, MENU_AREA_SIDE, a, b, len, false);
	dl->PushClipRect(a, b, true);
	y = a.y - scroll;
	for (int i = 0; i < T.rows && y < b.y; ++i) {
		const Row *r = &T.row[i];
		float h = P(r->kind == HEADING ? HEADING_H : SIDE_H);

		if (!shown(r))
			continue;
		if (y + h > a.y && r->kind == HEADING)
			menu_list_small(
				&U.list, dl,
				ImVec2(a.x + P(PAD), y + h - text_h(11) - P(4)),
				b.x - a.x - 2 * P(PAD), MOD_TEXT_DIM, r->name);
		else if (y + h > a.y)
			side_row(dl, T_TRY * KIND + i, ImVec2(a.x, y),
				 ImVec2(b.x, y + h), r->name, "", i == T.sel);
		y += h;
	}
	dl->PopClipRect();
	menu_list_body_scrollbar(&U.list, dl, MENU_AREA_SIDE);
}

/* Why a slot's piece stays off although a rule asks for it, or it is free. */
bool stays(int slot)
{
	return (T.missing | T.kept) >> slot & 1;
}

bool changes(int slot)
{
	const struct gear_piece *g = &T.r.slot[slot];

	return T.r.by[slot] >= 0 && !stays(slot) &&
	       (g->kind == GEAR_EMPTY ? 0 : g->id) != T.s.worn[slot];
}

void why_text(const struct gear_profile *p, char *out, size_t n)
{
	const char *slot = gear_slot_name(T.slot);
	int by = T.r.by[T.slot], w = 0;
	const char *lost = "";
	char from[GEAR_NAME + 32] = "", weapon[48];

	while (w < 3 && !changes(w))
		++w;
	if (w < 3) {
		snprintf(weapon, sizeof(weapon), " %s changes, so you lose TP.",
			 gear_slot_name(w));
		lost = weapon;
	}
	if (by >= 0)
		snprintf(from, sizeof(from), "rule %d (%s)", by + 1,
			 p->set[p->rule[by].set].name);
	if (p->locks >> T.slot & 1)
		snprintf(out, n, "%s is locked, so no rule can change it.%s",
			 slot, lost);
	else if (T.s.blocked >> T.slot & 1)
		snprintf(out, n, "The game does not let %s change.%s", slot,
			 lost);
	else if (by < 0)
		snprintf(out, n, "No rule that fits has a piece for %s.%s",
			 slot, lost);
	else if (T.kept >> T.slot & 1)
		snprintf(out, n,
			 "%s stays: the piece from %s would push off one that "
			 "you locked.%s",
			 slot, from, lost);
	else if (T.missing >> T.slot & 1)
		snprintf(out, n,
			 "%s stays: you can't wear the piece from %s now.%s",
			 slot, from, lost);
	else
		snprintf(out, n, "%s comes from %s.%s", slot, from, lost);
}

void outfit_cell(ImDrawList *dl, const struct gear_profile *p, int slot,
		 ImVec2 a, ImVec2 b)
{
	const struct gear_piece *g = &T.r.slot[slot];
	int spot = T_TRY_SLOT * KIND + slot, by = T.r.by[slot];
	bool lit = slot == T.slot, has = by >= 0 && !stays(slot);
	char t[64], label[24];

	if (p->locks >> slot & 1)
		snprintf(t, sizeof(t), "Locked");
	else if (by < 0)
		snprintf(t, sizeof(t), "No change");
	else if (g->kind == GEAR_EMPTY)
		snprintf(t, sizeof(t), "Take off");
	else
		gear_name(GEAR_K_WORN, g->id, t, sizeof(t));
	if (by >= 0)
		snprintf(label, sizeof(label), "%s \xc2\xb7 %d",
			 gear_slot_name(slot), by + 1);
	else
		snprintf(label, sizeof(label), "%s", gear_slot_name(slot));
	mod_tile(dl, a, b,
		 (menu_list_body_pressed(&U.list, spot, -1) ? MOD_KEY_DOWN :
							      0) |
			 (lit ? MOD_KEY_ON : 0));
	menu_list_small(&U.list, dl, ImVec2(a.x + P(6), a.y + P(3)),
			b.x - a.x - P(12), MOD_TEXT_DIM, label);
	wrapped(dl, 11.5f, ImVec2(a.x + P(6), a.y + P(3) + text_h(11)),
		ImVec2(b.x - P(4), b.y - P(1)), has ? MOD_TEXT : MOD_TEXT_OFF,
		t);
	menu_list_body_spot(&U.list, spot, -1, a, b, -1);
}

/* The keys for when an action is done. Returns where the slots start. */
float draw_when(ImDrawList *dl, ImVec2 a, ImVec2 b)
{
	const Row *r = &T.row[T.sel];
	int m[2], n = moments(r, m);
	bool pick = r->kind == ACTION || r->kind == PET_MOVE;
	float x = a.x + P(6), x1 = b.x - P(6), y1 = a.y + P(6 + WHEN_H);
	const char *names[2];

	if (n < 2 && !pick)
		return a.y;
	if (pick) {
		float kw = n < 2 ? x1 - x : P(110);

		menu_list_body_key(&U.list, dl, T_TRY_FIGHT * KIND, -1,
				   ImVec2(x1 - kw, a.y + P(6)), ImVec2(x1, y1),
				   T.fight ? "In a fight: yes" :
					     "In a fight: no",
				   T.fight, false);
		x1 -= kw + P(6);
	}
	for (int i = 0; i < n; ++i)
		names[i] = gear_moment_name(m[i]);
	if (n == 2)
		segments(dl, T_TRY_PART * KIND, ImVec2(x, a.y + P(6)),
			 ImVec2(x1, y1), names, 2, T.part, false);
	return y1;
}

void draw_outfit(ImDrawList *dl, const struct gear_profile *p, ImVec2 a,
		 ImVec2 b)
{
	float y, end;
	int slots = 0, rules = 0;
	char t[256], n[64];

	panel(dl, a, b);
	for (int s = 0; s < GEAR_SLOTS; ++s)
		slots += T.r.by[s] >= 0 && !stays(s);
	for (int i = 0; i < p->rules; ++i)
		rules += T.r.fit[i] != GEAR_NO;
	snprintf(n, sizeof(n), "%d slot%s set by %d rule%s", slots,
		 slots == 1 ? "" : "s", rules, rules == 1 ? "" : "s");
	snprintf(t, sizeof(t), "%s \xc2\xb7 %s", T.row[T.sel].name,
		 gear_moment_name(T.s.moment));
	y = bar(dl, a, b, t, n, false);
	end = foot(dl, a, b);
	y = draw_when(dl, ImVec2(a.x, y), b);
	for (int k = 0; k < GEAR_SLOTS; ++k) {
		ImVec2 ca, cb;
		int slot = grid_cell(k, ImVec2(a.x + P(6), y + P(6)),
				     ImVec2(b.x - P(6), end - P(6)), P(4), &ca,
				     &cb);

		outfit_cell(dl, p, slot, ca, cb);
	}
	why_text(p, t, sizeof(t));
	wrapped(dl, 12.5f, ImVec2(a.x + P(PAD), end), ImVec2(b.x - P(PAD), b.y),
		MOD_TEXT, t);
}

/* What a rule that does not fit asked for, and what there was instead. */
void need_text(const struct gear_profile *p, const struct gear_rule *r,
	       char *out, size_t n)
{
	int fails = gear_rule_fails(p, r, &T.s);
	const struct gear_cond *c = &r->cond[SDL_max(fails, 0)];
	struct gear_pick k;
	char want[256], now[128];

	if (!r->on || fails < 0) {
		snprintf(out, n, "This rule is off.");
		return;
	}
	gear_cond_text(p, c, gear_name, want, sizeof(want));
	gear_now_text(p, c, &T.s, gear_name, now, sizeof(now));
	gear_pick_of(p, c, &k);
	/* a yes or no says it all by itself */
	if (gear_key_many(c->key) || k.yes)
		snprintf(out, n, "Needs: %s", want);
	else
		snprintf(out, n, "Needs: %s, %s", want, now);
}

void check_row(ImDrawList *dl, const struct gear_profile *p, int i, ImVec2 a,
	       ImVec2 b)
{
	const struct gear_rule *r = &p->rule[i];
	int spot = T_TRY_RULE * KIND + i, fit = T.r.fit[i];
	bool won = T.r.by[T.slot] == i;
	float x = a.x + P(PAD + 24), tw = P(56);
	ImU32 ink = fit ? MOD_TEXT : MOD_TEXT_DIM;
	char t[512], n[8];

	if (won || menu_list_body_pressed(&U.list, spot, -1))
		mod_row(dl, a, b);
	snprintf(n, sizeof(n), "%d", i + 1);
	menu_list_small(&U.list, dl, ImVec2(a.x + P(PAD), a.y + P(8)), P(22),
			MOD_TEXT_DIM, n);
	mod_text(dl, false, P(13), ImVec2(x, a.y + P(6)), b.x - tw - x, ink,
		 p->set[r->set].name);
	menu_list_small(&U.list, dl, ImVec2(b.x - tw, a.y + P(8)), tw - P(4),
			ink,
			fit == GEAR_FITS       ? "Fits" :
			fit == GEAR_UNDERNEATH ? "Under it" :
			r->on		       ? "No" :
						 "Off",
			true);
	if (fit)
		gear_rule_text(p, r, gear_name, t, sizeof(t));
	else
		need_text(p, r, t, sizeof(t));
	wrapped(dl, 12, ImVec2(x, a.y + P(8) + text_h(13)),
		ImVec2(b.x - P(8), b.y - P(4)), fit ? MOD_TEXT : MOD_TEXT_DIM,
		t);
	mod_rule(dl, ImVec2(a.x, b.y - P(1)), ImVec2(b.x, b.y - P(1)));
	menu_list_body_spot(&U.list, spot, -1, a, b, MENU_AREA_ROWS);
}

/* The order of the checks: what fits underneath, what fits, the rest. */
int check_group(const struct gear_rule *r, int fit)
{
	if (fit)
		return fit == GEAR_UNDERNEATH ? 0 : 1;
	if (!(r->when >> T.s.moment & 1) && !(r->when >> GEAR_ANY_TIME & 1))
		return -1;
	return r->on ? 2 : 3;
}

void draw_checks(ImDrawList *dl, const struct gear_profile *p, ImVec2 a,
		 ImVec2 b)
{
	static int list[GEAR_RULES];
	float scroll;
	int n = 0;

	panel(dl, a, b);
	a.y = bar(dl, a, b, "Rules checked", "", true);
	for (int g = 0; g < 4; ++g)
		for (int i = 0; i < p->rules; ++i)
			if (check_group(&p->rule[i], T.r.fit[i]) == g)
				list[n++] = i;
	if (!n)
		wrapped(dl, 13, ImVec2(a.x + P(PAD), a.y),
			ImVec2(b.x - P(PAD), a.y + P(60)), MOD_TEXT,
			"No rule is for this moment.");
	scroll = menu_list_body_area(&U.list, MENU_AREA_ROWS, a, b,
				     (float)n * P(CHECK_H), false);
	dl->PushClipRect(a, b, true);
	for (int k = 0; k < n; ++k) {
		float y = a.y + (float)k * P(CHECK_H) - scroll;

		if (y + P(CHECK_H) > a.y && y < b.y)
			check_row(dl, p, list[k], ImVec2(a.x, y),
				  ImVec2(b.x, y + P(CHECK_H)));
	}
	dl->PopClipRect();
	menu_list_body_scrollbar(&U.list, dl, MENU_AREA_ROWS);
}

} // namespace

void try_open(void)
{
	gear_state_now(&U.now);
	read_rows();
	T.find[0] = 0;
	T.fight = gear_state_base() == GEAR_FIGHTING;
	go(TRY);
	pick_row(1); /* under the first heading */
}

void try_return(void)
{
	go(TRY);
	look();
}

void try_frame(void)
{
	if (--T.wait <= 0)
		look();
}

void try_draw(ImDrawList *dl, ImVec2 a, ImVec2 b)
{
	const struct gear_profile *p = gear_profile_now();
	float x1 = a.x + P(LEFT_W), x2 = b.x - P(RIGHT_W);

	draw_rows(dl, a, ImVec2(x1, b.y));
	draw_outfit(dl, p, ImVec2(x1 + P(GAP), a.y), ImVec2(x2 - P(GAP), b.y));
	draw_checks(dl, p, ImVec2(x2, a.y), b);
}

void try_typed(const char *t)
{
	snprintf(T.find, sizeof(T.find), "%s", t);
	U.list.scroll[MENU_AREA_SIDE] = 0;
}

void try_tap(int kind, int i)
{
	switch (kind) {
	case T_TRY:
		if (i >= T.rows)
			return;
		U.list.scroll[MENU_AREA_ROWS] = 0;
		pick_row(i);
		return;
	case T_TRY_FIND:
		if (U.typing)
			type_end();
		else if (T.find[0])
			try_typed("");
		else
			type_begin(TYPE_TRY, "");
		return;
	case T_TRY_PART:
		T.part = i;
		break;
	case T_TRY_FIGHT:
		T.fight = !T.fight;
		break;
	case T_TRY_SLOT:
		T.slot = i;
		return;
	case T_TRY_RULE:
		U.rule = i;
		U.from_try = true;
		go(RULE);
		return;
	default:
		return;
	}
	look();
}

} // namespace gearui
