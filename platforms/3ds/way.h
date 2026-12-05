/*
 * The Wayfinder (way.c): where a quest or mission step leads, and the
 * way there from where we stand, on foot through zone lines or by the
 * home point crystals and survival guides we have been to and can pay
 * for. tools/wayfinder3ds.py writes its data, way.bin.
 */
#pragma once

#include <3ds.h>
#include <stdio.h>

enum { WAY_OFF, WAY_FASTEST, WAY_CHEAPEST, WAY_MODES };
/* what a step leads to: an NPC, a map square, or only a zone */
enum { WAY_NPC = 1, WAY_SQUARE, WAY_ZONE };
/* how a leg goes */
enum { WAY_WALK, WAY_LINE, WAY_HOME_POINT, WAY_GUIDE };

struct way_target {
	u16 zone;
	u8 found;
	float x, z;
	const char *name;
};

struct way_leg {
	u8 how;
	/* where it starts and ends, each in its zone */
	u16 zone, to_zone;
	float x, z, to_x, to_z;
	/* the home point or guide it goes to (homepoint.h's), else -1 */
	int to;
	u32 gil;
};

int way_load(const char *path);
int way_mode(void);
void way_set_mode(int mode);
const char *way_mode_name(int mode);
void way_save(FILE *f);
/* One line of the settings file: 1 if it was the Wayfinder's */
int way_load_setting(const char *name, int value);

/*
 * The home points (four words of bits, as the crystal's event gives
 * them) and the guides (as the guide's event) we have been to, kept for
 * each character: way_known_load reads a character's once
 */
void way_known_load(u32 character);
void way_known_home_points(const s32 words[4]);
void way_known_guides(const s32 words[4]);

/* the place step text of entry (kind, area, id) leads to: 1 if known */
int way_target(int kind, int area, int entry, const char *text,
	       struct way_target *t);

/*
 * The way from (zone, x, z) to t with gil to spend, by way_mode():
 * how many legs, the first the one to take now; 0 when there is none
 * or the Wayfinder is off. The last leg ends at the target.
 */
int way_route(u16 zone, float x, float z, const struct way_target *t, u32 gil,
	      struct way_leg *legs, int most);
