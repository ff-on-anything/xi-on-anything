/*
 * Native VR Controls mod for xi-on-anything (Steam Frame).
 * Exposes /vr, /xiris, and /xirisvr commands plus Config > Addons settings
 * rows for VR TAA, sharpening, dual shadow maps, and curved UI panel comfort.
 * Plain ASCII only.
 */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "xi_mod.h"
#include "../../host/vr/vr_state.h"

#ifndef ARRAY_SIZE
#define ARRAY_SIZE(a) (sizeof(a) / sizeof((a)[0]))
#endif

static void on_taa_changed(float v)
{
	char cmd[64];

	snprintf(cmd, sizeof(cmd), "vr aa %d", (int)(v + 0.5f));
	xi_vr_exec_command(cmd);
}

static void on_taasharp_changed(float v)
{
	char cmd[64];

	snprintf(cmd, sizeof(cmd), "vr taasharp %d", (int)(v + 0.5f));
	xi_vr_exec_command(cmd);
}

static void on_shadowmode_changed(float v)
{
	char cmd[64];

	snprintf(cmd, sizeof(cmd), "vr shadowmode %d", (int)(v + 0.5f));
	xi_vr_exec_command(cmd);
}

static void on_shadowalpha_changed(float v)
{
	char cmd[64];

	snprintf(cmd, sizeof(cmd), "vr shadowalpha %d", (int)(v + 0.5f));
	xi_vr_exec_command(cmd);
}

static void on_shadowradius_changed(float v)
{
	char cmd[64];

	snprintf(cmd, sizeof(cmd), "vr shadowradius %d", (int)(v + 0.5f));
	xi_vr_exec_command(cmd);
}

static void on_lying_changed(float v)
{
	char cmd[64];

	snprintf(cmd, sizeof(cmd), "vr lying %d", v >= 0.5f ? 1 : 0);
	xi_vr_exec_command(cmd);
}

static void on_level_changed(float v)
{
	char cmd[64];

	snprintf(cmd, sizeof(cmd), "vr level %d", v >= 0.5f ? 1 : 0);
	xi_vr_exec_command(cmd);
}

static void on_follow_changed(float v)
{
	char cmd[64];

	snprintf(cmd, sizeof(cmd), "vr follow %d", v >= 0.5f ? 1 : 0);
	xi_vr_exec_command(cmd);
}

static void on_draw_world_changed(float v)
{
	char cmd[64];

	snprintf(cmd, sizeof(cmd), "vr draw_world %d", (int)(v + 0.5f));
	xi_vr_exec_command(cmd);
}

static void on_draw_entities_changed(float v)
{
	char cmd[64];

	snprintf(cmd, sizeof(cmd), "vr draw_entities %d", (int)(v + 0.5f));
	xi_vr_exec_command(cmd);
}

static void on_foveation_changed(float v)
{
	char cmd[64];

	snprintf(cmd, sizeof(cmd), "vr foveation %d", (int)(v + 0.5f));
	xi_vr_exec_command(cmd);
}

static void on_eyetrack_changed(float v)
{
	char cmd[64];

	snprintf(cmd, sizeof(cmd), "vr eyetrack %d", v >= 0.5f ? 1 : 0);
	xi_vr_exec_command(cmd);
}

static void on_vismask_changed(float v)
{
	char cmd[64];

	snprintf(cmd, sizeof(cmd), "vr vismask %d", v >= 0.5f ? 1 : 0);
	xi_vr_exec_command(cmd);
}

static void on_foveated_taa_changed(float v)
{
	char cmd[64];

	snprintf(cmd, sizeof(cmd), "vr foveated_taa %d", v >= 0.5f ? 1 : 0);
	xi_vr_exec_command(cmd);
}

static const struct config_row VR_ROWS[] = {
	{ "VR AA Mode",
	  "vr_controls",
	  "taa",
	  3,
	  { "Off", "TAA+RCAS", "FXAA+RCAS" },
	  { 0.0f, 1.0f, 2.0f },
	  1.0f,
	  "VR anti-aliasing: Off, 2-pass ps_taa+RCAS, or FXAA+RCAS",
	  on_taa_changed,
	  0.0f,
	  2.0f },
	{ "VR TAA Sharpening",
	  "vr_controls",
	  "taa_sharp",
	  0,
	  { NULL },
	  { 0 },
	  45.0f,
	  "RCAS sharpening percent (0-100)",
	  on_taasharp_changed,
	  0.0f,
	  100.0f },
	{ "VR Shadow Mode",
	  "vr_controls",
	  "shadow_mode",
	  4,
	  { "Off", "Contact", "Actor SM", "Dual SM" },
	  { 0.0f, 1.0f, 2.0f, 3.0f },
	  3.0f,
	  "0=Off, 1=Contact ovals, 2=512 actor SM, 3=Actor+1024 static SM",
	  on_shadowmode_changed,
	  0.0f,
	  3.0f },
	{ "VR Shadow Alpha",
	  "vr_controls",
	  "shadow_alpha",
	  0,
	  { NULL },
	  { 0 },
	  55.0f,
	  "Shadow opacity percent (0-100)",
	  on_shadowalpha_changed,
	  0.0f,
	  100.0f },
	{ "VR Shadow Radius",
	  "vr_controls",
	  "shadow_radius",
	  0,
	  { NULL },
	  { 0 },
	  85.0f,
	  "Shadow radius percent (25-250)",
	  on_shadowradius_changed,
	  25.0f,
	  250.0f },
	{ "VR Horizon Level",
	  "vr_controls",
	  "level",
	  2,
	  { "Off", "On" },
	  { 0.0f, 1.0f },
	  0.0f,
	  "Keep horizon level when turning head sideways",
	  on_level_changed,
	  0.0f,
	  1.0f },
	{ "VR Follow Head",
	  "vr_controls",
	  "follow",
	  2,
	  { "Off", "On" },
	  { 0.0f, 1.0f },
	  1.0f,
	  "Game camera follows headset view",
	  on_follow_changed,
	  0.0f,
	  1.0f },
	{ "VR Lying Mode",
	  "vr_controls",
	  "lying",
	  2,
	  { "Off", "On" },
	  { 0.0f, 1.0f },
	  0.0f,
	  "Tilt OpenXR reference space for lying down",
	  on_lying_changed,
	  0.0f,
	  1.0f },
	{ "VR World Draw %",
	  "vr_controls",
	  "draw_world_pct",
	  0,
	  { NULL },
	  { 0 },
	  100.0f,
	  "World draw distance multiplier percent (50-400)",
	  on_draw_world_changed,
	  50.0f,
	  400.0f },
	{ "VR Entity Draw %",
	  "vr_controls",
	  "draw_entities_pct",
	  0,
	  { NULL },
	  { 0 },
	  100.0f,
	  "Entity draw distance multiplier percent (50-300)",
	  on_draw_entities_changed,
	  50.0f,
	  300.0f },
	{ "VR Foveation",
	  "vr_controls",
	  "foveation",
	  4,
	  { "Off", "Low", "Medium", "High" },
	  { 0.0f, 1.0f, 2.0f, 3.0f },
	  2.0f,
	  "Vulkan VRS foveated rendering strength",
	  on_foveation_changed,
	  0.0f,
	  3.0f },
	{ "VR Eye Track",
	  "vr_controls",
	  "eye_track",
	  2,
	  { "Off", "On" },
	  { 0.0f, 1.0f },
	  1.0f,
	  "Use OpenXR eye gaze for foveation center",
	  on_eyetrack_changed,
	  0.0f,
	  1.0f },
	{ "VR Vis Mask",
	  "vr_controls",
	  "vismask",
	  2,
	  { "Off", "On" },
	  { 0.0f, 1.0f },
	  1.0f,
	  "Hidden-area early-Z lens mask",
	  on_vismask_changed,
	  0.0f,
	  1.0f },
	{ "VR Foveated TAA",
	  "vr_controls",
	  "foveated_taa",
	  2,
	  { "Off", "On" },
	  { 0.0f, 1.0f },
	  1.0f,
	  "Apply eye-tracked VRS to TAA resolve pass",
	  on_foveated_taa_changed,
	  0.0f,
	  1.0f },
};

static void print_vr_status(void)
{
	const struct xi_vr_runtime_state *st = xi_vr_state();
	const struct xi_vr_settings *c = &st->cfg;

	xi_log("vr: enabled=%d active=%d running=%d eye=%ux%u ui=%ux%u taa=%d sharp=%d shadowmode=%d alpha=%d radius=%d level=%d follow=%d lying=%d draw_w=%d draw_e=%d vrs=%d(eff=%d,hw=%d) eye_track=%d(hw=%d,gz=%d) vismask=%d(hw=%d) ftaa=%d fcull=%d dsub=%d(hw=%d) hz=%.0f",
	       st->enabled, st->active, st->session_running, st->eye_w,
	       st->eye_h, st->ui_w, st->ui_h, c->vr_taa, c->vr_taa_sharp_pct,
	       c->vr_shadow_mode, c->vr_shadow_alpha_pct,
	       c->vr_shadow_radius_pct, c->level, c->follow, c->lying,
	       c->vr_draw_world_pct, c->vr_draw_entities_pct, c->vr_foveation,
	       st->vr_foveation_eff, st->has_vrs, c->vr_eye_track,
	       st->has_eye_gaze, st->gaze_valid, c->vr_vismask,
	       st->has_vis_mask, c->vr_foveated_taa, c->vr_frustum_cull,
	       c->vr_depth_submit, st->has_depth_submit, st->cur_refresh_hz);
}

static int on_vr_cmd(const char *line, int console)
{
	char w[8][256];
	int n = xi_cmd_words(line, w, 8);

	(void)console;
	if (n < 2 || !strcmp(w[1], "menu") || !strcmp(w[1], "ui") ||
	    !strcmp(w[1], "settings") || !strcmp(w[1], "toggle")) {
		xi_vr_state()->menu_toggle_seq++;
		return 1;
	}
	if (!strcmp(w[1], "status")) {
		print_vr_status();
		return 1;
	}
	if (!xi_vr_exec_command(line)) {
		/* Allow `/xiris taa 1` or `/xirisvr shadowmode 3` aliases */
		char buf[300];
		const char *rest = xi_cmd_rest(line, 1);

		if (rest && rest[0]) {
			snprintf(buf, sizeof(buf), "vr %s", rest);
			if (!xi_vr_exec_command(buf)) {
				print_vr_status();
				return 1;
			}
		}
	}
	print_vr_status();
	return 1;
}

int mod_vr_controls(void)
{
	for (size_t i = 0; i < ARRAY_SIZE(VR_ROWS); ++i)
		config_row_add(&VR_ROWS[i]);
	xi_cmd_add("vr", on_vr_cmd);
	xi_cmd_add("xiris", on_vr_cmd);
	xi_cmd_add("xirisvr", on_vr_cmd);
	return 0;
}
