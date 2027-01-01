/* What the mods draw with. See ui.hpp. */
#include <stdlib.h>
#include <string.h>

#include <unordered_map>

#include <SDL3/SDL.h>

#include "../svc/draw.h"
#include "../svc/game.h"
#include "host.h"
#include "mods.h"
#include "../svc/res.h"
#include "ui.hpp"

/* points: the keys' sizes on a phone, and on a tablet */
struct Sizes {
	float right, foot; /* from the screen's edges */
	float key_w, block_w;
	float tile_w, tile_h;
	float side_gap; /* from the Menu column to the block */
};
static const Sizes PHONE = { 4, 14, 56, 324, 48, 42, 72 };
static const Sizes TABLET = { 12, 24, 78, 388, 60, 53, 12 };
static const float TAP = 44, TILE_GAP = 4, ROW_GAP = 10;

static const Sizes *sizes(void)
{
	return mod_phone() ? &PHONE : &TABLET;
}

float mod_margin(void)
{
	return sizes()->right * mod_unit();
}

ModBox mod_command_block(float w, float h)
{
	const Sizes *z = sizes();
	float pt = mod_points(w), right = w - z->right * pt;
	float foot = h - z->foot * pt;
	float tall = 2 * z->tile_h + TILE_GAP + ROW_GAP;

	return { ImVec2(right - z->block_w * pt,
			foot - mod_key_h() - tall * pt),
		 ImVec2(right, foot) };
}

ModBox mod_side_key(float w, float h, int slot)
{
	const Sizes *z = sizes();
	ModBox block = mod_command_block(w, h);
	float pt = mod_points(w), kw = z->key_w * pt, tap = TAP * pt, x, cy;

	if (slot <= MOD_SIDE_CANCEL) {
		x = block.a.x - z->side_gap * pt - kw;
		cy = block.b.y - mod_key_h() / 2 -
		     (float)(MOD_SIDE_CANCEL - slot) * tap;
	} else {
		x = block.b.x -
		    (float)(MOD_SIDE_EQUIP - slot + 1) * (kw + 8 * pt) + 8 * pt;
		cy = block.a.y - ROW_GAP * pt - mod_key_h() / 2;
	}
	return { ImVec2(x, cy - tap / 2), ImVec2(x + kw, cy + tap / 2) };
}

float mod_points(float w)
{
	return draw_points((uint32_t)w);
}

void mod_text(ImDrawList *dl, int font, float size, ImVec2 at, float w,
	      ImU32 col, const char *t, bool centre)
{
	ImFont *f = mod_font(font);
	ImVec2 sz = f->CalcTextSizeA(size, FLT_MAX, 0, t);
	float rim = 2 * mod_unit();

	if (sz.x > w && sz.x > 0) {
		size = SDL_max(size * w / sz.x, size * 0.75f);
		sz = f->CalcTextSizeA(size, FLT_MAX, 0, t);
	}
	if (centre && sz.x < w)
		at.x += (w - sz.x) / 2;
	ImVec4 clip(at.x - rim, at.y - rim, at.x + w + rim,
		    at.y + sz.y + 2 * rim);
	mod_put(dl, f, size, at, col, t, NULL, 0, &clip);
}

void mod_zone_name(uint32_t id, char *out, size_t n)
{
	const ResZone *z = res_zone(id);
	int l = xi_game_language() == 0 ? 1 : 0;
	const char *name = NULL;

	if (z)
		name = z->name[l] && z->name[l][0] ? z->name[l] : z->name[!l];
	res_utf8(name ? name : "", (size_t)-1, out, n, 0);
}

/* player_t and statusiconsentry_t (host/addons/game_fields.inc) */
enum : uint32_t {
	PL_STATUS_ICONS = 0x2cc, /* i16[32], with the timers below */
	PL_STATUS_TIMERS = 0x30c, /* u32[32], 1/60 s on the game clock */
	PL_BUFFS = 0x3f8, /* i16[32], what the game's buff window shows */
	PL_LOADED = 0x1ec, /* bit 0x10: the timers are valid */
	SI_SIZE = 0x30,
};

static int buffs_self(int16_t out[32], int secs[32])
{
	uint32_t pl = xi_game_player();
	double now;
	int n = 0;

	if (!pl)
		return 0;
	now = xi_game_rd8(pl + PL_LOADED) & 0x10 ? mods_game_seconds() : -1;
	for (int i = 0; i < 32; ++i) {
		int16_t id = (int16_t)xi_game_rd16(pl + PL_BUFFS + 2 * i);
		uint32_t t;

		if (id <= 0)
			continue;
		secs[n] = -1;
		if (now >= 0 &&
		    (int16_t)xi_game_rd16(pl + PL_STATUS_ICONS + 2 * i) == id) {
			t = xi_game_rd32(pl + PL_STATUS_TIMERS + 4 * i);
			if (t != 0x7fffffffu)
				secs[n] =
					(int)(((double)t - now * 60 + 59) / 60);
		}
		out[n++] = id;
	}
	return n;
}

int mod_buffs(int self, uint32_t server_id, int16_t out[32], int secs[32])
{
	uint32_t t = xi_game_party_icons();
	int16_t ids[32];
	int n = 0;

	if (self)
		return buffs_self(out, secs);
	if (!t || !server_id)
		return 0;
	/* matched by server id, as the game does, not by slot */
	for (uint32_t e = 0; e < 5; ++e) {
		if (xi_game_rd32(t + e * SI_SIZE) != server_id)
			continue;
		if (!xi_game_party_member_icons(e, ids))
			return 0;
		for (int i = 0; i < 32; ++i)
			if (ids[i] != 0xff) {
				secs[n] = -1;
				out[n++] = ids[i];
			}
		return n;
	}
	return 0;
}

/* An icon as a texture; 1 if it failed, so it is not tried again. */
static uint32_t icon_texture(int ok, ResIcon *ic)
{
	uint8_t *rgba = ok ? res_icon_rgba(ic) : NULL;
	int h = ic->height < 0 ? -ic->height : ic->height;
	uint32_t t = rgba ? xi_gui_texture_memory(rgba,
						  (size_t)ic->width * h * 4,
						  ic->width, h, 0, NULL, NULL) :
			    0;

	free(rgba);
	res_icon_free(ic);
	return t ? t : 1;
}

ImTextureID mod_status_icon(int id)
{
	/* textures by id; 1 marks one that failed to load */
	static uint32_t tex[1024];
	uint32_t *t;

	if (id <= 0 || id >= 1024)
		return 0;
	t = &tex[id];
	if (!*t) {
		ResIcon ic;

		memset(&ic, 0, sizeof(ic));
		*t = icon_texture(res_status_icon((uint32_t)id, &ic), &ic);
	}
	return *t > 1 ? (ImTextureID)(uintptr_t)*t : 0;
}

ImTextureID mod_item_icon(uint32_t id)
{
	/* item ids go up to 0xffff */
	static std::unordered_map<uint32_t, uint32_t> tex;

	if (!id || id >= 0xffff)
		return 0;
	uint32_t &t = tex[id];
	if (!t) {
		ResIcon ic;

		memset(&ic, 0, sizeof(ic));
		t = icon_texture(res_item_icon(id, &ic), &ic);
	}
	return t > 1 ? (ImTextureID)(uintptr_t)t : 0;
}
