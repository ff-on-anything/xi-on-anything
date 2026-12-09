/* The little JSON of json.h */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "json.h"

void json_string(char *out, size_t n, const char *s)
{
	size_t o = 0;

	if (n < 3)
		return;
	out[o++] = '"';
	for (; *s && o + 7 < n; ++s) {
		unsigned char c = (unsigned char)*s;

		if (c == '"' || c == '\\') {
			out[o++] = '\\';
			out[o++] = (char)c;
		} else if (c < 0x20) {
			o += snprintf(out + o, n - o, "\\u%04x", c);
		} else {
			out[o++] = (char)c;
		}
	}
	out[o++] = '"';
	out[o] = 0;
}

const char *json_find(const char *j, const char *key)
{
	char want[64];
	const char *p;

	snprintf(want, sizeof(want), "\"%s\"", key);
	p = strstr(j, want);
	if (!p)
		return NULL;
	p += strlen(want);
	while (*p == ' ' || *p == ':')
		++p;
	return p;
}

int json_int(const char *j, const char *key, long long *out)
{
	const char *p = json_find(j, key);
	char *end;

	if (!p)
		return 0;
	*out = strtoll(p, &end, 10);
	return end != p;
}

int json_str(const char *j, const char *key, char *out, size_t n)
{
	const char *p = json_find(j, key);
	size_t o = 0;

	if (!p || *p != '"')
		return 0;
	for (++p; *p && *p != '"' && o + 1 < n; ++p) {
		if (*p == '\\' && p[1]) {
			++p;
			/* a line break or tab as a space: one line */
			if (*p == 'n' || *p == 'r' || *p == 't') {
				out[o++] = ' ';
				continue;
			}
		}
		out[o++] = *p;
	}
	out[o] = 0;
	return 1;
}

int json_true(const char *j, const char *key)
{
	const char *p = json_find(j, key);

	return p && !strncmp(p, "true", 4);
}

int json_ints(const char *j, const char *key, int *out, int most)
{
	const char *p = json_find(j, key);
	int n = 0;
	char *end;

	if (!p || *p != '[')
		return -1;
	for (++p; *p && *p != ']';) {
		long v = strtol(p, &end, 10);

		if (end == p) {
			++p;
			continue;
		}
		if (n < most)
			out[n++] = (int)v;
		p = end;
	}
	return n;
}

int json_each(const char *j, const char *key, const char **at, char *obj,
	      size_t n)
{
	const char *p = *at, *end;

	if (!p) {
		p = json_find(j, key);
		if (!p || *p != '[')
			return 0;
		++p;
	}
	while (*p == ' ' || *p == ',')
		++p;
	if (*p != '{')
		return 0;
	end = strchr(p, '}');
	if (!end || (size_t)(end - p + 2) > n)
		return 0;
	memcpy(obj, p, (size_t)(end - p + 1));
	obj[end - p + 1] = 0;
	*at = end + 1;
	return 1;
}
