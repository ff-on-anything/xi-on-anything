/* The game's effect limit and zone packets, without game files or Lua. */
#include <assert.h>

#include "addons/addons.h"
#include "gwin.h"
#include "packet_wrap.h"
#include "sndfx.c"

#define VOICE 0x1000u
#define VOLUME 0x40u

static unsigned char memory[0x3000];
unsigned char *rt_guest_base = memory;
static uint32_t result, attempts;

uint32_t guest_call(uint32_t fn, unsigned int nargs, const uint32_t *args)
{
	assert(fn == FFXI_WRAP_SND_SE_PLAY && nargs == 3);
	assert(args[1] == VOLUME && rd32(FFXI_SND_SE_LIMIT) == 2);
	assert(rd32(VOICE + VOICE_PLAYING));
	attempts++;
	return result;
}

static void priority(void)
{
	Guest g = { 0 };

	wr32(FFXI_SND_VOICES, VOICE);
	wr32(FFXI_SND_SYSTEM, 1);
	wr32(FFXI_SND_SE_LIMIT, 1);
	wr32(VOICE + VOICE_HANDLE, 42);
	wr32(VOICE + VOICE_THREAD, 1);
	wr32(VOICE + VOICE_PLAYING, 1);
	wr32(VOICE + VOICE_VOL, 2340u << 12);
	wr32(FFXI_SND_VOLUME_TABLE + 4, 2340);
	wr32(FFXI_SND_VOLUME_TABLE + 9 * 4, 3000);
	wrf32(VOLUME, 8);
	make_room(&g, 1, VOLUME, 0);
	wrf32(VOLUME, 9);
	wr32(VOICE + VOICE_FLAGS, 1);
	make_room(&g, 1, VOLUME, 0);
	wr32(VOICE + VOICE_FLAGS, 0);
	wr32(VOICE + VOICE_PRIORITY, 3001);
	make_room(&g, 1, VOLUME, 0);
	assert(!attempts);
	wr32(VOICE + VOICE_PRIORITY, 2340);
	result = UINT32_MAX;
	make_room(&g, 1, VOLUME, 0);
	assert(attempts == 1 && !g_st.stolen);
	assert(rd32(VOICE + VOICE_PLAYING) && rd32(FFXI_SND_SE_LIMIT) == 1);
	result = 0;
	make_room(&g, 1, VOLUME, 0);
	assert(attempts == 2 && !g_st.stolen);
	assert(rd32(VOICE + VOICE_PLAYING) && rd32(FFXI_SND_SE_LIMIT) == 1);
	result = 43;
	make_room(&g, 1, VOLUME, 0);
	assert(attempts == 3 && g_st.stolen == 1 && g.eax == 43);
	assert(!rd32(VOICE + VOICE_PLAYING) && !rd32(VOICE + VOICE_VOL));
	assert(rd32(FFXI_SND_SE_LIMIT) == 1);
}

int gwin_is_committed(uint32_t addr)
{
	return addr < sizeof(memory);
}

uint64_t rt_monotonic_ns(void)
{
	return 0;
}

void rt_log(const char *fmt, ...)
{
	(void)fmt;
}

static void decrypt(Guest *g)
{
	g->eax = rt_arg(g, 1);
}

GuestFn rt_wrap_packet_decrypt;
const GuestFn rt_orig_packet_decrypt = decrypt;

static void zone(void)
{
	Guest g = { .esp = 0x400 };
	uint32_t out = 0x500, packet = out + 0x1c;

	/* With FFXI_ADDONS=0 the host registers taps but skips init. */
	addons_packet_tap(NULL);
	assert(rt_wrap_packet_decrypt);
	assert(zone_id() == -1);
	wr32(g.esp + 4, out);
	wr32(g.esp + 8, 0x1c + 64);
	wr8(packet, 0x0a);
	wr8(packet + 1, 32);
	wr16(packet + 0x30, 235);
	rt_wrap_packet_decrypt(&g);
	assert(zone_id() == 235 && zone_room() == ROOM_TOWN);
	wr8(packet, 0x0b);
	wr16(packet + 0x30, 100);
	rt_wrap_packet_decrypt(&g);
	assert(zone_id() == 235);
	rt_wrap_packet_decrypt = NULL;
	addons_init(NULL);
	assert(rt_wrap_packet_decrypt);
	wr8(packet, 0x0a);
	rt_wrap_packet_decrypt(&g);
	assert(zone_id() == 100 && zone_room() == ROOM_OPEN);
}

int main(void)
{
	priority();
	zone();
	puts("sound effects: ok");
	return 0;
}
