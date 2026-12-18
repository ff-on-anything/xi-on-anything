/*
 * Part of zone_main.c, which includes it:
 * installed furniture, the sky and the weather.
 */

/*
 * Where an installed piece stands, from its extra data (byte 1: its
 * floor; bytes 6 to 9: its column or wall place, level, row and
 * rotation): mv moved there. 0 when it is on the other floor.
 */
static int furn_place(const struct furn_entry *e, const u8 *ext, C3D_Mtx *mv)
{
	int up = ext[1] & FURN_UPSTAIRS, turn = ext[9] & 3;
	float x, y, z;

	if (!(ext[1] & FURN_INSTALLED) || up != !!g_zone.mog_upstairs)
		return 0;
	if (e->flags & FURN_WALL) {
		int floor = up				      ? FURN_UP :
			    g_zone.mog_room == FURN_OWN_WALLS ? FURN_DOWN_OWN :
								FURN_DOWN;

		if (ext[6] >= g_furn.nwalls[floor])
			return 0;
		x = g_furn.wall[floor][ext[6]].p[0];
		y = g_furn.wall[floor][ext[6]].p[1];
		z = g_furn.wall[floor][ext[6]].p[2];
	} else {
		int w = turn & 1 ? e->depth : e->width;
		int d = turn & 1 ? e->width : e->depth;

		x = ((int)ext[6] - g_furn.middle[up][0] + w * 0.5f) * FURN_CELL;
		y = -(int)ext[7] * FURN_LEVEL;
		z = ((int)ext[8] - g_furn.middle[up][1] + d * 0.5f) * FURN_CELL;
	}
	Mtx_Translate(mv, x, y, z, true);
	Mtx_RotateY(mv, turn * (float)M_PI_2, true);
	return 1;
}

/*
 * The piece the Layout page is placing: where it would go, as its extra
 * data would say, drawn there, blinking, in place of where it stands
 */
static struct {
	int on, changed, row;
	u8 bag, slot;
	u8 ext[XI_ITEM_EXT];
} g_lay;

static void draw_furniture(const C3D_Mtx *view, u32 *tris)
{
	static const u8 safes[] = { MOG_SAFE, MOG_SAFE2 };

	if (!furn_open())
		return;
	for (size_t s = 0; s < ARRAY_SIZE(safes); ++s) {
		for (int k = 1; k < XI_BAG_SLOTS; ++k) {
			const struct xi_item *it = &g_zone.bag[safes[s]][k];
			int placing = g_lay.on && g_lay.bag == safes[s] &&
				      g_lay.slot == k;
			const u8 *ext = placing ? g_lay.ext : it->ext;
			const struct furn_entry *e;
			struct furn_model *m;
			C3D_Mtx mv = *view;

			if (!it->id || !(ext[1] & FURN_INSTALLED) ||
			    (placing && g_frame & 16))
				continue;
			e = furn_entry(it->id);
			if (!e || !furn_place(e, ext, &mv))
				continue;
			m = furn_model(e);
			for (u32 b = 0; m && b < m->nbatch; ++b) {
				const struct pack_batch *p = &m->batch[b];

				draw_with(p, m->geo, &mv,
					  p->tex < m->ntex ? &m->tex[p->tex] :
							     NULL,
					  tris);
			}
		}
	}
}

/*
 * How much nearer a blended layer is drawn, in depth (1 the near plane):
 * the grass laid on the ground lies on it, and would lose to it by turns
 * as the camera moves. The game biases its blended layers so too.
 */
#define BLEND_BIAS 3e-5f

static void set_pass(int blended)
{
	C3D_DepthMap(true, -1.0f, blended ? BLEND_BIAS : 0.0f);
	if (blended) {
		C3D_DepthTest(true, GPU_GEQUAL, GPU_WRITE_COLOR);
		C3D_AlphaBlend(GPU_BLEND_ADD, GPU_BLEND_ADD, GPU_SRC_ALPHA,
			       GPU_ONE_MINUS_SRC_ALPHA, GPU_SRC_ALPHA,
			       GPU_ONE_MINUS_SRC_ALPHA);
	} else {
		C3D_DepthTest(true, GPU_GREATER, GPU_WRITE_ALL);
		C3D_AlphaBlend(GPU_BLEND_ADD, GPU_BLEND_ADD, GPU_ONE, GPU_ZERO,
			       GPU_ONE, GPU_ZERO);
	}
}

static void camera(C3D_Mtx *proj, C3D_Mtx *view)
{
	float f[3];
	C3D_FVec eye, at, up;

	forward(f);
	eye = FVec3_New(g_pos[0], g_pos[1], g_pos[2]);
	at = FVec3_New(g_pos[0] + f[0], g_pos[1] + f[1], g_pos[2] + f[2]);
	up = FVec3_New(0.0f, g_up, 0.0f);
	Mtx_LookAt(view, eye, at, up, true);
	/*
	 * Turned to stand FFXI's -y up, the view is the game's in a mirror:
	 * its across is turned back, so +x (east) shows on the right of a
	 * camera looking north, as the game shows it
	 */
	if (g_up < 0.0f)
		for (int k = 0; k < 4; ++k)
			view->r[0].c[k] = -view->r[0].c[k];
	Mtx_PerspTilt(proj, C3D_AngleFromDegrees(g_fov), C3D_AspectRatioTop,
		      0.5f, g_far, true);
}

/*
 * The 3D slider. Past 0, the top screen shows each eye its own picture,
 * so the world is drawn twice. The eyes meet at our character, which
 * stays at the screen while the world goes in behind. Both eyes'
 * triangles count against fit_budget(), so the draw distance shrinks to
 * pay for the second. docs/platforms/3ds-dev.md, "Stereoscopic 3D", has the
 * costs.
 */
#define EYES_APART 0.3f /* units between the eyes with the slider full up */
#define FOCUS_LEAST 1.5f
static C3D_RenderTarget *g_right;
static int g_3d_on;
static aptHookCookie g_apt_hook;

/*
 * HOME suspends us: the HOME Menu crashed taking the screens in 3D, so
 * a 2D frame goes up first. eyes() turns 3D on again after.
 */
static void on_apt(APT_HookType hook, void *param)
{
	(void)param;
	if (hook != APTHOOK_ONSUSPEND || !g_3d_on)
		return;
	gfxSet3D(false);
	C3D_RenderTargetSetOutput(NULL, GFX_TOP, GFX_RIGHT, 0);
	gfxScreenSwapBuffers(GFX_TOP, false);
	g_3d_on = 0;
	log_line("3d off for the HOME Menu\n");
}

static int eyes(C3D_Mtx *left, C3D_Mtx *right)
{
	static float logged;
	float slider = osGet3DSliderState(), d = 0.0f, focus;

	for (int i = 0; i < 3; ++i)
		d += (g_me[i] - g_pos[i]) * (g_me[i] - g_pos[i]);
	/* each change logged, so the log's frame rates read with or without */
	/*
	 * The right eye's target is linked to the screen only while 3D is
	 * on. The HOME Menu crashed on HOME with it linked and 3D off.
	 */
	if (slider <= 0.0f || !g_right) {
		if (g_3d_on) {
			gfxSet3D(false);
			C3D_RenderTargetSetOutput(NULL, GFX_TOP, GFX_RIGHT, 0);
			log_line("3d off\n");
		}
		g_3d_on = 0;
		return 0;
	}
	if (!g_3d_on || fabsf(slider - logged) >= 0.1f) {
		log_line("3d %s, slider %.2f\n", g_3d_on ? "slider" : "on",
			 slider);
		logged = slider;
	}
	if (!g_3d_on) {
		C3D_RenderTargetSetOutput(g_right, GFX_TOP, GFX_RIGHT,
					  DISPLAY_TRANSFER_FLAGS);
		gfxSet3D(true);
	}
	g_3d_on = 1;
	focus = fmaxf(FOCUS_LEAST, sqrtf(d));
	Mtx_PerspStereoTilt(left, C3D_AngleFromDegrees(g_fov),
			    C3D_AspectRatioTop, 0.5f, g_far,
			    -slider * EYES_APART, focus, true);
	Mtx_PerspStereoTilt(right, C3D_AngleFromDegrees(g_fov),
			    C3D_AspectRatioTop, 0.5f, g_far,
			    slider * EYES_APART, focus, true);
	return 1;
}

/*
 * The GPU draws about 6000 of the zone's triangles a millisecond. Past
 * TRI_BUDGET a frame, or when a frame needs more than FRAME_LATE ms
 * (perf_need_ms()) and so would miss 30 a second, the far models'
 * distance and the draw distance shrink by g_scale. The characters'
 * distance (g_char_far) shrinks with it, to CHAR_SCALE_MIN, and never
 * below GEAR_ALWAYS. All grow back slowly, once every frame for
 * SCALE_CALM_MS has had room: growing as soon as there was room made the
 * edge of the world come and go every few frames. The cells are still
 * read out to the full distance.
 */
#define TRI_BUDGET 110000
#define FRAME_LATE 32.0f
#define FRAME_ROOM 28.0f
#define SCALE_MIN 0.3f
#define CHAR_SCALE_MIN 0.6f
#define SCALE_CALM_MS 2000
static float g_scale = 1.0f;

static void fit_budget(u32 tris, float need)
{
	static u64 calm_from;
	u64 now = osGetTime();

	if (tris > TRI_BUDGET || need > FRAME_LATE) {
		g_scale = fmaxf(SCALE_MIN, g_scale * 0.93f);
		calm_from = now;
	} else if (tris >= TRI_BUDGET * 4 / 5 || need >= FRAME_ROOM) {
		calm_from = now;
	} else if (now - calm_from >= SCALE_CALM_MS) {
		g_scale = fminf(1.0f, g_scale * 1.01f);
	}
	gear_reach(fmaxf(CHAR_SCALE_MIN, g_scale), g_char_far);
}

static void standins(const C3D_Mtx *view);

/*
 * A door's leaves turn on their hinges as the server opens it (status 8)
 * and shuts it: its entity is the one between them. A leaf turns
 * DOOR_OPEN in DOOR_SECONDS.
 */
#define DOOR_OPEN 1.5707963f
#define DOOR_SECONDS 0.6f
#define DOOR_OPENED 8
#define LEAF_REACH 2.0f

/*
 * A lift ("@up" or "@dn") goes between the floor it rests at, its
 * hinge's height, and its other floor, door->turn away, as its entity's
 * trip says: over trip_secs from trip_from, status 10 takes an "@up"
 * lift up and an "@dn" lift down, status 11 the other way. Its
 * g_door_angle is how far it is from where it rests, and it carries
 * what stands within LIFT_HALF of it.
 */
#define LIFT_UP 10
#define LIFT_DOWN 11
#define LIFT_HALF 2.8f
static double vana_now(void);

static int is_lift(const struct pack_door *door)
{
	return door->tag[0] == '@';
}

static float lift_offset(const struct pack_door *door, float was)
{
	float top = fminf(0.0f, door->turn), bottom = fmaxf(0.0f, door->turn);
	float p, from, to;

	for (int i = 0; i < XI_ENTITIES; ++i) {
		const struct xi_entity *e = &g_zone.entity[i];
		float dx = e->pos[0] - door->hinge[0];
		float dz = e->pos[2] - door->hinge[2];

		if (!e->seen || dx * dx + dz * dz > LIFT_HALF * LIFT_HALF ||
		    (e->status != LIFT_UP && e->status != LIFT_DOWN) ||
		    !e->trip_secs)
			continue;
		p = (float)((vana_now() - e->trip_from) / e->trip_secs);
		p = fminf(1.0f, fmaxf(0.0f, p));
		/* up is -y */
		to = (e->status == LIFT_UP) == (door->tag[1] == 'u') ? top :
								       bottom;
		from = to == top ? bottom : top;
		return from + (to - from) * p;
	}
	return was;
}

static int in_lift(const struct pack_door *door, float x, float z)
{
	return fabsf(x - door->hinge[0]) < LIFT_HALF &&
	       fabsf(z - door->hinge[2]) < LIFT_HALF;
}

/* the floor of a lift at x, z within a step of y, in *h */
static int lift_floor(float x, float y, float z, float *h)
{
	for (u32 d = 0; d < g_ndoor; ++d) {
		const struct pack_door *door = &g_doors[d];
		float f = door->hinge[1] + g_door_angle[d];

		if (is_lift(door) && in_lift(door, x, z) &&
		    fabsf(y - f) <= MAX_STEP) {
			*h = f;
			return 1;
		}
	}
	return 0;
}

/* each lift to where its trip has it, and us with it when we ride */
static void move_lifts(void)
{
	for (u32 d = 0; d < g_ndoor; ++d) {
		const struct pack_door *door = &g_doors[d];
		float was = g_door_angle[d], f;

		if (!is_lift(door))
			continue;
		g_door_angle[d] = lift_offset(door, was);
		f = door->hinge[1] + was;
		if (g_door_angle[d] != was && in_lift(door, g_me[0], g_me[2]) &&
		    fabsf(g_me[1] - f) <= MAX_STEP) {
			g_me[1] += g_door_angle[d] - was;
			g_zone.pos[1] = g_me[1];
		}
	}
}

static void draw_doors(const C3D_Mtx *view, int pass, u32 *tris)
{
	if (!pass)
		move_lifts();
	for (u32 d = 0; d < g_ndoor; ++d) {
		const struct pack_door *door = &g_doors[d];
		const float *h = door->hinge;
		float *a = &g_door_angle[d], dx, dz;
		int open = 0;
		C3D_Mtx mv = *view;

		if (is_lift(door)) {
			dx = h[0] - g_pos[0];
			dz = h[2] - g_pos[2];
			if (dx * dx + dz * dz > g_far * g_far)
				continue;
			Mtx_Translate(&mv, 0.0f, *a, 0.0f, true);
			for (u32 k = 0; k < door->count; ++k) {
				const struct pack_batch *b =
					&g_batches[door->first + k];

				if (!(b->flags & B_BLEND) == !pass)
					draw_batch(b, g_door_mem - g_door_lo,
						   &mv, tris);
			}
			continue;
		}
		for (int i = 0; i < XI_ENTITIES && !pass; ++i) {
			const struct xi_entity *e = &g_zone.entity[i];

			if (!e->seen || e->kind != XI_OTHER ||
			    fabsf(e->pos[1] - h[1]) > 3.0f)
				continue;
			dx = e->pos[0] - h[0];
			dz = e->pos[2] - h[2];
			if (dx * dx + dz * dz < LEAF_REACH * LEAF_REACH) {
				open = e->status == DOOR_OPENED;
				break;
			}
		}
		if (!pass) {
			float step = g_dt * DOOR_OPEN / DOOR_SECONDS;

			*a = open ? fminf(DOOR_OPEN, *a + step) :
				    fmaxf(0.0f, *a - step);
		}
		dx = h[0] - g_pos[0];
		dz = h[2] - g_pos[2];
		if (dx * dx + dz * dz > g_far * g_far)
			continue;
		Mtx_Translate(&mv, h[0], h[1], h[2], true);
		Mtx_RotateY(&mv, door->turn * *a, true);
		Mtx_Translate(&mv, -h[0], -h[1], -h[2], true);
		for (u32 k = 0; k < door->count; ++k) {
			const struct pack_batch *b =
				&g_batches[door->first + k];

			if (!(b->flags & B_BLEND) != !pass)
				continue;
			draw_batch(b, g_door_mem - g_door_lo, &mv, tris);
		}
	}
}

/*
 * How many times faster than the game's Vana'diel's time runs here
 * (xizone.cfg's time_speed, 1 but to test the sky by)
 */
static int g_time_speed = 1;

/* Earth seconds from Vana'diel's epoch, as the server last told them */
static double vana_now(void)
{
	return g_zone.vana_seconds +
	       (double)(xi_ms() - g_zone.vana_ms) / 1000.0 * g_time_speed;
}

/* Vana'diel's hour, 0 to 24: an hour is 144 Earth seconds from its epoch */
static float vana_hour(void)
{
	return (float)fmod(vana_now() / 144.0, 24.0);
}

static u8 mix(unsigned int a, unsigned int b, int shift, float k)
{
	int x = a >> shift & 0xFF, y = b >> shift & 0xFF;

	return (u8)(x + (y - x) * k);
}

/* the sky's colour up of the way overhead (0 at the horizon, 1 above) */
static u32 sky_colour(const unsigned int *c, const float *h, float up)
{
	unsigned int a = c[0], b = c[0];
	float k = 0.0f;

	for (int i = 0; i + 1 < SKY_COLOURS; ++i) {
		if (up < h[i])
			break;
		a = c[i];
		b = c[i + 1];
		k = h[i + 1] > h[i] ? (up - h[i]) / (h[i + 1] - h[i]) : 1.0f;
	}
	k = fminf(1.0f, k);
	return C2D_Color32(mix(a, b, 16, k), mix(a, b, 8, k), mix(a, b, 0, k),
			   255);
}

/*
 * The sky behind the zone, in bands across the screen: each row looks
 * as far up as the camera's pitch and its place on the screen make it
 * (55 degrees from the top row to the bottom). Nothing is written to
 * the depth buffer, so the zone draws over it all.
 */
#define SKY_BANDS 16

/*
 * A zone file's weather folders by the weather's number (0x00A, 0x057),
 * as the client names them (FFXiMain's table of 20 four-letter names)
 */
static const char *const g_weather_folder[] = {
	"fine", "suny", "clod", "mist", "dryw", "heat", "rain",
	"squl", "dust", "sand", "wind", "stom", "snow", "bliz",
	"thdr", "bolt", "aura", "ligt", "fogd", "dark",
};

/* the zone's weather folder, or fine weather's when it has none */
static const char *weather_folder(void)
{
	return g_zone.weather < ARRAY_SIZE(g_weather_folder) ?
		       g_weather_folder[g_zone.weather] :
		       "fine";
}

static int sky_now(unsigned int c[SKY_COLOURS], float h[SKY_COLOURS])
{
	return sky_at(vana_hour(), weather_folder(), c, h) ||
	       sky_at(vana_hour(), "fine", c, h);
}

static int light_now(struct sky_light *light)
{
	return sky_lighting(vana_hour(), weather_folder(), light) ||
	       sky_lighting(vana_hour(), "fine", light);
}

static void sky(C3D_RenderTarget *target)
{
	unsigned int c[SKY_COLOURS];
	float h[SKY_COLOURS], half = tanf(C3D_AngleFromDegrees(g_fov / 2));
	float band = 240.0f / SKY_BANDS;

	if (!g_zone.vana_ms || !sky_now(c, h))
		return;
	C2D_Prepare();
	C2D_SceneBegin(target);
	C3D_DepthTest(false, GPU_ALWAYS, GPU_WRITE_COLOR);
	for (int k = 0; k < SKY_BANDS; ++k) {
		float y0 = k * band, y1 = y0 + band;
		float e0 = g_pitch + atanf((120.0f - y0) / 120.0f * half);
		float e1 = g_pitch + atanf((120.0f - y1) / 120.0f * half);
		u32 top = sky_colour(c, h, e0 / 1.5707963f);
		u32 bottom = sky_colour(c, h, e1 / 1.5707963f);

		C2D_DrawRectangle(0.0f, y0, 0.0f, 400.0f, band, top, top,
				  bottom, bottom);
	}
	C2D_Flush();
	C3D_BindProgram(&g_prog);
	set_attributes();
	for (int i = 1; i < 6; ++i)
		C3D_TexEnvInit(C3D_GetTexEnv(i));
}

/*
 * The zone's clouds, sun and moon (tools/sky3ds.py's <zone>.skx): two
 * cloud layers, each a flat grid over the camera that fades to nothing at
 * its edge, its texture drifting; the sun's glow and the moon (its phase
 * a cell of the atlas) facing the camera where they stand in the sky.
 * All of it is drawn small, inside the draw distance, before the zone and
 * without depth, so the zone covers it: following the camera, it looks
 * as far away as the game's.
 */
enum { SKY_CLOUDS, SKY_HIGH, SKY_MOON, SKY_SUN, SKY_TEXTURES };
#define SKY_GRID 8
#define SKY_GRID_VERTS ((SKY_GRID + 1) * (SKY_GRID + 1))
#define SKY_GRID_INDICES (SKY_GRID * SKY_GRID * 6)
#define SKY_QUAD_AT (SKY_GRID_VERTS * 16 + SKY_GRID_INDICES * 2)
#define SKY_GEO_BYTES (SKY_QUAD_AT + 4 * 16 + 6 * 2)
#define MOON_CYCLE_DAYS 84
#define VANA_DAY_SECONDS (144.0 * 24.0)
static C3D_Tex g_sky_tex[SKY_TEXTURES];
static int g_sky_have[SKY_TEXTURES];
static u8 g_moon_cells[16], g_nmoon_cells;
static u8 *g_sky_geo;
static int g_sky_bright = -1;

/* the zone's sky pictures; the last zone's buried for the GPU's sake */
static void sky_images_zone(int zone)
{
	char path[64];
	size_t size = 0, at = 8;
	u8 *f;

	for (int i = 0; i < SKY_TEXTURES; ++i) {
		if (g_sky_have[i])
			fx_bury(&g_sky_tex[i], NULL);
		g_sky_have[i] = 0;
	}
	g_nmoon_cells = 0;
	data_path(path, sizeof(path), "zones/%d.skx", zone);
	f = read_all(path, &size, 0);
	if (!f || size < 8 || memcmp(f, "XK3S0001", 8)) {
		free(f);
		return;
	}
	for (int i = 0; i < SKY_TEXTURES && at + 16 <= size; ++i) {
		u32 h[4];

		memcpy(h, f + at, 16);
		at += 16;
		if (at + h[3] > size)
			break;
		if (h[1] && h[2] &&
		    C3D_TexInit(&g_sky_tex[i], h[1], h[2],
				h[0] ? GPU_RGBA4 : GPU_RGB565)) {
			memcpy(g_sky_tex[i].data, f + at,
			       h[3] < g_sky_tex[i].size ? h[3] :
							  g_sky_tex[i].size);
			C3D_TexFlush(&g_sky_tex[i]);
			C3D_TexSetFilter(&g_sky_tex[i], GPU_LINEAR, GPU_LINEAR);
			g_sky_have[i] = 1;
		}
		at += h[3];
	}
	if (at < size && f[at] <= sizeof(g_moon_cells) &&
	    at + 1 + f[at] <= size) {
		g_nmoon_cells = f[at];
		memcpy(g_moon_cells, f + at + 1, g_nmoon_cells);
	}
	free(f);
}

static void sky_vertex(u8 *v, int x, int y, int z, int u, int w, u8 a)
{
	s16 p[6] = { (s16)x, (s16)y, (s16)z, 0, (s16)u, (s16)w };

	memcpy(v, p, 12);
	v[12] = v[13] = v[14] = 255;
	v[15] = a;
}

/* the cloud grid (over -1 to 1, its alpha 0 at the edge) and a quad */
static int sky_geometry(void)
{
	u16 *ix;

	if (g_sky_geo)
		return 1;
	g_sky_geo = linearAlloc(SKY_GEO_BYTES);
	if (!g_sky_geo)
		return 0;
	for (int j = 0; j <= SKY_GRID; ++j)
		for (int i = 0; i <= SKY_GRID; ++i) {
			float x = 2.0f * i / SKY_GRID - 1.0f;
			float z = 2.0f * j / SKY_GRID - 1.0f;
			float r = sqrtf(x * x + z * z);
			float a = r < 1.0f ? 1.0f - r : 0.0f;

			sky_vertex(g_sky_geo + 16 * (j * (SKY_GRID + 1) + i),
				   (int)(x * 32767), 0, (int)(z * 32767),
				   (int)(x * 32767), (int)(z * 32767),
				   (u8)(a * a * 255));
		}
	ix = (u16 *)(g_sky_geo + SKY_GRID_VERTS * 16);
	for (int j = 0; j < SKY_GRID; ++j)
		for (int i = 0; i < SKY_GRID; ++i) {
			u16 k = (u16)(j * (SKY_GRID + 1) + i);

			*ix++ = k;
			*ix++ = k + 1;
			*ix++ = k + SKY_GRID + 1;
			*ix++ = k + 1;
			*ix++ = k + SKY_GRID + 2;
			*ix++ = k + SKY_GRID + 1;
		}
	/* the quad: up on the screen is v 0, as D3D's */
	sky_vertex(g_sky_geo + SKY_QUAD_AT, -32767, 32767, 0, 0, 0, 255);
	sky_vertex(g_sky_geo + SKY_QUAD_AT + 16, 32767, 32767, 0, 32767, 0,
		   255);
	sky_vertex(g_sky_geo + SKY_QUAD_AT + 32, 32767, -32767, 0, 32767, 32767,
		   255);
	sky_vertex(g_sky_geo + SKY_QUAD_AT + 48, -32767, -32767, 0, 0, 32767,
		   255);
	ix = (u16 *)(g_sky_geo + SKY_QUAD_AT + 64);
	ix[0] = 0;
	ix[1] = 1;
	ix[2] = 2;
	ix[3] = 0;
	ix[4] = 2;
	ix[5] = 3;
	GSPGPU_FlushDataCache(g_sky_geo, SKY_GEO_BYTES);
	return 1;
}

/* the clouds' light: day, night, and dawn and dusk between (16ths) */
static int sky_brightness(float hour)
{
	float k = hour < 5.0f || hour > 19.0f ? 0.3f :
		  hour < 7.0f		      ? 0.3f + 0.35f * (hour - 5.0f) :
		  hour > 17.0f		      ? 1.0f - 0.35f * (hour - 17.0f) :
						1.0f;

	return (int)(k * 16.0f);
}

/* the grid's colour as the light: made again when it changes */
static void sky_light(int bright)
{
	u8 c = (u8)(bright * 255 / 16);

	if (bright == g_sky_bright)
		return;
	g_sky_bright = bright;
	for (int k = 0; k < SKY_GRID_VERTS; ++k)
		g_sky_geo[16 * k + 12] = g_sky_geo[16 * k + 13] =
			g_sky_geo[16 * k + 14] = c;
	GSPGPU_FlushDataCache(g_sky_geo, SKY_GRID_VERTS * 16);
}

static void cloud_layer(const C3D_Mtx *view, C3D_Tex *tex, float radius,
			float height, float repeat, float drift)
{
	struct pack_batch b = { 0 };
	u32 tris = 0;
	float tile = radius / repeat;

	b.flags = B_VALPHA;
	b.verts = SKY_GRID_VERTS;
	b.indices = SKY_GRID_INDICES;
	b.ioff = SKY_GRID_VERTS * 16;
	b.org[0] = g_pos[0];
	b.org[1] = g_pos[1] + g_up * height;
	b.org[2] = g_pos[2];
	b.scale = radius / 32767.0f;
	/* the texture held to the ground as we walk, and drifting */
	b.uvs[0] = b.uvs[1] = repeat / 32767.0f;
	b.uvo[0] = fmodf(g_pos[0] / tile + drift, 1.0f);
	b.uvo[1] = fmodf(g_pos[2] / tile, 1.0f);
	draw_with(&b, g_sky_geo, view, tex, &tris);
}

/* a sprite of tex's u0, v0 (a size of it wide) at world point at */
static void sky_sprite(const float at[3], float size, C3D_Tex *tex, float u0,
		       float v0, float part, const C3D_Mtx *view)
{
	struct pack_batch b = { 0 };
	C3D_FVec p =
		Mtx_MultiplyFVec4(view, FVec4_New(at[0], at[1], at[2], 1.0f));
	C3D_Mtx place;
	u32 tris = 0;

	/* the view looks down +z (Mtx_LookAt's left-handed) */
	if (p.z < 0.5f)
		return;
	Mtx_Identity(&place);
	Mtx_Translate(&place, p.x, p.y, p.z, true);
	b.flags = B_VALPHA | B_CLAMP;
	b.verts = 4;
	b.indices = 6;
	b.voff = SKY_QUAD_AT;
	b.ioff = SKY_QUAD_AT + 64;
	b.scale = size / 32767.0f;
	b.uvs[0] = b.uvs[1] = part / 32767.0f;
	b.uvo[0] = u0;
	b.uvo[1] = v0;
	draw_with(&b, g_sky_geo, &place, tex, &tris);
}

/*
 * Clouds, then the sun's glow (light added) and the moon. The sun rises
 * in the east at 6:00, is highest at noon a little to the south, and
 * sets at 18:00; the moon is across the sky from it, its phase by the
 * Vana'diel day (an 84-day cycle of 12 phases, the first new).
 */
/*
 * The hour's light (sky_lighting()): the world's tint and the characters' in
 * the combiner's second stage, and the fog, the GPU's own, as the zone's
 * file gives it. The fog also thickens to whole from FOG_EDGE of the draw
 * distance to its end, where the world stops being drawn.
 */
#define FOG_EDGE 0.8f
/*
 * A cell drawn last frame is drawn until CELL_KEEP times the draw
 * distance, and one is drawn with its far models until it comes within
 * the far models' distance, so that a cell at either edge does not flip
 * from frame to frame
 */
#define CELL_KEEP 1.1f
#define NO_TINT 0xFFFFFFu
static struct sky_light g_light;
static int g_lit; /* g_light is this frame's */
static C3D_FogLut g_fog_lut;
/*
 * 1 once g_fog_lut is in the GPU. Each bind writes the whole table into
 * the GPU, and on the console the triangles still being drawn then read
 * it half written and come out wholly fogged. So it is written once a
 * frame, at its first fog, while only the sky is being drawn.
 */
static int g_fog_sent;
/* the fog's start, end and the reach it fades at */
static float g_fog_made[3] = { -1.0f, -1.0f, -1.0f };

/*
 * The draw distance (render()): the fog is whole there, so a cell that
 * comes or goes at it shows only as the fog's colour
 */
static float world_reach(void)
{
	return fminf(g_far * g_scale, g_cell_cap);
}

/* 0xRRGGBB as the GPU's constants take it, 0xAABBGGRR */
static u32 abgr_of(u32 rgb)
{
	return 0xFF000000u | (rgb & 0xFF) << 16 | (rgb & 0xFF00) |
	       (rgb >> 16 & 0xFF);
}

/* what is drawn next, times rgb (NO_TINT: as it is) */
static void tint(u32 rgb)
{
	C3D_TexEnv *e = C3D_GetTexEnv(1);

	C3D_TexEnvInit(e);
	if (!g_lit || rgb == NO_TINT)
		return;
	C3D_TexEnvSrc(e, C3D_RGB, GPU_PREVIOUS, GPU_CONSTANT, 0);
	C3D_TexEnvFunc(e, C3D_RGB, GPU_MODULATE);
	/* 0xFF is twice the light: the game lights above the textures' own */
	C3D_TexEnvScale(e, C3D_RGB, GPU_TEVSCALE_2);
	C3D_TexEnvColor(e, abgr_of(rgb));
}

static void fog(int on)
{
	float start = g_light.fog_start, end = g_light.fog_end;
	float reach = world_reach();

	if (!on || !g_lit) {
		C3D_FogGasMode(GPU_NO_FOG, GPU_PLAIN_DENSITY, false);
		return;
	}
	if (fabsf(start - g_fog_made[0]) > 0.5f ||
	    fabsf(end - g_fog_made[1]) > 0.5f ||
	    fabsf(reach - g_fog_made[2]) > 0.5f) {
		float data[256];

		/* as citro3d's FogLut_Exp, by distance: 1 clear, 0 fog */
		for (int i = 0; i <= 128; ++i) {
			float x = FogLut_CalcZ(i / 128.0f, 0.5f, g_far);
			float game = end > start ? (end - x) / (end - start) :
						   1.0f;
			float edge = (reach - x) / (reach * (1.0f - FOG_EDGE));
			float v = fminf(1.0f, fmaxf(0.0f, fminf(game, edge)));

			if (i < 128)
				data[i] = v;
			if (i > 0)
				data[i + 127] = v - data[i - 1];
		}
		FogLut_FromArray(&g_fog_lut, data);
		g_fog_made[0] = start;
		g_fog_made[1] = end;
		g_fog_made[2] = reach;
		g_fog_sent = 0;
	}
	C3D_FogGasMode(GPU_FOG, GPU_PLAIN_DENSITY, false);
	C3D_FogColor(abgr_of(g_light.fog));
	if (!g_fog_sent)
		C3D_FogLutBind(&g_fog_lut);
	g_fog_sent = 1;
}

#define CLOUD_SPEED 3.0

static void sky_extras(const C3D_Mtx *view)
{
	float hour = vana_hour(), d = g_far * 0.7f;
	double seconds;
	float sun = (hour - 6.0f) / 12.0f * 3.14159265f;
	double day = vana_now() / VANA_DAY_SECONDS;
	int phase =
		(int)fmod(day + 26.0, MOON_CYCLE_DAYS) * 12 / MOON_CYCLE_DAYS;

	if (!g_zone.vana_ms || !sky_geometry())
		return;
	sky_light(sky_brightness(hour));
	C3D_DepthTest(false, GPU_ALWAYS, GPU_WRITE_COLOR);
	C3D_AlphaBlend(GPU_BLEND_ADD, GPU_BLEND_ADD, GPU_SRC_ALPHA,
		       GPU_ONE_MINUS_SRC_ALPHA, GPU_SRC_ALPHA,
		       GPU_ONE_MINUS_SRC_ALPHA);
	for (int side = 0; side < 2; ++side) {
		float a = side ? sun + 3.14159265f : sun;
		float up = sinf(a), at[3];
		int cell = side && phase > 0 && phase <= g_nmoon_cells ?
				   g_moon_cells[phase - 1] :
				   -1;

		if (up < -0.05f || (side && cell < 0) ||
		    !g_sky_have[side ? SKY_MOON : SKY_SUN])
			continue;
		/* a low arc to the south, seen without looking straight up */
		at[0] = g_pos[0] + cosf(a) * d;
		at[1] = g_pos[1] + g_up * up * 0.6f * d;
		at[2] = g_pos[2] - 0.8f * d;
		tint(NO_TINT);
		if (side) {
			sky_sprite(at, d * 0.06f, &g_sky_tex[SKY_MOON],
				   (cell % 4) * 0.25f, (cell / 4) * 0.25f,
				   0.25f, view);
			continue;
		}
		C3D_AlphaBlend(GPU_BLEND_ADD, GPU_BLEND_ADD, GPU_SRC_ALPHA,
			       GPU_ONE, GPU_SRC_ALPHA, GPU_ONE);
		sky_sprite(at, d * 0.18f, &g_sky_tex[SKY_SUN], 0.0f, 0.0f, 1.0f,
			   view);
		C3D_AlphaBlend(GPU_BLEND_ADD, GPU_BLEND_ADD, GPU_SRC_ALPHA,
			       GPU_ONE_MINUS_SRC_ALPHA, GPU_SRC_ALPHA,
			       GPU_ONE_MINUS_SRC_ALPHA);
	}
	/* the clouds move CLOUD_SPEED units a second, the high ones half */
	seconds = osGetTime() / 1000.0;
	tint(g_light.world);
	if (g_sky_have[SKY_HIGH])
		cloud_layer(view, &g_sky_tex[SKY_HIGH], g_far * 0.85f,
			    g_far * 0.25f, 1.0f,
			    (float)fmod(seconds * CLOUD_SPEED * 0.5 /
						(g_far * 0.85),
					1.0));
	if (g_sky_have[SKY_CLOUDS])
		cloud_layer(view, &g_sky_tex[SKY_CLOUDS], g_far * 0.85f,
			    g_far * 0.12f, 1.5f,
			    (float)fmod(seconds * CLOUD_SPEED * 1.5 /
						(g_far * 0.85),
					1.0));
}

/*
 * Weather's particles (tools/weather3ds.py's zones/<zone>.wx): the zone's
 * generators for each weather, which make its rain, snow, dust, mist,
 * lightning and auroras while the weather is theirs, and for its water
 * (WX_ZONE: rivers, ponds, waterfalls, whatever the weather), whose
 * meshes last as long as the zone (a life of 0) while near. A generator makes
 * its particles, then waits; each starts at a random place about a
 * point, moves by its velocity and acceleration a tick (60 a second)
 * and is drawn till its life is out. The point is by the camera, in the
 * world's axes (rain) or ahead of it as it faces (WX_CAMERA: snow), or a
 * place in the zone (WX_IN_ZONE: mist about a jungle's trees), whose
 * generator makes nothing while the camera is out of its reach.
 *
 * Most particles are quads facing the camera: they may show their
 * quad's frames in turn, grow and lie flat (a ripple). Lightning and
 * auroras are meshes, turned and sized as their generators say, their
 * textures moving across them; one in the sky (WX_SKY) is drawn nearer,
 * and smaller as much, to fall short of the world's edge. Each fades in
 * and out by its curves (over its life, or by the time of day, as are
 * its colours) and with its distance, and may be lit by the zone's
 * light; its light is added, blended or darkens what is behind.
 *
 * The game keeps about a thousand drops in a storm. WX_MOST are kept
 * here, in a pool of their own: each generator makes its share of them,
 * and fewer while the frame is short of time (g_scale). The quads are
 * written each frame into one of two buffers in linear memory, the other
 * being drawn, a draw for each texture, blend and light; a mesh is kept
 * in linear memory once and drawn for each of its particles. The file is
 * read at zone-in: its generators, curves and meshes' places are kept
 * on the heap, the rest let go once on the GPU.
 */
#define WX_GENS 256
#define WX_TEXTURES 8
#define WX_GROUPS 8
#define WX_MOST 320
#define WX_MESHES 96 /* mesh particles drawn a frame */
#define WX_TICKS 60.0f
#define WX_UNIT 256.0f /* quad positions' steps a unit, in 16 bits */
#define WX_QUAD 64 /* bytes: 4 vertices */
#define WX_IN_ZONE 0 /* a generator's frame: a place in the zone */
#define WX_CAMERA 2 /* the camera's axes */
#define WX_KEYS 8
#define WX_NONE 255 /* no mesh, no curve */
#define WX_UNTEXTURED 0xFFFF /* a mesh piece's texture: none */
#define WX_ZONE "~zon" /* the folder of the zone's own, always made */
#define WX_SKY_NEAR 0.8f /* a sky mesh's farthest, a share of the reach */
enum { WX_ADD, WX_BLEND, WX_DARKEN };
enum { WX_ALPHA, WX_FADES, WX_RED, WX_GREEN, WX_BLUE, WX_CURVES };
struct wx_curve {
	u32 n;
	float keys[WX_KEYS][2];
};
struct wx_gen {
	char folder[4];
	u8 tex, mesh, nmesh, frame, sky, blend, lit, pick, flat;
	u8 curve[WX_CURVES], group, pad;
	u16 count, wait, rnd, life;
	float quad[8], at[3], vel[3], acc[3], ball[2], stretch[3], size[3];
	float grow[3];
	u8 colour[4];
	u16 frames, cols;
	float cell[2], fade[2], damp, turn[3], spin[3], rate[3], scroll[2];
};
_Static_assert(sizeof(struct wx_gen) == 212, "a .wx generator");
/* a mesh's piece: its place in g_wx_mesh, then as pack_batch has it */
struct wx_piece {
	u16 tex, verts, indices, pad;
	float org[3], scale, uvs[2], uvo[2];
};
_Static_assert(sizeof(struct wx_piece) == 40, "a .wx mesh piece");
static struct wx_gen *g_wx_gen;
static struct wx_curve *g_wx_curve;
static struct wx_piece *g_wx_piece;
static u32 *g_wx_at; /* each piece's place in g_wx_mesh */
static float *g_wx_wait, *g_wx_owed;
static u32 g_nwx_gens, g_nwx_tex, g_nwx_groups, g_nwx_curves, g_nwx_pieces;
static C3D_Tex g_wx_tex[WX_TEXTURES];
/* each draw's texture, blend and light */
static struct wx_group {
	u8 tex, blend, lit;
} g_wx_group[WX_GROUPS];
static struct wx_drop {
	float at[3], vel[3], age;
	u8 gen, live, cell, seed;
} g_wx_drop[WX_MOST];
static u32 g_wx_next;
/* two buffers of WX_MOST quads, then the indices both use */
static u8 *g_wx_geo, *g_wx_mesh;
static u32 g_wx_side, g_wx_quads[WX_GROUPS];

static void free_weather(void)
{
	for (u32 i = 0; i < g_nwx_tex; ++i)
		C3D_TexDelete(&g_wx_tex[i]);
	linearFree(g_wx_geo);
	linearFree(g_wx_mesh);
	free(g_wx_gen);
	g_wx_geo = g_wx_mesh = NULL;
	g_wx_gen = NULL;
	g_nwx_gens = g_nwx_tex = g_nwx_groups = 0;
	g_nwx_curves = g_nwx_pieces = 0;
	memset(g_wx_drop, 0, sizeof(g_wx_drop));
}

/* g's draw: one of the groups, or a new one; 0 when there is no room */
static int wx_group(struct wx_gen *g)
{
	u32 i;

	for (i = 0; i < g_nwx_groups; ++i)
		if (g_wx_group[i].tex == g->tex &&
		    g_wx_group[i].blend == g->blend &&
		    g_wx_group[i].lit == g->lit)
			break;
	if (i == WX_GROUPS)
		return 0;
	if (i == g_nwx_groups) {
		g_wx_group[i].tex = g->tex;
		g_wx_group[i].blend = g->blend;
		g_wx_group[i].lit = g->lit;
		++g_nwx_groups;
	}
	g->group = (u8)i;
	return 1;
}

static u32 wx_textures(const u8 *f, size_t size, size_t *at, u32 n)
{
	for (u32 i = 0; i < n && *at + 16 <= size; ++i) {
		u32 t[4];
		C3D_Tex *tex = &g_wx_tex[g_nwx_tex];

		memcpy(t, f + *at, 16);
		*at += 16;
		if (*at + t[3] > size)
			return 0;
		if (i < WX_TEXTURES &&
		    C3D_TexInit(tex, t[1], t[2],
				t[0] ? GPU_RGBA4 : GPU_RGB565)) {
			memcpy(tex->data, f + *at,
			       t[3] < tex->size ? t[3] : tex->size);
			C3D_TexFlush(tex);
			C3D_TexSetFilter(tex, GPU_LINEAR, GPU_LINEAR);
			++g_nwx_tex;
		}
		*at += t[3];
	}
	return 1;
}

/* a piece's vertices and indices in bytes, as the file has them */
static size_t wx_piece_bytes(const struct wx_piece *p)
{
	return 16u * p->verts + ((2u * p->indices + 3u) & ~3u);
}

/* the meshes' pieces: their places on the heap, their data in linear */
static int wx_meshes(const u8 *f, size_t size, size_t *at)
{
	size_t start = *at, total = 0;

	for (u32 i = 0; i < g_nwx_pieces; ++i) {
		struct wx_piece *p = &g_wx_piece[i];

		if (*at + sizeof(*p) > size)
			return 0;
		memcpy(p, f + *at, sizeof(*p));
		*at += sizeof(*p);
		g_wx_at[i] = (u32)total;
		total += wx_piece_bytes(p);
		*at += wx_piece_bytes(p);
		if (*at > size ||
		    (p->tex >= g_nwx_tex && p->tex != WX_UNTEXTURED))
			return 0;
	}
	if (!total)
		return 1;
	g_wx_mesh = linearAlloc(total);
	if (!g_wx_mesh)
		return 0;
	*at = start;
	for (u32 i = 0; i < g_nwx_pieces; ++i) {
		*at += sizeof(struct wx_piece);
		memcpy(g_wx_mesh + g_wx_at[i], f + *at,
		       wx_piece_bytes(&g_wx_piece[i]));
		*at += wx_piece_bytes(&g_wx_piece[i]);
	}
	GSPGPU_FlushDataCache(g_wx_mesh, total);
	return 1;
}

static int load_weather(int zone)
{
	char path[64];
	size_t size = 0, at = 16, heap;
	u16 n[4];
	u8 *f;
	u16 *index;

	free_weather();
	data_path(path, sizeof(path), "zones/%d.wx", zone);
	f = read_all(path, &size, 0);
	if (!f || size < 16 || memcmp(f, "XW3W0005", 8)) {
		free(f);
		return 0;
	}
	memcpy(n, f + 8, 8);
	n[3] = n[3] < WX_GENS ? n[3] : WX_GENS;
	g_nwx_curves = n[1];
	g_nwx_pieces = n[2];
	/* one block: generators, curves, pieces, their places, waits */
	heap = n[3] * sizeof(struct wx_gen) + n[1] * sizeof(struct wx_curve) +
	       n[2] * (sizeof(struct wx_piece) + sizeof(u32)) +
	       2 * n[3] * sizeof(float);
	g_wx_gen = malloc(heap);
	if (!g_wx_gen || !wx_textures(f, size, &at, n[0]) ||
	    at + n[1] * sizeof(struct wx_curve) > size)
		goto fail;
	g_wx_curve = (struct wx_curve *)(g_wx_gen + n[3]);
	g_wx_piece = (struct wx_piece *)(g_wx_curve + n[1]);
	g_wx_at = (u32 *)(g_wx_piece + n[2]);
	g_wx_wait = (float *)(g_wx_at + n[2]);
	g_wx_owed = g_wx_wait + n[3];
	memcpy(g_wx_curve, f + at, n[1] * sizeof(struct wx_curve));
	at += n[1] * sizeof(struct wx_curve);
	if (!wx_meshes(f, size, &at))
		goto fail;
	for (u32 i = 0; i < n[3] && at + sizeof(struct wx_gen) <= size; ++i) {
		struct wx_gen *g = &g_wx_gen[g_nwx_gens];
		int ok;

		memcpy(g, f + at, sizeof(*g));
		at += sizeof(*g);
		g->frames = g->frames ? g->frames : 1;
		g->cols = g->cols ? g->cols : 1;
		/* only a mesh lasts as long as the zone */
		ok = (g->life || g->mesh != WX_NONE) &&
		     (g->mesh == WX_NONE ? g->tex < g_nwx_tex && wx_group(g) :
					   g->mesh + g->nmesh <= g_nwx_pieces);
		for (int c = 0; c < WX_CURVES; ++c)
			ok = ok && (g->curve[c] == WX_NONE ||
				    g->curve[c] < g_nwx_curves);
		if (ok)
			++g_nwx_gens;
	}
	free(f);
	f = NULL;
	if (g_nwx_gens)
		g_wx_geo = linearAlloc(2 * WX_MOST * WX_QUAD +
				       6 * WX_MOST * sizeof(u16));
	if (!g_wx_geo)
		goto fail;
	index = (u16 *)(g_wx_geo + 2 * WX_MOST * WX_QUAD);
	for (u16 q = 0; q < WX_MOST; ++q) {
		static const u16 corner[6] = { 0, 1, 2, 0, 2, 3 };

		for (int k = 0; k < 6; ++k)
			index[6 * q + k] = (u16)(4 * q + corner[k]);
	}
	GSPGPU_FlushDataCache(index, 6 * WX_MOST * sizeof(u16));
	for (u32 i = 0; i < g_nwx_gens; ++i)
		g_wx_wait[i] = g_wx_owed[i] = 0.0f;
	return 1;
fail:
	free(f);
	free_weather();
	return 0;
}

static float wx_rand(void)
{
	return (float)rand() / (float)RAND_MAX;
}

/* about how many of generator g live at once, as the game makes them */
static float wx_alive(const struct wx_gen *g)
{
	return g->life ? g->count * ceilf(g->life / (float)(g->wait + 1)) :
			 g->count;
}

/* v (x, z) from the camera's axes to the world's, as the camera faces */
static void wx_turn(float *v)
{
	float x = v[0], z = v[2];

	v[0] = x * cosf(g_yaw) + z * sinf(g_yaw);
	v[2] = z * cosf(g_yaw) - x * sinf(g_yaw);
}

/* how far a mesh of generator g reaches from where it is */
static float wx_mesh_reach(const struct wx_gen *g)
{
	float r = 0.0f;

	for (u32 k = g->mesh; g->mesh != WX_NONE && k < (u32)g->mesh + g->nmesh;
	     ++k) {
		const struct wx_piece *pc = &g_wx_piece[k];

		r = fmaxf(r, sqrtf(pc->org[0] * pc->org[0] +
				   pc->org[1] * pc->org[1] +
				   pc->org[2] * pc->org[2]) +
				     1.8f * 32767.0f * pc->scale);
	}
	return r * fmaxf(g->size[0], fmaxf(g->size[1], g->size[2]));
}

/*
 * Whether generator g makes its particles now: its weather's (or the
 * zone's), and, in the zone, the camera within its reach (its fade's,
 * or the world's drawn) and the farthest its particles start or its mesh
 * reaches from it
 */
static int wx_making(const struct wx_gen *g, const char *now)
{
	float reach, d = 0.0f;

	if (memcmp(g->folder, now, 4) && memcmp(g->folder, WX_ZONE, 4))
		return 0;
	if (g->frame != WX_IN_ZONE)
		return 1;
	reach = (g->fade[1] > 0.0f ? g->fade[1] : world_reach()) +
		(g->ball[0] + g->ball[1]) *
			fmaxf(g->stretch[0],
			      fmaxf(g->stretch[1], g->stretch[2])) +
		wx_mesh_reach(g);
	for (int c = 0; c < 3; ++c) {
		float e = (c == 1 ? -g_up * g->at[c] : g->at[c]) - g_pos[c];

		d += e * e;
	}
	return d < reach * reach;
}

/* one of generator k's drops, or none when the pool is full: 1 if made */
static int wx_drop(u32 k)
{
	const struct wx_gen *g = &g_wx_gen[k];
	/* the game's y is down: here it is down along -g_up */
	float down = -g_up;
	float r = wx_rand() * g->ball[0] + g->ball[1];
	float a = wx_rand() * 3.14159265f, b = wx_rand() * 3.14159265f;
	float d[3] = { r * cosf(b) * g->stretch[0],
		       -r * sinf(b) * sinf(a) * g->stretch[1],
		       r * sinf(b) * cosf(a) * g->stretch[2] };
	float vel[3] = { g->vel[0], g->vel[1], g->vel[2] };
	float from[3] = { 0.0f, 0.0f, 0.0f };

	for (int c = 0; c < 3; ++c)
		d[c] += g->at[c];
	if (g->frame == WX_CAMERA) {
		wx_turn(d);
		wx_turn(vel);
	}
	if (g->frame != WX_IN_ZONE)
		memcpy(from, g_pos, sizeof(from));
	for (u32 n = 0; n < WX_MOST; ++n) {
		struct wx_drop *p = &g_wx_drop[(g_wx_next + n) % WX_MOST];

		if (p->live)
			continue;
		g_wx_next = (g_wx_next + n + 1) % WX_MOST;
		p->at[0] = from[0] + d[0];
		p->at[1] = from[1] + d[1] * down;
		p->at[2] = from[2] + d[2];
		p->vel[0] = vel[0];
		p->vel[1] = vel[1] * down;
		p->vel[2] = vel[2];
		p->age = 0.0f;
		p->gen = (u8)k;
		p->cell = (u8)(g->pick ? rand() % g->frames : 0);
		p->seed = (u8)rand();
		p->live = 1;
		return 1;
	}
	return 0;
}

/* the generators of the weather now make their drops; all drops move */
static void wx_step(float dt)
{
	static u8 making[WX_GENS];
	const char *now = weather_folder();
	float ticks = dt * WX_TICKS, alive = 0.0f, share, down = -g_up;

	for (u32 k = 0; k < g_nwx_gens; ++k) {
		making[k] = (u8)wx_making(&g_wx_gen[k], now);
		/* meshes are few, and their quads are not in the buffers */
		if (making[k] && g_wx_gen[k].mesh == WX_NONE)
			alive += wx_alive(&g_wx_gen[k]);
	}
	share = alive > 0.0f ? fminf(1.0f, WX_MOST / alive) * g_scale : 0.0f;
	for (u32 k = 0; k < g_nwx_gens; ++k) {
		struct wx_gen *g = &g_wx_gen[k];

		if (!making[k])
			continue;
		/* one that lasts as long as the zone: made once (pad: made) */
		if (!g->life) {
			if (!g->pad)
				g->pad = (u8)wx_drop(k);
			continue;
		}
		g_wx_wait[k] -= ticks;
		while (g_wx_wait[k] <= 0.0f) {
			g_wx_owed[k] +=
				g->count * (g->mesh == WX_NONE ? share : 1.0f);
			for (; g_wx_owed[k] >= 1.0f; g_wx_owed[k] -= 1.0f)
				wx_drop(k);
			g_wx_wait[k] += g->wait + 1 + rand() % (g->rnd + 1);
		}
	}
	for (u32 i = 0; i < WX_MOST; ++i) {
		struct wx_drop *p = &g_wx_drop[i];
		struct wx_gen *g = &g_wx_gen[p->gen];
		float damp;

		if (!p->live)
			continue;
		p->age += ticks;
		if (g->life ? p->age >= g->life : !making[p->gen]) {
			p->live = 0;
			g->pad = 0;
			continue;
		}
		damp = g->damp != 1.0f ? powf(g->damp, ticks) : 1.0f;
		for (int c = 0; c < 3; ++c) {
			p->at[c] += p->vel[c] * ticks;
			p->vel[c] += g->acc[c] * ticks * (c == 1 ? down : 1.0f);
			p->vel[c] *= damp;
		}
	}
}

/* curve c's value at t, from 0 to 1 */
static float wx_curve(u8 c, float t)
{
	const float (*k)[2] = g_wx_curve[c].keys;
	u32 n = g_wx_curve[c].n < WX_KEYS ? g_wx_curve[c].n : WX_KEYS, i = 1;

	while (i < n - 1 && k[i][0] < t)
		++i;
	if (n < 2 || t <= k[0][0])
		return k[0][1];
	if (t >= k[i][0])
		return k[i][1];
	return k[i - 1][1] + (k[i][1] - k[i - 1][1]) * (t - k[i - 1][0]) /
				     (k[i][0] - k[i - 1][0]);
}

static u8 wx_byte(float v)
{
	return (u8)fmaxf(0.0f, fminf(255.0f, v));
}

/*
 * drop p's colour (0x80 whole), d from the camera: its alpha by its
 * curve over its life, times its curve by the time of day and its fade
 * with distance; its red, green and blue by their curves
 */
static void wx_colour(const struct wx_drop *p, float d, u8 *rgba)
{
	const struct wx_gen *g = &g_wx_gen[p->gen];
	float life = g->life ? p->age / g->life : 0.0f;
	float day = vana_hour() / 24.0f;
	float alpha = g->curve[WX_ALPHA] != WX_NONE ?
			      wx_curve(g->curve[WX_ALPHA], life) * 255.0f :
			      g->colour[3];

	memcpy(rgba, g->colour, 4);
	for (int c = 0; c < 3; ++c)
		if (g->curve[WX_RED + c] != WX_NONE)
			rgba[c] = wx_byte(wx_curve(g->curve[WX_RED + c], day) *
					  255.0f);
	if (g->curve[WX_FADES] != WX_NONE)
		alpha *= wx_curve(g->curve[WX_FADES], day);
	if (g->fade[1] > g->fade[0] && d > g->fade[0])
		alpha *= fmaxf(0.0f,
			       (g->fade[1] - d) / (g->fade[1] - g->fade[0]));
	rgba[3] = wx_byte(alpha);
}

static s16 wx_s16(float v)
{
	return (s16)fmaxf(-32767.0f, fminf(32767.0f, v * WX_UNIT));
}

/*
 * corner (x, y) of drop p's quad, in the view: facing the camera about
 * v, or lying flat about p (y along the world's z)
 */
static C3D_FVec wx_corner(const struct wx_drop *p, const C3D_Mtx *view,
			  C3D_FVec v, float x, float y)
{
	if (!g_wx_gen[p->gen].flat)
		return FVec4_New(v.x + x, v.y + y, v.z, 1.0f);
	return Mtx_MultiplyFVec4(view, FVec4_New(p->at[0] + x, p->at[1],
						 p->at[2] + y, 1.0f));
}

/* drop p's quad, at v in the view, written at q */
static void wx_quad(const struct wx_drop *p, const C3D_Mtx *view, C3D_FVec v,
		    u8 *q)
{
	const struct wx_gen *g = &g_wx_gen[p->gen];
	float life = g->life ? p->age / g->life : 0.0f, cell[2];
	float c = cosf(g->turn[2]), s = sinf(g->turn[2]);
	float size[2] = { g->size[0] + g->grow[0] * p->age,
			  g->size[1] + g->grow[1] * p->age };
	u32 at = g->pick ? p->cell : (u32)(life * g->frames);
	u8 colour[4];

	at = at < g->frames ? at : g->frames - 1u;
	cell[0] = (float)(at % g->cols) * g->cell[0];
	cell[1] = (float)(at / g->cols) * g->cell[1];
	wx_colour(p, sqrtf(v.x * v.x + v.y * v.y + v.z * v.z), colour);
	for (int k = 0; k < 4; ++k) {
		int hi_x = k == 1 || k == 2, hi_y = k >= 2;
		s16 *w = (s16 *)(q + 16 * k);
		float x = g->quad[hi_x ? 4 : 0] * size[0];
		/* the quad's y is down, as the game's */
		float y = -g->quad[hi_y ? 5 : 1] * size[1];
		C3D_FVec at =
			wx_corner(p, view, v, x * c - y * s, x * s + y * c);

		w[0] = wx_s16(at.x);
		w[1] = wx_s16(at.y);
		w[2] = wx_s16(at.z);
		w[3] = 0;
		w[4] = (s16)(32767.0f * (g->quad[hi_x ? 6 : 2] + cell[0]));
		w[5] = (s16)(32767.0f * (g->quad[hi_y ? 7 : 3] + cell[1]));
		memcpy(q + 16 * k + 12, colour, 4);
	}
}

/* the live drops' quads of draw group t, written at q */
static u32 wx_quads(const C3D_Mtx *view, u32 t, u8 *q, u32 room)
{
	u32 n = 0;

	for (u32 i = 0; i < WX_MOST && n < room; ++i) {
		const struct wx_drop *p = &g_wx_drop[i];
		const struct wx_gen *g = &g_wx_gen[p->gen];
		C3D_FVec v;

		if (!p->live || g->mesh != WX_NONE || g->group != t)
			continue;
		v = Mtx_MultiplyFVec4(view, FVec4_New(p->at[0], p->at[1],
						      p->at[2], 1.0f));
		/* behind the eye: not drawn */
		if (v.z < 0.5f)
			continue;
		wx_quad(p, view, v, q + WX_QUAD * n);
		++n;
	}
	return n;
}

static void wx_blend(int blend)
{
	if (blend == WX_ADD)
		C3D_AlphaBlend(GPU_BLEND_ADD, GPU_BLEND_ADD, GPU_SRC_ALPHA,
			       GPU_ONE, GPU_SRC_ALPHA, GPU_ONE);
	else if (blend == WX_DARKEN)
		C3D_AlphaBlend(GPU_BLEND_ADD, GPU_BLEND_ADD, GPU_ZERO,
			       GPU_ONE_MINUS_SRC_ALPHA, GPU_ZERO,
			       GPU_ONE_MINUS_SRC_ALPHA);
	else
		C3D_AlphaBlend(GPU_BLEND_ADD, GPU_BLEND_ADD, GPU_SRC_ALPHA,
			       GPU_ONE_MINUS_SRC_ALPHA, GPU_SRC_ALPHA,
			       GPU_ONE_MINUS_SRC_ALPHA);
}

/* the second stage: what is drawn times rgba (0x80 whole), twice over */
static void wx_stage(const u8 *rgba)
{
	C3D_TexEnv *e = C3D_GetTexEnv(1);

	C3D_TexEnvInit(e);
	C3D_TexEnvSrc(e, C3D_Both, GPU_PREVIOUS, GPU_CONSTANT, 0);
	C3D_TexEnvFunc(e, C3D_Both, GPU_MODULATE);
	C3D_TexEnvScale(e, C3D_Both, GPU_TEVSCALE_2);
	C3D_TexEnvColor(e, (u32)rgba[0] | (u32)rgba[1] << 8 |
				   (u32)rgba[2] << 16 | (u32)rgba[3] << 24);
}

/*
 * drop p's mesh: where it is, turned (as it was made, at random by its
 * seed and as it turns) and sized, the game's y down along -g_up; in the
 * sky, nearer and smaller as much
 */
static void wx_place(const struct wx_drop *p, const C3D_Mtx *view, C3D_Mtx *mv,
		     float *d)
{
	const struct wx_gen *g = &g_wx_gen[p->gen];
	float at[3], size[3], turn[3], k = 1.0f;

	*d = 0.0f;
	for (int c = 0; c < 3; ++c) {
		at[c] = p->at[c] - g_pos[c];
		*d += at[c] * at[c];
	}
	*d = sqrtf(*d);
	if (g->sky && *d > WX_SKY_NEAR * world_reach())
		k = WX_SKY_NEAR * world_reach() / *d;
	for (int c = 0; c < 3; ++c) {
		float r = (float)((p->seed * (c * 2 + 3)) & 0xFF) / 255.0f;

		at[c] = g_pos[c] + at[c] * k;
		size[c] = (g->size[c] + g->grow[c] * p->age) * k;
		turn[c] = g->turn[c] + g->spin[c] * r + g->rate[c] * p->age;
	}
	*mv = *view;
	Mtx_Translate(mv, at[0], at[1], at[2], true);
	Mtx_Scale(mv, 1.0f, -g_up, 1.0f);
	Mtx_RotateY(mv, turn[1], true);
	Mtx_RotateX(mv, turn[0], true);
	Mtx_RotateZ(mv, turn[2], true);
	Mtx_Scale(mv, size[0], size[1], size[2]);
}

/* the live drops' meshes, a draw for each piece */
static void wx_draw_meshes(const C3D_Mtx *view, u32 *tris)
{
	u32 drawn = 0;

	for (u32 i = 0; i < WX_MOST && drawn < WX_MESHES; ++i) {
		const struct wx_drop *p = &g_wx_drop[i];
		const struct wx_gen *g = &g_wx_gen[p->gen];
		u8 rgba[4];
		C3D_Mtx mv;
		float d;

		if (!p->live || g->mesh == WX_NONE)
			continue;
		wx_place(p, view, &mv, &d);
		wx_colour(p, d, rgba);
		if (!rgba[3] && g->blend != WX_DARKEN)
			continue;
		if (g->lit && g_lit)
			for (int c = 0; c < 3; ++c)
				rgba[c] = wx_byte(
					rgba[c] *
					(float)(g_light.world >> (16 - 8 * c) &
						0xFF) /
					128.0f);
		wx_blend(g->blend);
		wx_stage(rgba);
		if (g->sky)
			fog(0);
		for (u32 k = g->mesh; k < (u32)g->mesh + g->nmesh; ++k) {
			const struct wx_piece *pc = &g_wx_piece[k];
			struct pack_batch b = {
				.flags = B_VALPHA | B_ALPHA2X,
				.verts = pc->verts,
				.indices = pc->indices,
				.voff = g_wx_at[k],
				.ioff = g_wx_at[k] + 16u * pc->verts,
				.org = { pc->org[0], pc->org[1], pc->org[2] },
				.scale = pc->scale,
				.uvs = { pc->uvs[0], pc->uvs[1] },
				.uvo = { pc->uvo[0] + g->scroll[0] * p->age,
					 pc->uvo[1] + g->scroll[1] * p->age },
			};

			draw_with(&b, g_wx_mesh, &mv,
				  pc->tex == WX_UNTEXTURED ? NULL :
							     &g_wx_tex[pc->tex],
				  tris);
		}
		if (g->sky)
			fog(1);
		++drawn;
	}
}

/*
 * The weather's drops, moved and drawn: the meshes, then the quads, a
 * draw for each group. The second eye draws what the first wrote, as it
 * moves nothing on (g_dt 0).
 */
static void draw_weather(const C3D_Mtx *view, u32 *tris)
{
	struct pack_batch b = {
		.flags = B_VALPHA | B_ALPHA2X | B_CLAMP,
		.scale = 1.0f / WX_UNIT,
		.uvs = { 1.0f / 32767.0f, 1.0f / 32767.0f },
	};
	C3D_Mtx eye;
	u32 at = 0;

	if (!g_wx_geo)
		return;
	if (g_dt > 0.0f) {
		g_wx_side = !g_wx_side;
		wx_step(g_dt);
		for (u32 t = 0; t < g_nwx_groups; ++t) {
			u8 *q = g_wx_geo + (g_wx_side * WX_MOST + at) * WX_QUAD;

			g_wx_quads[t] = wx_quads(view, t, q, WX_MOST - at);
			at += g_wx_quads[t];
		}
		GSPGPU_FlushDataCache(g_wx_geo + g_wx_side * WX_MOST * WX_QUAD,
				      at * WX_QUAD);
	}
	if (g_wx_mesh)
		wx_draw_meshes(view, tris);
	Mtx_Identity(&eye);
	at = 0;
	for (u32 t = 0; t < g_nwx_groups; ++t) {
		const struct wx_group *grp = &g_wx_group[t];

		if (!g_wx_quads[t])
			continue;
		wx_blend(grp->blend);
		tint(grp->lit ? g_light.world : NO_TINT);
		b.verts = 4 * g_wx_quads[t];
		b.indices = 6 * g_wx_quads[t];
		b.voff = (g_wx_side * WX_MOST + at) * WX_QUAD;
		b.ioff = 2 * WX_MOST * WX_QUAD;
		draw_with(&b, g_wx_geo, &eye, &g_wx_tex[grp->tex], tris);
		at += g_wx_quads[t];
	}
	tint(NO_TINT);
	set_pass(1);
}

/*
 * A near cell drawn the frame before and not this one is a hole in the
 * ground for a frame: logged with why, at most once a second.
 */
#define NEAR_GONE 30.0f
static void near_gone(u32 i, float d, float draw, const C3D_Mtx *vp)
{
	static u64 last;
	u64 now = osGetTime();

	if (now - last < 1000)
		return;
	last = now;
	log_line("near cell %lu gone: d %.1f reach %.1f state %lu seen %d\n",
		 (unsigned long)i, d, draw, (unsigned long)state_of(&g_geo[i]),
		 visible(vp, &g_cells[i]));
}

static void render(C3D_RenderTarget *target, const C3D_Mtx *pproj,
		   const C3D_Mtx *pview, u32 *cells, u32 *batches, u32 *tris)
{
	C3D_Mtx proj = *pproj, view = *pview, vp;
	float lod = g_lod * g_scale, draw = world_reach();
	float anchor[3];

	for (int k = 0; k < 3; ++k)
		anchor[k] = roundf(g_pos[k] / ANCHOR_STEP) * ANCHOR_STEP;
	Mtx_Multiply(&vp, &proj, &view);

	C3D_RenderTargetClear(target, C3D_CLEAR_ALL, CLEAR_COLOR, 0);
	C3D_FrameDrawOn(target);
	perf_viewport(target);
	g_comb = -1;
	sky(target);
	C3D_FVUnifMtx4x4(GPU_VERTEX_SHADER, g_u_proj, &proj);
	C3D_CullFace(GPU_CULL_NONE);
	g_lit = g_zone.vana_ms && light_now(&g_light);
	sky_extras(&view);
	g_comb = -1;

	*cells = 0;
	*batches = 0;
	*tris = 0;
	for (int pass = 0; pass < 2; ++pass) {
		set_pass(pass);
		tint(g_light.world);
		fog(1);
		g_anchor = anchor;
		for (u32 i = 0; !town_hidden() && i < g_head->ncell; ++i) {
			const struct pack_cell *c = &g_cells[i];
			struct cell_geo *g = &g_geo[i];
			float d = g->d;
			int was = g->used + 1 >= g_frame;
			u32 first, count;

			if (!pass && d > lod * CELL_KEEP)
				g->far = 1;
			else if (!pass && d < lod)
				g->far = 0;
			first = g->far ? c->far_first : c->near_first;
			count = g->far ? c->far_count : c->near_count;
			if (d > (was ? draw * CELL_KEEP : draw) ||
			    state_of(g) != GEO_IN || !visible(&vp, c)) {
				if (!pass && was && d < NEAR_GONE)
					near_gone(i, d, draw, &vp);
				continue;
			}
			*cells += !pass;
			g_geo[i].used = g_frame;
			for (u32 k = 0; k < count; ++k) {
				const struct pack_batch *b =
					&g_batches[first + k];

				if (!(b->flags & B_BLEND) != !pass)
					continue;
				draw_batch(b, cell_base(i), &view, tris);
				++*batches;
			}
		}
		g_anchor = NULL;
		if (!g_zone.in_mog_house)
			draw_doors(&view, pass, tris);
		if (!pass && !g_zone.in_mog_house)
			draw_flocks(&view, tris);
		if (!pass && g_zone.in_mog_house)
			draw_furniture(&view, tris);
		if (pass) {
			/* effects make their own light */
			tint(NO_TINT);
			draw_dust(&view, tris);
			draw_effects(&view, tris);
			draw_world_fx(&view, tris);
			draw_rfx(&view, tris);
			draw_weather(&view, tris);
		}
		/*
		 * The characters, after the zone's opaque pass. citro3d keeps
		 * each split part until C3D_FrameEnd, so the GPU starts on the
		 * frame only when it ends.
		 */
		if (pass)
			continue;
		perf_split();
		g_cdraws = 0;
		g_ctris = 0;
		if (g_chars_on) {
			u64 t = svcGetSystemTick();

			tint(g_light.people);
			chars_draw(&proj, &view, &g_cdraws, &g_ctris);
			anim_draw(&proj, &view, &g_cdraws, &g_ctris);
			gear_draw(&proj, &view, &g_cdraws, &g_ctris);
			perf_add(PERF_CHARS, svcGetSystemTick() - t);
			perf_split();
			C3D_BindProgram(&g_prog);
			set_attributes();
			C3D_FVUnifMtx4x4(GPU_VERTEX_SHADER, g_u_proj, &proj);
			set_pass(0);
			standins(&view);
			g_comb = -1;
		}
	}
	tint(NO_TINT);
	fog(0);
}

/*
 * The map on the bottom screen (Y, the game's Map): the zone seen from
 * just above our character's head, so that roofs and ceilings are left
 * out, north up, and a marker for each character. It is
 * drawn every MAP_EVERY frames, from the far models. While it shows, the
 * text goes to a console of its own that no screen shows.
 */
#define MAP_HALF 24.0f /* half the map's height, in units */
#define MAP_ABOVE 4.0f /* how far above our feet it is seen from */
#define MAP_RANGE 50.0f /* the cells drawn on it, this near the camera */
#define MAP_EVERY 3
#define MAP_TRANSFER_FLAGS                                     \
	(GX_TRANSFER_FLIP_VERT(0) | GX_TRANSFER_OUT_TILED(0) | \
	 GX_TRANSFER_RAW_COPY(0) |                             \
	 GX_TRANSFER_IN_FORMAT(GX_TRANSFER_FMT_RGBA8) |        \
	 GX_TRANSFER_OUT_FORMAT(GX_TRANSFER_FMT_RGB565) |      \
	 GX_TRANSFER_SCALING(GX_TRANSFER_SCALE_NO))
/* the markers' colours, as the GPU's constant takes them: 0xAABBGGRR */
#define MAP_ME 0xFFFFFFFF
#define MAP_PLAYER 0xFFFFA040
#define MAP_NPC 0xFF40E040
#define MAP_MONSTER 0xFF3030F0
#define MAP_TARGET 0xFF00FFFF
#define MAP_CRYSTAL 0xFFFFE020

static C3D_RenderTarget *g_map_target;
static PrintConsole *g_text, g_hidden;
static int g_map;
static u8 *g_marker; /* a triangle pointing along x, as zone vertices */

/* a few vertices of one colour, at a place, turned and scaled */
static void shape(const C3D_Mtx *view, const u8 *vertices, int n,
		  const float at[3], float yaw, float size, u32 colour)
{
	C3D_BufInfo *buf = C3D_GetBufInfo();
	C3D_TexEnv *env = C3D_GetTexEnv(0);
	C3D_Mtx mv = *view;

	Mtx_Translate(&mv, at[0], at[1], at[2], true);
	Mtx_RotateY(&mv, yaw, true);
	Mtx_Scale(&mv, size, size, size);
	C3D_FVUnifMtx4x4(GPU_VERTEX_SHADER, g_u_view, &mv);
	C3D_FVUnifSet(GPU_VERTEX_SHADER, g_u_place, 0, 0, 0, 1);
	C3D_TexEnvInit(env);
	C3D_TexEnvSrc(env, C3D_Both, GPU_CONSTANT, 0, 0);
	C3D_TexEnvFunc(env, C3D_Both, GPU_REPLACE);
	C3D_TexEnvColor(env, colour);
	BufInfo_Init(buf);
	BufInfo_Add(buf, vertices, VERTEX, 3, 0x210);
	C3D_DrawArrays(GPU_TRIANGLES, 0, n);
}

static void marker(const C3D_Mtx *view, const float at[3], float yaw,
		   float size, u32 colour)
{
	shape(view, g_marker, 3, at, yaw, size, colour);
}

/*
 * A home point's crystal is an effect, which is not drawn here: a
 * turning diamond stands in for it, by the NPC's name
 */
static int crystal(const struct xi_entity *e)
{
	return !strncmp(e->name, "Home Point", 10) ||
	       !strncmp(e->name, "HomePoint", 9);
}

static void standins(const C3D_Mtx *view)
{
	static u8 *diamond;
	/* its top and bottom, then the four round its middle */
	static const short tip[6][3] = {
		{ 0, 2, 0 }, { 0, -2, 0 }, { 1, 0, 0 },
		{ 0, 0, 1 }, { -1, 0, 0 }, { 0, 0, -1 },
	};
	float spin = (float)(osGetTime() % 4000) * 6.2831853f / 4000.0f;

	if (!diamond) {
		short (*v)[8] = linearAlloc(24 * 16);

		if (!v)
			return;
		memset(v, 0, 24 * 16);
		for (int k = 0; k < 8; ++k) {
			int side = k >> 1;
			int corner[3] = { k & 1, 2 + side, 2 + (side + 1) % 4 };

			for (int c = 0; c < 3; ++c)
				memcpy(v[3 * k + c], tip[corner[c]], 6);
		}
		GSPGPU_FlushDataCache(v, 24 * 16);
		diamond = (u8 *)v;
	}
	for (int i = 0; i < XI_ENTITIES; ++i) {
		const struct xi_entity *e = &g_zone.entity[i];
		float at[3] = { e->pos[0], e->pos[1] + 1.6f * g_up, e->pos[2] };

		/* one recorded from the PC is drawn as that, not as this */
		if (e->seen && !e->hidden && crystal(e) &&
		    !(e->kind == XI_MODEL && world_fx(e->model)))
			shape(view, diamond, 24, at, spin, 0.4f, MAP_CRYSTAL);
	}
}

/*
 * Names over heads, as the game draws them: in its small italic letters
 * (font/font), spaced out, over everyone drawn, ours too. Players' are
 * white, NPCs' green, and monsters' pale yellow, red once we or our
 * party claim them, or magenta when someone else has. A name shrinks
 * with its distance, though not as fast as the body under it, and the
 * target has the cursor over it. Doors, signs and the like have none.
 *
 * A name is drawn in the world (tags.c), so the depth buffer hides it
 * behind walls and bodies. Its quad is sized from the pixels it should
 * have on screen. Names fade out over the last NAME_FADE of the draw
 * distance. The target's cursor is the HUD's (tag_cursors()), and shows
 * through walls.
 */
#define NAME_HEIGHT 2.2f /* above the feet, when its model is not posed */
#define NAME_FADE 0.25f
/* pixels a unit at a distance of one unit: 120 over tan(55 / 2 degrees) */
#define FOCAL 230.5f
#define TAG_PLAYER 0xECE8ECFFu
#define TAG_NPC 0xB0E8B0FFu
#define TAG_MONSTER 0xE8E8B0FFu
#define TAG_OURS 0xE87070FFu
#define TAG_THEIRS 0xE870E8FFu
/* a name's height in pixels at TAG_NEAR, and the least and most */
#define TAG_PX 9.0f
#define TAG_NEAR 6.0f
#define TAG_PX_LEAST 6.0f
#define TAG_PX_MOST 10.0f
#define TAG_LETTER 11.0f /* the letters' height in their texture */
/*
 * Config's Names: each group's names shown, shown only on the target, or
 * hidden (NAME_SHOWN...), and their size (0 small, 1 as the game's, 2
 * large)
 */
enum {
	NAMES_PLAYERS,
	NAMES_PARTY,
	NAMES_NPCS,
	NAMES_MONSTERS,
	NAMES_OURS,
	NAME_GROUPS
};
enum { NAME_SHOWN, NAME_TARGET, NAME_HIDDEN };
static const char *const name_label[NAME_GROUPS] = { "Players", "Party", "NPCs",
						     "Monsters", "Our own" };
static const char *const name_key[NAME_GROUPS] = { "players", "party", "npcs",
						   "monsters", "ours" };
static const float name_scale[3] = { 0.8f, 1.0f, 1.3f };
static int g_name_show[NAME_GROUPS], g_name_size = 1;

static void names_load(const char *key, int v)
{
	for (int k = 0; k < NAME_GROUPS; ++k)
		if (!strcmp(key, name_key[k]))
			g_name_show[k] = v < 0 ? 0 : v > 2 ? 2 : v;
}
#define TAGS 96
struct tag {
	float x, y, px, depth; /* on the screen, for the cursor */
	float head[3]; /* in view space */
	u32 rgba;
	u8 cursor;
	char name[24];
};
static struct tag g_tags[TAGS];
static int g_ntags;
static const char *npc_name(u32 id);
static int in_party(int i);

/* whether we or our party have claimed monster e */
static int claimed_by_us(const struct xi_entity *e)
{
	if (!e->claim)
		return 0;
	if (g_zone.login && e->claim == g_zone.login->character)
		return 1;
	for (int k = 0; k < g_zone.nmembers; ++k)
		if (g_zone.member[k].id == e->claim)
			return 1;
	return 0;
}

static u32 tag_colour(const struct xi_entity *e)
{
	if (e->is_player)
		return TAG_PLAYER;
	if (!e->monster)
		return TAG_NPC;
	return !e->claim	? TAG_MONSTER :
	       claimed_by_us(e) ? TAG_OURS :
				  TAG_THEIRS;
}

/*
 * With TAGS names already, the farthest's place (the target's kept) for
 * one nearer than it (depth), else NULL: a crowd's nearest names show
 */
static struct tag *farthest_tag(float depth)
{
	struct tag *far = NULL;

	for (int k = 0; k < g_ntags; ++k)
		if (!g_tags[k].cursor && g_tags[k].depth > depth &&
		    (!far || g_tags[k].depth > far->depth))
			far = &g_tags[k];
	return far;
}

/*
 * A battlefield's fence (0x075): a ring of dots on the ground at our
 * feet's height, put on the screen as names() puts names
 */
#define FENCE_DOTS 64
static float g_fence_dot[FENCE_DOTS][2];
static int g_nfence_dots;

static void fence_dots(const C3D_Mtx *vp)
{
	const struct xi_zone *z = &g_zone;
	float from = hypotf(g_me[0] - z->fence_x, g_me[2] - z->fence_z);

	g_nfence_dots = 0;
	if (z->fence_r <= 0 || (z->fence_far > 0 && from > z->fence_far))
		return;
	for (int k = 0; k < FENCE_DOTS; ++k) {
		float a = 2.0f * (float)M_PI * k / FENCE_DOTS;
		C3D_FVec p = Mtx_MultiplyFVec4(
			vp,
			FVec4_New(z->fence_x + z->fence_r * cosf(a), g_me[1],
				  z->fence_z + z->fence_r * sinf(a), 1.0f));

		if (p.w <= 0.1f || p.w > g_far)
			continue;
		g_fence_dot[g_nfence_dots][0] = (p.x / p.w + 1.0f) * 200.0f;
		g_fence_dot[g_nfence_dots][1] = (1.0f - p.y / p.w) * 120.0f;
		++g_nfence_dots;
	}
}

/* whether Config's Names show entity i's name */
static int name_shown(const struct xi_entity *e, int i)
{
	int group = i == g_zone.self_index ? NAMES_OURS :
		    in_party(i)		   ? NAMES_PARTY :
		    e->is_player	   ? NAMES_PLAYERS :
		    e->monster		   ? NAMES_MONSTERS :
					     NAMES_NPCS;

	return g_name_show[group] == NAME_SHOWN ||
	       (g_name_show[group] == NAME_TARGET && i == g_target);
}
