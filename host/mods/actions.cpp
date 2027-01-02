/*
 * Actions and macros: a touch replacement for the game's command menu and
 * macro palettes. While it is on, the game's own menu and palettes are off
 * (mods_blocks), and so are the on-screen pad's face buttons and L2 / R2.
 *
 * The keys are where mod_side_key and mod_command_block (ui.hpp) put them:
 *
 *  - Tab, NPC and Cancel never change: the game's Tab (next target), F8
 *    (nearest NPC) and Escape. They stand with the keys that open the
 *    sheets, and a mod's sheet hides them all.
 *  - The bottom row is what the game's command menu would offer for the
 *    current target: Attack and Check on a monster, Switch Target and
 *    Disengage while engaged, Invite and Check on a player, and so on.
 *    Talk, Open and Harvest are the game's confirm key. Magic, Abilities,
 *    Trust and Items never change, so they are left out. Your Adventuring Fellow has the game's Talk,
 *    Trade and Disband rows; Disband asks the game's yes or no.
 *    XI_MODS_FAKE_FELLOW=1 takes any NPC for the fellow and only logs.
 *  - Ctrl and Alt open the player's own macros of the current set (the
 *    game's macro files, macros.c) as a 5 x 2 grid above. Opening one closes
 *    the other, and pressing it again closes it. The grid is hidden until
 *    then, so world taps reach the game.
 *  - A swipe up or down on the grid moves to the next or previous set, left
 *    or right to the next or previous book. The choice is kept in
 *    <data>/mod_actions.cfg.
 *
 * Sizes are in points (the window's, so a key keeps its size on any
 * screen), turned into the addons' pixels each frame.
 */
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include <SDL3/SDL.h>

#include "imgui.h"

#include "../svc/game.h"
#include "host.h"
#include "macroio.h"
#include "macros.h"
#include "mods.h"
#include "ui.hpp"
#include "../svc/xi.h"

namespace
{

/* entity_t and target_t (host/addons/game_fields.inc) */
enum : uint32_t {
	ENT_NAME = 0x7C,
	ENT_STATUS = 0x170,
	ENT_SPAWN_FLAGS = 0x1D0,
	ENT_FELLOW = 0x2A0, /* the player's fellow's index, 0 none */
	TARGET_INDEX = 0x0,
	TARGET_ENTITY = 0x8,
};

/* entity Status */
enum { ST_ENGAGED = 1, ST_CHOCOBO = 5, ST_MOUNT = 85 };

/* SpawnFlags */
enum { SPAWN_PC = 0x01, SPAWN_NPC = 0x02, SPAWN_MONSTER = 0x10 };

enum Ctx {
	CTX_NONE,
	CTX_SELF,
	CTX_PLAYER,
	CTX_NPC,
	CTX_DOOR,
	CTX_HELM,
	CTX_MONSTER,
	CTX_ENGAGED,
	CTX_CHOCOBO,
	CTX_MOUNT,
	CTX_TRUST,
	CTX_FELLOW,
	CTX_EVENT,
	CTX_COUNT,
};

/*
 * An entry of the game's command menu: its id there (cmd_do_action, run as
 * the menu does), else a text command, else a key pressed for the game (an
 * SDL scancode). The line is for builds without the game's hooks.
 */
struct Entry {
	const char *label;
	int id;
	const char *line;
	int key;
};

struct Row {
	Entry e[4];
	int n;
};

/* the game's command ids (cmd_do_action) */
enum {
	CMD_ATTACK = 1,
	CMD_HELP = 2,
	CMD_DISENGAGE = 3,
	CMD_CHAT = 4,
	CMD_TELL = 5,
	CMD_CHECK = 10,
	CMD_FISH = 13,
	CMD_DIG = 14,
	CMD_DISMOUNT = 15,
	CMD_INVITE = 16,
	CMD_SWITCH = 18,
	CMD_TRADE = 19,
	CMD_RELEASE = 26,
	/* the fellow's rows of the command menu (playermo) */
	CMD_FELLOW_TALK = 6,
	CMD_FELLOW_DISBAND = 17,
	CMD_FELLOW_TRADE = 20,
};

const int ENTER = SDL_SCANCODE_RETURN;

/* In enum Ctx's order. */
const Row ROWS[CTX_COUNT] = {
	/* nothing targeted: the game's Chat */
	{ { { "Chat", CMD_CHAT, NULL, SDL_SCANCODE_SPACE } }, 1 },
	/* yourself: Check is Fish where you can fish */
	{ { { "Chat", CMD_CHAT, NULL, SDL_SCANCODE_SPACE },
	    { "Fish", CMD_FISH, "/fish", 0 } },
	  2 },
	{ { { "Invite", CMD_INVITE, "/pcmd add <t>", 0 },
	    { "Trade", CMD_TRADE, NULL, 0 },
	    { "Tell", CMD_TELL, NULL, 0 },
	    { "Check", CMD_CHECK, "/check <t>", 0 } },
	  4 },
	{ { { "Talk", 0, NULL, ENTER } }, 1 },
	{ { { "Open", 0, NULL, ENTER } }, 1 },
	{ { { "Harvest", 0, NULL, ENTER } }, 1 },
	{ { { "Check", CMD_CHECK, "/check <t>", 0 },
	    { "Attack", CMD_ATTACK, "/attack <t>", 0 } },
	  2 },
	{ { { "Check", CMD_CHECK, "/check <t>", 0 },
	    { "Switch Target", CMD_SWITCH, "/attack <stnpc>", 0 },
	    { "Call for Help", CMD_HELP, "/help", 0 },
	    { "Disengage", CMD_DISENGAGE, "/attackoff", 0 } },
	  4 },
	{ { { "Dig", CMD_DIG, "/dig", 0 },
	    { "Dismount", CMD_DISMOUNT, "/dismount", 0 } },
	  2 },
	{ { { "Dismount", CMD_DISMOUNT, "/dismount", 0 } }, 1 },
	{ { { "Release", CMD_RELEASE, "/refa <t>", 0 } }, 1 },
	{ { { "Disband", CMD_FELLOW_DISBAND, NULL, 0 },
	    { "Trade", CMD_FELLOW_TRADE, NULL, 0 },
	    { "Talk", CMD_FELLOW_TALK, NULL, ENTER } },
	  3 },
	/* an event's text waits for a confirm, with or without a target */
	{ { { "Next", 0, NULL, ENTER } }, 1 },
};

/* The same for any target. */
const struct {
	int slot, key;
} FIXED[] = {
	{ MOD_SIDE_TAB, SDL_SCANCODE_TAB },
	{ MOD_SIDE_NPC, SDL_SCANCODE_F8 },
	{ MOD_SIDE_CANCEL, SDL_SCANCODE_ESCAPE },
};
enum { NFIXED = SDL_arraysize(FIXED) };

/* points */
const float TAP = 44, TILE_GAP = 4, KEY_GAP = 5, SWIPE = 24;
enum { MAX_KEYS = 2 + 10 + 4 + NFIXED };

enum Palette { NONE = -1, CTRL = 0, ALT = 1 };

/* What a key on screen is. */
enum Kind { K_NONE, K_LAUNCH, K_MACRO, K_ACTION, K_FIXED };
struct Key {
	Kind kind;
	int i; /* palette, macro 0-9, or entry */
	ImVec2 a, b; /* addon pixels */
};

struct State {
	int palette = NONE;
	int book = 0, set = 0;
	struct macro_set macros;
	int loaded = 0;
	int game_set = -1; /* the game's book * 10 + set, -1 before login */
	int sheet = 0; /* a sheet was up in the last frame */
	Ctx ctx = CTX_NONE;
	char target_name[32] = "";
	/* the held pointer */
	int held = -1;
	Key press = {};
	float x0 = 0, y0 = 0, x = 0, y = 0;
	uint64_t last_ns = 0;
	char cfg[1100] = "";
	/* this frame's layout */
	Key keys[MAX_KEYS];
	int nkeys = 0;
	ImVec2 grid_a, grid_b;
	float pt = 1;
} S;

void load_cfg(void)
{
	snprintf(S.cfg, sizeof S.cfg, "%smod_actions.cfg", xi_data_dir());
	FILE *f = fopen(S.cfg, "r");
	if (!f)
		return;
	if (fscanf(f, "book=%d set=%d", &S.book, &S.set) != 2)
		S.book = S.set = 0;
	fclose(f);
	S.book = SDL_clamp(S.book, 0, 39), S.set = SDL_clamp(S.set, 0, 9);
}

void save_cfg(void)
{
	FILE *f = S.cfg[0] ? fopen(S.cfg, "w") : NULL;
	if (f)
		fprintf(f, "book=%d set=%d\n", S.book, S.set), fclose(f);
}

/*
 * The set the game is using comes from its memory: a new character's has the
 * game's own macros, and no file until the first save.
 */
int load_from_game(void)
{
	int book, set;

	if (!mcio_ready() || !mcio_where(&book, &set) || book != S.book ||
	    set != S.set)
		return 0;
	for (int n = 0; n < MCIO_MACROS; ++n) {
		struct macro *m = &S.macros.m[n];
		struct mcio_macro from;

		if (!mcio_read(n, &from))
			return 0;
		snprintf(m->name, sizeof(m->name), "%s", from.name);
		for (int k = 0; k < MCIO_LINES; ++k)
			snprintf(m->line[k], sizeof(m->line[k]), "%s",
				 from.lines[k]);
	}
	return 1;
}

void load_set(void)
{
	S.loaded = load_from_game() || macros_load(S.book, S.set, &S.macros);
}

/* --- the target ---------------------------------------------------------- */

int name_has(const char *name, const char *word)
{
	return strstr(name, word) != NULL;
}

bool fake_fellow(void)
{
	static int on = -1;

	if (on < 0) {
		const char *v = getenv("XI_MODS_FAKE_FELLOW");

		on = v && v[0] && strcmp(v, "0") != 0;
	}
	return on;
}

Ctx read_ctx(void)
{
	S.target_name[0] = 0;
	int32_t me = xi_game_player_index();
	uint32_t self = me >= 0 ? xi_game_entity((uint32_t)me) : 0;
	if (!self)
		return CTX_NONE;
	if (mods_event_busy())
		return CTX_EVENT;
	uint32_t status = xi_game_rd32(self + ENT_STATUS);
	if (status == ST_CHOCOBO)
		return CTX_CHOCOBO;
	if (status == ST_MOUNT)
		return CTX_MOUNT;
	if (status == ST_ENGAGED)
		return CTX_ENGAGED;
	uint32_t t = xi_game_target();
	uint32_t ent = t ? xi_game_rd32(t + TARGET_ENTITY) : 0;
	if (!ent)
		return CTX_NONE;
	uint32_t index = xi_game_rd32(t + TARGET_INDEX);
	xi_game_rd(ent + ENT_NAME, S.target_name, sizeof S.target_name - 1);
	S.target_name[sizeof S.target_name - 1] = 0;
	if ((int32_t)index == me)
		return CTX_SELF;
	uint32_t flags = xi_game_rd32(ent + ENT_SPAWN_FLAGS);
	if (flags & SPAWN_MONSTER)
		return CTX_MONSTER;
	if (flags & SPAWN_PC)
		return CTX_PLAYER;
	if (xi_game_own_trust(ent))
		return CTX_TRUST;
	if ((index && xi_game_rd16(self + ENT_FELLOW) == index) ||
	    fake_fellow())
		return CTX_FELLOW;
	const char *n = S.target_name;
	if (name_has(n, "Door") || name_has(n, "Gate"))
		return CTX_DOOR;
	if (name_has(n, " Point") && !name_has(n, "Home Point"))
		return CTX_HELM;
	return CTX_NPC;
}

/* --- doing things -------------------------------------------------------- */

void run_entry(const Entry *e)
{
	if (S.ctx == CTX_FELLOW && fake_fellow()) {
		fprintf(stderr, "[actions] fake fellow: %s, nothing run\n",
			e->label);
		return;
	}
	if (e->id && mods_game_hooks())
		mods_cmd_action(e->id);
	else if (e->line)
		xi_chat_queue(1, e->line);
	else if (e->key)
		mods_press_key(e->key);
}

void change_set(int dbook, int dset)
{
	S.set += dset, S.book += dbook;
	if (S.set > 9)
		S.set = 0, ++S.book;
	if (S.set < 0)
		S.set = 9, --S.book;
	S.book = (S.book % 40 + 40) % 40;
	load_set();
	save_cfg();
}

/* --- layout -------------------------------------------------------------- */

struct mod_rect rect_of(ImVec2 a, ImVec2 b)
{
	return mod_rect{ a.x, a.y, b.x - a.x, b.y - a.y };
}

void add(Kind k, int i, ImVec2 a, ImVec2 b)
{
	S.keys[S.nkeys++] = Key{ k, i, a, b };
}

/*
 * The target's commands, from the right, each as wide as its words need.
 * They share out what is left of room.
 */
void layout_commands(float right, float cy, float least, float most)
{
	const Row *row = &ROWS[S.ctx];
	float gap = KEY_GAP * S.pt, all = gap * (float)(row->n - 1), want, x, k;
	float tap = TAP * S.pt / 2;

	for (int i = 0; i < row->n; ++i)
		all += mod_key_w(row->e[i].label);
	want = SDL_clamp(all, least, most);
	k = (want - gap * (float)(row->n - 1)) /
	    (all - gap * (float)(row->n - 1));
	x = right - want;
	for (int i = 0; i < row->n; ++i) {
		float kw = mod_key_w(row->e[i].label) * k;

		add(K_ACTION, i, ImVec2(x, cy - tap), ImVec2(x + kw, cy + tap));
		x += kw + gap;
	}
}

void layout(float w, float h)
{
	float pt = S.pt = mod_points(w), gap = TILE_GAP * pt;
	ModBox block = mod_command_block(w, h);
	float cy = block.b.y - mod_key_h() / 2;
	float sw = (mod_phone() ? 56 : 62) * pt;
	float tw = (mod_phone() ? 48 : 60) * pt,
	      th = (mod_phone() ? 42 : 53) * pt;
	float col = block.b.x - sw, most = block.b.x - block.a.x;
	struct mod_rect hits[MAX_KEYS + 1];
	int n = 0;

	S.nkeys = 0;
	for (int p = CTRL; p <= ALT; ++p) {
		float y = block.a.y + (float)p * (th + gap);

		add(K_LAUNCH, p, ImVec2(col, y), ImVec2(block.b.x, y + th));
	}
	S.grid_a = block.a;
	S.grid_b =
		ImVec2(block.a.x + 5 * tw + 4 * gap, block.a.y + 2 * th + gap);
	for (int i = 0; i < 10 && S.palette != NONE; ++i) {
		ImVec2 a(block.a.x + (float)(i % 5) * (tw + gap),
			 block.a.y + (float)(i / 5) * (th + gap));

		add(K_MACRO, i, a, ImVec2(a.x + tw, a.y + th));
	}
	layout_commands(block.b.x, cy,
			S.palette == NONE ? (mod_phone() ? 150 : 180) * pt :
					    most,
			most);
	for (int i = 0; i < NFIXED && !mods_sheet_up(); ++i) {
		ModBox k = mod_side_key(w, h, FIXED[i].slot);

		add(K_FIXED, i, k.a, k.b);
	}

	for (int i = 0; i < S.nkeys; ++i)
		if (S.keys[i].kind != K_MACRO)
			hits[n++] = rect_of(S.keys[i].a, S.keys[i].b);
	if (S.palette != NONE) /* the whole grid, gaps too: swipes */
		hits[n++] = rect_of(S.grid_a, S.grid_b);
	mods_set_hits(&MOD_ACTIONS, hits, n);
}

const Key *key_at(float x, float y)
{
	for (int i = 0; i < S.nkeys; ++i) {
		const Key *k = &S.keys[i];
		if (x >= k->a.x && x < k->b.x && y >= k->a.y && y < k->b.y)
			return k;
	}
	return NULL;
}

/* --- drawing ------------------------------------------------------------- */

/* A tile with its words in the middle, or along the foot as a macro's. */
void draw_tile(ImDrawList *dl, const Key *k, const char *text, int flags,
	       bool foot)
{
	float size = (foot ? 10.0f : 12.0f) * (mod_phone() ? 1 : 1.2f) * S.pt;
	float pad = 2 * S.pt;

	mod_tile(dl, k->a, k->b, flags);
	mod_text(dl, MOD_FONT_BUTTON, size,
		 ImVec2(k->a.x + pad, foot ? k->b.y - size - 3 * S.pt :
					     (k->a.y + k->b.y - size) / 2),
		 k->b.x - k->a.x - 2 * pad, mod_key_ink(flags), text, true);
}

int is_pressed(const Key *k)
{
	return S.held >= 0 && S.press.kind == k->kind && S.press.i == k->i &&
	       S.press.kind != K_NONE;
}

void draw_macro(ImDrawList *dl, const Key *k, int down)
{
	const struct macro *m = &S.macros.m[S.palette * 10 + k->i];
	float size = (mod_phone() ? 10.0f : 11.0f) * S.pt;
	bool empty = !S.loaded || !m->line[0][0];
	char n[4];

	draw_tile(dl, k, m->name, down | (empty ? MOD_KEY_OFF : 0), true);
	snprintf(n, sizeof n, "%d", (k->i + 1) % 10);
	mod_text(dl, MOD_FONT_LABEL, size,
		 ImVec2(k->b.x - 11 * S.pt, k->a.y + 3 * S.pt), 10 * S.pt,
		 empty ? MOD_TEXT_OFF : MOD_TEXT, n);
}

void draw(float w, float h)
{
	if (!xi_game_char())
		return; /* the title and sign-in screens */
	layout(w, h);
	ImDrawList *dl = ImGui::GetForegroundDrawList();
	const Row *row = &ROWS[S.ctx];
	for (int i = 0; i < S.nkeys; ++i) {
		const Key *k = &S.keys[i];
		int down = is_pressed(k) ? MOD_KEY_DOWN : 0;

		switch (k->kind) {
		case K_LAUNCH:
			draw_tile(dl, k, k->i == CTRL ? "Ctrl" : "Alt",
				  down | (S.palette == k->i ? MOD_KEY_ON : 0),
				  false);
			break;
		case K_MACRO:
			draw_macro(dl, k, down);
			break;
		case K_ACTION:
			mod_key(dl, k->a, k->b, row->e[k->i].label, down);
			break;
		case K_FIXED:
			mod_side_draw(dl, ModBox{ k->a, k->b },
				      FIXED[k->i].slot, down);
			break;
		default:
			break;
		}
	}
	if (S.palette != NONE) {
		char set[64];
		snprintf(set, sizeof set, "Book %d   Set %d", S.book + 1,
			 S.set + 1);
		float size = 11.0f * S.pt;
		mod_label(dl, size,
			  ImVec2(S.grid_a.x, S.grid_a.y - size - 4 * S.pt),
			  MOD_TEXT, set);
	}
}

/* --- input --------------------------------------------------------------- */

void pointer(int id, int phase, float x, float y)
{
	if (phase == MOD_DOWN) {
		const Key *k = key_at(x, y);
		S.held = id, S.x0 = S.x = x, S.y0 = S.y = y;
		S.press = k ? *k : Key{};
		return;
	}
	if (id != S.held)
		return;
	S.x = x, S.y = y;
	if (phase == MOD_MOVE)
		return;
	Key k = S.press;
	S.held = -1;
	S.press = Key{};
	if (phase == MOD_CANCEL)
		return;
	float dx = x - S.x0, dy = y - S.y0, swipe = SWIPE * S.pt;
	int on_grid = S.palette != NONE && S.x0 >= S.grid_a.x &&
		      S.x0 < S.grid_b.x && S.y0 >= S.grid_a.y &&
		      S.y0 < S.grid_b.y;
	if (on_grid && (fabsf(dx) >= swipe || fabsf(dy) >= swipe)) {
		if (fabsf(dy) >= fabsf(dx))
			change_set(0, dy < 0 ? 1 : -1); /* up: the next set */
		else
			change_set(dx < 0 ? 1 : -1, 0);
		return;
	}
	const Key *over = key_at(x, y);
	if (!over || over->kind != k.kind || over->i != k.i)
		return; /* like a button: fires on release over it */
	switch (k.kind) {
	case K_LAUNCH:
		S.palette = S.palette == k.i ? NONE : k.i;
		if (S.palette != NONE)
			load_set();
		break;
	case K_MACRO: {
		const struct macro *m = &S.macros.m[S.palette * 10 + k.i];
		if (S.loaded && m->line[0][0])
			macros_run(m);
		break;
	}
	case K_ACTION:
		run_entry(&ROWS[S.ctx].e[k.i]);
		break;
	case K_FIXED:
		mods_press_key(FIXED[k.i].key);
		break;
	default:
		break;
	}
}

/* --- the mod ------------------------------------------------------------- */

void on(int on)
{
	if (on) {
		load_cfg();
		load_set();
	} else {
		S.palette = NONE, S.held = -1;
	}
}

/* Shows the set the game changes to, and what the Macros screen wrote. */
void follow_game(void)
{
	int book, set, sheet = mods_sheet_up();

	if (mods_macro_now(&book, &set) && book * 10 + set != S.game_set) {
		S.game_set = book * 10 + set;
		S.book = book, S.set = set;
		load_set();
	} else if (S.sheet && !sheet) {
		load_set();
	}
	S.sheet = sheet;
}

void frame(void)
{
	uint64_t now = SDL_GetTicksNS();
	double dt = S.last_ns ? (double)(now - S.last_ns) / 1e9 : 0;
	S.last_ns = now;
	macros_frame(dt);
	if (!xi_game_char())
		S.game_set = -1;
	else
		follow_game();
	Ctx c = xi_game_char() ? read_ctx() : CTX_NONE;
	if (c != S.ctx && S.held >= 0 && S.press.kind == K_ACTION)
		S.held = -1,
		S.press = Key{}; /* the row changed under a finger */
	S.ctx = c;
}

} // namespace

extern "C" const struct mod MOD_ACTIONS = {
	"actions",
	"Actions & Macros",
	"Touch keys for the target's actions and your macros. Turns off the game's command menu and macro palettes.",
	1u << MOD_BLOCK_COMMAND_MENU | 1u << MOD_BLOCK_MACROS |
		1u << MOD_BLOCK_FACE_BUTTONS,
	on,
	frame,
	draw,
	pointer,
	NULL,
};
