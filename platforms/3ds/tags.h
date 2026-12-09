/*
 * Names over heads, drawn in the world (tags.c). Each name's letters are
 * put into a texture once, from the game's small font in ui.pak, and
 * each frame draws one quad a name. The quads face the camera, and the
 * depth buffer hides them behind walls and bodies.
 */
#pragma once

#include <3ds.h>
#include <citro3d.h>

/*
 * Makes the texture and the vertices, to draw with the zone's shader and
 * its uniforms. 1 when it could.
 */
int tags_open(int u_view, int u_uv, int u_place);
/* Forgets every name in the texture, as at a zone change. */
void tags_forget(void);
/* Starts this frame's names. */
void tags_begin(void);
/*
 * A name at the view-space point at, which is where the foot of its
 * letters is. unit is the size of one of the font's texels there, in
 * view-space units. rgba is 0xRRGGBBAA, and its alpha fades the name.
 */
void tags_add(const char *name, const float at[3], float unit, u32 rgba);
/*
 * Draws the names added since the last tags_draw(), in the order they
 * were added. The caller has the zone's shader, its attributes and its
 * projection bound. The GPU reads the names at the frame's end, so a
 * second eye adds its own after the first's are drawn.
 */
void tags_draw(void);
