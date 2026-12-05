/*
 * Characters put together on the console from their race and Look
 * (gear.c), out of tools/gear3ds.py's pieces and race files.
 */
#pragma once

#include <3ds.h>
#include <citro3d.h>

/*
 * Opens dir's tables.bin, gear.pak and race files, model.pak when it is
 * there, and the character shader; 1, or 0 with nothing done
 */
int gear_open(const char *dir);
/*
 * The motions a character plays: a model's, as tools/model3ds.py keeps
 * them, a player race's (tools/gear3ds.py's race files) with its battle
 * motions from its weapon's battle file. A motion a kind does not have
 * plays its idle, its first attack for another attack, its run for the
 * battle run.
 */
enum {
	GEAR_IDLE,
	GEAR_WALK,
	GEAR_RUN,
	GEAR_BATTLE,
	GEAR_ATTACK,
	GEAR_ATTACK2,
	GEAR_ATTACK3,
	GEAR_HIT,
	GEAR_DIE,
	GEAR_DEAD,
	GEAR_DRAW, /* the weapon drawn, and sheathed: a player's */
	GEAR_SHEATHE,
	GEAR_BATTLE_RUN,
	GEAR_CAST_START, /* casting: its start, while it lasts, its end */
	GEAR_CAST,
	GEAR_CAST_END,
	GEAR_REST_START, /* resting (/heal): kneeling, knelt, getting up */
	GEAR_REST,
	GEAR_REST_END,
	/* logging out: kneeling with the hands together, knelt, getting up */
	GEAR_LOGOUT_START,
	GEAR_LOGOUT,
	GEAR_LOGOUT_END,
	/* synthesis: kneeling to it, while it lasts; fishing, the rod held */
	GEAR_SYNTH_START,
	GEAR_SYNTH,
	GEAR_FISH,
	GEAR_MOTIONS
};

/*
 * Puts a character where it stands, playing a motion at rate times its
 * own speed, made for its race and Look the first time and when its Look
 * changes: id keeps it apart from the others (the server's entity
 * number). 1, or 0 when it could not be made.
 */
int gear_set(u32 id, int race, const u16 look[9], const float at[3], float yaw,
	     int motion, float rate);
/*
 * As gear_set, for an NPC or a monster of one model (0x00E's model
 * number), from dir's model.pak
 */
int gear_set_model(u32 id, int model, const float at[3], float yaw, int motion,
		   float rate);
/*
 * Plays a motion once over the one gear_set gives (an attack, a hit,
 * dying), then goes back to it; 0 when the character has no such motion
 */
/*
 * How far its highest bone is above (or, upside down, below) its feet,
 * as last posed: 0 when it is not posed
 */
float gear_top(u32 id);
int gear_play(u32 id, int motion);
/* 1 while a motion gear_play started is still playing */
int gear_busy(u32 id);
/* Hides a character, or shows it again */
void gear_hide(u32 id, int hidden);
/*
 * A player's main hand's battle kind (tools/gear3ds.py's battle/<race>.xk:
 * 10 for none), by its race and Look; -1 when it is not known
 */
int gear_battle_kind(int race, const u16 look[9]);
/*
 * Light added over a character, as the game's casting glow: rgb (0xRRGGBB)
 * times amount (0 to 1; 0 none)
 */
void gear_tint(u32 id, u32 rgb, float amount);
void gear_remove(u32 id);
/*
 * Where we are: short of memory, the characters farthest from it are
 * let go first, for nearer ones.
 */
void gear_focus(const float at[3]);
/*
 * Every character, and every piece, model and texture they were made of,
 * freed: at a zone change, once the GPU is done with them
 */
void gear_clear(void);
/* the battle motions' reader stopped, before the program ends */
void gear_stop(void);
/* how many models model.pak holds: 0 when it is not there */
u32 gear_models(void);
/* how many characters there are, and how many kinds of them */
void gear_counts(u32 *characters, u32 *kinds);
/* As anim_pose and anim_draw (anim.h), for these characters */
void gear_pose(const C3D_Mtx *proj, const C3D_Mtx *view, float dt);
void gear_draw(const C3D_Mtx *proj, const C3D_Mtx *view, u32 *draws, u32 *tris);
