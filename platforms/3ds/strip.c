/*
 * The Main tab's top rows without a party. The bars take the party
 * cards' colours, so the screen looks the same with a party or without.
 */
#include "strip.h"
#include "ui.h"

#include <stdio.h>

#define HP_COLOUR 0xE8705AFFu
#define MP_COLOUR 0x70D068FFu
#define TP_COLOUR 0x78B0F0FFu
#define BAD_COLOUR 0xFF6E5AFFu
#define SHADE 0x10182890u
#define TP_MOST 3000
#define BAR_H 4
#define PAD 6

/* Vana'diel's days in order, each with its element's colour */
static const struct {
	const char *name;
	u32 colour;
} g_day[8] = {
	{ "Firesday", 0xF06048FFu },  { "Earthsday", 0xD8B060FFu },
	{ "Watersday", 0x5890F0FFu }, { "Windsday", 0x68D070FFu },
	{ "Iceday", 0x98E0F0FFu },    { "Lightningday", 0xC080F0FFu },
	{ "Lightsday", 0xF0F0F0FFu }, { "Darksday", 0x8878A0FFu },
};

static void bar(float x, float y, float w, long part, long most, u32 colour)
{
	float full = most > 0 ? w * (part > most ? most : part) / most : 0;

	ui_fill(x, y, x + w, y + BAR_H, 0x00000080u);
	if (full > 0)
		ui_fill(x, y, x + full, y + BAR_H, colour);
}

/* a stat's name, its number at the column's right, its bar under them */
static void stat(float x, float w, const char *name, long value, long most,
		 u32 colour)
{
	char n[16];

	snprintf(n, sizeof(n), "%ld", value);
	ui_print_small(x, 3, name, colour);
	ui_print_small(x + w - ui_small_width(n), 3, n, UI_WHITE);
	bar(x, 14, w, value, most, colour);
}

static void target_row(const struct strip *s, float y)
{
	char line[40], far[16];
	/* gold for the one targeted, red for the one fought */
	u32 name_colour = s->engaged ? BAD_COLOUR : UI_GOLD;

	snprintf(line, sizeof(line), "%.18s", s->target);
	ui_print(PAD + 2, y, line, name_colour);
	snprintf(far, sizeof(far), "%.1f'", s->away);
	ui_print(UI_W - PAD - 2 - ui_print_width(far), y, far, UI_GREY);
	bar(196, y + 7, 64, s->target_hpp, 100, HP_COLOUR);
}

static void place_row(const struct strip *s, float y)
{
	unsigned long long minutes =
		(unsigned long long)(s->vana_seconds * 25.0 / 60.0);
	int day = (int)(minutes / 1440 % 8);
	char when[32];

	ui_print(PAD + 2, y, s->zone, UI_WHITE);
	snprintf(when, sizeof(when), "%s %02u:%02u", g_day[day].name,
		 (unsigned int)(minutes % 1440 / 60),
		 (unsigned int)(minutes % 60));
	ui_print(UI_W - PAD - 2 - ui_print_width(when), y, when,
		 g_day[day].colour);
}

void strip_draw(const struct strip *s, float h)
{
	float w = (UI_W - 2 * PAD - 2 * 8) / 3.0f;

	ui_fill(PAD - 2, 1, UI_W - PAD + 2, 20, SHADE);
	stat(PAD, w, "HP", s->hp, s->hp_max, HP_COLOUR);
	stat(PAD + w + 8, w, "MP", s->mp, s->mp_max, MP_COLOUR);
	stat(PAD + 2 * (w + 8), w, "TP", s->tp, TP_MOST, TP_COLOUR);
	if (s->dead)
		ui_print(PAD + 2, h - 20, "You are dead: A, A returns home",
			 BAD_COLOUR);
	else if (s->target)
		target_row(s, h - 20);
	else
		place_row(s, h - 20);
}
