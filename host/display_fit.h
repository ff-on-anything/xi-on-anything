/*
 * Sizes the game for its screen on iOS and Android
 * (docs/platforms/ios-dev.md). The world fills the whole screen, within a
 * pixel budget. The interface stays between the camera cutout's insets. It
 * uses about ui_points points per pixel, between 640x480 and 1200 lines
 * (the web port's rule, platforms/web/hud.js).
 */
#pragma once

typedef struct DisplayIn {
	int win_w, win_h; /* the window, in points */
	float density; /* pixels per point */
	int inset; /* points the interface keeps clear at each side */
	float ui_points; /* points per interface pixel the player wants */
	double max_pixels; /* the back buffer's budget */
	float ui_scale; /* buffer pixels per UI pixel; 0 for the fit */
	int px_w, px_h; /* the window, in pixels */
} DisplayIn;

typedef struct DisplayOut {
	int w, h; /* the back buffer */
	int menu_w, menu_h; /* the interface */
	float ui_aspect; /* the interface's shape; 0 when it fills the screen */
} DisplayOut;

/* The sizes for a screen (no SDL: tests/host/display_fit_test.c). */
void display_policy(const DisplayIn *in, DisplayOut *out);

/*
 * Takes the sign-in window and writes the game's first size to the
 * registry before the game reads it: 0001/0002 the back buffer, 0037/0038
 * the interface. Uses the UI Scale saved in data_dir's modern.cfg, if the
 * player picked one.
 */
void display_fit_start(void *sdl_window, const char *data_dir);
/*
 * Called each frame from host64's present hook. When the window size or
 * safe area changes, it resizes the game (modern_window_size), presents
 * it over the whole window and maps the pointer to match.
 */
void display_fit_frame(void);
/*
 * Sets the player's UI Scale (Config > Display). It overrides the fit's
 * interface size. 0 uses the fit. display_fit_start reads the saved value
 * from modern.cfg.
 */
void display_fit_scale(float scale);
