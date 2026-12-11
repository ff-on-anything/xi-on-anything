/*
 * The replay benchmark on a New 3DS (tests/bench/replay.c): the captures
 * come in the .3dsx's RomFS, and the results go to the top screen and to
 * sdmc:/3ds/xibench/results.tsv.
 *
 * Guest pages are mapped one at a time in the heap area, above the C heap,
 * so a capture fits if its pages span no more than 64 MB. The game
 * translation's base-and-offset addressing wraps at 32 bits, so the base
 * is simply chosen to put the lowest page at the start of that space.
 */
#include <3ds.h>

#include <dirent.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>

#include "replay.h"
#include "runtime.h"

#define PAGES_LO 0x0A000000u
#define PAGES_HI OS_HEAP_AREA_END

/* a C heap small enough to leave the rest of the app's memory to pages */
u32 __ctru_heap_size = 24u << 20;
u32 __ctru_linear_heap_size = 4u << 20;
/* translated code nests one C frame per guest call */
u32 __stacksize__ = 2u << 20;

static DIR *g_d;
static FILE *g_log;

static int next(char *name, size_t n, uint8_t **data, size_t *size)
{
	struct dirent *e;

	while ((e = readdir(g_d))) {
		char path[512];
		FILE *f;
		long len;

		if (!strstr(e->d_name, ".cap"))
			continue;
		snprintf(path, sizeof(path), "romfs:/caps/%s", e->d_name);
		f = fopen(path, "rb");
		if (!f)
			continue;
		fseek(f, 0, SEEK_END);
		len = ftell(f);
		fseek(f, 0, SEEK_SET);
		*data = malloc(len);
		if (!*data || fread(*data, 1, len, f) != (size_t)len) {
			fclose(f);
			free(*data);
			continue;
		}
		fclose(f);
		*size = len;
		snprintf(name, n, "%s", e->d_name);
		return 1;
	}
	return 0;
}

static int map(const uint32_t *pages, uint32_t n)
{
	uint32_t lo = 0xFFFFFFFFu, hi = 0;

	for (uint32_t i = 0; i < n; ++i) {
		if (pages[i] < lo)
			lo = pages[i];
		if (pages[i] > hi)
			hi = pages[i];
	}
	if (!n || hi - lo >= PAGES_HI - PAGES_LO)
		return 0;
	rt_guest_base = (unsigned char *)(uintptr_t)(PAGES_LO - lo);
	for (uint32_t i = 0; i < n; ++i) {
		u32 out;

		if (R_FAILED(svcControlMemory(&out, PAGES_LO + pages[i] - lo, 0,
					      0x1000, MEMOP_ALLOC,
					      MEMPERM_READ | MEMPERM_WRITE))) {
			for (uint32_t k = 0; k < i; ++k)
				svcControlMemory(&out, PAGES_LO + pages[k] - lo,
						 0, 0x1000, MEMOP_FREE, 0);
			return 0;
		}
	}
	return 1;
}

static void unmap(const uint32_t *pages, uint32_t n)
{
	uint32_t base = (uint32_t)(uintptr_t)rt_guest_base;

	for (uint32_t i = 0; i < n; ++i) {
		u32 out;

		svcControlMemory(&out, base + pages[i], 0, 0x1000, MEMOP_FREE,
				 0);
	}
}

static uint64_t ns(void)
{
	return svcGetSystemTick() * 1000000000ull / SYSCLOCK_ARM11;
}

uint64_t rt_monotonic_ns(void)
{
	return ns();
}

static void say(const char *line)
{
	printf("%s\n", line);
	if (g_log) {
		fprintf(g_log, "%s\n", line);
		fflush(g_log);
	}
	gfxFlushBuffers();
	gfxSwapBuffers();
}

int main(void)
{
	bool fast = false;
	struct bench_plat p = { "New 3DS", next, map, unmap, ns, say };

	gfxInitDefault();
	consoleInit(GFX_TOP, NULL);
	APT_CheckNew3DS(&fast);
	if (fast)
		osSetSpeedupEnable(true); /* 804 MHz and the L2 cache */
	else
		p.name = "3DS (not a New 3DS: 268 MHz)";
	romfsInit();
	mkdir("sdmc:/3ds", 0777);
	mkdir("sdmc:/3ds/xibench", 0777);
	g_log = fopen("sdmc:/3ds/xibench/results.tsv", "w");
	g_d = opendir("romfs:/caps");
	if (!g_d)
		say("no captures in the RomFS (romfs:/caps)");
	else
		bench_run(&p);
	say("done: results in sdmc:/3ds/xibench/results.tsv. START quits.");
	while (aptMainLoop()) {
		hidScanInput();
		if (hidKeysDown() & KEY_START)
			break;
		gspWaitForVBlank();
	}
	if (g_log)
		fclose(g_log);
	romfsExit();
	gfxExit();
	return 0;
}
