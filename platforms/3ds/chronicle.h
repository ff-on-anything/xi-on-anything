/*
 * Quests and missions as Chronicle tracks them (chronicle.c): each quest
 * area and mission story from tools/chronicle3ds.py's chronicle.bin,
 * what each entry is, and where we stand with it by the logs the server
 * sends (0x056), worked out by Chronicle's rules.
 */
#pragma once

#include <3ds.h>

#include "net/xinet.h"

enum { CHR_MISSIONS, CHR_QUESTS, CHR_KINDS };
enum { CHR_NOT, CHR_NOW, CHR_DONE, CHR_UNDOABLE };

/* an entry's flags (tools/chronicle3ds.py says what each means) */
enum {
	CHR_FLAG_UNDOABLE = 1,
	CHR_FLAG_ACTIVE_DONE = 2,
	CHR_FLAG_ONE_OF = 4,
	CHR_FLAG_NATION_MAIN = 8,
	CHR_FLAG_LAST_VERSE = 16,
	CHR_FLAG_COP_PATH = 32,
	CHR_FLAG_MOG_GARDEN = 64,
	CHR_FLAG_HIDDEN = 128,
};

struct chr_area {
	u8 kind, which;
	u16 n;
	u32 first, name;
};

struct chr_entry {
	u16 id, flags, aux[3];
	u8 nreqs, nsteps;
	u32 name, code, desc, npc, zone, place, reward, fame, title, before,
		after;
	u32 req, step;
};

struct chr_req {
	u16 id;
	u8 count, key_item;
};

/* chronicle.bin from path: 1 when it reads */
int chr_load(const char *path);
int chr_loaded(void);
/* the areas of a kind, and one of them */
int chr_areas(int kind);
const struct chr_area *chr_area(int kind, int k);
const struct chr_entry *chr_entry(const struct chr_area *a, int i);
const struct chr_req *chr_req(const struct chr_entry *e, int i);
const char *chr_step(const struct chr_entry *e, int i);
const char *chr_text(u32 at);
/*
 * tools/chronicle3ds.py's chronicle_short.bin: 1 when it reads. Then a
 * step's short form, made to fit the top screen's pin, or the step
 * itself when it has none (it fits as it is, or the file is missing).
 */
int chr_short_load(const char *path);
const char *chr_short(const char *step);

/*
 * e's walkthrough page (tools/chronicle3ds.py's chronicle_pages.bin at
 * path): its text, malloc'd, and its bytes; NULL when it has none
 */
char *chr_page(const char *path, const struct chr_area *a,
	       const struct chr_entry *e, u32 *bytes);

/* where we stand with e (CHR_NOT...), by z's logs */
int chr_status(const struct xi_zone *z, const struct chr_area *a,
	       const struct chr_entry *e);
/* an area's entries counted (the hidden left out), done and under way */
void chr_count(const struct xi_zone *z, const struct chr_area *a, int *done,
	       int *now, int *total);
