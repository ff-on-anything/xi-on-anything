/*
 * Party: a touch replacement for the game's party and alliance lists.
 *
 *  - Your party is one window in the top right corner, you first, laid
 *    out as the game's: name, HP, TP and MP, two bars, and a dot by the
 *    leader.
 *  - The other two parties of an alliance have a window each: above yours
 *    on a tablet, narrow and to its left on a phone.
 *  - Windows that would reach the keys on the right move clear of them.
 *  - Tap a row to target that member, as F1-F6 do. While the game waits
 *    for a party pick (<stpt>, <stal>, the party menus) the game's cursor
 *    row is lit, a tap picks, and Cancel cancels.
 *
 * A party invite is a card in the middle of the screen, with the game's
 * line for it and Yes / No, in place of the game's window. The title
 * says only Party: the game's line says what is asked. Over an open sheet
 * it is a prompt that takes every tap. Escape leaves it up: the game's
 * window answers only Yes or No (2026-12-03 0x10207ae0).
 * XI_MODS_FAKE_INVITE=1 shows a sample card; its keys only close it.
 * XI_MODS_FAKE_ALLIANCE=18 fills that many rows with sample members.
 */
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include <SDL3/SDL.h>

#include "imgui.h"

#include "../svc/game.h"
#include "host.h"
#include "mods.h"
#include "../svc/res.h"
#include "ui.hpp"

namespace
{

/* partymember_t (host/addons/game_fields.inc) */
enum : uint32_t {
	PM_SIZE = 0x7c,
	PM_NAME = 0x06,
	PM_SERVER_ID = 0x18,
	PM_TARGET_INDEX = 0x1c,
	PM_HP = 0x24,
	PM_MP = 0x28,
	PM_TP = 0x2c,
	PM_HPP = 0x30,
	PM_MPP = 0x31,
	PM_ACTIVE = 0x7a,
	/* allianceinfo_t: the leaders' server ids */
	AL_LEADER = 0x0,
	AL_PARTY_LEADER = 0x4, /* one for each party */
};

enum { NMEMBERS = 18 };

struct Member {
	bool active;
	bool near; /* has an entity: in the zone and in range */
	bool leads, leads_all; /* the party, the alliance */
	char name[19];
	uint32_t index;
	int hp, mp, tp, hpp, mpp;
};

/* in points */
const float TOP = 14, GAP = 4, NARROW_W = 62, CARD_W = 340, KEY_H = 44;

enum Kind { K_NONE, K_ROW, K_CANCEL, K_YES, K_NO };

struct Spot {
	Kind kind;
	int row; /* party row 0-17 */
	ImVec2 a, b;
};

struct St {
	Member m[NMEMBERS];
	uint32_t target = 0xffffffffu; /* the current target's index */
	bool pick = false;
	int pick_row = 0, pick_lo = 0, pick_hi = 0;
	/* a party invite the game waits on */
	int fake_rows = 0;
	bool invite = false, fake_invite = false, modal = false;
	char inviter[17] = "", invite_line[160] = "";
	Spot spots[NMEMBERS + 4];
	int nspots = 0;
	Spot press = {};
	int held = -1;
	float pt = 1;
} S;

/* --- reading the game ---------------------------------------------------- */

void sample_member(Member *m, int i)
{
	m->active = true;
	m->near = i != 4;
	m->leads = i % 6 == 0;
	snprintf(m->name, sizeof(m->name), "Member%d", i + 1);
	m->hpp = 100 - i % 6 * 18;
	m->mpp = 100 - i % 6 * 12;
	m->hp = 25 * m->hpp;
	m->mp = 9 * m->mpp;
	m->tp = 500 * (i % 6);
}

void read_party(void)
{
	uint32_t t = xi_game_target(), all = xi_game_alliance();

	S.target = t ? xi_game_rd32(t) : 0xffffffffu;
	for (int i = 0; i < NMEMBERS; ++i) {
		uint32_t p = xi_game_party_member((uint32_t)i);
		Member *m = &S.m[i];

		memset(m, 0, sizeof(*m));
		if (!p || !xi_game_rd8(p + PM_ACTIVE)) {
			if (i < S.fake_rows)
				sample_member(m, i);
			continue;
		}
		xi_game_rd(p + PM_NAME, m->name, 18);
		m->name[18] = 0;
		if (!m->name[0])
			continue;
		m->active = true;
		m->index = xi_game_rd32(p + PM_TARGET_INDEX);
		m->near = m->index && xi_game_entity(m->index) != 0;
		m->hp = (int)xi_game_rd32(p + PM_HP);
		m->mp = (int)xi_game_rd32(p + PM_MP);
		m->tp = (int)xi_game_rd32(p + PM_TP);
		m->hpp = xi_game_rd8(p + PM_HPP);
		m->mpp = xi_game_rd8(p + PM_MPP);
		uint32_t id = xi_game_rd32(p + PM_SERVER_ID);
		uint32_t party = AL_PARTY_LEADER + (uint32_t)i / 6 * 4;

		if (all && id) {
			m->leads = xi_game_rd32(all + party) == id;
			m->leads_all = xi_game_rd32(all + AL_LEADER) == id;
		}
	}
	S.pick = mods_party_pick(&S.pick_row, &S.pick_lo, &S.pick_hi) != 0;
}

/* The game's line has a %s for the inviter. */
void invite_line(const char *fmt)
{
	char raw[160], line[160];
	const char *at = strstr(fmt, "%s");

	if (!at) {
		snprintf(raw, sizeof(raw), "%s", fmt);
	} else {
		snprintf(raw, sizeof(raw), "%.*s%s%s", (int)(at - fmt), fmt,
			 S.inviter, at + 2);
	}
	res_utf8(raw, (size_t)-1, line, sizeof(line), 0);
	snprintf(S.invite_line, sizeof(S.invite_line), "%s", line);
}

void read_invite(void)
{
	char fmt[160];

	if (S.fake_invite) {
		S.invite = true;
		snprintf(S.inviter, sizeof(S.inviter), "Aerith");
		snprintf(S.invite_line, sizeof(S.invite_line),
			 "Aerith invites you to join a party.");
		return;
	}
	S.invite = mods_party_invite(S.inviter, sizeof(S.inviter), fmt,
				     sizeof(fmt)) != 0;
	if (!S.invite)
		return;
	invite_line(fmt);
	/* no line from this build: the name alone */
	if (!S.invite_line[0])
		snprintf(S.invite_line, sizeof(S.invite_line), "%s", S.inviter);
}

/* --- drawing ------------------------------------------------------------- */

float P(float points)
{
	return points * S.pt;
}

void spot(Kind k, int row, ImVec2 a, ImVec2 b)
{
	if (S.nspots < (int)(sizeof(S.spots) / sizeof(S.spots[0])))
		S.spots[S.nspots++] = Spot{ k, row, a, b };
}

bool can_pick(int row)
{
	return !S.pick || (row >= S.pick_lo && row < S.pick_hi);
}

/* The shared start of a row: what it is lit by, its name, its spot. */
ImU32 row_ground(ImDrawList *dl, int row, ImVec2 a, ImVec2 b)
{
	const Member *m = &S.m[row];
	bool lit = S.pick ? S.pick_row == row :
			    m->index && m->index == S.target;

	if (S.held >= 0 && S.press.kind == K_ROW && S.press.row == row)
		mod_row(dl, a, b);
	if (lit)
		mod_arrow(dl, ImVec2(a.x - P(1), (a.y + b.y) / 2));
	spot(K_ROW, row, a, b);
	return !m->near || !can_pick(row) ? IM_COL32(210, 208, 220, 204) :
	       lit			  ? MOD_TEXT_LIT :
					    MOD_TEXT;
}

void number(ImDrawList *dl, float size, float right, float y, ImU32 col, int n)
{
	char buf[16];

	snprintf(buf, sizeof(buf), "%d", n);
	mod_label(dl, size, ImVec2(right - mod_label_w(size, buf), y), col,
		  buf);
}

/*
 * A row of your party. Places are in the game's own units, 112 of them
 * across the window.
 */
void draw_row(ImDrawList *dl, int row, ImVec2 a, ImVec2 b, float u)
{
	const Member *m = &S.m[row];
	ImU32 name = row_ground(dl, row, a, b);
	float x = a.x + 3 * u, w = b.x - a.x - 6 * u, size = 8.9f * u;

	if (m->leads) {
		ImVec2 c(x - 1.2f * u, a.y + 12.8f * u);

		dl->AddCircleFilled(c, 3.2f * u, IM_COL32_BLACK);
		dl->AddCircleFilled(c, 2.4f * u,
				    m->leads_all ?
					    IM_COL32_WHITE :
					    IM_COL32(253, 240, 106, 255));
	}
	if (m->near || row == 0) {
		mod_gauge(dl, ImVec2(x + w * 0.25f, a.y + 6.6f * u),
			  ImVec2(x + w * 0.92f, a.y + 11.6f * u),
			  (float)m->hpp / 100, MOD_GAUGE_HP);
		mod_gauge(dl, ImVec2(x + w * 0.46f, a.y + 15.6f * u),
			  ImVec2(x + w * 0.97f, a.y + 19.2f * u),
			  (float)m->mpp / 100, MOD_GAUGE_MP);
		number(dl, size, x + w * 0.82f, a.y, mod_hp_ink(m->hpp), m->hp);
		number(dl, size, x + w * 0.29f, a.y + 9.4f * u,
		       m->tp >= 1000 ? MOD_TEXT_LIT : MOD_TEXT_DIM, m->tp);
		number(dl, size, x + w * 0.91f, a.y + 9.4f * u,
		       mod_hp_ink(m->mpp), m->mp);
	}
	mod_label(dl, size, ImVec2(x, a.y), name, m->name, w * 0.58f);
}

/* A row of another party: the game has no more than this for them. */
void draw_far_row(ImDrawList *dl, int row, ImVec2 a, ImVec2 b, float u)
{
	const Member *m = &S.m[row];
	ImU32 name = row_ground(dl, row, a, b);
	float w = b.x - a.x, size = 8.9f * u;
	bool narrow = mod_phone();

	if (m->near)
		mod_gauge(dl,
			  ImVec2(a.x + w * (narrow ? 0.05f : 0.25f),
				 a.y + 9 * u),
			  ImVec2(a.x + w * 0.95f, a.y + 13 * u),
			  (float)m->hpp / 100, MOD_GAUGE_HP);
	if (m->near && !narrow)
		number(dl, size, a.x + w * 0.82f, a.y, mod_hp_ink(m->hpp),
		       m->hp);
	mod_label(dl, size, ImVec2(a.x + 2 * u, a.y), name, m->name,
		  w * (narrow ? 0.95f : 0.58f));
}

void card_key(ImDrawList *dl, Kind k, ImVec2 a, ImVec2 b, const char *t)
{
	bool down = S.held >= 0 && S.press.kind == k;

	mod_key(dl, a, b, t, down ? MOD_KEY_DOWN : 0);
	spot(k, 0, a, b);
}

/*
 * In the middle, above the action row and clear of the rail. Over an open
 * sheet it is a prompt: the screen dims and only its keys answer.
 */
void draw_invite(ImDrawList *dl, float w, float h)
{
	ImFont *f = mod_font(0);
	float cw = P(CARD_W), pad = P(16), tw = cw - 2 * pad, y;
	ImVec2 ts = f->CalcTextSizeA(P(15), FLT_MAX, tw, S.invite_line);
	float ch = pad + ts.y + P(16) + P(KEY_H) + pad;
	ImVec2 a((w - cw) / 2, (S.modal ? h * 0.5f : h * 0.32f) - ch / 2);
	ImVec2 b(a.x + cw, a.y + ch);
	float kw = (tw - P(GAP) * 2) / 2;

	if (S.modal) {
		dl->AddRectFilled(ImVec2(0, 0), ImVec2(w, h), MOD_SCRIM);
		S.nspots = 0;
	}
	mod_window(dl, a, b, "Party", MOD_WIN_DENSE);
	y = a.y + pad;
	mod_put(dl, f, P(15), ImVec2(a.x + pad, y), MOD_TEXT, S.invite_line,
		NULL, tw);
	y += ts.y + P(16);
	card_key(dl, K_YES, ImVec2(a.x + pad, y),
		 ImVec2(a.x + pad + kw, y + P(KEY_H)), "Yes");
	card_key(dl, K_NO, ImVec2(b.x - pad - kw, y),
		 ImVec2(b.x - pad, y + P(KEY_H)), "No");
}

/* The members of one of the three parties: their rows, and how many. */
int party_rows(int party, int rows[6])
{
	int n = 0;

	for (int i = party * 6; i < party * 6 + 6; ++i)
		if (S.m[i].active)
			rows[n++] = i;
	return n;
}

/* The height of a party's window, 0 when it has nobody. */
float party_h(int party, float u)
{
	int rows[6], n = party_rows(party, rows);

	return !n ? 0 : (party ? 10 + 16 * (float)n : 14 + 20 * (float)n) * u;
}

/* A party's window, its top right corner at at. */
void draw_party(ImDrawList *dl, int party, ImVec2 at, float width, float u)
{
	bool yours = party == 0;
	float row_h = (yours ? 20.0f : 16.0f) * u, pad = (yours ? 7 : 5) * u;
	ImVec2 a(at.x - width, at.y), b(at.x, at.y + party_h(party, u));
	int rows[6], n = party_rows(party, rows);

	if (!n)
		return;
	mod_window(dl, a, b, yours ? n > 1 ? "Party" : "Solo" : NULL);
	for (int k = 0; k < n; ++k) {
		ImVec2 ra(a.x, a.y + pad + row_h * (float)k);
		ImVec2 rb(b.x, ra.y + row_h);

		if (yours)
			draw_row(dl, rows[k], ra, rb, u);
		else
			draw_far_row(dl, rows[k], ra, rb, u);
	}
}

/*
 * A phone's windows, side by side. Yours is in the corner while it ends
 * above the keys there (mod_side_key). A taller one goes left of the keys,
 * and the other parties get the corner, shrunk to fit if they must.
 * Returns the bottom right corner of yours.
 */
ImVec2 draw_phone(ImDrawList *dl, float right, ModBox keys)
{
	float u = P(150) / 112, far_u = u, top = P(TOP), x = right, far = right;
	float tall = SDL_max(party_h(1, u), party_h(2, u));
	float step = P(NARROW_W + GAP);

	if (top + party_h(0, u) > keys.a.y) {
		x = SDL_min(keys.a.x - P(GAP), right - 2 * step);
		if (top + tall > keys.a.y)
			far_u = u * (keys.a.y - top) / tall;
	} else {
		far -= P(150 + GAP);
	}
	draw_party(dl, 1, ImVec2(far - step, top), P(NARROW_W), far_u);
	draw_party(dl, 2, ImVec2(far, top), P(NARROW_W), far_u);
	draw_party(dl, 0, ImVec2(x, top), P(150), u);
	return ImVec2(x, top + party_h(0, u));
}

/*
 * A tablet's windows, yours under the other parties. Where that would
 * reach the keys, the others go to its left. Returns the bottom right
 * corner of yours.
 */
ImVec2 draw_tablet(ImDrawList *dl, float right, ModBox keys)
{
	float u = P(180) / 112, y = P(TOP), x = right, all = y;

	for (int party = 1; party < 3; ++party)
		if (party_h(party, u) > 0)
			all += party_h(party, u) + P(GAP);
	all += P(4); /* room for the title */
	if (all + party_h(0, u) > keys.a.y) {
		x -= P(180 + GAP);
		all = y;
	}
	for (int party = 1; party < 3; ++party) {
		draw_party(dl, party, ImVec2(x, y), P(180), u);
		if (party_h(party, u) > 0)
			y += party_h(party, u) + P(GAP);
	}
	draw_party(dl, 0, ImVec2(right, all), P(180), u);
	return ImVec2(right, all + party_h(0, u));
}

void draw(float w, float h)
{
	ImDrawList *dl = ImGui::GetForegroundDrawList();
	struct mod_rect hits[NMEMBERS + 4];
	int nhits = 0;

	S.nspots = 0;
	S.pt = mod_points(w);
	if (!xi_game_char()) {
		mods_set_hits(&MOD_PARTY, NULL, 0);
		return;
	}
	float right = w - mod_margin();
	ModBox keys = mod_side_key(w, h, MOD_SIDE_TAB);
	ImVec2 end = mod_phone() ? draw_phone(dl, right, keys) :
				   draw_tablet(dl, right, keys);

	if (S.pick) {
		float y = end.y + P(KEY_H), x = end.x;

		if (y > keys.a.y)
			x = SDL_min(x, keys.a.x - P(GAP));
		card_key(dl, K_CANCEL, ImVec2(x - P(78), end.y), ImVec2(x, y),
			 "Cancel");
	}
	if (S.invite)
		draw_invite(dl, w, h);
	for (int i = 0; i < S.nspots; ++i)
		hits[nhits++] = mod_rect{ S.spots[i].a.x, S.spots[i].a.y,
					  S.spots[i].b.x - S.spots[i].a.x,
					  S.spots[i].b.y - S.spots[i].a.y };
	mods_set_hits(&MOD_PARTY, hits, nhits);
}

/* --- touch --------------------------------------------------------------- */

/* The last spot drawn is on top: the invite card comes last. */
const Spot *spot_at(float x, float y)
{
	for (int i = S.nspots - 1; i >= 0; --i) {
		const Spot *s = &S.spots[i];

		if (x >= s->a.x && x < s->b.x && y >= s->a.y && y < s->b.y)
			return s;
	}
	return NULL;
}

void tap(const Spot *s)
{
	if (s->kind == K_YES || s->kind == K_NO) {
		if (S.fake_invite)
			S.fake_invite = false;
		else
			mods_party_invite_answer(s->kind == K_YES);
		S.invite = false;
		return;
	}
	if (s->kind == K_CANCEL) {
		mods_party_pick_cancel();
		return;
	}
	if (S.pick) {
		mods_party_pick_row(s->row);
		return;
	}
	if (S.m[s->row].near)
		mods_target_member(S.m[s->row].index, s->row);
}

void pointer(int id, int phase, float x, float y)
{
	if (phase == MOD_DOWN) {
		const Spot *s = spot_at(x, y);

		if (S.held >= 0)
			return;
		S.held = id;
		S.press = s ? *s : Spot{};
		return;
	}
	if (id != S.held || phase == MOD_MOVE)
		return;
	Spot p = S.press;
	S.held = -1;
	S.press = Spot{};
	if (phase == MOD_CANCEL || p.kind == K_NONE)
		return;
	const Spot *over = spot_at(x, y);
	if (over && over->kind == p.kind && over->row == p.row)
		tap(&p); /* like a button: fires on release over it */
}

/* --- the mod ------------------------------------------------------------- */

bool env_on(const char *name)
{
	const char *v = getenv(name);

	return v && v[0] && strcmp(v, "0") != 0;
}

void on(int on)
{
	const char *rows = getenv("XI_MODS_FAKE_ALLIANCE");

	if (!on)
		S.held = -1;
	S.fake_invite = on && env_on("XI_MODS_FAKE_INVITE");
	S.fake_rows = on && rows ? atoi(rows) : 0;
}

void frame(void)
{
	if (!xi_game_char()) {
		S.invite = false;
	} else {
		read_party();
		read_invite();
	}
	S.modal = S.invite && !mods_sheet_held(NULL);
	mods_modal(&MOD_PARTY, S.modal);
}

} // namespace

extern "C" const struct mod MOD_PARTY = {
	"party",
	"Party",
	"A touch party list with buffs and debuffs. Turns off the game's party and alliance lists.",
	1u << MOD_BLOCK_PARTY_LIST,
	on,
	frame,
	draw,
	pointer,
	NULL,
};
