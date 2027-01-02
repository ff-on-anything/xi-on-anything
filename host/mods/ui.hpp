/* What the mods share (ui.cpp): places, text and icons. look.hpp: the look. */
#ifndef MOD_UI_H
#define MOD_UI_H

#include <stdint.h>

#include "imgui.h"
#include "../svc/gameui.h"
#include "look.hpp"

/* The addons' pixels per point of the window, for an overlay w wide. */
float mod_points(float w);

/*
 * Where the on-screen keys go, in the lower right of the screen:
 *
 *             (tab) (npc) (cancel) (trust) (equip) (menu)
 *   [ macros, 5 x 2 ]                            [Ctrl ]
 *   [               ]                            [Alt  ]
 *   [ the target's commands                            ]
 *
 * The top row is icons, in one line so the party list above it can keep to
 * the screen's edge. actions.cpp draws most of them. The Menu, Trust and
 * Equip keys belong to the mods that own the sheets.
 */
enum {
	MOD_SIDE_TAB,
	MOD_SIDE_NPC,
	MOD_SIDE_CANCEL,
	MOD_SIDE_TRUST,
	MOD_SIDE_EQUIP,
	MOD_SIDE_MENU,
	MOD_SIDE_COUNT,
};
struct ModBox {
	ImVec2 a, b;
};
/* A key's box, which takes its taps. The key is drawn in its middle. */
ModBox mod_side_key(float w, float h, int slot);
/* Draws the slot's icon key in its box. Flags as for mod_key. */
void mod_side_draw(ImDrawList *dl, ModBox k, int slot, int flags);
/* The macros and commands: the box all their keys are in. */
ModBox mod_command_block(float w, float h);
/* The edge the windows at the sides of the screen keep to. */
float mod_margin(void);

/*
 * Text at `at`, shrunk to fit w (to 3/4 of size at most), then clipped to
 * it. centre puts it in the middle of w. font is an enum ModFont.
 */
void mod_text(ImDrawList *dl, int font, float size, ImVec2 at, float w,
	      ImU32 col, const char *t, bool centre = false);

/*
 * Hides the game's windows a card stands in for: a comma list, NULL for
 * none. now is what the card hides, kept by the card.
 */
inline void mod_hide(const char *&now, const char *names)
{
	if (now == names)
		return;
	if (now)
		gameui_show(now);
	if (names)
		gameui_hide(names);
	now = names;
}

/* A zone's name in the game's language, as UTF-8. Empty if it has none. */
void mod_zone_name(uint32_t id, char *out, size_t n);

/*
 * Buffs and debuffs: yours (self) or a party member's 1-5 (by server id),
 * up to 32 ids into out, with the seconds left in secs (-1 unknown; only
 * yours have timers). Returns the count. Game thread.
 */
int mod_buffs(int self, uint32_t server_id, int16_t out[32], int secs[32]);
/* A status icon's texture, loaded on first use; 0 if it has none. */
ImTextureID mod_status_icon(int id);
/* The same for an item's icon. */
ImTextureID mod_item_icon(uint32_t id);

#endif
