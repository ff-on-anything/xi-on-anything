/* What the gear rules' screens share (gearpage.h). */
#ifndef MOD_GEARUI_H
#define MOD_GEARUI_H

#include <stddef.h>
#include <stdint.h>

#include "imgui.h"

#include "gear.h"
#include "gearlist.h"
#include "gearrules.h"
#include "geartext.h"
#include "menulist.hpp"
#include "ui.hpp"

namespace gearui
{

enum Screen { RULES, RULE, COND, SETS, MODES, TRY, IMPORT };

/* Tap spots: a kind times KIND, plus a number. */
enum { KIND = 10000 };
enum Tap {
	T_OUTSIDE = 1,
	T_SHEET,
	T_BACK,
	T_TAB,
	T_MASTER,
	/* the rules */
	T_MOMENT,
	T_RULE,
	T_RULE_ON,
	T_ADD_RULE,
	/* one rule */
	T_WHEN,
	T_COND,
	T_COND_DROP,
	T_COND_ADD,
	T_RULE_KEY,
	T_NEXT_SET,
	T_EDIT_SET,
	/* picking a condition */
	T_GROUP,
	T_PICK,
	T_OP,
	T_STEP,
	T_BAR,
	T_OPTION,
	T_FIND,
	T_SAVE_COND,
	/* the sets */
	T_SET,
	T_NEW_SET,
	T_SLOT,
	T_PIECE,
	T_SET_KEY,
	/* the modes and locks */
	T_MODE_VALUE, /* the mode times GEAR_MODE_VALUES, plus the value */
	T_MODE_EDIT,
	T_MODE_ADD,
	T_KEYS_SHOWN,
	T_VALUE,
	T_VALUE_DROP,
	T_MODE_KEY,
	T_LOCK,
	T_LOCK_WEAPONS,
	/* trying the rules */
	T_TRY,
	T_TRY_FIND,
	T_TRY_PART,
	T_TRY_FIGHT,
	T_TRY_SLOT,
	T_TRY_RULE,
	/* the game's sets */
	T_IMPORT,
	T_IMPORT_KEY,
};

/* What the game's input line is typing for. */
enum Typing {
	TYPE_NONE,
	TYPE_SET,
	TYPE_FIND,
	TYPE_NAME,
	TYPE_MODE,
	TYPE_TRY,
};

struct Ui {
	bool open;
	bool from_equipment;
	bool from_rule; /* the sets were opened from a rule */
	bool from_try; /* the rule was opened from trying them */
	int screen;
	unsigned int serial; /* of the profile the indexes are into */
	int moment, rule, set, slot;
	int sure; /* the spot that asks for a second tap, or 0 */
	int typing; /* enum Typing */
	char typed[GEAR_NAME * 2]; /* UTF-8 */
	char msg[96];
	double msg_until;
	struct gear_state now;
	int wait; /* frames until now is read again */
	MenuList list;
};
extern Ui U;

/* points */
const float PAD = 10, GAP = 8, KEY_H = 44, FOOT_H = 56, BAR_H = 34, SIDE_H = 40;

/* --- shared, gearpage.cpp --- */

float P(float points);
void say(const char *text);
/* Saves the profile, and says so when it could not. */
void save(void);
void go(int screen);
/* 1 if this spot was tapped before: the tap is meant. */
bool sure(int spot);
bool type_begin(int why, const char *utf8);
void type_end(void);

float text_h(float size);
/* As many lines as fit, in the middle of the height. */
void wrapped(ImDrawList *dl, float size, ImVec2 a, ImVec2 b, ImU32 col,
	     const char *t);
void panel(ImDrawList *dl, ImVec2 a, ImVec2 b);
/* A panel's heading, or its foot's line. Return the y they end or start. */
float bar(ImDrawList *dl, ImVec2 a, ImVec2 b, const char *left,
	  const char *right, bool caps);
float foot(ImDrawList *dl, ImVec2 a, ImVec2 b);
/* A row of the left column. */
void side_row(ImDrawList *dl, int spot, ImVec2 a, ImVec2 b, const char *t,
	      const char *tag, bool lit);
void draw_moments(ImDrawList *dl, ImVec2 a, ImVec2 b, uint16_t lit,
		  bool counts);
/* Segments side by side, the one numbered on lit. off: they take no taps. */
void segments(ImDrawList *dl, int spot, ImVec2 a, ImVec2 b,
	      const char *const *names, int n, int on, bool off, int area = -1);
int set_size(const struct gear_set *s);
/* A slot of the 4x4 grid in a-b, in the game's order. n: 0 to 15. */
int grid_cell(int n, ImVec2 a, ImVec2 b, float gap, ImVec2 *ca, ImVec2 *cb);

/* --- a condition, gearcond.cpp --- */

void cond_open(int index); /* -1 for a new one */
void cond_draw(ImDrawList *dl, ImVec2 a, ImVec2 b);
void cond_tap(int kind, int i, int part);
void cond_typed(const char *t, bool done);

/* --- the sets, gearsets.cpp --- */

void sets_open(int set);
void sets_frame(void);
void sets_draw(ImDrawList *dl, ImVec2 a, ImVec2 b);
void sets_tap(int kind, int i);
void sets_typed(const char *t);

/* --- the modes and locks, gearmodes.cpp --- */

void modes_open(void);
bool modes_back(void); /* 1 if it left a mode's own page */
void modes_draw(ImDrawList *dl, ImVec2 a, ImVec2 b);
void modes_tap(int kind, int i);
void modes_typed(const char *t);
void flip_weapons(struct gear_profile *p);

/* --- trying the rules, geartry.cpp --- */

void try_open(void);
void try_return(void); /* as it was left */
void try_frame(void);
void try_draw(ImDrawList *dl, ImVec2 a, ImVec2 b);
void try_tap(int kind, int i);
void try_typed(const char *t);

/* --- the game's sets, gearimport.cpp --- */

void import_open(void);
void import_draw(ImDrawList *dl, ImVec2 a, ImVec2 b);
void import_tap(int kind, int i);

/* --- the keys in play, gearkeys.cpp --- */

bool keys_shown(void);
void keys_show(bool on);
void keys_draw(float w, float h);
void keys_pointer(int id, int phase, float x, float y);

} // namespace gearui

#endif
