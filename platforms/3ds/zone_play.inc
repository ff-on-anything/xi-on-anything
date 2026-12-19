/*
 * Part of zone_main.c, which includes it:
 * the camera, loading, speech and the Survival Guide.
 */

/*
 * The camera behind our character, looking the way it faces. The
 * facing is (cos h, -sin h) in x, z, the camera's (sin yaw, cos yaw).
 */
static void camera_at(const float *at)
{
	float f[3];

	g_yaw = atan2f(cosf(g_me_yaw), -sinf(g_me_yaw));
	g_pitch = -0.3f;
	forward(f);
	for (int i = 0; i < 3; ++i)
		g_pos[i] = at[i] - g_follow * f[i];
	g_pos[1] += CHEST * g_up;
}

/* the camera to our character, once the server has said where it is */
static void to_self(void)
{
	u16 i = g_zone.self_index;
	float at[3];

	if (!g_zone.logged_in || i >= XI_ENTITIES)
		return;
	at[0] = g_zone.pos[0];
	at[1] = ground(g_zone.pos[0], g_zone.pos[1], g_zone.pos[2]);
	at[2] = g_zone.pos[2];
	camera_at(at);
}

/*
 * The connection lost (a sign-in that failed, or a server gone quiet):
 * why, and a box asking to sign in again (A), stay offline (B) or go
 * back to the sign-in menu (X). A sign-in again that fails tries again
 * every RETRY_MS, RETRIES times, as the server may still hold the last
 * session for a while.
 */
#define RETRY_MS 10000
#define RETRIES 6
static int g_lost;
static char g_lost_why[160];
static u64 g_retry_at; /* the next try by itself, 0 none */
static int g_retries;
static int g_signing; /* a sign-in asked for, made once the box says so */

static void lost(const char *why)
{
	g_lost = 1;
	snprintf(g_lost_why, sizeof(g_lost_why), "%.159s", why);
	log_line("disconnected: %s\n", why);
	log_counts(&g_zone);
}

/* the sockets and the zone's code, once; then a sign-in */
/* the profiles (session.h), and the one signed in with */
static struct net_profile g_profiles[NET_PROFILES];
static int g_nprofiles, g_profile;
/* the top screen's, for what is drawn outside the frame's loop */
static C3D_RenderTarget *g_top;

/* sockets and compress.dat, once: 0 when they will not start */
static int net_ready(void)
{
	static u32 *soc;
	static int ready;

	if (ready)
		return 1;
	if (R_FAILED(psInit())) {
		lost("no PS service");
		return 0;
	}
	soc = memalign(0x1000, 0x100000);
	if (!soc || R_FAILED(socInit(soc, 0x100000)) ||
	    !net_huffman(&g_huffman)) {
		lost("no network (sockets or compress.dat)");
		return 0;
	}
	ready = 1;
	return 1;
}

/* Unity chat as we want it, on unless turned off (the client's 0xB2) */
static int g_unity_chat = 1;

static int profile_sign_in(struct net_profile *p, int which, char *err,
			   size_t errn);

/* signs in again with the profile and character last used */
static int net_start(void)
{
	char err[300];

	if (!g_nprofiles)
		g_nprofiles = net_profiles(g_profiles, NET_PROFILES);
	printf("signing in...\n");
	if (!profile_sign_in(&g_profiles[g_profile], g_profile, err,
			     sizeof(err)) ||
	    !net_enter(&g_login, &g_zone, &g_huffman,
		       g_profiles[g_profile].character, err, sizeof(err))) {
		printf("network: %s\n", err);
		lost(err);
		return 0;
	}
	g_zone.unity_chat_on = (u8)g_unity_chat;
	printf("in the zone server's hands\n");
	return 1;
}

/*
 * The zone's pack, sdmc:/3ds/xinet/zones/z<zone>.xz3 (tools/zone3ds.py),
 * read when the server puts us in a zone. The pack the viewer started
 * with stays for the first zone when there is none for it. In the Mog
 * House, its room's pack, mh<room>.xz3 (tools/zonedump3ds.py), with the
 * town's collision, sky and flocks left as they are: the room is walked
 * on flat ground.
 */
/*
 * The zone lines (tools/lines3ds.py's lines.bin): walking into one asks
 * the server to go through it, once until we are out of them all
 */
struct zone_line {
	char name[4];
	float at[3], turn, half[3];
};

static u8 *g_lines_bin;
static const struct zone_line *g_zlines; /* this zone's */
static u32 g_nzlines;
static int g_in_line;
/*
 * The zone's sub-maps (lines3ds.py's submaps.bin, as lines.bin with the
 * number where a line's name is): the one we are in goes to the server
 * as it changes (0x0F2), as a transport boards those in its own
 */
static u8 *g_submaps_bin;
static const struct zone_line *g_submaps;
static u32 g_nsubmaps;
static int g_submap = -1;

/* a table of boxes by zone (lines.bin, submaps.bin), or NULL */
static u8 *load_boxes(const char *path, const char *magic)
{
	FILE *f = fopen(path, "rb");
	long size;
	u8 *bin;

	if (!f)
		return NULL;
	fseek(f, 0, SEEK_END);
	size = ftell(f);
	rewind(f);
	bin = size > 12 ? malloc(size) : NULL;
	if (bin &&
	    (fread(bin, 1, size, f) != (size_t)size || memcmp(bin, magic, 8))) {
		free(bin);
		bin = NULL;
	}
	fclose(f);
	return bin;
}

static void load_lines(void)
{
	g_lines_bin = load_boxes(DATA_FILE("zones/lines.bin"), "XL3L0001");
	g_submaps_bin = load_boxes(DATA_FILE("zones/submaps.bin"), "XS3B0001");
}

/* a zone's boxes in a table of them, and how many */
static const struct zone_line *boxes_for(const u8 *bin, u16 zone, u32 *count)
{
	u32 n, *index;

	*count = 0;
	if (!bin)
		return NULL;
	memcpy(&n, bin + 8, 4);
	index = (u32 *)(bin + 12);
	for (u32 i = 0; i < n; ++i)
		if (index[3 * i] == zone) {
			*count = index[3 * i + 2];
			return (const struct zone_line *)(index + 3 * n) +
			       index[3 * i + 1];
		}
	return NULL;
}

static void lines_for(u16 zone)
{
	g_zlines = boxes_for(g_lines_bin, zone, &g_nzlines);
	g_submaps = boxes_for(g_submaps_bin, zone, &g_nsubmaps);
	g_submap = -1;
}

/* whether we stand in a box */
static int in_box(const struct zone_line *l)
{
	float dx = g_me[0] - l->at[0], dz = g_me[2] - l->at[2];
	float c = cosf(l->turn), s = sinf(l->turn);

	return fabsf(dx * c - dz * s) <= l->half[0] &&
	       fabsf(g_me[1] - l->at[1]) <= l->half[1] &&
	       fabsf(dx * s + dz * c) <= l->half[2];
}

/* the sub-map we stand in, said to the server as it changes */
static void check_submap(void)
{
	int now = 0;
	u16 number;

	for (u32 i = 0; i < g_nsubmaps && !now; ++i)
		if (in_box(&g_submaps[i])) {
			memcpy(&number, g_submaps[i].name, 2);
			now = number;
		}
	if (now == g_submap)
		return;
	g_submap = now;
	xi_zone_submap(&g_zone, (u16)now);
	log_line("sub-map %d\n", now);
}

static void check_lines(void)
{
	int in = 0;

	for (u32 i = 0; i < g_nzlines && !in; ++i) {
		const struct zone_line *l = &g_zlines[i];

		in = in_box(l);
		if (in && !g_in_line) {
			xi_zone_line(&g_zone, l->name);
			log_line("zone line %.4s\n", l->name);
		}
	}
	g_in_line = in;
}

static void load_npc_names(u16 zone);

/* the pages' backdrop, behind them over the world */
#define BACKDROP 0x18203CFFu

/*
 * The zone's name over the top screen while its pack loads. Drawing it
 * waits for the GPU to finish the last frame, which draws the old pack
 * and the old zone's characters.
 */
static void loading_screen(u16 zone)
{
	const char *name = map_zone_name(zone);

	if (g_ui && g_top) {
		ui_screen(UI_TOP);
		ui_clear();
		ui_fill(0, 0, UI_TOP_W, UI_H, BACKDROP);
		if (name && strcmp(name, "?"))
			ui_print((UI_TOP_W - ui_print_width(name)) / 2, 100,
				 name, UI_GOLD);
		ui_print_small((UI_TOP_W - ui_small_width("Loading...")) / 2,
			       124, "Loading...", UI_GREY);
		ui_screen(UI_BOTTOM);
	}
	C3D_FrameBegin(C3D_FRAME_SYNCDRAW);
	if (g_ui && g_top) {
		C3D_RenderTargetClear(g_top, C3D_CLEAR_ALL, 0x000000FF, 0);
		ui_render_top(g_top);
	}
	C3D_FrameEnd(0);
}

/*
 * The Mog House room's door (tools/lines3ds.py's mhdoors.bin), an entity
 * of ours at MH_DOOR to target, as the server sends none: A on it opens
 * the door's page (door_open). A zone change clears it.
 */
#define MH_DOOR (XI_ENTITIES - 1)

static void mog_door(u16 room)
{
	FILE *f = fopen(DATA_FILE("zones/mhdoors.bin"), "rb");
	struct xi_entity *e = &g_zone.entity[MH_DOOR];
	u8 head[12], d[20];
	u32 n = 0;
	u16 at;

	if (!f)
		return;
	if (fread(head, sizeof(head), 1, f) == 1 &&
	    !memcmp(head, "XD3M0001", 8))
		memcpy(&n, head + 8, 4);
	while (n-- && fread(d, sizeof(d), 1, f) == 1) {
		memcpy(&at, d, 2);
		if (at != room)
			continue;
		memset(e, 0, sizeof(*e));
		e->seen = 1;
		e->kind = XI_OTHER;
		memcpy(e->pos, d + 4, sizeof(e->pos));
		memcpy(&e->yaw, d + 16, sizeof(e->yaw));
		snprintf(e->name, sizeof(e->name), "Back to Town");
		break;
	}
	fclose(f);
}

/* the number the next file opened gets: it grows with files held open */
static int next_file(void)
{
	FILE *f = fopen("sdmc:/3ds/xinet/profiles.txt", "rb");
	int n = f ? fileno(f) : -1;

	if (f)
		fclose(f);
	return n;
}

static void zone_pack(u16 zone, u16 room)
{
	char path[64];
	FILE *f;

	/* out of the Mog House, the town's pack still read */
	if (!room && !g_room_in && g_pack_zone == zone) {
		g_pack_room = 0;
		return;
	}
	/* the zone's own, also when we sign in inside its Mog House */
	if (zone != g_pack_zone) {
		lines_for(zone);
		load_npc_names(zone);
		log_line("zone %u: file %d next\n", zone, next_file());
		g_gmap_pick = -1;
		g_gmap_zone = -1;
		g_gmap_follow = 1;
		g_gmap_list = 0;
		log_line("zone %u: %s, %lu KB heap free\n", zone,
			 ev_zone(zone) ? "events" : "no events",
			 heap_free_kb());
	}
	g_pack_room = room;
	if (room) {
		data_path(path, sizeof(path), "zones/mh%u.xz3", room);
		f = fopen(path, "rb");
		if (f)
			fclose(f);
		else
			log_line("mog house room %u: no pack\n", room);
		/* no pack: the town's, read once, is not drawn */
		if (!f && !g_room_in && g_pack_zone == zone)
			return;
		if (f) {
			loading_screen(zone);
			gear_clear();
			furn_free();
			memset(g_player, 0, sizeof(g_player));
			memset(g_ridden, 0, sizeof(g_ridden));
			memset(g_rod, 0, sizeof(g_rod));
			g_room_in = load_pack(path) ? room : 0;
			log_line("mog house room %u: %s\n", room,
				 g_room_in ? "read" : "not read");
		}
		if (g_room_in) {
			read_near(g_zone.pos[0], g_zone.pos[2]);
			data_path(path, sizeof(path), "zones/mh%u.col", room);
			log_line("mog house room %u: %s\n", room,
				 col_file(path, g_up) ? "collision" :
							"no collision");
			mog_door(room);
			log_line("mog house room %u: exits %u, upstairs %u\n",
				 room, g_zone.mog_exit, g_zone.mog_upstairs);
			g_pack_zone = zone;
			return;
		}
		/* the town's pack is gone, or never read: read, not drawn */
	}
	g_room_in = 0;
	data_path(path, sizeof(path), "zones/z%u.xz3", zone);
	f = fopen(path, "rb");
	if (f)
		fclose(f);
	if (!f && g_pack_zone < 0) {
		g_pack_zone = zone;
		return;
	}
	g_pack_zone = zone;
	/*
	 * the GPU done with the last frame, which draws the old pack and the
	 * old zone's characters: theirs are made again as they come
	 */
	loading_screen(zone);
	gear_clear();
	furn_free();
	memset(g_player, 0, sizeof(g_player));
	memset(g_ridden, 0, sizeof(g_ridden));
	memset(g_rod, 0, sizeof(g_rod));
	if (load_pack(path)) {
		read_near(g_zone.pos[0], g_zone.pos[2]);
		log_line("zone %u: pack, %lu KB heap free\n", zone,
			 heap_free_kb());
		log_line("zone %u: %s, %lu KB heap free\n", zone,
			 col_zone(zone, g_up) ? "collision" : "no collision",
			 heap_free_kb());
		log_line("zone %u: %s, %lu KB heap free\n", zone,
			 sky_zone(zone) ? "sky" : "no sky", heap_free_kb());
		sky_images_zone(zone);
		if (load_flocks(zone))
			log_line("zone %u: %lu flocks\n", zone,
				 (unsigned long)g_nflocks);
		if (load_weather(zone))
			log_line("zone %u: %lu weather generators\n", zone,
				 (unsigned long)g_nwx_gens);
		log_line(
			"zone %u: %lu cells, %lu KB of %lu read near us, %lu KB linear, %lu KB heap free\n",
			zone, g_head->ncell, (unsigned long)(g_geo_bytes >> 10),
			(unsigned long)(g_head->geo_bytes >> 10),
			(unsigned long)(linearSpaceFree() / 1024),
			heap_free_kb());
	} else {
		log_line("zone %u: no pack (%s)\n", zone,
			 f ? "not read" : "not on the card");
	}
}

/*
 * Names by number: the items' (tools/items3ds.py's items.bin), the
 * spells' and the abilities' (tools/skills3ds.py's). Each one's number
 * and where its name starts, by number, then the names.
 */
struct names {
	u8 *bin;
	u32 n;
};

static struct names g_item_names, g_spell_names, g_ability_names;
static struct names g_key_item_names, g_zone_names;

/*
 * A table of names read on the card when one is asked for, as few are:
 * the heap keeps none of it, but the last FAR_CACHED found
 */
#define FAR_CACHED 4
#define FAR_LONGEST 384
struct far_names {
	FILE *f;
	u32 n, next;
	struct {
		u16 id;
		u8 used;
		char s[FAR_LONGEST];
	} cache[FAR_CACHED];
};

/* the log's names for one of an item and for more, and descriptions */
static struct far_names g_item_one, g_item_many, g_item_descs;
static struct names g_spell_descs, g_ability_descs, g_title_names;
/* merits' and their categories' names and descriptions (skills3ds.py) */
static struct names g_merit_names, g_jp_names;
/* the battle messages, their words and status effects (messages3ds.py) */
static struct names g_messages, g_sysmes, g_words, g_statuses;

static void load_names(struct names *t, const char *path)
{
	FILE *f = fopen(path, "rb");
	long size;

	if (!f)
		return;
	fseek(f, 0, SEEK_END);
	size = ftell(f);
	rewind(f);
	t->bin = size > 12 ? malloc(size) : NULL;
	if (t->bin && (fread(t->bin, 1, size, f) != (size_t)size ||
		       memcmp(t->bin, "XI3I0001", 8))) {
		free(t->bin);
		t->bin = NULL;
	}
	fclose(f);
	if (t->bin)
		memcpy(&t->n, t->bin + 8, 4);
	if (size >= BIG_READ)
		log_line("%s: %ld KB of heap\n", path, size >> 10);
}

static void open_far_names(struct far_names *t, const char *path)
{
	u8 head[12];

	t->f = fopen(path, "rb");
	if (t->f &&
	    (fread(head, 1, 12, t->f) != 12 || memcmp(head, "XI3I0001", 8))) {
		fclose(t->f);
		t->f = NULL;
	}
	if (t->f)
		memcpy(&t->n, head + 8, 4);
}

/* the index's entry k: its number and where its name starts */
static int far_entry(struct far_names *t, u32 k, u16 *number, u32 *at)
{
	u8 e[8];

	if (fseek(t->f, 12 + 8 * k, SEEK_SET) || fread(e, 1, 8, t->f) != 8)
		return 0;
	memcpy(number, e, 2);
	memcpy(at, e + 4, 4);
	return 1;
}

/* as name_in(), the name kept until FAR_CACHED more are asked for */
static const char *far_name(struct far_names *t, u16 id)
{
	u32 lo = 0, hi = t->n;
	char *s;

	for (int i = 0; i < FAR_CACHED; ++i)
		if (t->cache[i].used && t->cache[i].id == id)
			return t->cache[i].s;
	/* one not found is kept too, so it is not looked for each frame */
	strcpy(t->cache[t->next].s, "?");
	while (t->f && lo < hi) {
		u32 mid = (lo + hi) / 2, at;
		u16 number;
		size_t got;

		if (!far_entry(t, mid, &number, &at))
			break;
		if (number < id) {
			lo = mid + 1;
			continue;
		}
		if (number > id) {
			hi = mid;
			continue;
		}
		s = t->cache[t->next].s;
		if (fseek(t->f, 12 + 8 * t->n + at, SEEK_SET))
			break;
		got = fread(s, 1, FAR_LONGEST - 1, t->f);
		s[got] = 0;
		break;
	}
	t->cache[t->next].id = id;
	t->cache[t->next].used = 1;
	s = t->cache[t->next].s;
	t->next = (t->next + 1) % FAR_CACHED;
	return s;
}

static const char *name_in(const struct names *t, u16 id)
{
	u32 lo = 0, hi = t->n;

	while (t->bin && lo < hi) {
		u32 mid = (lo + hi) / 2, at;
		u16 number;

		memcpy(&number, t->bin + 12 + 8 * mid, 2);
		if (number == id) {
			memcpy(&at, t->bin + 12 + 8 * mid + 4, 4);
			return (const char *)t->bin + 12 + 8 * t->n + at;
		}
		if (number < id)
			lo = mid + 1;
		else
			hi = mid;
	}
	return "?";
}

/*
 * What each item is (tools/items3ds.py's equip.bin, by number): the
 * slots it fits (bit n slot n, 0 for an item that is not gear), races
 * (bit n race n, 0 any), level and jobs (bit n job n); in "XE3E0002"
 * every item, with its flags (Rare, Ex) and a weapon's skill after them
 */
static u8 *g_gear_bin;
static u32 g_ngear, g_gear_row;

static void load_gear(const char *path)
{
	FILE *f = fopen(path, "rb");
	long size;

	if (!f)
		return;
	fseek(f, 0, SEEK_END);
	size = ftell(f);
	rewind(f);
	g_gear_bin = size >= 12 ? malloc(size) : NULL;
	if (g_gear_bin && fread(g_gear_bin, 1, size, f) == (size_t)size)
		g_gear_row = !memcmp(g_gear_bin, "XE3E0002", 8) ? 16 :
			     !memcmp(g_gear_bin, "XE3E0001", 8) ? 12 :
								  0;
	if (g_gear_bin && !g_gear_row) {
		free(g_gear_bin);
		g_gear_bin = NULL;
	}
	fclose(f);
	if (g_gear_bin)
		memcpy(&g_ngear, g_gear_bin + 8, 4);
	if (g_gear_bin && 12 + (long)g_ngear * g_gear_row > size)
		g_ngear = 0;
}

static const u8 *gear_row(u16 id)
{
	u32 lo = 0, hi = g_ngear;

	while (g_gear_bin && lo < hi) {
		u32 mid = (lo + hi) / 2;
		const u8 *r = g_gear_bin + 12 + g_gear_row * mid;
		u16 number;

		memcpy(&number, r, 2);
		if (number == id)
			return r;
		if (number < id)
			lo = mid + 1;
		else
			hi = mid;
	}
	return NULL;
}

/* the slots an item fits, 0 for one that is not gear */
static u16 gear_slots(u16 id, u16 *races, u16 *level, u32 *jobs)
{
	const u8 *r = gear_row(id);
	u16 slots;

	if (!r)
		return 0;
	memcpy(&slots, r + 2, 2);
	memcpy(races, r + 4, 2);
	memcpy(level, r + 6, 2);
	memcpy(jobs, r + 8, 4);
	return slots;
}

/* an item's flags (0x8000 Rare, 0x4000 Ex) and a weapon's skill; 0 none */
static u16 item_flags(u16 id, u8 *skill)
{
	const u8 *r = g_gear_row == 16 ? gear_row(id) : NULL;
	u16 flags = 0;

	*skill = 0;
	if (r) {
		memcpy(&flags, r + 12, 2);
		*skill = r[14];
	}
	return flags;
}

/*
 * whether the item fits the equipment slot: the game lists what fits,
 * whatever our job, level or race, and the server refuses the rest
 */
static int fits_slot(u16 id, int slot)
{
	u16 races, level;
	u32 jobs;

	return gear_slots(id, &races, &level, &jobs) >> slot & 1;
}

/* whether we can wear the item in the equipment slot, as we are */
static int we_can_wear(u16 id, int slot)
{
	const struct xi_stats *s = &g_zone.stats;
	u8 race = g_zone.self_index < XI_ENTITIES ?
			  g_zone.entity[g_zone.self_index].race :
			  0;
	u16 races, level;
	u32 jobs;
	u16 slots = gear_slots(id, &races, &level, &jobs);

	return (slots >> slot & 1) && (jobs >> s->job & 1) &&
	       level <= s->level && (!races || (races >> race & 1));
}

static const char *map_zone_name(u16 zone)
{
	return name_in(&g_zone_names, zone);
}

const char *item_name(u16 id)
{
	return name_in(&g_item_names, id);
}

/*
 * What was done (0x028) and said (0x017), on the Main tab's rows 5 to 16: an
 * attack plays the actor's attack motion, a hit the target's
 */
#define DONE_LINES 12
#define LOG_ROW 5
static char g_done[DONE_LINES][41];
static u32 g_ndone, g_actions_seen;

/*
 * Each log's lines whole, for the pages that wrap them to their width
 * (ui.pak): the Main tab's log, then the Chat, Party and LS tabs'
 */
#define HIST 40
#define LOG_COLOUR 0xE8E8F0FFu
/*
 * The compact log's marks on a line (compact_line): an icon before it,
 * the line a later one with the same key takes the place of (a spell's
 * start, its end), and how many times the same line came in a row
 */
enum { LOG_NONE, LOG_ELEMENT, LOG_ITEM, LOG_STATUS, LOG_BADGE };
/* LOG_BADGE's: g_badge's letters and colours */
enum {
	BADGE_ATTACK = 1,
	BADGE_MISS,
	BADGE_CRIT,
	BADGE_JA,
	BADGE_WS,
	BADGE_KO,
	BADGE_XP,
	BADGE_SKILL,
	BADGE_RANGED,
};
struct log_mark {
	u8 icon;
	u16 id;
	u32 key;
};
static struct {
	char text[160];
	u32 colour;
	struct log_mark mark;
	u16 count;
} g_hist[4][HIST];
static u32 g_nhist[4];
static int g_tab_dirty; /* a tab's page to be made again */
static u32 g_bags_shown; /* the bag changes the Items page shows */
/* the next Main log line's mark, taken by hist_add */
static struct log_mark g_mark;
/* lines back a key's line is looked for, to take its place */
#define KEY_REACH 8

/*
 * an action's second result on: a line of its own, not the one its
 * first result took over (its "casting..." line)
 */
static int g_later_line;

static void hist_add(int which, const char *line, u32 colour)
{
	struct log_mark mark = which ? (struct log_mark){ 0 } : g_mark;
	u32 n = g_nhist[which], k;

	if (g_later_line)
		mark.key = 0;
	if (!which)
		memset(&g_mark, 0, sizeof(g_mark));
	g_tab_dirty = 1;
	for (u32 back = 0; mark.key && back < KEY_REACH && back < n; ++back) {
		k = (n - 1 - back) % HIST;
		if (g_hist[which][k].mark.key != mark.key)
			continue;
		snprintf(g_hist[which][k].text, sizeof(g_hist[which][k].text),
			 "%s", line);
		g_hist[which][k].colour = colour;
		g_hist[which][k].mark = mark;
		return;
	}
	k = (n - 1) % HIST;
	if (n && !strcmp(g_hist[which][k].text, line) &&
	    g_hist[which][k].mark.icon == mark.icon) {
		++g_hist[which][k].count;
		return;
	}
	k = g_nhist[which]++ % HIST;
	snprintf(g_hist[which][k].text, sizeof(g_hist[which][k].text), "%s",
		 line);
	g_hist[which][k].colour = colour;
	g_hist[which][k].mark = mark;
	g_hist[which][k].count = 1;
}
static u32 g_foe; /* the last we hit or were hit by */

/*
 * The zone's NPCs' names (tools/events3ds.py's <zone>.npc), for those
 * the server has not named yet: 32 bytes each, the name then the id
 */
#define NPC_RECORD 32
static u8 *g_npc_names;
static u32 g_nnpc_names;

static void load_npc_names(u16 zone)
{
	char path[64];
	FILE *f;
	long size;

	free(g_npc_names);
	g_npc_names = NULL;
	g_nnpc_names = 0;
	data_path(path, sizeof(path), "zones/%u.npc", zone);
	f = fopen(path, "rb");
	if (!f) {
		log_line("%s: not opened, error %d\n", path, errno);
		return;
	}
	fseek(f, 0, SEEK_END);
	size = ftell(f);
	fseek(f, 0, SEEK_SET);
	g_npc_names = size > 0 ? malloc(size) : NULL;
	if (g_npc_names && fread(g_npc_names, size, 1, f) == 1)
		g_nnpc_names = size / NPC_RECORD;
	fclose(f);
}

static const char *npc_name(u32 id)
{
	/* the list is in the order of the zone's indices, which ids end in */
	u32 at = id & 0xFFF;

	if (at < g_nnpc_names) {
		u8 *r = g_npc_names + at * NPC_RECORD;

		if ((r[28] | r[29] << 8 | r[30] << 16 | (u32)r[31] << 24) ==
		    id) {
			r[27] = 0;
			return (const char *)r;
		}
	}
	for (u32 k = 0; k < g_nnpc_names; ++k) {
		u8 *r = g_npc_names + k * NPC_RECORD;

		if ((r[28] | r[29] << 8 | r[30] << 16 | (u32)r[31] << 24) ==
		    id) {
			r[27] = 0;
			return (const char *)r;
		}
	}
	return NULL;
}

static const char *name_of(u32 id)
{
	const char *name;

	for (int i = 0; id == g_login.character && i < g_login.ncharacters; ++i)
		if (g_login.characters[i].id == id &&
		    g_login.characters[i].name[0])
			return g_login.characters[i].name;
	/*
	 * an NPC's or a monster's from the zone's list first, as the game
	 * names them (the server's have underscores: "Field_Manual")
	 */
	name = npc_name(id);
	if (name && name[0])
		return name;
	for (int i = 0; i < XI_ENTITIES; ++i) {
		const struct xi_entity *e = &g_zone.entity[i];

		if (e->seen && e->id == id && e->name[0])
			return e->name;
	}
	return "someone";
}

/* an entity's name: a player's from the server, else as name_of() */
static const char *shown_name(const struct xi_entity *e)
{
	const char *name = e->is_player ? e->name : npc_name(e->id);

	if (!name || !name[0])
		name = e->name;
	return name[0] ? name : "Target";
}

static void show_done(void)
{
	g_tab_dirty = 1;
	if (!console_shows(TAB_MAIN))
		return;
	on_tab(TAB_MAIN);
	for (u32 k = 0; k < DONE_LINES; ++k) {
		u32 n = g_ndone > DONE_LINES ? g_ndone - DONE_LINES + k : k;

		printf("\x1b[%lu;0H%s\x1b[K\n", LOG_ROW + k,
		       n < g_ndone ? g_done[n % DONE_LINES] : "");
	}
	on_tab(TAB_DEBUG);
}

static void say_done(const char *line)
{
	/* a line of the 40 columns the screen has */
	snprintf(g_done[g_ndone++ % DONE_LINES], sizeof(g_done[0]), "%.40s",
		 line);
	show_done();
}

/*
 * A line on the Main tab's log: on the console on as many lines of its
 * 40 columns as it takes, and whole for its page; not if its channel
 * (logchan.h) is hidden
 */
static void say_coloured(const char *line, u32 colour)
{
	size_t n = strlen(line);

	if (!logchan_shown(logchan_now()))
		return;
	hist_add(0, line, colour);
	for (size_t at = 0; at < n; at += 40)
		say_done(line + at);
}

static void say_long(const char *line)
{
	prog_chat(line);
	say_coloured(line, LOG_COLOUR);
}

/* monsters this near can be targeted */
#define TARGET_REACH 30.0f

static int targetable(int i)
{
	const struct xi_entity *e = &g_zone.entity[i];

	/* alive and shown, and not us: a monster, an NPC or another player */
	return e->seen && !e->hidden && i != g_zone.self_index &&
	       (e->is_player || e->kind != XI_NONE) && e->status != 2 &&
	       e->status != 3;
}

static int monster(int i)
{
	return i >= 0 && g_zone.entity[i].monster;
}

static float distance_to(int i)
{
	const float *p = g_zone.entity[i].pos;
	float dx = p[0] - g_me[0], dz = p[2] - g_me[2];

	return sqrtf(dx * dx + dz * dz);
}

/*
 * How far the nearest monster or NPC with a body is that has none drawn,
 * for the log: 0 when every one has
 */
static float nearest_unshown(void)
{
	float best = 0.0f;

	for (int i = 0; i < XI_ENTITIES; ++i) {
		const struct xi_entity *e = &g_zone.entity[i];
		float d;

		if (!e->seen || (e->kind != 2 && e->kind != 3) ||
		    !gear_model_shown(e->model) || gear_shown(e->id))
			continue;
		d = distance_to(i);
		if (!best || d < best)
			best = d;
	}
	return best;
}

/* 1 when entity i is within about 60 degrees of where the camera looks */
static int ahead(int i)
{
	const float *p = g_zone.entity[i].pos;
	float dx = p[0] - g_me[0], dz = p[2] - g_me[2];
	float d = sqrtf(dx * dx + dz * dz);

	return d < 1.0f || (dx * sinf(g_yaw) + dz * cosf(g_yaw)) > 0.5f * d;
}

/*
 * The next monster to target, by distance: dir 1 the nearest farther
 * than the target, -1 the farthest nearer, going round at either end.
 * The party is left out, as the D-pad's up and down reach it. With no
 * target, the nearest ahead of the camera comes first.
 */
static void step_target(int dir)
{
	float now = g_target >= 0 ? distance_to(g_target) : -1.0f;
	float best = 0.0f, end = 0.0f, front = 0.0f;
	int pick = -1, first = -1, seen = -1;

	for (int i = 0; i < XI_ENTITIES; ++i) {
		float d;

		if (i == g_target || !targetable(i) || in_party(i))
			continue;
		d = distance_to(i);
		if (d > TARGET_REACH)
			continue;
		if (g_target < 0 && ahead(i) && (seen < 0 || d < front)) {
			front = d;
			seen = i;
		}
		/* the end it starts again from: the nearest, or the farthest */
		if (first < 0 || (dir > 0 ? d < end : d > end)) {
			end = d;
			first = i;
		}
		if ((dir > 0 ? d >= now : d <= now) &&
		    (pick < 0 || (dir > 0 ? d < best : d > best))) {
			best = d;
			pick = i;
		}
	}
	if (g_target < 0 || pick < 0)
		pick = seen >= 0 ? seen : first;
	if (pick >= 0)
		g_target = pick;
}

/*
 * Us and our party (0x0DD, trusts too) in turn, as the D-pad's up and
 * down go through them: dir 1 down the list, -1 up it
 */
static void step_party(int dir)
{
	int list[XI_MEMBERS + 1], n = 0, at = -1;

	if (g_zone.self_index < XI_ENTITIES)
		list[n++] = g_zone.self_index;
	for (int i = 0; i < g_zone.nmembers; ++i) {
		const struct xi_member *p = &g_zone.member[i];

		if (p->id != g_login.character && p->index < XI_ENTITIES &&
		    p->zone == g_zone.zone && g_zone.entity[p->index].seen &&
		    g_zone.entity[p->index].id == p->id)
			list[n++] = p->index;
	}
	if (!n)
		return;
	for (int k = 0; k < n; ++k)
		if (list[k] == g_target)
			at = k;
	at = at < 0 ? 0 : (at + dir + n) % n;
	g_target = list[at];
}

static int we_are_dead(void)
{
	return g_zone.status == 2 || g_zone.status == 3;
}

/*
 * A ranged attack (0x01A 0x10) on monster i: the server answers with the
 * shot's start (category 12) and its result (2)
 */
static void shoot(int i)
{
	if (i < 0 || i >= XI_ENTITIES || !monster(i)) {
		say_long("Ranged attack: no monster targeted.");
		return;
	}
	xi_zone_act(&g_zone, g_zone.entity[i].id, (u16)i, XI_RANGED);
	log_line("ranged attack on %d\n", i);
}

/* the target attacked (0x01A), or let go of */
static void fight(int on)
{
	if (on && g_target < 0)
		step_target(1);
	if (on && g_target >= 0)
		xi_zone_act(&g_zone, g_zone.entity[g_target].id, (u16)g_target,
			    XI_ATTACK);
	else if (!on)
		xi_zone_act(&g_zone, g_login.character, g_zone.self_index,
			    XI_DISENGAGE);
	g_engaged = on && g_target >= 0;
	g_fought = g_engaged ? g_zone.entity[g_target].id : 0;
	log_line("%s %d\n", g_engaged ? "attack" : "disengage", g_target);
}

static void show_menu(void);

/*
 * A list's cursor moved by the D-pad, from the last row to the first
 * and back, or a page by L and R, with its top row kept so that the
 * cursor shows
 */
void list_move(u32 down, int n, int rows, int *at, int *top)
{
	if (n <= 0) {
		*at = *top = 0;
		return;
	}
	if (down & KEY_DUP)
		*at = *at > 0 ? *at - 1 : n - 1;
	if (down & KEY_DDOWN)
		*at = *at + 1 < n ? *at + 1 : 0;
	/* L and R a page up and down, stopping at the ends */
	if (down & KEY_L)
		*at = *at > rows ? *at - rows : 0;
	if (down & KEY_R)
		*at = *at + rows < n ? *at + rows : n - 1;
	if (*at >= n)
		*at = n - 1;
	if (*at < *top)
		*top = *at;
	if (*at >= *top + rows)
		*top = *at - rows + 1;
}

/*
 * A list on the bottom screen in the game's art (ui.c), with ui.pak: a
 * title and a word in its corner, a window of PAGE_ROWS rows with the
 * cursor's lit and the hand on it, a bar where more rows are than show,
 * and a line of what the buttons do. Each row is a left and a right text.
 */
#define ROW_H 22
#define LIST_X 8
#define LIST_Y 30
#define LIST_W 304
/* a failure or a warning, in lists and messages */
#define BAD_COLOUR 0xFF6E5AFFu
#define TEXT_X (LIST_X + 30)
#define LIT 0xFFD87038u
static int g_ui;

/*
 * Items' icons (tools/items3ds.py's item_icons.bin): its index of item
 * numbers is read at the start, an icon as its row shows. Those shown
 * are kept in one texture of ICON_CELLS cells, the least lately shown
 * giving its cell to the next. An icon is stored as the PICA200 tiles
 * its own texture would have (2 by 2 of 8 by 8), copied whole into the
 * cell's.
 */
#define ICON_PX 16
#define ICON_TEX 128
#define ICON_CELLS ((ICON_TEX / ICON_PX) * (ICON_TEX / ICON_PX))
#define ICON_BYTES (ICON_PX * ICON_PX * 2)
static C3D_Tex g_icon_tex;
static FILE *g_icon_file;
static u16 *g_icon_index;
static u32 g_nicons, g_icon_tick;
static u16 g_icon_item[ICON_CELLS];
static u32 g_icon_used[ICON_CELLS];

static void load_item_icons(const char *path)
{
	u8 head[16];
	u32 n, px;

	g_icon_file = fopen(path, "rb");
	if (!g_icon_file || fread(head, 1, 16, g_icon_file) != 16 ||
	    memcmp(head, "XI3C0001", 8))
		goto fail;
	memcpy(&n, head + 8, 4);
	memcpy(&px, head + 12, 4);
	g_icon_index = malloc(4 * (size_t)n);
	/* read again for another data set, the texture stays */
	if (px != ICON_PX || !g_icon_index ||
	    fread(g_icon_index, 4, n, g_icon_file) != n ||
	    (!g_icon_tex.data &&
	     !C3D_TexInit(&g_icon_tex, ICON_TEX, ICON_TEX, GPU_RGBA4)))
		goto fail;
	memset(g_icon_tex.data, 0, g_icon_tex.size);
	C3D_TexFlush(&g_icon_tex);
	C3D_TexSetFilter(&g_icon_tex, GPU_LINEAR, GPU_LINEAR);
	ui_texture("icons", &g_icon_tex, ICON_TEX, ICON_TEX);
	g_nicons = n;
	return;
fail:
	free(g_icon_index);
	g_icon_index = NULL;
	if (g_icon_file)
		fclose(g_icon_file);
	g_icon_file = NULL;
}

/* where item's icon is in the file's icons, or -1 (index: 2 words each) */
static int icon_place(u16 item)
{
	u32 lo = 0, hi = g_nicons;

	while (lo < hi) {
		u32 mid = (lo + hi) / 2;
		u16 number = g_icon_index[2 * mid];

		if (number == item)
			return (int)mid;
		if (number < item)
			lo = mid + 1;
		else
			hi = mid;
	}
	return -1;
}

/* item's icon's cell, read into the texture if it is not there; or -1 */
static int icon_cell(u16 item)
{
	u8 icon[ICON_BYTES];
	int cell = 0, at;
	u32 cols = ICON_TEX / ICON_PX, x, ytop;

	if (!g_nicons || !item)
		return -1;
	for (int c = 0; c < ICON_CELLS; ++c) {
		if (g_icon_item[c] == item) {
			g_icon_used[c] = ++g_icon_tick;
			return c;
		}
		if (g_icon_used[c] < g_icon_used[cell])
			cell = c;
	}
	at = icon_place(item);
	if (at < 0 ||
	    fseek(g_icon_file, 16 + 4 * (long)g_nicons + (long)at * ICON_BYTES,
		  SEEK_SET) ||
	    fread(icon, 1, ICON_BYTES, g_icon_file) != ICON_BYTES)
		return -1;
	/* its four tiles into the cell's: rows of tiles count from below */
	x = (u32)cell % cols * ICON_PX;
	ytop = (u32)cell / cols * ICON_PX;
	for (u32 ty = 0; ty < ICON_PX / 8; ++ty)
		for (u32 tx = 0; tx < ICON_PX / 8; ++tx) {
			u32 row = ty + (ICON_TEX - ytop - ICON_PX) / 8;
			u32 col = tx + x / 8;

			memcpy((u8 *)g_icon_tex.data +
				       (row * (ICON_TEX / 8) + col) * 128,
			       icon + (ty * (ICON_PX / 8) + tx) * 128, 128);
		}
	C3D_TexFlush(&g_icon_tex);
	g_icon_item[cell] = item;
	g_icon_used[cell] = ++g_icon_tick;
	return cell;
}

static void job_icon(int job, float x, float y, float size);

/* item's icon, ICON_PX square, its top left at x, y */
static void item_icon(u16 item, float x, float y)
{
	int cell = icon_cell(item);
	float u, v;

	if (cell < 0)
		return;
	u = (float)(cell % (ICON_TEX / ICON_PX) * ICON_PX);
	v = (float)(cell / (ICON_TEX / ICON_PX) * ICON_PX);
	ui_image(x, y, x + ICON_PX, y + ICON_PX, "icons", u, v, u + ICON_PX,
		 v + ICON_PX);
}

/*
 * Jobs' icons (tools/macros3ds.py's jobicons.bin): one texture, a grid
 * of cells, cell n job n's and cell 0 the game's own
 */
static C3D_Tex g_job_tex;
static u32 g_job_cell, g_job_cols, g_job_cells;

static void load_job_icons(const char *path)
{
	size_t size = 0;
	u8 *f = read_all(path, &size, 0);
	u32 h[3];

	if (!f || size < 20 || memcmp(f, "XJ3I0001", 8))
		goto done;
	memcpy(h, f + 8, sizeof(h));
	if (!h[2] || 20 + (size_t)h[0] * h[1] * 2 > size ||
	    !C3D_TexInit(&g_job_tex, h[0], h[1], GPU_RGBA4))
		goto done;
	memcpy(g_job_tex.data, f + 20, (size_t)h[0] * h[1] * 2);
	C3D_TexFlush(&g_job_tex);
	/* pixel art: kept sharp */
	C3D_TexSetFilter(&g_job_tex, GPU_NEAREST, GPU_NEAREST);
	ui_texture("jobs", &g_job_tex, h[0], h[1]);
	g_job_cell = h[2];
	g_job_cols = h[0] / h[2];
	g_job_cells = g_job_cols * (h[1] / h[2]);
done:
	free(f);
}

static void job_icon(int job, float x, float y, float size)
{
	float u, v;

	if (!g_job_cell || job < 0 || (u32)job >= g_job_cells)
		return;
	u = (float)((u32)job % g_job_cols * g_job_cell);
	v = (float)((u32)job / g_job_cols * g_job_cell);
	ui_image(x, y, x + size, y + size, "jobs", u, v, u + g_job_cell,
		 v + g_job_cell);
}

/*
 * The sign-in pages take PlayOnline's look, as the PC's do before the
 * game starts: a deep blue, a lighter title bar, thin light frames, a
 * blue bar on the lit row and the keys on a bar of their own. Drawn with
 * our own fills: no PlayOnline file is read.
 */
static int g_pol;
#define POL_DEEP 0x0A1430FFu
#define POL_LOW 0x1C3468FFu
#define POL_BAR_TOP 0x5A82C8FFu
#define POL_BAR_LOW 0x24448CFFu
#define POL_LINE 0x8CB4ECFFu
#define POL_LIT 0x2C62C4FFu
#define POL_PALE 0xC8DCF8FFu
#define POL_BAR_H 26
#define POL_KEYS_Y 215

/* from top to bottom in bands, one colour to the other */
static void pol_gradient(float x0, float y0, float x1, float y1, u32 top,
			 u32 bottom)
{
	for (float y = y0; y < y1; y += 4) {
		float t = (y - y0) / (y1 - y0);
		u32 c = 0xFF;

		for (int shift = 8; shift < 32; shift += 8) {
			float a = (float)(top >> shift & 0xFF);
			float b = (float)(bottom >> shift & 0xFF);

			c |= (u32)(a + (b - a) * t) << shift;
		}
		ui_fill(x0, y, x1, fminf(y + 4, y1), c);
	}
}

static void pol_frame(float x, float y, float w, float h)
{
	ui_fill(x, y, x + w, y + 1, POL_LINE);
	ui_fill(x, y + h - 1, x + w, y + h, POL_LINE);
	ui_fill(x, y, x + 1, y + h, POL_LINE);
	ui_fill(x + w - 1, y, x + w, y + h, POL_LINE);
}

/* the game's windows are mostly clear over the world: a backdrop here */
static void backdrop(const char *title, const char *corner)
{
	ui_screen(UI_BOTTOM);
	ui_clear();
	if (g_pol) {
		pol_gradient(0, 0, UI_W, UI_H, POL_DEEP, POL_LOW);
		pol_gradient(0, 0, UI_W, POL_BAR_H, POL_BAR_TOP, POL_BAR_LOW);
		ui_fill(0, POL_BAR_H, UI_W, POL_BAR_H + 1, POL_LINE);
		ui_fill(0, POL_KEYS_Y, UI_W, UI_H, 0x060C20FFu);
		ui_fill(0, POL_KEYS_Y, UI_W, POL_KEYS_Y + 1, POL_LINE);
		ui_print(12, 4, title, UI_WHITE);
		if (corner && corner[0])
			ui_print(UI_W - 12 - ui_print_width(corner), 4, corner,
				 POL_PALE);
		return;
	}
	ui_fill(0, 0, UI_W, UI_H, BACKDROP);
	ui_frame(0, 0, UI_W, UI_H, 1.0f, 0);
	ui_print(12, 8, title, UI_GOLD);
	if (corner && corner[0])
		ui_print(UI_W - 12 - ui_print_width(corner), 8, corner,
			 UI_WHITE);
}

/* s, cut short with ".." to fit w pixels */
/* s cut, with "..", to w pixels in the small letters */
static void fit_small(char *s, size_t size, float w)
{
	char t[64] = "..";
	size_t n = strlen(s);

	if (ui_small_width(s) <= w)
		return;
	while (n-- > 0) {
		snprintf(t, sizeof(t), "%.*s..", (int)n, s);
		if (ui_small_width(t) <= w)
			break;
	}
	snprintf(s, size, "%s", t);
}

static void fit(char *s, size_t size, float w)
{
	size_t n = strlen(s);

	if (ui_print_width(s) <= w)
		return;
	while (n > 0) {
		s[--n] = 0;
		if (n + 3 > size)
			continue;
		memcpy(s + n, "..", 3);
		if (ui_print_width(s) <= w)
			return;
		s[n] = 0;
	}
}

void page_list(const char *title, const char *corner, int n, int at, int top,
	       row_of row, const char *empty, const char *keys)
{
	float bar_h = PAGE_ROWS * ROW_H - 4;

	backdrop(title, corner);
	if (g_pol) {
		ui_fill(LIST_X, LIST_Y, LIST_X + LIST_W,
			LIST_Y + PAGE_ROWS * ROW_H + 8, 0x00000040u);
		pol_frame(LIST_X, LIST_Y, LIST_W, PAGE_ROWS * ROW_H + 8);
	} else {
		ui_frame(LIST_X, LIST_Y, LIST_W, PAGE_ROWS * ROW_H + 8, 1.0f,
			 1);
	}
	if (!n)
		ui_print(TEXT_X, LIST_Y + 7, empty, UI_GREY);
	for (int r = 0; r < PAGE_ROWS && top + r < n; ++r) {
		int k = top + r;
		float y = LIST_Y + 4 + r * ROW_H, rw, text_x;
		struct row w = { "", "", UI_WHITE, 0 };
		u32 c;

		row(k, &w);
		c = k != at ? w.colour : g_pol ? UI_WHITE : UI_GOLD;
		fit(w.right, sizeof(w.right), LIST_W / 2);
		rw = ui_print_width(w.right);
		text_x = w.icon || w.crest || w.image || w.tag[0] || w.job ?
				 TEXT_X + ICON_PX + 4 :
				 TEXT_X;
		fit(w.left, sizeof(w.left), LIST_X + LIST_W - 24 - rw - text_x);
		if (k == at && g_pol) {
			ui_fill(LIST_X + 4, y, LIST_X + LIST_W - 14, y + ROW_H,
				POL_LIT);
			ui_fill(LIST_X + 4, y, LIST_X + LIST_W - 14, y + 1,
				POL_LINE);
		} else if (k == at) {
			ui_fill(LIST_X + 4, y, LIST_X + LIST_W - 14, y + ROW_H,
				LIT);
		}
		if (w.icon)
			item_icon(w.icon, TEXT_X, y + (ROW_H - ICON_PX) / 2);
		if (w.job)
			job_icon(w.job - 1, TEXT_X, y + (ROW_H - ICON_PX) / 2,
				 ICON_PX);
		if (w.image)
			ui_image(TEXT_X, y + (ROW_H - ICON_PX) / 2,
				 TEXT_X + ICON_PX, y + (ROW_H + ICON_PX) / 2,
				 w.image, 0, 0, 16, 16);
		if (w.tag[0]) {
			float ty = y + (ROW_H - ICON_PX) / 2;

			ui_fill(TEXT_X, ty, TEXT_X + ICON_PX, ty + ICON_PX,
				w.tag_colour);
			ui_print_small(
				TEXT_X + (ICON_PX - ui_small_width(w.tag)) / 2,
				ty + 1, w.tag, UI_WHITE);
		}
		if (w.crest) {
			float u = (w.crest - 1) % 8 * 32.0f;
			float v = (w.crest - 1) / 8 * 32.0f;

			ui_image(TEXT_X - 2, y + 1, TEXT_X + ICON_PX + 2,
				 y + 21, "crests", u, v, u + 32, v + 32);
		}
		ui_print(text_x, y + 3, w.left, c);
		ui_print(LIST_X + LIST_W - 18 - rw, y + 3, w.right, c);
		if (w.bar) {
			float x0 = text_x, x1 = LIST_X + LIST_W - 18;

			ui_fill(x0, y + ROW_H - 3, x1, y + ROW_H - 1,
				0x00000080u);
			ui_fill(x0, y + ROW_H - 3,
				x0 + (x1 - x0) * (w.bar - 1) / 100.0f,
				y + ROW_H - 1, 0x60C0E8FFu);
		}
		if (k == at)
			ui_hand(TEXT_X - 4, y, ROW_H);
	}
	if (n > PAGE_ROWS) {
		float x = LIST_X + LIST_W - 11, y = LIST_Y + 6;

		ui_fill(x, y, x + 4, y + bar_h, 0x00000060u);
		ui_fill(x, y + bar_h * top / n, x + 4,
			y + bar_h * (top + PAGE_ROWS) / n,
			g_pol ? POL_LINE : UI_GOLD);
	}
	ui_print(12, 218, keys_named(keys), g_pol ? POL_PALE : UI_GREY);
	ui_show(1);
}

/* the row of page_list's under a touch, or -1 */
static int page_row_at(int px, int py, int n, int top)
{
	int r = (py - (LIST_Y + 4)) / ROW_H;

	if (px < LIST_X || px >= LIST_X + LIST_W || py < LIST_Y + 4 ||
	    r >= PAGE_ROWS || top + r >= n)
		return -1;
	return top + r;
}

/*
 * A home point crystal's menu (HP_EVENT), on rows 21 to 28: setting our
 * home point, or going to another we have been to. Its numbers: 1 when
 * travel is on, then four words of bits, the home points we have been
 * to, then our gil, and last the crystal's own index (bits 0-15) and
 * 0x20000 when we hold Rhapsody in White.
 */
#define HP_ROWS 6
static int g_hp_page; /* 0 shut, 1 its first page, 2 where to go */
/*
 * a shop's page: 0 shut, SHOP_BUY or SHOP_SELL, or SHOP_MENUS for one of
 * menus.c's
 */
static int g_shop;
#define SHOP_BUY 1
#define SHOP_SELL 2
#define SHOP_MENUS 3
/* 1 while the shop is a guild's (0x086), whose lists are its own */
static int g_guild;
/* our bags' page: 0 shut, else 1 and the bag shown in g_bag */
static int g_bags;
/* the Moogle's or the door's page (MOG_TOP...): 0 shut */
static int g_mog;
static int g_hp_at, g_hp_top, g_hp_n;
static u8 g_hp_list[128];
static u32 g_events_seen;
/* an event's choices on the bottom screen (event.c), and its cursor */
static int g_ev_page, g_ev_at, g_ev_top;

static const char *const g_hp_first[] = { "Set as home point", "Travel",
					  "Leave" };

/*
 * A survival guide's page (SG_EVENT) shares the home point's: its travel
 * list only, by gil or by tabs
 */
static int g_sg;
/* its view, SELECT going on to the next: all, favourites, by region */
enum { SG_ALL, SG_FAVORITES, SG_REGIONS, SG_VIEWS };
static int g_sg_view;
/* the list's row whose fare is being chosen, or -1; the fare lit */
static int g_sg_pay = -1, g_sg_pay_at;

static u32 sg_gil(void)
{
	u32 p = (u32)g_zone.event.num[1];

	return p & 0x0400 ? 0 : p & 0x2000 ? 200 : 1000;
}

static u32 sg_tabs(void)
{
	u32 p = (u32)g_zone.event.num[1];

	return p & 0x0400 ? 0 : p & 0x2000 ? 10 : 50;
}

/* the fares to choose between: in gil, or in tabs */
static void sg_pay_row(int k, struct row *r)
{
	u32 tabs = (u32)g_zone.event.num[1] >> 16;
	int short_of = k ? tabs < sg_tabs() :
			   (u32)g_zone.event.num[2] < sg_gil();

	snprintf(r->left, sizeof(r->left), "%s",
		 k ? "Pay in tabs" : "Pay in gil");
	snprintf(r->right, sizeof(r->right), "%lu %s",
		 (unsigned long)(k ? sg_tabs() : sg_gil()), k ? "tabs" : "gil");
	if (short_of)
		r->colour = 0x9090A0FFu;
}

static void hp_row(int k, struct row *r)
{
	const struct xi_event *ev = &g_zone.event;
	int from = ev->num[7] & 0xffff, rhapsody = !!(ev->num[7] & 0x20000);

	if (g_sg) {
		const char *name = map_zone_name((u16)sg_zone(g_hp_list[k]));

		snprintf(r->left, sizeof(r->left), "%s%s",
			 sg_favorite(g_hp_list[k]) ? "* " : "",
			 name ? name : "?");
		if (g_sg_view == SG_REGIONS)
			snprintf(r->right, sizeof(r->right), "%s",
				 sg_region_name(sg_region(g_hp_list[k])));
		else
			snprintf(r->right, sizeof(r->right), "%lu gil",
				 (unsigned long)sg_gil());
		return;
	}
	if (g_hp_page == 1) {
		snprintf(r->left, sizeof(r->left), "%s", g_hp_first[k]);
		return;
	}
	snprintf(r->left, sizeof(r->left), "%s", hp_name(g_hp_list[k]));
	snprintf(r->right, sizeof(r->right), "%u gil",
		 hp_cost(from, g_hp_list[k], rhapsody));
}

/* a page of ours closed: the tab's text back, if no other page shows */
static void page_closed(void)
{
	if (g_ui && !g_main && !g_menu && !g_hp_page && !g_ev_page && !g_shop &&
	    !g_bags && !g_mog)
		set_tab(g_tab);
}

static void show_hp(void)
{
	const struct xi_event *ev = &g_zone.event;
	const char *const *first = g_hp_first;
	int from = ev->num[7] & 0xffff, rhapsody = !!(ev->num[7] & 0x20000);
	char gil[24];

	if (g_ui && g_hp_page && g_sg) {
		static const char *const view[] = { "Survival Guide",
						    "Favorite Guides",
						    "Guides by Region" };
		char help[64];

		snprintf(gil, sizeof(gil), "%ld gil, %lu tabs",
			 (long)ev->num[2],
			 (unsigned long)((u32)ev->num[1] >> 16));
		if (g_sg_pay >= 0) {
			const char *name = map_zone_name(
				(u16)sg_zone(g_hp_list[g_sg_pay]));

			page_list(name ? name : "?", gil, 2, g_sg_pay_at, 0,
				  sg_pay_row, "", "A: go  B: back");
			return;
		}
		snprintf(help, sizeof(help),
			 "A: go  Y: %lu tabs  X: fav  SEL: view",
			 (unsigned long)sg_tabs());
		page_list(view[g_sg_view], gil, g_hp_n, g_hp_at, g_hp_top,
			  hp_row,
			  g_sg_view == SG_FAVORITES ? "X marks a favorite." :
						      "No other guides yet.",
			  help);
		return;
	}
	if (g_ui && g_hp_page) {
		snprintf(gil, sizeof(gil), "%ld gil", (long)ev->num[5]);
		page_list(g_hp_page == 1 ? "Home Point" : "Travel",
			  g_hp_page == 2 ? gil : "",
			  g_hp_page == 1 ? 3 : g_hp_n, g_hp_at, g_hp_top,
			  hp_row, "Nowhere else yet.",
			  g_hp_page == 1 ? "A: choose  B: leave" :
					   "A: go  B: back");
		return;
	}
	if (g_ui) {
		page_closed();
		return;
	}
	if (g_hp_page && g_tab != TAB_MAIN)
		set_tab(TAB_MAIN);

	on_tab(TAB_MAIN);
	printf("\x1b[20;0H");
	for (int r = 0; r < HP_ROWS + 2; ++r) {
		int k = g_hp_top + r;

		if (g_sg) {
			const char *name = k < g_hp_n ?
						   map_zone_name((u16)sg_zone(
							   g_hp_list[k])) :
						   NULL;

			if (r < HP_ROWS && k < g_hp_n)
				printf("%c %.26s", k == g_hp_at ? '>' : ' ',
				       name ? name : "?");
		} else if (g_hp_page == 1 && r < 3)
			printf("%c %s", r == g_hp_at ? '>' : ' ', first[r]);
		else if (g_hp_page == 2 && r < HP_ROWS && k < g_hp_n)
			printf("%c %.26s %u", k == g_hp_at ? '>' : ' ',
			       hp_name(g_hp_list[k]),
			       hp_cost(from, g_hp_list[k], rhapsody));
		else if (g_hp_page == 2 && r == HP_ROWS)
			printf("%ld gil. A: go, B: back", (long)ev->num[5]);
		else if (g_hp_page == 2 && !g_hp_n && !r)
			printf("  nowhere else yet");
		printf("\x1b[K\n");
	}
	on_tab(TAB_DEBUG);
}

/* the crystal answered, and its menu shut */
static void hp_reply(u32 option)
{
	if (option >> 16)
		xi_zone_event_reply(&g_zone, option, 1);
	xi_zone_event_reply(&g_zone, option, 0);
	log_line("home point option %08lx\n", option);
	g_hp_page = g_sg = 0;
	show_hp();
}

/*
 * A guide's answer, as survival_guide.lua takes it: 1 (travel), bit 8
 * to pay in tabs, the guide in bits 16 and up. Leaving cancels.
 */
static void sg_reply(u32 option)
{
	xi_zone_event_reply(&g_zone, option, 0);
	log_line("survival guide option %08lx\n", option);
	g_hp_page = g_sg = 0;
	g_sg_pay = -1;
	show_hp();
}

/* the guides we have been to, but this zone's, in the view's order */
static void sg_list(void)
{
	const struct xi_event *ev = &g_zone.event;

	g_hp_n = 0;
	for (int i = 0; i < sg_count() && g_hp_n < 128; ++i)
		if (sg_known(i, ev->num + 3) && sg_zone(i) != g_zone.zone &&
		    (g_sg_view != SG_FAVORITES || sg_favorite(i)))
			g_hp_list[g_hp_n++] = (u8)i;
	for (int i = 1; g_sg_view == SG_REGIONS && i < g_hp_n; ++i)
		for (int k = i; k > 0 && sg_region(g_hp_list[k - 1]) >
						 sg_region(g_hp_list[k]);
		     --k) {
			u8 t = g_hp_list[k];

			g_hp_list[k] = g_hp_list[k - 1];
			g_hp_list[k - 1] = t;
		}
	if (g_hp_at >= g_hp_n)
		g_hp_at = g_hp_n ? g_hp_n - 1 : 0;
	if (g_hp_top > g_hp_at)
		g_hp_top = g_hp_at;
}

static void sg_open(void)
{
	char path[64];

	snprintf(path, sizeof(path), NOTES_DIR "/%lu.sg",
		 (unsigned long)g_login.character);
	mkdir(NOTES_DIR, 0777);
	sg_favorites_load(path);
	g_hp_at = g_hp_top = 0;
	sg_list();
	g_sg = 1;
	g_sg_pay = -1;
	g_hp_page = 2;
	g_hp_at = g_hp_top = 0;
	show_hp();
}

/*
 * The fare page's buttons: A pays as lit, if there is enough, B goes back
 * to the list
 */
static void sg_pay_pad(u32 down)
{
	u32 tabs = (u32)g_zone.event.num[1] >> 16, guide;
	int top = 0;

	guide = (u32)g_hp_list[g_sg_pay] << 16;
	list_move(down, 2, PAGE_ROWS, &g_sg_pay_at, &top);
	if (down & KEY_A && !g_sg_pay_at &&
	    (u32)g_zone.event.num[2] >= sg_gil()) {
		sg_reply(1u | guide);
		return;
	}
	if (down & KEY_A && g_sg_pay_at && tabs >= sg_tabs()) {
		sg_reply(1u | 0x100u | guide);
		return;
	}
	if (down & KEY_B)
		g_sg_pay = -1;
	show_hp();
}

static void sg_pad(u32 down)
{
	u32 tabs = (u32)g_zone.event.num[1] >> 16;
	int gil_ok = (u32)g_zone.event.num[2] >= sg_gil();

	if (g_sg_pay >= 0) {
		sg_pay_pad(down);
		return;
	}
	list_move(down, g_hp_n, g_ui ? PAGE_ROWS : HP_ROWS, &g_hp_at,
		  &g_hp_top);
	/* a free trip, or no page to ask on, goes at once */
	if (down & KEY_A && g_hp_n && gil_ok && (!sg_gil() || !g_ui)) {
		sg_reply(1u | (u32)g_hp_list[g_hp_at] << 16);
		return;
	}
	if (down & KEY_A && g_hp_n && g_ui) {
		g_sg_pay = g_hp_at;
		g_sg_pay_at = !gil_ok && tabs >= sg_tabs();
		show_hp();
		return;
	}
	if (down & KEY_Y && g_hp_n && tabs >= sg_tabs()) {
		sg_reply(1u | 0x100u | (u32)g_hp_list[g_hp_at] << 16);
		return;
	}
	if (down & KEY_B) {
		sg_reply(0x40000000u);
		return;
	}
	if (down & KEY_X && g_hp_n) {
		sg_set_favorite(g_hp_list[g_hp_at],
				!sg_favorite(g_hp_list[g_hp_at]));
		sg_list();
	}
	if (down & KEY_SELECT) {
		g_sg_view = (g_sg_view + 1) % SG_VIEWS;
		g_hp_at = g_hp_top = 0;
		sg_list();
	}
	show_hp();
}

static void hp_pad(u32 down)
{
	const struct xi_event *ev = &g_zone.event;
	int n = g_hp_page == 1 ? 3 : g_hp_n;

	/* as main_pad: made again only for a button */
	if (!down)
		return;
	if (g_sg) {
		sg_pad(down);
		return;
	}
	list_move(down, n, g_ui ? PAGE_ROWS : HP_ROWS, &g_hp_at, &g_hp_top);
	if (down & KEY_A && g_hp_page == 1) {
		if (g_hp_at == 0) {
			hp_reply(1);
			return;
		}
		if (g_hp_at == 2) {
			hp_reply(0);
			return;
		}
		/* the places been to, this zone's too */
		g_hp_n = 0;
		for (int i = 0; ev->num[0] && i < hp_count() && i < 128; ++i)
			if ((ev->num[1 + i / 32] >> (i % 32)) & 1)
				g_hp_list[g_hp_n++] = (u8)i;
		g_hp_page = 2;
		g_hp_at = g_hp_top = 0;
	} else if (down & KEY_A && g_hp_page == 2 && g_hp_n) {
		hp_reply(2u | (u32)g_hp_list[g_hp_at] << 16);
		return;
	}
	if (down & KEY_B) {
		if (g_hp_page == 2) {
			g_hp_page = 1;
			g_hp_at = 1;
			g_hp_top = 0;
		} else {
			hp_reply(0);
			return;
		}
	}
	show_hp();
}

/* our own entity, or NULL */
static const struct xi_entity *me(void)
{
	return g_zone.self_index < XI_ENTITIES ?
		       &g_zone.entity[g_zone.self_index] :
		       NULL;
}

int ev_actor_busy(uint32_t who)
{
	return gear_busy(who);
}

/*
 * The party and alliance members by the places the event scripts number
 * them (0xC2, code 0x19): 0 us, then the others as they came (0x0DD)
 */
static const struct xi_member *member_placed(int place)
{
	int k = 0;

	for (int i = 0; place > 0 && i < g_zone.nmembers; ++i)
		if (g_zone.member[i].id != g_login.character && ++k == place)
			return &g_zone.member[i];
	return NULL;
}

uint32_t ev_mog_hosts(void)
{
	uint32_t mask = 0;

	for (int k = 1; k < 20; ++k) {
		const struct xi_member *p = member_placed(k);

		if (p && p->mog_open)
			mask |= 1u << k;
	}
	return mask;
}

uint32_t ev_mog_host(int place)
{
	const struct xi_member *p = member_placed(place);

	return p && p->mog_open ? p->id : 0;
}

const char *ev_member_name(int place)
{
	const struct xi_member *p = member_placed(place);

	return p ? p->name : "";
}

const char *ev_name_of(uint32_t id)
{
	if (id == g_login.character && me() && me()->name[0])
		return me()->name;
	return name_of(id);
}

const char *ev_name_in(int table, long number)
{
	/*
	 * 0x25 names items too, in the lines that count them, and 0x23 in
	 * the lists of 0xD4's
	 */
	if (table >= EV_ITEMS - 1 && table <= EV_ITEMS + 1 && number > 0 &&
	    number < 0x10000)
		return name_in(&g_item_names, (u16)number);
	if (table == EV_KEY_ITEMS && number >= 0 && number < 0x10000)
		return name_in(&g_key_item_names, (u16)number);
	if (table == EV_ZONES && number >= 0 && number < 0x10000)
		return name_in(&g_zone_names, (u16)number);
	return "";
}

const char *ev_item_counted(long item, long count)
{
	const char *name;

	if (item <= 0 || item >= 0x10000)
		return "";
	name = far_name(count == 1 ? &g_item_one : &g_item_many, (u16)item);
	return name[0] && strcmp(name, "?") ? name :
					      name_in(&g_item_names, (u16)item);
}

static u32 g_ev_nums, g_ev_answers, g_ev_strs;
static int g_ev_shown = EV_OFF;
static char g_ev_logged[1024];

/* the event's choices, as rows: line k of ev_choice()'s list */
static void ev_row(int k, struct row *r)
{
	const char *list, *s;
	int n, at;

	ev_choice(&list, &n, &at);
	s = list;
	for (int i = 0; i < k && s; ++i) {
		s = strchr(s, '\n');
		if (s)
			++s;
	}
	if (!s)
		return;
	while (*s == ' ')
		++s;
	snprintf(r->left, sizeof(r->left), "%.*s",
		 (int)(strchr(s, '\n') ? strchr(s, '\n') - s : strlen(s)), s);
}

static void show_ev_page(void)
{
	const char *list;
	int n, at;

	ev_choice(&list, &n, &at);
	if (g_ui) {
		page_list(ev_speaker() ? ev_name_of(ev_speaker()) : "Choose",
			  "", n, g_ev_at, g_ev_top, ev_row, "",
			  "A: choose  B: cancel");
		return;
	}
	on_tab(TAB_MAIN);
	printf("\x1b[20;0H");
	for (int r = 0; r < HP_ROWS + 2; ++r) {
		struct row w = { "", "", 0 };

		if (g_ev_top + r < n)
			ev_row(g_ev_top + r, &w);
		printf("%c %.36s\x1b[K\n", g_ev_top + r == g_ev_at ? '>' : ' ',
		       w.left);
	}
	on_tab(TAB_DEBUG);
}

/* the script's state shown: its choices page opened or shut */
static void ev_shown(int state)
{
	static char shown[256];
	const size_t half = sizeof(shown) / 2;
	int n, at;
	const char *list = NULL, *question;

	/* the next choices can follow the last at once: they show too */
	question = state == EV_ASK ? ev_choice(&list, &n, &at) : "";
	if (!list)
		list = "";
	if (state == g_ev_shown &&
	    (state != EV_ASK || (!strncmp(shown, question, half - 1) &&
				 !strncmp(shown + half, list, half - 1))))
		return;
	g_ev_shown = state;
	if (state == EV_ASK) {
		snprintf(shown, half, "%s", question);
		snprintf(shown + half, half, "%s", list);
		ev_choice(&list, &n, &g_ev_at);
		g_ev_top = g_ev_at >= PAGE_ROWS ? g_ev_at - PAGE_ROWS + 1 : 0;
		g_ev_page = 1;
		show_ev_page();
	} else if (g_ev_page) {
		g_ev_page = 0;
		page_closed();
		if (!g_ui)
			set_tab(g_tab);
	}
}

/*
 * The event's script, each frame: the server's numbers and answers in,
 * its replies out
 */
static void forget_said(void);

static void run_event(void)
{
	u32 option;
	int update;
	char typed[16];

	if (ev_state() == EV_OFF && g_ev_shown == EV_OFF)
		return;
	if (g_zone.event_nums != g_ev_nums) {
		const s32 *n = g_zone.event_num;

		g_ev_nums = g_zone.event_nums;
		g_zone.event_nums_held = 0;
		ev_numbers(n);
		log_line("event numbers %ld %ld %ld %ld %ld %ld %ld %ld\n",
			 (long)n[0], (long)n[1], (long)n[2], (long)n[3],
			 (long)n[4], (long)n[5], (long)n[6], (long)n[7]);
	}
	if (g_zone.event_string_changes != g_ev_strs) {
		g_ev_strs = g_zone.event_string_changes;
		ev_strings((const char (*)[16])g_zone.event_strings);
	}
	if (g_zone.event_answers != g_ev_answers) {
		g_ev_answers = g_zone.event_answers;
		ev_answered();
	}
	{
		static u64 last;
		u64 now = osGetTime();
		float dt = last ? (float)(now - last) / 1000.0f : 0.0f;

		last = now;
		ev_run(dt > 0.1f ? 0.1f : dt);
	}
	/* a line the event ends on, without waiting, is said too */
	if ((ev_state() == EV_TEXT || ev_state() == EV_OFF) && ev_text()[0] &&
	    strcmp(ev_text(), g_ev_logged)) {
		char line[600];

		snprintf(g_ev_logged, sizeof(g_ev_logged), "%s", ev_text());
		snprintf(line, sizeof(line), "%s%s%s",
			 ev_speaker() ? ev_name_of(ev_speaker()) : "",
			 ev_speaker() ? ": " : "", ev_text());
		for (char *c = line; *c; ++c)
			if (*c == '\n')
				*c = ' ';
		chat_line(0, line);
		log_line("event text: %.300s\n", line);
	}
	if (ev_string_reply(typed)) {
		xi_zone_event_text(&g_zone, typed);
		log_line("event text sent: %.16s\n", typed);
	}
	while (ev_reply(&option, &update)) {
		if (update == 2) {
			float pos[3];
			uint8_t dir;

			ev_reply_place(pos, &dir);
			xi_zone_event_place(&g_zone, option, pos, dir);
			log_line("event %u at %.1f %.1f %.1f, option %lu\n",
				 g_zone.event.id, pos[0], pos[1], pos[2],
				 (unsigned long)option);
			continue;
		}
		xi_zone_event_reply(&g_zone, option, update);
		log_line("event %u %s, option %lu\n", g_zone.event.id,
			 update ? "update" : "end", (unsigned long)option);
		if (!update)
			forget_said();
	}
	ev_shown(ev_state());
}

/* the line that shows, page by page, and the choices: the game's buttons */
static int g_talk_page;

static void ev_pad(u32 down)
{
	const char *list;
	int n, at;

	if (!down)
		return;
	if (ev_state() == EV_TEXT && down & (KEY_A | KEY_B)) {
		/* without ui.pak, the line is in the log: on at once */
		if (!g_ui)
			ev_next();
		++g_talk_page;
		return;
	}
	if (ev_state() != EV_ASK)
		return;
	ev_choice(&list, &n, &at);
	list_move(down, n, PAGE_ROWS, &g_ev_at, &g_ev_top);
	if (down & (KEY_A | KEY_B))
		log_line("event choice %d of %d%s: %.200s\n", g_ev_at, n,
			 down & KEY_A ? "" : " (cancelled)", list ? list : "");
	if (down & KEY_A)
		ev_pick(g_ev_at);
	else if (down & KEY_B)
		ev_pick(-1);
	else
		show_ev_page();
	if (down & (KEY_A | KEY_B))
		run_event();
}

static int start_event(const struct xi_event *ev)
{
	const struct xi_entity *m = me();

	ev_player(g_login.character, m ? m->name : "", g_zone.stats.job,
		  g_zone.stats.level, m ? m->race : 0);
	g_ev_nums = g_zone.event_nums;
	g_ev_answers = g_zone.event_answers;
	g_talk_page = 0;
	g_ev_logged[0] = 0;
	g_ev_strs = g_zone.event_string_changes;
	ev_strings(ev->strings);
	if (!ev_start(ev->npc, ev->index, ev->id, ev->num))
		return 0;
	run_event();
	return 1;
}

/*
 * A gathering point's scene plays our digging or cutting. The server
 * sends that emote to the others only, so it is played here.
 */
static void gather_motion(u32 npc)
{
	struct xi_emote m = { g_login.character, npc, 0, 0, 0 };
	int motion;

	m.emote = (u16)notice_gathering_emote(name_of(npc));
	motion = m.emote ? emote_motion(&m, g_zone.status) : -1;
	if (motion >= 0)
		gear_play(m.actor, motion);
}

/*
 * An event begun: a crystal's opens its menu, any other runs its
 * script (event.c). One with no script found is ended at once.
 */
static void events(void)
{
	const struct xi_event *ev = &g_zone.event;
	char line[64];

	if (g_zone.events == g_events_seen)
		return;
	g_events_seen = g_zone.events;
	prog_event(g_zone.zone, ev->id, (const u32 *)ev->num);
	log_line(
		"event %u from %08lx, numbers %ld %ld %ld %ld %ld %ld %ld %08lx\n",
		ev->id, ev->npc, (long)ev->num[0], (long)ev->num[1],
		(long)ev->num[2], (long)ev->num[3], (long)ev->num[4],
		(long)ev->num[5], (long)ev->num[6], (unsigned long)ev->num[7]);
	if (ev->id >= HP_EVENT && ev->id < HP_EVENT + HP_EVENTS) {
		way_known_load(g_login.character);
		if (ev->num[0])
			way_known_home_points(ev->num + 1);
		g_hp_page = 1;
		g_hp_at = g_hp_top = 0;
		show_hp();
		return;
	}
	/* a waypoint's menu: which are unlocked, and our kinetic units */
	if (ev->id >= WAYPOINT_EVENT && ev->id < WAYPOINT_EVENT + WAYPOINTS &&
	    !strncmp(name_of(ev->npc), "Waypoint", 8)) {
		s32 words[5] = { ev->num[1], ev->num[3], ev->num[4], ev->num[5],
				 ev->num[6] };

		way_known_load(g_login.character);
		way_known_waypoints(words, (u32)ev->num[0] >> 16);
	}
	if (ev->id == SG_EVENT) {
		way_known_load(g_login.character);
		way_known_guides(ev->num + 3);
		sg_open();
		return;
	}
	gather_motion(ev->npc);
	if (start_event(ev))
		return;
	log_line("event %u: no script\n", ev->id);
	xi_zone_event_reply(&g_zone, 0, 0);
	if (notice_gathering(name_of(ev->npc), ev->num))
		return;
	snprintf(line, sizeof(line), "event %u: not done here", ev->id);
	say_long(line);
}

/*
 * The Chat, Party and LS tabs' lines: all chat, the party's, the
 * linkshells', each on rows 0 to CHAT_ROWS - 1
 */
#define CHAT_ROWS 27
static struct {
	char line[CHAT_ROWS][41];
	u32 n;
} g_logs[3];

static void show_log(int which)
{
	u32 n = g_logs[which].n;

	g_tab_dirty = 1;
	if (!console_shows(TAB_CHAT + which))
		return;
	on_tab(TAB_CHAT + which);
	for (u32 r = 0; r < CHAT_ROWS; ++r) {
		u32 k = n > CHAT_ROWS ? n - CHAT_ROWS + r : r;

		printf("\x1b[%lu;0H%s\x1b[K", r,
		       k < n ? g_logs[which].line[k % CHAT_ROWS] : "");
	}
	on_tab(TAB_DEBUG);
}

static void add_log(int which, const char *line, u32 colour)
{
	size_t len = strlen(line);

	hist_add(1 + which, line, colour);
	for (size_t at = 0; at < len; at += 40)
		snprintf(g_logs[which].line[g_logs[which].n++ % CHAT_ROWS],
			 sizeof(g_logs[which].line[0]), "%.40s", line + at);
	show_log(which);
}

/* the game's colours of chat by its kind: say, shout, tell... */
static u32 chat_colour(u8 kind)
{
	return kind == 1  ? 0xFFA868FFu :
	       kind == 3  ? 0xFF98D8FFu :
	       kind == 4  ? 0x78E0FFFFu :
	       kind == 5  ? 0x98FF98FFu :
	       kind == 27 ? 0x98FFC8FFu :
	       kind == 26 ? 0xFFD848FFu :
			    UI_WHITE;
}

/* a line said, on the Main tab's log and the chat tabs it belongs to */
void chat_line(u8 kind, const char *line)
{
	u32 c = chat_colour(kind);
	int was = logchan_now();

	/* NPCs', events' and the game's own lines, for the steps */
	if (!kind)
		prog_chat(line);
	/* kind 0 is said by events and ours too: chats() marks real says */
	if (kind)
		logchan_set(logchan_of_kind(kind));
	say_coloured(line, c);
	logchan_set(was);
	add_log(0, line, c);
	if (kind == 4)
		add_log(1, line, c);
	if (kind == 5 || kind == 27)
		add_log(2, line, c);
}

/* the lines of chat come, with who said them and how */
static void npc_chat(const struct xi_chat *c);

#define SAID_BY 24 /* a speaker's name over the world, with its end */

/* the game's chat kinds that show no speaker (msg.lua's NS_ ones) */
static int no_speaker(u8 kind)
{
	return (kind >= 13 && kind <= 16) || kind == 28;
}

/*
 * A server script's NPC line sent to us alone comes in our own name, as
 * "Name : words". 1 for one, with where its words start in *words.
 */
static int script_line(const struct xi_chat *c, const char **words)
{
	const char *sep = strstr(c->text, " : ");

	if (g_zone.self_index >= XI_ENTITIES || !sep ||
	    sep - c->text >= SAID_BY ||
	    strncmp(c->name, g_zone.entity[g_zone.self_index].name,
		    sizeof(c->name)))
		return 0;
	if (words)
		*words = sep + 3;
	return 1;
}

/*
 * XI: Forever Offline (its service answered at sign-in, xifo.h): its
 * pages at sign-in and the Main Menu's Forever Offline page
 */
static int g_xifo;
/*
 * On a visit from a Forever Offline world: the server's own commands
 * (Squad, Camp, Help) work, the home's service (Co-op) does not
 */
static int g_xifo_away;

static int xifo_game(void)
{
	return g_xifo || g_xifo_away;
}

#define MATES 9
struct mate {
	int id, slot, race, face, mjob, sjob, level, sub, sub_level, role;
	int mode;
	int fixed; /* its look is set for good */
	int out; /* called, in the world with us */
	u32 fated; /* the jobs Fate gave a Randomized character's mate */
	char name[16];
};
static const char *const g_roles[] = { "auto", "tank", "damage", "healer",
				       "support" };
static const char *const g_modes[] = { "balanced", "aggressive", "conserve" };
static int panel_line(const char *text);
static int help_line(const struct xi_chat *c);
static int type_text(const char *hint, char *text, size_t size);
static void xifo_tick(void);
static void xmate_again(void);
static void show_main(void);

static int blacklisted(const char *name);

static void chats(void)
{
	static u32 seen;

	if (g_zone.nchats - seen > XI_CHATS)
		seen = g_zone.nchats - XI_CHATS;
	for (; seen < g_zone.nchats; ++seen) {
		const struct xi_chat *c = &g_zone.chat[seen % XI_CHATS];
		const char *how = c->kind == 1	? "(shout) " :
				  c->kind == 3	? "(tell) " :
				  c->kind == 4	? "(party) " :
				  c->kind == 5	? "(ls) " :
				  c->kind == 27 ? "(ls2) " :
				  c->kind == 26 ? "(yell) " :
						  "";
		char line[200];

		/* the game shows nothing a blacklisted player says */
		if (c->name[0] && blacklisted(c->name))
			continue;
		/* the server says the panel's lines in our own name */
		if (g_zone.self_index < XI_ENTITIES &&
		    !strncmp(c->name, g_zone.entity[g_zone.self_index].name,
			     sizeof(c->name)) &&
		    panel_line(c->text))
			continue;
		if (help_line(c))
			continue;
		/* a script's line, in our name or none shown: its text alone */
		if (no_speaker(c->kind) || script_line(c, NULL))
			snprintf(line, sizeof(line), "%s", c->text);
		else
			snprintf(line, sizeof(line), "%s%s: %s", how, c->name,
				 c->text);
		logchan_set(logchan_of_kind(c->kind));
		chat_line(c->kind, line);
		logchan_set(LOG_SYSTEM);
		npc_chat(c);
	}
}

/*
 * What NPCs said outside an event, waiting over the world in turn
 * (talk_window) until A reads each through or B lets them all go
 */
#define SAID_LINES 8
#define FIRST_NPC 0x01000000 /* ids below are players' */
static struct said {
	char text[512], by[SAID_BY];
	int player; /* said by a player or a bot, not an NPC or a script */
} g_said[SAID_LINES];
static u32 g_said_first, g_said_end;
static int g_said_page, g_said_pages;

/* what NPCs said, let go when an event ends or a shop opens */
static void forget_said(void)
{
	g_said_first = g_said_end;
	g_said_page = 0;
}

/* the line just written at g_said_end shown, unless it repeats the last */
static void said_keep(void)
{
	const struct said *s = &g_said[g_said_end % SAID_LINES];

	if (g_said_end != g_said_first) {
		const struct said *last =
			&g_said[(g_said_end - 1) % SAID_LINES];

		if (last != s && !strcmp(last->text, s->text) &&
		    !strcmp(last->by, s->by))
			return;
	}
	if (++g_said_end - g_said_first > SAID_LINES)
		g_said_first = g_said_end - SAID_LINES;
}
static void shops(void);
static void mog_menu(void);

/*
 * The zone's music for what goes on: dead, fighting (with a party or
 * alone), or the day's or the night's (night from 18:00 to 6:00)
 */
static void music(void)
{
	const u16 *m = g_zone.music;
	float hour = vana_hour();
	int slot = we_are_dead()		    ? XI_MUSIC_DEATH :
		   g_engaged && g_zone.nmembers > 1 ? XI_MUSIC_PARTY_BATTLE :
		   g_engaged			    ? XI_MUSIC_SOLO_BATTLE :
		   hour >= 6.0f && hour < 18.0f	    ? XI_MUSIC_DAY :
						      XI_MUSIC_NIGHT;

	audio_music(m[slot] ? m[slot] : m[XI_MUSIC_DAY]);
}

static void talks(void)
{
	static u32 seen;

	if (g_zone.ntalks - seen > XI_TALKS)
		seen = g_zone.ntalks - XI_TALKS;
	for (; seen < g_zone.ntalks; ++seen) {
		const struct xi_talk *t = &g_zone.talk[seen % XI_TALKS];
		struct said *s = &g_said[g_said_end % SAID_LINES];
		char line[600];

		ev_line_named(t->message, t->num, t->name, s->text,
			      sizeof(s->text));
		if (!s->text[0])
			snprintf(s->text, sizeof(s->text), "(line %u)",
				 t->message);
		snprintf(s->by, sizeof(s->by), "%s",
			 t->named ? ev_name_of(t->npc) : "");
		s->player = 0;
		snprintf(line, sizeof(line), "%s%s%s", s->by,
			 s->by[0] ? ": " : "", s->text);
		for (char *c = line; *c; ++c)
			if (*c == '\n' || *c == '\v')
				*c = ' ';
		chat_line(0, line);
		log_line("talk %08lx %u: %s\n", t->npc, t->message, line);
		/* the server's own notices come as from us: the log's alone */
		if (t->npc >= FIRST_NPC)
			said_keep();
	}
}

/*
 * A chat line from an NPC near us shows over the world too. Server
 * scripts send their own NPCs' words that way, the custom menus' among
 * them. Forever Offline's bots are NPCs to the client, so only what is
 * said to us or near us goes up: say, tell and emote. Their party and
 * linkshell lines stay in the log, as a player's do.
 */
static void npc_chat(const struct xi_chat *c)
{
	struct said *s = &g_said[g_said_end % SAID_LINES];
	const char *words;
	int npc = 0;

	if (script_line(c, &words)) {
		snprintf(s->text, sizeof(s->text), "%s", words);
		snprintf(s->by, sizeof(s->by), "%.*s",
			 (int)(words - 3 - c->text), c->text);
		s->player = 0;
		log_line("script chat %s: %s\n", s->by, s->text);
		said_keep();
		return;
	}
	if (c->kind != 0 && c->kind != 3 && c->kind != 8)
		return;
	for (int i = 0; i < XI_ENTITIES && !npc; ++i)
		npc = g_zone.entity[i].seen &&
		      g_zone.entity[i].id >= FIRST_NPC &&
		      !strncmp(g_zone.entity[i].name, c->name, 15);
	if (!npc)
		return;
	snprintf(s->text, sizeof(s->text), "%s", c->text);
	snprintf(s->by, sizeof(s->by), "%s", c->name);
	s->player = 1;
	log_line("npc chat %s: %s\n", c->name, c->text);
	said_keep();
}

/* A: the shown line's next page, or the next line; B: none */
static int said_pad(u32 down)
{
	if (g_said_first == g_said_end || !(down & (KEY_A | KEY_B)))
		return 0;
	if (down & KEY_A && g_said_page + 1 < g_said_pages) {
		++g_said_page;
		return 1;
	}
	g_said_first = down & KEY_B ? g_said_end : g_said_first + 1;
	g_said_page = 0;
	return 1;
}

/*
 * Each entity's casting, till when at the most (a spell's end comes as
 * its own action); a start plays its first motion, then the casting
 */
#define CAST_MS 15000
static u64 g_cast_until[XI_ENTITIES];

static int casting(u32 id, int begun)
{
	for (int i = 0; i < XI_ENTITIES; ++i)
		if (g_zone.entity[i].seen && g_zone.entity[i].id == id) {
			g_cast_until[i] = begun ? osGetTime() + CAST_MS : 0;
			return begun ? gear_play(id, GEAR_CAST_START) : 1;
		}
	return -1;
}

/* us or a party member's, as targets the D-pad's up and down reach */
/*
 * Whether we lead our party, or have none: then we may invite. Not in
 * the game's menus (it invites from Search, or /pcmd add), but on the
 * 3DS a player's target menu offers it, as typing is slow.
 */
static int we_lead(void)
{
	int others = 0;

	for (int k = 0; k < g_zone.nmembers; ++k) {
		if (g_zone.member[k].id == g_login.character)
			return g_zone.member[k].leader;
		++others;
	}
	return !others;
}

static int in_party(int i)
{
	if (i == g_zone.self_index)
		return 1;
	for (int k = 0; k < g_zone.nmembers; ++k)
		if (g_zone.member[k].index == i &&
		    g_zone.entity[i].id == g_zone.member[k].id &&
		    g_zone.entity[i].seen)
			return 1;
	return 0;
}

/* us and our party, trusts too: the last characters let go */
static int kept_char(u32 id)
{
	if (id == g_login.character)
		return 1;
	for (int k = 0; k < g_zone.nmembers; ++k)
		if (g_zone.member[k].id == id)
			return 1;
	return 0;
}

static const char *roe_name(u32 id);

/*
 * A basic message's text, its codes (tools/messages3ds.py) filled in
 * from it: entity 1 the actor, 2 the target; values 1 to 4 its numbers;
 * strings 1 and 2 the actor's and the target's names, 3 and 4 its own.
 * A standard message's text is from sysmes.bin, a battle message's from
 * messages.bin.
 */
static void basic_text(const struct xi_basic *b, char *out, size_t size)
{
	const char *t =
		name_in(b->standard ? &g_sysmes : &g_messages, b->message);
	size_t n = 0;

	if (b->standard && b->message == XI_STD_PASS) {
		snprintf(out, size, "%s passes on the %s.", b->string[1],
			 item_name((u16)b->number[0]));
		return;
	}

	if (!strcmp(t, "?")) {
		snprintf(out, size, "(%s %u: %lu, %lu)",
			 b->standard ? "system message" : "message", b->message,
			 (unsigned long)b->number[0],
			 (unsigned long)b->number[1]);
		return;
	}
	while (*t && n + 1 < size) {
		u8 c = (u8)*t++;
		u32 who = 0, value = 0;
		const char *put = NULL;
		char num[12];

		if (((c >= 1 && c <= 9) || (c >= 0x0B && c <= 0x10)) && *t) {
			u8 k = (u8)*t++;

			who = k == 1 ? b->actor : b->target;
			value = k >= 1 && k <= 4 ? b->number[k - 1] : 0;
			if (c == 0x0D && k >= 3 && k <= 4)
				put = b->string[k - 3];
			else if (c == 0x0D)
				put = name_of(who);
		}
		if (c == 1) {
			/* "The " but for a player */
			const char *end = strchr(t, 0x1f);

			if (!end)
				break;
			if (!is_player(who))
				for (; t < end && n + 1 < size; ++t)
					out[n++] = *t;
			t = end + 1;
			continue;
		}
		if (c == 4) {
			/* one of two, as the value is 1 or not */
			const char *mid = strchr(t, 0x1e);
			const char *end = mid ? strchr(mid, 0x1f) : NULL;
			const char *from = value == 1 ? t : mid + 1;
			const char *to = value == 1 ? mid : end;

			if (!end)
				break;
			for (; from < to && n + 1 < size; ++from)
				out[n++] = *from;
			t = end + 1;
			continue;
		}
		if (c == 2) {
			put = name_of(who);
		} else if (c == 3) {
			snprintf(num, sizeof(num), "%lu", (unsigned long)value);
			put = num;
		} else if (c == 5) {
			put = name_in(&g_words, (u16)value);
		} else if (c == 6) {
			put = item_name((u16)value);
		} else if (c == 7) {
			put = name_in(&g_spell_names, (u16)value);
		} else if (c == 8) {
			put = name_in(&g_ability_names, (u16)value);
		} else if (c == 9) {
			put = name_in(&g_statuses, (u16)value);
		} else if (c == 0x0B) {
			put = roe_name(value);
		} else if (c == 0x0C) {
			put = name_in(&g_key_item_names, (u16)value);
		} else if (c == 0x0E) {
			/* a merit, by its number halved (merits.bin's) */
			put = name_in(&g_merit_names, (u16)(2 * value));
		} else if (c == 0x0F) {
			/* a job point, by its number (jobpoints.bin's) */
			put = name_in(&g_jp_names, (u16)(2 * value));
		} else if (c == 0x10) {
			snprintf(num, sizeof(num), "%lu.%lu",
				 (unsigned long)value / 10,
				 (unsigned long)value % 10);
			put = num;
		} else if (c != 0x0D) {
			out[n++] = (char)c;
		}
		for (; put && *put && n + 1 < size; ++put)
			out[n++] = *put;
	}
	out[n] = 0;
}

/*
 * The compact log (Config's Log style): a battle message in few words,
 * us as "You", with an icon (struct log_mark) before it. A spell's start
 * and end share a line. 1 with the line in out, its colour in *colour.
 */
#define HURT_COLOUR 0xFF8C8CFFu
#define HEAL_COLOUR 0x96F096FFu
#define EFFECT_COLOUR 0xA0D2FFFFu
#define CAST_KEY 0x43000000u
#define SKILL_KEY 0x53000000u
static int g_log_compact = 1;
/* the Main tab's Bar button: off, the crossbar shows only with ZL or ZR */
static int g_xb_shown = 1;

static const char *who(u32 id)
{
	return id == g_login.character ? "You" : name_of(id);
}

static void mark_spell(u16 spell, u32 caster)
{
	const u8 *r = spell_row(spell);

	g_mark.icon = r && r[6] < 8 ? LOG_ELEMENT : LOG_NONE;
	g_mark.id = r ? r[6] : 0;
	g_mark.key = CAST_KEY | (caster & 0xFFFFFF);
}

static void mark_badge(int badge)
{
	g_mark.icon = LOG_BADGE;
	g_mark.id = (u16)badge;
}

static void mark_status(u32 status)
{
	g_mark.icon = LOG_STATUS;
	g_mark.id = (u16)status;
}

static int compact_line(const struct xi_basic *b, char *out, size_t size,
			u32 *colour)
{
	const char *a = who(b->actor), *t = who(b->target);
	long v1 = (long)b->number[0], v2 = (long)b->number[1];
	const char *s1 = name_in(&g_spell_names, (u16)v1);
	const char *s2 = name_in(&g_spell_names, (u16)v2);
	const char *j1 = name_in(&g_ability_names, (u16)v1);
	const char *e1 = name_in(&g_statuses, (u16)v1);
	const char *e2 = name_in(&g_statuses, (u16)v2);
	int hurt = b->target == g_login.character;
	int ability = v1 >= 512 ? BADGE_JA : BADGE_WS;

	memset(&g_mark, 0, sizeof(g_mark));
	*colour = LOG_COLOUR;
	switch (b->message) {
	case 1:
	case 67:
		snprintf(out, size, "%s > %s  %ld%s", a, t, v2,
			 b->message == 67 ? "!" : "");
		mark_badge(b->message == 67 ? BADGE_CRIT : BADGE_ATTACK);
		*colour = hurt ? HURT_COLOUR : LOG_COLOUR;
		break;
	case 15:
		snprintf(out, size, "%s > %s  miss", a, t);
		mark_badge(BADGE_MISS);
		*colour = UI_GREY;
		break;
	case 32:
		snprintf(out, size, "%s dodges", t);
		mark_badge(BADGE_MISS);
		*colour = UI_GREY;
		break;
	case 352:
	case 353:
		snprintf(out, size, "%s > %s  %ld%s", a, t, v2,
			 b->message == 353 ? "!" : "");
		mark_badge(BADGE_RANGED);
		*colour = hurt ? HURT_COLOUR : LOG_COLOUR;
		break;
	case 354:
		snprintf(out, size, "%s  miss", a);
		mark_badge(BADGE_RANGED);
		*colour = UI_GREY;
		break;
	case 3:
		snprintf(out, size, "%s: %s...", a, s2);
		mark_spell((u16)v2, b->actor);
		*colour = UI_GREY;
		break;
	case 327:
		snprintf(out, size, "%s: %s > %s...", a, s2, t);
		mark_spell((u16)v2, b->actor);
		*colour = UI_GREY;
		break;
	case 2:
	case 252:
		snprintf(out, size, "%s: %s > %s  %ld", a, s1, t, v2);
		mark_spell((u16)v1, b->actor);
		*colour = hurt ? HURT_COLOUR : LOG_COLOUR;
		break;
	case 7:
		snprintf(out, size, "%s: %s > %s  +%ld HP", a, s1, t, v2);
		mark_spell((u16)v1, b->actor);
		*colour = HEAL_COLOUR;
		break;
	case 230:
	case 237:
		snprintf(out, size, "%s: %s > %s  +%s", a, s1, t, e2);
		mark_spell((u16)v1, b->actor);
		*colour = EFFECT_COLOUR;
		break;
	case 236:
		snprintf(out, size, "%s: %s > %s  %s", a, s1, t, e2);
		mark_spell((u16)v1, b->actor);
		*colour = EFFECT_COLOUR;
		break;
	case 309:
		snprintf(out, size, "%s: %s > %s", a, s1, t);
		mark_spell((u16)v1, b->actor);
		break;
	case 100:
	case 101:
		snprintf(out, size, "%s: %s", a, j1);
		mark_badge(ability);
		break;
	case 102:
	case 103:
		snprintf(out, size, "%s: %s > %s  +%ld HP", a, j1, t, v2);
		mark_badge(ability);
		*colour = HEAL_COLOUR;
		break;
	case 185:
	case 187:
		snprintf(out, size, "%s: %s > %s  %ld%s", a, j1, t, v2,
			 b->message == 187 ? " drained" : "");
		mark_badge(ability);
		*colour = hurt ? HURT_COLOUR : LOG_COLOUR;
		break;
	case 194:
	case 242:
		snprintf(out, size, "%s: %s > %s  %s%s", a, j1, t,
			 b->message == 194 ? "+" : "", e2);
		mark_badge(ability);
		*colour = EFFECT_COLOUR;
		break;
	case 6:
		snprintf(out, size, "%s defeated %s", a, t);
		mark_badge(BADGE_KO);
		break;
	case 8:
		snprintf(out, size, "+%ld EXP", v1);
		mark_badge(BADGE_XP);
		*colour = HEAL_COLOUR;
		break;
	case 24:
	case 263:
	case 367:
		snprintf(out, size, "%s  +%ld HP", t, v2);
		*colour = HEAL_COLOUR;
		break;
	case 264:
		snprintf(out, size, "%s  %ld", t, v2);
		*colour = hurt ? HURT_COLOUR : LOG_COLOUR;
		break;
	case 205:
	case 203:
		snprintf(out, size, "%s  %s%s", t, b->message == 205 ? "+" : "",
			 e1);
		mark_status((u32)v1);
		*colour = EFFECT_COLOUR;
		break;
	case 266:
	case 280:
	case 270:
	case 277:
		snprintf(out, size, "%s  %s%s", t,
			 b->message == 266 || b->message == 280 ? "+" : "", e2);
		mark_status((u32)v2);
		*colour = EFFECT_COLOUR;
		break;
	case 206:
		snprintf(out, size, "%s  -%s", t, e1);
		mark_status((u32)v1);
		*colour = UI_GREY;
		break;
	case 38:
	case 53:
		snprintf(out, size,
			 b->message == 38 ? "%s skill +0.%ld" : "%s skill %ld",
			 name_in(&g_words, (u16)v1), v2);
		mark_badge(BADGE_SKILL);
		g_mark.key = SKILL_KEY | (u32)(v1 & 0xFFFF);
		*colour = HEAL_COLOUR;
		break;
	default:
		return 0;
	}
	return 1;
}

/* the game's own words of a message, for the steps (progress.c) */
static void steps_hear(char *text)
{
	char *line = text;

	while (line) {
		char *next = strchr(line, '\n');

		if (next)
			*next++ = 0;
		if (*line)
			prog_chat(line);
		line = next;
	}
}

static void say_lines(char *text);

/* message b, its game words in game: in the log compact, or as they are */
static void say_message(const struct xi_basic *b, char *game)
{
	char line[160];
	u32 colour;

	if (!b->standard && g_log_compact &&
	    compact_line(b, line, sizeof(line), &colour)) {
		steps_hear(game);
		say_coloured(line, colour);
		return;
	}
	memset(&g_mark, 0, sizeof(g_mark));
	say_lines(game);
}

/* each line of text in the chat */
static void say_lines(char *text)
{
	char *line = text;

	while (line) {
		char *next = strchr(line, '\n');

		if (next)
			*next++ = 0;
		if (*line)
			say_long(line);
		line = next;
	}
}

/* an entity's status by id, ours for us; 0 for none */
static int status_of(u32 id)
{
	if (id == g_zone.login->character)
		return g_zone.status;
	for (int i = 0; i < XI_ENTITIES; ++i)
		if (g_zone.entity[i].seen && g_zone.entity[i].id == id)
			return g_zone.entity[i].status;
	return 0;
}

/*
 * A dig (0x02F): the chocobo digs, and its rider leans with it. Only a
 * chocobo's files have a dig; LandSandBoat lets any mount dig.
 */
static void dug(void)
{
	static u32 seen;

	if (seen == g_zone.digs)
		return;
	seen = g_zone.digs;
	log_line("dig: %08lx\n", g_zone.dig_actor);
	if (status_of(g_zone.dig_actor) != ON_CHOCOBO)
		return;
	gear_play(MOUNT_ID(g_zone.dig_actor), GEAR_ATTACK);
	gear_play(g_zone.dig_actor, gear_named("qdg"));
}
