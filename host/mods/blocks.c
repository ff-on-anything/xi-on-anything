/*
 * The game's side of the mods: the parts of the game a mod turns off, and
 * the game functions a mod calls (recomp/meta/builds.json "wraps" and
 * "addresses", mods_*). A build without them keeps its own menu and
 * palettes, and the mods run the game's text commands instead.
 *
 *   menu_open     window *__thiscall (mgr, const char name[16], bool, bool),
 *                 ret 0xc
 * Every way the command menu opens comes here: confirm with or without a
 * target, by key, pad or mouse, and the Check window closing. Refusing its
 * two names ("playermo", and "mp_pmode" in Monstrosity) leaves nothing set:
 * the callers only skip a sound when no window came back.
 *
 *   macro_update  void __thiscall (ctl), once a frame from the main loop
 * Everything the game's macros do: the pad palettes, the Ctrl / Alt ones,
 * Ctrl / Alt + 1-0, the set keys, and running a macro's lines. Skipped while
 * blocked, after closing a palette left open and stopping a macro left
 * running.
 *
 *   The game's windows (svc/gameui.h)
 * The chat log windows stay open, so the input line, the event window and
 * the party list keep their places, and the event window keeps the "more"
 * arrow it borrows from the log. gameui only skips their drawing, the way
 * the game skips windows under an expanded event window.
 * The party lists stay open the same way, so F1-F6, the party picks of
 * <stpt> and <stal>, and the party menus still work.
 * The target window stays open too: it keeps the target's arrows and the
 * sub-target pick. Its draw also draws those arrows, so a wrap on
 * menu_window_draw draws them in its place.
 *
 *   chat_add      the chat log's add-line method (svc/chat.c)
 * Runs after the chat service's wrap, so the mods see each line as the log
 * gets it, after the addons changed it, and never one they blocked.
 *
 *   magic_open    void __cdecl (int type, int arrange, int skip)
 * Opens a magic list: from the command menu and from the main menu's
 * Magic. Type 8 is Trust, and skip is a mask of types to leave out. The
 * Trusts mod opens its sheet in place of every Trust list. Its Arrange
 * key opens the game's own list in arrange mode, the only place to order
 * trusts.
 *
 *   tgt_icons_draw void __thiscall (icons), from the buff window's draw
 * The target's status icons. They have no window of their own.
 *
 *   equip_open    void (void), plain ret; callers pass ecx, unused
 * Opens the equipment window: from the main menu, the puppetmaster's
 * Equipment menu and the Equipment key. The Equipment mod opens in its
 * place once the game's own checks pass. When they fail, the game's call
 * shows its message.
 *
 *   main_menu_open bool (void), plain ret; loads its own ecx
 * The main menu key: event 7 with no menu focused, from the menu manager
 * and the command menus. It refuses during a target pick, while typing,
 * and in a few other states; else it opens "menuwind". No caller reads
 * the result. The main menu mod opens in its place: while it runs, menu_open
 * refuses "menuwind". Other code opens "menuwind" directly (page 2,
 * windows that return to the menu) and stays the game's.
 */
#include <stdint.h>
#include <stdio.h>
#include <string.h>

#include "blocks.h"
#include "build.h"
#include "../svc/game.h"
#include "../svc/gameui.h"
#include "../svc/sites.h"
#include "gthread.h"
#include "gwin.h"
#include "host.h"
#include "mods.h"

#if defined(FFXI_MODS_SEARCH_HOLDER) && defined(FFXI_MODS_SEARCH_STORE) &&    \
	defined(FFXI_MODS_SEARCH_STATE) && defined(FFXI_MODS_SEARCH_SHOWN) && \
	defined(FFXI_MODS_MENU_CLOSE) && defined(FFXI_MODS_MENU_MGR)
#define SEARCH 1
#endif
#if defined(FFXI_MODS_FRIEND_MGR) && defined(FFXI_WRAP_MENU_OPEN)
#define FRIENDS 1
#endif

#if defined(FFXI_MODS_INVITE_HOLDER) && defined(FFXI_MODS_INVITE_INPUT) && \
	defined(FFXI_MODS_MENU_IS_OPEN)
#define INVITE 1
#endif

#if FFXI_MODERN && defined(FFXI_MODS_TGT_PICK_COLOR) && \
	defined(FFXI_WRAP_MENU_WINDOW_DRAW) && defined(FFXI_MENU_WINDOW_TICK)
#define TARGET_ARROWS 1
#endif

#if defined(FFXI_WRAP_MENU_OPEN) || defined(TARGET_ARROWS)
static int name_is(uint32_t p, const char *name)
{
	for (int i = 0; i < 16; ++i)
		if (!xi_mapped(p + (uint32_t)i, 1) ||
		    rd8(p + (uint32_t)i) != (uint8_t)name[i])
			return 0;
	return 1;
}
#endif

#if defined(FFXI_WRAP_MAIN_MENU_OPEN)
static int g_main_key; /* inside main_menu_open: "menuwind" is the mod's */
static int g_main_pass; /* the next main menu is the game's own */

static int monstrosity(void)
{
#if defined(FFXI_MODS_MONSTROSITY)
	return guest_call(FFXI_MODS_MONSTROSITY, 0, NULL) & 0xff;
#else
	return 0;
#endif
}

/* Monstrosity has its own menu rows, so it keeps the game's menu. */
static void wrap_main_menu_open(Guest *g)
{
	if (!mods_blocks(MOD_BLOCK_MAIN_MENU) || g_main_pass || monstrosity()) {
		g_main_pass = 0;
		RT_NEXT(main_menu_open, wrap_main_menu_open, g);
		return;
	}
	g_main_key = 1;
	RT_NEXT(main_menu_open, wrap_main_menu_open, g);
	g_main_key = 0;
}
#endif

#if defined(FRIENDS)
static int g_friends_open; /* the game asked for its Friend List */
#endif

#if defined(FFXI_WRAP_MENU_OPEN)
static void wrap_menu_open(Guest *g)
{
	uint32_t name = rt_arg(g, 0);

#if defined(FFXI_WRAP_MAIN_MENU_OPEN)
	if (g_main_key && name_is(name, "menu    menuwind")) {
		mods_request_open(MOD_BLOCK_MAIN_MENU);
		rt_return(g, 0, 0xc);
		return;
	}
#endif
	if (mods_blocks(MOD_BLOCK_COMMAND_MENU) &&
	    (name_is(name, "menu    playermo") ||
	     name_is(name, "menu    mp_pmode"))) {
		rt_return(g, 0, 0xc);
		return;
	}
	/* the full log opens only from the log's own input, which checks */
	if (mods_blocks(MOD_BLOCK_CHAT_LOG) &&
	    name_is(name, "menu    fulllog ")) {
		rt_return(g, 0, 0xc);
		return;
	}
#if defined(FRIENDS)
	if (mods_blocks(MOD_BLOCK_MAIN_MENU) &&
	    name_is(name, "menu    flistmai")) {
		g_friends_open = 1;
		rt_return(g, 0, 0xc);
		return;
	}
#endif
	RT_NEXT(menu_open, wrap_menu_open, g);
}
#endif

#if defined(FFXI_WRAP_MACRO_UPDATE) && defined(FFXI_MODS_MENU_CLOSE) && \
	defined(FFXI_MODS_MACRO_CLOSE_PAD) && defined(FFXI_MODS_MENU_MGR)
#define MACRO_BLOCK 1

enum {
	CTL_CONTAINER = 0x4, /* the macros of the current set */
	CTL_PAD = 0xc, /* a pad palette is open */
	CTL_HELD = 0xd, /* a Ctrl / Alt palette is shown: 1 or 2 */
	RUN_LINE = 0x21c4, /* the running macro's next line, -1 idle */
};

static void close_menu(const char *name)
{
	static uint32_t names[2];
	int k = name[11] == '1' ? 0 : 1; /* "menu    mcr1pall" or mcr2 */

	if (!names[k])
		names[k] = gheap_strdup(name);
	guest_thiscall(FFXI_MODS_MENU_CLOSE, FFXI_MODS_MENU_MGR, 1, &names[k]);
}

static void wrap_macro_update(Guest *g)
{
	uint32_t ctl = g->ecx, c;

	if (!mods_blocks(MOD_BLOCK_MACROS)) {
		RT_NEXT(macro_update, wrap_macro_update, g);
		return;
	}
	if (rd8(ctl + CTL_PAD))
		guest_thiscall(FFXI_MODS_MACRO_CLOSE_PAD, ctl, 0, NULL);
	if (rd8(ctl + CTL_HELD)) {
		close_menu("menu    mcr1pall");
		close_menu("menu    mcr2pall");
		wr8(ctl + CTL_HELD, 0);
	}
	c = rd32(ctl + CTL_CONTAINER);
	if (c && rd32(c + RUN_LINE) != 0xffffffffu)
		wr32(c + RUN_LINE, 0xffffffffu);
	rt_return(g, 0, 0);
}
#endif

/* entries of hide_test()'s list, then the ones hidden by other rules */
enum { WIN_PARTY = 4, WIN_TARGET = 7, WIN_RESULTS = 8, WIN_INVITE = 9 };

static int g_search_hide;

/* The windows a block hides, by name; -1 when none. */
static int hidden_window(const char *name)
{
	static const struct {
		int block;
		char name[9];
	} wins[WIN_RESULTS] = {
		{ MOD_BLOCK_CHAT_LOG, "logwindo" },
		{ MOD_BLOCK_CHAT_LOG, "logwin2" },
		{ MOD_BLOCK_CHAT_LOG, "spoolmsg" },
		{ MOD_BLOCK_CHAT_LOG, "splmsg2" },
		{ MOD_BLOCK_PARTY_LIST, "partywin" },
		{ MOD_BLOCK_PARTY_LIST, "raid1" },
		{ MOD_BLOCK_PARTY_LIST, "raid2" },
		{ MOD_BLOCK_TARGET, "targetwi" },
	};

	for (unsigned int i = 0; i < WIN_RESULTS; ++i)
		if (mods_blocks(wins[i].block) && !strcmp(name, wins[i].name))
			return (int)i;
	/*
	 * The Search screen draws the results in their place. Opening them
	 * also titles the screen and its help line at the top (2026-12-03
	 * 0x1020d6a0, 0x1020c0e0).
	 */
	if (g_search_hide &&
	    (!strcmp(name, "scresult") || !strcmp(name, "titlewin") ||
	     !strcmp(name, "helpwind")))
		return WIN_RESULTS;
#if defined(INVITE)
	/* the party mod asks in its own card; this window still takes keys */
	if (mods_blocks(MOD_BLOCK_PARTY_LIST) && !strcmp(name, "prtyjoin"))
		return WIN_INVITE;
#endif
	return -1;
}

/* gameui asks this for each window as it draws. */
static int hide_test(const char *name, uint32_t win)
{
	int which = hidden_window(name);
	uint32_t h;

	if (which < 0)
		return GAMEUI_PASS;
	h = rd32(win + 0xc);
	/* The fishing and event gauges stay the game's. */
	if (which == WIN_TARGET && h && rd8(h + 0x65))
		return GAMEUI_PASS;
	/*
	 * The target's status icons step above the party list by its left
	 * edge, which only its drawing writes: put that edge off screen.
	 * Only partywin's handler has the field.
	 */
	if (which == WIN_PARTY && h && xi_mapped(h + 0x5c, 2))
		wr16(h + 0x5c, 0x7fff);
	return GAMEUI_HIDE;
}

#if defined(TARGET_ARROWS)
enum {
	PICK_FOE = 0xe0d04040u, /* the pick colour on a foe */
	ARROW_SUB = 0xe04040d0u,
	ARROW_MAIN = 0xe0808080u,
};

static void sprite(uint32_t shape, uint16_t x, uint16_t y, uint32_t colour)
{
	guest_thiscall(FFXI_MODERN_SPRITE_DRAW, shape, 5,
		       (uint32_t[]){ (uint32_t)(int32_t)(int16_t)x,
				     (uint32_t)(int32_t)(int16_t)y, colour, 0,
				     0 });
}

/*
 * The last lines of the target window's draw, kept while it is hidden:
 * the arrow over the target and, during a sub-target pick, the arrow
 * over the pick and its highlight. The window's per-frame step still
 * runs, so the arrows' places stay current.
 */
static void target_arrows(uint32_t win)
{
	uint32_t h = rd32(win + 0xc), log = rd32(FFXI_MODERN_LOG_INST);
	uint32_t ev = log ? rd32(log + 0x20) : 0, t = xi_game_target();
	uint32_t act, me, shape, colour = ARROW_SUB, id = 0x99;
	int32_t self = xi_game_player_index();

	/* the game draws nothing under an open event window */
	if (ev && rd8(ev + 0x48) && rd32(ev + 8) != win &&
	    !(rd8(win + 0x34) & 0x40))
		return;
	/* nor while the window closes */
	if (!h || !rd8(win + 0x6a) || rd32(win + 0x10) == 0xe)
		return;
	act = t && rd8(t + 0x20) ? rd32(t + 0xc) : 0;
	if (rd8(h + 0xb8)) {
		me = self >= 0 ? xi_game_entity((uint32_t)self) : 0;
		me = me ? rd32(me + 0xa0) : 0;
		colour = guest_thiscall(FFXI_MODS_TGT_PICK_COLOR, h, 5,
					(uint32_t[]){ me, act, ARROW_SUB,
						      PICK_FOE, 0xe0d0d040u });
		/* Config 0x99 bit 7 turns the highlight off; never on foes */
		if (!(guest_call(FFXI_MODERN_CONFIG_GET, 1, &id) & 0x80) &&
		    colour != PICK_FOE && act)
			wr32(act + 0x88, rd32(act + 0x88) | 0x600);
	}
	shape = rd32(h + 0x78 + 4u * rd8(h + 0xba));
	if (!shape)
		return;
	if (rd16(h + 0xbc))
		sprite(shape, rd16(h + 0xbc), rd16(h + 0xbe), ARROW_MAIN);
	if (rd8(h + 0xb8))
		sprite(shape, rd16(h + 0xc0), rd16(h + 0xc2), colour);
}

/* Before gameui's, so the arrows go on after the hidden window's timers. */
static void wrap_window_draw(Guest *g)
{
	uint32_t win = g->ecx, layout = rd32(win + 4), h;
	int ours = layout && name_is(layout + 0x46, "menu    targetwi") &&
		   hidden_window("targetwi") == WIN_TARGET;

	h = ours ? rd32(win + 0xc) : 0;
	if (h && rd8(h + 0x65))
		ours = 0;
	RT_NEXT(menu_window_draw, wrap_window_draw, g);
	if (ours)
		target_arrows(win);
}
#endif

#if defined(FFXI_WRAP_TGT_ICONS_DRAW)
/* The target's status icons, drawn by the buff window's draw. */
static void wrap_tgt_icons_draw(Guest *g)
{
	if (!mods_blocks(MOD_BLOCK_TARGET)) {
		RT_NEXT(tgt_icons_draw, wrap_tgt_icons_draw, g);
		return;
	}
	rt_return(g, 0, 0);
}
#endif

#if defined(FFXI_WRAP_MAGIC_OPEN)
static int g_trust_pass; /* the next Trust list is the game's own */

static void wrap_magic_open(Guest *g)
{
	/*
	 * No caller reads anything back, and the game itself returns without
	 * opening a list at times, so every caller copes (2026-12-03
	 * 0x10140bd6, 0x10140ca5).
	 */
	if (mods_blocks(MOD_BLOCK_TRUST_LIST) && rt_arg(g, 0) == 8 &&
	    !g_trust_pass) {
		mods_request_open(MOD_BLOCK_TRUST_LIST);
		rt_return(g, 0, 0);
		return;
	}
	g_trust_pass = 0;
	RT_NEXT(magic_open, wrap_magic_open, g);
}
#endif

#if defined(FFXI_WRAP_EQUIP_OPEN) && defined(FFXI_MODS_EQUIP_HOLDER)
/* entity_t, inventory_t (host/addons/game_fields.inc) */
enum {
	ENT_STATUS_SERVER = 0x16c,
	ENT_STATUS = 0x170,
	INV_UPDATE_FLAGS = 0x10064,
};

/* The checks the game makes before its window (2026-12-03 0x10134620). */
static int equip_open_ok(void)
{
	int32_t pi = xi_game_player_index();
	uint32_t e = pi >= 0 ? xi_game_entity((uint32_t)pi) : 0;
	uint32_t inv = xi_game_inventory();
	uint32_t h = rd32(FFXI_MODS_EQUIP_HOLDER);

	if (e && (xi_game_rd32(e + ENT_STATUS_SERVER) == 44 ||
		  xi_game_rd32(e + ENT_STATUS) == 6))
		return 0;
	return inv && xi_game_rd32(inv + INV_UPDATE_FLAGS) & 1 && h &&
	       xi_mapped(h + 0x1a, 2) && !rd16(h + 0x1a);
}

static void wrap_equip_open(Guest *g)
{
	if (mods_blocks(MOD_BLOCK_EQUIP_WINDOW) && equip_open_ok()) {
		mods_request_open(MOD_BLOCK_EQUIP_WINDOW);
		rt_return(g, 0, 0);
		return;
	}
	RT_NEXT(equip_open, wrap_equip_open, g);
}
#endif

int mods_game_trust_list(void)
{
#if defined(FFXI_WRAP_MAGIC_OPEN)
	/* the main menu's own call: the list with its arrange window */
	const uint32_t args[3] = { 8, 1, 0 };

	g_trust_pass = 1;
	guest_call(FFXI_WRAP_MAGIC_OPEN, 3, args);
	g_trust_pass = 0;
	return 1;
#else
	return 0;
#endif
}

/* --- the main menu ------------------------------------------------------- */

int mods_main_menu_key(void)
{
#if defined(FFXI_WRAP_MAIN_MENU_OPEN)
	guest_call(FFXI_WRAP_MAIN_MENU_OPEN, 0, NULL);
	return 1;
#else
	return 0;
#endif
}

int mods_game_main_menu(void)
{
#if defined(FFXI_WRAP_MAIN_MENU_OPEN)
	g_main_pass = 1;
	guest_call(FFXI_WRAP_MAIN_MENU_OPEN, 0, NULL);
	g_main_pass = 0;
	return 1;
#else
	return 0;
#endif
}

#if defined(FFXI_MODS_MAIN_MENU_INPUT) &&       \
	defined(FFXI_MODS_MAIN_MENU_HOLDER) &&  \
	defined(FFXI_MODS_SOCIAL_MENU_INPUT) && \
	defined(FFXI_MODS_SOCIAL_MENU_HOLDER)
#define MENU_ROWS 1
#endif

/*
 * The menus' input handlers live as long as the interface, so a row runs
 * while its menu is closed. The rows open their own windows and never use
 * the menu's, except Trade (page 0 row 7) and the page arrows (2026-12-03
 * 0x101418f0, 0x1014fe70).
 */
int mods_main_menu_row(int page, int row)
{
#if defined(MENU_ROWS)
	uint32_t h = rd32(page ? FFXI_MODS_SOCIAL_MENU_HOLDER :
				 FFXI_MODS_MAIN_MENU_HOLDER);
	uint32_t args[2] = { 5, (uint32_t)row }; /* event 5: confirm */

	if (!h || row < 1 || row > 12 || (page == 0 && row == 7))
		return 0;
	guest_thiscall(page ? FFXI_MODS_SOCIAL_MENU_INPUT :
			      FFXI_MODS_MAIN_MENU_INPUT,
		       h, 2, args);
	return 1;
#else
	(void)page;
	(void)row;
	return 0;
#endif
}

/* Row 12 reads its mode from the menu, set when the menu opens. */
void mods_map_mode(int mog)
{
#if defined(MENU_ROWS)
	uint32_t h = rd32(FFXI_MODS_MAIN_MENU_HOLDER);

	if (h)
		wr32(h + 0x14, mog ? 1 : 0);
#else
	(void)mog;
#endif
}

/*
 * The sub-menus' handlers live as long as the interface too, and are set
 * up with it. Their input (vtable slot 6) only opens the row's screen on a
 * confirm; none reads the window. A row runs through the handler's slot 6
 * as it is now, as a confirm in the game does: Config > Advanced
 * (host/modern.c) gives the Config list a vtable copy whose input adds its
 * own rows. input is the game's own, to tell the two apart.
 */
static int sub_menu(int menu, uint32_t *holder, uint32_t *input)
{
	switch (menu) {
#if defined(FFXI_MODS_STATUS_MENU_HOLDER) && \
	defined(FFXI_MODS_STATUS_MENU_INPUT)
	case MOD_SUB_STATUS:
		*holder = FFXI_MODS_STATUS_MENU_HOLDER;
		*input = FFXI_MODS_STATUS_MENU_INPUT;
		return 1;
#endif
#if defined(FFXI_MODS_MAGIC_MENU_HOLDER) && defined(FFXI_MODS_MAGIC_MENU_INPUT)
	case MOD_SUB_MAGIC:
		*holder = FFXI_MODS_MAGIC_MENU_HOLDER;
		*input = FFXI_MODS_MAGIC_MENU_INPUT;
		return 1;
#endif
#if defined(FFXI_MODS_ABILITY_MENU_HOLDER) && \
	defined(FFXI_MODS_ABILITY_MENU_INPUT)
	case MOD_SUB_ABILITIES:
		*holder = FFXI_MODS_ABILITY_MENU_HOLDER;
		*input = FFXI_MODS_ABILITY_MENU_INPUT;
		return 1;
#endif
#if defined(FFXI_MODS_MISSION_MENU_HOLDER) && \
	defined(FFXI_MODS_MISSION_MENU_INPUT)
	case MOD_SUB_MISSIONS:
		*holder = FFXI_MODS_MISSION_MENU_HOLDER;
		*input = FFXI_MODS_MISSION_MENU_INPUT;
		return 1;
#endif
#if defined(FFXI_MODS_MACRO_MENU_HOLDER) && defined(FFXI_MODS_MACRO_MENU_INPUT)
	case MOD_SUB_MACROS:
		*holder = FFXI_MODS_MACRO_MENU_HOLDER;
		*input = FFXI_MODS_MACRO_MENU_INPUT;
		return 1;
#endif
#if defined(FFXI_MODS_COMM_MENU_HOLDER) && defined(FFXI_MODS_COMM_MENU_INPUT)
	case MOD_SUB_COMM:
		*holder = FFXI_MODS_COMM_MENU_HOLDER;
		*input = FFXI_MODS_COMM_MENU_INPUT;
		return 1;
#endif
#if defined(FFXI_MODS_CONFIG_MENU_HOLDER) && \
	defined(FFXI_MODS_CONFIG_MENU_INPUT)
	case MOD_SUB_CONFIG:
		*holder = FFXI_MODS_CONFIG_MENU_HOLDER;
		*input = FFXI_MODS_CONFIG_MENU_INPUT;
		return 1;
#endif
	default:
		(void)holder;
		(void)input;
		return 0;
	}
}

/* The main menu row that opens each sub-menu, and the sub-menu's window. */
static const struct {
	int page, row;
	char name[17];
} SUB_MENUS[MOD_SUB_COUNT] = {
	[MOD_SUB_STATUS] = { 0, 1, "menu    statcom2" },
	[MOD_SUB_MAGIC] = { 0, 3, "menu    mgcmenu " },
	[MOD_SUB_ABILITIES] = { 0, 5, "menu    abimenu " },
	[MOD_SUB_MISSIONS] = { 1, 1, "menu    missionm" },
	[MOD_SUB_MACROS] = { 1, 6, "menu    mcrmenu " },
	[MOD_SUB_COMM] = { 1, 9, "menu    commenu " },
	[MOD_SUB_CONFIG] = { 1, 7, "menu    configwi" },
};

int mods_sub_menu_driven(int menu)
{
#if defined(MENU_ROWS) && defined(FFXI_MODS_MENU_IS_OPEN)
	uint32_t holder, input;

	return menu >= 0 && menu < MOD_SUB_COUNT &&
	       sub_menu(menu, &holder, &input);
#else
	(void)menu;
	return 0;
#endif
}

/* The input of the handler at holder, or 0. */
static uint32_t sub_menu_input(uint32_t holder, uint32_t *h)
{
	uint32_t vt;

	*h = rd32(holder);
	vt = *h && xi_mapped(*h, 4) ? rd32(*h) : 0;
	return vt && xi_mapped(vt + 0x18, 4) ? rd32(vt + 0x18) : 0;
}

/* The handler at holder, when its window is open. */
static uint32_t sub_menu_ready(int menu, uint32_t holder, uint32_t *input)
{
#if defined(FFXI_MODS_MENU_IS_OPEN)
	static uint32_t names[MOD_SUB_COUNT];
	uint32_t h;

	*input = sub_menu_input(holder, &h);
	if (!*input)
		return 0;
	if (!names[menu])
		names[menu] = gheap_strdup(SUB_MENUS[menu].name);
	if (!names[menu] ||
	    !(guest_thiscall(FFXI_MODS_MENU_IS_OPEN, 0, 1, &names[menu]) &
	      0xff))
		return 0;
	return h;
#else
	(void)menu;
	(void)holder;
	(void)input;
	return 0;
#endif
}

int mods_config_advanced(void)
{
	uint32_t holder, input, h, now;

	if (!mods_sub_menu_driven(MOD_SUB_CONFIG) ||
	    !sub_menu(MOD_SUB_CONFIG, &holder, &input))
		return 0;
	now = sub_menu_input(holder, &h);
	return now && now != input;
}

/*
 * The sub-menu stays open under the row's screen, as when a player picks
 * the row, so closing that screen goes back to it as the game expects.
 * The row runs only when the sub-menu really opened: the main menu row
 * may refuse with a message instead.
 */
int mods_sub_menu_row(int menu, int row)
{
	uint32_t holder = 0, input = 0, h;
	uint32_t args[2] = { 5, (uint32_t)row }; /* event 5: confirm */

	if (menu < 0 || menu >= MOD_SUB_COUNT ||
	    !mods_main_menu_row(SUB_MENUS[menu].page, SUB_MENUS[menu].row))
		return 0;
	if (row < 1 || !sub_menu(menu, &holder, &input))
		return 1;
	h = sub_menu_ready(menu, holder, &input);
	if (!h)
		return 1;
	guest_thiscall(input, h, 2, args);
	return 2;
}

/* The menu's open slot closes it again in these (2026-12-03 0x10141580). */
int mods_main_menu_ok(void)
{
#if defined(FFXI_MODS_EVENT_BUSY)
	enum { ENT_STATUS_NOW = 0x170 }; /* entity_t */
	uint32_t zero = 0, st;
	int32_t pi = xi_game_player_index();
	uint32_t e = pi >= 0 ? xi_game_entity((uint32_t)pi) : 0;

	if (guest_call(FFXI_MODS_EVENT_BUSY, 1, &zero) & 0xff)
		return 0;
	st = e ? xi_game_rd32(e + ENT_STATUS_NOW) : 0;
	return st != 2 && st != 3; /* dead */
#else
	return 0;
#endif
}

int mods_party_trusts_only(void)
{
#if defined(FFXI_MODS_PARTY_TRUSTS_ONLY)
	return guest_call(FFXI_MODS_PARTY_TRUSTS_ONLY, 0, NULL) & 0xff;
#else
	return 0;
#endif
}

int mods_mog_house(int *own)
{
	*own = 0;
#if defined(FFXI_MODS_IN_MOG_HOUSE) && defined(FFXI_MODS_MOG_ZONE) && \
	defined(FFXI_MODS_OWN_MOG_HOUSE)
	if (!(guest_call(FFXI_MODS_IN_MOG_HOUSE, 0, NULL) & 0xff))
		return 0;
	*own = (guest_call(FFXI_MODS_MOG_ZONE, 0, NULL) & 0xff) &&
	       (guest_call(FFXI_MODS_OWN_MOG_HOUSE, 0, NULL) & 0xff);
	return 1;
#else
	return 0;
#endif
}

int mods_emote_list(void)
{
#if defined(FFXI_MODS_EMOTE_OPEN)
	uint32_t one = 1; /* what Communication > Emote List passes */

	guest_call(FFXI_MODS_EMOTE_OPEN, 1, &one);
	return 1;
#else
	/* Communication, which lists the emotes */
	return mods_main_menu_row(1, 9);
#endif
}

#if defined(FFXI_WRAP_CHAT_ADD)
/* thiscall (text, mode_block, ...): the mode is mode_block's first byte */
static void wrap_chat_add(Guest *g)
{
	static char line[1024];
	uint32_t text = rt_arg(g, 0), block = rt_arg(g, 1);
	unsigned int i = 0;

	if (text && block && xi_mapped(block, 1)) {
		while (i + 1 < sizeof(line) && xi_mapped(text + i, 1) &&
		       rd8(text + i))
			line[i] = (char)rd8(text + i), ++i;
		line[i] = 0;
		mods_chat_line(rd8(block), line);
	}
	RT_NEXT(chat_add, wrap_chat_add, g);
}
#endif

/*
 * Every handler passes on when its mod is off, so the order only matters
 * where another handler shares the site: gameui's window draw (early) and
 * the chat service's chat_add (normal).
 */
void mods_hooks_init(void)
{
#if defined(FFXI_WRAP_MAIN_MENU_OPEN)
	RT_WRAP(main_menu_open, RT_ORDER_NORMAL, wrap_main_menu_open);
#endif
#if defined(FFXI_WRAP_EQUIP_OPEN) && defined(FFXI_MODS_EQUIP_HOLDER)
	RT_WRAP(equip_open, RT_ORDER_NORMAL, wrap_equip_open);
#endif
#if defined(FFXI_WRAP_MAGIC_OPEN)
	RT_WRAP(magic_open, RT_ORDER_NORMAL, wrap_magic_open);
#endif
#if defined(FFXI_WRAP_MENU_OPEN)
	RT_WRAP(menu_open, RT_ORDER_NORMAL, wrap_menu_open);
#endif
#if defined(MACRO_BLOCK)
	RT_WRAP(macro_update, RT_ORDER_NORMAL, wrap_macro_update);
#endif
	gameui_add_test(hide_test);
#if defined(TARGET_ARROWS)
	RT_WRAP(menu_window_draw, RT_ORDER_FIRST, wrap_window_draw);
#endif
#if defined(FFXI_WRAP_TGT_ICONS_DRAW)
	RT_WRAP(tgt_icons_draw, RT_ORDER_NORMAL, wrap_tgt_icons_draw);
#endif
#if defined(FFXI_WRAP_CHAT_ADD)
	RT_WRAP(chat_add, RT_ORDER_LATE, wrap_chat_add);
#endif
}

int mods_game_hooks(void)
{
#if defined(FFXI_WRAP_MENU_OPEN) && defined(MACRO_BLOCK) && \
	defined(FFXI_MODS_CMD_ACTION)
	return 1;
#else
	return 0;
#endif
}

int mods_cmd_action(int id)
{
#if defined(FFXI_MODS_CMD_ACTION)
	uint32_t arg = (uint32_t)id;

	guest_thiscall(FFXI_MODS_CMD_ACTION, 0, 1, &arg);
	return 1;
#else
	(void)id;
	return 0;
#endif
}

int mods_macro_now(int *book, int *set)
{
#if defined(FFXI_MODS_MACRO_CTL)
	uint32_t ctl = rd32(FFXI_MODS_MACRO_CTL), c = ctl ? rd32(ctl + 4) : 0;

	if (!c || !xi_mapped(c + 0x1dc0, 4))
		return 0;
	*set = (int)(rd32(c + 0x1db8) / 2);
	*book = (int)rd32(c + 0x1dc0);
	return *set >= 0 && *set < 10 && *book >= 0 && *book < 40;
#else
	(void)book;
	(void)set;
	return 0;
#endif
}

/* --- party picks and targets --------------------------------------------- */

#if defined(FFXI_MODS_PARTY_PICK) && defined(FFXI_MODS_PARTY_LIST)
/* The party pick's cursor block (P) and its fields. */
enum {
	PICK_CALLBACK = 0x4, /* non-zero while a party pick is open */
	PICK_HI = 0x13, /* rows [lo, hi), int8; lo -1 allows the fellow */
	PICK_LO = 0x14,
	PICK_HI2 = 0x15, /* the same, at the alliance stage */
	PICK_LO2 = 0x16,
	PICK_STAGE = 0x1c,
};

static void pick_range(int *lo, int *hi)
{
	uint32_t p = FFXI_MODS_PARTY_PICK;
	int stage = rd32(p + PICK_STAGE) != 0;

	*hi = (int8_t)rd8(p + (stage ? PICK_HI2 : PICK_HI));
	*lo = (int8_t)rd8(p + (stage ? PICK_LO2 : PICK_LO));
}
#endif

int mods_party_pick(int *row, int *lo, int *hi)
{
#if defined(FFXI_MODS_PARTY_PICK) && defined(FFXI_MODS_PARTY_LIST)
	if (!rd32(FFXI_MODS_PARTY_PICK + PICK_CALLBACK))
		return 0;
	*row = (int32_t)rd32(FFXI_MODS_PARTY_PICK);
	pick_range(lo, hi);
	return 1;
#else
	(void)row;
	(void)lo;
	(void)hi;
	return 0;
#endif
}

/* Event 5 confirms the party pick, 6 cancels it, as keys and pad do. */
static int pick_event(int event, int row)
{
#if defined(FFXI_MODS_PARTY_PICK) && defined(FFXI_MODS_PARTY_LIST)
	uint32_t h = rd32(FFXI_MODS_PARTY_LIST), vt = h ? rd32(h) : 0;
	uint32_t args[2];

	if (!vt || !xi_mapped(vt + 0x48, 4) ||
	    !rd32(FFXI_MODS_PARTY_PICK + PICK_CALLBACK))
		return 0;
	if (event == 5) {
		/* the game's own mouse path: move the cursor, then confirm */
		wr32(FFXI_MODS_PARTY_PICK, (uint32_t)row);
		args[0] = (uint32_t)row;
		args[1] = 1;
		guest_thiscall(rd32(vt + 0x48), h, 2, args);
	}
	args[0] = (uint32_t)event;
	args[1] = 0;
	guest_thiscall(rd32(vt + 0x18), h, 2, args);
	return 1;
#else
	(void)event;
	(void)row;
	return 0;
#endif
}

int mods_party_pick_row(int row)
{
	int r, lo, hi;

	if (!mods_party_pick(&r, &lo, &hi) || row < lo || row >= hi)
		return 0;
	return pick_event(5, row);
}

void mods_party_pick_cancel(void)
{
	pick_event(6, 0);
}

int mods_target_member(uint32_t index, int row)
{
	uint32_t t = xi_game_target_manager();
	int r;

	if (!t)
		return 0;
#if defined(FFXI_MODS_TGT_CONFIRM)
	/* a <st> pick: only the rows it allows, as F1-F6 check */
	if (rd32(t + 0xc4) && !rd8(t + 0x59)) {
		uint32_t allow = rd32(t + 0x60);
		uint32_t need = row == 0 ? 0x200 : row < 6 ? 4 : 8;
		uint32_t zero = 0;

		if (!(allow & need))
			return 0;
		r = xi_game_set_target_as(index, 0);
		if (r == 1)
			guest_thiscall(FFXI_MODS_TGT_CONFIRM, t, 1, &zero);
		return r == 1;
	}
#endif
	(void)row;
	r = xi_game_set_target_as(index, 0);
	return r >= 0;
}

double mods_game_seconds(void)
{
#if defined(FFXI_MODS_GAME_CLOCK)
	return (double)guest_call(FFXI_MODS_GAME_CLOCK, 0, NULL);
#else
	return -1;
#endif
}

/* --- equipment ----------------------------------------------------------- */

int mods_equip(int slot, int bag, int index)
{
#if defined(FFXI_MODS_EQUIP_HOLDER) && defined(FFXI_MODS_EQUIP)
	uint32_t h = rd32(FFXI_MODS_EQUIP_HOLDER), item = 0;
	uint32_t args[4];

	if (!h || slot < 0 || slot > 15 || bag < 0 || bag > 16 || index < 0 ||
	    index > 80)
		return 0;
	if (index) {
		item = xi_game_container_item((uint32_t)bag, (uint32_t)index);
		if (!item)
			return 0;
	}
	/*
	 * refuse_same stays 0, as in the game's own window: 1 also refuses
	 * another copy of the same item (2026-12-03 0x101340e7).
	 */
	args[0] = item;
	args[1] = (uint32_t)slot;
	args[2] = (uint32_t)bag;
	args[3] = 0;
	return guest_thiscall(FFXI_MODS_EQUIP, h, 4, args) & 0xff;
#else
	(void)slot;
	(void)bag;
	(void)index;
	return 0;
#endif
}

int mods_equip_open(void)
{
#if defined(FFXI_MODS_EQUIP_KEY) && defined(FFXI_WRAP_EQUIP_OPEN)
	/* it skips Monstrosity, then runs the opener (2026-12-03 0x101afec0) */
	guest_call(FFXI_MODS_EQUIP_KEY, 0, NULL);
	return 1;
#else
	return 0;
#endif
}

int mods_equip_level(void)
{
#if defined(FFXI_MODS_EQUIP_LEVEL)
	return (int)(guest_call(FFXI_MODS_EQUIP_LEVEL, 0, NULL) & 0xff);
#else
	return 0;
#endif
}

uint32_t mods_equip_block(void)
{
#if defined(FFXI_MODS_EQUIP_BLOCK)
	return guest_call(FFXI_MODS_EQUIP_BLOCK, 0, NULL);
#else
	return 0;
#endif
}

int mods_wardrobe_open(int bag)
{
	if (bag < 11 || bag > 16)
		return 1;
#if defined(FFXI_MODS_WARDROBE_ACCESS)
	{
		uint32_t a = rd32(FFXI_MODS_WARDROBE_ACCESS);

		/*
		 * Equip refuses these bags without a message (2026-12-03
		 * 0x10133f7f).
		 */
		return a && xi_mapped(a + 0xb4, 4) &&
		       rd32(a + 0xb4) >> (bag - 9) & 1;
	}
#else
	return 0;
#endif
}

int mods_eqset_list_open(void)
{
#if defined(FFXI_MODS_MENU_IS_OPEN)
	static uint32_t name;

	if (!name)
		name = gheap_strdup("menu    mcres20 ");
	return name &&
	       guest_thiscall(FFXI_MODS_MENU_IS_OPEN, 0, 1, &name) & 0xff;
#else
	return 0;
#endif
}

int mods_eqset_apply(int set)
{
#if defined(FFXI_MODS_EQSET_APPLY) && defined(FFXI_MODS_MENU_IS_OPEN)
	uint32_t args[2] = { (uint32_t)set, 1 };

	if (set < 0 || set >= 200 || mods_eqset_list_open())
		return 0;
	/* echo 1, as the game's set menu passes (2026-12-03 0x101a9850) */
	return guest_call(FFXI_MODS_EQSET_APPLY, 2, args) & 0xff;
#else
	(void)set;
	return 0;
#endif
}

#if defined(FFXI_MODS_EQSET_OBJ) && defined(FFXI_MODS_EQSET_RECORD) && \
	defined(FFXI_MODS_EQSET_SAVE_CURRENT) &&                       \
	defined(FFXI_MODS_EQSET_PAGE_LOAD) &&                          \
	defined(FFXI_MODS_EQSET_PAGE_DEFAULTS) &&                      \
	defined(FFXI_MODS_EQSET_PAGE_SAVE) && defined(FFXI_MODS_MENU_IS_OPEN)
#define EQSET_SAVE 1
#endif

int mods_eqset_save(int set)
{
#if defined(EQSET_SAVE)
	uint32_t obj = rd32(FFXI_MODS_EQSET_OBJ), page, rec, idx;

	if (!obj || set < 0 || set >= 200 || mods_eqset_list_open())
		return 0;
	/*
	 * The game writes a set page from its cache, which holds 20 records
	 * in no fixed order. Load the page first so the cache is that page,
	 * and never while the game's set list is open: it keeps its own page
	 * there and writes it back when it closes.
	 */
	page = (uint32_t)set / 20;
	if (!(guest_thiscall(FFXI_MODS_EQSET_PAGE_LOAD, obj, 1, &page) & 0xff))
		guest_thiscall(FFXI_MODS_EQSET_PAGE_DEFAULTS, obj, 1, &page);
	idx = (uint32_t)set;
	rec = guest_thiscall(FFXI_MODS_EQSET_RECORD, obj, 1, &idx);
	if (!rec)
		return 0;
	guest_call(FFXI_MODS_EQSET_SAVE_CURRENT, 1, &rec);
	return guest_thiscall(FFXI_MODS_EQSET_PAGE_SAVE, obj, 1, &page) & 0xff;
#else
	(void)set;
	return 0;
#endif
}

/* --- search and the friend list ------------------------------------------ */

/* The game's input line, opened with text, as Tell on a result opens it. */
int mods_chat_open(const char *text)
{
#if defined(FFXI_MODS_INPUT_OPENER)
	uint32_t o = rd32(FFXI_MODS_INPUT_OPENER), vt, s;

	vt = o && xi_mapped(o, 4) ? rd32(o) : 0;
	if (!vt || !xi_mapped(vt + 0x24, 4))
		return 0;
	/* it copies the text: the game frees its own after the call */
	s = gheap_strdup(text);
	if (!s)
		return 0;
	guest_thiscall(rd32(vt + 0x24), o, 1, &s);
	gheap_free(s);
	return 1;
#else
	(void)text;
	return 0;
#endif
}

/* zone_info: the zone at +0x3c400, your character's id at +0x3c440 */
uint32_t mods_own_id(void)
{
#if defined(FFXI_MODS_ZONE_INFO)
	uint32_t z = rd32(FFXI_MODS_ZONE_INFO);

	return z && xi_mapped(z + 0x3c440, 4) ? rd32(z + 0x3c440) : 0;
#else
	return 0;
#endif
}

#if defined(SEARCH)
static void close_window(const char *name)
{
	uint32_t n = gheap_strdup(name);

	if (!n)
		return;
	guest_thiscall(FFXI_MODS_MENU_CLOSE, FFXI_MODS_MENU_MGR, 1, &n);
	gheap_free(n);
}

/* The results window; open while a search runs and after. */
static int results_open(void)
{
	uint32_t h = rd32(FFXI_MODS_SEARCH_HOLDER);

	return h && xi_mapped(h + 8, 4) && rd32(h + 8);
}
#endif

int mods_search_ready(void)
{
#if defined(SEARCH)
	return 1;
#else
	return 0;
#endif
}

/* The game's search state: 4 is idle (2026-12-03 0x1020bb20). */
int mods_search_busy(void)
{
#if defined(SEARCH)
	return rd16(FFXI_MODS_SEARCH_STATE) != 4;
#else
	return 0;
#endif
}

int mods_search_window(void)
{
#if defined(SEARCH)
	return results_open();
#else
	return 0;
#endif
}

/*
 * The /search command does nothing while the results window is open, and
 * closing it also closes the result's option windows (2026-12-03
 * 0x1020d720).
 */
void mods_search_close(void)
{
#if defined(SEARCH)
	if (results_open())
		close_window("menu    scresult");
#endif
}

void mods_search_hide(int on)
{
	g_search_hide = on;
}

/* The result store's entries (2026-12-03 0x1020c340). */
enum {
	SR_COUNT = 0x8, /* entries, with group headers */
	SR_TOTAL = 0xc, /* people found, more than kept when cut */
	SR_ENTRIES = 0x20,
	SE_SIZE = 0x4c,
	SE_KIND = 0x0, /* 0 a person, else a group header */
	SE_RECORD = 0x4,
	SE_NAME = 0x8,
	SE_ID = 0x1c,
	SE_ZONE = 0x2c,
	SE_FLAGS = 0x34,
};

int mods_search_results(struct mod_search_row *out, int cap, int *total,
			int *cut)
{
#if defined(SEARCH)
	uint32_t s = rd32(FFXI_MODS_SEARCH_STORE), ents, n, e;
	int k = 0;

	*total = 0;
	*cut = 0;
	if (!s || !xi_mapped(s, SR_ENTRIES + 4))
		return 0;
	n = rd32(s + SR_COUNT);
	ents = rd32(s + SR_ENTRIES);
	if (!ents || n > 4096)
		return 0;
	/* the window's note, "The list of people found has been truncated." */
	*cut = n + rd32(FFXI_MODS_SEARCH_SHOWN) - 1 < rd32(s + SR_TOTAL);
	for (uint32_t i = 0; i < n && k < cap; ++i) {
		struct mod_search_row *r = &out[k];

		e = ents + i * SE_SIZE;
		if (!xi_mapped(e, SE_SIZE) || rd32(e + SE_KIND))
			continue;
		for (int c = 0; c < 16; ++c)
			r->name[c] = (char)rd8(e + SE_NAME + (uint32_t)c);
		r->name[16] = 0;
		r->id = rd32(e + SE_ID);
		r->zone = rd16(e + SE_ZONE);
		r->flags = rd32(e + SE_FLAGS);
		xi_game_rd(e + SE_RECORD, r->record, sizeof(r->record));
		++k;
	}
	*total = k;
	return k;
#else
	(void)out;
	(void)cap;
	*total = 0;
	*cut = 0;
	return 0;
#endif
}

/* Send Message on a result: the message window, to that person. */
int mods_search_message(const struct mod_search_row *r)
{
#if defined(FFXI_MODS_POL_MSG) && defined(FFXI_MODS_SEND_MESSAGE)
	static uint32_t rec;
	uint32_t m = rd32(FFXI_MODS_POL_MSG), args[2];

	if (!m)
		return 0;
	/* ours, not the store's: the next search reuses the store */
	if (!rec)
		rec = gheap_alloc(sizeof(r->record), 1);
	if (!rec)
		return 0;
	xi_game_wr(rec, r->record, sizeof(r->record));
	args[0] = rec;
	args[1] = 0;
	guest_thiscall(FFXI_MODS_SEND_MESSAGE, m, 2, args);
	return 1;
#else
	(void)r;
	return 0;
#endif
}

/* Search > Edit comment: the comment's category, then its lines. */
int mods_search_comment(void)
{
#if defined(FFXI_MODS_COMMENT_HOLDER) && defined(FFXI_MODS_COMMENT_OPEN)
	uint32_t h = rd32(FFXI_MODS_COMMENT_HOLDER), zero = 0;

	if (!h)
		return 0;
	guest_thiscall(FFXI_MODS_COMMENT_OPEN, h, 1, &zero);
	return 1;
#else
	return 0;
#endif
}

/*
 * The friend list (2026-12-03 0x101ec7a0, which builds the game's window).
 * A friend is 0x100 bytes; the manager keeps them in list order.
 */
enum {
	FM_SORTED = 0x830, /* s16 count, then s16 slots */
	FM_SLOTS = 0x832,
	FM_FRIENDS = 0xa90,
	FM_WORLD = 0x130, /* u16, your world */
	FR_ID = 0x0, /* u64 */
	FR_FLAGS = 0x8,
	FR_VALID = 0x98, /* bit 0 */
	FR_WORLD = 0x9c, /* bits 13-18: the world's byte the calls take */
	FR_HANDLE = 0xa0, /* the PlayOnline handle, 16 bytes */
	FR_CHAR = 0xb0, /* bit 0: the character's name follows */
	FR_CHAR_NAME = 0xb4,
	FR_ZONE = 0xd8, /* u16 */
	FR_PENDING = 0xf8, /* byte */
	FR_MAIL = 0xfc, /* bit 1: has messages; bit 0: in a world */
};

int mods_friends_ready(void)
{
#if defined(FRIENDS)
	return 1;
#else
	return 0;
#endif
}

#if defined(FRIENDS)
/*
 * A friend in FFXI who shares the character: its record holds the name
 * and zone. The world's slot is (flags >> 17) & 7 (2026-12-03 0x100e7a40,
 * 0x100e7aa0, 0x100e7b30).
 */
static int shares_char(uint32_t f, uint32_t mgr)
{
	uint32_t lo = rd32(f + FR_FLAGS), w = (lo >> 17 & 7) * 16;

	if (!(lo >> 16 & 1) || rd16(f + w + 0x1a) != 1)
		return 0;
	return rd32(f + FR_MAIL) & 1 &&
	       rd8(f + w + 0x1e) == rd16(mgr + FM_WORLD);
}

static void copy16(char *out, uint32_t a)
{
	for (int c = 0; c < 16; ++c)
		out[c] = (char)rd8(a + (uint32_t)c);
	out[16] = 0;
}
#endif

int mods_friends(struct mod_friend *out, int cap)
{
#if defined(FRIENDS)
	uint32_t mgr = rd32(FFXI_MODS_FRIEND_MGR), f, lo;
	int n, k = 0, st;

	if (!mgr || !xi_mapped(mgr + FM_SLOTS, 0x200))
		return 0;
	n = (int16_t)rd16(mgr + FM_SORTED);
	for (int i = 0; i < n && i < 256 && k < cap; ++i) {
		struct mod_friend *r = &out[k];
		int slot = (int16_t)rd16(mgr + FM_SLOTS + 2 * (uint32_t)i);

		f = mgr + FM_FRIENDS + (uint32_t)slot * 0x100;
		if (slot < 0 || !xi_mapped(f, 0x100) ||
		    !(rd8(f + FR_VALID) & 1))
			continue;
		lo = rd32(f + FR_FLAGS);
		st = lo >> 13 & 7;
		/* the window's groups: pending, no FFXI, away, on, off */
		if (rd8(f + FR_PENDING) || lo & 0x10000000)
			r->state = MOD_FRIEND_OFFLINE;
		else if ((lo & 0xe000) == 0x8000)
			r->state = MOD_FRIEND_AWAY;
		else if (st >= 1 && st <= 3)
			r->state = MOD_FRIEND_ONLINE;
		else
			r->state = MOD_FRIEND_OFFLINE;
		copy16(r->handle, f + FR_HANDLE);
		r->name[0] = 0;
		r->zone = -1;
		r->tell = r->state == MOD_FRIEND_ONLINE && shares_char(f, mgr);
		if (r->tell && rd8(f + FR_CHAR) & 1) {
			copy16(r->name, f + FR_CHAR_NAME);
			r->zone = rd16(f + FR_ZONE);
		}
		if (!r->name[0])
			r->tell = 0;
		r->id[0] = rd32(f + FR_ID);
		r->id[1] = rd32(f + FR_ID + 4);
		r->world = (uint8_t)(rd32(f + FR_WORLD) >> 13 & 0x3f);
		r->mail = (rd32(f + FR_MAIL) & 2) != 0;
		r->no_send = (lo & 0x10000000) != 0;
		++k;
	}
	return k;
#else
	(void)out;
	(void)cap;
	return 0;
#endif
}

/* The game's "no messages" line, when the message list does not open. */
static void no_messages(void)
{
#if defined(FFXI_MODS_UI_MSG_HOLDER) && defined(FFXI_MODS_UI_MSG)
	uint32_t h = rd32(FFXI_MODS_UI_MSG_HOLDER), id = 0x7a;

	if (h)
		guest_thiscall(FFXI_MODS_UI_MSG, h, 1, &id);
#endif
}

int mods_friend_send(const struct mod_friend *f)
{
#if defined(FFXI_MODS_POL_MSG) && defined(FFXI_MODS_SEND_TO_FRIEND)
	uint32_t m = rd32(FFXI_MODS_POL_MSG);
	uint32_t args[3] = { f->id[0], f->id[1], f->world };

	if (!m)
		return 0;
	guest_thiscall(FFXI_MODS_SEND_TO_FRIEND, m, 3, args);
	return 1;
#else
	(void)f;
	return 0;
#endif
}

int mods_friend_messages(const struct mod_friend *f)
{
#if defined(FFXI_MODS_POL_MSG_LIST) && defined(FFXI_MODS_MESSAGE_LIST)
	uint32_t m = rd32(FFXI_MODS_POL_MSG_LIST);
	uint32_t args[3] = { 0, 0, 0 };

	if (!m)
		return 0;
	if (f) {
		args[0] = f->id[0];
		args[1] = f->id[1];
		args[2] = f->world;
	}
	if (!(guest_thiscall(FFXI_MODS_MESSAGE_LIST, m, 3, args) & 0xff))
		no_messages();
	return 1;
#else
	(void)f;
	return 0;
#endif
}

/* olstat's rows give the status 0, 1 or 4 (2026-12-03 0x101ed3e0). */
int mods_online_status(void)
{
#if defined(FFXI_MODS_POL_STATUS)
	uint32_t p = rd32(FFXI_MODS_POL_STATUS), s;

	if (!p || !xi_mapped(p + 0xc, 4))
		return -1;
	s = rd32(p + 0xc);
	return s == 0 ? 0 : s == 1 ? 1 : s == 4 ? 2 : -1;
#else
	return -1;
#endif
}

int mods_set_online_status(int s)
{
#if defined(FFXI_MODS_POL_STATUS) && defined(FFXI_MODS_POL_STATUS_SET) && \
	defined(FFXI_MODS_POL_AWAY_NOTE)
	static const uint32_t VALUES[3] = { 0, 1, 4 };
	uint32_t v, args[2];

	if (s < 0 || s > 2 || !rd32(FFXI_MODS_POL_STATUS))
		return 0;
	v = VALUES[s];
	guest_call(FFXI_MODS_POL_STATUS_SET, 1, &v);
	args[0] = 1;
	args[1] = v == 1;
	guest_call(FFXI_MODS_POL_AWAY_NOTE, 2, args);
	return 1;
#else
	(void)s;
	return 0;
#endif
}

int mods_take_friends(void)
{
#if defined(FRIENDS)
	int r = g_friends_open;

	g_friends_open = 0;
	return r;
#else
	return 0;
#endif
}

/* --- messaging ----------------------------------------------------------- */

int mods_game_string(int cat, int idx, char *out, int cap)
{
#if defined(FFXI_MODS_GET_STRING)
	uint32_t args[2] = { (uint32_t)cat, (uint32_t)idx }, s;
	int n = 0;

	if (cap <= 0)
		return 0;
	s = guest_call(FFXI_MODS_GET_STRING, 2, args);
	for (; s && n + 1 < cap && xi_mapped(s + (uint32_t)n, 1); ++n) {
		out[n] = (char)rd8(s + (uint32_t)n);
		if (!out[n])
			break;
	}
	out[n] = 0;
	return n > 0;
#else
	(void)cat;
	(void)idx;
	if (cap > 0)
		out[0] = 0;
	return 0;
#endif
}

#if defined(INVITE)
/* prtyjoin's handler keeps the inviter's name (2026-12-03 0x10205160) */
enum { INVITE_NAME = 0x14 };

static uint32_t invite_handler(void)
{
	static uint32_t name;
	uint32_t h = rd32(FFXI_MODS_INVITE_HOLDER);

	if (!name)
		name = gheap_strdup("menu    prtyjoin");
	if (!h || !name ||
	    !(guest_thiscall(FFXI_MODS_MENU_IS_OPEN, 0, 1, &name) & 0xff))
		return 0;
	return h;
}
#endif

int mods_party_invite(char *name, int name_cap, char *text, int text_cap)
{
#if defined(INVITE)
	uint32_t h = invite_handler();
	int idx = 1;

	name[0] = 0;
	text[0] = 0;
	if (!h || name_cap < 17)
		return 0;
	for (int c = 0; c < 16; ++c)
		name[c] = (char)rd8(h + INVITE_NAME + (uint32_t)c);
	name[16] = 0;
#if defined(FFXI_MODS_INVITE_KIND)
	/* the window's line picks one of two strings (0x10207a60) */
	idx = rd8(FFXI_MODS_INVITE_KIND) ? 0 : 1;
#endif
	mods_game_string(0xa, idx, text, text_cap);
	return 1;
#else
	(void)name_cap;
	(void)text_cap;
	name[0] = 0;
	text[0] = 0;
	return 0;
#endif
}

/* Row 1 accepts, row 2 declines; either closes the window. */
int mods_party_invite_answer(int yes)
{
#if defined(INVITE)
	uint32_t h = invite_handler(), args[2] = { 5, yes ? 1u : 2u };

	if (!h)
		return 0;
	guest_thiscall(FFXI_MODS_INVITE_INPUT, h, 2, args);
	return 1;
#else
	(void)yes;
	return 0;
#endif
}

/*
 * The blacklist, in zone_info (2026-12-03 0x100e0d60, 0x100e0de0): a
 * state byte (1 loaded), then a chain of 0x1c-byte entries from a head
 * index. An entry holds the next index and, after an id, the name.
 */
enum {
	BL_STATE = 0x1a698,
	BL_HEAD = 0x1a6a0,
	BL_ENTRIES = 0x1a6a4,
	BE_SIZE = 0x1c,
	BE_NEXT = 0x0,
	BE_USED = 0x4, /* 0xffff: none */
	BE_NAME = 0xc,
	BL_MAX = 300, /* the game's window has this many rows */
};

int mods_blacklist(struct mod_name *out, int cap)
{
#if defined(FFXI_MODS_ZONE_INFO)
	uint32_t z = rd32(FFXI_MODS_ZONE_INFO), e;
	uint16_t idx;
	int n = 0, st;

	if (!z || !xi_mapped(z + BL_STATE, BL_ENTRIES - BL_STATE))
		return -1;
	st = rd8(z + BL_STATE);
	if (st != 1 && st != 2) {
#if defined(FFXI_MODS_BLACKLIST_LOAD)
		/* it asks once a minute at most */
		guest_call(FFXI_MODS_BLACKLIST_LOAD, 0, NULL);
#endif
		return -1;
	}
	idx = rd16(z + BL_HEAD);
	for (int k = 0; idx != 0xffff && k < BL_MAX && n < cap; ++k) {
		e = z + BL_ENTRIES + (uint32_t)idx * BE_SIZE;
		if (!xi_mapped(e, BE_SIZE) || rd16(e + BE_USED) == 0xffff)
			break;
		for (int c = 0; c < 16; ++c)
			out[n].name[c] = (char)rd8(e + BE_NAME + (uint32_t)c);
		out[n].name[16] = 0;
		if (out[n].name[0])
			++n;
		idx = rd16(e + BE_NEXT);
	}
	return n;
#else
	(void)out;
	(void)cap;
	return -1;
#endif
}

/*
 * Warn, Thumbs Up, Mute and Unmute send a name with the action. The game
 * passes " " as the note (2026-12-03 0x1013a440, 0x1020e470).
 */
int mods_assist(const char *name, int act)
{
#if defined(FFXI_MODS_ASSIST_ACT)
	static uint32_t note;
	uint32_t args[4], s;

	if (act < MOD_ASSIST_THUMBS_UP || act > MOD_ASSIST_UNMUTE || !name[0])
		return 0;
	if (!note)
		note = gheap_strdup(" ");
	s = gheap_strdup(name);
	if (!note || !s)
		return 0;
	args[0] = s;
	args[1] = (uint32_t)act;
	args[2] = 0;
	args[3] = note;
	s = guest_call(FFXI_MODS_ASSIST_ACT, 4, args) & 0xff;
	gheap_free(args[0]);
	return (int)s;
#else
	(void)name;
	(void)act;
	return 0;
#endif
}

/* --- config -------------------------------------------------------------- */

#if defined(FFXI_MODERN_CONFIG_GET) && defined(FFXI_MODERN_CONFIG_SET)
#define CONFIG
#endif

int mods_config_get(int id)
{
#if defined(CONFIG)
	uint32_t a = (uint32_t)id;

	return (int32_t)guest_call(FFXI_MODERN_CONFIG_GET, 1, &a);
#else
	(void)id;
	return -1;
#endif
}

void mods_config_set(int id, int v)
{
#if defined(CONFIG)
	guest_call(FFXI_MODERN_CONFIG_SET, 2,
		   (uint32_t[]){ (uint32_t)id, (uint32_t)v });
#else
	(void)id;
	(void)v;
#endif
}

/* Before the world the values are defaults; host/modern.c waits the same. */
int mods_config_ready(void)
{
#if defined(CONFIG)
	int v = mods_config_get(60);

	return v >= 25 && v <= 51;
#else
	return 0;
#endif
}

/* n: 1 the font colours, 2 the log windows' messages. */
void mods_config_reset(int n)
{
#if defined(FFXI_MODS_CONFIG_RESET)
	uint32_t a = (uint32_t)n;

	guest_call(FFXI_MODS_CONFIG_RESET, 1, &a);
#else
	(void)n;
#endif
}

/* Character Information: player flag 0, not a Config id. */
int mods_char_info(void)
{
#if defined(FFXI_MODS_PLAYER_FLAG) && defined(FFXI_MODS_POL_AWAY_NOTE)
	uint32_t a = 0;

	return (int)(guest_call(FFXI_MODS_PLAYER_FLAG, 1, &a) & 0xff);
#else
	return -1;
#endif
}

/* Sends it to the server, which sets the flag when it answers. */
void mods_char_info_set(int hide)
{
#if defined(FFXI_MODS_PLAYER_FLAG) && defined(FFXI_MODS_POL_AWAY_NOTE)
	uint32_t sent = guest_call(FFXI_MODS_POL_AWAY_NOTE, 2,
				   (uint32_t[]){ 0, (uint32_t)(hide != 0) });

	/* the flag changes only when the server answers */
	fprintf(stderr, "[mods] character information %s: %s\n",
		hide ? "hide" : "show", sent & 0xff ? "sent" : "not sent");
#else
	(void)hide;
#endif
}

#if defined(CONFIG) && defined(FFXI_MODS_STYLE_LOCK) && \
	defined(FFXI_MODS_STYLE_LOCK_WAIT) &&           \
	defined(FFXI_MODS_STYLE_LOCK_BUSY)
#define STYLE_LOCK
#endif

/* The page greys Style lock during an event and for 9 s after a change. */
int mods_style_lock_ok(void)
{
#if defined(STYLE_LOCK)
	return !(guest_call(FFXI_MODS_STYLE_LOCK_BUSY, 0, NULL) & 0xff) &&
	       (guest_call(FFXI_MODS_STYLE_LOCK_WAIT, 0, NULL) & 0xff);
#else
	return 0;
#endif
}

/* As its page does (2026-12-03 0x1019d0cc): the server answers with 191. */
void mods_style_lock(int fix)
{
#if defined(STYLE_LOCK)
	int old = mods_config_get(191);
	uint32_t mode = fix ? (old != 1 ? 4u : 1u) : 0u;

	mods_config_set(191, fix != 0);
	guest_call(FFXI_MODS_STYLE_LOCK, 3, (uint32_t[]){ mode, 0, 0 });
#else
	(void)fix;
#endif
}

/* Also arms the idle timer, which config id 65 alone does not. 0: off. */
void mods_auto_disconnect(int seconds)
{
#if defined(FFXI_MODS_AUTO_DISCONNECT)
	uint32_t a = (uint32_t)seconds;

	guest_call(FFXI_MODS_AUTO_DISCONNECT, 1, &a);
#else
	(void)seconds;
#endif
}

/* Misc. 4 greys the compact software keyboard while this is set. */
int mods_compact_keyboard_ok(void)
{
#if defined(FFXI_MODS_KEYBOARD_HOLDER)
	uint32_t h = rd32(FFXI_MODS_KEYBOARD_HOLDER);

	return !h || !xi_mapped(h + 8, 4) || !rd32(h + 8);
#else
	return 1;
#endif
}
