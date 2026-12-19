/*
 * The tab row's slots, and the chooser that puts a menu on one.
 */
#include "tabslots.h"
#include "ui.h"

#include <string.h>

/* how long a press is held to open the chooser */
#define HOLD_MS 500

#define PICK_X 20
#define PICK_Y 60
#define PICK_W (UI_W - 2 * PICK_X)
#define PICK_H 120
#define BUTTON_Y (PICK_Y + 44)
#define BUTTON_H 24
#define BUTTON_W ((PICK_W - 16) / (TAB_SLOTS - 1))
#define CANCEL_Y (PICK_Y + PICK_H - 30)
#define CANCEL_W 80
#define LIT 0xFFD87038u

static int g_slot[TAB_SLOTS];
static u64 g_press_ms;
static int g_pressing;
static int g_pick_what = -1, g_pick_at = 1;
static char g_pick_label[24];

void tabslots_defaults(const int what[TAB_SLOTS])
{
	memcpy(g_slot, what, sizeof(g_slot));
}

int tabslot(int slot)
{
	return slot >= 0 && slot < TAB_SLOTS ? g_slot[slot] : -1;
}

void tabslots_save(FILE *f)
{
	for (int i = 1; i < TAB_SLOTS; ++i)
		fprintf(f, "tab_slot%d=%d\n", i, g_slot[i]);
}

int tabslots_load(const char *name, int value)
{
	int i;

	if (strncmp(name, "tab_slot", 8))
		return 0;
	i = name[8] - '0';
	if (i >= 1 && i < TAB_SLOTS && !name[9] && value >= 0)
		g_slot[i] = value;
	return 1;
}

void tabslots_press(void)
{
	g_pressing = 1;
	g_press_ms = osGetTime();
}

int tabslots_press_poll(void)
{
	if (!g_pressing)
		return TAB_PRESS_NONE;
	if (!(hidKeysHeld() & KEY_TOUCH)) {
		g_pressing = 0;
		return TAB_PRESS_OPEN;
	}
	if (osGetTime() - g_press_ms < HOLD_MS)
		return TAB_PRESS_NONE;
	g_pressing = 0;
	return TAB_PRESS_HELD;
}

void tabpick_open(int what, const char *label)
{
	g_pick_what = what;
	g_pick_at = 1;
	snprintf(g_pick_label, sizeof(g_pick_label), "%s", label);
}

int tabpick_is_open(void)
{
	return g_pick_what >= 0;
}

static void put(int slot)
{
	if (slot >= 1 && slot < TAB_SLOTS)
		g_slot[slot] = g_pick_what;
	g_pick_what = -1;
}

static float button_x(int slot)
{
	return PICK_X + 8 + (slot - 1) * BUTTON_W;
}

void tabpick_draw(const char *const names[TAB_SLOTS])
{
	char title[48];
	float cx = PICK_X + (PICK_W - CANCEL_W) / 2.0f;

	if (!tabpick_is_open())
		return;
	ui_fill(PICK_X, PICK_Y, PICK_X + PICK_W, PICK_Y + PICK_H, 0x101828F0u);
	ui_frame(PICK_X, PICK_Y, PICK_W, PICK_H, 1.0f, 0);
	snprintf(title, sizeof(title), "Put %s on a tab:", g_pick_label);
	ui_print(PICK_X + 10, PICK_Y + 8, title, UI_WHITE);
	ui_print(PICK_X + 10, PICK_Y + 24, "Main stays first.", UI_GREY);
	for (int i = 1; i < TAB_SLOTS; ++i) {
		float x = button_x(i);
		int lit = i == g_pick_at;

		ui_frame(x, BUTTON_Y, BUTTON_W - 4, BUTTON_H, 1.0f, lit);
		if (lit)
			ui_fill(x + 3, BUTTON_Y + 3, x + BUTTON_W - 7,
				BUTTON_Y + BUTTON_H - 3, LIT);
		ui_print(x + (BUTTON_W - 4 - ui_print_width(names[i])) / 2,
			 BUTTON_Y + 4, names[i], lit ? UI_GOLD : UI_WHITE);
	}
	ui_frame(cx, CANCEL_Y, CANCEL_W, BUTTON_H, 1.0f, 0);
	ui_print(cx + (CANCEL_W - ui_print_width("Cancel")) / 2, CANCEL_Y + 4,
		 "Cancel", UI_WHITE);
}

int tabpick_touch(int px, int py)
{
	float cx = PICK_X + (PICK_W - CANCEL_W) / 2.0f;

	if (!tabpick_is_open())
		return 0;
	if (py >= BUTTON_Y && py < BUTTON_Y + BUTTON_H)
		for (int i = 1; i < TAB_SLOTS; ++i)
			if (px >= button_x(i) && px < button_x(i) + BUTTON_W) {
				put(i);
				return 1;
			}
	if (py >= CANCEL_Y && py < CANCEL_Y + BUTTON_H && px >= cx &&
	    px < cx + CANCEL_W)
		g_pick_what = -1;
	return 1;
}

int tabpick_pad(u32 down)
{
	if (!tabpick_is_open())
		return 0;
	if (down & KEY_DLEFT && g_pick_at > 1)
		--g_pick_at;
	if (down & KEY_DRIGHT && g_pick_at < TAB_SLOTS - 1)
		++g_pick_at;
	if (down & KEY_A)
		put(g_pick_at);
	if (down & KEY_B)
		g_pick_what = -1;
	return 1;
}
