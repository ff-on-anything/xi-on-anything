/*
 * The native mods' settings windows (modwin.cpp): one per mod that is on and
 * has config rows (svc/mods.h), drawn like the game's own Config pages.
 */
#ifndef XI_MODWIN_H
#define XI_MODWIN_H

#include <stdint.h>

#include "imgui.h"

/* Draws the open ones, inside the overlay's ImGui frame. */
extern "C" void modwin_draw(void);

/* One of the game's pictures as an overlay texture; id 0 if unread. */
struct ModwinArt {
	char name[16];
	uint32_t id;
	int w, h;
	int type; /* the player's window type, 0 to 7 */
};
/* The fill of the player's window type. It tiles. */
const ModwinArt *modwin_wallpaper(void);
/* The menus' gauge, with its brass ends. */
const ModwinArt *modwin_gauge(void);

/* What dl draws next blends so, as D3DBLEND values (gui.cpp). */
extern "C" void xi_gui_blend(struct ImDrawList *dl, int src, int dst);
/* The list a mod's draw step (svc/draw.h) draws on. NULL outside one. */
extern "C" struct ImDrawList *xi_gui_step_list(void);

#endif
