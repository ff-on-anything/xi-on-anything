/*
 * The replay benchmark on Windows: the captures in a folder, the guest
 * window reserved whole and committed a page at a time. It checks
 * captures before they go to a console, and gives the PC's times.
 *
 *   replay_pc <folder of .cap files>
 */
#include <windows.h>

#include <dirent.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "replay.h"
#include "runtime.h"

static const char *g_dir;
static DIR *g_d;
static FILE *g_log;

static int next(char *name, size_t n, uint8_t **data, size_t *size)
{
	struct dirent *e;

	while ((e = readdir(g_d))) {
		char path[1024];
		FILE *f;
		long len;

		if (!strstr(e->d_name, ".cap"))
			continue;
		snprintf(path, sizeof(path), "%s/%s", g_dir, e->d_name);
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
	for (uint32_t i = 0; i < n; ++i)
		if (!VirtualAlloc(rt_guest_base + pages[i], 4096, MEM_COMMIT,
				  PAGE_READWRITE))
			return 0;
	return 1;
}

static void unmap(const uint32_t *pages, uint32_t n)
{
	for (uint32_t i = 0; i < n; ++i)
		VirtualFree(rt_guest_base + pages[i], 4096, MEM_DECOMMIT);
}

static uint64_t ns(void)
{
	static LARGE_INTEGER f;
	LARGE_INTEGER c;

	if (!f.QuadPart)
		QueryPerformanceFrequency(&f);
	QueryPerformanceCounter(&c);
	return (uint64_t)((double)c.QuadPart * 1e9 / (double)f.QuadPart);
}

uint64_t rt_monotonic_ns(void)
{
	return ns();
}

static void say(const char *line)
{
	puts(line);
	if (g_log) {
		fputs(line, g_log);
		fputc('\n', g_log);
	}
}

int main(int argc, char **argv)
{
	const struct bench_plat p = { "Windows x64", next, map, unmap, ns, say };
	char path[1024];

	if (argc < 2) {
		fprintf(stderr, "usage: replay_pc <folder of .cap files>\n");
		return 2;
	}
	g_dir = argv[1];
	g_d = opendir(g_dir);
	if (!g_d) {
		fprintf(stderr, "cannot open %s\n", g_dir);
		return 2;
	}
	rt_guest_base =
		VirtualAlloc(NULL, 0x100001000ull, MEM_RESERVE, PAGE_NOACCESS);
	if (!rt_guest_base)
		return 2;
	snprintf(path, sizeof(path), "%s/results-pc.tsv", g_dir);
	g_log = fopen(path, "w");
	return bench_run(&p) != 0;
}
