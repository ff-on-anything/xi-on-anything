/* The menu list. See menulist.hpp. */
#include <math.h>
#include <stdio.h>

#include <SDL3/SDL.h>

#include "menulist.hpp"
#include "mods.h"
#include "ui.hpp"

namespace
{

/* points */
const float HEAD_H = 44, GAP = 8, SIDE_W = 200, SIDE_ROW = 44, SIDE_TOP = 30,
	    TITLE_H = 44, ROW_H = 54, HEAD_ROW_H = 30, NOTE_H = 30, PAD = 14,
	    DRAG = 8, BACK_W = 88, CLOSE_W = 80, STEP = 44, BAR_W = 110,
	    CELL_W = 64;

enum { A_SIDE = MENU_AREA_SIDE, A_ROWS = MENU_AREA_ROWS };

float P(const MenuList *l, float points)
{
	return points * l->pt;
}

void spot(MenuList *l, int kind, int i, ImVec2 a, ImVec2 b, int part = -1)
{
	if (l->nspots < (int)SDL_arraysize(l->spots))
		l->spots[l->nspots++] = MenuSpot{ kind, i, part, a, b };
}

/* A spot in a scrolled column: only its visible part takes taps. */
void spot_in(MenuList *l, int kind, int i, ImVec2 a, ImVec2 b, int area,
	     int part = -1)
{
	ImVec2 ca = l->area_a[area], cb = l->area_b[area];

	a = ImVec2(SDL_max(a.x, ca.x), SDL_max(a.y, ca.y));
	b = ImVec2(SDL_min(b.x, cb.x), SDL_min(b.y, cb.y));
	if (a.x < b.x && a.y < b.y)
		spot(l, kind, i, a, b, part);
}

bool pressed(const MenuList *l, int kind, int i, int part = -1)
{
	return l->held >= 0 && !l->dragging && l->press.kind == kind &&
	       l->press.i == i && l->press.part == part;
}

/* The small text: labels, values and tags. */
const float SMALL = 12;

void small(ImDrawList *dl, const MenuList *l, ImVec2 at, float w, ImU32 col,
	   const char *t, bool centre = false)
{
	mod_text(dl, MOD_FONT_LABEL, P(l, SMALL), at, w, col, t, centre);
}

float small_w(const MenuList *l, const char *t)
{
	return mod_font(MOD_FONT_LABEL)
		->CalcTextSizeA(P(l, SMALL), FLT_MAX, 0, t)
		.x;
}

float text_h(const MenuList *l, float size)
{
	return mod_font(1)->CalcTextSizeA(P(l, size), FLT_MAX, 0, "A").y;
}

void key(MenuList *l, ImDrawList *dl, int kind, ImVec2 a, ImVec2 b,
	 const char *t)
{
	mod_key(dl, a, b, t, pressed(l, kind, 0) ? MOD_KEY_DOWN : 0);
	spot(l, kind, 0, a, b);
}

void scrollbar(MenuList *l, ImDrawList *dl, int area)
{
	ImVec2 a = l->area_a[area], b = l->area_b[area];
	float view = b.y - a.y, all = view + l->scroll_max[area], h, y;

	if (l->across[area] || l->scroll_max[area] <= 0 || view <= 0)
		return;
	h = SDL_max(view * view / all, P(l, 24));
	y = a.y + (view - h) * l->scroll[area] / l->scroll_max[area];
	dl->AddRectFilled(ImVec2(b.x - P(l, 6), y),
			  ImVec2(b.x - P(l, 3), y + h), MOD_RULE, P(l, 1.5f));
}

/* Sets the column's area and clamps its scroll to what it holds. */
void column(MenuList *l, int area, ImVec2 a, ImVec2 b, float content,
	    bool across = false)
{
	l->area_a[area] = a;
	l->area_b[area] = b;
	l->across[area] = across;
	l->scroll_max[area] =
		SDL_max(0.0f, content - (across ? b.x - a.x : b.y - a.y));
	l->scroll[area] = SDL_clamp(l->scroll[area], 0.0f, l->scroll_max[area]);
}

void draw_side(MenuList *l, ImDrawList *dl, ImVec2 a, ImVec2 b,
	       const MenuListView *v)
{
	float y, th = text_h(l, 13);

	column(l, A_SIDE, a, b,
	       P(l, SIDE_TOP) + (float)v->nside * P(l, SIDE_ROW) + P(l, 6));
	dl->PushClipRect(a, b, true);
	y = a.y - l->scroll[A_SIDE];
	small(dl, l, ImVec2(a.x + P(l, PAD), y + P(l, 12)),
	      b.x - a.x - 2 * P(l, PAD), MOD_TEXT_DIM, v->side_title);
	y += P(l, SIDE_TOP);
	for (int i = 0; i < v->nside; ++i, y += P(l, SIDE_ROW)) {
		ImVec2 ra(a.x, y), rb(b.x, y + P(l, SIDE_ROW));
		bool lit = i == v->side_lit;

		if (lit || pressed(l, MENU_TAP_SIDE, i))
			mod_row(dl, ra, rb);
		float tw = 0;

		if (v->side_tags && v->side_tags[i] && v->side_tags[i][0]) {
			tw = small_w(l, v->side_tags[i]);
			small(dl, l,
			      ImVec2(b.x - P(l, PAD) - tw,
				     y + (P(l, SIDE_ROW) - text_h(l, SMALL)) /
						     2),
			      tw + P(l, 2),
			      v->side_warn >> i & 1 ? MOD_TEXT_LIT :
						      MOD_TEXT_DIM,
			      v->side_tags[i]);
			tw += P(l, 6);
		}
		mod_text(dl, false, P(l, 13),
			 ImVec2(a.x + P(l, PAD), y + (P(l, SIDE_ROW) - th) / 2),
			 b.x - a.x - 2 * P(l, PAD) - tw,
			 v->side_grey >> i & 1 ? MOD_TEXT_OFF :
			 lit		       ? MOD_TEXT_LIT :
						 MOD_TEXT,
			 v->side[i]);
		spot_in(l, MENU_TAP_SIDE, i, ra, rb, A_SIDE);
	}
	dl->PopClipRect();
	scrollbar(l, dl, A_SIDE);
}

/* An eighth note, its top left at at: the font has no glyph for one. */
void note(ImDrawList *dl, const MenuList *l, ImVec2 at, ImU32 col)
{
	float r = P(l, 2.5f), sx = at.x + 2 * r;

	dl->AddCircleFilled(ImVec2(at.x + r, at.y + P(l, 9)), r, col);
	dl->AddLine(ImVec2(sx, at.y + P(l, 9)), ImVec2(sx, at.y), col,
		    P(l, 1.2f));
	dl->AddLine(ImVec2(sx, at.y), ImVec2(sx + P(l, 3), at.y + P(l, 3)), col,
		    P(l, 1.2f));
}

/* A key with - or +, at a. Off: dim, and no tap. */
void step_key(MenuList *l, ImDrawList *dl, ImVec2 a, bool plus, int row,
	      int part, bool off)
{
	float size = P(l, STEP), in = P(l, 5);
	ImVec2 b(a.x + size, a.y + size);
	bool down = !off && pressed(l, MENU_TAP_ROW, row, part);

	mod_key(dl, ImVec2(a.x + in, a.y), ImVec2(b.x - in, b.y),
		plus ? "+" : "-",
		(off ? MOD_KEY_OFF : 0) | (down ? MOD_KEY_DOWN : 0), P(l, 16));
	if (!off)
		spot_in(l, MENU_TAP_ROW, row, a, b, A_ROWS, part);
}

void chevron(ImDrawList *dl, const MenuList *l, float x, float cy, ImU32 ink)
{
	ImVec2 pts[3] = { ImVec2(x - P(l, 7), cy - P(l, 6)),
			  ImVec2(x - P(l, 1), cy),
			  ImVec2(x - P(l, 7), cy + P(l, 6)) };

	dl->AddPolyline(pts, 3, ink, 0, P(l, 1.5f));
}

float segments(MenuList *l, ImDrawList *dl, const MenuRow *r, int row, float x,
	       float cy)
{
	enum { MAX_SEGS = 8 };
	float h = P(l, 36), w[MAX_SEGS], all = 0, sx;
	int n = SDL_min(r->nsegs, (int)MAX_SEGS);

	for (int k = 0; k < n; ++k) {
		w[k] = SDL_max(P(l, 44), small_w(l, r->segs[k]) + P(l, 18));
		if (r->sound >> k & 1)
			w[k] += P(l, 10);
		all += w[k];
	}
	sx = x - all;
	for (int k = 0; k < n; ++k) {
		ImVec2 a(sx, cy - h / 2), b(sx + w[k] - P(l, 5), cy + h / 2);
		bool on = k == r->value;
		bool off = r->grey || (r->grey_segs >> k & 1);
		bool down = !off && pressed(l, MENU_TAP_ROW, row, k);
		int flags = (on ? MOD_KEY_ON : 0) | (off ? MOD_KEY_OFF : 0) |
			    (down ? MOD_KEY_DOWN : 0);

		mod_key(dl, a, b, r->segs[k], flags, P(l, SMALL));
		if (r->sound >> k & 1)
			note(dl, l, ImVec2(b.x - P(l, 13), cy - P(l, 6)),
			     mod_key_ink(flags));
		if (!off)
			spot_in(l, MENU_TAP_ROW, row, a, b, A_ROWS, k);
		sx += w[k];
	}
	return x - all;
}

/* Cells of CELL_W, the last ending at x; head rows caption them. */
float cells(MenuList *l, ImDrawList *dl, const MenuRow *r, int row, float x,
	    float cy)
{
	float cw = P(l, CELL_W), h = P(l, 36), th = text_h(l, SMALL);
	float x0 = x - cw * (float)r->nsegs;

	for (int k = 0; k < r->nsegs; ++k) {
		ImVec2 a(x0 + cw * (float)k + P(l, 2), cy - h / 2);
		ImVec2 b(x0 + cw * (float)(k + 1) - P(l, 2), cy + h / 2);
		bool on = r->value >> k & 1;

		if (r->end == MENU_END_HEAD) {
			small(dl, l, ImVec2(a.x, cy - th / 2), b.x - a.x,
			      MOD_TEXT, r->segs[k], true);
			continue;
		}
		mod_key(dl, a, b, on ? "On" : "Off",
			(on ? MOD_KEY_ON : 0) | (r->grey ? MOD_KEY_OFF : 0) |
				(pressed(l, MENU_TAP_ROW, row, k) ?
					 MOD_KEY_DOWN :
					 0),
			P(l, SMALL));
		if (!r->grey)
			spot_in(l, MENU_TAP_ROW, row, a, b, A_ROWS, k);
	}
	return x0;
}

float range(MenuList *l, ImDrawList *dl, const MenuRow *r, int row, float x,
	    float cy)
{
	float s = P(l, STEP), bw = P(l, BAR_W), gap = P(l, 8), vw = P(l, 44);
	float px = x - s, bx1 = px - gap, bx0 = bx1 - bw, mx = bx0 - gap - s;
	float f = r->hi > r->lo ?
			  (float)(r->value - r->lo) / (float)(r->hi - r->lo) :
			  0;
	char t[16];

	step_key(l, dl, ImVec2(px, cy - s / 2), true, row, 1,
		 r->grey || r->value >= r->hi);
	mod_gauge(dl, ImVec2(bx0, cy - P(l, 3)), ImVec2(bx1, cy + P(l, 3)), f,
		  MOD_GAUGE_PLAIN);
	step_key(l, dl, ImVec2(mx, cy - s / 2), false, row, 0,
		 r->grey || r->value <= r->lo);
	snprintf(t, sizeof(t), "%d", r->value);
	small(dl, l, ImVec2(mx - gap - vw, cy - text_h(l, SMALL) / 2), vw,
	      r->grey ? MOD_TEXT_OFF : MOD_TEXT, r->tag ? r->tag : t, true);
	return mx - gap - vw;
}

/* A value in words between - and +, which go round. */
float stepper(MenuList *l, ImDrawList *dl, const MenuRow *r, int row, float x,
	      float cy)
{
	float s = P(l, STEP), w = P(l, BAR_W), left = x - 2 * s - w;

	step_key(l, dl, ImVec2(x - s, cy - s / 2), true, row, 1, r->grey);
	step_key(l, dl, ImVec2(left, cy - s / 2), false, row, 0, r->grey);
	small(dl, l, ImVec2(left + s, cy - text_h(l, SMALL) / 2), w,
	      r->grey ? MOD_TEXT_OFF : MOD_TEXT, r->tag ? r->tag : "", true);
	return left;
}

/* R, G and B with - and +, then OK, across the whole row. */
void rgb(MenuList *l, ImDrawList *dl, const MenuRow *r, int row, ImVec2 a,
	 float x, float cy)
{
	static const char *const NAMES[3] = { "R", "G", "B" };
	float s = P(l, STEP), th = text_h(l, SMALL), cx = a.x + P(l, PAD);
	float ok = P(l, 72);
	ImVec2 ka(x - ok, cy - s / 2), kb(x, cy + s / 2);
	char t[8];

	for (int c = 0; c < 3; ++c) {
		int v = r->value >> (16 - 8 * c) & 0xff;

		small(dl, l, ImVec2(cx, cy - th / 2), P(l, 14), MOD_TEXT_DIM,
		      NAMES[c]);
		cx += P(l, 18);
		step_key(l, dl, ImVec2(cx, cy - s / 2), false, row, c, v <= 0);
		cx += s;
		snprintf(t, sizeof(t), "%d", v);
		small(dl, l, ImVec2(cx, cy - th / 2), P(l, 36), MOD_TEXT, t,
		      true);
		cx += P(l, 36);
		step_key(l, dl, ImVec2(cx, cy - s / 2), true, row, 3 + c,
			 v >= 255);
		cx += s + P(l, 18);
	}
	mod_key(dl, ka, kb, "OK",
		pressed(l, MENU_TAP_ROW, row, 6) ? MOD_KEY_DOWN : 0);
	spot_in(l, MENU_TAP_ROW, row, ka, kb, A_ROWS, 6);
}

/* The row end, right-aligned at x. Returns its left edge. */
float row_end(MenuList *l, ImDrawList *dl, const MenuRow *r, int row, float x,
	      float cy)
{
	ImU32 ink = r->grey ? MOD_TEXT_OFF : MOD_TEXT;
	float th = text_h(l, SMALL);

	switch (r->end) {
	case MENU_END_MOD: {
		float w = P(l, 84);
		ImVec2 a(x - w, cy - P(l, 12)), b(x, cy + P(l, 12));

		mod_key(dl, a, b, "Opens mod", r->grey ? MOD_KEY_OFF : 0,
			P(l, SMALL));
		return a.x;
	}
	case MENU_END_SWITCH: {
		ImVec2 a(x - P(l, 52), cy - P(l, 12)), b(x, cy + P(l, 12));

		mod_key(dl, a, b, r->value ? "On" : "Off",
			(r->value ? MOD_KEY_ON : 0) |
				(r->grey ? MOD_KEY_OFF : 0),
			P(l, SMALL));
		return a.x;
	}
	case MENU_END_SEGMENTS:
		return segments(l, dl, r, row, x, cy);
	case MENU_END_CELLS:
		return cells(l, dl, r, row, x, cy);
	case MENU_END_HEAD: {
		float tw;

		if (r->nsegs)
			return cells(l, dl, r, row, x, cy);
		if (!r->tag)
			return x;
		tw = small_w(l, r->tag);
		small(dl, l, ImVec2(x - tw, cy - th / 2), tw + P(l, 2),
		      MOD_TEXT_DIM, r->tag);
		return x - tw;
	}
	case MENU_END_RANGE:
		return range(l, dl, r, row, x, cy);
	case MENU_END_STEP:
		return stepper(l, dl, r, row, x, cy);
	case MENU_END_TAG: {
		float tw = small_w(l, r->tag ? r->tag : ""), cx = x;

		if (r->value) {
			chevron(dl, l, x, cy, ink);
			cx -= P(l, 16);
		}
		small(dl, l, ImVec2(cx - tw, cy - th / 2), tw + P(l, 2),
		      r->grey ? MOD_TEXT_OFF :
		      r->ink  ? r->ink :
				MOD_TEXT_DIM,
		      r->tag ? r->tag : "");
		return cx - tw;
	}
	case MENU_END_COLOR: {
		float w = P(l, 40), h = P(l, 26);
		ImVec2 a(x - w, cy - h / 2), b(x, cy + h / 2);

		dl->AddRectFilled(a, b, r->ink ? r->ink : MOD_TEXT);
		dl->AddRect(a, b, IM_COL32_BLACK, 0, 0, P(l, 1));
		return a.x;
	}
	default:
		chevron(dl, l, x, cy, ink);
		return x - P(l, 8);
	}
}

float row_h(const MenuList *l, const MenuRow *r)
{
	return P(l, r->end == MENU_END_HEAD ? HEAD_ROW_H : ROW_H);
}

void draw_rows(MenuList *l, ImDrawList *dl, ImVec2 a, ImVec2 b,
	       const MenuListView *v)
{
	char count[24];
	float y, all = 0, lh = text_h(l, 14), hh = text_h(l, SMALL);
	ImVec2 ra = ImVec2(a.x, a.y + P(l, TITLE_H));

	/* the title and the note stay; the rows scroll under them */
	snprintf(count, sizeof(count), "%d rows", v->nrows);
	mod_head(dl, ImVec2(a.x, a.y + P(l, 8)), ImVec2(b.x, ra.y - P(l, 8)));
	mod_text(dl, MOD_FONT_BUTTON, P(l, 17),
		 ImVec2(a.x + P(l, PAD),
			a.y + (P(l, TITLE_H) - text_h(l, 17)) / 2),
		 (b.x - a.x) * 0.6f, MOD_TEXT, v->title);
	small(dl, l,
	      ImVec2(b.x - P(l, PAD) - P(l, 120),
		     a.y + (P(l, TITLE_H) - hh) / 2 + P(l, 2)),
	      P(l, 120), MOD_TEXT_DIM, v->count ? v->count : count, true);
	if (v->note && v->note[0]) {
		ImVec2 nb(b.x, ra.y + P(l, NOTE_H));

		mod_text(dl, false, P(l, 12),
			 ImVec2(a.x + P(l, PAD),
				ra.y + (P(l, NOTE_H) - text_h(l, 12)) / 2),
			 b.x - a.x - 2 * P(l, PAD), MOD_TEXT, v->note);
		mod_rule(dl, ImVec2(a.x, nb.y), nb);
		ra.y = nb.y;
	}

	for (int i = 0; i < v->nrows; ++i)
		all += row_h(l, &v->rows[i]);
	column(l, A_ROWS, ra, b, all);
	dl->PushClipRect(ra, b, true);
	y = ra.y - l->scroll[A_ROWS];
	for (int i = 0; i < v->nrows; y += row_h(l, &v->rows[i]), ++i) {
		const MenuRow *r = &v->rows[i];
		float h = row_h(l, r), cy = y + h / 2, end, ty;
		ImVec2 rowa(a.x, y), rowb(b.x, y + h);
		bool head = r->end == MENU_END_HEAD, whole;

		if (rowb.y < ra.y || rowa.y > b.y)
			continue;
		whole = !r->grey && !head && r->end != MENU_END_RGB;
		if (whole && pressed(l, MENU_TAP_ROW, i))
			mod_row(dl, rowa, rowb);
		/* the row first: its end's parts go over it */
		if (whole)
			spot_in(l, MENU_TAP_ROW, i, rowa, rowb, A_ROWS);
		if (head)
			mod_head(dl, ImVec2(a.x, y + P(l, 3)),
				 ImVec2(b.x, rowb.y - P(l, 3)));
		if (r->end == MENU_END_RGB) {
			rgb(l, dl, r, i, rowa, b.x - P(l, PAD), cy);
		} else {
			end = row_end(l, dl, r, i, b.x - P(l, PAD), cy);
			if (head) {
				small(dl, l,
				      ImVec2(a.x + P(l, PAD),
					     cy - hh / 2 + P(l, 2)),
				      end - a.x - 2 * P(l, PAD), MOD_TEXT,
				      r->label);
			} else {
				ty = r->help && r->help[0] ?
					     cy - (lh + hh + P(l, 4)) / 2 :
					     cy - lh / 2;
				mod_text(dl, false, P(l, 14),
					 ImVec2(a.x + P(l, PAD), ty),
					 end - a.x - 2 * P(l, PAD),
					 r->grey ? MOD_TEXT_OFF :
					 r->end == MENU_END_COLOR && r->ink ?
						   r->ink :
						   MOD_TEXT,
					 r->label);
				if (r->help && r->help[0])
					mod_text(dl, false, P(l, 11),
						 ImVec2(a.x + P(l, PAD),
							ty + lh + P(l, 4)),
						 end - a.x - 2 * P(l, PAD),
						 r->grey ? MOD_TEXT_OFF :
							   MOD_TEXT_DIM,
						 r->help);
			}
		}
		if (!head)
			mod_rule(dl, ImVec2(a.x, rowb.y - P(l, 1)),
				 ImVec2(b.x, rowb.y - P(l, 1)));
	}
	dl->PopClipRect();
	scrollbar(l, dl, A_ROWS);
}

const MenuSpot *spot_at(const MenuList *l, float x, float y)
{
	for (int i = l->nspots - 1; i >= 0; --i) {
		const MenuSpot *s = &l->spots[i];

		if (x >= s->a.x && x < s->b.x && y >= s->a.y && y < s->b.y)
			return s;
	}
	return NULL;
}

int area_at(const MenuList *l, float x, float y)
{
	for (int k = 0; k < MENU_AREAS; ++k)
		if (x >= l->area_a[k].x && x < l->area_b[k].x &&
		    y >= l->area_a[k].y && y < l->area_b[k].y)
			return k;
	return -1;
}

} // namespace

void menu_list_begin(MenuList *l, float pt)
{
	l->pt = pt;
	l->nspots = 0;
	for (int k = 0; k < MENU_AREAS; ++k)
		l->area_a[k] = l->area_b[k] = ImVec2(0, 0);
}

void menu_list_draw(MenuList *l, ImDrawList *dl, ImVec2 a, ImVec2 b, float pt,
		    const MenuListView *v)
{
	float hy = a.y + P(l, HEAD_H), by = hy + P(l, GAP);
	float sw = v->nside ? SDL_min(P(l, SIDE_W), (b.x - a.x) * 0.3f) : 0;

	/* a body sets its own areas as it draws */
	menu_list_begin(l, pt);
	key(l, dl, MENU_TAP_BACK, a, ImVec2(a.x + P(l, BACK_W), hy), "Back");
	key(l, dl, MENU_TAP_CLOSE, ImVec2(b.x - P(l, CLOSE_W), a.y),
	    ImVec2(b.x, hy), "Close");
	mod_text(dl, MOD_FONT_BUTTON, P(l, 14),
		 ImVec2(a.x + P(l, BACK_W) + P(l, 14),
			a.y + (P(l, HEAD_H) - text_h(l, 14)) / 2),
		 b.x - a.x - P(l, BACK_W) - P(l, CLOSE_W) - P(l, 28),
		 MOD_TEXT_DIM, v->crumb);

	mod_rule(dl, ImVec2(a.x, by), ImVec2(b.x, by));
	if (sw > 0) {
		mod_rule(dl, ImVec2(a.x + sw, by), ImVec2(a.x + sw, b.y));
		draw_side(l, dl, ImVec2(a.x + P(l, 1), by + P(l, 1)),
			  ImVec2(a.x + sw, b.y - P(l, 1)), v);
	}
	l->body_a = ImVec2(a.x + sw + P(l, 1), by + P(l, 1));
	l->body_b = ImVec2(b.x - P(l, 1), b.y - P(l, 1));
	if (!v->body)
		draw_rows(l, dl, l->body_a, l->body_b, v);
}

float menu_list_body_area(MenuList *l, int area, ImVec2 a, ImVec2 b,
			  float content, bool across)
{
	column(l, area, a, b, content, across);
	return l->scroll[area];
}

void menu_list_body_spot(MenuList *l, int i, int part, ImVec2 a, ImVec2 b,
			 int area)
{
	if (area >= 0)
		spot_in(l, MENU_TAP_BODY, i, a, b, area, part);
	else
		spot(l, MENU_TAP_BODY, i, a, b, part);
}

bool menu_list_body_pressed(const MenuList *l, int i, int part)
{
	return pressed(l, MENU_TAP_BODY, i, part);
}

void menu_list_body_scrollbar(MenuList *l, ImDrawList *dl, int area)
{
	scrollbar(l, dl, area);
}

void menu_list_body_key(MenuList *l, ImDrawList *dl, int i, int part, ImVec2 a,
			ImVec2 b, const char *t, bool lit, bool off, int area)
{
	bool down = !off && pressed(l, MENU_TAP_BODY, i, part);

	mod_key(dl, a, b, t,
		(lit ? MOD_KEY_ON : 0) | (off ? MOD_KEY_OFF : 0) |
			(down ? MOD_KEY_DOWN : 0),
		P(l, SMALL));
	if (!off)
		menu_list_body_spot(l, i, part, a, b, area);
}

void menu_list_small(const MenuList *l, ImDrawList *dl, ImVec2 at, float w,
		     ImU32 col, const char *t, bool centre)
{
	small(dl, l, at, w, col, t, centre);
}

float menu_list_pt(const MenuList *l, float points)
{
	return P(l, points);
}

/* FFXI_MENU_DRAG_LOG=1 logs each drag's area and scroll. */
static bool drag_log(void)
{
	static int on = -1;

	if (on < 0) {
		const char *v = SDL_getenv("FFXI_MENU_DRAG_LOG");

		on = v && v[0] && v[0] != '0';
	}
	return on;
}

int menu_list_pointer(MenuList *l, int id, int phase, float x, float y,
		      int *index)
{
	if (phase == MOD_DOWN) {
		const MenuSpot *s = spot_at(l, x, y);

		if (l->held >= 0)
			return MENU_TAP_NONE;
		l->held = id;
		l->press = s ? *s : MenuSpot{};
		l->dragging = false;
		l->x0 = x;
		l->y0 = y;
		l->area = area_at(l, x, y);
		l->scroll0 = l->area >= 0 ? l->scroll[l->area] : 0;
		if (drag_log())
			fprintf(stderr,
				"[menu] down %.0f,%.0f area %d scroll %.0f"
				" of %.0f\n",
				x, y, l->area, l->scroll0,
				l->area >= 0 ? l->scroll_max[l->area] : 0.0f);
		return MENU_TAP_NONE;
	}
	if (id != l->held)
		return MENU_TAP_NONE;
	if (phase == MOD_MOVE) {
		if (l->area < 0)
			return MENU_TAP_NONE;
		float d = l->across[l->area] ? x - l->x0 : y - l->y0;

		if (!l->dragging && fabsf(d) >= P(l, DRAG))
			l->dragging = true;
		if (l->dragging)
			l->scroll[l->area] = SDL_clamp(l->scroll0 - d, 0.0f,
						       l->scroll_max[l->area]);
		return MENU_TAP_NONE;
	}
	MenuSpot p = l->press;
	bool dragged = l->dragging;

	if (drag_log() && l->area >= 0)
		fprintf(stderr, "[menu] up %.0f,%.0f area %d scroll %.0f\n", x,
			y, l->area, l->scroll[l->area]);

	l->held = -1;
	l->press = MenuSpot{};
	l->dragging = false;
	if (phase == MOD_CANCEL || dragged || p.kind == MENU_TAP_NONE)
		return MENU_TAP_NONE;
	const MenuSpot *over = spot_at(l, x, y);
	if (!over || over->kind != p.kind || over->i != p.i ||
	    over->part != p.part)
		return MENU_TAP_NONE;
	*index = p.i;
	l->part = p.part;
	return p.kind;
}

void menu_list_reset(MenuList *l)
{
	for (int k = 0; k < MENU_AREAS; ++k)
		l->scroll[k] = 0;
	l->held = -1;
	l->press = MenuSpot{};
	l->dragging = false;
}

void menu_list_rows_top(MenuList *l)
{
	l->scroll[A_ROWS] = 0;
}
