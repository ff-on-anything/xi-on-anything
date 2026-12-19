/*
 * Chat: a touch replacement for the game's chat log. The game still takes
 * and sends every line; this mod only shows them, in three states:
 *
 *  - Hidden: unread counts per tab, and the Aa key.
 *  - Peek: the newest three lines, each fading ten seconds after it came.
 *  - Full: a sheet over the left of the screen with tabs (All, Party,
 *    LS 1, LS 2, Tells, Battle), the log, a channel pill and phrase chips.
 *    The party list on the right stays in view.
 *
 * Swipe up on the chat for more, down for less. The state is kept in
 * <data>/mod_chat.cfg. A tell that comes while the sheet is closed shows a
 * card with reply phrases, so a reply needs no keyboard. The Aa key opens
 * the game's own input line, started with the channel's command.
 *
 * Holding a line in Full opens the game's menu for its sender: Tell,
 * Request, Copy to Clipboard, Search and Target, and on Assist channel
 * lines Warn Player, Thumbs Up and Mute Player, which ask first.
 *
 * Lines come from the game's chat_add (host/addons/hooks.c), in game text.
 * XI_MODS_FAKE_CHAT=1 adds a sample line of each kind the menu reads.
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

/* What a line is, by the chat_add mode the game gives it. */
enum Chan {
	CH_SAY,
	CH_SHOUT,
	CH_TELL,
	CH_PARTY,
	CH_LS1,
	CH_LS2,
	CH_UNITY,
	CH_EMOTE,
	CH_BATTLE, /* battle and system lines: everything else */
	CH_COUNT,
};

Chan chan_of(int mode)
{
	switch (mode) {
	case 1: /* our own lines go out with these */
	case 9:
		return CH_SAY;
	case 2:
	case 3:
	case 10:
	case 11:
		return CH_SHOUT;
	case 4:
	case 12:
		return CH_TELL;
	case 5:
	case 13:
		return CH_PARTY;
	case 6:
	case 14:
		return CH_LS1;
	case 213:
	case 214:
		return CH_LS2;
	case 211:
	case 212:
		return CH_UNITY;
	case 7:
	case 15:
		return CH_EMOTE;
	default:
		return CH_BATTLE;
	}
}

const ImU32 CHAN_COLOR[CH_COUNT] = {
	IM_COL32(235, 238, 242, 255), IM_COL32(255, 170, 110, 255),
	IM_COL32(255, 140, 200, 255), IM_COL32(110, 210, 255, 255),
	IM_COL32(140, 230, 140, 255), IM_COL32(190, 240, 160, 255),
	IM_COL32(240, 220, 120, 255), IM_COL32(180, 185, 195, 255),
	IM_COL32(170, 175, 185, 255),
};

enum Tab { T_ALL, T_PARTY, T_LS1, T_LS2, T_TELLS, T_BATTLE, T_COUNT };

const char *const TAB_NAME[T_COUNT] = { "All",	"Party", "LS 1",
					"LS 2", "Tells", "Battle" };

bool in_tab(int tab, Chan c)
{
	switch (tab) {
	case T_PARTY:
		return c == CH_PARTY;
	case T_LS1:
		return c == CH_LS1;
	case T_LS2:
		return c == CH_LS2;
	case T_TELLS:
		return c == CH_TELL;
	case T_BATTLE:
		return c == CH_BATTLE;
	default:
		return true;
	}
}

/* Where the next line goes: the channel pill. */
enum Say { S_SAY, S_PARTY, S_LS1, S_LS2, S_TELL, S_SHOUT, S_COUNT };

const char *const SAY_NAME[S_COUNT] = { "Say",	"Party", "LS 1",
					"LS 2", "Tell",	 "Shout" };
const char *const SAY_CMD[S_COUNT] = { "/s ",  "/p ", "/l ",
				       "/l2 ", "/t ", "/sh " };
const Chan SAY_CHAN[S_COUNT] = { CH_SAY, CH_PARTY, CH_LS1,
				 CH_LS2, CH_TELL,  CH_SHOUT };

/*
 * Auto-translate phrases, sent as the game's own tokens (FD 02 02 hi lo
 * FD): every reader sees them in their own language.
 */
struct Phrase {
	const char *label;
	unsigned char hi, lo;
};

const Phrase PHRASES[] = {
	{ "Thank you.", 0x01, 0x0c },  { "Yes, please.", 0x03, 0x03 },
	{ "Understood.", 0x03, 0x04 }, { "Ready!", 0x05, 0x05 },
	{ "I'm sorry.", 0x01, 0x05 },  { "Hello!", 0x01, 0x0b },
	{ "Busy now.", 0x03, 0x05 }, /* "I'm sorry. I'm busy now." */
};
const int NPHRASES = (int)(sizeof(PHRASES) / sizeof(PHRASES[0]));
/* the tell card's two replies */
const int REPLY_YES = 1, REPLY_BUSY = 6;

enum State { HIDDEN, PEEK, FULL };

enum {
	NLINES = 400,
	LINE_MAX = 320,
	PEEK_LINES = 3,
};

const float PEEK_NS = 10e9f, TELL_NS = 15e9f, HOLD_NS = 0.5e9f;

/* in points */
const float MARGIN = 12, PEEK_W = 360, PEEK_BOTTOM = 196, FONT = 15, TAB_H = 36,
	    BAR_H = 44, KEY_W = 44, CHIP_GAP = 6, SWIPE = 24, MENU_W = 240,
	    MENU_ROW = 44, STILL = 10;

struct Line {
	Chan chan;
	int mode;
	uint32_t seq;
	uint64_t when;
	char text[LINE_MAX];
};

/* The line menu's rows: the game's charlnk menu, without Cancel Request. */
enum LineAct {
	LA_TELL,
	LA_REQUEST,
	LA_COPY,
	LA_SEARCH,
	LA_TARGET,
	LA_WARN, /* these three only on Assist channel lines */
	LA_THUMBS,
	LA_MUTE,
	LA_COUNT,
};

const char *const LA_NAME[LA_COUNT] = {
	"Tell",	  "Request",	 "Copy to Clipboard", "Search",
	"Target", "Warn Player", "Thumbs Up",	      "Mute Player",
};

/* Their questions, from the game's help strings 1047-1049. */
const char *const LA_ASK[LA_COUNT] = {
	NULL,
	NULL,
	NULL,
	NULL,
	NULL,
	"Issue a warning?",
	"Give a thumbs up?",
	"Add to the Mute list?",
};

const int LA_ASSIST[LA_COUNT] = {
	0, 0, 0, 0, 0, MOD_ASSIST_WARN, MOD_ASSIST_THUMBS_UP, MOD_ASSIST_MUTE,
};

/* A line the log shows, for finding the one held. */
struct Shown {
	uint32_t seq;
	float y0, y1;
};

/* A spot to press, in the addons' pixels. */
enum Kind {
	K_NONE,
	K_AA,
	K_TAB,
	K_PILL,
	K_CHIP,
	K_REPLY,
	K_PEEK,
	K_HIDDEN,
	K_LOG,
	K_SHEET,
	K_MENU, /* the line menu's row i */
	K_ASK_YES,
	K_ASK_NO,
};

struct Spot {
	Kind kind;
	int i;
	ImVec2 a, b;
};

struct St {
	Line lines[NLINES];
	int head = 0, count = 0; /* a ring: head is the next to write */
	uint32_t seq = 0;
	int unread[T_COUNT] = {};
	State state = PEEK;
	bool sheet = false; /* Full holds the shared sheet */
	int tab = T_ALL;
	int say = S_SAY;
	char tell_to[32] = ""; /* the last who sent us a tell */
	char tell_text[LINE_MAX] = "";
	uint64_t tell_when = 0;
	/* the Aa key: the input line opens, then takes the channel's command */
	int typing_wait = 0;
	float scroll = 0, scroll0 = 0; /* the log, pixels up from the newest */
	Spot spots[48];
	int nspots = 0;
	Spot press = {};
	int held = -1;
	float x0 = 0, y0 = 0;
	float pt = 1;
	ImVec2 log_a, log_b;
	/* a hold on the log: when it went down, and whether it moved */
	uint64_t down_ns = 0;
	bool moved = false;
	Shown shown[64];
	int nshown = 0;
	/* the line menu: its sender, line and place; ask: the row asking */
	bool menu = false, assist = false;
	int ask = -1;
	uint32_t menu_seq = 0;
	char name[17] = "";
	char menu_text[LINE_MAX] = "";
	float menu_x = 0, menu_y = 0; /* where the line was held */
	char cfg[1100] = "";
	bool fake = false; /* XI_MODS_FAKE_CHAT: sample lines still to add */
} S;

/* --- lines --------------------------------------------------------------- */

/* "Name>> text" or ">>Name text": the name of who sent a tell. */
void tell_name(const char *t, char *out, size_t cap)
{
	const char *gt = strstr(t, ">>");
	size_t n;

	out[0] = 0;
	if (!gt || gt == t)
		return;
	n = (size_t)(gt - t);
	if (n >= cap)
		n = cap - 1;
	memcpy(out, t, n);
	out[n] = 0;
	while (n && out[n - 1] == ' ')
		out[--n] = 0;
}

void chat(int mode, const char *text)
{
	Line *l = &S.lines[S.head];
	Chan c = chan_of(mode);

	if (mode == 150 || mode == 151)
		return; /* the event window's, never the log's */
	res_utf8(text, (size_t)-1, l->text, sizeof(l->text), 0);
	if (!l->text[0])
		return;
	l->chan = c;
	l->mode = mode;
	l->seq = ++S.seq;
	l->when = SDL_GetTicksNS();
	S.head = (S.head + 1) % NLINES;
	if (S.count < NLINES)
		++S.count;
	for (int t = 0; t < T_COUNT; ++t)
		if (in_tab(t, c) && !(S.state == FULL && S.tab == t))
			++S.unread[t];
	if (mode == 12) { /* a tell to us */
		tell_name(l->text, S.tell_to, sizeof(S.tell_to));
		if (S.tell_to[0]) {
			snprintf(S.tell_text, sizeof(S.tell_text), "%s",
				 l->text);
			S.tell_when = l->when;
		}
	}
}

/* The n-th newest line, 0 the newest. */
const Line *line_at(int n)
{
	return &S.lines[((S.head - 1 - n) % NLINES + NLINES) % NLINES];
}

/* The held line, by the number it came in with. */
const Line *line_by_seq(uint32_t seq)
{
	for (int n = 0; n < S.count; ++n)
		if (line_at(n)->seq == seq)
			return line_at(n);
	return NULL;
}

bool assist_mode(int mode)
{
	return mode >= 219 && mode <= 222;
}

/* The text between open and close, from the first open. */
void between(const char *t, char open, char close, char *out, size_t cap)
{
	const char *a = strchr(t, open), *b = a ? strchr(a + 1, close) : NULL;
	size_t n;

	out[0] = 0;
	if (!b)
		return;
	n = SDL_min((size_t)(b - a - 1), cap - 1);
	memcpy(out, a + 1, n);
	out[n] = 0;
}

/* The text before stop, after any marks in front of the name. */
void before(const char *t, const char *stop, char *out, size_t cap)
{
	const char *e = strstr(t, stop);
	size_t n;

	out[0] = 0;
	while (*t && !SDL_isalpha((unsigned char)*t))
		++t;
	if (!e || e < t)
		return;
	n = SDL_min((size_t)(e - t), cap - 1);
	memcpy(out, t, n);
	out[n] = 0;
}

/*
 * Who sent a line, from the game's line formats (2026-12-03 0x10078350
 * and on): "Name : text", "Name>> text", ">>Name : text" (a tell you
 * sent), "(Name) text", "<Name> text", "{Name} text", "Name(J) : text".
 * Empty when it is not a player's line.
 */
void line_name(const Line *l, char *out, size_t cap)
{
	const char *t = l->text;
	size_t n;

	out[0] = 0;
	if (assist_mode(l->mode))
		before(t, "(", out, cap);
	else if (l->chan == CH_TELL && !strncmp(t, ">>", 2))
		before(t + 2, " :", out, cap);
	else if (l->chan == CH_TELL)
		tell_name(t, out, cap);
	else if (l->chan == CH_PARTY)
		between(t, '(', ')', out, cap);
	else if (l->chan == CH_LS1 || l->chan == CH_LS2)
		between(t, '<', '>', out, cap);
	else if (l->chan == CH_UNITY)
		between(t, '{', '}', out, cap);
	else if (l->chan == CH_SAY || l->chan == CH_SHOUT)
		before(t, " :", out, cap);
	n = strlen(out);
	/* a character's name is 3-15 letters */
	for (size_t i = 0; i < n; ++i)
		if (!SDL_isalpha((unsigned char)out[i]))
			n = 0;
	if (n < 3 || n > 15)
		out[0] = 0;
}

/* Empty before the party list is up. */
void own(char out[19])
{
	uint32_t p = xi_game_party_member(0);

	out[0] = 0;
	if (!p)
		return;
	xi_game_rd(p + 0x06, out, 18); /* partymember_t's name */
	out[18] = 0;
}

bool own_name(const char *name)
{
	char me[19];

	own(me);
	return me[0] && !SDL_strcasecmp(me, name);
}

/*
 * XI_MODS_FAKE_CHAT=1: a line of each kind the line menu reads, in the
 * game's formats, once the party list is up.
 */
void fake_chat(void)
{
	static const struct {
		int mode;
		const char *text;
	} LINES[] = {
		{ 9, "Corvina : Anyone selling Fire Crystals?" },
		{ 13, "(Aerith) Ready when you are." },
		{ 14, "<Belgarion> Dynamis tonight, meet in Jeuno." },
		{ 12, "Aerith>> Meet at the Chocobo stables." },
		{ 4, ">>Aerith : On my way." },
		{ 220, "Dhalmel(J) : How do I start a Trust?" },
	};
	char me[19], line[64];

	own(me);
	if (!me[0])
		return;
	for (const auto &l : LINES)
		chat(l.mode, l.text);
	snprintf(line, sizeof(line), "%s : Hello!", me);
	chat(1, line);
	S.fake = false;
}

/* --- doing things -------------------------------------------------------- */

void load_cfg(void)
{
	FILE *f;
	int st = PEEK, tab = T_ALL, say = S_SAY;

	snprintf(S.cfg, sizeof(S.cfg), "%smod_chat.cfg", xi_data_dir());
	f = fopen(S.cfg, "r");
	if (f) {
		if (fscanf(f, "state=%d tab=%d say=%d", &st, &tab, &say) != 3)
			st = PEEK, tab = T_ALL, say = S_SAY;
		fclose(f);
	}
	S.state = (State)SDL_clamp(st, HIDDEN, FULL);
	S.tab = SDL_clamp(tab, 0, T_COUNT - 1);
	S.say = SDL_clamp(say, 0, S_COUNT - 1);
}

void save_cfg(void)
{
	FILE *f = S.cfg[0] ? fopen(S.cfg, "w") : NULL;

	if (!f)
		return;
	fprintf(f, "state=%d tab=%d say=%d\n", (int)S.state, S.tab, S.say);
	fclose(f);
}

void close_menu(void)
{
	S.menu = false;
	S.ask = -1;
}

void set_state(State st)
{
	if (st != FULL)
		close_menu();
	S.state = st;
	S.scroll = 0;
	if (st == FULL)
		S.unread[S.tab] = 0;
	S.sheet = st == FULL;
	if (S.sheet)
		mods_sheet_claim(&MOD_CHAT);
	else
		mods_sheet_release(&MOD_CHAT);
	save_cfg();
}

/* The command a line to channel `say` starts with. */
void say_cmd(int say, const char *to, char *out, size_t cap)
{
	if (say == S_TELL)
		snprintf(out, cap, "/t %s ", to);
	else
		snprintf(out, cap, "%s", SAY_CMD[say]);
}

void send_phrase(int say, const char *to, const Phrase *p)
{
	char line[96];
	size_t n;

	if (say == S_TELL && !to[0])
		return;
	say_cmd(say, to, line, sizeof(line) - 7);
	n = strlen(line);
	line[n++] = (char)0xfd;
	line[n++] = 0x02;
	line[n++] = 0x02;
	line[n++] = (char)p->hi;
	line[n++] = (char)p->lo;
	line[n++] = (char)0xfd;
	line[n] = 0;
	xi_chat_queue(1, line);
}

/* The Aa key: the game's input line, started with the channel's command. */
void open_input(void)
{
	if (xi_chat_typing())
		return;
	if (mods_game_hooks())
		mods_cmd_action(4); /* the command menu's Chat */
	else
		mods_press_key(SDL_SCANCODE_SPACE);
	S.typing_wait = 30;
}

/* A hold on the log at (x, y): the menu for that line's sender. */
void open_menu(float x, float y)
{
	const Line *l = NULL;

	for (int i = 0; i < S.nshown; ++i)
		if (y >= S.shown[i].y0 && y < S.shown[i].y1)
			l = line_by_seq(S.shown[i].seq);
	if (!l)
		return;
	line_name(l, S.name, sizeof(S.name));
	if (!S.name[0] || own_name(S.name))
		return;
	S.menu = true;
	S.ask = -1;
	S.menu_seq = l->seq;
	S.assist = assist_mode(l->mode);
	S.menu_x = x;
	S.menu_y = y;
	snprintf(S.menu_text, sizeof(S.menu_text), "%s", l->text);
}

/* The rows run what the game's own rows run (2026-12-03 0x1013a080). */
void run_menu(int act)
{
	char line[64];

	switch (act) {
	case LA_TELL:
		snprintf(line, sizeof(line), "/tell %s ", S.name);
		if (!mods_chat_open(line)) {
			snprintf(S.tell_to, sizeof(S.tell_to), "%s", S.name);
			S.say = S_TELL;
			open_input();
		}
		break;
	case LA_REQUEST:
		snprintf(line, sizeof(line), "/partyrequestcmd add %s", S.name);
		xi_chat_queue(1, line);
		break;
	case LA_COPY:
		SDL_SetClipboardText(S.menu_text);
		break;
	case LA_SEARCH:
		/* the main menu's Search, else the game's results window */
		if (!mods_ask_search(S.name)) {
			snprintf(line, sizeof(line), "/search %s", S.name);
			xi_chat_queue(1, line);
		}
		set_state(PEEK);
		break;
	case LA_TARGET:
		snprintf(line, sizeof(line), "/target %s", S.name);
		xi_chat_queue(1, line);
		break;
	default:
		if (act >= LA_WARN && act < LA_COUNT && S.assist) {
			S.ask = act;
			return;
		}
		break;
	}
	close_menu();
}

/* --- drawing ------------------------------------------------------------- */

float P(float points)
{
	return points * S.pt;
}

void spot(Kind k, int i, ImVec2 a, ImVec2 b)
{
	if (S.nspots < (int)(sizeof(S.spots) / sizeof(S.spots[0])))
		S.spots[S.nspots++] = Spot{ k, i, a, b };
}

bool pressed(Kind k, int i)
{
	return S.held >= 0 && S.press.kind == k && S.press.i == i;
}

/* A key: dark box, centred label. lit: chosen. */
void key(ImDrawList *dl, Kind k, int i, ImVec2 a, ImVec2 b, const char *text,
	 bool lit, ImU32 col = MOD_TEXT)
{
	ImFont *f = mod_font(1);
	float size = P(13);
	ImVec2 ts = f->CalcTextSizeA(size, FLT_MAX, 0, text);

	dl->AddRectFilled(a, b,
			  lit		? MOD_KEY_LIT :
			  pressed(k, i) ? MOD_KEY_BG_DOWN :
					  MOD_KEY_BG);
	dl->AddRect(a, b, MOD_KEY_EDGE, 0, 0, P(1));
	dl->AddText(f, size,
		    ImVec2(a.x + (b.x - a.x - ts.x) / 2,
			   a.y + (b.y - a.y - ts.y) / 2),
		    lit ? MOD_TEXT_DARK : col, text);
	spot(k, i, a, b);
}

ImU32 fade(ImU32 col, float alpha)
{
	unsigned a = (unsigned)((col >> IM_COL32_A_SHIFT) & 0xff);

	a = (unsigned)((float)a * SDL_clamp(alpha, 0.0f, 1.0f));
	return (col & ~IM_COL32_A_MASK) | (a << IM_COL32_A_SHIFT);
}

/*
 * Lines, newest at the bottom, from y_bottom up; returns the top used.
 * record: keep where each line went, for a hold on it.
 */
float draw_lines(ImDrawList *dl, ImVec2 a, ImVec2 b, int tab, int max,
		 float skip, uint64_t now, bool fading, bool record = false)
{
	ImFont *f = mod_font(0);
	float size = P(FONT), wrap = b.x - a.x, y = b.y + skip;
	int shown = 0;

	for (int n = 0; n < S.count && shown < max && y > a.y; ++n) {
		const Line *l = line_at(n);
		float alpha = 1;

		if (!in_tab(tab, l->chan))
			continue;
		if (fading) {
			float age = (float)(now - l->when);

			if (age > PEEK_NS)
				break;
			alpha = SDL_min(1.0f, (PEEK_NS - age) / 1e9f);
		}
		ImVec2 ts = f->CalcTextSizeA(size, FLT_MAX, wrap, l->text);
		y -= ts.y + P(2);
		++shown;
		if (y > b.y)
			continue;
		if (record && S.nshown < (int)SDL_arraysize(S.shown))
			S.shown[S.nshown++] =
				Shown{ l->seq, y, y + ts.y + P(2) };
		if (record && S.menu && l->seq == S.menu_seq)
			dl->AddRectFilled(ImVec2(a.x - P(4), y),
					  ImVec2(b.x + P(4), y + ts.y + P(2)),
					  IM_COL32(255, 255, 255, 40));
		/* a shadow, so lines read over any scene */
		dl->AddText(f, size, ImVec2(a.x + P(1), y + P(1)),
			    fade(IM_COL32(0, 0, 0, 200), alpha), l->text, NULL,
			    wrap);
		dl->AddText(f, size, ImVec2(a.x, y),
			    fade(CHAN_COLOR[l->chan], alpha), l->text, NULL,
			    wrap);
	}
	return y;
}

void draw_hidden(ImDrawList *dl, float h)
{
	ImFont *f = mod_font(1);
	float size = P(13), x = P(MARGIN), y = h - P(PEEK_BOTTOM) - P(32);
	ImVec2 a(x, y);
	char buf[32];

	for (int t = T_PARTY; t < T_BATTLE; ++t) {
		if (!S.unread[t])
			continue;
		snprintf(buf, sizeof(buf), "%s \xc2\xb7 %d", TAB_NAME[t],
			 S.unread[t]);
		ImVec2 ts = f->CalcTextSizeA(size, FLT_MAX, 0, buf);
		ImVec2 b(x + ts.x + P(16), y + P(32));
		dl->AddRectFilled(ImVec2(x, y), b, MOD_KEY_BG);
		dl->AddText(f, size, ImVec2(x + P(8), y + (P(32) - ts.y) / 2),
			    MOD_TEXT, buf);
		x = b.x + P(CHIP_GAP);
	}
	key(dl, K_AA, 0, ImVec2(x, y), ImVec2(x + P(KEY_W), y + P(32)), "Aa",
	    false);
	spot(K_HIDDEN, 0, a, ImVec2(x, y + P(32)));
}

void draw_tell_card(ImDrawList *dl, float h, uint64_t now)
{
	ImFont *f = mod_font(0);
	float x = P(MARGIN), w = P(PEEK_W), y = h - P(PEEK_BOTTOM) - P(150);
	float size = P(FONT);
	ImVec2 ts = f->CalcTextSizeA(size, FLT_MAX, w - P(16), S.tell_text);
	ImVec2 a(x, y - ts.y - P(52)), b(x + w, y);
	float alpha =
		SDL_min(1.0f, (TELL_NS - (float)(now - S.tell_when)) / 1e9f);

	dl->AddRectFilled(a, b, fade(IM_COL32(40, 16, 34, 220), alpha));
	dl->AddRect(a, b, fade(CHAN_COLOR[CH_TELL], alpha), 0, 0, P(1));
	dl->AddText(f, size, ImVec2(a.x + P(8), a.y + P(6)),
		    fade(CHAN_COLOR[CH_TELL], alpha), S.tell_text, NULL,
		    w - P(16));
	float cy = b.y - P(40), cx = a.x + P(8);
	const int replies[] = { REPLY_YES, REPLY_BUSY };
	for (int r : replies) {
		ImFont *bf = mod_font(1);
		ImVec2 cs =
			bf->CalcTextSizeA(P(13), FLT_MAX, 0, PHRASES[r].label);
		key(dl, K_REPLY, r, ImVec2(cx, cy),
		    ImVec2(cx + cs.x + P(20), cy + P(32)), PHRASES[r].label,
		    false);
		cx += cs.x + P(20) + P(CHIP_GAP);
	}
}

void draw_peek(ImDrawList *dl, float h, uint64_t now)
{
	ImVec2 a(P(MARGIN), h - P(PEEK_BOTTOM) - P(FONT * 1.4f * 4)),
		b(P(MARGIN + PEEK_W), h - P(PEEK_BOTTOM));
	float top = draw_lines(dl, a, b, T_ALL, PEEK_LINES, 0, now, true);

	key(dl, K_AA, 0, ImVec2(b.x - P(KEY_W), b.y + P(4)),
	    ImVec2(b.x, b.y + P(36)), "Aa", false);
	/* the whole box takes taps and swipes, even when empty */
	spot(K_PEEK, 0, ImVec2(a.x, SDL_min(top, b.y - P(40))), b);
}

/* The line menu, by the line held, inside (sa, sb). */
void draw_menu(ImDrawList *dl, ImVec2 sa, ImVec2 sb)
{
	const ImU32 RED = IM_COL32(255, 143, 143, 255);
	float w = P(MENU_W), head = P(40), rh = P(MENU_ROW), h, x, y;
	int rows[LA_COUNT], n = 0;

	for (int i = 0; i < LA_COUNT; ++i)
		if (i < LA_WARN || S.assist)
			rows[n++] = i;
	h = S.ask >= 0 ? head + P(36) + rh + P(10) : head + (float)n * rh;
	x = SDL_clamp(S.menu_x - w / 2, sa.x + P(8), sb.x - w - P(8));
	y = SDL_clamp(S.menu_y - h / 2, sa.y + P(8), sb.y - h - P(8));
	ImVec2 a(x, y), b(x + w, y + h);

	dl->AddRectFilled(a, b, IM_COL32(14, 16, 20, 245));
	dl->AddRect(a, b, MOD_KEY_EDGE, 0, 0, P(1));
	mod_text(dl, true, P(15), ImVec2(a.x + P(12), a.y + P(11)), w - P(24),
		 MOD_TEXT, S.name);
	y = a.y + head;
	dl->AddLine(ImVec2(a.x, y), ImVec2(b.x, y), MOD_KEY_EDGE, P(1));
	if (S.ask >= 0) {
		float kw = (w - P(30)) / 2;

		mod_text(dl, false, P(14), ImVec2(a.x + P(12), y + P(10)),
			 w - P(24), MOD_TEXT, LA_ASK[S.ask]);
		y += P(36);
		key(dl, K_ASK_YES, 0, ImVec2(a.x + P(10), y),
		    ImVec2(a.x + P(10) + kw, y + rh), "Yes", false);
		key(dl, K_ASK_NO, 0, ImVec2(b.x - P(10) - kw, y),
		    ImVec2(b.x - P(10), y + rh), "No", false);
		return;
	}
	for (int k = 0; k < n; ++k, y += rh) {
		int i = rows[k];
		ImVec2 ra(a.x, y), rb(b.x, y + rh);
		bool warn = i == LA_WARN || i == LA_MUTE;

		if (pressed(K_MENU, i))
			dl->AddRectFilled(ra, rb, MOD_KEY_BG_DOWN);
		mod_text(dl, false, P(14),
			 ImVec2(a.x + P(14), y + (rh - P(17)) / 2), w - P(28),
			 warn ? RED : MOD_TEXT, LA_NAME[i]);
		if (k + 1 < n)
			dl->AddLine(ImVec2(a.x, rb.y), ImVec2(b.x, rb.y),
				    IM_COL32(255, 255, 255, 24), P(1));
		spot(K_MENU, i, ra, rb);
	}
}

void draw_full(ImDrawList *dl, float w, float h, uint64_t now)
{
	ImFont *bf = mod_font(1);
	ImVec2 a(P(MARGIN), P(MARGIN)), b(w * 0.62f, h - P(MARGIN));
	float x;

	(void)now;
	dl->AddRectFilled(a, b, IM_COL32(10, 12, 16, 215));
	dl->AddRect(a, b, MOD_KEY_EDGE, 0, 0, P(1));
	spot(K_SHEET, 0, a, b);

	/* tabs, and the handle: a swipe down here closes the sheet */
	x = a.x;
	for (int t = 0; t < T_COUNT; ++t) {
		char buf[32];

		if (S.unread[t] && t != S.tab)
			snprintf(buf, sizeof(buf), "%s \xc2\xb7 %d",
				 TAB_NAME[t], S.unread[t]);
		else
			snprintf(buf, sizeof(buf), "%s", TAB_NAME[t]);
		float tw = bf->CalcTextSizeA(P(13), FLT_MAX, 0, buf).x + P(20);
		key(dl, K_TAB, t, ImVec2(x, a.y),
		    ImVec2(x + tw, a.y + P(TAB_H)), buf, t == S.tab);
		x += tw;
	}

	/* the bar: channel pill, phrase chips, Aa */
	float by = b.y - P(BAR_H), cy = by + P(6), ch = P(BAR_H - 12);
	char pill[48];
	if (S.say == S_TELL)
		snprintf(pill, sizeof(pill), "\xe2\x86\x92 %s",
			 S.tell_to[0] ? S.tell_to : "Tell");
	else
		snprintf(pill, sizeof(pill), "\xe2\x86\x92 %s",
			 SAY_NAME[S.say]);
	x = a.x + P(6);
	float pw = bf->CalcTextSizeA(P(13), FLT_MAX, 0, pill).x + P(20);
	key(dl, K_PILL, 0, ImVec2(x, cy), ImVec2(x + pw, cy + ch), pill, false,
	    CHAN_COLOR[SAY_CHAN[S.say]]);
	x += pw + P(CHIP_GAP);
	float aa = b.x - P(6) - P(KEY_W);
	for (int i = 0; i < NPHRASES; ++i) {
		float cw =
			bf->CalcTextSizeA(P(13), FLT_MAX, 0, PHRASES[i].label)
				.x +
			P(20);
		if (x + cw > aa - P(CHIP_GAP))
			break;
		key(dl, K_CHIP, i, ImVec2(x, cy), ImVec2(x + cw, cy + ch),
		    PHRASES[i].label, false);
		x += cw + P(CHIP_GAP);
	}
	key(dl, K_AA, 0, ImVec2(aa, cy), ImVec2(aa + P(KEY_W), cy + ch), "Aa",
	    false);

	/* the log */
	S.log_a = ImVec2(a.x + P(10), a.y + P(TAB_H) + P(6));
	S.log_b = ImVec2(b.x - P(10), by - P(4));
	dl->PushClipRect(S.log_a, S.log_b, true);
	S.nshown = 0;
	float top = draw_lines(dl, S.log_a, S.log_b, S.tab, NLINES, S.scroll,
			       now, false, true);
	dl->PopClipRect();
	/* no scrolling past the oldest line */
	if (top > S.log_a.y && S.scroll > 0)
		S.scroll = SDL_max(0.0f, S.scroll - (top - S.log_a.y));
	spot(K_LOG, 0, S.log_a, S.log_b);
	/* over the log only: the keys around it would take its presses */
	if (S.menu)
		draw_menu(dl, S.log_a, S.log_b);
}

/*
 * While the game's input line is open the sheet would cover it: show the
 * newest four lines of the tab above it instead.
 */
void draw_typing(ImDrawList *dl, float w, float h, uint64_t now)
{
	ImVec2 b(w * 0.62f, h - P(BAR_H) - P(MARGIN)),
		a(P(MARGIN), b.y - P(FONT * 1.4f * 5));

	dl->AddRectFilled(ImVec2(a.x - P(6), a.y - P(6)),
			  ImVec2(b.x + P(6), b.y + P(6)),
			  IM_COL32(10, 12, 16, 170));
	draw_lines(dl, a, b, S.tab, 4, 0, now, false);
}

void draw(float w, float h)
{
	ImDrawList *dl = ImGui::GetForegroundDrawList();
	uint64_t now = SDL_GetTicksNS();
	struct mod_rect hits[48];
	int n = 0;

	S.nspots = 0;
	S.pt = mod_points(w);
	if (!xi_game_char()) {
		mods_set_hits(&MOD_CHAT, NULL, 0);
		return;
	}
	if (S.state == FULL && xi_chat_typing())
		draw_typing(dl, w, h, now);
	else if (S.state == FULL)
		draw_full(dl, w, h, now);
	else {
		if (S.tell_when && now - S.tell_when < (uint64_t)TELL_NS)
			draw_tell_card(dl, h, now);
		if (S.state == PEEK)
			draw_peek(dl, h, now);
		else
			draw_hidden(dl, h);
	}
	for (int i = 0; i < S.nspots && n < 48; ++i)
		hits[n++] = mod_rect{ S.spots[i].a.x, S.spots[i].a.y,
				      S.spots[i].b.x - S.spots[i].a.x,
				      S.spots[i].b.y - S.spots[i].a.y };
	mods_set_hits(&MOD_CHAT, hits, n);
}

/* --- touch --------------------------------------------------------------- */

/* The spot under a point: keys first, then the areas behind them. */
const Spot *spot_at(float x, float y)
{
	const Spot *area = NULL;

	for (int i = 0; i < S.nspots; ++i) {
		const Spot *s = &S.spots[i];

		if (x < s->a.x || x >= s->b.x || y < s->a.y || y >= s->b.y)
			continue;
		if (s->kind == K_PEEK || s->kind == K_HIDDEN ||
		    s->kind == K_LOG || s->kind == K_SHEET)
			area = area ? area : s;
		else
			return s;
	}
	return area;
}

void tap(const Spot *s)
{
	switch (s->kind) {
	case K_AA:
		open_input();
		break;
	case K_TAB:
		S.tab = s->i, S.scroll = 0, S.unread[s->i] = 0;
		if (s->i == T_TELLS && S.tell_to[0])
			S.say = S_TELL;
		save_cfg();
		break;
	case K_PILL:
		do
			S.say = (S.say + 1) % S_COUNT;
		while (S.say == S_TELL && !S.tell_to[0]);
		save_cfg();
		break;
	case K_CHIP:
		send_phrase(S.say, S.tell_to, &PHRASES[s->i]);
		break;
	case K_REPLY:
		send_phrase(S_TELL, S.tell_to, &PHRASES[s->i]);
		S.tell_when = 0;
		break;
	case K_PEEK:
	case K_HIDDEN:
		set_state(FULL);
		break;
	case K_MENU:
		run_menu(s->i);
		break;
	case K_ASK_YES:
		if (S.ask >= 0)
			mods_assist(S.name, LA_ASSIST[S.ask]);
		close_menu();
		break;
	case K_ASK_NO:
		close_menu();
		break;
	default:
		break;
	}
}

/* The held pointer went down on the log. */
bool on_log(void)
{
	return (S.press.kind == K_LOG || S.press.kind == K_SHEET) &&
	       S.x0 >= S.log_a.x && S.x0 < S.log_b.x && S.y0 >= S.log_a.y &&
	       S.y0 < S.log_b.y;
}

void pointer(int id, int phase, float x, float y)
{
	if (phase == MOD_DOWN) {
		const Spot *s = spot_at(x, y);

		if (S.held >= 0)
			return;
		S.held = id, S.x0 = x, S.y0 = y;
		S.press = s ? *s : Spot{};
		S.scroll0 = S.scroll;
		S.down_ns = SDL_GetTicksNS();
		S.moved = false;
		/* a press off the open menu only closes it */
		if (S.menu &&
		    (!s || (s->kind != K_MENU && s->kind != K_ASK_YES &&
			    s->kind != K_ASK_NO))) {
			close_menu();
			S.press = Spot{};
		}
		return;
	}
	if (id != S.held)
		return;
	float dx = x - S.x0, dy = y - S.y0;
	if (phase == MOD_MOVE) {
		if (fabsf(dx) >= P(STILL) || fabsf(dy) >= P(STILL))
			S.moved = true;
		if (S.menu)
			return;
		if (S.press.kind == K_LOG ||
		    (S.press.kind == K_SHEET && S.y0 >= S.log_a.y))
			S.scroll = SDL_max(0.0f, S.scroll0 + dy);
		return;
	}
	Spot p = S.press;
	S.held = -1;
	S.press = Spot{};
	if (phase == MOD_CANCEL || p.kind == K_NONE)
		return;
	bool swipe = fabsf(dy) >= P(SWIPE) && fabsf(dy) > fabsf(dx);
	/* the tab row is the sheet's handle; elsewhere a drag scrolls */
	bool handle = p.kind == K_TAB ||
		      (p.kind == K_SHEET && S.y0 < S.log_a.y);
	if (!handle && (p.kind == K_LOG || p.kind == K_SHEET) && swipe)
		return;
	if (p.kind == K_LOG)
		return; /* a scroll */
	if (swipe) {
		if (dy < 0 && S.state != FULL)
			set_state((State)(S.state + 1));
		else if (dy > 0 && S.state != HIDDEN)
			set_state((State)(S.state - 1));
		return;
	}
	const Spot *over = spot_at(x, y);
	if (over && over->kind == p.kind && over->i == p.i)
		tap(&p); /* like a button: fires on release over it */
}

/* --- the mod ------------------------------------------------------------- */

void on(int on)
{
	const char *v = getenv("XI_MODS_FAKE_CHAT");

	S.fake = on && v && v[0] && strcmp(v, "0") != 0;
	if (on)
		load_cfg();
	else
		S.held = -1, S.typing_wait = 0;
}

void frame(void)
{
	char cmd[64];

	/* Full is a sheet: another sheet or Escape puts it back to Peek */
	if (S.state == FULL && !S.sheet) {
		S.sheet = true;
		mods_sheet_claim(&MOD_CHAT);
	} else if (S.state == FULL && !mods_sheet_held(&MOD_CHAT)) {
		set_state(PEEK);
	}
	if (S.fake)
		fake_chat();
	if (S.menu && (S.state != FULL || xi_chat_typing()))
		close_menu();
	/* a still hold on a line opens its menu; the release then does nothing */
	if (S.held >= 0 && on_log() && !S.moved && !S.menu &&
	    SDL_GetTicksNS() - S.down_ns >= (uint64_t)HOLD_NS) {
		open_menu(S.x0, S.y0);
		S.press = Spot{};
	}
	if (!S.typing_wait)
		return;
	if (xi_chat_typing()) {
		say_cmd(S.say, S.tell_to, cmd, sizeof(cmd));
		if (S.say != S_SAY)
			xi_chat_set_input(cmd);
		S.typing_wait = 0;
	} else {
		--S.typing_wait;
	}
}

} // namespace

extern "C" const struct mod MOD_CHAT = {
	"chat",
	"Chat",
	"A touch chat log: tabs, phrase replies and tell cards. Turns off the game's log windows.",
	1u << MOD_BLOCK_CHAT_LOG,
	on,
	frame,
	draw,
	pointer,
	chat,
};
