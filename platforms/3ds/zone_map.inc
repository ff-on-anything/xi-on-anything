/*
 * Part of zone_main.c, which includes it:
 * name tags, the game map and the Wayfinder.
 */

static void names(const C3D_Mtx *view)
{
	C3D_Mtx proj, vp;

	Mtx_Persp(&proj, C3D_AngleFromDegrees(55.0f), C3D_AspectRatioTop, 0.5f,
		  g_far, true);
	Mtx_Multiply(&vp, &proj, view);
	fence_dots(&vp);
	g_ntags = 0;
	for (int i = 0; i < XI_ENTITIES; ++i) {
		const struct xi_entity *e = &g_zone.entity[i];
		const float *at = i == g_zone.self_index ? g_me : e->pos;
		float dx = at[0] - g_pos[0], dz = at[2] - g_pos[2];
		C3D_FVec p;
		float x, y, top;
		struct tag *t;
		/*
		 * a player's name from the server, an NPC's from the zone's
		 * list, else the server's (a trust's, a pet's); doors and such
		 * have none, and show only the target's cursor
		 */
		const char *listed;
		const char *name;
		float far, fade;
		C3D_FVec h;

		if (!e->seen || e->hidden)
			continue;
		far = dx * dx + dz * dz;
		if (far > g_far * g_far)
			continue;
		listed = e->is_player ? NULL : npc_name(e->id);
		name = listed && listed[0] ? listed : e->name;
		if (!name || e->kind == XI_OTHER)
			name = "";
		if (!name_shown(e, i))
			name = "";
		if (!name[0] && i != g_target)
			continue;
		top = gear_top(e->id);
		top = top ? top + 0.3f * (top > 0 ? 1.0f : -1.0f) :
			    NAME_HEIGHT * g_up;
		p = Mtx_MultiplyFVec4(&vp, FVec4_New(at[0], at[1] + top, at[2],
						     1.0f));
		if (p.w <= 0.1f)
			continue;
		x = (p.x / p.w + 1.0f) * 200.0f;
		y = (1.0f - p.y / p.w) * 120.0f;
		if (x < -50.0f || x > 450.0f || y < -20.0f || y > 260.0f)
			continue;
		h = Mtx_MultiplyFVec4(view, FVec4_New(at[0], at[1] + top, at[2],
						      1.0f));
		t = g_ntags < TAGS ? &g_tags[g_ntags++] : farthest_tag(p.w);
		if (!t)
			continue;
		t->x = x;
		t->y = y;
		t->depth = p.w;
		t->head[0] = h.x;
		t->head[1] = h.y;
		t->head[2] = h.z;
		t->px = name_scale[g_name_size] *
			fminf(TAG_PX_MOST,
			      fmaxf(TAG_PX_LEAST,
				    TAG_PX * powf(TAG_NEAR / p.w, 0.7f)));
		fade = (g_far - sqrtf(far)) / (g_far * NAME_FADE);
		t->rgba = (tag_colour(e) & ~0xFFu) |
			  (u32)(fminf(1.0f, fmaxf(0.0f, fade)) * 255.0f);
		t->cursor = i == g_target;
		snprintf(t->name, sizeof(t->name), "%s", name);
	}
}

/*
 * names() in the world, the farthest first. The foot of a name's letters
 * is where the HUD put it: px + 2 pixels over the head, less the font's
 * line of 16 texels at px / TAG_LETTER pixels a texel. The second eye
 * (eye 1) draws the same names through its own projection.
 */
static void draw_names(const C3D_Mtx *proj, int eye)
{
	for (int i = 1; i < g_ntags; ++i)
		for (int j = i; j > 0 && g_tags[j].depth > g_tags[j - 1].depth;
		     --j) {
			struct tag t = g_tags[j];

			g_tags[j] = g_tags[j - 1];
			g_tags[j - 1] = t;
		}
	if (!eye)
		tags_begin();
	for (int i = 0; i < g_ntags; ++i) {
		const struct tag *t = &g_tags[i];
		float pixel = t->depth / FOCAL,
		      unit = pixel * t->px / TAG_LETTER;
		float foot[3] = { t->head[0],
				  t->head[1] + (t->px + 2.0f) * pixel -
					  16.0f * unit,
				  t->head[2] };

		if (t->name[0] && t->rgba & 0xFF)
			tags_add(t->name, foot, unit, t->rgba);
	}
	C3D_BindProgram(&g_prog);
	set_attributes();
	C3D_FVUnifMtx4x4(GPU_VERTEX_SHADER, g_u_proj, proj);
	/*
	 * Names are drawn with fog on. On the console, names drawn with it
	 * off left the next frame's floor fogged in a band (Norg). Azahar
	 * never showed it.
	 */
	fog(1);
	tags_draw();
	fog(0);
	g_comb = -1;
}

/* the target's cursor, its point at x, y: px tall */
static void tag_cursor(float x, float y, float px)
{
	int h = (int)(px * 0.8f);

	for (int r = 0; r < h; ++r) {
		float half = (h - r) * 0.55f;

		ui_fill(x - half, y - h + r, x + half, y - h + r + 1,
			0xF0E0C0FFu);
		if (half > 2.0f)
			ui_fill(x - half + 1.5f, y - h + r, x + half - 1.5f,
				y - h + r + 1, 0xE8A060FFu);
	}
}

/* the target's cursor over its name, or over its head when it has none */
static void tag_cursors(void)
{
	for (int i = 0; i < g_ntags; ++i) {
		const struct tag *t = &g_tags[i];
		float y = t->y - t->px - 2.0f;

		if (t->cursor)
			tag_cursor(t->x, t->name[0] ? y - 2.0f : t->y, t->px);
	}
}

/*
 * The game's own maps (tools/maps3ds.py's maps/): the image of the map
 * the floor under us is on, as the collision mesh numbers it, and the
 * marks where the game puts them on its 512 texel square, zoomed and
 * dragged (gmap_touch()).
 */
#define GMAP_SIZE 512
#define GMAP_NAME "gamemap"
struct game_map {
	u16 zone, item;
	u8 number, scale;
	s16 ox, oy;
};
static struct game_map *g_gmaps;
static u32 g_ngmaps;
static C3D_Tex g_gmap_tex;
static const struct game_map *g_gmap; /* the one in g_gmap_tex */
static int g_gmap_close = 1; /* the map opens zoomed in */
static int g_gmap_pick = -1; /* a map of the zone's picked, or -1: ours */
static int g_pack_zone, g_ui;

static const struct game_map *game_map(int zone, int number)
{
	static int loaded;

	if (!loaded) {
		size_t size = 0;
		u8 *f = read_all(DATA_FILE("maps/maps.bin"), &size, 0);
		u32 n;

		loaded = 1;
		if (f && size >= 12 && !memcmp(f, "XM3M0001", 8)) {
			memcpy(&n, f + 8, 4);
			if (12 + (size_t)n * sizeof(*g_gmaps) <= size) {
				g_gmaps = malloc(n * sizeof(*g_gmaps));
				if (g_gmaps) {
					memcpy(g_gmaps, f + 12,
					       n * sizeof(*g_gmaps));
					g_ngmaps = n;
				}
			}
		}
		free(f);
	}
	for (u32 i = 0; i < g_ngmaps; ++i)
		if (g_gmaps[i].zone == zone && g_gmaps[i].number == number)
			return &g_gmaps[i];
	return NULL;
}

/*
 * The map's texture is kept from one map to the next while their sizes
 * match, and the file is read straight into it: a fresh 700 KB block
 * each time failed once memory was cut up, and the map was lost till
 * a restart. A map that fails is tried again after GMAP_RETRY_MS.
 */
#define GMAP_RETRY_MS 3000

static int gmap_texture(const u32 t[5])
{
	static u32 w, h, levels;

	if (g_gmap_tex.data && w == t[1] && h == t[2] && levels == t[3])
		return 1;
	if (g_gmap_tex.data)
		C3D_TexDelete(&g_gmap_tex);
	memset(&g_gmap_tex, 0, sizeof(g_gmap_tex));
	w = h = levels = 0;
	if (t[3] > 1 ? !C3D_TexInitMipmap(&g_gmap_tex, t[1], t[2], GPU_RGB565) :
		       !C3D_TexInit(&g_gmap_tex, t[1], t[2], GPU_RGB565))
		return 0;
	w = t[1];
	h = t[2];
	levels = t[3];
	return 1;
}

/* m's image in g_gmap_tex: 0 when it cannot be read */
static int game_map_load(const struct game_map *m)
{
	static const struct game_map *failed;
	static u64 failed_at;
	char path[64];
	const char *why = NULL;
	FILE *f;
	u32 t[5], room;

	if (m == g_gmap)
		return 1;
	if (m == failed && osGetTime() - failed_at < GMAP_RETRY_MS)
		return 0;
	if (g_gmap) {
		ui_texture(GMAP_NAME, NULL, 0, 0);
		g_gmap = NULL;
	}
	data_path(path, sizeof(path), "maps/%u_%u.tex", m->zone, m->number);
	io_lock();
	f = fopen(path, "rb");
	if (!f || fread(t, 4, 5, f) != 5)
		why = "no file";
	else if (!gmap_texture(t))
		why = "no room for its texture";
	if (!why) {
		room = C3D_TexCalcTotalSize(g_gmap_tex.size,
					    g_gmap_tex.maxLevel);
		fread(g_gmap_tex.data, 1, t[4] < room ? t[4] : room, f);
	}
	if (f)
		fclose(f);
	io_unlock();
	if (why) {
		if (m != failed)
			log_line("map %u_%u: %s, %lu KB linear free\n", m->zone,
				 m->number, why,
				 (unsigned long)(linearSpaceFree() / 1024));
		failed = m;
		failed_at = osGetTime();
		return 0;
	}
	C3D_TexFlush(&g_gmap_tex);
	C3D_TexSetFilter(&g_gmap_tex, GPU_LINEAR, GPU_LINEAR);
	if (t[3] > 1)
		C3D_TexSetFilterMipmap(&g_gmap_tex, GPU_LINEAR);
	ui_texture(GMAP_NAME, &g_gmap_tex, t[1], t[2]);
	g_gmap = m;
	failed = NULL;
	return 1;
}

/* where place p is on map m's image, as the game works it out */
static void game_map_texel(const struct game_map *m, const float p[3], float *x,
			   float *y)
{
	*x = (float)((int)(p[0] * m->scale / 5.0f + 0.5f) - m->ox);
	*y = (float)(-(int)(p[2] * m->scale / 5.0f + 0.5f) - m->oy);
}

/*
 * The map's zoom (texels to a pixel, GMAP_WHOLE the whole map) and
 * where its middle is; it follows us till dragged, and Recenter brings
 * it back, to our own map from another. Maps lists the maps we may look
 * at, as the game's Change Map: the zone's, and those whose key item we
 * have. The tabs stay under it (GMAP_H is TABS_Y), and the grid's letters
 * and numbers along its top and left, ours lit.
 */
static const float g_gmap_zooms[] = { 0.46875f, 0.75f, 1.0f, 1.5f, 2.0f };
#define GMAP_WHOLE 0
#define GMAP_CLOSE 2
#define GMAP_LIST_ROWS 9
#define GMAP_ROW_H 22
#define GMAP_BUTTON_X 252.0f
#define GMAP_BUTTON_W 64.0f
#define GMAP_H 216
#define GMAP_EDGE 14.0f /* the grid's guide along the top and left */
/* the game's grid: squares of 32 texels from 16 in, A to O and 1 to 15 */
#define GMAP_SQUARE 32.0f
#define GMAP_SQUARES 15
#define GMAP_BUTTON_H 26.0f
#define GMAP_DRAG 4
enum {
	GB_IN,
	GB_OUT,
	GB_CENTER,
	GB_MAPS,
	GB_FIND,
	GB_PIN,
	GB_DRAW,
	GMAP_BUTTONS
};
static const char *const g_gmap_button[GMAP_BUTTONS] = {
	"+", "-", "Recenter", "Maps", "Find", "Pin", "Draw",
};
static int g_gmap_zoom = -1; /* -1 till the config says */
static int g_gmap_follow = 1;
static float g_gmap_mid[2];
static int g_gmap_zone = -1; /* a zone's map picked, or -1: ours */
/*
 * The Maps list: first its groups (this area, then each region), then a
 * group's maps under a row back to the groups. g_gmap_at is the D-pad's
 * row.
 */
#define GMAP_HERE (-1)
#define GMAP_OTHER 255
#define GMAP_BACK (-1)
static int g_gmap_list, g_gmap_list_top, g_gmap_at;
static int g_gmap_group = -2; /* the group open, or -2 for the groups */
static int g_gmap_rows[256]; /* a group, or a map's place in g_gmaps */
static int g_gmap_nrows;

/*
 * Our own marks on the game's maps: pins and drawn strokes in the map's
 * texels, by zone and map, kept for each character in NOTES_DIR/<its
 * id>.bin: records of the zone (16 bits), the map and the kind (a byte
 * each), how many points (16 bits), then each point's x and y (16 bits).
 */
#define NOTES_DIR "sdmc:/3ds/xinet/notes"
#define MARKS 512
#define MARK_POINTS 16384
#define PIN_REACH 6.0f /* a tap this near a pin, in pixels, takes it */
enum { MARK_PIN, MARK_STROKE };
struct mark {
	u16 zone;
	u8 number, kind;
	u16 first, n;
};
static struct mark g_marks[MARKS];
static int g_nmarks, g_npoints;
static u16 g_point[MARK_POINTS][2];
static u32 g_marks_of = 0xFFFFFFFFu; /* the character whose they are */

static void marks_path(char *path, size_t size)
{
	snprintf(path, size, NOTES_DIR "/%lu.bin",
		 (unsigned long)(g_zone.login ? g_zone.login->character : 0));
}

/* the character's marks, read once they are wanted */
static void marks_load(void)
{
	u32 who = g_zone.login ? g_zone.login->character : 0;
	char path[64];
	size_t size = 0, at = 0;
	u8 *f;

	if (who == g_marks_of)
		return;
	g_marks_of = who;
	g_nmarks = g_npoints = 0;
	marks_path(path, sizeof(path));
	f = read_all(path, &size, 0);
	while (f && at + 6 <= size && g_nmarks < MARKS) {
		struct mark *m = &g_marks[g_nmarks];
		u16 n;

		memcpy(&m->zone, f + at, 2);
		m->number = f[at + 2];
		m->kind = f[at + 3];
		memcpy(&n, f + at + 4, 2);
		at += 6;
		if (at + 4u * n > size || g_npoints + n > MARK_POINTS)
			break;
		m->first = (u16)g_npoints;
		m->n = n;
		memcpy(g_point[g_npoints], f + at, 4u * n);
		g_npoints += n;
		at += 4u * n;
		++g_nmarks;
	}
	free(f);
}

static void marks_save(void)
{
	char path[64];
	FILE *f;

	mkdir(NOTES_DIR, 0777);
	marks_path(path, sizeof(path));
	f = fopen(path, "wb");
	if (!f)
		return;
	for (int i = 0; i < g_nmarks; ++i) {
		const struct mark *m = &g_marks[i];

		fwrite(&m->zone, 2, 1, f);
		fwrite(&m->number, 1, 1, f);
		fwrite(&m->kind, 1, 1, f);
		fwrite(&m->n, 2, 1, f);
		fwrite(g_point[m->first], 4, m->n, f);
	}
	fclose(f);
}

/* a new mark at texel x, y: its place, or -1 when there is no room */
static int mark_add(u16 zone, u8 number, u8 kind, float x, float y)
{
	struct mark *m;

	if (g_nmarks == MARKS || g_npoints == MARK_POINTS)
		return -1;
	m = &g_marks[g_nmarks];
	m->zone = zone;
	m->number = number;
	m->kind = kind;
	m->first = (u16)g_npoints;
	m->n = 1;
	g_point[g_npoints][0] = (u16)x;
	g_point[g_npoints++][1] = (u16)y;
	return g_nmarks++;
}

/* a point onto the last mark, a stroke */
static void mark_point(float x, float y)
{
	struct mark *m;

	if (!g_nmarks || g_npoints == MARK_POINTS)
		return;
	m = &g_marks[g_nmarks - 1];
	if (m->n == 0xFFFF)
		return;
	g_point[g_npoints][0] = (u16)x;
	g_point[g_npoints++][1] = (u16)y;
	++m->n;
}

static void mark_remove(int i)
{
	struct mark *m = &g_marks[i];
	int first = m->first, n = m->n;

	memmove(g_point[first], g_point[first + n],
		sizeof(g_point[0]) * (g_npoints - first - n));
	g_npoints -= n;
	memmove(m, m + 1, sizeof(*m) * (g_nmarks - i - 1));
	--g_nmarks;
	for (int k = 0; k < g_nmarks; ++k)
		if (g_marks[k].first > first)
			g_marks[k].first -= (u16)n;
}

/* every mark on map number of zone gone */
static void marks_clear(u16 zone, u8 number)
{
	for (int i = g_nmarks - 1; i >= 0; --i)
		if (g_marks[i].zone == zone && g_marks[i].number == number)
			mark_remove(i);
	marks_save();
}

/*
 * The map as last drawn: where its texel 0, 0 is on the screen, its
 * zoom, and which it is, for a tap's texel
 */
static float g_gmap_x0, g_gmap_y0, g_gmap_scale = 1.0f;
static const struct game_map *g_gmap_shown;
/* 0 the map moves under a drag; GB_PIN or GB_DRAW, what a touch marks */
static int g_gmap_mode;
/* the map was opened from a guide's link: B goes back to it */
static int g_map_from_guide;

/* the pin within PIN_REACH of a tap at texel x, y, or -1 */
static int pin_at(float x, float y)
{
	float reach = PIN_REACH / g_gmap_scale;

	for (int i = 0; g_gmap_shown && i < g_nmarks; ++i) {
		const struct mark *m = &g_marks[i];

		if (m->kind == MARK_PIN && m->zone == g_gmap_shown->zone &&
		    m->number == g_gmap_shown->number &&
		    fabsf(g_point[m->first][0] - x) <= reach &&
		    fabsf(g_point[m->first][1] - y) <= reach)
			return i;
	}
	return -1;
}

/* the marks on map m, from x0, y0 at zoom k */
static void draw_marks(const struct game_map *m, float x0, float y0, float k)
{
	for (int i = 0; i < g_nmarks; ++i) {
		const struct mark *w = &g_marks[i];
		const u16 *p = g_point[w->first];

		if (w->zone != m->zone || w->number != m->number)
			continue;
		if (w->kind == MARK_PIN) {
			float x = x0 + p[0] * k, y = y0 + p[1] * k;

			ui_fill(x - 4, y - 1, x + 4, y + 1, 0x000000FFu);
			ui_fill(x - 1, y - 4, x + 1, y + 4, 0x000000FFu);
			ui_fill(x - 3, y - 3, x + 3, y + 3, 0xFFC830FFu);
			ui_fill(x - 1, y - 1, x + 1, y + 1, 0x804000FFu);
			continue;
		}
		for (int j = 0; j < w->n; ++j) {
			const u16 *a = j ? g_point[w->first + j - 1] : p;
			const u16 *b = g_point[w->first + j];
			float dx = (b[0] - a[0]) * k, dy = (b[1] - a[1]) * k;
			int steps = (int)(sqrtf(dx * dx + dy * dy) / 1.5f) + 1;

			for (int s = 0; s < steps; ++s) {
				float x = x0 + a[0] * k + dx * s / steps;
				float y = y0 + a[1] * k + dy * s / steps;

				ui_fill(x - 1, y - 1, x + 1, y + 1,
					0xE83030FFu);
			}
		}
	}
}

static const char *map_zone_name(u16 zone);
static void draw_tab_row(void);

/* a triangle filled a pixel row at a time, as the UI draws rectangles */
static void fill_tri(const float p[3][2], u32 rgba)
{
	float top = fminf(p[0][1], fminf(p[1][1], p[2][1]));
	float bottom = fmaxf(p[0][1], fmaxf(p[1][1], p[2][1]));

	for (float y = floorf(top) + 0.5f; y < bottom; y += 1.0f) {
		float lo = 1e9f, hi = -1e9f;

		for (int i = 0; i < 3; ++i) {
			const float *a = p[i], *b = p[(i + 1) % 3];
			float x;

			if ((y < a[1]) == (y < b[1]))
				continue;
			x = a[0] + (y - a[1]) * (b[0] - a[0]) / (b[1] - a[1]);
			lo = fminf(lo, x);
			hi = fmaxf(hi, x);
		}
		if (hi > lo)
			ui_fill(lo, y - 0.5f, hi, y + 0.5f, rgba);
	}
}

/*
 * Us on the map: an arrowhead at x, y pointing the way we face, which
 * on the map is (cos h, sin h) for the facing (cos h, -sin h) in x, z
 */
static void map_me(float x, float y, float h)
{
	float dx = cosf(h), dy = sinf(h);

	for (int outline = 1; outline >= 0; --outline) {
		float g = outline ? 1.6f : 0.0f;
		float tip = 7.0f + g, back = 5.0f + g, side = 5.0f + g;
		float notch = 1.5f - g * 0.5f;
		float wing[2][3][2];

		for (int s = 0; s < 2; ++s) {
			float n = s ? 1.0f : -1.0f;

			wing[s][0][0] = x + dx * tip;
			wing[s][0][1] = y + dy * tip;
			wing[s][1][0] = x - dx * back - dy * side * n;
			wing[s][1][1] = y - dy * back + dx * side * n;
			wing[s][2][0] = x - dx * notch;
			wing[s][2][1] = y - dy * notch;
			fill_tri((const float (*)[2])wing[s],
				 outline ? 0x000000FFu : 0xFF3030FFu);
		}
	}
}

/* the Wayfinder's route to the first pin's step (way_update) */
#define WAY_LEGS 16
static struct way_leg g_way[WAY_LEGS];
static int g_nway;
static struct way_target g_way_to;
#define WAY_COLOUR 0x88D8FFFFu
#define WAY_DOT 5.0f /* pixels between the route's dots */

/* a dotted line on the map from a to b, in pixels */
static void way_dots(float ax, float ay, float bx, float by)
{
	float len = sqrtf((bx - ax) * (bx - ax) + (by - ay) * (by - ay));
	int n = (int)(len / WAY_DOT);

	for (int i = 0; i <= n; ++i) {
		float t = n ? (float)i / n : 0.0f;
		float x = ax + (bx - ax) * t, y = ay + (by - ay) * t;

		ui_fill(x - 1.5f, y - 1.5f, x + 1.5f, y + 1.5f, 0x000000FFu);
		ui_fill(x - 1.0f, y - 1.0f, x + 1.0f, y + 1.0f, WAY_COLOUR);
	}
}

/*
 * The route's legs on foot in our zone on its map (k pixels a texel,
 * the map's corner at x0, y0), from us; a ring where it leaves the zone
 * or reaches the target
 */
static void way_on_map(const struct game_map *m, float x0, float y0, float k)
{
	static float ground[WAYGRID_POINTS][2];
	float from[2], to[2], asked[2];
	int nground = waygrid_path(ground, asked);

	game_map_texel(m, g_me, &from[0], &from[1]);
	for (int i = 0; i < g_nway; ++i) {
		const struct way_leg *l = &g_way[i];
		float end[3] = { l->to_x, 0.0f, l->to_z };

		if (l->how != WAY_WALK || l->zone != g_zone.zone)
			break;
		/* the first leg along the ground once its path is found */
		for (int g = 1; !i && g + 1 < nground && asked[0] == l->to_x &&
				asked[1] == l->to_z;
		     ++g) {
			float p[3] = { ground[g][0], 0.0f, ground[g][1] };

			game_map_texel(m, p, &to[0], &to[1]);
			way_dots(x0 + from[0] * k, y0 + from[1] * k,
				 x0 + to[0] * k, y0 + to[1] * k);
			from[0] = to[0];
			from[1] = to[1];
		}
		game_map_texel(m, end, &to[0], &to[1]);
		way_dots(x0 + from[0] * k, y0 + from[1] * k, x0 + to[0] * k,
			 y0 + to[1] * k);
		from[0] = to[0];
		from[1] = to[1];
		ui_fill(x0 + to[0] * k - 4, y0 + to[1] * k - 4,
			x0 + to[0] * k + 4, y0 + to[1] * k + 4, 0x000000FFu);
		ui_fill(x0 + to[0] * k - 3, y0 + to[1] * k - 3,
			x0 + to[0] * k + 3, y0 + to[1] * k + 3, WAY_COLOUR);
	}
}

/* an arrow of rectangles, its point at x, y: 1 pointing down, 0 right */
static void gmap_arrow(float x, float y, int down, u32 rgba)
{
	for (int i = 0; i < 4; ++i)
		if (down)
			ui_fill(x - i - 1, y - i - 1, x + i + 1, y - i, rgba);
		else
			ui_fill(x - i - 1, y - i - 1, x - i, y + i + 1, rgba);
}

/*
 * The grid's guide: each column's letter along the top, each row's
 * number down the left, where the map puts them; ours lit, an arrow at
 * each (mx, my our texel; ours 0 when we are not on this map)
 */
static void gmap_guide(float x0, float y0, float k, float mx, float my,
		       int ours)
{
	int col = (int)floorf((mx - 16.0f) / GMAP_SQUARE);
	int row = (int)floorf((my - 16.0f) / GMAP_SQUARE);

	ui_fill(0, 0, UI_W, GMAP_EDGE, 0x000000A0u);
	ui_fill(0, GMAP_EDGE, GMAP_EDGE, GMAP_H, 0x000000A0u);
	for (int c = 0; c < GMAP_SQUARES; ++c) {
		float x = x0 + (16.0f + GMAP_SQUARE * (c + 0.5f)) * k;
		float y = y0 + (16.0f + GMAP_SQUARE * (c + 0.5f)) * k;
		int lit_col = ours && c == col, lit_row = ours && c == row;
		char a[4];

		snprintf(a, sizeof(a), "%c", 'A' + c);
		if (x > GMAP_EDGE && x < UI_W - 4)
			ui_print_small(x - ui_small_width(a) / 2, 0, a,
				       lit_col ? UI_GOLD : UI_WHITE);
		if (lit_col && x > GMAP_EDGE)
			gmap_arrow(x, GMAP_EDGE + 5, 1, UI_GOLD);
		snprintf(a, sizeof(a), "%d", c + 1);
		if (y > GMAP_EDGE + 4 && y < GMAP_H - 4)
			ui_print_small(GMAP_EDGE / 2 - ui_small_width(a) / 2,
				       y - 6, a, lit_row ? UI_GOLD : UI_WHITE);
		if (lit_row && y > GMAP_EDGE)
			gmap_arrow(GMAP_EDGE + 5, y, 0, UI_GOLD);
	}
}

static int have_key_item(u16 id)
{
	u32 t = id / 512u, k = id % 512u;

	return t < XI_KEY_TABLES && g_zone.key_items[t][k >> 3] >> (k & 7) & 1;
}

/*
 * A map's group, or -2 when we may not look at it: the zone's maps are
 * ours to look at, and others' when we hold their key item
 */
static int gmap_group(const struct game_map *m)
{
	int r;

	if (m->zone == g_pack_zone)
		return GMAP_HERE;
	if (!m->item || !have_key_item(m->item))
		return -2;
	r = zone_region(m->zone);
	return r < 0 ? GMAP_OTHER : r;
}

static const char *gmap_group_name(int group)
{
	return group == GMAP_HERE  ? "This area" :
	       group == GMAP_OTHER ? "Other" :
				     sg_region_name(group);
}

/* the groups that have maps, or the open group's maps */
static void gmap_list_make(void)
{
	g_gmap_nrows = 0;
	g_gmap_list_top = g_gmap_at = 0;
	if (g_gmap_group != -2) {
		g_gmap_rows[g_gmap_nrows++] = GMAP_BACK;
		for (u32 i = 0; i < g_ngmaps && g_gmap_nrows < 256; ++i)
			if (gmap_group(&g_gmaps[i]) == g_gmap_group)
				g_gmap_rows[g_gmap_nrows++] = (int)i;
		return;
	}
	for (int g = GMAP_HERE; g <= GMAP_OTHER && g_gmap_nrows < 256; ++g)
		for (u32 i = 0; i < g_ngmaps; ++i)
			if (gmap_group(&g_gmaps[i]) == g) {
				g_gmap_rows[g_gmap_nrows++] = g;
				break;
			}
}

/* the rows' count of maps in group g */
static int gmap_group_size(int g)
{
	int n = 0;

	for (u32 i = 0; i < g_ngmaps; ++i)
		n += gmap_group(&g_gmaps[i]) == g;
	return n;
}

/* the list's row at: a group opened, back to the groups, or a map shown */
static void gmap_list_pick(int at)
{
	const struct game_map *g;

	if (at < 0 || at >= g_gmap_nrows)
		return;
	if (g_gmap_group == -2) {
		g_gmap_group = g_gmap_rows[at];
		gmap_list_make();
		return;
	}
	if (g_gmap_rows[at] == GMAP_BACK) {
		g_gmap_group = -2;
		gmap_list_make();
		return;
	}
	g = &g_gmaps[g_gmap_rows[at]];
	g_gmap_zone = g->zone;
	g_gmap_pick = g->number;
	g_gmap_follow = 1;
	g_gmap_list = 0;
}

/* the D-pad's row kept within the rows shown */
static void gmap_list_scroll(void)
{
	if (g_gmap_at < g_gmap_list_top)
		g_gmap_list_top = g_gmap_at;
	if (g_gmap_at >= g_gmap_list_top + GMAP_LIST_ROWS)
		g_gmap_list_top = g_gmap_at - GMAP_LIST_ROWS + 1;
}

static float gmap_k(void)
{
	if (g_gmap_zoom < 0)
		g_gmap_zoom = g_gmap_close ? GMAP_CLOSE : GMAP_WHOLE;
	return g_gmap_zooms[g_gmap_zoom];
}

/* button b's box: + and - share the first row, half each */
static void gmap_button_box(int b, float *x0, float *x1, float *y0, float *y1)
{
	int row = b <= GB_OUT ? 0 : b - 1;

	*y0 = 30.0f + row * (GMAP_BUTTON_H + 4.0f);
	*y1 = *y0 + GMAP_BUTTON_H;
	*x0 = GMAP_BUTTON_X +
	      (b == GB_OUT ? GMAP_BUTTON_W / 2.0f + 1.0f : 0.0f);
	*x1 = GMAP_BUTTON_X +
	      (b == GB_IN ? GMAP_BUTTON_W / 2.0f - 1.0f : GMAP_BUTTON_W);
}

/*
 * Find, the Wayfinder's search (way_search()), over the map: what is
 * typed with the keyboard under it, and the places it names, best
 * first. With nothing typed, the kinds of place (g_wf_chips), each
 * listing its places nearest first. The place picked is where the
 * Wayfinder goes (way_set_found()) till we reach it.
 */
#define WF_MOST 40
#define WF_ROWS_TYPING 4
#define WF_ROWS 8
#define WF_ROWS_Y 26
#define WF_KB_Y 118
enum { WF_SHUT, WF_TYPING, WF_LISTED };
static int g_wf, g_wf_at, g_wf_top, g_wf_n, g_wf_chip = -1;
static int g_wf_rows[WF_MOST];
static char g_wf_query[64];
static const struct {
	const char *name;
	int kind, tags;
} g_wf_chips[] = {
	{ "Home points", PLACE_HOME_POINT, 0 },
	{ "Survival guides", PLACE_GUIDE, 0 },
	{ "Airships and ferries", PLACE_DOCK, 0 },
	{ "Chocobo stables", PLACE_STABLE, 0 },
	{ "Waypoints", PLACE_WAYPOINT, 0 },
	{ "Shops", 0, TAG_SHOP },
	{ "Guilds", 0, TAG_GUILD },
	{ "Moogles", 0, TAG_MOOGLE },
	{ "Auction counters", 0, TAG_AUCTION },
};
#define WF_CHIPS ((int)ARRAY_SIZE(g_wf_chips))

static void way_ready(void);
static void say_long(const char *line);
static int g_tab_dirty;

/* the chips show while nothing is typed and none is open */
static int wf_chips_shown(void)
{
	return g_wf_chip < 0 && !g_wf_query[0];
}

static int wf_count(void)
{
	return wf_chips_shown() ? WF_CHIPS : g_wf_n;
}

static int wf_visible(void)
{
	return g_wf == WF_TYPING ? WF_ROWS_TYPING : WF_ROWS;
}

static void wf_find(void)
{
	int kind = g_wf_chip >= 0 ? g_wf_chips[g_wf_chip].kind : 0;
	int tags = g_wf_chip >= 0 ? g_wf_chips[g_wf_chip].tags : 0;

	g_wf_n = wf_chips_shown() ? 0 :
				    way_search(g_wf_chip >= 0 ? "" : g_wf_query,
					       kind, tags, g_zone.zone, g_me[0],
					       g_me[2], g_wf_rows, WF_MOST);
	g_wf_at = g_wf_top = 0;
}

static void wf_open(void)
{
	way_ready();
	g_wf = WF_TYPING;
	g_wf_chip = -1;
	g_wf_query[0] = 0;
	g_wf_n = g_wf_at = g_wf_top = 0;
	g_gmap_list = 0;
	g_gmap_mode = 0;
	kb_open(1);
}

static void wf_shut(void)
{
	if (g_wf == WF_TYPING)
		kb_close();
	g_wf = WF_SHUT;
}

/* row at picked: a chip lists its places, a place is where we go */
static void wf_pick(int at)
{
	struct way_place p;
	char line[96];

	if (at < 0 || at >= wf_count())
		return;
	if (wf_chips_shown()) {
		if (g_wf == WF_TYPING)
			kb_close();
		g_wf = WF_LISTED;
		g_wf_chip = at;
		wf_find();
		return;
	}
	way_set_found(g_wf_rows[at]);
	if (way_place(g_wf_rows[at], &p)) {
		snprintf(line, sizeof(line), "Wayfinder: to %s.", p.name);
		say_long(line);
	}
	wf_shut();
	g_tab_dirty = 1;
}

/* while typing: the places for what is typed so far */
static void wf_follow(void)
{
	if (g_wf != WF_TYPING || !strcmp(g_wf_query, kb_text()))
		return;
	snprintf(g_wf_query, sizeof(g_wf_query), "%s", kb_text());
	g_wf_chip = -1;
	wf_find();
}

static int wf_pad(u32 down)
{
	int n = wf_count();

	if (down & KEY_DUP && g_wf_at > 0)
		--g_wf_at;
	if (down & KEY_DDOWN && g_wf_at + 1 < n)
		++g_wf_at;
	if (g_wf_at < g_wf_top)
		g_wf_top = g_wf_at;
	if (g_wf_at >= g_wf_top + wf_visible())
		g_wf_top = g_wf_at - wf_visible() + 1;
	if (down & KEY_A)
		wf_pick(g_wf_at);
	else if (down & KEY_B)
		wf_shut();
	return !!(down & (KEY_DUP | KEY_DDOWN | KEY_DLEFT | KEY_DRIGHT | KEY_A |
			  KEY_B));
}

static void wf_draw(void)
{
	int n = wf_count();
	float bottom = g_wf == WF_TYPING ? GMAP_H - 2 :
					   WF_ROWS_Y + WF_ROWS * GMAP_ROW_H;

	wf_follow();
	ui_fill(2, 2, UI_W - 2, bottom, 0x101828F0u);
	ui_print(8, 4, "Find:", UI_GOLD);
	ui_print(52, 4,
		 g_wf_chip >= 0 ? g_wf_chips[g_wf_chip].name : g_wf_query,
		 UI_WHITE);
	ui_print_small(UI_W - 76, 6, "A: go  B: shut", UI_GREY);
	for (int r = 0; r < wf_visible(); ++r) {
		int at = g_wf_top + r;
		float y = WF_ROWS_Y + r * GMAP_ROW_H;
		struct way_place p;
		char row[48], where[40];

		if (at >= n)
			break;
		if (at == g_wf_at)
			ui_fill(4, y - 2, UI_W - 4, y + GMAP_ROW_H - 4,
				0x806020D0u);
		if (wf_chips_shown()) {
			ui_print(10, y, g_wf_chips[at].name, UI_WHITE);
			continue;
		}
		if (!way_place(g_wf_rows[at], &p))
			continue;
		snprintf(row, sizeof(row), "%.26s", p.name);
		if (p.zone == g_zone.zone && p.kind != PLACE_ZONE)
			snprintf(where, sizeof(where), "%.0f'",
				 hypotf(p.x - g_me[0], p.z - g_me[2]));
		else
			snprintf(where, sizeof(where), "%.20s",
				 map_zone_name(p.zone));
		ui_print(10, y, row, UI_WHITE);
		ui_print_small(UI_W - 10 - ui_small_width(where), y + 2, where,
			       0x88D8FFFFu);
	}
	if (!n)
		ui_print(10, WF_ROWS_Y, "Nothing found.", UI_GREY);
	if (g_wf == WF_TYPING)
		kb_draw(8, WF_KB_Y, UI_W - 16, GMAP_H - 4 - WF_KB_Y);
}

/* the game's map, when it has one for where we stand: 1 when drawn */
static int render_game_map(void)
{
	static int number;
	const struct game_map *m;
	float k, x0, y0, x, y, mx, my, size;
	int on = col_map(g_me[0], g_me[1], g_me[2]);
	int ours = g_gmap_zone < 0 || g_gmap_zone == g_pack_zone;
	char square[16];

	if (on >= 0)
		number = on;
	m = game_map(g_pack_zone, number);
	if (!m && number)
		m = game_map(g_pack_zone, 0);
	if (g_gmap_pick >= 0)
		m = game_map(ours ? g_pack_zone : g_gmap_zone, g_gmap_pick);
	if (!m || !g_ui || !game_map_load(m))
		return 0;
	ours = m->zone == g_pack_zone;
	game_map_texel(m, g_me, &mx, &my);
	k = gmap_k();
	size = GMAP_SIZE * k;
	if (g_gmap_follow) {
		g_gmap_mid[0] = ours ? mx : GMAP_SIZE / 2.0f;
		g_gmap_mid[1] = ours ? my : GMAP_SIZE / 2.0f;
	}
	/* the map kept on the screen; one smaller than it, in its middle */
	x0 = size <= UI_W ?
		     (UI_W - size) / 2.0f :
		     fminf(fmaxf(UI_W / 2.0f - g_gmap_mid[0] * k, UI_W - size),
			   0.0f);
	y0 = size <= GMAP_H ? (GMAP_H - size) / 2.0f :
			      fminf(fmaxf(GMAP_H / 2.0f - g_gmap_mid[1] * k,
					  GMAP_H - size),
				    0.0f);
	ui_screen(UI_MAP);
	ui_clear();
	ui_image(x0, y0, x0 + size, y0 + size, GMAP_NAME, 0.0f, 0.0f,
		 (float)GMAP_SIZE, (float)GMAP_SIZE);
	g_gmap_x0 = x0;
	g_gmap_y0 = y0;
	g_gmap_scale = k;
	g_gmap_shown = m;
	marks_load();
	draw_marks(m, x0, y0, k);
	for (int i = 0; ours && i < XI_ENTITIES; ++i) {
		const struct xi_entity *e = &g_zone.entity[i];
		u32 rgba = i == g_target ? 0xFFFF00FFu :
			   crystal(e)	 ? 0x20E0FFFFu :
			   e->is_player	 ? 0x40A0FFFFu :
			   e->monster	 ? 0xF03030FFu :
					   0x40E040FFu;
		float r = i == g_target ? 3.0f : 2.0f;

		if (!e->seen || e->hidden || e->kind == XI_NONE ||
		    e->id == g_zone.login->character)
			continue;
		game_map_texel(m, e->pos, &x, &y);
		x = x0 + x * k;
		y = y0 + y * k;
		ui_fill(x - r, y - r, x + r, y + r, rgba);
	}
	x = x0 + mx * k;
	y = y0 + my * k;
	if (ours && m->number == number) {
		way_on_map(m, x0, y0, k);
		map_me(x, y, g_me_yaw);
		/* the square we are in, as the game names it: (F-8) */
		snprintf(square, sizeof(square), "(%c-%d)",
			 'A' + (int)floorf((mx - 16.0f) / 32.0f),
			 (int)floorf((my - 16.0f) / 32.0f) + 1);
	} else {
		snprintf(square, sizeof(square), "%.15s",
			 map_zone_name(m->zone));
	}
	gmap_guide(x0, y0, k, mx, my, ours && m->number == number);
	ui_fill(GMAP_EDGE + 2, GMAP_H - 22,
		GMAP_EDGE + 6 + ui_print_width(square), GMAP_H - 4,
		0x00000090u);
	ui_print(GMAP_EDGE + 4, GMAP_H - 21, square, UI_WHITE);
	for (int b = 0; b < GMAP_BUTTONS; ++b) {
		/* while marking, Maps clears the map's marks */
		const char *label = b == GB_MAPS && g_gmap_mode ?
					    "Clear" :
					    g_gmap_button[b];
		int lit = (b == GB_MAPS && g_gmap_list && !g_gmap_mode) ||
			  b == g_gmap_mode;
		float a0, a1, b0, b1;

		gmap_button_box(b, &a0, &a1, &b0, &b1);
		ui_fill(a0, b0, a1, b1, lit ? 0x806020D0u : 0x00000090u);
		ui_print(a0 + (a1 - a0 - ui_print_width(label)) / 2.0f,
			 b0 + 4.0f, label, UI_WHITE);
	}
	if (g_gmap_list) {
		ui_fill(4, 24, GMAP_BUTTON_X - 4,
			28 + GMAP_LIST_ROWS * GMAP_ROW_H, 0x101828E0u);
		for (int r = 0; r < GMAP_LIST_ROWS; ++r) {
			int at = g_gmap_list_top + r, k;
			const struct game_map *g = NULL;
			float y = 28 + r * GMAP_ROW_H;
			char row[40];

			if (at >= g_gmap_nrows)
				break;
			k = g_gmap_rows[at];
			if (at == g_gmap_at)
				ui_fill(6, y - 2, GMAP_BUTTON_X - 6,
					y + GMAP_ROW_H - 4, 0x806020D0u);
			if (g_gmap_group == -2) {
				snprintf(row, sizeof(row), "%.24s (%d)",
					 gmap_group_name(k),
					 gmap_group_size(k));
			} else if (k == GMAP_BACK) {
				snprintf(row, sizeof(row), "< %.24s",
					 gmap_group_name(g_gmap_group));
			} else {
				g = &g_gmaps[k];
				snprintf(row, sizeof(row), "%.24s %u",
					 map_zone_name(g->zone),
					 g->number + 1u);
			}
			ui_print(10, y, row,
				 g && g == m ? 0xFFE080FFu : UI_WHITE);
		}
		if (!g_gmap_nrows)
			ui_print(10, 28, "No maps.", UI_WHITE);
	}
	if (g_wf)
		wf_draw();
	ui_fill(0, GMAP_H, UI_W, UI_H, 0x18203CFFu);
	draw_tab_row();
	ui_screen(UI_BOTTOM);
	ui_render_map(g_map_target);
	return 1;
}

/* the grid square we stand in on our zone's map, "(F-8)"; 0 for none */
static int our_square(char *out, size_t size)
{
	static int number;
	const struct game_map *m;
	int on = col_map(g_me[0], g_me[1], g_me[2]);
	float mx, my;

	if (on >= 0)
		number = on;
	m = game_map(g_pack_zone, number);
	if (!m && number)
		m = game_map(g_pack_zone, 0);
	if (!m)
		return 0;
	game_map_texel(m, g_me, &mx, &my);
	snprintf(out, size, "(%c-%d)", 'A' + (int)floorf((mx - 16.0f) / 32.0f),
		 (int)floorf((my - 16.0f) / 32.0f) + 1);
	return 1;
}

/* a tap on the map: a button, or in the list a map to show */
static void gmap_tap(int px, int py)
{
	float a0, a1, b0, b1;

	if (py >= GMAP_H) /* the tabs' row */
		return;
	if (g_wf) {
		int r = (py - WF_ROWS_Y + 2) / GMAP_ROW_H;

		if (py >= WF_ROWS_Y - 2 && r < wf_visible())
			wf_pick(g_wf_top + r);
		return;
	}
	if (px >= GMAP_BUTTON_X) {
		for (int b = 0; b < GMAP_BUTTONS; ++b) {
			gmap_button_box(b, &a0, &a1, &b0, &b1);
			if (py < b0 || py >= b1 || px < a0 || px >= a1)
				continue;
			gmap_k();
			if (b == GB_IN &&
			    g_gmap_zoom + 1 < (int)ARRAY_SIZE(g_gmap_zooms))
				++g_gmap_zoom;
			else if (b == GB_OUT && g_gmap_zoom > 0)
				--g_gmap_zoom;
			else if (b == GB_CENTER) {
				/* back to our own map, on us */
				g_gmap_zone = -1;
				g_gmap_pick = -1;
				g_gmap_follow = 1;
			}
			if (b == GB_MAPS && g_gmap_mode && g_gmap_shown) {
				marks_clear(g_gmap_shown->zone,
					    g_gmap_shown->number);
			} else if (b == GB_MAPS) {
				g_gmap_list = !g_gmap_list;
				g_gmap_group = -2;
				if (g_gmap_list)
					gmap_list_make();
			}
			if (b == GB_FIND)
				wf_open();
			if (b == GB_PIN || b == GB_DRAW) {
				g_gmap_mode = g_gmap_mode == b ? 0 : b;
				g_gmap_list = 0;
			}
			return;
		}
		return;
	}
	if (g_gmap_mode == GB_PIN && !g_gmap_list && g_gmap_shown) {
		float x = (px - g_gmap_x0) / g_gmap_scale;
		float y = (py - g_gmap_y0) / g_gmap_scale;
		int at = pin_at(x, y);

		if (at >= 0)
			mark_remove(at);
		else if (x >= 0 && y >= 0 && x < GMAP_SIZE && y < GMAP_SIZE)
			mark_add(g_gmap_shown->zone, g_gmap_shown->number,
				 MARK_PIN, x, y);
		marks_save();
		return;
	}
	if (g_gmap_list && py >= 28)
		gmap_list_pick(g_gmap_list_top + (py - 28) / GMAP_ROW_H);
}

#define GMAP_PAN 4.0f /* pixels a frame the D-pad moves the map */

/*
 * The D-pad on the Map tab: with the list open, up and down choose a
 * row, A picks it and B goes back; else it moves the map. 1 when it took
 * the keys.
 */
static int gmap_pad(u32 down, u32 held)
{
	if (g_wf)
		return wf_pad(down);
	float k;

	if (g_gmap_list) {
		if (down & (KEY_DUP | KEY_DDOWN) && g_gmap_nrows) {
			g_gmap_at += down & KEY_DDOWN ? 1 : -1;
			g_gmap_at = (g_gmap_at + g_gmap_nrows) % g_gmap_nrows;
			gmap_list_scroll();
		}
		if (down & KEY_A)
			gmap_list_pick(g_gmap_at);
		if (down & KEY_B && g_gmap_group != -2) {
			g_gmap_group = -2;
			gmap_list_make();
		} else if (down & KEY_B) {
			g_gmap_list = 0;
		}
		return !!(down & (KEY_DUP | KEY_DDOWN | KEY_DLEFT | KEY_DRIGHT |
				  KEY_A | KEY_B));
	}
	if (!(held & (KEY_DUP | KEY_DDOWN | KEY_DLEFT | KEY_DRIGHT)))
		return 0;
	k = gmap_k();
	g_gmap_follow = 0;
	g_gmap_mid[0] += (held & KEY_DRIGHT ? GMAP_PAN :
			  held & KEY_DLEFT  ? -GMAP_PAN :
					      0.0f) /
			 k;
	g_gmap_mid[1] += (held & KEY_DDOWN ? GMAP_PAN :
			  held & KEY_DUP   ? -GMAP_PAN :
					     0.0f) /
			 k;
	g_gmap_mid[0] = fminf(fmaxf(g_gmap_mid[0], 0.0f), GMAP_SIZE);
	g_gmap_mid[1] = fminf(fmaxf(g_gmap_mid[1], 0.0f), GMAP_SIZE);
	return 1;
}

/*
 * The map's touches: a tap (let go where it began) taps; a drag moves
 * the map, or the list while it shows
 */
static void gmap_touch(void)
{
	static int held, moved, sx, sy, lx, ly, drawing;
	touchPosition t;

	if (!(keys_held() & KEY_TOUCH)) {
		if (held && !moved && !drawing)
			gmap_tap(sx, sy);
		if (drawing)
			marks_save();
		held = drawing = 0;
		return;
	}
	hidTouchRead(&t);
	if (!held && t.py >= GMAP_H)
		return; /* the tabs' (keys()) */
	/* Find's keys are kb_touches()'s */
	if (!held && g_wf == WF_TYPING && t.py >= WF_KB_Y)
		return;
	if (!held) {
		held = 1;
		moved = 0;
		sx = lx = t.px;
		sy = ly = t.py;
		return;
	}
	if (abs(t.px - sx) > GMAP_DRAG || abs(t.py - sy) > GMAP_DRAG)
		moved = 1;
	if (g_wf)
		return;
	if (moved && g_gmap_mode == GB_DRAW && !g_gmap_list && g_gmap_shown &&
	    sx < GMAP_BUTTON_X) {
		float x = (t.px - g_gmap_x0) / g_gmap_scale;
		float y = (t.py - g_gmap_y0) / g_gmap_scale;

		x = fminf(fmaxf(x, 0.0f), GMAP_SIZE - 1);
		y = fminf(fmaxf(y, 0.0f), GMAP_SIZE - 1);
		if (!drawing) {
			drawing = mark_add(g_gmap_shown->zone,
					   g_gmap_shown->number, MARK_STROKE,
					   (sx - g_gmap_x0) / g_gmap_scale,
					   (sy - g_gmap_y0) / g_gmap_scale) >=
				  0;
		}
		if (drawing && (abs(t.px - lx) >= 2 || abs(t.py - ly) >= 2)) {
			mark_point(x, y);
			lx = t.px;
			ly = t.py;
		}
		return;
	}
	if (moved && g_gmap_list) {
		int rows = (sy - t.py) / GMAP_ROW_H;
		int most = g_gmap_nrows - GMAP_LIST_ROWS;

		if (rows) {
			g_gmap_list_top += rows;
			sy -= rows * GMAP_ROW_H;
		}
		g_gmap_list_top = g_gmap_list_top > most ? most :
							   g_gmap_list_top;
		g_gmap_list_top = g_gmap_list_top < 0 ? 0 : g_gmap_list_top;
	} else if (moved) {
		float k = gmap_k();

		g_gmap_follow = 0;
		g_gmap_mid[0] -= (t.px - lx) / k;
		g_gmap_mid[1] -= (t.py - ly) / k;
		g_gmap_mid[0] = fminf(fmaxf(g_gmap_mid[0], 0.0f), GMAP_SIZE);
		g_gmap_mid[1] = fminf(fmaxf(g_gmap_mid[1], 0.0f), GMAP_SIZE);
	}
	lx = t.px;
	ly = t.py;
}

static void render_map(void)
{
	C3D_Mtx proj, view, vp;
	float w = MAP_HALF * 320.0f / 240.0f;
	C3D_FVec eye, at, up;
	u32 tris = 0;

	if (render_game_map())
		return;

	eye = FVec3_New(g_me[0], g_me[1] + MAP_ABOVE * g_up, g_me[2]);
	at = FVec3_New(g_me[0], g_me[1] - 100.0f * g_up, g_me[2]);
	/* north (+z) up, as the game's maps */
	up = FVec3_New(0.0f, 0.0f, 1.0f);
	Mtx_LookAt(&view, eye, at, up, true);
	Mtx_OrthoTilt(&proj, -w, w, -MAP_HALF, MAP_HALF, 0.0f, 200.0f, true);
	Mtx_Multiply(&vp, &proj, &view);

	C3D_RenderTargetClear(g_map_target, C3D_CLEAR_ALL, 0x202830FF, 0);
	C3D_FrameDrawOn(g_map_target);
	C3D_FVUnifMtx4x4(GPU_VERTEX_SHADER, g_u_proj, &proj);
	g_comb = -1;
	for (int pass = 0; pass < 2; ++pass) {
		set_pass(pass);
		for (u32 i = 0; i < g_head->ncell; ++i) {
			const struct pack_cell *c = &g_cells[i];

			if (g_geo[i].d > MAP_RANGE ||
			    state_of(&g_geo[i]) != GEO_IN || !visible(&vp, c))
				continue;
			g_geo[i].used = g_frame;
			for (u32 k = 0; k < c->far_count; ++k) {
				const struct pack_batch *b =
					&g_batches[c->far_first + k];

				if (!(b->flags & B_BLEND) == !pass)
					draw_batch(b, cell_base(i), &view,
						   &tris);
			}
		}
	}
	/* the markers over all, ours last */
	C3D_DepthTest(false, GPU_ALWAYS, GPU_WRITE_COLOR);
	C3D_AlphaTest(false, GPU_ALWAYS, 0);
	C3D_AlphaBlend(GPU_BLEND_ADD, GPU_BLEND_ADD, GPU_ONE, GPU_ZERO, GPU_ONE,
		       GPU_ZERO);
	for (int i = 0; i < XI_ENTITIES; ++i) {
		const struct xi_entity *e = &g_zone.entity[i];
		u32 colour = i == g_target ? MAP_TARGET :
			     crystal(e)	   ? MAP_CRYSTAL :
			     e->is_player  ? MAP_PLAYER :
			     e->monster	   ? MAP_MONSTER :
					     MAP_NPC;

		if (!e->seen || e->hidden || e->kind == XI_NONE ||
		    e->id == g_zone.login->character)
			continue;
		marker(&view, e->pos, e->yaw,
		       i == g_target || crystal(e) ? 1.4f : 0.9f, colour);
	}
	marker(&view, g_me, g_me_yaw, 1.4f, MAP_ME);
	g_comb = -1;
}

/* the map on the bottom screen in place of the text, or the text back */
static void map_on(int on)
{
	static const short tri[3][8] = { { 2, 0, 0, 0, 0, 0, 0, 0 },
					 { -1, 0, 1, 0, 0, 0, 0, 0 },
					 { -1, 0, -1, 0, 0, 0, 0, 0 } };

	if (!g_map_target) {
		g_map_target = C3D_RenderTargetCreate(240, 320, GPU_RB_RGBA8,
						      GPU_RB_DEPTH24_STENCIL8);
		g_marker = linearAlloc(sizeof(tri));
		if (!g_map_target || !g_marker)
			return;
		memcpy(g_marker, tri, sizeof(tri));
		GSPGPU_FlushDataCache(g_marker, sizeof(tri));
	}
	if (on == g_map)
		return;
	if (on)
		ui_show(0);
	g_map = on;
	/*
	 * Unlinking the bottom screen unlinks whatever is on it. A page
	 * opened over the map has put the UI's target there, and it stays.
	 */
	if (g_map)
		C3D_RenderTargetSetOutput(g_map_target, GFX_BOTTOM, GFX_LEFT,
					  MAP_TRANSFER_FLAGS);
	else if (g_map_target->linked)
		C3D_RenderTargetSetOutput(NULL, GFX_BOTTOM, GFX_LEFT, 0);
}

/*
 * The bottom screen's tabs, named on its last row: one touched, SELECT
 * for the next, Y for the map and back. A tab's text goes to the screen
 * only while it shows (on_tab()), else to the console no screen shows;
 * text of no tab goes to the Debug tab's.
 */
enum { TAB_MAIN, TAB_MAP, TAB_CHAT, TAB_PARTY, TAB_LS, TAB_DEBUG, TABS };
static int g_tab, g_last_tab, g_main;

/*
 * Whether tab's console text is on the screen. Text no screen shows
 * is not printed: the console draws each letter, a log's rows take
 * tens of milliseconds, and set_tab() prints it all again.
 */
static int console_shows(int tab)
{
	return g_tab == tab && !g_main && !g_map && !ui_shown();
}

static void on_tab(int tab)
{
	consoleSelect(console_shows(tab) ? g_text : &g_hidden);
}

static void set_tab(int tab);

/*
 * Characters put together from their race and Look (gear.c), when
 * sdmc:/3ds/xinet has tools/gear3ds.py's files and a crowd.txt: a line
 * each, the race, the Look's 9 words, x, y, z and yaw
 * (gear3ds.py --crowd).
 */
/*
 * The players the zone server tells of, put together from their race and
 * Look (gear.c) and moved to where it says they are. Each frame, what the
 * server sent is taken without waiting. The sign-in is the one remembered
 * on this console, or typed in (platforms/3ds/net/session.c).
 */
static struct xi_login g_login;
static struct xi_huffman g_huffman;
static u32 g_player[XI_ENTITIES]; /* the id each entity was drawn as */
/* the id each one's mount was drawn as, 0 for none */
static u32 g_ridden[XI_ENTITIES];
/* each angler's rod as gear.c draws it (ROD_ID), 0 for none */
static u32 g_rod[XI_ENTITIES];
static u32 g_logged[XI_ENTITIES]; /* the id each entity was logged as */
/* the model each was drawn with, and whether its not being drawn is logged */
static u16 g_model_was[XI_ENTITIES];
static u8 g_unmade[XI_ENTITIES];
static FILE *g_log;

/* a line in sdmc:/3ds/xinet/zone_log.txt, which is kept short */
/*
 * The log's lines wait in memory, and a thread of its own writes them
 * every LOG_EVERY_MS: a write to the card waits for any other thread's
 * read, which can take hundreds of milliseconds. Lines past LOG_WAITING
 * bytes before the thread writes are lost.
 */
#define LOG_WAITING (32u << 10)
#define LOG_EVERY_MS 500
/*
 * For the first LOG_AT_ONCE_MS each line is written as it comes, so a
 * freeze while the first zone loads leaves its last line on the card
 */
#define LOG_AT_ONCE_MS 30000
static u64 g_log_opened;
static char g_log_wait[LOG_WAITING];
static u32 g_log_waits;
static LightLock g_log_lock;
static Thread g_log_writer;
static int g_log_quit; /* __atomic */

/* what waits written, by the writer and at the end */
static void log_write(void)
{
	static char out[LOG_WAITING];
	u32 n;

	LightLock_Lock(&g_log_lock);
	n = g_log_waits;
	memcpy(out, g_log_wait, n);
	g_log_waits = 0;
	LightLock_Unlock(&g_log_lock);
	if (n && g_log) {
		io_lock();
		fwrite(out, 1, n, g_log);
		fflush(g_log);
		io_unlock();
	}
}

static void log_writer(void *arg)
{
	(void)arg;
	while (!__atomic_load_n(&g_log_quit, __ATOMIC_ACQUIRE)) {
		svcSleepThread(LOG_EVERY_MS * 1000000LL);
		log_write();
	}
}

static void log_close(void)
{
	if (g_log_writer) {
		__atomic_store_n(&g_log_quit, 1, __ATOMIC_RELEASE);
		threadJoin(g_log_writer, U64_MAX);
		threadFree(g_log_writer);
		g_log_writer = NULL;
	}
	log_write();
}

/* the most log_line() calls a run writes: about 2 MB, an hour or more */
#define LOG_CALLS 40000

void log_line(const char *fmt, ...)
{
	static u32 lines;
	char line[256];
	va_list ap;
	int n;

	/* the run before's log is kept beside this one's */
	if (!g_log) {
		s32 prio = 0x30;

		remove("sdmc:/3ds/xinet/zone_log_prev.txt");
		rename("sdmc:/3ds/xinet/zone_log.txt",
		       "sdmc:/3ds/xinet/zone_log_prev.txt");
		g_log = fopen("sdmc:/3ds/xinet/zone_log.txt", "w");
		g_log_opened = osGetTime();
		LightLock_Init(&g_log_lock);
		svcGetThreadPriority(&prio, CUR_THREAD_HANDLE);
		g_log_writer = threadCreate(log_writer, NULL, 32 * 1024,
					    prio + 1, -2, false);
	}
	if (!g_log || ++lines > LOG_CALLS)
		return;
	va_start(ap, fmt);
	n = vsnprintf(line, sizeof(line), fmt, ap);
	va_end(ap);
	if (n < 0)
		return;
	if ((size_t)n >= sizeof(line))
		n = sizeof(line) - 1;
	LightLock_Lock(&g_log_lock);
	if (g_log_waits + n <= LOG_WAITING) {
		memcpy(g_log_wait + g_log_waits, line, n);
		g_log_waits += n;
	}
	LightLock_Unlock(&g_log_lock);
	if (!g_log_writer || osGetTime() - g_log_opened < LOG_AT_ONCE_MS)
		log_write();
}

/*
 * How many of each message type the server sent since the sign-in. A
 * star marks a type no reader took. Logged at each zone change and at
 * the end, so a log cut short still has the counts.
 */
static void log_counts(const struct xi_zone *z)
{
	char line[200];
	int n = 0;

	for (int t = 0; t < 512; ++t) {
		if (!z->counts[t])
			continue;
		n += snprintf(line + n, sizeof(line) - n, " %03X:%lu%s", t,
			      z->counts[t],
			      z->unread[t >> 3] & 1 << (t & 7) ? "*" : "");
		if (n > (int)sizeof(line) - 24) {
			log_line("counts:%s\n", line);
			n = 0;
		}
	}
	if (n)
		log_line("counts:%s\n", line);
	log_line("largest packet %lu bytes, %lu reads failed (error %d)\n",
		 z->largest, z->recv_failed, z->recv_error);
}
/* characters drawn, and of the NPCs those in player gear and the others */
static u32 g_players, g_dressed, g_modelled, g_models_drawn;
static int g_net, g_placed;
static u32 g_changes; /* the zone changes taken */
static u64 g_waited; /* when the wait for a zone was last logged */
static u32 g_moved; /* the times the server put us somewhere (0x065) */
static int g_pack_zone = -1; /* the zone the pack is for */
/* where each entity was told to stand, and the height it is drawn at */
/*
 * Where each other entity is drawn: between the places the server last
 * gave (walk.c), on the ground under it (ground()).
 */

/*
 * How long each entity has stood where it was told: it runs until STILL
 * seconds of it, as it may reach its place a moment before the next one
 * comes, and a motion changed starts over.
 */
static float g_still[XI_ENTITIES];
/* each entity's status (xi_entity's) when last drawn, to see it die */
static u8 g_status[XI_ENTITIES];
/* doors and such, which are not drawn */
static u8 g_other_status[XI_ENTITIES];
#define STILL 0.25f

/*
 * The way each entity is drawn facing: it turns to the server's, most
 * of the way in about 1 / TURN seconds, the shorter way round.
 */
static float g_shown_yaw[XI_ENTITIES];
#define TURN 10.0f

static void turn(int i, float to, int fresh, float dt)
{
	float d = remainderf(to - g_shown_yaw[i], 6.2831853f);

	if (fresh)
		g_shown_yaw[i] = to;
	else
		g_shown_yaw[i] += d * fminf(1.0f, TURN * dt);
}

/*
 * Actors on their marks for a scene (ev_mark()): each stays there while
 * the event runs, as the server's updates would move it back, and goes
 * back to where it was when the event ends. Our own character is moved
 * too, as the PC client moves it, and back again after.
 */
#define MARKED 16
static struct {
	int i;
	float pos[3], yaw, was[3], was_yaw;
	int turns;
} g_marked[MARKED];
static int g_nmarked;
/* our own mark: whether there is one, and where we stood before it */
static int g_self_marked;
static float g_self_was[3], g_self_was_yaw;

static void keep_marks(int running)
{
	struct ev_mark m;

	while (ev_mark(&m)) {
		int i = -1, k;

		for (int j = 0; j < XI_ENTITIES && i < 0; ++j)
			if (g_zone.entity[j].seen &&
			    g_zone.entity[j].id == m.who)
				i = j;
		if (m.who == g_zone.login->character) {
			if (!g_self_marked) {
				g_self_marked = 1;
				memcpy(g_self_was, g_me, sizeof(g_me));
				g_self_was_yaw = g_me_yaw;
			}
			g_me[0] = m.pos[0];
			g_me[1] = ground(m.pos[0], m.pos[1], m.pos[2]);
			g_me[2] = m.pos[2];
			if (m.turns)
				g_me_yaw = m.yaw;
			log_line("mark us at %.1f %.1f %.1f\n", m.pos[0],
				 m.pos[1], m.pos[2]);
			continue;
		}
		if (i < 0 || i == g_zone.self_index)
			continue;
		for (k = 0; k < g_nmarked && g_marked[k].i != i; ++k)
			;
		if (k == g_nmarked) {
			if (k == MARKED)
				continue;
			++g_nmarked;
			g_marked[k].i = i;
			memcpy(g_marked[k].was, g_zone.entity[i].pos, 12);
			g_marked[k].was_yaw = g_zone.entity[i].yaw;
		}
		memcpy(g_marked[k].pos, m.pos, 12);
		g_marked[k].yaw = m.yaw;
		g_marked[k].turns = m.turns;
		/* put there at once, not walked: the next glide() snaps */
		if (!m.walks)
			g_shown_ok[i] = 0;
		log_line("mark %lu at %.1f %.1f %.1f%s\n", (unsigned long)m.who,
			 m.pos[0], m.pos[1], m.pos[2],
			 m.walks ? ", walking" : "");
	}
	for (int k = 0; k < g_nmarked; ++k) {
		struct xi_entity *e = &g_zone.entity[g_marked[k].i];

		if (running) {
			memcpy(e->pos, g_marked[k].pos, 12);
			if (g_marked[k].turns)
				e->yaw = g_marked[k].yaw;
		} else {
			memcpy(e->pos, g_marked[k].was, 12);
			e->yaw = g_marked[k].was_yaw;
			g_shown_ok[g_marked[k].i] = 0;
		}
	}
	if (!running && g_self_marked) {
		memcpy(g_me, g_self_was, sizeof(g_me));
		g_me_yaw = g_self_was_yaw;
		g_self_marked = 0;
	}
	if (!running)
		g_nmarked = 0;
}

/* how fast each entity goes where it is drawn, units a second */
static float g_pace[XI_ENTITIES];
/* the server's height each entity's ground was found for */
static float g_ground_for[XI_ENTITIES];

/*
 * 1 while the entity moves toward its place (walk.c). The ground is
 * looked for again only when it moves: ground() can read collision
 * cells from the card, and most NPCs stand still.
 */
static int glide(int i, const struct xi_entity *e)
{
	float *s = g_shown[i], at[2];
	int moving;

	if (!g_shown_ok[i]) {
		s[0] = e->pos[0];
		s[2] = e->pos[2];
		s[1] = ground(s[0], e->pos[1], s[2]);
		g_ground_for[i] = e->pos[1];
		g_shown_ok[i] = 1;
		walk_reset(i, s[0], s[2]);
		return 0;
	}
	moving =
		walk_step(i, e->pos[0], e->pos[2], osGetTime(), at, &g_pace[i]);
	if (at[0] == s[0] && at[1] == s[2] && e->pos[1] == g_ground_for[i])
		return moving;
	s[0] = at[0];
	s[2] = at[1];
	s[1] = ground(s[0], s[1], s[2]);
	g_ground_for[i] = e->pos[1];
	return moving;
}

/*
 * The zone's surface under x, z nearest the height y, from the near
 * models of the cells around it; y itself when there is none. The game
 * stands its own character on the ground, and the server's height may
 * be off it.
 */
/* the height of triangle p over x, z, seen from above; 0 when not over */
static int over(float p[3][3], float x, float z, float *h)
{
	float d = (p[1][2] - p[2][2]) * (p[0][0] - p[2][0]) +
		  (p[2][0] - p[1][0]) * (p[0][2] - p[2][2]);
	float a, e;

	if (fabsf(d) < 1e-9f)
		return 0;
	a = ((p[1][2] - p[2][2]) * (x - p[2][0]) +
	     (p[2][0] - p[1][0]) * (z - p[2][2])) /
	    d;
	e = ((p[2][2] - p[0][2]) * (x - p[2][0]) +
	     (p[0][0] - p[2][0]) * (z - p[2][2])) /
	    d;
	if (a < 0.0f || e < 0.0f || a + e > 1.0f)
		return 0;
	*h = a * p[0][1] + e * p[1][1] + (1.0f - a - e) * p[2][1];
	return 1;
}

/* how flat the last ground() found is: 1 level, 0 a wall */
static float g_flat = 1.0f;

/* the up part of triangle p's unit normal, either way up */
static float flatness(float p[3][3])
{
	float u[3], v[3], n[3], l;

	for (int j = 0; j < 3; ++j) {
		u[j] = p[1][j] - p[0][j];
		v[j] = p[2][j] - p[0][j];
	}
	n[0] = u[1] * v[2] - u[2] * v[1];
	n[1] = u[2] * v[0] - u[0] * v[2];
	n[2] = u[0] * v[1] - u[1] * v[0];
	l = sqrtf(n[0] * n[0] + n[1] * n[1] + n[2] * n[2]);
	return l > 0.0f ? fabsf(n[1]) / l : 1.0f;
}

/* the surface nearest the height y over x, z of one batch */
static void batch_ground(const struct pack_batch *b, const u8 *geo, float x,
			 float y, float z, float *best, float *gap)
{
	const s16 *v = (const s16 *)(geo + b->voff);
	const u16 *ix = (const u16 *)(geo + b->ioff);

	for (u32 t = 0; t + 2 < b->indices; t += 3) {
		float p[3][3], h;

		for (int n = 0; n < 3; ++n)
			for (int j = 0; j < 3; ++j)
				p[n][j] = b->org[j] +
					  b->scale * v[8 * ix[t + n] + j];
		if (over(p, x, z, &h) && fabsf(h - y) < *gap) {
			*gap = fabsf(h - y);
			*best = h;
			g_flat = flatness(p);
		}
	}
}

static float ground(float x, float y, float z)
{
	float best = y, gap = 1e30f;

	g_flat = 1.0f;
	/* the Mog House with no pack of its room: flat ground */
	if (town_hidden())
		return y;
	if (lift_floor(x, y, z, &best))
		return best;
	/* the game's own collision mesh, when the card has it */
	if (col_ready()) {
		col_floor(x, y, z, MAX_STEP, 1, &best);
		return best;
	}
	for (u32 i = 0; i < g_head->ncell; ++i) {
		const struct pack_cell *c = &g_cells[i];

		if (x < c->lo[0] || x > c->hi[0] || z < c->lo[2] ||
		    z > c->hi[2] || state_of(&g_geo[i]) != GEO_IN)
			continue;
		for (u32 k = 0; k < c->near_count; ++k) {
			const struct pack_batch *b =
				&g_batches[c->near_first + k];

			if (!(b->flags & B_BLEND))
				batch_ground(b, cell_base(i), x, y, z, &best,
					     &gap);
		}
	}
	return best;
}

/*
 * The first of a batch's triangles the segment a to a + d crosses, as a
 * part of d in *hit (Moller and Trumbore's test)
 */
static void batch_ray(const struct pack_batch *b, const u8 *geo,
		      const float a[3], const float d[3], float *hit)
{
	const s16 *v = (const s16 *)(geo + b->voff);
	const u16 *ix = (const u16 *)(geo + b->ioff);

	for (u32 t = 0; t + 2 < b->indices; t += 3) {
		float p[3][3], e1[3], e2[3], q[3], r[3], o[3], det, u, w, k;

		for (int n = 0; n < 3; ++n)
			for (int j = 0; j < 3; ++j)
				p[n][j] = b->org[j] +
					  b->scale * v[8 * ix[t + n] + j];
		for (int j = 0; j < 3; ++j) {
			e1[j] = p[1][j] - p[0][j];
			e2[j] = p[2][j] - p[0][j];
			o[j] = a[j] - p[0][j];
		}
		q[0] = d[1] * e2[2] - d[2] * e2[1];
		q[1] = d[2] * e2[0] - d[0] * e2[2];
		q[2] = d[0] * e2[1] - d[1] * e2[0];
		det = e1[0] * q[0] + e1[1] * q[1] + e1[2] * q[2];
		if (fabsf(det) < 1e-9f)
			continue;
		u = (o[0] * q[0] + o[1] * q[1] + o[2] * q[2]) / det;
		if (u < 0.0f || u > 1.0f)
			continue;
		r[0] = o[1] * e1[2] - o[2] * e1[1];
		r[1] = o[2] * e1[0] - o[0] * e1[2];
		r[2] = o[0] * e1[1] - o[1] * e1[0];
		w = (d[0] * r[0] + d[1] * r[1] + d[2] * r[2]) / det;
		if (w < 0.0f || u + w > 1.0f)
			continue;
		k = (e2[0] * r[0] + e2[1] * r[1] + e2[2] * r[2]) / det;
		if (k >= 0.0f && k < *hit)
			*hit = k;
	}
}

/*
 * How far from a to b the zone's solid surfaces let a line go, from 0
 * to 1: the near models of the cells whose boxes it passes through
 */
static float ray(const float a[3], const float b[3])
{
	float d[3], lo[3], hi[3], hit = 1.0f;

	for (int j = 0; j < 3; ++j) {
		d[j] = b[j] - a[j];
		lo[j] = fminf(a[j], b[j]);
		hi[j] = fmaxf(a[j], b[j]);
	}
	for (u32 i = 0; i < g_head->ncell; ++i) {
		const struct pack_cell *c = &g_cells[i];

		if (hi[0] < c->lo[0] || lo[0] > c->hi[0] || hi[1] < c->lo[1] ||
		    lo[1] > c->hi[1] || hi[2] < c->lo[2] || lo[2] > c->hi[2] ||
		    state_of(&g_geo[i]) != GEO_IN)
			continue;
		for (u32 k = 0; k < c->near_count; ++k) {
			const struct pack_batch *b =
				&g_batches[c->near_first + k];

			if (!(b->flags & B_BLEND))
				batch_ray(b, cell_base(i), a, d, &hit);
		}
	}
	return hit;
}

/*
 * A closed door that x, y, z steps into. The mesh has the doorway open,
 * so the door's place stands in for it. Steps away from it are let.
 */
static int shut_door(float x, float y, float z)
{
	for (int i = 0; i < XI_ENTITIES; ++i) {
		const struct xi_entity *e = &g_zone.entity[i];
		float dx = e->pos[0] - x, dz = e->pos[2] - z;
		float mx = e->pos[0] - g_me[0], mz = e->pos[2] - g_me[2];
		float d = dx * dx + dz * dz;

		if (e->seen && e->kind == XI_OTHER &&
		    e->status == DOOR_CLOSED && fabsf(e->pos[1] - y) < 3.0f &&
		    d < DOOR_WIDTH * DOOR_WIDTH && d < mx * mx + mz * mz)
			return 1;
	}
	return 0;
}

/* a door (an entity of XI_OTHER's, named so) within reach of x, z */
static int near_door(float x, float z)
{
	for (int i = 0; i < XI_ENTITIES; ++i) {
		const struct xi_entity *e = &g_zone.entity[i];
		float dx = e->pos[0] - x, dz = e->pos[2] - z;

		if (e->seen && e->kind == XI_OTHER &&
		    dx * dx + dz * dz < DOOR_REACH * DOOR_REACH)
			return 1;
	}
	return 0;
}
