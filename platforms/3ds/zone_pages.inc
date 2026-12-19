/*
 * Part of zone_main.c, which includes it:
 * list pages, synthesis, the config and emotes.
 */

static void page_pick(void)
{
	const char *why = !g_ngear	      ? "No gear data (equip.bin)" :
			  !g_zone.stats.level ? "Job and level not known yet" :
						"Nothing else fits";

	list_picks();
	page_list(g_slot_name[g_pick_slot], g_npick > 1 ? "" : why, g_npick,
		  g_main_at, g_main_top, pick_row, "",
		  "A: wear  B: back  X: close");
}

/* the picks for the slot at the Equipment page's cursor, it on what is worn */
static void pick_enter(void)
{
	const struct xi_worn *w;

	page_leave();
	g_pick_slot = g_main_at;
	w = &g_zone.worn[g_pick_slot];
	g_main = MAIN_PICK;
	g_main_at = g_main_top = 0;
	list_picks();
	log_picks();
	for (int k = 1; k < g_npick && w->slot; ++k)
		if (g_pick[k].bag == w->bag && g_pick[k].slot == w->slot)
			g_main_at = k;
	list_move(0, g_npick, PAGE_ROWS, &g_main_at, &g_main_top);
}

/* the pick at the cursor worn, or what is there taken off, and back */
static void pick_wear(void)
{
	if (g_main_at < g_npick) {
		if (g_pick[g_main_at].bag == PICK_REMOVE)
			xi_zone_equip(&g_zone, 0, 0, g_pick_slot);
		else
			xi_zone_equip(&g_zone, g_pick[g_main_at].bag,
				      g_pick[g_main_at].slot, g_pick_slot);
		log_line("equip %d from %u/%u\n", g_pick_slot,
			 g_pick[g_main_at].bag, g_pick[g_main_at].slot);
	}
	page_enter(MAIN_WORN);
}

/*
 * Gear from the Items page: taken off if worn, else worn in the first
 * slot it fits, the empty one of a pair of ears or rings first. 0 when
 * it is not gear we can wear.
 */
/* a linkshell, its pearlsack or a pearl, which A wears or takes off */
static int is_linkshell(u16 id)
{
	return id >= 513 && id <= 515;
}

static int item_wear(int slot)
{
	u16 id = g_zone.bag[0][slot].id;
	int at = worn_in(0, slot), to = -1;

	if (is_linkshell(id)) {
		int worn = g_zone.bag[0][slot].lock == XI_LOCK_LINKSHELL;
		/*
		 * worn: off from the one it is in; else on as the first,
		 * or the second when the first is taken
		 */
		int which = g_zone.ls_slot[0] && g_zone.ls_slot[0] != slot;

		if (worn)
			which = g_zone.ls_slot[1] == slot;
		xi_zone_linkshell(&g_zone, slot, !worn, which + 1);
		log_line("linkshell %d slot %d %s\n", which + 1, slot,
			 worn ? "off" : "on");
		return 1;
	}

	if (at >= 0) {
		xi_zone_equip(&g_zone, 0, 0, at);
		return 1;
	}
	/* ears are slots 11 and 12, rings 13 and 14 */
	for (int k = 0; k < 16; ++k)
		if (we_can_wear(id, k) &&
		    (to < 0 || ((k == 12 || k == 14) && k == to + 1 &&
				g_zone.worn[to].slot && !g_zone.worn[k].slot)))
			to = k;
	if (to < 0)
		return 0;
	xi_zone_equip(&g_zone, 0, slot, to);
	log_line("equip %d from 0/%d\n", to, slot);
	return 1;
}

/*
 * Config: our own settings (the game's are the PC's), changed with the
 * D-pad's left and right or A, and kept in CONFIG_FILE as name=value
 * lines.
 */
#define CONFIG_FILE "sdmc:/3ds/xinet/xizone.cfg"
enum {
	CFG_FAR,
	CFG_CHAR_FAR,
	CFG_CHARS_FIRST,
	CFG_LOD,
	CFG_MUSIC,
	CFG_EFFECTS,
	CFG_CHARS,
	CFG_MAP_CLOSE,
	CFG_BATTLE_CAM,
	CFG_LOG_STYLE,
	CFG_KEYBOARD,
	CFG_WAY,
	CFG_FPS,
	CFG_TEST,
	CFG_SWAP_LR,
	CFG_INVERT_X,
	CFG_INVERT_Y,
	CFG_NPC_TEXT,
	CFG_PLAYER_TEXT,
	CFG_AFTER_LOGOUT,
	CFG_NAME_SIZE,
	CFG_NAMES, /* a row for each of the NAMES_ groups */
	CFG_NAMES_END = CFG_NAMES + NAME_GROUPS,
	/* a row for each of the Main log's channels (logchan.h) */
	CFG_LOG,
	CFG_DEBUG = CFG_LOG + LOG_CHANNELS,
	CONFIGS
};
static const char *const cfg_label[CONFIGS] = {
	"Draw distance",
	"Character distance",
	"Characters first",
	"Far model detail",
	"Music volume",
	"Effects volume",
	"Characters",
	"Map",
	"Battle camera",
	"Log style",
	"Keyboard",
	"Wayfinder",
	"Frame rate",
	"Performance test",
	"Swap L/R and ZL/ZR",
	"Invert camera X",
	"Invert camera Y",
	"NPC text moves on",
	"Player text moves on",
	"After logout",
	"Name size",
	[CFG_DEBUG] = "Debug log",
};

/*
 * Config's first page is its sections. A section's rows are CFG_ rows;
 * the Log section's are worked out (cfg_at()), as the channels are many.
 */
enum {
	SEC_DISPLAY,
	SEC_NAMES,
	SEC_CONTROLS,
	SEC_SOUND,
	SEC_LOG,
	SEC_OTHER,
	SECTIONS
};
static const char *const sec_name[SECTIONS] = { "Display", "Names", "Controls",
						"Sound",   "Log",   "Other" };
static const u8 sec_display[] = { CFG_FAR,	CFG_CHAR_FAR, CFG_CHARS_FIRST,
				  CFG_LOD,	CFG_FPS,      CFG_CHARS,
				  CFG_MAP_CLOSE };
static const u8 sec_names[] = { CFG_NAME_SIZE,
				CFG_NAMES + NAMES_PLAYERS,
				CFG_NAMES + NAMES_PARTY,
				CFG_NAMES + NAMES_NPCS,
				CFG_NAMES + NAMES_MONSTERS,
				CFG_NAMES + NAMES_OURS };
static const u8 sec_controls[] = { CFG_SWAP_LR, CFG_INVERT_X, CFG_INVERT_Y,
				   CFG_BATTLE_CAM, CFG_KEYBOARD };
static const u8 sec_sound[] = { CFG_MUSIC, CFG_EFFECTS };
static const u8 sec_other[] = { CFG_NPC_TEXT, CFG_PLAYER_TEXT, CFG_AFTER_LOGOUT,
				CFG_WAY, CFG_TEST };
static const struct {
	const u8 *rows;
	int n;
} g_sec[SECTIONS] = {
	[SEC_DISPLAY] = { sec_display, ARRAY_SIZE(sec_display) },
	[SEC_NAMES] = { sec_names, ARRAY_SIZE(sec_names) },
	[SEC_CONTROLS] = { sec_controls, ARRAY_SIZE(sec_controls) },
	[SEC_SOUND] = { sec_sound, ARRAY_SIZE(sec_sound) },
	/* the style, each channel, the debug log */
	[SEC_LOG] = { NULL, LOG_CHANNELS + 2 },
	[SEC_OTHER] = { sec_other, ARRAY_SIZE(sec_other) },
};
static int g_cfg_section = -1; /* the section open, -1 for the list */

static int cfg_rows(void)
{
	return g_cfg_section < 0 ? SECTIONS : g_sec[g_cfg_section].n;
}

/* the open section's row at, as a CFG_ row */
static int cfg_at(int at)
{
	if (g_cfg_section != SEC_LOG)
		return g_sec[g_cfg_section].rows[at];
	return !at		  ? CFG_LOG_STYLE :
	       at <= LOG_CHANNELS ? CFG_LOG + at - 1 :
				    CFG_DEBUG;
}
/*
 * the most frames a second: 30 keeps the console cooler and steady, as
 * most zones' frames take longer than 60's allow; 60 no cap
 */
static int g_fps = 30;
/* Config opened by its tab: B shuts it, as the tab is not the Main Menu */
static int g_config_tab;
static const float g_far_steps[] = { 60, 120, 180, 240, 320, 400 };
static const float g_lod_steps[] = { 16, 32, 64, 128, 256 };
static const float g_char_far_steps[] = { 30, 50, 80, 120 };
static int g_music_level = 10, g_effect_level = 10; /* 0 to 10 */
/* seconds before the top screen's text moves on by itself, 0 never */
static const int g_text_steps[] = { 0, 2, 3, 5, 8, 12 };
static int g_npc_text_s, g_player_text_s;
/* a logout, or START offline, goes back to the sign-in menu: 0 quits */
static int g_logout_title;

static int step_of(const float *steps, int n, float v)
{
	int best = 0;

	for (int i = 1; i < n; ++i)
		if (fabsf(steps[i] - v) < fabsf(steps[best] - v))
			best = i;
	return best;
}

static void config_apply(void)
{
	audio_volume(g_music_level / 10.0f, g_effect_level / 10.0f);
	C3D_FrameRate((float)g_fps);
}

/*
 * a tab slot's Chat tab, which no Main Menu button opens: a number of
 * its own past the buttons'. Configs before TAB_VERSION 2 saved it as
 * 18, the count of buttons then; 18 is Widescan's now.
 */
#define SLOT_CHAT 64
#define OLD_SLOT_CHAT 18
#define TAB_VERSION 2

static void config_save(void)
{
	FILE *f = fopen(CONFIG_FILE, "w");

	if (!f)
		return;
	fprintf(f,
		"far=%d\nlod=%d\nmusic=%d\neffects=%d\ncharacters=%d\n"
		"map_close=%d\nkeyboard=%d\nbattle_camera=%d\nlog_compact=%d\n",
		(int)g_far, (int)g_lod, g_music_level, g_effect_level,
		g_chars_on, g_gmap_close, g_kb_full, g_battle_cam,
		g_log_compact);
	if (g_time_speed > 1)
		fprintf(f, "time_speed=%d\n", g_time_speed);
	fprintf(f, "char_far=%d\nchars_first=%d\n", (int)g_char_far,
		g_chars_first);
	fprintf(f, "fps=%d\ncrossbar=%d\nunity_chat=%d\n", g_fps, g_xb_shown,
		g_unity_chat);
	fprintf(f, "swap_shoulders=%d\ninvert_x=%d\ninvert_y=%d\n", g_swap_lr,
		g_invert_x, g_invert_y);
	fprintf(f, "name_size=%d\n", g_name_size);
	fprintf(f, "npc_text=%d\nplayer_text=%d\nlogout_title=%d\n",
		g_npc_text_s, g_player_text_s, g_logout_title);
	for (int k = 0; k < NAME_GROUPS; ++k)
		fprintf(f, "names_%s=%d\n", name_key[k], g_name_show[k]);
	logchan_save(f);
	fprintf(f, "tab_version=%d\n", TAB_VERSION);
	tabslots_save(f);
	way_save(f);
	fclose(f);
}

/* the nearest of g_text_steps */
static int text_step(int v)
{
	int best = 0;

	for (int i = 1; i < (int)ARRAY_SIZE(g_text_steps); ++i)
		if (abs(g_text_steps[i] - v) < abs(g_text_steps[best] - v))
			best = i;
	return g_text_steps[best];
}

static void config_load(void)
{
	static const int slots[TAB_SLOTS] = { -1, CMD_MAP, SLOT_CHAT,
					      CMD_EMOTES, CMD_CONFIG };
	FILE *f = fopen(CONFIG_FILE, "r");
	char line[64];
	int version = 1;

	tabslots_defaults(slots);
	if (f) {
		while (fgets(line, sizeof(line), f)) {
			char *eq = strchr(line, '=');
			int v;

			if (!eq)
				continue;
			*eq = 0;
			v = atoi(eq + 1);
			if (!strcmp(line, "tab_version"))
				version = v;
			if (version < TAB_VERSION && v == OLD_SLOT_CHAT &&
			    !strncmp(line, "tab_slot", 8))
				v = SLOT_CHAT;
			if (logchan_load(line, v) || tabslots_load(line, v) ||
			    way_load_setting(line, v))
				continue;
			if (!strcmp(line, "far") && v > 0)
				g_far = (float)v;
			else if (!strcmp(line, "time_speed") && v > 0)
				g_time_speed = v;
			else if (!strcmp(line, "fps") && (v == 30 || v == 60))
				g_fps = v;
			else if (!strcmp(line, "lod") && v > 0)
				g_lod = (float)v;
			else if (!strcmp(line, "char_far") && v > 0)
				g_char_far = (float)v;
			else if (!strcmp(line, "chars_first"))
				g_chars_first = !!v;
			else if (!strcmp(line, "music"))
				g_music_level = v < 0 ? 0 : v > 10 ? 10 : v;
			else if (!strcmp(line, "effects"))
				g_effect_level = v < 0 ? 0 : v > 10 ? 10 : v;
			else if (!strcmp(line, "characters"))
				g_chars_on = !!v;
			else if (!strcmp(line, "map_close"))
				g_gmap_close = !!v;
			else if (!strcmp(line, "keyboard"))
				g_kb_full = !!v;
			else if (!strcmp(line, "battle_camera"))
				g_battle_cam =
					v >= BATTLE_OFF && v <= BATTLE_GAME ?
						v :
						BATTLE_BACK;
			else if (!strcmp(line, "log_compact"))
				g_log_compact = !!v;
			else if (!strcmp(line, "crossbar"))
				g_xb_shown = !!v;
			else if (!strcmp(line, "unity_chat"))
				g_unity_chat = !!v;
			else if (!strcmp(line, "swap_shoulders"))
				g_swap_lr = !!v;
			else if (!strcmp(line, "invert_x"))
				g_invert_x = !!v;
			else if (!strcmp(line, "invert_y"))
				g_invert_y = !!v;
			else if (!strcmp(line, "npc_text"))
				g_npc_text_s = text_step(v);
			else if (!strcmp(line, "player_text"))
				g_player_text_s = text_step(v);
			else if (!strcmp(line, "logout_title"))
				g_logout_title = !!v;
			else if (!strcmp(line, "name_size"))
				g_name_size = v < 0 ? 0 : v > 2 ? 2 : v;
			else if (!strncmp(line, "names_", 6))
				names_load(line + 6, v);
		}
		fclose(f);
	}
	config_apply();
}

static void text_row(int secs, struct row *r)
{
	if (secs)
		snprintf(r->right, sizeof(r->right), "< %d s >", secs);
	else
		snprintf(r->right, sizeof(r->right), "< A only >");
}

static void config_row(int k, struct row *r)
{
	static const char *const shown[] = { "Shown", "Target only", "Hidden" };
	static const char *const size[] = { "Small", "Normal", "Large" };

	if (k >= CFG_NAMES && k < CFG_NAMES_END) {
		snprintf(r->left, sizeof(r->left), "%s",
			 name_label[k - CFG_NAMES]);
		snprintf(r->right, sizeof(r->right), "< %s >",
			 shown[g_name_show[k - CFG_NAMES]]);
		return;
	}
	snprintf(r->left, sizeof(r->left), "%s", cfg_label[k]);
	if (k >= CFG_LOG && k < CFG_DEBUG) {
		snprintf(r->left, sizeof(r->left), "Main log: %s",
			 logchan_name(k - CFG_LOG));
		snprintf(r->right, sizeof(r->right), "%s",
			 logchan_shown(k - CFG_LOG) ? "Shown" : "Hidden");
		return;
	}
	switch (k) {
	case CFG_FAR:
		snprintf(r->right, sizeof(r->right), "< %d >", (int)g_far);
		break;
	case CFG_CHAR_FAR:
		snprintf(r->right, sizeof(r->right), "< %d >", (int)g_char_far);
		break;
	case CFG_CHARS_FIRST:
		snprintf(r->right, sizeof(r->right), "%s",
			 g_chars_first ? "On" : "Off");
		break;
	case CFG_LOD:
		snprintf(r->right, sizeof(r->right), "< %d >", (int)g_lod);
		break;
	case CFG_MUSIC:
		snprintf(r->right, sizeof(r->right), "< %d >", g_music_level);
		break;
	case CFG_EFFECTS:
		snprintf(r->right, sizeof(r->right), "< %d >", g_effect_level);
		break;
	case CFG_CHARS:
		snprintf(r->right, sizeof(r->right), "%s",
			 g_chars_on ? "Shown" : "Hidden");
		break;
	case CFG_MAP_CLOSE:
		snprintf(r->right, sizeof(r->right), "%s",
			 g_gmap_close ? "Close" : "Whole");
		break;
	case CFG_BATTLE_CAM:
		snprintf(r->right, sizeof(r->right), "%s",
			 g_battle_cam == BATTLE_GAME ? "Game" :
			 g_battle_cam == BATTLE_BACK ? "Pulls back" :
						       "Off");
		break;
	case CFG_LOG_STYLE:
		snprintf(r->right, sizeof(r->right), "%s",
			 g_log_compact ? "Compact" : "Game");
		break;
	case CFG_KEYBOARD:
		snprintf(r->right, sizeof(r->right), "%s",
			 g_kb_full ? "Full width" : "Flick");
		break;
	case CFG_WAY:
		snprintf(r->right, sizeof(r->right), "< %s >",
			 way_mode_name(way_mode()));
		break;
	case CFG_FPS:
		snprintf(r->right, sizeof(r->right), "< %s >",
			 g_fps == 30 ? "30 a second" : "No cap");
		break;
	case CFG_TEST:
		snprintf(r->right, sizeof(r->right), "< %s >", perf_name());
		break;
	case CFG_SWAP_LR:
		snprintf(r->right, sizeof(r->right), "%s",
			 g_swap_lr ? "Swapped" : "Off");
		break;
	case CFG_INVERT_X:
		snprintf(r->right, sizeof(r->right), "%s",
			 g_invert_x ? "On" : "Off");
		break;
	case CFG_INVERT_Y:
		snprintf(r->right, sizeof(r->right), "%s",
			 g_invert_y ? "On" : "Off");
		break;
	case CFG_NAME_SIZE:
		snprintf(r->right, sizeof(r->right), "< %s >",
			 size[g_name_size]);
		break;
	case CFG_NPC_TEXT:
		text_row(g_npc_text_s, r);
		break;
	case CFG_PLAYER_TEXT:
		text_row(g_player_text_s, r);
		break;
	case CFG_AFTER_LOGOUT:
		snprintf(r->right, sizeof(r->right), "< %s >",
			 g_logout_title ? "Sign-in menu" : "Quit");
		break;
	default:
		snprintf(r->right, sizeof(r->right), "A: open");
		break;
	}
}

static void draw_tab_row(void);

static void config_row_at(int at, struct row *r)
{
	if (g_cfg_section >= 0) {
		config_row(cfg_at(at), r);
		return;
	}
	snprintf(r->left, sizeof(r->left), "%s", sec_name[at]);
	snprintf(r->right, sizeof(r->right), "A: open");
}

/* opened by its tab, the tabs stay under it, to leave it by */
static void page_config(void)
{
	char title[32];

	snprintf(title, sizeof(title), "Config%s%s",
		 g_cfg_section < 0 ? "" : ": ",
		 g_cfg_section < 0 ? "" : sec_name[g_cfg_section]);
	page_list(title, "", cfg_rows(), g_main_at, g_main_top, config_row_at,
		  "",
		  g_cfg_section < 0 ? (g_config_tab ? "" : "A: open  B: back") :
				      "Left, right or A: change  B: back");
	if (g_config_tab)
		draw_tab_row();
}

static void shut_main(void);

static int step(int at, int n, int dir)
{
	at += dir;
	return at < 0 ? 0 : at >= n ? n - 1 : at;
}

static int text_change(int secs, int dir)
{
	int n = (int)ARRAY_SIZE(g_text_steps), at = 0;

	while (at < n && g_text_steps[at] != secs)
		++at;
	return g_text_steps[step(at < n ? at : 0, n, dir)];
}

static void config_pad(u32 down)
{
	int dir = down & KEY_DLEFT ? -1 : down & (KEY_DRIGHT | KEY_A) ? 1 : 0;
	int n, k;

	if (down & KEY_B && g_cfg_section >= 0) {
		g_main_at = g_cfg_section;
		g_main_top = 0;
		g_cfg_section = -1;
		return;
	}
	if (g_cfg_section < 0) {
		if (down & KEY_A) {
			g_cfg_section = g_main_at;
			g_main_at = 0;
			g_main_top = 0;
			return;
		}
		if (!(down & KEY_B))
			return;
	}
	if (down & KEY_B && g_config_tab) {
		g_config_tab = 0;
		shut_main();
		return;
	}
	if (down & KEY_B) {
		page_leave();
		page_enter(MAIN_TOP);
		return;
	}
	k = cfg_at(g_main_at);
	/* the debug log: the old Debug tab's text */
	if (down & KEY_A && k == CFG_DEBUG) {
		g_config_tab = 0;
		page_leave();
		g_main = MAIN_SHUT;
		set_tab(TAB_DEBUG);
		return;
	}
	if (!dir || k == CFG_DEBUG)
		return;
	if (k >= CFG_NAMES && k < CFG_NAMES_END) {
		g_name_show[k - CFG_NAMES] =
			(g_name_show[k - CFG_NAMES] + 3 + dir) % 3;
		config_save();
		return;
	}
	switch (k) {
	case CFG_FAR:
		n = (int)ARRAY_SIZE(g_far_steps);
		g_far = g_far_steps[step(step_of(g_far_steps, n, g_far), n,
					 dir)];
		break;
	case CFG_CHARS_FIRST:
		g_chars_first = !g_chars_first;
		g_cell_cap = NO_CAP;
		break;
	case CFG_CHAR_FAR:
		n = (int)ARRAY_SIZE(g_char_far_steps);
		g_char_far = g_char_far_steps[step(
			step_of(g_char_far_steps, n, g_char_far), n, dir)];
		break;
	case CFG_LOD:
		n = (int)ARRAY_SIZE(g_lod_steps);
		g_lod = g_lod_steps[step(step_of(g_lod_steps, n, g_lod), n,
					 dir)];
		break;
	case CFG_MUSIC:
		g_music_level = step(g_music_level, 11, dir);
		break;
	case CFG_EFFECTS:
		g_effect_level = step(g_effect_level, 11, dir);
		break;
	case CFG_CHARS:
		g_chars_on = !g_chars_on;
		break;
	case CFG_MAP_CLOSE:
		g_gmap_close = !g_gmap_close;
		g_gmap_zoom = -1;
		break;
	case CFG_BATTLE_CAM:
		g_battle_cam = (g_battle_cam + 1) % (BATTLE_GAME + 1);
		break;
	case CFG_LOG_STYLE:
		g_log_compact = !g_log_compact;
		break;
	case CFG_FPS:
		g_fps = g_fps == 30 ? 60 : 30;
		log_line("frame rate: %d\n", g_fps);
		break;
	case CFG_TEST: {
		/* no characters while that test runs */
		int was = perf_test() == PERF_NO_CHARS;
		int now = perf_step(dir) == PERF_NO_CHARS;

		if (was != now)
			g_chars_on = !now;
		break;
	}
	case CFG_KEYBOARD:
		g_kb_full = !g_kb_full;
		break;
	case CFG_WAY:
		way_set_mode(way_mode() + dir);
		break;
	case CFG_SWAP_LR:
		g_swap_lr = !g_swap_lr;
		break;
	case CFG_INVERT_X:
		g_invert_x = !g_invert_x;
		break;
	case CFG_INVERT_Y:
		g_invert_y = !g_invert_y;
		break;
	case CFG_NAME_SIZE:
		g_name_size = step(g_name_size, 3, dir);
		break;
	case CFG_NPC_TEXT:
		g_npc_text_s = text_change(g_npc_text_s, dir);
		break;
	case CFG_PLAYER_TEXT:
		g_player_text_s = text_change(g_player_text_s, dir);
		break;
	case CFG_AFTER_LOGOUT:
		g_logout_title = !g_logout_title;
		break;
	default:
		logchan_toggle(k - CFG_LOG);
		break;
	}
	config_apply();
	config_save();
}

/*
 * Synthesis (the game's Crystal Synthesis): a crystal and up to 8
 * ingredients from the inventory, sent as the game sends them (0x096).
 * When our animation (0x030) has played the synthesis is ended (0x059)
 * and the result (0x06F) goes to the chat.
 */
#define SYNTH_MOST 8
#define SYNTH_HEAD 2 /* rows before the items: Synthesize, the crystal */
#define SYNTH_END_MS 4000 /* the animation's length, about */
static int g_synth_crystal = -1; /* its inventory slot */
static u8 g_synth_slot[SYNTH_MOST];
static int g_synth_n;
static u64 g_synth_end; /* when to end ours, 0 for none */
static u32 g_synth_starts, g_synths;

static int is_crystal(u16 id)
{
	return (id >= 4096 && id <= 4103) || (id >= 4238 && id <= 4245);
}

/* the inventory's slots that are not crystals */
static int synth_items(u8 *out)
{
	u8 slots[XI_BAG_SLOTS];
	int n = inventory(slots), k = 0;

	for (int i = 0; i < n; ++i)
		if (!is_crystal(g_zone.bag[0][slots[i]].id))
			out[k++] = slots[i];
	return k;
}

static int synth_used(u8 slot)
{
	int n = 0;

	for (int i = 0; i < g_synth_n; ++i)
		n += g_synth_slot[i] == slot;
	return n;
}

static void synth_row(int k, struct row *r)
{
	u8 slots[XI_BAG_SLOTS];
	const struct xi_item *it;

	if (k == 0) {
		snprintf(r->left, sizeof(r->left), "Synthesize");
		snprintf(r->right, sizeof(r->right), "%d of %d", g_synth_n,
			 SYNTH_MOST);
		r->colour = g_synth_crystal >= 0 && g_synth_n ? UI_WHITE :
								UI_GREY;
		return;
	}
	if (k == 1) {
		it = g_synth_crystal >= 0 ? &g_zone.bag[0][g_synth_crystal] :
					    NULL;
		snprintf(r->left, sizeof(r->left), "%s",
			 it && it->id ? item_name(it->id) : "Choose a crystal");
		snprintf(r->right, sizeof(r->right), "crystal");
		return;
	}
	if (k - SYNTH_HEAD >= synth_items(slots))
		return;
	it = &g_zone.bag[0][slots[k - SYNTH_HEAD]];
	snprintf(r->left, sizeof(r->left), "%s", item_name(it->id));
	if (synth_used(slots[k - SYNTH_HEAD]))
		snprintf(r->right, sizeof(r->right), "%d of %lu",
			 synth_used(slots[k - SYNTH_HEAD]),
			 (unsigned long)it->count);
	else
		snprintf(r->right, sizeof(r->right), "x%lu",
			 (unsigned long)it->count);
}

static int synth_rows(void)
{
	u8 slots[XI_BAG_SLOTS];

	return SYNTH_HEAD + synth_items(slots);
}

static void page_synth(void)
{
	page_list("Synthesis", "", synth_rows(), g_main_at, g_main_top,
		  synth_row, "", "A: add or choose  Y: take out  B: back");
}

/* the next crystal in the inventory after the one chosen */
static void synth_next_crystal(void)
{
	u8 slots[XI_BAG_SLOTS];
	int n = inventory(slots), first = -1, pick = -1;

	for (int i = 0; i < n; ++i) {
		if (!is_crystal(g_zone.bag[0][slots[i]].id))
			continue;
		if (first < 0)
			first = slots[i];
		if (pick < 0 && slots[i] > g_synth_crystal)
			pick = slots[i];
	}
	g_synth_crystal = pick >= 0 ? pick : first;
}

static void emote_row(int k, struct row *r)
{
	snprintf(r->left, sizeof(r->left), "/%s", emote_command(k));
}

/* 1 while the Emotes page shows as opened by its tab, as Config's */
static int g_emote_tab;

static void page_emote(void)
{
	page_list("Emotes", "", emote_count(), g_main_at, g_main_top, emote_row,
		  "",
		  g_emote_tab ? "A: at the target  B: close" :
				"A: at the target  B: back  X: close");
	if (g_emote_tab)
		draw_tab_row();
}

/* A sends the emote at the target, or at ourselves for none */
static void emote_pad(u32 down)
{
	int t = g_target >= 0 ? g_target : g_zone.self_index;
	u32 id = g_target >= 0 ? g_zone.entity[t].id : g_login.character;

	if (down & KEY_B && g_emote_tab) {
		g_emote_tab = 0;
		shut_main();
		return;
	}
	if (down & KEY_B) {
		page_leave();
		page_enter(MAIN_TOP);
		return;
	}
	if (!(down & KEY_A))
		return;
	emote_send(&g_zone, g_main_at, id, (u16)t, g_zone.stats.job);
	log_line("emote /%s sent at %08lx\n", emote_command(g_main_at), id);
}

static void synth_pad(u32 down)
{
	u8 slots[XI_BAG_SLOTS];
	int n = synth_items(slots), k = g_main_at - SYNTH_HEAD;

	if (down & KEY_A && g_main_at == 0 && g_synth_crystal >= 0 &&
	    g_synth_n) {
		u16 ids[SYNTH_MOST];

		for (int i = 0; i < g_synth_n; ++i)
			ids[i] = g_zone.bag[0][g_synth_slot[i]].id;
		xi_zone_synth(&g_zone, g_zone.bag[0][g_synth_crystal].id,
			      g_synth_crystal, g_synth_n, ids, g_synth_slot);
		chat_line(0, "Synthesizing...");
		log_line("synth: crystal %d, %d items\n", g_synth_crystal,
			 g_synth_n);
	} else if (down & KEY_A && g_main_at == 1) {
		synth_next_crystal();
	} else if (down & KEY_A && k >= 0 && k < n && g_synth_n < SYNTH_MOST &&
		   (u32)synth_used(slots[k]) < g_zone.bag[0][slots[k]].count) {
		g_synth_slot[g_synth_n++] = slots[k];
	} else if (down & KEY_Y && k >= 0 && k < n) {
		for (int i = g_synth_n - 1; i >= 0; --i)
			if (g_synth_slot[i] == slots[k]) {
				memmove(g_synth_slot + i, g_synth_slot + i + 1,
					(size_t)(g_synth_n - i - 1));
				--g_synth_n;
				break;
			}
	} else if (down & KEY_B) {
		page_leave();
		page_enter(MAIN_TOP);
	}
}

/* each frame: our animation ended, and the result told */
static void synth_tick(void)
{
	static const char *const why[] = {
		"",
		"The synthesis failed.",
		"The synthesis was interrupted.",
		"There is no such recipe.",
		"The synthesis was cancelled.",
		"The synthesis failed, and the crystal was lost.",
		"Your skill is too low for this synthesis.",
		"You cannot hold another of that rare item.",
	};
	char line[96];

	if (g_zone.synth_starts != g_synth_starts) {
		g_synth_starts = g_zone.synth_starts;
		if (g_zone.synth_actor == g_login.character)
			g_synth_end = osGetTime() + SYNTH_END_MS;
	}
	if (g_synth_end && osGetTime() >= g_synth_end) {
		g_synth_end = 0;
		xi_zone_ask(&g_zone, 0x059);
	}
	if (g_zone.synths == g_synths)
		return;
	g_synths = g_zone.synths;
	if (!g_zone.synth_result && g_zone.synth_item)
		snprintf(line, sizeof(line), "You synthesized %s x%u.",
			 item_name(g_zone.synth_item), g_zone.synth_count);
	else
		snprintf(line, sizeof(line), "%s",
			 g_zone.synth_result < 8 ? why[g_zone.synth_result] :
						   "The synthesis failed.");
	chat_line(0, line);
	g_synth_n = 0;
	g_synth_crystal = -1;
}

/*
 * Status's pages past our profile: our jobs' levels (0x01B), skills
 * (0x062), merits and job points (0x063) and currencies (0x113, 0x118),
 * as struct xi_zone keeps them. The skills are numbered as the game
 * numbers them: combat 1 to 31, magic 32 to 45, crafts 48 to 57.
 */
enum {
	STAT_PROFILE,
	STAT_DETAILS,
	STAT_JOBS,
	STAT_COMBAT,
	STAT_MAGIC,
	STAT_CRAFTS,
	STAT_MERITS,
	STAT_JOB_POINTS,
	STAT_CURRENCIES,
	STAT_UNITY,
	STAT_EFFECTS,
	STAT_PAGES
};
static const char *const stat_page[STAT_PAGES] = {
	"Profile",	"Details",	"Job Levels", "Combat Skills",
	"Magic Skills", "Craft Skills", "Merits",     "Job Points",
	"Currencies",	"Unity",	"Effects",
};
#define DETAILS 13
static const struct {
	u8 id;
	const char *name;
} g_skill[] = {
	{ 1, "Hand-to-Hand" },
	{ 2, "Dagger" },
	{ 3, "Sword" },
	{ 4, "Great Sword" },
	{ 5, "Axe" },
	{ 6, "Great Axe" },
	{ 7, "Scythe" },
	{ 8, "Polearm" },
	{ 9, "Katana" },
	{ 10, "Great Katana" },
	{ 11, "Club" },
	{ 12, "Staff" },
	{ 22, "Automaton Melee" },
	{ 23, "Automaton Archery" },
	{ 24, "Automaton Magic" },
	{ 25, "Archery" },
	{ 26, "Marksmanship" },
	{ 27, "Throwing" },
	{ 28, "Guard" },
	{ 29, "Evasion" },
	{ 30, "Shield" },
	{ 31, "Parrying" },
	{ 32, "Divine Magic" },
	{ 33, "Healing Magic" },
	{ 34, "Enhancing Magic" },
	{ 35, "Enfeebling Magic" },
	{ 36, "Elemental Magic" },
	{ 37, "Dark Magic" },
	{ 38, "Summoning Magic" },
	{ 39, "Ninjutsu" },
	{ 40, "Singing" },
	{ 41, "String Instrument" },
	{ 42, "Wind Instrument" },
	{ 43, "Blue Magic" },
	{ 44, "Geomancy" },
	{ 45, "Handbell" },
	{ 48, "Fishing" },
	{ 49, "Woodworking" },
	{ 50, "Smithing" },
	{ 51, "Goldsmithing" },
	{ 52, "Clothcraft" },
	{ 53, "Leathercraft" },
	{ 54, "Bonecraft" },
	{ 55, "Alchemy" },
	{ 56, "Cooking" },
	{ 57, "Synergy" },
};
#define SKILLS ((int)ARRAY_SIZE(g_skill))
#define FIRST_MAGIC 32
#define FIRST_CRAFT 48
#define JOBS 22
static const char *const craft_rank[] = {
	"Amateur",    "Recruit",   "Initiate", "Novice", "Apprentice",
	"Journeyman", "Craftsman", "Artisan",  "Adept",	 "Veteran",
	"Expert",     "Authority", "Luminary", "Master",
};
/* the currencies shown: which message (1 0x113, 2 0x118), where, bytes */
static const struct {
	const char *name;
	u8 which, at, size;
} g_currency[] = {
	{ "Conquest Points (S)", 1, 0x04, 4 },
	{ "Conquest Points (B)", 1, 0x08, 4 },
	{ "Conquest Points (W)", 1, 0x0C, 4 },
	{ "Beastman Seals", 1, 0x10, 2 },
	{ "Kindred Seals", 1, 0x12, 2 },
	{ "Kindred Crests", 1, 0x14, 2 },
	{ "High Kindred Crests", 1, 0x16, 2 },
	{ "Sacred Kindred Crests", 1, 0x18, 2 },
	{ "Ancient Beastcoins", 1, 0x1A, 2 },
	{ "Valor Points", 1, 0x1C, 2 },
	{ "Cinders", 1, 0x44, 4 },
	{ "Fellow Points", 1, 0x54, 4 },
	{ "Moblin Marbles", 1, 0x68, 4 },
	{ "Sparks of Eminence", 1, 0x74, 4 },
	{ "Imperial Standing", 1, 0x7C, 4 },
	{ "Nyzul Tokens", 1, 0x94, 4 },
	{ "Zeni", 1, 0x98, 4 },
	{ "Jettons", 1, 0x9C, 4 },
	{ "Therion Ichor", 1, 0xA0, 4 },
	{ "Allied Notes", 1, 0xA4, 4 },
	{ "Login Points", 1, 0xAA, 2 },
	{ "Cruor", 1, 0xAC, 4 },
	{ "Resistance Credits", 1, 0xB0, 4 },
	{ "Dominion Notes", 1, 0xB4, 4 },
	{ "Traverser Stones", 1, 0xC0, 4 },
	{ "Voidstones", 1, 0xC4, 4 },
	{ "Reclamation Marks", 1, 0xE0, 4 },
	{ "Unity Accolades", 1, 0xE4, 4 },
	{ "Deeds", 1, 0xF8, 4 },
	{ "Bayld", 2, 0x04, 4 },
	{ "Kinetic Units", 2, 0x08, 2 },
	{ "Obsidian Fragments", 2, 0x0C, 4 },
	{ "Escha Beads", 2, 0x4A, 2 },
	{ "Escha Silt", 2, 0x4C, 4 },
	{ "Potpourri", 2, 0x50, 4 },
	{ "Hallmarks", 2, 0x54, 4 },
	{ "Badges of Gallantry", 2, 0x5C, 4 },
	{ "Crafter Points", 2, 0x60, 4 },
	{ "Domain Points", 2, 0x84, 4 },
	{ "Mog Segments", 2, 0x8C, 4 },
	{ "Gallimaufry", 2, 0x90, 4 },
};
#define CURRENCIES ((int)ARRAY_SIZE(g_currency))
static int g_stat_page;
static u32 g_status_shown;
/* the merit category open on the Merits page, or 0 for its top */
static int g_merit_cat;
/* the job open on the Job Points page, or 0 for its top */
static int g_jp_job;
#define MERIT_HEAD 3 /* the Merits page's rows before its categories */

/* the skills of a page: their places in g_skill, how many */
static int skills_of(int page, int *out)
{
	int n = 0;

	for (int i = 0; i < SKILLS; ++i) {
		int id = g_skill[i].id;

		if ((page == STAT_COMBAT && id < FIRST_MAGIC) ||
		    (page == STAT_MAGIC && id >= FIRST_MAGIC &&
		     id < FIRST_CRAFT) ||
		    (page == STAT_CRAFTS && id >= FIRST_CRAFT))
			out[n++] = i;
	}
	return n;
}

static u16 status_word(const u8 *m, int at)
{
	return (u16)(m[at] | m[at + 1] << 8);
}

/*
 * A merit's category: its number's 0x40 step. A job's second group is
 * numbered 0x680 past its first, and shows under the same job.
 */
static int merit_cat(u16 id)
{
	return (id >= 0x800 ? id - 0x680 : id) >> 6;
}

/* the categories we have merits in, in order, and how many */
static int merit_cats(int *out)
{
	u64 seen = 0;
	int n = 0;

	for (int i = 0; i < g_zone.merit_count; ++i)
		seen |= 1ull << (merit_cat(g_zone.merit[i].id) & 63);
	for (int c = 1; c < 64; ++c)
		if (seen >> c & 1)
			out[n++] = c;
	return n;
}

/* a category's merits, as places in g_zone.merit, in order of number */
static int merits_of(int cat, int *out)
{
	int n = 0;

	for (int i = 0; i < g_zone.merit_count; ++i) {
		int at = n;

		if (merit_cat(g_zone.merit[i].id) != cat)
			continue;
		while (at > 0 &&
		       g_zone.merit[out[at - 1]].id > g_zone.merit[i].id) {
			out[at] = out[at - 1];
			--at;
		}
		out[at] = i;
		++n;
	}
	return n;
}

/* a job's job points, as places in g_zone.job_point, in order */
static int job_points_of(int job, int *out)
{
	int n = 0;

	for (int i = 0; i < g_zone.njob_points; ++i) {
		int at = n;

		if (g_zone.job_point[i].id >> 5 != job)
			continue;
		while (at > 0 && g_zone.job_point[out[at - 1]].id >
					 g_zone.job_point[i].id) {
			out[at] = out[at - 1];
			--at;
		}
		out[at] = i;
		++n;
	}
	return n;
}

/* the job point under the Job Points page's cursor, or NULL */
static const struct xi_job_point *jp_at(void)
{
	int k[XI_JOB_POINTS];

	if (g_main != MAIN_STAT_ROWS || g_stat_page != STAT_JOB_POINTS ||
	    !g_jp_job || g_main_at >= job_points_of(g_jp_job, k))
		return NULL;
	return &g_zone.job_point[k[g_main_at]];
}

/* the merit under the Merits page's cursor, or NULL */
static const struct xi_merit *merit_at(void)
{
	int k[XI_MERITS];

	if (g_main != MAIN_STAT_ROWS || g_stat_page != STAT_MERITS ||
	    !g_merit_cat || g_main_at >= merits_of(g_merit_cat, k))
		return NULL;
	return &g_zone.merit[k[g_main_at]];
}

/*
 * Status's Unity page, as the PC client's: its menu (UNITY_MENU), Unity
 * Info, Ranking Info and a week's ranking. The words are the client's
 * (string table 0xC, file 55653: 0x18B on, the leaders from 0x193).
 */
enum {
	UNITY_MENU,
	UNITY_INFO,
	UNITY_RANKINGS,
	UNITY_LAST_WEEK,
	UNITY_THIS_WEEK
};
enum { UNITY_ROW_INFO, UNITY_ROW_RANKINGS, UNITY_ROW_LISTS, UNITY_ROWS };
#define UNITY_INFO_ROWS 7
#define UNITY_CHAT_ROW 5
#define UNITY_LEADERS 11
#define UNITY_MOST_POINTS 999999
#define UNITY_MOST_ACCOLADES 99999
static int g_unity_view;
static const char *const g_unity_leader[UNITY_LEADERS + 1] = {
	"None",		 "Pieuje",   "Ayame",	   "Invincible Shield",
	"Apururu",	 "Maat",     "Aldo",	   "Jakoh Wahcondalo",
	"Naja Salaheem", "Flaviria", "Yoran-Oran", "Sylvie",
};

/*
 * A week's ranking as the client works it out (FFXiMain 0x100fda80): a
 * Unity's points are its points over its members (0 with none), the
 * Unities sorted most first, ties by number; a rank is shared by equal
 * points and the next skips past them (1, 2, 2, 4). With all at 0 none
 * has a rank (0, shown "--").
 */
static void unity_ranking(int week, u32 points[XI_UNITIES],
			  u8 order[XI_UNITIES], u8 rank[XI_UNITIES])
{
	const struct xi_zone *z = &g_zone;
	int any = 0;

	for (int k = 0; k < XI_UNITIES; ++k) {
		u32 members = z->unity_members[week][k];

		points[k] = members ? z->unity_points[week][k] / members : 0;
		order[k] = (u8)k;
		rank[k] = 0;
		any |= points[k] != 0;
	}
	if (!any)
		return;
	for (int i = 1; i < XI_UNITIES; ++i)
		for (int j = i;
		     j > 0 && points[order[j]] > points[order[j - 1]]; --j) {
			u8 t = order[j];

			order[j] = order[j - 1];
			order[j - 1] = t;
		}
	rank[order[0]] = 1;
	for (int i = 1; i < XI_UNITIES; ++i)
		rank[order[i]] = points[order[i]] == points[order[i - 1]] ?
					 rank[order[i - 1]] :
					 (u8)(i + 1);
}

static void unity_result(int week, struct row *r)
{
	u32 points[XI_UNITIES];
	u8 order[XI_UNITIES], rank[XI_UNITIES];
	int k = g_zone.unity < XI_UNITIES ? g_zone.unity : 0;

	unity_ranking(week, points, order, rank);
	if (!rank[k] || !k) {
		snprintf(r->right, sizeof(r->right), "--");
		return;
	}
	snprintf(r->right, sizeof(r->right), "%u  %lupt", rank[k],
		 (unsigned long)(points[k] < UNITY_MOST_POINTS ?
					 points[k] :
					 UNITY_MOST_POINTS));
}

static int unity_rows(void)
{
	switch (g_unity_view) {
	case UNITY_INFO:
		return UNITY_INFO_ROWS;
	case UNITY_RANKINGS:
		return 2;
	case UNITY_LAST_WEEK:
	case UNITY_THIS_WEEK:
		return UNITY_LEADERS;
	}
	return UNITY_ROWS;
}

static void unity_row(int k, struct row *r)
{
	static const char *const menu[UNITY_ROWS] = { "Unity Info",
						      "Ranking Info",
						      "Unity Lists" };
	static const char *const info[UNITY_INFO_ROWS] = {
		"Current Unity:",
		"Ranking Results:",
		"Partial Ranking Results:",
		"Personal Evaluation:",
		"Partial Personal Evaluation",
		"Unity chat settings:",
		"Unity Accolades",
	};
	const struct xi_zone *z = &g_zone;

	switch (g_unity_view) {
	case UNITY_MENU:
		snprintf(r->left, sizeof(r->left), "%s", menu[k]);
		if (k == UNITY_ROW_LISTS && !z->unity)
			r->colour = UI_GREY;
		break;
	case UNITY_INFO:
		snprintf(r->left, sizeof(r->left), "%s", info[k]);
		if (k == 0)
			snprintf(r->right, sizeof(r->right), "%s",
				 g_unity_leader[z->unity <= UNITY_LEADERS ?
							z->unity :
							0]);
		else if (k == 1 || k == 2)
			unity_result(k == 2, r);
		else if (k == 3 || k == 4)
			snprintf(r->right, sizeof(r->right), "%upt",
				 z->unity_personal[k == 4]);
		else if (k == UNITY_CHAT_ROW)
			snprintf(r->right, sizeof(r->right), "%s",
				 z->unity_chat ? "Active" : "Inactive");
		else
			snprintf(r->right, sizeof(r->right), "%lu/%u",
				 (unsigned long)z->unity_accolades,
				 UNITY_MOST_ACCOLADES);
		break;
	case UNITY_RANKINGS:
		snprintf(r->left, sizeof(r->left), "%s",
			 k ? "Partial Ranking Results" : "Ranking Results");
		break;
	default: {
		u32 points[XI_UNITIES];
		u8 order[XI_UNITIES], rank[XI_UNITIES], at = 0;
		int u = 0;

		unity_ranking(g_unity_view == UNITY_THIS_WEEK, points, order,
			      rank);
		/* the leaders in their order, leader 0 left out */
		for (int i = 0, n = 0; i < XI_UNITIES; ++i)
			if (order[i] && n++ == k)
				at = order[i];
		u = at;
		if (rank[u])
			snprintf(r->left, sizeof(r->left), "%u  %s", rank[u],
				 g_unity_leader[u]);
		else
			snprintf(r->left, sizeof(r->left), "--  %s",
				 g_unity_leader[u]);
		snprintf(r->right, sizeof(r->right), "%lupt",
			 (unsigned long)(points[u] < UNITY_MOST_POINTS ?
						 points[u] :
						 UNITY_MOST_POINTS));
		if (u == z->unity)
			r->colour = UI_GOLD;
		break;
	}
	}
}

/* A or B on the Unity page; 1 when it took the press */
static int unity_pad(u32 down)
{
	if (down & KEY_B && g_unity_view != UNITY_MENU) {
		g_main_at = g_unity_view == UNITY_INFO ? UNITY_ROW_INFO :
			    g_unity_view == UNITY_RANKINGS ?
							 UNITY_ROW_RANKINGS :
			    g_unity_view == UNITY_THIS_WEEK ? 1 :
							      0;
		g_unity_view = g_unity_view >= UNITY_LAST_WEEK ?
				       UNITY_RANKINGS :
				       UNITY_MENU;
		g_main_top = 0;
		return 1;
	}
	if (!(down & KEY_A))
		return 0;
	switch (g_unity_view) {
	case UNITY_MENU:
		if (g_main_at == UNITY_ROW_LISTS) {
			if (g_zone.unity)
				search_unity("", g_zone.unity);
			else
				say_long("You are not in a Unity.");
			return 1;
		}
		g_unity_view = g_main_at == UNITY_ROW_INFO ? UNITY_INFO :
							     UNITY_RANKINGS;
		break;
	case UNITY_INFO:
		if (g_main_at == UNITY_CHAT_ROW && g_zone.unity) {
			g_unity_chat = !g_zone.unity_chat;
			g_zone.unity_chat_on = (u8)g_unity_chat;
			config_save();
			xi_zone_unity_chat(&g_zone, g_zone.unity_chat_on);
			log_line("unity chat %s\n",
				 g_zone.unity_chat ? "off" : "on");
		}
		return 1;
	case UNITY_RANKINGS:
		g_unity_view = g_main_at ? UNITY_THIS_WEEK : UNITY_LAST_WEEK;
		xi_zone_unity_ask(&g_zone, g_main_at);
		break;
	default:
		return 1;
	}
	g_main_at = g_main_top = 0;
	return 1;
}

/* our effects (0x063 kind 9's icons) into e: how many */
static int our_effects(int *e)
{
	int n = 0;

	for (int i = 0; i < XI_EFFECTS; ++i)
		if (g_zone.effects[i] && g_zone.effects[i] != 0x0FF)
			e[n++] = g_zone.effects[i];
	return n;
}

static int effect_left(u16 e, u32 *used);

/* Status → Effects: an effect of ours and how long it has left */
static void our_effect_row(int k, struct row *r)
{
	int e[XI_EFFECTS], left = -1;
	u32 used = 0;

	if (k >= our_effects(e))
		return;
	snprintf(r->left, sizeof(r->left), "%s",
		 name_in(&g_statuses, (u16)e[k]));
	for (int j = 0; j <= k; ++j)
		if (e[j] == e[k])
			left = effect_left((u16)e[k], &used);
	if (left >= 0)
		snprintf(r->right, sizeof(r->right), "%d:%02d", left / 60,
			 left % 60);
}

/*
 * A on an effect cancels it, as a right-click on its icon does on the
 * PC (0x0F1); the server says which it lets go
 */
static void cancel_effect(int k)
{
	int e[XI_EFFECTS];

	if (k >= our_effects(e))
		return;
	xi_zone_cancel_buff(&g_zone, (u16)e[k]);
	log_line("cancel effect %d\n", e[k]);
}

static int stat_rows(void)
{
	int c[64];
	int k[XI_MERITS]; /* also enough for skills_of() */

	switch (g_stat_page) {
	case STAT_JOBS:
		return JOBS;
	case STAT_JOB_POINTS:
		return g_jp_job ? job_points_of(g_jp_job, k) : JOBS;
	case STAT_MERITS:
		return g_merit_cat ? merits_of(g_merit_cat, k) :
				     MERIT_HEAD + merit_cats(c);
	case STAT_DETAILS:
		return DETAILS;
	case STAT_CURRENCIES:
		return CURRENCIES;
	case STAT_UNITY:
		return unity_rows();
	case STAT_EFFECTS:
		return our_effects(k);
	default:
		return skills_of(g_stat_page, k);
	}
}

/*
 * The Merits page: our points and what we earn, then a row a category;
 * in a category, a row a merit with its upgrades and the next's cost.
 * 0x063's word at 0xA has the merit points in its low 7 bits, bit 13
 * set when we may earn limit points and bit 15 while we do.
 */
static void merit_row(int k, struct row *r)
{
	const struct xi_zone *z = &g_zone;
	u16 w = status_word(z->merits, 0x0A);
	int c[64], m[XI_MERITS];

	if (g_merit_cat) {
		const struct xi_merit *e;

		if (k >= merits_of(g_merit_cat, m))
			return;
		e = &z->merit[m[k]];
		snprintf(r->left, sizeof(r->left), "%s",
			 name_in(&g_merit_names, e->id));
		if (e->next)
			snprintf(r->right, sizeof(r->right), "%u  next %u",
				 e->count, e->next);
		else
			snprintf(r->right, sizeof(r->right), "%u", e->count);
		r->colour = e->count ? UI_WHITE : UI_GREY;
		return;
	}
	switch (k) {
	case 0:
		snprintf(r->left, sizeof(r->left), "Merit points");
		snprintf(r->right, sizeof(r->right), "%u / %u", w & 0x7F,
			 z->merits[0x0C]);
		break;
	case 1:
		snprintf(r->left, sizeof(r->left), "Limit points");
		snprintf(r->right, sizeof(r->right), "%u",
			 status_word(z->merits, 8));
		break;
	case 2:
		snprintf(r->left, sizeof(r->left), "Earn");
		snprintf(r->right, sizeof(r->right), "%s",
			 w & 0x8000 ? "Limit points" : "Experience");
		r->colour = w & 0x2000 ? UI_WHITE : UI_GREY;
		break;
	default: {
		int n = merit_cats(c), spent = 0, cat, count;

		if (k - MERIT_HEAD >= n)
			return;
		cat = c[k - MERIT_HEAD];
		count = merits_of(cat, m);
		for (int i = 0; i < count; ++i)
			spent += z->merit[m[i]].count;
		snprintf(r->left, sizeof(r->left), "%s",
			 name_in(&g_merit_names, (u16)(2 * cat)));
		snprintf(r->right, sizeof(r->right), "%d", spent);
		break;
	}
	}
}

/* Details: experience, nation, rank, home point, title, resistances */
static void stat_detail(int k, struct row *r)
{
	static const char *const nation[] = { "San d'Oria", "Bastok",
					      "Windurst" };
	static const char *const element[] = { "Fire",	"Ice",	     "Wind",
					       "Earth", "Lightning", "Water",
					       "Light", "Dark" };
	const struct xi_stats *s = &g_zone.stats;

	switch (k) {
	case 0:
		snprintf(r->left, sizeof(r->left), "Experience");
		snprintf(r->right, sizeof(r->right), "%u/%u", s->exp,
			 s->exp_next);
		break;
	case 1:
		snprintf(r->left, sizeof(r->left), "Nation");
		snprintf(r->right, sizeof(r->right), "%s",
			 s->nation < 3 ? nation[s->nation] : "-");
		break;
	case 2:
		snprintf(r->left, sizeof(r->left), "Rank");
		snprintf(r->right, sizeof(r->right), "%u (%u%%)", s->rank,
			 s->rank_points * 100 / 0xFFF);
		break;
	case 3:
		snprintf(r->left, sizeof(r->left), "Home Point");
		snprintf(r->right, sizeof(r->right), "%s",
			 name_in(&g_zone_names, s->home));
		break;
	case 4:
		snprintf(r->left, sizeof(r->left), "Title");
		snprintf(r->right, sizeof(r->right), "%s",
			 name_in(&g_title_names, s->title));
		break;
	default:
		snprintf(r->left, sizeof(r->left), "%s resistance",
			 element[k - 5]);
		snprintf(r->right, sizeof(r->right), "%d", s->resist[k - 5]);
		break;
	}
}

static void stat_page_row(int k, struct row *r)
{
	snprintf(r->left, sizeof(r->left), "%s", stat_page[k]);
}

static void stat_row(int k, struct row *r)
{
	const struct xi_zone *z = &g_zone;
	int idx[SKILLS];

	switch (g_stat_page) {
	case STAT_DETAILS:
		stat_detail(k, r);
		break;
	case STAT_JOBS: {
		u8 level = z->job_info[0x49 + k];

		snprintf(r->left, sizeof(r->left), "%s", job_name(k + 1));
		snprintf(r->right, sizeof(r->right), level ? "%u" : "-", level);
		r->colour = level ? UI_WHITE : UI_GREY;
		break;
	}
	case STAT_JOB_POINTS: {
		const u8 *j = z->job_points + 0x0C + 6 * (k + 1);
		const struct xi_job_point *p;

		if (g_jp_job) {
			if (k >= job_points_of(g_jp_job, idx))
				break;
			p = &z->job_point[idx[k]];
			snprintf(r->left, sizeof(r->left), "%s",
				 name_in(&g_jp_names, (u16)(2 * p->id)));
			snprintf(r->right, sizeof(r->right), "%u  next %u",
				 p->level, p->next);
			r->colour = p->level ? UI_WHITE : UI_GREY;
			break;
		}
		snprintf(r->left, sizeof(r->left), "%s", job_name(k + 1));
		snprintf(r->right, sizeof(r->right), "%u JP  %u spent",
			 status_word(j, 2), status_word(j, 4));
		break;
	}
	case STAT_MERITS:
		merit_row(k, r);
		break;
	case STAT_UNITY:
		unity_row(k, r);
		break;
	case STAT_EFFECTS:
		our_effect_row(k, r);
		break;
	case STAT_CURRENCIES: {
		const u8 *m = g_currency[k].which == 1 ? z->currency :
							 z->currency2;
		u32 v = 0;

		memcpy(&v, m + g_currency[k].at, g_currency[k].size);
		snprintf(r->left, sizeof(r->left), "%s", g_currency[k].name);
		snprintf(r->right, sizeof(r->right), "%lu", (unsigned long)v);
		break;
	}
	default: {
		int id;
		u16 w;

		if (k >= skills_of(g_stat_page, idx))
			break;
		id = g_skill[idx[k]].id;
		w = id >= FIRST_CRAFT ?
			    status_word(z->skills,
					0xE0 + 2 * (id - FIRST_CRAFT)) :
			    status_word(z->skills, 0x80 + 2 * id);

		snprintf(r->left, sizeof(r->left), "%s", g_skill[idx[k]].name);
		if (id >= FIRST_CRAFT && (w & 31) < 14)
			snprintf(r->right, sizeof(r->right), "%u %s",
				 w >> 5 & 0x3FF, craft_rank[w & 31]);
		else if (id >= FIRST_CRAFT)
			snprintf(r->right, sizeof(r->right), "%u",
				 w >> 5 & 0x3FF);
		else
			snprintf(r->right, sizeof(r->right), "%u%s", w & 0x7FFF,
				 w & 0x8000 ? " capped" : "");
		r->colour = w ? UI_WHITE : UI_GREY;
		break;
	}
	}
}

/* Status's menu, or one of its pages */
static void page_stats(void)
{
	if (g_main == MAIN_STATUS_MENU)
		page_list("Status", "", STAT_PAGES, g_main_at, g_main_top,
			  stat_page_row, "", "A: open  B: back  X: close");
	else if (g_stat_page == STAT_MERITS && g_merit_cat)
		page_list(name_in(&g_merit_names, (u16)(2 * g_merit_cat)), "",
			  stat_rows(), g_main_at, g_main_top, stat_row,
			  "Not sent yet",
			  g_zone.in_mog_house ?
				  "A: raise  Y: lower  B: back  X: close" :
				  "Raise them in a Mog House  B: back");
	else if (g_stat_page == STAT_MERITS)
		page_list(stat_page[g_stat_page], "", stat_rows(), g_main_at,
			  g_main_top, stat_row, "Not sent yet",
			  "A: open  B: back  X: close");
	else if (g_stat_page == STAT_JOB_POINTS && g_jp_job)
		page_list(name_in(&g_jp_names, (u16)(2 * g_jp_job)), "",
			  stat_rows(), g_main_at, g_main_top, stat_row,
			  "None sent yet",
			  g_zone.in_mog_house ?
				  "A: raise  B: back  X: close" :
				  "Raise them in a Mog House  B: back");
	else if (g_stat_page == STAT_JOB_POINTS)
		page_list(stat_page[g_stat_page], "", stat_rows(), g_main_at,
			  g_main_top, stat_row, "Not sent yet",
			  "A: open  B: back  X: close");
	else if (g_stat_page == STAT_EFFECTS)
		page_list(stat_page[g_stat_page], "", stat_rows(), g_main_at,
			  g_main_top, stat_row, "None",
			  "A: cancel  B: back  X: close");
	else if (g_stat_page == STAT_UNITY)
		page_list(g_unity_view == UNITY_INFO ?
				  "Unity Information" :
			  g_unity_view == UNITY_RANKINGS ?
				  "Ranking Information" :
			  g_unity_view == UNITY_LAST_WEEK ?
				  "Ranking Results" :
			  g_unity_view == UNITY_THIS_WEEK ?
				  "Partial Ranking Results" :
				  "Unity",
			  "", stat_rows(), g_main_at, g_main_top, stat_row, "",
			  g_unity_view == UNITY_INFO ?
				  "A: Unity chat on or off  B: back" :
			  g_unity_view >= UNITY_LAST_WEEK ?
				  "B: back  X: close" :
				  "A: open  B: back  X: close");
	else
		page_list(stat_page[g_stat_page], "", stat_rows(), g_main_at,
			  g_main_top, stat_row, "Not sent yet",
			  "B: back  X: close");
}

/* A, Y or B on the Merits page; 1 when it took the press */
static int merits_pad(u32 down)
{
	const struct xi_merit *e = merit_at();
	u16 w = status_word(g_zone.merits, 0x0A);
	int c[64];

	if (g_merit_cat && down & KEY_B) {
		int n = merit_cats(c);

		g_main_at = MERIT_HEAD;
		g_main_top = 0;
		for (int i = 0; i < n; ++i)
			if (c[i] == g_merit_cat)
				g_main_at = MERIT_HEAD + i;
		g_merit_cat = 0;
		list_move(0, stat_rows(), PAGE_ROWS, &g_main_at, &g_main_top);
		return 1;
	}
	if (e && g_zone.in_mog_house && down & (KEY_A | KEY_Y)) {
		xi_zone_merit(&g_zone, e->id, !!(down & KEY_A));
		return 1;
	}
	if (g_merit_cat || !(down & KEY_A))
		return 0;
	if (g_main_at == 2 && w & 0x2000)
		xi_zone_merit_mode(&g_zone, !(w & 0x8000));
	if (g_main_at >= MERIT_HEAD && g_main_at - MERIT_HEAD < merit_cats(c)) {
		g_merit_cat = c[g_main_at - MERIT_HEAD];
		g_main_at = g_main_top = 0;
	}
	return 1;
}

/* A or B on the Job Points page; 1 when it took the press */
static int job_points_pad(u32 down)
{
	const struct xi_job_point *p = jp_at();

	if (g_jp_job && down & KEY_B) {
		g_main_at = g_jp_job - 1;
		g_main_top = 0;
		g_jp_job = 0;
		list_move(0, stat_rows(), PAGE_ROWS, &g_main_at, &g_main_top);
		return 1;
	}
	if (!(down & KEY_A))
		return 0;
	if (p && g_zone.in_mog_house)
		xi_zone_job_point(&g_zone, p->id);
	if (!g_jp_job) {
		g_jp_job = g_main_at + 1;
		g_main_at = g_main_top = 0;
	}
	return 1;
}

static void stats_pad(u32 down)
{
	if (g_main == MAIN_STAT_ROWS && g_stat_page == STAT_MERITS &&
	    merits_pad(down))
		return;
	if (g_main == MAIN_STAT_ROWS && g_stat_page == STAT_JOB_POINTS &&
	    job_points_pad(down))
		return;
	if (g_main == MAIN_STAT_ROWS && g_stat_page == STAT_UNITY &&
	    unity_pad(down))
		return;
	if (g_main == MAIN_STAT_ROWS && g_stat_page == STAT_EFFECTS &&
	    down & KEY_A) {
		cancel_effect(g_main_at);
		return;
	}
	if (down & KEY_A && g_main == MAIN_STATUS_MENU) {
		g_stat_page = g_main_at;
		g_merit_cat = g_jp_job = 0;
		if (g_stat_page == STAT_JOB_POINTS)
			xi_zone_ask(&g_zone, 0x0C0);
		page_leave();
		if (g_stat_page == STAT_PROFILE) {
			page_enter(MAIN_STATUS);
			return;
		}
		if (g_stat_page == STAT_CURRENCIES) {
			xi_zone_ask(&g_zone, 0x10F);
			xi_zone_ask(&g_zone, 0x115);
		}
		if (g_stat_page == STAT_UNITY) {
			g_unity_view = UNITY_MENU;
			xi_zone_unity_ask(&g_zone, 0);
		}
		page_enter(MAIN_STAT_ROWS);
		g_main_at = g_main_top = 0;
	} else if (down & KEY_B) {
		page_leave();
		page_enter(g_main == MAIN_STAT_ROWS ? MAIN_STATUS_MENU :
						      MAIN_TOP);
	}
}

/*
 * The quest and mission logs (0x056) and the key items (0x055), named
 * from tools/quests3ds.py's logs/ and keyitems.bin. A log's page is a
 * list of rows, each a quest or mission under way or done, or a key
 * item; A on one shows what the log says of it.
 */
#define QUEST_AREAS 11
#define LOG_FILES 31
#define MISSION_FILE 16 /* the nations' missions' file, then the others' */
#define KEY_FILE 255 /* a key item's row */
#define LOG_ROWS 640
enum { ROW_NOW = 1, ROW_DONE };
static const char *const quest_area[QUEST_AREAS] = {
	"San d'Oria",  "Bastok",   "Windurst",	 "Jeuno",
	"Other Areas", "Outlands", "Aht Urhgan", "Crystal War",
	"Abyssea",     "Adoulin",  "Coalition",
};
enum {
	MIS_NATION,
	MIS_ZILART,
	MIS_PROMATHIA,
	MIS_AHT_URHGAN,
	MIS_ASSAULT,
	MIS_GODDESS,
	MIS_CAMPAIGN,
	MIS_ADDONS,
	MIS_ADOULIN,
	MIS_RHAPSODIES,
	MISSION_KINDS
};
static const char *const mission_kind[MISSION_KINDS] = {
	"Nation",
	"Rise of the Zilart",
	"Chains of Promathia",
	"Treasures of Aht Urhgan",
	"Assault",
	"Wings of the Goddess",
	"Campaign",
	"Add-ons",
	"Seekers of Adoulin",
	"Rhapsodies of Vana'diel",
};
static struct names g_log_names[LOG_FILES], g_log_texts[LOG_FILES];
static struct log_row {
	u8 file, state;
	u16 id;
} g_log_row[LOG_ROWS];
static int g_nlog_rows, g_log_back = MAIN_TOP;
static char g_log_title[40];
static int wrap(const char *s, float w, int *start, int *len, int max);

static const struct names *log_names(int file, int texts)
{
	static u8 tried[LOG_FILES];
	char path[48];

	if (file == KEY_FILE)
		return texts ? NULL : &g_key_item_names;
	if (file >= LOG_FILES)
		return NULL;
	if (!tried[file]) {
		tried[file] = 1;
		data_path(path, sizeof(path), "logs/%d.bin", file);
		load_names(&g_log_names[file], path);
		data_path(path, sizeof(path), "logs/%dd.bin", file);
		load_names(&g_log_texts[file], path);
	}
	return texts ? &g_log_texts[file] : &g_log_names[file];
}

static int log_bit(int log, int k)
{
	return log >= 0 && log < XI_LOGS && k >= 0 && k < 256 &&
	       g_zone.log[log][k >> 3] >> (k & 7) & 1;
}

static u32 log_word(const u8 *p, int at)
{
	u32 v;

	memcpy(&v, p + at, 4);
	return v;
}

/* a quest area's logs: those under way and those done */
static void quest_logs(int area, int *now, int *done)
{
	*now = area < 8 ? XI_LOG_QUESTS + area : 28 + 2 * (area - 8);
	*done = area < 8 ? XI_LOG_DONE + area : *now + 1;
}

static void log_add(int file, u32 id, int state)
{
	struct log_row *r;

	if (g_nlog_rows == LOG_ROWS || id > 0xFFFF)
		return;
	r = &g_log_row[g_nlog_rows++];
	r->file = (u8)file;
	r->id = (u16)id;
	r->state = (u8)state;
}

static int quest_count(int area, int done)
{
	int now, fin, n = 0;

	quest_logs(area, &now, &fin);
	for (int k = 0; k < 256; ++k)
		n += log_bit(done ? fin : now, k);
	return n;
}

static void quest_rows(int area)
{
	int now, done;

	quest_logs(area, &now, &done);
	g_nlog_rows = 0;
	for (int k = 0; k < 256; ++k)
		if (log_bit(now, k))
			log_add(area, k, ROW_NOW);
	for (int k = 0; k < 256; ++k)
		if (log_bit(done, k))
			log_add(area, k, ROW_DONE);
	snprintf(g_log_title, sizeof(g_log_title), "%s", quest_area[area]);
}

/* those of log done from bit first, count of them, numbered from 0 */
static void mission_done(int file, int log, int first, int count)
{
	for (int k = 0; k < count; ++k)
		if (log_bit(log, first + k))
			log_add(file, k, ROW_DONE);
}

/*
 * A story's missions: the one we are on (the 0xFFFF log, or Aht Urhgan's
 * quests under way from +16 for its, the Goddess's, Assault's and the
 * Campaign's), then those done
 */
static void mission_rows(int kind)
{
	const u8 *m = g_zone.missions, *t = g_zone.log[XI_LOG_QUESTS + 6];
	u32 nation = log_word(m, 0), addons = m[20] | m[21] << 8;

	g_nlog_rows = 0;
	switch (kind) {
	case MIS_NATION:
		if (nation < 3) {
			log_add(MISSION_FILE + nation, log_word(m, 4), ROW_NOW);
			mission_done(MISSION_FILE + nation,
				     XI_LOG_MISSIONS_DONE, nation * 64, 64);
		}
		break;
	case MIS_ZILART:
		log_add(MISSION_FILE + 3, log_word(m, 8), ROW_NOW);
		mission_done(MISSION_FILE + 3, XI_LOG_MISSIONS_DONE, 192, 64);
		break;
	case MIS_PROMATHIA:
		log_add(MISSION_FILE + 4, log_word(m, 12), ROW_NOW);
		break;
	case MIS_AHT_URHGAN:
		log_add(MISSION_FILE + 5, log_word(t, 20), ROW_NOW);
		mission_done(MISSION_FILE + 5, XI_LOG_MISSIONS_DONE2, 0, 64);
		break;
	case MIS_ASSAULT:
		log_add(MISSION_FILE + 7, log_word(t, 16), ROW_NOW);
		mission_done(MISSION_FILE + 7, XI_LOG_DONE + 6, 128, 128);
		break;
	case MIS_GODDESS:
		log_add(MISSION_FILE + 6, log_word(t, 24), ROW_NOW);
		mission_done(MISSION_FILE + 6, XI_LOG_MISSIONS_DONE2, 64, 64);
		break;
	case MIS_CAMPAIGN:
		log_add(MISSION_FILE + 8, log_word(t, 28), ROW_NOW);
		break;
	case MIS_ADDONS:
		log_add(MISSION_FILE + 9, addons & 15, ROW_NOW);
		log_add(MISSION_FILE + 10, addons >> 4 & 15, ROW_NOW);
		log_add(MISSION_FILE + 11, addons >> 8 & 15, ROW_NOW);
		break;
	case MIS_ADOULIN:
		log_add(MISSION_FILE + 12, log_word(m, 24), ROW_NOW);
		break;
	default:
		log_add(MISSION_FILE + 13, log_word(m, 28), ROW_NOW);
		break;
	}
	snprintf(g_log_title, sizeof(g_log_title), "%s", mission_kind[kind]);
}

static void key_item_rows(void)
{
	g_nlog_rows = 0;
	for (int t = 0; t < XI_KEY_TABLES; ++t)
		for (int k = 0; k < 512; ++k)
			if (g_zone.key_items[t][k >> 3] >> (k & 7) & 1)
				log_add(KEY_FILE, t * 512 + k, ROW_NOW);
	snprintf(g_log_title, sizeof(g_log_title), "Key Items");
	g_log_back = MAIN_TOP;
}

static const char *log_name(const struct log_row *r)
{
	const struct names *t = log_names(r->file, 0);
	const char *s = t ? name_in(t, r->id) : "?";

	return *s == '+' ? s + 1 : s;
}

static void quest_area_row(int k, struct row *r)
{
	snprintf(r->left, sizeof(r->left), "%s", quest_area[k]);
	snprintf(r->right, sizeof(r->right), "%d / %d", quest_count(k, 0),
		 quest_count(k, 1));
}

static void mission_kind_row(int k, struct row *r)
{
	snprintf(r->left, sizeof(r->left), "%s", mission_kind[k]);
}
