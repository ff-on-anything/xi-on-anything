/*
 * Windows: a card for any window of the game's that no other card stands
 * in for, so none of the game's own menus show. The window's rows and
 * words come from winio.c.
 *
 * Each line of the window is a line of the card, in the window's own
 * columns, and a line with a row on it takes a tap. A row with no words of
 * its own shows its help line. Windows the game opened beside it, such as
 * its title and its help line, sit above and below. A list longer than the
 * window gets keys to turn its pages, which send the game's Left and Right.
 *
 * This is always on with the touch UI and has no switch of its own.
 */
#include <limits.h>
#include <float.h>
#include <stdio.h>
#include <string.h>

#include <SDL3/SDL.h>

#include "imgui.h"
#include "helppage.hpp"
#include "mods.h"
#include "ui.hpp"
#include "winio.h"
#include "../svc/res.h"
#include "../svc/chat.h"
#include "../svc/panel.h"

namespace
{

enum {
	CAT_HELP = 0xe,
	H_CANCEL = 379,
	LABEL = 128,
	MAX_LINES = 96,
	WORDS_H = 17, /* a line of words, in the game's pixels */
	MAX_SPOTS = WINIO_ROWS + 16,
	/* tap targets: rows are their number, keys below */
	K_CANCEL = 1000,
	K_PREV,
	K_NEXT,
	K_DONE,
	/* frames the card stays while the game changes windows */
	LINGER = 6,
};

/* points */
const float PAD = 14, ROW_H = 42, LINE_H = 24, KEY_H = 46, GAP = 8, TEXT = 15,
	    SMALL = 12, MIN_W = 340, MAX_W = 680;
/* The game's interface pixels to points, before the card's width is cut. */
const float SCALE = 1.7f;
/* How far apart in their rows words are when they are no list, in pixels. */
const int PROSE_OFF = 4;
/* Frames a window picked in advance has to open. */
const int NEXT_WAIT = 600;
/* Frames a comment must stay the same before Done closes it. */
const int DONE_WAIT = 15;
/* The part of the screen above a phone's keyboard. */
const float TYPING_H = 0.5f;

struct Spot {
	int what;
	ImVec2 a, b;
};

/* A line of the card: rows side by side, or words alone. */
struct Line {
	int y, h;
	bool rows;
};

struct St {
	bool labels, up, alone, typing, prose;
	float behind; /* where the text behind a prompt ends */
	char cancel[LABEL];
	const struct winio_win *w;
	const char *next; /* the window next_row is for */
	int next_row, next_wait;
	int n, linger;
	int done_wait;
	uint32_t shown, typed;
	Line line[MAX_LINES];
	int nlines, left; /* where the words on the rows start */
	float pt = 1, scroll, scroll_max;
	Spot spots[MAX_SPOTS];
	int nspots;
	int held = -1, held_id = -1;
	float y0, scroll0;
	bool dragged;
} S;

float P(float points)
{
	return points * S.pt;
}

bool is(const struct winio_win *w, const char *name)
{
	return !strcmp(w->name, name);
}

bool in_line(const Line *l, int y)
{
	return y >= l->y && y < l->y + l->h;
}

Line *line_at(int y)
{
	for (int i = 0; i < S.nlines; ++i)
		if (in_line(&S.line[i], y))
			return &S.line[i];
	return NULL;
}

void add_line(int y, int h, bool rows)
{
	int i = S.nlines;

	if (S.nlines == MAX_LINES)
		return;
	while (i > 0 && S.line[i - 1].y > y) {
		S.line[i] = S.line[i - 1];
		--i;
	}
	S.line[i] = Line{ y, h, rows };
	++S.nlines;
}

bool row_words(const struct winio_win *w, const struct winio_row *r)
{
	for (int i = 0; i < w->ntexts; ++i)
		if (w->text[i].y + 6 >= r->y && w->text[i].y + 6 < r->y + r->h)
			return true;
	return false;
}

/* Whether a row has words or a help line to show. */
bool row_says(const struct winio_win *w, const struct winio_row *r)
{
	if (r->help[0] || row_words(w, r))
		return true;
	/* an empty list */
	if (w->shown > 0 && !w->total)
		return false;
	return !w->ntexts;
}

/*
 * Whether the window shows a text over its rows, as an objective's page does.
 * A list has its words at the same height in every row, or a help line for
 * each.
 */
bool prose(const struct winio_win *w)
{
	int lo = INT_MAX, hi = INT_MIN;

	for (int i = 0; i < w->nrows; ++i) {
		const struct winio_row *r = &w->row[i];

		if (!r->tab && r->help[0])
			return false;
		for (int k = 0; !r->tab && k < w->ntexts; ++k) {
			int y = w->text[k].y - r->y;

			if (y + 6 < 0 || y + 6 >= r->h)
				continue;
			lo = SDL_min(lo, y);
			hi = SDL_max(hi, y);
			break;
		}
	}
	return hi > lo && hi - lo > PROSE_OFF;
}

/* The window's lines from the top: its rows, then the words between them. */
void make_lines(const struct winio_win *w)
{
	S.nlines = 0;
	S.left = w->x + w->w;
	S.prose = prose(w);
	for (int i = 0; i < w->nrows && !S.prose; ++i)
		if (!w->row[i].tab && row_says(w, &w->row[i]) &&
		    !line_at(w->row[i].y + w->row[i].h / 2))
			add_line(w->row[i].y, w->row[i].h, true);
	for (int i = 0; i < w->ntexts; ++i)
		if (line_at(w->text[i].y + 6))
			S.left = SDL_clamp(w->text[i].x, w->x, S.left);
	for (int i = 0; i < w->ntexts; ++i)
		if (!line_at(w->text[i].y + 6))
			add_line(w->text[i].y, WORDS_H, false);
}

ImU32 ink(const struct winio_text *t, bool dim)
{
	uint32_t c = t->colour;
	int v[3];

	if (dim)
		return MOD_TEXT_OFF;
	for (int i = 0; i < 3; ++i)
		v[i] = SDL_min(255, (int)(c >> (16 - 8 * i) & 0xff) * 2);
	/* the game greys what it refuses */
	if (v[0] < 160 && v[1] < 160 && v[2] < 160)
		return MOD_TEXT_OFF;
	return IM_COL32(v[0], v[1], v[2], 255);
}

void spot(int what, ImVec2 a, ImVec2 b)
{
	if (S.nspots < MAX_SPOTS)
		S.spots[S.nspots++] = Spot{ what, a, b };
}

bool down(int what)
{
	return S.held >= 0 && S.held < S.nspots && S.spots[S.held].what == what;
}

void key(ImDrawList *dl, int what, ImVec2 a, ImVec2 b, const char *t)
{
	mod_key(dl, a, b, t, down(what) ? MOD_KEY_DOWN : 0);
	spot(what, a, b);
}

float line_height(const Line *l)
{
	return P(l->rows ? ROW_H : LINE_H);
}

float lines_height(void)
{
	float h = 0;

	for (int i = 0; i < S.nlines; ++i)
		h += line_height(&S.line[i]);
	return h;
}

/* The words of w on line l, in its columns between x and x + tw. */
int draw_words(ImDrawList *dl, const struct winio_win *w, const Line *l,
	       float x, float y, float tw, float h, bool dim, bool plain)
{
	const int left = l->rows ? S.left : w->x;
	const float k = tw / (float)SDL_max(1, w->w - (left - w->x));
	int n = 0;

	for (int i = 0; i < w->ntexts; ++i) {
		const struct winio_text *t = &w->text[i];
		float tx, room;

		if (!in_line(l, t->y + 6))
			continue;
		/* the row under the cursor is a pixel or two off */
		tx = t->x < left + 3 ? 0 : (float)(t->x - left) * k;
		room = tw - tx;
		/* up to the next words on the line */
		for (int j = 0; j < w->ntexts; ++j)
			if (in_line(l, w->text[j].y + 6) && w->text[j].x > t->x)
				room = SDL_min(
					room, (float)(w->text[j].x - t->x) * k);
		mod_text(dl, l->rows, P(TEXT),
			 ImVec2(x + tx, y + (h - P(TEXT)) / 2), room,
			 plain ? MOD_TEXT : ink(t, dim), t->s);
		++n;
	}
	return n;
}

void draw_line(ImDrawList *dl, const struct winio_win *w, const Line *l,
	       float x, float y, float tw)
{
	const float h = line_height(l), k = tw / (float)SDL_max(1, w->w);
	const struct winio_row *one = NULL;
	int rows = 0;
	bool dim = false;

	for (int i = 0; l->rows && i < w->nrows; ++i)
		if (!w->row[i].tab &&
		    in_line(l, w->row[i].y + w->row[i].h / 2)) {
			one = &w->row[i];
			++rows;
		}
	for (int i = 0; l->rows && i < w->nrows; ++i) {
		const struct winio_row *r = &w->row[i];
		ImVec2 a(x, y), b(x + tw, y + h);

		if (r->tab || !in_line(l, r->y + r->h / 2))
			continue;
		/* a row alone on its line takes all of it */
		if (rows > 1) {
			a.x = x + SDL_max(0.0f, (float)(r->x - w->x) * k);
			b.x = SDL_min(x + tw, a.x + (float)r->w * k);
		} else {
			dim = r->dim;
		}
		if (down(r->id) || (r->id == w->cursor && w->focus))
			mod_row(dl, a, b);
		if (!r->dim && w->focus)
			spot(r->id, a, b);
	}
	if (l->rows)
		mod_rule(dl, ImVec2(x, y + h), ImVec2(x + tw, y + h));
	/* the game's own cursor colours pulse */
	if (!draw_words(dl, w, l, x + P(6), y, tw - P(12), h, dim,
			rows == 1 && !dim && one->id == w->cursor) &&
	    rows == 1)
		mod_text(dl, true, P(TEXT),
			 ImVec2(x + P(6), y + (h - P(TEXT)) / 2), tw - P(12),
			 dim ? MOD_TEXT_OFF : MOD_TEXT, one->help);
}

/* A window's words as one string, for the title and the help line. */
void all_words(const struct winio_win *w, char *out, size_t cap)
{
	size_t n = 0;

	out[0] = 0;
	for (int i = 0; i < w->ntexts && n + 1 < cap; ++i)
		n += (size_t)snprintf(out + n, cap - n, "%s%s", n ? " " : "",
				      w->text[i].s);
}

/*
 * Whether the window tells something beside the one with the keys, rather
 * than being the menu it came from.
 */
bool tells(const struct winio_win *w)
{
	if (is(w, "titlewin") || is(w, "helpwind"))
		return false;
	for (int i = 0; i < w->nrows; ++i)
		if (!w->row[i].tab)
			return false;
	return true;
}

/* The words of the windows beside the one with the keys. */
float side_height(void)
{
	float h = 0;

	for (int i = 1; i < S.n; ++i) {
		if (!tells(&S.w[i]))
			continue;
		make_lines(&S.w[i]);
		if (S.nlines || S.w[i].title[0])
			h += (float)(S.nlines + !!S.w[i].title[0]) * P(LINE_H) +
			     P(GAP);
	}
	return h;
}

/* A window's caption and words from y down. Returns where they end. */
float draw_box(ImDrawList *dl, const struct winio_win *w, float x, float y,
	       float tw)
{
	if (w->title[0]) {
		mod_text(dl, true, P(TEXT),
			 ImVec2(x + P(6), y + P(LINE_H - TEXT) / 2), tw - P(12),
			 MOD_TEXT, w->title);
		y += P(LINE_H);
	}
	for (int k = 0; k < S.nlines; ++k) {
		Line l = S.line[k];

		l.rows = false;
		draw_words(dl, w, &l, x + P(6), y, tw - P(12), P(LINE_H), false,
			   false);
		y += P(LINE_H);
	}
	return y;
}

void draw_side(ImDrawList *dl, float x, float y, float tw)
{
	for (int i = 1; i < S.n; ++i) {
		const struct winio_win *w = &S.w[i];

		if (!tells(w))
			continue;
		make_lines(w);
		if (!S.nlines && !w->title[0])
			continue;
		mod_rule(dl, ImVec2(x, y + P(GAP) / 2),
			 ImVec2(x + tw, y + P(GAP) / 2));
		y += P(GAP);
		y = draw_box(dl, w, x, y, tw);
	}
}

/*
 * Whether a tab gets a key: one with a help line, or one of a pair of page
 * arrows. The tab with a window's name does nothing when picked.
 */
bool tab_key(const struct winio_win *w, const struct winio_row *r)
{
	const int mid = w->x + w->w / 2;

	if (!r->tab || r->dim)
		return false;
	for (int i = 0; i < w->nrows; ++i)
		if (w->row[i].tab && (w->row[i].x < mid) != (r->x < mid))
			return true;
	return r->help[0] != 0;
}

void draw_keys(ImDrawList *dl, const struct winio_win *w, float x, float y,
	       float tw)
{
	/* measuring the other windows changes it */
	S.prose = prose(w);
	const bool pages = w->total > w->shown && w->shown > 0;
	/* closing a comment is what saves it, and Return starts a line */
	const bool saves = S.typing && is(w, "comment");
	const bool done = (S.typing && !saves) || S.prose;
	int n = 1 + done, k = 0;
	float kw;

	for (int i = 0; i < w->nrows; ++i)
		n += tab_key(w, &w->row[i]);
	n += pages ? 2 : 0;
	kw = (tw - (float)(n - 1) * P(GAP)) / (float)n;
	auto at = [&](int what, const char *t) {
		float kx = x + (float)k++ * (kw + P(GAP));

		key(dl, what, ImVec2(kx, y), ImVec2(kx + kw, y + P(KEY_H)), t);
	};
	at(K_CANCEL, saves ? "Done" : S.cancel);
	for (int i = 0; i < w->nrows; ++i)
		if (tab_key(w, &w->row[i])) {
			char t[LABEL];

			snprintf(t, sizeof(t), "%s", w->row[i].help);
			if (!t[0])
				snprintf(t, sizeof(t), "%s",
					 w->row[i].x < w->x + w->w / 2 ? "<" :
									 ">");
			at(w->row[i].id, t);
		}
	if (done)
		at(K_DONE, S.prose ? "OK" : "Done");
	if (pages) {
		at(K_PREV, "Page up");
		at(K_NEXT, "Page down");
	}
}

/* Windows up with no keys of their own, each at the game's place for it. */
void draw_boxes(float w, float h)
{
	ImDrawList *dl = ImGui::GetBackgroundDrawList();
	float gw, gh;

	panel_ui_size(&gw, &gh);
	for (int i = 0; i < S.n && gw > 0 && gh > 0; ++i) {
		const struct winio_win *win = &S.w[i];
		float bw, bh, x, y;

		if (!tells(win))
			continue;
		make_lines(win);
		if (!S.nlines && !win->title[0])
			continue;
		bw = P(SDL_clamp((float)win->w * SCALE, 0.0f, MAX_W));
		bh = (float)(S.nlines + !!win->title[0]) * P(LINE_H) +
		     2 * P(GAP);
		x = (float)win->x / gw * w;
		y = (float)win->y / gh * h;
		/* it keeps to the edge it was near */
		x = win->x + win->w / 2 > (int)gw / 2 ?
			    (float)(win->x + win->w) / gw * w - bw :
			    x;
		x = SDL_clamp(x, 0.0f, SDL_max(0.0f, w - bw));
		y = SDL_clamp(y, 0.0f, SDL_max(0.0f, h - bh));
		mod_window(dl, ImVec2(x, y), ImVec2(x + bw, y + bh));
		draw_box(dl, win, x + P(GAP), y + P(GAP), bw - 2 * P(GAP));
	}
}

/* The text a prompt asks about stays up over it. */
void draw_behind(float w)
{
	ImDrawList *dl = ImGui::GetForegroundDrawList();
	const struct winio_win *win = NULL;
	float cw, x, bh;

	S.behind = 0;
	for (int i = 0; i < S.n && !S.alone; ++i) {
		if (S.w[i].focus)
			return;
		if (prose(&S.w[i]))
			win = &S.w[i];
	}
	if (!win)
		return;
	make_lines(win);
	cw = SDL_min(P(SDL_clamp((float)win->w * SCALE, MIN_W, MAX_W)),
		     w - 2 * P(PAD));
	x = (w - cw) / 2;
	bh = (float)(S.nlines + !!win->title[0]) * P(LINE_H) + 2 * P(PAD);
	mod_window(dl, ImVec2(x, P(GAP)), ImVec2(x + cw, P(GAP) + bh), NULL,
		   MOD_WIN_DENSE);
	draw_box(dl, win, x + P(PAD), P(GAP) + P(PAD), cw - 2 * P(PAD));
	S.behind = P(GAP) + bh;
}

void draw(float w, float h)
{
	ImDrawList *dl = ImGui::GetForegroundDrawList();
	const struct winio_win *win = S.w;
	char title[LABEL * 2] = "", help[LABEL * 4] = "";
	float cw, tw, x, y, ch, body, side, hh = 0;
	struct mod_rect hit;

	S.pt = mod_points(w);
	S.nspots = 0;
	if (!S.up || !win || S.n < 1) {
		mods_set_hits(&MOD_WINDOWS, NULL, 0);
		draw_behind(w);
		if (S.alone)
			draw_boxes(w, h);
		return;
	}
	S.behind = 0;
	for (int i = 1; i < S.n; ++i) {
		if (is(&win[i], "titlewin"))
			all_words(&win[i], title, sizeof(title));
	}
	winio_help(help, sizeof(help));
	for (int i = 0; i < win->nrows; ++i)
		if (!win->ntexts && !strcmp(win->row[i].help, help))
			help[0] = 0; /* the row says it already */
	if (!title[0])
		snprintf(title, sizeof(title), "%s", win->title);
	cw = SDL_clamp((float)win->w * SCALE, MIN_W, MAX_W);
	cw = SDL_min(P(cw), w - 2 * P(PAD));
	tw = cw - 2 * P(PAD);
	if (help[0])
		hh = mod_font(0)->CalcTextSizeA(P(SMALL), FLT_MAX, tw, help).y +
		     P(GAP);
	side = side_height();
	make_lines(win);
	body = lines_height();
	ch = 2 * P(PAD) + (title[0] ? P(TEXT) + P(GAP) : 0) + hh + side +
	     P(GAP) + P(KEY_H);
	/* a phone's keyboard covers the bottom of the screen */
	if (S.typing)
		h *= TYPING_H;
	S.scroll_max = SDL_max(0.0f, ch + body - (h - 2 * P(GAP)));
	S.scroll = SDL_clamp(S.scroll, 0.0f, S.scroll_max);
	body = SDL_max(P(ROW_H), body - S.scroll_max);
	ch += body;
	x = (w - cw) / 2;
	y = SDL_max(P(GAP), (h - ch) / 2);
	hit = mod_rect{ x, y, cw, ch };
	dl->AddRectFilled(ImVec2(0, 0), ImGui::GetIO().DisplaySize, MOD_SCRIM);
	mod_window(dl, ImVec2(x, y), ImVec2(x + cw, y + ch), NULL,
		   MOD_WIN_DENSE);
	x += P(PAD);
	y += P(PAD);
	if (title[0]) {
		mod_text(dl, true, P(TEXT), ImVec2(x, y), tw, MOD_TEXT, title);
		y += P(TEXT) + P(GAP);
	}
	if (!S.nlines)
		mod_text(dl, false, P(TEXT),
			 ImVec2(x, y + (body - P(TEXT)) / 2), tw, MOD_TEXT_DIM,
			 "Nothing to show yet.", true);
	dl->PushClipRect(ImVec2(x, y), ImVec2(x + tw, y + body), true);
	{
		float ly = y - S.scroll;

		for (int i = 0; i < S.nlines; ++i) {
			float lh = line_height(&S.line[i]);

			if (ly + lh > y && ly < y + body)
				draw_line(dl, win, &S.line[i], x, ly, tw);
			ly += lh;
		}
	}
	dl->PopClipRect();
	y += body;
	draw_side(dl, x, y, tw);
	y += side;
	if (help[0]) {
		mod_put(dl, mod_font(0), P(SMALL), ImVec2(x, y + P(GAP) / 2),
			MOD_TEXT_DIM, help, NULL, tw);
		y += hh;
	}
	draw_keys(dl, win, x, y + P(GAP), tw);
	mods_set_hits(&MOD_WINDOWS, &hit, 1);
}

void pick_next(void)
{
	if (S.next_wait <= 0)
		return;
	--S.next_wait;
	if (!S.n || !S.w->focus || !is(S.w, S.next))
		return;
	for (int i = 0; i < S.w->nrows; ++i)
		/* its rows are bare while it still waits for the server */
		if (S.w->row[i].id == S.next_row && S.w->ntexts &&
		    row_words(S.w, &S.w->row[i])) {
			S.next_wait = 0;
			winio_pick(S.w, S.next_row);
			return;
		}
}

/*
 * Done closes a comment once the game has taken every letter. It takes them
 * one by one, so a pasted or dictated line is still going in at the tap.
 */
void close_comment(void)
{
	uint32_t h = 2166136261u;

	if (!S.done_wait)
		return;
	if (!S.n || !is(S.w, "comment")) {
		S.done_wait = 0;
		return;
	}
	for (int i = 0; i < S.w->ntexts; ++i)
		for (const char *c = S.w->text[i].s; *c; ++c)
			if (*c != '|') /* the cursor */
				h = (h ^ (uint8_t)*c) * 16777619u;
	if (h != S.typed)
		S.done_wait = DONE_WAIT;
	S.typed = h;
	if (!--S.done_wait)
		winio_cancel(S.w);
}

/* Speech has frames of its own with nothing in them, and the chat card. */
bool bare(const struct winio_win *w)
{
	return !w->nrows && !w->ntexts && !w->title[0];
}

void frame(void)
{
	bool up;

	if (!S.labels) {
		char raw[LABEL];

		S.labels = true;
		if (mods_game_string(CAT_HELP, H_CANCEL, raw, sizeof(raw)))
			res_utf8(raw, (size_t)-1, S.cancel, sizeof(S.cancel),
				 0);
		if (S.cancel[0] && S.cancel[strlen(S.cancel) - 1] == '.')
			S.cancel[strlen(S.cancel) - 1] = 0;
		if (!S.cancel[0])
			snprintf(S.cancel, sizeof(S.cancel), "Cancel");
	}
	S.n = winio_read(&S.w);
	/* our Help Desk screen reads and drives this one itself */
	if (S.n && helpdesk_up() && is(S.w, "faqsub"))
		S.n = 0;
	S.alone = S.n > 0 && (winio_alone() || (S.w->focus && bare(S.w)));
	if (S.n && S.w->focus && !bare(S.w))
		S.linger = LINGER;
	else if (S.linger > 0)
		--S.linger;
	up = S.n > 0 && S.linger > 0;
	S.typing = up && xi_chat_typing();
	if (S.n && S.w->win != S.shown) {
		S.shown = S.w->win;
		S.scroll = 0;
		S.held = -1;
	}
	if (up != S.up) {
		S.up = up;
		mods_modal(&MOD_WINDOWS, up);
		S.held = -1;
	}
	pick_next();
	close_comment();
}

void on(int up)
{
	winio_on(up);
	if (!up) {
		S.up = false;
		S.n = 0;
		mods_modal(&MOD_WINDOWS, 0);
	}
}

int spot_at(float x, float y)
{
	for (int i = S.nspots - 1; i >= 0; --i)
		if (x >= S.spots[i].a.x && x < S.spots[i].b.x &&
		    y >= S.spots[i].a.y && y < S.spots[i].b.y)
			return i;
	return -1;
}

void tap(int what)
{
	if (!S.n || !S.w)
		return;
	switch (what) {
	case K_CANCEL:
		if (S.typing && is(S.w, "comment"))
			S.done_wait = DONE_WAIT;
		else
			winio_cancel(S.w);
		break;
	case K_DONE:
		if (S.typing)
			mods_press_key(SDL_SCANCODE_RETURN);
		else
			winio_pick(S.w, S.w->cursor);
		break;
	case K_PREV:
		mods_press_key(SDL_SCANCODE_LEFT);
		break;
	case K_NEXT:
		mods_press_key(SDL_SCANCODE_RIGHT);
		break;
	default:
		winio_pick(S.w, what);
		break;
	}
}

void pointer(int id, int phase, float x, float y)
{
	int k;

	if (phase == MOD_DOWN) {
		S.held = spot_at(x, y);
		S.held_id = id;
		S.y0 = y;
		S.scroll0 = S.scroll;
		S.dragged = false;
		return;
	}
	if (id != S.held_id)
		return;
	if (phase == MOD_MOVE) {
		if (SDL_fabsf(y - S.y0) > P(8))
			S.dragged = true;
		if (S.dragged) {
			S.scroll = SDL_clamp(S.scroll0 - (y - S.y0), 0.0f,
					     S.scroll_max);
			S.held = -1;
		}
		return;
	}
	k = S.held;
	S.held = -1;
	S.held_id = -1;
	if (phase == MOD_UP && !S.dragged && k >= 0 && k == spot_at(x, y))
		tap(S.spots[k].what);
}

} // namespace

int mods_window_typing(void)
{
	/* the comment window types before its card is up */
	return S.typing || winio_comment();
}

int mods_window_shown(void)
{
	return S.up && S.n > 0;
}

int mods_window_primer(void)
{
	return S.n > 0 && S.w && (is(S.w, "guide00") || is(S.w, "guide01"));
}

float mods_window_behind(void)
{
	return S.behind;
}

void mods_window_pick(const char *name, int row)
{
	S.next = name;
	S.next_row = row;
	S.next_wait = NEXT_WAIT;
}

extern "C" const struct mod MOD_WINDOWS = {
	"windows",
	"Windows",
	"A touch card for the game's windows that have none of their own.",
	0,
	on,
	frame,
	draw,
	pointer,
	NULL,
};
