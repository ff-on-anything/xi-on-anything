/*
 * The menu list (menulist.cpp): the one layout every sub-menu of the main
 * menu mod uses.
 *
 *  - A header: Back, the crumb ("Menu / Config"), Close.
 *  - On the left, the level above, with the current entry lit.
 *  - On the right, rows of 54 pt: the label, the game's help line under it,
 *    and a row end. Heads are shorter rows that name the rows under them.
 *
 * Both columns scroll by drag. The owner keeps a MenuList, fills a
 * MenuListView each frame, draws it inside its sheet, and hands it the
 * pointers that land on the sheet. Taps come back from menu_list_pointer.
 */
#ifndef MOD_MENULIST_H
#define MOD_MENULIST_H

#include "imgui.h"

/*
 * A row end and the parts a tap on it reports (MenuList.part): -1 for the
 * rest of the row.
 */
enum MenuRowEnd {
	MENU_END_NAV, /* a chevron: opens a screen */
	MENU_END_MOD, /* "Opens mod": one of our mods opens */
	MENU_END_SWITCH, /* on or off: value */
	MENU_END_SEGMENTS, /* one of segs: value. Part: the segment */
	MENU_END_HEAD, /* a heading: tag on the right, segs over CELLS rows */
	MENU_END_RANGE, /* - bar +: value in lo..hi. Parts: 0 less, 1 more */
	MENU_END_TAG, /* tag in words; value 1 adds a chevron */
	MENU_END_COLOR, /* a swatch of ink */
	MENU_END_CELLS, /* nsegs cells, bit k of value lit. Part: the cell */
	/* R, G, B of value (0xRRGGBB) and OK. Parts: 0-2 less, 3-5 more, 6 */
	MENU_END_RGB,
};

struct MenuRow {
	const char *label, *help;
	int end; /* enum MenuRowEnd */
	bool grey; /* drawn dim, and taps on it do nothing */
	int value;
	const char *const *segs;
	int nsegs;
	int lo = 0, hi = 0;
	const char *tag =
		nullptr; /* RANGE: the value in words, if not a number */
	ImU32 ink = 0; /* COLOR's swatch and label, TAG's words; 0: the usual */
	unsigned sound = 0; /* bits of segs drawn with a note: a sound plays */
	unsigned grey_segs = 0; /* bits of segs drawn dim that take no taps */
};

struct MenuListView {
	const char *crumb, *title;
	const char *side_title; /* the name of the level above */
	const char *const *side;
	int nside, side_lit;
	const MenuRow *rows;
	int nrows;
	const char *note = nullptr; /* a line over the rows */
	const char *count = nullptr; /* by the title, in place of "N rows" */
};

enum MenuTap {
	MENU_TAP_NONE,
	MENU_TAP_BACK,
	MENU_TAP_CLOSE,
	MENU_TAP_SIDE, /* *index: the entry on the left */
	MENU_TAP_ROW, /* *index: the row */
};

struct MenuSpot {
	int kind; /* enum MenuTap */
	int i, part;
	ImVec2 a, b;
};

/* The list's own state: scroll, the held pointer, the last layout. */
struct MenuList {
	float scroll[2] = {}; /* the left column, the rows */
	float scroll_max[2] = {};
	ImVec2 area_a[2], area_b[2];
	int held = -1, area = -1;
	bool dragging = false;
	float y0 = 0, scroll0 = 0;
	MenuSpot press = {};
	MenuSpot spots[160] = {};
	int nspots = 0;
	float pt = 1;
	int part = -1; /* the part of the row the last tap was on */
};

/* Draws v in the rectangle a-b. pt: the addons' pixels per point. */
void menu_list_draw(MenuList *l, ImDrawList *dl, ImVec2 a, ImVec2 b, float pt,
		    const MenuListView *v);
/*
 * A pointer on the list, in the addons' pixels. Returns the tap it made,
 * if any, on the up that ends it.
 */
int menu_list_pointer(MenuList *l, int id, int phase, float x, float y,
		      int *index);
/* Back to the top, and lets go of any pointer: for a new level. */
void menu_list_reset(MenuList *l);
/* The rows column only, for a new level picked on the left. */
void menu_list_rows_top(MenuList *l);

#endif
