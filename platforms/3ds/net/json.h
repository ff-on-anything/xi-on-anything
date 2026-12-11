/*
 * The little JSON the sign-in's auth port and the Forever Offline service
 * (xifo.h) answer with: flat objects, found by key, and arrays of flat
 * objects or of numbers. Enough for replies we know the shape of, not a
 * parser.
 */
#pragma once

#include <stddef.h>

/* s as a JSON string, quoted, cut to fit n */
void json_string(char *out, size_t n, const char *s);
/* where key's value starts in j, or NULL */
const char *json_find(const char *j, const char *key);
/* key's number, string (one line) or true; 1 when it has one */
int json_int(const char *j, const char *key, long long *out);
int json_str(const char *j, const char *key, char *out, size_t n);
int json_true(const char *j, const char *key);
/*
 * key's array of numbers, as many as fit in out; how many, or -1 when it
 * is not an array
 */
int json_ints(const char *j, const char *key, int *out, int most);
/*
 * The objects in key's array, one at a time: *at starts NULL, and each
 * call copies the next object into obj. 0 after the last.
 */
int json_each(const char *j, const char *key, const char **at, char *obj,
	      size_t n);
