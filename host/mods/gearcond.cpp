/* Picking a gear rule's condition. See gearpage.h. */
#include <stdio.h>
#include <string.h>

#include <SDL3/SDL.h>

#include "gearui.hpp"
#include "mods.h"
#include "../svc/res.h"

namespace gearui
{

namespace
{

enum {
	MANY = 40, /* options from which on they can be searched */
	BAR_PARTS = 40, /* places to tap on a number's bar */
};
/* points */
const float GROUP_W = 110, VALUE_W = 300, PICK_H = 50, OPTION_H = 40,
	    OPTION_GAP = 6, NUMBER_H = 60;

struct Place {
	float x, y, w; /* y -1: not shown */
};

struct St {
	int index; /* the condition edited, or -1 */
	int group, pick;
	struct gear_pick picks[GEAR_PICKS];
	int npicks;
	struct gear_cond c;
	bool preset; /* holds an option the player did not pick */
	struct gear_option options[GEAR_OPTIONS];
	bool lit[GEAR_OPTIONS];
	int noptions;
	char find[GEAR_NAME * 2];
	/* where the options go, laid out for one width at one size */
	Place place[GEAR_OPTIONS];
	float laid_w, laid_pt, laid_h;
} C;

int key_kind(void)
{
	return gear_key_info(C.c.key)->kind;
}

bool is_number(void)
{
	return key_kind() == GEAR_NUMBER;
}

bool is_name(void)
{
	return key_kind() == GEAR_TEXT;
}

/* A yes or no: one of its two options, and no "is not". */
bool is_yes_no(void)
{
	return C.picks[C.pick].yes != NULL;
}

bool same_value(const struct gear_value *a, const struct gear_value *b)
{
	return is_name() ? !strcmp(a->text, b->text) : a->n == b->n;
}

void relayout(void)
{
	C.laid_w = 0;
}

/* Lights the options the condition holds, by what they read as. */
void light(void)
{
	const struct gear_profile *p = gear_profile_now();

	memset(C.lit, 0, sizeof(C.lit));
	for (int v = 0; v < (is_number() ? 1 : C.c.count); ++v) {
		char name[64];

		if (gear_key_of_buff(C.c.key))
			gear_name(GEAR_K_BUFF, C.c.arg, name, sizeof(name));
		else
			gear_value_text(p, C.c.key, C.c.arg, &C.c.value[v],
					gear_name, name, sizeof(name));
		for (int i = 0; i < C.noptions; ++i)
			if (!strcmp(C.options[i].name, name))
				C.lit[i] = true;
	}
}

/* Puts a value the list lacks at its top, such as a spell not learned. */
void add_missing(const struct gear_value *v, const char *name)
{
	for (int i = 0; i < C.noptions; ++i)
		if (!strcmp(C.options[i].name, name))
			return;
	if (C.noptions == GEAR_OPTIONS)
		--C.noptions;
	memmove(&C.options[1], &C.options[0],
		sizeof(C.options[0]) * (size_t)C.noptions);
	C.options[0].value = *v;
	snprintf(C.options[0].name, sizeof(C.options[0].name), "%s", name);
	++C.noptions;
}

void load_options(void)
{
	const struct gear_profile *p = gear_profile_now();

	C.find[0] = 0;
	C.noptions = gear_options(p, &C.picks[C.pick], p->rule[U.rule].when,
				  &U.now, C.options, GEAR_OPTIONS);
	relayout();
}

void add_own_values(void)
{
	const struct gear_profile *p = gear_profile_now();

	if (gear_key_of_buff(C.c.key)) {
		struct gear_value v = {};
		char name[64];

		v.n = C.c.arg;
		gear_name(GEAR_K_BUFF, v.n, name, sizeof(name));
		add_missing(&v, name);
	}
	for (int i = 0; !is_number() && i < C.c.count; ++i) {
		char name[64];

		gear_value_text(p, C.c.key, C.c.arg, &C.c.value[i], gear_name,
				name, sizeof(name));
		add_missing(&C.c.value[i], name);
	}
}

void add_value(const struct gear_value *v)
{
	int32_t ids[GEAR_VALUES + 1];
	int n;

	if (is_name()) {
		if (C.c.count < GEAR_VALUES)
			C.c.value[C.c.count++] = *v;
		else
			say("A condition can hold 8 of them.");
		return;
	}
	n = gear_same_name(C.c.key, v->n, ids, GEAR_VALUES + 1);
	if (C.c.count + n > GEAR_VALUES) {
		say("A condition can hold 8 of them.");
		return;
	}
	for (int i = 0; i < n; ++i) {
		memset(&C.c.value[C.c.count], 0, sizeof(C.c.value[0]));
		C.c.value[C.c.count++].n = ids[i];
	}
}

/* The option that is so now, else the first. */
const struct gear_option *likely(void)
{
	int32_t v;

	if (gear_cond_now(&C.c, &U.now, &v))
		for (int i = 0; i < C.noptions; ++i)
			if (C.options[i].value.n == v)
				return &C.options[i];
	return C.noptions ? &C.options[0] : NULL;
}

void start_cond(void)
{
	const struct gear_pick *k = &C.picks[C.pick];
	const struct gear_option *o;

	memset(&C.c, 0, sizeof(C.c));
	C.c.key = k->key;
	C.c.arg = k->arg;
	C.preset = false;
	load_options();
	if (is_number()) {
		C.c.op = GEAR_UNDER;
		C.c.count = 1;
		C.c.value[0].n = k->start;
		if (k->key == GEAR_K_BUFF_COUNT)
			C.c.op = GEAR_OVER;
		if (gear_key_of_buff(k->key))
			C.c.arg = C.noptions ? (uint16_t)C.options[0].value.n :
					       0;
	} else if (is_yes_no()) {
		C.c.count = 1;
		C.c.value[0].n = 1;
	} else {
		o = likely();
		if (o)
			add_value(&o->value);
		C.preset = !gear_cond_holds(gear_profile_now(), &C.c, &U.now);
	}
	light();
}

void open_group(int group)
{
	const struct gear_profile *p = gear_profile_now();

	C.group = group;
	C.pick = 0;
	C.npicks = gear_picks(p, group, gear_profile_job(),
			      p->rule[U.rule].when, C.picks);
}

void toggle_option(const struct gear_option *o, bool lit)
{
	const struct gear_profile *p = gear_profile_now();
	struct gear_cond before = C.c;
	int n = 0;

	if (gear_key_of_buff(C.c.key)) {
		C.c.arg = (uint16_t)o->value.n;
	} else if (is_yes_no()) {
		C.c.op = GEAR_IS;
		C.c.count = 1;
		C.c.value[0] = o->value;
	} else if (!lit) {
		if (C.preset)
			C.c.count = 0;
		add_value(&o->value);
	} else {
		for (int i = 0; i < C.c.count; ++i) {
			char name[64];

			gear_value_text(p, C.c.key, C.c.arg, &C.c.value[i],
					gear_name, name, sizeof(name));
			if (strcmp(name, o->name) != 0)
				C.c.value[n++] = C.c.value[i];
		}
		C.c.count = (uint8_t)n;
		if (!n) {
			say("It needs at least one.");
			C.c = before;
		}
	}
	C.preset = false;
	light();
}

void set_number(int v)
{
	const struct gear_pick *k = &C.picks[C.pick];

	C.c.value[0].n = SDL_clamp(v, k->lo, k->hi);
}

void step_number(int up)
{
	const struct gear_pick *k = &C.picks[C.pick];
	int v = C.c.value[0].n, step = k->step;

	/* a number from the file may lie between two steps */
	if (up)
		v = v / step * step + step;
	else
		v = (v + step - 1) / step * step - step;
	set_number(v);
}

void tap_bar(int part)
{
	const struct gear_pick *k = &C.picks[C.pick];
	int v = (k->hi - k->lo) * part / (BAR_PARTS - 1) + k->lo;

	set_number((v + k->step / 2) / k->step * k->step);
}

void save_cond(void)
{
	struct gear_profile *p = gear_profile_now();
	struct gear_rule *r = &p->rule[U.rule];

	if (!gear_cond_ok(p, &C.c))
		return;
	if (C.index >= 0 && C.index < r->count)
		r->cond[C.index] = C.c;
	else
		gear_rule_cond_add(p, U.rule, &C.c);
	save();
	go(RULE);
}

/* --- drawing -------------------------------------------------------------- */

bool found(const char *name)
{
	return !C.find[0] || SDL_strcasestr(name, C.find);
}

/* Flows the options over lines of width w. */
void lay_out(float w)
{
	float x = 0, y = 0;

	if (C.laid_w == w && C.laid_pt == U.list.pt)
		return;
	for (int i = 0; i < C.noptions; ++i) {
		Place *q = &C.place[i];

		q->y = -1;
		if (!found(C.options[i].name))
			continue;
		q->w = mod_font(1)
			       ->CalcTextSizeA(P(13), FLT_MAX, 0,
					       C.options[i].name)
			       .x +
		       P(20);
		q->w = SDL_clamp(q->w, P(44), w);
		if (x > 0 && x + q->w > w) {
			x = 0;
			y += P(OPTION_H + OPTION_GAP);
		}
		q->x = x;
		q->y = y;
		x += q->w + P(OPTION_GAP);
	}
	C.laid_h = x > 0 ? y + P(OPTION_H) : 0;
	C.laid_w = w;
	C.laid_pt = U.list.pt;
}

void draw_options(ImDrawList *dl, ImVec2 a, ImVec2 b)
{
	float scroll;

	lay_out(b.x - a.x - 2 * P(8));
	scroll = menu_list_body_area(&U.list, MENU_AREA_BODY2, a, b,
				     C.laid_h + 2 * P(8), false);
	if (!C.laid_h) {
		wrapped(dl, 13, ImVec2(a.x + P(PAD), a.y),
			ImVec2(b.x - P(PAD), a.y + P(50)), MOD_TEXT,
			C.find[0] ? "Nothing has that in its name." :
			is_name() ? "No name near you. Type one." :
				    "Nothing to pick now.");
		return;
	}
	dl->PushClipRect(a, b, true);
	for (int i = 0; i < C.noptions; ++i) {
		const Place *q = &C.place[i];
		ImVec2 ca(a.x + P(8) + q->x, a.y + P(8) + q->y - scroll);
		ImVec2 cb(ca.x + q->w, ca.y + P(OPTION_H));
		int spot = T_OPTION * KIND + i;

		if (q->y < 0 || cb.y < a.y || ca.y > b.y)
			continue;
		mod_tile(dl, ca, cb,
			 (menu_list_body_pressed(&U.list, spot, -1) ?
				  MOD_KEY_DOWN :
				  0) |
				 (C.lit[i] ? MOD_KEY_ON : 0));
		mod_text(dl, false, P(13),
			 ImVec2(ca.x + P(6), (ca.y + cb.y - text_h(13)) / 2),
			 q->w - P(12), C.lit[i] ? MOD_TEXT_LIT : MOD_TEXT,
			 C.options[i].name, true);
		menu_list_body_spot(&U.list, spot, -1, ca, cb, MENU_AREA_BODY2);
	}
	dl->PopClipRect();
	menu_list_body_scrollbar(&U.list, dl, MENU_AREA_BODY2);
}

void draw_number(ImDrawList *dl, ImVec2 a, ImVec2 b)
{
	const struct gear_pick *k = &C.picks[C.pick];
	float size = P(KEY_H), x0 = a.x + size + P(GAP),
	      x1 = b.x - size - P(GAP);
	float y = a.y + size - P(6), w = (x1 - x0) / BAR_PARTS;
	float f = (float)(C.c.value[0].n - k->lo) / (float)(k->hi - k->lo);
	char t[32];

	menu_list_body_key(&U.list, dl, T_STEP * KIND, -1, a,
			   ImVec2(a.x + size, a.y + size), "-", false,
			   C.c.value[0].n <= k->lo);
	menu_list_body_key(&U.list, dl, T_STEP * KIND + 1, -1,
			   ImVec2(b.x - size, a.y), ImVec2(b.x, a.y + size),
			   "+", false, C.c.value[0].n >= k->hi);
	gear_value_text(gear_profile_now(), C.c.key, C.c.arg, &C.c.value[0],
			gear_name, t, sizeof(t));
	mod_text(dl, false, P(24), ImVec2(x0, a.y - P(1)), x1 - x0, MOD_TEXT, t,
		 true);
	mod_gauge(dl, ImVec2(x0, y - P(1)), ImVec2(x1, y + P(5)), f,
		  MOD_GAUGE_PLAIN);
	for (int i = 0; i < BAR_PARTS; ++i)
		menu_list_body_spot(
			&U.list, T_BAR * KIND, i,
			ImVec2(x0 + (float)i * w, a.y),
			ImVec2(x0 + (float)(i + 1) * w, a.y + P(NUMBER_H)), -1);
}

/* The keys over the values. Returns where the values start. */
float draw_ops(ImDrawList *dl, ImVec2 a, ImVec2 b)
{
	static const char *const NUMBER[] = { "Under", "Over" };
	static const char *const BUFF[] = { "On me", "Not on me" };
	static const char *const HAS[] = { "Has it", "Has not" };
	static const char *const SOME[] = { "Someone", "No one" };
	static const char *const OTHER[] = { "Is", "Is not" };
	bool number = is_number(), find = C.noptions > MANY || is_name();
	float x1 = b.x - P(8), y1 = a.y + P(8 + KEY_H), fw = P(88);
	char t[GEAR_NAME * 2 + 4];

	if (is_yes_no())
		return a.y;
	segments(dl, T_OP * KIND, ImVec2(a.x + P(8), a.y + P(8)),
		 ImVec2(find ? x1 - fw - P(6) : x1, y1),
		 number			      ? NUMBER :
		 C.c.key == GEAR_K_BUFF	      ? BUFF :
		 C.c.key == GEAR_K_PARTY_BUFF ? SOME :
		 gear_key_many(C.c.key)	      ? HAS :
						OTHER,
		 2, C.c.op == GEAR_OVER || C.c.op == GEAR_NOT, false);
	if (U.typing)
		snprintf(t, sizeof(t), "%s_", U.typed);
	else
		snprintf(t, sizeof(t), "%s",
			 is_name() ? "Type it" :
			 C.find[0] ? C.find :
				     "Find");
	if (find)
		menu_list_body_key(&U.list, dl, T_FIND * KIND, -1,
				   ImVec2(x1 - fw, a.y + P(8)), ImVec2(x1, y1),
				   t, U.typing != TYPE_NONE || C.find[0],
				   false);
	return y1;
}

void draw_values(ImDrawList *dl, ImVec2 a, ImVec2 b)
{
	const struct gear_profile *p = gear_profile_now();
	const struct gear_pick *k = &C.picks[C.pick];
	bool ok = gear_cond_ok(p, &C.c) != 0;
	bool acts = gear_key_acts(C.c.key) != 0;
	const char *fits = "Looked at as you act";
	float y, end, kw = P(72);
	char now[96], line[400];

	panel(dl, a, b);
	gear_now_text(p, &C.c, &U.now, gear_name, now, sizeof(now));
	y = bar(dl, a, b, k->label, now, false);
	end = foot(dl, a, b);
	y = draw_ops(dl, ImVec2(a.x, y), b);
	if (is_number()) {
		draw_number(dl, ImVec2(a.x + P(8), y + P(8)),
			    ImVec2(b.x - P(8), end));
		y += P(NUMBER_H);
	}
	if (!is_number() || C.noptions)
		draw_options(dl, ImVec2(a.x, y + P(2)), ImVec2(b.x, end));

	if (acts && !(p->rule[U.rule].when & GEAR_ACTING))
		fits = "Never fits: not an action rule";
	else if (!acts || U.now.known >> GEAR_K_ACTION & 1)
		fits = gear_cond_holds(p, &C.c, &U.now) ?
			       "Fits right now" :
			       "Does not fit right now";
	line[0] = 0;
	if (ok)
		gear_cond_text(p, &C.c, gear_name, line, sizeof(line));
	wrapped(dl, 12, ImVec2(a.x + P(PAD), end + P(3)),
		ImVec2(b.x - kw - P(16), b.y - P(20)), MOD_TEXT, line);
	if (ok)
		menu_list_small(&U.list, dl,
				ImVec2(a.x + P(PAD), b.y - text_h(11) - P(6)),
				b.x - a.x - kw - P(26), MOD_TEXT_DIM, fits);
	menu_list_body_key(&U.list, dl, T_SAVE_COND * KIND, -1,
			   ImVec2(b.x - P(8) - kw, end + P(6)),
			   ImVec2(b.x - P(8), b.y - P(6)),
			   C.index < 0 ? "Add" : "Save", true, !ok);
}

void draw_groups(ImDrawList *dl, ImVec2 a, ImVec2 b)
{
	static const char *const NAMES[GEAR_GROUPS] = {
		"",    "You",	"Buffs", "Action", "Target",
		"Pet", "Party", "World", "Modes",
	};
	int n = gear_profile_now()->modes ? GEAR_GROUPS : GEAR_G_MODES;
	const ResJob *j = res_job((uint32_t)gear_profile_job());
	float scroll;
	char job[24];

	snprintf(job, sizeof(job), "For %s",
		 j && j->abbr[0] ? j->abbr[0] : "you");
	panel(dl, a, b);
	scroll = menu_list_body_area(&U.list, MENU_AREA_SIDE, a, b,
				     (float)n * P(SIDE_H), false);
	dl->PushClipRect(a, b, true);
	for (int g = 0; g < n; ++g) {
		float y = a.y + (float)g * P(SIDE_H) - scroll;

		side_row(dl, T_GROUP * KIND + g, ImVec2(a.x, y),
			 ImVec2(b.x, y + P(SIDE_H)), g ? NAMES[g] : job, "",
			 g == C.group);
	}
	dl->PopClipRect();
	menu_list_body_scrollbar(&U.list, dl, MENU_AREA_SIDE);
}

void draw_picks(ImDrawList *dl, ImVec2 a, ImVec2 b)
{
	const struct gear_profile *p = gear_profile_now();
	bool acts = (p->rule[U.rule].when & GEAR_ACTING) != 0;
	float scroll;

	panel(dl, a, b);
	scroll = menu_list_body_area(&U.list, MENU_AREA_ROWS, a, b,
				     (float)C.npicks * P(PICK_H), false);
	dl->PushClipRect(a, b, true);
	for (int i = 0; i < C.npicks; ++i) {
		const struct gear_pick *k = &C.picks[i];
		ImVec2 ra(a.x, a.y + (float)i * P(PICK_H) - scroll);
		ImVec2 rb(b.x, ra.y + P(PICK_H));
		bool lit = i == C.pick, dead = gear_key_acts(k->key) && !acts;
		struct gear_cond c = {};
		int spot = T_PICK * KIND + i;
		char t[96];

		if (rb.y < a.y || ra.y > b.y)
			continue;
		if (lit || menu_list_body_pressed(&U.list, spot, -1))
			mod_row(dl, ra, rb);
		c.key = k->key;
		c.arg = k->arg;
		if (dead)
			snprintf(t, sizeof(t), "Actions only");
		else if (k->key == GEAR_K_BUFF_COUNT)
			snprintf(t, sizeof(t), "Such as maneuvers or runes");
		else if (k->key == GEAR_K_BUFF_TIME)
			snprintf(t, sizeof(t), "Such as Haste running out");
		else
			gear_now_text(p, &c, &U.now, gear_name, t, sizeof(t));
		mod_text(dl, false, P(13), ImVec2(ra.x + P(PAD), ra.y + P(9)),
			 rb.x - ra.x - 2 * P(PAD),
			 dead ? MOD_TEXT_OFF : MOD_TEXT, k->label);
		menu_list_small(&U.list, dl,
				ImVec2(ra.x + P(PAD), rb.y - text_h(11) - P(9)),
				rb.x - ra.x - 2 * P(PAD), MOD_TEXT_DIM, t);
		mod_rule(dl, ImVec2(ra.x, rb.y - P(1)),
			 ImVec2(rb.x, rb.y - P(1)));
		menu_list_body_spot(&U.list, spot, -1, ra, rb, MENU_AREA_ROWS);
	}
	dl->PopClipRect();
	menu_list_body_scrollbar(&U.list, dl, MENU_AREA_ROWS);
}

} // namespace

void cond_open(int index)
{
	const struct gear_profile *p = gear_profile_now();
	struct gear_pick k;

	C.index = index;
	if (index < 0) {
		open_group(GEAR_G_JOB);
		start_cond();
		go(COND);
		return;
	}
	gear_pick_of(p, &p->rule[U.rule].cond[index], &k);
	open_group(k.group);
	while (C.pick < C.npicks &&
	       (C.picks[C.pick].key != k.key || C.picks[C.pick].arg != k.arg))
		++C.pick;
	/* one the picker does not list goes after the others */
	if (C.pick == C.npicks) {
		if (C.npicks == GEAR_PICKS)
			--C.npicks;
		C.pick = C.npicks++;
		C.picks[C.pick] = k;
	}
	C.c = p->rule[U.rule].cond[index];
	C.preset = false;
	load_options();
	add_own_values();
	light();
	go(COND);
}

void cond_draw(ImDrawList *dl, ImVec2 a, ImVec2 b)
{
	float x1 = a.x + P(GROUP_W), x2 = b.x - P(VALUE_W);

	draw_groups(dl, a, ImVec2(x1, b.y));
	draw_picks(dl, ImVec2(x1 + P(GAP), a.y), ImVec2(x2 - P(GAP), b.y));
	draw_values(dl, ImVec2(x2, a.y), b);
}

void cond_typed(const char *t, bool done)
{
	struct gear_value v = {};

	if (is_name()) {
		if (!done || !t[0])
			return;
		if (!gear_name_ok(t) || strlen(t) >= sizeof(v.text)) {
			say("That name is too long.");
			return;
		}
		snprintf(v.text, sizeof(v.text), "%s", t);
		add_missing(&v, t);
		for (int i = 0; i < C.c.count; ++i)
			if (same_value(&C.c.value[i], &v)) {
				C.preset = false;
				return;
			}
		if (C.preset)
			C.c.count = 0;
		C.preset = false;
		add_value(&v);
		light();
		relayout();
		return;
	}
	if (strcmp(C.find, t) != 0) {
		snprintf(C.find, sizeof(C.find), "%s", t);
		U.list.scroll[MENU_AREA_BODY2] = 0;
		relayout();
	}
}

void cond_tap(int kind, int i, int part)
{
	switch (kind) {
	case T_GROUP:
		open_group(i);
		start_cond();
		menu_list_rows_top(&U.list);
		U.list.scroll[MENU_AREA_BODY2] = 0;
		break;
	case T_PICK:
		C.pick = i;
		start_cond();
		U.list.scroll[MENU_AREA_BODY2] = 0;
		break;
	case T_OP:
		C.c.op = is_number() ? (i ? GEAR_OVER : GEAR_UNDER) :
				       (i ? GEAR_NOT : GEAR_IS);
		break;
	case T_STEP:
		step_number(i);
		break;
	case T_BAR:
		tap_bar(part);
		break;
	case T_OPTION:
		if (i < C.noptions)
			toggle_option(&C.options[i], C.lit[i]);
		break;
	case T_FIND:
		if (U.typing)
			type_end();
		else if (C.find[0])
			cond_typed("", false);
		else
			type_begin(is_name() ? TYPE_NAME : TYPE_FIND, "");
		break;
	case T_SAVE_COND:
		save_cond();
		break;
	default:
		break;
	}
}

} // namespace gearui
