/* The zone viewer's animated characters (anim.c), posed every frame. */
#pragma once

#include <3ds.h>
#include <citro3d.h>

/* The pack from the RomFS; 0 when there is none. */
int anim_load(void);
/*
 * Moves the motions on by dt seconds and draws the characters in view,
 * with the character shader's program and attributes. The caller binds
 * its own again after.
 */
void anim_draw(const C3D_Mtx *proj, const C3D_Mtx *view, float dt, u32 *draws,
	       u32 *tris);
/* Moves the characters together so their middle is at x and z. */
void anim_place(const float *at);
