/*
 * Panels: part of the game's interface shown in a box over the world, not
 * across the whole screen (the mapbox mod puts the map in one). The game
 * still draws it. Its draws are clipped to the box, and the mouse over the
 * box goes to the mod, not the game.
 *
 * Boxes are in the interface's units, as panel_ui_size gives them.
 */
#ifndef XI_SVC_PANEL_H
#define XI_SVC_PANEL_H

#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

/* The size of the target the interface draws to. */
void panel_ui_size(float *w, float *h);
/*
 * Where that target's interface is on the screen: x0, y0, x1, y1 as parts
 * of it. Less than all of it with a set interface shape, or on a phone with
 * a camera cutout.
 */
void panel_ui_frame(float f[4]);

/* Clips the interface's draws to the box, until panel_unclip. */
void panel_clip(float x0, float y0, float x1, float y1);
void panel_unclip(void);

/*
 * Takes the mouse over the box from the game. Set at each of the panel's
 * draws: the box lets go a quarter second after the last.
 */
void panel_mouse_box(float x0, float y0, float x1, float y1);

/*
 * What the mouse did over the box since the last call, in fractions of the
 * interface: the wheel's zoom (1 for none) and a left drag. With Shift held,
 * the box's growth (1 for none) and a drag of the box, placed once let go.
 */
struct panel_input {
	float zoom, dx, dy;
	float grow, mx, my;
	int placed;
};
void panel_input(struct panel_input *in);

/*
 * key (a name such as "M"), pressed with no modifier while the box is held
 * and open() says yes, closes the panel: the game gets Escape for it.
 */
void panel_close_key(const char *key, int (*open)(void));

#ifdef __cplusplus
}
#endif

#endif
