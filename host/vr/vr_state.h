/*
 * Steam Frame / OpenXR VR state and live configuration for xi-on-anything.
 * Matches the vr-settings.ini keys and live `vr <cmd>` tuning surface used
 * by xi-forever-offline's Steam Frame XIris-VR patches.
 * Plain ASCII only.
 */
#ifndef XI_HOST_VR_STATE_H
#define XI_HOST_VR_STATE_H

#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

struct xi_vr_pose {
	float quat[4]; /* x, y, z, w */
	float pos[3]; /* x, y, z metres */
	float fov[4]; /* angleLeft, angleRight, angleUp, angleDown (radians) */
};

struct xi_vr_settings {
	/* vr-settings.ini [vr] panel & comfort settings */
	float ui_dist; /* metres, default 1.5 */
	float ui_size; /* degrees / width scale, default 70 */
	float ui_down; /* degrees below horizon, default 10 */
	float ui_yaw; /* degrees offset, default 0 */
	int lying; /* pitch-tilted reference space, default 0 */
	float labelscale; /* 3D nameplate scale, default 0.7 */
	float cursorscale; /* 3D target arrow scale, default 1.0 */
	int level; /* lock horizon level, default 0 */
	int follow; /* camera follows head yaw, default 1 */
	float scale; /* eye resolution scale, default 1.25 (2160x2160) */
	uint32_t menu_width; /* default 2560 */
	uint32_t menu_height; /* default 1080 */
	float zoom; /* default 1.0 */

	/* Turnip / Adreno 750 VR rendering tuning */
	int vr_taa; /* 0=off, 1=taa+rcas, 2=fxaa+rcas (default 1) */
	int vr_taa_sharp_pct; /* 0..100 (default 45) */
	int vr_msaa; /* 1, 2, 4 (default 1) */
	int vr_a2c; /* 0=hard, 1=fwidth, 2=4-tap RGSS, 3=2-tap diag */
	int vr_max_aniso; /* 1..16 (default 8) */
	int vr_mip_bias_pct; /* -200..200 (default -100 => -1.00) */
	int vr_shadow_mode; /* 0=off, 1=ovals, 2=actor, 3=actor+static */
	int vr_shadow_alpha_pct; /* 0..100 (default 55) */
	int vr_shadow_radius_pct; /* 25..250 (default 85) */
	int vr_shadow_dist_m; /* 20..120 (default 54m = Cascade 1 reach) */
	int vr_actor_shadow_size; /* default 512 */
	int vr_static_shadow_size; /* default 1024 */
	int vr_draw_world_pct; /* 50..400 (default 100 = 1.00x) */
	int vr_draw_entities_pct; /* 50..300 (default 100 = 1.00x) */
	int vr_fog_enabled; /* 0..1 (default 1) */
	int vr_fog_scale_pct; /* 25..300 (default 100 = 1.00x) */
	int vr_shadow_soft; /* 0=sharp 2x2 PCF, 1=soft 4-tap PCF */
	int vr_night_bright_pct; /* 40..150 (default 100 = 1.00x) */
	int vr_vismask; /* 0=off, 1=hidden-area early-Z mask (default 1) */
	/* 0=off, 1=low, 2=medium, 3=high, 4=auto VRS (default 2) */
	int vr_foveation;
	int vr_eye_track; /* 0=fixed center, 1=eye-tracked VRS (default 1) */
	int vr_foveated_taa; /* 0=full-res, 1=eye-tracked VRS on TAA */
	int vr_frustum_cull; /* 0=off, 1=per-eye world AABB cull */
	/* 0=off, 1=XR_KHR_composition_layer_depth (default 1) */
	int vr_depth_submit;
	float vr_refresh_hz; /* 0=default, else requested Hz (60..144) */
	float vr_draw_distance; /* default 250 */
	float vr_full_detail_dist; /* default 90 */
	float vr_cull_near; /* default 75 */
	float vr_cull_mrad; /* default 34 */
	int vr_recenter_req; /* one-shot flag consumed by OpenXR frame loop */
};

struct xi_vr_pad_state {
	int active; /* 1 when OpenXR controller state is valid */
	uint16_t buttons; /* XInput wButtons bitmask */
	uint8_t lt, rt; /* 0..255 analog triggers */
	int16_t lx, ly, rx, ry; /* -32767..32767 thumbsticks */
};

struct xi_vr_runtime_state {
	int enabled; /* --vr or FFXI_VR=1 */
	int fake; /* --vr-fake (offline lavapipe/CI stereo mode) */
	int active; /* OpenXR session created and swapchains ready */
	int session_running; /* between xrBeginSession and xrEndSession */
	uint32_t eye_w, eye_h; /* per-eye swapchain size (multiple of 32) */
	uint32_t ui_w, ui_h; /* UI panel swapchain size */
	uint64_t frame_index;
	struct xi_vr_pose eye[2];
	struct xi_vr_pose head;
	float view[2][16]; /* per-eye view matrices, row-major */
	float proj[2][16]; /* per-eye projection matrices, row-major */
	/*
	 * Roll-free head-following reference pose. Written by vr_openxr.c
	 * and read by vr_cam_view. Odd seq while writing, even when stable.
	 */
	uint32_t head_pose_seq;
	int head_pose_valid;
	float room_to_ref[16]; /* row-vector inv(head_pose) */
	float ref_to_room[16]; /* row-vector head_pose */
	/*
	 * Lock-free 8-entry ring matching vr_cam_view's written view to
	 * the exact ref_to_room matrix.
	 */
	struct {
		float view[16];
		float base_view[16];
		float ref_to_room[16];
		uint32_t valid;
	} cam_ring[8];
	uint32_t cam_ring_head;
	/*
	 * Unleveled camera base view and flat projection
	 * (VrCamera::base_view_ / flat_projection_).
	 */
	float base_view[16];
	int base_view_valid;
	float flat_proj[16];
	int flat_proj_valid;
	/* Target cursor 3D world anchor (written/read on guest thread). */
	float cursor_world[3];
	float cursor_screen[2];
	int cursor_valid;
	int in_cursor_draw;
	/* Nameplate / damage-number scope and anchor (guest thread). */
	int in_names;
	int in_damage;
	int label_active;
	int label_damage;
	float label_world[3];
	int32_t label_proj[3];
	uint64_t label_scopes;
	float flat_proj_11;
	float flat_proj_22;
	struct xi_vr_pad_state pad; /* OpenXR Steam Frame controller state */
	int pointer_active; /* 1 when VR ray hits panel or drag active */
	int pointer_mode; /* 1 when pointer mode suppresses game pad */
	float pointer_u, pointer_v; /* normalized hit on UI panel [0..1] */
	int pointer_lmb;
	int pointer_rmb;
	float pointer_wheel; /* accumulated wheel delta */
	int dock_open; /* 1 when bottom pill dock + resize arc drawn */
	/* 0=none,1=Move,2=Size,3=Lying,4=Center,5=Reset,7=CornerR,8=Menu */
	int hover_zone;
	int drag_mode; /* 0=none, 1=Move, 2=SizeBar, 4=CornerR, 5=Bumper */
	uint32_t menu_toggle_seq; /* bumped on dock Menu click or /vr */
	int kb_visible; /* 1 while SteamVR virtual keyboard is open */
	int vr_kb_toggle_req; /* one-shot toggle from /vr or UI button */
	float xr_wait_ms; /* time spent inside xrWaitFrame */
	float xr_period_ms; /* OpenXR predictedDisplayPeriod in ms */
	float vr_frame_ms; /* smoothed total frame-to-frame time in ms */
	float vr_cpu_ms; /* time from after xrBeginFrame to submit(0) */
	float vr_sub_ms; /* time inside submit(0) + release + xrEndFrame */
	float vr_gpu_wait_ms; /* timeline semaphore wait in frame_begin */
	float vr_gpu_ms; /* hardware Vulkan GPU total frame time (ms) */
	float vr_gpu_scene_ms; /* GPU scene+shadow+overlay time (ms) */
	float vr_gpu_post_ms; /* GPU TAA+RCAS+UI time (ms) */
	float vr_gpu_taa_ms; /* GPU TAA/stereo pass time (ms) */
	float vr_gpu_rcas_ms; /* GPU RCAS+UI pass time (ms) */
	uint32_t vr_passes; /* render pass count last frame */
	float vr_fps; /* smoothed FPS */
	struct {
		float verts[1024]; /* up to 512 (x,y) tangent-space verts */
		uint32_t indices[1536];
		uint32_t nverts;
		uint32_t nindices;
	} vis_mask[2];
	uint32_t vis_mask_gen;
	int has_vis_mask;
	int has_eye_gaze; /* XR_EXT_eye_gaze_interaction supported */
	int gaze_valid; /* live eye gaze pose valid this frame */
	float gaze_uv[2][2]; /* per-eye gaze UV in [0..1] (top-left) */
	int has_vrs; /* VK_KHR_fragment_shading_rate enabled */
	int vr_foveation_eff; /* effective VRS tier (0..3) in Auto mode */
	int has_depth_submit; /* XR_KHR_composition_layer_depth active */
	int depth_layer_valid; /* 1 when frame wrote valid stereo depth */
	float eye_near; /* projection near plane (m) */
	float eye_far; /* projection far plane (m) */
	int has_refresh_rate; /* XR_FB_display_refresh_rate active */
	float cur_refresh_hz; /* current headset refresh rate (Hz) */
	float refresh_rates[8]; /* supported headset refresh rates (Hz) */
	uint32_t num_refresh_rates;
	float vr_refresh_req_hz; /* one-shot refresh rate request */
	int game_login_status; /* 0=lobby, 1=zoning, 2=in-world */
	char settings_path[512];
	char command_path[512];
	struct xi_vr_settings cfg;
};

/* Global VR state (accessed by host64.c, gfx_vulkan.c, host/vr). */
struct xi_vr_runtime_state *xi_vr_state(void);

/* Initialize defaults and optionally load vr-settings.ini from data_dir. */
void xi_vr_settings_init(const char *data_dir, int fake_mode);
int xi_vr_settings_load(const char *ini_path);
int xi_vr_settings_save(const char *ini_path);

/* Execute a single live command line (e.g., "vr taa 1"). */
int xi_vr_exec_command(const char *line);

/* Poll optional look-command.txt in data_dir for live external tuning. */
void xi_vr_poll_command_file(void);

/* OpenXR lifecycle hooks (in vr_openxr.c when XI_VR is defined). */
int xi_vr_xr_init(void);
void xi_vr_xr_shutdown(void);
int xi_vr_xr_poll_events(void);
int xi_vr_xr_begin_frame(void);
void xi_vr_xr_end_frame(void);
void xi_vr_xr_set_frozen_pose(int frozen);
int xi_vr_xr_create_vk_instance(const void *vk_ici, void *vk_gipa,
				void **out_vk_inst);
void xi_vr_xr_append_inst_exts(const char **ext, uint32_t *next, uint32_t max);
void xi_vr_xr_append_dev_exts(const char **dext, uint32_t *ndext, uint32_t max);
int xi_vr_xr_select_physical_device(void *vk_instance, void **out_phys_dev);
int xi_vr_xr_create_vk_device(void *vk_phys, const void *vk_dci, void *vk_gipa,
			      void **out_vk_dev);
int xi_vr_xr_create_swapchains(void *vk_inst, void *vk_phys, void *vk_device,
			       uint32_t queue_family, uint32_t queue_index);
int32_t xi_vr_xr_eye_format(void);
int32_t xi_vr_xr_ui_format(void);
uint32_t xi_vr_xr_eye_image_count(void);
uint32_t xi_vr_xr_ui_image_count(void);
void *xi_vr_xr_acquire_eye_image(uint32_t *out_idx, uint32_t *out_w,
				 uint32_t *out_h);
void xi_vr_xr_release_eye_image(void);
void *xi_vr_xr_acquire_ui_image(uint32_t *out_idx, uint32_t *out_w,
				uint32_t *out_h);
void xi_vr_xr_release_ui_image(void);
int32_t xi_vr_xr_depth_format(void);
void *xi_vr_xr_acquire_depth_image(int eye, uint32_t *out_idx);
void xi_vr_xr_release_depth_images(void);
void xi_vr_xr_filter_pointer(float raw_u, float raw_v, float dt, float *out_u,
			     float *out_v);

/* Compute rounded per-eye resolution (exact multiple of 32 for Turnip/FDM). */
uint32_t xi_vr_round_eye_dim(uint32_t base, float scale);

#ifdef __cplusplus
}
#endif

#endif
