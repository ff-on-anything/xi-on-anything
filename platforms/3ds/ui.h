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
enum { UI_BOTTOM, UI_TOP, UI_MAP };
/* a colour as 0xRRGGBBAA */
#define UI_WHITE 0xFFFFFFFFu
#define UI_GREY 0x9090A0FFu
#define UI_GOLD 0xFFD870FFu

/*
 * Reads ui.pak, to draw with the zone's shader and its uniforms. 1 when
 * it is there.
 */
int ui_open(const char *path, int u_proj, int u_view, int u_uv, int u_place);
/*
 * ui.pak again from path, for another data set: the images it drew are
 * read afresh, and ui_texture()'s are kept. 0 when path is no ui.pak.
 */
int ui_reopen(const char *path);
/*
 * Which picture the calls after it make: UI_BOTTOM at first. UI_MAP is
 * one the size of the bottom screen, drawn into a target of the
 * caller's (ui_render_map()).
 */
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
/*
 * A texture of the caller's, width by height texels, to draw as image
 * name (8 letters at most); NULL takes it away. The caller keeps it while
 * it is drawn.
 */
void ui_texture(const char *name, C3D_Tex *tex, u32 width, u32 height);
/* Image name's texture, read from ui.pak the first time; or NULL. */
C3D_Tex *ui_image_texture(const char *name);
/* 1 when ui.pak or ui_texture() has image name */
int ui_has_image(const char *name);
/*
 * Lets ui.pak's image name go from memory until it is drawn again: for
 * art drawn once, as the title screen's
 */
void ui_image_free(const char *name);
/* Image name's texels u0, v0 to u1, v1 at x0, y0 to x1, y1. */
void ui_image(float x0, float y0, float x1, float y1, const char *name,
	      float u0, float v0, float u1, float v1);
/* The same, its texels times rgba. */
void ui_image_tint(float x0, float y0, float x1, float y1, const char *name,
		   float u0, float v0, float u1, float v1, u32 rgba);
/* Text in the game's font, its top at y. Its width. */
float ui_print(float x, float y, const char *s, u32 rgba);
float ui_print_width(const char *s);
float ui_char_width(char c);
/*
 * Text in the game's small letters (font/font, 13 pixels a line), for the
 * HUD and the party: what it adds to x. Letters it lacks are a gap.
 */
float ui_print_small(float x, float y, const char *s, u32 rgba);
float ui_small_width(const char *s);
/*
 * The small letters scale times their size, track pixels further apart
 * (the names over heads): what it adds to x.
 */
float ui_print_spaced(float x, float y, const char *s, float scale, float track,
		      u32 rgba);
float ui_spaced_width(const char *s, float scale, float track);
/* The pointing hand, its tip at x, in the middle of a row y to y + h. */
void ui_hand(float x, float y, float h);
/* The picture on the bottom screen, or the text console back. */
void ui_show(int on);
int ui_shown(void);
/* In a frame: the bottom picture, when it changed since it was drawn. */
void ui_render(void);
/* In a frame: the map picture into target, which it clears first. */
void ui_render_map(C3D_RenderTarget *target);
/* In a frame: the top picture over what top holds, every frame. */
void ui_render_top(C3D_RenderTarget *top);
