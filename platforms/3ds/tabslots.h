/*
 * The tab row along the foot of the bottom screen (tabslots.c): Main is
 * always its first slot, and each of the others holds a menu of the
 * Main Menu, as zone_main.c numbers them, or the Chat tab. A menu is
 * put on a slot by holding its button in the Main Menu (or Y on it),
 * which opens a chooser of the slots. The slots are kept with the other
 * settings.
 */
#pragma once

#include <3ds.h>
#include <stdio.h>

#define TAB_SLOTS 5

/* Sets what the slots hold before the settings are read */
void tabslots_defaults(const int what[TAB_SLOTS]);
/* what slot holds (slot 0 is Main's) */
int tabslot(int slot);

void tabslots_save(FILE *f);
/* One line of the settings file: 1 if it was a slot's */
int tabslots_load(const char *name, int value);

/*
 * A Main Menu button pressed by touch: it opens when let go, or the
 * chooser does when held. Each frame, tabslots_press_poll() says which:
 * TAB_PRESS_OPEN or TAB_PRESS_HELD once, else TAB_PRESS_NONE.
 */
enum { TAB_PRESS_NONE, TAB_PRESS_OPEN, TAB_PRESS_HELD };
void tabslots_press(void);
int tabslots_press_poll(void);

/* The chooser, for what, named label */
void tabpick_open(int what, const char *label);
int tabpick_is_open(void);
/* Drawn over the page, each slot named as names[slot] */
void tabpick_draw(const char *const names[TAB_SLOTS]);
/* A touch or the buttons: 1 when it changed something to redraw */
int tabpick_touch(int px, int py);
int tabpick_pad(u32 down);
