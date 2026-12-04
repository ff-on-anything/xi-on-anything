/*
 * The cross hotbar: four layers of eight actions, used by holding ZL or
 * ZR (a layer each), or by tapping one and holding it again (two more),
 * then pressing a D-pad or face button. This file keeps the slots, the
 * named presets of them, the macros and their file, and parses macro
 * lines. zone_main.c draws the bar, binds slots from its menus and does
 * the actions.
 */
#ifndef HOTBAR_H
#define HOTBAR_H

#include <stdint.h>

#define HB_LAYERS 4 /* ZL, ZR, ZL tapped twice, ZR tapped twice */
/* D-pad up, right, down, left, then X, A, B, Y: each diamond clockwise */
#define HB_SLOTS 8
#define HB_PRESETS 16
#define HB_MACROS 40
#define HB_LINES 6
#define HB_LINE 64
#define HB_NAME 16

enum hb_kind {
	HB_EMPTY,
	HB_MAGIC, /* a spell's number */
	HB_ABILITY, /* a job ability's number */
	HB_PET, /* a pet command's, as the Abilities list numbers it */
	HB_SKILL, /* a weapon skill's */
	HB_ITEM, /* an item's number: the first of them in the inventory */
	HB_MACRO, /* a macro's place in the list */
	HB_KINDS
};

struct hb_slot {
	uint8_t kind;
	uint16_t id;
};

struct hb_preset {
	char name[HB_NAME];
	uint8_t job; /* loaded when this job comes in; 0 for none */
	struct hb_slot slot[HB_LAYERS][HB_SLOTS];
};

struct hb_macro {
	char name[HB_NAME];
	char line[HB_LINES][HB_LINE];
};

struct hotbar {
	struct hb_preset preset[HB_PRESETS];
	int npresets, current;
	struct hb_macro macro[HB_MACROS];
	int nmacros;
};

/* Reads path; with no file, one empty preset. */
void hb_load(struct hotbar *h, const char *path);
int hb_save(const struct hotbar *h, const char *path);

struct hb_slot *hb_slot(struct hotbar *h, int layer, int slot);

/* A copy of the current preset, made current. -1 when there is no room. */
int hb_preset_copy(struct hotbar *h, const char *name);
/* The preset at k removed, unless it is the only one. */
void hb_preset_delete(struct hotbar *h, int k);
/* An empty macro at the end, or -1. */
int hb_macro_new(struct hotbar *h, const char *name);
/* The macro at k removed, and every slot that held it emptied or moved. */
void hb_macro_delete(struct hotbar *h, int k);

/*
 * The layer held (0 to HB_LAYERS - 1), or -1, from the buttons held and
 * pressed this frame and the time in milliseconds. A trigger pressed
 * within HB_TWICE_MS of letting it go is the doubled layer.
 */
#define HB_TWICE_MS 250
int hb_layer(uint32_t held, uint32_t down, uint64_t now);
/* The slot of a D-pad or face button pressed, or -1. */
int hb_button_slot(uint32_t down);
/* The slot's button and the layer's name, for the screen */
const char *hb_button_name(int slot);
const char *hb_layer_name(int layer);

/* A macro line, parsed. */
enum hb_verb {
	HB_NONE, /* an empty line */
	HB_CAST, /* /ma "Name" <t> */
	HB_JA, /* /ja: job abilities */
	HB_PETV, /* /pet: pet commands */
	HB_WS, /* /ws */
	HB_USE, /* /item */
	HB_ATTACK, /* /attack: on, or off while fighting */
	HB_TARGET, /* /target <t> */
	HB_WAIT, /* /wait seconds */
	HB_ECHO, /* /echo text: to our log alone */
	HB_SAY, /* chat: kind as xi_zone_say's, 3 a tell to tell_to */
	HB_BAD
};

struct hb_cmd {
	int verb;
	int chat;
	char what[HB_LINE]; /* the action's name, the chat's text */
	char target[16]; /* "t", "me", "bt", "p1"...; "" for none */
	char tell_to[HB_NAME];
	uint32_t ms; /* to wait: /wait's, or a line's trailing <wait N> */
};

void hb_parse(const char *line, struct hb_cmd *c);

#endif
