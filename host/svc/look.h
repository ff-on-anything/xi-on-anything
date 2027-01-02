/*
 * The touch UI's look (host/mods/look.cpp) for mods in C: the game's own
 * window, gauge and lettering, drawn at any size. Call these only from a
 * draw step (draw.h). Sizes are in pixels, colours 0xAARRGGBB.
 */
#ifndef XI_SVC_LOOK_H
#define XI_SVC_LOOK_H

#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

/* A window, with its title in the middle of the top line. */
void look_window(float x0, float y0, float x1, float y1, const char *title);
/* A blue bar with brass ends, full of 0 to 1. */
void look_gauge(float x0, float y0, float x1, float y1, float full);
/* Text as the party list has it, cut to fit room. */
void look_label(float x, float y, float size, uint32_t argb, const char *utf8,
		float room);
float look_label_width(float size, const char *utf8);
/* A screen too small for the tablet sizes. */
int look_phone(void);
/*
 * Where a mod's list goes while the touch UI is on: at the left, from under
 * the chat window down to the stick. 0 when the touch UI's chat is off.
 */
int look_list_spot(float *x, float *top, float *bottom);

#ifdef __cplusplus
}
#endif

#endif
