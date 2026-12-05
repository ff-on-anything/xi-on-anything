/*
 * Emotes, and the stages of fishing and synthesis, as motions.
 *
 * An emote is sent with 0x05D and comes back from the server to us and
 * to those near as 0x05A, which plays the motion on whoever sent it and
 * says a line in the log. The numbers are LandSandBoat's xi.emote. The
 * motions are the race's extra file's (tools/gear3ds.py), by their
 * names: some emotes share one, and some show only on the face, which
 * is not drawn, so they have none.
 *
 * Fishing goes through LandSandBoat's statuses (xi.animation): a cast,
 * standing (the race file's GEAR_FISH), then seated waiting, a bite,
 * the fight, and how it ended. A synthesis's 0x030 says at its start
 * how it will end; its motion plays when the status leaves 44.
 */
#include "emote.h"
#include "gear.h"

#include <stdio.h>
#include <string.h>

/* job emotes are 74 to 95, one for each job after WAR's 74 */
#define JOB_EMOTE 74
#define JOBS 22

struct emote {
	u8 number;
	const char *command, *motion;
	/* the line alone, and at a target; NULL says nothing */
	const char *alone, *at;
};

static const struct emote g_emotes[] = {
	{ 0, "point", "poi", "%s points.", "%s points at %s." },
	{ 1, "bow", "bow", "%s bows.", "%s bows to %s." },
	{ 2, "salute", "sl1", "%s salutes.", "%s salutes %s." },
	{ 3, "kneel", "kne", "%s kneels.", "%s kneels before %s." },
	{ 4, "laugh", "lau", "%s laughs.", "%s laughs at %s." },
	{ 5, "cry", "wee", "%s cries.", "%s cries to %s." },
	{ 6, "no", "den", "%s shakes their head.",
	  "%s shakes their head at %s." },
	{ 7, "yes", "nod", "%s nods.", "%s nods at %s." },
	{ 8, "wave", "wav", "%s waves.", "%s waves to %s." },
	{ 9, "goodbye", "wav", "%s waves goodbye.", "%s waves goodbye to %s." },
	{ 10, "welcome", "wel", "%s welcomes everyone.", "%s welcomes %s." },
	{ 11, "joy", "gla", "%s jumps for joy.", "%s jumps for joy with %s." },
	{ 12, "cheer", "che", "%s cheers.", "%s cheers %s on." },
	{ 13, "clap", "clp", "%s claps.", "%s claps for %s." },
	{ 14, "praise", "clp", "%s gives praise.", "%s praises %s." },
	{ 15, "smile", NULL, "%s smiles.", "%s smiles at %s." },
	{ 16, "poke", "pok", "%s pokes the air.", "%s pokes %s." },
	{ 17, "slap", NULL, "%s slaps the air.", "%s slaps %s." },
	{ 18, "stagger", "sta", "%s staggers.", "%s staggers toward %s." },
	{ 19, "sigh", "sig", "%s sighs.", "%s sighs at %s." },
	{ 20, "comfort", "cmf", "%s looks for comfort.", "%s comforts %s." },
	{ 21, "surprised", "sur", "%s is surprised.",
	  "%s is surprised at %s." },
	{ 22, "amazed", "sur", "%s is amazed.", "%s is amazed at %s." },
	{ 23, "stare", NULL, "%s stares.", "%s stares at %s." },
	{ 24, "blush", "blu", "%s blushes.", "%s blushes at %s." },
	{ 25, "angry", "ang", "%s is angry.", "%s is angry with %s." },
	{ 26, "disgusted", "ups", "%s is disgusted.",
	  "%s is disgusted by %s." },
	{ 27, "muted", NULL, "%s is speechless.", "%s is speechless at %s." },
	{ 28, "doze", NULL, "%s dozes off.", "%s dozes off beside %s." },
	{ 29, "panic", "pan", "%s panics.", "%s panics at %s." },
	{ 30, "grin", NULL, "%s grins.", "%s grins at %s." },
	{ 31, "dance", "dc0", "%s dances.", "%s dances with %s." },
	{ 32, "think", "thk", "%s thinks.", "%s thinks about %s." },
	{ 33, "fume", "fum", "%s fumes.", "%s fumes at %s." },
	{ 34, "doubt", "why", "%s has doubts.", "%s doubts %s." },
	{ 35, "sulk", "ups", "%s sulks.", "%s sulks at %s." },
	{ 36, "psych", NULL, "%s psychs up.", "%s psychs up %s." },
	{ 37, "huh", "why", "%s is puzzled.", "%s is puzzled by %s." },
	{ 38, "shocked", "sur", "%s is shocked.", "%s is shocked by %s." },
	{ 43, "hurray", "gut", "%s cheers, hurray!", "%s cheers %s, hurray!" },
	{ 44, "toss", "tos", "%s tosses something.",
	  "%s tosses something to %s." },
	{ 65, "dance1", "dc0", "%s dances.", "%s dances with %s." },
	{ 66, "dance2", "dc1", "%s dances.", "%s dances with %s." },
	{ 67, "dance3", "dc2", "%s dances.", "%s dances with %s." },
	{ 68, "dance4", "dc3", "%s dances.", "%s dances with %s." },
	{ JOB_EMOTE, "jobemote", NULL, "%s strikes a pose.",
	  "%s strikes a pose for %s." },
	{ 96, "aim", NULL, "%s takes aim.", "%s takes aim at %s." },
	/* not on the page: the server's own, which say nothing here */
	{ 40, NULL, "def", NULL, NULL },
	{ 41, NULL, "dig", NULL, NULL },
	{ 42, NULL, "mow", NULL, NULL },
	{ 73, NULL, "bel", NULL, NULL },
};

#define ARRAY_SIZE(a) (sizeof(a) / sizeof((a)[0]))

/*
 * The job emotes' motions by job, as the race's files after its emotes
 * hold them in job order; the jobs without are not known yet
 */
static const char *const g_job_motion[JOBS + 1] = {
	[1] = "jb1", [2] = "jb4", [3] = "jb6", [4] = "jb8",
	[5] = "jba", [6] = "jbb", [7] = "jbd", [9] = "jbh",
};

static const struct emote *find(int number)
{
	if (number > JOB_EMOTE && number <= JOB_EMOTE + JOBS)
		number = JOB_EMOTE;
	for (size_t i = 0; i < ARRAY_SIZE(g_emotes); ++i)
		if (g_emotes[i].number == number)
			return &g_emotes[i];
	return NULL;
}

int emote_count(void)
{
	int n = 0;

	while (g_emotes[n].command)
		++n;
	return n;
}

const char *emote_command(int k)
{
	return k >= 0 && k < emote_count() ? g_emotes[k].command : "";
}

void emote_send(struct xi_zone *z, int k, uint32_t target, uint16_t index,
		int job)
{
	u8 number;
	u16 param = 0;

	if (k < 0 || k >= emote_count())
		return;
	number = g_emotes[k].number;
	/* LandSandBoat takes the job from the parameter, 0x1E past it */
	if (number == JOB_EMOTE)
		param = (u16)(0x1E + job);
	xi_zone_emote(z, target, index, number, param);
}

const char *emote_name(int emote)
{
	const struct emote *e = find(emote);

	return e && e->command ? e->command : "?";
}

int emote_motion(const struct xi_emote *m)
{
	const struct emote *e = find(m->emote);
	char name[4];

	if (!e || m->mode == 1)
		return -1;
	if (e->number == JOB_EMOTE) {
		int job = m->param + 1;

		return job >= 1 && job <= JOBS && g_job_motion[job] ?
			       gear_named(g_job_motion[job]) :
			       -1;
	}
	if (!e->motion)
		return -1;
	/* a salute is the nation's: San d'Oria, Bastok, Windurst */
	snprintf(name, sizeof(name), "%s", e->motion);
	if (e->number == 2 && m->param <= 2)
		name[2] = (char)('1' + m->param);
	return gear_named(name);
}

void emote_text(const struct xi_emote *m, const char *actor, const char *target,
		char *out, size_t n)
{
	const struct emote *e = find(m->emote);

	out[0] = 0;
	if (!e || m->mode == 2 || !e->alone)
		return;
	if (target)
		snprintf(out, n, e->at, actor, target);
	else
		snprintf(out, n, e->alone, actor);
}

/*
 * LandSandBoat's fishing statuses, old (38 to 43, 50 to 53) and new: the
 * motion held while each lasts, and the one played once on coming to it
 */
static const struct {
	u8 status;
	s16 held, once;
} g_fishing[] = {
	{ 6, GEAR_FISH_WAIT, GEAR_FISH },
	{ 50, GEAR_FISH_WAIT, GEAR_FISH },
	{ 56, GEAR_FISH_WAIT, GEAR_FISH },
	{ 38, GEAR_FISH_FIGHT, GEAR_FISH_BITE },
	{ 57, GEAR_FISH_FIGHT, GEAR_FISH_BITE },
	{ 51, GEAR_FISH_FIGHT, -1 },
	{ 52, GEAR_FISH_FIGHT, -1 },
	{ 53, GEAR_FISH_FIGHT, -1 },
	{ 39, GEAR_FISH_WAIT, GEAR_FISH_CATCH },
	{ 58, GEAR_FISH_WAIT, GEAR_FISH_CATCH },
	{ 40, GEAR_FISH_WAIT, GEAR_FISH_ROD_BREAK },
	{ 59, GEAR_FISH_WAIT, GEAR_FISH_ROD_BREAK },
	{ 41, GEAR_FISH_WAIT, GEAR_FISH_LINE_BREAK },
	{ 60, GEAR_FISH_WAIT, GEAR_FISH_LINE_BREAK },
	/* a monster on the line, and giving up */
	{ 42, GEAR_FISH_WAIT, GEAR_FISH_STOP },
	{ 61, GEAR_FISH_WAIT, GEAR_FISH_STOP },
	{ 43, GEAR_FISH_WAIT, GEAR_FISH_STOP },
	{ 62, GEAR_FISH_WAIT, GEAR_FISH_STOP },
};

int fish_held(int status)
{
	for (size_t i = 0; i < ARRAY_SIZE(g_fishing); ++i)
		if (g_fishing[i].status == status)
			return g_fishing[i].held;
	return GEAR_IDLE;
}

int fish_once(int status)
{
	for (size_t i = 0; i < ARRAY_SIZE(g_fishing); ++i)
		if (g_fishing[i].status == status)
			return g_fishing[i].once;
	return -1;
}

/* the last synthesis's outcome of each of the last few who began one */
#define SYNTHS 8
static struct {
	u32 actor;
	int outcome;
} g_synths[SYNTHS];
static int g_nsynths;

void synth_began(uint32_t actor, int outcome)
{
	for (int i = 0; i < SYNTHS; ++i)
		if (g_synths[i].actor == actor) {
			g_synths[i].outcome = outcome;
			return;
		}
	g_synths[g_nsynths % SYNTHS].actor = actor;
	g_synths[g_nsynths % SYNTHS].outcome = outcome;
	++g_nsynths;
}

/* 0x030's outcome: 0 made, 1 the crystal broke, 2 high quality */
int synth_ending(uint32_t actor)
{
	for (int i = 0; i < SYNTHS; ++i)
		if (g_synths[i].actor == actor)
			return g_synths[i].outcome == 1 ? GEAR_SYNTH_BROKE :
			       g_synths[i].outcome == 2 ? GEAR_SYNTH_HIGH :
							  GEAR_SYNTH_MADE;
	return GEAR_SYNTH_MADE;
}
