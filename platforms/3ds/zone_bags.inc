/*
 * Part of zone_main.c, which includes it:
 * bags, shops, trades and guilds.
 */

/* a job ability in the recast list is marked by LB_JA_MARK */
#define LB_JA_MARK 0x8000

static void lb_list(int names)
{
	g_lb_n = 0;
	switch (names) {
	case LBN_SPELL:
		lb_bits(g_zone.spells, 1024, 0);
		break;
	case LBN_JA:
		lb_bits(g_zone.job_abilities, 512, 0);
		break;
	case LBN_WS:
		lb_bits(g_zone.weapon_skills, 512, 0);
		break;
	case LBN_PET:
		lb_bits(g_zone.pet_abilities, 512, 0);
		break;
	case LBN_RECAST:
		lb_bits(g_zone.spells, 1024, 0);
		lb_bits(g_zone.job_abilities, 512, LB_JA_MARK);
		break;
	case LBN_ITEM:
	case LBN_GEAR:
		lb_items(names == LBN_GEAR);
		break;
	case LBN_SECONDS:
		for (int i = 1; i <= 10; ++i)
			g_lb_ids[g_lb_n++] = (u16)i;
		break;
	case LBN_PRESET:
		for (int i = 1; i <= g_hb.npresets; ++i)
			g_lb_ids[g_lb_n++] = (u16)i;
		break;
	}
}

static const char *lb_name(int names, u16 id)
{
	static char text[40];

	switch (names) {
	case LBN_SPELL:
		return name_in(&g_spell_names, id);
	case LBN_JA:
		return name_in(&g_ability_names, (u16)(512 + id));
	case LBN_WS:
		return name_in(&g_ability_names, id);
	case LBN_PET:
		return name_in(&g_ability_names, (u16)(1024 + id));
	case LBN_RECAST:
		return id & LB_JA_MARK ?
			       name_in(&g_ability_names,
				       (u16)(512 + (id & ~LB_JA_MARK))) :
			       name_in(&g_spell_names, id);
	case LBN_ITEM:
	case LBN_GEAR:
		return item_name(id);
	case LBN_PRESET:
		snprintf(text, sizeof(text), "%u: %s", id,
			 g_hb.preset[id - 1].name);
		return text;
	default:
		snprintf(text, sizeof(text), "%u second%s", id,
			 id == 1 ? "" : "s");
		return text;
	}
}

static int lb_rows(void)
{
	return g_lb_step == 0 ? (int)ARRAY_SIZE(g_lb) :
	       g_lb_step == 1 ? g_lb_n :
				lb_target_rows(g_lb[g_lb_cmd].targets);
}

static void lb_row(int k, struct row *r)
{
	int names = g_lb[g_lb_cmd].names, targets = g_lb[g_lb_cmd].targets;

	if (g_lb_step == 0) {
		snprintf(r->left, sizeof(r->left), "%s", g_lb[k].label);
		snprintf(r->right, sizeof(r->right), "%s", g_lb[k].word);
	} else if (g_lb_step == 1) {
		snprintf(r->left, sizeof(r->left), "%s",
			 lb_name(names, g_lb_ids[k]));
		if (names == LBN_ITEM || names == LBN_GEAR)
			r->icon = g_lb_ids[k];
	} else {
		snprintf(r->left, sizeof(r->left), "%s",
			 lb_target_label(targets, k));
		if (targets != LBT_SLOT)
			snprintf(r->right, sizeof(r->right), "<%s>",
				 lb_target_tag(targets, k));
	}
}

/* the line made, into the macro, and back to it */
static void lb_finish(const char *tag)
{
	struct hb_macro *m = &g_hb.macro[g_hb_edit];
	char *line = m->line[g_lb_line];
	const char *word = g_lb[g_lb_cmd].word;
	int names = g_lb[g_lb_cmd].names;

	if (!word[0])
		line[0] = 0;
	else if (g_lb[g_lb_cmd].targets == LBT_SLOT)
		snprintf(line, HB_LINE, "%s %s \"%s\"", word, tag, g_lb_name);
	else if (names == LBN_SECONDS || names == LBN_PRESET ||
		 names == LBN_TEXT)
		snprintf(line, HB_LINE, "%s %s", word, g_lb_name);
	else if (names && tag)
		snprintf(line, HB_LINE, "%s \"%s\" <%s>", word, g_lb_name, tag);
	else if (names)
		snprintf(line, HB_LINE, "%s \"%s\"", word, g_lb_name);
	else
		snprintf(line, HB_LINE, "%s <%s>", word, tag);
	hotbar_save();
	page_leave();
	page_enter(MAIN_MACRO);
	g_main_at = g_lb_line + 1;
}

static void lb_step(int step)
{
	g_lb_step = step;
	g_main_at = g_main_top = 0;
}

static void lb_pad(u32 down)
{
	int names = g_lb[g_lb_cmd].names, targets;

	if (down & KEY_B) {
		if (g_lb_step == 2 && names)
			lb_step(1);
		else if (g_lb_step)
			lb_step(0);
		else
			page_enter(MAIN_MACRO);
		return;
	}
	if (!(down & KEY_A) || g_main_at >= lb_rows())
		return;
	if (g_lb_step == 0) {
		g_lb_cmd = g_main_at;
		names = g_lb[g_lb_cmd].names;
		g_lb_name[0] = 0;
		if (names == LBN_TEXT) {
			if (type_text(g_lb[g_lb_cmd].label, g_lb_name,
				      sizeof(g_lb_name)))
				lb_finish(NULL);
		} else if (names) {
			lb_list(names);
			lb_step(1);
		} else if (g_lb[g_lb_cmd].targets) {
			lb_step(2);
		} else {
			lb_finish(NULL);
		}
		return;
	}
	targets = g_lb[g_lb_cmd].targets;
	if (g_lb_step == 1) {
		u16 id = g_lb_ids[g_main_at];

		if (names == LBN_SECONDS || names == LBN_PRESET)
			snprintf(g_lb_name, sizeof(g_lb_name), "%u", id);
		else
			snprintf(g_lb_name, sizeof(g_lb_name), "%s",
				 lb_name(names, id));
		if (targets)
			lb_step(2);
		else
			lb_finish(NULL);
		return;
	}
	lb_finish(lb_target_tag(targets, g_main_at));
}

static void hotbar_pad(u32 down)
{
	u32 move = down & (KEY_DUP | KEY_DDOWN);

	/* the Bars' L and R choose the bar, not a page */
	if (g_main == MAIN_MACRO || g_hb_tab != HB_TAB_BARS)
		move |= down & (KEY_L | KEY_R);
	list_move(move, hotbar_rows(), PAGE_ROWS, &g_main_at, &g_main_top);
	if (g_main == MAIN_MACRO) {
		macro_page_pad(down);
		return;
	}
	if (g_main == MAIN_LIB_TYPES) {
		lib_types_pad(down);
		return;
	}
	if (g_main == MAIN_LIB_JOB || g_main == MAIN_LIB_TEXT) {
		lib_pad(down);
		return;
	}
	if (g_main == MAIN_LINE) {
		lb_pad(down);
		return;
	}
	if (down & KEY_B) {
		g_hb_moving = -1;
		page_leave();
		page_enter(MAIN_TOP);
		return;
	}
	if (down & KEY_SELECT) {
		g_hb_tab = (g_hb_tab + 1) % HB_TABS;
		g_hb_moving = -1;
		/* the library opens at our job */
		if (g_hb_tab == HB_TAB_LIBRARY)
			g_lib_job = g_zone.stats.job < LIB_CELLS ?
					    g_zone.stats.job :
					    0;
		g_main_at = g_main_top = 0;
		return;
	}
	if (g_hb_tab == HB_TAB_BARS)
		bars_pad(down);
	else if (g_hb_tab == HB_TAB_MACROS)
		macros_pad(down);
	else if (g_hb_tab == HB_TAB_LIBRARY)
		lib_grid_pad(down);
	else
		presets_pad(down);
	list_move(0, hotbar_rows(), PAGE_ROWS, &g_main_at, &g_main_top);
}

/* a count's step: 1 to 9 by one, then 10 to 90 by ten, and so on */
u32 count_step(u32 count, int up)
{
	u32 step = 1;

	while (step * 10 <= (up ? count : count - 1))
		step *= 10;
	return step;
}

/*
 * Our offer in a player trade, every slot of its window sent again: gil
 * (inventory slot 0) as item 0xFFFF, the slots past the offer emptied.
 * A change takes back both sides' confirming, as the game's does.
 */
static void trade_send(void)
{
	for (int k = 0; k < XI_TRADE_WINDOW; ++k) {
		int slot = k < g_noffer ? g_offer_slot[k] : 0;

		xi_zone_trade_put(&g_zone, k,
				  k >= g_noffer ? 0 :
				  slot == 0	? 0xFFFF :
						  g_zone.bag[0][slot].id,
				  (u8)slot,
				  k < g_noffer ? g_offer_count[k] : 0);
	}
	g_we_ok = g_they_ok = 0;
}

static void trade_close(void)
{
	g_ptrade = 0;
	g_noffer = 0;
	g_menu = 0;
	g_menu_list = 0;
	show_menu();
}

/*
 * The trade's list: A puts the slot's item in the offer or takes it out,
 * left and right change how many, Y hands the offer to the target (an
 * NPC) or confirms it (a player's trade), B lets it go
 */
static int trade_pad(u32 down)
{
	int slot = g_menu_n ? g_menu_ids[g_menu_at] : -1;
	int o = slot >= 0 ? offered(slot) : -1;
	u32 have = slot >= 0 ? g_zone.bag[0][slot].count : 0;

	if (down & KEY_A && slot >= 0) {
		if (o >= 0) {
			--g_noffer;
			memmove(g_offer_slot + o, g_offer_slot + o + 1,
				g_noffer - o);
			memmove(g_offer_count + o, g_offer_count + o + 1,
				(g_noffer - o) * sizeof(*g_offer_count));
		} else if (g_noffer < XI_TRADE_SLOTS) {
			g_offer_slot[g_noffer] = (u8)slot;
			g_offer_count[g_noffer++] = slot == 0 ? 1 : have;
		}
		if (g_ptrade)
			trade_send();
		return 1;
	}
	if (down & (KEY_DLEFT | KEY_DRIGHT) && o >= 0) {
		u32 c = g_offer_count[o];

		if (down & KEY_DRIGHT)
			c += count_step(c, 1);
		else if (c > 1)
			c -= count_step(c, 0);
		g_offer_count[o] = c > have ? have : c;
		if (g_ptrade)
			trade_send();
		return 1;
	}
	if (g_ptrade && down & KEY_Y) {
		xi_zone_trade_answer(&g_zone, XI_TRADE_CONFIRM);
		g_we_ok = 1;
		say_long("You confirm the trade.");
		return 1;
	}
	if (g_ptrade && down & KEY_B) {
		xi_zone_trade_answer(&g_zone, XI_TRADE_CANCEL);
		say_long("Trade cancelled.");
		trade_close();
		return 1;
	}
	if (down & KEY_Y) {
		if (g_noffer && g_target >= 0) {
			xi_zone_trade(&g_zone, g_zone.entity[g_target].id,
				      (u16)g_target, g_offer_slot,
				      g_offer_count, g_noffer);
			log_line("trade %d to %u: %s\n", g_noffer, g_target,
				 name_of(g_zone.entity[g_target].id));
		}
		g_noffer = 0;
		g_menu = 0;
		return 1;
	}
	if (down & KEY_B)
		g_noffer = 0;
	return 0;
}

/*
 * A shop's page, which the server opens (0x03E) after its list (0x03C):
 * what it sells and its prices, or what we hold. Y goes from one to the
 * other, left and right choose how many, A buys, or asks the price and
 * then, A again, sells.
 */
static int g_shop_at, g_shop_top;
static u32 g_shop_count = 1;
static u32 g_shop_opens, g_shop_bought, g_shop_bag;
static u32 g_appraisals;
static int g_asked; /* a price asked for, not yet come */
static int g_priced; /* a price come: A sells, B does not */
static u8 g_sell_slots[XI_BAG_SLOTS];
static int g_nsell;

static void sell_list(void)
{
	g_nsell = 0;
	for (int i = 1; i < XI_BAG_SLOTS; ++i)
		if (g_zone.bag[0][i].id && g_zone.bag[0][i].count)
			g_sell_slots[g_nsell++] = (u8)i;
}

static int shop_rows(void)
{
	if (g_guild)
		return g_shop == SHOP_BUY ? g_zone.nguild_buy :
					    g_zone.nguild_sell;
	return g_shop == SHOP_BUY ? g_zone.nshop : g_nsell;
}

/* the inventory slot holding item, and how many it holds; 0 for none */
static int held_slot(u16 item, u32 *count)
{
	for (int i = 1; i < XI_BAG_SLOTS; ++i)
		if (g_zone.bag[0][i].id == item && g_zone.bag[0][i].count) {
			*count = g_zone.bag[0][i].count;
			return i;
		}
	*count = 0;
	return 0;
}

/*
 * A guild's row: what it sells with its stock and price, or what it
 * buys with how many more it takes and its price, grey when we hold
 * none of it
 */
static void guild_row(int k, struct row *r)
{
	const struct xi_guild_item *it = g_shop == SHOP_BUY ?
						 &g_zone.guild_buy[k] :
						 &g_zone.guild_sell[k];
	u32 have;

	snprintf(r->left, sizeof(r->left), "%s", item_name(it->item));
	r->icon = it->item;
	if (g_shop == SHOP_BUY) {
		snprintf(r->right, sizeof(r->right), "x%u  %ld gil", it->count,
			 (long)it->price);
		if (!it->count)
			r->colour = UI_GREY;
		return;
	}
	snprintf(r->right, sizeof(r->right), "%u/%u  %ld gil", it->count,
		 it->most, (long)it->price);
	if (!held_slot(it->item, &have) || it->count >= it->most)
		r->colour = UI_GREY;
}

static void shop_row(int k, struct row *r)
{
	if (g_guild) {
		guild_row(k, r);
		return;
	}
	if (g_shop == SHOP_BUY) {
		const struct xi_shop_item *it = &g_zone.shop[k];

		snprintf(r->left, sizeof(r->left), "%s", item_name(it->item));
		r->icon = it->item;
		snprintf(r->right, sizeof(r->right), "%lu gil",
			 (unsigned long)it->price);
		return;
	}
	snprintf(r->left, sizeof(r->left), "%s",
		 item_name(g_zone.bag[0][g_sell_slots[k]].id));
	r->icon = g_zone.bag[0][g_sell_slots[k]].id;
	if (g_zone.bag[0][g_sell_slots[k]].count > 1)
		snprintf(r->right, sizeof(r->right), "%lu",
			 (unsigned long)g_zone.bag[0][g_sell_slots[k]].count);
}

static void show_shop(void)
{
	char gil[24], keys[64];

	if (!g_ui || !g_shop) {
		page_closed();
		return;
	}
	if (g_shop == SHOP_MENUS) {
		menus_draw();
		return;
	}
	snprintf(gil, sizeof(gil), "%lu gil",
		 (unsigned long)g_zone.bag[0][0].count);
	if (g_priced)
		snprintf(keys, sizeof(keys), "Sell for %lu gil?  A: yes  B: no",
			 (unsigned long)g_zone.appraise_price);
	else if (g_asked)
		snprintf(keys, sizeof(keys), "Asking the price...");
	else
		snprintf(keys, sizeof(keys),
			 "%s %lu  Left/Right: how many  Y: %s",
			 g_shop == SHOP_BUY ? "A: buy" : "A: sell",
			 (unsigned long)g_shop_count,
			 g_shop == SHOP_BUY ? "sell" : "buy");
	page_list(g_guild ?
			  (g_shop == SHOP_BUY ? "Guild: Buy" : "Guild: Sell") :
		  g_shop == SHOP_BUY ? "Buy" :
				       "Sell",
		  gil, shop_rows(), g_shop_at, g_shop_top, shop_row,
		  g_shop == SHOP_BUY ? "Nothing for sale." : "Nothing to sell.",
		  keys);
}

static void shop_set(int page)
{
	g_shop = page;
	g_shop_at = g_shop_top = 0;
	g_shop_count = 1;
	g_asked = g_priced = 0;
	sell_list();
	show_shop();
}

/*
 * A guild shop: opened or closed (0x086), its lists come, and what we
 * bought or sold, said as the game says it
 */
static void guilds(void)
{
	static u32 opens, lists, trades;
	char line[96];

	if (g_zone.guild_opens != opens) {
		opens = g_zone.guild_opens;
		if (g_zone.guild_state) {
			say_long(g_zone.guild_state == 2 ?
					 "The guild is closed today." :
					 "The guild is closed now.");
		} else if (g_ui) {
			forget_said();
			g_menu = 0;
			g_guild = 1;
			g_zone.nguild_buy = g_zone.nguild_sell = 0;
			xi_zone_guild_list(&g_zone, 0);
			shop_set(SHOP_BUY);
		}
	}
	if (g_zone.guild_lists != lists) {
		lists = g_zone.guild_lists;
		if (g_guild && g_shop)
			show_shop();
	}
	if (g_zone.guild_trades == trades)
		return;
	trades = g_zone.guild_trades;
	if (g_zone.guild_traded > 0)
		snprintf(line, sizeof(line), "You %s %d %s.",
			 g_zone.guild_sold ? "sold" : "bought",
			 g_zone.guild_traded, item_name(g_zone.guild_item));
	else
		snprintf(line, sizeof(line), "You could not %s it.",
			 g_zone.guild_sold ? "sell" : "buy");
	chat_line(0, line);
	if (g_guild && g_shop)
		show_shop();
}

/* A on a guild's row: buys, or sells from the first stack we hold */
static void guild_trade(void)
{
	const struct xi_guild_item *it = g_shop == SHOP_BUY ?
						 &g_zone.guild_buy[g_shop_at] :
						 &g_zone.guild_sell[g_shop_at];
	u32 have;
	int slot = held_slot(it->item, &have);

	if (g_shop == SHOP_BUY) {
		xi_zone_guild_trade(&g_zone, it->item, 0, (int)g_shop_count, 0);
	} else if (slot) {
		xi_zone_guild_trade(
			&g_zone, it->item, slot,
			(int)(g_shop_count < have ? g_shop_count : have), 1);
	}
	log_line("guild: %s %lu of %u\n", g_shop == SHOP_BUY ? "buy" : "sell",
		 (unsigned long)g_shop_count, it->item);
}

/* the server's shop: opened, a price, a purchase, the inventory changed */
static void shops(void)
{
	if (menus_poll(&g_zone, &g_login) && g_ui) {
		forget_said();
		g_menu = 0;
		g_shop = SHOP_MENUS;
		show_shop();
	}
	if (g_shop == SHOP_MENUS)
		return;
	guilds();
	if (g_zone.shop_opens != g_shop_opens) {
		g_shop_opens = g_zone.shop_opens;
		g_guild = 0;
		log_line("shop: %u items\n", g_zone.nshop);
		forget_said();
		g_menu = 0;
		shop_set(SHOP_BUY);
	}
	if (!g_shop)
		return;
	if (g_zone.appraisals != g_appraisals) {
		g_appraisals = g_zone.appraisals;
		if (g_asked) {
			g_asked = 0;
			g_priced = 1;
			show_shop();
		}
	}
	if (g_zone.bought != g_shop_bought) {
		u16 at = g_zone.bought_index;
		char line[96];

		g_shop_bought = g_zone.bought;
		for (int k = 0; k < g_zone.nshop; ++k)
			if (g_zone.shop[k].index == at) {
				snprintf(line, sizeof(line),
					 "You bought %lu %s.",
					 (unsigned long)g_zone.bought_count,
					 item_name(g_zone.shop[k].item));
				chat_line(0, line);
			}
	}
	if (g_zone.bag_changes != g_shop_bag) {
		g_shop_bag = g_zone.bag_changes;
		if (g_shop == SHOP_SELL && !g_priced) {
			sell_list();
			if (g_shop_at >= g_nsell)
				g_shop_at = g_nsell ? g_nsell - 1 : 0;
		}
		show_shop();
	}
}

static void shop_pad(u32 down)
{
	int n = shop_rows();
	u32 most;

	if (g_shop == SHOP_MENUS && !menus_pad(down)) {
		g_shop = 0;
		page_closed();
	}
	if (!down || g_shop == SHOP_MENUS)
		return;
	if (g_priced || g_asked) {
		if (g_priced && down & KEY_A) {
			xi_zone_shop_sell(&g_zone);
			log_line("shop: sold slot %u for %lu\n",
				 g_zone.appraise_slot,
				 (unsigned long)g_zone.appraise_price);
		}
		if (down & (KEY_A | KEY_B))
			g_asked = g_priced = 0;
		show_shop();
		return;
	}
	if (down & (KEY_DUP | KEY_DDOWN | KEY_L | KEY_R)) {
		list_move(down, n, PAGE_ROWS, &g_shop_at, &g_shop_top);
		g_shop_count = 1;
	}
	most = g_shop == SHOP_BUY || g_guild ? 99 :
	       n ? g_zone.bag[0][g_sell_slots[g_shop_at]].count :
		   1;
	if (down & KEY_DRIGHT)
		g_shop_count += count_step(g_shop_count, 1);
	else if (down & KEY_DLEFT && g_shop_count > 1)
		g_shop_count -= count_step(g_shop_count, 0);
	if (g_shop_count > most)
		g_shop_count = most;
	if (down & KEY_A && n && g_guild) {
		guild_trade();
	} else if (down & KEY_A && n && g_shop == SHOP_BUY) {
		xi_zone_shop_buy(&g_zone, g_zone.shop[g_shop_at].index,
				 g_shop_count);
		log_line("shop: buy %lu of %u\n", (unsigned long)g_shop_count,
			 g_zone.shop[g_shop_at].item);
	} else if (down & KEY_A && n) {
		u8 slot = g_sell_slots[g_shop_at];

		xi_zone_shop_appraise(&g_zone, slot, g_zone.bag[0][slot].id,
				      g_shop_count);
		g_asked = 1;
	}
	if (down & KEY_Y) {
		if (g_guild)
			xi_zone_guild_list(&g_zone, g_shop == SHOP_BUY);
		shop_set(g_shop == SHOP_BUY ? SHOP_SELL : SHOP_BUY);
		return;
	}
	if (down & KEY_B) {
		g_shop = 0;
		page_closed();
		return;
	}
	show_shop();
}

/*
 * Our bags: Y goes from bag to bag (those we have). In another bag, A
 * moves the stack under the cursor to the inventory. In the inventory,
 * A asks where it goes ("Move to", g_bag_to): the bags that take it
 * here, each with its free slots, the one used last first; A moves it,
 * B keeps it. The Mog Safes, the Storage and the Mog Locker take items
 * only in our Mog House, so out of it they are not offered. The
 * Wardrobes take only gear, which the server checks.
 */
static const char *const g_bag_name[] = {
	"Inventory",	  "Mog Safe",	 "Storage",	   "",
	"Mog Locker",	  "Mog Satchel", "Mog Sack",	   "Mog Case",
	"Mog Wardrobe",	  "Mog Safe 2",	 "Mog Wardrobe 2", "Mog Wardrobe 3",
	"Mog Wardrobe 4",
};
#define BAGS_SHOWN XI_BAGS
static int g_bag, g_bag_at, g_bag_top;
static u8 g_bag_slots[XI_BAG_SLOTS];
static int g_nbag;
static u32 g_bag_seen;
static int g_bag_to, g_to_at, g_to_top, g_nto, g_to_last = 1;
static u8 g_to[BAGS_SHOWN];

/* whether the inventory's stacks may go into bag b here */
static int bag_takes_here(int b)
{
	static const u8 at_home[] = { 1, 2, 4, 9 };

	if (b <= 0 || b >= BAGS_SHOWN || !g_bag_name[b][0] ||
	    !g_zone.bag_size[b])
		return 0;
	for (size_t k = 0; k < sizeof(at_home); ++k)
		if (b == at_home[k])
			return g_zone.in_mog_house;
	return 1;
}

/* bag b's empty slots (its size counts one more than its slots) */
static int bag_free(int b)
{
	int n = g_zone.bag_size[b] ? g_zone.bag_size[b] - 1 : 0;

	for (int i = 1; i < XI_BAG_SLOTS; ++i)
		if (g_zone.bag[b][i].id && g_zone.bag[b][i].count)
			--n;
	return n < 0 ? 0 : n;
}

static void bag_list(void)
{
	g_nbag = 0;
	for (int i = 1; i < XI_BAG_SLOTS; ++i)
		if (g_zone.bag[g_bag][i].id && g_zone.bag[g_bag][i].count)
			g_bag_slots[g_nbag++] = (u8)i;
	if (g_bag_at >= g_nbag)
		g_bag_at = g_nbag ? g_nbag - 1 : 0;
}

static void bag_row(int k, struct row *r)
{
	const struct xi_item *it = &g_zone.bag[g_bag][g_bag_slots[k]];

	snprintf(r->left, sizeof(r->left), "%s", item_name(it->id));
	r->icon = it->id;
	if (it->count > 1)
		snprintf(r->right, sizeof(r->right), "%lu",
			 (unsigned long)it->count);
}

/* "Move to": the bags that take the inventory's stacks here */
static void to_open(void)
{
	g_nto = 0;
	g_to_at = g_to_top = 0;
	for (int b = 1; b < BAGS_SHOWN; ++b)
		if (bag_takes_here(b)) {
			if (b == g_to_last)
				g_to_at = g_nto;
			g_to[g_nto++] = (u8)b;
		}
	if (g_to_at >= PAGE_ROWS)
		g_to_top = g_to_at - PAGE_ROWS + 1;
	g_bag_to = 1;
}

static void to_row(int k, struct row *r)
{
	int empty = bag_free(g_to[k]);

	snprintf(r->left, sizeof(r->left), "%s", g_bag_name[g_to[k]]);
	snprintf(r->right, sizeof(r->right), "%d free", empty);
	if (!empty)
		r->colour = UI_GREY;
}

static void show_bags(void)
{
	char corner[16];

	if (!g_ui || !g_bags) {
		page_closed();
		return;
	}
	if (g_bag_to) {
		page_list("Move to", "", g_nto, g_to_at, g_to_top, to_row,
			  "No bag takes items here.", "A: move  B: back");
		return;
	}
	snprintf(corner, sizeof(corner), "%d/%u", g_nbag,
		 g_zone.bag_size[g_bag] ? g_zone.bag_size[g_bag] - 1u : 0u);
	page_list(g_bag_name[g_bag], corner, g_nbag, g_bag_at, g_bag_top,
		  bag_row, "Empty.",
		  g_bag ? "A: to Inventory  Y: next bag  SELECT: sort" :
			  "A: move to...  Y: next bag  SELECT: sort");
}

/* the next bag we have after g_bag, round to the inventory */
static int next_bag(int from)
{
	for (int k = 1; k <= BAGS_SHOWN; ++k) {
		int b = (from + k) % BAGS_SHOWN;

		if (b == 0 || (g_bag_name[b][0] && g_zone.bag_size[b]))
			return b;
	}
	return 0;
}

static void bags_open(void)
{
	g_bags = 1;
	g_bag = 0;
	g_bag_to = 0;
	g_bag_at = g_bag_top = 0;
	g_bag_seen = g_zone.bag_changes;
	bag_list();
	show_bags();
}

static void bag_move(int to)
{
	u8 slot = g_bag_slots[g_bag_at];

	xi_zone_move(&g_zone, g_zone.bag[g_bag][slot].count, (u8)g_bag, slot,
		     (u8)to, XI_ANY_SLOT);
	log_line("move bag %d slot %u to bag %d\n", g_bag, slot, to);
}

static void bags_pad(u32 down)
{
	if (g_zone.bag_changes != g_bag_seen) {
		g_bag_seen = g_zone.bag_changes;
		bag_list();
		show_bags();
	}
	if (!down)
		return;
	if (g_bag_to) {
		list_move(down, g_nto, PAGE_ROWS, &g_to_at, &g_to_top);
		if (down & KEY_A && g_nto && g_bag_at < g_nbag) {
			g_to_last = g_to[g_to_at];
			bag_move(g_to_last);
		}
		if (down & (KEY_A | KEY_B))
			g_bag_to = 0;
		show_bags();
		return;
	}
	list_move(down, g_nbag, PAGE_ROWS, &g_bag_at, &g_bag_top);
	if (down & KEY_A && g_nbag) {
		if (g_bag)
			bag_move(0);
		else
			to_open();
	}
	if (down & KEY_SELECT)
		xi_zone_sort(&g_zone, g_bag);
	if (down & KEY_Y) {
		g_bag = next_bag(g_bag);
		g_bag_at = g_bag_top = 0;
		bag_list();
	}
	if (down & KEY_B) {
		g_bags = 0;
		page_closed();
		return;
	}
	show_bags();
}

/*
 * The Mog House's pages, as the game's: the Moogle's menu (0x02E) and
 * the room's door. Storage opens the bags page on a bag; Change Jobs
 * asks the server (0x100). The rest are the game's names, not yet ours.
 */
enum {
	MOG_TOP = 1,
	MOG_STORAGE,
	MOG_JOBS,
	MOG_JOB_LIST,
	DOOR_ASK,
	DOOR_AREA,
	DOOR_TOWN,
	CHECK_GEAR, /* a player checked (0x0C9): their jobs and gear */
	BAZAAR_LIST, /* a player's bazaar (0x105): A buys one */
	DBOX_LIST, /* the delivery box (0x04B): A takes or sends an item */
	DBOX_PICK, /* what to send from the inventory */
	LAYOUT_LIST, /* the furniture in our safes: A places one */
	LAYOUT_PLACE, /* where it goes */
	GARDEN_POTS, /* the installed gardening pots */
	GARDEN_DO, /* what to do with one */
	GARDEN_ITEM, /* the seed or crystal to give it */
};
static void check_row(int k, struct row *r);
static u32 g_bazaar_of; /* whose bazaar the page shows */
/* the send box's slot an item goes in, and the inventory's slots */
static int g_dbox_slot;
static u8 g_dbox_inv[XI_BAG_SLOTS];

/*
 * An inventory slot's item sent from the send box's chosen slot: how
 * many from the number pad when there are more than one, and to whom
 * from the keyboard
 */
static void dbox_send(int slot)
{
	SwkbdState kb;
	char text[16] = "", to[16] = "";
	u32 count = g_zone.bag[0][slot].count;

	if (count > 1) {
		swkbdInit(&kb, SWKBD_TYPE_NUMPAD, 2, 9);
		swkbdSetHintText(&kb, "how many");
		g_touch_held = 1;
		if (swkbdInputText(&kb, text, sizeof(text)) !=
			    SWKBD_BUTTON_CONFIRM ||
		    !text[0])
			return;
		if (strtoul(text, NULL, 10) < count)
			count = (u32)strtoul(text, NULL, 10);
	}
	swkbdInit(&kb, SWKBD_TYPE_NORMAL, 2, 15);
	swkbdSetHintText(&kb, "send to");
	g_touch_held = 1;
	if (swkbdInputText(&kb, to, sizeof(to)) != SWKBD_BUTTON_CONFIRM ||
	    !to[0] || !count)
		return;
	xi_zone_dbox_send(&g_zone, g_dbox_slot, slot, count, to);
	log_line("delivery box: %lu of slot %d to %s\n", (unsigned long)count,
		 slot, to);
}
enum {
	MOG_ROW_STORAGE,
	MOG_ROW_DBOX,
	MOG_ROW_JOBS,
	MOG_ROW_GARDEN,
	MOG_ROW_LAYOUT,
	MOG_ROW_OPEN,
	MOG_ROWS = 7
};
static const char *const g_mog_rows[MOG_ROWS] = {
	"Storage", "Delivery Box", "Change Jobs", "Gardening",
	"Layout",  "Open Mog",	   "Remodel",
};
static const char *const g_job_long[] = {
	"",	    "Warrior",	 "Monk",	"White Mage",	"Black Mage",
	"Red Mage", "Thief",	 "Paladin",	"Dark Knight",	"Beastmaster",
	"Bard",	    "Ranger",	 "Samurai",	"Ninja",	"Dragoon",
	"Summoner", "Blue Mage", "Corsair",	"Puppetmaster", "Dancer",
	"Scholar",  "Geomancer", "Rune Fencer",
};
#define JOBS_LONG ((int)ARRAY_SIZE(g_job_long) - 1)

static const char *job_long(u8 job)
{
	return job && job <= JOBS_LONG ? g_job_long[job] : "None";
}
/*
 * a town's other areas, by MyRoomExitBit (LandSandBoat's
 * moghouseCityExit): the door's mode is the row plus 1
 */
static const struct {
	u8 bit;
	const char *areas[4];
} g_mog_towns[] = {
	{ 1,
	  { "Southern San d'Oria.", "Northern San d'Oria.",
	    "Port San d'Oria." } },
	{ 2, { "Bastok Mines.", "Bastok Markets.", "Port Bastok." } },
	{ 3,
	  { "Windurst Waters.", "Windurst Walls.", "Port Windurst.",
	    "Windurst Woods." } },
	{ 4,
	  { "Ru'Lude Gardens.", "Upper Jeuno.", "Lower Jeuno.",
	    "Port Jeuno." } },
	{ 5, { "Al Zahbi.", "Aht Urhgan Whitegate." } },
	{ 9, { "Western Adoulin.", "Eastern Adoulin." } },
};
#define MOG_GARDEN_MODE 127
#define DOWNSTAIRS_MODE 126
#define UPSTAIRS_MODE 125
/* the game's tint for the Mog Garden, which the server may turn away */
#define MOG_GARDEN_COLOUR 0xE8A0B0FFu
static int g_mog_at, g_mog_top, g_mog_main;
static u8 g_mog_bags[XI_BAGS];

static const char *const *mog_town(int *n)
{
	for (size_t k = 0; k < ARRAY_SIZE(g_mog_towns); ++k) {
		if (g_mog_towns[k].bit != g_zone.mog_exit)
			continue;
		*n = 0;
		while (*n < 4 && g_mog_towns[k].areas[*n])
			++*n;
		return g_mog_towns[k].areas;
	}
	*n = 0;
	return NULL;
}

/*
 * The furniture in our two safes, each as its bag and slot (bag << 8 |
 * slot): every piece, or the installed gardening pots
 */
static u16 g_furn_list[2 * XI_BAG_SLOTS];
static int g_pot;

static int furn_list(int pots)
{
	static const u8 safes[] = { MOG_SAFE, MOG_SAFE2 };
	int n = 0;

	if (!furn_open())
		return 0;
	for (size_t s = 0; s < ARRAY_SIZE(safes); ++s) {
		for (int k = 1; k < XI_BAG_SLOTS; ++k) {
			const struct xi_item *it = &g_zone.bag[safes[s]][k];
			const struct furn_entry *e;

			if (!it->id)
				continue;
			e = furn_entry(it->id);
			if (!e || (pots && (!(e->flags & FURN_POT) ||
					    !(it->ext[1] & FURN_INSTALLED))))
				continue;
			g_furn_list[n++] = (u16)(safes[s] << 8 | k);
		}
	}
	return n;
}
