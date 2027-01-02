/*
 * The touch UI's look (look.cpp): the game's own windows, buttons, gauges
 * and lettering, drawn at any size. Every mod in this folder draws with
 * these, so the on-screen controls and the sheets match.
 *
 * Boxes go from a (top left) to b (bottom right), in the addons' pixels.
 */
#ifndef MOD_LOOK_H
#define MOD_LOOK_H

#include "imgui.h"

enum : ImU32 {
	MOD_TEXT = IM_COL32(255, 255, 255, 255),
	MOD_TEXT_DIM = IM_COL32(210, 208, 220, 255), /* second in line */
	MOD_TEXT_OFF = IM_COL32(166, 166, 254, 255), /* cannot be picked */
	MOD_TEXT_LIT = IM_COL32(255, 200, 150, 255), /* the picked row */
	MOD_TEXT_GOLD = IM_COL32(255, 194, 98, 255), /* on copper */
	MOD_TEXT_GOOD = IM_COL32(192, 254, 192, 255),
	MOD_TEXT_BAD = IM_COL32(254, 128, 128, 255),
	MOD_RULE = IM_COL32(180, 176, 240, 90), /* thin lines in a window */
	MOD_RED = IM_COL32(224, 60, 48, 255),
	MOD_SCRIM = IM_COL32(6, 6, 20, 130), /* over the game, under a card */
};

enum ModFont {
	MOD_FONT_READ, /* text to read: Inter Bold */
	MOD_FONT_LABEL, /* names and numbers */
	MOD_FONT_BUTTON,
	MOD_FONT_TITLE, /* window titles */
	MOD_FONT_ICON, /* Font Awesome's solid icons */
	MOD_FONT_COUNT,
};
ImFont *mod_font(int font);

/* Pixels per point, for this frame. */
float mod_unit(void);
/* A screen too small for the tablet sizes. */
bool mod_phone(void);

/* Text with the game's dark rim. end, wrap and clip as AddText has them. */
void mod_put(ImDrawList *dl, ImFont *f, float size, ImVec2 at, ImU32 col,
	     const char *t, const char *end = nullptr, float wrap = 0,
	     const ImVec4 *clip = nullptr);
/* A name or number, letter-spaced as the party list has it. */
void mod_label(ImDrawList *dl, float size, ImVec2 at, ImU32 col, const char *t,
	       float room = 0);
float mod_label_w(float size, const char *t);

enum {
	MOD_WIN_DENSE = 1, /* for reading: hides more of the game */
	MOD_WIN_TITLE_END = 2, /* the title by the right end of the line */
};
/*
 * A window: the player's window type between a bright line at the top and
 * a softer one at the foot. The title breaks the top line, and sits half
 * above a.
 */
void mod_window(ImDrawList *dl, ImVec2 a, ImVec2 b, const char *title = nullptr,
		int flags = 0);

enum {
	MOD_KEY_DOWN = 1, /* under a finger */
	MOD_KEY_ON = 2, /* chosen, or open */
	MOD_KEY_OFF = 4,
	MOD_KEY_NAME = 8, /* a name the player gave: upright */
	MOD_KEY_SET = 16, /* a red line under it: the current setting */
};
/*
 * The game's button, in the middle of a taller box that takes the taps.
 * size: the letters, in pixels; 0 for the usual.
 */
void mod_key(ImDrawList *dl, ImVec2 a, ImVec2 b, const char *t, int flags,
	     float size = 0);
/* The button without words. Returns the colour its words take. */
ImU32 mod_key_ground(ImDrawList *dl, ImVec2 a, ImVec2 b, int flags);
/* The width a key wants for its words. */
float mod_key_w(const char *t);
float mod_key_h(void);

/* A glass tile, as a macro has. Flags as for a key. */
void mod_tile(ImDrawList *dl, ImVec2 a, ImVec2 b, int flags);
/* The colour words take on a key or a tile with these flags. */
ImU32 mod_key_ink(int flags);

/* Behind the picked row, or the one under a finger. */
void mod_row(ImDrawList *dl, ImVec2 a, ImVec2 b);
/* Behind a heading. */
void mod_head(ImDrawList *dl, ImVec2 a, ImVec2 b);
/* A thin line that fades at its ends, across or down. */
void mod_rule(ImDrawList *dl, ImVec2 a, ImVec2 b);
/* A sunken box: a field to type in, or a strip of text. */
void mod_field(ImDrawList *dl, ImVec2 a, ImVec2 b);

enum ModGauge { MOD_GAUGE_HP, MOD_GAUGE_MP, MOD_GAUGE_TP, MOD_GAUGE_PLAIN };
/* A bar with brass ends, full of 0 to 1. */
void mod_gauge(ImDrawList *dl, ImVec2 a, ImVec2 b, float full, int kind);
/* A number's colour by what is left: 0 to 100. */
ImU32 mod_hp_ink(int percent);

/* The menus' pointer, its tip at tip. */
void mod_arrow(ImDrawList *dl, ImVec2 tip);

#endif
