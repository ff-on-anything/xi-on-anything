/*
 * Fast zone download: a shorter "Downloading Data" after a zone change.
 *
 * The server sends the inventory in parts, one for each packet the game
 * sends. The game sends one every 400 ms, and fewer just after a zone
 * change. This mod has it send the next as soon as the last is answered,
 * until the inventory is complete. Then the game's own timing is back.
 */
#include "xi_mod.h"

/* the zone connection */
#define Z_SENT 0x06 /* the next packet's number */
#define Z_ACKED 0x0a /* the last of ours the server has */
#define Z_STATE 0x0c
#define Z_INTERVAL 0x417c /* ms from one packet to the next */

#define STATE_IN_ZONE 3
#define FLAG_ITEMS_DONE 0x800
#define GAME_MS 400
#define FAST_MS 50
/* A server that never completes the inventory gets the game's timing. */
#define LIMIT_NS 30000000000ull

static struct {
	int downloading;
	uint64_t since;
} g_fz;

static void game_timing(uint32_t zone)
{
	if (rd32(zone + Z_INTERVAL) == FAST_MS)
		wr32(zone + Z_INTERVAL, GAME_MS);
}

static void step(void)
{
	uint32_t zone = rd32(FFXI_NET_ZONE);
	uint16_t waiting;

	if (!zone || rd8(zone + Z_STATE) != STATE_IN_ZONE) {
		g_fz.downloading = 1;
		g_fz.since = life_now_ns();
		return;
	}
	if (!g_fz.downloading)
		return;
	if (guest_call(FFXI_NET_ZONE_FLAGS, 0, NULL) & FLAG_ITEMS_DONE ||
	    life_now_ns() - g_fz.since > LIMIT_NS) {
		g_fz.downloading = 0;
		game_timing(zone);
		return;
	}
	waiting = (uint16_t)(rd16(zone + Z_SENT) - rd16(zone + Z_ACKED) - 1);
	if (!waiting)
		wr32(zone + Z_INTERVAL, FAST_MS);
	else
		game_timing(zone);
}

static void off(void)
{
	uint32_t zone = rd32(FFXI_NET_ZONE);

	if (zone)
		game_timing(zone);
}

int mod_fastzone(void)
{
	g_fz.downloading = 0;
	undo_call(off);
	return life_add(LIFE_FRAME, LIFE_ORDER_NORMAL, "fastzone", step);
}
