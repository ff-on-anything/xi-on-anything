/*
 * The gear rules' keys in play: one per mode, the weapon lock, and one that
 * opens the rules. A tap flips a key to its next value. Its edge is bright
 * while it is not on its first value. Under them, the last action and the
 * sets that went on for it, for a few seconds.
 *
 * They start at the top, in the middle or beside the target card, clear of
 * the game's status icons and cast bar on the left. Drag them to move them:
 * the place and whether they show are kept in [gear] of mods.cfg.
 */
#include <math.h>
#include <stdio.h>

#include <SDL3/SDL.h>

#include "gearpage.h"
#include "gearui.hpp"
#include "mods.h"
#include "../svc/game.h"

extern "C" {
#include "../svc/config.h"
}

namespace gearui
{

namespace
{

enum { WEAPONS = GEAR_MODES, OPEN, NKEYS };
#define SECTION "gear"
/* points */
const float LEFT = 58, TOP = 14, MIN_W = 68, MAX_W = 140, SPACE = 6, SLOP = 8,
	    TARGET_W = 300, CHAT_W = 324, CHAT_H = 104, NOTE_H = 26;
const float NOTE_MS = 5000, FADE_MS = 1000;

struct Key {
	int id;
	float x, y, w; /* from the block's corner */
	char name[GEAR_NAME * 2], value[GEAR_NAME * 2];
	bool bright;
};

struct St {
	bool loaded, shown;
	bool moved; /* by the player, to x, y in points */
	float x, y;
	Key keys[NKEYS];
	int n;
	float pt, ax, ay, w, h; /* the block, in the addons' pixels */
	int held; /* the pointer, or -1 */
	int press; /* a key's id */
	bool dragging;
	float x0, y0, from_x, from_y;
} K = {};

float Pt(float points)
{
	return points * K.pt;
}

void load(void)
{
	if (K.loaded)
		return;
	K.loaded = true;
	K.held = -1;
	K.shown = config_get_int(SECTION, "keys", 1) != 0;
	K.x = config_get_float(SECTION, "keys_x", -1);
	K.y = config_get_float(SECTION, "keys_y", -1);
	K.moved = K.x >= 0 && K.y >= 0;
}

void add(int id, const char *name, const char *value, bool bright)
{
	Key *k = &K.keys[K.n++];
	float w;

	k->id = id;
	k->bright = bright;
	SDL_utf8strlcpy(k->name, name, sizeof(k->name));
	SDL_utf8strlcpy(k->value, value, sizeof(k->value));
	SDL_strupr(k->name);
	SDL_strupr(k->value);
	w = SDL_max(mod_font(1)->CalcTextSizeA(Pt(10), FLT_MAX, 0, k->name).x,
		    mod_font(1)->CalcTextSizeA(Pt(12), FLT_MAX, 0, k->value).x);
	k->w = SDL_clamp(w + Pt(16), Pt(MIN_W), Pt(MAX_W));
}

void fill(const struct gear_profile *p)
{
	bool locked = (p->locks & GEAR_WEAPONS) == GEAR_WEAPONS;
	bool on = p->on && !gear_yields();

	K.n = 0;
	for (int i = 0; i < p->modes; ++i) {
		const struct gear_mode *m = &p->mode[i];

		if (m->count)
			add(i, m->name, m->value[m->now], m->now != 0);
	}
	add(WEAPONS, "Weapons", locked ? "Locked" : "Free", locked);
	add(OPEN, "Gear", on ? "Rules" : "Off", false);
}

/* Lays the keys out in rows, and finds where the block goes. */
void place(float w, float h)
{
	/* the target card holds the top centre: this is the room beside it */
	bool card = mods_blocks(MOD_BLOCK_TARGET) != 0;
	float side = (w - Pt(TARGET_W)) / 2 - Pt(SPACE);
	float x = 0, y = 0, room = w - 2 * Pt(LEFT);

	if (!K.moved && card)
		room = SDL_max(side - Pt(LEFT), Pt(MAX_W));
	K.w = 0;
	for (int i = 0; i < K.n; ++i) {
		Key *k = &K.keys[i];

		if (x > 0 && x + k->w > room) {
			x = 0;
			y += Pt(KEY_H + SPACE);
		}
		k->x = x;
		k->y = y;
		x += k->w + Pt(SPACE);
		K.w = SDL_max(K.w, x - Pt(SPACE));
	}
	K.h = y + Pt(KEY_H);
	if (K.moved) {
		K.ax = Pt(K.x);
		K.ay = Pt(K.y);
	} else {
		K.ax = card ? side - K.w : (w - K.w) / 2;
		/* the chat's newest lines hold the top left */
		K.ay = Pt(mods_blocks(MOD_BLOCK_CHAT_LOG) && K.ax < Pt(CHAT_W) ?
				  CHAT_H :
				  TOP);
	}
	K.ax = SDL_clamp(K.ax, 0.0f, SDL_max(0.0f, w - K.w));
	K.ay = SDL_clamp(K.ay, 0.0f, SDL_max(0.0f, h - K.h));
}

ImU32 fade(ImU32 col, float alpha)
{
	return (col & ~IM_COL32_A_MASK) |
	       (ImU32)((float)(col >> IM_COL32_A_SHIFT) * alpha)
		       << IM_COL32_A_SHIFT;
}

void draw_note(ImDrawList *dl, float h)
{
	const char *action, *sets;
	int64_t ms = gear_last(&action, &sets);
	float alpha, x = K.ax, y = K.ay + K.h + Pt(SPACE), aw, sw;

	if (ms < 0 || (float)ms >= NOTE_MS + FADE_MS)
		return;
	alpha = SDL_min(1.0f, (NOTE_MS + FADE_MS - (float)ms) / FADE_MS);
	if (y + Pt(NOTE_H) > h)
		y = K.ay - Pt(SPACE + NOTE_H);
	aw = mod_font(1)->CalcTextSizeA(Pt(11), FLT_MAX, 0, action).x;
	sw = mod_font(0)->CalcTextSizeA(Pt(12), FLT_MAX, 0, sets).x;
	if (alpha >= 1)
		mod_field(dl, ImVec2(x, y),
			  ImVec2(x + aw + sw + Pt(28), y + Pt(NOTE_H)));
	mod_text(dl, true, Pt(11), ImVec2(x + Pt(10), y + Pt(7)), aw + 1,
		 fade(MOD_TEXT_DIM, alpha), action);
	mod_text(dl, false, Pt(12), ImVec2(x + aw + Pt(18), y + Pt(6)), sw + 1,
		 fade(MOD_TEXT, alpha), sets);
}

const Key *key_at(float x, float y)
{
	for (int i = 0; i < K.n; ++i) {
		const Key *k = &K.keys[i];
		float kx = K.ax + k->x, ky = K.ay + k->y;

		if (x >= kx && x < kx + k->w && y >= ky && y < ky + Pt(KEY_H))
			return k;
	}
	return NULL;
}

void press(int id)
{
	struct gear_profile *p = gear_profile_now();

	if (!p)
		return;
	if (id == OPEN) {
		gear_page_open(0);
	} else if (id == WEAPONS) {
		flip_weapons(p);
	} else if (id < p->modes && p->mode[id].count) {
		struct gear_mode *m = &p->mode[id];

		m->now = (uint8_t)((m->now + 1) % m->count);
	}
}

} // namespace

bool keys_shown(void)
{
	load();
	return K.shown;
}

void keys_show(bool on)
{
	load();
	K.shown = on;
	config_set_int(SECTION, "keys", on);
}

void keys_draw(float w, float h)
{
	const struct gear_profile *p = gear_profile_now();
	ImDrawList *dl = ImGui::GetForegroundDrawList();
	struct mod_rect hits[NKEYS];

	if (!keys_shown() || !p || !xi_game_char() || mods_sheet_up()) {
		K.held = -1;
		mods_set_hits(&MOD_GEAR, NULL, 0);
		return;
	}
	K.pt = mod_points(w);
	fill(p);
	place(w, h);
	for (int i = 0; i < K.n; ++i) {
		const Key *k = &K.keys[i];
		ImVec2 a(K.ax + k->x, K.ay + k->y);
		ImVec2 b(a.x + k->w, a.y + Pt(KEY_H));
		bool down = K.held >= 0 && !K.dragging && K.press == k->id;

		mod_tile(dl, a, b,
			 (down ? MOD_KEY_DOWN : 0) |
				 (k->bright ? MOD_KEY_ON : 0));
		mod_text(dl, true, Pt(10), ImVec2(a.x + Pt(4), a.y + Pt(8)),
			 k->w - Pt(8), MOD_TEXT_DIM, k->name, true);
		mod_text(dl, true, Pt(12), ImVec2(a.x + Pt(4), a.y + Pt(23)),
			 k->w - Pt(8), MOD_TEXT, k->value, true);
		hits[i] = mod_rect{ a.x, a.y, k->w, Pt(KEY_H) };
	}
	draw_note(dl, h);
	mods_set_hits(&MOD_GEAR, hits, K.n);
}

void keys_pointer(int id, int phase, float x, float y)
{
	const Key *k;

	if (phase == MOD_DOWN) {
		k = key_at(x, y);
		if (K.held >= 0 || !k)
			return;
		K.held = id;
		K.press = k->id;
		K.dragging = false;
		K.x0 = x;
		K.y0 = y;
		K.from_x = K.ax;
		K.from_y = K.ay;
		return;
	}
	if (K.held != id)
		return;
	if (fabsf(x - K.x0) > Pt(SLOP) || fabsf(y - K.y0) > Pt(SLOP))
		K.dragging = true;
	if (K.dragging && phase != MOD_CANCEL) {
		K.moved = true;
		K.x = SDL_max(0.0f, K.from_x + x - K.x0) / K.pt;
		K.y = SDL_max(0.0f, K.from_y + y - K.y0) / K.pt;
	}
	if (phase == MOD_MOVE)
		return;
	K.held = -1;
	if (K.dragging) {
		config_set_float(SECTION, "keys_x", K.x);
		config_set_float(SECTION, "keys_y", K.y);
	} else if (phase == MOD_UP) {
		k = key_at(x, y);
		if (k && k->id == K.press)
			press(k->id);
	}
}

} // namespace gearui
