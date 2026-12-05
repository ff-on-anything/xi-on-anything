/*
 * Emotes, and the stages of fishing and synthesis, as motions.
 *
 * An emote is sent with 0x05D and comes back from the server to us and
 * to those near as 0x05A, which plays the motion on whoever sent it and
 * says a line in the log. The numbers are LandSandBoat's xi.emote. The
 * motions are those the PC client plays for each emote, by their names
 * in the race's extra file (tools/gear3ds.py). Some emotes share one,
 * and some have none in the client: /smile, /stare and the like, for
 * which g_stand_in has a small one.
 *
 * Seated on the ground (/sit) or in a chair, the client plays a few
 * emotes seated and the rest not at all.
 *
 * Fishing goes through LandSandBoat's statuses (xi.animation). For each
 * the client plays a scheduler of the rod's file (fsh0 to fsh9): a
 * motion once on coming to the status, then one held while it lasts.
 * Synthesis kneels at its start and gets up at its end, whatever the
 * result: the result shows only in the crystal's effect.
 */
#include "emote.h"
#include "gear.h"

#include <stdio.h>
#include <string.h>

/* job emotes are 74 to 95, one for each job after WAR's 74 */
#define JOB_EMOTE 74
#define JOBS 22
#define HURRAY 43
#define SITTING 47
/* the statuses of sitting in a chair */
#define CHAIR_FIRST 63
#define CHAIR_LAST 83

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
	{ 22, "amazed", "why", "%s is amazed.", "%s is amazed at %s." },
	{ 23, "stare", NULL, "%s stares.", "%s stares at %s." },
	{ 24, "blush", "blu", "%s blushes.", "%s blushes at %s." },
	{ 25, "angry", "ang", "%s is angry.", "%s is angry with %s." },
	{ 26, "disgusted", "ups", "%s is disgusted.",
	  "%s is disgusted by %s." },
	{ 27, "muted", NULL, "%s is speechless.", "%s is speechless at %s." },
	{ 28, "doze", NULL, "%s dozes off.", "%s dozes off beside %s." },
	{ 29, "panic", "pan", "%s panics.", "%s panics at %s." },
	{ 30, "grin", NULL, "%s grins.", "%s grins at %s." },
	{ 31, "dance", NULL, "%s dances.", "%s dances with %s." },
	{ 32, "think", "thk", "%s thinks.", "%s thinks about %s." },
	{ 33, "fume", "fum", "%s fumes.", "%s fumes at %s." },
	{ 34, "doubt", "pok", "%s has doubts.", "%s doubts %s." },
	{ 35, "sulk", "sig", "%s sulks.", "%s sulks at %s." },
	{ 36, "psych", "gut", "%s psychs up.", "%s psychs up %s." },
	{ 37, "huh", "why", "%s is puzzled.", "%s is puzzled by %s." },
	{ 38, "shocked", "sur", "%s is shocked.", "%s is shocked by %s." },
	/*
	 * the client's unarmed one: armed, it picks ye0 to ye5 by a byte of
	 * the weapon's item that is not known here
	 */
	{ HURRAY, "hurray", "ye6", "%s cheers, hurray!",
	  "%s cheers %s, hurray!" },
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
 * The client plays nothing for these, as faces are not drawn there
 * either; here a small motion stands in, so that others see something
 */
static const struct {
	u8 number;
	const char *motion;
} g_stand_in[] = {
	{ 15, "nod" }, /* smile */
	{ 17, "pok" }, /* slap */
	{ 23, "why" }, /* stare */
	{ 27, "sig" }, /* muted */
	{ 28, "nod" }, /* doze */
	{ 30, "nod" }, /* grin */
	{ 31, "dc0" }, /* dance */
};

/*
 * The emotes played seated, and the digit of each one's motion: xe<n>
 * on the ground, ce<n> in a chair
 */
static const struct {
	u8 number;
	char digit;
} g_seated[] = {
	{ 4, '2' }, { 5, '3' }, { 6, '1' },  { 7, '0' },
	{ 8, '5' }, { 9, '5' }, { 13, '6' }, { 37, '4' },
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

static int seated(int emote, int status)
{
	char name[4];

	for (size_t i = 0; i < ARRAY_SIZE(g_seated); ++i) {
		if (g_seated[i].number != emote)
			continue;
		snprintf(name, sizeof(name), "%ce%c",
			 status == SITTING ? 'x' : 'c', g_seated[i].digit);
		return gear_named(name);
	}
	return -1;
}

int emote_motion(const struct xi_emote *m, int status)
{
	const struct emote *e = find(m->emote);
	char name[4];

	if (!e || m->mode == 1)
		return -1;
	if (status == SITTING ||
	    (status >= CHAIR_FIRST && status <= CHAIR_LAST))
		return seated(m->emote, status);
	/* the parameter is the job less 1; the motion is gear3ds.py's */
	if (e->number == JOB_EMOTE) {
		snprintf(name, sizeof(name), "j%02d", (m->param + 1) % 100);
		return m->param < JOBS ? gear_named(name) : -1;
	}
	for (size_t i = 0; !e->motion && i < ARRAY_SIZE(g_stand_in); ++i)
		if (g_stand_in[i].number == e->number)
			return gear_named(g_stand_in[i].motion);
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
 * LandSandBoat's fishing statuses, old (38 to 43, 50 to 53) and new (56
 * to 62): the motion held while each lasts, and the one played once on
 * coming to it, as the client's schedulers fsh0 to fsh9 play them
 */
static const struct {
	u8 status;
	s16 held, once;
} g_fishing[] = {
	{ 6, GEAR_FISH_WAIT, GEAR_FISH },
	{ 50, GEAR_FISH_WAIT, GEAR_FISH },
	{ 56, GEAR_FISH_WAIT, GEAR_FISH },
	{ 38, GEAR_FISH_FIGHT, -1 },
	{ 51, GEAR_FISH_FIGHT, -1 },
	{ 57, GEAR_FISH_FIGHT, -1 },
	{ 52, GEAR_FISH_FIGHT2, -1 },
	{ 53, GEAR_FISH_FIGHT3, -1 },
	{ 39, GEAR_FISH_DONE, GEAR_FISH_CATCH },
	{ 58, GEAR_FISH_DONE, GEAR_FISH_CATCH },
	{ 40, GEAR_FISH_BROKEN, GEAR_FISH_ROD_BREAK },
	{ 59, GEAR_FISH_BROKEN, GEAR_FISH_ROD_BREAK },
	{ 41, GEAR_FISH_DONE, GEAR_FISH_LINE_BREAK },
	{ 60, GEAR_FISH_DONE, GEAR_FISH_LINE_BREAK },
	{ 42, GEAR_FISH_DONE, GEAR_FISH_MONSTER },
	{ 61, GEAR_FISH_DONE, GEAR_FISH_MONSTER },
	{ 43, GEAR_FISH_DONE, GEAR_FISH_STOP },
	{ 62, GEAR_FISH_DONE, GEAR_FISH_STOP },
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
