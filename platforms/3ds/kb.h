/*
 * The chat keyboard: our own, drawn on the bottom screen (ui.c) while the
 * game goes on, as the system's keyboard stops it. Flick keys for one
 * thumb (a tap for a key's first letter, a stroke left, up, right or down
 * for the others), or a full QWERTY across the log.
 */
#ifndef KB_H
#define KB_H

#include <stddef.h>

void kb_open(int full);
void kb_close(void);
int kb_is_open(void);
int kb_is_full(void);
/* the keys in x, y, w by h; where they are is kept for kb_touch */
void kb_draw(float x, float y, float w, float h);

enum { KB_DOWN, KB_MOVE, KB_UP };
/* a touch begun, moved or let go there: 1 when Send was let go */
int kb_touch(int phase, int px, int py);
/* what is typed so far */
const char *kb_text(void);

#endif
