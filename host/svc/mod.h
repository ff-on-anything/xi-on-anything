/*
 * The API a native mod builds on: every host service. A mod includes it as
 * "xi_mod.h" (generated/, which forwards here) and defines its entry point:
 *
 *	int mod_<name>(void);
 *
 * It runs each time the mod is turned on, at the start or later, and returns
 * 0, or -1 if the mod cannot run. What it adds through the services goes by
 * itself when the mod is turned off. For the rest, see undo_call().
 */
#ifndef XI_SVC_MOD_H
#define XI_SVC_MOD_H

#include "../../runtime/portable/gthread.h"
#include "../../runtime/runtime.h"
#include "../frame.h"
#include "chat.h"
#include "claims.h"
#include "cmd.h"
#include "config.h"
#include "contact.h"
#include "draw.h"
#include "events.h"
#include "game.h"
#include "gameui.h"
#include "ipc.h"
#include "keys.h"
#include "life.h"
#include "look.h"
#include "mods.h"
#include "overlay.h"
#include "packets.h"
#include "panel.h"
#include "peers.h"
#include "res.h"
#include "skin.h"
#include "undo.h"
#include "xi.h"

#endif
