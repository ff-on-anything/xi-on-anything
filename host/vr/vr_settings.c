/*
 * Steam Frame VR settings, vr-settings.ini persistence, and live `vr` command
 * parser for xi-on-anything. Plain ASCII only.
 */
#include "vr_state.h"

#include <ctype.h>
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static struct xi_vr_runtime_state g_vr;
static int g_vr_inited;

static int clamp_i(int v, int lo, int hi)
{
	if (v < lo)
		return lo;
	if (v > hi)
		return hi;
	return v;
}

static float clamp_f(float v, float lo, float hi)
{
	if (v < lo)
		return lo;
	if (v > hi)
		return hi;
	return v;
}

static void trim(char *s)
{
	size_t n;
	char *p = s;

	while (*p && isspace((unsigned char)*p))
		++p;
	if (p != s)
		memmove(s, p, strlen(p) + 1);
	n = strlen(s);
	while (n > 0 && isspace((unsigned char)s[n - 1]))
		s[--n] = '\0';
}

static void lower_str(char *s)
{
	for (; *s; ++s)
		*s = (char)tolower((unsigned char)*s);
}

static void mat4_identity(float m[16])
{
	memset(m, 0, 16 * sizeof(float));
	m[0] = m[5] = m[10] = m[15] = 1.0f;
}

uint32_t xi_vr_round_eye_dim(uint32_t base, float scale)
{
	float raw = (float)base * clamp_f(scale, 0.5f, 2.5f);
	uint32_t v = (uint32_t)((raw + 16.0f) / 32.0f) * 32u;

	return v < 512u ? 512u : v;
}

struct xi_vr_runtime_state *xi_vr_state(void)
{
	return &g_vr;
}

static void set_defaults(struct xi_vr_settings *c)
{
	memset(c, 0, sizeof(*c));
	c->ui_dist = 1.5f;
	c->ui_size = 70.0f;
	c->ui_down = 10.0f;
	c->ui_yaw = 0.0f;
	c->lying = 0;
	c->labelscale = 0.7f;
	c->cursorscale = 1.0f;
	c->level = 0;
	c->follow = 1;
	c->scale = 1.25f;
	c->menu_width = 2560u;
	c->menu_height = 1080u;
	c->zoom = 1.0f;

	c->vr_taa = 1;
	c->vr_taa_sharp_pct = 45;
	c->vr_msaa = 1;
	c->vr_a2c = 2;
	c->vr_max_aniso = 8;
	c->vr_mip_bias_pct = -100;
	c->vr_shadow_mode = 3;
	c->vr_shadow_alpha_pct = 55;
	c->vr_shadow_radius_pct = 85;
	c->vr_shadow_dist_m = 54;
	c->vr_actor_shadow_size = 512;
	c->vr_static_shadow_size = 1024;
	c->vr_draw_world_pct = 100;
	c->vr_draw_entities_pct = 100;
	c->vr_fog_enabled = 1;
	c->vr_fog_scale_pct = 100;
	c->vr_shadow_soft = 0;
	c->vr_night_bright_pct = 100;
	c->vr_vismask = 1;
	c->vr_foveation = 2;
	c->vr_eye_track = 1;
	c->vr_foveated_taa = 1;
	c->vr_frustum_cull = 1;
	c->vr_depth_submit = 1;
	c->vr_refresh_hz = 0.0f;
	g_vr.eye_near = 0.1f;
	g_vr.eye_far = 1000.0f;
	c->vr_draw_distance = 250.0f;
	c->vr_full_detail_dist = 90.0f;
	c->vr_cull_near = 75.0f;
	c->vr_cull_mrad = 34.0f;
}

void xi_vr_settings_init(const char *data_dir, int fake_mode)
{
	if (!g_vr_inited) {
		memset(&g_vr, 0, sizeof(g_vr));
		set_defaults(&g_vr.cfg);
		for (int i = 0; i < 2; ++i) {
			mat4_identity(g_vr.view[i]);
			mat4_identity(g_vr.proj[i]);
			g_vr.eye[i].quat[3] = 1.0f;
			g_vr.eye[i].fov[0] = -0.85f;
			g_vr.eye[i].fov[1] = 0.85f;
			g_vr.eye[i].fov[2] = 0.85f;
			g_vr.eye[i].fov[3] = -0.85f;
		}
		g_vr.head.quat[3] = 1.0f;
		g_vr_inited = 1;
	}
	g_vr.fake = fake_mode ? 1 : 0;
	g_vr.eye_w = xi_vr_round_eye_dim(1728u, g_vr.cfg.scale);
	g_vr.eye_h = xi_vr_round_eye_dim(1728u, g_vr.cfg.scale);
	g_vr.ui_w = g_vr.cfg.menu_width;
	g_vr.ui_h = g_vr.cfg.menu_height;
	if (data_dir && data_dir[0]) {
		snprintf(g_vr.settings_path, sizeof(g_vr.settings_path),
			 "%s/vr-settings.ini", data_dir);
		snprintf(g_vr.command_path, sizeof(g_vr.command_path),
			 "%s/look-command.txt", data_dir);
		xi_vr_settings_load(g_vr.settings_path);
	}
}

static void apply_kv(struct xi_vr_settings *c, const char *key_in,
		     const char *val)
{
	char key[64];

	snprintf(key, sizeof(key), "%s", key_in);
	trim(key);
	lower_str(key);

	if (!strcmp(key, "ui_dist"))
		c->ui_dist = clamp_f((float)atof(val), 0.5f, 5.0f);
	else if (!strcmp(key, "ui_size"))
		c->ui_size = clamp_f((float)atof(val), 20.0f, 140.0f);
	else if (!strcmp(key, "ui_down"))
		c->ui_down = clamp_f((float)atof(val), -60.0f, 60.0f);
	else if (!strcmp(key, "ui_yaw"))
		c->ui_yaw = clamp_f((float)atof(val), -75.0f, 75.0f);
	else if (!strcmp(key, "lying")) {
		int next = atoi(val) ? 1 : 0;

		if (next != c->lying)
			c->vr_recenter_req = 1;
		c->lying = next;
	} else if (!strcmp(key, "labelscale"))
		c->labelscale = clamp_f((float)atof(val), 0.2f, 2.5f);
	else if (!strcmp(key, "cursorscale"))
		c->cursorscale = clamp_f((float)atof(val), 0.2f, 2.5f);
	else if (!strcmp(key, "level"))
		c->level = atoi(val) ? 1 : 0;
	else if (!strcmp(key, "follow"))
		c->follow = atoi(val) ? 1 : 0;
	else if (!strcmp(key, "scale"))
		c->scale = clamp_f((float)atof(val), 0.5f, 2.0f);
	else if (!strcmp(key, "menu_width"))
		c->menu_width = (uint32_t)clamp_i(atoi(val), 640, 4096);
	else if (!strcmp(key, "menu_height"))
		c->menu_height = (uint32_t)clamp_i(atoi(val), 480, 2160);
	else if (!strcmp(key, "zoom"))
		c->zoom = clamp_f((float)atof(val), 0.5f, 2.0f);
	else if (!strcmp(key, "vr_taa") || !strcmp(key, "native.vr_taa") ||
		 !strcmp(key, "aa_mode"))
		c->vr_taa = clamp_i(atoi(val), 0, 2);
	else if (!strcmp(key, "vr_taa_sharp_pct") ||
		 !strcmp(key, "native.vr_taa_sharp_pct"))
		c->vr_taa_sharp_pct = clamp_i(atoi(val), 0, 100);
	else if (!strcmp(key, "vr_msaa") || !strcmp(key, "native.vr_msaa"))
		c->vr_msaa = clamp_i(atoi(val), 1, 4);
	else if (!strcmp(key, "vr_a2c") || !strcmp(key, "native.vr_a2c"))
		c->vr_a2c = clamp_i(atoi(val), 0, 3);
	else if (!strcmp(key, "vr_max_aniso") ||
		 !strcmp(key, "native.vr_max_aniso"))
		c->vr_max_aniso = clamp_i(atoi(val), 1, 16);
	else if (!strcmp(key, "vr_mip_bias_pct") ||
		 !strcmp(key, "native.vr_mip_bias_pct"))
		c->vr_mip_bias_pct = clamp_i(atoi(val), -200, 200);
	else if (!strcmp(key, "vr_shadow_mode") ||
		 !strcmp(key, "native.vr_shadow_mode"))
		c->vr_shadow_mode = clamp_i(atoi(val), 0, 3);
	else if (!strcmp(key, "vr_shadow_alpha_pct") ||
		 !strcmp(key, "native.vr_shadow_alpha_pct"))
		c->vr_shadow_alpha_pct = clamp_i(atoi(val), 0, 100);
	else if (!strcmp(key, "vr_shadow_radius_pct") ||
		 !strcmp(key, "native.vr_shadow_radius_pct"))
		c->vr_shadow_radius_pct = clamp_i(atoi(val), 25, 250);
	else if (!strcmp(key, "vr_shadow_dist_m") ||
		 !strcmp(key, "native.vr_shadow_dist_m"))
		c->vr_shadow_dist_m = clamp_i(atoi(val), 20, 120);
	else if (!strcmp(key, "vr_actor_shadow_size") ||
		 !strcmp(key, "native.vr_actor_shadow_size"))
		c->vr_actor_shadow_size = clamp_i(atoi(val), 256, 2048);
	else if (!strcmp(key, "vr_static_shadow_size") ||
		 !strcmp(key, "native.vr_static_shadow_size"))
		c->vr_static_shadow_size = clamp_i(atoi(val), 512, 4096);
	else if (!strcmp(key, "vr_draw_world_pct") ||
		 !strcmp(key, "native.vr_draw_world_pct"))
		c->vr_draw_world_pct = clamp_i(atoi(val), 50, 400);
	else if (!strcmp(key, "vr_draw_entities_pct") ||
		 !strcmp(key, "native.vr_draw_entities_pct"))
		c->vr_draw_entities_pct = clamp_i(atoi(val), 50, 300);
	else if (!strcmp(key, "vr_fog_enabled") ||
		 !strcmp(key, "native.vr_fog_enabled"))
		c->vr_fog_enabled = atoi(val) ? 1 : 0;
	else if (!strcmp(key, "vr_fog_scale_pct") ||
		 !strcmp(key, "native.vr_fog_scale_pct"))
		c->vr_fog_scale_pct = clamp_i(atoi(val), 25, 300);
	else if (!strcmp(key, "vr_shadow_soft") ||
		 !strcmp(key, "native.vr_shadow_soft"))
		c->vr_shadow_soft = atoi(val) ? 1 : 0;
	else if (!strcmp(key, "vr_night_bright_pct") ||
		 !strcmp(key, "native.vr_night_bright_pct"))
		c->vr_night_bright_pct = clamp_i(atoi(val), 40, 150);
	else if (!strcmp(key, "vr_vismask") ||
		 !strcmp(key, "native.vr_vismask"))
		c->vr_vismask = atoi(val) ? 1 : 0;
	else if (!strcmp(key, "vr_foveation") ||
		 !strcmp(key, "native.vr_foveation"))
		c->vr_foveation = clamp_i(atoi(val), 0, 4);
	else if (!strcmp(key, "vr_eye_track") ||
		 !strcmp(key, "native.vr_eye_track"))
		c->vr_eye_track = atoi(val) ? 1 : 0;
	else if (!strcmp(key, "vr_foveated_taa") ||
		 !strcmp(key, "native.vr_foveated_taa"))
		c->vr_foveated_taa = atoi(val) ? 1 : 0;
	else if (!strcmp(key, "vr_frustum_cull") ||
		 !strcmp(key, "native.vr_frustum_cull"))
		c->vr_frustum_cull = atoi(val) ? 1 : 0;
	else if (!strcmp(key, "vr_depth_submit") ||
		 !strcmp(key, "native.vr_depth_submit"))
		c->vr_depth_submit = atoi(val) ? 1 : 0;
	else if (!strcmp(key, "vr_refresh_hz") ||
		 !strcmp(key, "native.vr_refresh_hz")) {
		float hz = (float)atof(val);

		c->vr_refresh_hz = (hz > 0.0f) ? clamp_f(hz, 60.0f, 144.0f) :
						 0.0f;
	} else if (!strcmp(key, "draw_distance") ||
		   !strcmp(key, "native.draw_distance"))
		c->vr_draw_distance = clamp_f((float)atof(val), 50.0f, 500.0f);
	else if (!strcmp(key, "vr_full_detail_dist") ||
		 !strcmp(key, "native.vr_full_detail_dist"))
		c->vr_full_detail_dist =
			clamp_f((float)atof(val), 10.0f, 300.0f);
	else if (!strcmp(key, "vr_cull_near") ||
		 !strcmp(key, "native.vr_cull_near"))
		c->vr_cull_near = clamp_f((float)atof(val), 10.0f, 300.0f);
	else if (!strcmp(key, "vr_cull_mrad") ||
		 !strcmp(key, "native.vr_cull_mrad"))
		c->vr_cull_mrad = clamp_f((float)atof(val), 1.0f, 200.0f);
}

int xi_vr_settings_load(const char *ini_path)
{
	FILE *f;
	char line[256];

	if (!ini_path || !ini_path[0])
		return 0;
	f = fopen(ini_path, "r");
	if (!f)
		return 0;
	while (fgets(line, sizeof(line), f)) {
		char *eq;

		trim(line);
		if (!line[0] || line[0] == ';' || line[0] == '#' ||
		    line[0] == '[')
			continue;
		eq = strchr(line, '=');
		if (!eq)
			continue;
		*eq++ = '\0';
		trim(eq);
		apply_kv(&g_vr.cfg, line, eq);
	}
	fclose(f);
	g_vr.eye_w = xi_vr_round_eye_dim(1728u, g_vr.cfg.scale);
	g_vr.eye_h = xi_vr_round_eye_dim(1728u, g_vr.cfg.scale);
	g_vr.ui_w = g_vr.cfg.menu_width;
	g_vr.ui_h = g_vr.cfg.menu_height;
	return 1;
}

int xi_vr_settings_save(const char *ini_path)
{
	FILE *f;
	const struct xi_vr_settings *c = &g_vr.cfg;

	if (!ini_path || !ini_path[0])
		return 0;
	f = fopen(ini_path, "w");
	if (!f)
		return 0;
	fprintf(f, "[vr]\n");
	fprintf(f, "ui_dist=%.3f\n", c->ui_dist);
	fprintf(f, "ui_size=%.2f\n", c->ui_size);
	fprintf(f, "ui_down=%.2f\n", c->ui_down);
	fprintf(f, "ui_yaw=%.2f\n", c->ui_yaw);
	fprintf(f, "lying=%d\n", c->lying);
	fprintf(f, "labelscale=%.3f\n", c->labelscale);
	fprintf(f, "cursorscale=%.3f\n", c->cursorscale);
	fprintf(f, "level=%d\n", c->level);
	fprintf(f, "follow=%d\n", c->follow);
	fprintf(f, "scale=%.3f\n", c->scale);
	fprintf(f, "menu_width=%u\n", c->menu_width);
	fprintf(f, "menu_height=%u\n", c->menu_height);
	fprintf(f, "zoom=%.3f\n", c->zoom);
	fprintf(f, "vr_taa=%d\n", c->vr_taa);
	fprintf(f, "vr_taa_sharp_pct=%d\n", c->vr_taa_sharp_pct);
	fprintf(f, "vr_msaa=%d\n", c->vr_msaa);
	fprintf(f, "vr_a2c=%d\n", c->vr_a2c);
	fprintf(f, "vr_max_aniso=%d\n", c->vr_max_aniso);
	fprintf(f, "vr_mip_bias_pct=%d\n", c->vr_mip_bias_pct);
	fprintf(f, "vr_shadow_mode=%d\n", c->vr_shadow_mode);
	fprintf(f, "vr_shadow_alpha_pct=%d\n", c->vr_shadow_alpha_pct);
	fprintf(f, "vr_shadow_radius_pct=%d\n", c->vr_shadow_radius_pct);
	fprintf(f, "vr_shadow_dist_m=%d\n", c->vr_shadow_dist_m);
	fprintf(f, "vr_actor_shadow_size=%d\n", c->vr_actor_shadow_size);
	fprintf(f, "vr_static_shadow_size=%d\n", c->vr_static_shadow_size);
	fprintf(f, "vr_draw_world_pct=%d\n", c->vr_draw_world_pct);
	fprintf(f, "vr_draw_entities_pct=%d\n", c->vr_draw_entities_pct);
	fprintf(f, "vr_fog_enabled=%d\n", c->vr_fog_enabled);
	fprintf(f, "vr_fog_scale_pct=%d\n", c->vr_fog_scale_pct);
	fprintf(f, "vr_shadow_soft=%d\n", c->vr_shadow_soft);
	fprintf(f, "vr_night_bright_pct=%d\n", c->vr_night_bright_pct);
	fprintf(f, "vr_vismask=%d\n", c->vr_vismask);
	fprintf(f, "vr_foveation=%d\n", c->vr_foveation);
	fprintf(f, "vr_eye_track=%d\n", c->vr_eye_track);
	fprintf(f, "vr_foveated_taa=%d\n", c->vr_foveated_taa);
	fprintf(f, "vr_frustum_cull=%d\n", c->vr_frustum_cull);
	fprintf(f, "vr_depth_submit=%d\n", c->vr_depth_submit);
	fprintf(f, "vr_refresh_hz=%.1f\n", c->vr_refresh_hz);
	fclose(f);
	return 1;
}

int xi_vr_exec_command(const char *line)
{
	char buf[256];
	char *tok, *arg, *val;
	struct xi_vr_settings *c = &g_vr.cfg;

	if (!line)
		return 0;
	snprintf(buf, sizeof(buf), "%s", line);
	trim(buf);
	if (buf[0] == '/')
		memmove(buf, buf + 1, strlen(buf));
	tok = strtok(buf, " \t");
	if (!tok)
		return 0;
	lower_str(tok);
	if (strcmp(tok, "vr") != 0)
		return 0;
	arg = strtok(NULL, " \t");
	if (!arg)
		return 1;
	lower_str(arg);
	val = strtok(NULL, " \t");

	if (!strcmp(arg, "recenter")) {
		c->vr_recenter_req = 1;
		return 1;
	}
	if (!strcmp(arg, "save")) {
		if (g_vr.settings_path[0])
			xi_vr_settings_save(g_vr.settings_path);
		return 1;
	}
	if (!strcmp(arg, "menu") || !strcmp(arg, "toggle") ||
	    !strcmp(arg, "ui") || !strcmp(arg, "settings")) {
		g_vr.menu_toggle_seq++;
		return 1;
	}
	if (!strcmp(arg, "kb") || !strcmp(arg, "keyboard")) {
		g_vr.vr_kb_toggle_req = 1;
		return 1;
	}
	if (!strcmp(arg, "reset_panel")) {
		c->ui_dist = 1.5f;
		c->ui_size = 70.0f;
		c->ui_down = 10.0f;
		c->ui_yaw = 0.0f;
		if (g_vr.settings_path[0])
			xi_vr_settings_save(g_vr.settings_path);
		return 1;
	}
	if (!val)
		return 1;

	if (!strcmp(arg, "taa") || !strcmp(arg, "aa")) {
		char vlow[32];

		snprintf(vlow, sizeof(vlow), "%s", val);
		lower_str(vlow);
		if (!strcmp(vlow, "off"))
			c->vr_taa = 0;
		else if (!strcmp(vlow, "taa"))
			c->vr_taa = 1;
		else if (!strcmp(vlow, "fxaa"))
			c->vr_taa = 2;
		else
			c->vr_taa = clamp_i(atoi(vlow), 0, 2);
	} else if (!strcmp(arg, "taasharp"))
		c->vr_taa_sharp_pct = clamp_i(atoi(val), 0, 100);
	else if (!strcmp(arg, "msaa"))
		c->vr_msaa = clamp_i(atoi(val), 1, 4);
	else if (!strcmp(arg, "a2c"))
		c->vr_a2c = clamp_i(atoi(val), 0, 3);
	else if (!strcmp(arg, "aniso"))
		c->vr_max_aniso = clamp_i(atoi(val), 1, 16);
	else if (!strcmp(arg, "mipbias"))
		c->vr_mip_bias_pct = clamp_i(atoi(val), -200, 200);
	else if (!strcmp(arg, "shadowmode"))
		c->vr_shadow_mode = clamp_i(atoi(val), 0, 3);
	else if (!strcmp(arg, "shadowalpha"))
		c->vr_shadow_alpha_pct = clamp_i(atoi(val), 0, 100);
	else if (!strcmp(arg, "shadowradius"))
		c->vr_shadow_radius_pct = clamp_i(atoi(val), 25, 250);
	else if (!strcmp(arg, "shadowdist"))
		c->vr_shadow_dist_m = clamp_i(atoi(val), 20, 120);
	else if (!strcmp(arg, "actorshadow"))
		c->vr_actor_shadow_size = clamp_i(atoi(val), 256, 2048);
	else if (!strcmp(arg, "staticshadow"))
		c->vr_static_shadow_size = clamp_i(atoi(val), 512, 2048);
	else if (!strcmp(arg, "shadows"))
		c->vr_shadow_mode = atoi(val) ? 3 : 0;
	else if (!strcmp(arg, "shadowsoft"))
		c->vr_shadow_soft = atoi(val) ? 1 : 0;
	else if (!strcmp(arg, "draw_world"))
		c->vr_draw_world_pct = clamp_i(atoi(val), 50, 400);
	else if (!strcmp(arg, "draw_entities"))
		c->vr_draw_entities_pct = clamp_i(atoi(val), 50, 300);
	else if (!strcmp(arg, "fog")) {
		char vlow[32];

		snprintf(vlow, sizeof(vlow), "%s", val);
		lower_str(vlow);
		if (!strcmp(vlow, "off"))
			c->vr_fog_enabled = 0;
		else if (!strcmp(vlow, "on"))
			c->vr_fog_enabled = 1;
		else
			c->vr_fog_enabled = atoi(vlow) ? 1 : 0;
	} else if (!strcmp(arg, "fog_scale"))
		c->vr_fog_scale_pct = clamp_i(atoi(val), 25, 300);
	else if (!strcmp(arg, "night_bright"))
		c->vr_night_bright_pct = clamp_i(atoi(val), 40, 150);
	else if (!strcmp(arg, "vismask")) {
		char vlow[32];

		snprintf(vlow, sizeof(vlow), "%s", val);
		lower_str(vlow);
		if (!strcmp(vlow, "off"))
			c->vr_vismask = 0;
		else if (!strcmp(vlow, "on"))
			c->vr_vismask = 1;
		else
			c->vr_vismask = atoi(vlow) ? 1 : 0;
	} else if (!strcmp(arg, "foveation") || !strcmp(arg, "vrs")) {
		char vlow[32];

		snprintf(vlow, sizeof(vlow), "%s", val);
		lower_str(vlow);
		if (!strcmp(vlow, "off"))
			c->vr_foveation = 0;
		else if (!strcmp(vlow, "low"))
			c->vr_foveation = 1;
		else if (!strcmp(vlow, "med") || !strcmp(vlow, "medium"))
			c->vr_foveation = 2;
		else if (!strcmp(vlow, "high"))
			c->vr_foveation = 3;
		else if (!strcmp(vlow, "auto"))
			c->vr_foveation = 4;
		else
			c->vr_foveation = clamp_i(atoi(vlow), 0, 4);
	} else if (!strcmp(arg, "eyetrack")) {
		char vlow[32];

		snprintf(vlow, sizeof(vlow), "%s", val);
		lower_str(vlow);
		if (!strcmp(vlow, "off"))
			c->vr_eye_track = 0;
		else if (!strcmp(vlow, "on"))
			c->vr_eye_track = 1;
		else
			c->vr_eye_track = atoi(vlow) ? 1 : 0;
	} else if (!strcmp(arg, "foveated_taa") || !strcmp(arg, "ftaa")) {
		char vlow[32];

		snprintf(vlow, sizeof(vlow), "%s", val);
		lower_str(vlow);
		if (!strcmp(vlow, "off"))
			c->vr_foveated_taa = 0;
		else if (!strcmp(vlow, "on"))
			c->vr_foveated_taa = 1;
		else
			c->vr_foveated_taa = atoi(vlow) ? 1 : 0;
	} else if (!strcmp(arg, "frustum_cull") ||
		   !strcmp(arg, "vr_frustum_cull")) {
		char vlow[32];

		snprintf(vlow, sizeof(vlow), "%s", val);
		lower_str(vlow);
		if (!strcmp(vlow, "off"))
			c->vr_frustum_cull = 0;
		else if (!strcmp(vlow, "on"))
			c->vr_frustum_cull = 1;
		else
			c->vr_frustum_cull = atoi(vlow) ? 1 : 0;
	} else if (!strcmp(arg, "depth_submit") ||
		   !strcmp(arg, "vr_depth_submit")) {
		char vlow[32];

		snprintf(vlow, sizeof(vlow), "%s", val);
		lower_str(vlow);
		if (!strcmp(vlow, "off"))
			c->vr_depth_submit = 0;
		else if (!strcmp(vlow, "on"))
			c->vr_depth_submit = 1;
		else
			c->vr_depth_submit = atoi(vlow) ? 1 : 0;
	} else if (!strcmp(arg, "refresh") || !strcmp(arg, "hz")) {
		float hz = (float)atof(val);

		if (hz > 0.0f) {
			hz = clamp_f(hz, 60.0f, 144.0f);
			c->vr_refresh_hz = hz;
			xi_vr_state()->vr_refresh_req_hz = hz;
		} else {
			c->vr_refresh_hz = 0.0f;
		}
	} else if (!strcmp(arg, "ui_dist"))
		c->ui_dist = clamp_f((float)atof(val), 0.5f, 5.0f);
	else if (!strcmp(arg, "ui_size"))
		c->ui_size = clamp_f((float)atof(val), 20.0f, 140.0f);
	else if (!strcmp(arg, "ui_down"))
		c->ui_down = clamp_f((float)atof(val), -60.0f, 60.0f);
	else if (!strcmp(arg, "ui_yaw"))
		c->ui_yaw = clamp_f((float)atof(val), -75.0f, 75.0f);
	else if (!strcmp(arg, "labelscale"))
		c->labelscale = clamp_f((float)atof(val), 0.2f, 2.5f);
	else if (!strcmp(arg, "cursorscale"))
		c->cursorscale = clamp_f((float)atof(val), 0.2f, 2.5f);
	else if (!strcmp(arg, "zoom"))
		c->zoom = clamp_f((float)atof(val), 0.5f, 2.0f);
	else if (!strcmp(arg, "scale"))
		c->scale = clamp_f((float)atof(val), 0.5f, 2.0f);
	else if (!strcmp(arg, "menu_width"))
		c->menu_width = (uint32_t)clamp_i(atoi(val), 640, 4096);
	else if (!strcmp(arg, "menu_height"))
		c->menu_height = (uint32_t)clamp_i(atoi(val), 480, 2160);
	else if (!strcmp(arg, "menu_res")) {
		char *val2 = strtok(NULL, " \t");

		c->menu_width = (uint32_t)clamp_i(atoi(val), 640, 4096);
		if (val2)
			c->menu_height =
				(uint32_t)clamp_i(atoi(val2), 480, 2160);
	} else if (!strcmp(arg, "lying")) {
		c->lying = atoi(val) ? 1 : 0;
		c->vr_recenter_req = 1;
	} else if (!strcmp(arg, "follow"))
		c->follow = atoi(val) ? 1 : 0;
	else if (!strcmp(arg, "level"))
		c->level = atoi(val) ? 1 : 0;
	else
		return 0;

	if (g_vr.settings_path[0])
		xi_vr_settings_save(g_vr.settings_path);
	return 1;
}

void xi_vr_poll_command_file(void)
{
	FILE *f;
	char line[256];

	if (!g_vr.command_path[0])
		return;
	f = fopen(g_vr.command_path, "r");
	if (!f)
		return;
	while (fgets(line, sizeof(line), f))
		xi_vr_exec_command(line);
	fclose(f);
	remove(g_vr.command_path);
}
