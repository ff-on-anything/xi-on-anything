/*
 * Room and positional sound for the game's effects: dsound.c's reverb and
 * spatial panner, driven from the game's state once a frame. docs/sound.md
 * maps the game's sound engine this relies on.
 */
#pragma once

#include "guest.h"

/*
 * At the start (host64.c). data_dir's modern.cfg gives reverb (0 to 100,
 * 50 the default level, 0 off) and spatial_audio (1 on, the default; 0 the
 * game's own pan). FFXI_REVERB and FFXI_SPATIAL win over the file.
 */
void sndfx_setup(const char *data_dir);
/* Once a frame (host64.c), on the game's thread. */
void sndfx_frame(void);

/* The translation's wrap slots this module uses, in builds that have them. */
extern GuestFn rt_wrap_snd_calc3d, rt_wrap_snd_se_play, rt_wrap_snd_se_pan,
	rt_wrap_snd_se_volume, rt_wrap_snd_se_update;
extern const GuestFn rt_orig_snd_calc3d, rt_orig_snd_se_play,
	rt_orig_snd_se_pan, rt_orig_snd_se_volume, rt_orig_snd_se_update;
