/* USER32 and WINMM on SDL3 (user32.c). */
#pragma once

#include <stdbool.h>
#include <stdint.h>

void user32_init(void);
/* An SDL_Window already open (host64's sign-in screen, the graphics back end already on it) for
 * the game's first top-level window to take over instead of opening one: one window, start to end. */
void user32_adopt_window(void *sdl_window);
/*
 * FFXI_HIDDEN=1 (tools/zonedump3ds.py): no window is ever shown, though
 * the game is told its own is shown and has the focus. The sign-in
 * screen's window is made hidden too.
 */
#ifdef XI_DUMP_TOOLS
int user32_hidden(void);
#else
#define user32_hidden() 0
#endif
/* A full-screen device (D3D8 Windowed = FALSE) on hwnd: its window covers the display, in the
 * desktop's own mode. */
void user32_set_fullscreen(uint32_t hwnd, int on);
/* The part of the SDL window, in its units, the game's client is presented into (iOS: the screen's
 * safe area, host/display_fit.c): the pointer is mapped from it to the client's pixels, and the
 * client may be any size. w 0 (the default): the client is the window, unit for unit. */
void user32_set_view(float x, float y, float w, float h);
/* A point in the window's units -> the focused client's pixels, when a view is set: 1; else 0, the
 * point unchanged. */
int user32_view_point(float *x, float *y);
/* 0 while another app has the keyboard focus */
int user32_focused(void);
/*
 * For an interface that draws its own pointer (host/svc/claims.h): while on,
 * the system pointer hides over the game while it has the focus.
 */
void user32_hide_cursor(int on);
/*
 * Set by the host when another program shows the game (host/wall). While on()
 * says so, no window is shown, the pointer and the keys are the other
 * program's, and pump() pushes its events before SDL's queue is read. All of
 * it runs on the window's thread. window is an SDL_Window.
 */
struct user32_remote {
	int (*on)(void);
	void (*pump)(void *window);
	/* The pointer in the window's units. Returns SDL's button mask. */
	uint32_t (*mouse)(void *window, float *x, float *y);
	const bool *(*keys)(int *n); /* by SDL scancode */
	void (*cursor)(int shown); /* the system pointer */
	void (*warp)(void *window, float x, float y);
};
extern const struct user32_remote *user32_remote;
/* SDL_GetMouseState and the two like it, or the remote's. */
uint32_t user32_mouse(float *x, float *y);
void user32_global_mouse(float *x, float *y);
const bool *user32_keys(int *n);
/* The SDL_Window behind a guest HWND (for the graphics layer), or NULL. */
void *user32_sdl_window(uint32_t hwnd);
/* A window's client size (unchanged if hwnd is not ours); the desktop's mode. */
void user32_client_size(uint32_t hwnd, uint32_t *w, uint32_t *h);
void user32_desktop_mode(uint32_t *w, uint32_t *h, uint32_t *hz);
/* --ui-aspect: the game's screen-space draws (its interface) keep width / height = aspect, centered
 * in a wider window (full height) or a taller one (full width), and the mouse is mapped to match. 0
 * (the default) is off. */
void user32_set_ui_aspect(float aspect);
/* PostMessage from the host: msg to hwnd's window procedure, on its thread, from its queue. */
void user32_post(uint32_t hwnd, uint32_t msg, uint32_t wparam, uint32_t lparam);
/* The game's window in one of its modes (registry 0034: 0 full screen, 1 a window, 2 borderless, 3
 * borderless over the desktop) at w x h, while it runs */
void user32_set_window(uint32_t hwnd, int mode, int w, int h);
float user32_ui_aspect(void);
/* Command as Ctrl (Apple keyboards): the GUI keys reach the game as the Ctrl keys on their side, in
 * DirectInput and in the window's messages; on macOS the menu bar's Command shortcuts other than
 * Quit are off meanwhile. The overlay still sees Command. 0 (the default) is off. */
void user32_set_cmd_as_ctrl(int on);
int user32_cmd_as_ctrl(void);
/* The fraction of hwnd's width the interface keeps: 1 when off, or the window is not wider. */
float user32_ui_squeeze(uint32_t hwnd);
/* The fraction of hwnd's height the interface keeps: 1 when off, or the window is not taller. */
float user32_ui_squeeze_y(uint32_t hwnd);
/* Set by the graphics layer: whether the interface covers this point of the window (0..1 across
 * and down), as drawn last frame. The mouse is unsqueezed only there. */
extern int (*user32_ui_hit)(float fx, float fy);
/* Set by the addon host: sees every SDL event (an SDL_Event*) first, with the size of the window it
 * is for (points); returns 1 to keep a press, a wheel turn or typed text from the game (DirectInput
 * and the window messages alike). Releases and motion always reach the game. */
extern int (*user32_event_hook)(const void *sdl_event, int window_w,
				int window_h);
/* Called on the window's thread each time it pumps (dsound.c's report) */
extern void (*user32_pump_hook)(void);
/*
 * Set by the addon host: 1 while the pointer is over one of the overlay's
 * windows, or the overlay holds it. The overlay draws over the game's own
 * cursor, so the system pointer shows there even when the game hides it.
 * Asked on the window's thread each time it pumps.
 */
extern int (*user32_overlay_pointer)(void);
/* Set by host64: the app is going to the background (SDL_EVENT_WILL_ENTER_BACKGROUND: Android, iOS),
 * called from the pump on the game's thread before SDL pauses it, where Android may then end the app
 * without a logout: the game's own save of the character's files. */
extern void (*user32_background_hook)(void);
/* Set by Config > Modern: a key (SDL scancode) before anyone else sees it; 1 keeps it from the overlay,
 * DirectInput and the game (Escape cancelling Gamepad's stick recording, not closing the page). */
extern int (*user32_key_filter)(int scancode, int down);
/*
 * Set by Config > Modern: an SDL_Event* after the ImGui overlay, before addon
 * binds, DirectInput and window messages; 1 consumes it.
 */
extern int (*user32_game_event_hook)(const void *sdl_event);
/*
 * Set by host64 when the game is in Japanese: typed UTF-8 to the game's
 * Shift-JIS (res_sjis). With it the game sees an input method (IMM32), and
 * takes and draws Japanese text its own way.
 */
extern size_t (*user32_sjis_hook)(const char *utf8, char *out, size_t cap);
/*
 * Set along with it: the letters the player typed and has not confirmed
 * (xi_chat_unconfirmed). The game drops them when an input method's text
 * arrives, so they are given back in front of that text.
 */
extern size_t (*user32_unconfirmed_hook)(char *out, size_t cap);
#if !defined(FFXI_MOBILE) && !defined(FFXI_UWP) && !defined(FFXI_WII) && \
	!defined(__SWITCH__) && !defined(__EMSCRIPTEN__)
#define USER32_TEXT_INPUT /* a desktop, with a keyboard and SDL3 itself */
/*
 * Turns the window's text input on or off, if it is not already. Text being
 * composed, or typed but not yet taken by the game, is dropped.
 */
void user32_text_input(uint32_t hwnd, int on);
#endif
/* Set by the addon host: runs once when the player quits (the window closing), before the process
 * ends. */
extern void (*user32_quit_hook)(void);
/* Runs right before SDL_DestroyWindow tears down a native window. */
extern void (*user32_destroy_hook)(void *sdl_window);
/* Set by Config > Modern: hwnd's window (a window, not full screen; desktop Linux) has a size other
 * than the game gave it - the compositor refused it, or resized or tiled the window since - and the
 * game should draw at it. The game has been sent WM_SIZE; the window already has the size. Runs on
 * the window's thread, from its message pump. */
extern void (*user32_resize_hook)(uint32_t hwnd, int width, int height);
/*
 * Where the game was given the cursor, 0..1 of its window across and down. i =
 * 0 is the latest, up to USER32_MOUSE_GIVEN back. Returns 1 when given raw
 * (over the world), 0 when unsqueezed (over the interface), -1 when there is no
 * such point.
 */
#define USER32_MOUSE_GIVEN 8
int user32_mouse_given(int i, float *fx, float *fy);
/*
 * Panels (host/svc/panel.h): a box, 0..1 of the window across and down, set
 * at each of the panel's draws. Over it the mouse's wheel and left drags go
 * to the panel, not the game.
 */
void user32_set_mouse_box(float x0, float y0, float x1, float y1);
/*
 * What the mouse did over the box since the last call, in fractions of the
 * window: the wheel's zoom (1 for none) and a drag; with Shift held, the
 * box's growth (1 for none) and a drag of the box, *placed once let go.
 */
struct user32_box_input {
	float zoom, dx, dy;
	float grow, mx, my;
	int placed;
};
void user32_box_input(struct user32_box_input *in);
/*
 * 1 when a key (SDL scancode) pressed now closes the panel. The game gets
 * Escape for it.
 */
extern int (*user32_box_closer)(int scancode, int mods);
/*
 * Frame-paced SteamVR virtual keyboard injection (vr_openxr.c drains
 * /tmp/xifo-vr-kb.shm on the main thread). Each key press is held for one
 * frame so DirectInput polling sees it down, then released on the next step.
 */
void user32_vr_kb_push_char(uint32_t codepoint);
void user32_vr_kb_push_vkey(uint32_t vk, uint32_t flags);
void user32_vr_kb_step(void);
