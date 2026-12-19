/*
 * The Wayfinder (way.c): where a quest or mission step leads, and the
 * way there from where we stand, on foot through zone lines, by the home
 * point crystals, survival guides and Adoulin's waypoints we have been
 * to, by the airships and ferries our key items let us on, as far as
 * our gil and kinetic units go, by the Teleports we can cast, and on a
 * chocobo rented at a stable or our own mount where chocobos may go.
 * tools/wayfinder3ds.py writes its data, way.bin.
 */
#pragma once

#include <3ds.h>
#include <stdio.h>

enum { WAY_OFF, WAY_FASTEST, WAY_CHEAPEST, WAY_MODES };
/* what a step leads to: an NPC, a map square, or only a zone */
enum { WAY_NPC = 1, WAY_SQUARE, WAY_ZONE };
/* how a leg goes */
enum {
	WAY_WALK,
	WAY_LINE,
	WAY_HOME_POINT,
	WAY_GUIDE,
	WAY_RIDE,
	WAY_WAYPOINT,
	WAY_SPELL,
	WAY_RENT, /* a chocobo from a stable's renter */
	WAY_MOUNT /* our own mount called */
};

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
	/*
	 * the home point or guide it goes to (homepoint.h's); a ride's key
	 * item, 0xFFFF for none (a ferry); a Teleport's spell; else -1
	 */
	int to;
	u32 gil;
	u8 riding; /* on a chocobo or mount */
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
/* a zone's waypoints' events: 5000 for its first (waypoint.lua) */
#define WAYPOINT_EVENT 5000
#define WAYPOINTS 9
/*
 * The waypoints (five words of bits: the waypoint event's numbers 1 and
 * 3 to 6) and the kinetic units we have (its number 0's high half)
 */
void way_known_waypoints(const s32 words[5], u32 kinetic);

/* Says which key items we hold, for the airships' passes */
void way_key_items(int (*has_key_item)(u16 id));
/* Says which spells we can cast: learnt, our job's, and MP enough */
void way_spells(int (*may_cast)(u16 spell));
/*
 * Our main job's level, which a stable and a mount ask for, and 1 when
 * we ride now
 */
void way_rider(int level, int riding);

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

/*
 * The search's places (places.bin, tools/wayfinder3ds.py): every named
 * NPC, home point, guide, waypoint, dock, stable and zone
 */
enum {
	PLACE_NPC = 1,
	PLACE_HOME_POINT,
	PLACE_GUIDE,
	PLACE_WAYPOINT,
	PLACE_DOCK,
	PLACE_STABLE,
	PLACE_ZONE,
	PLACE_KINDS
};
/* what an NPC does, from its script and name */
enum { TAG_SHOP = 1, TAG_GUILD = 2, TAG_MOOGLE = 4, TAG_AUCTION = 8 };

struct way_place {
	u8 kind, tags;
	u16 zone;
	float x, z;
	const char *name;
};

int way_places_load(const char *path);
/*
 * The places whose names hold query (case, spaces and marks aside), of
 * kind (0 any) and with any of tags (0 any): up to most rows, best
 * first; how many. Names starting with it come first, then those
 * nearest from (zone, x, z) by zone lines, then in our zone the nearest.
 */
int way_search(const char *query, int kind, int tags, u16 zone, float x,
	       float z, int *rows, int most);
/* row's place; 0 when there is none */
int way_place(int row, struct way_place *p);
/* the Wayfinder's target for row: its place, or a zone's whole */
void way_place_target(int row, struct way_target *t);

/*
 * The place a search picked (a row, -1 for none), and whether the
 * Wayfinder goes there rather than to the pinned step. Picking one goes
 * there; way_toggle_found() switches between it and the step.
 */
int way_found(void);
int way_to_found(void);
void way_set_found(int row);
void way_toggle_found(void);
