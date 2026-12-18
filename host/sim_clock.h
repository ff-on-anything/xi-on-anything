/* Fixed game frames. The rate changes their deadlines, never their length. */
#pragma once

#include <math.h>
#include <stdint.h>

#define SIM_POLL_MS 5
#define SIM_POLL_NS (SIM_POLL_MS * 1000000ull)
#define SIM_YIELD_NS 250000ull

struct sim_clock {
	unsigned int fps; /* zero leaves the game's pacing alone */
	int active; /* in the world */
	int owned; /* a group clock sets the rate, not the control port */
	double rate, resume;
	uint64_t frames, anchor_frame, anchor_ns;
	uint64_t net_tick;
	unsigned int pending; /* frames left in a manual step */
};

static inline uint64_t sim_elapsed_ms(const struct sim_clock *s)
{
	return s->frames * 1000 / s->fps;
}

static inline void sim_anchor(struct sim_clock *s, uint64_t now)
{
	s->anchor_frame = s->frames;
	s->anchor_ns = now;
}

/* The zone runs at 30 Hz. Send timers count whole ms between ticks. */
static inline uint32_t sim_net_ms(struct sim_clock *s)
{
	uint64_t tick = s->frames * 30 / s->fps;
	uint64_t ms = tick * 1000 / 30 - s->net_tick * 1000 / 30;

	s->net_tick = tick;
	return (uint32_t)ms;
}

static inline int sim_rate(struct sim_clock *s, double rate, uint64_t now)
{
	if (!isfinite(rate) || rate < 0 || s->pending)
		return 0;
	if (rate > 0)
		s->resume = rate;
	s->rate = rate;
	sim_anchor(s, now);
	return 1;
}

static inline int sim_step(struct sim_clock *s, unsigned int frames)
{
	if (!s->active || s->rate || s->pending || !frames)
		return 0;
	s->pending = frames;
	return 1;
}

/* Wait in short pieces so the control port can change a slow clock. */
static inline uint64_t sim_wait_ns(const struct sim_clock *s, uint64_t now)
{
	double due, left;

	if (s->pending)
		return 0;
	if (!s->rate)
		return SIM_POLL_NS;
	due = (double)(s->frames - s->anchor_frame + 1) * 1e9 / s->fps /
	      s->rate;
	left = due - (double)(now - s->anchor_ns);
	if (left <= 0)
		return 0;
	return left > SIM_POLL_NS ? SIM_POLL_NS : (uint64_t)left;
}

/*
 * A late frame skips the wait that drops the guest lock. At high rates
 * the loader can then spend a full game thread turn on each file read.
 * Give waiting threads a quarter millisecond to run a batch of reads.
 * Count any time left before the frame deadline toward that turn.
 */
static inline uint64_t sim_frame_wait_ns(const struct sim_clock *s,
					 uint64_t now, int contended)
{
	uint64_t wait = sim_wait_ns(s, now);

	if (s->rate > 1 && contended && wait < SIM_YIELD_NS)
		return SIM_YIELD_NS;
	return wait;
}

/* Count whole sixtieths exactly, even when the frame rate is 144. */
static inline unsigned int sim_advance(struct sim_clock *s)
{
	uint64_t before = s->frames * 60 / s->fps;

	if (s->pending)
		s->pending--;
	s->frames++;
	return (unsigned int)(s->frames * 60 / s->fps - before);
}
