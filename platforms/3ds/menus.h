/*
 * Menus the server opens without an event (menus.c): the auction house
 * and a server script's custom menu. zone_main.c shows them in its
 * shop's page (as SHOP_MENUS), which hands them the buttons.
 *
 * menus_poll() also logs the messages the client does not read, so that
 * what a server sends for a menu the viewer lacks can be found.
 */
#pragma once

#include <3ds.h>

#include "net/xinet.h"

/* Each frame: 1 when a menu opens now */
int menus_poll(struct xi_zone *z, const struct xi_login *l);
/* We talked to an NPC: every message not read is logged for a while */
void menus_talked(void);
void menus_draw(void);
/* The buttons, as a page's: 0 when the menu shut */
int menus_pad(u32 down);
/* Shuts the menu at once, telling the server as cancelling it does */
void menus_close(void);
