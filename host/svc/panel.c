#include <SDL3/SDL.h>

#include "../../runtime/portable/winapi/d3d8.h"
#include "../../runtime/portable/winapi/user32.h"
#include "panel.h"
#include "undo.h"

static SDL_Scancode g_close_key;
static int (*g_close_open)(void);

void panel_ui_size(float *w, float *h)
{
	d3d8_ui_target(w, h);
}

void panel_ui_frame(float f[4])
{
	uint32_t hwnd = d3d8_window();
	float x = (1 - user32_ui_squeeze(hwnd)) / 2;
	float y = (1 - user32_ui_squeeze_y(hwnd)) / 2;

	f[0] = x;
	f[1] = y;
	f[2] = 1 - x;
	f[3] = 1 - y;
}

void panel_clip(float x0, float y0, float x1, float y1)
{
	d3d8_ui_clip(1, x0, y0, x1, y1);
}

void panel_unclip(void)
{
	d3d8_ui_clip(0, 0, 0, 0, 0);
}

void panel_mouse_box(float x0, float y0, float x1, float y1)
{
	float f[4], w, h;

	panel_ui_frame(f);
	w = f[2] - f[0];
	h = f[3] - f[1];
	user32_set_mouse_box(f[0] + x0 * w, f[1] + y0 * h, f[0] + x1 * w,
			     f[1] + y1 * h);
}

void panel_input(struct panel_input *in)
{
	struct user32_box_input u;
	float f[4], w, h;

	user32_box_input(&u);
	panel_ui_frame(f);
	w = f[2] - f[0];
	h = f[3] - f[1];
	in->zoom = u.zoom;
	in->dx = u.dx / w;
	in->dy = u.dy / h;
	in->grow = u.grow;
	in->mx = u.mx / w;
	in->my = u.my / h;
	in->placed = u.placed;
}

static int closer(int scancode, int mods)
{
	if (scancode != (int)g_close_key ||
	    (mods &
	     (SDL_KMOD_CTRL | SDL_KMOD_ALT | SDL_KMOD_GUI | SDL_KMOD_SHIFT)))
		return 0;
	return g_close_open && g_close_open();
}

static void undo(void *open, void *unused)
{
	(void)unused;
	if ((void *)g_close_open != open)
		return;
	g_close_open = NULL;
	user32_box_closer = NULL;
}

void panel_close_key(const char *key, int (*open)(void))
{
	g_close_key = SDL_GetScancodeFromName(key);
	g_close_open = open;
	user32_box_closer = g_close_key != SDL_SCANCODE_UNKNOWN ? closer : NULL;
	undo_add(undo, (void *)open, NULL);
}
