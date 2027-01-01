/*
 * Target: a touch replacement for the game's target window, at the top
 * centre of the screen, away from the party list and the keys.
 *
 *  - The target's name over its HP, as the game's window has them. The
 *    name's colour says who has claimed it.
 *  - Red heads at both ends, and "Locked", while locked on.
 *  - While the game asks for a sub-target (<st>, <stpc> and the like) a
 *    second window shows who the line will go to.
 *  - Swipe the window left or right for the next target, as Tab does.
 */
#include <math.h>
#include <stdio.h>
#include <string.h>

#include <SDL3/SDL.h>

#include "imgui.h"

#include "../svc/game.h"
#include "host.h"
#include "mods.h"
#include "ui.hpp"

namespace
{

/* entity_t and target_t (host/addons/game_fields.inc) */
enum : uint32_t {
	ENT_NAME = 0x7c,
	ENT_HPP = 0xec,
	ENT_CLAIM = 0x188, /* the claimer's server id, or 0 */
	ENT_SPAWN_FLAGS = 0x1d0,
	/*
	 * Targets[2]. During a sub-target pick slot 0 is the pick and slot
	 * 1 the target saved when it began; otherwise slot 0 is the target.
	 */
	TGT_ENTRY = 40,
	TGT_INDEX = 0x0,
	TGT_SAVED = 0x52, /* slot 1 holds a saved target */
	TGT_LOCKED = 0x5c, /* bits 0-1 live; 2-3 the lock saved by a pick */
	TGT_PICKING = 0xc4,
};

/* in points */
const float TOP = 14, GAP = 12, SWIPE = 32;

struct Seen {
	bool on;
	char name[25];
	ImU32 ink;
	int hpp;
};

struct St {
	Seen main, sub;
	bool locked = false;
	ImVec2 a, b; /* the card */
	int held = -1;
	float x0 = 0, y0 = 0;
	float pt = 1;
} S;

/* --- reading the game ---------------------------------------------------- */

/* A name's colour, as the game has it over their heads. */
ImU32 name_ink(uint32_t ent)
{
	uint32_t flags = xi_game_rd32(ent + ENT_SPAWN_FLAGS);
	uint32_t claim = xi_game_rd32(ent + ENT_CLAIM);

	if (flags & 0x01) /* a player */
		return MOD_TEXT;
	if (!(flags & 0x10)) /* not a monster */
		return MOD_TEXT_GOOD;
	if (!claim)
		return IM_COL32(254, 254, 192, 255);
	for (uint32_t i = 0; i < 18; ++i) {
		uint32_t p = xi_game_party_member(i);

		if (p && xi_game_rd8(p + 0x7a) &&
		    xi_game_rd32(p + 0x18) == claim)
			return MOD_TEXT_BAD;
	}
	return IM_COL32(254, 128, 254, 255);
}

void read_entry(Seen *s, uint32_t t, int slot)
{
	uint32_t index =
		xi_game_rd32(t + (uint32_t)slot * TGT_ENTRY + TGT_INDEX);
	uint32_t ent = index ? xi_game_entity(index) : 0;

	memset(s, 0, sizeof(*s));
	if (!ent)
		return;
	s->on = true;
	xi_game_rd(ent + ENT_NAME, s->name, 24);
	s->name[24] = 0;
	s->ink = name_ink(ent);
	s->hpp = xi_game_rd8(ent + ENT_HPP);
}

/* --- drawing ------------------------------------------------------------- */

float P(float points)
{
	return points * S.pt;
}

/* One red head of a locked target's window, x0 to x1. */
void lock_head(ImDrawList *dl, float x0, float x1, float y0, float y1)
{
	static const struct {
		float at;
		ImU32 col;
	} RED[] = {
		{ 0, IM_COL32(168, 30, 18, 255) },
		{ 0.3f, IM_COL32(238, 90, 44, 255) },
		{ 0.5f, IM_COL32(138, 36, 20, 255) },
		{ 0.68f, IM_COL32(216, 52, 30, 255) },
		{ 1, IM_COL32(168, 30, 18, 255) },
	};

	for (int i = 0; i < 4; ++i) {
		ImU32 t = RED[i].col, f = RED[i + 1].col;

		dl->AddRectFilledMultiColor(
			ImVec2(x0, y0 + (y1 - y0) * RED[i].at),
			ImVec2(x1, y0 + (y1 - y0) * RED[i + 1].at), t, t, f, f);
	}
	dl->AddRect(ImVec2(x0, y0), ImVec2(x1, y1), IM_COL32(26, 5, 3, 255), 0,
		    0, P(1));
}

void draw_lock(ImDrawList *dl, ImVec2 a, ImVec2 b)
{
	float hw = P(mod_phone() ? 9 : 11), size = P(10), t = P(4);
	float cx = (a.x + b.x) / 2, tw = mod_label_w(size, "Locked");

	lock_head(dl, a.x - hw, a.x, a.y, b.y);
	lock_head(dl, b.x, b.x + hw, a.y, b.y);
	mod_label(dl, size, ImVec2(cx - tw / 2, b.y - size / 2), MOD_RED,
		  "Locked");
	for (float side = -1; side <= 1; side += 2) {
		float x = cx + side * (tw / 2 + P(6));

		dl->AddTriangleFilled(ImVec2(x, b.y - t), ImVec2(x, b.y + t),
				      ImVec2(x + side * 2 * t, b.y), MOD_RED);
	}
}

/* A target's window, as the game lays it out: the name, then its HP. */
void draw_seen(ImDrawList *dl, const Seen *s, ImVec2 a, ImVec2 b, float u)
{
	float w = b.x - a.x;

	mod_window(dl, a, b);
	mod_gauge(dl, ImVec2(a.x + w * 0.27f, a.y + 17.5f * u),
		  ImVec2(a.x + w * 0.95f, a.y + 22.5f * u), (float)s->hpp / 100,
		  MOD_GAUGE_HP);
	mod_label(dl, 8.9f * u, ImVec2(a.x + 4 * u, a.y + 5 * u), s->ink,
		  s->name, w - 8 * u);
}

void draw(float w, float h)
{
	ImDrawList *dl = ImGui::GetForegroundDrawList();
	float u, cw, ch, y;

	(void)h;
	S.pt = mod_points(w);
	if (!xi_game_char() || (!S.main.on && !S.sub.on)) {
		mods_set_hits(&MOD_TARGET, NULL, 0);
		return;
	}
	cw = P(mod_phone() ? 150 : 180);
	u = cw / 112;
	ch = 29 * u;
	y = P(TOP);
	S.a = ImVec2((w - cw) / 2, y);
	S.b = ImVec2(S.a.x + cw, y + ch);
	if (S.main.on) {
		draw_seen(dl, &S.main, S.a, S.b, u);
		if (S.locked)
			draw_lock(dl, S.a, S.b);
		y += ch + P(GAP);
	}
	if (S.sub.on) {
		ImVec2 a(S.a.x, y);

		S.b.y = y + ch;
		draw_seen(dl, &S.sub, a, S.b, u);
		mod_arrow(dl, ImVec2(a.x - P(2), y + ch / 2));
	}

	struct mod_rect hit = { S.a.x, S.a.y, S.b.x - S.a.x, S.b.y - S.a.y };
	mods_set_hits(&MOD_TARGET, &hit, 1);
}

/* --- touch --------------------------------------------------------------- */

void pointer(int id, int phase, float x, float y)
{
	if (phase == MOD_DOWN) {
		if (S.held < 0)
			S.held = id, S.x0 = x, S.y0 = y;
		return;
	}
	if (id != S.held || phase == MOD_MOVE)
		return;
	S.held = -1;
	if (phase == MOD_CANCEL)
		return;
	float dx = x - S.x0;
	if (fabsf(dx) >= P(SWIPE) && fabsf(dx) > fabsf(y - S.y0))
		mods_press_key(SDL_SCANCODE_TAB); /* the game's next target */
}

/* --- the mod ------------------------------------------------------------- */

void on(int on)
{
	if (!on)
		S.held = -1;
}

/*
 * <stpt>, <stal> and the party menus pick from the party list, not the
 * target manager: show the party list's cursor row as the pick.
 */
void party_pick(Seen *s)
{
	int row, lo, hi;
	uint32_t p;

	if (!mods_party_pick(&row, &lo, &hi) || row < 0 || row >= 18)
		return;
	p = xi_game_party_member((uint32_t)row);
	if (!p)
		return;
	memset(s, 0, sizeof(*s));
	s->on = true;
	s->ink = MOD_TEXT;
	xi_game_rd(p + 0x06, s->name, 18);
	s->name[18] = 0;
	s->hpp = xi_game_rd8(p + 0x30);
}

void frame(void)
{
	uint32_t t = xi_game_char() ? xi_game_target() : 0;

	if (!t) {
		S.main.on = S.sub.on = false;
		return;
	}
	if (xi_game_rd32(t + TGT_PICKING)) {
		if (xi_game_rd8(t + TGT_SAVED))
			read_entry(&S.main, t, 1);
		else
			S.main.on = false;
		read_entry(&S.sub, t, 0);
	} else {
		read_entry(&S.main, t, 0);
		S.sub.on = false;
	}
	party_pick(&S.sub);
	S.locked = (xi_game_rd32(t + TGT_LOCKED) & 3) != 0;
}

} // namespace

extern "C" const struct mod MOD_TARGET = {
	"target",
	"Target",
	"A touch target card at the top of the screen. Turns off the game's target window.",
	1u << MOD_BLOCK_TARGET,
	on,
	frame,
	draw,
	pointer,
	NULL,
};
