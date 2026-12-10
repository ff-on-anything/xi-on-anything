/*
 * Room and positional sound for the game's effects: dsound.c's reverb and
 * spatial panner, driven from the game's state once a frame. docs/sound.md
 * maps the game's sound engine this relies on.
 */
#pragma once

#include "guest.h"
#include "modern.h"

/*
 * At the start (host64.c), before the game opens DirectSound. data_dir's
 * modern.cfg gives reverb (0 to 100, 50 the default level, 0 off),
 * spatial_audio (1 on, the default; 0 the game's own pan), headphones (1
 * for head responses) and surround (1, the default, uses a 5.1 or 7.1
 * device's every channel). FFXI_REVERB, FFXI_SPATIAL, FFXI_HEADPHONES and
 * FFXI_SURROUND win over the file.
 */
void sndfx_setup(const char *data_dir);
/* The settings, live: Config > Advanced > Sound changes them. */
struct ModernSound *sndfx_settings(void);
/* Once a frame (host64.c), on the game's thread. */
void sndfx_frame(void);

/* The translation's wrap slots this module uses, in builds that have them. */
extern GuestFn rt_wrap_snd_calc3d, rt_wrap_snd_se_play, rt_wrap_snd_se_pan,
	rt_wrap_snd_se_volume, rt_wrap_snd_se_update;
extern const GuestFn rt_orig_snd_calc3d, rt_orig_snd_se_play,
	rt_orig_snd_se_pan, rt_orig_snd_se_volume, rt_orig_snd_se_update;
