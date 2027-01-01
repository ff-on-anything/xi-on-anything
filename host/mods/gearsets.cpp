/* The gear rules' sets. See gearpage.h. */
#include <stdio.h>
#include <string.h>

#include <SDL3/SDL.h>

#include "gearui.hpp"
#include "mods.h"

namespace gearui
{

namespace
{

enum { OWNED_WAIT = 60 }; /* frames between two looks at your bags */
/* points */
const float LEFT_W = 150, PIECES_W = 220, PIECE_H = 48;

const char *const KEYS[] = { "Rename", "Copy worn", "Import", "Delete",
			     "Wear now" };
enum { RENAME, COPY, IMPORT_KEY, DELETE, WEAR, NKEYS };

/* The rows over your gear, then the piece the set has but you do not. */
enum { P_LEAVE, P_OFF, P_GEAR };

struct St {
	struct gear_owned own[GEAR_OWNED];
	int nown, fits, slot;
	bool lost; /* the set's piece is not among them */
	int wait;
} G;

bool same_piece(const struct gear_piece *a, const struct gear_piece *b)
{
	return a->kind == b->kind && a->id == b->id && a->augs == b->augs &&
	       !memcmp(a->aug, b->aug, a->augs * sizeof(a->aug[0]));
}

const struct gear_piece *piece_now(void)
{
	const struct gear_profile *p = gear_profile_now();

	return &p->set[U.set].slot[U.slot];
}

void read_owned(void)
{
	const struct gear_piece *now = piece_now();

	G.wait = OWNED_WAIT;
	G.slot = U.slot;
	G.nown = gear_owned(U.slot, G.own, GEAR_OWNED);
	G.fits = 0;
	G.lost = now->kind == GEAR_ITEM;
	for (int i = 0; i < G.nown; ++i) {
		G.fits += G.own[i].fits;
		if (same_piece(&G.own[i].piece, now))
			G.lost = false;
	}
}

void pick_set(int set)
{
	U.set = set;
	U.list.scroll[MENU_AREA_ROWS] = 0;
	G.wait = 0;
}

/* "Set 4": the first number no set has. */
void new_set(struct gear_profile *p)
{
	char name[GEAR_NAME];
	int i = -1;

	for (int n = p->sets + 1; i < 0 && n <= p->sets + GEAR_SETS; ++n) {
		snprintf(name, sizeof(name), "Set %d", n);
		i = gear_set_add(p, name);
	}
	if (i < 0) {
		say("This job has as many sets as it can hold.");
		return;
	}
	save();
	pick_set(i);
	U.list.scroll[MENU_AREA_SIDE] = 1e6f;
	type_begin(TYPE_SET, name);
}

void delete_set(struct gear_profile *p)
{
	if (gear_set_delete(p, U.set))
		return;
	gear_try_on(-1);
	pick_set(SDL_max(0, SDL_min(U.set, p->sets - 1)));
	save();
}

void press_key(struct gear_profile *p, int k)
{
	struct gear_set *s = &p->set[U.set];
	int spot = T_SET_KEY * KIND + k;
	char t[GEAR_NAME + 32];

	if (k == IMPORT_KEY) {
		import_open();
		return;
	}
	if (U.set >= p->sets)
		return;
	switch (k) {
	case RENAME:
		type_begin(TYPE_SET, s->name);
		break;
	case COPY:
		/* it replaces the set, so a full one asks first */
		if (set_size(s) && !sure(spot))
			break;
		gear_copy_worn(s->slot);
		G.wait = 0;
		save();
		snprintf(t, sizeof(t), "%s is what you wear now.", s->name);
		say(t);
		break;
	case DELETE:
		if (sure(spot))
			delete_set(p);
		break;
	case WEAR:
		if (gear_yields()) {
			say("Off: an addon is changing your gear too.");
			break;
		}
		gear_try_on(U.set);
		say("Worn until you act, or start or stop fighting.");
		break;
	default:
		break;
	}
}

void pick_piece(struct gear_profile *p, int i)
{
	struct gear_piece *s = &p->set[U.set].slot[U.slot];
	struct gear_piece piece = {};

	if (i == P_OFF) {
		piece.kind = GEAR_EMPTY;
	} else if (i >= P_GEAR) {
		i -= P_GEAR + G.lost;
		/* the lost piece's own row changes nothing */
		if (i < 0 || i >= G.nown || G.slot != U.slot)
			return;
		piece = G.own[i].piece;
	}
	piece.order = s->order;
	*s = piece;
	G.wait = 0;
	save();
}

/* --- drawing -------------------------------------------------------------- */

void draw_list(ImDrawList *dl, const struct gear_profile *p, ImVec2 a, ImVec2 b)
{
	float end, scroll;

	panel(dl, a, b);
	end = foot(dl, a, b);
	menu_list_body_key(&U.list, dl, T_NEW_SET * KIND, -1,
			   ImVec2(a.x + P(8), end + P(6)),
			   ImVec2(b.x - P(8), b.y - P(6)), "New set", !p->sets,
			   p->sets == GEAR_SETS);
	b.y = end;
	scroll = menu_list_body_area(&U.list, MENU_AREA_SIDE, a, b,
				     (float)p->sets * P(SIDE_H), false);
	dl->PushClipRect(a, b, true);
	for (int i = 0; i < p->sets; ++i) {
		float y = a.y + (float)i * P(SIDE_H) - scroll;
		char n[8], t[GEAR_NAME * 2 + 4];

		if (y + P(SIDE_H) < a.y || y > b.y)
			continue;
		snprintf(n, sizeof(n), "%d", set_size(&p->set[i]));
		if (U.typing == TYPE_SET && i == U.set)
			snprintf(t, sizeof(t), "%s_", U.typed);
		else
			snprintf(t, sizeof(t), "%s", p->set[i].name);
		side_row(dl, T_SET * KIND + i, ImVec2(a.x, y),
			 ImVec2(b.x, y + P(SIDE_H)), t, n, i == U.set);
	}
	dl->PopClipRect();
	menu_list_body_scrollbar(&U.list, dl, MENU_AREA_SIDE);
}

void slot_cell(ImDrawList *dl, const struct gear_piece *g, int slot, ImVec2 a,
	       ImVec2 b)
{
	bool lit = slot == U.slot, has = g->kind != GEAR_LEAVE;
	int spot = T_SLOT * KIND + slot;
	char t[64];

	if (g->kind == GEAR_ITEM)
		gear_name(GEAR_K_WORN, g->id, t, sizeof(t));
	else
		snprintf(t, sizeof(t), "%s", has ? "Take off" : "Leave");
	mod_tile(dl, a, b,
		 (menu_list_body_pressed(&U.list, spot, -1) ? MOD_KEY_DOWN :
							      0) |
			 (lit ? MOD_KEY_ON : 0));
	menu_list_small(&U.list, dl, ImVec2(a.x + P(6), a.y + P(4)),
			b.x - a.x - P(12), MOD_TEXT_DIM, gear_slot_name(slot));
	wrapped(dl, 11.5f, ImVec2(a.x + P(6), a.y + P(5) + text_h(11)),
		ImVec2(b.x - P(4), b.y - P(2)), has ? MOD_TEXT : MOD_TEXT_OFF,
		t);
	menu_list_body_spot(&U.list, spot, -1, a, b, -1);
}

void draw_set(ImDrawList *dl, const struct gear_profile *p, ImVec2 a, ImVec2 b)
{
	const struct gear_set *s = &p->set[U.set];
	int uses = gear_set_uses(p, U.set);
	float y, end, kw = (b.x - a.x - 2 * P(8) - (NKEYS - 1) * P(6)) / NKEYS;
	char t[GEAR_NAME * 2 + 32];

	panel(dl, a, b);
	if (U.typing == TYPE_SET)
		snprintf(t, sizeof(t), "%s_", U.typed);
	else
		snprintf(t, sizeof(t), "%s \xc2\xb7 used by %d rule%s", s->name,
			 uses, uses == 1 ? "" : "s");
	y = bar(dl, a, b, t, U.typing == TYPE_SET ? "Enter to keep it" : "",
		false);
	end = foot(dl, a, b);
	for (int k = 0; k < GEAR_SLOTS; ++k) {
		ImVec2 ca, cb;
		int slot = grid_cell(k, ImVec2(a.x + P(6), y + P(6)),
				     ImVec2(b.x - P(6), end - P(6)), P(4), &ca,
				     &cb);

		slot_cell(dl, &s->slot[slot], slot, ca, cb);
	}
	for (int k = 0; k < NKEYS; ++k) {
		float x = a.x + P(8) + (float)k * (kw + P(6));
		int spot = T_SET_KEY * KIND + k;

		menu_list_body_key(&U.list, dl, spot, -1, ImVec2(x, end + P(6)),
				   ImVec2(x + kw, b.y - P(6)),
				   U.sure == spot ? "Sure?" : KEYS[k],
				   k == WEAR, k == DELETE && uses);
	}
}

void piece_text(const struct gear_profile *p, const struct gear_owned *o,
		char *out, size_t n)
{
	int in = 0;

	for (int i = 0; i < p->sets; ++i)
		in += same_piece(&p->set[i].slot[U.slot], &o->piece);
	if (!o->fits)
		snprintf(out, n, "%s", o->why);
	else if (in)
		snprintf(out, n, "%sIn %d set%s",
			 o->piece.augs ? "Augmented \xc2\xb7 " : "", in,
			 in == 1 ? "" : "s");
	else
		snprintf(out, n, "%s",
			 o->piece.augs ? "Augmented" : "In no set yet");
}

void piece_row(ImDrawList *dl, int i, ImVec2 a, ImVec2 b, const char *t,
	       const char *help, bool lit, bool dim)
{
	int spot = T_PIECE * KIND + i;

	if (lit || menu_list_body_pressed(&U.list, spot, -1))
		mod_row(dl, a, b);
	mod_text(dl, false, P(13), ImVec2(a.x + P(PAD), a.y + P(8)),
		 b.x - a.x - 2 * P(PAD), dim ? MOD_TEXT_OFF : MOD_TEXT, t);
	menu_list_small(&U.list, dl,
			ImVec2(a.x + P(PAD), b.y - text_h(11) - P(8)),
			b.x - a.x - 2 * P(PAD), MOD_TEXT_DIM, help);
	mod_rule(dl, ImVec2(a.x, b.y - P(1)), ImVec2(b.x, b.y - P(1)));
	menu_list_body_spot(&U.list, spot, -1, a, b, MENU_AREA_ROWS);
}

void draw_pieces(ImDrawList *dl, const struct gear_profile *p, ImVec2 a,
		 ImVec2 b)
{
	const struct gear_piece *now = piece_now();
	int n = P_GEAR + G.lost + G.nown;
	float scroll;
	char t[64], help[96];

	panel(dl, a, b);
	snprintf(t, sizeof(t), "%s \xc2\xb7 %d fit", gear_slot_name(U.slot),
		 G.fits);
	a.y = bar(dl, a, b, t, "", true);
	scroll = menu_list_body_area(&U.list, MENU_AREA_ROWS, a, b,
				     (float)n * P(PIECE_H), false);
	dl->PushClipRect(a, b, true);
	for (int i = 0; i < n; ++i) {
		ImVec2 ra(a.x, a.y + (float)i * P(PIECE_H) - scroll);
		ImVec2 rb(b.x, ra.y + P(PIECE_H));
		int own = i - P_GEAR - G.lost;

		if (rb.y < a.y || ra.y > b.y)
			continue;
		if (i == P_LEAVE) {
			piece_row(dl, i, ra, rb, "Leave as is",
				  "Another rule decides",
				  now->kind == GEAR_LEAVE, false);
		} else if (i == P_OFF) {
			piece_row(dl, i, ra, rb, "Take off", "Empties the slot",
				  now->kind == GEAR_EMPTY, false);
		} else if (own < 0) {
			gear_name(GEAR_K_WORN, now->id, t, sizeof(t));
			piece_row(dl, i, ra, rb, t, "You don't have it", true,
				  true);
		} else {
			const struct gear_owned *o = &G.own[own];

			piece_text(p, o, help, sizeof(help));
			piece_row(dl, i, ra, rb, o->name, help,
				  same_piece(&o->piece, now), !o->fits);
		}
	}
	dl->PopClipRect();
	menu_list_body_scrollbar(&U.list, dl, MENU_AREA_ROWS);
}

} // namespace

void sets_open(int set)
{
	const struct gear_profile *p = gear_profile_now();

	U.set = SDL_clamp(set, 0, SDL_max(0, p->sets - 1));
	G.wait = 0;
	go(SETS);
}

void sets_frame(void)
{
	const struct gear_profile *p = gear_profile_now();

	if (p->sets && (--G.wait <= 0 || G.slot != U.slot))
		read_owned();
}

void sets_draw(ImDrawList *dl, ImVec2 a, ImVec2 b)
{
	const struct gear_profile *p = gear_profile_now();
	float x1 = a.x + P(LEFT_W), x2 = b.x - P(PIECES_W);

	draw_list(dl, p, a, ImVec2(x1, b.y));
	x1 += P(GAP);
	if (!p->sets) {
		panel(dl, ImVec2(x1, a.y), b);
		wrapped(dl, 13, ImVec2(x1 + P(PAD), a.y),
			ImVec2(b.x - P(PAD), a.y + P(50)), MOD_TEXT,
			"No sets yet. A set is what a rule puts on.");
		menu_list_body_key(&U.list, dl, T_SET_KEY * KIND + IMPORT_KEY,
				   -1, ImVec2(x1 + P(PAD), a.y + P(50)),
				   ImVec2(x1 + P(PAD + 180), a.y + P(94)),
				   "Import the game's sets", false, false);
		return;
	}
	draw_set(dl, p, ImVec2(x1, a.y), ImVec2(x2 - P(GAP), b.y));
	draw_pieces(dl, p, ImVec2(x2, a.y), b);
}

void sets_typed(const char *t)
{
	struct gear_profile *p = gear_profile_now();
	int other = gear_set_find(p, t);

	if (!t[0])
		return;
	if (gear_set_rename(p, U.set, t)) {
		say(other >= 0 ? "Another set has that name." :
				 "That name can't be used.");
		return;
	}
	save();
}

void sets_tap(int kind, int i)
{
	struct gear_profile *p = gear_profile_now();

	switch (kind) {
	case T_SET:
		pick_set(i);
		break;
	case T_NEW_SET:
		new_set(p);
		break;
	case T_SLOT:
		U.slot = i;
		U.list.scroll[MENU_AREA_ROWS] = 0;
		break;
	case T_PIECE:
		pick_piece(p, i);
		break;
	case T_SET_KEY:
		press_key(p, i);
		break;
	default:
		break;
	}
}

} // namespace gearui
