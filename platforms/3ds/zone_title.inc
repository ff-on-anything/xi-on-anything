/*
 * Part of zone_main.c, which includes it:
 * the title screen, sign-in pages, visits, photos and main().
 */

static void xchar_row(int k, struct row *r)
{
	const struct xchar *c = &g_xchars[k];

	snprintf(r->left, sizeof(r->left), "%s", c->name);
	if (c->mode)
		snprintf(r->right, sizeof(r->right), "%s%s",
			 g_hc_modes[c->mode], c->pending ? " (soon)" : "");
}

static void title_row(int k, struct row *r)
{
	static const row_of xifo_rows[] = {
		xchar_row,    squad_row,    mate_row,
		new_mate_row, hardcore_row, visit_row,
	};

	if (g_title_page >= TITLE_XCHARS) {
		xifo_rows[g_title_page - TITLE_XCHARS](k, r);
		return;
	}
	if (g_title_page == TITLE_CREATE) {
		new_row(k, r);
		return;
	}
	if (g_title_page == TITLE_MENU) {
		snprintf(r->left, sizeof(r->left), "%s", g_title_menu[k]);
		if (k == 0)
			snprintf(r->right, sizeof(r->right), "%d",
				 g_login.ncharacters);
		return;
	}
	if (g_title_page == TITLE_CHARS) {
		snprintf(r->left, sizeof(r->left), "%s",
			 g_login.characters[k].name);
		if (g_title_deleting && k == g_title_doomed) {
			snprintf(r->right, sizeof(r->right), "A again: delete");
			r->colour = BAD_COLOUR;
		} else if (k == g_profiles[g_profile].character) {
			snprintf(r->right, sizeof(r->right), "Default");
		}
		return;
	}
	if (k < g_nprofiles) {
		snprintf(r->left, sizeof(r->left), "%s", g_profiles[k].label);
		snprintf(r->right, sizeof(r->right), "%s",
			 k == g_forget ? "X again: forget" :
					 g_profiles[k].server);
		r->colour = k == g_forget ? BAD_COLOUR : UI_WHITE;
	} else {
		snprintf(r->left, sizeof(r->left), "%s",
			 k == g_nprofiles     ? "New profile" :
			 k == g_nprofiles + 1 ? "Scan QR code" :
						"Play offline");
		r->colour = UI_GREY;
	}
}

/* the rows of the page shown */
static int title_rows(void)
{
	switch (g_title_page) {
	case TITLE_PROFILES:
		return g_nprofiles + 3;
	case TITLE_CHARS:
		return g_login.ncharacters;
	case TITLE_MENU:
		return g_xifo ? (int)ARRAY_SIZE(g_title_menu) : 3;
	case TITLE_CREATE:
		return NEW_GO + 1;
	case TITLE_XCHARS:
		return g_nxchars;
	case TITLE_SQUAD:
		return g_nmates + (g_nmates < g_mates_most);
	case TITLE_MATE:
		return MATE_ROWS;
	case TITLE_MATE_NEW:
		return NM_ROWS;
	case TITLE_VISIT:
		return g_nvisits + VI_ROWS;
	default:
		return HC_LIST + g_nhcs;
	}
}

/*
 * The sign-in pages' character, on the top screen's right: the one the
 * page is about, standing in the game's idle motion. Its pieces stay
 * read once the title is left, so the zone finds them ready.
 */
#define TITLE_ME 0x7f000001u
#define TITLE_EYE_Y -1.0f /* the game's y is down */
#define TITLE_EYE_Z -5.0f
#define TITLE_ME_X 1.15f /* across from the middle, to the right */
#define TITLE_ME_YAW 1.25f /* facing us, turned a little to the words */
#define TITLE_WAVE_MS 5000
static int g_title_me; /* the character drawn, 0 none */
static float g_title_size = 1.0f; /* its race's, for the camera */
static u64 g_title_tick, g_title_waved;

/* a character on the account, by its id: its race and look */
static int login_look(u32 id, int *race, u16 look[9])
{
	for (int k = 0; k < g_login.ncharacters; ++k) {
		const struct xi_character *c = &g_login.characters[k];

		if (c->id != id)
			continue;
		*race = c->race;
		memcpy(look, c->look, sizeof(c->look));
		return 1;
	}
	return 0;
}

/* the character the page is about, or 0 */
static int title_char(int *race, u16 look[9])
{
	const struct mate *m = NULL;

	memset(look, 0, 9 * sizeof(*look));
	switch (g_title_page) {
	case TITLE_CHARS:
		if (g_title_at >= g_login.ncharacters)
			return 0;
		*race = g_login.characters[g_title_at].race;
		memcpy(look, g_login.characters[g_title_at].look,
		       9 * sizeof(*look));
		return 1;
	case TITLE_CREATE:
		/* the face slot is the face, then hair A or B */
		*race = g_new.race;
		look[0] = (u16)(g_new.face * 2 + g_new.hair);
		return 1;
	case TITLE_XCHARS:
		return g_title_at < g_nxchars &&
		       login_look((u32)g_xchars[g_title_at].id, race, look);
	case TITLE_SQUAD:
		if (g_title_at < g_nmates)
			m = &g_mates[g_title_at];
		break;
	case TITLE_MATE:
		m = &g_mate;
		break;
	case TITLE_VISIT:
		return g_nxchars &&
		       login_look((u32)g_xchars[g_vi_char].id, race, look);
	default:
		return 0;
	}
	if (!m || m->race < 1 || m->race > 8)
		return 0;
	/* a mate has no gear of its own to show */
	*race = m->race;
	look[0] = (u16)m->face;
	return 1;
}

/*
 * How large each race is beside a Hume, for the camera to keep it the
 * same size on the screen, clear of the words
 */
static float race_size(int race)
{
	static const float size[] = { 1.0f,  1.0f,  1.0f, 1.1f, 1.1f,
				      0.55f, 0.55f, 1.0f, 1.4f };

	return race >= 1 && race <= 8 ? size[race] : 1.0f;
}

static void title_camera(C3D_Mtx *proj, C3D_Mtx *view)
{
	float k = g_title_size;
	C3D_FVec eye = FVec3_New(0.0f, k * TITLE_EYE_Y, k * TITLE_EYE_Z);
	C3D_FVec at = FVec3_New(0.0f, k * (TITLE_EYE_Y + 0.1f), 0.0f);

	Mtx_LookAt(view, eye, at, FVec3_New(0.0f, -1.0f, 0.0f), true);
	/* the game's across turned back, as camera() does */
	for (int k = 0; k < 4; ++k)
		view->r[0].c[k] = -view->r[0].c[k];
	Mtx_PerspTilt(proj, C3D_AngleFromDegrees(30.0f), C3D_AspectRatioTop,
		      0.5f, 20.0f, true);
}

/*
 * Before the frame: the page's character set, or taken away, and posed.
 * On the Visit page it waves now and then, as if leaving.
 */
static void title_pose(void)
{
	float at[3] = { TITLE_ME_X, 0.0f, 0.0f };
	u64 now = osGetTime();
	float dt = g_title_tick ? (float)(now - g_title_tick) / 1000.0f : 0.0f;
	C3D_Mtx proj, view;
	u16 look[9];
	int race = 0;

	g_title_tick = now;
	if (!title_char(&race, look)) {
		if (g_title_me)
			gear_remove(TITLE_ME);
		g_title_me = 0;
		return;
	}
	g_title_size = race_size(race);
	at[0] = g_title_size * TITLE_ME_X;
	gear_focus(at);
	g_title_me = gear_set(TITLE_ME, race, look, at, TITLE_ME_YAW, GEAR_IDLE,
			      1.0f);
	if (g_title_me && g_title_page == TITLE_VISIT &&
	    now - g_title_waved > TITLE_WAVE_MS) {
		g_title_waved = now;
		gear_play(TITLE_ME, gear_named("wav"));
	}
	title_camera(&proj, &view);
	gear_pose(&proj, &view, fminf(dt, 0.1f));
}

/* the character over the top screen's picture */
static void title_scene(void)
{
	C3D_Mtx proj, view;
	u32 draws = 0, tris = 0;

	if (!g_title_me)
		return;
	title_camera(&proj, &view);
	C3D_FrameDrawOn(g_top);
	C3D_CullFace(GPU_CULL_NONE);
	set_pass(0);
	fog(0);
	gear_draw(&proj, &view, &draws, &tris);
	C3D_BindProgram(&g_prog);
	set_attributes();
}

/* the title left: its character goes, its pieces stay */
static void title_scene_end(void)
{
	if (g_title_me)
		gear_remove(TITLE_ME);
	g_title_me = 0;
	g_title_tick = 0;
}

static void title_draw(const char *doing)
{
	static const char *const keys[] = {
		"A: sign in  Y: versions  X: forget  START: quit",
		"A: enter  Y: default  B: back",
		"A: open  B: back",
		"Left/Right: change  A: choose  B: back",
		"A: squad  B: back",
		"A: open  B: back",
		"Left/Right: change  A: choose  B: back",
		"Left/Right: change  A: choose  B: back",
		"Left/Right: change  A: choose  B: back",
		"Left/Right: change  A: choose  B: back",
	};
	static const char *const titles[] = {
		"Sign in",
		"Characters",
		"",
		"Create character",
		"Squad",
		"Squad",
		"",
		"New squad mate",
		"Hardcore character",
		"Visit a world",
	};
	const char *head = "FINAL FANTASY XI";
	const char *title = titles[g_title_page], *hint = keys[g_title_page];
	const char *where = g_profiles[g_profile].label;
	char corner[40] = "";
	/* the middle of the words: the screen's, or left of the character */
	float mid = g_title_me ? 144.0f : UI_TOP_W / 2.0f;

	title_pose();
	ui_screen(UI_TOP);
	ui_clear();
	/* the game's own logo, on PlayOnline's blue */
	pol_gradient(0, 0, UI_TOP_W, UI_H, POL_DEEP, POL_LOW);
	pol_frame(8, 8, UI_TOP_W - 16, UI_H - 16);
	if (ui_has_image(TITLE_LOGO)) {
		/* the logo's rows in the image: the words, then ONLINE */
		ui_image(mid - 128, 56, mid + 128, 56 + 68, TITLE_LOGO, 0, 42,
			 256, 110);
	} else {
		ui_print(mid - ui_print_width(head) / 2, 80, head, UI_GOLD);
	}
	ui_print_small(mid - ui_small_width("New Nintendo 3DS") / 2, 128,
		       "New Nintendo 3DS", UI_GREY);
	if (g_title_page == TITLE_PROFILES && g_title_at < g_nprofiles) {
		const struct net_profile *p = &g_profiles[g_title_at];

		if (p->version[0])
			snprintf(corner, sizeof(corner), "%s / %d.%d.%d",
				 p->version, p->loader[0], p->loader[1],
				 p->loader[2]);
		else
			snprintf(corner, sizeof(corner), "net.txt's versions");
	}
	if (doing[0] || g_title_said[0]) {
		char s[300];

		snprintf(s, sizeof(s), "%s", doing[0] ? doing : g_title_said);
		fit_small(s, sizeof(s),
			  g_title_me ? 2 * mid - 24 : UI_TOP_W - 20);
		ui_print_small(mid - ui_small_width(s) / 2, 150, s,
			       doing[0] || g_title_good ? UI_WHITE :
							  BAD_COLOUR);
	}
	switch (g_title_page) {
	case TITLE_PROFILES:
		where = corner;
		break;
	case TITLE_MENU:
		title = g_profiles[g_profile].label;
		where = g_profiles[g_profile].server;
		break;
	case TITLE_CHARS:
		if (g_title_deleting) {
			title = "Delete a character";
			hint = "A twice: delete  B: back";
		}
		break;
	case TITLE_MATE:
		title = g_mate.name;
		where = g_xchars[g_xchar].name;
		break;
	case TITLE_SQUAD:
	case TITLE_MATE_NEW:
		where = g_xchars[g_xchar].name;
		break;
	case TITLE_VISIT:
		if (g_title_at < g_nvisits)
			hint = "A: play  X: come home  Y: take back";
		else if (g_title_at == g_nvisits + VI_FROM)
			hint = "Left/Right: worlds  A: type  Y: scan";
		break;
	default:
		break;
	}
	page_list(title, where, title_rows(), g_title_at, g_title_top,
		  title_row, "No characters yet.", hint);
	C3D_FrameBegin(C3D_FRAME_SYNCDRAW);
	C3D_RenderTargetClear(g_top, C3D_CLEAR_ALL, 0x000000FF, 0);
	ui_render_top(g_top);
	title_scene();
	ui_render();
	C3D_FrameEnd(0);
}

/* forgets profile k: its line, and its sign-in, the later ones moved up */
static void forget_profile(int k)
{
	char from[64], to[64];

	net_account_path(k, to, sizeof(to));
	remove(to);
	for (int i = k + 1; i < g_nprofiles; ++i) {
		net_account_path(i, from, sizeof(from));
		net_account_path(i - 1, to, sizeof(to));
		rename(from, to);
		g_profiles[i - 1] = g_profiles[i];
	}
	--g_nprofiles;
	net_profiles_save(g_profiles, g_nprofiles);
}

/*
 * Scan QR code: a profile and its sign-in from the code the PC's server
 * window shows, kept as a new profile
 * and signed in to at once
 */
static int g_title_auto;

static void title_scan(void)
{
	char text[300], user[64], password[64], path[64];
	struct net_profile p;

	g_title_said[0] = 0;
	if (g_nprofiles >= NET_PROFILES) {
		snprintf(g_title_said, sizeof(g_title_said),
			 "No room for another profile: X twice forgets one.");
		return;
	}
	title_draw("Point the outer camera at the code.  B: cancel");
	if (!qr_scan(text, sizeof(text)))
		return;
	if (!net_profile_from_code(text, &p, user, sizeof(user), password,
				   sizeof(password))) {
		snprintf(g_title_said, sizeof(g_title_said),
			 "That is not a sign-in code.");
		return;
	}
	net_account_path(g_nprofiles, path, sizeof(path));
	account_save(path, user, password);
	memset(password, 0, sizeof(password));
	memset(text, 0, sizeof(text));
	g_profiles[g_nprofiles] = p;
	g_title_at = g_nprofiles++;
	net_profiles_save(g_profiles, g_nprofiles);
	log_line("profile %s from a code, for %s\n", p.label, p.server);
	g_title_auto = 1;
}

/* the data set last played with (datadir.h), the player's own file */
#define SET_FILE "sdmc:/3ds/xinet/set.txt"

static void set_log(void)
{
	log_line("data set %s (%d files)\n",
		 data_set_name()[0] ? data_set_name() : "main",
		 data_set_files());
}

/* at the start: the set last played with, so a switch is seldom needed */
static void set_start(void)
{
	char name[32] = { 0 };
	FILE *f = fopen(SET_FILE, "r");

	if (f) {
		if (fgets(name, sizeof(name), f))
			name[strcspn(name, "\r\n")] = 0;
		fclose(f);
	}
	if (!data_set(name))
		log_line("data set %s: no files.txt\n", name);
	set_log();
}

/*
 * Plays with a profile's data set. The models and ui.pak are opened
 * again when it changes, so this runs before any character is drawn.
 * 0, with a message in err, when the card does not have the set.
 */
static int use_set(const char *name, char *err, size_t errn)
{
	FILE *f;

	if (!strcmp(name, data_set_name()))
		return 1;
	if (!data_set(name)) {
		snprintf(err, errn, "No data set %s on the card (%s/sets/%s)",
			 name, DATA_DIR, name);
		return 0;
	}
	f = fopen(SET_FILE, "w");
	if (f) {
		fprintf(f, "%s\n", name);
		fclose(f);
	}
	set_log();
	if (!gear_reopen())
		log_line("gear: not open in this set\n");
	if (g_ui && !ui_reopen(DATA_FILE("ui.pak")))
		log_line("ui: not open in this set\n");
	tags_forget();
	log_line("%lu KB heap free, file %d next\n", heap_free_kb(),
		 next_file());
	return 1;
}

/*
 * Signs in with a profile: its data set, the loader the server names
 * kept, and whether Forever Offline's service answers. 0, with why in
 * err, when it fails.
 */
static int profile_sign_in(struct net_profile *p, int which, char *err,
			   size_t errn)
{
	u64 t;

	if (!use_set(p->set, err, errn) || !net_ready() ||
	    !net_signin(&g_login, p, which, err, errn)) {
		if (g_lost)
			snprintf(err, errn, "%s", g_lost_why);
		g_lost = 0;
		return 0;
	}
	if (memcmp(p->loader, g_login.server.loader, sizeof(p->loader))) {
		memcpy(p->loader, g_login.server.loader, sizeof(p->loader));
		net_profiles_save(g_profiles, g_nprofiles);
	}
	t = osGetTime();
	g_xifo = net_xifo_up(&g_login);
	g_xifo_away = !g_xifo && p->home[0];
	if (g_xifo)
		log_line("Forever Offline's service answers\n");
	else if (g_xifo_away)
		log_line("a visit from %s\n", p->home);
	else
		log_line("no Forever Offline service: %s after %d ms\n",
			 net_xifo_why(), (int)(osGetTime() - t));
	return 1;
}

/* the profile's menu, after signing in: its characters first */
static void title_open_menu(void)
{
	g_title_page = TITLE_MENU;
	g_title_at = g_login.ncharacters ? 0 : 1;
	g_title_top = 0;
}

/* A on a profile: signs in with it and opens its menu */
static void title_sign_in(void)
{
	char doing[80], err[300];
	struct net_profile *p;

	g_profile = g_title_at;
	p = &g_profiles[g_profile];
	snprintf(doing, sizeof(doing), "Signing in to %s...", p->server);
	title_draw(doing);
	g_title_said[0] = 0;
	if (!profile_sign_in(p, g_profile, err, sizeof(err))) {
		snprintf(g_title_said, sizeof(g_title_said), "%s", err);
		return;
	}
	audio_music(xifo_game() ? XIFO_THEME : 0);
	title_open_menu();
}

/* the profiles page: 0 to play offline, -1 to go on */
static int title_profiles(u32 down)
{
	if (down & KEY_A)
		g_title_good = 0;
	if (down & KEY_A && g_title_at < g_nprofiles) {
		title_sign_in();
	} else if (down & KEY_A && g_title_at == g_nprofiles) {
		struct net_profile p;

		if (g_nprofiles < NET_PROFILES && net_profile_new(&p)) {
			g_profiles[g_nprofiles++] = p;
			net_profiles_save(g_profiles, g_nprofiles);
		}
	} else if (down & KEY_A && g_title_at == g_nprofiles + 1) {
		title_scan();
	} else if (down & KEY_A) {
		return 0;
	} else if (down & KEY_X && g_title_at < g_nprofiles &&
		   g_nprofiles > 1) {
		if (g_forget == g_title_at) {
			forget_profile(g_title_at);
			g_forget = -1;
			g_title_at = 0;
		} else {
			g_forget = g_title_at;
		}
	} else if (down & KEY_Y && g_title_at < g_nprofiles) {
		if (net_profile_versions(&g_profiles[g_title_at]))
			net_profiles_save(g_profiles, g_nprofiles);
	}
	return -1;
}

static int jint(const char *j, const char *key)
{
	long long v;

	return json_int(j, key, &v) ? (int)v : 0;
}

static int word_at(const char *const *words, int n, const char *w)
{
	for (int i = 0; i < n; ++i)
		if (!strcmp(words[i], w))
			return i;
	return 0;
}

/* one request to the service, its answer in g_xreply; 0 with why said */
static int xifo(const char *doing, const char *fields)
{
	char err[200];

	title_draw(doing);
	if (net_xifo(&g_login, fields, g_xreply, sizeof(g_xreply), err,
		     sizeof(err)))
		return 1;
	g_title_good = 0;
	snprintf(g_title_said, sizeof(g_title_said), "%s", err);
	return 0;
}

static int xifo_chars(void)
{
	const char *at = NULL;
	char o[256];

	if (!xifo("Reading the characters...", "\"do\":\"chars\""))
		return 0;
	g_nxchars = 0;
	while (g_nxchars < (int)ARRAY_SIZE(g_xchars) &&
	       json_each(g_xreply, "chars", &at, o, sizeof(o))) {
		struct xchar *c = &g_xchars[g_nxchars++];

		memset(c, 0, sizeof(*c));
		c->id = jint(o, "char");
		c->mode = jint(o, "mode");
		if (c->mode < 0 || c->mode > 4)
			c->mode = 0;
		c->pending = json_true(o, "pending");
		json_str(o, "name", c->name, sizeof(c->name));
	}
	return 1;
}

static u32 job_bits(const char *j, const char *key)
{
	int jobs[24], n = json_ints(j, key, jobs, 24);
	u32 bits = 0;

	for (int i = 0; i < n; ++i)
		if (jobs[i] > 0 && jobs[i] < 32)
			bits |= 1u << jobs[i];
	return bits;
}

static void read_squad(void)
{
	const char *at = NULL;
	char o[512], word[16];

	g_nmates = 0;
	while (g_nmates < MATES &&
	       json_each(g_xreply, "mates", &at, o, sizeof(o))) {
		struct mate *m = &g_mates[g_nmates++];

		memset(m, 0, sizeof(*m));
		m->id = jint(o, "mate");
		json_str(o, "name", m->name, sizeof(m->name));
		m->race = jint(o, "race");
		if (m->race < 1 || m->race > 8)
			m->race = 1;
		m->face = jint(o, "face") & 15;
		m->mjob = jint(o, "mjob");
		m->sjob = jint(o, "sjob");
		m->level = jint(o, "level");
		m->sub = jint(o, "sub");
		m->sub_level = jint(o, "sub_level");
		json_str(o, "role", word, sizeof(word));
		m->role = word_at(g_roles, ARRAY_SIZE(g_roles), word);
		json_str(o, "mode", word, sizeof(word));
		m->mode = word_at(g_modes, ARRAY_SIZE(g_modes), word);
		m->fixed = json_true(o, "look_fixed");
		m->fated = job_bits(o, "fated");
	}
	g_mates_most = jint(g_xreply, "max_mates");
	g_mate_level_top = jint(g_xreply, "new_level");
	g_squad_online = json_true(g_xreply, "online");
	g_jobs_open = job_bits(g_xreply, "unlocked");
}

/* a request about the character picked, which answers with its squad */
static int squad_ask(const char *doing, const char *fmt, ...)
{
	char f[512];
	int n = snprintf(f, sizeof(f), "\"char\":%d,", g_xchars[g_xchar].id);
	va_list ap;

	va_start(ap, fmt);
	vsnprintf(f + n, sizeof(f) - (size_t)n, fmt, ap);
	va_end(ap);
	if (!xifo(doing, f))
		return 0;
	read_squad();
	return 1;
}

/* the mate shown, as the squad just read has it; 0 when it is gone */
static int mate_again(void)
{
	for (int k = 0; k < g_nmates; ++k)
		if (g_mates[k].id == g_mate.id) {
			g_mate = g_mates[k];
			return 1;
		}
	return 0;
}

/* the next job in ok after job, stepping; 0 (none) too when none_ok */
static int next_job(int job, int step, u32 ok, int none_ok)
{
	for (int i = 0; i < 19; ++i) {
		job = (job + step + 19) % 19;
		if ((!job && none_ok) || (job && ok >> job & 1))
			return job;
	}
	return job;
}

static void said_good(const char *fmt, ...)
{
	va_list ap;

	va_start(ap, fmt);
	vsnprintf(g_title_said, sizeof(g_title_said), fmt, ap);
	va_end(ap);
	g_title_good = 1;
}

static void title_go(int page, int at)
{
	g_title_page = page;
	g_title_at = at;
	g_title_top = at >= PAGE_ROWS ? at - PAGE_ROWS + 1 : 0;
	g_mate_doomed = -1;
	g_hc_doomed = 0;
	g_visit_doomed = g_visit_force = -1;
}

static void title_xchars(u32 down)
{
	char f[64];

	if (down & KEY_B) {
		title_go(TITLE_MENU, 3);
		return;
	}
	if (!(down & KEY_A) || !g_nxchars)
		return;
	g_xchar = g_title_at;
	snprintf(f, sizeof(f), "\"do\":\"squad\",\"char\":%d",
		 g_xchars[g_xchar].id);
	if (!xifo("Reading the squad...", f))
		return;
	read_squad();
	g_title_said[0] = 0;
	if (g_squad_online)
		said_good("%s is in the world: changes wait until it logs out.",
			  g_xchars[g_xchar].name);
	title_go(TITLE_SQUAD, 0);
}

static void title_squad(u32 down)
{
	if (down & KEY_B) {
		title_go(TITLE_XCHARS, g_xchar);
		return;
	}
	if (!(down & KEY_A))
		return;
	g_title_said[0] = 0;
	if (g_title_at < g_nmates) {
		g_mate = g_mates[g_title_at];
		title_go(TITLE_MATE, 0);
		return;
	}
	g_nm_name[0] = 0;
	g_nm_job = next_job(0, 1, g_jobs_open, 0);
	g_nm_level = g_mate_level_top > 0 ? g_mate_level_top : 1;
	title_go(TITLE_MATE_NEW, 0);
}

/* Left and Right on a mate's page: its choices, kept until saved */
static void mate_change(int step)
{
	struct mate *m = &g_mate;
	u32 ok = g_jobs_open | m->fated;

	switch (g_title_at) {
	case MATE_MJOB:
		m->mjob = next_job(m->mjob, step, ok, 0);
		break;
	case MATE_SJOB:
		m->sjob = next_job(m->sjob, step, ok & ~(1u << m->mjob), 1);
		break;
	case MATE_ROLE:
		m->role = (m->role + step + 5) % 5;
		break;
	case MATE_MODE:
		m->mode = (m->mode + step + 3) % 3;
		break;
	case MATE_RACE:
		if (!m->fixed)
			m->race = (m->race - 1 + 8 + step) % 8 + 1;
		break;
	case MATE_FACE:
		if (!m->fixed)
			m->face = (m->face + 16 + step) % 16;
		break;
	default:
		break;
	}
}

/* A on a mate's page, on a row that asks the service */
static void mate_do(void)
{
	struct mate m = g_mate;
	char name[16], quoted[24];

	switch (g_title_at) {
	case MATE_SAVE:
		if (!squad_ask(
			    "Saving...",
			    "\"do\":\"mate_jobs\",\"mate\":%d,\"mjob\":%d,\"sjob\":%d",
			    m.id, m.mjob, m.sjob) ||
		    !squad_ask(
			    "Saving...",
			    "\"do\":\"mate_behavior\",\"mate\":%d,\"role\":\"%s\",\"mode\":\"%s\"",
			    m.id, g_roles[m.role], g_modes[m.mode]))
			return;
		said_good("%s's jobs, role and mode are saved.", m.name);
		break;
	case MATE_LOOK:
		if (m.fixed)
			return;
		if (g_mate_doomed != MATE_LOOK) {
			g_mate_doomed = MATE_LOOK;
			return;
		}
		if (!squad_ask(
			    "Saving...",
			    "\"do\":\"mate_look\",\"mate\":%d,\"race\":%d,\"face\":%d",
			    m.id, m.race, m.face))
			return;
		said_good("%s's look is set.", m.name);
		break;
	case MATE_RENAME:
		snprintf(name, sizeof(name), "%s", m.name);
		if (!type_name(name, sizeof(name)))
			return;
		json_string(quoted, sizeof(quoted), name);
		if (!squad_ask("Saving...",
			       "\"do\":\"mate_rename\",\"mate\":%d,\"name\":%s",
			       m.id, quoted))
			return;
		said_good("%s is now %s.", m.name, name);
		break;
	case MATE_DELETE:
		if (g_mate_doomed != MATE_DELETE) {
			g_mate_doomed = MATE_DELETE;
			return;
		}
		if (!squad_ask("Deleting...",
			       "\"do\":\"mate_delete\",\"mate\":%d", m.id))
			return;
		said_good("%s left the squad.", m.name);
		title_go(TITLE_SQUAD, 0);
		return;
	default:
		return;
	}
	g_mate_doomed = -1;
	if (!mate_again())
		title_go(TITLE_SQUAD, 0);
}

static void title_mate(u32 down)
{
	if (down & KEY_B) {
		int k = 0;

		for (int i = 0; i < g_nmates; ++i)
			if (g_mates[i].id == g_mate.id)
				k = i;
		title_go(TITLE_SQUAD, k);
	} else if (down & (KEY_DLEFT | KEY_DRIGHT)) {
		mate_change(down & KEY_DLEFT ? -1 : 1);
	} else if (down & KEY_A) {
		g_title_said[0] = 0;
		mate_do();
	}
}

static void title_mate_new(u32 down)
{
	char quoted[24];
	int step = down & KEY_DLEFT ? -1 : 1;
	int top = g_mate_level_top > 0 ? g_mate_level_top : 1;

	if (down & KEY_B) {
		title_go(TITLE_SQUAD, g_nmates);
	} else if (down & (KEY_DLEFT | KEY_DRIGHT) && g_title_at == NM_JOB) {
		g_nm_job = next_job(g_nm_job, step, g_jobs_open, 0);
	} else if (down & (KEY_DLEFT | KEY_DRIGHT) && g_title_at == NM_LEVEL) {
		g_nm_level = (g_nm_level - 1 + top + step) % top + 1;
	} else if (down & KEY_A && g_title_at == NM_NAME) {
		g_title_said[0] = 0;
		type_name(g_nm_name, sizeof(g_nm_name));
	} else if (down & KEY_A && g_title_at == NM_GO) {
		g_title_good = 0;
		if (!g_nm_name[0]) {
			snprintf(g_title_said, sizeof(g_title_said),
				 "Type a name first.");
			return;
		}
		json_string(quoted, sizeof(quoted), g_nm_name);
		if (!squad_ask(
			    "Making the squad mate...",
			    "\"do\":\"mate_new\",\"name\":%s,\"job\":%d,\"level\":%d",
			    quoted, g_nm_job, g_nm_level))
			return;
		said_good("%s joined the squad.", g_nm_name);
		title_go(TITLE_SQUAD, 0);
		for (int k = 0; k < g_nmates; ++k)
			if (!strcmp(g_mates[k].name, g_nm_name))
				title_go(TITLE_SQUAD, k);
	}
}

static void hc_read(void)
{
	const char *at = NULL;
	char o[512];

	g_nhcs = 0;
	if (!xifo("Reading the Hardcore characters...", "\"do\":\"hc_list\""))
		return;
	while (g_nhcs < (int)ARRAY_SIZE(g_hcs) &&
	       json_each(g_xreply, "hardcore", &at, o, sizeof(o))) {
		struct hc_char *c = &g_hcs[g_nhcs++];

		memset(c, 0, sizeof(*c));
		json_str(o, "name", c->name, sizeof(c->name));
		json_str(o, "mode", c->mode, sizeof(c->mode));
		json_str(o, "job", c->job, sizeof(c->job));
		json_str(o, "survived", c->survived, sizeof(c->survived));
		c->level = jint(o, "level");
		c->dead = json_true(o, "dead");
	}
}

/* Begin: a Randomized character made now, or a name marked for a mode */
static void hardcore_go(void)
{
	char quoted[24], name[16], race[16], nation[16], err[300];

	g_title_good = 0;
	if (!g_hc_name[0]) {
		snprintf(g_title_said, sizeof(g_title_said),
			 "Type a name first.");
		return;
	}
	/* Steel and Silver are not modes to pick by accident */
	if ((g_hc_mode == 2 || g_hc_mode == 3) && !g_hc_doomed) {
		g_hc_doomed = 1;
		return;
	}
	g_hc_doomed = 0;
	json_string(quoted, sizeof(quoted), g_hc_name);
	snprintf(err, sizeof(err),
		 "\"do\":\"hc_create\",\"mode\":%d,\"name\":%s,\"perma\":%s",
		 g_hc_mode, quoted, g_hc_perma ? "true" : "false");
	if (!xifo("Asking Fate...", err))
		return;
	json_str(g_xreply, "name", name, sizeof(name));
	if (json_true(g_xreply, "made")) {
		json_str(g_xreply, "race", race, sizeof(race));
		json_str(g_xreply, "nation", nation, sizeof(nation));
		log_line("Randomized %s: %s, %s\n", name, race, nation);
		title_draw("Reading the characters again...");
		if (!net_signin_again(&g_login, err, sizeof(err)))
			log_line("not signed in again: %s\n", err);
		said_good("Fate made %s: %s, from %s.", name, race, nation);
	} else {
		said_good(
			jint(g_xreply, "char") ?
				"%s becomes %s at its next login." :
				"%s becomes %s at its first login: make it with Create character.",
			name, g_hc_modes[g_hc_mode]);
	}
	g_hc_name[0] = 0;
	hc_read();
}

static void title_hardcore(u32 down)
{
	int step = down & KEY_DLEFT ? -1 : 1;

	if (down & (KEY_DLEFT | KEY_DRIGHT))
		g_hc_doomed = 0;
	if (down & KEY_B) {
		title_go(TITLE_MENU, 4);
	} else if (down & (KEY_DLEFT | KEY_DRIGHT) && g_title_at == HC_MODE) {
		g_hc_mode = (g_hc_mode - 1 + 4 + step) % 4 + 1;
	} else if (down & (KEY_DLEFT | KEY_DRIGHT) && g_title_at == HC_PERMA &&
		   g_hc_mode == 4) {
		g_hc_perma = !g_hc_perma;
	} else if (down & KEY_A && g_title_at == HC_NAME) {
		g_title_said[0] = 0;
		type_name(g_hc_name, sizeof(g_hc_name));
	} else if (down & KEY_A && g_title_at == HC_GO) {
		hardcore_go();
	}
}

static int visit_read(void)
{
	const char *at = NULL;
	char o[512];

	if (!xifo("Reading the visits...", "\"do\":\"visits\""))
		return 0;
	g_nvisits = 0;
	while (g_nvisits < (int)ARRAY_SIZE(g_visits) &&
	       json_each(g_xreply, "visits", &at, o, sizeof(o))) {
		struct visit *v = &g_visits[g_nvisits++];

		memset(v, 0, sizeof(*v));
		v->id = jint(o, "char");
		v->arrived = json_true(o, "arrived");
		v->take_back = json_true(o, "take_back");
		json_str(o, "name", v->name, sizeof(v->name));
		json_str(o, "world", v->world, sizeof(v->world));
		json_str(o, "address", v->address, sizeof(v->address));
		json_str(o, "login", v->login, sizeof(v->login));
		json_str(o, "password", v->password, sizeof(v->password));
		json_str(o, "fingerprint", v->pin, sizeof(v->pin));
	}
	at = NULL;
	g_nfriends = 0;
	while (g_nfriends < (int)ARRAY_SIZE(g_friends) &&
	       json_each(g_xreply, "friends", &at, o, sizeof(o)))
		json_str(o, "name", g_friends[g_nfriends++],
			 sizeof(g_friends[0]));
	at = NULL;
	g_nworlds = 0;
	while (g_nworlds < (int)ARRAY_SIZE(g_worlds) &&
	       json_each(g_xreply, "worlds", &at, o, sizeof(o))) {
		json_str(o, "name", g_worlds[g_nworlds].name,
			 sizeof(g_worlds[0].name));
		json_str(o, "state", g_worlds[g_nworlds].state,
			 sizeof(g_worlds[0].state));
		g_worlds[g_nworlds++].up = json_true(o, "up");
	}
	if (g_vi_from > vi_code_at())
		g_vi_from = vi_code_at();
	if (g_vi_char >= g_nxchars)
		g_vi_char = 0;
	memset(o, 0, sizeof(o));
	return 1;
}

/* the profile a visit plays with: "<character> @ <world>" */
static int visit_profile(const struct visit *v)
{
	char label[sizeof(g_profiles[0].label)];

	snprintf(label, sizeof(label), "%.15s @ %.13s", v->name, v->world);
	for (int k = 0; k < g_nprofiles; ++k)
		if (!strcmp(g_profiles[k].label, label))
			return k;
	return -1;
}

/*
 * Plays a visit: a profile for the friend's world, with the home
 * profile's versions and data set and the guest sign-in the host gave,
 * signed in to at once
 */
static void visit_play(const struct visit *v)
{
	struct net_profile p = g_profiles[g_profile];
	char path[64];
	int k = visit_profile(v);

	if (!v->arrived) {
		snprintf(g_title_said, sizeof(g_title_said),
			 "%s has not arrived there yet.", v->name);
		return;
	}
	if (k < 0 && g_nprofiles >= NET_PROFILES) {
		snprintf(g_title_said, sizeof(g_title_said),
			 "No room for another profile: X twice forgets one.");
		return;
	}
	if (k < 0)
		k = g_nprofiles++;
	snprintf(p.label, sizeof(p.label), "%.15s @ %.13s", v->name, v->world);
	snprintf(p.server, sizeof(p.server), "%s", v->address);
	snprintf(p.pin, sizeof(p.pin), "%s", v->pin);
	/* a visit from a visit still has the first world as its home */
	if (!p.home[0])
		snprintf(p.home, sizeof(p.home), "%s",
			 g_profiles[g_profile].server);
	p.character = 0;
	g_profiles[k] = p;
	net_account_path(k, path, sizeof(path));
	account_save(path, v->login, v->password);
	net_profiles_save(g_profiles, g_nprofiles);
	log_line("profile %s for a visit, at %s\n", p.label, p.server);
	g_title_page = TITLE_PROFILES;
	g_title_at = k;
	g_title_top = k >= PAGE_ROWS ? k - PAGE_ROWS + 1 : 0;
	g_title_auto = 1;
}

/*
 * A visit over: its profile is forgotten, and the character is listed
 * again, which takes a new sign-in (net_signin_again)
 */
static void visit_over(const struct visit *v)
{
	char err[300];
	int k = visit_profile(v);

	if (k >= 0) {
		forget_profile(k);
		if (k < g_profile)
			--g_profile;
	}
	title_draw("Reading the characters again...");
	if (!net_signin_again(&g_login, err, sizeof(err)))
		log_line("not signed in again: %s\n", err);
	xifo_chars();
	visit_read();
	title_go(TITLE_VISIT, 0);
	said_good("%s is home.", v->name);
}

/* an invite code on the system keyboard: a long one or a short one */
static int type_code(void)
{
	SwkbdState kb;
	char typed[sizeof(g_vi_code)];

	swkbdInit(&kb, SWKBD_TYPE_NORMAL, 2, (int)sizeof(typed) - 1);
	swkbdSetHintText(&kb, "XIFO1-... or a short code");
	swkbdSetInitialText(&kb, g_vi_code);
	g_touch_held = 1;
	if (swkbdInputText(&kb, typed, sizeof(typed)) != SWKBD_BUTTON_CONFIRM)
		return 0;
	snprintf(g_vi_code, sizeof(g_vi_code), "%s", typed);
	return g_vi_code[0] != 0;
}

static void visit_type_code(void)
{
	if (type_code())
		g_vi_from = vi_code_at();
}

/*
 * Co-op's Join, in game: a code typed or scanned, then a logout. The
 * sign-in menu signs in again and opens Visit a world with it, as a
 * visit starts from there.
 */
static void co_join(int scan)
{
	char text[sizeof(g_vi_code)];

	if (!g_net || !g_zone.logged_in || g_logout_ms)
		return;
	if (scan) {
		if (!qr_scan(text, sizeof(text)) || !text[0]) {
			show_main();
			return;
		}
		snprintf(g_vi_code, sizeof(g_vi_code), "%s", text);
	} else if (!type_code()) {
		return;
	}
	g_join_next = 1;
	g_join_char = g_login.character;
	xi_zone_logout(&g_zone);
	g_logout_ms = osGetTime();
	log_line("logging out to visit a world\n");
	say_long("Logging out, then Visit a world. Move to cancel.");
	show_main();
}

/* after Co-op's Join: signed in again, the Visit page with the code */
static void join_visit(void)
{
	g_title_at = g_profile;
	title_sign_in();
	if (g_title_page != TITLE_MENU || !g_xifo || !xifo_chars() ||
	    !visit_read())
		return;
	g_vi_from = vi_code_at();
	for (int k = 0; k < g_nxchars; ++k)
		if ((u32)g_xchars[k].id == g_join_char)
			g_vi_char = k;
	title_go(TITLE_VISIT, g_nvisits + VI_GO);
}

/*
 * Travel: the service packs the character and hands it to the friend's
 * world. An open world may ask for a visiting name or its password.
 */
static void visit_travel(void)
{
	char f[700], code[300], pw[64] = "", q[140], alias[16] = "", word[16];
	const char *v;
	struct visit got;
	int n;

	if (!g_nxchars)
		return;
	if (g_vi_from >= vi_code_at() && !g_vi_code[0]) {
		snprintf(g_title_said, sizeof(g_title_said),
			 "Type or scan your friend's invite first.");
		return;
	}
	if (g_vi_from >= g_nfriends && g_vi_from < vi_code_at() &&
	    !g_worlds[g_vi_from - g_nfriends].up) {
		snprintf(g_title_said, sizeof(g_title_said), "%s: %s.",
			 g_worlds[g_vi_from - g_nfriends].name,
			 g_worlds[g_vi_from - g_nfriends].state);
		return;
	}
	for (int tries = 0;; ++tries) {
		n = snprintf(f, sizeof(f), "\"do\":\"visit_start\",\"char\":%d",
			     g_xchars[g_vi_char].id);
		if (g_vi_from < g_nfriends) {
			n += snprintf(f + n, sizeof(f) - (size_t)n,
				      ",\"friend\":%d", g_vi_from);
		} else if (g_vi_from < vi_code_at()) {
			n += snprintf(f + n, sizeof(f) - (size_t)n,
				      ",\"world\":%d", g_vi_from - g_nfriends);
		} else {
			json_string(code, sizeof(code), g_vi_code);
			n += snprintf(f + n, sizeof(f) - (size_t)n,
				      ",\"code\":%s", code);
		}
		if (alias[0])
			n += snprintf(f + n, sizeof(f) - (size_t)n,
				      ",\"alias\":\"%s\"", alias);
		if (pw[0]) {
			json_string(q, sizeof(q), pw);
			snprintf(f + n, sizeof(f) - (size_t)n,
				 ",\"world_password\":%s", q);
		}
		if (xifo("Travelling: up to a minute...", f))
			break;
		word[0] = 0;
		json_str(g_xreply, "code", word, sizeof(word));
		if (tries > 2)
			return;
		if (!strcmp(word, "name") && type_name(alias, sizeof(alias)))
			continue;
		if (!strcmp(word, "password") &&
		    type_text("The world's password", pw, sizeof(pw)))
			continue;
		return;
	}
	memset(pw, 0, sizeof(pw));
	memset(q, 0, sizeof(q));
	v = json_find(g_xreply, "visit");
	memset(&got, 0, sizeof(got));
	if (v) {
		got.arrived = json_true(v, "arrived");
		json_str(v, "name", got.name, sizeof(got.name));
		json_str(v, "world", got.world, sizeof(got.world));
		json_str(v, "address", got.address, sizeof(got.address));
		json_str(v, "login", got.login, sizeof(got.login));
		json_str(v, "password", got.password, sizeof(got.password));
		json_str(v, "fingerprint", got.pin, sizeof(got.pin));
	}
	said_good("%s has arrived in %s.", got.name, got.world);
	visit_play(&got);
	memset(&got, 0, sizeof(got));
}

static void visit_come_home(int k)
{
	struct visit v = g_visits[k];
	char f[96], word[16] = "";

	snprintf(f, sizeof(f), "\"do\":\"visit_home\",\"char\":%d%s", v.id,
		 g_visit_force == k ? ",\"force\":true" : "");
	g_visit_force = -1;
	if (!xifo("Coming home: up to a minute...", f)) {
		json_str(g_xreply, "code", word, sizeof(word));
		if (!strcmp(word, "holdings")) {
			g_visit_force = k;
			snprintf(g_title_said + strlen(g_title_said),
				 sizeof(g_title_said) - strlen(g_title_said),
				 " X again: come home without them.");
		}
		return;
	}
	visit_over(&v);
}

/* Y twice: back as the character was before, or its last copy */
static void visit_take_back(int k)
{
	struct visit v = g_visits[k];
	char f[96];

	if (g_visit_doomed != k) {
		g_visit_doomed = k;
		return;
	}
	g_visit_doomed = -1;
	snprintf(f, sizeof(f), "\"do\":\"%s\",\"char\":%d",
		 v.arrived ? "visit_take_back" : "visit_cancel", v.id);
	if (!xifo("Taking back...", f))
		return;
	visit_over(&v);
}

static void title_visit(u32 down)
{
	int k = g_title_at - g_nvisits, step = down & KEY_DLEFT ? -1 : 1;
	char text[sizeof(g_vi_code)];

	if (down & KEY_B) {
		title_go(TITLE_MENU, 5);
		return;
	}
	if (k < 0) {
		if (down & KEY_A)
			visit_play(&g_visits[g_title_at]);
		else if (down & KEY_X)
			visit_come_home(g_title_at);
		else if (down & KEY_Y)
			visit_take_back(g_title_at);
		return;
	}
	if (down & (KEY_DLEFT | KEY_DRIGHT)) {
		if (k == VI_FROM)
			g_vi_from = (g_vi_from + step + vi_code_at() + 1) %
				    (vi_code_at() + 1);
		else if (k == VI_CHAR && g_nxchars)
			g_vi_char = (g_vi_char + step + g_nxchars) % g_nxchars;
	} else if (k == VI_FROM && down & KEY_A) {
		visit_type_code();
	} else if (k == VI_FROM && down & KEY_Y) {
		title_draw("Point the outer camera at the invite.  B: cancel");
		if (qr_scan(text, sizeof(text))) {
			snprintf(g_vi_code, sizeof(g_vi_code), "%s", text);
			g_vi_from = vi_code_at();
		}
	} else if (k == VI_GO && down & KEY_A) {
		g_title_said[0] = 0;
		visit_travel();
	}
}

static void title_xifo(u32 down)
{
	switch (g_title_page) {
	case TITLE_XCHARS:
		title_xchars(down);
		break;
	case TITLE_SQUAD:
		title_squad(down);
		break;
	case TITLE_MATE:
		title_mate(down);
		break;
	case TITLE_MATE_NEW:
		title_mate_new(down);
		break;
	case TITLE_VISIT:
		title_visit(down);
		break;
	default:
		title_hardcore(down);
		break;
	}
}

static void title_menu(u32 down)
{
	if (down & KEY_B) {
		g_title_page = TITLE_PROFILES;
		g_title_at = g_profile;
		g_title_top = 0;
		return;
	}
	if (!(down & KEY_A))
		return;
	g_title_said[0] = 0;
	g_title_top = 0;
	if (g_title_at == 1) {
		g_title_page = TITLE_CREATE;
		g_title_at = 0;
		return;
	}
	if (g_title_at == 3) {
		if (xifo_chars())
			title_go(TITLE_XCHARS, 0);
		return;
	}
	if (g_title_at == 4) {
		hc_read();
		title_go(TITLE_HARDCORE, 0);
		return;
	}
	if (g_title_at == 5) {
		if (xifo_chars() && visit_read())
			title_go(TITLE_VISIT, 0);
		return;
	}
	g_title_deleting = g_title_at == 2;
	g_title_doomed = -1;
	g_title_page = TITLE_CHARS;
	g_title_at = g_profiles[g_profile].character;
	if (g_title_at >= g_login.ncharacters)
		g_title_at = 0;
}

/* character k deleted: the profile's own character still the same one */
static void title_delete(int k)
{
	char err[300], name[16];
	int *own = &g_profiles[g_profile].character;

	snprintf(name, sizeof(name), "%s", g_login.characters[k].name);
	title_draw("Deleting...");
	g_title_good = xi_char_delete(&g_login, k, err, sizeof(err));
	if (!g_title_good) {
		snprintf(g_title_said, sizeof(g_title_said), "%s", err);
		return;
	}
	snprintf(g_title_said, sizeof(g_title_said), "%s was deleted.", name);
	log_line("character %s deleted\n", name);
	if (*own > k || *own >= g_login.ncharacters)
		*own = *own > 0 ? *own - 1 : 0;
	net_profiles_save(g_profiles, g_nprofiles);
	g_title_at = 0;
	g_title_top = 0;
}

/* the characters page: 1 once in the world */
static int title_chars(u32 down)
{
	char err[300];
	int n = g_login.ncharacters;

	if (down & (KEY_DUP | KEY_DDOWN))
		g_title_doomed = -1;
	if (down & KEY_B) {
		g_title_page = TITLE_MENU;
		g_title_at = g_title_deleting ? 2 : 0;
		g_title_top = 0;
	} else if (g_title_deleting && down & KEY_A && n) {
		if (g_title_doomed == g_title_at) {
			g_title_doomed = -1;
			title_delete(g_title_at);
		} else {
			g_title_doomed = g_title_at;
		}
	} else if (down & KEY_Y && n) {
		g_profiles[g_profile].character = g_title_at;
		net_profiles_save(g_profiles, g_nprofiles);
	} else if (down & KEY_A && n) {
		title_draw("Entering the world...");
		if (net_enter(&g_login, &g_zone, &g_huffman, g_title_at, err,
			      sizeof(err))) {
			g_zone.unity_chat_on = (u8)g_unity_chat;
			g_profiles[g_profile].character = g_title_at;
			return 1;
		}
		g_title_good = 0;
		snprintf(g_title_said, sizeof(g_title_said), "%s", err);
		g_title_page = TITLE_PROFILES;
		g_title_at = g_profile;
	}
	return 0;
}

/* Create this character: on to the characters page with it picked */
static void title_create_go(void)
{
	char err[300];

	if (!g_new.name[0]) {
		g_title_good = 0;
		snprintf(g_title_said, sizeof(g_title_said),
			 "Type a name first.");
		return;
	}
	title_draw("Creating the character...");
	g_title_good = xi_char_create(&g_login, &g_new, err, sizeof(err));
	if (!g_title_good) {
		snprintf(g_title_said, sizeof(g_title_said), "%s", err);
		return;
	}
	log_line("made %s: race %d face %d%c size %d job %d nation %d\n",
		 g_new.name, g_new.race, g_new.face + 1, 'A' + g_new.hair,
		 g_new.size, g_new.job, g_new.nation);
	snprintf(g_title_said, sizeof(g_title_said), "%s was made.",
		 g_new.name);
	g_title_page = TITLE_CHARS;
	g_title_deleting = 0;
	g_title_at = g_title_top = 0;
	for (int k = 0; k < g_login.ncharacters; ++k)
		if (!strcmp(g_login.characters[k].name, g_new.name))
			g_title_at = k;
	g_new.name[0] = 0;
}

static void title_create(u32 down)
{
	if (down & KEY_B) {
		g_title_page = TITLE_MENU;
		g_title_at = 1;
		g_title_top = 0;
	} else if (down & (KEY_DLEFT | KEY_DRIGHT)) {
		new_change(g_title_at, down & KEY_DLEFT ? -1 : 1);
	} else if (down & KEY_A && g_title_at == NEW_NAME) {
		g_title_good = 0;
		g_title_said[0] = 0;
		type_name(g_new.name, sizeof(g_new.name));
	} else if (down & KEY_A && g_title_at == NEW_GO) {
		title_create_go();
	}
}

static int title_pages(void);

/* the sign-in pages: 1 signed in to a character, 0 offline, -1 quit */
static int title_screen(void)
{
	int r;

	g_pol = 1;
	r = title_pages();
	g_pol = 0;
	title_scene_end();
	/* the zone's own music from here */
	audio_music(0);
	return r;
}

static int title_pages(void)
{
	g_nprofiles = net_profiles(g_profiles, NET_PROFILES);
	g_title_page = TITLE_PROFILES;
	g_title_at = g_title_top = 0;
	if (g_join_next) {
		g_join_next = 0;
		join_visit();
	}
	while (aptMainLoop()) {
		u32 down;

		hidScanInput();
		down = keys_down();
		/* a profile just scanned, signed in to as A would */
		if (g_title_auto) {
			down = KEY_A;
			g_title_auto = 0;
		}
		if (down & KEY_START)
			return -1;
		list_move(down, title_rows(), PAGE_ROWS, &g_title_at,
			  &g_title_top);
		if (down & (KEY_DUP | KEY_DDOWN)) {
			g_forget = -1;
			g_mate_doomed = -1;
			g_hc_doomed = 0;
			g_visit_doomed = g_visit_force = -1;
		}
		if (g_title_page == TITLE_PROFILES) {
			if (!title_profiles(down))
				return 0;
		} else if (g_title_page == TITLE_MENU) {
			title_menu(down);
		} else if (g_title_page == TITLE_CHARS) {
			if (title_chars(down))
				return 1;
		} else if (g_title_page == TITLE_CREATE) {
			title_create(down);
		} else {
			title_xifo(down);
		}
		title_draw("");
	}
	return -1;
}

/*
 * Photo mode (the Main Menu's): a free camera within PHOTO_REACH of us,
 * kept out of walls, and the top screen without the HUD, names or
 * cursor. A saves the top screen as a BMP in PHOTO_DIR (each eye's with
 * 3D on), X sends an emote, Y hides the bottom screen's text, START
 * leaves. Our character stands still, and nothing is sent as the camera
 * moves.
 */
#define PHOTO_REACH 20.0f
#define PHOTO_SPEED 4.0f
#define PHOTO_DIR "sdmc:/3ds/xinet/photos"
enum { PHOTO_OFF, PHOTO_ON, PHOTO_BARE };
static int g_photo, g_photo_list, g_photo_at, g_photo_top;
static int g_photo_shot; /* a picture asked for, taken next frame */
static char g_photo_said[64];

static void photo_show(void)
{
	char keys[64];
	float y = 40;

	if (!g_ui)
		return;
	if (g_photo_list) {
		page_list("Emotes", "", emote_count(), g_photo_at, g_photo_top,
			  emote_row, "", "A: at the target  B: back");
		ui_show(1);
		return;
	}
	backdrop(g_photo == PHOTO_BARE ? "" : "Photo Mode", "");
	if (g_photo == PHOTO_ON) {
		static const char *const lines[] = {
			"Circle pad: move  C-stick: turn",
			"L: down  R: up",
			"A: take a picture",
			"X: emotes  Y: hide this",
			"START: leave",
		};

		for (size_t i = 0; i < ARRAY_SIZE(lines); ++i, y += 18) {
			snprintf(keys, sizeof(keys), "%s",
				 keys_named(lines[i]));
			ui_print(12, y, keys, UI_WHITE);
		}
		ui_print(12, y + 10, g_photo_said, UI_GOLD);
	}
	ui_show(1);
}

static void photo_begin(void)
{
	g_photo = PHOTO_ON;
	g_photo_list = 0;
	g_photo_said[0] = 0;
	log_line("photo mode\n");
	photo_show();
}

static void photo_end(void)
{
	g_photo = PHOTO_OFF;
	g_photo_shot = 0;
	g_tab_dirty = 1;
	log_line("photo mode left\n");
}

/* the free camera, as move() moves it, kept near us and out of walls */
static void photo_move(float dt)
{
	circlePosition cp, cs;
	u32 held = keys_held();
	float f[3], to[3], step = PHOTO_SPEED * dt, look = 1.6f * dt, d2 = 0;

	hidCircleRead(&cp);
	cstick_read(&cs);
	if (abs(cs.dx) > 15)
		g_yaw += look * cs.dx / 150.0f;
	if (abs(cs.dy) > 15)
		g_pitch += look * cs.dy / 150.0f;
	g_pitch = fmaxf(-1.5f, fminf(1.5f, g_pitch));
	forward(f);
	memcpy(to, g_pos, sizeof(to));
	if (abs(cp.dy) > 15)
		for (int i = 0; i < 3; ++i)
			to[i] += f[i] * step * cp.dy / 150.0f;
	if (abs(cp.dx) > 15) {
		to[0] += cosf(g_yaw) * step * cp.dx / 150.0f;
		to[2] -= sinf(g_yaw) * step * cp.dx / 150.0f;
	}
	if (held & KEY_R)
		to[1] += g_up * step;
	if (held & KEY_L)
		to[1] -= g_up * step;
	for (int i = 0; i < 3; ++i)
		d2 += (to[i] - g_me[i]) * (to[i] - g_me[i]);
	if (d2 > PHOTO_REACH * PHOTO_REACH ||
	    (col_ready() && col_ray(g_pos, to, 1) < 1.0f) ||
	    (to[1] - ground(to[0], to[1], to[2])) * g_up < CLEAR)
		return;
	memcpy(g_pos, to, sizeof(to));
}

/*
 * fb, a top screen as the display transfer writes it (240 high columns
 * of BGR, from the bottom up, left to right), as a 400x240 BMP
 */
static int photo_write(const u8 *fb, const char *path)
{
	static const u8 head[54] = {
		'B', 'M', 0x36, 0x65, 0x04, 0, 0, 0,   0, 0, 54, 0, 0, 0,  40,
		0,   0,	  0,	0x90, 0x01, 0, 0, 240, 0, 0, 0,	 1, 0, 24, 0,
	};
	u8 row[400 * 3];
	FILE *f = fopen(path, "wb");
	int ok;

	if (!f)
		return 0;
	ok = fwrite(head, 1, sizeof(head), f) == sizeof(head);
	for (int y = 0; ok && y < 240; ++y) {
		for (int x = 0; x < 400; ++x)
			memcpy(row + x * 3, fb + (x * 240 + y) * 3, 3);
		ok = fwrite(row, 1, sizeof(row), f) == sizeof(row);
	}
	return fclose(f) == 0 && ok;
}

/*
 * The top screen as it shows (a frame of photo mode, so without the
 * HUD), from its framebuffer: each eye's with 3D on. The GPU's own copy
 * of the render target came back empty in Azahar.
 */
static void photo_take(int stereo)
{
	char path[96], stamp[32];
	time_t now = time(NULL);
	int saved = 0;

	g_photo_shot = 0;
	mkdir(PHOTO_DIR, 0777);
	strftime(stamp, sizeof(stamp), "%Y%m%d_%H%M%S", localtime(&now));
	for (int k = 0; k <= stereo; ++k) {
		const u8 *fb = gfxGetFramebuffer(
			GFX_TOP, k ? GFX_RIGHT : GFX_LEFT, NULL, NULL);

		snprintf(path, sizeof(path), "%s/%s%s.bmp", PHOTO_DIR, stamp,
			 k ? "_right" : "");
		saved += fb && photo_write(fb, path);
	}
	snprintf(g_photo_said, sizeof(g_photo_said), "%s %s.bmp",
		 saved ? "Saved" : "Could not save", stamp);
	log_line("photo %s: %d saved\n", stamp, saved);
	photo_show();
}

static void photo_keys(u32 down)
{
	if (g_photo_list) {
		int t = g_target >= 0 ? g_target : g_zone.self_index;
		u32 id = g_target >= 0 ? g_zone.entity[t].id :
					 g_login.character;

		list_move(down, emote_count(), PAGE_ROWS, &g_photo_at,
			  &g_photo_top);
		if (down & KEY_A)
			emote_send(&g_zone, g_photo_at, id, (u16)t,
				   g_zone.stats.job);
		if (down & (KEY_A | KEY_B))
			g_photo_list = 0;
		if (down)
			photo_show();
		return;
	}
	if (down & KEY_A)
		g_photo_shot = 1;
	if (down & KEY_X)
		g_photo_list = 1;
	if (down & KEY_Y)
		g_photo = g_photo == PHOTO_ON ? PHOTO_BARE : PHOTO_ON;
	if (down & (KEY_X | KEY_Y))
		photo_show();
}

/*
 * The data set's tables: names, descriptions, gear, item icons and the
 * zone lines. Read after the first sign-in, and again when a later one
 * plays another set.
 */
static void load_tables(void)
{
	load_lines();
	load_names(&g_item_names, DATA_FILE("items.bin"));
	open_far_names(&g_item_one, DATA_FILE("items_one.bin"));
	open_far_names(&g_item_many, DATA_FILE("items_many.bin"));
	load_names(&g_spell_names, DATA_FILE("spells.bin"));
	load_names(&g_ability_names, DATA_FILE("abilities.bin"));
	load_names(&g_key_item_names, DATA_FILE("keyitems.bin"));
	load_names(&g_title_names, DATA_FILE("titles.bin"));
	load_names(&g_zone_names, DATA_FILE("zones.bin"));
	open_far_names(&g_item_descs, DATA_FILE("descs.bin"));
	load_names(&g_messages, DATA_FILE("messages.bin"));
	load_names(&g_sysmes, DATA_FILE("sysmes.bin"));
	load_names(&g_words, DATA_FILE("words.bin"));
	load_names(&g_statuses, DATA_FILE("statuses.bin"));
	load_names(&g_spell_descs, DATA_FILE("spelldescs.bin"));
	load_names(&g_merit_names, DATA_FILE("merits.bin"));
	load_names(&g_jp_names, DATA_FILE("jobpoints.bin"));
	load_names(&g_ability_descs, DATA_FILE("abilitydescs.bin"));
	g_spell_info =
		read_all(DATA_FILE("spellinfo.bin"), &g_spell_info_size, 0);
	g_ability_info =
		read_all(DATA_FILE("abilityinfo.bin"), &g_ability_info_size, 0);
	load_gear(DATA_FILE("equip.bin"));
	load_item_icons(DATA_FILE("item_icons.bin"));
	g_nlib = hb_lib_load(DATA_FILE("macrolib.txt"), g_lib, HB_LIB_MOST);
	lib_commands();
	log_line("tables read, %lu KB heap free\n", heap_free_kb());
}

static void free_tables(void)
{
	struct names *names[] = {
		&g_item_names,	   &g_spell_names,   &g_ability_names,
		&g_key_item_names, &g_title_names,   &g_zone_names,
		&g_messages,	   &g_sysmes,	     &g_words,
		&g_statuses,	   &g_spell_descs,   &g_merit_names,
		&g_jp_names,	   &g_ability_descs,
	};
	struct far_names *far[] = { &g_item_one, &g_item_many, &g_item_descs };

	for (size_t i = 0; i < ARRAY_SIZE(names); ++i) {
		free(names[i]->bin);
		memset(names[i], 0, sizeof(*names[i]));
	}
	for (size_t i = 0; i < ARRAY_SIZE(far); ++i) {
		if (far[i]->f)
			fclose(far[i]->f);
		memset(far[i], 0, sizeof(*far[i]));
	}
	free(g_spell_info);
	free(g_ability_info);
	g_spell_info = g_ability_info = NULL;
	g_spell_info_size = g_ability_info_size = 0;
	free(g_gear_bin);
	g_gear_bin = NULL;
	g_gear_row = 0;
	if (g_icon_file)
		fclose(g_icon_file);
	g_icon_file = NULL;
	free(g_icon_index);
	g_icon_index = NULL;
	g_nicons = 0;
	memset(g_icon_item, 0, sizeof(g_icon_item));
	memset(g_icon_used, 0, sizeof(g_icon_used));
	free(g_lines_bin);
	free(g_submaps_bin);
	g_lines_bin = g_submaps_bin = NULL;
	g_zlines = g_submaps = NULL;
	g_nzlines = g_nsubmaps = 0;
}

/*
 * Back to the sign-in menu, as before the first sign-in: the session
 * over and its characters let go. The zone's pack stays until the next
 * zone is read. 0 when the player quits there.
 */
static int back_to_title(void)
{
	char set[32];
	int r;

	session_end();
	g_logout_ms = 0;
	g_leave = 0;
	g_placed = 0;
	audio_music(0);
	log_line("back to the sign-in menu\n");
	/* the GPU done with the last frame, which drew the characters */
	title_draw("");
	gear_clear();
	furn_free();
	memset(g_player, 0, sizeof(g_player));
	memset(g_ridden, 0, sizeof(g_ridden));
	memset(g_rod, 0, sizeof(g_rod));
	g_pack_zone = -1;
	snprintf(set, sizeof(set), "%s", data_set_name());
	set_attributes();
	r = title_screen();
	if (r < 0)
		return 0;
	if (strcmp(set, data_set_name())) {
		free_tables();
		load_tables();
	}
	set_attributes();
	if (r == 1) {
		counts_again();
		set_tab(TAB_MAIN);
	} else {
		g_counts_kept = 0;
		gear_crowd();
	}
	return 1;
}

int main(void)
{
	bool fast = false;
	int geared, quit = 0;
	C3D_RenderTarget *target;
	u64 last = osGetTime();
	u32 frames = 0, cells = 0, batches = 0, tris = 0;
	float ms = 0.0f;
	/*
	 * ticks spent waiting to begin a frame, drawing it, ending it and
	 * posing the characters before it
	 */
	u64 part[4] = { 0 };
	/* the draw's: the world, names, the tab's page, top, bottom */
	u64 dpart[5] = { 0 }, top[3];
	C3D_Mtx proj, view;

	gfxInitDefault();
	/* the D-pad held in a menu: after a third of a second, 12 a second */
	hidSetRepeatParameters(20, 5);
	g_text = consoleInit(GFX_BOTTOM, NULL);
	/* the console the text goes to while the map shows: drawn nowhere */
	g_hidden = *g_text;
	g_hidden.frameBuffer = malloc(320 * 240 * sizeof(u16));
	APT_CheckNew3DS(&fast);
	if (fast)
		osSetSpeedupEnable(true);
	romfsInit();
	log_line("build %s\n", xi_build_id);
	set_start();
	log_line("audio: %s\n",
		 audio_open() ? "on" : "off (no sdmc:/3ds/dspfirm.cdc?)");
	log_line("sound effects: %s\n", audio_effects_queued() ?
						"on their own thread" :
						"played at once");
	config_load();
	hb_load(&g_hb, HOTBAR_FILE);
	/*
	 * A crowd's every draw carries up to 84 uniform vectors of bones:
	 * about 1.4 KB of commands each, past citro3d's default buffer.
	 */
	C3D_Init(4u << 20);
	aptHook(&g_apt_hook, on_apt, NULL);
	C3D_FrameRate((float)g_fps);
	C2D_Init(C2D_DEFAULT_MAX_OBJECTS);
	target = C3D_RenderTargetCreate(240, 400, GPU_RB_RGBA8,
					GPU_RB_DEPTH24_STENCIL8);
	C3D_RenderTargetSetOutput(target, GFX_TOP, GFX_LEFT,
				  DISPLAY_TRANSFER_FLAGS);
	/* linked to the screen by eyes(), while 3D is on */
	g_right = C3D_RenderTargetCreate(240, 400, GPU_RB_RGBA8,
					 GPU_RB_DEPTH24_STENCIL8);
	g_top = target;
	start_reader();
	start_rfx_reader();
	if (!load_shader() || (!load_pack("sdmc:/3ds/xizone/zone.xz3") &&
			       !load_pack("romfs:/zone.xz3"))) {
		printf("START quits\n");
		while (aptMainLoop()) {
			hidScanInput();
			if (keys_down() & KEY_START)
				break;
			gspWaitForVBlank();
		}
		goto out;
	}
	chars_load();
	anim_load();
	geared = gear_open();
	gear_room_hook(rfx_make_room);
	gear_kept_hook(kept_char);
	way_key_items(have_key_item);
	way_spells(may_cast);
	waygrid_start();
	log_line("gear %s, %lu models, %lu KB linear free, %lu KB heap free\n",
		 geared ? "open" : "not open", gear_models(),
		 (unsigned long)(linearSpaceFree() / 1024), heap_free_kb());
	if (geared) {
		/* the title screen in the game's art, or signing in at once */
		g_ui = ui_open(DATA_FILE("ui.pak"), g_u_proj, g_u_view, g_u_uv,
			       g_u_place);
		log_line("ui %s, %lu KB heap free\n",
			 g_ui ? "open" : "not open", heap_free_kb());
		if (g_ui && !tags_open(g_u_view, g_u_uv, g_u_place))
			log_line("names: no room for their texture\n");
		/* the title's pages are drawn with the vertices' layout */
		set_attributes();
		g_net = g_ui ? title_screen() : net_start();
		if (g_net < 0) {
			g_net = 0;
			quit = 1;
		}
		load_tables();
		/* after the reads, the GPU long done with the title's frames */
		ui_image_free(TITLE_LOGO);
		load_dust();
		load_effect_icons(DATA_FILE("status_icons.bin"));
		load_job_icons(DATA_FILE("jobicons.bin"));
		if (!g_net)
			gear_crowd();
		else
			set_tab(TAB_MAIN);
	}
	set_attributes();
	start_camera();

	while (aptMainLoop()) {
		u32 down;
		u64 now = osGetTime();
		float dt = (now - last) / 1000.0f;

		last = now;
		hidScanInput();
		down = keys_down();
		/*
		 * START logs out first, and a second START, or a server
		 * that does not answer, quits at once
		 */
		if (g_photo && down & KEY_START) {
			photo_end();
			down &= ~(u32)KEY_START;
		}
		if (down & KEY_START && !g_logout_ms &&
		    (!g_net || !g_zone.logged_in) && g_logout_title && g_ui &&
		    !quit) {
			if (!back_to_title())
				break;
			last = osGetTime();
			continue;
		}
		if (down & KEY_START) {
			if (!g_net || !g_zone.logged_in || g_logout_ms)
				break;
			xi_zone_logout(&g_zone);
			g_logout_ms = now;
			log_line("logging out\n");
			say_long("Logging out. Move to cancel, START to quit.");
			on_tab(TAB_MAIN);
			printf("\x1b[18;0Hlogging out: START quits now\x1b[K\n");
			on_tab(TAB_DEBUG);
		}
		if (quit)
			break;
		if (g_leave || (g_logout_ms && now - g_logout_ms > LOGOUT_MS)) {
			if (!(g_logout_title || g_join_next) || !g_ui ||
			    !back_to_title())
				break;
			last = osGetTime();
			continue;
		}
		/*
		 * The connection lost: A signs in again (once the box says
		 * so), as do the tries by themselves; B stays offline, X goes
		 * back to the sign-in menu
		 */
		if (g_lost && g_ui && down & KEY_X) {
			if (!back_to_title())
				break;
			last = osGetTime();
			continue;
		}
		if (g_lost) {
			if (g_signing)
				reconnect();
			else if (down & KEY_A ||
				 (g_retry_at && now >= g_retry_at))
				g_signing = 1;
			else if (down & KEY_B)
				g_lost = 0;
			down &= ~(KEY_A | KEY_B | KEY_X);
		}
		u64 mark[6];

		mark[0] = svcGetSystemTick();
		if (g_photo)
			photo_keys(down);
		else
			keys(down);
		g_dt = dt > 0.1f ? 0.1f : dt;
		play_due_sounds();
		hits_due();
		if (g_photo)
			photo_move(g_dt);
		else if (g_walking)
			walk(g_dt);
		else
			move(g_dt);

		/*
		 * The characters are posed before the frame begins, while the
		 * GPU still draws the last one.
		 */
		u64 t0 = svcGetSystemTick();

		camera(&proj, &view);
		if (g_net)
			net_frame(g_dt);
		rfx_take();
		mark[1] = svcGetSystemTick();
		stream_cells();
		mark[2] = svcGetSystemTick();
		if (g_chars_on)
			anim_pose(&proj, &view, g_dt);
		mark[3] = svcGetSystemTick();
		if (g_chars_on)
			gear_pose(&proj, &view, g_dt);
		u64 t1 = svcGetSystemTick();

		mark[4] = t0;
		mark[5] = t1;
		slow_frame(mark);
		perf_marks(mark);

		perf_begin();
		u64 t2 = svcGetSystemTick();

		C3D_Mtx left, right;
		int stereo = eyes(&left, &right);

		g_fog_sent = 0;
		render(target, stereo ? &left : &proj, &view, &cells, &batches,
		       &tris);
		u64 d0 = svcGetSystemTick();

		dpart[0] += d0 - t2;
		if (g_net && g_chars_on && !ev_camera_held() && !g_photo) {
			names(&view);
			draw_names(stereo ? &left : &proj, 0);
		} else {
			g_ntags = 0;
		}
		u64 d1 = svcGetSystemTick();

		dpart[1] += d1 - d0;

		/* the second eye moves nothing on: its effects step by 0 */
		if (stereo) {
			u32 eye_cells, eye_batches, eye_tris, ctris = g_ctris;
			float dt = g_dt;

			perf_split();
			g_dt = 0.0f;
			render(g_right, &right, &view, &eye_cells, &eye_batches,
			       &eye_tris);
			g_dt = dt;
			if (g_ntags)
				draw_names(&right, 1);
			tris += eye_tris;
			g_ctris += ctris;
			dpart[0] += svcGetSystemTick() - d1;
			d1 = svcGetSystemTick();
		}
		if (g_ui && g_net && tab_page(g_tab)) {
			static u32 cards_were;
			u32 now = cards_seen();

			if (now != cards_were)
				g_tab_dirty = 1;
			cards_were = now;
		}
		if (g_ui && g_net && g_tab_dirty && tab_page(g_tab) &&
		    !g_main && !g_menu && !g_hp_page && !g_ev_page && !g_shop &&
		    !g_bags && !g_mog && !g_trade_prompt && !g_invite_prompt &&
		    !g_res_prompt && !g_pf_prompt && !g_photo)
			show_tab_page();
		u64 d2 = svcGetSystemTick();

		dpart[2] += d2 - d1;
		synth_tick();
		/* Records' pages, as the server's answers come */
		if (g_ui && g_zone.roe_changes != g_roe_shown &&
		    (g_main == MAIN_ROE_SUBS || g_main == MAIN_ROE_OBJS ||
		     (g_main == MAIN_CHR_HOME && g_chr_kind == CHR_KINDS) ||
		     (g_main == MAIN_CHR_GUIDE && g_roe_id >= 0))) {
			int top = g_chr_top;

			g_roe_shown = g_zone.roe_changes;
			if (g_main == MAIN_CHR_GUIDE) {
				roe_guide(g_roe_id);
				g_chr_top = top;
			}
			show_main();
		}
		/* Status's pages, as what they show comes */
		if (g_ui && g_main == MAIN_STAT_ROWS &&
		    g_zone.status_changes != g_status_shown) {
			g_status_shown = g_zone.status_changes;
			show_main();
		}
		recasts_came();
		macro_tick();
		hotbar_job();
		/* the lists' recasts, each second they count down */
		if (g_ui && g_menu &&
		    (g_menu_list == DO_MAGIC || g_menu_list == DO_ABILITY) &&
		    osGetTime() / 1000 != g_recasts_shown) {
			g_recasts_shown = osGetTime() / 1000;
			show_menu();
		}
		/* the time, each second it shows */
		if (g_ui && g_main == MAIN_INFO_TEXT &&
		    !strcmp(g_info_title, "Current Time") &&
		    osGetTime() / 1000 != g_time_shown) {
			g_time_shown = osGetTime() / 1000;
			time_text();
			show_main();
		}
		/* the pages of what we hold and wear, as the server changes */
		if (g_ui &&
		    (g_main == MAIN_ITEMS || g_main == MAIN_WORN ||
		     g_main == MAIN_PICK || g_main == MAIN_SYNTH) &&
		    g_zone.bag_changes != g_bags_shown) {
			g_bags_shown = g_zone.bag_changes;
			show_main();
		}
		top[0] = top[1] = svcGetSystemTick();
		if (g_ui && g_net && g_placed && !g_photo) {
			hud();
			top[1] = svcGetSystemTick();
			ui_render_top(target);
			if (stereo)
				ui_render_top(g_right);
			g_comb = -1;
		} else if (g_ui && g_lost) {
			ui_screen(UI_TOP);
			ui_clear();
			lost_window();
			ui_screen(UI_BOTTOM);
			ui_render_top(target);
			if (stereo)
				ui_render_top(g_right);
			g_comb = -1;
		}
		if (g_tab == TAB_MAP && page_is_open())
			leave_map_for_page();
		top[2] = svcGetSystemTick();
		if (g_map && g_frame % MAP_EVERY == 0)
			render_map();
		u64 d3 = svcGetSystemTick();

		dpart[3] += d3 - d2;
		slow_top(d2, top, d3);
		if (ui_shown()) {
			ui_render();
			g_comb = -1;
		}
		fit_budget(tris + g_ctris, perf_need_ms());
		uncap_cells();
		perf_count(batches);
		u64 t3 = svcGetSystemTick();

		dpart[4] += t3 - d3;

		/* after the frame's drawing, which waits for it */
		if (g_photo_shot)
			photo_take(g_3d_on);
		perf_end();
		part[3] += t1 - t0;
		part[0] += t2 - t1;
		part[1] += t3 - t2;
		part[2] += svcGetSystemTick() - t3;
		ms += dt * 1000.0f;
		if (++frames == 30) {
			on_tab(TAB_DEBUG);
			printf("\x1b[2;0H%5.1f fps  %5.1f ms a frame\x1b[K\n"
			       "CPU %5.1f ms  GPU %5.1f ms\x1b[K\n"
			       "%lu cells, %lu draws, %lu triangles\x1b[K\n"
			       "draw distance %.0f, far models %.0f (%.0f%%)\x1b[K\n"
			       "speed %.0f, at %.1f %.1f %.1f\x1b[K\n"
			       "pose %.1f begin %.1f draw %.1f end %.1f\x1b[K\n"
			       "chars %s, far %s: %lu draws, %lu tris\x1b[K\n"
			       "\ntouch left: far on/off, right: distance\x1b[K\n",
			       1000.0f * frames / ms, ms / frames,
			       C3D_GetProcessingTime(), C3D_GetDrawingTime(),
			       cells, batches, tris, g_far, g_lod,
			       g_scale * 100.0f, g_speed, g_pos[0], g_pos[1],
			       g_pos[2],
			       part[3] * 1000.0f / SYSCLOCK_ARM11 / frames,
			       part[0] * 1000.0f / SYSCLOCK_ARM11 / frames,
			       part[1] * 1000.0f / SYSCLOCK_ARM11 / frames,
			       part[2] * 1000.0f / SYSCLOCK_ARM11 / frames,
			       g_chars_on ? "on" : "off",
			       anim_far_on ? "on" : "off", g_cdraws, g_ctris);
			log_line(
				"z%u %.1f fps, %lu cells %lu tris, scale %.2f, GPU %.1f, pose %.1f begin %.1f draw %.1f end %.1f ms, read %lu KB, %lu KB in, %lu KB linear, %lu KB heap free\n",
				g_pack_zone < 0 ? 0 : g_pack_zone,
				1000.0f * frames / ms, cells, tris, g_scale,
				C3D_GetDrawingTime(),
				part[3] * 1000.0f / SYSCLOCK_ARM11 / frames,
				part[0] * 1000.0f / SYSCLOCK_ARM11 / frames,
				part[1] * 1000.0f / SYSCLOCK_ARM11 / frames,
				part[2] * 1000.0f / SYSCLOCK_ARM11 / frames,
				(unsigned long)(g_asked_bytes >> 10),
				(unsigned long)(g_geo_bytes >> 10),
				(unsigned long)(linearSpaceFree() >> 10),
				heap_free_kb());
			log_line("  draw: world %.1f (%lu draws), ",
				 dpart[0] * 1000.0f / SYSCLOCK_ARM11 / frames,
				 (unsigned long)g_cdraws);
			log_line("names %.1f, page %.1f, ",
				 dpart[1] * 1000.0f / SYSCLOCK_ARM11 / frames,
				 dpart[2] * 1000.0f / SYSCLOCK_ARM11 / frames);
			log_line("top %.1f, bottom %.1f ms\n",
				 dpart[3] * 1000.0f / SYSCLOCK_ARM11 / frames,
				 dpart[4] * 1000.0f / SYSCLOCK_ARM11 / frames);
			{
				u32 made, kinds;

				gear_counts(&made, &kinds);
				log_line("  posed %lu of %lu characters, ",
					 (unsigned long)gear_posed(),
					 (unsigned long)made);
				log_line("%lu kinds, nearest not shown %.1f\n",
					 (unsigned long)kinds,
					 nearest_unshown());
			}
			{
				struct gear_heap h;

				gear_heap(&h);
				log_line(
					"  heap: frames %lu, %lu model races %lu, ",
					(unsigned long)(h.frames >> 10),
					(unsigned long)h.nmodels,
					(unsigned long)(h.models >> 10));
				log_line(
					"players' %lu KB, %lu at most in a block\n",
					(unsigned long)(h.players >> 10),
					(unsigned long)(heap_largest() >> 10));
			}
			perf_log(frames);
			log_music();
			memset(dpart, 0, sizeof(dpart));
			g_asked_bytes = 0;
			if (g_net) {
				printf(NET_STATUS, g_zone.zone,
				       g_players - g_dressed, g_dressed,
				       g_models_drawn, g_modelled, g_me_speed,
				       g_me_speed_base);
				show_health();
			}
			frames = 0;
			ms = 0.0f;
			memset(part, 0, sizeof(part));
		}
	}
	if (g_net) {
		log_counts(&g_zone);
		xi_zone_stop(&g_zone);
	}
out:
	free_pack();
	stop_reader();
	stop_rfx_reader();
	gear_stop();
	/* its threads, and the DSP, stopped before the C library ends */
	audio_close();
	log_close();
	C3D_Fini();
	romfsExit();
	gfxExit();
	return 0;
}
