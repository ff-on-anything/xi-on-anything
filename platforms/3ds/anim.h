/* The zone viewer's animated character (anim.c), posed every frame. */
#pragma once

#include <3ds.h>
#include <citro3d.h>

/* The pack from the RomFS; 0 when there is none. */
int anim_load(void);
/*
 * Moves the motion on by dt seconds and draws the character, with the
 * character shader's program and attributes. The caller binds its own
 * again after.
 */
void anim_draw(const C3D_Mtx *proj, const C3D_Mtx *view, float dt, u32 *draws,
	       u32 *tris);
/* Moves the character to stand at x and z, on the ground it stood on. */
void anim_place(const float *at);
