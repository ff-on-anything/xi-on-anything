/* The gear rules' modes and slot locks. See gearpage.h. */
#include <stdio.h>
#include <string.h>

#include <SDL3/SDL.h>

#include "gearui.hpp"
#include "mods.h"

namespace gearui
{

namespace
{

enum {
	ACROSS = 4, /* values side by side */
	NAME = -1, /* E.value: the mode's own name is typed */
};
/* points */
const float HEAD = 48, VALUE_H = 40, VALUE_GAP = 4, UNDER = 10, ROW_H = 48;

const char *const EDIT_KEYS[] = { "Delete", "Rename", "Add value", "Done" };
enum { DELETE, RENAME, ADD, DONE, NEDIT };

struct St {
	int mode; /* the one being edited, or -1 */
	int value; /* the one being typed, or NAME */
} E = { -1, NAME };

int lines(const struct gear_mode *m)
{
	return (m->count + ACROSS - 1) / ACROSS;
}

float mode_h(const struct gear_mode *m)
{
	return HEAD + (float)lines(m) * (VALUE_H + VALUE_GAP) - VALUE_GAP +
	       UNDER;
}

void uses_text(int uses, char *out, size_t n)
{
	if (uses)
		snprintf(out, n, "%d rule%s use%s it", uses,
			 uses == 1 ? "" : "s", uses == 1 ? "s" : "");
	else
		snprintf(out, n, "No rule uses it yet");
}

void edit(int mode)
{
	E.mode = mode;
	menu_list_rows_top(&U.list);
}

void begin_name(const struct gear_profile *p, int value)
{
	const struct gear_mode *m = &p->mode[E.mode];

	E.value = value;
	type_begin(TYPE_MODE, value == NAME ? m->name : m->value[value]);
}

/* "Mode 2": the first number no mode has. */
void new_mode(struct gear_profile *p)
{
	char name[GEAR_NAME];
	int i = -1;

	for (int n = p->modes + 1; i < 0 && n <= p->modes + GEAR_MODES + 1;
	     ++n) {
		snprintf(name, sizeof(name), "Mode %d", n);
		i = gear_mode_add(p, name);
	}
	if (i < 0) {
		say("This job has as many modes as it can hold.");
		return;
	}
	gear_mode_value_add(p, i, "Off");
	gear_mode_value_add(p, i, "On");
	save();
	edit(i);
	begin_name(p, NAME);
}

void new_value(struct gear_profile *p)
{
	const struct gear_mode *m = &p->mode[E.mode];
	char name[GEAR_NAME];
	int i = -1;

	for (int n = m->count + 1; i < 0 && n <= m->count + GEAR_MODE_VALUES;
	     ++n) {
		snprintf(name, sizeof(name), "Value %d", n);
		i = gear_mode_value_add(p, E.mode, name);
	}
	if (i < 0)
		return;
	save();
	U.list.scroll[MENU_AREA_ROWS] = 1e6f;
	begin_name(p, i);
}

void drop_value(struct gear_profile *p, int i)
{
	if (p->mode[E.mode].count == 1)
		say("A mode needs one value.");
	else if (gear_mode_value_delete(p, E.mode, i))
		say("A rule asks for this value.");
	else
		save();
}

void edit_key(struct gear_profile *p, int k)
{
	switch (k) {
	case DELETE:
		if (!sure(T_MODE_KEY * KIND + k) || gear_mode_delete(p, E.mode))
			break;
		save();
		edit(-1);
		break;
	case RENAME:
		begin_name(p, NAME);
		break;
	case ADD:
		new_value(p);
		break;
	default:
		edit(-1);
	}
}

/* --- drawing -------------------------------------------------------------- */

void mode_row(ImDrawList *dl, const struct gear_profile *p, int i, ImVec2 a,
	      ImVec2 b)
{
	const struct gear_mode *m = &p->mode[i];
	const char *names[GEAR_MODE_VALUES];
	float kw = P(64), y = a.y + P(HEAD);
	char t[48];

	for (int v = 0; v < m->count; ++v)
		names[v] = m->value[v];
	mod_text(dl, false, P(13), ImVec2(a.x + P(PAD), a.y + P(9)),
		 b.x - a.x - 3 * P(PAD) - kw, MOD_TEXT, m->name);
	uses_text(gear_mode_uses(p, i), t, sizeof(t));
	menu_list_small(&U.list, dl, ImVec2(a.x + P(PAD), a.y + P(27)),
			b.x - a.x - 3 * P(PAD) - kw, MOD_TEXT_DIM, t);
	menu_list_body_key(&U.list, dl, T_MODE_EDIT * KIND + i, -1,
			   ImVec2(b.x - P(8) - kw, a.y + P(6)),
			   ImVec2(b.x - P(8), y - P(6)), "Edit", false, false,
			   MENU_AREA_ROWS);
	for (int v = 0; v < m->count; v += ACROSS) {
		int n = SDL_min(m->count - v, (int)ACROSS);
		/* a short last line keeps its values as wide as the others */
		float w = (b.x - a.x - 2 * P(8)) * (float)n /
			  (float)SDL_min((int)m->count, (int)ACROSS);

		segments(dl, T_MODE_VALUE * KIND + i * GEAR_MODE_VALUES + v,
			 ImVec2(a.x + P(8), y),
			 ImVec2(a.x + P(8) + w, y + P(VALUE_H)), names + v, n,
			 m->now - v, false, MENU_AREA_ROWS);
		y += P(VALUE_H + VALUE_GAP);
	}
	mod_rule(dl, ImVec2(a.x, b.y - P(1)), ImVec2(b.x, b.y - P(1)));
}

void draw_modes(ImDrawList *dl, const struct gear_profile *p, ImVec2 a,
		ImVec2 b)
{
	float y, end, scroll, h = 0, ry, kw = P(110);

	panel(dl, a, b);
	y = bar(dl, a, b, "Switches you flip in play. Rules can ask for them.",
		"", false);
	end = foot(dl, a, b);
	menu_list_body_key(&U.list, dl, T_KEYS_SHOWN * KIND, -1,
			   ImVec2(a.x + P(8), end + P(6)),
			   ImVec2(a.x + P(8 + 150), b.y - P(6)),
			   keys_shown() ? "On-screen keys: on" :
					  "On-screen keys: off",
			   false, false);
	menu_list_body_key(&U.list, dl, T_MODE_ADD * KIND, -1,
			   ImVec2(b.x - P(8) - kw, end + P(6)),
			   ImVec2(b.x - P(8), b.y - P(6)), "Add mode", true,
			   p->modes == GEAR_MODES);
	if (!p->modes) {
		wrapped(dl, 13, ImVec2(a.x + P(PAD), y),
			ImVec2(b.x - P(PAD), y + P(70)), MOD_TEXT,
			"No modes yet. A mode could be Melee, with the values "
			"Normal and Accuracy.");
		return;
	}
	for (int i = 0; i < p->modes; ++i)
		h += P(mode_h(&p->mode[i]));
	scroll = menu_list_body_area(&U.list, MENU_AREA_ROWS, ImVec2(a.x, y),
				     ImVec2(b.x, end), h, false);
	dl->PushClipRect(ImVec2(a.x, y), ImVec2(b.x, end), true);
	ry = y - scroll;
	for (int i = 0; i < p->modes; ++i) {
		float next = ry + P(mode_h(&p->mode[i]));

		if (next > y && ry < end)
			mode_row(dl, p, i, ImVec2(a.x, ry), ImVec2(b.x, next));
		ry = next;
	}
	dl->PopClipRect();
	menu_list_body_scrollbar(&U.list, dl, MENU_AREA_ROWS);
}

void value_row(ImDrawList *dl, const struct gear_profile *p, int i, ImVec2 a,
	       ImVec2 b)
{
	int spot = T_VALUE * KIND + i, drop = T_VALUE_DROP * KIND + i;
	float x = b.x - P(KEY_H), cx = x + P(KEY_H) / 2, cy = (a.y + b.y) / 2;
	bool typing = U.typing == TYPE_MODE && E.value == i;
	char t[GEAR_NAME * 2 + 4], help[48];
	ImU32 cross = menu_list_body_pressed(&U.list, drop, -1) ? MOD_TEXT_LIT :
								  MOD_TEXT;

	if (typing || menu_list_body_pressed(&U.list, spot, -1))
		mod_row(dl, a, ImVec2(x, b.y));
	if (typing)
		snprintf(t, sizeof(t), "%s_", U.typed);
	else
		snprintf(t, sizeof(t), "%s", p->mode[E.mode].value[i]);
	mod_text(dl, false, P(13), ImVec2(a.x + P(PAD), a.y + P(8)),
		 x - a.x - P(PAD), MOD_TEXT, t);
	uses_text(gear_mode_value_uses(p, E.mode, i), help, sizeof(help));
	menu_list_small(&U.list, dl,
			ImVec2(a.x + P(PAD), b.y - text_h(11) - P(8)),
			x - a.x - P(PAD), MOD_TEXT_DIM, help);
	menu_list_body_spot(&U.list, spot, -1, a, ImVec2(x, b.y),
			    MENU_AREA_ROWS);
	dl->AddLine(ImVec2(cx - P(5), cy - P(5)), ImVec2(cx + P(5), cy + P(5)),
		    cross, P(1.5f));
	dl->AddLine(ImVec2(cx + P(5), cy - P(5)), ImVec2(cx - P(5), cy + P(5)),
		    cross, P(1.5f));
	menu_list_body_spot(&U.list, drop, -1, ImVec2(x, a.y), b,
			    MENU_AREA_ROWS);
	mod_rule(dl, ImVec2(a.x, b.y - P(1)), ImVec2(b.x, b.y - P(1)));
}

void draw_edit(ImDrawList *dl, const struct gear_profile *p, ImVec2 a, ImVec2 b)
{
	const struct gear_mode *m = &p->mode[E.mode];
	bool typing = U.typing == TYPE_MODE;
	float y, end, scroll, kw = (b.x - a.x - 2 * P(8) - 3 * P(6)) / NEDIT;
	char t[GEAR_NAME * 2 + 4];

	panel(dl, a, b);
	if (typing && E.value == NAME)
		snprintf(t, sizeof(t), "%s_", U.typed);
	else
		snprintf(t, sizeof(t), "%s", m->name);
	y = bar(dl, a, b, t,
		typing ? "Enter to keep it" : "Tap a value to rename", false);
	end = foot(dl, a, b);
	for (int k = 0; k < NEDIT; ++k) {
		float x = a.x + P(8) + (float)k * (kw + P(6));
		int spot = T_MODE_KEY * KIND + k;

		menu_list_body_key(
			&U.list, dl, spot, -1, ImVec2(x, end + P(6)),
			ImVec2(x + kw, b.y - P(6)),
			U.sure == spot ? "Sure?" : EDIT_KEYS[k], k == DONE,
			(k == DELETE && gear_mode_uses(p, E.mode)) ||
				(k == ADD && m->count == GEAR_MODE_VALUES));
	}
	scroll = menu_list_body_area(&U.list, MENU_AREA_ROWS, ImVec2(a.x, y),
				     ImVec2(b.x, end),
				     (float)m->count * P(ROW_H), false);
	dl->PushClipRect(ImVec2(a.x, y), ImVec2(b.x, end), true);
	for (int i = 0; i < m->count; ++i) {
		float ry = y + (float)i * P(ROW_H) - scroll;

		if (ry + P(ROW_H) > y && ry < end)
			value_row(dl, p, i, ImVec2(a.x, ry),
				  ImVec2(b.x, ry + P(ROW_H)));
	}
	dl->PopClipRect();
	menu_list_body_scrollbar(&U.list, dl, MENU_AREA_ROWS);
}

void draw_locks(ImDrawList *dl, const struct gear_profile *p, ImVec2 a,
		ImVec2 b)
{
	bool weapons = (p->locks & GEAR_WEAPONS) == GEAR_WEAPONS;
	float y, end, kw = P(140);

	panel(dl, a, b);
	y = bar(dl, a, b, "A locked slot is never changed.", "", false);
	end = foot(dl, a, b);
	for (int k = 0; k < GEAR_SLOTS; ++k) {
		ImVec2 ca, cb;
		int slot = grid_cell(k, ImVec2(a.x + P(6), y + P(6)),
				     ImVec2(b.x - P(6), end - P(6)), P(4), &ca,
				     &cb);
		int spot = T_LOCK * KIND + slot;
		bool on = p->locks >> slot & 1;

		mod_tile(dl, ca, cb,
			 (menu_list_body_pressed(&U.list, spot, -1) ?
				  MOD_KEY_DOWN :
				  0) |
				 (on ? MOD_KEY_ON : 0));
		menu_list_small(&U.list, dl, ImVec2(ca.x + P(6), ca.y + P(4)),
				cb.x - ca.x - P(12), MOD_TEXT_DIM,
				gear_slot_name(slot));
		wrapped(dl, 11.5f,
			ImVec2(ca.x + P(6), ca.y + P(5) + text_h(11)),
			ImVec2(cb.x - P(4), cb.y - P(2)),
			on ? MOD_TEXT : MOD_TEXT_DIM, on ? "Locked" : "Free");
		menu_list_body_spot(&U.list, spot, -1, ca, cb, -1);
	}
	wrapped(dl, 12, ImVec2(a.x + P(PAD), end),
		ImVec2(b.x - P(16) - kw, b.y), MOD_TEXT,
		"Changing a weapon loses your TP.");
	menu_list_body_key(&U.list, dl, T_LOCK_WEAPONS * KIND, -1,
			   ImVec2(b.x - P(8) - kw, end + P(6)),
			   ImVec2(b.x - P(8), b.y - P(6)),
			   weapons ? "Weapons locked" : "Lock weapons", weapons,
			   false);
}

} // namespace

void flip_weapons(struct gear_profile *p)
{
	if ((p->locks & GEAR_WEAPONS) == GEAR_WEAPONS)
		p->locks &= (uint16_t)~GEAR_WEAPONS;
	else
		p->locks |= GEAR_WEAPONS;
}

void modes_open(void)
{
	E.mode = -1;
	go(MODES);
}

bool modes_back(void)
{
	if (E.mode < 0)
		return false;
	edit(-1);
	return true;
}

void modes_draw(ImDrawList *dl, ImVec2 a, ImVec2 b)
{
	const struct gear_profile *p = gear_profile_now();
	float mid = (a.x + b.x) / 2;
	ImVec2 lb(mid - P(GAP) / 2, b.y);

	if (E.mode >= p->modes)
		E.mode = -1;
	if (E.mode >= 0)
		draw_edit(dl, p, a, lb);
	else
		draw_modes(dl, p, a, lb);
	draw_locks(dl, p, ImVec2(mid + P(GAP) / 2, a.y), b);
}

void modes_typed(const char *t)
{
	struct gear_profile *p = gear_profile_now();
	int bad;

	if (!t[0])
		return;
	bad = E.value == NAME ? gear_mode_rename(p, E.mode, t) :
				gear_mode_value_rename(p, E.mode, E.value, t);
	if (bad)
		say("That name is taken or can't be used.");
	else
		save();
}

void modes_tap(int kind, int i)
{
	struct gear_profile *p = gear_profile_now();

	switch (kind) {
	case T_MODE_VALUE:
		p->mode[i / GEAR_MODE_VALUES].now =
			(uint8_t)(i % GEAR_MODE_VALUES);
		break;
	case T_MODE_EDIT:
		edit(i);
		break;
	case T_MODE_ADD:
		new_mode(p);
		break;
	case T_KEYS_SHOWN:
		keys_show(!keys_shown());
		say(keys_shown() ? "Drag the keys to move them." :
				   "The keys are off your screen.");
		break;
	case T_VALUE:
		begin_name(p, i);
		break;
	case T_VALUE_DROP:
		drop_value(p, i);
		break;
	case T_MODE_KEY:
		edit_key(p, i);
		break;
	case T_LOCK:
		p->locks ^= (uint16_t)(1u << i);
		break;
	case T_LOCK_WEAPONS:
		flip_weapons(p);
		break;
	default:
		break;
	}
}

} // namespace gearui
