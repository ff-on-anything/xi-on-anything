/*
 * The replay benchmark (replay.c): captured calls to game functions
 * (runtime/portable/xicap.h), timed through this machine's translation.
 * A platform supplies the files, the guest pages and a clock.
 */
#pragma once

#include <stddef.h>
#include <stdint.h>

struct bench_plat {
	const char *name; /* the machine, for the results */
	/* the next capture file, read whole into memory; 0 when done */
	int (*next)(char *name, size_t n, uint8_t **data, size_t *size);
	/*
	 * Guest pages at these addresses, zeroed, reachable through
	 * rt_guest_base. Returns 0 if they cannot be placed.
	 */
	int (*map)(const uint32_t *pages, uint32_t n);
	void (*unmap)(const uint32_t *pages, uint32_t n);
	uint64_t (*ns)(void);
	void (*say)(const char *line); /* a line for the screen and the log */
};

/* Runs every capture; returns the number that did not end as captured. */
int bench_run(const struct bench_plat *p);
