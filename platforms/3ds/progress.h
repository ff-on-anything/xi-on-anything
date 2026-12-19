/*
 * Where we are in a quest or mission, step by step, as Chronicle tracks
 * it (progress.c): what the game shows us (events, key items, items, the
 * logs, lines of text) is kept for each character, and each entry's
 * mapping (tools/chronicle3ds.py's chronicle_steps.bin) says which of it
 * proves which step of its walkthrough done.
 */
#pragma once

#include <3ds.h>

#include "chronicle.h"
#include "net/xinet.h"

/* a step as the player sees it */
enum { STEP_HIDDEN, STEP_DONE, STEP_NEXT, STEP_TODO };

struct prog_step {
	s16 line; /* its line in the walkthrough page, -1 none */
	u8 shown; /* STEP_* */
};

struct prog_sum {
	int done, total; /* the steps shown, and those done */
	const char *next; /* the next step's text, NULL when none is */
	char count[24]; /* the next step's items held, "2/4", or "" */
};

/* chronicle_steps.bin at path: 1 when it reads */
int prog_load(const char *path);
/*
 * Entry e's steps, at most max into out (NULL for none), and what they
 * add up to: how many there are, 0 when it has no mapping
 */
int prog_steps(const struct xi_zone *z, const struct chr_area *a,
	       const struct chr_entry *e, struct prog_step *out, int max,
	       struct prog_sum *sum);

/*
 * Steps done before they could be seen, ticked by hand and kept with the
 * rest: the next step and those before it on its route, or the last tick
 * taken back. 1 when there was one to tick or take back.
 */
int prog_tick_next(const struct xi_zone *z, const struct chr_area *a,
		   const struct chr_entry *e);
int prog_untick(const struct chr_area *a, const struct chr_entry *e);

/* what the game showed, for the steps */
void prog_event(u16 zone, u16 event, const u32 num[8]);
void prog_zonein(u16 zone, u16 event);
void prog_chat(const char *line);
/* each frame: the logs, key items and bags looked at for changes */
void prog_tick(const struct xi_zone *z);
