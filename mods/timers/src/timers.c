/*
 * Timers: a native port of Windower's Timers plugin. It shows your ability
 * and spell recasts, and timers that addons and players make:
 *
 *	timers (c)reate <name> <seconds> <up|down> [icon]
 *	timers (d)elete <name>
 *
 * An icon is a PNG under the Windower folder's plugins/icons/, as
 * "spells/00001" or "abilities/00001.png". Addons send these through
 * windower.send_command, so they reach the plugin as they did on Windows.
 *
 * Not ported: the durations of buffs you cast, and plugins/settings/
 * timers.xml. The list's place is in mods.cfg ([timers] x and y).
 */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "xi_mod.h"

#define MAX_TIMERS 64
#define NAME_LEN 64
#define SPELLS 1024
#define ABILITY_SLOTS 31
/* where the list goes, as parts of the screen */
#define LEFT 0.78f
#define TOP 0.30f
#define LAST 0.95f
#define TICKS 60.0f /* the game's recast timers count 1/60 s */
#define READY_NS 3000000000ull /* how long one that is back says Ready */
#define WHITE 0xFFFFFFFFu
#define AMBER 0xFFFFC262u

enum kind { CUSTOM, ABILITY, SPELL };

struct timer {
	char name[NAME_LEN];
	enum kind kind;
	int up; /* the bar fills, not drains */
	float total, left; /* seconds */
	uint64_t end_ns; /* custom timers */
	uint32_t icon;
};

static struct timer g_custom[MAX_TIMERS];
static int g_ncustom;
static struct timer g_shown[MAX_TIMERS];
static int g_nshown;
/* Recasts that just came back. */
static struct {
	char name[NAME_LEN];
	uint64_t end_ns;
} g_ready[MAX_TIMERS];
static int g_nready;
/* The longest each recast was seen at: the bar's full length. */
static float g_ability_total[256], g_spell_total[SPELLS];

static struct timer *custom(const char *name)
{
	for (int i = 0; i < g_ncustom; ++i)
		if (!strcmp(g_custom[i].name, name))
			return &g_custom[i];
	return NULL;
}

static void delete(const char *name)
{
	struct timer *t = custom(name);

	if (t)
		*t = g_custom[--g_ncustom];
}

static uint32_t icon(const char *spec)
{
	char path[512];
	size_t n;

	if (!spec || !*spec)
		return 0;
	n = (size_t)snprintf(path, sizeof(path), "%swindower/plugins/icons/%s",
			     xi_data_dir(), spec);
	if (n >= sizeof(path) - 4)
		return 0;
	if (n < 4 || strcmp(path + n - 4, ".png"))
		strcat(path, ".png");
	return draw_image_load(path);
}

static void create(const char *name, float secs, int up, const char *spec)
{
	struct timer *t = custom(name);

	if (secs <= 0)
		return;
	if (!t) {
		if (g_ncustom == MAX_TIMERS)
			return;
		t = &g_custom[g_ncustom++];
	}
	memset(t, 0, sizeof(*t));
	snprintf(t->name, sizeof(t->name), "%s", name);
	t->kind = CUSTOM;
	t->up = up;
	t->total = secs;
	t->end_ns = life_now_ns() + (uint64_t)(secs * 1e9f);
	t->icon = icon(spec);
}

static int command(const char *line, int console)
{
	char w[6][256];
	int n = xi_cmd_words(line, w, 6);

	(void)console;
	if (n >= 4 && (!strcmp(w[1], "create") || !strcmp(w[1], "c"))) {
		create(w[2], (float)atof(w[3]), n > 4 && !strcmp(w[4], "up"),
		       n > 5 ? w[5] : NULL);
		return 1;
	}
	if (n >= 3 && (!strcmp(w[1], "delete") || !strcmp(w[1], "d"))) {
		delete(w[2]);
		return 1;
	}
	xi_chat_write(207, "timers (c)reate <name> <seconds> <up|down> [icon]");
	xi_chat_write(207, "timers (d)elete <name>");
	return 1;
}

static void add_shown(const char *name, enum kind kind, float left, float total,
		      int up, uint32_t img)
{
	struct timer *t;

	if (g_nshown == MAX_TIMERS)
		return;
	t = &g_shown[g_nshown++];
	snprintf(t->name, sizeof(t->name), "%s", name);
	t->kind = kind;
	t->left = left;
	t->total = total > left ? total : left;
	t->up = up;
	t->icon = img;
}

static void abilities(void)
{
	for (uint32_t i = 0; i < ABILITY_SLOTS; ++i) {
		uint32_t timer, id;
		const ResAbility *a;
		float left;

		if (!xi_game_ability_recast(i, &timer, &id, NULL, NULL, NULL) ||
		    !timer || id > 255)
			continue;
		left = (float)timer / TICKS;
		if (left > g_ability_total[id])
			g_ability_total[id] = left;
		a = res_ability_by_recast(id);
		add_shown(a && *a->name[0] ? a->name[0] : "Ability", ABILITY,
			  left, g_ability_total[id], 0, 0);
	}
}

static void spells(void)
{
	static uint8_t seen[SPELLS];

	memset(seen, 0, sizeof(seen));
	for (uint32_t i = 0; i < res_spell_count() && i < SPELLS; ++i) {
		const ResSpell *s = res_spell(i);
		int32_t timer;
		float left;

		if (!s || !*s->name[0] || s->id >= SPELLS || seen[s->id])
			continue;
		seen[s->id] = 1;
		timer = xi_game_spell_recast(s->id);
		if (timer <= 0) {
			g_spell_total[s->id] = 0;
			continue;
		}
		left = (float)timer / TICKS;
		if (left > g_spell_total[s->id])
			g_spell_total[s->id] = left;
		add_shown(s->name[0], SPELL, left, g_spell_total[s->id], 0, 0);
	}
}

/*
 * Notes each recast that ran out since the last step: the old list had it
 * about to end, and the new one does not have it.
 */
static void note_ready(const struct timer *old, int n, uint64_t now)
{
	for (int i = 0; i < n; ++i) {
		int k = 0;

		if (old[i].kind == CUSTOM || old[i].left <= 0 ||
		    old[i].left > 1 || g_nready == MAX_TIMERS)
			continue;
		while (k < g_nshown && strcmp(g_shown[k].name, old[i].name))
			++k;
		if (k < g_nshown)
			continue;
		snprintf(g_ready[g_nready].name, NAME_LEN, "%s", old[i].name);
		g_ready[g_nready++].end_ns = now + READY_NS;
	}
	for (int i = 0; i < g_nready; ++i) {
		if (now >= g_ready[i].end_ns)
			g_ready[i--] = g_ready[--g_nready];
		else
			add_shown(g_ready[i].name, ABILITY, 0, 0, 0, 0);
	}
}

static void step(void)
{
	static struct timer old[MAX_TIMERS];
	uint64_t now = life_now_ns();
	int nold = g_nshown;

	memcpy(old, g_shown, sizeof(old[0]) * (size_t)nold);
	g_nshown = 0;
	for (int i = 0; i < g_ncustom; ++i) {
		struct timer *t = &g_custom[i];

		if (now >= t->end_ns) {
			*t = g_custom[--g_ncustom];
			--i;
			continue;
		}
		add_shown(t->name, CUSTOM, (float)(t->end_ns - now) / 1e9f,
			  t->total, t->up, t->icon);
	}
	abilities();
	spells();
	note_ready(old, nold, now);
}

static int by_left(const void *a, const void *b)
{
	float x = ((const struct timer *)a)->left;
	float y = ((const struct timer *)b)->left;

	return (x > y) - (x < y);
}

/* The name left, the time right, and a thin bar under them. */
static void draw_timer(const struct timer *t, float x0, float x1, float y,
		       float size, float bar)
{
	float part = t->total > 0 ? t->left / t->total : 0;
	float tall = size + 1.5f * bar, at;
	int secs = (int)(t->left + 0.999f);
	char clock[16] = "Ready";

	if (t->icon) {
		draw_image(t->icon, x0, y, x0 + tall, y + tall, 0xFFFFFFFFu);
		x0 += tall + bar;
	}
	if (t->left > 0)
		snprintf(clock, sizeof(clock), "%d:%02d", secs / 60, secs % 60);
	at = x1 - look_label_width(size, clock);
	look_label(x0, y, size, WHITE, t->name, at - x0 - bar);
	look_label(at, y, size, t->left > 0 ? WHITE : AMBER, clock, 0);
	if (t->left > 0)
		look_gauge(x0, y + size + bar / 2, x1, y + tall,
			   t->up ? 1 - part : part);
}

static void draw(uint32_t w, uint32_t h)
{
	float pt = draw_points(w), x, y, bottom = (float)h;
	int phone = look_phone(), n = g_nshown, room;
	float width = (phone ? 150 : 200) * pt, pad = 7 * pt;
	float size = (phone ? 11 : 13) * pt, bar = 4 * pt;
	float row = size + 2.5f * bar;

	if (!n)
		return;
	if (config_get("timers", "x", NULL) ||
	    config_get("timers", "y", NULL) ||
	    !look_list_spot(&x, &y, &bottom)) {
		x = (float)w * config_get_float("timers", "x", LEFT);
		y = (float)h * config_get_float("timers", "y", TOP);
		x = x + width > (float)w ? (float)w - width : x;
	}
	room = (int)((bottom - y - 2 * pad) / row);
	if (n > room) {
		/* the ones back soonest */
		qsort(g_shown, (size_t)n, sizeof(g_shown[0]), by_left);
		n = room > 1 ? room : 1;
	}
	look_window(x, y, x + width, y + 2 * pad + row * (float)n, "Recast");
	for (int i = 0; i < n; ++i)
		draw_timer(&g_shown[i], x + pad, x + width - pad,
			   y + pad + row * (float)i, size, bar);
}

static const struct config_row ROWS[] = {
	{ .label = "Left",
	  .section = "timers",
	  .key = "x",
	  .lo = 0,
	  .hi = LAST,
	  .dflt = LEFT,
	  .help = "The list's left edge across the screen.",
	  .changed = NULL },
	{ .label = "Top",
	  .section = "timers",
	  .key = "y",
	  .lo = 0,
	  .hi = LAST,
	  .dflt = TOP,
	  .help = "The list's top edge down the screen.",
	  .changed = NULL },
};

int mod_timers(void)
{
	config_row_add(&ROWS[0]);
	config_row_add(&ROWS[1]);
	life_add(LIFE_FRAME, LIFE_ORDER_NORMAL, "timers", step);
	draw_add("timers", DRAW_OVER, draw);
	return xi_cmd_add("timers", command);
}
