/*
 * The fishing mini-game: fish.h. The numbers are the PC client's as
 * XiPackets notes them for 0x0115: a frame is 1/60 s, the regen is
 * 0x115's less 128 a frame, the time limit 60 frames a second, an arrow
 * comes every 5 to 10 seconds and must be met within 10 * (2 to
 * 2 * arrow_delay + 1) frames. The reel-in counts when the fish has 4%
 * or less of its stamina left, as LandSandBoat takes it (mode 3's para
 * is a percentage; 200 and 300 are a quit and a failure).
 */
#include "fish.h"

#include <string.h>

#define FRAMES 60
#define REEL_PERCENT 4
#define WARN_SECONDS 10

static struct {
	int on;
	struct fish_params p;
	int32_t stamina, most, regen;
	int32_t frames; /* the time left */
	int32_t arrow_in; /* frames till the next arrow */
	int arrow, golden;
	int32_t arrow_left;
	int warned;
	uint32_t rand;
} g_fish;

static uint32_t next_rand(void)
{
	/* xorshift: the client's own rand() is no part of the game */
	uint32_t x = g_fish.rand;

	x ^= x << 13;
	x ^= x >> 17;
	x ^= x << 5;
	g_fish.rand = x;
	return x;
}

static void next_arrow(void)
{
	g_fish.arrow = FISH_NO_ARROW;
	g_fish.arrow_in = FRAMES * (int32_t)(next_rand() % 6 + 5);
}

static int intuition(void)
{
	uint32_t a = next_rand() % 51, b = next_rand() % 51;

	if (!a)
		a = 1;
	if (!b)
		b = 1;
	return g_fish.p.intuition / (a + b) != 0;
}

void fish_start(const struct fish_params *p, uint32_t seed)
{
	memset(&g_fish, 0, sizeof(g_fish));
	g_fish.on = 1;
	g_fish.p = *p;
	g_fish.rand = seed ? seed : 0x1234567;
	g_fish.most = p->stamina ? p->stamina : 1;
	g_fish.stamina = g_fish.most;
	g_fish.regen = (int32_t)p->regen - 128;
	g_fish.frames = FRAMES * (int32_t)(p->time ? p->time : 60);
	next_arrow();
}

void fish_stop(void)
{
	g_fish.on = 0;
}

static int percent(void)
{
	int32_t s = g_fish.stamina < 0 ? 0 : g_fish.stamina;

	return (int)((int64_t)s * 100 / g_fish.most);
}

static int end(int32_t para, int32_t para2, int32_t *out, int32_t *out2)
{
	g_fish.on = 0;
	*out = para;
	*out2 = para2;
	return FISH_END;
}

int fish_step(int left, int right, int reel, int quit, int32_t *para,
	      int32_t *para2)
{
	int32_t delay = g_fish.p.arrow_delay ? g_fish.p.arrow_delay : 1;

	*para = *para2 = 0;
	if (!g_fish.on)
		return FISH_NONE;
	if (quit)
		return end(FISH_QUIT, 0, para, para2);
	/* a reel-in, early or not: the server judges by what is left */
	if (reel)
		return end(percent(), (int32_t)g_fish.p.intuition, para, para2);
	if (--g_fish.frames <= 0)
		return end(FISH_FAILED, 0, para, para2);

	g_fish.stamina += g_fish.regen;
	if (g_fish.arrow == FISH_NO_ARROW && --g_fish.arrow_in <= 0) {
		g_fish.arrow = next_rand() & 1 ? FISH_LEFT : FISH_RIGHT;
		g_fish.golden = intuition();
		g_fish.arrow_left =
			10 * (int32_t)(next_rand() % (2 * delay) + 2);
		if (g_fish.golden)
			g_fish.arrow_left += g_fish.arrow_left / 2;
	} else if (g_fish.arrow != FISH_NO_ARROW) {
		int hit = (g_fish.arrow == FISH_LEFT && left) ||
			  (g_fish.arrow == FISH_RIGHT && right);
		int miss = (left || right) && !hit;

		if (hit) {
			int32_t dmg = g_fish.p.arrow_damage;

			g_fish.stamina -= g_fish.golden ? 2 * dmg : dmg;
			next_arrow();
		} else if (miss || --g_fish.arrow_left <= 0) {
			int32_t heal = g_fish.p.arrow_regen;

			if (g_fish.golden)
				heal /= 4;
			g_fish.stamina += heal < 1 ? 1 : heal;
			next_arrow();
		}
	}
	if (g_fish.stamina > g_fish.most)
		g_fish.stamina = g_fish.most;
	if (g_fish.stamina < 0)
		g_fish.stamina = 0;
	if (!g_fish.warned && g_fish.frames <= FRAMES * WARN_SECONDS) {
		g_fish.warned = 1;
		*para = g_fish.frames / FRAMES;
		return FISH_WARN;
	}
	return FISH_NONE;
}

void fish_state(struct fish_view *v)
{
	memset(v, 0, sizeof(*v));
	v->on = g_fish.on;
	if (!g_fish.on)
		return;
	v->percent = percent();
	v->seconds = (g_fish.frames + FRAMES - 1) / FRAMES;
	v->arrow = g_fish.arrow;
	v->arrow_left = g_fish.arrow_left;
	v->golden = g_fish.golden;
	v->reel = v->percent <= REEL_PERCENT;
}
