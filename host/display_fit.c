/* Sizes the game for its screen on iOS and Android. See display_fit.h. */
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "display_fit.h"

enum {
	MIN_UI_W =
		640, /* web port's floor. Game windows need at least 512x448. */
	MIN_UI_H = 480,
	MAX_UI_H = 1200, /* above this, interface text is too small to read */
};

static int even(double v)
{
	return 2 * (int)lround(v / 2);
}

void display_policy(const DisplayIn *in, DisplayOut *out)
{
	float d = in->density > 0.0f ? in->density : 1.0f;
	int sw = in->win_w, sh = in->win_h, inset = in->inset;

	if (sw <= 0 || sh <= 0)
		sw = 1280, sh = 720;
	if (inset < 0 || inset * 4 >= sw)
		inset = 0;
	/* Back buffer: the window's pixels, scaled down to the budget. */
	double px = d;
	if (in->max_pixels > 0 && (double)sw * sh * d * d > in->max_pixels)
		px = sqrt(in->max_pixels / ((double)sw * sh));
	int w = (int)lround(sw * px), h = (int)lround(sh * px);
	out->w = (w < 320 ? 320 : w) & ~1;
	out->h = (h < 240 ? 240 : h) & ~1;
	/* Interface: ui_points points per pixel, within the size limits. */
	int box = sw - 2 * inset;
	double shape = (double)box / sh;
	double u = in->ui_points > 0.0f ? in->ui_points : 1.0;
	if (sh / u > MAX_UI_H)
		u = (double)sh / MAX_UI_H;
	if (box / u < MIN_UI_W || sh / u < MIN_UI_H)
		u = fmin((double)box / MIN_UI_W, (double)sh / MIN_UI_H);
	out->menu_h = even(sh / u);
	out->menu_w = even(out->menu_h * shape);
	/* The player's UI Scale wins if the interface keeps 640x480. */
	if (in->ui_scale > 0.0f) {
		int mh = even(out->h / in->ui_scale), mw = even(mh * shape);

		if (mw >= MIN_UI_W && mh >= MIN_UI_H)
			out->menu_w = mw, out->menu_h = mh;
	}
	/* From the rounded sizes: d3d8 knows the menu target by its shape. */
	out->ui_aspect = inset ? (float)out->menu_w / (float)out->menu_h : 0.0f;
}

#ifndef DISPLAY_FIT_POLICY_ONLY
#include <SDL3/SDL.h>

#include "../runtime/portable/winapi/d3d8.h"
#include "gfx.h"
#include "../runtime/portable/winapi/k32.h"
#include "modern.h"
#include "../runtime/portable/winapi/user32.h"
#ifdef __ANDROID__
void android_overlay_present_rect(int x, int y, int w,
				  int h); /* android_overlay.c */
#endif

#define SETTINGS_KEY \
	"HKEY_LOCAL_MACHINE\\SOFTWARE\\PlayOnlineUS\\SquareEnix\\FinalFantasyXI"

static SDL_Window *g_window;
static DisplayIn g_last;
static float g_coords =
	1.0f; /* window units per point: iOS uses points, Android pixels */
static float g_scale; /* the player's UI Scale, set by display_fit_scale */

/*
 * The wider of the safe area's side insets, in points, so the interface stays
 * centred. The home bar overlaps the game's foot. Android drops and restores
 * the inset around its keyboard, so the widest seen at this window size holds.
 */
static int side_inset(SDL_Window *win, int w, int h)
{
	static int for_w, for_h, widest;
	SDL_Rect safe;

	if (w != for_w || h != for_h)
		for_w = w, for_h = h, widest = 0;
	if (SDL_GetWindowSafeArea(win, &safe) && safe.w > 0) {
		int side = SDL_max(safe.x, w - safe.x - safe.w);

		widest = SDL_max(widest, side);
	}
	return (int)lroundf((float)widest / g_coords);
}

/*
 * Reads the window's current state. FFXI_MAX_PIXELS and FFXI_UI_POINTS
 * override the defaults. A phone (under 600 points high) gets about
 * 2.4 MP, two thirds of its native pixels, since it runs hot and on
 * battery. An iPad gets 4 MP.
 */
static int read_window(SDL_Window *win, DisplayIn *in)
{
	memset(in, 0, sizeof *in);
	int cw = 0, ch = 0, pw = 0, ph = 0;
	SDL_GetWindowSize(win, &cw, &ch);
	SDL_GetWindowSizeInPixels(win, &pw, &ph);
	if (cw <= 0 || ch <= 0)
		return 0;
#ifdef __ANDROID__
	float k = SDL_GetDisplayContentScale(
		SDL_GetDisplayForWindow(win)); /* a point is a dp */
	g_coords = k > 0.0f ? k : 1.0f;
#endif
	in->win_w = (int)lroundf((float)cw / g_coords),
	in->win_h = (int)lroundf((float)ch / g_coords);
	in->density = (float)pw / (float)in->win_w;
	in->px_w = pw;
	in->px_h = ph;
	in->inset = side_inset(win, cw, ch);
	const char *e = getenv("FFXI_UI_POINTS");
	in->ui_points = e ? (float)atof(e) : 1.0f;
	e = getenv("FFXI_MAX_PIXELS");
	int short_side = in->win_w < in->win_h ? in->win_w : in->win_h;
	in->max_pixels = e ? atof(e) : short_side < 600 ? 2.4e6 : 4.0e6;
	in->ui_scale = g_scale;
	return 1;
}

void display_fit_start(void *sdl_window, const char *data_dir)
{
	g_window = (SDL_Window *)sdl_window;
	g_scale = modern_saved_ui_scale(data_dir);
	DisplayIn in;
	DisplayOut o;
	if (!g_window || !read_window(g_window, &in))
		return;
	display_policy(&in, &o);
	user32_set_ui_fit(o.ui_aspect);
	reg_set_dword(SETTINGS_KEY, "0001", (uint32_t)o.w);
	reg_set_dword(SETTINGS_KEY, "0002", (uint32_t)o.h);
	reg_set_dword(SETTINGS_KEY, "0037", (uint32_t)o.menu_w);
	reg_set_dword(SETTINGS_KEY, "0038", (uint32_t)o.menu_h);
	fprintf(stderr,
		"[display] %dx%d points at %.2f, %d clear each side: the game at %dx%d, the interface %dx%d\n",
		in.win_w, in.win_h, in.density, in.inset, o.w, o.h, o.menu_w,
		o.menu_h);
}

void display_fit_frame(void)
{
	DisplayIn in;
	if (!g_window) /* signed in from the command line, no sign-in window: the game's own */
		g_window = (SDL_Window *)user32_sdl_window(d3d8_window());
	if (!g_window || !read_window(g_window, &in) ||
	    !memcmp(&in, &g_last, sizeof in))
		return;
	g_last = in;
	DisplayOut o;
	display_policy(&in, &o);
	user32_set_ui_fit(o.ui_aspect);
	modern_window_size(o.w, o.h, o.menu_w, o.menu_h);
	gfx_set_present_rect(0, 0, in.px_w, in.px_h);
	/* Map the pointer through the same rectangle. */
	user32_set_view(0, 0, (float)in.win_w * g_coords,
			(float)in.win_h * g_coords);
#ifdef __ANDROID__
	android_overlay_present_rect(0, 0, in.px_w, in.px_h);
#endif
	fprintf(stderr,
		"[display] presented into %dx%d, %d points clear each side; the game %dx%d, the interface %dx%d\n",
		in.px_w, in.px_h, in.inset, o.w, o.h, o.menu_w, o.menu_h);
}
void display_fit_scale(float scale)
{
	g_scale = scale > 0.0f ? scale : 0.0f;
}
#endif
