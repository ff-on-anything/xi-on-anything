/*
 * Part of zone_main.c, which includes it:
 * emotes, pages, mounts, bazaars and the Party Finder.
 */

/*
 * The emotes that came (0x05A), each played on whoever sent it and its
 * line said
 */
static void emotes(void)
{
	static u32 seen;
	char line[128];

	dug();

	if (g_zone.nemotes - seen > XI_EMOTES)
		seen = g_zone.nemotes - XI_EMOTES;
	for (; seen != g_zone.nemotes; ++seen) {
		const struct xi_emote *m = &g_zone.emotes[seen % XI_EMOTES];
		int motion = emote_motion(m, status_of(m->actor));
		int played = motion >= 0 && gear_play(m->actor, motion);

		emote_text(m, name_of(m->actor),
			   m->target && m->target != m->actor ?
				   name_of(m->target) :
				   NULL,
			   line, sizeof(line));
		/* LandSandBoat's chat kind of an emote's line */
		if (line[0])
			chat_line(8, line);
		log_line(
			"emote /%s from %08lx at %08lx, mode %u, param %u: %s\n",
			emote_name(m->emote), m->actor, m->target, m->mode,
			m->param,
			motion < 0 ? "no motion" :
			played	   ? "played" :
				     "not played");
	}
}

#define MSG_CANNOT_ATTACK 446 /* "You cannot attack that target." */

/* the basic messages that came, each line of each in the chat */
static void basic_messages(void)
{
	static u32 seen;
	char text[256];

	if (g_zone.nbasics - seen > XI_BASICS)
		seen = g_zone.nbasics - XI_BASICS;
	for (; seen < g_zone.nbasics; ++seen) {
		const struct xi_basic *b = &g_zone.basics[seen % XI_BASICS];

		basic_text(b, text, sizeof(text));
		log_line("basic %u: %s\n", b->message, text);
		say_message(b, text);
		/*
		 * the server refused our attack, so we never engaged: B and
		 * the D-pad change the target again
		 */
		if (!b->standard && b->message == MSG_CANNOT_ATTACK &&
		    g_engaged) {
			g_engaged = 0;
			g_fought = 0;
		}
	}
}

/*
 * An action's battle message, as the game words it: value 1 the spell
 * or ability, value 2 the damage. 0 when its message has no text.
 */
static int action_text(const struct xi_action *a, char *out, size_t size)
{
	struct xi_basic b = {
		a->actor, a->target, { a->arg, a->value }, a->message
	};

	/* job abilities' names follow the weapon skills' */
	if (a->category == 6)
		b.number[0] += 512;
	if (!a->message || !strcmp(name_in(&g_messages, a->message), "?"))
		return 0;
	basic_text(&b, out, size);
	return 1;
}

/*
 * Whether a battle message says its target takes damage: a spell's, a
 * weapon skill's, a skillchain's or a melee or ranged hit's
 */
static int deals_damage(u16 message)
{
	const char *t = name_in(&g_messages, message);

	return strstr(t, "of damage") &&
	       (strstr(t, "takes") || strstr(t, "hits"));
}

#define MELEE_RFX 20000
/*
 * A weapon skill's or job ability's recorded effect: WS_RFX + its category
 * 3 animation (weapon skills, and abilities such as Jump that come as
 * one), JA_RFX + its category 6 animation, and DANCE_RFX and RUNE_RFX + a
 * dancer's (14) or rune fencer's (15). ADDED_RFX + an added effect's kind
 * (an en-spell's burst), RANGED_RFX + the ranged weapon's skill.
 */
#define WS_RFX 30000
#define JA_RFX 31000
#define ADDED_RFX 32000
#define RANGED_RFX 33000
#define DANCE_RFX 34000
#define RUNE_RFX 35000
/* a trust or pet arriving where it stands */
#define ARRIVAL_RFX 36000
#define SKILL_BOW 25

static void effect_on(int number, u32 actor, u32 on)
{
	const float *at = place_of(on);

	if (!at)
		return;
	rfx_play(number, actor, on, at);
	spell_sounds(number);
}

static void action_effect(const struct xi_action *a)
{
	int base = a->category == 3  ? WS_RFX :
		   a->category == 14 ? DANCE_RFX :
		   a->category == 15 ? RUNE_RFX :
				       JA_RFX;

	effect_on(base + a->anim, a->actor, a->target ? a->target : a->actor);
}

/*
 * Our ranged weapon's skill (25 bow, 26 gun, 27 throwing). Others' is not
 * sent, only its model, so theirs shows as a bow's.
 */
static int ranged_skill(u32 actor)
{
	const struct xi_worn *w = &g_zone.worn[2];
	const u8 *r;

	if (actor != g_login.character || !w->slot || w->bag >= XI_BAGS ||
	    w->slot >= XI_BAG_SLOTS || g_gear_row < 16)
		return SKILL_BOW;
	r = gear_row(g_zone.bag[w->bag][w->slot].id);
	return r && r[14] >= SKILL_BOW && r[14] <= SKILL_BOW + 2 ? r[14] :
								   SKILL_BOW;
}

/* an added effect's line: its value the message's third number */
static void added_text(const struct xi_action *a)
{
	struct xi_basic b = {
		a->actor, a->target, { 0, 0, a->added_value }, a->added_message
	};
	char line[200];

	if (!a->added_message ||
	    !strcmp(name_in(&g_messages, a->added_message), "?"))
		return;
	basic_text(&b, line, sizeof(line));
	say_message(&b, line);
}

/*
 * The target's reaction (spikes, a counter): the attacker the actor, the
 * damage the message's fourth value
 */
static void react_text(const struct xi_action *a)
{
	struct xi_basic b = { a->actor,
			      a->target,
			      { 0, 0, 0, a->react_value },
			      a->react_message };
	char line[200];

	if (!a->react_message ||
	    !strcmp(name_in(&g_messages, a->react_message), "?"))
		return;
	basic_text(&b, line, sizeof(line));
	say_message(&b, line);
}

/*
 * A melee hit lands as its swing reaches the target: the target
 * flinches and cries then, as the spark shows and its sounds play
 * (its effect's lead_ms). LATER_HITS wait at once.
 */
#define LATER_HITS 8
static struct {
	u64 due;
	u32 id; /* 0: none waiting */
} g_later_hit[LATER_HITS];

static void hit_later(u32 id, u32 ms)
{
	for (int i = 0; i < LATER_HITS; ++i)
		if (!g_later_hit[i].id) {
			g_later_hit[i].due = osGetTime() + ms;
			g_later_hit[i].id = id;
			return;
		}
	gear_play(id, GEAR_HIT);
	monster_heard(id, MONSTER_IS_HIT);
}

static void hits_due(void)
{
	u64 now = osGetTime();

	for (int i = 0; i < LATER_HITS; ++i)
		if (g_later_hit[i].id && now >= g_later_hit[i].due) {
			gear_play(g_later_hit[i].id, GEAR_HIT);
			monster_heard(g_later_hit[i].id, MONSTER_IS_HIT);
			g_later_hit[i].id = 0;
		}
}

/* how long effect number takes to reach where it lands, if made */
static u32 rfx_lead(int number)
{
	const struct rfx_spell *r = number ? rfx_kept(number) : NULL;

	return r ? r->lead_ms : 0;
}

/* our hit's and critical hit's effects read before the first lands */
static void melee_ahead(const struct xi_entity *e)
{
	int kind = gear_battle_kind(e->race, e->look);

	if (kind < 0)
		return;
	rfx_spell(MELEE_RFX + kind * 2);
	rfx_spell(MELEE_RFX + kind * 2 + 1);
}

/* a player's melee hit's effect: its number, or 0 when it has none */
static int melee_spark(const struct xi_action *a)
{
	const float *at = place_of(a->target);

	for (int i = 0; at && i < XI_ENTITIES; ++i) {
		const struct xi_entity *e = &g_zone.entity[i];
		int kind, number;

		if (!e->seen || e->id != a->actor || !e->is_player)
			continue;
		kind = gear_battle_kind(e->race, e->look);
		if (kind < 0)
			return 0;
		number = MELEE_RFX + kind * 2 + (a->crit || a->message == 67);
		rfx_play(number, a->actor, a->target, at);
		return number;
	}
	return 0;
}

static u64 g_cast_from;
static u32 g_cast_ms;
/*
 * When each of our spells can be cast again (osGetTime()): its recast
 * from when it was cast, as the spell's data gives it. The server does
 * not send spells' recasts, and what shortens them is not counted.
 */
#define SPELLS_KNOWN 1024
static u64 g_spell_ready[SPELLS_KNOWN];

/* the milliseconds till spell id can be cast again, 0 when it can */
static u64 g_recasts_shown;

/*
 * Our job abilities' recasts. 0x119 names its timers by the game's
 * recast ids, not by ability: the timer that starts after an ability is
 * used is taken as that ability's (one more than its id; 0 not known).
 */
static u8 g_ability_timer[1024];
static u16 g_ability_used;
static u64 g_ability_used_at, g_recasts_at;
static u32 g_recasts_seen;
static u8 g_timer_was[256];

static void ability_used(u16 id)
{
	g_ability_used = id;
	g_ability_used_at = osGetTime();
}

/* 0x119 taken: a timer new since the last one is the ability's used */
static void recasts_came(void)
{
	u8 running[256] = { 0 };

	if (g_zone.recasts == g_recasts_seen)
		return;
	g_recasts_seen = g_zone.recasts;
	g_recasts_at = osGetTime();
	for (int i = 0; i < 31; ++i)
		if (g_zone.recast_left[i])
			running[g_zone.recast_id[i]] = 1;
	if (g_ability_used && g_ability_used < 1024 &&
	    g_recasts_at - g_ability_used_at < 3000)
		for (int t = 0; t < 256; ++t)
			if (running[t] && !g_timer_was[t]) {
				g_ability_timer[g_ability_used] = (u8)(t + 1);
				g_ability_used = 0;
				break;
			}
	memcpy(g_timer_was, running, sizeof(running));
}

/* the milliseconds till job ability id can be used again, as known */
static u32 ability_wait(u16 id)
{
	u64 gone = osGetTime() - g_recasts_at;

	const u8 *row = id < 1024 ? ability_row(id) : NULL;
	int timer = row				     ? row[4] :
		    id < 1024 && g_ability_timer[id] ? g_ability_timer[id] - 1 :
						       -1;

	if (timer < 0)
		return 0;
	for (int i = 0; i < 31; ++i)
		if (g_zone.recast_id[i] == timer &&
		    g_zone.recast_left[i] * 1000u > gone)
			return (u32)(g_zone.recast_left[i] * 1000u - gone);
	return 0;
}

static u32 spell_wait(u16 id)
{
	u64 now = osGetTime();

	return id < SPELLS_KNOWN && g_spell_ready[id] > now ?
		       (u32)(g_spell_ready[id] - now) :
		       0;
}

/* our spell begun (its number the value), or stopped */
static void cast_begun(const struct xi_action *a)
{
	const u8 *r = spell_row((u16)a->value);

	g_cast_from = 0;
	if ((a->message == 3 || a->message == 327) && r && r[4]) {
		g_cast_from = osGetTime();
		g_cast_ms = r[4] * 250u;
	}
}

/*
 * The actor's part of an action, once on its first result: a melee
 * round (1) or a monster's skill (11) swung; a spell begun (8, "starts
 * casting" 3 on itself or 327 on another, else stopped) and finished
 * (4). The motion played, or -1.
 */
static int actor_part(const struct xi_action *a, u32 me)
{
	int played = -1;

	if (a->category == 1)
		played = gear_play(a->actor, GEAR_ATTACK + g_actions_seen % 3);
	else if (a->category == 11)
		played = gear_play(a->actor, GEAR_ATTACK3);
	/* a weapon skill: an attack until its own motion is drawn */
	else if (a->category == 3 && is_player(a->actor))
		played = gear_play(a->actor, GEAR_ATTACK3);
	else if (a->category == 8)
		played =
			casting(a->actor, a->message == 3 || a->message == 327);
	if (a->category == 8 && a->actor == me)
		cast_begun(a);
	else if (a->category == 4 && a->actor == me)
		g_cast_from = 0;
	if (a->category == 4 && a->actor == me && a->arg < SPELLS_KNOWN &&
	    spell_row((u16)a->arg))
		g_spell_ready[a->arg] =
			osGetTime() + spell_row((u16)a->arg)[5] * 250u;
	if (a->category == 4 && casting(a->actor, 0) >= 0)
		played = gear_play(a->actor, GEAR_CAST_END);
	return played;
}

static void battle(void)
{
	static int was_dead;
	u32 me = g_login.character;

	/* a target dead or gone, or we are: the server stops the fight */
	if (we_are_dead())
		g_engaged = 0;
	if (we_are_dead() != was_dead) {
		was_dead = we_are_dead();
		say_long(was_dead ? "You were defeated. A, A: return home." :
				    "You are back on your feet.");
		add_log(0, was_dead ? "You were defeated." : "You got up.",
			LOG_COLOUR);
		show_health();
	}
	if (g_target >= 0 && !targetable(g_target) && !in_party(g_target)) {
		g_target = -1;
		g_engaged = 0;
		g_menu = 0;
		show_menu();
	}

	if (g_zone.nactions - g_actions_seen > XI_ACTIONS)
		g_actions_seen = g_zone.nactions - XI_ACTIONS;
	for (; g_actions_seen < g_zone.nactions; ++g_actions_seen) {
		const struct xi_action *a =
			&g_zone.actions[g_actions_seen % XI_ACTIONS];
		int hit = a->message == 1 || a->message == 67;
		/* a ranged attack's hit, critical or not */
		int shot = a->category == 2 &&
			   (a->message == 352 || a->message == 353);
		char line[200];

		int played = -1, flinched = -1, spark = 0;
		u32 lead = 0;
		u64 from = svcGetSystemTick();

		if (!a->later)
			played = actor_part(a, me);
		/*
		 * a player's melee hit: the PC's spark on what it hits, by its
		 * weapon's battle kind (MELEE_RFX + kind * 2, + 1 critical)
		 */
		if (a->category == 1 && hit && a->target)
			spark = melee_spark(a);
		/* the sounds: a player's swing, a monster's cry and its hurt */
		lead = rfx_lead(spark);
		if (spark)
			spell_sounds(spark);
		else if (a->category == 1 && is_player(a->actor) && !a->later)
			sound_later(SWING_SOUND, SWING_MS);
		if ((a->category == 1 || a->category == 11) && !a->later)
			monster_heard(a->actor, MONSTER_ATTACKS);
		if (a->target && (hit || deals_damage(a->message)) && !lead)
			monster_heard(a->target, MONSTER_IS_HIT);
		/*
		 * a spell finished on its target: its effect there. Off until
		 * the effects are recorded from the PC client's own drawing.
		 */
		if (SPELL_EFFECTS && a->category == 4 && a->target) {
			const float *at = place_of(a->target);

			if (at)
				fx_play((int)a->arg, at);
		}
		/* the recorded effect and sounds where it lands; the glow */
		if (a->category == 4 && a->target && a->anim) {
			const float *at = place_of(a->target);

			if (at) {
				rfx_play(a->anim, a->actor, a->target, at);
				spell_sounds(a->anim);
			}
		}
		if ((a->category == 3 || a->category == 6 ||
		     a->category == 14 || a->category == 15) &&
		    a->anim)
			action_effect(a);
		if (shot && a->target)
			effect_on(RANGED_RFX + ranged_skill(a->actor), a->actor,
				  a->target);
		if (a->added && a->target)
			effect_on(ADDED_RFX + a->added, a->actor, a->target);
		if (a->target && lead)
			hit_later(a->target, lead);
		else if (a->target &&
			 (hit || shot ||
			  (a->category == 3 && deals_damage(a->message))))
			flinched = gear_play(a->target, GEAR_HIT);
		log_line("action %08lx %u/%u on %08lx: %lu, %d %d, %lu ms\n",
			 a->actor, a->category, a->message, a->target, a->value,
			 played, flinched,
			 (unsigned long)((svcGetSystemTick() - from) /
					 (SYSCLOCK_ARM11 / 1000)));
		if (a->actor == me && a->target)
			g_foe = a->target;
		else if (a->target == me)
			g_foe = a->actor;
		if (a->category == 1 && hit)
			snprintf(line, sizeof(line), "%s %s %s: %lu",
				 name_of(a->actor),
				 a->message == 67 ? "crits" : "hits",
				 name_of(a->target), a->value);
		else if (a->category == 1)
			snprintf(line, sizeof(line), "%s misses %s",
				 name_of(a->actor), name_of(a->target));
		/*
		 * a spell finished (4: its number the argument; 8 began it,
		 * its number the value), a weapon skill (3), a job ability (6)
		 */
		else if (a->category == 4)
			snprintf(line, sizeof(line), "%s: %s on %s: %lu",
				 name_of(a->actor),
				 name_in(&g_spell_names, (u16)a->arg),
				 name_of(a->target), a->value);
		else if (a->category == 8)
			snprintf(line, sizeof(line), "%s casts %s",
				 name_of(a->actor),
				 name_in(&g_spell_names, (u16)a->value));
		else if (a->category == 3)
			snprintf(line, sizeof(line), "%s: %s on %s: %lu",
				 name_of(a->actor),
				 name_in(&g_ability_names, (u16)a->arg),
				 name_of(a->target), a->value);
		else if (a->category == 6)
			snprintf(line, sizeof(line), "%s: %s on %s",
				 name_of(a->actor),
				 name_in(&g_ability_names, (u16)(512 + a->arg)),
				 name_of(a->target));
		else
			snprintf(line, sizeof(line), "%s: %u/%u on %s: %lu",
				 name_of(a->actor), a->category, a->message,
				 name_of(a->target), a->value);
		if (a->category == 12 && !a->message) {
			/* a shot begun says nothing: its result (2) does */
		} else if (action_text(a, line, sizeof(line))) {
			struct xi_basic b = { a->actor,
					      a->target,
					      { a->arg, a->value },
					      a->message };

			/* job abilities' names follow the weapon skills' */
			if (a->category == 6)
				b.number[0] += 512;
			g_later_line = a->later;
			say_message(&b, line);
			g_later_line = 0;
		} else {
			say_long(line);
		}
		if (a->added)
			added_text(a);
		if (a->react)
			react_text(a);
	}
}

/* the target on row 12, our HP and the last we fought on row 13 */
static void show_health(void)
{
	const struct xi_entity *foe = NULL;

	g_tab_dirty = 1;
	if (!console_shows(TAB_MAIN))
		return;
	on_tab(TAB_MAIN);
	if (we_are_dead())
		printf("\x1b[2;0Hyou are dead: A, A returns home\x1b[K\n");
	else if (g_target >= 0)
		printf("\x1b[2;0H%s %.15s %u%%, %.1f away\x1b[K\n",
		       g_engaged ? "fighting" : "target",
		       g_zone.entity[g_target].name[0] ?
			       g_zone.entity[g_target].name :
			       "a monster",
		       g_zone.entity[g_target].hpp, distance_to(g_target));
	else
		printf("\x1b[2;0HA: target, L: autorun\x1b[K\n");

	for (int i = 0; g_foe && i < XI_ENTITIES; ++i)
		if (g_zone.entity[i].seen && g_zone.entity[i].id == g_foe)
			foe = &g_zone.entity[i];
	printf("\x1b[3;0HHP %lu (%u%%) MP %lu TP %lu", g_zone.hp, g_zone.hpp,
	       g_zone.mp, g_zone.tp);
	if (foe)
		printf(", %.12s %u%%", foe->name[0] ? foe->name : "foe",
		       foe->hpp);
	printf("\x1b[K\n");
	on_tab(TAB_DEBUG);
}

/*
 * A frame whose work before drawing took long: how long each part took,
 * mark the ticks at its start, after the net, the cells, the crowd and
 * the gear, then mark[4] where the net began and mark[5] its end
 */
static void trades(void);
static void invites(void);
static void pf_news(void);
static int pf_page(int page);
static int pf_rows(void);
static void page_pf(void);
static void pf_pad(u32 down);
static void res_offers(void);
static void pool_news(void);
static void fish_game(void);
static void inspects(void);
static void bazaar_news(void);
static void dbox_news(void);
static void scan_news(void);
static void ls_news(void);
static void bazaar_sales(void);
static void mog_watch(void);
static void page_scan(void);
static void scan_pad(u32 down);
static void page_bazaar(void);
static void bazaar_pad(u32 down);
static int bazaar_rows(void);
#define SETS 20
#define SEA_MOST 64
static struct xi_seek g_sea[SEA_MOST];
static int g_nsea, g_sea_total;
static void page_sea(void);
static void sea_tell(void);
static int mount_count(void);
static void page_black(void);
static void blacklist_command(const char *what);
static void black_news(void);
static void page_mounts(void);
static void mount_call(void);
static void mount_named(const char *name);
static void search_players(const char *what);
static void search_unity(const char *what, int unity);
static void page_sets(void);
static void sets_pad(u32 down);

#define SLOW_MS 30
/* net_frame's last: the poll, the entities, battle(), the rest */
static u64 g_net_part[4];

/*
 * The top screen's part of a frame, when slow: the pages kept up to date,
 * the HUD laid out, its drawing, the map. top[] marks where each ends.
 */
static void slow_top(u64 from, const u64 top[3], u64 to)
{
	const float tick_ms = 1000.0f / SYSCLOCK_ARM11;

	if ((to - from) * tick_ms < SLOW_MS)
		return;
	log_line("slow top: pages %.1f, hud %.1f, drawn %.1f, map %.1f ms\n",
		 (top[0] - from) * tick_ms, (top[1] - top[0]) * tick_ms,
		 (top[2] - top[1]) * tick_ms, (to - top[2]) * tick_ms);
}

static void slow_frame(const u64 mark[6])
{
	const float tick_ms = 1000.0f / SYSCLOCK_ARM11;
	int cells_read = col_reads();

	if ((mark[5] - mark[0]) * tick_ms < SLOW_MS)
		return;
	if (cells_read)
		log_line("collision cells read: %d\n", cells_read);
	log_line("slow frame: input %.1f, net %.1f, cells %.1f, ",
		 (mark[4] - mark[0]) * tick_ms, (mark[1] - mark[4]) * tick_ms,
		 (mark[2] - mark[1]) * tick_ms);
	log_line("crowd %.1f, gear %.1f ms ", (mark[3] - mark[2]) * tick_ms,
		 (mark[5] - mark[3]) * tick_ms);
	log_line("(net: poll %.1f, entities %.1f, ", g_net_part[0] * tick_ms,
		 g_net_part[1] * tick_ms);
	log_line("battle %.1f, the rest %.1f)\n", g_net_part[2] * tick_ms,
		 g_net_part[3] * tick_ms);
}

/* where each rider was put on its mount, and its mount, for ride() */
static float g_ride_at[XI_ENTITIES][3], g_mount_at[XI_ENTITIES][3];

/*
 * A rider: its mount where it stands, walking or running as it does,
 * and the rider on it, playing its race's motions for that mount
 * (gear_rider()). As the PC client does each frame, the rider's sit
 * point goes to the mount's seat, as both were last posed; until they
 * are, the rider stands where the seat's offset puts it. 1, or 0 when
 * there is no such mount.
 */
static int ride(int i, const struct xi_entity *e, const float at[3], float yaw,
		int motion, float rate)
{
	static const char *const how[] = { "hi", "lk", "un" };
	static const int moves[] = { GEAR_IDLE, GEAR_WALK, GEAR_RUN };
	int mount = e->status == ON_CHOCOBO ? 0 : e->mount;
	int pace = motion == GEAR_WALK				   ? 1 :
		   motion == GEAR_RUN || motion == GEAR_BATTLE_RUN ? 2 :
								     0;
	struct gear_seat s;
	float on[3], seat[3], sit[3], a = 1.5707963f - yaw;
	int set = gear_rider(mount, e->race, &s);
	char name[4];

	if (set < 0)
		return 0;
	if (g_ridden[i] == MOUNT_ID(e->id) &&
	    gear_point(g_ridden[i], s.seat_bone, s.seat, seat) &&
	    gear_point(e->id, s.sit_bone, s.sit, sit)) {
		/* the seat moves on with the mount since it was posed */
		for (int k = 0; k < 3; ++k)
			on[k] = g_ride_at[i][k] + seat[k] - sit[k] + at[k] -
				g_mount_at[i][k];
	} else {
		/* the offset turned as gear.c turns the mount */
		on[0] = at[0] + s.off[0] * cosf(a) - s.off[2] * sinf(a);
		on[1] = at[1] + s.off[1];
		on[2] = at[2] + s.off[0] * sinf(a) + s.off[2] * cosf(a);
	}
	memcpy(g_ride_at[i], on, sizeof(on));
	memcpy(g_mount_at[i], at, sizeof(on));
	snprintf(name, sizeof(name), "%c%s", set ? '0' + set : 'q', how[pace]);
	g_ridden[i] = MOUNT_ID(e->id);
	gear_set_mount(g_ridden[i], mount, at, yaw, moves[pace], rate, s.size);
	return gear_set(e->id, e->race, e->look, on, yaw + s.turn,
			gear_named(name), rate);
}

/* a mount drawn for entity i let go, when it is no longer ridden */
static void unride(int i)
{
	if (g_ridden[i])
		gear_remove(g_ridden[i]);
	g_ridden[i] = 0;
}

/*
 * A fishing rod (tools/mounts3ds.py): a model of its own, mount
 * ROD_FIRST + ROD_BLOCK * the angler's skeleton group + the rod's model
 * (the Look's ranged), drawn where the angler stands only while they
 * fish, as the PC client does, playing fh0 to fhd as the angler plays
 * them. They are in the model's places g_rod_slot (mounts3ds.py's
 * ROD_SLOTS).
 */
#define ROD_ID(id) ((id) | 0x40000000u)
#define ROD_FIRST 0x400
#define ROD_BLOCK 32
static const u8 g_rod_slot[] = { 3,  9,	 10, 11, 13, 14, 15,
				 16, 17, 18, 19, 20, 21, 22 };
/* the skeleton groups of the races 1 to 8 (tools/gear3ds.py's ROD_GROUP) */
static const u8 g_rod_group[] = { 0, 0, 1, 2, 3, 4, 4, 5, 6 };

/* the rod's place for an angler's fishing motion, or -1 */
static int rod_slot(int motion)
{
	static const struct {
		int motion;
		u8 fh;
	} fh[] = {
		{ GEAR_FISH, 0x0 },	      { GEAR_FISH_WAIT, 0x1 },
		{ GEAR_FISH_FIGHT, 0xb },     { GEAR_FISH_FIGHT2, 0xc },
		{ GEAR_FISH_FIGHT3, 0xd },    { GEAR_FISH_CATCH, 0x3 },
		{ GEAR_FISH_ROD_BREAK, 0x5 }, { GEAR_FISH_LINE_BREAK, 0x6 },
		{ GEAR_FISH_MONSTER, 0x7 },   { GEAR_FISH_STOP, 0x9 },
		{ GEAR_FISH_DONE, 0x4 },      { GEAR_FISH_BROKEN, 0xa },
	};

	for (size_t k = 0; k < ARRAY_SIZE(fh); ++k)
		if (fh[k].motion == motion)
			return g_rod_slot[fh[k].fh];
	return -1;
}

/*
 * Entity i's rod while it fishes, else none: in the motion the angler
 * plays now, as far into it, so a cast it plays once starts with it.
 * While the angler stands in the idle for a motion still read, the rod
 * holds the wanted motion's pose.
 */
static void fish_rod(int i, const struct xi_entity *e, const float at[3],
		     float yaw, int motion)
{
	int rod = e->look[8] & 0xfff, slot;
	float time = 0.0f;
	int now = gear_now(e->id, &time);

	/* fishing's end plays to its last frame and stays */
	gear_hold_end(e->id,
		      fishing(e->status) && (motion == GEAR_FISH_DONE ||
					     motion == GEAR_FISH_BROKEN));
	slot = rod_slot(now);
	/* the angler stands in the idle while its motion is read */
	if (slot < 0) {
		slot = rod_slot(motion);
		now = -1;
	}
	if (fishing(e->status) && rod && slot >= 0 && e->race >= 1 &&
	    e->race < ARRAY_SIZE(g_rod_group)) {
		g_rod[i] = ROD_ID(e->id);
		gear_set_mount(g_rod[i],
			       ROD_FIRST + ROD_BLOCK * g_rod_group[e->race] +
				       rod,
			       at, yaw, slot, 1.0f, 1.0f);
		if (now >= 0)
			gear_time(g_rod[i], time);
		return;
	}
	if (g_rod[i])
		gear_remove(g_rod[i]);
	g_rod[i] = 0;
}

static void counts_keep(void);

/* the party's members as the server lists them, logged as they change */
static void log_members(void)
{
	static u32 was;
	u32 sum = (u32)g_zone.nmembers;

	for (int i = 0; i < g_zone.nmembers; ++i) {
		const struct xi_member *p = &g_zone.member[i];

		sum = sum * 31 + p->id;
		sum = sum * 31 +
		      (u32)(p->index | p->party << 16 | p->zone << 18);
	}
	if (sum == was)
		return;
	was = sum;
	log_line("party: %d members\n", g_zone.nmembers);
	for (int i = 0; i < g_zone.nmembers; ++i) {
		const struct xi_member *p = &g_zone.member[i];

		log_line("  %08lx %-15s index %u zone %u party %d%s\n",
			 (unsigned long)p->id, p->name, p->index, p->zone,
			 p->party, p->leader ? " leader" : "");
	}
}

static void net_frame(float dt)
{
	u64 tick = svcGetSystemTick(), was;

	memset(g_net_part, 0, sizeof(g_net_part));
	if (!xi_zone_poll(&g_zone, 0)) {
		on_tab(TAB_MAIN);
		printf("\x1b[18;0Hnetwork: %s\x1b[K\n", g_zone.err);
		on_tab(TAB_DEBUG);
		log_line("network: %s\n", g_zone.err);
		counts_keep();
		g_net = 0;
		g_leave = g_zone.logged_out;
		if (!g_leave)
			lost(g_zone.err);
		return;
	}
	log_members();
	/* a new zone: our character placed again, and the others logged */
	/* put somewhere in the zone: our character placed again there */
	if (g_zone.moved != g_moved) {
		g_moved = g_zone.moved;
		g_placed = 0;
		g_in_line = 1;
	}
	if (g_zone.changes != g_changes) {
		u32 ip = g_zone.ip;

		log_line("zone change %lu: to %lu.%lu.%lu.%lu:%u\n",
			 g_zone.changes, ip >> 24, (ip >> 16) & 255,
			 (ip >> 8) & 255, ip & 255, g_zone.port);
		log_counts(&g_zone);
		g_changes = g_zone.changes;
		g_placed = 0;
		g_walking = 0;
		memset(g_logged, 0, sizeof(g_logged));
		memset(g_status, 0, sizeof(g_status));
		memset(g_cast_until, 0, sizeof(g_cast_until));
		g_foe = 0;
		g_target = -1;
		g_engaged = 0;
		/* arrived: in a line there, it is not taken until left */
		g_in_line = 1;
	}
	/* until the zone answers: what comes, and what our key opens */
	if (!g_zone.logged_in && osGetTime() - g_waited >= 2000) {
		g_waited = osGetTime();
		log_line("waiting: %lu packets, %lu unreadable, %lu not sent\n",
			 g_zone.received, g_zone.unreadable, g_zone.not_sent);
	}
	if (g_zone.logged_in &&
	    ((int)g_zone.zone != g_pack_zone || g_zone.mog_room != g_pack_room))
		zone_pack(g_zone.zone, g_zone.mog_room);
	/* the camera to our character once, when the server first says where */
	if (!g_placed && g_zone.logged_in) {
		/*
		 * standing on the ground, which the server is told with our
		 * next place, as the game does
		 */
		g_me[0] = g_zone.pos[0];
		g_me[1] = ground(g_zone.pos[0], g_zone.pos[1], g_zone.pos[2]);
		g_me[2] = g_zone.pos[2];
		g_me_yaw = g_zone.yaw;
		if (g_zone.speed) {
			g_me_speed = g_zone.speed;
			g_me_speed_base = g_zone.speed_base;
		}
		memcpy(g_zone.pos, g_me, sizeof(g_me));
		to_self();
		g_placed = 1;
		log_line("we are %u, status %u, hp %u%%\n", g_zone.self_index,
			 g_zone.status, g_zone.hpp);
		/* once a zone, not when the server moves us (0x05B, 0x065) */
		{
			static u32 said = ~0u;
			const char *area = name_in(&g_zone_names, g_zone.zone);
			char line[64];

			if (strcmp(area, "?") && said != g_zone.changes) {
				said = g_zone.changes;
				snprintf(line, sizeof(line), "Entering %s.",
					 area);
				chat_line(0, line);
			}
		}
		g_walking = 1;
	}
	was = tick;
	tick = svcGetSystemTick();
	g_net_part[0] = tick - was;
	g_players = g_dressed = g_modelled = g_models_drawn = 0;
	gear_focus(g_me);
	for (int i = 0; i < XI_ENTITIES; ++i) {
		const struct xi_entity *e = &g_zone.entity[i];
		/* players, dressed NPCs (children too) and models: gear.c's */
		int body = gear_body(e->race);
		int dressed = (e->kind == XI_PLAYER || e->kind == XI_DRESSED) &&
			      body;
		/*
		 * a stand-in model is not drawn, though one with a recorded
		 * effect (a home point's crystal) is placed, for the effect
		 */
		int model = e->kind == XI_MODEL && e->model;
		int stand_in = model && !gear_model_shown(e->model);
		int here = e->seen && (!e->hidden || event_shown(e->id)) &&
			   (dressed ||
			    (model && (!stand_in || world_fx(e->model))));
		/*
		 * the server does not say we fight in our own updates: we
		 * know, from what we sent
		 */
		u8 status = e->id == g_login.character && g_engaged &&
					    e->status != 2 && e->status != 3 ?
				    1 :
				    e->status;
		int motion = GEAR_IDLE, ok;
		int dead = status == 2 || status == 3;
		int ours = e->id == g_login.character;
		int run = status == 1 ? GEAR_BATTLE_RUN : GEAR_RUN;
		int log = e->seen && e->id != g_logged[i];

		if (log) {
			g_logged[i] = e->id;
			log_line(
				"%u: %08lx kind %u model %u race %u hide %u status %u %.1f %.1f %.1f %s\n",
				i, e->id, e->kind, e->model, e->race, e->hidden,
				e->status, e->pos[0], e->pos[1], e->pos[2],
				name_of(e->id));
		}
		if (e->seen && !e->hidden && e->kind == XI_DRESSED)
			++g_dressed;
		else if (e->seen && !e->hidden && e->kind == XI_MODEL)
			++g_modelled;
		if (e->kind == XI_OTHER && !log &&
		    e->status != g_other_status[i])
			log_line("%u: %s: status %u to %u\n", i, name_of(e->id),
				 g_other_status[i], e->status);
		g_other_status[i] = e->status;

		if (!here || !dressed ||
		    (status != ON_CHOCOBO && status != ON_MOUNT))
			unride(i);
		if ((!here || !dressed) && g_rod[i]) {
			gear_remove(g_rod[i]);
			g_rod[i] = 0;
		}
		if (!here) {
			if (g_player[i]) {
				gear_remove(g_player[i]);
				log_line(
					"%u: gone: seen %u hide %u kind %u model %u, %lu KB heap free\n",
					i, e->seen, e->hidden, e->kind,
					e->model, heap_free_kb());
			}
			g_player[i] = 0;
			g_shown_ok[i] = 0;
			g_still[i] = STILL;
			g_status[i] = 0;
			continue;
		}
		/* standing in battle, or dead: dying first, once */
		if (dead)
			motion = GEAR_DEAD;
		else if (status == SYNTHESIZING)
			motion = GEAR_SYNTH;
		else if (fishing(status))
			motion = fish_held(status);
		else if (status == RESTING && ours &&
			 osGetTime() - g_stood_ms < STAND_WAIT_MS)
			motion = GEAR_IDLE;
		/* resting kneels, as logging out does; /sit sits */
		else if (status == RESTING)
			motion = GEAR_LOGOUT;
		else if (status == SITTING)
			motion = GEAR_REST;
		else if (g_cast_until[i] > osGetTime())
			motion = GEAR_CAST;
		else if (status == 1)
			motion = GEAR_BATTLE;
		/* our own character where we walk it, not the server's word */
		if (g_walking && e->id == g_login.character) {
			if (e->speed) {
				g_me_speed = e->speed;
				g_me_speed_base = e->speed_base;
			}
			int m = g_me_moving ? run : motion;
			float rate = g_me_moving ?
					     motion_rate(g_me_speed,
							 g_me_speed_base) :
					     1.0f;

			ok = (status == ON_CHOCOBO || status == ON_MOUNT) &&
			     ride(i, e, g_me, g_me_yaw, m, rate);
			if (!ok)
				ok = gear_set(e->id, body, e->look, g_me,
					      g_me_yaw, m, rate);
			fish_rod(i, e, g_me, g_me_yaw, m);
		} else {
			float rate = 1.0f;

			turn(i, e->yaw, !g_shown_ok[i], dt);
			if (glide(i, e))
				g_still[i] = 0.0f;
			else
				g_still[i] += dt;
			if (g_still[i] < STILL && !dead)
				motion = walk_motion(g_pace[i], e->speed_base,
						     run, &rate);

			ok = dressed &&
					     (status == ON_CHOCOBO ||
					      status == ON_MOUNT) &&
					     ride(i, e, g_shown[i],
						  g_shown_yaw[i], motion,
						  rate) ?
				     1 :
			     dressed ?
				     gear_set(e->id, body, e->look, g_shown[i],
					      g_shown_yaw[i], motion, rate) :
			     world_fx(e->model) ?
				     1 :
				     gear_set_model(e->id, e->model, g_shown[i],
						    g_shown_yaw[i], motion,
						    rate);
			if (dressed)
				fish_rod(i, e, g_shown[i], g_shown_yaw[i],
					 motion);
		}
		if (log)
			log_line("%u: %s, %lu KB linear free\n", i,
				 ok ? "drawn" : "not made",
				 (unsigned long)(linearSpaceFree() / 1024));
		/* one drawn before and not now, or its model changed: once */
		if (!log && g_player[i] == e->id &&
		    (!ok || e->model != g_model_was[i]) && !g_unmade[i]) {
			g_unmade[i] = 1;
			log_line(
				"%u: %s: kind %u model %u (was %u) motion %d, %lu KB heap, %lu KB linear free\n",
				i, ok ? "model changed" : "not drawn now",
				e->kind, e->model, g_model_was[i], motion,
				heap_free_kb(),
				(unsigned long)(linearSpaceFree() / 1024));
		}
		if (ok && e->arriving) {
			g_zone.entity[i].arriving = 0;
			effect_on(ARRIVAL_RFX, e->id, e->id);
		}
		if (log || ok)
			g_model_was[i] = e->model;
		if (log)
			g_unmade[i] = 0;
		/* dying, drawing the weapon to fight, sheathing it after */
		if (ok && g_player[i] == e->id && status != g_status[i]) {
			if (dead && g_status[i] != 2 && g_status[i] != 3) {
				gear_play(e->id, GEAR_DIE);
				monster_heard(e->id, MONSTER_DIES);
			} else if (status == SYNTHESIZING) {
				gear_play(e->id, GEAR_SYNTH_START);
			} else if (g_status[i] == SYNTHESIZING) {
				gear_play(e->id, GEAR_SYNTH_END);
			} else if (fishing(status) && fish_once(status) >= 0) {
				gear_play(e->id, fish_once(status));
			} else if (status == RESTING) {
				gear_play(e->id, GEAR_LOGOUT_START);
			} else if (status == SITTING) {
				gear_play(e->id, GEAR_REST_START);
			} else if (g_status[i] == RESTING) {
				/* ours stood up already, as we moved */
				if (!ours ||
				    osGetTime() - g_stood_ms > STAND_WAIT_MS)
					gear_play(e->id, GEAR_LOGOUT_END);
			} else if (g_status[i] == SITTING) {
				gear_play(e->id, GEAR_REST_END);
			} else if (status == 1 && !g_status[i]) {
				gear_play(e->id, GEAR_DRAW);
				if (e->id == g_login.character)
					melee_ahead(e);
			} else if (!status && g_status[i] == 1) {
				gear_play(e->id, GEAR_SHEATHE);
			}
		}
		if (ok && status != g_status[i])
			log_line("%u: status %u to %u, hp %u%%, motion %d\n", i,
				 g_status[i], status, e->hpp, motion);
		g_status[i] = status;
		if (ok) {
			g_player[i] = e->id;
			if (stand_in)
				gear_hide(e->id, 1);
			if (dressed)
				++g_players;
			else
				++g_models_drawn;
		}
	}
	was = tick;
	tick = svcGetSystemTick();
	g_net_part[1] = tick - was;
	if (g_placed && g_walking && !g_logout_ms) {
		check_lines();
		check_submap();
	}
	logchan_set(LOG_BATTLE);
	battle();
	was = tick;
	tick = svcGetSystemTick();
	g_net_part[2] = tick - was;
	basic_messages();
	logchan_set(LOG_SYSTEM);
	emotes();
	notices_poll(&g_zone, name_of);
	events();
	run_event();
	talks();
	chr_watch();
	shops();
	mog_menu();
	music();
	chats();
	trades();
	/* a join request's answer before the invite it brings */
	pf_news();
	invites();
	res_offers();
	pool_news();
	fish_game();
	inspects();
	bazaar_news();
	dbox_news();
	scan_news();
	ls_news();
	black_news();
	xifo_tick();
	bazaar_sales();
	mog_watch();
	g_net_part[3] = svcGetSystemTick() - tick;
}

static void gear_crowd(void)
{
	FILE *f;
	char line[256];
	u32 id = 0, n = 0, kinds = 0;

	f = fopen("sdmc:/3ds/xinet/crowd.txt", "r");
	if (!f)
		return;
	while (fgets(line, sizeof(line), f)) {
		unsigned int race, look[9];
		u16 w[9];
		float at[3], yaw;

		if (sscanf(line, "%u %u %u %u %u %u %u %u %u %u %f %f %f %f",
			   &race, &look[0], &look[1], &look[2], &look[3],
			   &look[4], &look[5], &look[6], &look[7], &look[8],
			   &at[0], &at[1], &at[2], &yaw) != 14)
			continue;
		for (int k = 0; k < 9; ++k)
			w[k] = (u16)look[k];
		gear_set(++id, (int)race, w, at, yaw, GEAR_IDLE, 1.0f);
	}
	fclose(f);
	gear_counts(&n, &kinds);
	printf("gear crowd: %lu characters, %lu kinds\n", n, kinds);
}

/*
 * A server on a private network: ours, the static server
 * (tools/replay/staticserver3ds.py), which takes !zone. To a public one the
 * line would be said aloud.
 */
static int local_server(void)
{
	u32 ip = g_login.server.ip;

	return ip >> 24 == 10 || ip >> 24 == 127 || ip >> 16 == 0xc0a8 ||
	       ip >> 20 == 0xac1;
}

/* the static server's !zone, for a zone number typed on the keyboard */
/*
 * The keyboard's touch goes on after it shuts (its OK is over the Debug
 * tab): touches wait until that one is let go
 */
static int g_touch_held;

static void ask_zone(void)
{
	SwkbdState kb;
	char text[8], line[24];

	if (!g_net || !local_server())
		return;
	swkbdInit(&kb, SWKBD_TYPE_NUMPAD, 2, 3);
	swkbdSetHintText(&kb, "zone number");
	g_touch_held = 1;
	if (swkbdInputText(&kb, text, sizeof(text)) != SWKBD_BUTTON_CONFIRM ||
	    !text[0])
		return;
	snprintf(line, sizeof(line), "!zone %s", text);
	xi_zone_say(&g_zone, 0, line);
	log_line("asked for zone %s\n", text);
}

/* a line of chat said, from the keyboard (the game's Soft Keyboard) */
/* the chat keyboard: 0 flick keys at the log's right, 1 QWERTY across it */
static int g_kb_full;
static int tab_page(int tab);

/* a tell's player, set by the target menu's Chat till it is sent */
static char g_tell_to[16];

/*
 * Where R's line goes, chosen on the Chat tab (chat_mode_next): the
 * game's chat kinds, a tell going to g_tell_name
 */
static const u8 g_chat_modes[] = { 0, 1, 26, 4, 5, 27, 3 };
#define CHAT_MODES ((int)sizeof(g_chat_modes))
static int g_chat_mode;
static char g_tell_name[16];

static int say_kind(void)
{
	int kind = g_chat_modes[g_chat_mode];

	if (g_tell_to[0])
		return 3;
	return kind == 3 && !g_tell_name[0] ? 0 : kind;
}

static const char *say_name(int kind)
{
	return kind == 3  ? (g_tell_to[0] ? g_tell_to : g_tell_name) :
	       kind == 1  ? "shout" :
	       kind == 26 ? "yell" :
	       kind == 4  ? "party" :
	       kind == 5  ? "linkshell" :
	       kind == 27 ? "linkshell 2" :
			    "say";
}

static u32 macro_line(const char *text);

static void say_to(int kind, const char *text)
{
	char line[160];

	/* a command typed, as the game takes one: done as a macro's line */
	if (text[0] == '/') {
		macro_line(text);
		return;
	}

	/* a tell as the game shows ours: ">>Name : text" */
	if (kind == 3) {
		const char *to = g_tell_to[0] ? g_tell_to : g_tell_name;

		xi_zone_tell(&g_zone, to, text);
		snprintf(line, sizeof(line), ">>%s : %s", to, text);
		chat_line(3, line);
		g_tell_to[0] = 0;
		return;
	}
	xi_zone_say(&g_zone, kind, text);
	/* the server does not send our own lines back */
	snprintf(line, sizeof(line), "%s%s: %s",
		 kind == 1  ? "(shout) " :
		 kind == 26 ? "(yell) " :
		 kind == 4  ? "(party) " :
		 kind == 5  ? "(ls) " :
		 kind == 27 ? "(ls2) " :
			      "",
		 name_of(g_login.character), text);
	chat_line((u8)kind, line);
}

static void say_line(void);

/* the target menu's Chat: a tell to the player, on our keyboard */
static void tell(int i)
{
	snprintf(g_tell_to, sizeof(g_tell_to), "%s",
		 name_of(g_zone.entity[i].id));
	say_line();
}

static void say_line(void)
{
	SwkbdState kb;
	char text[100], line[160];
	int kind = say_kind();

	/* our own keyboard, the game going on; the system's without ui.pak */
	if (g_ui && tab_page(g_tab)) {
		kb_open(g_kb_full);
		g_tab_dirty = 1;
		return;
	}
	swkbdInit(&kb, SWKBD_TYPE_NORMAL, 2, sizeof(text) - 1);
	swkbdSetHintText(&kb, say_name(kind));
	g_touch_held = 1;
	if (swkbdInputText(&kb, text, sizeof(text)) == SWKBD_BUTTON_CONFIRM &&
	    text[0])
		say_to(kind, text);
	(void)line;
}

/*
 * The main menu (X, the game's Main Menu), over the whole bottom screen:
 * its first page, then our status, the inventory, what we wear. While it
 * shows, the other text goes to the console no screen shows, as for the
 * map. Each page keeps where its cursor was.
 */
enum {
	MAIN_SHUT,
	MAIN_TOP,
	MAIN_STATUS,
	MAIN_ITEMS,
	MAIN_WORN,
	MAIN_PICK, /* what to wear in a slot */
	MAIN_QUESTS, /* the quest log's areas */
	MAIN_MISSIONS, /* the mission log's stories */
	MAIN_LOG, /* an area's quests, a story's missions or the key items */
	MAIN_LOG_TEXT, /* what the log says of one */
	MAIN_REGIONS, /* Region Info: who holds each region */
	MAIN_INFO_TEXT, /* a page of text: a region's, the time */
	MAIN_STATUS_MENU, /* Status's pages */
	MAIN_STAT_ROWS, /* one of them: levels, skills, currencies... */
	MAIN_SYNTH, /* Synthesis: a crystal and what goes in */
	MAIN_EMOTE, /* Emotes, each sent at the target */
	MAIN_CONFIG, /* our own settings */
	MAIN_PARTY, /* Party: the party flag, leaving */
	MAIN_HOTBAR, /* the cross hotbar's bars, macros and presets */
	MAIN_MACRO, /* one macro's name and lines */
	MAIN_LIB_JOB, /* the macro library: a job's macros */
	MAIN_LIB_TEXT, /* one library macro, to read */
	MAIN_LIB_TYPES, /* the library's Commands: their types */
	MAIN_LINE, /* a macro's line made from lists */
	MAIN_SCAN, /* Widescan: what is around us; A tracks one */
	MAIN_BAZAAR, /* our bazaar's prices, set item by item */
	MAIN_SETS, /* equipment sets: wear one, keep what we wear, lockstyle */
	MAIN_SEA, /* the players /sea found; A tells one */
	MAIN_MOUNTS, /* the mounts we know; A calls one */
	MAIN_BLACK, /* our blacklist; A takes one off */
	MAIN_PF, /* CatsEyeXI's Party Finder: its listings */
	MAIN_PF_REG, /* registering in it */
	MAIN_XSQUAD, /* Forever Offline's: the squad, from the server's panel */
	MAIN_XMATE, /* one squad mate */
	MAIN_XCAMP, /* the camp and who pulls */
	MAIN_XHELP, /* !help's topics */
	MAIN_XCOOP, /* hosting friends' visits */
	MAIN_XQR, /* the invite, as a QR code */
	MAIN_XTEXT, /* one topic's lines */
	/* Chronicle's pages last: they are told apart by >= MAIN_CHR_HOME */
	MAIN_CHR_HOME, /* Chronicle's: a tab's areas, what is under way */
	MAIN_CHR_AREA, /* an area's entries */
	MAIN_CHR_GUIDE, /* an entry's guide */
	MAIN_CHR_LINKS, /* the quests and missions its page links to */
	MAIN_ROE_SUBS, /* Records: a category's sub-categories */
	MAIN_ROE_OBJS, /* a sub-category's objectives */
	MAINS
};
#define MAIN_ROWS 24
static int g_main_at, g_main_top;
static int g_page_at[MAINS], g_page_top[MAINS];

/*
 * With ui.pak the first page is our own, in the game's art (ui.c): a
 * button for each page it opens, two to a row, for the D-pad or a touch.
 * Without it, a list of text.
 */
enum {
	CMD_STATUS,
	CMD_EQUIPMENT,
	CMD_ITEMS,
	CMD_MAGIC,
	CMD_ABILITIES,
	CMD_HOTBAR,
	CMD_PARTY,
	CMD_LINKSHELL,
	CMD_MAP,
	CMD_QUESTS,
	CMD_MISSIONS,
	CMD_KEY_ITEMS,
	CMD_REGION_INFO,
	CMD_TIME,
	CMD_SYNTHESIS,
	CMD_EMOTES,
	CMD_TRADE,
	CMD_CONFIG,
	CMD_WIDESCAN, /* the last ones, as the tabs keep buttons' numbers */
	CMD_BAZAAR,
	CMD_PHOTO,
	CMD_XIFO, /* only on XI: Forever Offline: its page of buttons */
	CMD_XSQUAD, /* that page's */
	CMD_XCAMP,
	CMD_XHELP,
	CMD_XCOOP,
	CMDS
};
static void photo_begin(void);
static const char *const g_cmd_name[CMDS] = {
	"Status",      "Equipment",	  "Items",     "Magic",
	"Abilities",   "Hotbar",	  "Party",     "Linkshell",
	"Map",	       "Quests",	  "Missions",  "Key Items",
	"Region Info", "Current Time",	  "Synthesis", "Emotes",
	"Trade",       "Config",	  "Widescan",  "Bazaar",
	"Photo Mode",  "Forever Offline", "Squad",     "Camp",
	"Help",	       "Co-op",
};
#define CMD_COLS 2
/*
 * The Main Menu's pages, L and R between them: the game's buttons, and
 * on XI: Forever Offline its own. g_cmd is the button picked, as a CMD_
 * number, which the tabs keep too.
 */
#define CMD_PAGES 2
static int g_cmd_page;

/* the buttons on the page shown */
static int cmd_count(void)
{
	return g_cmd_page  ? CMDS - CMD_XSQUAD :
	       xifo_game() ? CMD_XIFO + 1 :
			     CMD_XIFO;
}

/* the button at place i of the page shown */
static int cmd_id(int i)
{
	return g_cmd_page ? CMD_XSQUAD + i : i;
}

/* where button cmd is on the page shown, 0 when it is on another */
static int cmd_place_of(int cmd)
{
	int i = g_cmd_page ? cmd - CMD_XSQUAD : cmd;

	return i >= 0 && i < cmd_count() ? i : 0;
}
#define CMD_X 10
#define CMD_Y 26
#define CMD_W 146
#define CMD_H 16
#define CMD_STEP_X 154
#define CMD_STEP_Y 17
static int g_cmd;
static void open_list(int magic);
static void main_trade(void);
static void page_hotbar(void);
static void hotbar_pad(u32 down);
static int hotbar_rows(void);
static void lib_touch(int px, int py);
static int lb_rows(void);
static void lb_row(int k, struct row *r);

static int hotbar_page(int page)
{
	return page >= MAIN_HOTBAR && page <= MAIN_LINE;
}
static void page_party(void);
static void party_pad(u32 down);
static int party_rows(void);
static void party_command(int what, int i);

static void page_enter(int page)
{
	g_main = page;
	g_main_at = g_page_at[page];
	g_main_top = g_page_top[page];
}

static void page_leave(void)
{
	g_page_at[g_main] = g_main_at;
	g_page_top[g_main] = g_main_top;
}

static const char *const g_jobs[] = {
	"",    "WAR", "MNK", "WHM", "BLM", "RDM", "THF", "PLD",
	"DRK", "BST", "BRD", "RNG", "SAM", "NIN", "DRG", "SMN",
	"BLU", "COR", "PUP", "DNC", "SCH", "GEO", "RUN",
};

static const char *job_name(u8 job)
{
	return job < ARRAY_SIZE(g_jobs) ? g_jobs[job] : "?";
}

/* the inventory's slots that hold an item, the first (gil) left out */
static int inventory(u8 *slots)
{
	int n = 0;

	for (int i = 1; i < XI_BAG_SLOTS; ++i)
		if (g_zone.bag[0][i].id)
			slots[n++] = (u8)i;
	return n;
}

static int worn_slot(int bag, int slot)
{
	for (int k = 0; k < 16; ++k)
		if (g_zone.worn[k].slot && g_zone.worn[k].bag == bag &&
		    g_zone.worn[k].slot == slot)
			return 1;
	return 0;
}

static void main_status(void)
{
	static const char *const stat[7] = { "STR", "DEX", "VIT", "AGI",
					     "INT", "MND", "CHR" };
	const struct xi_stats *s = &g_zone.stats;
	long hp = g_zone.hp ? (long)g_zone.hp :
			      (long)s->hp_max * g_zone.hpp / 100;

	printf("Status\n\n");
	printf("%s %u / %s %u\n\n", job_name(s->job), s->level,
	       job_name(s->sub_job), s->sub_level);
	printf("HP %ld / %ld\nMP %ld\nTP %lu\n\n", hp, (long)s->hp_max,
	       (long)s->mp_max, (unsigned long)g_zone.tp);
	for (int i = 0; i < 7; ++i)
		printf("%s %4u %+d\n", stat[i], s->base[i], s->bonus[i]);
	printf("\nAttack %d  Defence %d\n", s->attack, s->defence);
	printf("Gil %lu\n", (unsigned long)g_zone.bag[0][0].count);
}

static void main_items(void)
{
	u8 slots[XI_BAG_SLOTS];
	int n = inventory(slots);

	printf("Items %d/80\n\n", n);
	for (int r = 0; r < MAIN_ROWS && g_main_top + r < n; ++r) {
		const struct xi_item *it =
			&g_zone.bag[0][slots[g_main_top + r]];

		printf("%c%c%.30s", g_main_top + r == g_main_at ? '>' : ' ',
		       worn_slot(0, slots[g_main_top + r]) ? '*' : ' ',
		       item_name(it->id));
		if (it->count > 1)
			printf(" x%lu", (unsigned long)it->count);
		printf("\n");
	}
}

static const char *const g_slot_name[16] = {
	"Main", "Sub",	"Range", "Ammo", "Head", "Body", "Hands", "Legs",
	"Feet", "Neck", "Waist", "Ear",	 "Ear",	 "Ring", "Ring",  "Back",
};

static void main_worn(void)
{
	printf("Equipment\n\n");
	for (int k = 0; k < 16; ++k) {
		const struct xi_worn *w = &g_zone.worn[k];
		const struct xi_item *it =
			w->slot && w->bag < XI_BAGS && w->slot < XI_BAG_SLOTS ?
				&g_zone.bag[w->bag][w->slot] :
				NULL;

		printf("%-6s %.32s\n", g_slot_name[k],
		       it && it->id ? item_name(it->id) : "-");
	}
}

static void cmd_place(int i, int *x, int *y)
{
	*x = CMD_X + (i % CMD_COLS) * CMD_STEP_X;
	*y = CMD_Y + (i / CMD_COLS) * CMD_STEP_Y;
}

/* our jobs and levels ("WAR75/NIN37"), or "" before the server says */
static void jobs_text(char *out, size_t size)
{
	const struct xi_stats *s = &g_zone.stats;

	out[0] = 0;
	if (s->level)
		snprintf(out, size, "%s%u/%s%u", job_name(s->job), s->level,
			 job_name(s->sub_job), s->sub_level);
}

static const char *tab_label(int slot);

/* the first page with ui.pak: our job and level over the buttons */
static void show_cmds(void)
{
	char jobs[32];

	jobs_text(jobs, sizeof(jobs));
	backdrop(g_cmd_page ? "Forever Offline" : "Main Menu", jobs);
	for (int i = 0; i < cmd_count(); ++i) {
		int x, y, on = cmd_id(i) == g_cmd;

		cmd_place(i, &x, &y);
		ui_frame(x, y, CMD_W, CMD_H, 1.0f, on);
		if (on)
			ui_fill(x + 3, y + 3, x + CMD_W - 3, y + CMD_H - 3,
				LIT);
		ui_print(x + 36, y + 2, g_cmd_name[cmd_id(i)],
			 on ? UI_GOLD : UI_WHITE);
		if (on)
			ui_hand(x + 32, y, CMD_H);
	}
	ui_print(12, 218,
		 keys_named(
			 xifo_game() ?
				 "A: open  L/R: page  Y: put on a tab" :
				 "A: open  B: close  Y or hold: put on a tab"),
		 UI_GREY);
	if (tabpick_is_open()) {
		const char *names[TAB_SLOTS];

		for (int i = 0; i < TAB_SLOTS; ++i)
			names[i] = tab_label(i);
		tabpick_draw(names);
	}
	ui_show(1);
}

/* our HP: the server's, else from its percent of the most */
static long our_hp(void)
{
	return g_zone.hp ? (long)g_zone.hp :
			   (long)g_zone.stats.hp_max * g_zone.hpp / 100;
}

#define HP_COLOUR 0xE8705AFFu
#define MP_COLOUR 0x70D068FFu
#define TP_COLOUR 0x78B0F0FFu
#define TP_MOST 3000

/* a gauge w wide at x, y, part of it full */
static void gauge(float x, float y, float w, float h, long part, long most,
		  u32 colour)
{
	float full = most > 0 ? w * (part > most ? most : part) / most : 0;

	ui_fill(x, y, x + w, y + h, 0x00000080u);
	if (full > 0)
		ui_fill(x, y, x + full, y + h, colour);
}

/* a label and its value at the right of a column, x to x + w */
static void labelled(float x, float y, float w, const char *label,
		     const char *value)
{
	ui_print(x, y, label, UI_GREY);
	ui_print(x + w - ui_print_width(value), y, value, UI_WHITE);
}

static void page_status(void)
{
	static const char *const stat[7] = { "STR", "DEX", "VIT", "AGI",
					     "INT", "MND", "CHR" };
	const struct xi_stats *s = &g_zone.stats;
	char jobs[32], v[32];

	jobs_text(jobs, sizeof(jobs));
	backdrop("Status", jobs);
	ui_frame(LIST_X, LIST_Y, LIST_W, 184, 1.0f, 1);
	snprintf(v, sizeof(v), "%ld/%ld", our_hp(), (long)s->hp_max);
	labelled(20, 40, 132, "HP", v);
	gauge(20, 58, 132, 4, our_hp(), s->hp_max, HP_COLOUR);
	snprintf(v, sizeof(v), "%ld/%ld", (long)g_zone.mp, (long)s->mp_max);
	labelled(20, 66, 132, "MP", v);
	gauge(20, 84, 132, 4, (long)g_zone.mp, s->mp_max, MP_COLOUR);
	snprintf(v, sizeof(v), "%lu", (unsigned long)g_zone.tp);
	labelled(20, 92, 132, "TP", v);
	gauge(20, 110, 132, 4, (long)g_zone.tp, TP_MOST, TP_COLOUR);
	snprintf(v, sizeof(v), "%d", s->attack);
	labelled(20, 126, 132, "Attack", v);
	snprintf(v, sizeof(v), "%d", s->defence);
	labelled(20, 148, 132, "Defence", v);
	snprintf(v, sizeof(v), "%lu", (unsigned long)g_zone.bag[0][0].count);
	labelled(20, 170, 132, "Gil", v);
	for (int i = 0; i < 7; ++i) {
		snprintf(v, sizeof(v), s->bonus[i] ? "%u%+d" : "%u", s->base[i],
			 s->bonus[i]);
		labelled(172, 40 + 22 * i, 128, stat[i], v);
	}
	ui_print(12, 218, "B: back  X: close", UI_GREY);
	ui_show(1);
}

#define WORN_COLOUR 0xA0D8FFFFu

static void item_row(int k, struct row *r)
{
	u8 slots[XI_BAG_SLOTS];
	const struct xi_item *it;

	inventory(slots);
	it = &g_zone.bag[0][slots[k]];
	snprintf(r->left, sizeof(r->left), "%s", item_name(it->id));
	r->icon = it->id;
	if (it->count > 1)
		snprintf(r->right, sizeof(r->right), "x%lu",
			 (unsigned long)it->count);
	if (worn_slot(0, slots[k]) || it->lock == XI_LOCK_LINKSHELL)
		r->colour = WORN_COLOUR;
}

/* the item asked to be thrown away (-1 none), and how many */
static int g_drop_slot = -1;
static u32 g_drop_count;

static void page_items(void)
{
	u8 slots[XI_BAG_SLOTS];
	int n = inventory(slots);
	char count[16], keys[80];

	snprintf(count, sizeof(count), "%d/%d", n,
		 g_zone.bag_size[0] ? g_zone.bag_size[0] - 1 : 80);
	if (g_drop_slot >= 0)
		snprintf(keys, sizeof(keys),
			 "Throw away %lu?  Left/Right: how many  A: yes  B: no",
			 (unsigned long)g_drop_count);
	else
		snprintf(keys, sizeof(keys), "%s",
			 "A: use  Y: on target  Right: drop  SELECT: sort");
	page_list("Items", count, n, g_main_at, g_main_top, item_row,
		  "No items.", keys);
}

u32 count_step(u32 count, int up);

/*
 * Right asks to throw an item away (0x028), as the shop asks a sale:
 * Left and Right how many, A throws them, B keeps them. There is no
 * getting them back. 1 when the press was the prompt's.
 */
static int item_drop_pad(u32 down, int slot)
{
	const struct xi_item *it;

	if (g_drop_slot < 0) {
		if (!(down & KEY_DRIGHT) || slot < 0)
			return 0;
		g_drop_slot = slot;
		g_drop_count = g_zone.bag[0][slot].count;
		return 1;
	}
	it = &g_zone.bag[0][g_drop_slot];
	if (down & KEY_DRIGHT && g_drop_count < it->count)
		g_drop_count += count_step(g_drop_count, 1);
	else if (down & KEY_DLEFT && g_drop_count > 1)
		g_drop_count -= count_step(g_drop_count, 0);
	if (g_drop_count > it->count)
		g_drop_count = it->count;
	if (down & KEY_A && it->id && g_drop_count) {
		xi_zone_drop(&g_zone, 0, (u8)g_drop_slot, g_drop_count);
		log_line("drop %u x%lu from slot %d\n", it->id,
			 (unsigned long)g_drop_count, g_drop_slot);
	}
	if (down & (KEY_A | KEY_B))
		g_drop_slot = -1;
	return 1;
}

/*
 * The game's grid of the 16 slots, by row: weapons, then head, neck and
 * ears, body, hands and rings, back, waist, legs and feet. g_main_at is
 * the slot (as g_slot_name), its cell where it shows.
 */
#define EQ_X 104
#define EQ_Y 32
#define EQ_W 52
#define EQ_H 44
static const u8 g_cell_slot[16] = {
	0, 1, 2, 3, 4, 9, 11, 12, 5, 6, 13, 14, 15, 10, 7, 8,
};

static int slot_cell(int slot)
{
	for (int c = 0; c < 16; ++c)
		if (g_cell_slot[c] == slot)
			return c;
	return 0;
}

/* the cell under a touch, or -1 */
static int worn_cell_at(int px, int py)
{
	int col = (px - EQ_X) / EQ_W, row = (py - EQ_Y) / EQ_H;

	if (px < EQ_X || py < EQ_Y || col > 3 || row > 3)
		return -1;
	return row * 4 + col;
}

/* the D-pad about the grid, round at its edges */
static void worn_move(u32 down)
{
	int c = slot_cell(g_main_at);

	if (down & KEY_DRIGHT)
		c = c / 4 * 4 + (c + 1) % 4;
	if (down & KEY_DLEFT)
		c = c / 4 * 4 + (c + 3) % 4;
	if (down & KEY_DDOWN)
		c = (c + 4) % 16;
	if (down & KEY_DUP)
		c = (c + 12) % 16;
	g_main_at = g_cell_slot[c];
}

static void page_worn(void)
{
	static const char *const stat[7] = { "STR", "DEX", "VIT", "AGI",
					     "INT", "MND", "CHR" };
	const struct xi_stats *s = &g_zone.stats;
	char jobs[32], v[32];

	jobs_text(jobs, sizeof(jobs));
	backdrop("Equipment", jobs);
	/* the stats, beside the grid */
	ui_frame(LIST_X, EQ_Y - 2, EQ_X - LIST_X - 4, 4 * EQ_H + 4, 1.0f, 1);
	snprintf(v, sizeof(v), "%ld", (long)s->hp_max);
	ui_print_small(14, EQ_Y + 4, "HP", UI_GREY);
	ui_print_small(EQ_X - 12 - ui_small_width(v), EQ_Y + 4, v, UI_WHITE);
	snprintf(v, sizeof(v), "%ld", (long)s->mp_max);
	ui_print_small(14, EQ_Y + 18, "MP", UI_GREY);
	ui_print_small(EQ_X - 12 - ui_small_width(v), EQ_Y + 18, v, UI_WHITE);
	for (int i = 0; i < 7; ++i) {
		float y = EQ_Y + 38 + 14 * i;

		snprintf(v, sizeof(v), s->bonus[i] ? "%u%+d" : "%u", s->base[i],
			 s->bonus[i]);
		ui_print_small(14, y, stat[i], UI_GREY);
		ui_print_small(EQ_X - 12 - ui_small_width(v), y, v, UI_WHITE);
	}
	/* the slots: each its name, and the name of what is worn there */
	for (int c = 0; c < 16; ++c) {
		int slot = g_cell_slot[c];
		float x = EQ_X + (c % 4) * EQ_W, y = EQ_Y + (c / 4) * EQ_H;
		const struct xi_worn *w = &g_zone.worn[slot];
		const struct xi_item *it =
			w->slot && w->bag < XI_BAGS && w->slot < XI_BAG_SLOTS ?
				&g_zone.bag[w->bag][w->slot] :
				NULL;
		char name[40];

		ui_fill(x + 1, y + 1, x + EQ_W - 1, y + EQ_H - 1,
			slot == g_main_at ? LIT : 0x10182890u);
		ui_print_small(x + 4, y + 3, g_slot_name[slot],
			       slot == g_main_at ? UI_GOLD : UI_GREY);
		if (it && it->id)
			item_icon(it->id, x + EQ_W - ICON_PX - 2, y + 2);
		snprintf(name, sizeof(name), "%s",
			 it && it->id ? item_name(it->id) : "");
		/* two lines of what is worn, cut where it will not fit */
		{
			char second[40] = "";
			size_t n = strlen(name);

			fit_small(name, sizeof(name), EQ_W - 6);
			if (strlen(name) < n && it && it->id) {
				snprintf(second, sizeof(second), "%s",
					 item_name(it->id) + strlen(name));
				fit_small(second, sizeof(second), EQ_W - 6);
			}
			ui_print_small(x + 3, y + 17, name, UI_WHITE);
			ui_print_small(x + 3, y + 29, second, UI_WHITE);
		}
	}
	snprintf(v, sizeof(v), "Gil %lu",
		 (unsigned long)g_zone.bag[0][0].count);
	ui_print_small(EQ_X + 4 * EQ_W - ui_small_width(v), EQ_Y + 4 * EQ_H + 6,
		       v, UI_WHITE);
	ui_print(12, 218, "A: change  Y: sets  B: back  X: close", UI_GREY);
	ui_show(1);
}

/*
 * The pieces we could wear in an equipment slot (Equipment's A): first
 * taking off what is there, then the gear in the inventory and the
 * wardrobes that the slot, our main job, level and race allow
 */
#define PICKS (5 * XI_BAG_SLOTS + 1)
#define PICK_REMOVE 0xff
static const u8 g_gear_bags[] = { 0, 8, 10, 11, 12 };
static struct {
	u8 bag, slot;
} g_pick[PICKS];
static int g_npick, g_pick_slot;

/* the equipment slot an item in a bag is worn in, or -1 */
static int worn_in(int bag, int slot)
{
	for (int k = 0; k < 16; ++k)
		if (g_zone.worn[k].slot && g_zone.worn[k].bag == bag &&
		    g_zone.worn[k].slot == slot)
			return k;
	return -1;
}

static void list_picks(void)
{
	g_npick = 0;
	g_pick[g_npick].bag = PICK_REMOVE;
	g_pick[g_npick++].slot = 0;
	for (u32 b = 0; b < ARRAY_SIZE(g_gear_bags); ++b)
		for (int i = 1; i < XI_BAG_SLOTS && g_npick < PICKS; ++i) {
			u8 bag = g_gear_bags[b];

			if (!g_zone.bag[bag][i].id ||
			    !fits_slot(g_zone.bag[bag][i].id, g_pick_slot))
				continue;
			g_pick[g_npick].bag = bag;
			g_pick[g_npick++].slot = (u8)i;
		}
}

/* what the picks were made of, to the log */
static void log_picks(void)
{
	const struct xi_stats *s = &g_zone.stats;
	int logged = 0;
	u8 race = g_zone.self_index < XI_ENTITIES ?
			  g_zone.entity[g_zone.self_index].race :
			  0;

	log_line(
		"picks for slot %d: job %u level %u race %u, %lu gear, %d picks\n",
		g_pick_slot, s->job, s->level, race, (unsigned long)g_ngear,
		g_npick - 1);
	for (u32 b = 0; b < ARRAY_SIZE(g_gear_bags); ++b)
		for (int i = 1; i < XI_BAG_SLOTS && logged < 24; ++i) {
			u16 id = g_zone.bag[g_gear_bags[b]][i].id, races = 0;
			u16 level = 0, slots;
			u32 jobs = 0;

			if (!id)
				continue;
			slots = gear_slots(id, &races, &level, &jobs);
			log_line(
				"  %u/%d: %u slots %x races %x level %u jobs %lx\n",
				g_gear_bags[b], i, id, slots, races, level,
				(unsigned long)jobs);
			++logged;
		}
}

static void pick_row(int k, struct row *r)
{
	int at;

	if (g_pick[k].bag == PICK_REMOVE) {
		snprintf(r->left, sizeof(r->left), "Remove");
		r->colour = UI_GREY;
		return;
	}
	at = worn_in(g_pick[k].bag, g_pick[k].slot);
	snprintf(r->left, sizeof(r->left), "%s",
		 item_name(g_zone.bag[g_pick[k].bag][g_pick[k].slot].id));
	r->icon = g_zone.bag[g_pick[k].bag][g_pick[k].slot].id;
	if (at == g_pick_slot) {
		snprintf(r->right, sizeof(r->right), "Now");
	} else if (at >= 0) {
		snprintf(r->right, sizeof(r->right), "%s", g_slot_name[at]);
		r->colour = WORN_COLOUR;
	} else if (g_pick[k].bag) {
		snprintf(r->right, sizeof(r->right), "Wardrobe");
	}
}
