/*
 * The two rows at the top of the Main tab when there is no party to
 * show (strip.c): our HP, MP and TP as bars, then the target, or with
 * none the zone and Vana'diel's day and time.
 */
#pragma once

struct strip {
	long hp, hp_max, mp, mp_max, tp;
	int dead;
	/* the target's name, NULL for none; its HP in percent, how far */
	const char *target;
	int target_hpp, engaged;
	float away;
	const char *zone;
	/* Earth seconds from Vana'diel's epoch */
	double vana_seconds;
};

/* Drawn from the top of the bottom screen, h high */
void strip_draw(const struct strip *s, float h);
