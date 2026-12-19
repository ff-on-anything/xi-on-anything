/*
 * Which kinds of line show in the Main tab's log (logchan.c). Every
 * line still reaches the Chat tab; this only keeps the Main tab's log
 * to the kinds chosen on the Config page. The choice is kept with the
 * other settings.
 */
#pragma once

#include <stdio.h>

enum {
	LOG_SAY,
	LOG_SHOUT,
	LOG_YELL,
	LOG_TELL,
	LOG_PARTY,
	LOG_LINKSHELL,
	LOG_EMOTE,
	LOG_BATTLE,
	LOG_SYSTEM,
	LOG_CHANNELS
};

/* a channel's name, as the Config page shows it */
const char *logchan_name(int channel);
int logchan_shown(int channel);
void logchan_toggle(int channel);
/* the channel of a chat line by its kind (0x017's, as xi_chat's) */
int logchan_of_kind(int kind);
/*
 * The channel of the lines said from now on: LOG_SYSTEM until another
 * is set. logchan_now() is the one set.
 */
void logchan_set(int channel);
int logchan_now(void);

/* The settings file's lines for the channels */
void logchan_save(FILE *f);
/* One line of the settings file: 1 if it was a channel's */
int logchan_load(const char *name, int value);
