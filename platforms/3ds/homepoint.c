/*
 * The home point crystals (event 8700), as LandSandBoat's
 * scripts/globals/homepoint.lua has them: each one's group, fee and
 * zone. Going between two of one group (a nation's) is free, else it
 * costs 500 gil times the fee, a fifth with Rhapsody in White.
 */
#include "homepoint.h"

#define ARRAY_SIZE(a) (sizeof(a) / sizeof((a)[0]))

static const struct {
	unsigned char group, fee;
	unsigned short zone;
	const char *name;
} g_hp[] = {
	{ 1, 1, 230, "Southern San d'Oria #1" }, /* 0 */
	{ 1, 1, 230, "Southern San d'Oria #2" }, /* 1 */
	{ 1, 1, 230, "Southern San d'Oria #3" }, /* 2 */
	{ 1, 1, 231, "Northern San d'Oria #1" }, /* 3 */
	{ 1, 1, 231, "Northern San d'Oria #2" }, /* 4 */
	{ 1, 1, 231, "Northern San d'Oria #3" }, /* 5 */
	{ 1, 1, 232, "Port San d'Oria #1" }, /* 6 */
	{ 1, 1, 232, "Port San d'Oria #2" }, /* 7 */
	{ 1, 1, 232, "Port San d'Oria #3" }, /* 8 */
	{ 2, 1, 234, "Bastok Mines #1" }, /* 9 */
	{ 2, 1, 234, "Bastok Mines #2" }, /* 10 */
	{ 2, 1, 235, "Bastok Markets #1" }, /* 11 */
	{ 2, 1, 235, "Bastok Markets #2" }, /* 12 */
	{ 2, 1, 235, "Bastok Markets #3" }, /* 13 */
	{ 2, 1, 236, "Port Bastok #1" }, /* 14 */
	{ 2, 1, 236, "Port Bastok #2" }, /* 15 */
	{ 2, 1, 237, "Metalworks #1" }, /* 16 */
	{ 3, 1, 238, "Windurst Waters #1" }, /* 17 */
	{ 3, 1, 238, "Windurst Waters #2" }, /* 18 */
	{ 3, 1, 239, "Windurst Walls #1" }, /* 19 */
	{ 3, 1, 239, "Windurst Walls #2" }, /* 20 */
	{ 3, 1, 239, "Windurst Walls #3" }, /* 21 */
	{ 3, 1, 240, "Port Windurst #1" }, /* 22 */
	{ 3, 1, 240, "Port Windurst #2" }, /* 23 */
	{ 3, 1, 240, "Port Windurst #3" }, /* 24 */
	{ 3, 1, 241, "Windurst Woods #1" }, /* 25 */
	{ 3, 1, 241, "Windurst Woods #2" }, /* 26 */
	{ 3, 1, 241, "Windurst Woods #3" }, /* 27 */
	{ 3, 1, 241, "Windurst Woods #4" }, /* 28 */
	{ 4, 1, 243, "Ru'Lude Gardens #1" }, /* 29 */
	{ 4, 1, 243, "Ru'Lude Gardens #2" }, /* 30 */
	{ 4, 1, 243, "Ru'Lude Gardens #3" }, /* 31 */
	{ 4, 1, 244, "Upper Jeuno #1" }, /* 32 */
	{ 4, 1, 244, "Upper Jeuno #2" }, /* 33 */
	{ 4, 1, 244, "Upper Jeuno #3" }, /* 34 */
	{ 4, 1, 245, "Lower Jeuno #1" }, /* 35 */
	{ 4, 1, 245, "Lower Jeuno #2" }, /* 36 */
	{ 4, 1, 246, "Port Jeuno #1" }, /* 37 */
	{ 4, 1, 246, "Port Jeuno #2" }, /* 38 */
	{ 0, 1, 250, "Kazham #1" }, /* 39 */
	{ 0, 1, 249, "Mhaura #1" }, /* 40 */
	{ 8, 1, 252, "Norg #1" }, /* 41 */
	{ 9, 1, 247, "Rabao #1" }, /* 42 */
	{ 0, 1, 248, "Selbina #1" }, /* 43 */
	{ 5, 1, 256, "Western Adoulin #1" }, /* 44 */
	{ 5, 1, 257, "Eastern Adoulin #1" }, /* 45 */
	{ 0, 2, 261, "Ceizak Battlegrounds #1" }, /* 46 */
	{ 0, 2, 262, "Foret de Hennetiel #1" }, /* 47 */
	{ 0, 2, 265, "Morimar Basalt Fields #1" }, /* 48 */
	{ 0, 2, 263, "Yorcia Weald #1" }, /* 49 */
	{ 0, 2, 266, "Marjami Ravine #1" }, /* 50 */
	{ 0, 2, 267, "Kamihr Drifts #1" }, /* 51 */
	{ 0, 2, 142, "Yughott Grotto #1" }, /* 52 */
	{ 0, 2, 143, "Palborough Mines #1" }, /* 53 */
	{ 0, 2, 145, "Giddeus #1" }, /* 54 */
	{ 0, 2, 204, "Fei'Yin #1" }, /* 55 */
	{ 0, 2, 208, "Quicksand Caves #1" }, /* 56 */
	{ 0, 2, 160, "Den of Rancor #1" }, /* 57 */
	{ 0, 2, 162, "Castle Zvahl Keep #1" }, /* 58 */
	{ 0, 2, 130, "Ru'Aun Gardens #1" }, /* 59 */
	{ 0, 2, 130, "Ru'Aun Gardens #3" }, /* 60 */
	{ 0, 2, 130, "Ru'Aun Gardens #2" }, /* 61 */
	{ 0, 2, 130, "Ru'Aun Gardens #4" }, /* 62 */
	{ 0, 2, 130, "Ru'Aun Gardens #5" }, /* 63 */
	{ 6, 1, 26, "Tavnazian Safehold #1" }, /* 64 */
	{ 7, 1, 50, "Aht Urhgan Whitegate #1" }, /* 65 */
	{ 0, 1, 53, "Nashmau #1" }, /* 66 */
	{ 0, 1, 48, "Al Zahbi #1" }, /* 67 */
	{ 0, 1, 80, "Southern San d'Oria [S] #1" }, /* 68 */
	{ 0, 1, 87, "Bastok Markets [S] #1" }, /* 69 */
	{ 0, 1, 94, "Windurst Waters [S] #1" }, /* 70 */
	{ 0, 2, 158, "Upper Delkfutt's Tower #1" }, /* 71 */
	{ 0, 2, 178, "The Shrine of Ru'Avitau #1" }, /* 72 */
	{ 0, 2, 29, "Riverne - Site #B01 #1" }, /* 73 */
	{ 0, 2, 52, "Bhaflau Thickets #1" }, /* 74 */
	{ 0, 2, 79, "Caedarva Mire #1" }, /* 75 */
	{ 0, 2, 5, "Uleguerand Range #1" }, /* 76 */
	{ 0, 2, 5, "Uleguerand Range #2" }, /* 77 */
	{ 0, 2, 5, "Uleguerand Range #3" }, /* 78 */
	{ 0, 2, 5, "Uleguerand Range #4" }, /* 79 */
	{ 0, 2, 5, "Uleguerand Range #5" }, /* 80 */
	{ 0, 2, 7, "Attohwa Chasm #1" }, /* 81 */
	{ 0, 2, 9, "Pso'Xja #1" }, /* 82 */
	{ 0, 2, 12, "Newton Movalpolos #1" }, /* 83 */
	{ 0, 2, 30, "Riverne - Site #A01 #1" }, /* 84 */
	{ 0, 2, 33, "Al'Taieu #1" }, /* 85 */
	{ 0, 2, 33, "Al'Taieu #2" }, /* 86 */
	{ 0, 2, 33, "Al'Taieu #3" }, /* 87 */
	{ 0, 2, 34, "Grand Palace of Hu'Xzoi #1" }, /* 88 */
	{ 0, 2, 35, "The Garden of Ru'Hmet #1" }, /* 89 */
	{ 0, 2, 61, "Mount Zhayolm #1" }, /* 90 */
	{ 0, 2, 113, "Cape Teriggan #1" }, /* 91 */
	{ 0, 2, 153, "The Boyahda Tree #1" }, /* 92 */
	{ 0, 2, 160, "Den of Rancor #2" }, /* 93 */
	{ 0, 2, 204, "Fei'Yin #2" }, /* 94 */
	{ 0, 2, 205, "Ifrit's Cauldron #1" }, /* 95 */
	{ 0, 2, 208, "Quicksand Caves #2" }, /* 96 */
	{ 1, 1, 230, "Southern San d'Oria #4" }, /* 97 */
	{ 1, 1, 231, "Northern San d'Oria #4" }, /* 98 */
	{ 2, 1, 234, "Bastok Mines #3" }, /* 99 */
	{ 2, 1, 235, "Bastok Markets #4" }, /* 100 */
	{ 2, 1, 236, "Port Bastok #3" }, /* 101 */
	{ 2, 1, 237, "Metalworks #2" }, /* 102 */
	{ 3, 1, 238, "Windurst Waters #3" }, /* 103 */
	{ 8, 1, 252, "Norg #2" }, /* 104 */
	{ 9, 1, 247, "Rabao #2" }, /* 105 */
	{ 7, 1, 50, "Aht Urhgan Whitegate #2" }, /* 106 */
	{ 7, 1, 50, "Aht Urhgan Whitegate #3" }, /* 107 */
	{ 7, 1, 50, "Aht Urhgan Whitegate #4" }, /* 108 */
	{ 5, 1, 256, "Western Adoulin #2" }, /* 109 */
	{ 5, 1, 257, "Eastern Adoulin #2" }, /* 110 */
	{ 0, 2, 137, "Xarcabard [S] #1" }, /* 111 */
	{ 0, 2, 281, "Leafallia #1" }, /* 112 */
	{ 0, 2, 155, "Castle Zvahl Keep [S] #1" }, /* 113 */
	{ 0, 1, 126, "Qufim Island #1" }, /* 114 */
	{ 0, 1, 169, "Toraimarai Canal #1" }, /* 115 */
	{ 0, 2, 276, "Ra'Kaznar Inner Court #1" }, /* 116 */
	{ 0, 2, 25, "Misareaux Coast #1" }, /* 117 */
	{ 3, 1, 238, "Windurst Waters #4" }, /* 118 */
	{ 3, 1, 241, "Windurst Woods #5" }, /* 119 */
	{ 6, 1, 26, "Tavnazian Safehold #2" }, /* 120 */
	{ 6, 1, 26, "Tavnazian Safehold #3" }, /* 121 */
};

int hp_count(void)
{
	return (int)ARRAY_SIZE(g_hp);
}

const char *hp_name(int i)
{
	return i >= 0 && i < hp_count() ? g_hp[i].name : "?";
}

int hp_zone(int i)
{
	return i >= 0 && i < hp_count() ? g_hp[i].zone : -1;
}

unsigned int hp_cost(int from, int to, int rhapsody)
{
	if (from < 0 || from >= hp_count() || to < 0 || to >= hp_count())
		return 0;
	if (g_hp[from].group == g_hp[to].group && g_hp[to].group)
		return 0;
	return 500u * g_hp[to].fee / (rhapsody ? 5 : 1);
}
