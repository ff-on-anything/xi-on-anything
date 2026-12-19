/* The zone viewer's characters (chars.c): a crowd skinned on the GPU. */
#pragma once

#include <3ds.h>
#include <citro3d.h>

/* The pack and the shader from the RomFS; 0 when there are none. */
int chars_load(void);
/*
 * Draws every character with its own shader program and attributes. The
 * caller binds its own again after.
 */
void chars_draw(const C3D_Mtx *proj, const C3D_Mtx *view, u32 *draws,
		u32 *tris);
