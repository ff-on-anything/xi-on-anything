/*
 * The notices' lines, worded as the PC client's log words them.
 */
#include "notice.h"
#include "page.h"

#include <stdio.h>
#include <string.h>

#define ARRAY_SIZE(a) (sizeof(a) / sizeof((a)[0]))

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

/*
 * The gathering points (LandSandBoat's helm): their tools, verbs and
 * emotes (emote.c's: 40 logging, 41 digging, 42 harvesting)
 */
static const struct {
	const char *point, *tool, *verb;
	int emote;
} g_points[] = {
	{ "Mining_Point", "pickaxe", "dig up", 41 },
	{ "Excavation_Point", "pickaxe", "dig up", 41 },
	{ "Logging_Point", "hatchet", "cut off", 40 },
	{ "Harvesting_Point", "sickle", "harvest", 42 },
};

static int point_of(const char *point)
{
	int k = 0;

	while (k < (int)ARRAY_SIZE(g_points) &&
	       strcmp(point, g_points[k].point))
		++k;
	return k < (int)ARRAY_SIZE(g_points) ? k : -1;
}

int notice_gathering_emote(const char *point)
{
	int k = point_of(point);

	return k < 0 ? 0 : g_points[k].emote;
}

int notice_gathering(const char *point, const s32 num[3])
{
	char line[120];
	int k = point_of(point);

	if (k < 0)
		return 0;
	if (num[2]) {
		snprintf(line, sizeof(line),
			 "Your inventory is full: nothing is obtained.");
	} else if (num[0] > 0) {
		const char *item = item_name((u16)num[0]);

		snprintf(line, sizeof(line), "You %s %s %s.", g_points[k].verb,
			 item[0] && strchr("AEIOUaeiou", item[0]) ? "an" : "a",
			 item);
	} else {
		snprintf(line, sizeof(line), "You find nothing.");
	}
	chat_line(0, line);
	if (num[1]) {
		snprintf(line, sizeof(line), "Your %s breaks!",
			 g_points[k].tool);
		chat_line(0, line);
	}
	return 1;
}

void notices_poll(const struct xi_zone *z, const char *(*name)(u32 id))
{
	static u32 seen;

	if (z->nnotices - seen > XI_NOTICES)
		seen = z->nnotices - XI_NOTICES;
	for (; seen != z->nnotices; ++seen)
		say(&z->notices[seen % XI_NOTICES], name);
}
