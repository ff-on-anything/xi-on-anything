/*
 * The native mods' settings windows (modwin.h). ImGui places the windows and
 * takes the mouse. What they look like is the game's: the frame and panel of
 * the player's window type, the menus' buttons, slider and letters, read from
 * the game's DATs (host/ui/datui.h) at the size the menus are drawn.
 *
 * Measures are in the game interface's units. U turns them into the
 * overlay's pixels.
 */
#include <math.h>
#include <stdio.h>
#include <string.h>

#include "imgui.h"

#include "modwin.h"
extern "C" {
#include "../mods/mods.h"
#include "../svc/config.h"
#include "../svc/mods.h"
#include "../svc/panel.h"
#include "../svc/xi.h"
#include "../ui/datui.h"
#include "../../runtime/portable/vfs.h"
#include "host.h"
}

namespace
{

enum {
	WINDOW_TYPE = 18, /* the Config id: 0 to 7 */
	THEME_DAT = 14, /* ROM/0/14.DAT to 21.DAT: the window types */
	MENU_DAT = 1,
	TITLE_H = 30,
	ROW_H = 22,
	ROW_GAP = 12, /* between a row's buttons */
	TRACK_W = 150,
	VALUE_W = 40,
	LINE_H = 14,
	HELP_LINES = 2,
	FOOT_H = HELP_LINES * LINE_H + 34,
	MIN_W = 340,
	BUTTON_W = 70,
};

enum { BLEND_SRC_ALPHA = 5, BLEND_ONE = 2, BLEND_INV_SRC_ALPHA = 6 };

/* R, G, B, A, where 255 leaves the texel as it is. */
typedef uint8_t Rgba[4];

const Rgba WHITE = { 255, 255, 255, 255 };
const Rgba DARK = { 0, 0, 0, 110 };
const Rgba PILL = { 192, 192, 255, 224 };
const Rgba PILL_SHADOW = { 0, 0, 0, 224 };
const Rgba PILL_ON = { 255, 160, 64, 224 }; /* under the cursor */
const Rgba FAINT = { 255, 255, 255, 64 };
const Rgba FILL = { 192, 192, 255, 255 };

typedef ModwinArt Art;

Art g_theme[4], g_menu[3];
DatSheet g_frame;
DatFile g_frame_file;
int g_theme_loaded, g_menu_loaded;

ImDrawList *g_dl;
ImVec2 g_at; /* the window's corner */
float U; /* overlay pixels per interface unit */

/* The slider being dragged, saved when it is let go. */
const struct config_row *g_drag;
float g_drag_value;

float clampf(float v, float lo, float hi)
{
	return v < lo ? lo : v > hi ? hi : v;
}

/* --- the game's art ------------------------------------------------------- */

int read_dat(int n, DatFile *f)
{
	char path[1200];

	snprintf(path, sizeof(path), "%sROM/0/%d.DAT", xi_game_dir(), n);
	vfs_match_case(path);
	if (dat_read(path, f))
		return 1;
	xi_log("mod settings: cannot read %s", path);
	return 0;
}

void load(const DatFile *f, const char *category, const char *name, Art *a)
{
	DatImage img;

	memset(a, 0, sizeof(*a));
	if (!dat_image(f, category, name, &img)) {
		xi_log("mod settings: no image %s/%s", category, name);
		return;
	}
	snprintf(a->name, sizeof(a->name), "%s", name);
	a->id = xi_gui_texture_memory(img.rgba, (size_t)img.w * img.h * 4,
				      (int)img.w, (int)img.h, 0, &a->w, &a->h);
	dat_image_free(&img);
}

void load_menu(void)
{
	DatFile f;

	if (g_menu_loaded)
		return;
	g_menu_loaded = 1;
	if (!read_dat(MENU_DAT, &f))
		return;
	load(&f, "menu", "gauge", &g_menu[0]);
	load(&f, "menu", "buttonto", &g_menu[1]);
	load(&f, "font", "font", &g_menu[2]);
	dat_free(&f);
}

/* The art of the player's window type, again when they change it. */
void load_theme(void)
{
	static const char *const NAMES[] = { "newtex", "corner", "hfr1",
					     "vfr1" };
	int type = mods_config_ready() ? mods_config_get(WINDOW_TYPE) : 0;

	if (type < 0 || type > 7)
		type = 0;
	if (g_theme_loaded == type + 1)
		return;
	if (g_theme_loaded) {
		for (Art &a : g_theme)
			xi_gui_texture_free(a.id);
		dat_sheet_free(&g_frame);
		dat_free(&g_frame_file);
	}
	g_theme_loaded = type + 1;
	memset(g_theme, 0, sizeof(g_theme));
	memset(&g_frame, 0, sizeof(g_frame));
	memset(&g_frame_file, 0, sizeof(g_frame_file));
	if (!read_dat(THEME_DAT + type, &g_frame_file))
		return;
	for (int i = 0; i < 4; ++i) {
		load(&g_frame_file, "menu", NAMES[i], &g_theme[i]);
		g_theme[i].type = type;
	}
	dat_sheet(&g_frame_file, "win00", &g_frame);
}

const Art *art(const char *name)
{
	for (const Art &a : g_theme)
		if (a.id && !strcmp(a.name, name))
			return &a;
	for (const Art &a : g_menu)
		if (a.id && !strcmp(a.name, name))
			return &a;
	return NULL;
}

/* --- drawing -------------------------------------------------------------- */

void blend(int dst)
{
	static int now = BLEND_INV_SRC_ALPHA;
	static const ImDrawList *list;
	static int frame;

	if (list != g_dl || frame != ImGui::GetFrameCount())
		now = BLEND_INV_SRC_ALPHA;
	list = g_dl;
	frame = ImGui::GetFrameCount();
	if (now != dst)
		xi_gui_blend(g_dl, BLEND_SRC_ALPHA, dst);
	now = dst;
}

ImU32 colour(const Rgba top, const Rgba bottom, float t)
{
	int c[4];

	for (int i = 0; i < 4; ++i)
		c[i] = (int)(top[i] + (bottom[i] - top[i]) * t);
	return IM_COL32(c[0], c[1], c[2], c[3]);
}

/* The next place past v where a texture w texels wide starts over. */
float repeat_end(float v, float w)
{
	return (floorf(v / w + 1e-4f) + 1) * w;
}

/*
 * An image's texels u, v on, from x0, y0 to x1, y1. Past the image's edge
 * they repeat, so each copy is a rectangle of its own.
 */
void image(const char *name, float x0, float y0, float x1, float y1, float u,
	   float v, float uw, float vh, const Rgba top, const Rgba bottom)
{
	const Art *a = art(name);
	float px = uw / (x1 - x0), py = vh / (y1 - y0);

	if (!a || x1 <= x0 || y1 <= y0)
		return;
	g_dl->PushTexture((ImTextureID)a->id);
	for (float y = y0, tv = v; y < y1 - 1e-3f;) {
		float ev = fminf(repeat_end(tv, (float)a->h), v + vh);
		float ey = fminf(y + (ev - tv) / py, y1);
		float bv = fmodf(tv + 1e-4f, (float)a->h);
		ImU32 ct = colour(top, bottom, (y - y0) / (y1 - y0));
		ImU32 cb = colour(top, bottom, (ey - y0) / (y1 - y0));

		for (float x = x0, tu = u; x < x1 - 1e-3f;) {
			float eu = fminf(repeat_end(tu, (float)a->w), u + uw);
			float ex = fminf(x + (eu - tu) / px, x1);
			float bu = fmodf(tu + 1e-4f, (float)a->w);
			ImDrawVert *w;

			g_dl->PrimReserve(6, 4);
			w = g_dl->_VtxWritePtr;
			g_dl->PrimRectUV(ImVec2(g_at.x + x * U, g_at.y + y * U),
					 ImVec2(g_at.x + ex * U,
						g_at.y + ey * U),
					 ImVec2(bu / a->w, bv / a->h),
					 ImVec2((bu + eu - tu) / a->w,
						(bv + ev - tv) / a->h),
					 ct);
			w[2].col = w[3].col = cb;
			if (eu <= tu)
				break;
			x = ex;
			tu = eu;
		}
		if (ev <= tv)
			break;
		y = ey;
		tv = ev;
	}
	g_dl->PopTexture();
}

void letters(const char *s, float x, float y, const Rgba col)
{
	for (; *s; ++s) {
		const UiGlyph *g = ui_menu_glyph(*s);
		float top;

		if (!g) {
			x += 4;
			continue;
		}
		top = y + g->v - g->top;
		image("font", x, top, x + g->w, top + g->h, g->u, g->v, g->w,
		      g->h, col, col);
		x += g->w - 1;
	}
}

/* The font is half grey, and the game draws it twice as bright. */
void words(const char *s, float x, float y)
{
	blend(BLEND_INV_SRC_ALPHA);
	letters(s, x + 1, y + 1, DARK);
	letters(s, x, y, WHITE);
	blend(BLEND_ONE);
	letters(s, x, y, WHITE);
}

/* The menus' button: its left end, one stretched body and its right end. */
void pill(float x, float y, float w, const Rgba col)
{
	image("buttonto", x, y, x + 8, y + 16, 16, 0, 8, 16, col, col);
	image("buttonto", x + 8, y, x + w - 8, y + 16, 0, 16, 32, 16, col, col);
	image("buttonto", x + w - 8, y, x + w, y + 16, 32, 16, 8, 16, col, col);
}

/* The red line under a row's current choice. */
void underline(float x, float y, float w)
{
	float x0 = x + 6, x1 = x + w - 3;

	blend(BLEND_ONE);
	image("gauge", x0, y + 13, x0 + 9, y + 16, 9, 22, 9, 3, WHITE, WHITE);
	image("gauge", x0 + 9, y + 13, x1 - 8, y + 16, 10, 22, 8, 3, WHITE,
	      WHITE);
	image("gauge", x1 - 8, y + 13, x1, y + 16, 11, 22, 8, 3, WHITE, WHITE);
}

void frame(float w, float h, const char *title)
{
	static const Rgba LOW = { 128, 128, 128, 255 };
	static const Rgba STRIP = { 255, 160, 72, 48 };
	UiQuad q[UI_WINDOW_QUADS];
	unsigned int n = ui_window(&g_frame, 0, 0, w, h, 1, 1, q);

	blend(BLEND_INV_SRC_ALPHA);
	image("newtex", 0, 0, w, h, 0, 0, w, h, WHITE, LOW);
	for (unsigned int i = 1; i < n; ++i)
		image(q[i].image, q[i].x0, q[i].y0, q[i].x1, q[i].y1, q[i].u0,
		      q[i].v0, q[i].u1 - q[i].u0, q[i].v1 - q[i].v0,
		      q[i].color[0], q[i].color[2]);
	blend(BLEND_ONE);
	image("gauge", 4, 5, w - 4, 21, 0, 0, 64, 8, STRIP, STRIP);
	words(title, 10, 7);
}

/* --- controls ------------------------------------------------------------- */

/* The mouse over x, y, w by h: 1 on a click there. */
int area(const char *id, float x, float y, float w, float h, int *over,
	 int *held)
{
	int click;

	ImGui::SetCursorScreenPos(ImVec2(g_at.x + x * U, g_at.y + y * U));
	click = ImGui::InvisibleButton(id, ImVec2(w * U, h * U));
	*over = ImGui::IsItemHovered();
	*held = ImGui::IsItemActive();
	return click;
}

int button(const char *s, float x, float y, float w, int chosen, int *over)
{
	int held, click = area(s, x, y, w, 16, over, &held);
	float d = held ? 1.0f : *over ? -1.0f : 0.0f;

	blend(BLEND_INV_SRC_ALPHA);
	pill(x + 2, y + 2, w, PILL_SHADOW);
	blend(BLEND_ONE);
	pill(x + d, y + d, w, *over || held ? PILL_ON : PILL);
	words(s, x + d + 5, y + d + 1);
	if (chosen)
		underline(x, y, w);
	return click;
}

float row_value(const struct config_row *r)
{
	return r == g_drag ? g_drag_value :
			     config_get_float(r->section, r->key, r->dflt);
}

void set_row(const struct config_row *r, float v)
{
	config_set_float(r->section, r->key, v);
	if (r->changed)
		r->changed(v);
}

int option_width(const struct config_row *r)
{
	int w = r->nopt > 3 ? 40 : 58;

	for (int o = 0; o < r->nopt; ++o)
		if (ui_menu_text_width(r->opt[o]) + 16 > w)
			w = ui_menu_text_width(r->opt[o]) + 16;
	return w;
}

int choice(const struct config_row *r, float x, float y)
{
	int w = option_width(r), any = 0;
	float v = row_value(r);

	for (int o = 0; o < r->nopt; ++o) {
		int over;

		if (button(r->opt[o], x + (float)(o * (w + ROW_GAP)), y,
			   (float)w, fabsf(r->val[o] - v) < 1e-3f, &over))
			set_row(r, r->val[o]);
		any |= over;
	}
	return any;
}

int slider(const struct config_row *r, float x, float y)
{
	int over, held;
	float v = row_value(r), t;
	char text[16];

	area("slider", x, y, TRACK_W, 16, &over, &held);
	if (held) {
		t = (ImGui::GetIO().MousePos.x - g_at.x) / U - x;
		t = clampf(t / TRACK_W, 0.0f, 1.0f);
		v = roundf((r->lo + t * (r->hi - r->lo)) * 100) / 100;
		if (r != g_drag || v != g_drag_value) {
			g_drag = r;
			g_drag_value = v;
			if (r->changed)
				r->changed(v);
			else
				set_row(r, v);
		}
	} else if (r == g_drag) {
		g_drag = NULL;
		set_row(r, v = g_drag_value);
	}
	t = clampf((v - r->lo) / (r->hi - r->lo), 0.0f, 1.0f);
	blend(BLEND_ONE);
	image("gauge", x - 8, y, x, y + 16, 0, 8, 4, 8, WHITE, WHITE);
	image("gauge", x + TRACK_W, y, x + TRACK_W + 8, y + 16, 4, 8, 4, 8,
	      WHITE, WHITE);
	image("gauge", x, y, x + TRACK_W, y + 16, 0, 0, 64, 8, FAINT, FAINT);
	image("gauge", x, y + 2, x + TRACK_W * t, y + 14, 0, 1, 64 * t, 6,
	      over || held ? PILL_ON : FILL, over || held ? PILL_ON : FILL);
	snprintf(text, sizeof(text), "%.2f", (double)v);
	words(text, x + TRACK_W + 14, y + 2);
	return over || held;
}

/* s over up to HELP_LINES lines, each at most w wide. */
void help(const char *s, float x, float y, float w)
{
	for (int line = 0; line < HELP_LINES && *s; ++line, y += LINE_H) {
		char out[128] = "";
		size_t n = 0, fits = 0;

		while (s[n] && n < sizeof(out) - 1) {
			out[n] = s[n];
			out[++n] = 0;
			if ((float)ui_menu_text_width(out) > w)
				break;
			if (!s[n] || s[n] == ' ')
				fits = n;
		}
		if (!fits)
			fits = n;
		out[fits] = 0;
		words(out, x, y);
		s += fits;
		while (*s == ' ')
			++s;
	}
}

/* --- a window ------------------------------------------------------------- */

struct Size {
	float w, h, cx; /* cx: the controls' column */
};

Size measure(int mod)
{
	Size z = { MIN_W, TITLE_H + FOOT_H, 0 };
	float wide = 0;

	for (int k = 0; k < config_rows(); ++k) {
		const struct config_row *r = config_row(k);
		float w;

		if (!mods_row(mod, r))
			continue;
		w = 32.0f + (float)ui_menu_text_width(r->label) + 24;
		z.cx = fmaxf(z.cx, w);
		w = r->nopt ? (float)(r->nopt * (option_width(r) + ROW_GAP)) :
			      (float)(TRACK_W + 14 + VALUE_W);
		wide = fmaxf(wide, w);
		z.h += ROW_H;
	}
	z.w = fmaxf(z.w, z.cx + wide + 12);
	return z;
}

void defaults(int mod)
{
	for (int k = 0; k < config_rows(); ++k)
		if (mods_row(mod, config_row(k)))
			set_row(config_row(k), config_row(k)->dflt);
}

void contents(int mod, const Size &z)
{
	const char *tip = xi_mods[mod].about;
	float y = TITLE_H, foot = z.h - 26;
	int over;

	frame(z.w, z.h, xi_mods[mod].title);
	for (int k = 0; k < config_rows(); ++k) {
		const struct config_row *r = config_row(k);

		if (!mods_row(mod, r))
			continue;
		ImGui::PushID(k);
		blend(BLEND_ONE);
		image("gauge", 18, y + 4, 26, y + 12, 0, 8, 8, 8, WHITE, WHITE);
		words(r->label, 30, y + 2);
		over = r->nopt ? choice(r, z.cx, y) : slider(r, z.cx, y);
		if (over && r->help)
			tip = r->help;
		ImGui::PopID();
		y += ROW_H;
	}
	help(tip ? tip : "", 14, y + 4, z.w - 28);
	if (button("Defaults", z.w - 2 * (BUTTON_W + ROW_GAP), foot, BUTTON_W,
		   0, &over))
		defaults(mod);
	if (button("Close", z.w - (BUTTON_W + ROW_GAP), foot, BUTTON_W, 0,
		   &over))
		mods_show_settings(mod, 0);
	blend(BLEND_INV_SRC_ALPHA);
}

const int WINDOWS = 16;
struct mod_rect g_rects[WINDOWS]; /* the windows up, for mods_keep_out */
int g_nrects;

void window(int mod)
{
	const ImGuiWindowFlags flags =
		ImGuiWindowFlags_NoDecoration | ImGuiWindowFlags_NoBackground |
		ImGuiWindowFlags_NoDocking | ImGuiWindowFlags_NoNav;
	ImVec2 screen = ImGui::GetIO().DisplaySize;
	Size z = measure(mod);
	char id[96];

	snprintf(id, sizeof(id), "%s##mod_%s", xi_mods[mod].title,
		 xi_mods[mod].name);
	ImGui::SetNextWindowSize(ImVec2(z.w * U, z.h * U));
	ImGui::SetNextWindowPos(ImVec2(screen.x * 0.5f, screen.y * 0.5f),
				ImGuiCond_FirstUseEver, ImVec2(0.5f, 0.5f));
	ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(0, 0));
	ImGui::PushStyleVar(ImGuiStyleVar_WindowMinSize, ImVec2(1, 1));
	if (ImGui::Begin(id, NULL, flags)) {
		/* the touch UI draws over ImGui's windows, so go over it */
		g_dl = mods_wants_draw() ? ImGui::GetForegroundDrawList() :
					   ImGui::GetWindowDrawList();
		g_at = ImGui::GetWindowPos();
		contents(mod, z);
		if (g_nrects < WINDOWS)
			g_rects[g_nrects++] = { g_at.x, g_at.y, z.w * U,
						z.h * U };
	}
	ImGui::End();
	ImGui::PopStyleVar(2);
}

} /* namespace */

const ModwinArt *modwin_wallpaper(void)
{
	load_theme();
	return &g_theme[0];
}

const ModwinArt *modwin_gauge(void)
{
	load_menu();
	return &g_menu[0];
}

void modwin_draw(void)
{
	float w = 0, h = 0;

	panel_ui_size(&w, &h);
	if (!(h > 0))
		return;
	U = ImGui::GetIO().DisplaySize.y / h;
	load_menu();
	load_theme();
	g_nrects = 0;
	for (int i = 0; i < xi_nmods; ++i)
		if (mods_settings_shown(i))
			window(i);
	mods_keep_out(g_rects, g_nrects);
}
