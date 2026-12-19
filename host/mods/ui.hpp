/* What the mods draw with (ui.cpp): fonts, sizes and colours. */
#ifndef MOD_UI_H
#define MOD_UI_H

#include <stdint.h>

#include "imgui.h"

/* Inter, bold or regular, sized per call. Falls back to ImGui's font. */
ImFont *mod_font(int bold);
/* The addons' pixels per point of the window, for an overlay w wide. */
float mod_points(float w);
/*
 * Text at `at`, shrunk to fit w (to 3/4 of size at most), then clipped to
 * it. centre puts it in the middle of w.
 */
void mod_text(ImDrawList *dl, bool bold, float size, ImVec2 at, float w,
	      ImU32 col, const char *t, bool centre = false);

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

/* The tablet key style: dark keys, thin light edges, square corners. */
enum : ImU32 {
	MOD_KEY_BG = IM_COL32(16, 18, 22, 200),
	MOD_KEY_BG_DOWN = IM_COL32(70, 76, 88, 230),
	MOD_KEY_EDGE = IM_COL32(255, 255, 255, 60),
	MOD_KEY_MAIN = IM_COL32(255, 255, 255, 230),
	MOD_KEY_LIT = IM_COL32(240, 240, 240, 235),
	MOD_TEXT = IM_COL32(235, 238, 242, 255),
	MOD_TEXT_DIM = IM_COL32(235, 238, 242, 90),
	MOD_TEXT_DARK = IM_COL32(16, 18, 22, 255),
};

#endif
