/*
 * The motions the server's messages ask for (emote.c): emotes, and the
 * stages of fishing and of synthesis.
 */
#pragma once

#include <stddef.h>

#include "net/xinet.h"

/* the emotes one can send, in the order the Emotes page lists them */
int emote_count(void);
/* the k-th's command, as "bow" */
const char *emote_command(int k);
/*
 * Sends the k-th at a target (ours for none). job is our main job (1 for
 * WAR...), which a job emote needs.
 */
void emote_send(struct xi_zone *z, int k, uint32_t target, uint16_t index,
		int job);
/* an emote's command by its number, "?" when it is not known */
const char *emote_name(int emote);
/* the motion an emote plays (gear.h's), -1 for one with none */
int emote_motion(const struct xi_emote *m);
/*
 * The line an emote shows in the log, empty for one without: actor and
 * target are their names, target NULL for no one
 */
void emote_text(const struct xi_emote *m, const char *actor, const char *target,
		char *out, size_t n);

/* fishing's motion held for a status (LandSandBoat's xi.animation) */
int fish_held(int status);
/* the motion played once on coming to a fishing status, -1 for none */
int fish_once(int status);
/*
 * Notes who began a synthesis and how it will end (0x030), each time
 * one comes
 */
void synth_began(uint32_t actor, int outcome);
/* the motion that ends actor's synthesis, by how 0x030 said it ends */
int synth_ending(uint32_t actor);
