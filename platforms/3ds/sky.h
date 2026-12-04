/*
 * The zone's sky by weather and time of day (tools/sky3ds.py's
 * <zone>.sky): eight colours from the horizon up, blended between the
 * hours the zone gives either side of the time (sky.c).
 */
#pragma once

#define SKY_COLOURS 8

/* The zone's skies, from dir: 1 when it has them. */
int sky_zone(const char *dir, int zone);

/*
 * The sky at hour (0 to 24, with fractions) in weather (four letters,
 * as "fine"; the zone's first weather when it has not that one). Its
 * colours are 0xRRGGBB, at heights from 0 (the horizon) to 1 (overhead).
 * 0 when the zone has no sky.
 */
int sky_at(float hour, const char *weather, unsigned int colour[SKY_COLOURS],
	   float height[SKY_COLOURS]);

/*
 * The light at hour in weather: the world's tint and the characters'
 * (0xRRGGBB, 0xFF twice the textures' own light), the fog's colour
 * (0xRRGGBB) and where it starts and ends. 0 when the zone's file has no
 * light (an old one), or no sky.
 */
struct sky_light {
	unsigned int world, people, fog;
	float fog_start, fog_end;
};

int sky_lighting(float hour, const char *weather, struct sky_light *out);
