/*
 * Part of zone_main.c, which includes it:
 * the log, Unity, merits, quests and crests.
 */

static void log_row(int k, struct row *r)
{
	const struct log_row *w = &g_log_row[k];

	snprintf(r->left, sizeof(r->left), "%s", log_name(w));
	if (w->file != KEY_FILE)
		snprintf(r->right, sizeof(r->right), "%s",
			 w->state == ROW_DONE ? "Done" : "Current");
	r->colour = w->state == ROW_DONE ? UI_GREY : UI_WHITE;
}

/*
 * A page of text: a heading in gold, then s's lines (broken at its
 * newlines) wrapped to the window
 */
static void page_text(const char *title, const char *corner, const char *head,
		      const char *s)
{
	float y = LIST_Y + 6;
	char line[160];

	backdrop(title, corner);
	ui_frame(LIST_X, LIST_Y, LIST_W, PAGE_ROWS * ROW_H + 8, 1.0f, 1);
	ui_print(LIST_X + 10, y, head, UI_GOLD);
	y += ROW_H;
	while (*s && strcmp(s, "?") && y < LIST_Y + PAGE_ROWS * ROW_H) {
		size_t n = strcspn(s, "\n");
		int start[8], len[8], rows;

		snprintf(line, sizeof(line), "%.*s", (int)n, s);
		rows = wrap(line, LIST_W - 24, start, len, 8);
		for (int i = 0; i < rows; ++i, y += 17) {
			char part[160];

			snprintf(part, sizeof(part), "%.*s", len[i],
				 line + start[i]);
			ui_print(LIST_X + 10, y, part, UI_WHITE);
		}
		s += n + (s[n] == '\n');
	}
	ui_print(12, 218, "B: back  X: close", UI_GREY);
	ui_show(1);
}

/* what the log says of the row under the cursor */
static void page_log_text(void)
{
	const struct log_row *w = &g_log_row[g_page_at[MAIN_LOG]];
	const struct names *t = log_names(w->file, 1);

	page_text(g_log_title, w->state == ROW_DONE ? "Done" : "", log_name(w),
		  t ? name_in(t, w->id) : "");
}

/*
 * Region Info's Conquest (0x05E): each region and who holds it, and A
 * for how much each side counts there; and the Current Time, worked out
 * as the game does from Vana'diel's clock (0x00A): 25 times as fast as
 * Earth's, from the year 886, months of 30 days and weeks of 8. The moon
 * goes round in 84 days, full at the start, and new halfway.
 */
static const char *const region_name[XI_REGIONS] = {
	"Ronfaure",
	"Zulkheim",
	"Norvallen",
	"Gustaberg",
	"Derfland",
	"Sarutabaruta",
	"Kolshushu",
	"Aragoneu",
	"Fauregandi",
	"Valdeaunia",
	"Qufim",
	"Li'Telor",
	"Kuzotz",
	"Vollbow",
	"Elshimo Lowlands",
	"Elshimo Uplands",
	"Tu'Lia",
	"Movalpolos",
	"Tavnazian Archipelago",
};
static const char *const side_name[] = { "Neutral", "San d'Oria", "Bastok",
					 "Windurst", "Beastmen" };
static const char *const rank_name[] = { "Minimal", "Minor", "Major",
					 "Dominant" };
#define MOON_DAYS 84
#define MOON_START 38 /* the cycle's day on Vana'diel's day 0 */
static char g_info_title[32], g_info_head[64], g_info_text[256];
static int g_info_back = MAIN_TOP;
static u64 g_time_shown;

static const u8 *region(int k)
{
	return g_zone.conquest + XI_CONQUEST_REGIONS + 4 * k;
}

static void region_row(int k, struct row *r)
{
	u8 owner = region(k)[3];

	snprintf(r->left, sizeof(r->left), "%s", region_name[k]);
	snprintf(r->right, sizeof(r->right), "%s",
		 owner < 5 ? side_name[owner] : "Jeuno");
	r->colour = owner ? UI_WHITE : UI_GREY;
}

static void region_text(int k)
{
	const u8 *r = region(k);
	int n = 0;

	snprintf(g_info_title, sizeof(g_info_title), "Region Info");
	snprintf(g_info_head, sizeof(g_info_head), "%s: %s", region_name[k],
		 r[3] < 5 ? side_name[r[3]] : "Jeuno");
	for (int side = 0; side < 4; ++side)
		n += snprintf(g_info_text + n, sizeof(g_info_text) - n,
			      "%s: %s\n", side_name[side + 1],
			      rank_name[r[2] >> (2 * side) & 3]);
}

static void page_regions(void)
{
	char corner[32] = "", keys[64];
	u32 points;

	memcpy(&points, g_zone.conquest + 0x8C, 4);
	if (g_zone.conquests)
		snprintf(corner, sizeof(corner), "Tally in %u days",
			 g_zone.conquest[0x88]);
	snprintf(keys, sizeof(keys), "%lu conquest points  A: influence",
		 (unsigned long)points);
	page_list("Region Info", corner, g_zone.conquests ? XI_REGIONS : 0,
		  g_main_at, g_main_top, region_row, "Not sent yet", keys);
}

static void time_text(void)
{
	static const char *const day[] = { "Firesday",	"Earthsday",
					   "Watersday", "Windsday",
					   "Iceday",	"Lightningday",
					   "Lightsday", "Darksday" };
	static const char *const month[] = { "Jan", "Feb", "Mar", "Apr",
					     "May", "Jun", "Jul", "Aug",
					     "Sep", "Oct", "Nov", "Dec" };
	double s = vana_now();
	u64 minutes = (u64)(s * 25.0 / 60.0), days = minutes / 1440;
	int moon = (int)((days + MOON_START) % MOON_DAYS);
	int full = (int)((abs(42 - moon) * 100 + 21) / 42);
	const char *phase = full >= 90 ? "Full Moon" :
			    full >= 57 ? "Gibbous" :
			    full >= 40 ? "Quarter" :
			    full >= 11 ? "Crescent" :
					 "New Moon";
	time_t now = time(NULL);
	struct tm *e = gmtime(&now);
	int n;

	snprintf(g_info_title, sizeof(g_info_title), "Current Time");
	snprintf(g_info_head, sizeof(g_info_head), "%u/%u/%u, %s, %02u:%02u",
		 (unsigned int)(days % 360 / 30 + 1),
		 (unsigned int)(days % 30 + 1),
		 (unsigned int)(886 + days / 360), day[days % 8],
		 (unsigned int)(minutes % 1440 / 60),
		 (unsigned int)(minutes % 60));
	n = snprintf(g_info_text, sizeof(g_info_text), "%s%s (%d%%)\n",
		     full >= 11 && full < 90 ?
			     (moon < 42 ? "Waning " : "Waxing ") :
			     "",
		     phase, full);
	if (!g_zone.vana_ms)
		n = snprintf(g_info_text, sizeof(g_info_text),
			     "Not sent yet\n");
	if (e)
		snprintf(g_info_text + n, sizeof(g_info_text) - n,
			 "\nEarth: %s. %d, %d %02d:%02d:%02d", month[e->tm_mon],
			 e->tm_mday, 1900 + e->tm_year, e->tm_hour, e->tm_min,
			 e->tm_sec);
}

/* the rows of the log pages, for the D-pad and a touch */
static int log_page_rows(void)
{
	return g_main == MAIN_SCAN	  ? g_zone.nscan :
	       g_main == MAIN_BAZAAR	  ? bazaar_rows() :
	       g_main == MAIN_SETS	  ? SETS + 1 :
	       g_main == MAIN_SEA	  ? g_nsea :
	       g_main == MAIN_MOUNTS	  ? mount_count() :
	       g_main == MAIN_BLACK	  ? g_zone.nblack :
	       pf_page(g_main)		  ? pf_rows() :
	       g_main == MAIN_QUESTS	  ? QUEST_AREAS :
	       g_main == MAIN_MISSIONS	  ? MISSION_KINDS :
	       g_main == MAIN_LOG	  ? g_nlog_rows :
	       g_main == MAIN_REGIONS	  ? XI_REGIONS :
	       g_main == MAIN_STATUS_MENU ? STAT_PAGES :
	       g_main == MAIN_STAT_ROWS	  ? stat_rows() :
	       g_main == MAIN_SYNTH	  ? synth_rows() :
	       g_main == MAIN_EMOTE	  ? emote_count() :
	       g_main == MAIN_CONFIG	  ? cfg_rows() :
	       hotbar_page(g_main)	  ? hotbar_rows() :
					    0;
}

static void page_logs(void)
{
	if (g_main == MAIN_QUESTS)
		page_list("Quests", "", QUEST_AREAS, g_main_at, g_main_top,
			  quest_area_row, "", "A: open  B: back  X: close");
	else if (g_main == MAIN_MISSIONS)
		page_list("Missions", "", MISSION_KINDS, g_main_at, g_main_top,
			  mission_kind_row, "", "A: open  B: back  X: close");
	else if (g_main == MAIN_LOG)
		page_list(g_log_title, "", g_nlog_rows, g_main_at, g_main_top,
			  log_row, g_zone.logs ? "None" : "Not sent yet",
			  "A: read  B: back  X: close");
	else if (g_main == MAIN_REGIONS)
		page_regions();
	else if (g_main == MAIN_INFO_TEXT)
		page_text(g_info_title, "", g_info_head, g_info_text);
	else
		page_log_text();
}

/* A and B on the log pages */
static void log_pad(u32 down)
{
	if (down & KEY_A && g_main == MAIN_QUESTS) {
		quest_rows(g_main_at);
		g_log_back = MAIN_QUESTS;
	} else if (down & KEY_A && g_main == MAIN_MISSIONS) {
		mission_rows(g_main_at);
		g_log_back = MAIN_MISSIONS;
	} else if (down & KEY_A && g_main == MAIN_LOG &&
		   g_main_at < g_nlog_rows &&
		   g_log_row[g_main_at].file != KEY_FILE) {
		page_leave();
		page_enter(MAIN_LOG_TEXT);
		return;
	} else if (down & KEY_A && g_main == MAIN_REGIONS && g_zone.conquests) {
		region_text(g_main_at);
		page_leave();
		page_enter(MAIN_INFO_TEXT);
		g_info_back = MAIN_REGIONS;
		return;
	} else if (down & KEY_B) {
		page_leave();
		page_enter(g_main == MAIN_LOG_TEXT  ? MAIN_LOG :
			   g_main == MAIN_LOG	    ? g_log_back :
			   g_main == MAIN_INFO_TEXT ? g_info_back :
						      MAIN_TOP);
		g_info_back = MAIN_TOP;
		return;
	} else {
		return;
	}
	page_leave();
	page_enter(MAIN_LOG);
	g_main_at = g_main_top = 0;
}

/*
 * Chronicle's pages (chronicle.c, tools/chronicle3ds.py), for Quests and
 * Missions when chronicle.bin is on the card: a tab's areas, each with
 * how much of it is done and a bar, then what is under way; an area's
 * entries, under way first, then those not started, then those done; and
 * an entry's guide, scrolled with the D-pad. Y turns the home page's tab
 * and an area's filter.
 */
#define CHR_PATH DATA_FILE("chronicle.bin")
#define CHR_ROWS 2048
#define CHR_NOWS 256
#define CHR_PAGES DATA_FILE("chronicle_pages.bin")
#define CHR_LINES 4000
#define CHR_PAGE_W (LIST_W - 30)
#define CHR_ICON_W 17.0f /* an item's icon in a line, and a gap */
#define CHR_LINE_H 17
#define CHR_SEEN ((PAGE_ROWS * ROW_H - 8) / CHR_LINE_H)
#define CHR_NOW_COLOUR 0x80D8FFFFu
enum {
	CHR_ALL,
	CHR_SHOW_NOW,
	CHR_SHOW_NOT,
	CHR_SHOW_DONE,
	CHR_SHOW_HIDDEN,
	CHR_FILTERS
};
static const char *const g_chr_filter[CHR_FILTERS] = {
	"All", "Under way", "Not started", "Done", "Hidden",
};
static const char *const g_chr_said[] = { "Not started", "Under way", "Done",
					  "Can no longer be done" };
static int g_chr_kind, g_chr_area, g_chr_show;
static int g_chr_back = MAIN_CHR_HOME; /* where B goes from a guide */
static struct {
	u8 area;
	u16 at;
} g_chr_now[CHR_NOWS];
static int g_chr_nnow;
static u16 g_chr_rows[CHR_ROWS];
/*
 * An entry by kind, area and number: the guide's links (its page's "L"
 * line), the guide shown, and those followed to it, for B
 */
#define CHR_LINKS 64
#define CHR_HISTORY 8
struct chr_to {
	u8 kind, which;
	u16 id;
};
static struct chr_to g_chr_link[CHR_LINKS], g_chr_here, g_chr_hist[CHR_HISTORY];
static int g_chr_nlinks, g_chr_nhist;
/*
 * The zones the guide's page shows a map of (its "M" lines, which map,
 * 1 the first) and links to (its "Z" line, 0), after its links
 */
#define CHR_MAPS 32
static struct {
	char zone[40];
	u8 number;
} g_chr_map[CHR_MAPS];
static int g_chr_nmaps;
/*
 * Entries we pinned as what we are on (shown on the top screen with their
 * next step) and those we hid from the lists: ours alone, the server is
 * not told. Kept for each character in NOTES_DIR/<its id>.chr: how many
 * pinned and hidden (16 bits each), then each as a struct chr_to.
 */
#define CHR_PINS 3
#define CHR_HIDES 512
static struct chr_to g_chr_pin[CHR_PINS], g_chr_hide[CHR_HIDES];
static int g_chr_pins_off; /* the Main tab's Pin button hid them */
static int g_chr_npins, g_chr_nhides;
static u32 g_chr_kept_of = 0xFFFFFFFFu;

static void chr_kept_path(char *path, size_t size)
{
	snprintf(path, size, NOTES_DIR "/%lu.chr",
		 (unsigned long)(g_zone.login ? g_zone.login->character : 0));
}

static void chr_kept_load(void)
{
	u32 who = g_zone.login ? g_zone.login->character : 0;
	char path[64];
	size_t size = 0;
	u8 *f;
	u16 n[2];

	if (who == g_chr_kept_of)
		return;
	g_chr_kept_of = who;
	g_chr_npins = g_chr_nhides = 0;
	chr_kept_path(path, sizeof(path));
	f = read_all(path, &size, 0);
	if (f && size >= 4) {
		memcpy(n, f, 4);
		if (n[0] <= CHR_PINS && n[1] <= CHR_HIDES &&
		    4 + (n[0] + n[1]) * sizeof(struct chr_to) <= size) {
			g_chr_npins = n[0];
			g_chr_nhides = n[1];
			memcpy(g_chr_pin, f + 4, n[0] * sizeof(struct chr_to));
			memcpy(g_chr_hide, f + 4 + n[0] * sizeof(struct chr_to),
			       n[1] * sizeof(struct chr_to));
		}
	}
	free(f);
}

static void chr_kept_save(void)
{
	u16 n[2] = { (u16)g_chr_npins, (u16)g_chr_nhides };
	char path[64];
	FILE *f;

	mkdir(NOTES_DIR, 0777);
	chr_kept_path(path, sizeof(path));
	f = fopen(path, "wb");
	if (!f)
		return;
	fwrite(n, 4, 1, f);
	fwrite(g_chr_pin, sizeof(struct chr_to), g_chr_npins, f);
	fwrite(g_chr_hide, sizeof(struct chr_to), g_chr_nhides, f);
	fclose(f);
}

/* where to is in list (n long), or -1 */
static int chr_find_to(const struct chr_to *list, int n, int kind, int which,
		       u16 id)
{
	for (int i = 0; i < n; ++i)
		if (list[i].kind == kind && list[i].which == which &&
		    list[i].id == id)
			return i;
	return -1;
}

static int chr_hidden(int kind, int which, u16 id)
{
	chr_kept_load();
	return chr_find_to(g_chr_hide, g_chr_nhides, kind, which, id) >= 0;
}

/* to in or out of list (n long, at most most): 1 when it is in now */
static int chr_toggle(struct chr_to *list, int *n, int most, struct chr_to to)
{
	int at = chr_find_to(list, *n, to.kind, to.which, to.id);

	if (at >= 0) {
		memmove(list + at, list + at + 1,
			sizeof(*list) * (*n - at - 1));
		--*n;
	} else if (*n < most) {
		list[(*n)++] = to;
	} else {
		/* a pin past the last takes the oldest's place */
		memmove(list, list + 1, sizeof(*list) * (most - 1));
		list[most - 1] = to;
	}
	chr_kept_save();
	return at < 0;
}
static int g_chr_nrows;
/*
 * Chronicle's crests (tools/chronicle3ds.py's chronicle_crests.bin): a
 * cell for each story and quest area, and the Records', 0xFF none
 */
#define CHR_CRESTS DATA_FILE("chronicle_crests.bin")
static C3D_Tex g_crest_tex;
static u8 g_crest_cell[33];

static void crests_load(void)
{
	size_t size = 0;
	u8 *f = read_all(CHR_CRESTS, &size, 0);
	u16 w, h;

	if (!f || size < 48 || memcmp(f, "XC3K0001", 8)) {
		free(f);
		return;
	}
	memcpy(&w, f + 8, 2);
	memcpy(&h, f + 10, 2);
	if (size >= 52u + 2u * w * h &&
	    C3D_TexInit(&g_crest_tex, w, h, GPU_RGBA4)) {
		memcpy(g_crest_tex.data, f + 52, 2u * w * h);
		C3D_TexFlush(&g_crest_tex);
		C3D_TexSetFilter(&g_crest_tex, GPU_LINEAR, GPU_LINEAR);
		ui_texture("crests", &g_crest_tex, w, h);
		memcpy(g_crest_cell, f + 12, sizeof(g_crest_cell));
	}
	free(f);
}

/* a row's crest for kind's area k (k 32: the Records'), 0 none */
static u8 chr_crest(int kind, int k)
{
	int at = k == 32 ? 32 : 16 * kind + k;

	return at < 33 && g_crest_cell[at] != 0xFF ?
		       (u8)(g_crest_cell[at] + 1) :
		       0;
}

static int chr_ready(void)
{
	if (!chr_loaded() && chr_load(CHR_PATH)) {
		memset(g_crest_cell, 0xFF, sizeof(g_crest_cell));
		crests_load();
		chr_short_load(DATA_FILE("chronicle_short.bin"));
		way_ready();
	}
	return chr_loaded();
}

static void way_ready(void)
{
	static int loaded;

	if (loaded)
		return;
	loaded = 1;
	way_load(DATA_FILE("way.bin"));
	way_places_load(DATA_FILE("places.bin"));
}

/* an area list's search: what is typed, and the keyboard open for it */
static char g_chr_query[40];
static int g_chr_searching;

/* whether name has query in it, case aside */
static int chr_matches(const char *name)
{
	size_t n = strlen(g_chr_query);

	for (; *name; ++name)
		if (!strncasecmp(name, g_chr_query, n))
			return 1;
	return !n;
}

/*
 * The step tracker, from sign-in: what the game shows us is kept even
 * while no page of Chronicle's is open
 */
#define CHR_STEPS DATA_FILE("chronicle_steps.bin")
static void chr_watch(void)
{
	static int tried;
	static u32 zone_ins;

	if (!g_zone.login)
		return;
	if (!tried) {
		tried = 1;
		if (chr_ready())
			prog_load(CHR_STEPS);
	}
	if (g_zone.zone_ins != zone_ins) {
		zone_ins = g_zone.zone_ins;
		prog_zonein(g_zone.zone, g_zone.zonein_event);
	}
	prog_tick(&g_zone);
}

static int percent(int part, int whole)
{
	return whole ? part * 100 / whole : 0;
}

/* what is under way in the tab's areas, for the home page */
static void chr_find_now(void)
{
	g_chr_nnow = 0;
	for (int k = 0; k < chr_areas(g_chr_kind); ++k) {
		const struct chr_area *a = chr_area(g_chr_kind, k);

		for (int i = 0; i < a->n && g_chr_nnow < CHR_NOWS; ++i) {
			const struct chr_entry *e = chr_entry(a, i);

			if (!(e->flags & CHR_FLAG_HIDDEN) &&
			    !chr_hidden(g_chr_kind, k, e->id) &&
			    chr_status(&g_zone, a, e) == CHR_NOW) {
				g_chr_now[g_chr_nnow].area = (u8)k;
				g_chr_now[g_chr_nnow++].at = (u16)i;
			}
		}
	}
}

static int chr_home_rows(void)
{
	return chr_areas(g_chr_kind) + (g_chr_nnow ? 1 + g_chr_nnow : 0);
}

#define CHR_STEPS_MOST 96

/* a row's right: what is said, then its steps done of those there are */
static void chr_right(struct row *r, const struct chr_area *a,
		      const struct chr_entry *e, const char *said)
{
	struct prog_sum sum;

	if (prog_steps(&g_zone, a, e, NULL, 0, &sum) && sum.total)
		snprintf(r->right, sizeof(r->right), "%s %d/%d", said, sum.done,
			 sum.total);
	else
		snprintf(r->right, sizeof(r->right), "%s", said);
}

static void chr_home_row(int k, struct row *r)
{
	int n = chr_areas(g_chr_kind), done, now, total;

	if (k < n) {
		const struct chr_area *a = chr_area(g_chr_kind, k);

		chr_count(&g_zone, a, &done, &now, &total);
		snprintf(r->left, sizeof(r->left), "%s", chr_text(a->name));
		snprintf(r->right, sizeof(r->right), "%d/%d  %d%%", done, total,
			 percent(done, total));
		r->bar = (u8)(1 + percent(done, total));
		r->crest = chr_crest(g_chr_kind, k);
	} else if (k == n) {
		snprintf(r->left, sizeof(r->left), "In progress");
		r->colour = UI_GREY;
	} else {
		const struct chr_area *a =
			chr_area(g_chr_kind, g_chr_now[k - n - 1].area);
		const struct chr_entry *e =
			chr_entry(a, g_chr_now[k - n - 1].at);

		snprintf(r->left, sizeof(r->left), "%s", chr_text(e->name));
		chr_right(r, a, e,
			  *chr_text(e->code) ? chr_text(e->code) :
					       chr_text(a->name));
		r->colour = CHR_NOW_COLOUR;
	}
}

/* a name as zones are matched by: lower case, letters and digits */
static void folded(const char *s, char *out, size_t size)
{
	size_t n = 0;

	for (; *s && n + 1 < size; ++s)
		if ((*s >= 'a' && *s <= 'z') || (*s >= '0' && *s <= '9'))
			out[n++] = *s;
		else if (*s >= 'A' && *s <= 'Z')
			out[n++] = (char)(*s - 'A' + 'a');
	out[n] = 0;
}

/* the zone named name (as the game names it), or -1 */
static int zone_named(const char *name)
{
	char want[48], have[48];

	folded(name, want, sizeof(want));
	for (int z = 0; z < 1024; ++z) {
		folded(map_zone_name((u16)z), have, sizeof(have));
		if (have[0] && !strcmp(want, have))
			return z;
	}
	return -1;
}

static void set_tab(int tab);

/*
 * The game's map of the guide's map k: on the Map tab, B back to the
 * guide. The page's map 2 is the zone's second, when it has one.
 */
static void chr_open_map(int k)
{
	int zone = zone_named(g_chr_map[k].zone);
	int number = g_chr_map[k].number ? g_chr_map[k].number - 1 : 0;

	if (zone < 0 || !game_map((u16)zone, 0))
		return;
	if (!game_map((u16)zone, (u8)number))
		number = 0;
	g_gmap_zone = zone;
	g_gmap_pick = number;
	g_gmap_follow = 1;
	g_gmap_list = 0;
	g_gmap_mode = 0;
	page_leave();
	page_enter(MAIN_CHR_GUIDE);
	shut_main();
	set_tab(TAB_MAP);
	g_map_from_guide = 1;
}

/* one of the guide's links: the entry's name and where it is */
static void chr_link_row(int k, struct row *r)
{
	const struct chr_to *to = &g_chr_link[k < CHR_LINKS ? k : 0];
	const struct chr_area *a;

	if (k >= g_chr_nlinks) {
		int m = k - g_chr_nlinks;

		snprintf(r->left, sizeof(r->left), "Map: %s",
			 g_chr_map[m].zone);
		if (g_chr_map[m].number > 1)
			snprintf(r->right, sizeof(r->right), "%u",
				 g_chr_map[m].number);
		r->colour = zone_named(g_chr_map[m].zone) >= 0 ? 0x8CE296FFu :
								 UI_GREY;
		return;
	}
	a = chr_area(to->kind, to->which);

	snprintf(r->left, sizeof(r->left), "?");
	for (int i = 0; a && i < a->n; ++i) {
		const struct chr_entry *e = chr_entry(a, i);

		if (e->id != to->id)
			continue;
		snprintf(r->left, sizeof(r->left), "%s", chr_text(e->name));
		/* a mission's story is long: its code alone, when it has one */
		snprintf(r->right, sizeof(r->right), "%s",
			 *chr_text(e->code)	? chr_text(e->code) :
			 to->kind == CHR_QUESTS ? chr_text(a->name) :
						  "");
		r->colour = 0xC4ACFFFFu;
		break;
	}
}

/* the area's entries as Chronicle sorts them, the filter's alone */
static void chr_list(void)
{
	const struct chr_area *a = chr_area(g_chr_kind, g_chr_area);
	static const int order[] = { CHR_NOW, CHR_NOT, CHR_DONE };

	g_chr_nrows = 0;
	for (int o = 0; o < 3; ++o) {
		if (g_chr_show != CHR_ALL && g_chr_show != CHR_SHOW_HIDDEN &&
		    g_chr_show != o + 1)
			continue;
		for (int i = 0; a && i < a->n && g_chr_nrows < CHR_ROWS; ++i) {
			const struct chr_entry *e = chr_entry(a, i);
			int hid = chr_hidden(g_chr_kind, g_chr_area, e->id);

			if (!(e->flags & CHR_FLAG_HIDDEN) &&
			    hid == (g_chr_show == CHR_SHOW_HIDDEN) &&
			    chr_matches(chr_text(e->name)) &&
			    chr_status(&g_zone, a, e) == order[o])
				g_chr_rows[g_chr_nrows++] = (u16)i;
		}
	}
}

static void chr_area_row(int k, struct row *r)
{
	const struct chr_area *a = chr_area(g_chr_kind, g_chr_area);
	const struct chr_entry *e = chr_entry(a, g_chr_rows[k]);
	int status = chr_status(&g_zone, a, e);

	snprintf(r->left, sizeof(r->left), "%s", chr_text(e->name));
	if (status == CHR_NOW)
		chr_right(r, a, e,
			  *chr_text(e->code) ? chr_text(e->code) : "Under way");
	else
		snprintf(r->right, sizeof(r->right), "%s",
			 *chr_text(e->code) ? chr_text(e->code) :
			 status == CHR_DONE ? "Done" :
					      "");
	r->colour = status == CHR_NOW  ? CHR_NOW_COLOUR :
		    status == CHR_DONE ? UI_GREY :
					 UI_WHITE;
}

/*
 * The guide's text: its own lines, then the page's, in g_chr_buf, each
 * line a part of it with where it starts on the screen and the colour it
 * starts in. In the text ESC and a letter turn the colour (chr_colour()).
 */
enum { ESC = 0x1b };
struct chr_line {
	u32 at;
	u16 len;
	u8 x, rule, mark; /* mark: a step's STEP_*, 0 none */
	char colour;
};
static struct chr_line g_chr_line[CHR_LINES];
/* each line of the page: the first of the guide's lines it made */
#define CHR_PAGE_LINES 4096
static u16 g_chr_page_line[CHR_PAGE_LINES];
static char *g_chr_buf;
static u32 g_chr_used, g_chr_size;
static int g_chr_nlines, g_chr_top;

/* Chronicle's colours (its ui/kit.lua) by the page's letters */
static u32 chr_colour(char c)
{
	switch (c) {
	case 'n':
		return 0x82CAFFFFu; /* an NPC */
	case 'z':
		return 0x8CE296FFu; /* a zone */
	case 'i':
		return 0xFFCD78FFu; /* an item */
	case 'k':
		return 0xFFD65CFFu; /* a key item */
	case 'm':
		return 0xFF8E82FFu; /* a monster */
	case 'q':
		return 0xC4ACFFFFu; /* a quest or mission */
	case 's':
		return 0x78D6FFFFu; /* a spell */
	case 'p':
		return 0xD6D8E8FFu; /* another page */
	case 'c':
		return 0x76E8E8FFu; /* a place on the map */
	case 'r':
		return 0xFF766AFFu;
	case 'g':
		return 0xE3C36FFFu;
	case 'l':
		return 0xFFE096FFu; /* a field's label */
	case 'd':
		return 0x96A0B2FFu;
	case 'R':
		return 0xFFBA76FFu;
	case 'E':
		return 0x96C8FFFFu;
	default:
		return 0xCDD3DEFFu;
	}
}

/* n bytes of s onto the guide's text */
static void chr_cat(const char *s, u32 n)
{
	if (g_chr_used + n > g_chr_size)
		n = g_chr_size - g_chr_used;
	memcpy(g_chr_buf + g_chr_used, s, n);
	g_chr_used += n;
}

/*
 * The guide's text from at to its end, wrapped into lines from x across,
 * those after the first from hang, in colour first
 */
static void chr_wrap(u32 at, float x, float hang, char colour)
{
	const char *s = g_chr_buf;
	u32 i = at, end = g_chr_used;

	while (i < end && g_chr_nlines < CHR_LINES) {
		float room = CHR_PAGE_W - x, used = 0.0f;
		u32 k = i, space = 0;
		char c = colour, c_space = colour;
		struct chr_line *l = &g_chr_line[g_chr_nlines++];

		while (k < end) {
			float w;

			/* an item's icon: ESC, I and its number in hex */
			if (s[k] == ESC && k + 5 < end && s[k + 1] == 'I') {
				if (used + CHR_ICON_W > room && k > i)
					break;
				used += CHR_ICON_W;
				k += 6;
				continue;
			}
			if (s[k] == ESC && k + 1 < end) {
				c = s[k + 1];
				k += 2;
				continue;
			}
			w = ui_char_width(s[k]);
			if (used + w > room && k > i)
				break;
			if (s[k] == ' ') {
				space = k;
				c_space = c;
			}
			used += w;
			++k;
		}
		if (k < end && space > i) {
			k = space;
			c = c_space;
		}
		l->at = i;
		l->len = (u16)(k - i);
		l->x = (u8)x;
		l->rule = 0;
		l->mark = 0;
		l->colour = colour;
		colour = c;
		for (i = k; i < end && s[i] == ' '; ++i)
			;
		x = hang;
	}
}

/* a line of the guide's own: s (with colour codes) from x */
static void chr_add(const char *s, float x, float hang, char colour)
{
	u32 at = g_chr_used;

	chr_cat(s, strlen(s));
	chr_wrap(at, x, hang, colour);
}

static void chr_blank(int rule)
{
	if (g_chr_nlines < CHR_LINES) {
		struct chr_line *l = &g_chr_line[g_chr_nlines++];

		memset(l, 0, sizeof(*l));
		l->rule = (u8)rule;
	}
}

/* a page's line (tools/chronicle3ds.py says what each kind is) */
static void chr_page_line(const char *s, u32 n)
{
	char kind = s[0];
	int depth = n > 1 ? s[1] - '0' : 0;
	u32 at = g_chr_used;
	float x = 6.0f + 12.0f * depth;
	const char *text = s + 2, *tab;
	u32 len = n > 2 ? n - 2 : 0;

	switch (kind) {
	case 'M':
	case 'Z':
		for (const char *p = text;
		     p < text + len && g_chr_nmaps < CHR_MAPS;) {
			const char *end = memchr(p, kind == 'M' ? '\t' : ';',
						 text + len - p);
			size_t n = end ? (size_t)(end - p) :
					 (size_t)(text + len - p);
			int dup = 0;

			for (int i = 0; i < g_chr_nmaps; ++i)
				dup |= strlen(g_chr_map[i].zone) == n &&
				       !memcmp(g_chr_map[i].zone, p, n) &&
				       (kind == 'Z' ||
					g_chr_map[i].number == atoi(end + 1));
			if (!dup && n < sizeof(g_chr_map[0].zone)) {
				memcpy(g_chr_map[g_chr_nmaps].zone, p, n);
				g_chr_map[g_chr_nmaps].zone[n] = 0;
				g_chr_map[g_chr_nmaps++].number =
					kind == 'M' && end ? (u8)atoi(end + 1) :
							     0;
			}
			if (kind == 'M' || !end)
				break;
			p = end + 1;
		}
		if (kind == 'Z')
			return;
		chr_cat("[Map: ", 6);
		chr_cat(text, (u32)strcspn(text, "\t"));
		chr_cat("]  Y: links", 11);
		chr_wrap(at, 0, 10, 'z');
		return;
	case 'L':
		g_chr_nlinks = 0;
		for (const char *p = text;
		     p < text + len && g_chr_nlinks < CHR_LINKS;) {
			unsigned int k, w, id;

			if (sscanf(p, "%u,%u,%u", &k, &w, &id) == 3) {
				g_chr_link[g_chr_nlinks].kind = (u8)k;
				g_chr_link[g_chr_nlinks].which = (u8)w;
				g_chr_link[g_chr_nlinks++].id = (u16)id;
			}
			p = memchr(p, ';', text + len - p);
			if (!p)
				break;
			++p;
		}
		return;
	case 'h':
	case 'T':
	case 'x':
		if (g_chr_nlines)
			chr_blank(0);
		chr_cat(kind == 'T' ? "== " :
			kind == 'x' ? "[ " :
				      "",
			3 * (kind != 'h'));
		chr_cat(text, len);
		chr_cat(kind == 'T' ? " ==" : " ]",
			3 * (kind == 'T') + 2 * (kind == 'x'));
		chr_wrap(at, 0, 0, 'g');
		return;
	case 'b':
		chr_cat("- ", 2);
		chr_cat(text, len);
		chr_wrap(at, x, x + ui_print_width("- "), 't');
		return;
	case 'o':
		chr_cat(text, len);
		chr_wrap(at, x, x + ui_print_width("1. "), 't');
		return;
	case 'k':
		tab = memchr(text, '\t', len);
		if (!tab)
			break;
		chr_cat("\x1bl", 2);
		chr_cat(text, (u32)(tab - text));
		chr_cat(": \x1bt", 4);
		chr_cat(tab + 1, len - (u32)(tab - text) - 1);
		chr_wrap(at, 0, 10, 'l');
		return;
	case 't':
	case 'u':
		for (u32 i = 0; i < len; ++i)
			if (text[i] == '\t')
				chr_cat(" | ", 3);
			else
				chr_cat(text + i, 1);
		chr_wrap(at, 0, 10, kind == 'u' ? 'g' : 't');
		return;
	case 'f':
		chr_cat("[Picture: ", 10);
		chr_cat(text, len);
		chr_cat("]", 1);
		chr_wrap(at, 0, 10, 'd');
		return;
	case 'r':
		chr_blank(1);
		return;
	case 's':
		chr_cat(text, len);
		chr_wrap(at, 0, 0, 'l');
		return;
	}
	chr_cat(text, len);
	chr_wrap(at, 0, 0, 't');
}

/* a labelled line of the entry's own, when there is something to say */
static void chr_field(const char *label, const char *s)
{
	char line[512];

	if (!*s)
		return;
	snprintf(line, sizeof(line), "\x1bl%s: \x1bt%s", label, s);
	chr_add(line, 0, 10, 'l');
}

/* how many of item id we hold in any bag */
static u32 chr_held(u16 id)
{
	u32 n = 0;

	for (int b = 0; b < XI_BAGS; ++b)
		for (int i = 0; i < XI_BAG_SLOTS; ++i)
			if (g_zone.bag[b][i].id == id)
				n += g_zone.bag[b][i].count;
	return n;
}

static int have_key_item(u16 id);

/*
 * Entry i of area k's guide: where we stand and what it needs of what we
 * hold, then its walkthrough page, or without one what is known of it
 */
static void chr_guide(int k, int i)
{
	const struct chr_area *a = chr_area(g_chr_kind, k);
	const struct chr_entry *e = chr_entry(a, i);
	char line[512], where[160];
	u32 bytes = 0;
	char *page = chr_page(CHR_PAGES, a, e, &bytes);
	struct prog_step steps[CHR_STEPS_MOST];
	struct prog_sum sum;
	int nsteps, pl = 0;

	g_chr_area = k;
	g_chr_nlines = g_chr_top = g_chr_nlinks = g_chr_nmaps = 0;
	g_chr_used = 0;
	g_chr_here.kind = (u8)g_chr_kind;
	g_chr_here.which = (u8)k;
	g_chr_here.id = e->id;
	free(g_chr_buf);
	g_chr_size = bytes + bytes / 2 + 8192;
	g_chr_buf = malloc(g_chr_size);
	if (!g_chr_buf) {
		free(page);
		return;
	}
	snprintf(g_log_title, sizeof(g_log_title), "%s", chr_text(e->name));
	nsteps = prog_steps(&g_zone, a, e, steps, CHR_STEPS_MOST, &sum);
	snprintf(line, sizeof(line), "%s%s%s", chr_text(e->code),
		 *chr_text(e->code) ? "  " : "",
		 g_chr_said[chr_status(&g_zone, a, e)]);
	if (sum.total)
		snprintf(line + strlen(line), sizeof(line) - strlen(line),
			 "  %d/%d steps", sum.done, sum.total);
	chr_add(line, 0, 0, 'g');
	chr_kept_load();
	snprintf(line, sizeof(line), "%s  %s",
		 chr_find_to(g_chr_pin, g_chr_npins, g_chr_kind, k, e->id) >=
				 0 ?
			 "SELECT: unpin" :
			 "SELECT: pin to the top screen",
		 chr_hidden(g_chr_kind, k, e->id) ? "START: unhide" :
						    "START: hide");
	chr_add(line, 0, 0, 'd');
	if (nsteps)
		chr_add("RIGHT: tick the next step done  LEFT: take back", 0, 0,
			'd');
	for (int r = 0; r < e->nreqs; ++r) {
		const struct chr_req *q = chr_req(e, r);
		int have;

		if (!q)
			break;
		have = q->key_item ? have_key_item(q->id) :
				     chr_held(q->id) >= q->count;
		if (q->key_item)
			snprintf(line, sizeof(line), "Needs: %s (key item%s)",
				 name_in(&g_key_item_names, q->id),
				 have ? ", held" : "");
		else
			snprintf(line, sizeof(line),
				 "Needs: %u x %s (%lu held)", q->count,
				 item_name(q->id),
				 (unsigned long)chr_held(q->id));
		chr_add(line, 0, 10, have ? 'z' : 'd');
	}
	if (page) {
		for (const char *p = page; *p; ++pl) {
			size_t n = strcspn(p, "\n");

			if (pl < CHR_PAGE_LINES)
				g_chr_page_line[pl] = (u16)g_chr_nlines;
			chr_page_line(p, (u32)n);
			p += n + (p[n] == '\n');
		}
		free(page);
		/* each step's mark on the first line of its bullet */
		for (int t = 0; t < nsteps; ++t) {
			int at = steps[t].line;

			if (!steps[t].shown || at < 0 || at >= pl ||
			    at >= CHR_PAGE_LINES ||
			    g_chr_page_line[at] >= g_chr_nlines)
				continue;
			g_chr_line[g_chr_page_line[at]].mark = steps[t].shown;
		}
		return;
	}
	snprintf(where, sizeof(where), "%s%s%s%s%s%s", chr_text(e->npc),
		 *chr_text(e->npc) && *chr_text(e->zone) ? " - " : "",
		 chr_text(e->zone), *chr_text(e->place) ? " (" : "",
		 chr_text(e->place), *chr_text(e->place) ? ")" : "");
	chr_field("Start", where);
	chr_add(chr_text(e->desc), 0, 0, 't');
	chr_field("Reward", chr_text(e->reward));
	chr_field("Fame", chr_text(e->fame));
	chr_field("Title", chr_text(e->title));
	chr_field("Before", chr_text(e->before));
	chr_field("After", chr_text(e->after));
	for (int t = 0; t < e->nsteps; ++t) {
		snprintf(line, sizeof(line), "%d. %s", t + 1, chr_step(e, t));
		chr_add(line, 6, 6 + ui_print_width("1. "), 't');
	}
}

/* one of the guide's lines at y, run by run of a colour */
static void chr_draw_line(const struct chr_line *l, float y)
{
	const char *s = g_chr_buf + l->at;
	float x = LIST_X + 10 + l->x;
	char run[128], c = l->colour;
	int n = 0;

	if (l->rule) {
		ui_fill(LIST_X + 10, y + 8, LIST_X + LIST_W - 20, y + 9,
			0x8A7C4F96u);
		return;
	}
	/* a step: done green, the next a gold arrow, still to do grey */
	if (l->mark == STEP_DONE) {
		ui_fill(LIST_X + 3, y + 5, LIST_X + 9, y + 11, 0x8CE296FFu);
	} else if (l->mark == STEP_NEXT) {
		for (int i = 0; i < 4; ++i)
			ui_fill(LIST_X + 3 + i, y + 4 + i, LIST_X + 4 + i,
				y + 12 - i, UI_GOLD);
	} else if (l->mark == STEP_TODO) {
		ui_fill(LIST_X + 3, y + 5, LIST_X + 9, y + 11, 0x96A0B2FFu);
		ui_fill(LIST_X + 4, y + 6, LIST_X + 8, y + 10, 0x18203CFFu);
	}
	for (u32 i = 0; i <= l->len; ++i) {
		int code = i < l->len && s[i] == ESC;

		if ((i == l->len || code || n == (int)sizeof(run) - 1) && n) {
			run[n] = 0;
			ui_print(x, y, run, chr_colour(c));
			x += ui_print_width(run);
			n = 0;
		}
		if (i == l->len)
			break;
		if (code && i + 5 < l->len && s[i + 1] == 'I') {
			char hex[5] = { s[i + 2], s[i + 3], s[i + 4], s[i + 5],
					0 };

			item_icon((u16)strtoul(hex, NULL, 16), x, y);
			x += CHR_ICON_W;
			i += 5;
			continue;
		}
		if (code) {
			if (i + 1 < l->len)
				c = s[++i];
			continue;
		}
		run[n++] = s[i];
	}
}

/*
 * Records of Eminence (tools/chronicle3ds.py's chronicle_roe.bin, from
 * Chronicle's roe/): the menu's categories, their sub-categories and
 * objectives, and each record by id. Where we stand with one is the
 * server's (xinet's roe_*): done (0x112), set and its count (0x111), or
 * hidden by a gate: a record to have done, a byte of 0x110, our Unity.
 * A on an objective's page sets it (0x10C), Y takes it off (0x10D).
 */
#define ROE_PATH DATA_FILE("chronicle_roe.bin")
#define ROE_RECORDS 4096
#define ROE_RECORD 40
#define ROE_NODE 16
#define ROE_CURRENT 32 /* the game's list: 63, 42, then 0 to 29 */
enum { ROE_NOT, ROE_SET, ROE_DONE, ROE_AGAIN, ROE_LOCKED };
static const char *const g_roe_said[] = { "", "Set", "Done", "Set again",
					  "Locked" };
static u8 *g_roe;
static size_t g_roe_size;
static u16 g_roe_ncats, g_roe_nsubs;
static u32 g_roe_nlisted, g_roe_ngates;
static int g_roe_cat, g_roe_sub, g_roe_id = -1; /* the guide's, or -1 */
static u16 g_roe_current[ROE_CURRENT];
static int g_roe_ncurrent;
static u32 g_roe_shown; /* xinet's roe_changes the page shows */

static int roe_ready(void)
{
	if (g_roe)
		return 1;
	g_roe = read_all(ROE_PATH, &g_roe_size, 0);
	if (!g_roe || g_roe_size < 20 || memcmp(g_roe, "XC3R0001", 8)) {
		free(g_roe);
		g_roe = NULL;
		return 0;
	}
	memcpy(&g_roe_ncats, g_roe + 8, 2);
	memcpy(&g_roe_nsubs, g_roe + 10, 2);
	memcpy(&g_roe_nlisted, g_roe + 12, 4);
	memcpy(&g_roe_ngates, g_roe + 16, 4);
	return 1;
}

static const u8 *roe_cat(int k)
{
	return g_roe + 20 + (size_t)ROE_NODE * k;
}

static const u8 *roe_sub(int k)
{
	return roe_cat(g_roe_ncats) + (size_t)ROE_NODE * k;
}

static u16 roe_listed(u32 k)
{
	u16 id;

	memcpy(&id, roe_sub(g_roe_nsubs) + 2 * k, 2);
	return id;
}

static u32 roe_gate(u32 k)
{
	u32 g;

	memcpy(&g, roe_sub(g_roe_nsubs) + 2 * g_roe_nlisted + 4 * k, 4);
	return g;
}

static const u8 *roe_record(int id)
{
	return roe_sub(g_roe_nsubs) + 2 * g_roe_nlisted + 4 * g_roe_ngates +
	       (size_t)ROE_RECORD * id;
}

static u32 roe_word(const u8 *p, int at)
{
	u32 v;

	memcpy(&v, p + at, 4);
	return v;
}

static const char *roe_text(u32 at)
{
	const u8 *base = roe_record(ROE_RECORDS);

	return base + at < g_roe + g_roe_size ? (const char *)base + at : "";
}

/* a record's name, for the server's messages about it */
static const char *roe_name(u32 id)
{
	if (id >= ROE_RECORDS || !roe_ready())
		return "an objective";
	return roe_text(roe_word(roe_record((int)id), 0));
}

static int roe_is_done(int id)
{
	return id >= 0 && id < ROE_RECORDS &&
	       g_zone.roe_done[id >> 3] >> (id & 7) & 1;
}

/* its slot among those set, or -1 */
static int roe_slot(int id)
{
	for (int i = 0; i < 64; ++i)
		if ((int)(g_zone.roe_slot[i] & 0xFFF) == id && id)
			return i;
	return -1;
}

/* whether gates n from at all pass, as the client ANDs them */
static int roe_gates_pass(u32 at, int n)
{
	for (int i = 0; i < n; ++i) {
		u32 g = roe_gate(at + i), kind = g >> 16, v = g & 0xFFFF;

		if ((kind == 1 && g_zone.roe_quarters == 15 &&
		     !roe_is_done((int)v)) ||
		    (kind == 6 &&
		     g_zone.roe_gate[(v >> 8) & 7] != (v & 0xFF)) ||
		    (kind == 7 && g_zone.unity && g_zone.unity != v))
			return 0;
	}
	return 1;
}

static int roe_status(int id, const u8 *sub, const u8 *cat)
{
	const u8 *r = roe_record(id);
	int slot = roe_slot(id), done = roe_is_done(id);

	if (done && slot >= 0)
		return ROE_AGAIN;
	if (done)
		return ROE_DONE;
	if (slot >= 0)
		return ROE_SET;
	if (!roe_gates_pass(roe_word(r, 28), r[32]) ||
	    (sub && !roe_gates_pass(roe_word(sub, 8), sub[12])) ||
	    (cat && !roe_gates_pass(roe_word(cat, 8), cat[12])))
		return ROE_LOCKED;
	return ROE_NOT;
}

/* a sub-category's objectives done, of those not locked */
static void roe_count_sub(const u8 *sub, const u8 *cat, int *done, int *total)
{
	u16 first, n;

	memcpy(&first, sub + 4, 2);
	memcpy(&n, sub + 6, 2);
	for (u32 k = first; k < (u32)first + n && k < g_roe_nlisted; ++k) {
		int st = roe_status(roe_listed(k), sub, cat);

		*total += st != ROE_LOCKED;
		*done += st == ROE_DONE || st == ROE_AGAIN;
	}
}

static void roe_count_cat(int c, int *done, int *total)
{
	const u8 *cat = roe_cat(c);
	u16 first, n;

	memcpy(&first, cat + 4, 2);
	memcpy(&n, cat + 6, 2);
	for (int k = first; k < first + n && k < g_roe_nsubs; ++k)
		roe_count_sub(roe_sub(k), cat, done, total);
}

/* the objectives set, in the game's order */
static void roe_find_current(void)
{
	static const int head[] = { 63, 42 };

	g_roe_ncurrent = 0;
	for (int i = -2; i < 30; ++i) {
		int id =
			(int)(g_zone.roe_slot[i < 0 ? head[i + 2] : i] & 0xFFF);

		if (id)
			g_roe_current[g_roe_ncurrent++] = (u16)id;
	}
}

/* a set record whose count has reached its goal: its reward to claim */
static int roe_claimable(int id)
{
	int slot = roe_slot(id);
	u32 goal = roe_word(roe_record(id), 8);

	return slot >= 0 && goal && (g_zone.roe_slot[slot] >> 12) >= goal;
}

static void roe_name_row(int id, struct row *r)
{
	int slot = roe_slot(id), st = roe_status(id, NULL, NULL);
	u32 goal = roe_word(roe_record(id), 8);

	snprintf(r->left, sizeof(r->left), "%s",
		 roe_text(roe_word(roe_record(id), 0)));
	if (st == ROE_SET || st == ROE_AGAIN)
		snprintf(r->right, sizeof(r->right), "%lu/%lu",
			 (unsigned long)(g_zone.roe_slot[slot] >> 12),
			 (unsigned long)goal);
	else
		snprintf(r->right, sizeof(r->right), "%s", g_roe_said[st]);
	r->colour = st == ROE_SET || st == ROE_AGAIN ? CHR_NOW_COLOUR :
		    st == ROE_DONE		     ? UI_GREY :
		    st == ROE_LOCKED		     ? 0x707888FFu :
						       UI_WHITE;
}

static int roe_home_rows(void)
{
	return g_roe_ncats + 1 + g_roe_ncurrent;
}

static void roe_home_row(int k, struct row *r)
{
	int done = 0, total = 0;

	if (k < g_roe_ncats) {
		roe_count_cat(k, &done, &total);
		snprintf(r->left, sizeof(r->left), "%s",
			 roe_text(roe_word(roe_cat(k), 0)));
		r->crest = chr_crest(0, 32);
		snprintf(r->right, sizeof(r->right), "%d/%d  %d%%", done, total,
			 percent(done, total));
		r->bar = (u8)(1 + percent(done, total));
	} else if (k == g_roe_ncats) {
		snprintf(r->left, sizeof(r->left), "Current");
		snprintf(r->right, sizeof(r->right), "%d/30", g_roe_ncurrent);
		r->colour = UI_GREY;
	} else {
		roe_name_row(g_roe_current[k - g_roe_ncats - 1], r);
	}
}

static int roe_sub_rows(void)
{
	u16 n;

	memcpy(&n, roe_cat(g_roe_cat) + 6, 2);
	return n;
}

static void roe_sub_row(int k, struct row *r)
{
	u16 first;
	int done = 0, total = 0;
	const u8 *sub;

	memcpy(&first, roe_cat(g_roe_cat) + 4, 2);
	sub = roe_sub(first + k);
	roe_count_sub(sub, roe_cat(g_roe_cat), &done, &total);
	snprintf(r->left, sizeof(r->left), "%s", roe_text(roe_word(sub, 0)));
	snprintf(r->right, sizeof(r->right), "%d/%d", done, total);
	r->bar = (u8)(1 + percent(done, total));
}

static int roe_obj_rows(void)
{
	u16 n;

	memcpy(&n, roe_sub(g_roe_sub) + 6, 2);
	return n;
}

static int roe_obj_at(int k)
{
	u16 first;

	memcpy(&first, roe_sub(g_roe_sub) + 4, 2);
	return roe_listed(first + k);
}

static void roe_obj_row(int k, struct row *r)
{
	roe_name_row(roe_obj_at(k), r);
}

/* record id's page, in the guide's lines */
static void roe_guide(int id)
{
	const u8 *r = roe_record(id);
	int slot = roe_slot(id), st = roe_status(id, NULL, NULL);
	char line[512];

	g_roe_id = id;
	g_roe_shown = g_zone.roe_changes;
	g_chr_nlines = g_chr_top = g_chr_nlinks = g_chr_nmaps = 0;
	g_chr_used = 0;
	free(g_chr_buf);
	g_chr_size = 8192;
	g_chr_buf = malloc(g_chr_size);
	if (!g_chr_buf)
		return;
	snprintf(g_log_title, sizeof(g_log_title), "%s",
		 roe_text(roe_word(r, 0)));
	if (slot >= 0)
		snprintf(line, sizeof(line), "%s  %lu/%lu", g_roe_said[st],
			 (unsigned long)(g_zone.roe_slot[slot] >> 12),
			 (unsigned long)roe_word(r, 8));
	else
		snprintf(line, sizeof(line), "%s%sGoal %lu%s", g_roe_said[st],
			 *g_roe_said[st] ? "  " : "",
			 (unsigned long)roe_word(r, 8),
			 r[33] ? "  (repeatable)" : "");
	chr_add(line, 0, 0, 'g');
	chr_add(roe_text(roe_word(r, 4)), 0, 0, 't');
	snprintf(
		line, sizeof(line),
		"\x1blRewards: \x1bt%lu sparks, %lu EXP, %lu CP, %lu accolades",
		(unsigned long)roe_word(r, 12), (unsigned long)roe_word(r, 16),
		(unsigned long)roe_word(r, 20), (unsigned long)roe_word(r, 24));
	chr_add(line, 0, 10, 'l');
	if (r[34] != 0xFF) {
		const struct chr_area *a = chr_area(r[34], r[35]);
		u16 lid;

		memcpy(&lid, r + 36, 2);
		for (int i = 0; a && i < a->n; ++i)
			if (chr_entry(a, i)->id == lid) {
				g_chr_link[0].kind = r[34];
				g_chr_link[0].which = r[35];
				g_chr_link[0].id = lid;
				g_chr_nlinks = 1;
				snprintf(line, sizeof(line),
					 "\x1blPart of: \x1bq%s",
					 chr_text(chr_entry(a, i)->name));
				chr_add(line, 0, 10, 'l');
			}
	}
	chr_add(st == ROE_LOCKED ?
			"Not offered yet: another record or a choice opens it." :
		roe_claimable(id)	 ? "A: claim its reward" :
		slot >= 0		 ? "Y: take it off your objectives" :
		st == ROE_DONE && !r[33] ? "Done, and not to be done again." :
					   "A: set it as an objective",
		0, 0, 'd');
}

static int chr_page_rows(void);
static int chr_go(struct chr_to to);
static int chr_open_link(int k);
static void chr_open_map(int k);
static int zone_named(const char *name);

/* the name of the entry the guide's link k is to */
static const char *chr_link_name(int k)
{
	const struct chr_area *a =
		chr_area(g_chr_link[k].kind, g_chr_link[k].which);

	for (int e = 0; a && e < a->n; ++e)
		if (chr_entry(a, e)->id == g_chr_link[k].id)
			return chr_text(chr_entry(a, e)->name);
	return "";
}

/*
 * A tap on a guide's line: a quest's or mission's name (violet) opens its
 * guide, a zone's (green) its map, as the Links page would
 */
static int chr_guide_tap(int px, int py)
{
	int at = g_chr_top + (py - (LIST_Y + 6)) / CHR_LINE_H;
	const struct chr_line *l;
	const char *s;
	float x;
	char c, word[64];
	u32 i = 0;

	if (py < LIST_Y + 6 || at >= g_chr_nlines || g_roe_id >= 0)
		return 0;
	l = &g_chr_line[at];
	s = g_chr_buf + l->at;
	x = LIST_X + 10 + l->x;
	c = l->colour;
	while (i < l->len) {
		u32 start = i;
		int n = 0;
		float w = 0.0f;

		if (s[i] == ESC && i + 5 < l->len && s[i + 1] == 'I') {
			x += CHR_ICON_W;
			i += 6;
			continue;
		}
		if (s[i] == ESC && i + 1 < l->len) {
			c = s[i + 1];
			i += 2;
			continue;
		}
		for (; i < l->len && s[i] != ESC; ++i)
			if (n + 1 < (int)sizeof(word))
				word[n++] = s[i];
		word[n] = 0;
		w = ui_print_width(word);
		if (px >= x && px < x + w && (c == 'q' || c == 'z')) {
			char want[64], have[64];

			folded(word, want, sizeof(want));
			for (int k = 0; c == 'q' && k < g_chr_nlinks; ++k) {
				folded(chr_link_name(k), have, sizeof(have));
				if (!strcmp(want, have) ||
				    (want[0] && strstr(have, want) == have))
					return chr_open_link(k);
			}
			for (int k = 0; c == 'z' && k < g_chr_nmaps; ++k) {
				folded(g_chr_map[k].zone, have, sizeof(have));
				if (!strcmp(want, have)) {
					chr_open_map(k);
					return 1;
				}
			}
			return 0;
		}
		x += w;
		(void)start;
	}
	return 0;
}

static void page_chr_guide(void)
{
	float y = LIST_Y + 6, bar_h = PAGE_ROWS * ROW_H - 4;

	backdrop(g_log_title, "");
	ui_frame(LIST_X, LIST_Y, LIST_W, PAGE_ROWS * ROW_H + 8, 1.0f, 1);
	for (int i = g_chr_top; i < g_chr_nlines && i < g_chr_top + CHR_SEEN;
	     ++i, y += CHR_LINE_H)
		chr_draw_line(&g_chr_line[i], y);
	if (g_chr_nlines > CHR_SEEN) {
		float x = LIST_X + LIST_W - 11, top = LIST_Y + 6;

		ui_fill(x, top, x + 4, top + bar_h, 0x00000060u);
		ui_fill(x, top + bar_h * g_chr_top / g_chr_nlines, x + 4,
			top + bar_h * (g_chr_top + CHR_SEEN) / g_chr_nlines,
			UI_GOLD);
	}
	ui_print(12, 218,
		 g_roe_id >= 0 ? "A: set  Y: take off  B: back" :
		 g_chr_nlinks + g_chr_nmaps ?
				 "D-pad, L/R: scroll  Y: links  B: back" :
				 "D-pad: scroll  L/R: page  B: back",
		 UI_GREY);
	ui_show(1);
}

static void page_chr(void)
{
	char corner[64], title[64];
	int done = 0, total = 0;

	if (g_main == MAIN_CHR_GUIDE) {
		page_chr_guide();
		return;
	}
	if (g_main == MAIN_CHR_LINKS) {
		page_list(g_log_title, "Links", g_chr_nlinks + g_chr_nmaps,
			  g_main_at, g_main_top, chr_link_row, "None",
			  "A: open  B: back");
		return;
	}
	if (g_main == MAIN_CHR_HOME && g_chr_kind == CHR_KINDS) {
		roe_find_current();
		for (int k = 0; k < g_roe_ncats; ++k)
			roe_count_cat(k, &done, &total);
		snprintf(corner, sizeof(corner), "%d/%d  %d%%", done, total,
			 percent(done, total));
		page_list("Records", corner, roe_home_rows(), g_main_at,
			  g_main_top, roe_home_row, "",
			  "A: open  Y: Missions  B: back");
		return;
	}
	if (g_main == MAIN_ROE_SUBS || g_main == MAIN_ROE_OBJS) {
		const u8 *node = g_main == MAIN_ROE_SUBS ? roe_cat(g_roe_cat) :
							   roe_sub(g_roe_sub);

		snprintf(title, sizeof(title), "%s",
			 roe_text(roe_word(node, 0)));
		page_list(title, "", chr_page_rows(), g_main_at, g_main_top,
			  g_main == MAIN_ROE_SUBS ? roe_sub_row : roe_obj_row,
			  "None", "A: open  B: back");
		return;
	}
	if (g_main == MAIN_CHR_HOME) {
		for (int k = 0; k < chr_areas(g_chr_kind); ++k) {
			int d, now, t;

			chr_count(&g_zone, chr_area(g_chr_kind, k), &d, &now,
				  &t);
			done += d;
			total += t;
		}
		snprintf(corner, sizeof(corner), "%d/%d  %d%%", done, total,
			 percent(done, total));
		page_list(g_chr_kind == CHR_QUESTS ? "Quests" : "Missions",
			  corner, chr_home_rows(), g_main_at, g_main_top,
			  chr_home_row, "",
			  g_chr_kind == CHR_QUESTS ?
				  "A: open  Y: Records  B: back" :
				  "A: open  Y: Quests  B: back");
		return;
	}
	chr_count(&g_zone, chr_area(g_chr_kind, g_chr_area), &done, &(int){ 0 },
		  &total);
	snprintf(title, sizeof(title), "%s",
		 chr_text(chr_area(g_chr_kind, g_chr_area)->name));
	snprintf(corner, sizeof(corner), "%d%%  %s", percent(done, total),
		 g_chr_query[0] ? g_chr_query : g_chr_filter[g_chr_show]);
	page_list(title, corner, g_chr_nrows, g_main_at, g_main_top,
		  chr_area_row, "None", "A: guide  Y: show  SELECT: find");
	if (g_chr_searching) {
		ui_fill(6, 96, UI_W - 6, 214, 0x101828F0u);
		ui_print(12, 98, "Find:", UI_GOLD);
		ui_print(60, 98, kb_text(), UI_WHITE);
		kb_draw(8, 116, UI_W - 16, 96);
		ui_show(1);
	}
}

/*
 * The pinned entries' names on the top screen, at its top left (the
 * status icons are at its right). Their next steps are on the Main tab.
 */
#define PIN_X 2.0f
#define PIN_TEXT_W 236.0f

/* how much of s fits on one line w wide, broken at a space if it can */
static size_t small_break(const char *s, float w)
{
	char t[256];
	size_t n = strlen(s), fit = 0, space = 0;

	if (ui_small_width(s) <= w)
		return n;
	for (size_t k = 1; k <= n && k < sizeof(t); ++k) {
		snprintf(t, sizeof(t), "%.*s", (int)k, s);
		if (ui_small_width(t) > w)
			break;
		fit = k;
		if (s[k] == ' ')
			space = k;
	}
	return space ? space : fit;
}

/*
 * The Wayfinder (way.h): the first pin's step's place and the route to
 * it, made again when the step or our zone changes, and every
 * WAY_EVERY_MS as we move. The map draws its legs in our zone.
 */
#define WAY_EVERY_MS 2000
#define WAY_THERE 5.0f /* this near a found place, we are there */
#define EFFECT_MOUNTED 252
static void config_save(void);

static int riding(void)
{
	for (int i = 0; i < XI_EFFECTS; ++i)
		if (g_zone.effects[i] == EFFECT_MOUNTED)
			return 1;
	return 0;
}

static void way_update(const struct chr_area *a, const struct chr_entry *e,
		       const char *step)
{
	static u64 at;
	static u32 was_step;
	static u16 was_zone;
	static int was_mode = -1;
	u32 key = way_to_found() ?
			  0x80000000u | (u32)way_found() :
			  (u32)(uintptr_t)step ^ (u32)e->id << 16 ^ a->which;

	way_known_load(g_login.character);
	if (key == was_step && g_zone.zone == was_zone &&
	    way_mode() == was_mode && osGetTime() - at < WAY_EVERY_MS)
		return;
	was_step = key;
	was_zone = g_zone.zone;
	was_mode = way_mode();
	at = osGetTime();
	g_nway = 0;
	way_rider(g_zone.stats.level, riding());
	if (way_to_found()) {
		way_place_target(way_found(), &g_way_to);
		/* there: the pinned step is where we go again */
		if (g_way_to.zone == g_zone.zone &&
		    (g_way_to.found == WAY_ZONE ||
		     hypotf(g_way_to.x - g_me[0], g_way_to.z - g_me[2]) <
			     WAY_THERE)) {
			char line[96];

			snprintf(line, sizeof(line), "Arrived: %s.",
				 g_way_to.name);
			say_long(line);
			way_set_found(-1);
			g_tab_dirty = 1;
			config_save();
			return;
		}
		g_nway = way_route(g_zone.zone, g_me[0], g_me[2], &g_way_to,
				   g_zone.bag[0][0].count, g_way, WAY_LEGS);
	} else if (a && way_target(a->kind, a->which, e->id, step, &g_way_to)) {
		g_nway = way_route(g_zone.zone, g_me[0], g_me[2], &g_way_to,
				   g_zone.bag[0][0].count, g_way, WAY_LEGS);
	}
	/* the first leg on foot, along the ground (waygrid.h) */
	if (g_nway && g_way[0].how == WAY_WALK)
		waygrid_ask(g_zone.zone, g_me[0], g_me[2], g_way[0].to_x,
			    g_way[0].to_z);
}

/* the compass point from us to x, z: north is +z */
static const char *way_point(float x, float z)
{
	static const char *const point[8] = { "N", "NE", "E", "SE",
					      "S", "SW", "W", "NW" };
	float a = atan2f(x - g_me[0], z - g_me[2]) * 180.0f / (float)M_PI;

	return point[(int)floorf((a + 360.0f + 22.5f) / 45.0f) % 8];
}

/* where the Way line points (its next turn), for the compass; ok 1 */
static float g_way_head[2];
static int g_way_head_ok;

/* the first leg to take, as the pin says it: "" with no route */
static void way_line(char *out, size_t size)
{
	static float ground[WAYGRID_POINTS][2];
	const struct way_leg *l = &g_way[0],
			     *next = g_nway > 1 ? &g_way[1] : NULL;
	float asked[2], at[2] = { g_me[0], g_me[2] }, far = 0.0f;
	float head[2] = { l->to_x, l->to_z };
	int n = waygrid_path(ground, asked);
	char where[64];

	out[0] = 0;
	g_way_head_ok = 0;
	if (!g_nway)
		return;
	if (l->how == WAY_SPELL) {
		snprintf(out, size, "Way: cast %s, to %s",
			 name_in(&g_spell_names, (u16)l->to),
			 map_zone_name(l->to_zone));
		return;
	}
	if (l->how == WAY_MOUNT) {
		snprintf(out, size, "Way: call your mount");
		return;
	}
	if (l->how == WAY_RENT) {
		snprintf(out, size, "Way: rent a chocobo here, %lu gil",
			 (unsigned long)l->gil);
		return;
	}
	/*
	 * how far along the ground path when there is one for this leg, and
	 * the way to its next turn; else straight to the leg's end
	 */
	if (n < 2 || asked[0] != l->to_x || asked[1] != l->to_z)
		n = 0;
	for (int i = 1; i < n - 1; ++i) {
		far += hypotf(ground[i][0] - at[0], ground[i][1] - at[1]);
		at[0] = ground[i][0];
		at[1] = ground[i][1];
	}
	far += hypotf(l->to_x - at[0], l->to_z - at[1]);
	if (n > 2) {
		head[0] = ground[1][0];
		head[1] = ground[1][1];
	}
	if (next && next->how == WAY_LINE)
		snprintf(where, sizeof(where), "to %s",
			 map_zone_name(next->to_zone));
	else if (next && next->how == WAY_HOME_POINT)
		snprintf(where, sizeof(where), "crystal, to %s",
			 hp_name(next->to));
	else if (next && next->how == WAY_GUIDE)
		snprintf(where, sizeof(where), "guide, to %s",
			 map_zone_name(next->to_zone));
	else if (next && next->how == WAY_WAYPOINT)
		snprintf(where, sizeof(where), "waypoint, to %s",
			 map_zone_name(next->to_zone));
	else if (next && next->how == WAY_RIDE)
		snprintf(where, sizeof(where), "%s to %s",
			 next->to == 0xFFFF ? "ferry" : "airship",
			 map_zone_name(next->to_zone));
	else if (next && next->how == WAY_RENT)
		snprintf(where, sizeof(where), "chocobo stable, %lu gil",
			 (unsigned long)next->gil);
	else if (g_way_to.found == WAY_ZONE)
		snprintf(where, sizeof(where), "%s",
			 map_zone_name(g_way_to.zone));
	else
		snprintf(where, sizeof(where), "%s", g_way_to.name);
	snprintf(out, size, "%s: %s, %.0f' %s", l->riding ? "Ride" : "Way",
		 where, far, way_point(head[0], head[1]));
	g_way_head[0] = head[0];
	g_way_head[1] = head[1];
	g_way_head_ok = l->zone == g_zone.zone;
}

/*
 * The pins' next steps and the way to the first, on the Main tab under
 * its row of L3, Pin, Guide and R3 (show_tab_page). The top screen keeps
 * the pins' names. The way's distance changes as we walk, so the page is
 * made again for new lines at most every PIN_ROWS_EVERY_MS.
 */
#define PIN_ROWS 6
#define PIN_ROW_H 13
/* the lines' window, its frame's width and the text's room inside */
#define PIN_FRAME_X 8
#define PIN_FRAME_IN 6
#define PIN_ROWS_W (UI_W - 2 * (PIN_FRAME_X + PIN_FRAME_IN))
#define PIN_ROWS_EVERY_MS 250
#define PIN_CHARS 256
#define WAY_COLOUR_TEXT 0x88D8FFFFu
/* a row's colour that marks it the To: row: the found place's name */
#define PIN_TO_ROW 0u
static char g_pin_row[PIN_ROWS][PIN_CHARS];
/* where the To: row was drawn on the Main tab, -1 when it was not */
static float g_pin_to_y = -1.0f;

/* the To: row touched: its x clears the found place, else it switches */
static int pin_to_touch(int px, int py)
{
	if (g_pin_to_y < 0.0f || py < g_pin_to_y ||
	    py >= g_pin_to_y + PIN_ROW_H)
		return 0;
	if (px >= UI_W - PIN_FRAME_X - PIN_FRAME_IN - 20)
		way_set_found(-1);
	else
		way_toggle_found();
	g_tab_dirty = 1;
	config_save();
	return 1;
}
static u32 g_pin_colour[PIN_ROWS];
static int g_npin_rows;

static void pin_row(char rows[][PIN_CHARS], u32 *colour, int *n,
		    const char *text, u32 c)
{
	if (*n >= PIN_ROWS)
		return;
	snprintf(rows[*n], sizeof(rows[0]), "%s", text);
	colour[(*n)++] = c;
}

static void pin_rows_set(char rows[][PIN_CHARS], const u32 *colour, int n)
{
	static u64 at;
	int same = n == g_npin_rows;

	for (int r = 0; same && r < n; ++r)
		same = colour[r] == g_pin_colour[r] &&
		       !strcmp(rows[r], g_pin_row[r]);
	if (same || (n == g_npin_rows && osGetTime() - at < PIN_ROWS_EVERY_MS))
		return;
	at = osGetTime();
	memcpy(g_pin_row, rows, sizeof(g_pin_row[0]) * n);
	memcpy(g_pin_colour, colour, sizeof(g_pin_colour[0]) * n);
	g_npin_rows = n;
	g_tab_dirty = 1;
}

/* where the pins' names end at the top left, 4 with none */
static float g_pins_end = 4.0f;
