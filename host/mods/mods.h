/*
 * Mods: our own replacements for parts of the game's interface, one file
 * each, built for touch first. Each can be turned on and off in
 * Config > Mods, and the choice is kept in [touch] of <data>/mods.cfg.
 *
 * A mod draws inside the overlay's ImGui frame (host/addons/gui.cpp), in the
 * addons' pixels (xi_ui_size). Pointers (fingers on a phone, the mouse on a
 * desktop) reach mods before the game. They arrive on the platform's event
 * thread, so registry.c queues them and hands them over on the game's thread.
 *
 * A mod may also turn off a part of the game it replaces (mods_blocks). The
 * game hooks check it (blocks.c).
 */
#ifndef MODS_H
#define MODS_H

#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

/* The parts of the game a mod can turn off. */
enum ModBlock {
	MOD_BLOCK_COMMAND_MENU, /* the combat / command menu */
	MOD_BLOCK_MACROS, /* the macro palettes, by key, pad or touch */
	MOD_BLOCK_FACE_BUTTONS, /* the on-screen pad's face buttons, Target */
	MOD_BLOCK_CHAT_LOG, /* the game's chat log windows */
	MOD_BLOCK_PARTY_LIST, /* the game's party and alliance lists */
	MOD_BLOCK_TARGET, /* the game's target window */
	MOD_BLOCK_TRUST_LIST, /* the game's Trust list */
	MOD_BLOCK_EQUIP_WINDOW, /* the game's equipment window */
	MOD_BLOCK_MAIN_MENU, /* the game's main menu */
	MOD_BLOCK_COUNT,
};

enum ModPhase { MOD_DOWN, MOD_MOVE, MOD_UP, MOD_CANCEL };

struct mod_rect {
	float x, y, w, h;
};

struct mod {
	const char *key; /* in mods.cfg */
	const char *name; /* Config's row */
	const char *help;
	unsigned int blocks; /* bits of enum ModBlock, while on */
	void (*on)(int on);
	void (*frame)(void); /* game thread, every frame while on */
	/* inside the overlay's frame; w x h in the addons' pixels */
	void (*draw)(float w, float h);
	/*
	 * A pointer, in the addons' pixels. Down is offered only where the
	 * mod's last hit rects (mods_set_hits) say it has something. The mod
	 * then gets every move and the up of that pointer.
	 */
	void (*pointer)(int id, int phase, float x, float y);
	/* a line on its way to the game's chat log: its mode, game text */
	void (*chat)(int mode, const char *text);
};

int mods_count(void);
const struct mod *mods_at(int i);
int mods_on(int i);
void mods_set_on(int i, int on);
int mods_blocks(int block);

/*
 * The mods, one file each: actions.cpp, chatlog.cpp, party.cpp,
 * target.cpp, trusts.cpp, equipment.cpp, hub.cpp (the main menu).
 */
extern const struct mod MOD_ACTIONS, MOD_CHAT, MOD_PARTY, MOD_TARGET,
	MOD_TRUSTS, MOD_EQUIP, MOD_HUB;

/* Host side: modern.c, gui.cpp, touch.c, svc/keys.c. */
void mods_init(void);
void mods_frame(void);
int mods_wants_draw(void);
void mods_draw(float w, float h);
/*
 * A pointer in the addons' pixels, from any thread. Returns 1 if a mod took
 * it (down) or holds it (move, up).
 */
int mods_pointer(int id, int phase, float x, float y);

/*
 * The game's side (blocks.c), game thread only. mods_game_hooks: this build
 * has the blocks and cmd_do_action. mods_cmd_action runs a command menu
 * entry by its id, as the menu does. mods_macro_now: the game's current
 * macro book (0-39) and set (0-9).
 */
void mods_hooks_init(void);
int mods_game_hooks(void);
int mods_cmd_action(int id);
int mods_macro_now(int *book, int *set);
/*
 * The game's party pick (<stpt>, <stal>, the party menus): 1 while one is
 * open, with the cursor row and the rows [lo, hi) it allows. Rows 0-5 are
 * party 1, 6-17 the alliance, -1 the fellow.
 */
int mods_party_pick(int *row, int *lo, int *hi);
int mods_party_pick_row(int row); /* picks it, as a tap on the list */
void mods_party_pick_cancel(void);
/*
 * Targets party row `row` (entity `index`) as F1-F6 do, and finishes a
 * <st> pick that allows it. Returns 1 if targeted.
 */
int mods_target_member(uint32_t index, int row);
double mods_game_seconds(void); /* the game clock, -1 if unknown */
/* The game's own Trust list, in arrange mode. Returns 0 if not built in. */
int mods_game_trust_list(void);

/*
 * The main menu, game thread. Each returns 0 when this build lacks it.
 * mods_main_menu_key: the menu key, through the game's checks; with the
 * main menu mod on it asks for that mod's sheet. mods_game_main_menu: the
 * game's own menu.
 * mods_main_menu_row: runs row `row` (1-12) of page 0 ("menuwind") or 1
 * ("socialme") as a confirm on it does. mods_main_menu_ok: not in an event
 * or cutscene, and not dead.
 */
int mods_main_menu_key(void);
int mods_game_main_menu(void);
int mods_main_menu_row(int page, int row);
int mods_main_menu_ok(void);
/*
 * The main menu's sub-menus, game thread. mods_sub_menu_row opens one by
 * its main menu row, as the game does, then runs its row `row` as a
 * confirm on it does, so the game's own screen opens over it. Returns 0
 * when this build lacks the main menu rows, 1 when only the sub-menu
 * opened (the row could not be run, or the game refused), 2 when the row
 * ran. mods_sub_menu_driven: this build can run the sub-menu's rows.
 * mods_config_advanced: Config has row 14, Advanced (host/modern.c).
 */
enum ModSubMenu {
	MOD_SUB_STATUS, /* "statcom2", main menu page 0 row 1 */
	MOD_SUB_MAGIC, /* "mgcmenu", page 0 row 3 */
	MOD_SUB_ABILITIES, /* "abimenu", page 0 row 5 */
	MOD_SUB_MISSIONS, /* "missionm", page 1 row 1 */
	MOD_SUB_MACROS, /* "mcrmenu", page 1 row 6 */
	MOD_SUB_COMM, /* "commenu", page 1 row 9 */
	MOD_SUB_CONFIG, /* "configwi", page 1 row 7 */
	MOD_SUB_COUNT,
};
int mods_sub_menu_row(int menu, int row);
int mods_sub_menu_driven(int menu);
int mods_config_advanced(void);
int mods_party_trusts_only(void); /* 1 alone, or with only trusts */
int mods_mog_house(int *own); /* 1 in a Mog House; *own: it is yours */
void mods_map_mode(int mog); /* row 12: the Mog House menu, else the map */
int mods_emote_list(void);

/*
 * Equipment, game thread. Each returns 0 when this build lacks the call.
 * mods_equip: puts item `index` (1-80) of `bag` (0, 8, 10-16) in `slot`
 * (0-15) through the game's own checks; index 0 empties the slot, with
 * bag the worn item's. Returns 1 if the game sent it.
 * mods_equip_open: runs the game's Equipment key, which opens the
 * Equipment mod when the game allows it and shows its message if not.
 */
int mods_equip(int slot, int bag, int index);
int mods_equip_open(void);
int mods_equip_level(void); /* the level gear is checked against */
uint32_t mods_equip_block(void); /* bits of the slots that cannot change */
int mods_wardrobe_open(int bag); /* 0 for a wardrobe 3-8 not usable now */
/*
 * The game's equip sets (USER/<id>/es<page>.dat), 0-199. Both refuse
 * while the game's set list is open (mods_eqset_list_open).
 * mods_eqset_save puts the gear worn now into the set.
 */
int mods_eqset_apply(int set);
int mods_eqset_save(int set);
int mods_eqset_list_open(void);

/*
 * Search and the Friend List, game thread. Each returns 0 when this build
 * lacks it. mods_chat_open opens the game's input line with text in it.
 */
int mods_chat_open(const char *text);
uint32_t mods_own_id(void); /* your character's id, 0 if unknown */

/* A person a search found. */
struct mod_search_row {
	char name[17];
	uint32_t id; /* the character's */
	uint32_t flags; /* the game's icons on the row */
	int zone;
	uint8_t record[0x48]; /* what Send Message takes */
};
/*
 * Searches run as the /search command. The game shows the results in its
 * own window, which mods_search_hide(1) hides while a mod draws them.
 * mods_search_results copies them: it returns the count, and *cut is 1
 * when the game kept fewer than it found. The command does nothing while
 * that window is open: mods_search_close closes it.
 */
int mods_search_ready(void);
int mods_search_busy(void);
int mods_search_window(void);
void mods_search_close(void);
void mods_search_hide(int on);
int mods_search_results(struct mod_search_row *out, int cap, int *total,
			int *cut);
int mods_search_message(const struct mod_search_row *r);
int mods_search_comment(void); /* edits your search comment */

enum ModFriendState { MOD_FRIEND_ONLINE, MOD_FRIEND_AWAY, MOD_FRIEND_OFFLINE };

/* A friend, in the Friend List's order. */
struct mod_friend {
	char handle[17]; /* the PlayOnline handle */
	char name[17]; /* the character, when it shares it */
	uint32_t id[2];
	uint8_t world;
	int state; /* enum ModFriendState */
	int zone; /* -1 when not shared */
	int tell; /* in your world with a character: a tell reaches it */
	int mail; /* has messages */
	int no_send; /* Send Message is off for it */
};
/*
 * mods_friend_messages opens the game's message list, of one friend or of
 * all (f NULL). The online status is 0 online, 1 away, 2 invisible.
 * mods_take_friends returns 1 once after the game asked for its Friend
 * List while the main menu mod is on.
 */
int mods_friends_ready(void);
int mods_friends(struct mod_friend *out, int cap);
int mods_friend_send(const struct mod_friend *f);
int mods_friend_messages(const struct mod_friend *f);
int mods_online_status(void);
int mods_set_online_status(int s);
int mods_take_friends(void);

/*
 * Messaging, game thread. Each returns 0 when this build lacks it.
 * mods_game_string copies one of the game's own strings, in game text.
 * mods_party_invite: 1 while the game asks whether to join a party, with
 * the inviter and the game's line for it. mods_party_invite_answer
 * answers as its Yes or No row does.
 */
int mods_game_string(int cat, int idx, char *out, int cap);
int mods_party_invite(char *name, int name_cap, char *text, int text_cap);
int mods_party_invite_answer(int yes);
/*
 * The blacklist, as the game keeps it: up to cap names. Returns -1 while
 * the game has not loaded it; that asks the server for it.
 */
struct mod_name {
	char name[17];
};
int mods_blacklist(struct mod_name *out, int cap);
/* The Assist channel actions on a player, as the game's menus run them. */
enum ModAssist {
	MOD_ASSIST_THUMBS_UP = 0x24,
	MOD_ASSIST_WARN = 0x25,
	MOD_ASSIST_MUTE = 0x26,
	MOD_ASSIST_UNMUTE = 0x27,
};
int mods_assist(const char *name, int act);

/*
 * The game's Config settings by id, game thread. A set calls the id's
 * listeners at once, as its page does. Out of the id's range the game
 * stores the default, so callers clamp. mods_config_ready: the values are
 * the character's, not the defaults from before the world.
 */
int mods_config_ready(void);
int mods_config_get(int id);
void mods_config_set(int id, int v);
void mods_config_reset(int n);
/* The settings that are not plain ids. -1 or 0 where the build lacks them. */
int mods_char_info(void);
void mods_char_info_set(int hide);
int mods_style_lock_ok(void);
void mods_style_lock(int fix);
void mods_auto_disconnect(int seconds);
int mods_compact_keyboard_ok(void);

/*
 * The chat mod's line menu asks the main menu mod to search for a name.
 * Returns 0 when the main menu mod is off. Game thread.
 */
int mods_ask_search(const char *name);
int mods_take_search(char *name, int cap);

/* Game thread: a chat log line (blocks.c), for every mod on. */
void mods_chat_line(int mode, const char *text);

/*
 * Presses a key for the game and lets it go a few frames later: the game
 * reads the keyboard once a frame. One key at a time.
 */
void mods_press_key(int scancode);

/*
 * The game tried to open a part a mod blocks (enum ModBlock): the mod opens
 * its own instead. mods_take_open returns 1 once per request. Game thread.
 */
void mods_request_open(int block);
int mods_take_open(int block);

/*
 * One full sheet at a time. A mod claims the sheet when it opens its own,
 * and closes its own once another mod holds it. Game thread.
 */
void mods_sheet_claim(const struct mod *m);
int mods_sheet_held(const struct mod *m);
/* A mod whose sheet is closed lets it go. */
void mods_sheet_release(const struct mod *m);
/*
 * Escape, from the event thread: returns 1 and closes the open sheet on
 * the next frame, or 0 when no sheet is open.
 */
int mods_escape(void);
/*
 * A prompt over everything, such as a party invite on an open sheet. While
 * a mod holds it, that mod draws last and takes every tap, and Escape does
 * nothing. Game thread.
 */
void mods_modal(const struct mod *m, int up);

/* The main menu's Recent list, game thread. Newest first, at most 6. */
enum ModRecent { MOD_RECENT_TILE, MOD_RECENT_EQSET, MOD_RECENT_TELL };
void mods_recent_add(int kind, int arg, const char *text);
int mods_recent_get(int i, int *kind, int *arg, const char **text);

/* A mod's own: where it has something to press, in the addons' pixels. */
void mods_set_hits(const struct mod *m, const struct mod_rect *r, int n);

#ifdef __cplusplus
}
#endif
#endif
