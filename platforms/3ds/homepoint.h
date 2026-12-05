/* The home point crystals' and survival guides' destinations (homepoint.c) */
#pragma once
#include <stdint.h>

/* a zone's crystals' events: 8700 for its first, 8701 its second... */
#define HP_EVENT 8700
#define HP_EVENTS 10

int hp_count(void);
const char *hp_name(int i);
/* the zone a home point is in, or -1 */
int hp_zone(int i);
/* the gil going from one home point to another costs */
unsigned int hp_cost(int from, int to, int rhapsody);

/*
 * A survival guide's event. Its numbers: our tabs (bits 16 and up of the
 * second) with 0x2000 for Rhapsody in White and 0x0400 when travel is
 * free, our gil third, then four words of bits, the guides we have been to.
 */
#define SG_EVENT 8500

int sg_count(void);
/* the zone guide i is in, or -1 */
int sg_zone(int i);
/* 1 when the event's four words of bits hold guide i */
int sg_known(int i, const int32_t words[4]);
/* guide i's region (LandSandBoat's xi.region), or -1, and its name */
int sg_region(int i);
const char *sg_region_name(int region);
/* the region zone is in (as sg_region numbers them), or -1 */
int zone_region(int zone);
/*
 * The guides marked as favourites, kept in the file at path: loaded once
 * for each path, saved at each change
 */
void sg_favorites_load(const char *path);
int sg_favorite(int i);
void sg_set_favorite(int i, int on);
