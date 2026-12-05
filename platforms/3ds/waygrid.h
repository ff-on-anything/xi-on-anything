/*
 * The Wayfinder's paths on foot (waygrid.c): through the walkable
 * squares of a zone (tools/walkgrid3ds.py's walk/<zone>.wg), found by A*
 * on a thread of their own so that a frame never waits on one.
 */
#pragma once

#include <3ds.h>

#define WAYGRID_POINTS 128

/* Starts the thread; 0 when it would not start */
int waygrid_start(void);
void waygrid_stop(void);

/*
 * Asks for the path in zone from (x, z) to (to_x, to_z). It is answered
 * later; asking again before then replaces the question.
 */
void waygrid_ask(u16 zone, float x, float z, float to_x, float to_z);
/*
 * The last path found: how many points (x, z pairs into xz, at most
 * WAYGRID_POINTS), from near the start to the end it was asked for, and
 * that end in to; 0 with none (no grid for the zone, or no way through)
 */
int waygrid_path(float xz[][2], float to[2]);
