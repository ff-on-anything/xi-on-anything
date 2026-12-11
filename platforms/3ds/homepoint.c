/*
 * The home point crystals (event 8700), as LandSandBoat's
 * scripts/globals/homepoint.lua has them: each one's group, fee and
 * zone. Going between two of one group (a nation's) is free, else it
 * costs 500 gil times the fee, a fifth with Rhapsody in White.
 */
#include <stdio.h>
#include <string.h>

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

/*
 * The survival guides (event 8500), as LandSandBoat's
 * scripts/globals/teleports/survival_guide_map.lua has them: each one's
 * word of bits (1 to 4), its bit there, and its zone. The index is the
 * one the server takes back.
 */
static const struct {
	unsigned char word, bit;
	unsigned short zone;
} g_sg[] = {
	[0] = { 1, 24, 231 }, /* northern_san_doria */
	[1] = { 1, 25, 234 }, /* bastok_mines */
	[2] = { 1, 26, 240 }, /* port_windurst */
	[3] = { 1, 27, 243 }, /* rulude_gardens */
	[4] = { 3, 19, 26 }, /* tavnazian_safehold */
	[5] = { 3, 20, 50 }, /* aht_urhgan_whitegate */
	[6] = { 1, 0, 100 }, /* west_ronfaure */
	[7] = { 2, 2, 141 }, /* fort_ghelsba */
	[8] = { 1, 19, 167 }, /* bostaunieux_oubliette */
	[9] = { 2, 9, 190 }, /* king_ranperres_tomb */
	[10] = { 1, 28, 102 }, /* la_theine_plateau */
	[11] = { 1, 1, 103 }, /* valkurm_dunes */
	[12] = { 1, 30, 108 }, /* konschtat_highlands */
	[13] = { 2, 12, 193 }, /* ordelles_caves */
	[14] = { 2, 13, 196 }, /* gusgen_mines */
	[15] = { 2, 23, 2 }, /* carpenters_landing */
	[16] = { 1, 2, 104 }, /* jugner_forest */
	[17] = { 1, 29, 105 }, /* batallia_downs */
	[18] = { 2, 4, 149 }, /* davoi */
	[19] = { 1, 21, 195 }, /* the_eldieme_necropolis */
	[20] = { 1, 3, 106 }, /* north_gustaberg */
	[21] = { 4, 0, 172 }, /* zeruhn_mines */
	[22] = { 2, 18, 173 }, /* korroloka_tunnel */
	[23] = { 2, 10, 191 }, /* dangruf_wadi */
	[24] = { 1, 4, 109 }, /* pashhow_marshlands */
	[25] = { 1, 31, 110 }, /* rolanberry_fields */
	[26] = { 2, 3, 147 }, /* beadeaux */
	[27] = { 1, 22, 197 }, /* crawlers_nest */
	[28] = { 1, 5, 115 }, /* west_sarutabaruta */
	[29] = { 1, 20, 169 }, /* toraimarai_canal */
	[30] = { 2, 11, 192 }, /* inner_horutoto_ruins */
	[31] = { 2, 24, 4 }, /* bibiki_bay */
	[32] = { 2, 0, 117 }, /* tahrongi_canyon */
	[33] = { 1, 6, 118 }, /* buburimu_peninsula */
	[34] = { 2, 14, 198 }, /* maze_of_shakhrami */
	[35] = { 2, 22, 213 }, /* labyrinth_of_onzozo */
	[36] = { 1, 10, 119 }, /* meriphataud_mountains */
	[37] = { 2, 1, 120 }, /* sauromugue_champaign */
	[38] = { 2, 5, 151 }, /* castle_oztroja */
	[39] = { 1, 23, 200 }, /* garlaige_citadel */
	[40] = { 1, 7, 111 }, /* beaucedine_glacier */
	[41] = { 2, 7, 166 }, /* ranguemont_pass */
	[42] = { 1, 8, 112 }, /* xarcabard */
	[43] = { 2, 6, 161 }, /* castle_zvahl_baileys */
	[44] = { 1, 9, 126 }, /* qufim_island */
	[45] = { 3, 28, 127 }, /* behemoths_dominion */
	[46] = { 2, 8, 184 }, /* lower_delkfutts_tower */
	[47] = { 1, 11, 121 }, /* the_sanctuary_of_zitah */
	[48] = { 2, 15, 122 }, /* romaeve */
	[49] = { 3, 29, 154 }, /* dragons_aery */
	[50] = { 1, 12, 114 }, /* eastern_altepa_desert */
	[51] = { 2, 16, 125 }, /* western_altepa_desert */
	[52] = { 3, 18, 247 }, /* rabao */
	[53] = { 1, 13, 113 }, /* cape_teriggan */
	[54] = { 3, 30, 128 }, /* valley_of_sorrows */
	[55] = { 2, 19, 174 }, /* kuftal_tunnel */
	[56] = { 2, 21, 212 }, /* gustav_tunnel */
	[57] = { 1, 14, 123 }, /* yuhtunga_jungle */
	[58] = { 2, 20, 176 }, /* sea_serpent_grotto */
	[59] = { 3, 16, 250 }, /* kazham */
	[60] = { 3, 17, 252 }, /* norg */
	[61] = { 1, 15, 124 }, /* yhoator_jungle */
	[62] = { 2, 17, 159 }, /* temple_of_uggalepih */
	[63] = { 3, 31, 205 }, /* ifrits_cauldron */
	[64] = { 1, 17, 130 }, /* ruaun_gardens */
	[65] = { 1, 18, 11 }, /* oldton_movalpolos */
	[66] = { 1, 16, 24 }, /* lufaise_meadows */
	[67] = { 2, 25, 25 }, /* misareaux_coast */
	[68] = { 2, 26, 27 }, /* phomiuna_aqueducts */
	[69] = { 2, 27, 28 }, /* sacrarium */
	[70] = { 2, 28, 51 }, /* wajaom_woodlands */
	[71] = { 2, 29, 65 }, /* mamook */
	[72] = { 2, 30, 68 }, /* aydeewa_subterrane */
	[73] = { 3, 27, 62 }, /* halvung */
	[74] = { 3, 21, 53 }, /* nashmau */
	[75] = { 3, 26, 54 }, /* arrapago_reef */
	[76] = { 3, 25, 79 }, /* caedarva_mire */
	[77] = { 3, 22, 80 }, /* southern_san_doria_s */
	[78] = { 2, 31, 81 }, /* east_ronfaure_s */
	[79] = { 3, 0, 82 }, /* jugner_forest_s */
	[80] = { 3, 2, 84 }, /* batallia_downs_s */
	[81] = { 3, 15, 175 }, /* the_eldieme_necropolis_s */
	[82] = { 3, 23, 87 }, /* bastok_markets_s */
	[83] = { 3, 3, 88 }, /* north_gustaberg_s */
	[84] = { 3, 4, 89 }, /* grauberg_s */
	[85] = { 3, 1, 83 }, /* vunkerl_inlet_s */
	[86] = { 3, 5, 90 }, /* pashhow_marshlands_s */
	[87] = { 3, 6, 91 }, /* rolanberry_fields_s */
	[88] = { 3, 14, 171 }, /* crawlers_nest_s */
	[89] = { 3, 24, 94 }, /* windurst_waters_s */
	[90] = { 3, 7, 95 }, /* west_sarutabaruta_s */
	[91] = { 3, 8, 96 }, /* fort_karugo_narugo_s */
	[92] = { 3, 9, 97 }, /* meriphataud_mountains_s */
	[93] = { 3, 10, 98 }, /* sauromugue_champaign_s */
	[94] = { 3, 13, 164 }, /* garlaige_citadel_s */
	[95] = { 3, 11, 136 }, /* beaucedine_glacier_s */
	[96] = { 3, 12, 138 }, /* castle_zvahl_baileys_s */
	[97] = { 4, 1, 257 }, /* eastern_adoulin */
};

int sg_count(void)
{
	return (int)ARRAY_SIZE(g_sg);
}

int sg_zone(int i)
{
	return i >= 0 && i < sg_count() && g_sg[i].word ? g_sg[i].zone : -1;
}

int sg_known(int i, const int32_t words[4])
{
	if (sg_zone(i) < 0)
		return 0;
	return (uint32_t)words[g_sg[i].word - 1] >> g_sg[i].bit & 1;
}

/*
 * Each guide's region, by the guide's number, as LandSandBoat's
 * zoneutils GetCurrentRegion has its zone (xi.region's numbers)
 */
static const unsigned char g_sg_region[] = {
	19, 20, 21, 22, 24, 28, 0,  0,	0,  0,	1,  1,	1,  1,	1,  2,	2,
	2,  2,	2,  3,	3,  3,	3,  4,	4,  4,	4,  5,	5,  5,	6,  6,	6,
	6,  6,	7,  7,	7,  7,	8,  8,	9,  9,	10, 10, 10, 11, 11, 11, 12,
	12, 12, 13, 13, 13, 13, 14, 14, 14, 14, 15, 15, 15, 16, 17, 18, 18,
	18, 18, 29, 29, 29, 30, 31, 31, 31, 33, 33, 34, 34, 34, 35, 35, 35,
	36, 36, 36, 36, 37, 37, 37, 38, 38, 38, 39, 40, 44,
};

static const char *const g_region_name[] = {
	"Ronfaure",
	"Zulkheim",
	"Norvallen",
	"Gustaberg",
	"Derfland",
	"Sarutabaruta",
	"Kolshushu",
	"Aragoneu",
	"Fauregandi",
	"Valdeaunia",
	"Qufim Island",
	"Li'Telor",
	"Kuzotz",
	"Vollbow",
	"Elshimo Lowlands",
	"Elshimo Uplands",
	"Tu'Lia",
	"Movalpolos",
	"Tavnazian Archipelago",
	"San d'Oria",
	"Bastok",
	"Windurst",
	"Jeuno",
	"Dynamis",
	"Tavnazian Marquisate",
	"Promyvion",
	"Lumoria",
	"Limbus",
	"West Aht Urhgan",
	"Mamool Ja Savagelands",
	"Halvung",
	"Arrapago Islands",
	"Alzadaal",
	"Ronfaure (S)",
	"Norvallen (S)",
	"Gustaberg (S)",
	"Derfland (S)",
	"Sarutabaruta (S)",
	"Aragoneu (S)",
	"Fauregandi (S)",
	"Valdeaunia (S)",
	"Abyssea",
	"The Threshold",
	"Abdhaljs",
	"Adoulin Islands",
	"East Ulbuka",
};

int sg_region(int i)
{
	return i >= 0 && i < (int)ARRAY_SIZE(g_sg_region) ? g_sg_region[i] : -1;
}

const char *sg_region_name(int region)
{
	return region >= 0 && region < (int)ARRAY_SIZE(g_region_name) ?
		       g_region_name[region] :
		       "";
}

/*
 * Each zone's region, by zone number, as LandSandBoat's zoneutils
 * GetCurrentRegion has it: 255 for none
 */
static const unsigned char g_zone_region[] = {
	255, 2,	  2,   6,   6,	 9,   9,   7,	7,   8,	  8,   17,  17,	 17,
	25,  41,  25,  25,  25,	 25,  25,  25,	25,  25,  18,  18,  24,	 18,
	18,  18,  18,  18,  18,	 26,  26,  26,	26,  27,  27,  23,  23,	 23,
	23,  43,  43,  41,  255, 255, 28,  255, 28,  29,  28,  31,  31,	 31,
	31,  31,  255, 255, 31,	 30,  30,  30,	30,  29,  29,  29,  29,	 31,
	255, 28,  32,  32,  32,	 32,  32,  32,	31,  31,  33,  33,  34,	 36,
	34,  34,  34,  35,  35,	 35,  36,  36,	36,  35,  37,  37,  37,	 38,
	38,  38,  0,   0,   1,	 1,   2,   2,	3,   3,	  1,   4,   4,	 8,
	9,   13,  12,  5,   5,	 6,   6,   7,	7,   11,  11,  14,  15,	 12,
	10,  10,  13,  37,  16,	 255, 41,  255, 23,  23,  39,  40,  40,	 0,
	0,   0,	  0,   3,   3,	 5,   5,   4,	4,   2,	  2,   7,   7,	 11,
	11,  40,  40,  10,  10,	 15,  15,  9,	9,   15,  38,  9,   8,	 0,
	12,  5,	  5,   36,  3,	 3,   13,  34,	14,  16,  16,  10,  16,	 16,
	42,  43,  10,  23,  23,	 23,  23,  255, 0,   3,	  5,   1,   5,	 2,
	1,   4,	  6,   255, 7,	 13,  11,  8,	8,   15,  8,   15,  12,	 12,
	255, 15,  13,  6,   255, 41,  41,  41,	41,  255, 255, 255, 255, 255,
	255, 255, 255, 255, 255, 255, 19,  19,	19,  19,  20,  20,  20,	 20,
	21,  21,  21,  21,  21,	 22,  22,  22,	22,  12,  1,   6,   14,	 11,
	14,  41,  41,  41,  44,	 44,  44,  44,	45,  45,  45,  255, 255, 45,
	255, 255, 45,  45,  45,	 45,  255, 255, 255, 255, 255, 255, 255, 255,
	255, 255, 255, 255, 255, 255, 255, 43,	255, 255, 255, 255, 255, 255,
	255, 255, 255, 255, 255, 255,
};

int zone_region(int zone)
{
	return zone >= 0 && zone < (int)ARRAY_SIZE(g_zone_region) &&
			       g_zone_region[zone] != 255 ?
		       g_zone_region[zone] :
		       -1;
}

/* the favourites: a bit a guide, kept in one file for each character */
static unsigned char g_sg_fav[(ARRAY_SIZE(g_sg) + 7) / 8];
static char g_sg_fav_path[96];

void sg_favorites_load(const char *path)
{
	FILE *f;

	if (!strcmp(path, g_sg_fav_path))
		return;
	snprintf(g_sg_fav_path, sizeof(g_sg_fav_path), "%s", path);
	memset(g_sg_fav, 0, sizeof(g_sg_fav));
	f = fopen(path, "rb");
	if (!f)
		return;
	if (fread(g_sg_fav, 1, sizeof(g_sg_fav), f) != sizeof(g_sg_fav))
		memset(g_sg_fav, 0, sizeof(g_sg_fav));
	fclose(f);
}

int sg_favorite(int i)
{
	return sg_zone(i) >= 0 && g_sg_fav[i / 8] >> (i % 8) & 1;
}

void sg_set_favorite(int i, int on)
{
	FILE *f;

	if (sg_zone(i) < 0)
		return;
	if (on)
		g_sg_fav[i / 8] |= (unsigned char)(1 << (i % 8));
	else
		g_sg_fav[i / 8] &= (unsigned char)~(1 << (i % 8));
	f = g_sg_fav_path[0] ? fopen(g_sg_fav_path, "wb") : NULL;
	if (!f)
		return;
	fwrite(g_sg_fav, 1, sizeof(g_sg_fav), f);
	fclose(f);
}
