/* The zone viewer's animated characters (anim.c), posed every frame. */
#pragma once

#include <3ds.h>
#include <citro3d.h>

/* The pack from the RomFS; 0 when there is none. */
int anim_load(void);
/*
 * Moves the motions on by dt seconds and poses the characters in view.
 * It uses no GPU, so it can run before the frame begins.
 */
void anim_pose(const C3D_Mtx *proj, const C3D_Mtx *view, float dt);
/*
 * Draws the characters anim_pose posed, with the character shader's
 * program and attributes. The caller binds its own again after.
 */
void anim_draw(const C3D_Mtx *proj, const C3D_Mtx *view, u32 *draws, u32 *tris);
/* Moves the characters together so their middle is at x and z. */
void anim_place(const float *at);
/* whether characters past 10 and 20 units draw their far versions */
extern int anim_far_on;
