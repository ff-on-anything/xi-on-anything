/* Taking over the game's own equipment sets. See gearpage.h. */
#include <stdio.h>
#include <string.h>

#include <SDL3/SDL.h>

#include "gearui.hpp"
#include "mods.h"

namespace gearui
{

namespace
{

const float LEFT_W = 190; /* points */

enum { AS_NEW, INTO };

struct St {
	struct gear_game_set set[GEAR_GAME_SETS];
	int sets, sel;
} I;

int bits(uint16_t v)
{
	int n = 0;

	for (; v; v &= (uint16_t)(v - 1))
		++n;
	return n;
}

void draw_list(ImDrawList *dl, ImVec2 a, ImVec2 b)
{
	float scroll;

	panel(dl, a, b);
	scroll = menu_list_body_area(&U.list, MENU_AREA_SIDE, a, b,
				     (float)I.sets * P(SIDE_H), false);
	dl->PushClipRect(a, b, true);
	for (int i = 0; i < I.sets; ++i) {
		float y = a.y + (float)i * P(SIDE_H) - scroll;
		char t[GEAR_NAME + 16], n[8];

		if (y + P(SIDE_H) < a.y || y > b.y)
			continue;
		snprintf(t, sizeof(t), "%d  %s", I.set[i].number,
			 I.set[i].set.name);
		snprintf(n, sizeof(n), "%d", set_size(&I.set[i].set));
		side_row(dl, T_IMPORT * KIND + i, ImVec2(a.x, y),
			 ImVec2(b.x, y + P(SIDE_H)), t, n, i == I.sel);
	}
	dl->PopClipRect();
	menu_list_body_scrollbar(&U.list, dl, MENU_AREA_SIDE);
}

void piece_cell(ImDrawList *dl, const struct gear_game_set *s, int slot,
		ImVec2 a, ImVec2 b)
{
	const struct gear_piece *g = &s->set.slot[slot];
	bool has = g->kind != GEAR_LEAVE;
	bool lost = s->lost >> slot & 1, other = s->others >> slot & 1;
	const char *note = lost ? "Not found" : other ? "Other job" : "";
	char t[64];

	if (g->kind == GEAR_ITEM)
		gear_name(GEAR_K_WORN, g->id, t, sizeof(t));
	else
		snprintf(t, sizeof(t), "%s", has ? "Take off" : "Leave");
	mod_tile(dl, a, b, has ? 0 : MOD_KEY_OFF);
	menu_list_small(&U.list, dl, ImVec2(a.x + P(6), a.y + P(4)),
			b.x - a.x - P(12), MOD_TEXT_DIM, gear_slot_name(slot));
	if (note[0]) {
		float w = P(62);

		menu_list_small(&U.list, dl, ImVec2(b.x - w, a.y + P(4)),
				w - P(4), MOD_TEXT, note, true);
	}
	wrapped(dl, 11.5f, ImVec2(a.x + P(6), a.y + P(5) + text_h(11)),
		ImVec2(b.x - P(4), b.y - P(2)),
		has && !lost && !other ? MOD_TEXT : MOD_TEXT_OFF, t);
}

void draw_set(ImDrawList *dl, const struct gear_profile *p, ImVec2 a, ImVec2 b)
{
	const struct gear_game_set *s = &I.set[I.sel];
	float y, end, kw = (b.x - a.x - 2 * P(8) - P(6)) / 2;
	int lost = bits(s->lost), others = bits(s->others);
	int into = T_IMPORT_KEY * KIND + INTO;
	char t[GEAR_NAME + 32], n[64] = "";

	panel(dl, a, b);
	if (lost)
		snprintf(n, sizeof(n), "%d not found", lost);
	else if (others)
		snprintf(n, sizeof(n), "%d for another job", others);
	snprintf(t, sizeof(t), "Set %d \xc2\xb7 %s", s->number, s->set.name);
	y = bar(dl, a, b, t, n, false);
	end = foot(dl, a, b);
	for (int k = 0; k < GEAR_SLOTS; ++k) {
		ImVec2 ca, cb;
		int slot = grid_cell(k, ImVec2(a.x + P(6), y + P(6)),
				     ImVec2(b.x - P(6), end - P(6)), P(4), &ca,
				     &cb);

		piece_cell(dl, s, slot, ca, cb);
	}
	if (U.set < p->sets)
		snprintf(t, sizeof(t), "Into %s", p->set[U.set].name);
	else
		snprintf(t, sizeof(t), "Into a set");
	menu_list_body_key(&U.list, dl, into, -1,
			   ImVec2(a.x + P(8), end + P(6)),
			   ImVec2(a.x + P(8) + kw, b.y - P(6)),
			   U.sure == into ? "Replace it?" : t, false,
			   U.set >= p->sets);
	menu_list_body_key(&U.list, dl, T_IMPORT_KEY * KIND + AS_NEW, -1,
			   ImVec2(b.x - P(8) - kw, end + P(6)),
			   ImVec2(b.x - P(8), b.y - P(6)), "As a new set", true,
			   p->sets == GEAR_SETS);
}

void press_key(struct gear_profile *p, int k)
{
	const struct gear_set *from = &I.set[I.sel].set;
	char t[GEAR_NAME + 32];

	if (k == AS_NEW) {
		int i = gear_set_import(p, from);

		if (i < 0) {
			say("This job has as many sets as it can hold.");
			return;
		}
		snprintf(t, sizeof(t), "Added as %s.", p->set[i].name);
	} else {
		struct gear_set *to = &p->set[U.set];

		if (U.set >= p->sets ||
		    (set_size(to) && !sure(T_IMPORT_KEY * KIND + INTO)))
			return;
		memcpy(to->slot, from->slot, sizeof(to->slot));
		snprintf(t, sizeof(t), "%s has its gear.", to->name);
	}
	say(t);
	save();
}

} // namespace

void import_open(void)
{
	I.sets = gear_game_sets(I.set, GEAR_GAME_SETS);
	I.sel = 0;
	go(IMPORT);
}

void import_draw(ImDrawList *dl, ImVec2 a, ImVec2 b)
{
	const struct gear_profile *p = gear_profile_now();
	float x = a.x + P(LEFT_W);

	if (!I.sets) {
		panel(dl, a, b);
		wrapped(dl, 13, ImVec2(a.x + P(PAD), a.y),
			ImVec2(b.x - P(PAD), a.y + P(50)), MOD_TEXT,
			"The game has no equipment sets saved for this "
			"character.");
		return;
	}
	draw_list(dl, a, ImVec2(x, b.y));
	draw_set(dl, p, ImVec2(x + P(GAP), a.y), b);
}

void import_tap(int kind, int i)
{
	if (kind == T_IMPORT && i < I.sets)
		I.sel = i;
	else if (kind == T_IMPORT_KEY && I.sets)
		press_key(gear_profile_now(), i);
}

} // namespace gearui
