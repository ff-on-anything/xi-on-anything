/*
 * Menus of our own on the bottom screen and windows over the world on
 * the top (ui.c), drawn with the game's art from tools/ui3ds.py's
 * ui.pak: its font, a window theme's frame and background, and the
 * pointing hand. Each screen has a picture, made of these calls after
 * ui_screen() and ui_clear(), and drawn by the next frame's ui_render()
 * or ui_render_top().
 */
#pragma once

#include <3ds.h>
#include <citro3d.h>

#define UI_W 320
#define UI_TOP_W 400
#define UI_H 240
enum { UI_BOTTOM, UI_TOP };
/* a colour as 0xRRGGBBAA */
#define UI_WHITE 0xFFFFFFFFu
#define UI_GREY 0x9090A0FFu
#define UI_GOLD 0xFFD870FFu

/*
 * Reads ui.pak, to draw with the zone's shader and its uniforms. 1 when
 * it is there.
 */
int ui_open(const char *path, int u_proj, int u_view, int u_uv);
/* Which screen's picture the calls after it make: UI_BOTTOM at first. */
void ui_screen(int screen);
/* Starts that screen's next picture. */
void ui_clear(void);
/*
 * The window theme's window at x, y, w by h pixels, its frame's pieces
 * scale pixels a texel: lit is the background the game gives the window
 * in front
 */
void ui_frame(float x, float y, float w, float h, float scale, int lit);
void ui_fill(float x0, float y0, float x1, float y1, u32 rgba);
/* Text in the game's font, its top at y. Its width. */
float ui_print(float x, float y, const char *s, u32 rgba);
float ui_print_width(const char *s);
float ui_char_width(char c);
/* The pointing hand, its tip at x, in the middle of a row y to y + h. */
void ui_hand(float x, float y, float h);
/* The picture on the bottom screen, or the text console back. */
void ui_show(int on);
int ui_shown(void);
/* In a frame: the bottom picture, when it changed since it was drawn. */
void ui_render(void);
/* In a frame: the top picture over what top holds, every frame. */
void ui_render_top(C3D_RenderTarget *top);
