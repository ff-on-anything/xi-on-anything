/* The home point crystals' destinations (homepoint.c) */
#pragma once

/* a zone's crystals' events: 8700 for its first, 8701 its second... */
#define HP_EVENT 8700
#define HP_EVENTS 10

int hp_count(void);
const char *hp_name(int i);
/* the zone a home point is in, or -1 */
int hp_zone(int i);
/* the gil going from one home point to another costs */
unsigned int hp_cost(int from, int to, int rhapsody);
