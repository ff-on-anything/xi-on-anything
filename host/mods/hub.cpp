/*
 * Main menu: the game's main menu as one touch sheet.
 *
 *  - The menu key, or the Menu key on the left edge, opens a grid of the
 *    rows of both pages of the game's menu, in place of that menu
 *    (blocks.c). A tile runs the game's own row, so its checks, sounds and
 *    messages stay. Equipment and Trusts open those mods when they are on.
 *  - Status, Magic, Abilities, Missions, Macros, Communication and Config
 *    open as lists (menulist.cpp). A row opens the game's sub-menu by its
 *    main menu row and runs the sub-menu's row, so the game's own screen
 *    opens. Builds that cannot run those rows open the game's sub-menu.
 *  - Tiles show what changed: job and levels, bag space, party size, the
 *    zone, macro set, tells and new linkshell lines.
 *  - Search and Communication > Friend List open our own screens
 *    (social.cpp) where the build has them. The game asking for its
 *    Friend List opens ours too. The Friend List's Messages tab opens
 *    Messages: tells, PlayOnline messages, linkshell messages, blocked.
 *  - Recent lists the last rows, equip sets and tells, newest first. A
 *    tell opens Messages at that person's tells.
 *  - Game menu opens the game's own menu.
 *
 * Its key in mods.cfg stays "hub", so the saved on or off carries over.
 * Monstrosity keeps the game's menu. Game data is read in frame() on the
 * game thread. draw() uses only that.
 */
#include <stdio.h>
#include <string.h>

#include <SDL3/SDL.h>

#include "imgui.h"

#include "settings.hpp"
#include "../svc/game.h"
#include "host.h"
#include "menulist.hpp"
#include "mods.h"
#include "../svc/res.h"
#include "social.hpp"
#include "ui.hpp"
#include "../svc/xi.h"

namespace
{

/* player_t, partymember_t (host/addons/game_fields.inc) */
enum : uint32_t {
	PL_MAIN_JOB = 0x8,
	PL_MAIN_LEVEL = 0x9,
	PL_SUB_JOB = 0xa,
	PL_SUB_LEVEL = 0xb,
	PM_TARGET_INDEX = 0x1c,
	PM_ZONE = 0x32,
	PM_ACTIVE = 0x7a,
};

/* In the design's order. */
enum Tile {
	T_STATUS,
	T_EQUIP,
	T_MAGIC,
	T_ITEMS,
	T_ABILITIES,
	T_TRUSTS,
	T_PARTY,
	T_TRADE,
	T_SEARCH,
	T_LINKSHELL,
	T_SYNTHESIS,
	T_REGION,
	T_MAP,
	T_MISSIONS,
	T_QUESTS,
	T_KEY_ITEMS,
	T_VIEW_HOUSE,
	T_BAZAAR,
	T_MACROS,
	T_COMM,
	T_HELP_DESK,
	T_CONFIG,
	T_LOG_OUT,
	T_SHUT_DOWN,
	NTILES,
};

/* A tile: its main menu page and row, and the list it opens (-1 none). */
struct TileDef {
	const char *name;
	int page, row, sub;
};

const TileDef TILES[NTILES] = {
	{ "Status", 0, 1, MOD_SUB_STATUS },
	{ "Equipment", 0, 2, -1 },
	{ "Magic", 0, 3, MOD_SUB_MAGIC },
	{ "Items", 0, 4, -1 },
	{ "Abilities", 0, 5, MOD_SUB_ABILITIES },
	{ "Trusts", -1, 0, -1 },
	{ "Party", 0, 6, -1 },
	{ "Trade", 0, 7, -1 },
	{ "Search", 0, 8, -1 },
	{ "Linkshell", 0, 9, -1 },
	{ "Synthesis", 0, 10, -1 },
	{ "Region Info", 0, 11, -1 },
	{ "Map", 0, 12, -1 },
	{ "Missions", 1, 1, MOD_SUB_MISSIONS },
	{ "Quests", 1, 2, -1 },
	{ "Key Items", 1, 3, -1 },
	{ "View House", 1, 4, -1 },
	{ "Bazaar", 1, 5, -1 },
	{ "Macros", 1, 6, MOD_SUB_MACROS },
	{ "Communication", 1, 9, MOD_SUB_COMM },
	{ "Help Desk", 1, 8, -1 },
	{ "Config", 1, 7, MOD_SUB_CONFIG },
	{ "Log Out", 1, 12, -1 },
	{ "Shut Down", 1, 11, -1 },
};

/*
 * A sub-menu row: its label and help line from the client's English
 * layouts (ROM/119/51.DAT, help table 55651), and the row id its input
 * handler takes. In screen order.
 */
struct Entry {
	const char *label, *help;
	int row;
};

const Entry STATUS_ROWS[] = {
	{ "Profile",
	  "View your profile including current allegiance and title.", 1 },
	{ "Job Levels", "View all job levels achieved so far.", 2 },
	{ "Master Levels", "View all master levels achieved so far.", 12 },
	{ "Combat Skl.", "View current combat skills.", 3 },
	{ "Magic Skl.", "View current magic skills.", 4 },
	{ "Craft Skl.", "View current craft skills.", 5 },
	{ "Currencies",
	  "Displays the currencies earned from various pieces of content.", 6 },
	{ "Currencies 2",
	  "Displays the currencies earned from various pieces of content.",
	  10 },
	{ "Unity", "Display a list of items related to Unity Concord.", 11 },
	{ "Play Time", "Display total time spent in Vana'diel.", 9 },
	{ "Merit Points",
	  "Specialize your character by trading merit points for various skill and attribute adjustments.",
	  7 },
	{ "Job Points",
	  "Displays the list of jobs to which you may apply job points.", 8 },
	{ "Trust Ascension",
	  "View alter ego points and change celestite for each alter ego type.",
	  13 },
};

enum { MAGIC_TRUST = 8 };

const Entry MAGIC_ROWS[] = {
	{ "White Magic", "View list of white magic.", 1 },
	{ "Black Magic", "View list of black magic.", 2 },
	{ "Songs", "View list of bard songs.", 3 },
	{ "Ninjutsu", "View list of ninjutsu.", 4 },
	{ "Summoning", "View list of summoning magic.", 5 },
	{ "Blue Magic",
	  "View list of blue magic. Exceeding certain values (8/16/24) allows the bestowal of Job Trait effects.",
	  6 },
	{ "Geomancy", "View list of geomancy.", 7 },
	{ "Trust", "Display a list of Trust magic.", MAGIC_TRUST },
};

const Entry ABILITY_ROWS[] = {
	{ "Job Traits", "View bonuses and other traits of current jobs.", 1 },
	{ "Job Abil.", "Activate special abilities of current jobs.", 2 },
	{ "Weapon Skl.",
	  "Use TP to perform special attacks associated with equipped weapon type.",
	  3 },
	{ "Ranged Atk.", "Attack current target with ranged weapon.", 4 },
	{ "Mount", "Call forth your mount.", 6 },
	{ "Pet Command", "Issue command to pet monster.", 5 },
};

/* The rows have no help lines; the story titles (table 55652) stand in. */
const Entry MISSION_ROWS[] = {
	{ "Nations", "", 1 },
	{ "Zilart", "Rise of the Zilart", 2 },
	{ "Promathia", "Chains of Promathia", 3 },
	{ "Aht Urhgan", "Treasures of Aht Urhgan", 4 },
	{ "Altana", "Wings of the Goddess", 5 },
	{ "Adoulin", "Seekers of Adoulin", 7 },
	{ "Add-ons", "", 6 },
};

const Entry MACRO_ROWS[] = {
	{ "Edit Macro", "Edit the user-defined macros in your macro palettes.",
	  1 },
	{ "Edit Equip. Set", "Edit equipment sets.", 2 },
};

enum { COMM_FRIENDS = 1 };

const Entry COMM_ROWS[] = {
	{ "Friend List", "Use the PlayOnline viewer's Friend List functions.",
	  COMM_FRIENDS },
	{ "Emote List", "Display the Emote List.", 2 },
};

enum { ROW_ADVANCED = 14 };

const Entry CONFIG_ROWS[] = {
	{ "Gameplay", "Adjust in-game settings exclusive to FINAL FANTASY XI.",
	  1 },
	{ "Chat Filters",
	  "Adjust the filter settings for text in the log window.", 2 },
	{ "Font Colors",
	  "Adjust the color of different types of text in the log window.", 3 },
	{ "Windows", "Adjust log window settings.", 4 },
	{ "Log",
	  "Designate which messages appear in which window. Only active when multiple log windows are displayed.",
	  10 },
	{ "Misc.", "Adjust miscellaneous settings for FINAL FANTASY XI.", 5 },
	{ "Misc. 2",
	  "Adjust other miscellaneous settings for FINAL FANTASY XI.", 6 },
	{ "Misc. 3",
	  "Adjust further miscellaneous settings for FINAL FANTASY XI.", 11 },
	{ "Misc. 4",
	  "Adjust yet more miscellaneous settings for FINAL FANTASY XI.", 12 },
	{ "Effects", "Remove onscreen battle effects to improve frame rate.",
	  7 },
	{ "Mouse/Cam.", "Adjust the mouse and camera settings.", 8 },
	{ "Global", "Adjust global options that affect all of PlayOnline.", 9 },
	{ "Gamepad", "Boots up the FINAL FANTASY XI GAMEPAD Config program.",
	  13 },
	/* host/modern.c's, after the game's last: only when it is there */
	{ "Advanced",
	  "Display, graphics, shadows, lighting, atmosphere, water, the interface and addons.",
	  ROW_ADVANCED },
};

struct SubDef {
	int tile;
	const Entry *rows;
	int nrows;
};

/* By enum ModSubMenu. */
const SubDef SUBS[MOD_SUB_COUNT] = {
	{ T_STATUS, STATUS_ROWS, (int)SDL_arraysize(STATUS_ROWS) },
	{ T_MAGIC, MAGIC_ROWS, (int)SDL_arraysize(MAGIC_ROWS) },
	{ T_ABILITIES, ABILITY_ROWS, (int)SDL_arraysize(ABILITY_ROWS) },
	{ T_MISSIONS, MISSION_ROWS, (int)SDL_arraysize(MISSION_ROWS) },
	{ T_MACROS, MACRO_ROWS, (int)SDL_arraysize(MACRO_ROWS) },
	{ T_COMM, COMM_ROWS, (int)SDL_arraysize(COMM_ROWS) },
	{ T_CONFIG, CONFIG_ROWS, (int)SDL_arraysize(CONFIG_ROWS) },
};

enum {
	RECENT = 6,
	MAX_SPOTS = 48,
	MAX_ROWS = 16,
	/* Recent's arg for a sub-menu row: RECENT_ROW + sub * 32 + i */
	RECENT_ROW = 100,
	/* the levels past the lists: social.cpp's screens, then Config */
	LEVEL_SOCIAL = MOD_SUB_COUNT,
	LEVEL_CONFIG = LEVEL_SOCIAL + 8,
};

/* points */
const float SIDE = 58, TOP = 14, KEY = 44, HEAD_H = 44, GAP = 6, TILE_H = 58,
	    RECENT_W = 150;

const ImU32 BADGE = IM_COL32(220, 70, 60, 255), SCRIM = IM_COL32(0, 0, 0, 184),
	    TILE_BG = IM_COL32(16, 16, 16, 235),
	    TILE_EDGE = IM_COL32(42, 42, 42, 255),
	    DIM = IM_COL32(154, 154, 154, 255);

enum Kind {
	K_NONE,
	K_BACK, /* outside the sheet */
	K_SHEET,
	K_KEY,
	K_CLOSE,
	K_GAME_MENU,
	K_TIME,
	K_TILE,
	K_RECENT,
};

struct Spot {
	Kind kind;
	int i;
	ImVec2 a, b;
};

struct TileNow {
	char sub[48];
	int badge;
	bool hot, grey;
};

struct RecentNow {
	int kind, arg;
	char text[48];
};

struct St {
	bool open = false;
	/* the list shown (enum ModSubMenu), a screen, or -1 the grid */
	int level = -1;
	int parent = -1; /* where a screen's Back goes */
	int tells = 0, tells_seen = 0, linkshell = 0; /* since last looked */
	/* read in frame() */
	TileNow tiles[NTILES] = {};
	bool mog = false, trust_mod = false, advanced = false;
	RecentNow recent[RECENT] = {};
	int nrecent = 0;
	/* the held pointer; list: it went to the list */
	int held = -1;
	bool list = false;
	Spot press = {};
	/* this frame's layout */
	Spot spots[MAX_SPOTS];
	int nspots = 0;
	float pt = 1;
	MenuList menu;
} S;

/* The social.cpp screen shown, or -1. */
int social(void)
{
	return S.level >= LEVEL_SOCIAL && S.level < LEVEL_CONFIG ?
		       S.level - LEVEL_SOCIAL :
		       -1;
}

/* The rows a list shows: Config's Advanced only where it exists. */
int sub_rows(int sub)
{
	int n = SUBS[sub].nrows;

	return sub == MOD_SUB_CONFIG && !S.advanced ? n - 1 : n;
}

int lang(void)
{
	return xi_game_language() == 0 ? 1 : 0;
}

const char *tile_name(int t)
{
	return t == T_MAP && S.mog ? "Mog House" : TILES[t].name;
}

/* --- what the tiles show ------------------------------------------------- */

const char *job_abbr(int id)
{
	const ResJob *j = id ? res_job((uint32_t)id) : NULL;

	return j && j->abbr[lang()] ? j->abbr[lang()] : "";
}

void read_jobs(void)
{
	uint32_t p = xi_game_player();
	TileNow *t = &S.tiles[T_STATUS];
	int mj, sj;

	t->sub[0] = 0;
	S.tiles[T_ABILITIES].sub[0] = 0;
	if (!p)
		return;
	mj = xi_game_rd8(p + PL_MAIN_JOB);
	sj = xi_game_rd8(p + PL_SUB_JOB);
	if (sj)
		snprintf(t->sub, sizeof(t->sub), "%s%d / %s%d", job_abbr(mj),
			 xi_game_rd8(p + PL_MAIN_LEVEL), job_abbr(sj),
			 xi_game_rd8(p + PL_SUB_LEVEL));
	else if (mj)
		snprintf(t->sub, sizeof(t->sub), "%s%d", job_abbr(mj),
			 xi_game_rd8(p + PL_MAIN_LEVEL));
	if (mj)
		snprintf(S.tiles[T_ABILITIES].sub,
			 sizeof(S.tiles[T_ABILITIES].sub), "%s", job_abbr(mj));
}

/* Party size, and how many of them are trusts you called. */
void read_party(void)
{
	int members = 0, trusts = 0;
	uint32_t pm0 = xi_game_party_member(0);
	const ResZone *z;

	for (uint32_t i = 0; i < 6; ++i) {
		uint32_t p = xi_game_party_member(i);

		if (!p || !xi_game_rd8(p + PM_ACTIVE))
			continue;
		++members;
		if (i && xi_game_own_trust(xi_game_entity(
				 xi_game_rd32(p + PM_TARGET_INDEX))))
			++trusts;
	}
	snprintf(S.tiles[T_PARTY].sub, sizeof(S.tiles[T_PARTY].sub), "%d/6",
		 members ? members : 1);
	S.tiles[T_TRUSTS].sub[0] = 0;
	if (trusts)
		snprintf(S.tiles[T_TRUSTS].sub, sizeof(S.tiles[T_TRUSTS].sub),
			 "%d called", trusts);
	else if (S.trust_mod)
		snprintf(S.tiles[T_TRUSTS].sub, sizeof(S.tiles[T_TRUSTS].sub),
			 "Opens mod");
	S.tiles[T_PARTY].grey = mods_party_trusts_only() != 0;

	z = pm0 ? res_zone(xi_game_rd16(pm0 + PM_ZONE)) : NULL;
	snprintf(S.tiles[T_MAP].sub, sizeof(S.tiles[T_MAP].sub), "%s",
		 z && z->name[lang()] ? z->name[lang()] : "");
}

void read_recent(void)
{
	const char *text;

	S.nrecent = 0;
	while (S.nrecent < RECENT) {
		RecentNow *r = &S.recent[S.nrecent];

		if (!mods_recent_get(S.nrecent, &r->kind, &r->arg, &text))
			break;
		snprintf(r->text, sizeof(r->text), "%s", text);
		++S.nrecent;
	}
}

void set_sub(int t, const char *fmt, int n)
{
	S.tiles[t].sub[0] = 0;
	if (n > 0)
		snprintf(S.tiles[t].sub, sizeof(S.tiles[t].sub), fmt, n);
}

void refresh(void)
{
	int c = xi_game_container_count(0), m = xi_game_container_max(0);
	int book, set, own;

	S.trust_mod = mods_blocks(MOD_BLOCK_TRUST_LIST) != 0;
	S.advanced = mods_config_advanced() != 0;
	read_jobs();
	read_party();
	read_recent();
	/* slots run 1..max-1 */
	S.tiles[T_ITEMS].sub[0] = 0;
	if (c >= 0 && m > 1)
		snprintf(S.tiles[T_ITEMS].sub, sizeof(S.tiles[T_ITEMS].sub),
			 "%d/%d", c, m - 1);
	S.tiles[T_MACROS].sub[0] = 0;
	if (mods_macro_now(&book, &set))
		snprintf(S.tiles[T_MACROS].sub, sizeof(S.tiles[T_MACROS].sub),
			 "Book %d, Set %d", book + 1, set + 1);
	snprintf(S.tiles[T_EQUIP].sub, sizeof(S.tiles[T_EQUIP].sub), "%s",
		 mods_blocks(MOD_BLOCK_EQUIP_WINDOW) ? "Opens mod" : "");
	set_sub(T_MAGIC, "%d lists", (int)SDL_arraysize(MAGIC_ROWS));
	set_sub(T_CONFIG, "%d pages", sub_rows(MOD_SUB_CONFIG));
	S.mog = mods_mog_house(&own) != 0;
	S.tiles[T_MAP].grey = S.mog && !own;
	set_sub(T_LINKSHELL, "%d new", S.linkshell);
	S.tiles[T_LINKSHELL].badge = S.linkshell;
	S.tiles[T_LINKSHELL].hot = S.linkshell > 0;
	set_sub(T_COMM, S.tells_seen == 1 ? "%d tell" : "%d tells",
		S.tells_seen);
	S.tiles[T_COMM].hot = S.tells_seen > 0;
}

/* --- opening and running ------------------------------------------------- */

void open_sheet(void)
{
	S.open = true;
	S.level = -1;
	S.tells_seen = S.tells;
	S.tells = 0;
	mods_sheet_claim(&MOD_HUB);
	refresh();
}

/* Recent keeps the Config page the player was last on. */
void config_recent(int page)
{
	char text[48];

	snprintf(text, sizeof(text), "%s / %s", TILES[T_CONFIG].name,
		 CONFIG_ROWS[page].label);
	mods_recent_add(MOD_RECENT_TILE,
			RECENT_ROW + MOD_SUB_CONFIG * 32 + page, text);
}

void leave_screen(void)
{
	if (social() >= 0) {
		social_close();
	} else if (S.level == LEVEL_CONFIG) {
		config_recent(config_page());
		config_close();
	}
}

void close_sheet(void)
{
	leave_screen();
	S.open = false;
	S.level = -1;
	S.list = false;
	menu_list_reset(&S.menu);
	mods_sheet_release(&MOD_HUB);
}

void open_list(int sub)
{
	leave_screen();
	if (S.level < 0 || S.level >= LEVEL_SOCIAL)
		menu_list_reset(&S.menu);
	else
		menu_list_rows_top(&S.menu);
	S.level = sub;
}

/* Back one level: a screen goes where it came from, a list to the grid. */
void go_back(void)
{
	int to = social() >= 0 ? S.parent : -1;

	leave_screen();
	if (to >= 0) {
		open_list(to);
	} else {
		S.level = -1;
		menu_list_reset(&S.menu);
	}
}

void open_social(int screen, int parent)
{
	leave_screen();
	S.level = LEVEL_SOCIAL + screen;
	S.parent = parent;
	social_open(screen);
}

/* Config's pages drawn by settings.cpp, by CONFIG_ROWS index. */
void open_config(int page)
{
	leave_screen();
	S.level = LEVEL_CONFIG;
	S.parent = -1;
	config_open(page);
}

/* A Config row that is the game's or the host's page. */
void run_config_game(int page)
{
	close_sheet();
	if (!mods_sub_menu_row(MOD_SUB_CONFIG, CONFIG_ROWS[page].row))
		mods_game_main_menu();
}

/* Search and Friend List: our screens, in the sheet. */
bool run_social(int screen, int parent)
{
	if (!social_ready(screen))
		return false;
	if (screen == SOCIAL_SEARCH)
		mods_recent_add(MOD_RECENT_TILE, T_SEARCH,
				TILES[T_SEARCH].name);
	else if (screen == SOCIAL_FRIENDS)
		mods_recent_add(MOD_RECENT_TILE, RECENT_ROW + MOD_SUB_COMM * 32,
				"Communication / Friend List");
	if (!S.open)
		open_sheet();
	open_social(screen, parent);
	return true;
}

/* The comm list goes back from Friend List where the build runs it. */
int friends_parent(void)
{
	return mods_sub_menu_driven(MOD_SUB_COMM) ? MOD_SUB_COMM : -1;
}

void open_trusts(void)
{
	if (mods_blocks(MOD_BLOCK_TRUST_LIST))
		mods_request_open(MOD_BLOCK_TRUST_LIST);
	else
		mods_game_trust_list();
}

/* The game's own menu stands in for a row this build cannot run. */
void main_row(int page, int row)
{
	if (!mods_main_menu_row(page, row))
		mods_game_main_menu();
}

/* Mods that replace a window open it; otherwise the game's own row. */
void run_tile(int t)
{
	mods_recent_add(MOD_RECENT_TILE, t, tile_name(t));
	switch (t) {
	case T_EQUIP:
		if (!mods_blocks(MOD_BLOCK_EQUIP_WINDOW))
			main_row(0, 2);
		else if (!mods_equip_open())
			mods_request_open(MOD_BLOCK_EQUIP_WINDOW);
		break;
	case T_TRUSTS:
		open_trusts();
		break;
	case T_TRADE:
		/* its row uses the menu's own window: only the menu runs it */
		mods_game_main_menu();
		break;
	case T_MAP: {
		int own;

		mods_map_mode(mods_mog_house(&own));
		main_row(0, 12);
		break;
	}
	case T_LINKSHELL:
		S.linkshell = 0;
		main_row(0, 9);
		break;
	default:
		if (TILES[t].sub >= 0) {
			/* the game's sub-menu, when its rows cannot be run */
			if (!mods_sub_menu_row(TILES[t].sub, 0))
				mods_game_main_menu();
		} else {
			main_row(TILES[t].page, TILES[t].row);
		}
		break;
	}
}

void run_row(int sub, int i)
{
	const Entry *e = &SUBS[sub].rows[i];
	char text[48];

	snprintf(text, sizeof(text), "%s / %s", TILES[SUBS[sub].tile].name,
		 e->label);
	mods_recent_add(MOD_RECENT_TILE, RECENT_ROW + sub * 32 + i, text);
	if (sub == MOD_SUB_MAGIC && e->row == MAGIC_TRUST && S.trust_mod)
		open_trusts();
	else if (!mods_sub_menu_row(sub, e->row))
		mods_game_main_menu();
}

void run_recent(const RecentNow *r)
{
	int sub = (r->arg - RECENT_ROW) / 32, i = (r->arg - RECENT_ROW) % 32;

	if (r->kind == MOD_RECENT_EQSET) {
		if (mods_eqset_apply(r->arg))
			mods_recent_add(MOD_RECENT_EQSET, r->arg, r->text);
	} else if (r->kind != MOD_RECENT_TILE) {
		return;
	} else if (r->arg >= 0 && r->arg < NTILES) {
		if (!S.tiles[r->arg].grey)
			run_tile(r->arg);
	} else if (r->arg >= RECENT_ROW && sub < MOD_SUB_COUNT &&
		   i < sub_rows(sub)) {
		run_row(sub, i);
	}
}

/* --- drawing ------------------------------------------------------------- */

float P(float points)
{
	return points * S.pt;
}

void spot(Kind k, int i, ImVec2 a, ImVec2 b)
{
	if (S.nspots < MAX_SPOTS)
		S.spots[S.nspots++] = Spot{ k, i, a, b };
}

bool pressed(Kind k, int i)
{
	return S.held >= 0 && !S.list && S.press.kind == k && S.press.i == i;
}

float text_h(float size)
{
	return mod_font(1)->CalcTextSizeA(P(size), FLT_MAX, 0, "A").y;
}

void key(ImDrawList *dl, Kind k, int i, ImVec2 a, ImVec2 b, const char *t,
	 bool lit = false, float size = 12)
{
	float pad = P(4);

	dl->AddRectFilled(a, b,
			  lit		? MOD_KEY_LIT :
			  pressed(k, i) ? MOD_KEY_BG_DOWN :
					  MOD_KEY_BG);
	dl->AddRect(a, b, MOD_KEY_EDGE, 0, 0, P(1));
	mod_text(dl, true, P(size),
		 ImVec2(a.x + pad, a.y + (b.y - a.y - text_h(size)) / 2),
		 b.x - a.x - 2 * pad, lit ? MOD_TEXT_DARK : MOD_TEXT, t, true);
	spot(k, i, a, b);
}

/* A count in a red pill, its right edge at x. */
void badge(ImDrawList *dl, float x, float y, int n)
{
	char t[8];
	float size = P(11), h = P(16), w;

	snprintf(t, sizeof(t), "%d", n > 99 ? 99 : n);
	w = SDL_max(h,
		    mod_font(1)->CalcTextSizeA(size, FLT_MAX, 0, t).x + P(8));
	dl->AddRectFilled(ImVec2(x - w, y), ImVec2(x, y + h), BADGE, h / 2);
	mod_text(dl, true, size, ImVec2(x - w, y + P(1)), w, MOD_TEXT, t, true);
}

void draw_tile(ImDrawList *dl, int t, ImVec2 a, ImVec2 b)
{
	const TileNow *n = &S.tiles[t];
	float pad = P(9), rx = b.x - pad;

	dl->AddRectFilled(a, b,
			  pressed(K_TILE, t) && !n->grey ? MOD_KEY_BG_DOWN :
							   TILE_BG);
	dl->AddRect(a, b, TILE_EDGE, 0, 0, P(1));
	if (n->badge > 0) {
		badge(dl, rx, a.y + P(7), n->badge);
		rx -= P(24);
	}
	mod_text(dl, false, P(12.5f), ImVec2(a.x + pad, a.y + P(8)),
		 rx - a.x - pad, n->grey ? MOD_TEXT_DIM : MOD_TEXT,
		 tile_name(t));
	if (n->sub[0])
		mod_text(dl, true, P(10.5f),
			 ImVec2(a.x + pad, b.y - P(8) - text_h(10.5f)),
			 b.x - a.x - 2 * pad,
			 n->grey ? MOD_TEXT_DIM :
			 n->hot	 ? MOD_TEXT :
				   DIM,
			 n->sub);
	spot(K_TILE, t, a, b);
}

/* One line of the last rows, under the grid. */
void draw_recent(ImDrawList *dl, ImVec2 a, ImVec2 b)
{
	static const char *const KINDS[3] = { "Menu", "Equip set", "Tell" };
	float x = a.x + P(70), pad = P(8), w = P(RECENT_W);

	mod_text(dl, true, P(11), ImVec2(a.x, (a.y + b.y - text_h(11)) / 2),
		 P(64), DIM, S.nrecent ? "RECENT" : "RECENT: NONE");
	for (int i = 0; i < S.nrecent && x + w <= b.x; ++i, x += w + P(GAP)) {
		const RecentNow *r = &S.recent[i];
		ImVec2 ra(x, a.y), rb(x + w, b.y);

		dl->AddRectFilled(ra, rb,
				  pressed(K_RECENT, i) ? MOD_KEY_BG_DOWN :
							 TILE_BG);
		dl->AddRect(ra, rb, TILE_EDGE, 0, 0, P(1));
		mod_text(dl, false, P(10), ImVec2(ra.x + pad, ra.y + P(5)),
			 w - 2 * pad, DIM,
			 r->kind >= 0 && r->kind < 3 ? KINDS[r->kind] : "");
		mod_text(dl, true, P(12),
			 ImVec2(ra.x + pad, rb.y - P(5) - text_h(12)),
			 w - 2 * pad, MOD_TEXT, r->text);
		spot(K_RECENT, i, ra, rb);
	}
}

void draw_grid(ImDrawList *dl, ImVec2 a, ImVec2 b)
{
	float y = a.y + P(HEAD_H) + P(10), x = b.x, gap = P(GAP);
	float tw = (b.x - a.x - 5 * gap) / 6, th, room;

	dl->AddText(mod_font(1), P(13),
		    ImVec2(a.x, a.y + (P(HEAD_H) - text_h(13)) / 2), MOD_TEXT,
		    "MENU");
	key(dl, K_CLOSE, 0, ImVec2(x - P(80), a.y), ImVec2(x, a.y + P(KEY)),
	    "Close");
	x -= P(80) + gap;
	key(dl, K_GAME_MENU, 0, ImVec2(x - P(110), a.y),
	    ImVec2(x, a.y + P(KEY)), "Game menu");
	x -= P(110) + gap;
	/* Current Time: the 24th row, which only prints to the log */
	key(dl, K_TIME, 0, ImVec2(x - P(70), a.y), ImVec2(x, a.y + P(KEY)),
	    "Time");

	/* Recent takes a line under the grid when there is room for it */
	room = b.y - y - 3 * gap;
	th = SDL_min(P(TILE_H), (room - P(KEY) - P(10)) / 4);
	if (th < P(KEY))
		th = SDL_min(P(TILE_H), room / 4);
	for (int t = 0; t < NTILES; ++t) {
		float tx = a.x + (float)(t % 6) * (tw + gap);
		float ty = y + (float)(t / 6) * (th + gap);

		draw_tile(dl, t, ImVec2(tx, ty), ImVec2(tx + tw, ty + th));
	}
	y += 4 * th + 3 * gap + P(10);
	if (b.y - y >= P(KEY))
		draw_recent(dl, ImVec2(a.x, y), ImVec2(b.x, y + P(KEY)));
}

void draw_list(ImDrawList *dl, ImVec2 a, ImVec2 b)
{
	static MenuRow rows[MAX_ROWS];
	static const char *side[MOD_SUB_COUNT];
	const SubDef *d = &SUBS[S.level];
	char crumb[48];
	MenuListView v;

	for (int s = 0; s < MOD_SUB_COUNT; ++s)
		side[s] = TILES[SUBS[s].tile].name;
	for (int i = 0; i < sub_rows(S.level) && i < MAX_ROWS; ++i) {
		const Entry *e = &d->rows[i];
		bool mod = S.level == MOD_SUB_MAGIC && e->row == MAGIC_TRUST &&
			   S.trust_mod;

		rows[i] = MenuRow{
			e->label, e->help, mod ? MENU_END_MOD : MENU_END_NAV,
			false,	  0,	   NULL,
			0
		};
	}
	snprintf(crumb, sizeof(crumb), "Menu / %s", TILES[d->tile].name);
	v.crumb = crumb;
	v.title = TILES[d->tile].name;
	v.side_title = "Menu";
	v.side = side;
	v.nside = MOD_SUB_COUNT;
	v.side_lit = S.level;
	v.rows = rows;
	v.nrows = SDL_min(sub_rows(S.level), (int)MAX_ROWS);
	menu_list_draw(&S.menu, dl, a, b, S.pt, &v);
}

void draw_config(ImDrawList *dl, ImVec2 a, ImVec2 b)
{
	static const char *names[CONFIG_PAGES], *helps[CONFIG_PAGES];
	int n = SDL_min(sub_rows(MOD_SUB_CONFIG), (int)CONFIG_PAGES);

	for (int i = 0; i < n; ++i) {
		names[i] = CONFIG_ROWS[i].label;
		helps[i] = CONFIG_ROWS[i].help;
	}
	config_draw(dl, a, b, S.pt, names, helps, n);
}

void draw_sheet(ImDrawList *dl, float w, float h)
{
	float cw = SDL_min(w - 2 * P(SIDE), P(900));
	float ch = SDL_min(h - 2 * P(TOP), P(560));
	ImVec2 a((w - cw) / 2, (h - ch) / 2), b(a.x + cw, a.y + ch);

	/* a tap outside the sheet closes it */
	dl->AddRectFilled(ImVec2(0, 0), ImVec2(w, h), SCRIM);
	spot(K_BACK, 0, ImVec2(0, 0), ImVec2(w, h));
	spot(K_SHEET, 0, a, b);
	if (social() >= 0)
		social_draw(dl, a, b, S.pt);
	else if (S.level == LEVEL_CONFIG)
		draw_config(dl, a, b);
	else if (S.level >= 0)
		draw_list(dl, a, b);
	else
		draw_grid(dl, a, b);
}

void draw(float w, float h)
{
	ImDrawList *dl = ImGui::GetForegroundDrawList();
	struct mod_rect hits[2];
	float kx, ky;
	int n = 0;

	S.nspots = 0;
	S.pt = mod_points(w);
	if (!xi_game_char()) {
		mods_set_hits(&MOD_HUB, NULL, 0);
		return;
	}
	if (S.open) {
		draw_sheet(dl, w, h);
		hits[n++] = mod_rect{ 0, 0, w, h };
	}
	/* over the Trusts mod's key, on the same edge */
	kx = P(4);
	ky = (h - P(KEY)) / 2 - P(KEY) - P(6);
	key(dl, K_KEY, 0, ImVec2(kx, ky), ImVec2(kx + P(KEY), ky + P(KEY)),
	    "Menu", S.open, 11);
	if (S.tells > 0 && !S.open)
		badge(dl, kx + P(KEY) + P(4), ky - P(4), S.tells);
	hits[n++] = mod_rect{ kx, ky, P(KEY), P(KEY) };
	mods_set_hits(&MOD_HUB, hits, n);
}

/* --- touch --------------------------------------------------------------- */

/* The last spot drawn is on top: the backdrop comes first. */
const Spot *spot_at(float x, float y)
{
	for (int i = S.nspots - 1; i >= 0; --i) {
		const Spot *s = &S.spots[i];

		if (x >= s->a.x && x < s->b.x && y >= s->a.y && y < s->b.y)
			return s;
	}
	return NULL;
}

/* Recent's "Tell from Name" (chat() below writes it). */
const char *tell_entry_name(const char *t)
{
	static const char FROM[] = "Tell from ";

	return strncmp(t, FROM, sizeof(FROM) - 1) ? t : t + sizeof(FROM) - 1;
}

void tap(const Spot *s)
{
	switch (s->kind) {
	case K_KEY:
		/* through the game's checks; the wrap asks for the sheet */
		if (S.open)
			close_sheet();
		else if (!mods_main_menu_key() && mods_main_menu_ok())
			open_sheet();
		break;
	case K_BACK:
	case K_CLOSE:
		close_sheet();
		break;
	case K_GAME_MENU:
		close_sheet();
		mods_game_main_menu();
		break;
	case K_TIME:
		close_sheet();
		main_row(1, 10);
		break;
	case K_TILE: {
		int t = s->i, sub;

		if (t < 0 || t >= NTILES || S.tiles[t].grey)
			break;
		if (t == T_SEARCH && run_social(SOCIAL_SEARCH, -1))
			break;
		sub = TILES[t].sub;
		if (sub == MOD_SUB_CONFIG && config_ready()) {
			open_config(CONFIG_GAMEPLAY);
			break;
		}
		if (sub >= 0 && mods_sub_menu_driven(sub)) {
			open_list(sub);
			break;
		}
		close_sheet();
		run_tile(t);
		break;
	}
	case K_RECENT: {
		const RecentNow *r;

		if (s->i < 0 || s->i >= S.nrecent)
			break;
		r = &S.recent[s->i];
		if (r->kind == MOD_RECENT_TELL &&
		    run_social(SOCIAL_MESSAGES, -1)) {
			social_open_tells(tell_entry_name(r->text));
			break;
		}
		if (r->kind == MOD_RECENT_TILE && r->arg == T_SEARCH &&
		    run_social(SOCIAL_SEARCH, -1))
			break;
		if (r->kind == MOD_RECENT_TILE &&
		    r->arg == RECENT_ROW + MOD_SUB_COMM * 32 &&
		    run_social(SOCIAL_FRIENDS, friends_parent()))
			break;
		if (r->kind == MOD_RECENT_TILE && config_ready() &&
		    r->arg >= RECENT_ROW + MOD_SUB_CONFIG * 32 &&
		    r->arg < RECENT_ROW + MOD_SUB_CONFIG * 32 +
				     sub_rows(MOD_SUB_CONFIG)) {
			open_config(r->arg - RECENT_ROW - MOD_SUB_CONFIG * 32);
			break;
		}
		close_sheet();
		run_recent(r);
		break;
	}
	default:
		break;
	}
}

void list_tap(int kind, int i)
{
	switch (kind) {
	case MENU_TAP_BACK:
		go_back();
		break;
	case MENU_TAP_CLOSE:
		close_sheet();
		break;
	case MENU_TAP_SIDE:
		if (i < 0 || i >= MOD_SUB_COUNT || i == S.level)
			break;
		if (i == MOD_SUB_CONFIG && config_ready()) {
			open_config(CONFIG_GAMEPLAY);
			break;
		}
		if (mods_sub_menu_driven(i)) {
			open_list(i);
			break;
		}
		close_sheet();
		run_tile(SUBS[i].tile);
		break;
	case MENU_TAP_ROW: {
		int sub = S.level;

		if (sub < 0 || sub >= MOD_SUB_COUNT || i < 0 ||
		    i >= sub_rows(sub))
			break;
		if (sub == MOD_SUB_COMM &&
		    SUBS[sub].rows[i].row == COMM_FRIENDS &&
		    run_social(SOCIAL_FRIENDS, MOD_SUB_COMM))
			break;
		if (sub == MOD_SUB_CONFIG && config_ready()) {
			open_config(i);
			break;
		}
		close_sheet();
		run_row(sub, i);
		break;
	}
	default:
		break;
	}
}

void pointer(int id, int phase, float x, float y)
{
	int i = -1, t;

	if (phase == MOD_DOWN) {
		const Spot *s = spot_at(x, y);

		if (S.held >= 0)
			return;
		S.held = id;
		/* the sheet's inside belongs to the list when one is shown */
		S.list = S.level >= 0 && s && s->kind == K_SHEET;
		S.press = s && !S.list ? *s : Spot{};
		if (S.list && social() >= 0)
			social_pointer(id, phase, x, y);
		else if (S.list && S.level == LEVEL_CONFIG)
			config_pointer(id, phase, x, y);
		else if (S.list)
			menu_list_pointer(&S.menu, id, phase, x, y, &i);
		return;
	}
	if (id != S.held)
		return;
	if (S.list && social() >= 0) {
		t = social_pointer(id, phase, x, y);
		if (phase == MOD_MOVE)
			return;
		S.held = -1;
		S.list = false;
		if (t == SOCIAL_BACK)
			go_back();
		else if (t == SOCIAL_CLOSE)
			close_sheet();
		return;
	}
	if (S.list && S.level == LEVEL_CONFIG) {
		t = config_pointer(id, phase, x, y);
		if (phase == MOD_MOVE)
			return;
		S.held = -1;
		S.list = false;
		if (t == CONFIG_BACK)
			go_back();
		else if (t == CONFIG_CLOSE)
			close_sheet();
		else if (t == CONFIG_GAME)
			run_config_game(config_page());
		return;
	}
	if (S.list) {
		t = menu_list_pointer(&S.menu, id, phase, x, y, &i);
		if (phase == MOD_MOVE)
			return;
		S.held = -1;
		S.list = false;
		list_tap(t, i);
		return;
	}
	if (phase == MOD_MOVE)
		return;
	Spot p = S.press;

	S.held = -1;
	S.press = Spot{};
	if (phase == MOD_CANCEL || p.kind == K_NONE)
		return;
	const Spot *over = spot_at(x, y);
	if (over && over->kind == p.kind && over->i == p.i)
		tap(&p); /* like a button: fires on release over it */
}

/* --- the mod ------------------------------------------------------------- */

void on(int on)
{
	if (!on) {
		leave_screen();
		S.open = false;
		S.level = -1;
		S.held = -1;
		S.list = false;
		menu_list_reset(&S.menu);
	}
}

void frame(void)
{
	char name[17], line[32];

	if (mods_take_open(MOD_BLOCK_MAIN_MENU)) {
		/* the menu key again closes it, as it closes the game's menu */
		if (S.open)
			close_sheet();
		else if (mods_main_menu_ok())
			open_sheet();
	}
	if (mods_take_friends() && mods_main_menu_ok())
		run_social(SOCIAL_FRIENDS, friends_parent());
	if (mods_take_search(name, sizeof(name))) {
		if (mods_main_menu_ok() && run_social(SOCIAL_SEARCH, -1)) {
			social_search_name(name);
		} else {
			snprintf(line, sizeof(line), "/search %s", name);
			xi_chat_queue(1, line);
		}
	}
	/*
	 * Escape lets go of the sheet with no one else holding it. In a list
	 * or a screen it goes back one level instead of closing.
	 */
	if (S.open && !mods_sheet_held(&MOD_HUB)) {
		if (S.level >= 0 && mods_sheet_held(NULL)) {
			if (social() < 0 || !social_escape())
				go_back();
			S.held = -1;
			S.list = false;
			mods_sheet_claim(&MOD_HUB);
		} else {
			leave_screen();
			S.open = false;
			S.level = -1;
		}
	}
	if (!S.open)
		mods_sheet_release(&MOD_HUB);
	if (!xi_game_char()) {
		close_sheet();
		return;
	}
	if (S.open && !mods_main_menu_ok())
		close_sheet();
	if (S.open)
		refresh();
	if (S.open && social() >= 0)
		social_frame();
	if (S.open && S.level == LEVEL_CONFIG) {
		if (config_ready())
			config_frame();
		else
			go_back();
	}
}

/* "Name>> text" for a tell to you. */
void tell_name(const char *t, char *out, size_t cap)
{
	const char *gt = strstr(t, ">>");
	size_t n;

	out[0] = 0;
	if (!gt || gt == t)
		return;
	n = SDL_min((size_t)(gt - t), cap - 1);
	memcpy(out, t, n);
	out[n] = 0;
	while (n && out[n - 1] == ' ')
		out[--n] = 0;
}

/* Tells and linkshell lines, counted until you look. */
void chat(int mode, const char *text)
{
	char line[160], name[40], entry[48];

	social_chat(mode, text);
	if (mode == 14 || mode == 214) {
		++S.linkshell;
		return;
	}
	if (mode != 12)
		return;
	if (!S.open)
		++S.tells;
	res_utf8(text, (size_t)-1, line, sizeof(line), 0);
	tell_name(line, name, sizeof(name));
	if (!name[0])
		return;
	snprintf(entry, sizeof(entry), "Tell from %s", name);
	mods_recent_add(MOD_RECENT_TELL, 0, entry);
}

} // namespace

extern "C" const struct mod MOD_HUB = {
	"hub",
	"Main menu",
	"The game's main menu as one touch sheet, with its sub-menus as lists. Opens in place of the game's main menu.",
	1u << MOD_BLOCK_MAIN_MENU,
	on,
	frame,
	draw,
	pointer,
	chat,
};
