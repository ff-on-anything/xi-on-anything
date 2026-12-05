/*
 * The notices' lines, worded as the PC client's log words them.
 */
#include "notice.h"
#include "page.h"

#include <stdio.h>

/* LandSandBoat's SynthesisResult */
enum {
	MADE = 0x00,
	FAILED = 0x01,
	INTERRUPTED = 0x02,
	DESYNTH = 0x0C,
	INTERRUPTED_CRITICAL = 0x0E,
};

static void say(const struct xi_notice *t, const char *(*name)(u32 id))
{
	char line[200];

	line[0] = 0;
	switch (t->type) {
	case 0x070:
		if (t->result == MADE || t->result == DESYNTH)
			snprintf(line, sizeof(line), "%.15s synthesized %s%s.",
				 t->name, t->count > 1 ? "some " : "a ",
				 item_name(t->item));
		else if (t->result == FAILED)
			snprintf(line, sizeof(line),
				 "%.15s's synthesis failed.", t->name);
		else if (t->result == INTERRUPTED ||
			 t->result == INTERRUPTED_CRITICAL)
			snprintf(line, sizeof(line),
				 "%.15s's synthesis was interrupted.", t->name);
		break;
	case 0x0D2:
		/* gil comes as no item */
		if (t->item && t->item != 0xFFFF)
			snprintf(line, sizeof(line), "You find a %s on %s.",
				 item_name(t->item), name(t->who));
		break;
	default:
		if (t->text[0])
			snprintf(line, sizeof(line), "%.15s's message: %s",
				 t->name, t->text);
		if (line[0])
			chat_line(0, line);
		if (t->result)
			snprintf(line, sizeof(line), "%.15s has a bazaar.",
				 t->name);
		else
			line[0] = 0;
		break;
	}
	if (line[0])
		chat_line(0, line);
}

void notices_poll(const struct xi_zone *z, const char *(*name)(u32 id))
{
	static u32 seen;

	if (z->nnotices - seen > XI_NOTICES)
		seen = z->nnotices - XI_NOTICES;
	for (; seen != z->nnotices; ++seen)
		say(&z->notices[seen % XI_NOTICES], name);
}
