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
