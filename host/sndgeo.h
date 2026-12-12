/*
 * Zone geometry for sound: is a wall between two points, and how big is
 * the space around one. It tests the zone's collision the way the game
 * keeps its camera out of walls, so it runs on the game's thread only.
 * Positions are the game's world coordinates, the space YmSepRes::Calc3D
 * receives. One unit is about a metre. docs/sound.md maps the game side.
 */
#pragma once

/* The test can run now: in a zone, its collision loaded, on the game thread. */
int sndgeo_ready(void);

/*
 * 1 when the segment hits the zone's collision, 0 when it is clear, -1 when
 * that is unknown. Hits within half a unit of either end do not count, so a
 * sound on the ground or a camera against a wall is not blocked by it.
 * About 1 us for 20 units in a town, 4 us in a dense dungeon.
 */
int sndgeo_blocked(const float from[3], const float to[3]);

/* The space around a point. */
struct sndgeo_room {
	float size; /* mean free distance over the rays, 0 to 40 units */
	float hit; /* the share of rays that hit something, 0 to 1 */
};

/*
 * Casts 16 rays out to 40 units from `at`: 12 in a level ring, 4 upward.
 * Returns the mean free distance (room.size), or -1 when unknown. `out`
 * may be NULL. The zone's collision has walls and floors but no ceilings,
 * so `hit` tells walls close around from open ground, not roofed from sky.
 */
float sndgeo_room(const float at[3], struct sndgeo_room *out);

/* Once a frame (host64.c), on the game's thread: FFXI_SNDGEO_TEST's log. */
void sndgeo_frame(void);
