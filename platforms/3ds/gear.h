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
/* the motions a character plays (tools/gear3ds.py's MOTIONS) */
enum { GEAR_IDLE, GEAR_WALK, GEAR_RUN, GEAR_MOTIONS };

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
void gear_remove(u32 id);
/* how many models model.pak holds: 0 when it is not there */
u32 gear_models(void);
/* how many characters there are, and how many kinds of them */
void gear_counts(u32 *characters, u32 *kinds);
/* As anim_pose and anim_draw (anim.h), for these characters */
void gear_pose(const C3D_Mtx *proj, const C3D_Mtx *view, float dt);
void gear_draw(const C3D_Mtx *proj, const C3D_Mtx *view, u32 *draws, u32 *tris);
