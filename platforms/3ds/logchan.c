/*
 * The Main tab's log channels. Shouts, yells and the linkshells' lines
 * are left to the Chat tab at first, as they come often.
 */
#include "logchan.h"

#include <string.h>

static const char *const g_name[LOG_CHANNELS] = {
	"Say",	     "Shout",  "Yell",	 "Tell",   "Party",
	"Linkshell", "Emotes", "Battle", "System",
};
/* the settings file's name for each, after "log_" */
static const char *const g_key[LOG_CHANNELS] = {
	"say",	     "shout", "yell",	"tell",	  "party",
	"linkshell", "emote", "battle", "system",
};
static unsigned char g_shown[LOG_CHANNELS] = {
	[LOG_SAY] = 1,	 [LOG_TELL] = 1,   [LOG_PARTY] = 1,
	[LOG_EMOTE] = 1, [LOG_BATTLE] = 1, [LOG_SYSTEM] = 1,
};
static int g_now = LOG_SYSTEM;

const char *logchan_name(int channel)
{
	return channel >= 0 && channel < LOG_CHANNELS ? g_name[channel] : "";
}

int logchan_shown(int channel)
{
	return channel < 0 || channel >= LOG_CHANNELS || g_shown[channel];
}

void logchan_toggle(int channel)
{
	if (channel >= 0 && channel < LOG_CHANNELS)
		g_shown[channel] = !g_shown[channel];
}

/* LandSandBoat's chat kinds: 8 is an emote's line, 27 the second shell */
int logchan_of_kind(int kind)
{
	switch (kind) {
	case 0:
		return LOG_SAY;
	case 1:
		return LOG_SHOUT;
	case 3:
		return LOG_TELL;
	case 4:
		return LOG_PARTY;
	case 5:
	case 27:
		return LOG_LINKSHELL;
	case 8:
		return LOG_EMOTE;
	case 26:
		return LOG_YELL;
	}
	return LOG_SYSTEM;
}

void logchan_set(int channel)
{
	g_now = channel;
}

int logchan_now(void)
{
	return g_now;
}

void logchan_save(FILE *f)
{
	for (int i = 0; i < LOG_CHANNELS; ++i)
		fprintf(f, "log_%s=%d\n", g_key[i], g_shown[i]);
}

int logchan_load(const char *name, int value)
{
	if (strncmp(name, "log_", 4))
		return 0;
	for (int i = 0; i < LOG_CHANNELS; ++i)
		if (!strcmp(name + 4, g_key[i])) {
			g_shown[i] = !!value;
			return 1;
		}
	return 0;
}
