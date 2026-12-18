/*
 * Part of zone_main.c, which includes it:
 * the Mog House, its furniture and gardening.
 */

static const struct xi_item *furn_item(int k)
{
	u16 at = g_furn_list[k];

	return &g_zone.bag[at >> 8][at & 0xff];
}

/* the cells a piece covers turned as its extra data says */
static void furn_size(const struct furn_entry *e, const u8 *ext, int *w, int *d)
{
	*w = ext[9] & 1 ? e->depth : e->width;
	*d = ext[9] & 1 ? e->width : e->depth;
}

/*
 * The next installed piece on our floor, but the one being placed, from
 * *at (0 for the first): 0 when there are no more
 */
static int furn_next(int *at, const struct xi_item **it,
		     const struct furn_entry **e)
{
	while (*at < 2 * XI_BAG_SLOTS) {
		int k = *at % XI_BAG_SLOTS;
		u8 bag = *at < XI_BAG_SLOTS ? MOG_SAFE : MOG_SAFE2;

		++*at;
		if (!k || (bag == g_lay.bag && k == g_lay.slot))
			continue;
		*it = &g_zone.bag[bag][k];
		if (!(*it)->id || !((*it)->ext[1] & FURN_INSTALLED) ||
		    ((*it)->ext[1] & FURN_UPSTAIRS) != !!g_zone.mog_upstairs)
			continue;
		*e = furn_entry((*it)->id);
		if (*e)
			return 1;
	}
	return 0;
}

/*
 * How high a piece for a table stands at its cell: on a surface piece
 * there, at its height (in tenths, as the server checks), else on the
 * floor
 */
static int furn_level(const struct furn_entry *e, const u8 *ext)
{
	const struct xi_item *it;
	const struct furn_entry *o;

	if (!(e->flags & FURN_ON_TABLE))
		return 0;
	for (int at = 0; furn_next(&at, &it, &o);) {
		int w, d;

		if (!(o->flags & FURN_SURFACE))
			continue;
		furn_size(o, it->ext, &w, &d);
		if (ext[6] >= it->ext[6] && ext[6] < it->ext[6] + w &&
		    ext[8] >= it->ext[8] && ext[8] < it->ext[8] + d)
			return o->height / 10;
	}
	return 0;
}

/*
 * Why the server would not take the piece where g_lay puts it, or NULL
 * when it would (LandSandBoat's 0x0FA checks): its cells on the floor's
 * grid, downstairs not the 8 by 18 cells in front of the door, no other
 * floor piece on them when it stands on the floor, and a wall place no
 * other piece hangs on. Gardening pots stay downstairs. The server
 * refuses without a word, so the viewer says why.
 */
static const char *furn_why(const struct furn_entry *e)
{
	const u8 *ext = g_lay.ext;
	int up = !!g_zone.mog_upstairs, w, d;
	const struct xi_item *it;
	const struct furn_entry *o;

	if (up && e->flags & FURN_POT)
		return "Gardening pots stay downstairs.";
	if (e->flags & FURN_WALL) {
		for (int at = 0; furn_next(&at, &it, &o);)
			if (o->flags & FURN_WALL && it->ext[6] == ext[6])
				return "Something hangs there already.";
		return NULL;
	}
	furn_size(e, ext, &w, &d);
	for (int x = ext[6]; x < ext[6] + w; ++x)
		for (int z = ext[8]; z < ext[8] + d; ++z)
			if (x >= 2 * g_furn.middle[up][0] ||
			    z >= 2 * g_furn.middle[up][1] ||
			    (!up && x >= 6 && x <= 13 && z <= 17))
				return "It cannot stand there.";
	if (ext[7])
		return NULL;
	for (int at = 0; furn_next(&at, &it, &o);) {
		int ow, od;

		if (o->flags & FURN_WALL || it->ext[7])
			continue;
		furn_size(o, it->ext, &ow, &od);
		if (ext[6] < it->ext[6] + ow && it->ext[6] < ext[6] + w &&
		    ext[8] < it->ext[8] + od && it->ext[8] < ext[8] + d)
			return "Another piece stands there.";
	}
	return NULL;
}

/* a piece not yet on this floor starts on the first cells it fits */
static void lay_free_spot(const struct furn_entry *e)
{
	int up = !!g_zone.mog_upstairs;

	if (e->flags & FURN_WALL)
		return;
	for (int z = 0; z < 2 * g_furn.middle[up][1]; ++z)
		for (int x = 0; x < 2 * g_furn.middle[up][0]; ++x) {
			g_lay.ext[6] = (u8)x;
			g_lay.ext[8] = (u8)z;
			g_lay.ext[7] = (u8)furn_level(e, g_lay.ext);
			if (!furn_why(e))
				return;
		}
	g_lay.ext[6] = g_lay.ext[7] = g_lay.ext[8] = 0;
}

/* the wall places of the floor we are on */
static int furn_walls(const struct furn_wall **walls)
{
	int floor = g_zone.mog_upstairs		      ? FURN_UP :
		    g_zone.mog_room == FURN_OWN_WALLS ? FURN_DOWN_OWN :
							FURN_DOWN;

	*walls = g_furn.wall[floor];
	return (int)g_furn.nwalls[floor];
}

/* the Layout page starts placing the piece in the list's row k */
static void lay_start(int k)
{
	const struct xi_item *it = furn_item(k);
	const struct furn_entry *e = furn_entry(it->id);
	const struct furn_wall *walls;
	int fresh = !(it->ext[1] & FURN_INSTALLED) ||
		    (it->ext[1] & FURN_UPSTAIRS) != !!g_zone.mog_upstairs;

	g_lay.on = 1;
	g_lay.bag = (u8)(g_furn_list[k] >> 8);
	g_lay.slot = (u8)(g_furn_list[k] & 0xff);
	memcpy(g_lay.ext, it->ext, XI_ITEM_EXT);
	if (fresh) {
		g_lay.ext[6] = g_lay.ext[7] = g_lay.ext[8] = 0;
		g_lay.ext[9] = 0;
	}
	g_lay.ext[1] = (u8)((g_lay.ext[1] & ~FURN_UPSTAIRS) | FURN_INSTALLED |
			    (g_zone.mog_upstairs ? FURN_UPSTAIRS : 0));
	if (e && fresh)
		lay_free_spot(e);
	if (e && e->flags & FURN_WALL && furn_walls(&walls) > g_lay.ext[6])
		g_lay.ext[9] = (u8)walls[g_lay.ext[6]].turn;
	if (e)
		g_lay.ext[7] = (u8)furn_level(e, g_lay.ext);
}

/*
 * The D-pad moves the piece a cell the way the screen shows (up is the
 * camera's forward, the axis nearest it), or to the next wall place;
 * L and R turn it a quarter
 */
static void lay_pad(u32 down)
{
	const struct xi_item *it = &g_zone.bag[g_lay.bag][g_lay.slot];
	const struct furn_entry *e = furn_entry(it->id);
	const struct furn_wall *walls;
	float fx = sinf(g_yaw), fz = cosf(g_yaw), mx = 0, mz = 0;
	int up = !!g_zone.mog_upstairs;

	if (!e)
		return;
	if (e->flags & FURN_WALL) {
		int n = furn_walls(&walls);

		if (n && down & (KEY_RIGHT | KEY_UP))
			g_lay.ext[6] = (u8)((g_lay.ext[6] + 1) % n);
		if (n && down & (KEY_LEFT | KEY_DOWN))
			g_lay.ext[6] = (u8)((g_lay.ext[6] + n - 1) % n);
		if (n)
			g_lay.ext[9] = (u8)walls[g_lay.ext[6] % n].turn;
		return;
	}
	if (down & KEY_UP) {
		mx += fx;
		mz += fz;
	}
	if (down & KEY_DOWN) {
		mx -= fx;
		mz -= fz;
	}
	if (down & KEY_RIGHT) {
		mx += fz;
		mz -= fx;
	}
	if (down & KEY_LEFT) {
		mx -= fz;
		mz += fx;
	}
	if (fabsf(mx) > fabsf(mz) && fabsf(mx) > 0.1f) {
		int x = g_lay.ext[6] + (mx > 0 ? 1 : -1);

		if (x >= 0 && x < 2 * g_furn.middle[up][0])
			g_lay.ext[6] = (u8)x;
	} else if (fabsf(mz) > 0.1f) {
		int z = g_lay.ext[8] + (mz > 0 ? 1 : -1);

		if (z >= 0 && z < 2 * g_furn.middle[up][1])
			g_lay.ext[8] = (u8)z;
	}
	if (down & KEY_R)
		g_lay.ext[9] = (u8)((g_lay.ext[9] + 1) & 3);
	if (down & KEY_L)
		g_lay.ext[9] = (u8)((g_lay.ext[9] + 3) & 3);
	g_lay.ext[7] = (u8)furn_level(e, g_lay.ext);
}

/* the piece placed where g_lay has it, when the server would take it */
static int lay_place(void)
{
	const struct xi_item *it = &g_zone.bag[g_lay.bag][g_lay.slot];
	const struct furn_entry *e = furn_entry(it->id);
	u8 at[4] = { g_lay.ext[6], g_lay.ext[7], g_lay.ext[8], g_lay.ext[9] };
	const char *why = e ? furn_why(e) : "No layout for this piece.";

	if (why) {
		say_long(why);
		log_line("layout: item %u refused at %u, %u: %s\n", it->id,
			 at[0], at[2], why);
		return 0;
	}
	if (e->flags & FURN_WALL)
		at[1] = at[2] = 0;
	xi_zone_furn_place(&g_zone, it->id, g_lay.bag, g_lay.slot,
			   (u8) !!g_zone.mog_upstairs, at);
	log_line("layout: item %u to %u, %u, %u turn %u\n", it->id, at[0],
		 at[1], at[2], at[3]);
	g_lay.changed = 1;
	return 1;
}

/* the layout done (0x0FA of no item), once anything moved */
static void lay_done(void)
{
	static const u8 none[4];

	g_lay.on = 0;
	if (g_lay.changed)
		xi_zone_furn_place(&g_zone, 0, 0, 0, 0, none);
	g_lay.changed = 0;
}

/*
 * A pot's stage (its extra data's first byte, LandSandBoat's flowerpot
 * steps), and dried (bit 0x80 of the second)
 */
static const char *pot_stage(const u8 *ext)
{
	static const char *const stage[] = {
		"Empty",	 "Sown",    "Sprouting", "Sprouting",
		"Wants crystal", "Growing", "Growing",	 "Wants crystal",
		"Growing",	 "Budding", "Mature",	 "Withered",
	};

	if (ext[1] & 0x80)
		return "Dried";
	return ext[0] < ARRAY_SIZE(stage) ? stage[ext[0]] : "";
}

enum { POT_ADD, POT_EXAMINE, POT_HARVEST, POT_UPROOT, POT_DRY, POT_ROWS };
#define POT_EMPTY 0
#define POT_MATURE 10
#define POT_WITHERED 11
#define FIRST_CRYSTAL 4096
#define LAST_CRYSTAL 4103
/* the seeds a pot takes (LandSandBoat's getPlantFromSeed) */
static const u16 g_seeds[] = { 572, 573, 574, 575, 1236, 1237, 1238, 2235 };

/* a seed or crystal in our safes, the ones a pot takes, by bag and slot */
static int pot_items(void)
{
	static const u8 safes[] = { MOG_SAFE, MOG_SAFE2 };
	int n = 0;

	for (size_t s = 0; s < ARRAY_SIZE(safes); ++s) {
		for (int k = 1; k < XI_BAG_SLOTS; ++k) {
			u16 id = g_zone.bag[safes[s]][k].id;
			int ok = id >= FIRST_CRYSTAL && id <= LAST_CRYSTAL;

			for (size_t i = 0; i < ARRAY_SIZE(g_seeds); ++i)
				ok |= id == g_seeds[i];
			if (ok)
				g_furn_list[n++] = (u16)(safes[s] << 8 | k);
		}
	}
	return n;
}

static int pot_row_open(int k)
{
	const struct xi_item *it = &g_zone.bag[g_pot >> 8][g_pot & 0xff];
	int step = it->ext[0];

	switch (k) {
	case POT_HARVEST:
		return step == POT_MATURE;
	case POT_UPROOT:
	case POT_EXAMINE:
		return step != POT_EMPTY;
	case POT_DRY:
		return step > 1 && step < POT_WITHERED && !(it->ext[1] & 0x80);
	}
	return 1;
}

/* a job's level (0x01B), 0 for one not had */
static u8 job_level(int job)
{
	return g_zone.job_info[0x49 + job - 1];
}

static int mog_count(void)
{
	int n = 0;

	switch (g_mog) {
	case MOG_TOP:
		return MOG_ROWS;
	case MOG_STORAGE:
		for (int b = 1; b < XI_BAGS; ++b)
			if (g_bag_name[b][0] && g_zone.bag_size[b])
				g_mog_bags[n++] = (u8)b;
		return n;
	case MOG_JOBS:
	case DOOR_ASK:
		return 2;
	case MOG_JOB_LIST:
		return JOBS_LONG;
	case DOOR_AREA:
		return 4;
	case DOOR_TOWN:
		mog_town(&n);
		return n + 1;
	case CHECK_GEAR:
		return 17;
	case BAZAAR_LIST:
		return g_zone.nbazaar;
	case DBOX_LIST:
		return XI_DBOX;
	case DBOX_PICK:
		return inventory(g_dbox_inv);
	case LAYOUT_LIST:
		return furn_list(0);
	case LAYOUT_PLACE:
		return 3;
	case GARDEN_POTS:
		return furn_list(1);
	case GARDEN_DO:
		return POT_ROWS;
	case GARDEN_ITEM:
		return pot_items();
	}
	return 0;
}

static int mog_row_open(int k)
{
	int n;

	switch (g_mog) {
	case MOG_TOP:
		/*
		 * a visitor's Moogle keeps its master's: the server takes
		 * Layout, Gardening and Open Mog only in our own
		 */
		return k != MOG_ROWS - 1 &&
		       (!g_zone.mog_host || k < MOG_ROW_GARDEN);
	case GARDEN_DO:
		return pot_row_open(k);
	case MOG_JOB_LIST:
		return job_level(k + 1) > 0;
	case DOOR_AREA:
		return k < 2 ||
		       (k == 2 && (g_zone.mog_upstairs || g_zone.mog_2f)) ||
		       (k == 3 && mog_town(&n));
	}
	return 1;
}

static void mog_row(int k, struct row *r)
{
	static const char *const area[] = {
		"Stay in your room.",
		"Area you entered from.",
		"Change floors.",
		"Select an area to exit to.",
	};
	const struct xi_stats *st = &g_zone.stats;
	const char *const *town;
	int n;

	switch (g_mog) {
	case MOG_TOP:
		snprintf(r->left, sizeof(r->left), "%s", g_mog_rows[k]);
		if (k == MOG_ROW_OPEN)
			snprintf(r->right, sizeof(r->right), "%s",
				 g_zone.mog_open ? "Open" : "Shut");
		break;
	case LAYOUT_LIST: {
		const struct xi_item *it = furn_item(k);

		snprintf(r->left, sizeof(r->left), "%s", item_name(it->id));
		if (it->ext[1] & FURN_INSTALLED)
			snprintf(r->right, sizeof(r->right), "%s",
				 it->ext[1] & FURN_UPSTAIRS ? "Upstairs" :
							      "Placed");
		r->icon = it->id;
		break;
	}
	case LAYOUT_PLACE: {
		const struct xi_item *it = &g_zone.bag[g_lay.bag][g_lay.slot];
		const struct furn_entry *e = furn_entry(it->id);
		int wall = e && e->flags & FURN_WALL;

		if (k == 0) {
			snprintf(r->left, sizeof(r->left), "%s",
				 wall ? "Wall place" : "Column, row");
			if (wall)
				snprintf(r->right, sizeof(r->right), "%u",
					 g_lay.ext[6] + 1);
			else
				snprintf(r->right, sizeof(r->right), "%u, %u",
					 g_lay.ext[6], g_lay.ext[8]);
		} else if (k == 1) {
			snprintf(r->left, sizeof(r->left), "Turned");
			snprintf(r->right, sizeof(r->right), "%u",
				 g_lay.ext[9] * 90);
		} else {
			const char *why = e ? furn_why(e) :
					      "It won't fit here.";

			snprintf(r->left, sizeof(r->left), "%s",
				 why ? why : "It fits here.");
			if (why)
				r->colour = UI_GREY;
		}
		break;
	}
	case GARDEN_POTS: {
		const struct xi_item *it = furn_item(k);

		snprintf(r->left, sizeof(r->left), "%s", item_name(it->id));
		snprintf(r->right, sizeof(r->right), "%s", pot_stage(it->ext));
		r->icon = it->id;
		break;
	}
	case GARDEN_DO: {
		static const char *const what[POT_ROWS] = {
			"Plant seeds, or use a crystal",
			"Examine",
			"Harvest",
			"Uproot",
			"Dry",
		};

		snprintf(r->left, sizeof(r->left), "%s", what[k]);
		break;
	}
	case GARDEN_ITEM: {
		const struct xi_item *it = furn_item(k);

		snprintf(r->left, sizeof(r->left), "%s", item_name(it->id));
		if (it->count > 1)
			snprintf(r->right, sizeof(r->right), "x%lu",
				 (unsigned long)it->count);
		r->icon = it->id;
		break;
	}
	case MOG_STORAGE:
		snprintf(r->left, sizeof(r->left), "%s",
			 g_bag_name[g_mog_bags[k]]);
		snprintf(r->right, sizeof(r->right), "%d/%d",
			 g_zone.bag_size[g_mog_bags[k]] - 1 -
				 bag_free(g_mog_bags[k]),
			 g_zone.bag_size[g_mog_bags[k]] - 1);
		break;
	case MOG_JOBS:
		snprintf(r->left, sizeof(r->left), "%s",
			 k ? "Support Job" : "Main Job");
		snprintf(r->right, sizeof(r->right), "%s",
			 job_long(k ? st->sub_job : st->job));
		break;
	case MOG_JOB_LIST:
		snprintf(r->left, sizeof(r->left), "%s", g_job_long[k + 1]);
		snprintf(r->right, sizeof(r->right), "L.%u", job_level(k + 1));
		if (k + 1 == (g_mog_main ? st->job : st->sub_job))
			r->colour = UI_GOLD;
		break;
	case DOOR_ASK:
		snprintf(r->left, sizeof(r->left), "%s", k ? "No" : "Yes");
		break;
	case DOOR_AREA:
		snprintf(r->left, sizeof(r->left), "%s", area[k]);
		break;
	case DOOR_TOWN:
		town = mog_town(&n);
		snprintf(r->left, sizeof(r->left), "%s",
			 k < n ? town[k] : "Mog Garden.");
		if (k == n)
			r->colour = MOG_GARDEN_COLOUR;
		break;
	case CHECK_GEAR:
		check_row(k, r);
		break;
	case BAZAAR_LIST: {
		const struct xi_bazaar_item *b = &g_zone.bazaar[k];

		if (b->count > 1)
			snprintf(r->left, sizeof(r->left), "%s x%lu",
				 item_name(b->item), (unsigned long)b->count);
		else
			snprintf(r->left, sizeof(r->left), "%s",
				 item_name(b->item));
		snprintf(r->right, sizeof(r->right), "%lu gil",
			 (unsigned long)b->price);
		r->icon = b->item;
		if (!b->count)
			r->colour = UI_GREY;
		break;
	}
	case DBOX_LIST: {
		const struct xi_dbox_slot *d = &g_zone.dbox[k];

		if (!d->item) {
			snprintf(r->left, sizeof(r->left), "-");
			r->colour = UI_GREY;
			break;
		}
		if (d->count > 1)
			snprintf(r->left, sizeof(r->left), "%s x%lu",
				 item_name(d->item), (unsigned long)d->count);
		else
			snprintf(r->left, sizeof(r->left), "%s",
				 item_name(d->item));
		if (g_zone.dbox_open == XI_DBOX_OUT)
			snprintf(r->right, sizeof(r->right), "%s%s", d->who,
				 d->sent ? " (sent)" : "");
		else
			snprintf(r->right, sizeof(r->right), "%s", d->who);
		r->icon = d->item;
		break;
	}
	case DBOX_PICK: {
		const struct xi_item *it = &g_zone.bag[0][g_dbox_inv[k]];

		snprintf(r->left, sizeof(r->left), "%s", item_name(it->id));
		if (it->count > 1)
			snprintf(r->right, sizeof(r->right), "x%lu",
				 (unsigned long)it->count);
		r->icon = it->id;
		break;
	}
	}
	if (!mog_row_open(k))
		r->colour = UI_GREY;
}

static void show_mog(void)
{
	static const char *const title[] = {
		[MOG_TOP] = "Moogle",
		[MOG_STORAGE] = "Storage",
		[MOG_JOBS] = "Change Jobs",
		[MOG_JOB_LIST] = "Select the job you want to change to.",
		[DOOR_ASK] = "Exit your Mog House?",
		[DOOR_AREA] = "Which area do you want to exit to?",
		[DOOR_TOWN] = "Which area do you want to exit to?",
	};

	if (!g_ui || !g_mog) {
		page_closed();
		return;
	}
	if (g_mog == CHECK_GEAR) {
		page_list(name_of(g_zone.inspect.id), g_zone.inspect.linkshell,
			  mog_count(), g_mog_at, g_mog_top, mog_row, "",
			  "B: back");
		return;
	}
	if (g_mog == BAZAAR_LIST) {
		char corner[24];

		snprintf(corner, sizeof(corner), "%lu gil",
			 (unsigned long)g_zone.bag[0][0].count);
		page_list(name_of(g_bazaar_of), corner, mog_count(), g_mog_at,
			  g_mog_top, mog_row, "Nothing for sale.",
			  "A: buy one  B: back");
		return;
	}
	if (g_mog == DBOX_LIST && g_zone.dbox_open == XI_DBOX_OUT) {
		page_list("Delivery Box: Send", "", mog_count(), g_mog_at,
			  g_mog_top, mog_row, "",
			  "A: send, or take back  Y: received  B: back");
		return;
	}
	if (g_mog == DBOX_LIST) {
		page_list("Delivery Box", g_zone.dbox_open ? "" : "Opening",
			  mog_count(), g_mog_at, g_mog_top, mog_row, "",
			  "A: take  SELECT: return  Y: send  B: back");
		return;
	}
	if (g_mog == DBOX_PICK) {
		page_list("Send what?", "", mog_count(), g_mog_at, g_mog_top,
			  mog_row, "Nothing to send.", "A: send  B: back");
		return;
	}
	if (g_mog == LAYOUT_LIST) {
		page_list("Layout", "", mog_count(), g_mog_at, g_mog_top,
			  mog_row, "No furniture in the Mog Safes.",
			  "A: place  Y: put away  B: done");
		return;
	}
	if (g_mog == LAYOUT_PLACE) {
		const struct furn_entry *e =
			furn_entry(g_zone.bag[g_lay.bag][g_lay.slot].id);

		page_list(item_name(g_zone.bag[g_lay.bag][g_lay.slot].id), "",
			  mog_count(), g_mog_at, 0, mog_row, "",
			  e && e->flags & FURN_WALL ?
				  "D-pad: wall place  A: place  B: back" :
				  "D-pad: move  L/R: turn  A: place  B: back");
		return;
	}
	if (g_mog == GARDEN_POTS) {
		page_list("Gardening", "", mog_count(), g_mog_at, g_mog_top,
			  mog_row, "No gardening pot is placed.",
			  "A: choose  B: back");
		return;
	}
	if (g_mog == GARDEN_DO) {
		page_list(item_name(g_zone.bag[g_pot >> 8][g_pot & 0xff].id),
			  pot_stage(g_zone.bag[g_pot >> 8][g_pot & 0xff].ext),
			  mog_count(), g_mog_at, g_mog_top, mog_row, "",
			  "A: choose  B: back");
		return;
	}
	if (g_mog == GARDEN_ITEM) {
		page_list("Give it what?", "", mog_count(), g_mog_at, g_mog_top,
			  mog_row, "No seeds or crystals in the Mog Safes.",
			  "A: give  B: back");
		return;
	}
	page_list(title[g_mog], "", mog_count(), g_mog_at, g_mog_top, mog_row,
		  "", "A: choose  B: back");
}

static void mog_go(int page, int at)
{
	g_mog = page;
	g_mog_at = at;
	g_mog_top = 0;
	list_move(0, mog_count(), PAGE_ROWS, &g_mog_at, &g_mog_top);
	show_mog();
}

static void mog_close(void)
{
	if (g_mog == DBOX_LIST || g_mog == DBOX_PICK)
		xi_zone_dbox_open(&g_zone, 0);
	if (g_mog == LAYOUT_LIST || g_mog == LAYOUT_PLACE)
		lay_done();
	g_mog = 0;
	page_closed();
}

/* the door's first page: a question when it opens on one place only */
static void door_open(void)
{
	int n;

	g_menu = 0;
	/* a visitor leaves by the way in only (LandSandBoat's 0x05E) */
	if (!g_zone.mog_host &&
	    (g_zone.mog_upstairs || g_zone.mog_2f || mog_town(&n)))
		mog_go(DOOR_AREA, 0);
	else
		mog_go(DOOR_ASK, 1);
}

static void mog_leave(int mode)
{
	xi_zone_mog_exit(&g_zone, (u8)mode);
	log_line("leave the Mog House: %d\n", mode);
	mog_close();
}

static void mog_choose(void)
{
	int k = g_mog_at, n;

	if (!mog_row_open(k)) {
		/* a job not had, or a choice not open, does nothing */
		if (g_mog == MOG_TOP)
			say_long(g_zone.mog_host && k != MOG_ROWS - 1 ?
					 "Only in your own Mog House." :
					 "Not on the 3DS yet.");
		return;
	}
	switch (g_mog) {
	case MOG_TOP:
		if (k == MOG_ROW_STORAGE) {
			mog_go(MOG_STORAGE, 0);
		} else if (k == MOG_ROW_DBOX) {
			xi_zone_dbox_open(&g_zone, XI_DBOX_IN);
			mog_go(DBOX_LIST, 0);
		} else if (k == MOG_ROW_GARDEN) {
			mog_go(GARDEN_POTS, 0);
		} else if (k == MOG_ROW_LAYOUT && g_zone.mog_open) {
			/* the server takes no layout while visitors may come */
			say_long("Shut the Mog House to visitors first.");
		} else if (k == MOG_ROW_LAYOUT) {
			mog_go(LAYOUT_LIST, 0);
		} else if (k == MOG_ROW_OPEN) {
			xi_zone_mog_open(&g_zone, !g_zone.mog_open);
			log_line("mog house %s\n",
				 g_zone.mog_open ? "shut" : "open");
			mog_close();
		} else {
			mog_go(MOG_JOBS, 0);
		}
		break;
	case MOG_STORAGE:
		g_mog = 0;
		bags_open();
		g_bag = g_mog_bags[k];
		bag_list();
		show_bags();
		break;
	case MOG_JOBS:
		g_mog_main = !k;
		mog_go(MOG_JOB_LIST,
		       (g_mog_main ? g_zone.stats.job : g_zone.stats.sub_job) -
			       1);
		break;
	case MOG_JOB_LIST:
		xi_zone_job(&g_zone, g_mog_main ? (u8)(k + 1) : 0,
			    g_mog_main ? 0 : (u8)(k + 1));
		log_line("change %s job to %d\n", g_mog_main ? "main" : "sub",
			 k + 1);
		mog_close();
		break;
	case DOOR_ASK:
		if (k == 0)
			mog_leave(0);
		else
			mog_close();
		break;
	case DOOR_AREA:
		if (k == 0)
			mog_close();
		else if (k == 1)
			mog_leave(0);
		else if (k == 2)
			mog_leave(g_zone.mog_upstairs ? DOWNSTAIRS_MODE :
							UPSTAIRS_MODE);
		else
			mog_go(DOOR_TOWN, 0);
		break;
	case DOOR_TOWN:
		mog_town(&n);
		mog_leave(k < n ? k + 1 : MOG_GARDEN_MODE);
		break;
	case BAZAAR_LIST:
		if (k < g_zone.nbazaar && g_zone.bazaar[k].count) {
			xi_zone_bazaar_buy(&g_zone, g_zone.bazaar[k].slot, 1);
			log_line("bazaar buy slot %u\n", g_zone.bazaar[k].slot);
		}
		break;
	case DBOX_LIST:
		if (g_zone.dbox_open == XI_DBOX_OUT && !g_zone.dbox[k].item) {
			g_dbox_slot = k;
			mog_go(DBOX_PICK, 0);
			break;
		}
		xi_zone_dbox_take(&g_zone, k);
		log_line("delivery box take slot %d\n", k);
		break;
	case DBOX_PICK:
		dbox_send(g_dbox_inv[k]);
		mog_go(DBOX_LIST, g_dbox_slot);
		break;
	case LAYOUT_LIST:
		lay_start(k);
		g_lay.row = k;
		mog_go(LAYOUT_PLACE, 0);
		break;
	case GARDEN_POTS:
		g_pot = g_furn_list[k];
		mog_go(GARDEN_DO, 0);
		break;
	case GARDEN_DO: {
		const struct xi_item *it =
			&g_zone.bag[g_pot >> 8][g_pot & 0xff];
		u8 bag = (u8)(g_pot >> 8), slot = (u8)(g_pot & 0xff);

		if (k == POT_ADD) {
			mog_go(GARDEN_ITEM, 0);
			break;
		}
		if (k == POT_EXAMINE)
			xi_zone_pot_examine(&g_zone, it->id, bag, slot);
		else if (k == POT_DRY)
			xi_zone_pot_dry(&g_zone, it->id, bag, slot);
		else
			xi_zone_pot_crop(&g_zone, it->id, bag, slot,
					 k == POT_UPROOT);
		log_line("gardening: pot %u, %d\n", it->id, k);
		mog_close();
		break;
	}
	case GARDEN_ITEM: {
		const struct xi_item *pot =
			&g_zone.bag[g_pot >> 8][g_pot & 0xff];
		const struct xi_item *it = furn_item(k);

		xi_zone_pot_add(&g_zone, pot->id, (u8)(g_pot >> 8),
				(u8)(g_pot & 0xff), it->id,
				(u8)(g_furn_list[k] >> 8),
				(u8)(g_furn_list[k] & 0xff));
		log_line("gardening: pot %u given %u\n", pot->id, it->id);
		mog_close();
		break;
	}
	}
}

static void mog_pad(u32 down)
{
	if (!down)
		return;
	if (g_mog == LAYOUT_PLACE) {
		if (down & KEY_A && lay_place()) {
			g_lay.on = 0;
			mog_go(LAYOUT_LIST, g_lay.row);
		} else if (down & KEY_B) {
			g_lay.on = 0;
			mog_go(LAYOUT_LIST, g_lay.row);
		} else {
			lay_pad(down);
			show_mog();
		}
		return;
	}
	list_move(down, mog_count(), PAGE_ROWS, &g_mog_at, &g_mog_top);
	if (down & KEY_Y && g_mog == LAYOUT_LIST && g_mog_at < mog_count()) {
		const struct xi_item *it = furn_item(g_mog_at);

		if (it->ext[1] & FURN_INSTALLED) {
			xi_zone_furn_remove(&g_zone, it->id,
					    (u8)(g_furn_list[g_mog_at] >> 8),
					    (u8)(g_furn_list[g_mog_at] & 0xff));
			log_line("layout: item %u put away\n", it->id);
			g_lay.changed = 1;
		}
		show_mog();
		return;
	}
	if (down & KEY_Y && g_mog == DBOX_LIST) {
		/* the other box: the server opens one at a time */
		xi_zone_dbox_open(&g_zone, g_zone.dbox_open == XI_DBOX_OUT ?
						   XI_DBOX_IN :
						   XI_DBOX_OUT);
		g_mog_at = g_mog_top = 0;
	} else if (down & KEY_SELECT && g_mog == DBOX_LIST) {
		xi_zone_dbox_return(&g_zone, g_mog_at);
	} else if (down & KEY_A) {
		mog_choose();
	} else if (down & KEY_B) {
		if (g_mog == DBOX_LIST) {
			xi_zone_dbox_open(&g_zone, 0);
			mog_go(MOG_TOP, MOG_ROW_DBOX);
		} else if (g_mog == DBOX_PICK) {
			mog_go(DBOX_LIST, g_dbox_slot);
		} else if (g_mog == LAYOUT_LIST) {
			lay_done();
			mog_go(MOG_TOP, MOG_ROW_LAYOUT);
		} else if (g_mog == GARDEN_POTS) {
			mog_go(MOG_TOP, MOG_ROW_GARDEN);
		} else if (g_mog == GARDEN_DO) {
			mog_go(GARDEN_POTS, 0);
		} else if (g_mog == GARDEN_ITEM) {
			mog_go(GARDEN_DO, POT_ADD);
		} else if (g_mog == MOG_STORAGE || g_mog == MOG_JOBS) {
			mog_go(MOG_TOP, g_mog == MOG_JOBS ? MOG_ROW_JOBS : 0);
		} else if (g_mog == MOG_JOB_LIST) {
			mog_go(MOG_JOBS, !g_mog_main);
		} else if (g_mog == DOOR_TOWN) {
			mog_go(DOOR_AREA, 3);
		} else {
			mog_close();
		}
		return;
	}
	if (g_mog)
		show_mog();
}

/* the Layout and Gardening pages made again as the server moves items */
static void mog_watch(void)
{
	static u32 bag;

	if (g_zone.bag_changes == bag)
		return;
	bag = g_zone.bag_changes;
	if (g_mog == LAYOUT_LIST || g_mog == GARDEN_POTS ||
	    g_mog == GARDEN_DO || g_mog == GARDEN_ITEM) {
		list_move(0, mog_count(), PAGE_ROWS, &g_mog_at, &g_mog_top);
		show_mog();
	}
}

static void mog_touch(int px, int py)
{
	int k = page_row_at(px, py, mog_count(), g_mog_top);

	if (k < 0)
		return;
	if (k == g_mog_at) {
		mog_pad(KEY_A);
		return;
	}
	g_mog_at = k;
	show_mog();
}

/*
 * A checked player's page (0x0C9): their jobs, then what they wear in
 * each slot, with the game's slot names
 */
static void check_row(int k, struct row *r)
{
	const struct xi_inspect *t = &g_zone.inspect;
	u16 item;

	if (k == 0) {
		snprintf(r->left, sizeof(r->left), "Jobs");
		if (t->level && t->sub_level)
			snprintf(r->right, sizeof(r->right), "%s%u/%s%u",
				 job_name(t->job), t->level,
				 job_name(t->sub_job), t->sub_level);
		else if (t->level)
			snprintf(r->right, sizeof(r->right), "%s%u",
				 job_name(t->job), t->level);
		return;
	}
	item = t->gear[k - 1];
	snprintf(r->left, sizeof(r->left), "%s", item ? item_name(item) : "-");
	snprintf(r->right, sizeof(r->right), "%s", g_slot_name[k - 1]);
	r->icon = item;
	if (!item)
		r->colour = UI_GREY;
}

/* a player's bazaar looked at: its page, made again as its items come */
static void bazaar_open(int i)
{
	g_bazaar_of = g_zone.entity[i].id;
	xi_zone_bazaar_view(&g_zone, g_bazaar_of, (u16)i);
	g_menu = 0;
	mog_go(BAZAAR_LIST, 0);
}

static void bazaar_news(void)
{
	static u32 seen, bought;

	if (g_zone.bazaar_changes != seen) {
		seen = g_zone.bazaar_changes;
		if (g_mog == BAZAAR_LIST)
			show_mog();
	}
	if (g_zone.bazaar_buys != bought) {
		bought = g_zone.bazaar_buys;
		say_long(g_zone.bazaar_result == 0 ? "You buy it." :
			 g_zone.bazaar_result == 2 ? "It is sold out." :
						     "You could not buy it.");
	}
}

/*
 * Widescan's page: what the last scan found, nearest first, each its
 * name from the zone's list (<zone>.npc, by index), a monster's level,
 * and how far and which way it is from where we stand now. Its places
 * are from where we stood when the scan came.
 */
static float g_scan_from[2];

static void scan_at(const struct xi_scan *s, float *x, float *z)
{
	*x = g_scan_from[0] + s->dx;
	*z = g_scan_from[1] + s->dz;
}

static float scan_far(const struct xi_scan *s)
{
	float x, z;

	scan_at(s, &x, &z);
	return hypotf(x - g_me[0], z - g_me[2]);
}

/* the scan's entries nearest first, as places in g_zone.scan */
static int scan_order(int *out)
{
	int n = 0;

	for (int i = 0; i < g_zone.nscan; ++i) {
		int at = n;
		float far = scan_far(&g_zone.scan[i]);

		while (at > 0 && scan_far(&g_zone.scan[out[at - 1]]) > far) {
			out[at] = out[at - 1];
			--at;
		}
		out[at] = i;
		++n;
	}
	return n;
}

/*
 * the zone's own name for what is at index, as names() prefers it (the
 * server's has underscores: "Field_Manual"); else the server's
 */
static const char *scan_name(u16 index)
{
	/* an NPC's or a monster's id: 0x01000000, the zone, the index */
	const char *name =
		npc_name(0x01000000u | (u32)g_zone.zone << 12 | index);

	if (name && name[0])
		return name;
	if (index < XI_ENTITIES && g_zone.entity[index].id &&
	    g_zone.entity[index].name[0])
		return g_zone.entity[index].name;
	return "?";
}

static void scan_row(int k, struct row *r)
{
	int at[XI_SCANS];
	const struct xi_scan *s;
	float x, z;

	if (k >= scan_order(at))
		return;
	s = &g_zone.scan[at[k]];
	scan_at(s, &x, &z);
	snprintf(r->left, sizeof(r->left), "%s", scan_name(s->index));
	if (s->kind == 2 && s->level)
		snprintf(r->right, sizeof(r->right), "Lv.%u  %.0f' %s",
			 s->level, scan_far(s), way_point(x, z));
	else
		snprintf(r->right, sizeof(r->right), "%.0f' %s", scan_far(s),
			 way_point(x, z));
	r->colour = s->index == g_zone.track ? UI_GOLD :
		    s->kind == 2	     ? HURT_COLOUR :
		    s->kind == 1	     ? 0x90E890FFu :
					       UI_WHITE;
}

static void page_scan(void)
{
	char corner[16];

	snprintf(corner, sizeof(corner), "%u", g_zone.nscan);
	page_list("Widescan", corner, g_zone.nscan, g_main_at, g_main_top,
		  scan_row,
		  g_zone.scan_none ? "You can't use widescan." : "Scanning",
		  "A: track  Y: scan again  B: back");
}

/* A tracks the entry under the cursor, or stops; Y scans again */
static void scan_pad(u32 down)
{
	int at[XI_SCANS];
	u16 index;

	if (down & KEY_Y) {
		xi_zone_widescan(&g_zone);
		return;
	}
	if (g_main_at >= scan_order(at))
		return;
	index = g_zone.scan[at[g_main_at]].index;
	xi_zone_track(&g_zone, index == g_zone.track ? 0 : index);
	log_line("track %u\n", g_zone.track);
}

static void scan_news(void)
{
	static u32 scans, tracks;

	if (g_zone.scans == scans && g_zone.tracks == tracks)
		return;
	if (g_zone.scans != scans) {
		g_scan_from[0] = g_me[0];
		g_scan_from[1] = g_me[2];
	}
	scans = g_zone.scans;
	tracks = g_zone.tracks;
	if (g_main == MAIN_SCAN)
		show_main();
}

/* the tracked one at the top: its name, how far and which way */
static void track_draw(void)
{
	char s[64];
	float w;

	if (!g_zone.track)
		return;
	snprintf(s, sizeof(s), "%s  %.0f' %s", scan_name(g_zone.track),
		 hypotf(g_zone.track_x - g_me[0], g_zone.track_z - g_me[2]),
		 way_point(g_zone.track_x, g_zone.track_z));
	w = ui_small_width(s) + 12;
	hud_box((UI_TOP_W - w) / 2, 26, w, 20, 0);
	ui_print_small((UI_TOP_W - w) / 2 + 6, 29, s, UI_GOLD);
}

/*
 * The blacklist, as the game's /blacklist: alone it lists them (A takes
 * one off); "add name" or "delete name" changes it. The target menu
 * puts a player on it too. What they say is not shown.
 */
static int blacklisted(const char *name)
{
	for (int k = 0; k < g_zone.nblack; ++k)
		if (!strcasecmp(g_zone.black[k].name, name))
			return 1;
	return 0;
}

static void blacklist_command(const char *what)
{
	const char *name = strchr(what, ' ');
	int add = !strncmp(what, "add ", 4);

	if (!what[0]) {
		if (!g_main)
			open_main();
		page_leave();
		page_enter(MAIN_BLACK);
		g_main_at = g_main_top = 0;
		show_main();
		return;
	}
	if (!name || !(add || !strncmp(what, "delete ", 7))) {
		say_long("/blacklist add Name, or /blacklist delete Name");
		return;
	}
	while (*name == ' ')
		++name;
	for (int k = 0; !add && k < g_zone.nblack; ++k)
		if (!strcasecmp(g_zone.black[k].name, name)) {
			xi_zone_blacklist(&g_zone, g_zone.black[k].id, name, 0);
			return;
		}
	xi_zone_blacklist(&g_zone, 0, name, add);
}

static void black_row(int k, struct row *r)
{
	if (k < g_zone.nblack)
		snprintf(r->left, sizeof(r->left), "%s", g_zone.black[k].name);
}

static void page_black(void)
{
	char corner[16];

	snprintf(corner, sizeof(corner), "%u", g_zone.nblack);
	page_list("Blacklist", corner, g_zone.nblack, g_main_at, g_main_top,
		  black_row, "No one.", "A: take off  B: back  X: close");
}

static void black_news(void)
{
	static u32 seen, failed;

	if (g_zone.black_failed != failed) {
		failed = g_zone.black_failed;
		say_long("The blacklist could not be changed.");
	}
	if (g_zone.black_changes == seen)
		return;
	seen = g_zone.black_changes;
	if (g_main == MAIN_BLACK) {
		if (g_main_at >= g_zone.nblack)
			g_main_at = g_zone.nblack ? g_zone.nblack - 1 : 0;
		show_main();
	}
}

/*
 * Mounts: those we may call are bits of 0x0AE, mount n named by key
 * item 3072 + n ("Chocobo companion"). On ourselves the target menu
 * offers Mount, which lists them, or Dismount while we ride.
 */
#define MOUNT_KEY_ITEMS 3072

/* the mounts we know, in order, and how many */
static int mounts_known(u8 *out)
{
	int n = 0;

	for (int k = 0; k < 64; ++k)
		if (g_zone.mounts[k / 8] >> (k % 8) & 1)
			out[n++] = (u8)k;
	return n;
}

static int mount_count(void)
{
	u8 m[64];

	return mounts_known(m);
}

/* a mount's name: its key item's, from its first letter on */
static const char *mount_name(int k)
{
	const char *s = name_in(&g_key_item_names, (u16)(MOUNT_KEY_ITEMS + k));

	while (*s && !((*s >= 'A' && *s <= 'Z') || (*s >= 'a' && *s <= 'z')))
		++s;
	return s;
}

static void mount_row(int k, struct row *r)
{
	u8 m[64];

	if (k < mounts_known(m))
		snprintf(r->left, sizeof(r->left), "%s", mount_name(m[k]));
}

static void page_mounts(void)
{
	page_list("Mounts", "", mount_count(), g_main_at, g_main_top, mount_row,
		  "", "A: call  B: back  X: close");
}

/*
 * /mount: the mount we know whose name starts with name ("chocobo"
 * calls the Chocobo companion), or with no name the list of them
 */
static void mount_named(const char *name)
{
	u8 m[64];
	int n = mounts_known(m);

	if (!*name) {
		open_main();
		page_leave();
		page_enter(MAIN_MOUNTS);
		g_main_at = g_main_top = 0;
		show_main();
		return;
	}
	for (int k = 0; k < n; ++k)
		if (!strncasecmp(mount_name(m[k]), name, strlen(name))) {
			xi_zone_use(&g_zone, g_login.character,
				    g_zone.self_index, XI_MOUNT, m[k]);
			log_line("mount %u\n", m[k]);
			return;
		}
	chat_line(0, "You do not have that mount.");
}

static void mount_call(void)
{
	u8 m[64];

	if (g_main_at >= mounts_known(m))
		return;
	xi_zone_use(&g_zone, g_login.character, g_zone.self_index, XI_MOUNT,
		    m[g_main_at]);
	log_line("mount %u\n", m[g_main_at]);
	shut_main();
}

/*
 * /sea, from the search server: with nothing more, the players in our
 * zone; "all", anywhere; else those whose names start so. The page lists
 * each with their zone and jobs (none for the anonymous), and A begins a
 * tell to one.
 */
static void search_players(const char *what)
{
	search_unity(what, 0);
}

/* the search, of a Unity's members when unity is its leader (Unity Lists) */
static void search_unity(const char *what, int unity)
{
	char err[96];
	int all = unity || !strcmp(what, "all");

	g_nsea = xi_search_players(&g_login, all || !what[0] ? NULL : what,
				   all || what[0] ? -1 : g_zone.zone, unity,
				   g_sea, SEA_MOST, &g_sea_total, err,
				   sizeof(err));
	log_line("sea %s (unity %d): %d of %d\n", what, unity, g_nsea,
		 g_sea_total);
	if (g_nsea < 0) {
		g_nsea = 0;
		say_long(err);
		return;
	}
	if (!g_main)
		open_main();
	page_leave();
	page_enter(MAIN_SEA);
	g_main_at = g_main_top = 0;
	show_main();
}

static void sea_row(int k, struct row *r)
{
	const struct xi_seek *s = &g_sea[k];

	snprintf(r->left, sizeof(r->left), "%s  %s", s->name,
		 map_zone_name(s->zone));
	if (s->flags & 0x4000) {
		r->colour = UI_GREY;
		return;
	}
	if (s->sub_level)
		snprintf(r->right, sizeof(r->right), "%s%u/%s%u",
			 job_name(s->job), s->level, job_name(s->sub_job),
			 s->sub_level);
	else
		snprintf(r->right, sizeof(r->right), "%s%u", job_name(s->job),
			 s->level);
}

static void page_sea(void)
{
	char corner[24];

	snprintf(corner, sizeof(corner), "%d found", g_sea_total);
	page_list("Search", corner, g_nsea, g_main_at, g_main_top, sea_row,
		  "No one found.", "A: tell  B: back  X: close");
}

static void sea_tell(void)
{
	if (g_main_at >= g_nsea)
		return;
	snprintf(g_tell_to, sizeof(g_tell_to), "%s", g_sea[g_main_at].name);
	shut_main();
	say_line();
}

/*
 * Equipment sets, as the game's (kept by the client, not the server):
 * each the item in each of the 16 slots, kept for each character in
 * NOTES_DIR/<its id>.eqs. A wears a set from the inventory and the
 * wardrobes, Y keeps what we wear as the set, SELECT locks how we look
 * to it; the last row lets the lockstyle go.
 */
static u16 g_sets[SETS][16];
static u32 g_sets_of = 0xFFFFFFFFu;

static void sets_path(char *path, size_t size)
{
	snprintf(path, size, NOTES_DIR "/%lu.eqs",
		 (unsigned long)(g_zone.login ? g_zone.login->character : 0));
}

static void sets_load(void)
{
	u32 who = g_zone.login ? g_zone.login->character : 0;
	char path[64];
	size_t size = 0;
	u8 *f;

	if (who == g_sets_of)
		return;
	g_sets_of = who;
	memset(g_sets, 0, sizeof(g_sets));
	sets_path(path, sizeof(path));
	f = read_all(path, &size, 0);
	if (f && size == sizeof(g_sets))
		memcpy(g_sets, f, sizeof(g_sets));
	free(f);
}

static void sets_save(void)
{
	char path[64];
	FILE *f;

	mkdir(NOTES_DIR, 0777);
	sets_path(path, sizeof(path));
	f = fopen(path, "wb");
	if (!f)
		return;
	fwrite(g_sets, sizeof(g_sets), 1, f);
	fclose(f);
}

static int set_size(int s)
{
	int n = 0;

	for (int k = 0; k < 16; ++k)
		n += g_sets[s][k] != 0;
	return n;
}

/* a set's pieces where we hold them, each found once; how many */
static int set_pieces(int s, struct xi_set_piece *out)
{
	u8 taken[ARRAY_SIZE(g_gear_bags)][XI_BAG_SLOTS] = { { 0 } };
	int n = 0;

	for (int k = 0; k < 16; ++k) {
		int found = 0;

		for (size_t b = 0;
		     g_sets[s][k] && !found && b < ARRAY_SIZE(g_gear_bags); ++b)
			for (int i = 1; i < XI_BAG_SLOTS && !found; ++i) {
				u8 bag = g_gear_bags[b];

				if (g_zone.bag[bag][i].id != g_sets[s][k] ||
				    taken[b][i])
					continue;
				taken[b][i] = 1;
				out[n].slot = (u8)i;
				out[n].bag = bag;
				out[n].kind = (u8)k;
				out[n++].item = g_sets[s][k];
				found = 1;
			}
	}
	return n;
}

static void set_row(int k, struct row *r)
{
	if (k == SETS) {
		snprintf(r->left, sizeof(r->left), "Lockstyle off");
		return;
	}
	snprintf(r->left, sizeof(r->left), "Set %d%s%s", k + 1,
		 g_sets[k][0] ? ": " : "",
		 g_sets[k][0] ? item_name(g_sets[k][0]) : "");
	if (!set_size(k)) {
		snprintf(r->right, sizeof(r->right), "-");
		r->colour = UI_GREY;
		return;
	}
	snprintf(r->right, sizeof(r->right), "%d pieces", set_size(k));
}

static void page_sets(void)
{
	sets_load();
	page_list("Equipment Sets", "", SETS + 1, g_main_at, g_main_top,
		  set_row, "",
		  g_main_at == SETS ?
			  "A: let the lockstyle go  B: back" :
			  "A: wear  Y: keep worn  SELECT: lockstyle");
}

static void sets_pad(u32 down)
{
	struct xi_set_piece p[16];
	int s = g_main_at, n;
	char line[64];

	sets_load();
	if (down & KEY_B) {
		page_leave();
		page_enter(MAIN_WORN);
		return;
	}
	if (s == SETS) {
		if (down & KEY_A) {
			xi_zone_lockstyle(&g_zone, NULL, 0);
			say_long("Your lockstyle is off.");
		}
		return;
	}
	if (down & KEY_Y) {
		for (int k = 0; k < 16; ++k) {
			const struct xi_worn *w = &g_zone.worn[k];

			g_sets[s][k] = w->slot && w->bag < XI_BAGS ?
					       g_zone.bag[w->bag][w->slot].id :
					       0;
		}
		sets_save();
		snprintf(line, sizeof(line), "Set %d keeps what you wear.",
			 s + 1);
		say_long(line);
		return;
	}
	if (!(down & (KEY_A | KEY_SELECT)) || !set_size(s))
		return;
	n = set_pieces(s, p);
	if (down & KEY_A) {
		xi_zone_equip_set(&g_zone, p, n);
		snprintf(line, sizeof(line), "You wear set %d.", s + 1);
	} else {
		xi_zone_lockstyle(&g_zone, p, n);
		snprintf(line, sizeof(line), "Your lockstyle is set %d.",
			 s + 1);
	}
	say_long(line);
	log_line("set %d: %d of %d pieces\n", s + 1, n, set_size(s));
}

/*
 * Our bazaar's page: the inventory's items, each with its price in the
 * bazaar. Opening it begins setting the prices, which shuts the bazaar
 * to buyers; A sets an item's price, Y takes it off, and B leaves,
 * which opens the bazaar again with the prices set.
 */
static int bazaar_rows(void)
{
	u8 slots[XI_BAG_SLOTS];

	return inventory(slots);
}

static void bazaar_row(int k, struct row *r)
{
	u8 slots[XI_BAG_SLOTS];
	const struct xi_item *it;

	if (k >= inventory(slots))
		return;
	it = &g_zone.bag[0][slots[k]];
	snprintf(r->left, sizeof(r->left), "%s", item_name(it->id));
	r->icon = it->id;
	if (it->price)
		snprintf(r->right, sizeof(r->right), "%lu gil",
			 (unsigned long)it->price);
	else
		r->colour = UI_GREY;
}

static void page_bazaar(void)
{
	page_list("Bazaar", "", bazaar_rows(), g_main_at, g_main_top,
		  bazaar_row, "Nothing to sell.",
		  "A: price  Y: take off  B: open the bazaar");
}

static void bazaar_pad(u32 down)
{
	u8 slots[XI_BAG_SLOTS];
	int n = inventory(slots), priced = 0;
	SwkbdState kb;
	char text[16] = "";

	if (down & KEY_B) {
		for (int k = 0; k < n; ++k)
			priced |= g_zone.bag[0][slots[k]].price != 0;
		xi_zone_bazaar_setting(&g_zone, 0);
		if (priced)
			say_long("Your bazaar is open.");
		page_leave();
		page_enter(MAIN_TOP);
		return;
	}
	if (g_main_at >= n || !(down & (KEY_A | KEY_Y)))
		return;
	if (down & KEY_Y) {
		xi_zone_bazaar_price(&g_zone, slots[g_main_at], 0);
		return;
	}
	swkbdInit(&kb, SWKBD_TYPE_NUMPAD, 2, 9);
	swkbdSetHintText(&kb, "price in gil");
	g_touch_held = 1;
	if (swkbdInputText(&kb, text, sizeof(text)) == SWKBD_BUTTON_CONFIRM &&
	    text[0])
		xi_zone_bazaar_price(&g_zone, slots[g_main_at],
				     (u32)strtoul(text, NULL, 10));
	log_line("bazaar price slot %u: %s\n", slots[g_main_at], text);
}

/*
 * a sale from our bazaar (0x10A), said as the game says it; the page
 * made again as the prices come back
 */
static void bazaar_sales(void)
{
	static u32 seen, bag;
	char line[96];

	if (g_zone.bag_changes != bag) {
		bag = g_zone.bag_changes;
		if (g_main == MAIN_BAZAAR)
			show_main();
	}
	if (g_zone.bazaar_sales == seen)
		return;
	seen = g_zone.bazaar_sales;
	snprintf(line, sizeof(line), "%s bought %s x%lu.", g_zone.sold_to,
		 item_name(g_zone.sold_item), (unsigned long)g_zone.sold_count);
	chat_line(0, line);
}

/*
 * The linkshell's message, to the log as the game puts it when it comes
 * (at zone-in, set, or asked for with /lsmes)
 */
static void ls_news(void)
{
	static u32 seen, denied;
	char line[200];

	if (g_zone.ls_denied != denied) {
		denied = g_zone.ls_denied;
		say_long("You cannot change the linkshell message.");
	}
	if (g_zone.ls_messages == seen)
		return;
	seen = g_zone.ls_messages;
	if (!g_zone.ls_message[0])
		return;
	snprintf(line, sizeof(line), "[Linkshell] %s%s%s%s", g_zone.ls_message,
		 g_zone.ls_poster[0] ? " (" : "", g_zone.ls_poster,
		 g_zone.ls_poster[0] ? ")" : "");
	chat_line(5, line);
}

/*
 * the delivery box's page made again as its slots come, and what was
 * done in it said
 */
static void dbox_news(void)
{
	static u32 seen, dones;
	const char *item = item_name(g_zone.dbox_item);
	int ok = g_zone.dbox_result == 1;
	char line[96];

	if (g_zone.dbox_changes != seen) {
		seen = g_zone.dbox_changes;
		if (g_mog == DBOX_LIST)
			show_mog();
	}
	if (g_zone.dbox_dones == dones)
		return;
	dones = g_zone.dbox_dones;
	switch (g_zone.dbox_done) {
	case XI_DBOX_TAKEN:
		if (ok)
			snprintf(line, sizeof(line), "Obtained: %s.", item);
		else
			snprintf(line, sizeof(line), "%s",
				 g_zone.dbox_result == 0xB9 ?
					 "Your inventory is full." :
					 "You could not take it.");
		break;
	case XI_DBOX_RETURNED:
		snprintf(line, sizeof(line),
			 ok ? "You return the %s to its sender." :
			      "You could not return it.",
			 item);
		break;
	case XI_DBOX_SENT:
		snprintf(line, sizeof(line),
			 ok ? "You send the %s." :
			 g_zone.dbox_result == 0xFE ?
			      "Their delivery box is full." :
			      "You could not send it.",
			 item);
		break;
	default:
		snprintf(line, sizeof(line),
			 ok ? "You call back the %s." :
			      "It could not be called back.",
			 item);
		break;
	}
	say_long(line);
}

/*
 * a player's check (0x0C9): its page opens, and is made again as more of
 * it comes
 */
static void inspects(void)
{
	static u32 seen;

	if (g_zone.inspects == seen)
		return;
	seen = g_zone.inspects;
	if (!g_ui || g_zone.inspect.id == g_login.character)
		return;
	if (g_mog != CHECK_GEAR) {
		g_menu = 0;
		mog_go(CHECK_GEAR, 0);
	} else {
		show_mog();
	}
}

/* the Moogle's menu, each time the server opens it (0x02E) */
static void mog_menu(void)
{
	static u32 seen;

	if (g_zone.mog_menus == seen)
		return;
	seen = g_zone.mog_menus;
	if (!g_ui)
		return;
	forget_said();
	g_menu = 0;
	g_bags = 0;
	mog_go(MOG_TOP, 0);
}

/* a row touched: the cursor's, and touched again, chosen as A */
static void bags_touch(int px, int py)
{
	int *at = g_bag_to ? &g_to_at : &g_bag_at;
	int k = page_row_at(px, py, g_bag_to ? g_nto : g_nbag,
			    g_bag_to ? g_to_top : g_bag_top);

	if (k < 0)
		return;
	if (k == *at) {
		bags_pad(KEY_A);
		return;
	}
	*at = k;
	show_bags();
}

static void menu_pad(u32 down)
{
	u8 top[DOS];
	int n = g_menu_list ? g_menu_n : menu_top(top);

	/* as main_pad: made again only for a button */
	if (!down)
		return;
	list_move(down, n, g_ui ? PAGE_ROWS : MENU_ROWS, &g_menu_at,
		  &g_menu_top);
	if (g_menu_list == DO_TRADE && trade_pad(down)) {
		show_menu();
		return;
	}
	/* where the cursor was: in the list, or in the kind it shows */
	if (g_magic_kind >= 0 &&
	    (g_menu_list == DO_MAGIC || g_menu_list == DO_ABILITY)) {
		g_kind_at[g_menu_list == DO_ABILITY][g_magic_kind] = g_menu_at;
		g_kind_top[g_menu_list == DO_ABILITY][g_magic_kind] =
			g_menu_top;
	} else if (g_menu_list) {
		g_list_at[g_menu_list] = g_menu_at;
		g_list_top[g_menu_list] = g_menu_top;
	}
	if (down & KEY_B) {
		if ((g_menu_list == DO_MAGIC || g_menu_list == DO_ABILITY) &&
		    g_magic_kind >= 0)
			magic_kind_enter(-1);
		else if (g_menu_list)
			g_menu_at = g_menu_top = g_menu_list = 0;
		else
			g_menu = 0;
	} else if (choosing_kind() && down & KEY_A) {
		if (g_menu_n)
			magic_kind_enter(g_menu_ids[g_menu_at]);
	} else if (g_menu_list && !choosing_kind() && down & (KEY_A | KEY_Y)) {
		if (g_menu_n)
			menu_use(!!(down & KEY_Y));
		g_menu = 0;
	} else if (down & KEY_A && g_menu_at < n) {
		int what = top[g_menu_at];

		g_menu_last = what;
		if (what == DO_HOME) {
			xi_zone_act(&g_zone, g_login.character,
				    g_zone.self_index, XI_HOME_POINT);
			g_menu = 0;
		} else if (what == DO_ATTACK || what == DO_DISENGAGE) {
			fight(what == DO_ATTACK);
			g_menu = 0;
		} else if (what == DO_RANGED) {
			shoot(g_target);
			g_menu = 0;
		} else if (what == DO_BAZAAR) {
			bazaar_open(g_target);
		} else if (what == DO_BLACKLIST) {
			xi_zone_blacklist(&g_zone, g_zone.entity[g_target].id,
					  name_of(g_zone.entity[g_target].id),
					  1);
			g_menu = 0;
		} else if (what == DO_DISMOUNT || what == DO_DIG) {
			/* the server says if a chocobo may dig here */
			xi_zone_act(&g_zone, g_login.character,
				    g_zone.self_index,
				    what == DO_DIG ? XI_DIG : XI_DISMOUNT);
			g_menu = 0;
		} else if (what == DO_MOUNT) {
			g_menu = 0;
			open_main();
			page_leave();
			page_enter(MAIN_MOUNTS);
			g_main_at = g_main_top = 0;
			show_main();
		} else if (what == DO_FISH) {
			fish_try_cast();
			g_menu = 0;
		} else if (what == DO_BAGS) {
			g_menu = 0;
			bags_open();
		} else if (what == DO_CHECK) {
			xi_zone_check(&g_zone, g_zone.entity[g_target].id,
				      (u16)g_target);
			g_menu = 0;
		} else if (what == DO_TALK) {
			talk_to(g_target);
			g_menu = 0;
		} else if (what == DO_TRUST) {
			list_enter(DO_MAGIC);
			magic_kind_enter(MAGIC_TRUST);
		} else if (what == DO_CHAT) {
			g_menu = 0;
			tell(g_target);
		} else if (what == DO_INVITE || what == DO_KICK ||
			   what == DO_LEADER || what == DO_ALLIANCE) {
			party_command(what, g_target);
			g_menu = 0;
		} else if (what == DO_TRADE && other_player(g_target)) {
			g_menu = 0;
			trade_ask(g_target);
		} else {
			list_enter(what);
		}
	}
	show_menu();
	show_health();
}

static void talk_to(int i)
{
	log_line("talk to %u: %s\n", i, name_of(g_zone.entity[i].id));
	xi_zone_act(&g_zone, g_zone.entity[i].id, (u16)i, XI_TALK);
	menus_talked();
}

/* a player asked to trade, as the game says it */
static void trade_ask(int i)
{
	char line[64];

	xi_zone_trade_ask(&g_zone, g_zone.entity[i].id, (u16)i);
	g_trade_with = g_zone.entity[i].id;
	snprintf(line, sizeof(line), "You offer to trade with %s.",
		 name_of(g_zone.entity[i].id));
	say_long(line);
}

/*
 * A trade's news from the server: asked of us (a prompt, A or B), opened
 * (our offer's list, empty), confirmed or taken back by the other,
 * cancelled, done
 */
static void trades(void)
{
	static u32 asks, steps, changes;
	char line[80];

	if (g_zone.trade_asks != asks) {
		asks = g_zone.trade_asks;
		g_trade_with = g_zone.trade_from;
		g_trade_prompt = 1;
		snprintf(line, sizeof(line), "%s wishes to trade with you.",
			 name_of(g_trade_with));
		say_long(line);
		show_menu();
	}
	if (g_zone.trade_changes != changes) {
		changes = g_zone.trade_changes;
		g_tab_dirty = 1;
	}
	if (g_zone.trade_steps == steps)
		return;
	steps = g_zone.trade_steps;
	switch (g_zone.trade_kind) {
	case XI_TRADE_OPEN:
		g_ptrade = 1;
		g_trade_prompt = 0;
		g_we_ok = g_they_ok = 0;
		g_menu = 1;
		list_enter(DO_TRADE);
		snprintf(line, sizeof(line), "Trading with %s.",
			 name_of(g_trade_with));
		say_long(line);
		show_menu();
		break;
	case XI_TRADE_CONFIRM:
		if (g_zone.trade_by != g_login.character) {
			g_they_ok = 1;
			snprintf(line, sizeof(line), "%s confirms the trade.",
				 name_of(g_trade_with));
			say_long(line);
		}
		show_menu();
		break;
	case XI_TRADE_UNCONFIRM:
		g_they_ok = 0;
		show_menu();
		break;
	case XI_TRADE_DONE:
		say_long("Trade complete.");
		trade_close();
		break;
	default:
		if (g_ptrade || g_trade_prompt)
			say_long("Trade cancelled.");
		g_trade_prompt = 0;
		trade_close();
		break;
	}
}

/* a party command on the player at entity i, and what it says */
static void party_command(int what, int i)
{
	const char *name = name_of(g_zone.entity[i].id);
	char line[64];

	if (what == DO_INVITE || what == DO_ALLIANCE) {
		xi_zone_invite(&g_zone, g_zone.entity[i].id, (u16)i,
			       what == DO_ALLIANCE);
		snprintf(line, sizeof(line), "You invite %s to your %s.", name,
			 what == DO_ALLIANCE ? "alliance" : "party");
	} else if (what == DO_KICK) {
		xi_zone_kick(&g_zone, name);
		snprintf(line, sizeof(line), "You remove %s from the party.",
			 name);
	} else {
		xi_zone_make_leader(&g_zone, name);
		snprintf(line, sizeof(line), "You make %s the party leader.",
			 name);
	}
	say_long(line);
}

/* our party's number in an alliance (0x0DD, 0x0C8): 0 out of one */
static int our_party(void)
{
	for (int i = 0; i < g_zone.nmembers; ++i)
		if (g_zone.member[i].id == g_login.character)
			return g_zone.member[i].party;
	return 0;
}

/* the alliance's other parties, on the Party page */
#define ALLIANCE_COLOUR 0xA8C8FFFFu

/*
 * The Party page: the game's party flag (Seek Party), and leaving, which
 * the game does with /pcmd leave. The treasure pool's items follow (A
 * lots, Y passes, as /lot and /pass), then in a party the members with
 * their jobs (0x0DD, 0x0DF).
 */
static int g_seeking;
