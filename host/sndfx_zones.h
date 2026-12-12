/*
 * Each zone's kind, by zone id: c a town, o the open field, d a dungeon,
 * . the rest (arenas, instances, Dynamis), where the sky decides. From
 * the zone types in LandSandBoat's data/zones/<zone>/zone.yaml.
 */
#pragma once

static const char g_zone_kind[] =
	"cooooo.o.d.dd.dod.d.d.d.oocdddd.codd.......oooooc." /* 0 */
	"coooo...oo.od..d..d.ccd......ocooooo.cooood.codood" /* 50 */
	"ooooooooooooooooooooooooooooo.odo...ood.dddd.d.ddd" /* 100 */
	"dddddd.dddddd.d.dd.d.dddddddd.....d....cdddddddddc" /* 150 */
	"d...dd..d...ddcooooc...oooooo.cccccccccccccccccccc" /* 200 */
	"cccoooccd.oooo.oooddd.ddd.....c...cc..oo.........."; /* 250 */
