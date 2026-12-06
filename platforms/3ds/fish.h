/*
 * The fishing mini-game, as the PC client plays it (atom0s's XiPackets,
 * world/server/0x0115): the hooked fish's stamina, its regen each frame,
 * arrows to press in time, and a time limit. fish.c keeps no screen or
 * buttons of its own: the viewer steps it a frame at a time with the
 * directions pressed, draws what fish_state() gives, and sends the
 * server (0x110) what fish_step() asks.
 */
#pragma once
#include <stdint.h>

/* 0x115, as the server sends it */
struct fish_params {
	uint16_t stamina, arrow_delay, regen, move_frequency;
	uint16_t arrow_damage, arrow_regen, time;
	uint8_t sense;
	uint32_t intuition;
};

/* what the game asks of the server (0x110's mode and para) */
enum fish_ask {
	FISH_NONE,
	FISH_WARN, /* time nearly out: para the seconds left (mode 5) */
	FISH_END, /* the fight over: para as end_para (mode 3) */
};

/* mode 3's para when the fight ends without a reel */
#define FISH_FAILED 300 /* the time ran out */
#define FISH_QUIT 200 /* the player let go */

enum fish_arrow { FISH_NO_ARROW, FISH_LEFT, FISH_RIGHT };

struct fish_view {
	int on; /* 1 while a fish fights */
	int percent; /* its stamina left, 0 to 100 */
	int seconds; /* the time left */
	int arrow; /* an arrow to press now (FISH_LEFT...), or none */
	int arrow_left; /* its frames left to press it */
	int golden; /* a golden arrow: twice the damage */
	int reel; /* 1 when the stamina is low enough to reel in */
};

/* A fish hooked: the fight begins. seed varies the arrows. */
void fish_start(const struct fish_params *p, uint32_t seed);
/*
 * One frame of the fight: left and right as pressed this frame (only a
 * new press counts), reel for A (reel in) and quit for B (let go). What
 * to ask the server, with *para and *para2 for it.
 */
int fish_step(int left, int right, int reel, int quit, int32_t *para,
	      int32_t *para2);
void fish_state(struct fish_view *v);
/* the fight let go of without a word to the server (a zone change) */
void fish_stop(void);
