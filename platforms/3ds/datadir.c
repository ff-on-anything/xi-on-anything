/*
 * The data set's list of files, sorted for a binary search: data_path
 * runs for every sound and effect, too often to ask the card each time.
 */
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "datadir.h"

static char g_name[32];
static char *g_text;
static char **g_files;
static int g_nfiles;

static int by_name(const void *a, const void *b)
{
	return strcmp(*(char *const *)a, *(char *const *)b);
}

static void forget(void)
{
	free(g_files);
	free(g_text);
	g_files = NULL;
	g_text = NULL;
	g_nfiles = 0;
	g_name[0] = 0;
}

/* files.txt's lines, each a path below the set's folder */
static int read_list(const char *name)
{
	char path[DATA_PATH];
	FILE *f;
	long size;
	int lines = 0;

	snprintf(path, sizeof(path), DATA_DIR "/sets/%s/files.txt", name);
	f = fopen(path, "rb");
	if (!f)
		return 0;
	fseek(f, 0, SEEK_END);
	size = ftell(f);
	if (size < 0 || fseek(f, 0, SEEK_SET)) {
		fclose(f);
		return 0;
	}
	g_text = malloc(size + 1);
	if (!g_text || fread(g_text, 1, size, f) != (size_t)size) {
		fclose(f);
		return 0;
	}
	fclose(f);
	g_text[size] = 0;
	for (long i = 0; i < size; ++i)
		lines += g_text[i] == '\n';
	g_files = malloc(sizeof(*g_files) * (lines + 1));
	if (!g_files)
		return 0;
	for (char *line = strtok(g_text, "\r\n"); line;
	     line = strtok(NULL, "\r\n"))
		g_files[g_nfiles++] = line;
	qsort(g_files, g_nfiles, sizeof(*g_files), by_name);
	return 1;
}

int data_set(const char *name)
{
	forget();
	if (!name || !name[0])
		return 1;
	if (!read_list(name)) {
		forget();
		return 0;
	}
	snprintf(g_name, sizeof(g_name), "%s", name);
	return 1;
}

const char *data_set_name(void)
{
	return g_name;
}

int data_set_files(void)
{
	return g_nfiles;
}

static void vdata_path(char *out, size_t n, const char *fmt, va_list ap)
{
	char rel[DATA_PATH];
	const char *key = rel;

	vsnprintf(rel, sizeof(rel), fmt, ap);
	if (g_nfiles &&
	    bsearch(&key, g_files, g_nfiles, sizeof(*g_files), by_name))
		snprintf(out, n, DATA_DIR "/sets/%s/%s", g_name, rel);
	else
		snprintf(out, n, DATA_DIR "/%s", rel);
}

char *data_path(char *out, size_t n, const char *fmt, ...)
{
	va_list ap;

	va_start(ap, fmt);
	vdata_path(out, n, fmt, ap);
	va_end(ap);
	return out;
}

struct data_file data_file(const char *fmt, ...)
{
	struct data_file f;
	va_list ap;

	va_start(ap, fmt);
	vdata_path(f.path, sizeof(f.path), fmt, ap);
	va_end(ap);
	return f;
}
