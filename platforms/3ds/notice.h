/*
 * The server's notices that need no answer (notice.c): another's
 * synthesis (0x070), an item found for the treasure pool (0x0D2) and
 * the bazaar message of one we checked (0x0CA), each said in the log.
 */
#pragma once

#include <3ds.h>

#include "net/xinet.h"

/* Each frame: says the notices that came. name(id) names an entity. */
void notices_poll(const struct xi_zone *z, const char *(*name)(u32 id));

/*
 * A gathering point's event (point its NPC's name, num its numbers: the
 * item found, the tool broken, the inventory full) said as the PC
 * client's scene says it: 1 when it was one
 */
int notice_gathering(const char *point, const s32 num[3]);
/* the emote a gathering point's work plays on us; 0 for other NPCs */
int notice_gathering_emote(const char *point);
