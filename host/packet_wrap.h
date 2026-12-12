/* The game's packet decryption, wrapped by addons_none.c. */
#pragma once
#include "guest.h"

extern GuestFn rt_wrap_packet_decrypt;
extern const GuestFn rt_orig_packet_decrypt;
