/*
 * Live Vulkan 1.3 OpenXR true 3D stereo renderer + Turnip-tuned 2-pass
 * ps_taa/ps_rcas + curved transparent UI panel presenter for xi-on-anything
 * (Steam Frame ARM64).
 *
 * Renders world_draw, chars_draw, and 3D fixed-function gfx_draw directly into
 * per-eye GfxTex render/depth targets using exact OpenXR left/right eye views
 * and asymmetric projections (no 2D snapshot warping). Strictly runs on the
 * Vulkan render thread.
 *
 * Plain ASCII only.
 */
#ifndef GFX_VR_VK_INC
#define GFX_VR_VK_INC

#include <stdio.h>
#include <unistd.h>
#include "../../../host/vr/vr_state.h"

#define VR_ST_WRITE_DS VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET
#define VR_IMG_COLOR_ATT VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL
#define VR_DT_SAMPLED_IMG VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER
#define VR_ST_RENDER_ATT VK_STRUCTURE_TYPE_RENDERING_ATTACHMENT_INFO
#define VR_ST_IMG_VIEW VK_STRUCTURE_TYPE_IMAGE_VIEW_CREATE_INFO
#define VR_ST_SHADER_STAGE VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO
#define VR_DT_SSBO VK_DESCRIPTOR_TYPE_STORAGE_BUFFER
#define VR_ST_VERT_IN VK_STRUCTURE_TYPE_PIPELINE_VERTEX_INPUT_STATE_CREATE_INFO
#define VR_ST_VP_STATE VK_STRUCTURE_TYPE_PIPELINE_VIEWPORT_STATE_CREATE_INFO
#define VR_ST_RAST_STATE \
	VK_STRUCTURE_TYPE_PIPELINE_RASTERIZATION_STATE_CREATE_INFO
#define VR_ST_MS_STATE VK_STRUCTURE_TYPE_PIPELINE_MULTISAMPLE_STATE_CREATE_INFO
#define VR_ST_DS_STATE \
	VK_STRUCTURE_TYPE_PIPELINE_DEPTH_STENCIL_STATE_CREATE_INFO
#define VR_ST_CB_STATE VK_STRUCTURE_TYPE_PIPELINE_COLOR_BLEND_STATE_CREATE_INFO
#define VR_ST_DYN_STATE VK_STRUCTURE_TYPE_PIPELINE_DYNAMIC_STATE_CREATE_INFO
#define VR_FSR_OP_KEEP VK_FRAGMENT_SHADING_RATE_COMBINER_OP_KEEP_KHR
#define VR_FSR_OP_REPLACE VK_FRAGMENT_SHADING_RATE_COMBINER_OP_REPLACE_KHR
#define VR_IMG_USAGE_FSR VK_IMAGE_USAGE_FRAGMENT_SHADING_RATE_ATTACHMENT_BIT_KHR
#define VR_STAGE_FSR_ATT \
	VK_PIPELINE_STAGE_2_FRAGMENT_SHADING_RATE_ATTACHMENT_BIT_KHR
#define VR_ACC_FSR_READ \
	VK_ACCESS_2_FRAGMENT_SHADING_RATE_ATTACHMENT_READ_BIT_KHR
#define VR_DT_UBO VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER
#define VR_PRIM_STRIP VK_PRIMITIVE_TOPOLOGY_TRIANGLE_STRIP
#define VR_PRIM_LIST VK_PRIMITIVE_TOPOLOGY_TRIANGLE_LIST

#define VR_ST_IA VK_STRUCTURE_TYPE_PIPELINE_INPUT_ASSEMBLY_STATE_CREATE_INFO
#define VR_BP_GFX VK_PIPELINE_BIND_POINT_GRAPHICS

typedef struct VrTaaPC {
	float reproj[16]; /* u2c*inv(p)*inv(v)*prev_v*prev_p*c2u, FP64 */
	float screen_inv[4]; /* x=1/w, y=1/h, z=w, w=h */
	float params[4]; /* x=flags (1=srgb, 2=ov), y=alpha, z=reset, w=mv */
	float mv_rect[4]; /* xy=min_px, zw=max_px */
	float gaze_rad[4]; /* xy=gaze_uv, z=foveal_r2 (0=full) */
} VrTaaPC;

typedef struct VrTaaDirectPC {
	float reproj[16];
	float screen_inv[4];
	float params[4];
	float ov_rect[4]; /* xy=min_px, zw=max_px */
	float mv_rect[4]; /* xy=min_px, zw=max_px */
} VrTaaDirectPC;

typedef struct VrImgTarget {
	VkImage img;
	VmaAllocation mem;
	VkImageView layer_view
		[2]; /* single-layer 2D views (zero multiview branching) */
	VkImageView
		array_view; /* 2D array view when layers > 1 (multiview RCAS) */
	VkFormat fmt;
	uint32_t w, h, layers;
	VkImageLayout layout;
} VrImgTarget;

typedef struct VrScViews {
	VkImage img;
	VkImageView view;
} VrScViews;

typedef struct VrScEyeViews {
	VkImage img;
	VkImageView layer_view[2];
	VkImageView array_view;
} VrScEyeViews;

typedef struct VrScDepthViews {
	VkImage img;
	VkImageView sample_view;
	VkImageView attach_view;
} VrScDepthViews;

static struct {
	int inited;
	int failed;
	uint32_t eye_w, eye_h;
	uint32_t ui_w, ui_h;

	/* True 3D stereo per-eye render/depth targets (standard GfxTex) */
	GfxTex *eye_rt[2];
	GfxTex *eye_ds[2];
	GfxTex *eye_ds_internal[2];
	GfxTex eye_depth_sc_tex[2];
	VkImageView depth_sc_rtv_slot[2];
	VrScDepthViews depth_sc_views[2][16];
	uint32_t n_depth_sc_views[2];
	int depth_sc_active;
	/* Post-TAA unjittered stereo overlay (nameplates, damage, arrow). */
	GfxTex *eye_overlay_rt[2];

	/* 2-layer TAA history (no STORAGE_BIT so Adreno UBWC stays on). */
	VrImgTarget hist[2];
	int hist_curr;
	int hist_valid;

	/* 2-layer per-actor motion vectors (R16G16_SFLOAT, UBWC kept). */
	VrImgTarget eye_motion;

	/* Descriptor layouts, pipeline layouts, pipelines */
	VkDescriptorSetLayout dsl_stereo;
	VkPipelineLayout pl_stereo;
	VkPipeline pipe_stereo;

	VkDescriptorSetLayout dsl_char_mv;
	VkPipelineLayout pl_char_mv;
	VkPipeline pipe_char_mv;

	VkDescriptorSetLayout dsl_taa;
	VkPipelineLayout pl_taa;
	VkPipeline pipe_taa;

	VkDescriptorSetLayout dsl_taa_direct;
	VkPipelineLayout pl_taa_direct;
	VkPipeline pipe_taa_direct;

	VkDescriptorSetLayout dsl_rcas;
	VkPipelineLayout pl_rcas;
	VkPipeline pipe_rcas;

	VkDescriptorSetLayout dsl_rcas_mv;
	VkPipelineLayout pl_rcas_mv;
	VkPipeline pipe_rcas_mv;

	VkDescriptorSetLayout dsl_ui;
	VkPipelineLayout pl_ui;
	VkPipeline pipe_ui;

	/* Phase 1: Hidden-area visibility mask (depth-only at z=0.0) */
	VkDescriptorSetLayout dsl_vismask;
	VkPipelineLayout pl_vismask;
	VkPipeline pipe_vismask;
	float vm_ndc[2][1024];
	float vm_fov[2][4];
	uint32_t vm_gen;

	/* Phase 2: Per-eye Variable Rate Shading attachment (R8_UINT) */
	VkImage vrs_img[2];
	VmaAllocation vrs_mem[2];
	VkImageView vrs_view[2];
	uint32_t vrs_w, vrs_h;
	uint8_t *vrs_cpu;
	VkImageLayout vrs_layout[2];
	int vrs_ready;
	int vrs_last_mode;
	int vrs_auto_eff;
	uint32_t vrs_auto_up_frames;
	uint32_t vrs_auto_dn_frames;
	float vrs_last_cx[2];
	float vrs_last_cy[2];

	/* Cached single-layer views for OpenXR swapchain images */
	VrScEyeViews eye_sc_views[16];
	uint32_t n_eye_sc_views;
	VrScViews ui_sc_views[16];
	uint32_t n_ui_sc_views;

	/* Unswizzled UI source view (bypasses F_X8R8G8B8 SWIZZLE_ONE alpha) */
	VkImage ui_src_img;
	VkImageView ui_src_view;

	/* Per-frame OpenXR & stereo camera state */
	VrShadowState sm;
	GfxTex *scene_rt;
	GfxTex *ui_rt;
	uint64_t world_frame_serial;
	uint64_t xr_begun_serial;
	uint64_t xr_begin_ns;
	uint64_t last_present_ns;
	uint64_t world_frames_submitted;
	int xr_frame_active;
	uint64_t eyes_cleared_serial;
	int eye_need_clear[2];
	uint64_t overlay_drawn_serial;
	uint64_t ov_serial;
	uint64_t stereo_drawn_serial;

	/* Unified deferred eye-0/eye-1 queue sharing one arena. */
	struct {
		uint8_t kind; /* 0 = draw3d, 1 = chars, 2 = world */
		union {
			struct {
				GfxDraw draw[2];
				uint32_t doff[GFX_NSTREAMS];
				uint32_t ioff;
			} d3d;
			struct {
				GfxCharFrame cf;
				uint32_t pal_off;
				uint32_t item_off;
				uint32_t state_off[2];
				uint32_t env_off[2];
			} ch;
			struct {
				GfxWorldFrame wf;
				float view[2][16];
				float proj[2][16];
				float view_proj[2][16];
				uint32_t inst_off;
				uint32_t item_off;
				uint32_t light_off;
			} wld;
		} u;
	} *e1_ops;
	uint32_t e1_count, e1_cap;
	uint8_t *e1_arena;
	uint32_t e1_arena_used, e1_arena_cap;

	/* Batched post-TAA overlays (flushed once per eye in present). */
	GfxDraw *ov_draws[2];
	struct {
		uint32_t voff;
		uint32_t ioff;
		uint8_t ps;
	} *ov_meta[2];
	uint32_t ov_count[2], ov_cap[2];
	float ov_min_x[2], ov_min_y[2], ov_max_x[2], ov_max_y[2];
	uint8_t *ov_arena;
	uint32_t ov_arena_used, ov_arena_cap;

	int last_pace_taa;
	int last_pace_shd_m;
	int pace_aa_countdown;

	/* GPU timestamp pools (7 queries: start..pre-shd..post..end). */
	VkQueryPool vr_ts_pool[FRAMES];
	uint8_t vr_ts_written[FRAMES];
	uint64_t vr_ts_started_serial;
	uint64_t vr_ts_pre_shd_serial;
	double ema_gpu_ms;
	double ema_gpu_scene_ms;
	double ema_gpu_wld_ms;
	double ema_gpu_shd_ms;
	double ema_gpu_ch_ms;
	double ema_gpu_ov_ms;
	double ema_gpu_taa_ms;
	double ema_gpu_rcas_ms;

	/* Per-frame timing & batch telemetry */
	uint64_t xr_after_begin_ns;
	uint64_t frame_gpu_wait_ns;
	uint32_t frame_3d_draws;
	uint32_t frame_e1_flushes;
	uint32_t frame_e1f_buf;
	uint32_t frame_e1f_wld;
	uint32_t frame_e1f_pre;
	uint32_t frame_ov_draws;
	uint32_t frame_world_calls;
	uint32_t frame_world_total;
	uint32_t frame_world_culled;
	uint32_t frame_pass_eye;
	uint32_t frame_pass_ov;
	uint32_t frame_pass_small;
	uint32_t frame_pass_other;
	float frame_ov_pct;
	uint32_t frame_passes_start;
	double ema_frame_ms;
	float vfc[2][16]; /* D3D8 LH row-major: ref_to_room * room_to_eye */
	float vfc_rot[2][16]; /* rotation-only vfc for sky/infinity draws */
	float eye_proj[2][16]; /* jittered D3D8 LH asymmetric projection */
	float eye_proj_plain[2]
			    [16]; /* unjittered D3D8 LH asymmetric projection */
	float frame_ref_to_room[16];
	int has_frame_ref_to_room;
	float frame_base_view[16];
	int has_frame_base_view;
	float ref_view[16];
	int has_ref_view;
	float ref_proj[16];
	int has_ref_proj;
	int ref_proj_logged;
	double inv_ref_proj[16];
	int has_inv_ref_proj;
	uint64_t ui_cleared_serial;
	uint8_t *rhw_verts;
	uint32_t rhw_verts_cap;
	uint64_t fade_serial;
	float fade_rgb[3];
	float fade_a;
	int fade_add;
	int ever_in_world;
	int zone_out_active;
	uint64_t zone_out_start_ns;
	float zone_out_start_a;
	int zoning_fade_active;
	uint64_t zoning_fade_start_ns;
	int prev_login_status;
	float clear_color[4];
	float clear_z;
	float cur_jit_x, cur_jit_y;
	int has_prev_vp;
	uint64_t main_world_serial;
	uint32_t main_world_nitem;
	float main_eye_view[2][16];
	float main_eye_proj_plain[2][16];
	double prev_eye_view[2][16];
	double prev_eye_proj_plain[2][16];
	uint32_t jitter_idx;
	uint64_t vr_frames_submitted;
	int last_taa_reset;
	double last_taa_d2;
	float last_rep_dx_px;
	float last_rep_dy_px;

	/* Cached native shadow settings sync state */
	int shd_synced;
	int shd_last_mode;
	int shd_last_alpha;
	int shd_last_actor_sz;
	int shd_last_static_sz;
	int shd_last_dist_m;
	int shd_last_soft;
	int gfx_last_draw_w;
	int gfx_last_draw_e;
	int gfx_last_night;

	/* Reusable scratch arrays for chars_draw stereo transform */
	GfxCharState *char_states;
	uint32_t char_states_cap;
	GfxCharEnv *char_envs;
	uint32_t char_envs_cap;

	/* Per-actor GPU-skinned motion vector pose cache & frame draw list */
	struct {
		uint32_t actor_key;
		uint32_t nbones;
		uint64_t prev_serial;
		uint64_t curr_serial;
		float prev_world_pos[3];
		float curr_world_pos[3];
		float *prev_bones;
		float *curr_bones;
		uint32_t bones_cap;
	} actor_cache[256];
	struct {
		GfxBuf *vb;
		GfxBuf *ib;
		uint32_t index_size;
		uint32_t first;
		uint32_t count;
		uint32_t prim;
		uint32_t mirror;
		uint32_t curr_pal_off;
		uint32_t prev_pal_off;
		uint32_t actor_idx;
	} *mv_items;
	uint32_t mv_item_count;
	uint32_t mv_item_cap;
	float *mv_curr_pal;
	float *mv_prev_pal;
	uint32_t mv_pal_n;
	uint32_t mv_pal_cap;
	uint32_t frame_mv_draws;
} g_vr_vk;

/* ---- Matrix helpers ---- */
static void vr_fmat4_mul(float out[16], const float a[16], const float b[16])
{
	float t[16];
	for (int r = 0; r < 4; ++r) {
		for (int c = 0; c < 4; ++c) {
			t[r * 4 + c] = a[r * 4 + 0] * b[0 * 4 + c] +
				       a[r * 4 + 1] * b[1 * 4 + c] +
				       a[r * 4 + 2] * b[2 * 4 + c] +
				       a[r * 4 + 3] * b[3 * 4 + c];
		}
	}
	memcpy(out, t, sizeof t);
}

static void vr_dmat4_mul(double out[16], const double a[16], const double b[16])
{
	double t[16];
	for (int r = 0; r < 4; ++r) {
		for (int c = 0; c < 4; ++c) {
			t[r * 4 + c] = a[r * 4 + 0] * b[0 * 4 + c] +
				       a[r * 4 + 1] * b[1 * 4 + c] +
				       a[r * 4 + 2] * b[2 * 4 + c] +
				       a[r * 4 + 3] * b[3 * 4 + c];
		}
	}
	memcpy(out, t, sizeof t);
}

static int vr_dmat4_inv(double out[16], const double m[16])
{
	double inv[16], det;
	int i;

	inv[0] = m[5] * m[10] * m[15] - m[5] * m[11] * m[14] -
		 m[9] * m[6] * m[15] + m[9] * m[7] * m[14] +
		 m[13] * m[6] * m[11] - m[13] * m[7] * m[10];
	inv[4] = -m[4] * m[10] * m[15] + m[4] * m[11] * m[14] +
		 m[8] * m[6] * m[15] - m[8] * m[7] * m[14] -
		 m[12] * m[6] * m[11] + m[12] * m[7] * m[10];
	inv[8] = m[4] * m[9] * m[15] - m[4] * m[11] * m[13] -
		 m[8] * m[5] * m[15] + m[8] * m[7] * m[13] +
		 m[12] * m[5] * m[11] - m[12] * m[7] * m[9];
	inv[12] = -m[4] * m[9] * m[14] + m[4] * m[10] * m[13] +
		  m[8] * m[5] * m[14] - m[8] * m[6] * m[13] -
		  m[12] * m[5] * m[10] + m[12] * m[6] * m[9];
	inv[1] = -m[1] * m[10] * m[15] + m[1] * m[11] * m[14] +
		 m[9] * m[2] * m[15] - m[9] * m[3] * m[14] -
		 m[13] * m[2] * m[11] + m[13] * m[3] * m[10];
	inv[5] = m[0] * m[10] * m[15] - m[0] * m[11] * m[14] -
		 m[8] * m[2] * m[15] + m[8] * m[3] * m[14] +
		 m[12] * m[2] * m[11] - m[12] * m[3] * m[10];
	inv[9] = -m[0] * m[9] * m[15] + m[0] * m[11] * m[13] +
		 m[8] * m[1] * m[15] - m[8] * m[3] * m[13] -
		 m[12] * m[1] * m[11] + m[12] * m[3] * m[9];
	inv[13] = m[0] * m[9] * m[14] - m[0] * m[10] * m[13] -
		  m[8] * m[1] * m[14] + m[8] * m[2] * m[13] +
		  m[12] * m[1] * m[10] - m[12] * m[2] * m[9];
	inv[2] = m[1] * m[6] * m[15] - m[1] * m[7] * m[14] -
		 m[5] * m[2] * m[15] + m[5] * m[3] * m[14] +
		 m[13] * m[2] * m[7] - m[13] * m[3] * m[6];
	inv[6] = -m[0] * m[6] * m[15] + m[0] * m[7] * m[14] +
		 m[4] * m[2] * m[15] - m[4] * m[3] * m[14] -
		 m[12] * m[2] * m[7] + m[12] * m[3] * m[6];
	inv[10] = m[0] * m[5] * m[15] - m[0] * m[7] * m[13] -
		  m[4] * m[1] * m[15] + m[4] * m[3] * m[13] +
		  m[12] * m[1] * m[7] - m[12] * m[3] * m[5];
	inv[14] = -m[0] * m[5] * m[14] + m[0] * m[6] * m[13] +
		  m[4] * m[1] * m[14] - m[4] * m[2] * m[13] -
		  m[12] * m[1] * m[6] + m[12] * m[2] * m[5];
	inv[3] = -m[1] * m[6] * m[11] + m[1] * m[7] * m[10] +
		 m[5] * m[2] * m[11] - m[5] * m[3] * m[10] -
		 m[9] * m[2] * m[7] + m[9] * m[3] * m[6];
	inv[7] = m[0] * m[6] * m[11] - m[0] * m[7] * m[10] -
		 m[4] * m[2] * m[11] + m[4] * m[3] * m[10] +
		 m[8] * m[2] * m[7] - m[8] * m[3] * m[6];
	inv[11] = -m[0] * m[5] * m[11] + m[0] * m[7] * m[9] +
		  m[4] * m[1] * m[11] - m[4] * m[3] * m[9] -
		  m[8] * m[1] * m[7] + m[8] * m[3] * m[5];
	inv[15] = m[0] * m[5] * m[10] - m[0] * m[6] * m[9] -
		  m[4] * m[1] * m[10] + m[4] * m[2] * m[9] +
		  m[8] * m[1] * m[6] - m[8] * m[2] * m[5];

	det = m[0] * inv[0] + m[1] * inv[4] + m[2] * inv[8] + m[3] * inv[12];
	if (fabs(det) < 1e-12)
		return 0;
	det = 1.0 / det;
	for (i = 0; i < 16; ++i)
		out[i] = inv[i] * det;
	return 1;
}

static int vr_mat4_inv_f(float out[16], const float m[16])
{
	double md[16], invd[16];
	for (int i = 0; i < 16; ++i)
		md[i] = (double)m[i];
	if (!vr_dmat4_inv(invd, md))
		return 0;
	for (int i = 0; i < 16; ++i)
		out[i] = (float)invd[i];
	return 1;
}

static void vr_vec3_cross(float out[3], const float a[3], const float b[3])
{
	out[0] = a[1] * b[2] - a[2] * b[1];
	out[1] = a[2] * b[0] - a[0] * b[2];
	out[2] = a[0] * b[1] - a[1] * b[0];
}

static void vr_build_eye_matrices(const struct xi_vr_runtime_state *st,
				  float jit_x, float jit_y,
				  const float *ref_to_room)
{
	static const float default_rh_proj[16] = {
		1.0f,
		0.0f,
		0.0f,
		0.0f,
		0.0f,
		1.0f,
		0.0f,
		0.0f,
		0.0f,
		0.0f,
		-1000.0f / (1000.0f - 0.1f),
		-1.0f,
		0.0f,
		0.0f,
		-(1000.0f * 0.1f) / (1000.0f - 0.1f),
		0.0f,
	};
	const float *gp = g_vr_vk.has_ref_proj ? g_vr_vk.ref_proj :
						 default_rh_proj;
	const float forward = (gp[11] > 0.0f) ? 1.0f : -1.0f;
	const float near_z = 0.1f;
	float eye_slope = 0.0f, use_eye_depth = 0.0f;

	if (fabsf(gp[11]) > 1e-5f) {
		float slope = gp[10] / gp[11];
		float intercept = gp[14] / fabsf(gp[11]);
		float far_z = slope > 1.0f ? -intercept / (slope - 1.0f) : 0.0f;
		eye_slope = far_z > near_z ? far_z / (far_z - near_z) : 1.0f;
		use_eye_depth = 1.0f;
		xi_vr_state()->eye_near = near_z;
		xi_vr_state()->eye_far = (far_z > near_z + 1.0f) ? far_z :
								   1000.0f;
	}

	for (int e = 0; e < 2; ++e) {
		float x = st->eye[e].quat[0], y = st->eye[e].quat[1];
		float z = st->eye[e].quat[2], w = st->eye[e].quat[3];
		float len2 = x * x + y * y + z * z + w * w;
		float r00, r01, r02, r10, r11, r12, r20, r21, r22;
		float px, py, pz, tx, ty, tz;
		float room_to_eye[16];
		float *vfc = g_vr_vk.vfc[e];
		float *vfc_r = g_vr_vk.vfc_rot[e];
		float *P = g_vr_vk.eye_proj_plain[e];
		float tl, tr, tu, td, fw, fh;

		if (len2 < 1e-6f) {
			r00 = r11 = r22 = 1.0f;
			r01 = r02 = r10 = r12 = r20 = r21 = 0.0f;
		} else {
			float s = 1.0f / sqrtf(len2);
			float xx, yy, zz, xy, xz, yz, wx, wy, wz;
			x *= s;
			y *= s;
			z *= s;
			w *= s;
			xx = x * x;
			yy = y * y;
			zz = z * z;
			xy = x * y;
			xz = x * z;
			yz = y * z;
			wx = w * x;
			wy = w * y;
			wz = w * z;
			r00 = 1.0f - 2.0f * (yy + zz);
			r01 = 2.0f * (xy - wz);
			r02 = 2.0f * (xz + wy);
			r10 = 2.0f * (xy + wz);
			r11 = 1.0f - 2.0f * (xx + zz);
			r12 = 2.0f * (yz - wx);
			r20 = 2.0f * (xz - wy);
			r21 = 2.0f * (yz + wx);
			r22 = 1.0f - 2.0f * (xx + yy);
		}
		px = st->eye[e].pos[0];
		py = st->eye[e].pos[1];
		pz = st->eye[e].pos[2];
		tx = -(px * r00 + py * r10 + pz * r20);
		ty = -(px * r01 + py * r11 + pz * r21);
		tz = -(px * r02 + py * r12 + pz * r22);

		/*
		 * FFXI and OpenXR both look along -Z (forward = -1).
		 * Mirror with C = diag(1,1,-1,1) ONLY if forward > 0.
		 */
		if (forward < 0.0f) {
			room_to_eye[0] = r00;
			room_to_eye[1] = r01;
			room_to_eye[2] = r02;
			room_to_eye[3] = 0.0f;
			room_to_eye[4] = r10;
			room_to_eye[5] = r11;
			room_to_eye[6] = r12;
			room_to_eye[7] = 0.0f;
			room_to_eye[8] = r20;
			room_to_eye[9] = r21;
			room_to_eye[10] = r22;
			room_to_eye[11] = 0.0f;
			room_to_eye[12] = tx;
			room_to_eye[13] = ty;
			room_to_eye[14] = tz;
			room_to_eye[15] = 1.0f;
		} else {
			room_to_eye[0] = r00;
			room_to_eye[1] = r01;
			room_to_eye[2] = -r02;
			room_to_eye[3] = 0.0f;
			room_to_eye[4] = r10;
			room_to_eye[5] = r11;
			room_to_eye[6] = -r12;
			room_to_eye[7] = 0.0f;
			room_to_eye[8] = -r20;
			room_to_eye[9] = -r21;
			room_to_eye[10] = r22;
			room_to_eye[11] = 0.0f;
			room_to_eye[12] = tx;
			room_to_eye[13] = ty;
			room_to_eye[14] = -tz;
			room_to_eye[15] = 1.0f;
		}
		if (ref_to_room) {
			vr_fmat4_mul(vfc, ref_to_room, room_to_eye);
		} else if (st->cfg.level && g_vr_vk.has_ref_view) {
			float uy = g_vr_vk.ref_view[5];
			float uz = g_vr_vk.ref_view[6];
			float sign = uy < 0.0f ? -1.0f : 1.0f;
			float pitch = atan2f(-uz * sign, fabsf(uy));
			float cp = cosf(pitch), sp = sinf(pitch);
			float lv[16] = {
				1.0f, 0.0f, 0.0f, 0.0f, 0.0f, cp,   sp,	  0.0f,
				0.0f, -sp,  cp,	  0.0f, 0.0f, 0.0f, 0.0f, 1.0f,
			};
			vr_fmat4_mul(vfc, lv, room_to_eye);
		} else {
			memcpy(vfc, room_to_eye, 64);
		}

		memcpy(vfc_r, vfc, 64);
		vfc_r[12] = vfc_r[13] = vfc_r[14] = 0.0f;

		tl = tanf(st->eye[e].fov[0]);
		tr = tanf(st->eye[e].fov[1]);
		tu = tanf(st->eye[e].fov[2]);
		td = tanf(st->eye[e].fov[3]);
		fw = tr - tl;
		fh = tu - td;
		if (fabsf(fw) < 1e-4f || fabsf(fh) < 1e-4f) {
			tl = -1.0f;
			tr = 1.0f;
			tu = 1.0f;
			td = -1.0f;
			fw = 2.0f;
			fh = 2.0f;
		}
		memcpy(P, gp, 64);
		P[0] = 2.0f / fw;
		P[5] = 2.0f / fh;
		P[8] = -forward * (tr + tl) / fw;
		P[9] = -forward * (tu + td) / fh;
		P[1] = P[4] = P[12] = P[13] = 0.0f;
		if (use_eye_depth > 0.5f) {
			P[10] = P[11] * eye_slope;
			P[14] = -fabsf(P[11]) * near_z * eye_slope;
		}

		memcpy(g_vr_vk.eye_proj[e], P, 64);
		if (st->cfg.vr_taa == 1) {
			g_vr_vk.eye_proj[e][8] += P[11] * 2.0f * jit_x;
			g_vr_vk.eye_proj[e][9] -= P[11] * 2.0f * jit_y;
		}
	}
}

static int vr_mk_target(VrImgTarget *t, uint32_t w, uint32_t h, uint32_t layers,
			VkFormat fmt)
{
	VkImageCreateInfo ici = { VK_STRUCTURE_TYPE_IMAGE_CREATE_INFO };
	VmaAllocationCreateInfo aci = { 0 };
	VkImageViewCreateInfo vci = { VR_ST_IMG_VIEW };

	memset(t, 0, sizeof *t);
	t->w = w;
	t->h = h;
	t->layers = layers;
	t->fmt = fmt;
	t->layout = VK_IMAGE_LAYOUT_UNDEFINED;

	ici.imageType = VK_IMAGE_TYPE_2D;
	ici.format = fmt;
	ici.extent.width = w;
	ici.extent.height = h;
	ici.extent.depth = 1;
	ici.mipLevels = 1;
	ici.arrayLayers = layers;
	ici.samples = VK_SAMPLE_COUNT_1_BIT;
	ici.tiling = VK_IMAGE_TILING_OPTIMAL;
	/* No STORAGE_BIT/TRANSFER_DST_BIT: keeps Adreno UBWC enabled. */
	ici.usage = VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT |
		    VK_IMAGE_USAGE_SAMPLED_BIT;
	aci.usage = VMA_MEMORY_USAGE_GPU_ONLY;
	if (vmaCreateImage(g_vma, &ici, &aci, &t->img, &t->mem, NULL) !=
	    VK_SUCCESS)
		return 0;

	for (uint32_t l = 0; l < layers && l < 2; ++l) {
		vci.image = t->img;
		vci.viewType = VK_IMAGE_VIEW_TYPE_2D;
		vci.format = fmt;
		vci.subresourceRange.aspectMask = VK_IMAGE_ASPECT_COLOR_BIT;
		vci.subresourceRange.baseMipLevel = 0;
		vci.subresourceRange.levelCount = 1;
		vci.subresourceRange.baseArrayLayer = l;
		vci.subresourceRange.layerCount = 1;
		if (vkCreateImageView(g_dev, &vci, NULL, &t->layer_view[l]) !=
		    VK_SUCCESS)
			return 0;
	}
	if (layers > 1) {
		vci.image = t->img;
		vci.viewType = VK_IMAGE_VIEW_TYPE_2D_ARRAY;
		vci.format = fmt;
		vci.subresourceRange.aspectMask = VK_IMAGE_ASPECT_COLOR_BIT;
		vci.subresourceRange.baseMipLevel = 0;
		vci.subresourceRange.levelCount = 1;
		vci.subresourceRange.baseArrayLayer = 0;
		vci.subresourceRange.layerCount = layers;
		if (vkCreateImageView(g_dev, &vci, NULL, &t->array_view) !=
		    VK_SUCCESS)
			t->array_view = VK_NULL_HANDLE;
	}
	return 1;
}

static VkDescriptorSetLayout vr_mk_dsl(uint32_t nbind,
				       const VkDescriptorSetLayoutBinding *b)
{
	VkDescriptorSetLayoutCreateInfo ci = {
		VK_STRUCTURE_TYPE_DESCRIPTOR_SET_LAYOUT_CREATE_INFO
	};
	VkDescriptorSetLayout l = VK_NULL_HANDLE;
	ci.flags = VK_DESCRIPTOR_SET_LAYOUT_CREATE_PUSH_DESCRIPTOR_BIT_KHR;
	ci.bindingCount = nbind;
	ci.pBindings = b;
	if (vkCreateDescriptorSetLayout(g_dev, &ci, NULL, &l) != VK_SUCCESS)
		return VK_NULL_HANDLE;
	return l;
}

static VkPipeline vr_mk_pipe_mrt_ex(const char *vs_src, const char *fs_src,
				    VkPipelineLayout layout,
				    const VkFormat *out_fmts, uint32_t n_out,
				    uint32_t view_mask, int allow_vrs)
{
	VkShaderModule vm = compile_glsl(vs_src, 0);
	VkShaderModule fm = compile_glsl(fs_src, 1);
	VkPipeline pipe = VK_NULL_HANDLE;
	VkPipelineColorBlendAttachmentState cba[4];
	if (!vm || !fm || n_out == 0 || n_out > 4) {
		if (vm)
			vkDestroyShaderModule(g_dev, vm, NULL);
		if (fm)
			vkDestroyShaderModule(g_dev, fm, NULL);
		return VK_NULL_HANDLE;
	}
	VkPipelineShaderStageCreateInfo stages[2] = {
		{ VR_ST_SHADER_STAGE },
		{ VR_ST_SHADER_STAGE },
	};
	stages[0].stage = VK_SHADER_STAGE_VERTEX_BIT;
	stages[0].module = vm;
	stages[0].pName = "main";
	stages[1].stage = VK_SHADER_STAGE_FRAGMENT_BIT;
	stages[1].module = fm;
	stages[1].pName = "main";

	VkPipelineVertexInputStateCreateInfo vi = { VR_ST_VERT_IN };
	VkPipelineInputAssemblyStateCreateInfo ia = { VR_ST_IA };
	ia.topology = VR_PRIM_LIST;
	VkPipelineViewportStateCreateInfo vp = { VR_ST_VP_STATE };
	vp.viewportCount = 1;
	vp.scissorCount = 1;
	VkPipelineRasterizationStateCreateInfo rs = { VR_ST_RAST_STATE };
	rs.polygonMode = VK_POLYGON_MODE_FILL;
	rs.cullMode = VK_CULL_MODE_NONE;
	rs.lineWidth = 1.0f;
	VkPipelineMultisampleStateCreateInfo ms = { VR_ST_MS_STATE };
	ms.rasterizationSamples = VK_SAMPLE_COUNT_1_BIT;
	memset(cba, 0, sizeof cba);
	for (uint32_t i = 0; i < n_out; ++i)
		cba[i].colorWriteMask = 0xF;
	VkPipelineColorBlendStateCreateInfo cb = { VR_ST_CB_STATE };
	cb.attachmentCount = n_out;
	cb.pAttachments = cba;
	VkDynamicState dyn[2] = { VK_DYNAMIC_STATE_VIEWPORT,
				  VK_DYNAMIC_STATE_SCISSOR };
	VkPipelineDynamicStateCreateInfo ds = { VR_ST_DYN_STATE };
	ds.dynamicStateCount = 2;
	ds.pDynamicStates = dyn;
	VkPipelineRenderingCreateInfo ri = {
		VK_STRUCTURE_TYPE_PIPELINE_RENDERING_CREATE_INFO
	};
	ri.viewMask = view_mask;
	ri.colorAttachmentCount = n_out;
	ri.pColorAttachmentFormats = out_fmts;

	VkPipelineFragmentShadingRateStateCreateInfoKHR fsr_st = {
		VR_ST_FSR_PIPE
	};
	VkGraphicsPipelineCreateInfo pci = {
		VK_STRUCTURE_TYPE_GRAPHICS_PIPELINE_CREATE_INFO
	};
	pci.pNext = &ri;
	if (allow_vrs && g_has_fsr) {
		pci.flags |= VR_PIPE_FSR_BIT;
		fsr_st.fragmentSize.width = 1;
		fsr_st.fragmentSize.height = 1;
		fsr_st.combinerOps[0] = VR_FSR_OP_KEEP;
		fsr_st.combinerOps[1] = VR_FSR_OP_REPLACE;
		fsr_st.pNext = pci.pNext;
		pci.pNext = &fsr_st;
	}
	pci.stageCount = 2;
	pci.pStages = stages;
	pci.pVertexInputState = &vi;
	pci.pInputAssemblyState = &ia;
	pci.pViewportState = &vp;
	pci.pRasterizationState = &rs;
	pci.pMultisampleState = &ms;
	pci.pColorBlendState = &cb;
	pci.pDynamicState = &ds;
	pci.layout = layout;
	if (vkCreateGraphicsPipelines(g_dev, VK_NULL_HANDLE, 1, &pci, NULL,
				      &pipe) != VK_SUCCESS)
		pipe = VK_NULL_HANDLE;
	vkDestroyShaderModule(g_dev, vm, NULL);
	vkDestroyShaderModule(g_dev, fm, NULL);
	return pipe;
}

static VkPipeline vr_mk_pipe_mrt(const char *vs_src, const char *fs_src,
				 VkPipelineLayout layout,
				 const VkFormat *out_fmts, uint32_t n_out,
				 uint32_t view_mask)
{
	return vr_mk_pipe_mrt_ex(vs_src, fs_src, layout, out_fmts, n_out,
				 view_mask, 0);
}

static VkPipeline vr_mk_pipe(const char *vs_src, const char *fs_src,
			     VkPipelineLayout layout, VkFormat out_fmt,
			     uint32_t view_mask)
{
	return vr_mk_pipe_mrt(vs_src, fs_src, layout, &out_fmt, 1u, view_mask);
}

static VrScEyeViews *vr_get_sc_eye_views(VrScEyeViews *cache, uint32_t *count,
					 VkImage img, VkFormat fmt)
{
	for (uint32_t i = 0; i < *count; ++i) {
		if (cache[i].img == img)
			return &cache[i];
	}
	if (*count >= 16)
		return NULL;
	VrScEyeViews *ev = &cache[*count];
	ev->img = img;
	ev->layer_view[0] = VK_NULL_HANDLE;
	ev->layer_view[1] = VK_NULL_HANDLE;
	ev->array_view = VK_NULL_HANDLE;
	for (uint32_t l = 0; l < 2; ++l) {
		VkImageViewCreateInfo vci = { VR_ST_IMG_VIEW };
		vci.image = img;
		vci.viewType = VK_IMAGE_VIEW_TYPE_2D;
		vci.format = fmt;
		vci.subresourceRange.aspectMask = VK_IMAGE_ASPECT_COLOR_BIT;
		vci.subresourceRange.baseMipLevel = 0;
		vci.subresourceRange.levelCount = 1;
		vci.subresourceRange.baseArrayLayer = l;
		vci.subresourceRange.layerCount = 1;
		if (vkCreateImageView(g_dev, &vci, NULL, &ev->layer_view[l]) !=
		    VK_SUCCESS)
			return NULL;
	}
	{
		VkImageViewCreateInfo vci = { VR_ST_IMG_VIEW };
		vci.image = img;
		vci.viewType = VK_IMAGE_VIEW_TYPE_2D_ARRAY;
		vci.format = fmt;
		vci.subresourceRange.aspectMask = VK_IMAGE_ASPECT_COLOR_BIT;
		vci.subresourceRange.baseMipLevel = 0;
		vci.subresourceRange.levelCount = 1;
		vci.subresourceRange.baseArrayLayer = 0;
		vci.subresourceRange.layerCount = 2;
		if (vkCreateImageView(g_dev, &vci, NULL, &ev->array_view) !=
		    VK_SUCCESS)
			ev->array_view = VK_NULL_HANDLE;
	}
	(*count)++;
	return ev;
}

static VrScDepthViews *vr_get_sc_depth_views(int eye, VkImage img, VkFormat fmt,
					     int has_stencil)
{
	if (eye < 0 || eye > 1 || !img)
		return NULL;
	for (uint32_t i = 0; i < g_vr_vk.n_depth_sc_views[eye]; ++i) {
		if (g_vr_vk.depth_sc_views[eye][i].img == img)
			return &g_vr_vk.depth_sc_views[eye][i];
	}
	if (g_vr_vk.n_depth_sc_views[eye] >= 16u)
		return NULL;
	VrScDepthViews *dv =
		&g_vr_vk.depth_sc_views[eye][g_vr_vk.n_depth_sc_views[eye]];
	VkImageViewCreateInfo vci = { VR_ST_IMG_VIEW };
	dv->img = img;
	dv->sample_view = VK_NULL_HANDLE;
	dv->attach_view = VK_NULL_HANDLE;
	vci.image = img;
	vci.viewType = VK_IMAGE_VIEW_TYPE_2D;
	vci.format = fmt;
	vci.subresourceRange.aspectMask = VK_IMAGE_ASPECT_DEPTH_BIT;
	vci.subresourceRange.levelCount = 1;
	vci.subresourceRange.layerCount = 1;
	if (vkCreateImageView(g_dev, &vci, NULL, &dv->sample_view) !=
	    VK_SUCCESS)
		return NULL;
	vci.subresourceRange.aspectMask =
		VK_IMAGE_ASPECT_DEPTH_BIT |
		(has_stencil ? VK_IMAGE_ASPECT_STENCIL_BIT : 0);
	if (vkCreateImageView(g_dev, &vci, NULL, &dv->attach_view) !=
	    VK_SUCCESS) {
		vkDestroyImageView(g_dev, dv->sample_view, NULL);
		dv->sample_view = VK_NULL_HANDLE;
		return NULL;
	}
	g_vr_vk.n_depth_sc_views[eye]++;
	return dv;
}

static VkImageView vr_get_sc_view(VrScViews *cache, uint32_t *count,
				  VkImage img, VkFormat fmt, uint32_t layers)
{
	for (uint32_t i = 0; i < *count; ++i) {
		if (cache[i].img == img)
			return cache[i].view;
	}
	if (*count >= 16)
		return VK_NULL_HANDLE;
	VkImageViewCreateInfo vci = { VR_ST_IMG_VIEW };
	vci.image = img;
	vci.viewType = layers > 1 ? VK_IMAGE_VIEW_TYPE_2D_ARRAY :
				    VK_IMAGE_VIEW_TYPE_2D;
	vci.format = fmt;
	vci.subresourceRange.aspectMask = VK_IMAGE_ASPECT_COLOR_BIT;
	vci.subresourceRange.levelCount = 1;
	vci.subresourceRange.layerCount = layers;
	VkImageView view = VK_NULL_HANDLE;
	if (vkCreateImageView(g_dev, &vci, NULL, &view) != VK_SUCCESS)
		return VK_NULL_HANDLE;
	cache[*count].img = img;
	cache[*count].view = view;
	(*count)++;
	return view;
}

static VkImageView vr_get_ui_src_view(GfxTex *bb)
{
	VkImageViewCreateInfo vci = { VR_ST_IMG_VIEW };

	if (!bb || !bb->img)
		return VK_NULL_HANDLE;
	if (g_vr_vk.ui_src_img == bb->img && g_vr_vk.ui_src_view)
		return g_vr_vk.ui_src_view;
	if (g_vr_vk.ui_src_view) {
		vkDestroyImageView(g_dev, g_vr_vk.ui_src_view, NULL);
		g_vr_vk.ui_src_view = VK_NULL_HANDLE;
		g_vr_vk.ui_src_img = VK_NULL_HANDLE;
	}
	vci.image = bb->img;
	vci.viewType = VK_IMAGE_VIEW_TYPE_2D;
	vci.format = bb->vf;
	vci.components.r = VK_COMPONENT_SWIZZLE_IDENTITY;
	vci.components.g = VK_COMPONENT_SWIZZLE_IDENTITY;
	vci.components.b = VK_COMPONENT_SWIZZLE_IDENTITY;
	vci.components.a = VK_COMPONENT_SWIZZLE_IDENTITY;
	vci.subresourceRange.aspectMask = VK_IMAGE_ASPECT_COLOR_BIT;
	vci.subresourceRange.levelCount = 1;
	vci.subresourceRange.layerCount = 1;
	if (vkCreateImageView(g_dev, &vci, NULL, &g_vr_vk.ui_src_view) !=
	    VK_SUCCESS)
		return bb->view;
	g_vr_vk.ui_src_img = bb->img;
	return g_vr_vk.ui_src_view;
}

static void vr_barrier(VkCommandBuffer cb, VkImage img, VkImageLayout old_l,
		       VkImageLayout new_l, uint32_t layers)
{
	VkImageMemoryBarrier2 b = { VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER_2 };
	switch (old_l) {
	case VR_IMG_COLOR_ATT:
		b.srcStageMask =
			VK_PIPELINE_STAGE_2_COLOR_ATTACHMENT_OUTPUT_BIT;
		b.srcAccessMask = VK_ACCESS_2_COLOR_ATTACHMENT_WRITE_BIT;
		break;
	case VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL:
		b.srcStageMask = VK_PIPELINE_STAGE_2_TRANSFER_BIT;
		b.srcAccessMask = VK_ACCESS_2_TRANSFER_WRITE_BIT;
		break;
	case VR_IMG_SHADER_RO:
		b.srcStageMask = VK_PIPELINE_STAGE_2_FRAGMENT_SHADER_BIT;
		b.srcAccessMask = 0;
		break;
	default:
		b.srcStageMask = VK_PIPELINE_STAGE_2_TOP_OF_PIPE_BIT;
		b.srcAccessMask = 0;
		break;
	}
	switch (new_l) {
	case VR_IMG_COLOR_ATT:
		b.dstStageMask =
			VK_PIPELINE_STAGE_2_COLOR_ATTACHMENT_OUTPUT_BIT;
		b.dstAccessMask = VK_ACCESS_2_COLOR_ATTACHMENT_WRITE_BIT;
		break;
	case VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL:
		b.dstStageMask = VK_PIPELINE_STAGE_2_TRANSFER_BIT;
		b.dstAccessMask = VK_ACCESS_2_TRANSFER_WRITE_BIT;
		break;
	case VR_IMG_SHADER_RO:
		b.dstStageMask = VK_PIPELINE_STAGE_2_FRAGMENT_SHADER_BIT;
		b.dstAccessMask = VK_ACCESS_2_SHADER_SAMPLED_READ_BIT;
		break;
	default:
		b.dstStageMask = VK_PIPELINE_STAGE_2_ALL_COMMANDS_BIT;
		b.dstAccessMask = VK_ACCESS_2_MEMORY_READ_BIT |
				  VK_ACCESS_2_MEMORY_WRITE_BIT;
		break;
	}
	b.oldLayout = old_l;
	b.newLayout = new_l;
	b.srcQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
	b.dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
	b.image = img;
	b.subresourceRange.aspectMask = VK_IMAGE_ASPECT_COLOR_BIT;
	b.subresourceRange.levelCount = 1;
	b.subresourceRange.layerCount = layers;
	VkDependencyInfo di = { VK_STRUCTURE_TYPE_DEPENDENCY_INFO };
	di.imageMemoryBarrierCount = 1;
	di.pImageMemoryBarriers = &b;
	vkCmdPipelineBarrier2(cb, &di);
}

static void vr_vk_sync_shadows(const struct xi_vr_runtime_state *st)
{
	int mode = st->cfg.vr_shadow_mode;
	int alpha_pct = st->cfg.vr_shadow_alpha_pct;
	int actor_sz = st->cfg.vr_actor_shadow_size;
	int static_sz = st->cfg.vr_static_shadow_size;
	int dist_m = st->cfg.vr_shadow_dist_m;
	int shd_soft = st->cfg.vr_shadow_soft ? 1 : 0;
	int draw_w = st->cfg.vr_draw_world_pct;
	int draw_e = st->cfg.vr_draw_entities_pct;
	int night_b = st->cfg.vr_night_bright_pct;
	float str = 0.0f;

	if (mode < 0)
		mode = 0;
	else if (mode > 3)
		mode = 3;
	if (alpha_pct < 0)
		alpha_pct = 0;
	else if (alpha_pct > 100)
		alpha_pct = 100;
	if (actor_sz < 256)
		actor_sz = 256;
	else if (actor_sz > 2048)
		actor_sz = 2048;
	if (static_sz < 512)
		static_sz = 512;
	else if (static_sz > 2048)
		static_sz = 2048;
	if (dist_m < 20)
		dist_m = 20;
	else if (dist_m > 120)
		dist_m = 120;
	if (draw_w < 50)
		draw_w = 50;
	else if (draw_w > 400)
		draw_w = 400;
	if (draw_e < 50)
		draw_e = 50;
	else if (draw_e > 300)
		draw_e = 300;
	if (night_b < 40)
		night_b = 40;
	else if (night_b > 150)
		night_b = 150;

	if (g_vr_vk.shd_synced && g_vr_vk.shd_last_mode == mode &&
	    g_vr_vk.shd_last_alpha == alpha_pct &&
	    g_vr_vk.shd_last_actor_sz == actor_sz &&
	    g_vr_vk.shd_last_static_sz == static_sz &&
	    g_vr_vk.shd_last_dist_m == dist_m &&
	    g_vr_vk.shd_last_soft == shd_soft &&
	    g_vr_vk.gfx_last_draw_w == draw_w &&
	    g_vr_vk.gfx_last_draw_e == draw_e &&
	    g_vr_vk.gfx_last_night == night_b)
		return;

	g_vr_vk.shd_synced = 1;
	g_vr_vk.shd_last_mode = mode;
	g_vr_vk.shd_last_alpha = alpha_pct;
	g_vr_vk.shd_last_actor_sz = actor_sz;
	g_vr_vk.shd_last_static_sz = static_sz;
	g_vr_vk.shd_last_dist_m = dist_m;
	g_vr_vk.shd_last_soft = shd_soft;
	g_vr_vk.gfx_last_draw_w = draw_w;
	g_vr_vk.gfx_last_draw_e = draw_e;
	g_vr_vk.gfx_last_night = night_b;

	gfx_fx_set("draw", (float)draw_w * 0.01f);
	gfx_fx_set("draw_entities", (float)draw_e * 0.01f);
	gfx_fx_set("night_exposure", (float)night_b * 0.01f);

	if (mode == 0) {
		gfx_fx_set("scene_shadows", 0.0f);
		gfx_fx_set("gameshadows", 2.0f);
	} else if (mode == 1) {
		gfx_fx_set("scene_shadows", 0.0f);
		gfx_fx_set("gameshadows", 1.0f);
	} else {
		str = (float)alpha_pct / 55.0f;
		if (str < 0.0f)
			str = 0.0f;
		else if (str > 1.0f)
			str = 1.0f;
		gfx_fx_set("scene_shadows", str);
		gfx_fx_set("scene_shadow_chars", 1.0f);
		gfx_fx_set("scene_shadow_size",
			   (mode == 3) ? (float)static_sz : 512.0f);
		gfx_fx_set("scene_shadow_cascades", (mode == 3) ? 2.0f : 1.0f);
		/* reach {0.06, 0.18}: c0 = dist_m/3, c1 = dist_m. */
		gfx_fx_set("scene_shadow_far", (float)dist_m / 0.18f);
		gfx_fx_set("scene_shadow_fit", 1.0f);
		gfx_fx_set("scene_shadow_fit_size", (float)actor_sz);
		gfx_fx_set("scene_shadow_fit_reach", 12.0f);
		gfx_fx_set("shadow_soft_q", shd_soft ? 1.0f : 0.0f);
		gfx_fx_set("shadow_softness", 0.0f);
		gfx_fx_set("sky_chase", 2.0f);
		gfx_fx_set("scene_shadow_roll", 0.0f);
		gfx_fx_set("scene_shadow_step", 0.6f);
		gfx_fx_set("scene_shadow_band", 1.0f);
		/* Real shadow maps on: skip legacy 64x64 blob-shadow RTTs. */
		gfx_fx_set("gameshadows", 2.0f);
	}

	fprintf(stderr,
		"[recomp] vr: shadows mode=%d alpha=%d%% strength=%.2f dist=%dm static=%d actor=%d soft=%d draw=%d%%/%d%% night=%d%%\n",
		mode, alpha_pct, (double)str, dist_m, static_sz, actor_sz,
		shd_soft, draw_w, draw_e, night_b);
}

static int vr_vk_init(void)
{
	struct xi_vr_runtime_state *st = xi_vr_state();
	VkFormat eye_fmt, ui_fmt;

	if (g_vr_vk.inited || g_vr_vk.failed || !st->active)
		return g_vr_vk.inited;

	g_vr_vk.eye_w = st->eye_w ? st->eye_w : 2176u;
	g_vr_vk.eye_h = st->eye_h ? st->eye_h : 2176u;
	g_vr_vk.ui_w = st->ui_w ? st->ui_w : 2560u;
	g_vr_vk.ui_h = st->ui_h ? st->ui_h : 1080u;
	g_vr_vk.clear_color[0] = 0.0f;
	g_vr_vk.clear_color[1] = 0.0f;
	g_vr_vk.clear_color[2] = 0.0f;
	g_vr_vk.clear_color[3] = 1.0f;
	g_vr_vk.clear_z = 1.0f;

	eye_fmt = (VkFormat)(xi_vr_xr_eye_format() ? xi_vr_xr_eye_format() :
						     VK_FORMAT_R8G8B8A8_SRGB);
	ui_fmt = (VkFormat)(xi_vr_xr_ui_format() ? xi_vr_xr_ui_format() :
						   VK_FORMAT_R8G8B8A8_UNORM);

	vr_sm_init(&g_vr_vk.sm, st->cfg.vr_shadow_mode,
		   (uint32_t)st->cfg.vr_actor_shadow_size,
		   (uint32_t)st->cfg.vr_static_shadow_size);

	VkFormat vr_depth_fmt = g_depth_format;
	if (xi_vr_xr_depth_format() != 0) {
		vr_depth_fmt = (VkFormat)xi_vr_xr_depth_format();
	} else {
		VkFormatProperties dfp;
		const VkFormatFeatureFlags need =
			VK_FORMAT_FEATURE_DEPTH_STENCIL_ATTACHMENT_BIT |
			VK_FORMAT_FEATURE_SAMPLED_IMAGE_BIT;
		vkGetPhysicalDeviceFormatProperties(
			g_phys, VK_FORMAT_D24_UNORM_S8_UINT, &dfp);
		if ((dfp.optimalTilingFeatures & need) == need)
			vr_depth_fmt = VK_FORMAT_D24_UNORM_S8_UINT;
	}
	g_vr_vk.vrs_auto_eff = 2;

	for (int e = 0; e < 2; ++e) {
		g_vr_vk.eye_rt[e] = tex_create(GFX_TEX_2D, F_A8R8G8B8,
					       g_vr_vk.eye_w, g_vr_vk.eye_h, 1,
					       GFX_USE_RT,
					       VK_FORMAT_B8G8R8A8_UNORM, 1);
		g_vr_vk.eye_ds_internal[e] = tex_create(
			GFX_TEX_2D, F_D24S8, g_vr_vk.eye_w, g_vr_vk.eye_h, 1,
			GFX_USE_DEPTH, vr_depth_fmt, 1);
		g_vr_vk.eye_ds[e] = g_vr_vk.eye_ds_internal[e];
		g_vr_vk.eye_overlay_rt[e] = tex_create(
			GFX_TEX_2D, F_A8R8G8B8, g_vr_vk.eye_w, g_vr_vk.eye_h, 1,
			GFX_USE_RT, VK_FORMAT_B8G8R8A8_UNORM, 1);
		if (!g_vr_vk.eye_rt[e] || !g_vr_vk.eye_ds_internal[e] ||
		    !g_vr_vk.eye_overlay_rt[e]) {
			fprintf(stderr,
				"[recomp] vr: failed to create eye %d GfxTex targets\n",
				e);
			g_vr_vk.failed = 1;
			return 0;
		}
		memset(&g_vr_vk.eye_depth_sc_tex[e], 0,
		       sizeof g_vr_vk.eye_depth_sc_tex[e]);
		g_vr_vk.eye_depth_sc_tex[e].type = GFX_TEX_2D;
		g_vr_vk.eye_depth_sc_tex[e].use = GFX_USE_DEPTH;
		g_vr_vk.eye_depth_sc_tex[e].fmt = F_D24S8;
		g_vr_vk.eye_depth_sc_tex[e].w = g_vr_vk.eye_w;
		g_vr_vk.eye_depth_sc_tex[e].h = g_vr_vk.eye_h;
		g_vr_vk.eye_depth_sc_tex[e].levels = 1;
		g_vr_vk.eye_depth_sc_tex[e].mips = 1;
		g_vr_vk.eye_depth_sc_tex[e].nlayers = 1;
		g_vr_vk.eye_depth_sc_tex[e].vf = vr_depth_fmt;
		g_vr_vk.eye_depth_sc_tex[e].has_stencil =
			(vr_depth_fmt == VK_FORMAT_D24_UNORM_S8_UINT ||
			 vr_depth_fmt == VK_FORMAT_D32_SFLOAT_S8_UINT);
		g_vr_vk.eye_depth_sc_tex[e].aspect =
			VK_IMAGE_ASPECT_DEPTH_BIT |
			(g_vr_vk.eye_depth_sc_tex[e].has_stencil ?
				 VK_IMAGE_ASPECT_STENCIL_BIT :
				 0);
		g_vr_vk.eye_depth_sc_tex[e].rtv = &g_vr_vk.depth_sc_rtv_slot[e];
	}
	if (g_ts_mask != 0 && g_ts_period > 0.0) {
		VkQueryPoolCreateInfo qpci = {
			VK_STRUCTURE_TYPE_QUERY_POOL_CREATE_INFO
		};
		qpci.queryType = VK_QUERY_TYPE_TIMESTAMP;
		qpci.queryCount = 7;
		for (int i = 0; i < FRAMES; ++i) {
			if (vkCreateQueryPool(g_dev, &qpci, NULL,
					      &g_vr_vk.vr_ts_pool[i]) !=
			    VK_SUCCESS)
				g_vr_vk.vr_ts_pool[i] = VK_NULL_HANDLE;
			g_vr_vk.vr_ts_written[i] = 0;
		}
	}

	if (!vr_mk_target(&g_vr_vk.hist[0], g_vr_vk.eye_w, g_vr_vk.eye_h, 2,
			  VK_FORMAT_B10G11R11_UFLOAT_PACK32) ||
	    !vr_mk_target(&g_vr_vk.hist[1], g_vr_vk.eye_w, g_vr_vk.eye_h, 2,
			  VK_FORMAT_B10G11R11_UFLOAT_PACK32)) {
		fprintf(stderr,
			"[recomp] vr: failed to create TAA history targets\n");
		g_vr_vk.failed = 1;
		return 0;
	}
	if (!vr_mk_target(&g_vr_vk.eye_motion, g_vr_vk.eye_w, g_vr_vk.eye_h, 2,
			  VK_FORMAT_R16G16_SFLOAT)) {
		fprintf(stderr,
			"[recomp] vr: failed to create actor motion target (camera-only TAA fallback)\n");
	}

	/* Direct stereo blit (eye_rt + overlay -> swapchain, opt FXAA). */
	{
		VkDescriptorSetLayoutBinding b[2] = {
			{ 0, VR_DT_SAMPLED_IMG, 1, VK_SHADER_STAGE_FRAGMENT_BIT,
			  NULL },
			{ 1, VR_DT_SAMPLED_IMG, 1, VK_SHADER_STAGE_FRAGMENT_BIT,
			  NULL },
		};
		VkPushConstantRange pcr = { VK_SHADER_STAGE_FRAGMENT_BIT, 0,
					    48 };
		VkPipelineLayoutCreateInfo plci = {
			VK_STRUCTURE_TYPE_PIPELINE_LAYOUT_CREATE_INFO
		};
		g_vr_vk.dsl_stereo = vr_mk_dsl(2, b);
		plci.setLayoutCount = 1;
		plci.pSetLayouts = &g_vr_vk.dsl_stereo;
		plci.pushConstantRangeCount = 1;
		plci.pPushConstantRanges = &pcr;
		vkCreatePipelineLayout(g_dev, &plci, NULL, &g_vr_vk.pl_stereo);
		g_vr_vk.pipe_stereo =
			vr_mk_pipe(VR_UI_VS_GLSL, VR_STEREO_EYE_FS_GLSL,
				   g_vr_vk.pl_stereo, eye_fmt, 0u);
	}

	/* Per-actor skinned motion vectors (R16G16_SFLOAT + RO depth). */
	if (g_vr_vk.eye_motion.img) {
		VkDescriptorSetLayoutBinding b[4] = {
			{ 0, VR_DT_SSBO, 1, VK_SHADER_STAGE_VERTEX_BIT, NULL },
			{ 1, VR_DT_SSBO, 1, VK_SHADER_STAGE_VERTEX_BIT, NULL },
			{ 2, VR_DT_SSBO, 1, VK_SHADER_STAGE_VERTEX_BIT, NULL },
			{ 3, VR_DT_UBO, 1,
			  VK_SHADER_STAGE_VERTEX_BIT |
				  VK_SHADER_STAGE_FRAGMENT_BIT,
			  NULL },
		};
		VkPushConstantRange pcr = { VK_SHADER_STAGE_VERTEX_BIT, 0, 16 };
		VkPipelineLayoutCreateInfo plci = {
			VK_STRUCTURE_TYPE_PIPELINE_LAYOUT_CREATE_INFO
		};
		VkShaderModule vm = compile_glsl(VR_CHAR_MV_VS_GLSL, 0);
		VkShaderModule fm = compile_glsl(VR_CHAR_MV_FS_GLSL, 1);
		g_vr_vk.dsl_char_mv = vr_mk_dsl(4, b);
		plci.setLayoutCount = 1;
		plci.pSetLayouts = &g_vr_vk.dsl_char_mv;
		plci.pushConstantRangeCount = 1;
		plci.pPushConstantRanges = &pcr;
		vkCreatePipelineLayout(g_dev, &plci, NULL, &g_vr_vk.pl_char_mv);
		if (vm && fm && g_vr_vk.pl_char_mv) {
			VkPipelineShaderStageCreateInfo stages[2] = {
				{ VR_ST_SHADER_STAGE },
				{ VR_ST_SHADER_STAGE },
			};
			VkPipelineVertexInputStateCreateInfo vi = {
				VR_ST_VERT_IN
			};
			VkPipelineInputAssemblyStateCreateInfo ia;

			memset(&ia, 0, sizeof(ia));
			ia.sType = VR_ST_IA;
			VkPipelineViewportStateCreateInfo vp = {
				VR_ST_VP_STATE
			};
			VkPipelineRasterizationStateCreateInfo rs = {
				VR_ST_RAST_STATE
			};
			VkPipelineMultisampleStateCreateInfo ms = {
				VR_ST_MS_STATE
			};
			VkPipelineDepthStencilStateCreateInfo ds = {
				VR_ST_DS_STATE
			};
			VkPipelineColorBlendAttachmentState cba = { 0 };
			VkPipelineColorBlendStateCreateInfo cb = {
				VR_ST_CB_STATE
			};
			VkDynamicState dyns[4] = {
				VK_DYNAMIC_STATE_VIEWPORT,
				VK_DYNAMIC_STATE_SCISSOR,
				VK_DYNAMIC_STATE_DEPTH_BIAS,
				VK_DYNAMIC_STATE_PRIMITIVE_TOPOLOGY,
			};
			VkPipelineDynamicStateCreateInfo dyn = {
				VR_ST_DYN_STATE
			};
			VkFormat mv_fmt = VK_FORMAT_R16G16_SFLOAT;
			VkPipelineRenderingCreateInfo pri = {
				VK_STRUCTURE_TYPE_PIPELINE_RENDERING_CREATE_INFO
			};
			VkGraphicsPipelineCreateInfo pci = {
				VK_STRUCTURE_TYPE_GRAPHICS_PIPELINE_CREATE_INFO
			};

			stages[0].stage = VK_SHADER_STAGE_VERTEX_BIT;
			stages[0].module = vm;
			stages[0].pName = "main";
			stages[1].stage = VK_SHADER_STAGE_FRAGMENT_BIT;
			stages[1].module = fm;
			stages[1].pName = "main";
			ia.topology = VR_PRIM_LIST;
			vp.viewportCount = 1;
			vp.scissorCount = 1;
			rs.polygonMode = VK_POLYGON_MODE_FILL;
			rs.cullMode = VK_CULL_MODE_NONE;
			rs.frontFace = VK_FRONT_FACE_CLOCKWISE;
			rs.depthBiasEnable = VK_TRUE;
			rs.lineWidth = 1.0f;
			ms.rasterizationSamples = VK_SAMPLE_COUNT_1_BIT;
			ds.depthTestEnable = VK_TRUE;
			ds.depthWriteEnable = VK_FALSE;
			ds.depthCompareOp = VK_COMPARE_OP_LESS_OR_EQUAL;
			cba.colorWriteMask = VK_COLOR_COMPONENT_R_BIT |
					     VK_COLOR_COMPONENT_G_BIT;
			cb.attachmentCount = 1;
			cb.pAttachments = &cba;
			dyn.dynamicStateCount = 4;
			dyn.pDynamicStates = dyns;
			pri.colorAttachmentCount = 1;
			pri.pColorAttachmentFormats = &mv_fmt;
			pri.depthAttachmentFormat = g_vr_vk.eye_ds[0]->vf;
			if (pri.depthAttachmentFormat ==
				    VK_FORMAT_D24_UNORM_S8_UINT ||
			    pri.depthAttachmentFormat ==
				    VK_FORMAT_D32_SFLOAT_S8_UINT)
				pri.stencilAttachmentFormat =
					pri.depthAttachmentFormat;
			pci.pNext = &pri;
			VkPipelineFragmentShadingRateStateCreateInfoKHR
				mv_fsr_st = { VR_ST_FSR_PIPE };
			if (g_has_fsr) {
				pci.flags |= VR_PIPE_FSR_BIT;
				mv_fsr_st.fragmentSize.width = 1;
				mv_fsr_st.fragmentSize.height = 1;
				mv_fsr_st.combinerOps[0] = VR_FSR_OP_KEEP;
				mv_fsr_st.combinerOps[1] = VR_FSR_OP_REPLACE;
				mv_fsr_st.pNext = pci.pNext;
				pci.pNext = &mv_fsr_st;
			}
			pci.stageCount = 2;
			pci.pStages = stages;
			pci.pVertexInputState = &vi;
			pci.pInputAssemblyState = &ia;
			pci.pViewportState = &vp;
			pci.pRasterizationState = &rs;
			pci.pMultisampleState = &ms;
			pci.pDepthStencilState = &ds;
			pci.pColorBlendState = &cb;
			pci.pDynamicState = &dyn;
			pci.layout = g_vr_vk.pl_char_mv;
			if (vkCreateGraphicsPipelines(
				    g_dev, VK_NULL_HANDLE, 1, &pci, NULL,
				    &g_vr_vk.pipe_char_mv) != VK_SUCCESS) {
				g_vr_vk.pipe_char_mv = VK_NULL_HANDLE;
				fprintf(stderr,
					"[recomp] vr: actor MV pipeline create failed (camera-only TAA fallback)\n");
			}
		}
		if (vm)
			vkDestroyShaderModule(g_dev, vm, NULL);
		if (fm)
			vkDestroyShaderModule(g_dev, fm, NULL);
	}

	/* Single-layer TAA Pass 1 pipeline (used when RCAS > 0%) */
	{
		VkDescriptorSetLayoutBinding b[4] = {
			{ 0, VR_DT_SAMPLED_IMG, 1, VK_SHADER_STAGE_FRAGMENT_BIT,
			  NULL },
			{ 1, VR_DT_SAMPLED_IMG, 1, VK_SHADER_STAGE_FRAGMENT_BIT,
			  NULL },
			{ 2, VR_DT_SAMPLED_IMG, 1, VK_SHADER_STAGE_FRAGMENT_BIT,
			  NULL },
			{ 3, VR_DT_SAMPLED_IMG, 1, VK_SHADER_STAGE_FRAGMENT_BIT,
			  NULL },
		};
		VkPushConstantRange pcr = { VK_SHADER_STAGE_FRAGMENT_BIT, 0,
					    sizeof(VrTaaPC) };
		VkPipelineLayoutCreateInfo plci = {
			VK_STRUCTURE_TYPE_PIPELINE_LAYOUT_CREATE_INFO
		};
		g_vr_vk.dsl_taa = vr_mk_dsl(4, b);
		plci.setLayoutCount = 1;
		plci.pSetLayouts = &g_vr_vk.dsl_taa;
		plci.pushConstantRangeCount = 1;
		plci.pPushConstantRanges = &pcr;
		vkCreatePipelineLayout(g_dev, &plci, NULL, &g_vr_vk.pl_taa);
		VkFormat taa_fmt = VK_FORMAT_B10G11R11_UFLOAT_PACK32;
		g_vr_vk.pipe_taa =
			vr_mk_pipe_mrt_ex(VR_UI_VS_GLSL, VR_TAA_FS_GLSL,
					  g_vr_vk.pl_taa, &taa_fmt, 1u, 0u, 1);
	}

	/* Single-layer 1-pass MRT TAA pipeline (used when RCAS == 0%) */
	{
		VkDescriptorSetLayoutBinding b[5] = {
			{ 0, VR_DT_SAMPLED_IMG, 1, VK_SHADER_STAGE_FRAGMENT_BIT,
			  NULL },
			{ 1, VR_DT_SAMPLED_IMG, 1, VK_SHADER_STAGE_FRAGMENT_BIT,
			  NULL },
			{ 2, VR_DT_SAMPLED_IMG, 1, VK_SHADER_STAGE_FRAGMENT_BIT,
			  NULL },
			{ 3, VR_DT_SAMPLED_IMG, 1, VK_SHADER_STAGE_FRAGMENT_BIT,
			  NULL },
			{ 4, VR_DT_SAMPLED_IMG, 1, VK_SHADER_STAGE_FRAGMENT_BIT,
			  NULL },
		};
		VkPushConstantRange pcr = { VK_SHADER_STAGE_FRAGMENT_BIT, 0,
					    sizeof(VrTaaDirectPC) };
		VkPipelineLayoutCreateInfo plci = {
			VK_STRUCTURE_TYPE_PIPELINE_LAYOUT_CREATE_INFO
		};
		VkFormat fmts[2] = { VK_FORMAT_B10G11R11_UFLOAT_PACK32,
				     eye_fmt };
		g_vr_vk.dsl_taa_direct = vr_mk_dsl(5, b);
		plci.setLayoutCount = 1;
		plci.pSetLayouts = &g_vr_vk.dsl_taa_direct;
		plci.pushConstantRangeCount = 1;
		plci.pPushConstantRanges = &pcr;
		vkCreatePipelineLayout(g_dev, &plci, NULL,
				       &g_vr_vk.pl_taa_direct);
		g_vr_vk.pipe_taa_direct = vr_mk_pipe_mrt_ex(
			VR_UI_VS_GLSL, VR_TAA_DIRECT_FS_GLSL,
			g_vr_vk.pl_taa_direct, fmts, 2u, 0u, 1);
	}

	/* Single-layer RCAS pass 2 (writes eye swapchain + overlay). */
	{
		VkDescriptorSetLayoutBinding b[2] = {
			{ 0, VR_DT_SAMPLED_IMG, 1, VK_SHADER_STAGE_FRAGMENT_BIT,
			  NULL },
			{ 1, VR_DT_SAMPLED_IMG, 1, VK_SHADER_STAGE_FRAGMENT_BIT,
			  NULL },
		};
		VkPushConstantRange pcr = { VK_SHADER_STAGE_FRAGMENT_BIT, 0,
					    64 };
		VkPipelineLayoutCreateInfo plci = {
			VK_STRUCTURE_TYPE_PIPELINE_LAYOUT_CREATE_INFO
		};
		g_vr_vk.dsl_rcas = vr_mk_dsl(2, b);
		plci.setLayoutCount = 1;
		plci.pSetLayouts = &g_vr_vk.dsl_rcas;
		plci.pushConstantRangeCount = 1;
		plci.pPushConstantRanges = &pcr;
		vkCreatePipelineLayout(g_dev, &plci, NULL, &g_vr_vk.pl_rcas);
		g_vr_vk.pipe_rcas = vr_mk_pipe(VR_UI_VS_GLSL, VR_RCAS_FS_GLSL,
					       g_vr_vk.pl_rcas, eye_fmt, 0u);
	}

	/* Phase 4C: multiview RCAS pass 2 pipeline (viewMask = 0x3). */
	{
		VkDescriptorSetLayoutBinding b[3] = {
			{ 0, VR_DT_SAMPLED_IMG, 1, VK_SHADER_STAGE_FRAGMENT_BIT,
			  NULL },
			{ 1, VR_DT_SAMPLED_IMG, 1, VK_SHADER_STAGE_FRAGMENT_BIT,
			  NULL },
			{ 2, VR_DT_SAMPLED_IMG, 1, VK_SHADER_STAGE_FRAGMENT_BIT,
			  NULL },
		};
		VkPushConstantRange pcr = { VK_SHADER_STAGE_FRAGMENT_BIT, 0,
					    96 };
		VkPipelineLayoutCreateInfo plci = {
			VK_STRUCTURE_TYPE_PIPELINE_LAYOUT_CREATE_INFO
		};
		g_vr_vk.dsl_rcas_mv = vr_mk_dsl(3, b);
		plci.setLayoutCount = 1;
		plci.pSetLayouts = &g_vr_vk.dsl_rcas_mv;
		plci.pushConstantRangeCount = 1;
		plci.pPushConstantRanges = &pcr;
		vkCreatePipelineLayout(g_dev, &plci, NULL, &g_vr_vk.pl_rcas_mv);
		g_vr_vk.pipe_rcas_mv =
			vr_mk_pipe(VR_UI_VS_GLSL, VR_RCAS_MV_FS_GLSL,
				   g_vr_vk.pl_rcas_mv, eye_fmt, 0x3u);
		if (!g_vr_vk.pipe_rcas_mv)
			fprintf(stderr,
				"[recomp] vr: multiview RCAS pipeline unavailable (using 2-pass RCAS)\n");
	}

	/* Curved UI panel blit pipeline */
	{
		VkDescriptorSetLayoutBinding b[1] = {
			{ 0, VR_DT_SAMPLED_IMG, 1, VK_SHADER_STAGE_FRAGMENT_BIT,
			  NULL }
		};
		VkPushConstantRange pcr = { VK_SHADER_STAGE_FRAGMENT_BIT, 0,
					    32 };
		VkPipelineLayoutCreateInfo plci = {
			VK_STRUCTURE_TYPE_PIPELINE_LAYOUT_CREATE_INFO
		};
		g_vr_vk.dsl_ui = vr_mk_dsl(1, b);
		plci.setLayoutCount = 1;
		plci.pSetLayouts = &g_vr_vk.dsl_ui;
		plci.pushConstantRangeCount = 1;
		plci.pPushConstantRanges = &pcr;
		vkCreatePipelineLayout(g_dev, &plci, NULL, &g_vr_vk.pl_ui);
		g_vr_vk.pipe_ui = vr_mk_pipe(VR_UI_VS_GLSL, VR_UI_BLIT_FS_GLSL,
					     g_vr_vk.pl_ui, ui_fmt, 0u);
	}

	/* Phase 1: hidden-area visibility mask (depth-only, z = 0.0). */
	{
		VkDescriptorSetLayoutBinding b[1] = {
			{ 0, VR_DT_SSBO, 1, VK_SHADER_STAGE_VERTEX_BIT, NULL }
		};
		VkPipelineLayoutCreateInfo plci = {
			VK_STRUCTURE_TYPE_PIPELINE_LAYOUT_CREATE_INFO
		};
		VkShaderModule vm = compile_glsl(VR_VISMASK_VS_GLSL, 0);
		VkShaderModule fm = compile_glsl(VR_VISMASK_FS_GLSL, 1);
		g_vr_vk.dsl_vismask = vr_mk_dsl(1, b);
		plci.setLayoutCount = 1;
		plci.pSetLayouts = &g_vr_vk.dsl_vismask;
		vkCreatePipelineLayout(g_dev, &plci, NULL, &g_vr_vk.pl_vismask);
		if (vm && fm && g_vr_vk.pl_vismask) {
			VkPipelineShaderStageCreateInfo stages[2] = {
				{ VR_ST_SHADER_STAGE },
				{ VR_ST_SHADER_STAGE },
			};
			VkPipelineVertexInputStateCreateInfo vi = {
				VR_ST_VERT_IN
			};
			VkPipelineInputAssemblyStateCreateInfo ia;

			memset(&ia, 0, sizeof(ia));
			ia.sType = VR_ST_IA;
			VkPipelineViewportStateCreateInfo vp = {
				VR_ST_VP_STATE
			};
			VkPipelineRasterizationStateCreateInfo rs = {
				VR_ST_RAST_STATE
			};
			VkPipelineMultisampleStateCreateInfo ms = {
				VR_ST_MS_STATE
			};
			VkPipelineDepthStencilStateCreateInfo ds = {
				VR_ST_DS_STATE
			};
			VkPipelineColorBlendAttachmentState cba = { 0 };
			VkPipelineColorBlendStateCreateInfo cb = {
				VR_ST_CB_STATE
			};
			VkDynamicState dyns[2] = { VK_DYNAMIC_STATE_VIEWPORT,
						   VK_DYNAMIC_STATE_SCISSOR };
			VkPipelineDynamicStateCreateInfo dyn = {
				VR_ST_DYN_STATE
			};
			VkFormat cfmt = VK_FORMAT_B8G8R8A8_UNORM;
			VkPipelineRenderingCreateInfo pri = {
				VK_STRUCTURE_TYPE_PIPELINE_RENDERING_CREATE_INFO
			};
			VkPipelineFragmentShadingRateStateCreateInfoKHR
				fsr_st = { VR_ST_FSR_PIPE };
			VkGraphicsPipelineCreateInfo pci = {
				VK_STRUCTURE_TYPE_GRAPHICS_PIPELINE_CREATE_INFO
			};
			stages[0].stage = VK_SHADER_STAGE_VERTEX_BIT;
			stages[0].module = vm;
			stages[0].pName = "main";
			stages[1].stage = VK_SHADER_STAGE_FRAGMENT_BIT;
			stages[1].module = fm;
			stages[1].pName = "main";
			ia.topology = VR_PRIM_LIST;
			vp.viewportCount = 1;
			vp.scissorCount = 1;
			rs.polygonMode = VK_POLYGON_MODE_FILL;
			rs.cullMode = VK_CULL_MODE_NONE;
			rs.lineWidth = 1.0f;
			ms.rasterizationSamples = VK_SAMPLE_COUNT_1_BIT;
			ds.depthTestEnable = VK_TRUE;
			ds.depthWriteEnable = VK_TRUE;
			ds.depthCompareOp = VK_COMPARE_OP_ALWAYS;
			cba.colorWriteMask = 0;
			cb.attachmentCount = 1;
			cb.pAttachments = &cba;
			dyn.dynamicStateCount = 2;
			dyn.pDynamicStates = dyns;
			pri.colorAttachmentCount = 1;
			pri.pColorAttachmentFormats = &cfmt;
			pri.depthAttachmentFormat = g_vr_vk.eye_ds[0]->vf;
			if (pri.depthAttachmentFormat ==
				    VK_FORMAT_D24_UNORM_S8_UINT ||
			    pri.depthAttachmentFormat ==
				    VK_FORMAT_D32_SFLOAT_S8_UINT)
				pri.stencilAttachmentFormat =
					pri.depthAttachmentFormat;
			pci.pNext = &pri;
			if (g_has_fsr) {
				pci.flags |= VR_PIPE_FSR_BIT;
				fsr_st.fragmentSize.width = 1;
				fsr_st.fragmentSize.height = 1;
				fsr_st.combinerOps[0] = VR_FSR_OP_KEEP;
				fsr_st.combinerOps[1] = VR_FSR_OP_REPLACE;
				fsr_st.pNext = pci.pNext;
				pci.pNext = &fsr_st;
			}
			pci.stageCount = 2;
			pci.pStages = stages;
			pci.pVertexInputState = &vi;
			pci.pInputAssemblyState = &ia;
			pci.pViewportState = &vp;
			pci.pRasterizationState = &rs;
			pci.pMultisampleState = &ms;
			pci.pDepthStencilState = &ds;
			pci.pColorBlendState = &cb;
			pci.pDynamicState = &dyn;
			pci.layout = g_vr_vk.pl_vismask;
			if (vkCreateGraphicsPipelines(
				    g_dev, VK_NULL_HANDLE, 1, &pci, NULL,
				    &g_vr_vk.pipe_vismask) != VK_SUCCESS) {
				g_vr_vk.pipe_vismask = VK_NULL_HANDLE;
				fprintf(stderr,
					"[recomp] vr: vismask pipeline create failed\n");
			}
		}
		if (vm)
			vkDestroyShaderModule(g_dev, vm, NULL);
		if (fm)
			vkDestroyShaderModule(g_dev, fm, NULL);
	}

	/* Phase 2: Per-eye Variable Rate Shading attachments (R8_UINT) */
	if (g_has_fsr && g_fsr_tx > 0 && g_fsr_ty > 0) {
		uint32_t vw = (g_vr_vk.eye_w + g_fsr_tx - 1u) / g_fsr_tx;
		uint32_t vh = (g_vr_vk.eye_h + g_fsr_ty - 1u) / g_fsr_ty;
		int vrs_ok = 1;
		g_vr_vk.vrs_w = vw;
		g_vr_vk.vrs_h = vh;
		g_vr_vk.vrs_cpu = (uint8_t *)malloc((size_t)vw * (size_t)vh);
		if (!g_vr_vk.vrs_cpu)
			vrs_ok = 0;
		for (int e = 0; e < 2 && vrs_ok; ++e) {
			VkImageCreateInfo ici = {
				VK_STRUCTURE_TYPE_IMAGE_CREATE_INFO
			};
			VmaAllocationCreateInfo aci = { 0 };
			VkImageViewCreateInfo vci = { VR_ST_IMG_VIEW };
			ici.imageType = VK_IMAGE_TYPE_2D;
			ici.format = VK_FORMAT_R8_UINT;
			ici.extent.width = vw;
			ici.extent.height = vh;
			ici.extent.depth = 1;
			ici.mipLevels = 1;
			ici.arrayLayers = 1;
			ici.samples = VK_SAMPLE_COUNT_1_BIT;
			ici.tiling = VK_IMAGE_TILING_OPTIMAL;
			ici.usage = VR_IMG_USAGE_FSR |
				    VK_IMAGE_USAGE_TRANSFER_DST_BIT;
			aci.usage = VMA_MEMORY_USAGE_GPU_ONLY;
			if (vmaCreateImage(
				    g_vma, &ici, &aci, &g_vr_vk.vrs_img[e],
				    &g_vr_vk.vrs_mem[e], NULL) != VK_SUCCESS) {
				vrs_ok = 0;
				break;
			}
			vci.image = g_vr_vk.vrs_img[e];
			vci.viewType = VK_IMAGE_VIEW_TYPE_2D;
			vci.format = VK_FORMAT_R8_UINT;
			vci.subresourceRange.aspectMask =
				VK_IMAGE_ASPECT_COLOR_BIT;
			vci.subresourceRange.levelCount = 1;
			vci.subresourceRange.layerCount = 1;
			if (vkCreateImageView(g_dev, &vci, NULL,
					      &g_vr_vk.vrs_view[e]) !=
			    VK_SUCCESS) {
				vrs_ok = 0;
				break;
			}
			g_vr_vk.vrs_layout[e] = VK_IMAGE_LAYOUT_UNDEFINED;
		}
		if (vrs_ok) {
			fprintf(stderr,
				"[recomp] vr: VRS shading-rate maps ready (%ux%u tiles, %ux%u px/tile)\n",
				vw, vh, g_fsr_tx, g_fsr_ty);
		} else {
			g_has_fsr = 0;
			st->has_vrs = 0;
			fprintf(stderr,
				"[recomp] vr: VRS image alloc failed, disabling VRS\n");
		}
	}

	if (!g_vr_vk.pipe_stereo || !g_vr_vk.pipe_taa ||
	    !g_vr_vk.pipe_taa_direct || !g_vr_vk.pipe_rcas ||
	    !g_vr_vk.pipe_ui) {
		fprintf(stderr,
			"[recomp] vr: failed to compile VR pipelines (stereo=%d taa=%d taa_dir=%d rcas=%d ui=%d)\n",
			!!g_vr_vk.pipe_stereo, !!g_vr_vk.pipe_taa,
			!!g_vr_vk.pipe_taa_direct, !!g_vr_vk.pipe_rcas,
			!!g_vr_vk.pipe_ui);
		g_vr_vk.failed = 1;
		return 0;
	}

	g_vr_vk.last_pace_taa = st->cfg.vr_taa;
	g_vr_vk.last_pace_shd_m = st->cfg.vr_shadow_mode;
	g_vr_vk.inited = 1;
	vr_vk_sync_shadows(st);
	fprintf(stderr,
		"[recomp] vr: TRUE 3D stereo Turnip VR pipeline ready (eye=%ux%u, ui=%ux%u, depth=%s, UBWC on, single-layer per-eye TAA+RCAS / MRT)\n",
		g_vr_vk.eye_w, g_vr_vk.eye_h, g_vr_vk.ui_w, g_vr_vk.ui_h,
		g_vr_vk.eye_ds[0]->vf == VK_FORMAT_D24_UNORM_S8_UINT ? "D24S8" :
								       "D32S8");
	return 1;
}

static int vr_vk_begin_frame_if_needed(void)
{
	struct xi_vr_runtime_state *st = xi_vr_state();

	if (!st->active || !vr_vk_init())
		return 0;
	if (g_vr_vk.xr_begun_serial == g_serial)
		return g_vr_vk.xr_frame_active;
	vr_vk_sync_shadows(st);
	g_vr_vk.xr_begun_serial = g_serial;
	g_vr_vk.xr_begin_ns = gfx_now_ns();
	g_vr_vk.frame_3d_draws = 0;
	g_vr_vk.frame_e1_flushes = 0;
	g_vr_vk.frame_e1f_buf = 0;
	g_vr_vk.frame_e1f_wld = 0;
	g_vr_vk.frame_e1f_pre = 0;
	g_vr_vk.frame_ov_draws = 0;
	g_vr_vk.frame_world_calls = 0;
	g_vr_vk.frame_world_total = 0;
	g_vr_vk.frame_world_culled = 0;
	g_vr_vk.frame_pass_eye = 0;
	g_vr_vk.frame_pass_ov = 0;
	g_vr_vk.frame_pass_small = 0;
	g_vr_vk.frame_pass_other = 0;
	g_vr_vk.frame_ov_pct = 0.0f;
	g_vr_vk.frame_passes_start = GFX_TRACE_LOAD32(&gfx_trace.passes);
	g_vr_vk.xr_frame_active = xi_vr_xr_begin_frame();
	g_vr_vk.xr_after_begin_ns = gfx_now_ns();
	if (g_vr_vk.xr_frame_active) {
		g_vr_vk.depth_sc_active = 0;
		g_vr_vk.eye_ds[0] = g_vr_vk.eye_ds_internal[0];
		g_vr_vk.eye_ds[1] = g_vr_vk.eye_ds_internal[1];
		if (st->has_depth_submit && st->cfg.vr_depth_submit &&
		    !st->fake) {
			uint32_t di0 = 0, di1 = 0;
			VkImage img0 =
				(VkImage)xi_vr_xr_acquire_depth_image(0, &di0);
			VkImage img1 =
				img0 ? (VkImage)xi_vr_xr_acquire_depth_image(
					       1, &di1) :
				       VK_NULL_HANDLE;
			VrScDepthViews *dv0 =
				img0 ? vr_get_sc_depth_views(
					       0, img0,
					       g_vr_vk.eye_depth_sc_tex[0].vf,
					       g_vr_vk.eye_depth_sc_tex[0]
						       .has_stencil) :
				       NULL;
			VrScDepthViews *dv1 =
				img1 ? vr_get_sc_depth_views(
					       1, img1,
					       g_vr_vk.eye_depth_sc_tex[1].vf,
					       g_vr_vk.eye_depth_sc_tex[1]
						       .has_stencil) :
				       NULL;
			if (dv0 && dv1) {
				VkImage imgs[2] = { img0, img1 };
				VrScDepthViews *dvs[2] = { dv0, dv1 };
				for (int e = 0; e < 2; ++e) {
					g_vr_vk.eye_depth_sc_tex[e].img =
						imgs[e];
					g_vr_vk.eye_depth_sc_tex[e].view =
						dvs[e]->sample_view;
					g_vr_vk.depth_sc_rtv_slot[e] =
						dvs[e]->attach_view;
					GfxTex *dt =
						&g_vr_vk.eye_depth_sc_tex[e];

					dt->layout = VK_IMAGE_LAYOUT_UNDEFINED;
					dt->last_stage =
						VK_PIPELINE_STAGE_2_NONE;
					dt->last_access = 0;
					g_vr_vk.eye_ds[e] = dt;
				}
				g_vr_vk.depth_sc_active = 1;
			} else {
				xi_vr_xr_release_depth_images();
			}
		}
		if (st->cfg.vr_taa == 1) {
			static const float k_halton8[8][2] = {
				{ 0.000000f, -0.166667f },
				{ -0.250000f, 0.166667f },
				{ 0.250000f, -0.388889f },
				{ -0.375000f, -0.055556f },
				{ 0.125000f, 0.277778f },
				{ -0.125000f, -0.277778f },
				{ 0.375000f, 0.055556f },
				{ -0.437500f, 0.388889f },
			};
			uint32_t ph = g_vr_vk.jitter_idx++ & 7u;
			g_vr_vk.cur_jit_x = (k_halton8[ph][0] * 0.65f) /
					    (float)g_vr_vk.eye_w;
			g_vr_vk.cur_jit_y = (k_halton8[ph][1] * 0.65f) /
					    (float)g_vr_vk.eye_h;
		} else {
			g_vr_vk.cur_jit_x = 0.0f;
			g_vr_vk.cur_jit_y = 0.0f;
		}
		if (st->cfg.follow && st->head_pose_valid) {
			memcpy(g_vr_vk.frame_ref_to_room, st->ref_to_room, 64);
			g_vr_vk.has_frame_ref_to_room = 1;
		} else {
			g_vr_vk.has_frame_ref_to_room = 0;
		}
		vr_build_eye_matrices(st, g_vr_vk.cur_jit_x, g_vr_vk.cur_jit_y,
				      g_vr_vk.has_frame_ref_to_room ?
					      g_vr_vk.frame_ref_to_room :
					      NULL);
	} else {
		g_vr_vk.hist_valid = 0;
		g_vr_vk.has_prev_vp = 0;
	}
	return g_vr_vk.xr_frame_active;
}

static uint32_t vr_arena_alloc(uint8_t **arena, uint32_t *used, uint32_t *cap,
			       const void *src, uint32_t n)
{
	uint32_t off = (*used + 15u) & ~15u;
	uint32_t need = off + n;

	if (need > *cap) {
		uint32_t nc = *cap ? *cap * 2u : 65536u;
		uint8_t *nb;
		while (nc < need)
			nc *= 2u;
		nb = (uint8_t *)realloc(*arena, nc);
		if (!nb)
			return UINT32_MAX;
		*arena = nb;
		*cap = nc;
	}
	memcpy(*arena + off, src, n);
	*used = need;
	return off;
}

static void vr_vk_apply_eye_clear(int e)
{
	if (!g_vr_vk.eye_need_clear[e])
		return;
	g_vr_vk.eye_need_clear[e] = 0;
	end_pass();
	g_clear_color[0] = g_vr_vk.clear_color[0];
	g_clear_color[1] = g_vr_vk.clear_color[1];
	g_clear_color[2] = g_vr_vk.clear_color[2];
	g_clear_color[3] = 1.0f;
	g_clear_z = g_vr_vk.clear_z;
	g_clear_stencil = 0u;
	g_pending_clear = 3u | (g_vr_vk.eye_ds[e]->has_stencil ? 4u : 0u);
}

static int vr_vk_effective_foveation(const struct xi_vr_runtime_state *st)
{
	if (!g_has_fsr || !st || st->cfg.vr_foveation <= 0)
		return 0;
	if (st->cfg.vr_foveation == 4) {
		int eff = g_vr_vk.vrs_auto_eff;
		if (eff < 1)
			eff = 1;
		if (eff > 3)
			eff = 3;
		return eff;
	}
	return st->cfg.vr_foveation > 3 ? 3 : st->cfg.vr_foveation;
}

static VkImageView vr_vk_vrs_view_for_rt(const GfxTex *rt, uint32_t *out_tx,
					 uint32_t *out_ty)
{
	const struct xi_vr_runtime_state *st = xi_vr_state();
	int e = -1;

	if (!vr_vk_effective_foveation(st) || !st->active || !g_vr_vk.vrs_ready)
		return VK_NULL_HANDLE;
	if (rt == g_vr_vk.eye_rt[0])
		e = 0;
	else if (rt == g_vr_vk.eye_rt[1])
		e = 1;
	else
		return VK_NULL_HANDLE;
	if (out_tx)
		*out_tx = g_fsr_tx;
	if (out_ty)
		*out_ty = g_fsr_ty;
	return g_vr_vk.vrs_view[e];
}

static void vr_vk_vrs_update_if_needed(void)
{
	struct xi_vr_runtime_state *st = xi_vr_state();
	int mode;
	float cx[2], cy[2];
	int need = 0;
	VkCommandBuffer cb;

	if (st->cfg.vr_foveation == 4 && g_has_fsr && st->vr_gpu_ms > 0.5f) {
		float target =
			(st->xr_period_ms > 1.0f && st->xr_period_ms < 20.0f) ?
				st->xr_period_ms :
				11.11f;
		if (st->vr_gpu_ms > target * 0.86f) {
			g_vr_vk.vrs_auto_dn_frames = 0;
			if (++g_vr_vk.vrs_auto_up_frames >= 15u &&
			    g_vr_vk.vrs_auto_eff < 3) {
				g_vr_vk.vrs_auto_eff++;
				g_vr_vk.vrs_auto_up_frames = 0;
			}
		} else if (st->vr_gpu_ms < target * 0.72f) {
			g_vr_vk.vrs_auto_up_frames = 0;
			if (++g_vr_vk.vrs_auto_dn_frames >= 120u &&
			    g_vr_vk.vrs_auto_eff > 1) {
				g_vr_vk.vrs_auto_eff--;
				g_vr_vk.vrs_auto_dn_frames = 0;
			}
		} else {
			g_vr_vk.vrs_auto_up_frames = 0;
			g_vr_vk.vrs_auto_dn_frames = 0;
		}
	}
	mode = vr_vk_effective_foveation(st);
	st->vr_foveation_eff = mode;
	if (!g_has_fsr || mode <= 0 || !g_vr_vk.vrs_cpu ||
	    !g_vr_vk.vrs_img[0] || !g_vr_vk.vrs_img[1])
		return;
	for (int e = 0; e < 2; ++e) {
		if (st->cfg.vr_eye_track && st->gaze_valid) {
			cx[e] = st->gaze_uv[e][0];
			cy[e] = st->gaze_uv[e][1];
		} else {
			float tl = tanf(st->eye[e].fov[0]);
			float tr = tanf(st->eye[e].fov[1]);
			float tu = tanf(st->eye[e].fov[2]);
			float td = tanf(st->eye[e].fov[3]);
			float fw = tr - tl;
			float fh = tu - td;
			cx[e] = fabsf(fw) > 1e-4f ? (-tl / fw) : 0.5f;
			cy[e] = fabsf(fh) > 1e-4f ? (tu / fh) : 0.5f;
			if (cx[e] < 0.25f)
				cx[e] = 0.25f;
			if (cx[e] > 0.75f)
				cx[e] = 0.75f;
			if (cy[e] < 0.25f)
				cy[e] = 0.25f;
			if (cy[e] > 0.75f)
				cy[e] = 0.75f;
		}
		if (!g_vr_vk.vrs_ready || g_vr_vk.vrs_last_mode != mode ||
		    fabsf(cx[e] - g_vr_vk.vrs_last_cx[e]) >= 0.015f ||
		    fabsf(cy[e] - g_vr_vk.vrs_last_cy[e]) >= 0.015f)
			need = 1;
	}
	if (!need)
		return;

	end_pass();
	cb = cmd();
	{
		uint32_t vw = g_vr_vk.vrs_w;
		uint32_t vh = g_vr_vk.vrs_h;
		size_t nbytes = (size_t)vw * (size_t)vh;
		float r1 = (mode == 1) ? 0.36f : (mode == 2) ? 0.28f : 0.22f;
		float r2 = (mode == 1) ? 0.52f : (mode == 2) ? 0.42f : 0.34f;
		float r3 = (mode == 1) ? 2.00f : (mode == 2) ? 0.58f : 0.48f;

		for (int e = 0; e < 2; ++e) {
			VkBuffer buf = VK_NULL_HANDLE;
			VkDeviceSize off = 0;
			void *dst = ring(nbytes, 16, &buf, &off);
			VkImageMemoryBarrier2 b = {
				VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER_2
			};
			VkDependencyInfo di = {
				VK_STRUCTURE_TYPE_DEPENDENCY_INFO
			};
			VkBufferImageCopy bic;

			if (!dst)
				return;
			for (uint32_t ty = 0; ty < vh; ++ty) {
				float v = ((float)ty + 0.5f) / (float)vh;
				float dv = v - cy[e];
				for (uint32_t tx = 0; tx < vw; ++tx) {
					float u =
						((float)tx + 0.5f) / (float)vw;
					float du = u - cx[e];
					float r = sqrtf(du * du + dv * dv);
					uint8_t rate;
					if (r < r1)
						rate = 0x00u; /* 1x1 */
					else if (r < r2) {
						int horiz = fabsf(du) >
							    fabsf(dv);

						rate = horiz ? 0x04u : 0x01u;
					} else if (r < r3)
						rate = 0x05u; /* 2x2 */
					else
						rate = 0x0Au; /* 4x4 */
					g_vr_vk.vrs_cpu[ty * vw + tx] = rate;
				}
			}
			memcpy(dst, g_vr_vk.vrs_cpu, nbytes);

			b.srcStageMask = VR_STAGE_FSR_ATT;
			b.srcAccessMask = VR_ACC_FSR_READ;
			b.dstStageMask = VK_PIPELINE_STAGE_2_TRANSFER_BIT;
			b.dstAccessMask = VK_ACCESS_2_TRANSFER_WRITE_BIT;
			b.oldLayout = g_vr_vk.vrs_layout[e];
			b.newLayout = VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL;
			b.srcQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
			b.dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
			b.image = g_vr_vk.vrs_img[e];
			b.subresourceRange.aspectMask =
				VK_IMAGE_ASPECT_COLOR_BIT;
			b.subresourceRange.levelCount = 1;
			b.subresourceRange.layerCount = 1;
			di.imageMemoryBarrierCount = 1;
			di.pImageMemoryBarriers = &b;
			vkCmdPipelineBarrier2(cb, &di);

			memset(&bic, 0, sizeof bic);
			bic.bufferOffset = off;
			bic.imageSubresource.aspectMask =
				VK_IMAGE_ASPECT_COLOR_BIT;
			bic.imageSubresource.layerCount = 1;
			bic.imageExtent.width = vw;
			bic.imageExtent.height = vh;
			bic.imageExtent.depth = 1;
			vkCmdCopyBufferToImage(
				cb, buf, g_vr_vk.vrs_img[e],
				VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, 1, &bic);

			b.srcStageMask = VK_PIPELINE_STAGE_2_TRANSFER_BIT;
			b.srcAccessMask = VK_ACCESS_2_TRANSFER_WRITE_BIT;
			b.dstStageMask = VR_STAGE_FSR_ATT;
			b.dstAccessMask = VR_ACC_FSR_READ;
			b.oldLayout = VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL;
			b.newLayout = VR_IMG_FSR_OPT;
			vkCmdPipelineBarrier2(cb, &di);

			g_vr_vk.vrs_layout[e] = VR_IMG_FSR_OPT;
			g_vr_vk.vrs_last_cx[e] = cx[e];
			g_vr_vk.vrs_last_cy[e] = cy[e];
		}
		g_vr_vk.vrs_last_mode = mode;
		g_vr_vk.vrs_ready = 1;
	}
}

static void vr_vk_draw_vismask_if_needed(VkCommandBuffer cb, const GfxTex *rt,
					 int cleared_depth)
{
	const struct xi_vr_runtime_state *st = xi_vr_state();
	int e = -1;
	uint32_t nv, ni;
	VkBuffer vbuf = VK_NULL_HANDLE, ibuf = VK_NULL_HANDLE;
	VkDeviceSize voff = 0, ioff = 0;
	void *vm, *im;
	VkViewport vp;
	VkRect2D sc;
	VkDescriptorBufferInfo bi;
	VkWriteDescriptorSet w = { VR_ST_WRITE_DS };

	if (!cleared_depth || !st->active || !st->cfg.vr_vismask ||
	    !st->has_vis_mask || !g_vr_vk.pipe_vismask)
		return;
	if (rt == g_vr_vk.eye_rt[0])
		e = 0;
	else if (rt == g_vr_vk.eye_rt[1])
		e = 1;
	else
		return;
	nv = st->vis_mask[e].nverts;
	ni = st->vis_mask[e].nindices;
	if (!nv || !ni || nv > 512 || ni > 1536)
		return;

	if (g_vr_vk.vm_gen != st->vis_mask_gen ||
	    memcmp(g_vr_vk.vm_fov[e], st->eye[e].fov, 16) != 0) {
		float tl = tanf(st->eye[e].fov[0]);
		float tr = tanf(st->eye[e].fov[1]);
		float tu = tanf(st->eye[e].fov[2]);
		float td = tanf(st->eye[e].fov[3]);
		float fw = tr - tl;
		float fh = tu - td;
		if (fabsf(fw) < 1e-4f || fabsf(fh) < 1e-4f)
			return;
		for (uint32_t i = 0; i < nv; ++i) {
			float tx = st->vis_mask[e].verts[i * 2 + 0];
			float ty = st->vis_mask[e].verts[i * 2 + 1];
			g_vr_vk.vm_ndc[e][i * 2 + 0] =
				(2.0f * tx - (tr + tl)) / fw;
			g_vr_vk.vm_ndc[e][i * 2 + 1] =
				(2.0f * ty - (tu + td)) / fh;
		}
		memcpy(g_vr_vk.vm_fov[e], st->eye[e].fov, 16);
		if (e == 1)
			g_vr_vk.vm_gen = st->vis_mask_gen;
	}

	vm = ring((size_t)nv * 8u, 16, &vbuf, &voff);
	im = ring((size_t)ni * 4u, 16, &ibuf, &ioff);
	if (!vm || !im)
		return;
	memcpy(vm, g_vr_vk.vm_ndc[e], (size_t)nv * 8u);
	memcpy(im, st->vis_mask[e].indices, (size_t)ni * 4u);

	vp.x = 0.0f;
	vp.y = (float)g_vr_vk.eye_h;
	vp.width = (float)g_vr_vk.eye_w;
	vp.height = -(float)g_vr_vk.eye_h;
	vp.minDepth = 0.0f;
	vp.maxDepth = 1.0f;
	sc.offset.x = 0;
	sc.offset.y = 0;
	sc.extent.width = g_vr_vk.eye_w;
	sc.extent.height = g_vr_vk.eye_h;

	vkCmdBindPipeline(cb, VK_PIPELINE_BIND_POINT_GRAPHICS,
			  g_vr_vk.pipe_vismask);
	vkCmdSetViewport(cb, 0, 1, &vp);
	vkCmdSetScissor(cb, 0, 1, &sc);
	bi.buffer = vbuf;
	bi.offset = voff;
	bi.range = (VkDeviceSize)nv * 8u;
	w.dstBinding = 0;
	w.descriptorCount = 1;
	w.descriptorType = VR_DT_SSBO;
	w.pBufferInfo = &bi;
	p_push(cb, VK_PIPELINE_BIND_POINT_GRAPHICS, g_vr_vk.pl_vismask, 0, 1,
	       &w);
	vkCmdBindIndexBuffer(cb, ibuf, ioff, VK_INDEX_TYPE_UINT32);
	vkCmdDrawIndexed(cb, ni, 1, 0, 0, 0);
}

static void vr_vk_ensure_eyes_cleared(void)
{
	if (g_vr_vk.eyes_cleared_serial == g_serial)
		return;
	g_vr_vk.eyes_cleared_serial = g_serial;
	g_vr_vk.eye_need_clear[0] = 1;
	g_vr_vk.eye_need_clear[1] = 1;
	vr_vk_vrs_update_if_needed();
}

static void vr_vk_ts_begin_if_needed(void)
{
	VkQueryPool qp;
	VkCommandBuffer cb;
	struct xi_vr_runtime_state *st = xi_vr_state();

	if (g_vr_vk.vr_ts_started_serial == g_serial)
		return;
	if (!g_vr_vk.xr_frame_active || g_ts_mask == 0 || g_ts_period <= 0.0)
		return;
	end_pass();
	cb = cmd();
	qp = g_vr_vk.vr_ts_pool[g_frame];
	if (!qp)
		return;
	if (g_vr_vk.vr_ts_written[g_frame]) {
		uint64_t ts[7] = { 0, 0, 0, 0, 0, 0, 0 };
		VkResult qr = vkGetQueryPoolResults(g_dev, qp, 0, 7, sizeof ts,
						    ts, sizeof(uint64_t),
						    VK_QUERY_RESULT_64_BIT);
		g_vr_vk.vr_ts_written[g_frame] = 0;
		if (qr == VK_SUCCESS) {
			double wld_ms = (double)((ts[1] - ts[0]) & g_ts_mask) *
					g_ts_period * 1e-6;
			double shd_ms = (double)((ts[2] - ts[1]) & g_ts_mask) *
					g_ts_period * 1e-6;
			double ch_ms = (double)((ts[3] - ts[2]) & g_ts_mask) *
				       g_ts_period * 1e-6;
			double ov_ms = (double)((ts[4] - ts[3]) & g_ts_mask) *
				       g_ts_period * 1e-6;
			double sc_ms = (double)((ts[4] - ts[0]) & g_ts_mask) *
				       g_ts_period * 1e-6;
			double ta_ms = (double)((ts[5] - ts[4]) & g_ts_mask) *
				       g_ts_period * 1e-6;
			double rc_ms = (double)((ts[6] - ts[5]) & g_ts_mask) *
				       g_ts_period * 1e-6;
			double tot_ms = (double)((ts[6] - ts[0]) & g_ts_mask) *
					g_ts_period * 1e-6;
			if (tot_ms > 0.05 && tot_ms < 250.0 && wld_ms >= 0.0 &&
			    shd_ms >= 0.0 && ch_ms >= 0.0 && ov_ms >= 0.0 &&
			    ta_ms >= 0.0 && rc_ms >= 0.0) {
				if (g_vr_vk.ema_gpu_ms <= 0.0) {
					g_vr_vk.ema_gpu_ms = tot_ms;
					g_vr_vk.ema_gpu_scene_ms = sc_ms;
					g_vr_vk.ema_gpu_wld_ms = wld_ms;
					g_vr_vk.ema_gpu_shd_ms = shd_ms;
					g_vr_vk.ema_gpu_ch_ms = ch_ms;
					g_vr_vk.ema_gpu_ov_ms = ov_ms;
					g_vr_vk.ema_gpu_taa_ms = ta_ms;
					g_vr_vk.ema_gpu_rcas_ms = rc_ms;
				} else {
					g_vr_vk.ema_gpu_ms =
						g_vr_vk.ema_gpu_ms * 0.90 +
						tot_ms * 0.10;
					g_vr_vk.ema_gpu_scene_ms =
						g_vr_vk.ema_gpu_scene_ms *
							0.90 +
						sc_ms * 0.10;
					g_vr_vk.ema_gpu_wld_ms =
						g_vr_vk.ema_gpu_wld_ms * 0.90 +
						wld_ms * 0.10;
					g_vr_vk.ema_gpu_shd_ms =
						g_vr_vk.ema_gpu_shd_ms * 0.90 +
						shd_ms * 0.10;
					g_vr_vk.ema_gpu_ch_ms =
						g_vr_vk.ema_gpu_ch_ms * 0.90 +
						ch_ms * 0.10;
					g_vr_vk.ema_gpu_ov_ms =
						g_vr_vk.ema_gpu_ov_ms * 0.90 +
						ov_ms * 0.10;
					g_vr_vk.ema_gpu_taa_ms =
						g_vr_vk.ema_gpu_taa_ms * 0.90 +
						ta_ms * 0.10;
					g_vr_vk.ema_gpu_rcas_ms =
						g_vr_vk.ema_gpu_rcas_ms * 0.90 +
						rc_ms * 0.10;
				}
				st->vr_gpu_ms = (float)g_vr_vk.ema_gpu_ms;
				st->vr_gpu_scene_ms =
					(float)g_vr_vk.ema_gpu_scene_ms;
				st->vr_gpu_taa_ms =
					(float)g_vr_vk.ema_gpu_taa_ms;
				st->vr_gpu_rcas_ms =
					(float)g_vr_vk.ema_gpu_rcas_ms;
				st->vr_gpu_post_ms =
					(float)(g_vr_vk.ema_gpu_taa_ms +
						g_vr_vk.ema_gpu_rcas_ms);
			}
		}
	}
	vkCmdResetQueryPool(cb, qp, 0, 7);
	vkCmdWriteTimestamp(cb, VK_PIPELINE_STAGE_TOP_OF_PIPE_BIT, qp, 0);
	g_vr_vk.vr_ts_started_serial = g_serial;
	g_vr_vk.vr_ts_pre_shd_serial = 0;
}

static void vr_vk_pretransition_e1_ops(void)
{
	end_pass();
	if (g_shd.on) {
		tex_sample(g_shd.zmap);
		tex_sample(g_shd.cmap);
		tex_sample(g_shd.cmt);
	}
	if (g_gi.on) {
		tex_sample(g_gi.irr);
		tex_sample(g_gi.dis);
	}
	if (g_fxs.scene_ao > 0.0f && g_sao.made && g_sao.made + 2 >= g_serial &&
	    g_sao.hist[g_sao.cur])
		tex_sample(g_sao.hist[g_sao.cur]);
	if (g_fxs.scene_lamps > 0.0f && g_lamps.n && g_lamps.set == g_serial) {
		tex_sample(g_lamps.lsm);
		tex_sample(g_lamps.zlsm);
		tex_sample(g_lamps.dummy);
	}
	for (uint32_t i = 0; i < g_vr_vk.e1_count; ++i) {
		uint8_t kind = g_vr_vk.e1_ops[i].kind;
		if (kind == 0) {
			for (int s = 0; s < 8; ++s) {
				GfxTex *t =
					g_vr_vk.e1_ops[i].u.d3d.draw[0].tex[s];
				if (t)
					tex_sample_fast(t);
			}
		} else if (kind == 1) {
			const GfxCharFrame *cf = &g_vr_vk.e1_ops[i].u.ch.cf;
			uint32_t io = g_vr_vk.e1_ops[i].u.ch.item_off;
			if (io != UINT32_MAX) {
				const GfxCharItem *items =
					(const GfxCharItem *)(g_vr_vk.e1_arena +
							      io);
				GfxTex *prev = NULL, *prev_e = NULL;
				for (uint32_t k = 0; k < cf->nitem; ++k) {
					GfxTex *t = items[k].tex;
					GfxTex *et = items[k].env ?
							     items[k].env_tex :
							     NULL;
					if (t && t != prev) {
						prev = t;
						if (t->type == GFX_TEX_2D) {
							tex_sample_fast(t);
							pbr_prepare_tex(t);
						}
					}
					if (et && et != prev_e) {
						prev_e = et;
						if (et->type == GFX_TEX_2D ||
						    et->type == GFX_TEX_CUBE)
							tex_sample_fast(et);
					}
				}
			}
		} else if (kind == 2) {
			const GfxWorldFrame *wf = &g_vr_vk.e1_ops[i].u.wld.wf;
			uint32_t io = g_vr_vk.e1_ops[i].u.wld.item_off;
			if (io != UINT32_MAX) {
				const uint8_t *base = g_vr_vk.e1_arena + io;
				const GfxWorldItem *items =
					(const GfxWorldItem *)base;
				GfxTex *prev = NULL;
				for (uint32_t k = 0; k < wf->nitem; ++k) {
					GfxTex *t = items[k].tex;
					if (t && t != prev) {
						prev = t;
						if (t->type == GFX_TEX_2D) {
							tex_sample_fast(t);
							pbr_prepare_tex(t);
						}
					}
				}
			}
		}
	}
}

static void vr_vk_flush_3d_batch(void)
{
	GfxTex *srt, *sds;
	uint32_t sface, slevel;

	if (!g_vr_vk.e1_count)
		return;
	srt = g_rt;
	sds = g_ds;
	sface = g_rt_face;
	slevel = g_rt_level;
	g_vr_vk.frame_e1_flushes++;
	vr_vk_pretransition_e1_ops();
	for (int e = 0; e < 2; ++e) {
		gfx_set_targets(g_vr_vk.eye_rt[e], 0, 0, g_vr_vk.eye_ds[e]);
		vr_vk_apply_eye_clear(e);
		for (uint32_t i = 0; i < g_vr_vk.e1_count; ++i) {
			if (g_vr_vk.e1_ops[i].kind == 0) {
				GfxDraw de = g_vr_vk.e1_ops[i].u.d3d.draw[e];
				for (int s = 0; s < GFX_NSTREAMS; ++s) {
					uint32_t off =
						g_vr_vk.e1_ops[i].u.d3d.doff[s];
					if (off != UINT32_MAX)
						de.data[s] =
							g_vr_vk.e1_arena + off;
				}
				if (g_vr_vk.e1_ops[i].u.d3d.ioff != UINT32_MAX)
					de.indices =
						g_vr_vk.e1_arena +
						g_vr_vk.e1_ops[i].u.d3d.ioff;
				draw_encode(&de);
			} else if (g_vr_vk.e1_ops[i].kind == 1) {
				GfxCharFrame cfe = g_vr_vk.e1_ops[i].u.ch.cf;
				uint32_t po = g_vr_vk.e1_ops[i].u.ch.pal_off;
				uint32_t so =
					g_vr_vk.e1_ops[i].u.ch.state_off[e];
				uint32_t io = g_vr_vk.e1_ops[i].u.ch.item_off;
				uint32_t eo = g_vr_vk.e1_ops[i].u.ch.env_off[e];
				const uint8_t *pb = g_vr_vk.e1_arena + po;

				cfe.palette = (po != UINT32_MAX) ?
						      (const float *)pb :
						      NULL;
				cfe.state =
					(so != UINT32_MAX) ?
						(const GfxCharState
							 *)(g_vr_vk.e1_arena +
							    so) :
						NULL;
				cfe.item =
					(io != UINT32_MAX) ?
						(const GfxCharItem
							 *)(g_vr_vk.e1_arena +
							    io) :
						NULL;
				cfe.env = (eo != UINT32_MAX) ?
						  (const GfxCharEnv
							   *)(g_vr_vk.e1_arena +
							      eo) :
						  NULL;
				chars_draw(&cfe);
			} else if (g_vr_vk.e1_ops[i].kind == 2) {
				GfxWorldFrame fe = g_vr_vk.e1_ops[i].u.wld.wf;
				uint32_t ino = g_vr_vk.e1_ops[i].u.wld.inst_off;
				uint32_t ito = g_vr_vk.e1_ops[i].u.wld.item_off;
				uint32_t lo = g_vr_vk.e1_ops[i].u.wld.light_off;
				memcpy(fe.view, g_vr_vk.e1_ops[i].u.wld.view[e],
				       64);
				memcpy(fe.proj, g_vr_vk.e1_ops[i].u.wld.proj[e],
				       64);
				memcpy(fe.view_proj,
				       g_vr_vk.e1_ops[i].u.wld.view_proj[e],
				       64);
				fe.inst = (ino != UINT32_MAX) ?
						  (const GfxWorldInst
							   *)(g_vr_vk.e1_arena +
							      ino) :
						  NULL;
				fe.item = (ito != UINT32_MAX) ?
						  (const GfxWorldItem
							   *)(g_vr_vk.e1_arena +
							      ito) :
						  NULL;
				fe.light =
					(lo != UINT32_MAX) ?
						(const GfxWorldLight
							 *)(g_vr_vk.e1_arena +
							    lo) :
						NULL;
				world_draw(&fe);
			}
		}
	}
	g_vr_vk.e1_count = 0;
	g_vr_vk.e1_arena_used = 0;
	gfx_set_targets(srt, sface, slevel, sds);
}

static int vr_vk_e1_reserve(void)
{
	if (g_vr_vk.e1_count < g_vr_vk.e1_cap)
		return 1;
	uint32_t nc = g_vr_vk.e1_cap ? g_vr_vk.e1_cap * 2u : 128u;
	void *no =
		realloc(g_vr_vk.e1_ops, (size_t)nc * sizeof(*g_vr_vk.e1_ops));
	if (!no)
		return 0;
	g_vr_vk.e1_ops = no;
	g_vr_vk.e1_cap = nc;
	return 1;
}

static void vr_vk_buf_flush(const GfxBuf *b)
{
	if (g_vr_vk.e1_count > 0 && b && b->vr_e1_serial == g_serial) {
		g_vr_vk.frame_e1f_buf++;
		vr_vk_flush_3d_batch();
	}
}

static void vr_vk_gpu_wait_add(uint64_t ns)
{
	g_vr_vk.frame_gpu_wait_ns += ns;
}

static int vr_vk_is_ui_or_ov_rt(const GfxTex *rt)
{
	return rt && (rt == g_vr_vk.ui_rt || rt == g_vr_vk.scene_rt ||
		      rt == g_vr_vk.eye_overlay_rt[0] ||
		      rt == g_vr_vk.eye_overlay_rt[1]);
}

static int vr_vk_is_eye_rt(const GfxTex *rt)
{
	return rt && (rt == g_vr_vk.eye_rt[0] || rt == g_vr_vk.eye_rt[1]);
}

static int vr_vk_has_overlay_this_frame(void)
{
	return g_vr_vk.overlay_drawn_serial > 0 &&
	       g_vr_vk.overlay_drawn_serial + 4 >= g_serial;
}

static void vr_vk_note_world_cull(int culled)
{
	g_vr_vk.frame_world_total++;
	if (culled)
		g_vr_vk.frame_world_culled++;
}

static void vr_vk_note_pass(const GfxTex *rt)
{
	if (!xi_vr_state()->active || !rt)
		return;
	if (rt == g_vr_vk.eye_rt[0] || rt == g_vr_vk.eye_rt[1])
		g_vr_vk.frame_pass_eye++;
	else if (rt == g_vr_vk.eye_overlay_rt[0] ||
		 rt == g_vr_vk.eye_overlay_rt[1])
		g_vr_vk.frame_pass_ov++;
	else if (rt->w <= 256 && rt->h <= 256)
		g_vr_vk.frame_pass_small++;
	else {
		g_vr_vk.frame_pass_other++;
	}
}

static void vr_vk_ts_mark_pre_shd(void)
{
	if (!xi_vr_state()->active)
		return;
	if (g_vr_vk.e1_count > 0) {
		g_vr_vk.frame_e1f_pre++;
		vr_vk_flush_3d_batch();
	}
	if (g_vr_vk.vr_ts_started_serial != g_serial ||
	    g_vr_vk.vr_ts_pre_shd_serial == g_serial ||
	    !g_vr_vk.vr_ts_pool[g_frame])
		return;
	g_vr_vk.vr_ts_pre_shd_serial = g_serial;
	end_pass();
	vkCmdWriteTimestamp(cmd(), VK_PIPELINE_STAGE_BOTTOM_OF_PIPE_BIT,
			    g_vr_vk.vr_ts_pool[g_frame], 1);
}

static void vr_vk_flush_overlays(void)
{
	GfxTex *srt, *sds;
	uint32_t sface, slevel;

	if (g_vr_vk.ov_serial != g_serial ||
	    (!g_vr_vk.ov_count[0] && !g_vr_vk.ov_count[1]))
		return;
	srt = g_rt;
	sds = g_ds;
	sface = g_rt_face;
	slevel = g_rt_level;
	for (int e = 0; e < 2; ++e) {
		VkRect2D area;
		int32_t x0, y0, x1, y1;

		if (!g_vr_vk.ov_count[e] ||
		    g_vr_vk.ov_max_x[e] < g_vr_vk.ov_min_x[e] ||
		    g_vr_vk.ov_max_y[e] < g_vr_vk.ov_min_y[e]) {
			g_vr_vk.ov_count[e] = 0;
			continue;
		}
		x0 = ((int32_t)floorf(g_vr_vk.ov_min_x[e] - 2.0f)) & ~31;
		y0 = ((int32_t)floorf(g_vr_vk.ov_min_y[e] - 2.0f)) & ~31;
		x1 = ((int32_t)ceilf(g_vr_vk.ov_max_x[e] + 2.0f) + 31) & ~31;
		y1 = ((int32_t)ceilf(g_vr_vk.ov_max_y[e] + 2.0f) + 31) & ~31;
		if (x0 < 0)
			x0 = 0;
		if (y0 < 0)
			y0 = 0;
		if (x1 > (int32_t)g_vr_vk.eye_w)
			x1 = (int32_t)g_vr_vk.eye_w;
		if (y1 > (int32_t)g_vr_vk.eye_h)
			y1 = (int32_t)g_vr_vk.eye_h;
		if (x1 <= x0 || y1 <= y0) {
			g_vr_vk.ov_count[e] = 0;
			continue;
		}
		area.offset.x = x0;
		area.offset.y = y0;
		area.extent.width = (uint32_t)(x1 - x0);
		area.extent.height = (uint32_t)(y1 - y0);
		if (g_vr_vk.eye_w && g_vr_vk.eye_h) {
			float pct =
				100.0f * (float)area.extent.width *
				(float)area.extent.height /
				((float)g_vr_vk.eye_w * (float)g_vr_vk.eye_h);
			if (pct > g_vr_vk.frame_ov_pct)
				g_vr_vk.frame_ov_pct = pct;
		}

		g_vr_pass_area = area;
		g_vr_depth_readonly = 1;
		gfx_set_targets(g_vr_vk.eye_overlay_rt[e], 0, 0,
				g_vr_vk.eye_ds[e]);
		g_clear_color[0] = 0.0f;
		g_clear_color[1] = 0.0f;
		g_clear_color[2] = 0.0f;
		g_clear_color[3] = 0.0f;
		g_pending_clear = 1u;
		for (uint32_t i = 0; i < g_vr_vk.ov_count[e]; ++i) {
			GfxDraw de = g_vr_vk.ov_draws[e][i];
			uint8_t ps = g_vr_vk.ov_meta[e][i].ps;
			uint32_t voff = g_vr_vk.ov_meta[e][i].voff;
			uint32_t ioff = g_vr_vk.ov_meta[e][i].ioff;
			de.data[ps] = g_vr_vk.ov_arena + voff;
			if (ioff != UINT32_MAX)
				de.indices = g_vr_vk.ov_arena + ioff;
			draw_encode(&de);
		}
		end_pass();
		g_vr_pass_area.extent.width = 0;
		g_vr_pass_area.extent.height = 0;
		g_vr_depth_readonly = 0;
		g_vr_vk.ov_count[e] = 0;
	}
	gfx_set_targets(srt, sface, slevel, sds);
	g_vr_vk.ov_arena_used = 0;
}

static int vr_vk_ov_push(int e, const GfxDraw *de, uint32_t ps,
			 const void *verts, uint32_t vbytes)
{
	uint32_t voff, ioff = UINT32_MAX;
	uint32_t idx;

	if (g_vr_vk.ov_serial != g_serial) {
		g_vr_vk.ov_serial = g_serial;
		g_vr_vk.ov_count[0] = 0;
		g_vr_vk.ov_count[1] = 0;
		g_vr_vk.ov_min_x[0] = g_vr_vk.ov_min_y[0] = 1e9f;
		g_vr_vk.ov_min_x[1] = g_vr_vk.ov_min_y[1] = 1e9f;
		g_vr_vk.ov_max_x[0] = g_vr_vk.ov_max_y[0] = -1e9f;
		g_vr_vk.ov_max_x[1] = g_vr_vk.ov_max_y[1] = -1e9f;
		g_vr_vk.ov_arena_used = 0;
	}
	voff = vr_arena_alloc(&g_vr_vk.ov_arena, &g_vr_vk.ov_arena_used,
			      &g_vr_vk.ov_arena_cap, verts, vbytes);
	if (voff == UINT32_MAX)
		return 0;
	{
		int32_t poff = de->u.offset[GFX_R_POSITION];
		int32_t stride = de->u.stride[ps];
		if (stride >= 16 && poff >= 0 && poff + 8 <= stride) {
			uint32_t nverts = vbytes / (uint32_t)stride;
			const uint8_t *vb = (const uint8_t *)verts;
			float mn_x = g_vr_vk.ov_min_x[e];
			float mn_y = g_vr_vk.ov_min_y[e];
			float mx_x = g_vr_vk.ov_max_x[e];
			float mx_y = g_vr_vk.ov_max_y[e];
			for (uint32_t i = 0; i < nverts; ++i) {
				const float *v =
					(const float *)(vb +
							(size_t)i *
								(size_t)stride +
							(size_t)poff);
				if (v[0] < mn_x)
					mn_x = v[0];
				if (v[0] > mx_x)
					mx_x = v[0];
				if (v[1] < mn_y)
					mn_y = v[1];
				if (v[1] > mx_y)
					mx_y = v[1];
			}
			g_vr_vk.ov_min_x[e] = mn_x;
			g_vr_vk.ov_min_y[e] = mn_y;
			g_vr_vk.ov_max_x[e] = mx_x;
			g_vr_vk.ov_max_y[e] = mx_y;
		}
	}
	if (!de->ibuf && de->indices && de->index_size) {
		uint32_t n = vertex_count(de->prim, de->count);
		if (n) {
			ioff = vr_arena_alloc(&g_vr_vk.ov_arena,
					      &g_vr_vk.ov_arena_used,
					      &g_vr_vk.ov_arena_cap,
					      de->indices, n * de->index_size);
		}
	}
	if (g_vr_vk.ov_count[e] >= g_vr_vk.ov_cap[e]) {
		uint32_t nc = g_vr_vk.ov_cap[e] ? g_vr_vk.ov_cap[e] * 2u : 64u;
		GfxDraw *nd = (GfxDraw *)realloc(g_vr_vk.ov_draws[e],
						 (size_t)nc * sizeof(*nd));
		void *nm = realloc(g_vr_vk.ov_meta[e],
				   (size_t)nc * sizeof(*g_vr_vk.ov_meta[e]));
		if (!nd || !nm) {
			if (nd)
				g_vr_vk.ov_draws[e] = nd;
			if (nm)
				g_vr_vk.ov_meta[e] = nm;
			return 0;
		}
		g_vr_vk.ov_draws[e] = nd;
		g_vr_vk.ov_meta[e] = nm;
		g_vr_vk.ov_cap[e] = nc;
	}
	idx = g_vr_vk.ov_count[e]++;
	g_vr_vk.ov_draws[e][idx] = *de;
	g_vr_vk.ov_meta[e][idx].voff = voff;
	g_vr_vk.ov_meta[e][idx].ioff = ioff;
	g_vr_vk.ov_meta[e][idx].ps = (uint8_t)ps;
	g_vr_vk.frame_ov_draws++;
	return 1;
}

static int vr_vk_note_clear(uint32_t flags, const float c[4], float z)
{
	if (!xi_vr_state()->active || !xi_vr_state()->session_running)
		return 0;
	if (!g_rt || g_rt->w < 640 || g_rt->h < 360)
		return 0;
	if (flags & 1u)
		memcpy(g_vr_vk.clear_color, c, sizeof g_vr_vk.clear_color);
	if (flags & 2u)
		g_vr_vk.clear_z = z;
	if ((flags & 1u) && g_vr_vk.scene_rt && g_rt == g_vr_vk.scene_rt &&
	    g_vr_vk.stereo_drawn_serial == g_serial) {
		g_vr_vk.ui_cleared_serial = g_serial;
		return 1;
	}
	return 0;
}

static int vr_vk_world_draw(const GfxWorldFrame *f)
{
	struct xi_vr_runtime_state *st = xi_vr_state();
	GfxTex *srt, *sds;
	uint32_t sface, slevel;
	int matched_ring = 0;

	if (!st->active || !vr_vk_begin_frame_if_needed())
		return 0;
	if (!g_vr_vk.eye_rt[0] || !g_rt)
		return 0;

	g_vr_vk.frame_world_calls++;
	g_vr_vk.scene_rt = g_rt;
	memcpy(g_vr_vk.ref_view, f->view, 64);
	g_vr_vk.has_ref_view = 1;
	if (st->cfg.follow) {
		float best = 0.02f;
		for (int i = 0; i < 8; ++i) {
			float diff = 0.0f;
			if (!st->cam_ring[i].valid)
				continue;
			for (int k = 0; k < 16; ++k)
				diff += fabsf(f->view[k] -
					      st->cam_ring[i].view[k]);
			if (diff < best) {
				best = diff;
				memcpy(g_vr_vk.frame_ref_to_room,
				       st->cam_ring[i].ref_to_room, 64);
				memcpy(g_vr_vk.frame_base_view,
				       st->cam_ring[i].base_view, 64);
				matched_ring = 1;
			}
		}
		g_vr_vk.has_frame_ref_to_room = matched_ring;
		if (matched_ring) {
			g_vr_vk.has_frame_base_view = 1;
		} else if (st->base_view_valid) {
			memcpy(g_vr_vk.frame_base_view, st->base_view, 64);
			g_vr_vk.has_frame_base_view = 1;
		} else {
			memcpy(g_vr_vk.frame_base_view, f->view, 64);
			g_vr_vk.has_frame_base_view = 1;
		}
		if (!matched_ring) {
			static int miss_logged;
			if (miss_logged < 4) {
				uint32_t h = __atomic_load_n(&st->cam_ring_head,
							     __ATOMIC_ACQUIRE) &
					     7u;
				miss_logged++;
				fprintf(stderr,
					"[recomp] vr: cam_ring miss on world_draw fv=(%.3f,%.3f,%.3f,%.3f) rv[%u]=(%.3f,%.3f,%.3f,%.3f)\n",
					f->view[0], f->view[1], f->view[2],
					f->view[3], h, st->cam_ring[h].view[0],
					st->cam_ring[h].view[1],
					st->cam_ring[h].view[2],
					st->cam_ring[h].view[3]);
			}
		}
	} else {
		g_vr_vk.has_frame_ref_to_room = 0;
		memcpy(g_vr_vk.frame_base_view,
		       st->base_view_valid ? st->base_view : f->view, 64);
		g_vr_vk.has_frame_base_view = 1;
	}
	if (fabsf(f->proj[11]) > 0.01f) {
		double rp[16];
		memcpy(g_vr_vk.ref_proj, f->proj, 64);
		g_vr_vk.has_ref_proj = 1;
		for (int k = 0; k < 16; ++k)
			rp[k] = (double)f->proj[k];
		g_vr_vk.has_inv_ref_proj =
			vr_dmat4_inv(g_vr_vk.inv_ref_proj, rp);
		if (!g_vr_vk.ref_proj_logged) {
			g_vr_vk.ref_proj_logged = 1;
			fprintf(stderr,
				"[recomp] vr: ref proj _11=%.3f _22=%.3f _33=%.4f _34=%.3f _43=%.4f\n",
				f->proj[0], f->proj[5], f->proj[10],
				f->proj[11], f->proj[14]);
		}
	}
	vr_build_eye_matrices(st, g_vr_vk.cur_jit_x, g_vr_vk.cur_jit_y,
			      g_vr_vk.has_frame_ref_to_room ?
				      g_vr_vk.frame_ref_to_room :
				      NULL);
	g_vr_vk.stereo_drawn_serial = g_serial;
	vr_vk_ts_begin_if_needed();
	vr_vk_ensure_eyes_cleared();

	srt = g_rt;
	sds = g_ds;
	sface = g_rt_face;
	slevel = g_rt_level;
	{
		int record_main = (g_vr_vk.main_world_serial != g_serial ||
				   f->nitem > g_vr_vk.main_world_nitem);
		float v[2][16], p[2][16], vp[2][16];
		for (int e = 0; e < 2; ++e) {
			vr_fmat4_mul(v[e], f->view, g_vr_vk.vfc[e]);
			if (record_main) {
				memcpy(g_vr_vk.main_eye_view[e], v[e], 64);
				memcpy(g_vr_vk.main_eye_proj_plain[e],
				       g_vr_vk.eye_proj_plain[e], 64);
			}
			memcpy(p[e], g_vr_vk.eye_proj[e], 64);
			vr_fmat4_mul(vp[e], v[e], p[e]);
		}
		if (record_main) {
			g_vr_vk.main_world_serial = g_serial;
			g_vr_vk.main_world_nitem = f->nitem;
		}
		int queued = 0;
		if (vr_vk_e1_reserve()) {
			uint32_t ino = UINT32_MAX, ito = UINT32_MAX,
				 lo = UINT32_MAX;
			int ok = 1;
			if (f->ninst && f->inst) {
				ino = vr_arena_alloc(
					&g_vr_vk.e1_arena,
					&g_vr_vk.e1_arena_used,
					&g_vr_vk.e1_arena_cap, f->inst,
					f->ninst *
						(uint32_t)sizeof(GfxWorldInst));
				if (ino == UINT32_MAX)
					ok = 0;
			}
			if (ok && f->nitem && f->item) {
				ito = vr_arena_alloc(
					&g_vr_vk.e1_arena,
					&g_vr_vk.e1_arena_used,
					&g_vr_vk.e1_arena_cap, f->item,
					f->nitem *
						(uint32_t)sizeof(GfxWorldItem));
				if (ito == UINT32_MAX)
					ok = 0;
			}
			if (ok && f->nlight && f->light) {
				lo = vr_arena_alloc(
					&g_vr_vk.e1_arena,
					&g_vr_vk.e1_arena_used,
					&g_vr_vk.e1_arena_cap, f->light,
					f->nlight * (uint32_t)sizeof(
							    GfxWorldLight));
				if (lo == UINT32_MAX)
					ok = 0;
			}
			if (ok) {
				uint32_t idx = g_vr_vk.e1_count++;
				GfxWorldFrame wf = *f;
				wf.inst = NULL;
				wf.item = NULL;
				wf.light = NULL;
				wf.vp[0] = 0u;
				wf.vp[1] = 0u;
				wf.vp[2] = g_vr_vk.eye_w;
				wf.vp[3] = g_vr_vk.eye_h;
				wf.pixel[0] = 0.0f;
				wf.pixel[1] = 0.0f;
				g_vr_vk.e1_ops[idx].kind = 2;
				g_vr_vk.e1_ops[idx].u.wld.wf = wf;
				memcpy(g_vr_vk.e1_ops[idx].u.wld.view, v,
				       sizeof v);
				memcpy(g_vr_vk.e1_ops[idx].u.wld.proj, p,
				       sizeof p);
				memcpy(g_vr_vk.e1_ops[idx].u.wld.view_proj, vp,
				       sizeof vp);
				g_vr_vk.e1_ops[idx].u.wld.inst_off = ino;
				g_vr_vk.e1_ops[idx].u.wld.item_off = ito;
				g_vr_vk.e1_ops[idx].u.wld.light_off = lo;
				queued = 1;
			}
		}
		if (!queued) {
			if (g_vr_vk.e1_count > 0) {
				g_vr_vk.frame_e1f_wld++;
				vr_vk_flush_3d_batch();
			}
			for (int e = 0; e < 2; ++e) {
				GfxWorldFrame fe = *f;
				gfx_set_targets(g_vr_vk.eye_rt[e], 0, 0,
						g_vr_vk.eye_ds[e]);
				vr_vk_apply_eye_clear(e);
				memcpy(fe.view, v[e], 64);
				memcpy(fe.proj, p[e], 64);
				memcpy(fe.view_proj, vp[e], 64);
				fe.vp[0] = 0u;
				fe.vp[1] = 0u;
				fe.vp[2] = g_vr_vk.eye_w;
				fe.vp[3] = g_vr_vk.eye_h;
				fe.pixel[0] = 0.0f;
				fe.pixel[1] = 0.0f;
				world_draw(&fe);
			}
			gfx_set_targets(srt, sface, slevel, sds);
		}
	}
	return 1;
}

static int vr_actor_realloc_bones(uint32_t slot, uint32_t nb)
{
	float *np = (float *)realloc(g_vr_vk.actor_cache[slot].prev_bones,
				     (size_t)nb * 64u);
	float *nc = (float *)realloc(g_vr_vk.actor_cache[slot].curr_bones,
				     (size_t)nb * 64u);

	if (!np || !nc) {
		if (np)
			g_vr_vk.actor_cache[slot].prev_bones = np;
		if (nc)
			g_vr_vk.actor_cache[slot].curr_bones = nc;
		return 0;
	}
	g_vr_vk.actor_cache[slot].prev_bones = np;
	g_vr_vk.actor_cache[slot].curr_bones = nc;
	g_vr_vk.actor_cache[slot].bones_cap = nb;
	g_vr_vk.actor_cache[slot].prev_serial = 0;
	return 1;
}

static int vr_actor_bones_moved(uint32_t slot, uint32_t nb)
{
	const float *cb_p = g_vr_vk.actor_cache[slot].curr_bones;
	const float *pb_p = g_vr_vk.actor_cache[slot].prev_bones;

	for (uint32_t k = 0; k < nb * 16u; ++k) {
		if (fabsf(cb_p[k] - pb_p[k]) > 1e-4f)
			return 1;
	}
	return 0;
}

static uint32_t vr_actor_find_pal_off(uint32_t slot)
{
	for (uint32_t j = 0; j < g_vr_vk.mv_item_count; ++j) {
		if (g_vr_vk.mv_items[j].actor_idx == slot)
			return g_vr_vk.mv_items[j].curr_pal_off;
	}
	return ~0u;
}

static int vr_vk_chars_draw(const GfxCharFrame *f)
{
	if (!xi_vr_state()->active || !vr_vk_begin_frame_if_needed())
		return 0;
	if (!g_vr_vk.eye_rt[0] || !g_vr_vk.has_ref_view || !g_rt || !f->nstate)
		return 0;

	if (f->nstate > g_vr_vk.char_states_cap) {
		uint32_t nc = f->nstate * 2u;
		GfxCharState *ns = (GfxCharState *)realloc(
			g_vr_vk.char_states, (size_t)nc * sizeof(*ns));
		if (!ns)
			return 0;
		g_vr_vk.char_states = ns;
		g_vr_vk.char_states_cap = nc;
	}
	if (f->nenv > g_vr_vk.char_envs_cap) {
		uint32_t nc = f->nenv * 2u;
		GfxCharEnv *ne = (GfxCharEnv *)realloc(
			g_vr_vk.char_envs, (size_t)nc * sizeof(*ne));
		if (!ne)
			return 0;
		g_vr_vk.char_envs = ne;
		g_vr_vk.char_envs_cap = nc;
	}

	g_vr_vk.stereo_drawn_serial = g_serial;
	vr_vk_ts_begin_if_needed();
	vr_vk_ensure_eyes_cleared();

	/* Record actor pose history and MV draw list when TAA is on. */
	if (xi_vr_state()->cfg.vr_taa == 1 && !f->mask && f->nbones &&
	    f->palette && g_vr_vk.pipe_char_mv) {
		for (uint32_t i = 0; i < f->nitem; ++i) {
			const GfxCharItem *it = &f->item[i];
			int slot = -1, free_slot = -1;
			uint32_t nb, pal_off = 0;
			int has_prev = 0;

			if (!it->actor_key || !it->nbones || !it->vb ||
			    !it->ib || !it->count)
				continue;
			if (it->palette + it->nbones > f->nbones)
				continue;
			for (int s = 0; s < 256; ++s) {
				if (g_vr_vk.actor_cache[s].actor_key ==
				    it->actor_key) {
					slot = s;
					break;
				}
				if (free_slot < 0 &&
				    (g_vr_vk.actor_cache[s].actor_key == 0 ||
				     g_vr_vk.actor_cache[s].curr_serial + 8 <
					     g_serial))
					free_slot = s;
			}
			if (slot < 0) {
				if (free_slot < 0)
					continue;
				slot = free_slot;
				g_vr_vk.actor_cache[slot].actor_key =
					it->actor_key;
				g_vr_vk.actor_cache[slot].nbones = 0;
				g_vr_vk.actor_cache[slot].prev_serial = 0;
				g_vr_vk.actor_cache[slot].curr_serial = 0;
			}
			nb = it->nbones;
			if (g_vr_vk.actor_cache[slot].curr_serial != g_serial) {
				const float *src_pal =
					f->palette + 16u * (size_t)it->palette;
				if (nb > g_vr_vk.actor_cache[slot].bones_cap &&
				    !vr_actor_realloc_bones((uint32_t)slot, nb))
					continue;
				if (f->state && it->state < f->nstate) {
					const float *wm =
						f->state[it->state].world;
					float *dst_b = g_vr_vk.actor_cache[slot]
							       .curr_bones;

					for (uint32_t b = 0; b < nb; ++b)
						vr_fmat4_mul(
							dst_b + 16u * (size_t)b,
							src_pal +
								16u * (size_t)b,
							wm);
				} else {
					memcpy(g_vr_vk.actor_cache[slot]
						       .curr_bones,
					       src_pal, (size_t)nb * 64u);
				}
				{
					float *cwp = g_vr_vk.actor_cache[slot]
							     .curr_world_pos;
					const float *cb1 =
						g_vr_vk.actor_cache[slot]
							.curr_bones;

					cwp[0] = cb1[12];
					cwp[1] = cb1[13];
					cwp[2] = cb1[14];
				}
				if (g_vr_vk.actor_cache[slot].nbones != nb)
					g_vr_vk.actor_cache[slot].prev_serial =
						0;
				g_vr_vk.actor_cache[slot].nbones = nb;
				g_vr_vk.actor_cache[slot].curr_serial =
					g_serial;
			}
			if (g_vr_vk.actor_cache[slot].prev_serial > 0 &&
			    g_serial <= g_vr_vk.actor_cache[slot].prev_serial +
						2u &&
			    g_vr_vk.actor_cache[slot].nbones == nb) {
				float dx = g_vr_vk.actor_cache[slot]
						   .curr_world_pos[0] -
					   g_vr_vk.actor_cache[slot]
						   .prev_world_pos[0];
				float dy = g_vr_vk.actor_cache[slot]
						   .curr_world_pos[1] -
					   g_vr_vk.actor_cache[slot]
						   .prev_world_pos[1];
				float dz = g_vr_vk.actor_cache[slot]
						   .curr_world_pos[2] -
					   g_vr_vk.actor_cache[slot]
						   .prev_world_pos[2];
				if (dx * dx + dy * dy + dz * dz <= 25.0f) {
					float wx = g_vr_vk.actor_cache[slot]
							   .curr_world_pos[0];
					float wy = g_vr_vk.actor_cache[slot]
							   .curr_world_pos[1];
					float wz = g_vr_vk.actor_cache[slot]
							   .curr_world_pos[2];
					const float *rv = g_vr_vk.ref_view;
					float vx = wx * rv[0] + wy * rv[4] +
						   wz * rv[8] + rv[12];
					float vy = wx * rv[1] + wy * rv[5] +
						   wz * rv[9] + rv[13];
					float vz = wx * rv[2] + wy * rv[6] +
						   wz * rv[10] + rv[14];
					if (vx * vx + vy * vy + vz * vz <=
					    1225.0f) {
						if (vr_actor_bones_moved(
							    (uint32_t)slot, nb))
							has_prev = 1;
					}
				}
			}
			if (!has_prev)
				continue;
			pal_off = vr_actor_find_pal_off((uint32_t)slot);
			if (pal_off == ~0u) {
				if (g_vr_vk.mv_pal_n + nb >
				    g_vr_vk.mv_pal_cap) {
					uint32_t ncap =
						g_vr_vk.mv_pal_cap ?
							g_vr_vk.mv_pal_cap *
								2u :
							1024u;
					while (ncap < g_vr_vk.mv_pal_n + nb)
						ncap *= 2u;
					float *nc = (float *)realloc(
						g_vr_vk.mv_curr_pal,
						(size_t)ncap * 64u);
					float *np = (float *)realloc(
						g_vr_vk.mv_prev_pal,
						(size_t)ncap * 64u);
					if (!nc || !np) {
						if (nc)
							g_vr_vk.mv_curr_pal =
								nc;
						if (np)
							g_vr_vk.mv_prev_pal =
								np;
						continue;
					}
					g_vr_vk.mv_curr_pal = nc;
					g_vr_vk.mv_prev_pal = np;
					g_vr_vk.mv_pal_cap = ncap;
				}
				pal_off = g_vr_vk.mv_pal_n;
				memcpy(g_vr_vk.mv_curr_pal +
					       (size_t)pal_off * 16u,
				       g_vr_vk.actor_cache[slot].curr_bones,
				       (size_t)nb * 64u);
				memcpy(g_vr_vk.mv_prev_pal +
					       (size_t)pal_off * 16u,
				       g_vr_vk.actor_cache[slot].prev_bones,
				       (size_t)nb * 64u);
				g_vr_vk.mv_pal_n += nb;
			}
			if (g_vr_vk.mv_item_count == g_vr_vk.mv_item_cap) {
				uint32_t ncap =
					g_vr_vk.mv_item_cap ?
						g_vr_vk.mv_item_cap * 2u :
						256u;
				void *nm = realloc(
					g_vr_vk.mv_items,
					(size_t)ncap *
						sizeof(*g_vr_vk.mv_items));
				if (!nm)
					continue;
				g_vr_vk.mv_items = nm;
				g_vr_vk.mv_item_cap = ncap;
			}
			g_vr_vk.mv_items[g_vr_vk.mv_item_count].vb = it->vb;
			g_vr_vk.mv_items[g_vr_vk.mv_item_count].ib = it->ib;
			g_vr_vk.mv_items[g_vr_vk.mv_item_count].index_size =
				it->index_size;
			g_vr_vk.mv_items[g_vr_vk.mv_item_count].first =
				it->first;
			g_vr_vk.mv_items[g_vr_vk.mv_item_count].count =
				it->count;
			g_vr_vk.mv_items[g_vr_vk.mv_item_count].prim = it->prim;
			g_vr_vk.mv_items[g_vr_vk.mv_item_count].mirror =
				it->mirror;
			g_vr_vk.mv_items[g_vr_vk.mv_item_count].curr_pal_off =
				pal_off;
			g_vr_vk.mv_items[g_vr_vk.mv_item_count].prev_pal_off =
				pal_off;
			g_vr_vk.mv_items[g_vr_vk.mv_item_count].actor_idx =
				(uint32_t)slot;
			g_vr_vk.mv_item_count++;
		}
	}

	if (vr_vk_e1_reserve()) {
		GfxCharFrame cfe = *f;
		uint32_t po = UINT32_MAX, io = UINT32_MAX;
		uint32_t so[2] = { UINT32_MAX, UINT32_MAX };
		uint32_t eo[2] = { UINT32_MAX, UINT32_MAX };
		int ok = 1;

		if (f->nbones && f->palette) {
			po = vr_arena_alloc(&g_vr_vk.e1_arena,
					    &g_vr_vk.e1_arena_used,
					    &g_vr_vk.e1_arena_cap, f->palette,
					    f->nbones * 64u);
			if (po == UINT32_MAX)
				ok = 0;
		}
		if (ok && f->nitem && f->item) {
			io = vr_arena_alloc(
				&g_vr_vk.e1_arena, &g_vr_vk.e1_arena_used,
				&g_vr_vk.e1_arena_cap, f->item,
				f->nitem * (uint32_t)sizeof(GfxCharItem));
			if (io == UINT32_MAX)
				ok = 0;
		}
		for (int e = 0; ok && e < 2; ++e) {
			float eye_view[16], eye_vp[16];
			vr_fmat4_mul(eye_view, g_vr_vk.ref_view,
				     g_vr_vk.vfc[e]);
			vr_fmat4_mul(eye_vp, eye_view, g_vr_vk.eye_proj[e]);
			memcpy(g_vr_vk.char_states, f->state,
			       (size_t)f->nstate * sizeof(GfxCharState));
			for (uint32_t i = 0; i < f->nstate; ++i)
				vr_fmat4_mul(g_vr_vk.char_states[i].wvp,
					     f->state[i].world, eye_vp);
			so[e] = vr_arena_alloc(
				&g_vr_vk.e1_arena, &g_vr_vk.e1_arena_used,
				&g_vr_vk.e1_arena_cap, g_vr_vk.char_states,
				f->nstate * (uint32_t)sizeof(GfxCharState));
			if (so[e] == UINT32_MAX) {
				ok = 0;
				break;
			}
			if (f->nenv > 0 && f->env) {
				memcpy(g_vr_vk.char_envs, f->env,
				       (size_t)f->nenv * sizeof(GfxCharEnv));
				for (uint32_t i = 0; i < f->nenv; ++i)
					vr_fmat4_mul(g_vr_vk.char_envs[i].wv,
						     f->env[i].wv,
						     g_vr_vk.vfc[e]);
				eo[e] = vr_arena_alloc(
					&g_vr_vk.e1_arena,
					&g_vr_vk.e1_arena_used,
					&g_vr_vk.e1_arena_cap,
					g_vr_vk.char_envs,
					f->nenv * (uint32_t)sizeof(GfxCharEnv));
				if (eo[e] == UINT32_MAX) {
					ok = 0;
					break;
				}
			}
		}
		if (ok) {
			uint32_t idx = g_vr_vk.e1_count++;
			cfe.palette = NULL;
			cfe.state = NULL;
			cfe.item = NULL;
			cfe.env = NULL;
			cfe.vp[0] = 0u;
			cfe.vp[1] = 0u;
			cfe.vp[2] = g_vr_vk.eye_w;
			cfe.vp[3] = g_vr_vk.eye_h;
			cfe.pixel[0] = 0.0f;
			cfe.pixel[1] = 0.0f;
			g_vr_vk.e1_ops[idx].kind = 1;
			g_vr_vk.e1_ops[idx].u.ch.cf = cfe;
			g_vr_vk.e1_ops[idx].u.ch.pal_off = po;
			g_vr_vk.e1_ops[idx].u.ch.item_off = io;
			g_vr_vk.e1_ops[idx].u.ch.state_off[0] = so[0];
			g_vr_vk.e1_ops[idx].u.ch.state_off[1] = so[1];
			g_vr_vk.e1_ops[idx].u.ch.env_off[0] = eo[0];
			g_vr_vk.e1_ops[idx].u.ch.env_off[1] = eo[1];
		}
	}
	return 1;
}

static int vr_vk_draw_3d_stereo(const GfxDraw *d)
{
	int is_sky;
	GfxDraw de[2];
	uint32_t doff[GFX_NSTREAMS];
	uint32_t ioff = UINT32_MAX;
	uint32_t idx;

	if (!xi_vr_state()->active || !xi_vr_state()->session_running)
		return 0;
	if (d->vs.rhw || d->vs.prog || !g_rt)
		return 0;
	if (g_vr_vk.scene_rt && g_vr_vk.stereo_drawn_serial == g_serial &&
	    g_rt != g_vr_vk.scene_rt)
		return 0;
	if (fabsf(d->u.wvp[3]) + fabsf(d->u.wvp[7]) + fabsf(d->u.wvp[11]) <
	    1e-5f)
		return 0;
	if (!g_ds && !(g_rt == g_vr_vk.scene_rt &&
		       g_vr_vk.stereo_drawn_serial == g_serial))
		return 0;
	if (g_rt->w < 640 || g_rt->h < 360)
		return 0;
	if (!vr_vk_begin_frame_if_needed() || !g_vr_vk.eye_rt[0])
		return 0;

	is_sky = (d->vr_is_sky != 0);
	if (!g_vr_vk.scene_rt)
		g_vr_vk.scene_rt = g_rt;
	g_vr_vk.stereo_drawn_serial = g_serial;
	vr_vk_ts_begin_if_needed();
	vr_vk_ensure_eyes_cleared();
	g_vr_vk.frame_3d_draws++;

	de[0] = *d;
	for (int s = 0; s < GFX_NSTREAMS; ++s) {
		doff[s] = UINT32_MAX;
		if (de[0].data[s] && de[0].size[s]) {
			doff[s] = vr_arena_alloc(&g_vr_vk.e1_arena,
						 &g_vr_vk.e1_arena_used,
						 &g_vr_vk.e1_arena_cap,
						 de[0].data[s], de[0].size[s]);
		} else if (!de[0].data[s] && de[0].buf[s] &&
			   (de[0].buf[s]->up_last == g_serial ||
			    de[0].buf[s]->up_prev + 2 >= g_serial) &&
			   de[0].buf[s]->p &&
			   de[0].buf_off[s] < de[0].buf[s]->size) {
			uint32_t avail = de[0].buf[s]->size - de[0].buf_off[s];
			if (avail <= 262144u) {
				uint32_t off = vr_arena_alloc(
					&g_vr_vk.e1_arena,
					&g_vr_vk.e1_arena_used,
					&g_vr_vk.e1_arena_cap,
					(const uint8_t *)de[0].buf[s]->p +
						de[0].buf_off[s],
					avail);
				if (off != UINT32_MAX) {
					doff[s] = off;
					de[0].size[s] = avail;
					de[0].buf[s] = NULL;
					de[0].buf_off[s] = 0;
				}
			}
		}
		if (de[0].buf[s])
			de[0].buf[s]->vr_e1_serial = g_serial;
	}
	if (de[0].ibuf) {
		if ((de[0].ibuf->up_last == g_serial ||
		     de[0].ibuf->up_prev + 2 >= g_serial) &&
		    de[0].ibuf->p && de[0].index_size) {
			uint32_t n = vertex_count(de[0].prim, de[0].count);
			uint32_t ibytes = n * de[0].index_size;
			if (ibytes > 0 && ibytes <= 262144u &&
			    de[0].ibuf_off + ibytes <= de[0].ibuf->size) {
				uint32_t off = vr_arena_alloc(
					&g_vr_vk.e1_arena,
					&g_vr_vk.e1_arena_used,
					&g_vr_vk.e1_arena_cap,
					(const uint8_t *)de[0].ibuf->p +
						de[0].ibuf_off,
					ibytes);
				if (off != UINT32_MAX) {
					ioff = off;
					de[0].ibuf = NULL;
					de[0].ibuf_off = 0;
				}
			}
		}
		if (de[0].ibuf)
			de[0].ibuf->vr_e1_serial = g_serial;
	} else if (de[0].indices && de[0].index_size) {
		uint32_t n = vertex_count(de[0].prim, de[0].count);
		if (n)
			ioff = vr_arena_alloc(&g_vr_vk.e1_arena,
					      &g_vr_vk.e1_arena_used,
					      &g_vr_vk.e1_arena_cap,
					      de[0].indices,
					      n * de[0].index_size);
	}
	de[0].u_gen = 0;
	de[0].vp[0] = 0u;
	de[0].vp[1] = 0u;
	de[0].vp[2] = g_vr_vk.eye_w;
	de[0].vp[3] = g_vr_vk.eye_h;
	de[0].u.vp[0] = 0.0f;
	de[0].u.vp[1] = 0.0f;
	de[0].u.vp[2] = (float)g_vr_vk.eye_w;
	de[0].u.vp[3] = (float)g_vr_vk.eye_h;
	de[0].scissor[0] = de[0].scissor[1] = de[0].scissor[2] =
		de[0].scissor[3] = 0;
	if (!g_ds) {
		de[0].depth.zenable = 0;
		de[0].depth.zwrite = 0;
	}
	if (!is_sky) {
		const struct xi_vr_settings *vc = &xi_vr_state()->cfg;
		if (!vc->vr_fog_enabled) {
			de[0].fs.fog = 0;
			de[0].vs.fog_vertex = 0;
		} else if (vc->vr_fog_scale_pct != 100 &&
			   (de[0].fs.fog || de[0].vs.fog_vertex)) {
			float fsc = (float)vc->vr_fog_scale_pct * 0.01f;
			float s0 = de[0].u.params[2] * fsc;
			float e0 = de[0].u.params[3] * fsc;
			de[0].u.params[2] = s0;
			de[0].u.params[3] = e0 > s0 ? e0 : s0 + 1.0f;
			if (de[0].u.params2[0] > 0.0f)
				de[0].u.params2[0] /= fsc;
		}
	}
	de[1] = de[0];
	for (int e = 0; e < 2; ++e) {
		const float *vfc = is_sky ? g_vr_vk.vfc_rot[e] : g_vr_vk.vfc[e];
		const float *vfcr = g_vr_vk.vfc_rot[e];

		vr_fmat4_mul(de[e].u.wv, d->u.wv, vfc);
		vr_fmat4_mul(de[e].u.wvp, de[e].u.wv, g_vr_vk.eye_proj[e]);
		if (is_sky) {
			const float inside = 0.99999f;
			de[e].u.wvp[2] = de[e].u.wvp[3] * inside;
			de[e].u.wvp[6] = de[e].u.wvp[7] * inside;
			de[e].u.wvp[10] = de[e].u.wvp[11] * inside;
			de[e].u.wvp[14] = de[e].u.wvp[15] * inside;
		}
		vr_fmat4_mul(de[e].u.wvit, d->u.wvit, vfcr);
		if (de[e].vs.nlights > 0) {
			for (int k = 0; k < GFX_NLIGHTS; ++k) {
				float dx = d->u.light[k].dir[0];
				float dy = d->u.light[k].dir[1];
				float dz = d->u.light[k].dir[2];
				float px = d->u.light[k].pos[0];
				float py = d->u.light[k].pos[1];
				float pz = d->u.light[k].pos[2];
				de[e].u.light[k].dir[0] = dx * vfcr[0] +
							  dy * vfcr[4] +
							  dz * vfcr[8];
				de[e].u.light[k].dir[1] = dx * vfcr[1] +
							  dy * vfcr[5] +
							  dz * vfcr[9];
				de[e].u.light[k].dir[2] = dx * vfcr[2] +
							  dy * vfcr[6] +
							  dz * vfcr[10];
				de[e].u.light[k].pos[0] = px * vfc[0] +
							  py * vfc[4] +
							  pz * vfc[8] + vfc[12];
				de[e].u.light[k].pos[1] = px * vfc[1] +
							  py * vfc[5] +
							  pz * vfc[9] + vfc[13];
				de[e].u.light[k].pos[2] =
					px * vfc[2] + py * vfc[6] +
					pz * vfc[10] + vfc[14];
			}
		}
	}
	if (!vr_vk_e1_reserve())
		return 0;
	idx = g_vr_vk.e1_count++;
	g_vr_vk.e1_ops[idx].kind = 0;
	g_vr_vk.e1_ops[idx].u.d3d.draw[0] = de[0];
	g_vr_vk.e1_ops[idx].u.d3d.draw[1] = de[1];
	memcpy(g_vr_vk.e1_ops[idx].u.d3d.doff, doff, sizeof doff);
	g_vr_vk.e1_ops[idx].u.d3d.ioff = ioff;
	return 1;
}

static int vr_vk_draw_rhw_stereo(const GfxDraw *d)
{
	struct xi_vr_runtime_state *st = xi_vr_state();
	GfxTex *srt, *sds;
	uint32_t sface, slevel;
	uint32_t ps, nverts, vbytes;
	int32_t poff, stride;
	const uint8_t *src = NULL;
	int zero_vstart = 0;
	float min_x = 1e30f, max_x = -1e30f;
	float min_y = 1e30f, max_y = -1e30f;
	float min_z = 1e30f, max_z = -1e30f;

	if (!st->active || !st->session_running)
		return 0;
	if (!d->vs.rhw || d->vs.prog || !g_rt)
		return 0;
	if (g_vr_vk.stereo_drawn_serial != g_serial ||
	    !g_vr_vk.eye_overlay_rt[0])
		return 0;

	/* Path A: Target arrow (exact XIris VrCursor::screen_to_clip) */
	if (d->vr_target_arrow) {
		const float *base = g_vr_vk.has_frame_base_view ?
					    g_vr_vk.frame_base_view :
					    g_vr_vk.ref_view;
		float flat_p22 =
			(st->flat_proj_valid && st->flat_proj[5] > 0.5f) ?
				st->flat_proj[5] :
				((st->flat_proj_22 > 0.5f) ? st->flat_proj_22 :
							     1.823f);
		float rt_h = (d->vr_cursor_rt_h > 100.0f) ?
				     d->vr_cursor_rt_h :
				     ((d->u.vp[3] > 100.0f) ? d->u.vp[3] :
							      (float)st->ui_h);
		const float *cw = d->vr_cursor_world;
		float anchor[3], forward[3], up[3], right[3], down[3],
			origin[3];
		float card[16], inv_base[16], card_world[16];
		float dist, rlen2, rlen, world_d, k, sign;

		if (!d->vr_cursor_valid || !g_vr_vk.has_ref_view ||
		    !g_vr_vk.has_ref_proj || rt_h <= 1.0f || flat_p22 <= 0.0f)
			return 0;
		if (!d->vs.el[GFX_R_POSITION].used ||
		    d->vs.el[GFX_R_POSITION].type != GFX_FLOAT4)
			return 0;
		ps = d->vs.el[GFX_R_POSITION].stream;
		if (ps >= GFX_NSTREAMS)
			return 0;
		poff = d->u.offset[GFX_R_POSITION];
		stride = d->u.stride[ps];
		if (stride < 16 || poff < 0 || poff + 16 > stride)
			return 0;
		if (d->data[ps] && d->size[ps] >= (uint32_t)stride) {
			src = (const uint8_t *)d->data[ps];
			vbytes = d->size[ps];
			nverts = vbytes / (uint32_t)stride;
			zero_vstart = 0;
		} else if (d->buf[ps] && d->buf[ps]->p && !d->indices &&
			   !d->ibuf) {
			size_t voff;
			nverts = vertex_count(d->prim, d->count);
			if (!nverts)
				return 0;
			voff = (size_t)d->buf_off[ps] +
			       (size_t)(d->vertex_start + nverts) *
				       (size_t)stride;
			if (voff > d->buf[ps]->size)
				return 0;
			src = (const uint8_t *)d->buf[ps]->p + d->buf_off[ps] +
			      (size_t)d->vertex_start * (size_t)stride;
			vbytes = nverts * (uint32_t)stride;
			zero_vstart = 1;
		} else {
			return 0;
		}
		if (!nverts || !vbytes || vbytes > (1u << 20))
			return 0;

		anchor[0] = cw[0] * base[0] + cw[1] * base[4] +
			    cw[2] * base[8] + base[12];
		anchor[1] = cw[0] * base[1] + cw[1] * base[5] +
			    cw[2] * base[9] + base[13];
		anchor[2] = cw[0] * base[2] + cw[1] * base[6] +
			    cw[2] * base[10] + base[14];
		dist = sqrtf(anchor[0] * anchor[0] + anchor[1] * anchor[1] +
			     anchor[2] * anchor[2]);
		if (dist < 0.001f || !vr_mat4_inv_f(inv_base, base))
			return 0;
		forward[0] = anchor[0] / dist;
		forward[1] = anchor[1] / dist;
		forward[2] = anchor[2] / dist;
		sign = base[5] < 0.0f ? -1.0f : 1.0f;
		up[0] = base[4] * sign;
		up[1] = base[5] * sign;
		up[2] = base[6] * sign;
		vr_vec3_cross(right, forward, up);
		rlen2 = right[0] * right[0] + right[1] * right[1] +
			right[2] * right[2];
		if (rlen2 < 0.0025f)
			return 0;
		world_d = fminf(1.5f * dist, fmaxf(0.3f * dist, 8.0f));
		k = world_d / (0.5f * rt_h * flat_p22) * st->cfg.cursorscale;
		rlen = sqrtf(rlen2);
		right[0] = right[0] / rlen * k;
		right[1] = right[1] / rlen * k;
		right[2] = right[2] / rlen * k;
		vr_vec3_cross(down, right, forward);
		down[0] = -down[0];
		down[1] = -down[1];
		down[2] = -down[2];
		origin[0] = anchor[0] - right[0] * d->vr_cursor_screen[0] -
			    down[0] * d->vr_cursor_screen[1];
		origin[1] = anchor[1] - right[1] * d->vr_cursor_screen[0] -
			    down[1] * d->vr_cursor_screen[1];
		origin[2] = anchor[2] - right[2] * d->vr_cursor_screen[0] -
			    down[2] * d->vr_cursor_screen[1];

		memset(card, 0, sizeof card);
		card[0] = right[0];
		card[1] = right[1];
		card[2] = right[2];
		card[4] = down[0];
		card[5] = down[1];
		card[6] = down[2];
		card[12] = origin[0];
		card[13] = origin[1];
		card[14] = origin[2];
		card[15] = 1.0f;
		vr_fmat4_mul(card_world, card, inv_base);

		if (vbytes > g_vr_vk.rhw_verts_cap) {
			uint32_t nc = vbytes * 2u;
			uint8_t *nb = (uint8_t *)realloc(g_vr_vk.rhw_verts, nc);
			if (!nb)
				return 0;
			g_vr_vk.rhw_verts = nb;
			g_vr_vk.rhw_verts_cap = nc;
		}
		g_vr_vk.overlay_drawn_serial = g_serial;
		for (int e = 0; e < 2; ++e) {
			float eye_view[16], eye_vp[16], s2c[16];
			float aw;
			int skip_eye = 0;
			GfxDraw de;

			vr_fmat4_mul(eye_view, g_vr_vk.ref_view,
				     g_vr_vk.vfc[e]);
			vr_fmat4_mul(eye_vp, eye_view,
				     g_vr_vk.eye_proj_plain[e]);
			aw = cw[0] * eye_vp[3] + cw[1] * eye_vp[7] +
			     cw[2] * eye_vp[11] + eye_vp[15];
			if (aw <= 0.01f || !isfinite(aw))
				continue;
			vr_fmat4_mul(s2c, card_world, eye_vp);
			memcpy(g_vr_vk.rhw_verts, src, vbytes);
			for (uint32_t i = 0; i < nverts; ++i) {
				float *v =
					(float *)(g_vr_vk.rhw_verts +
						  (size_t)i * (size_t)stride +
						  (size_t)poff);
				float x = v[0], y = v[1];
				float cx = x * s2c[0] + y * s2c[4] + s2c[12];
				float cy = x * s2c[1] + y * s2c[5] + s2c[13];
				float ccw = x * s2c[3] + y * s2c[7] + s2c[15];
				if (ccw <= 0.001f || !isfinite(ccw)) {
					skip_eye = 1;
					break;
				}
				v[0] = ((cx / ccw) * 0.5f + 0.5f) *
				       (float)g_vr_vk.eye_w;
				v[1] = (0.5f - (cy / ccw) * 0.5f) *
				       (float)g_vr_vk.eye_h;
				v[2] = 0.0f;
				v[3] = 1.0f / ccw;
			}
			if (skip_eye)
				continue;
			de = *d;
			de.data[ps] = NULL;
			de.buf[ps] = NULL;
			de.buf_off[ps] = 0;
			de.size[ps] = vbytes;
			if (zero_vstart)
				de.vertex_start = 0;
			de.u_gen = 0;
			de.cull = 1;
			de.depth.zenable = 0;
			de.depth.zwrite = 0;
			de.vp[0] = 0u;
			de.vp[1] = 0u;
			de.vp[2] = g_vr_vk.eye_w;
			de.vp[3] = g_vr_vk.eye_h;
			de.u.vp[0] = 0.0f;
			de.u.vp[1] = 0.0f;
			de.u.vp[2] = (float)g_vr_vk.eye_w;
			de.u.vp[3] = (float)g_vr_vk.eye_h;
			de.scissor[0] = de.scissor[1] = de.scissor[2] =
				de.scissor[3] = 0;
			vr_vk_ov_push(e, &de, ps, g_vr_vk.rhw_verts, vbytes);
		}
		(void)srt;
		(void)sds;
		(void)sface;
		(void)slevel;
		return 1;
	}

	/* Path B: nameplates/damage (XIris VrLabels::screen_to_clip). */
	if (d->vr_label) {
		const float *base = g_vr_vk.has_frame_base_view ?
					    g_vr_vk.frame_base_view :
					    g_vr_vk.ref_view;
		const float *ref = g_vr_vk.ref_view;
		const float *proj = g_vr_vk.ref_proj;
		const float *flat = st->flat_proj_valid ? st->flat_proj : proj;
		const float *lw = d->vr_label_world;
		float ref_vp[16], anchor[3], screen[4];
		float dist, ax, ay, orig_f, flat_w, flat_z, disp_f, scale;
		float forward[3], up[3], right[3], down[3], origin[3];
		float card[16], inv_base[16], card_world[16];
		float rlen2, rlen, sign, zstep;
		const float min_far = 0.45f;

		if (!g_vr_vk.has_ref_view || !g_vr_vk.has_ref_proj ||
		    d->u.vp[2] <= 1.0f || d->u.vp[3] <= 1.0f || flat[5] <= 0.0f)
			return 0;
		if (!d->vs.el[GFX_R_POSITION].used ||
		    d->vs.el[GFX_R_POSITION].type != GFX_FLOAT4)
			return 0;
		ps = d->vs.el[GFX_R_POSITION].stream;
		if (ps >= GFX_NSTREAMS)
			return 0;
		poff = d->u.offset[GFX_R_POSITION];
		stride = d->u.stride[ps];
		if (stride < 16 || poff < 0 || poff + 16 > stride)
			return 0;
		if (d->data[ps] && d->size[ps] >= (uint32_t)stride) {
			src = (const uint8_t *)d->data[ps];
			vbytes = d->size[ps];
			nverts = vbytes / (uint32_t)stride;
			zero_vstart = 0;
		} else if (d->buf[ps] && d->buf[ps]->p && !d->indices &&
			   !d->ibuf) {
			size_t voff;
			nverts = vertex_count(d->prim, d->count);
			if (!nverts)
				return 0;
			voff = (size_t)d->buf_off[ps] +
			       (size_t)(d->vertex_start + nverts) *
				       (size_t)stride;
			if (voff > d->buf[ps]->size)
				return 0;
			src = (const uint8_t *)d->buf[ps]->p + d->buf_off[ps] +
			      (size_t)d->vertex_start * (size_t)stride;
			vbytes = nverts * (uint32_t)stride;
			zero_vstart = 1;
		} else {
			return 0;
		}
		if (!nverts || !vbytes || vbytes > (4u << 20))
			return 0;

		anchor[0] = lw[0] * base[0] + lw[1] * base[4] +
			    lw[2] * base[8] + base[12];
		anchor[1] = lw[0] * base[1] + lw[1] * base[5] +
			    lw[2] * base[9] + base[13];
		anchor[2] = lw[0] * base[2] + lw[1] * base[6] +
			    lw[2] * base[10] + base[14];
		dist = sqrtf(anchor[0] * anchor[0] + anchor[1] * anchor[1] +
			     anchor[2] * anchor[2]);
		vr_fmat4_mul(ref_vp, ref, proj);
		screen[0] = lw[0] * ref_vp[0] + lw[1] * ref_vp[4] +
			    lw[2] * ref_vp[8] + ref_vp[12];
		screen[1] = lw[0] * ref_vp[1] + lw[1] * ref_vp[5] +
			    lw[2] * ref_vp[9] + ref_vp[13];
		screen[2] = lw[0] * ref_vp[2] + lw[1] * ref_vp[6] +
			    lw[2] * ref_vp[10] + ref_vp[14];
		screen[3] = lw[0] * ref_vp[3] + lw[1] * ref_vp[7] +
			    lw[2] * ref_vp[11] + ref_vp[15];
		if (screen[3] <= 0.0f || dist <= 0.001f ||
		    !vr_mat4_inv_f(inv_base, base))
			return 0;

		ax = d->u.vp[0] +
		     (screen[0] / screen[3] + 1.0f) * 0.5f * d->u.vp[2];
		ay = d->u.vp[1] +
		     (1.0f - screen[1] / screen[3]) * 0.5f * d->u.vp[3];

		if (d->vr_label_damage) {
			orig_f = 1.0f;
			disp_f = 1.0f;
		} else {
			float pz = (float)d->vr_label_proj_z;
			orig_f = pz <= 4020.0f ?
					 1.0f :
					 fmaxf(0.0f, (4100.0f - pz) / 80.0f);
			if (orig_f <= 0.001f)
				return 0;
			flat_w = -dist * flat[11] + flat[15];
			flat_z = -dist * flat[10] + flat[14];
			if (fabsf(flat_w) < 1e-5f)
				return 0;
			zstep = flat_z / flat_w * 4096.0f;
			disp_f = zstep <= 4020.0f ?
					 1.0f :
					 fmaxf(0.0f, (4100.0f - zstep) / 80.0f);
			if (disp_f < min_far)
				disp_f = min_far;
		}
		scale = dist / (0.5f * d->u.vp[3] * flat[5]) * disp_f / orig_f *
			st->cfg.labelscale;

		forward[0] = anchor[0] / dist;
		forward[1] = anchor[1] / dist;
		forward[2] = anchor[2] / dist;
		sign = base[5] < 0.0f ? -1.0f : 1.0f;
		up[0] = base[4] * sign;
		up[1] = base[5] * sign;
		up[2] = base[6] * sign;
		vr_vec3_cross(right, forward, up);
		rlen2 = right[0] * right[0] + right[1] * right[1] +
			right[2] * right[2];
		if (rlen2 < 0.0025f)
			return 0;
		rlen = sqrtf(rlen2);
		right[0] = right[0] / rlen * scale;
		right[1] = right[1] / rlen * scale;
		right[2] = right[2] / rlen * scale;
		vr_vec3_cross(down, right, forward);
		down[0] = -down[0];
		down[1] = -down[1];
		down[2] = -down[2];
		origin[0] = anchor[0] - right[0] * ax - down[0] * ay;
		origin[1] = anchor[1] - right[1] * ax - down[1] * ay;
		origin[2] = anchor[2] - right[2] * ax - down[2] * ay;

		memset(card, 0, sizeof card);
		card[0] = right[0];
		card[1] = right[1];
		card[2] = right[2];
		card[4] = down[0];
		card[5] = down[1];
		card[6] = down[2];
		card[12] = origin[0];
		card[13] = origin[1];
		card[14] = origin[2];
		card[15] = 1.0f;
		vr_fmat4_mul(card_world, card, inv_base);

		if (vbytes > g_vr_vk.rhw_verts_cap) {
			uint32_t nc = vbytes * 2u;
			uint8_t *nb = (uint8_t *)realloc(g_vr_vk.rhw_verts, nc);
			if (!nb)
				return 0;
			g_vr_vk.rhw_verts = nb;
			g_vr_vk.rhw_verts_cap = nc;
		}
		g_vr_vk.overlay_drawn_serial = g_serial;
		for (int e = 0; e < 2; ++e) {
			float eye_view[16], eye_vp[16], s2c[16];
			float az, aw, anchor_z;
			int skip_eye = 0;
			GfxDraw de;

			vr_fmat4_mul(eye_view, ref, g_vr_vk.vfc[e]);
			vr_fmat4_mul(eye_vp, eye_view,
				     g_vr_vk.eye_proj_plain[e]);
			az = lw[0] * eye_vp[2] + lw[1] * eye_vp[6] +
			     lw[2] * eye_vp[10] + eye_vp[14];
			aw = lw[0] * eye_vp[3] + lw[1] * eye_vp[7] +
			     lw[2] * eye_vp[11] + eye_vp[15];
			if (aw <= 1e-4f || !isfinite(aw))
				continue;
			anchor_z = az / aw;
			vr_fmat4_mul(s2c, card_world, eye_vp);
			memcpy(g_vr_vk.rhw_verts, src, vbytes);
			for (uint32_t i = 0; i < nverts; ++i) {
				float *v =
					(float *)(g_vr_vk.rhw_verts +
						  (size_t)i * (size_t)stride +
						  (size_t)poff);
				float x = v[0], y = v[1];
				float cx = x * s2c[0] + y * s2c[4] + s2c[12];
				float cy = x * s2c[1] + y * s2c[5] + s2c[13];
				float ccw = x * s2c[3] + y * s2c[7] + s2c[15];
				uint32_t quad_idx = (d->prim == 4) ? (i / 6u) :
								     (i / 4u);
				float nz = anchor_z - (float)quad_idx * 2e-7f;
				if (ccw <= 0.001f || !isfinite(ccw)) {
					skip_eye = 1;
					break;
				}
				if (nz < 0.0f)
					nz = 0.0f;
				else if (nz > 0.99999f)
					nz = 0.99999f;
				v[0] = ((cx / ccw) * 0.5f + 0.5f) *
				       (float)g_vr_vk.eye_w;
				v[1] = (0.5f - (cy / ccw) * 0.5f) *
				       (float)g_vr_vk.eye_h;
				v[2] = nz;
				v[3] = 1.0f / ccw;
			}
			if (skip_eye)
				continue;
			de = *d;
			de.data[ps] = NULL;
			de.buf[ps] = NULL;
			de.buf_off[ps] = 0;
			de.size[ps] = vbytes;
			if (zero_vstart)
				de.vertex_start = 0;
			de.u_gen = 0;
			de.cull = 1;
			de.depth.zenable = 1;
			de.depth.zwrite = 0;
			de.vp[0] = 0u;
			de.vp[1] = 0u;
			de.vp[2] = g_vr_vk.eye_w;
			de.vp[3] = g_vr_vk.eye_h;
			de.u.vp[0] = 0.0f;
			de.u.vp[1] = 0.0f;
			de.u.vp[2] = (float)g_vr_vk.eye_w;
			de.u.vp[3] = (float)g_vr_vk.eye_h;
			de.scissor[0] = de.scissor[1] = de.scissor[2] =
				de.scissor[3] = 0;
			vr_vk_ov_push(e, &de, ps, g_vr_vk.rhw_verts, vbytes);
		}
		(void)srt;
		(void)sds;
		(void)sface;
		(void)slevel;
		return 1;
	}

	/* Remaining non-label world-depth RHW draws (leave HUD alone). */
	(void)min_x;
	(void)max_x;
	(void)min_y;
	(void)max_y;
	(void)min_z;
	(void)max_z;
	return 0;
}

static void vr_vk_forget_tex(const GfxTex *t)
{
	if (g_vr_vk.scene_rt == t)
		g_vr_vk.scene_rt = NULL;
	if (g_vr_vk.ui_rt == t)
		g_vr_vk.ui_rt = NULL;
}

static int vr_draw_reads_texture(const GfxDraw *d)
{
	if (d->fs.prog)
		return 1;
	for (int i = 0; i < (int)d->fs.nstages && i < 8; ++i) {
		const GfxStage *st = &d->fs.st[i];
		const uint8_t ops[2][4] = {
			{ st->cop, st->ca0, st->ca1, st->ca2 },
			{ st->aop, st->aa0, st->aa1, st->aa2 }
		};
		if (!d->tex[i])
			continue;
		for (int k = 0; k < 2; ++k) {
			uint8_t op = ops[k][0];
			uint8_t a0 = ops[k][1] & 0xFu;
			uint8_t a1 = ops[k][2] & 0xFu;
			uint8_t a2 = ops[k][3] & 0xFu;
			if (op <= 1)
				continue;
			if (op == 13 || op == 15 || op == 17 || op == 22 ||
			    op == 23)
				return 1;
			if (op == 2) {
				if (a1 == 2)
					return 1;
			} else if (op == 3) {
				if (a2 == 2)
					return 1;
			} else if (a1 == 2 || a2 == 2 ||
				   ((op == 25 || op == 26) && a0 == 2)) {
				return 1;
			}
		}
	}
	return 0;
}

static void vr_fade_eval_arg(uint8_t arg, const float dif[4], const float tf[4],
			     float out[4])
{
	uint8_t src = arg & 0xFu;
	int inv = (arg & 0x10u) != 0;
	int a_rep = (arg & 0x20u) != 0;
	const float *s = (src == 3u) ? tf : dif;

	if (a_rep) {
		out[0] = out[1] = out[2] = out[3] = s[3];
	} else {
		out[0] = s[0];
		out[1] = s[1];
		out[2] = s[2];
		out[3] = s[3];
	}
	if (inv) {
		out[0] = 1.0f - out[0];
		out[1] = 1.0f - out[1];
		out[2] = 1.0f - out[2];
		out[3] = 1.0f - out[3];
	}
}

static int vr_vk_intercept_screen_fade(const GfxDraw *d)
{
	const struct xi_vr_runtime_state *st = xi_vr_state();
	uint32_t ps, nidx = 0;
	int32_t poff, stride;
	const uint8_t *src = NULL;
	uint32_t max_avail = 0;
	int is_indexed = (d->indices || d->ibuf) ? 1 : 0;
	uint32_t vidx[6] = { 0, 1, 2, 3, 4, 5 };
	int rtex = 0;
	float min_x = 1e30f, max_x = -1e30f;
	float min_y = 1e30f, max_y = -1e30f;
	float rt_w, rt_h;
	float dif[4] = { 1.0f, 1.0f, 1.0f, 1.0f };
	float col[4];
	float fa = 0.0f;
	int is_add = 0;
	uint8_t bsrc, bdst;

	if (!st->active || !st->session_running)
		return 0;
	if (g_vr_vk.stereo_drawn_serial != g_serial)
		return 0;
	if (!g_rt || vr_vk_is_eye_rt(g_rt) || g_rt->w < 640 || g_rt->h < 360)
		return 0;
	if (!d->vs.rhw || d->vs.prog || d->fs.prog)
		return 0;
	if (d->vr_target_arrow || d->vr_label)
		return 0;
	rtex = vr_draw_reads_texture(d);
	if (rtex && d->tex[0] && d->tex[0] == g_vr_vk.scene_rt)
		return 0;
	if (d->scissor[2] != 0 && (d->scissor[0] > 2 || d->scissor[1] > 2 ||
				   d->scissor[2] < (int32_t)g_rt->w - 2 ||
				   d->scissor[3] < (int32_t)g_rt->h - 2))
		return 0;
	if ((d->prim != 5 && d->prim != 6 && d->prim != 4) || d->count != 2)
		return 0;
	if (!d->vs.el[GFX_R_POSITION].used ||
	    d->vs.el[GFX_R_POSITION].type != GFX_FLOAT4)
		return 0;

	ps = d->vs.el[GFX_R_POSITION].stream;
	if (ps >= GFX_NSTREAMS)
		return 0;
	poff = d->u.offset[GFX_R_POSITION];
	stride = d->u.stride[ps];
	if (stride < 16 || poff < 0 || poff + 16 > stride)
		return 0;

	if (is_indexed) {
		const uint8_t *ib = NULL;
		uint32_t isz = d->index_size;
		nidx = (d->prim == 4) ? 6u : 4u;
		if (isz != 2u && isz != 4u)
			return 0;
		if (d->indices) {
			ib = (const uint8_t *)d->indices;
		} else if (d->ibuf && d->ibuf->p &&
			   (size_t)d->ibuf_off + (size_t)nidx * isz <=
				   d->ibuf->size) {
			ib = (const uint8_t *)d->ibuf->p + d->ibuf_off;
		} else {
			return 0;
		}
		for (uint32_t i = 0; i < nidx; ++i) {
			uint32_t raw = 0;
			if (isz == 2u) {
				uint16_t u16;
				memcpy(&u16, ib + (size_t)i * 2u, 2u);
				raw = (uint32_t)u16;
			} else {
				memcpy(&raw, ib + (size_t)i * 4u, 4u);
			}
			vidx[i] = raw;
		}
	} else {
		nidx = (d->prim == 4) ? 6u : 4u;
	}

	if (d->data[ps] && d->size[ps] >= (uint32_t)stride) {
		src = (const uint8_t *)d->data[ps];
		max_avail = d->size[ps] / (uint32_t)stride;
	} else if (d->buf[ps] && d->buf[ps]->p &&
		   d->buf[ps]->size > (size_t)d->buf_off[ps]) {
		size_t total_verts =
			(d->buf[ps]->size - (size_t)d->buf_off[ps]) /
			(size_t)stride;
		if (d->vertex_start >= total_verts)
			return 0;
		src = (const uint8_t *)d->buf[ps]->p + d->buf_off[ps] +
		      (size_t)d->vertex_start * (size_t)stride;
		max_avail = (uint32_t)(total_verts - d->vertex_start);
	} else {
		return 0;
	}

	for (uint32_t i = 0; i < nidx; ++i) {
		uint32_t vi = vidx[i];
		const float *v;
		float x, y;
		if (vi >= max_avail)
			return 0;
		v = (const float *)(src + (size_t)vi * (size_t)stride +
				    (size_t)poff);
		x = v[0];
		y = v[1];
		if (!isfinite(x) || !isfinite(y))
			return 0;
		if (x < min_x)
			min_x = x;
		if (x > max_x)
			max_x = x;
		if (y < min_y)
			min_y = y;
		if (y > max_y)
			max_y = y;
	}
	rt_w = (d->u.vp[2] > 100.0f) ? d->u.vp[2] : (float)g_rt->w;
	rt_h = (d->u.vp[3] > 100.0f) ? d->u.vp[3] : (float)g_rt->h;
	if (min_x > 16.0f || min_y > 16.0f || max_x < rt_w - 16.0f ||
	    max_y < rt_h - 16.0f)
		return 0;

	if (d->vs.el[GFX_R_DIFFUSE].used &&
	    d->vs.el[GFX_R_DIFFUSE].stream == ps) {
		int32_t doff = d->u.offset[GFX_R_DIFFUSE];
		const uint8_t *d0;
		if (doff < 0 || doff + 4 > stride)
			return 0;
		d0 = src + (size_t)vidx[0] * (size_t)stride + (size_t)doff;
		dif[0] = (float)d0[2] / 255.0f;
		dif[1] = (float)d0[1] / 255.0f;
		dif[2] = (float)d0[0] / 255.0f;
		dif[3] = (float)d0[3] / 255.0f;
		for (uint32_t i = 1; i < nidx; ++i) {
			const uint8_t *di = src +
					    (size_t)vidx[i] * (size_t)stride +
					    (size_t)doff;
			for (int c = 0; c < 4; ++c) {
				int diff = (int)di[c] - (int)d0[c];
				if (diff < -2 || diff > 2)
					return 0;
			}
		}
	}

	if (rtex)
		return 0;

	col[0] = dif[0];
	col[1] = dif[1];
	col[2] = dif[2];
	col[3] = dif[3];
	if (d->fs.nstages > 0) {
		const GfxStage *s0 = &d->fs.st[0];
		float a1[4], a2[4];
		vr_fade_eval_arg(s0->ca1, dif, d->u.tfactor, a1);
		vr_fade_eval_arg(s0->ca2, dif, d->u.tfactor, a2);
		if (s0->cop == 2) {
			col[0] = a1[0];
			col[1] = a1[1];
			col[2] = a1[2];
		} else if (s0->cop == 3) {
			col[0] = a2[0];
			col[1] = a2[1];
			col[2] = a2[2];
		} else if (s0->cop == 4 || s0->cop == 5 || s0->cop == 6) {
			float k = (s0->cop == 5) ? 2.0f :
				  (s0->cop == 6) ? 4.0f :
						   1.0f;
			for (int c = 0; c < 3; ++c) {
				float v = a1[c] * a2[c] * k;
				col[c] = v > 1.0f ? 1.0f : v;
			}
		}
		vr_fade_eval_arg(s0->aa1, dif, d->u.tfactor, a1);
		vr_fade_eval_arg(s0->aa2, dif, d->u.tfactor, a2);
		if (s0->aop == 2) {
			col[3] = a1[3];
		} else if (s0->aop == 3) {
			col[3] = a2[3];
		} else if (s0->aop == 4 || s0->aop == 5 || s0->aop == 6) {
			float k = (s0->aop == 5) ? 2.0f :
				  (s0->aop == 6) ? 4.0f :
						   1.0f;
			float v = a1[3] * a2[3] * k;
			col[3] = v > 1.0f ? 1.0f : v;
		}
	}

	bsrc = d->pipe.src;
	bdst = d->pipe.dst;
	if (bsrc == 12) {
		bsrc = 5;
		bdst = 6;
	} else if (bsrc == 13) {
		bsrc = 6;
		bdst = 5;
	}
	if (!d->pipe.blend) {
		fa = 1.0f;
		is_add = 0;
	} else if (d->pipe.op <= 1 && bsrc == 5 && bdst == 6) {
		fa = col[3];
		is_add = 0;
	} else if (d->pipe.op <= 1 && bsrc == 6 && bdst == 5) {
		fa = 1.0f - col[3];
		is_add = 0;
	} else if (d->pipe.op <= 1 && bsrc == 1 && bdst == 6) {
		col[0] = 0.0f;
		col[1] = 0.0f;
		col[2] = 0.0f;
		fa = col[3];
		is_add = 0;
	} else if (d->pipe.op <= 1 && bsrc == 2 && bdst == 6 &&
		   col[0] <= 0.02f && col[1] <= 0.02f && col[2] <= 0.02f) {
		col[0] = 0.0f;
		col[1] = 0.0f;
		col[2] = 0.0f;
		fa = col[3];
		is_add = 0;
	} else if (d->pipe.op == 3 && (bsrc == 5 || bsrc == 2) && bdst == 2) {
		float m = fmaxf(col[0], fmaxf(col[1], col[2]));
		fa = (bsrc == 2) ? m : m * col[3];
		col[0] = 0.0f;
		col[1] = 0.0f;
		col[2] = 0.0f;
		is_add = 0;
	} else if (d->pipe.op <= 1 && (bsrc == 5 || bsrc == 2) && bdst == 2) {
		fa = (bsrc == 2) ? 1.0f : col[3];
		is_add = 1;
	} else {
		return 0;
	}

	if (fa <= 0.002f)
		return 1;
	if (fa > 1.0f)
		fa = 1.0f;

	if (is_add && g_vr_vk.fade_serial == g_serial && !g_vr_vk.fade_add) {
		return 1;
	}

	if (g_vr_vk.fade_serial == g_serial && !is_add && !g_vr_vk.fade_add) {
		float out_a = fa + g_vr_vk.fade_a * (1.0f - fa);
		if (out_a > 1e-4f) {
			for (int c = 0; c < 3; ++c)
				g_vr_vk.fade_rgb[c] =
					(col[c] * fa + g_vr_vk.fade_rgb[c] *
							       g_vr_vk.fade_a *
							       (1.0f - fa)) /
					out_a;
			g_vr_vk.fade_a = out_a;
		}
	} else {
		g_vr_vk.fade_serial = g_serial;
		g_vr_vk.fade_rgb[0] = col[0];
		g_vr_vk.fade_rgb[1] = col[1];
		g_vr_vk.fade_rgb[2] = col[2];
		g_vr_vk.fade_a = fa;
		g_vr_vk.fade_add = is_add;
	}
	return 1;
}

static int vr_try_sample_flat_rgb(const GfxDraw *d, float rgb[3])
{
	uint32_t ds = d->vs.el[GFX_R_DIFFUSE].stream;
	int32_t doff = d->u.offset[GFX_R_DIFFUSE];
	int32_t stride = (ds < GFX_NSTREAMS) ? d->u.stride[ds] : 0;
	const uint8_t *src = NULL;
	const uint8_t *d0;
	uint32_t nv = 0, chk;

	if (ds >= GFX_NSTREAMS || stride < 4 || doff < 0 || doff + 4 > stride)
		return 0;
	if (d->data[ds] && d->size[ds] >= (uint32_t)stride) {
		src = (const uint8_t *)d->data[ds];
		nv = d->size[ds] / (uint32_t)stride;
	} else if (d->buf[ds] && d->buf[ds]->p) {
		size_t boff = (size_t)d->buf_off[ds];
		size_t bsz = d->buf[ds]->size;

		if (bsz > boff) {
			size_t tot = (bsz - boff) / (size_t)stride;

			if (d->vertex_start < tot) {
				size_t vo = (size_t)d->vertex_start *
					    (size_t)stride;

				src = (const uint8_t *)d->buf[ds]->p + boff +
				      vo;
				nv = (uint32_t)(tot - d->vertex_start);
			}
		}
	}
	if (!src || nv < 1 || d->indices || d->ibuf)
		return 0;
	d0 = src + (size_t)doff;
	chk = nv < 4 ? nv : 4;
	for (uint32_t i = 1; i < chk; ++i) {
		const uint8_t *di =
			src + (size_t)i * (size_t)stride + (size_t)doff;

		for (int c = 0; c < 3; ++c) {
			int df = (int)di[c] - (int)d0[c];

			if (df < -2 || df > 2)
				return 0;
		}
	}
	rgb[0] = (float)d0[2] / 255.0f;
	rgb[1] = (float)d0[1] / 255.0f;
	rgb[2] = (float)d0[0] / 255.0f;
	return 1;
}

static int vr_vk_intercept_world_blit(const GfxDraw *d)
{
	VkCommandBuffer cb;
	VkClearColorValue zero = { { 0.0f, 0.0f, 0.0f, 0.0f } };
	VkImageSubresourceRange sr = { VK_IMAGE_ASPECT_COLOR_BIT, 0, 1, 0, 1 };

	if (!xi_vr_state()->active || !xi_vr_state()->session_running)
		return 0;
	if (g_vr_vk.stereo_drawn_serial != g_serial &&
	    g_vr_vk.world_frame_serial != g_serial)
		return 0;
	if (!g_vr_vk.scene_rt || !g_rt || g_rt == g_vr_vk.scene_rt)
		return 0;
	if (!d->vs.rhw || d->tex[0] != g_vr_vk.scene_rt ||
	    !vr_draw_reads_texture(d))
		return 0;
	if (g_rt->w < 640 || g_rt->h < 360)
		return 0;

	g_vr_vk.ui_rt = g_rt;

	if (d->fs.nstages > 0) {
		const GfxStage *s0 = &d->fs.st[0];
		uint8_t cop = s0->cop;
		if (cop == 4 || cop == 5 || cop == 6) {
			uint8_t a1 = s0->ca1 & 0xFu;
			uint8_t a2 = s0->ca2 & 0xFu;
			int use_dif = (a1 == 0 || a2 == 0);
			int use_tf = (a1 == 3 || a2 == 3);
			if (use_dif || use_tf) {
				float gain_k = (cop == 5) ? 2.0f :
					       (cop == 6) ? 4.0f :
							    1.0f;
				float rgb[3] = { 1.0f, 1.0f, 1.0f };
				int ok = 0;
				if (use_tf) {
					rgb[0] = d->u.tfactor[0];
					rgb[1] = d->u.tfactor[1];
					rgb[2] = d->u.tfactor[2];
					ok = 1;
				} else if (d->vs.el[GFX_R_DIFFUSE].used) {
					ok = vr_try_sample_flat_rgb(d, rgb);
				}
				if (ok) {
					float m = fmaxf(rgb[0],
							fmaxf(rgb[1], rgb[2]));
					float g = m * gain_k;
					if (g < 0.96f) {
						float da = 1.0f - g;
						if (da < 0.0f)
							da = 0.0f;
						else if (da > 1.0f)
							da = 1.0f;
						g_vr_vk.fade_serial = g_serial;
						g_vr_vk.fade_rgb[0] = 0.0f;
						g_vr_vk.fade_rgb[1] = 0.0f;
						g_vr_vk.fade_rgb[2] = 0.0f;
						g_vr_vk.fade_a = da;
						g_vr_vk.fade_add = 0;
					}
				}
			}
		}
	}

	/* Clear backbuffer once/frame to transparent for 2D UI panel. */
	if (g_vr_vk.ui_cleared_serial != g_serial) {
		g_vr_vk.ui_cleared_serial = g_serial;
		flush_pass();
		cb = cmd();
		tex_transition(cb, g_rt, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL,
			       VK_PIPELINE_STAGE_2_TRANSFER_BIT,
			       VK_ACCESS_2_TRANSFER_WRITE_BIT);
		vkCmdClearColorImage(cb, g_rt->img,
				     VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL,
				     &zero, 1, &sr);
		tex_transition(cb, g_rt, VR_IMG_COLOR_ATT,
			       VK_PIPELINE_STAGE_2_COLOR_ATTACHMENT_OUTPUT_BIT,
			       VK_ACCESS_2_COLOR_ATTACHMENT_WRITE_BIT);
	}
	return 1;
}

static void vr_vk_capture_scene(GfxTex *color, const GfxScene *s)
{
	if (!xi_vr_state()->active || !xi_vr_state()->session_running || !color)
		return;
	if (!vr_vk_init())
		return;

	g_vr_vk.scene_rt = color;
	g_vr_vk.world_frame_serial = g_serial;

	if (s && s->sun_dir[3] > 0.5f) {
		float cam_pos[3] = { -s->view[12], -s->view[13], -s->view[14] };
		g_vr_vk.sm.mode = xi_vr_state()->cfg.vr_shadow_mode;
		g_vr_vk.sm.alpha =
			(float)xi_vr_state()->cfg.vr_shadow_alpha_pct * 0.01f;
		vr_sm_advance_static(&g_vr_vk.sm, s->sun_dir, cam_pos,
				     1.0f / 72.0f);
	}
}

static void vr_vk_actor_mv_bbox(const float pos[3], const float vp[16],
				uint32_t eye_w, uint32_t eye_h, int *in_front,
				int *behind, float *amn_x, float *amn_y,
				float *amx_x, float *amx_y)
{
	for (int cx = 0; cx < 2; ++cx) {
		for (int cy = 0; cy < 2; ++cy) {
			for (int cz = 0; cz < 2; ++cz) {
				float wx = pos[0] + (cx ? 2.5f : -2.5f);
				float wy = pos[1] + (cy ? 3.0f : -3.0f);
				float wz = pos[2] + (cz ? 2.5f : -2.5f);
				float cw = wx * vp[3] + wy * vp[7] +
					   wz * vp[11] + vp[15];
				float chx, chy, px, py;

				if (cw <= 0.1f) {
					(*behind)++;
					continue;
				}
				(*in_front)++;
				chx = wx * vp[0] + wy * vp[4] + wz * vp[8] +
				      vp[12];
				chy = wx * vp[1] + wy * vp[5] + wz * vp[9] +
				      vp[13];
				px = ((chx / cw) * 0.5f + 0.5f) * (float)eye_w;
				py = (0.5f - (chy / cw) * 0.5f) * (float)eye_h;
				if (px < *amn_x)
					*amn_x = px;
				if (px > *amx_x)
					*amx_x = px;
				if (py < *amn_y)
					*amn_y = py;
				if (py > *amx_y)
					*amx_y = py;
			}
		}
	}
}

static void vr_vk_mv_begin_rendering(VkCommandBuffer cb, VkRenderingInfo *ri,
				     const struct xi_vr_runtime_state *st,
				     int e)
{
	VkRenderingFragmentShadingRateAttachmentInfoKHR mv_fsr_ai = {
		VR_ST_FSR_ATT
	};

	if (g_has_fsr && vr_vk_effective_foveation(st) > 0 &&
	    g_vr_vk.vrs_ready && g_vr_vk.vrs_view[e]) {
		VkExtent2D fsz = { g_fsr_tx, g_fsr_ty };

		mv_fsr_ai.imageView = g_vr_vk.vrs_view[e];
		mv_fsr_ai.imageLayout = VR_IMG_FSR_OPT;
		mv_fsr_ai.shadingRateAttachmentTexelSize = fsz;
		mv_fsr_ai.pNext = ri->pNext;
		ri->pNext = &mv_fsr_ai;
	}
	vkCmdBeginRendering(cb, ri);
}

static void vr_vk_draw_mv_items(VkCommandBuffer cb, int e, VkBuffer *last_vb,
				VkBuffer *last_ib, int *last_topo)
{
	for (uint32_t i = 0; i < g_vr_vk.mv_item_count; ++i) {
		uint32_t c_off = g_vr_vk.mv_items[i].curr_pal_off;
		uint32_t p_off = g_vr_vk.mv_items[i].prev_pal_off;
		uint32_t mirror = g_vr_vk.mv_items[i].mirror;
		uint32_t pc[4] = { c_off, p_off, mirror, 0u };
		int strip = (g_vr_vk.mv_items[i].prim == GFX_TRIANGLESTRIP);
		uint32_t cnt = g_vr_vk.mv_items[i].count;
		uint32_t icount = strip ? (cnt + 2u) : (cnt * 3u);
		VkBuffer vb = g_vr_vk.mv_items[i].vb->b;
		VkBuffer ib = g_vr_vk.mv_items[i].ib->b;
		VkIndexType it = g_vr_vk.mv_items[i].index_size == 2 ?
					 VK_INDEX_TYPE_UINT16 :
					 VK_INDEX_TYPE_UINT32;

		if (vb != *last_vb) {
			VkDescriptorBufferInfo bi_v = { vb, 0, VK_WHOLE_SIZE };
			VkWriteDescriptorSet wv = { VR_ST_WRITE_DS };

			wv.dstBinding = 0;
			wv.descriptorCount = 1;
			wv.descriptorType = VR_DT_SSBO;
			wv.pBufferInfo = &bi_v;
			p_push(cb, VR_BP_GFX, g_vr_vk.pl_char_mv, 0, 1, &wv);
			*last_vb = vb;
		}
		if (ib != *last_ib) {
			vkCmdBindIndexBuffer(cb, ib, 0, it);
			*last_ib = ib;
		}
		if (strip != *last_topo) {
			vkCmdSetPrimitiveTopology(cb, strip ? VR_PRIM_STRIP :
							      VR_PRIM_LIST);
			*last_topo = strip;
		}
		vkCmdPushConstants(cb, g_vr_vk.pl_char_mv,
				   VK_SHADER_STAGE_VERTEX_BIT, 0, sizeof(pc),
				   pc);
		vkCmdDrawIndexed(cb, icount, 1, g_vr_vk.mv_items[i].first, 0,
				 0);
		if (e == 0)
			g_vr_vk.frame_mv_draws++;
	}
}

static void
vr_vk_present_taa(VkCommandBuffer cb, const struct xi_vr_runtime_state *st,
		  VkImage eye_img, VrScEyeViews *eye_views, uint32_t eye_w,
		  uint32_t eye_h, int hist_prev, int hist_curr, int eye_is_srgb,
		  float sharp, const float ov_rect[2][4],
		  const int eye_has_ov[2], int has_fade, const float fade_pc[4])
{
	/* Compute per-eye FP64 reprojection matrices on CPU */
	static const double u2c[16] = {
		2.0, 0.0, 0.0, 0.0, 0.0,  -2.0, 0.0, 0.0,
		0.0, 0.0, 1.0, 0.0, -1.0, 1.0,	0.0, 1.0,
	};
	static const double c2u[16] = {
		0.5, 0.0, 0.0, 0.0, 0.0, -0.5, 0.0, 0.0,
		0.0, 0.0, 1.0, 0.0, 0.5, 0.5,  0.0, 1.0,
	};
	float reproj_f[2][16];
	float prev_vp_plain_f[2][16];
	int reset = (!g_vr_vk.hist_valid || !g_vr_vk.has_prev_vp);
	for (int v = 0; v < 2; ++v) {
		float pv[16], pp[16];
		for (int k = 0; k < 16; ++k) {
			pv[k] = (float)g_vr_vk.prev_eye_view[v][k];
			pp[k] = (float)g_vr_vk.prev_eye_proj_plain[v][k];
		}
		vr_fmat4_mul(prev_vp_plain_f[v], pv, pp);
	}
	if (g_vr_vk.hist[hist_prev].layout == VK_IMAGE_LAYOUT_UNDEFINED) {
		vr_barrier(cb, g_vr_vk.hist[hist_prev].img,
			   VK_IMAGE_LAYOUT_UNDEFINED, VR_IMG_SHADER_RO, 2);
		g_vr_vk.hist[hist_prev].layout = VR_IMG_SHADER_RO;
	}
	tex_transition(cb, g_vr_vk.eye_ds[0], VR_IMG_DS_RO,
		       VK_PIPELINE_STAGE_2_FRAGMENT_SHADER_BIT,
		       VK_ACCESS_2_SHADER_SAMPLED_READ_BIT);
	tex_transition(cb, g_vr_vk.eye_ds[1], VR_IMG_DS_RO,
		       VK_PIPELINE_STAGE_2_FRAGMENT_SHADER_BIT,
		       VK_ACCESS_2_SHADER_SAMPLED_READ_BIT);
	for (int v = 0; v < 2; ++v) {
		float eye_view_f[16];
		const float *eye_proj_f;
		double vm[16], pm[16], inv_v[16], inv_p[16], delta_v[16],
			t1[16], t2[16], t3[16], rep[16];
		if (g_vr_vk.main_world_serial == g_serial) {
			memcpy(eye_view_f, g_vr_vk.main_eye_view[v], 64);
			eye_proj_f = g_vr_vk.main_eye_proj_plain[v];
		} else {
			if (g_vr_vk.has_ref_view)
				vr_fmat4_mul(eye_view_f, g_vr_vk.ref_view,
					     g_vr_vk.vfc[v]);
			else
				memcpy(eye_view_f, g_vr_vk.vfc[v], 64);
			eye_proj_f = g_vr_vk.eye_proj_plain[v];
		}
		for (int k = 0; k < 16; ++k) {
			vm[k] = (double)eye_view_f[k];
			pm[k] = (double)eye_proj_f[k];
		}
		if (!reset && vr_dmat4_inv(inv_v, vm) &&
		    vr_dmat4_inv(inv_p, pm)) {
			double d2;
			vr_dmat4_mul(delta_v, inv_v, g_vr_vk.prev_eye_view[v]);
			d2 = delta_v[12] * delta_v[12] +
			     delta_v[13] * delta_v[13] +
			     delta_v[14] * delta_v[14];
			if (v == 0)
				g_vr_vk.last_taa_d2 = d2;
			if (d2 > 25.0)
				reset = 1;
			vr_dmat4_mul(t1, u2c, inv_p);
			vr_dmat4_mul(t2, t1, delta_v);
			vr_dmat4_mul(t3, t2, g_vr_vk.prev_eye_proj_plain[v]);
			vr_dmat4_mul(rep, t3, c2u);
			for (int k = 0; k < 16; ++k)
				reproj_f[v][k] = (float)rep[k];
			if (v == 0) {
				double cx = 0.5 * rep[0] + 0.5 * rep[4] +
					    0.95 * rep[8] + rep[12];
				double cy = 0.5 * rep[1] + 0.5 * rep[5] +
					    0.95 * rep[9] + rep[13];
				double cw = 0.5 * rep[3] + 0.5 * rep[7] +
					    0.95 * rep[11] + rep[15];
				if (fabs(cw) > 1e-6) {
					g_vr_vk.last_rep_dx_px =
						(float)((cx / cw - 0.5) *
							(double)eye_w);
					g_vr_vk.last_rep_dy_px =
						(float)((cy / cw - 0.5) *
							(double)eye_h);
				}
			}
		} else {
			memset(reproj_f[v], 0, sizeof reproj_f[v]);
			reproj_f[v][0] = reproj_f[v][5] = reproj_f[v][10] =
				reproj_f[v][15] = 1.0f;
			reset = 1;
		}
		memcpy(g_vr_vk.prev_eye_view[v], vm, sizeof vm);
		memcpy(g_vr_vk.prev_eye_proj_plain[v], pm, sizeof pm);
	}
	g_vr_vk.last_taa_reset = reset;
	g_vr_vk.has_prev_vp = 1;

	/* Optional per-actor GPU-skinned motion vector pass */
	int has_motion = 0;
	int eye_has_mv[2] = { 0, 0 };
	float mv_rect[2][4] = {
		{ 0.0f, 0.0f, -1.0f, -1.0f },
		{ 0.0f, 0.0f, -1.0f, -1.0f },
	};
	VkRect2D mv_area[2];
	memset(mv_area, 0, sizeof mv_area);
	g_vr_vk.frame_mv_draws = 0;
	if (!reset && g_vr_vk.mv_item_count > 0 && g_vr_vk.mv_pal_n > 0 &&
	    g_vr_vk.pipe_char_mv && g_vr_vk.eye_motion.img) {
		float mv_eye_v[2][16];
		const float *mv_eye_pp[2];
		for (int e = 0; e < 2; ++e) {
			float curr_vp_plain[16];
			uint8_t seen[256];
			int full_eye = 0;
			float min_x = 1e9f, min_y = 1e9f;
			float max_x = -1e9f, max_y = -1e9f;
			memset(seen, 0, sizeof seen);
			if (g_vr_vk.main_world_serial == g_serial) {
				memcpy(mv_eye_v[e], g_vr_vk.main_eye_view[e],
				       64);
				mv_eye_pp[e] = g_vr_vk.main_eye_proj_plain[e];
			} else {
				if (g_vr_vk.has_ref_view)
					vr_fmat4_mul(mv_eye_v[e],
						     g_vr_vk.ref_view,
						     g_vr_vk.vfc[e]);
				else
					memcpy(mv_eye_v[e], g_vr_vk.vfc[e], 64);
				mv_eye_pp[e] = g_vr_vk.eye_proj_plain[e];
			}
			vr_fmat4_mul(curr_vp_plain, mv_eye_v[e], mv_eye_pp[e]);
			for (uint32_t i = 0;
			     i < g_vr_vk.mv_item_count && !full_eye; ++i) {
				uint32_t a = g_vr_vk.mv_items[i].actor_idx;
				int npos = 1;
				float pos[2][3];
				if (a >= 256u || seen[a])
					continue;
				seen[a] = 1;
				memcpy(pos[0],
				       g_vr_vk.actor_cache[a].curr_world_pos,
				       12u);
				{
					float pdx = g_vr_vk.actor_cache[a]
							    .curr_world_pos[0] -
						    g_vr_vk.actor_cache[a]
							    .prev_world_pos[0];
					float pdy = g_vr_vk.actor_cache[a]
							    .curr_world_pos[1] -
						    g_vr_vk.actor_cache[a]
							    .prev_world_pos[1];
					float pdz = g_vr_vk.actor_cache[a]
							    .curr_world_pos[2] -
						    g_vr_vk.actor_cache[a]
							    .prev_world_pos[2];
					if (pdx * pdx + pdy * pdy + pdz * pdz >
					    0.0025f) {
						memcpy(pos[1],
						       g_vr_vk.actor_cache[a]
							       .prev_world_pos,
						       12u);
						npos = 2;
					}
				}
				for (int pi = 0; pi < npos && !full_eye; ++pi) {
					int in_front = 0;
					int behind = 0;
					float amn_x = 1e9f, amn_y = 1e9f;
					float amx_x = -1e9f, amx_y = -1e9f;
					vr_vk_actor_mv_bbox(
						pos[pi], curr_vp_plain, eye_w,
						eye_h, &in_front, &behind,
						&amn_x, &amn_y, &amx_x, &amx_y);
					if (in_front == 0)
						continue;
					if (behind > 0) {
						full_eye = 1;
						break;
					}
					if (amn_x < min_x)
						min_x = amn_x;
					if (amx_x > max_x)
						max_x = amx_x;
					if (amn_y < min_y)
						min_y = amn_y;
					if (amx_y > max_y)
						max_y = amx_y;
				}
			}
			if (full_eye) {
				mv_area[e].offset.x = 0;
				mv_area[e].offset.y = 0;
				mv_area[e].extent.width = eye_w;
				mv_area[e].extent.height = eye_h;
				mv_rect[e][0] = 0.0f;
				mv_rect[e][1] = 0.0f;
				mv_rect[e][2] = (float)(eye_w - 1u);
				mv_rect[e][3] = (float)(eye_h - 1u);
				eye_has_mv[e] = 1;
			} else if (max_x >= min_x && max_y >= min_y) {
				int32_t x0 = ((int32_t)floorf(min_x - 4.0f)) &
					     ~31;
				int32_t y0 = ((int32_t)floorf(min_y - 4.0f)) &
					     ~31;
				int32_t x1 =
					((int32_t)ceilf(max_x + 4.0f) + 31) &
					~31;
				int32_t y1 =
					((int32_t)ceilf(max_y + 4.0f) + 31) &
					~31;
				if (x0 < 0)
					x0 = 0;
				if (y0 < 0)
					y0 = 0;
				if (x1 > (int32_t)eye_w)
					x1 = (int32_t)eye_w;
				if (y1 > (int32_t)eye_h)
					y1 = (int32_t)eye_h;
				if (x1 > x0 && y1 > y0) {
					mv_area[e].offset.x = x0;
					mv_area[e].offset.y = y0;
					mv_area[e].extent.width =
						(uint32_t)(x1 - x0);
					mv_area[e].extent.height =
						(uint32_t)(y1 - y0);
					mv_rect[e][0] = (float)x0;
					mv_rect[e][1] = (float)y0;
					mv_rect[e][2] = (float)(x1 - 1);
					mv_rect[e][3] = (float)(y1 - 1);
					eye_has_mv[e] = 1;
				}
			}
		}
		if (eye_has_mv[0] || eye_has_mv[1]) {
			VkBuffer cbuf = VK_NULL_HANDLE, pbuf = VK_NULL_HANDLE;
			VkDeviceSize coff = 0, poff = 0;
			size_t pbytes = (size_t)g_vr_vk.mv_pal_n * 64u;
			void *cm = ring(pbytes, 16, &cbuf, &coff);
			void *pm = ring(pbytes, 16, &pbuf, &poff);
			if (cm && pm) {
				VkViewport mvp = { 0,
						   (float)eye_h,
						   (float)eye_w,
						   -(float)eye_h,
						   0,
						   1 };
				memcpy(cm, g_vr_vk.mv_curr_pal, pbytes);
				memcpy(pm, g_vr_vk.mv_prev_pal, pbytes);
				vr_barrier(cb, g_vr_vk.eye_motion.img,
					   g_vr_vk.eye_motion.layout,
					   VR_IMG_COLOR_ATT, 2);
				vkCmdSetViewport(cb, 0, 1, &mvp);
				vkCmdSetDepthBias(cb, -16.0f, 0.0f, -1.0f);
				vkCmdBindPipeline(
					cb, VK_PIPELINE_BIND_POINT_GRAPHICS,
					g_vr_vk.pipe_char_mv);
				for (int e = 0; e < 2; ++e) {
					struct {
						float curr_wvp_jit[16];
						float curr_wvp_plain[16];
						float prev_wvp_plain[16];
						float size_params[4];
					} ubo;
					VkBuffer ubuf = VK_NULL_HANDLE;
					VkDeviceSize uoff = 0;
					void *um;
					VkRenderingAttachmentInfo ca = {
						VR_ST_RENDER_ATT
					};
					VkRenderingAttachmentInfo da = {
						VR_ST_RENDER_ATT
					};
					VkRenderingInfo ri = {
						VK_STRUCTURE_TYPE_RENDERING_INFO
					};
					VkBuffer last_vb = VK_NULL_HANDLE;
					VkBuffer last_ib = VK_NULL_HANDLE;
					int last_topo = -1;

					if (!eye_has_mv[e])
						continue;
					vr_fmat4_mul(ubo.curr_wvp_jit,
						     mv_eye_v[e],
						     g_vr_vk.eye_proj[e]);
					vr_fmat4_mul(ubo.curr_wvp_plain,
						     mv_eye_v[e], mv_eye_pp[e]);
					memcpy(ubo.prev_wvp_plain,
					       prev_vp_plain_f[e], 64u);
					ubo.size_params[0] = (float)eye_w;
					ubo.size_params[1] = (float)eye_h;
					ubo.size_params[2] =
						1.0f / (float)eye_w;
					ubo.size_params[3] =
						1.0f / (float)eye_h;
					um = ring_ubo(sizeof ubo, sizeof ubo,
						      &ubuf, &uoff);
					if (!um)
						break;
					memcpy(um, &ubo, sizeof ubo);

					vkCmdSetScissor(cb, 0, 1, &mv_area[e]);
					{
						VkImageView lv =
							g_vr_vk.eye_motion
								.layer_view[e];

						ca.imageView = lv;
					}
					ca.imageLayout = VR_IMG_COLOR_ATT;
					ca.loadOp = VK_ATTACHMENT_LOAD_OP_CLEAR;
					ca.storeOp =
						VK_ATTACHMENT_STORE_OP_STORE;
					ca.clearValue.color.float32[0] = 0.0f;
					ca.clearValue.color.float32[1] = 0.0f;
					da.imageView = g_vr_vk.eye_ds[e]->view;
					da.imageLayout = VR_IMG_DS_RO;
					da.loadOp = VK_ATTACHMENT_LOAD_OP_LOAD;
					da.storeOp =
						VK_ATTACHMENT_STORE_OP_NONE;
					ri.renderArea = mv_area[e];
					ri.layerCount = 1;
					ri.colorAttachmentCount = 1;
					ri.pColorAttachments = &ca;
					ri.pDepthAttachment = &da;
					vr_vk_mv_begin_rendering(cb, &ri, st,
								 e);
					{
						VkDescriptorBufferInfo bi_c = {
							cbuf, coff, pbytes
						};
						VkDescriptorBufferInfo bi_p = {
							pbuf, poff, pbytes
						};
						VkDescriptorBufferInfo bi_u = {
							ubuf, uoff, sizeof ubo
						};
						VkWriteDescriptorSet w[3] = {
							{ VR_ST_WRITE_DS },
							{ VR_ST_WRITE_DS },
							{ VR_ST_WRITE_DS },
						};
						w[0].dstBinding = 1;
						w[0].descriptorCount = 1;
						w[0].descriptorType =
							VR_DT_SSBO;
						w[0].pBufferInfo = &bi_c;
						w[1].dstBinding = 2;
						w[1].descriptorCount = 1;
						w[1].descriptorType =
							VR_DT_SSBO;
						w[1].pBufferInfo = &bi_p;
						w[2].dstBinding = 3;
						w[2].descriptorCount = 1;
						w[2].descriptorType = VR_DT_UBO;
						w[2].pBufferInfo = &bi_u;
						p_push(cb, VR_BP_GFX,
						       g_vr_vk.pl_char_mv, 0, 3,
						       w);
					}
					vr_vk_draw_mv_items(cb, e, &last_vb,
							    &last_ib,
							    &last_topo);
					vkCmdEndRendering(cb);
				}
				vr_barrier(cb, g_vr_vk.eye_motion.img,
					   VR_IMG_COLOR_ATT, VR_IMG_SHADER_RO,
					   2);
				g_vr_vk.eye_motion.layout = VR_IMG_SHADER_RO;
				has_motion = 1;
			}
		}
	}

	if (sharp <= 0.001f && !has_fade) {
		/* 1-pass MRT TAA: write hist[curr] and eye_img together. */
		VkViewport vp = { 0, 0, (float)eye_w, (float)eye_h, 0, 1 };
		VkRect2D sc = { { 0, 0 }, { eye_w, eye_h } };
		vr_barrier(cb, g_vr_vk.hist[hist_curr].img,
			   g_vr_vk.hist[hist_curr].layout, VR_IMG_COLOR_ATT, 2);
		vr_barrier(cb, eye_img, VK_IMAGE_LAYOUT_UNDEFINED,
			   VR_IMG_COLOR_ATT, 2);
		vkCmdSetViewport(cb, 0, 1, &vp);
		vkCmdSetScissor(cb, 0, 1, &sc);
		vkCmdBindPipeline(cb, VK_PIPELINE_BIND_POINT_GRAPHICS,
				  g_vr_vk.pipe_taa_direct);
		for (int e = 0; e < 2; ++e) {
			VrTaaDirectPC pc;
			int flags = (eye_is_srgb ? 1 : 0) |
				    (eye_has_ov[e] ? 2 : 0);
			VkImageView ov_view =
				eye_has_ov[e] ?
					g_vr_vk.eye_overlay_rt[e]->view :
					g_dummy2d->view;
			VkImageView mv_view =
				has_motion ? g_vr_vk.eye_motion.layer_view[e] :
					     g_dummy2d->view;
			VkDescriptorImageInfo ii[5] = {
				{ g_near_samp, g_vr_vk.eye_rt[e]->view,
				  VR_IMG_SHADER_RO },
				{ g_near_samp, g_vr_vk.eye_ds[e]->view,
				  VR_IMG_DS_RO },
				{ g_lin_samp,
				  g_vr_vk.hist[hist_prev].layer_view[e],
				  VR_IMG_SHADER_RO },
				{ g_near_samp, ov_view, VR_IMG_SHADER_RO },
				{ g_near_samp, mv_view, VR_IMG_SHADER_RO },
			};
			VkWriteDescriptorSet w[5] = {
				{ VR_ST_WRITE_DS }, { VR_ST_WRITE_DS },
				{ VR_ST_WRITE_DS }, { VR_ST_WRITE_DS },
				{ VR_ST_WRITE_DS },
			};
			VkRenderingAttachmentInfo ca[2] = {
				{ VR_ST_RENDER_ATT },
				{ VR_ST_RENDER_ATT },
			};
			VkRenderingInfo ri = {
				VK_STRUCTURE_TYPE_RENDERING_INFO
			};

			memcpy(pc.reproj, reproj_f[e], sizeof pc.reproj);
			pc.screen_inv[0] = 1.0f / (float)eye_w;
			pc.screen_inv[1] = 1.0f / (float)eye_h;
			pc.screen_inv[2] = (float)eye_w;
			pc.screen_inv[3] = (float)eye_h;
			pc.params[0] = (float)flags;
			pc.params[1] = 0.10f;
			pc.params[2] = reset ? 1.0f : 0.0f;
			pc.params[3] = (has_motion && eye_has_mv[e]) ? 1.0f :
								       0.0f;
			memcpy(pc.ov_rect, ov_rect[e], sizeof pc.ov_rect);
			memcpy(pc.mv_rect, mv_rect[e], sizeof pc.mv_rect);

			ca[0].imageView = g_vr_vk.hist[hist_curr].layer_view[e];
			ca[0].imageLayout = VR_IMG_COLOR_ATT;
			ca[0].loadOp = VK_ATTACHMENT_LOAD_OP_DONT_CARE;
			ca[0].storeOp = VK_ATTACHMENT_STORE_OP_STORE;
			ca[1].imageView = eye_views->layer_view[e];
			ca[1].imageLayout = VR_IMG_COLOR_ATT;
			ca[1].loadOp = VK_ATTACHMENT_LOAD_OP_DONT_CARE;
			ca[1].storeOp = VK_ATTACHMENT_STORE_OP_STORE;
			ri.renderArea.extent.width = eye_w;
			ri.renderArea.extent.height = eye_h;
			ri.layerCount = 1;
			ri.colorAttachmentCount = 2;
			ri.pColorAttachments = ca;
			VkRenderingFragmentShadingRateAttachmentInfoKHR
				taa_fsr_ai = { VR_ST_FSR_ATT };
			if (g_has_fsr && vr_vk_effective_foveation(st) > 0 &&
			    st->cfg.vr_foveated_taa && !eye_has_ov[e] &&
			    g_vr_vk.vrs_ready && g_vr_vk.vrs_view[e]) {
				VkExtent2D fsz = { g_fsr_tx, g_fsr_ty };

				taa_fsr_ai.imageView = g_vr_vk.vrs_view[e];
				taa_fsr_ai.imageLayout = VR_IMG_FSR_OPT;
				taa_fsr_ai.shadingRateAttachmentTexelSize = fsz;
				taa_fsr_ai.pNext = ri.pNext;
				ri.pNext = &taa_fsr_ai;
			}
			vkCmdBeginRendering(cb, &ri);
			vkCmdPushConstants(cb, g_vr_vk.pl_taa_direct,
					   VK_SHADER_STAGE_FRAGMENT_BIT, 0,
					   sizeof pc, &pc);
			for (int i = 0; i < 5; ++i) {
				w[i].dstBinding = (uint32_t)i;
				w[i].descriptorCount = 1;
				w[i].descriptorType = VR_DT_SAMPLED_IMG;
				w[i].pImageInfo = &ii[i];
			}
			p_push(cb, VK_PIPELINE_BIND_POINT_GRAPHICS,
			       g_vr_vk.pl_taa_direct, 0, 5, w);
			vkCmdDraw(cb, 3, 1, 0, 0);
			vkCmdEndRendering(cb);
		}
		vr_barrier(cb, g_vr_vk.hist[hist_curr].img, VR_IMG_COLOR_ATT,
			   VR_IMG_SHADER_RO, 2);
		g_vr_vk.hist[hist_curr].layout = VR_IMG_SHADER_RO;
		g_vr_vk.hist_curr = hist_curr;
		g_vr_vk.hist_valid = 1;
		if (g_vr_vk.vr_ts_started_serial == g_serial &&
		    g_vr_vk.vr_ts_pool[g_frame]) {
			vkCmdWriteTimestamp(
				cb, VK_PIPELINE_STAGE_BOTTOM_OF_PIPE_BIT,
				g_vr_vk.vr_ts_pool[g_frame], 5);
		}
	} else {
		/* 2-pass single-layer per-eye TAA -> RCAS */
		VkViewport vp = { 0, 0, (float)eye_w, (float)eye_h, 0, 1 };
		VkRect2D sc = { { 0, 0 }, { eye_w, eye_h } };
		vr_barrier(cb, g_vr_vk.hist[hist_curr].img,
			   g_vr_vk.hist[hist_curr].layout, VR_IMG_COLOR_ATT, 2);
		vkCmdSetViewport(cb, 0, 1, &vp);
		vkCmdSetScissor(cb, 0, 1, &sc);
		vkCmdBindPipeline(cb, VK_PIPELINE_BIND_POINT_GRAPHICS,
				  g_vr_vk.pipe_taa);
		for (int e = 0; e < 2; ++e) {
			VrTaaPC pc;
			VkImageView mv_view =
				has_motion ? g_vr_vk.eye_motion.layer_view[e] :
					     g_dummy2d->view;
			VkDescriptorImageInfo ii[4] = {
				{ g_near_samp, g_vr_vk.eye_rt[e]->view,
				  VR_IMG_SHADER_RO },
				{ g_near_samp, g_vr_vk.eye_ds[e]->view,
				  VR_IMG_DS_RO },
				{ g_lin_samp,
				  g_vr_vk.hist[hist_prev].layer_view[e],
				  VR_IMG_SHADER_RO },
				{ g_near_samp, mv_view, VR_IMG_SHADER_RO },
			};
			VkWriteDescriptorSet w[4] = {
				{ VR_ST_WRITE_DS },
				{ VR_ST_WRITE_DS },
				{ VR_ST_WRITE_DS },
				{ VR_ST_WRITE_DS },
			};
			VkRenderingAttachmentInfo ca = { VR_ST_RENDER_ATT };
			VkRenderingInfo ri = {
				VK_STRUCTURE_TYPE_RENDERING_INFO
			};

			memcpy(pc.reproj, reproj_f[e], sizeof pc.reproj);
			pc.screen_inv[0] = 1.0f / (float)eye_w;
			pc.screen_inv[1] = 1.0f / (float)eye_h;
			pc.screen_inv[2] = (float)eye_w;
			pc.screen_inv[3] = (float)eye_h;
			pc.params[0] = 0.0f;
			pc.params[1] = 0.10f;
			pc.params[2] = reset ? 1.0f : 0.0f;
			pc.params[3] = (has_motion && eye_has_mv[e]) ? 1.0f :
								       0.0f;
			memcpy(pc.mv_rect, mv_rect[e], sizeof pc.mv_rect);
			{
				int eff = vr_vk_effective_foveation(st);
				float rf = (eff == 1) ? 0.52f :
					   (eff == 2) ? 0.42f :
							0.34f;
				pc.gaze_rad[0] = g_vr_vk.vrs_last_cx[e];
				pc.gaze_rad[1] = g_vr_vk.vrs_last_cy[e];
				pc.gaze_rad[2] =
					(eff > 0 && st->cfg.vr_foveated_taa &&
					 g_vr_vk.vrs_ready) ?
						(rf * rf) :
						0.0f;
				pc.gaze_rad[3] = 0.0f;
			}

			ca.imageView = g_vr_vk.hist[hist_curr].layer_view[e];
			ca.imageLayout = VR_IMG_COLOR_ATT;
			ca.loadOp = VK_ATTACHMENT_LOAD_OP_DONT_CARE;
			ca.storeOp = VK_ATTACHMENT_STORE_OP_STORE;
			ri.renderArea.extent.width = eye_w;
			ri.renderArea.extent.height = eye_h;
			ri.layerCount = 1;
			ri.colorAttachmentCount = 1;
			ri.pColorAttachments = &ca;
			VkRenderingFragmentShadingRateAttachmentInfoKHR
				taa_fsr_ai = { VR_ST_FSR_ATT };
			if (g_has_fsr && vr_vk_effective_foveation(st) > 0 &&
			    st->cfg.vr_foveated_taa && g_vr_vk.vrs_ready &&
			    g_vr_vk.vrs_view[e]) {
				VkExtent2D fsz = { g_fsr_tx, g_fsr_ty };

				taa_fsr_ai.imageView = g_vr_vk.vrs_view[e];
				taa_fsr_ai.imageLayout = VR_IMG_FSR_OPT;
				taa_fsr_ai.shadingRateAttachmentTexelSize = fsz;
				taa_fsr_ai.pNext = ri.pNext;
				ri.pNext = &taa_fsr_ai;
			}
			vkCmdBeginRendering(cb, &ri);
			vkCmdPushConstants(cb, g_vr_vk.pl_taa,
					   VK_SHADER_STAGE_FRAGMENT_BIT, 0,
					   sizeof pc, &pc);
			for (int i = 0; i < 4; ++i) {
				w[i].dstBinding = (uint32_t)i;
				w[i].descriptorCount = 1;
				w[i].descriptorType = VR_DT_SAMPLED_IMG;
				w[i].pImageInfo = &ii[i];
			}
			p_push(cb, VK_PIPELINE_BIND_POINT_GRAPHICS,
			       g_vr_vk.pl_taa, 0, 4, w);
			vkCmdDraw(cb, 3, 1, 0, 0);
			vkCmdEndRendering(cb);
		}
		vr_barrier(cb, g_vr_vk.hist[hist_curr].img, VR_IMG_COLOR_ATT,
			   VR_IMG_SHADER_RO, 2);
		g_vr_vk.hist[hist_curr].layout = VR_IMG_SHADER_RO;
		g_vr_vk.hist_curr = hist_curr;
		g_vr_vk.hist_valid = 1;

		if (g_vr_vk.vr_ts_started_serial == g_serial &&
		    g_vr_vk.vr_ts_pool[g_frame]) {
			vkCmdWriteTimestamp(
				cb, VK_PIPELINE_STAGE_BOTTOM_OF_PIPE_BIT,
				g_vr_vk.vr_ts_pool[g_frame], 5);
		}
		vr_barrier(cb, eye_img, VK_IMAGE_LAYOUT_UNDEFINED,
			   VR_IMG_COLOR_ATT, 2);
		if (g_vr_vk.pipe_rcas_mv && eye_views->array_view &&
		    g_vr_vk.hist[hist_curr].array_view) {
			VkRenderingAttachmentInfo ca = { VR_ST_RENDER_ATT };
			VkRenderingInfo ri = {
				VK_STRUCTURE_TYPE_RENDERING_INFO
			};
			int rcas_flags = (eye_is_srgb ? 1 : 0) |
					 (eye_has_ov[0] ? 2 : 0) |
					 (eye_has_ov[1] ? 4 : 0);
			int eff_r = vr_vk_effective_foveation(st);
			float rf_r = (eff_r == 1) ? 0.52f :
				     (eff_r == 2) ? 0.42f :
						    0.34f;
			float r2_r = (eff_r > 0 && g_vr_vk.vrs_ready) ?
					     (rf_r * rf_r) :
					     0.0f;
			float pc[24] = {
				1.0f / (float)eye_w,
				1.0f / (float)eye_h,
				sharp,
				(float)rcas_flags,
				ov_rect[0][0],
				ov_rect[0][1],
				ov_rect[0][2],
				ov_rect[0][3],
				ov_rect[1][0],
				ov_rect[1][1],
				ov_rect[1][2],
				ov_rect[1][3],
				g_vr_vk.vrs_last_cx[0],
				g_vr_vk.vrs_last_cy[0],
				r2_r,
				0.0f,
				g_vr_vk.vrs_last_cx[1],
				g_vr_vk.vrs_last_cy[1],
				r2_r,
				0.0f,
				fade_pc[0],
				fade_pc[1],
				fade_pc[2],
				fade_pc[3],
			};
			VkImageView ov0_view =
				eye_has_ov[0] ?
					g_vr_vk.eye_overlay_rt[0]->view :
					g_dummy2d->view;
			VkImageView ov1_view =
				eye_has_ov[1] ?
					g_vr_vk.eye_overlay_rt[1]->view :
					g_dummy2d->view;
			VkDescriptorImageInfo ii[3] = {
				{ g_lin_samp,
				  g_vr_vk.hist[hist_curr].array_view,
				  VR_IMG_SHADER_RO },
				{ g_near_samp, ov0_view, VR_IMG_SHADER_RO },
				{ g_near_samp, ov1_view, VR_IMG_SHADER_RO },
			};
			VkWriteDescriptorSet w[3] = {
				{ VR_ST_WRITE_DS },
				{ VR_ST_WRITE_DS },
				{ VR_ST_WRITE_DS },
			};

			vkCmdBindPipeline(cb, VK_PIPELINE_BIND_POINT_GRAPHICS,
					  g_vr_vk.pipe_rcas_mv);
			ca.imageView = eye_views->array_view;
			ca.imageLayout = VR_IMG_COLOR_ATT;
			ca.loadOp = VK_ATTACHMENT_LOAD_OP_DONT_CARE;
			ca.storeOp = VK_ATTACHMENT_STORE_OP_STORE;
			ri.renderArea.extent.width = eye_w;
			ri.renderArea.extent.height = eye_h;
			ri.layerCount = 1;
			ri.viewMask = 0x3u;
			ri.colorAttachmentCount = 1;
			ri.pColorAttachments = &ca;
			vkCmdBeginRendering(cb, &ri);
			vkCmdPushConstants(cb, g_vr_vk.pl_rcas_mv,
					   VK_SHADER_STAGE_FRAGMENT_BIT, 0,
					   sizeof pc, pc);
			for (int i = 0; i < 3; ++i) {
				w[i].dstBinding = (uint32_t)i;
				w[i].descriptorCount = 1;
				w[i].descriptorType = VR_DT_SAMPLED_IMG;
				w[i].pImageInfo = &ii[i];
			}
			p_push(cb, VK_PIPELINE_BIND_POINT_GRAPHICS,
			       g_vr_vk.pl_rcas_mv, 0, 3, w);
			vkCmdDraw(cb, 3, 1, 0, 0);
			vkCmdEndRendering(cb);
		} else {
			vkCmdBindPipeline(cb, VK_PIPELINE_BIND_POINT_GRAPHICS,
					  g_vr_vk.pipe_rcas);
			for (int e = 0; e < 2; ++e) {
				VkRenderingAttachmentInfo ca = {
					VR_ST_RENDER_ATT
				};
				VkRenderingInfo ri = {
					VK_STRUCTURE_TYPE_RENDERING_INFO
				};
				int rcas_flags = (eye_is_srgb ? 1 : 0) |
						 (eye_has_ov[e] ? 2 : 0);
				int eff_r = vr_vk_effective_foveation(st);
				float rf_r = (eff_r == 1) ? 0.52f :
					     (eff_r == 2) ? 0.42f :
							    0.34f;
				float r2_r = (eff_r > 0 && g_vr_vk.vrs_ready) ?
						     (rf_r * rf_r) :
						     0.0f;
				float pc[16] = {
					1.0f / (float)eye_w,
					1.0f / (float)eye_h,
					sharp,
					(float)rcas_flags,
					ov_rect[e][0],
					ov_rect[e][1],
					ov_rect[e][2],
					ov_rect[e][3],
					g_vr_vk.vrs_last_cx[e],
					g_vr_vk.vrs_last_cy[e],
					r2_r,
					0.0f,
					fade_pc[0],
					fade_pc[1],
					fade_pc[2],
					fade_pc[3],
				};
				GfxTex *ovt = g_vr_vk.eye_overlay_rt[e];
				VkImageView ov_view = eye_has_ov[e] ?
							      ovt->view :
							      g_dummy2d->view;
				VkDescriptorImageInfo ii[2] = {
					{ g_lin_samp,
					  g_vr_vk.hist[hist_curr].layer_view[e],
					  VR_IMG_SHADER_RO },
					{ g_near_samp, ov_view,
					  VR_IMG_SHADER_RO },
				};
				VkWriteDescriptorSet w[2] = {
					{ VR_ST_WRITE_DS },
					{ VR_ST_WRITE_DS },
				};

				ca.imageView = eye_views->layer_view[e];
				ca.imageLayout = VR_IMG_COLOR_ATT;
				ca.loadOp = VK_ATTACHMENT_LOAD_OP_DONT_CARE;
				ca.storeOp = VK_ATTACHMENT_STORE_OP_STORE;
				ri.renderArea.extent.width = eye_w;
				ri.renderArea.extent.height = eye_h;
				ri.layerCount = 1;
				ri.colorAttachmentCount = 1;
				ri.pColorAttachments = &ca;
				vkCmdBeginRendering(cb, &ri);
				vkCmdPushConstants(cb, g_vr_vk.pl_rcas,
						   VK_SHADER_STAGE_FRAGMENT_BIT,
						   0, sizeof pc, pc);
				for (int i = 0; i < 2; ++i) {
					w[i].dstBinding = (uint32_t)i;
					w[i].descriptorCount = 1;
					w[i].descriptorType = VR_DT_SAMPLED_IMG;
					w[i].pImageInfo = &ii[i];
				}
				p_push(cb, VK_PIPELINE_BIND_POINT_GRAPHICS,
				       g_vr_vk.pl_rcas, 0, 2, w);
				vkCmdDraw(cb, 3, 1, 0, 0);
				vkCmdEndRendering(cb);
			}
		}
	}
}

static void vr_vk_present(GfxTex *bb)
{
	struct xi_vr_runtime_state *st = xi_vr_state();
	uint32_t eye_idx = 0, eye_w = 0, eye_h = 0;
	uint32_t ui_idx = 0, ui_w = 0, ui_h = 0;
	VkImage eye_img, ui_img;
	VrScEyeViews *eye_views;
	VkImageView ui_view, ui_src;
	VkCommandBuffer cb;
	int in_world;
	int use_taa, hist_prev, hist_curr;
	VkFormat eye_fmt = (VkFormat)(xi_vr_xr_eye_format() ?
					      xi_vr_xr_eye_format() :
					      VK_FORMAT_R8G8B8A8_SRGB);
	VkFormat ui_fmt = (VkFormat)(xi_vr_xr_ui_format() ?
					     xi_vr_xr_ui_format() :
					     VK_FORMAT_R8G8B8A8_UNORM);

	if (!st->active || !bb)
		return;
	g_vr_vk.ui_rt = bb;
	if (!vr_vk_begin_frame_if_needed())
		return;
	vr_vk_ts_begin_if_needed();
	cb = cmd();
	if (g_vr_vk.vr_ts_started_serial == g_serial &&
	    g_vr_vk.vr_ts_pool[g_frame]) {
		end_pass();
		if (g_vr_vk.vr_ts_pre_shd_serial != g_serial) {
			g_vr_vk.vr_ts_pre_shd_serial = g_serial;
			vkCmdWriteTimestamp(
				cb, VK_PIPELINE_STAGE_BOTTOM_OF_PIPE_BIT,
				g_vr_vk.vr_ts_pool[g_frame], 1);
		}
		vkCmdWriteTimestamp(cb, VK_PIPELINE_STAGE_BOTTOM_OF_PIPE_BIT,
				    g_vr_vk.vr_ts_pool[g_frame], 2);
	}
	if (g_vr_vk.e1_count > 0) {
		g_vr_vk.frame_e1f_pre++;
		vr_vk_flush_3d_batch();
	}
	if (g_vr_vk.vr_ts_started_serial == g_serial &&
	    g_vr_vk.vr_ts_pool[g_frame]) {
		end_pass();
		vkCmdWriteTimestamp(cb, VK_PIPELINE_STAGE_BOTTOM_OF_PIPE_BIT,
				    g_vr_vk.vr_ts_pool[g_frame], 3);
	}
	vr_vk_flush_overlays();
	if (g_vr_vk.vr_ts_started_serial == g_serial &&
	    g_vr_vk.vr_ts_pool[g_frame]) {
		end_pass();
		vkCmdWriteTimestamp(cb, VK_PIPELINE_STAGE_BOTTOM_OF_PIPE_BIT,
				    g_vr_vk.vr_ts_pool[g_frame], 4);
	}
	if (st->fake) {
		xi_vr_xr_end_frame();
		g_vr_vk.xr_frame_active = 0;
		return;
	}

	eye_img = (VkImage)xi_vr_xr_acquire_eye_image(&eye_idx, &eye_w, &eye_h);
	ui_img = (VkImage)xi_vr_xr_acquire_ui_image(&ui_idx, &ui_w, &ui_h);
	if (!eye_img || !ui_img) {
		xi_vr_xr_end_frame();
		g_vr_vk.xr_frame_active = 0;
		return;
	}
	eye_views = vr_get_sc_eye_views(g_vr_vk.eye_sc_views,
					&g_vr_vk.n_eye_sc_views, eye_img,
					eye_fmt);
	ui_view = vr_get_sc_view(g_vr_vk.ui_sc_views, &g_vr_vk.n_ui_sc_views,
				 ui_img, ui_fmt, 1);
	ui_src = vr_get_ui_src_view(bb);
	if (!eye_views || !ui_view || !ui_src) {
		xi_vr_xr_end_frame();
		g_vr_vk.xr_frame_active = 0;
		return;
	}

	in_world = (g_vr_vk.stereo_drawn_serial == g_serial);
	if (in_world)
		g_vr_vk.ever_in_world = 1;
	int has_fade = (in_world && g_vr_vk.fade_serial == g_serial &&
			g_vr_vk.fade_a > 0.001f);
	float fade_pc[4] = { has_fade ? g_vr_vk.fade_rgb[0] : 0.0f,
			     has_fade ? g_vr_vk.fade_rgb[1] : 0.0f,
			     has_fade ? g_vr_vk.fade_rgb[2] : 0.0f,
			     has_fade ? (g_vr_vk.fade_add ? -g_vr_vk.fade_a :
							    g_vr_vk.fade_a) :
					0.0f };
	{
		if (in_world && g_fxs.scene_veil < 0.999f) {
			float v = g_fxs.scene_veil;
			if (v < 0.0f)
				v = 0.0f;
			float va = 1.0f - v;
			if (va > 0.001f) {
				if (!has_fade || g_vr_vk.fade_add) {
					fade_pc[0] = 0.0f;
					fade_pc[1] = 0.0f;
					fade_pc[2] = 0.0f;
					fade_pc[3] = va;
				} else {
					float prev_a = fade_pc[3];
					float out_a = va + prev_a * (1.0f - va);
					if (out_a > 1e-4f) {
						float k = prev_a * (1.0f - va) /
							  out_a;
						fade_pc[0] *= k;
						fade_pc[1] *= k;
						fade_pc[2] *= k;
						fade_pc[3] = out_a;
					}
				}
				has_fade = 1;
			}
		}
	}
	{
		int cur_ls = st->game_login_status;
		if (g_vr_vk.prev_login_status == 2 && cur_ls == 1 && in_world) {
			g_vr_vk.zoning_fade_active = 1;
			g_vr_vk.zoning_fade_start_ns = gfx_now_ns();
		}
		if (!in_world || cur_ls == 2)
			g_vr_vk.zoning_fade_active = 0;
		g_vr_vk.prev_login_status = cur_ls;
		if (in_world && g_vr_vk.zoning_fade_active) {
			float elapsed = (float)(gfx_now_ns() -
						g_vr_vk.zoning_fade_start_ns) *
					1e-9f;
			if (elapsed > 6.0f) {
				g_vr_vk.zoning_fade_active = 0;
			} else {
				float t = elapsed / 0.55f;
				float za;
				if (t < 0.0f)
					t = 0.0f;
				else if (t > 1.0f)
					t = 1.0f;
				za = t * t * (3.0f - 2.0f * t);
				if (za > 0.001f) {
					if (!has_fade || g_vr_vk.fade_add) {
						fade_pc[0] = 0.0f;
						fade_pc[1] = 0.0f;
						fade_pc[2] = 0.0f;
						fade_pc[3] = za;
					} else {
						float prev_a = fade_pc[3];
						float out_a =
							za +
							prev_a * (1.0f - za);
						if (out_a > 1e-4f) {
							float k = prev_a *
								  (1.0f - za) /
								  out_a;
							fade_pc[0] *= k;
							fade_pc[1] *= k;
							fade_pc[2] *= k;
							fade_pc[3] = out_a;
						}
					}
					has_fade = 1;
				}
			}
		}
	}
	int zone_out_fading = 0;
	float zone_out_a = 0.0f;
	{
		static int s_prev_in_world = 0;
		static float s_last_world_fade_a = 0.0f;
		if (in_world) {
			s_last_world_fade_a = fade_pc[3];
			g_vr_vk.zone_out_active = 0;
			xi_vr_xr_set_frozen_pose(0);
		} else if (s_prev_in_world) {
			if (g_vr_vk.ever_in_world && g_vr_vk.eye_rt[0] &&
			    g_vr_vk.eye_rt[1] && s_last_world_fade_a < 0.98f) {
				g_vr_vk.zone_out_active = 1;
				g_vr_vk.zone_out_start_ns = gfx_now_ns();
				g_vr_vk.zone_out_start_a =
					s_last_world_fade_a > 0.0f ?
						s_last_world_fade_a :
						0.0f;
			}
		}
		if (!in_world && g_vr_vk.zone_out_active) {
			float t = (float)(gfx_now_ns() -
					  g_vr_vk.zone_out_start_ns) *
				  1e-9f / 0.45f;
			if (t >= 1.0f) {
				g_vr_vk.zone_out_active = 0;
			} else {
				float s;
				if (t < 0.0f)
					t = 0.0f;
				s = t * t * (3.0f - 2.0f * t);
				zone_out_a =
					g_vr_vk.zone_out_start_a +
					(1.0f - g_vr_vk.zone_out_start_a) * s;
				zone_out_fading = 1;
				xi_vr_xr_set_frozen_pose(1);
			}
		}
		s_prev_in_world = in_world;
	}
	use_taa = in_world && (st->cfg.vr_taa == 1);
	int use_fxaa = in_world && (st->cfg.vr_taa == 2);
	hist_prev = g_vr_vk.hist_curr & 1;
	hist_curr = (g_vr_vk.hist_curr + 1) & 1;

	cb = cmd();
	tex_transition(cb, bb, VR_IMG_SHADER_RO,
		       VK_PIPELINE_STAGE_2_FRAGMENT_SHADER_BIT,
		       VK_ACCESS_2_SHADER_SAMPLED_READ_BIT);

	if (!in_world) {
		g_vr_vk.hist_valid = 0;
		g_vr_vk.has_prev_vp = 0;
		if (zone_out_fading && g_vr_vk.pipe_stereo &&
		    g_vr_vk.eye_rt[0] && g_vr_vk.eye_rt[1]) {
			int eye_is_srgb = (eye_fmt == VK_FORMAT_R8G8B8A8_SRGB ||
					   eye_fmt == VK_FORMAT_B8G8R8A8_SRGB);
			VkViewport vp = {
				0, 0, (float)eye_w, (float)eye_h, 0, 1
			};
			VkRect2D sc = { { 0, 0 }, { eye_w, eye_h } };

			tex_transition(cb, g_vr_vk.eye_rt[0], VR_IMG_SHADER_RO,
				       VK_PIPELINE_STAGE_2_FRAGMENT_SHADER_BIT,
				       VK_ACCESS_2_SHADER_SAMPLED_READ_BIT);
			tex_transition(cb, g_vr_vk.eye_rt[1], VR_IMG_SHADER_RO,
				       VK_PIPELINE_STAGE_2_FRAGMENT_SHADER_BIT,
				       VK_ACCESS_2_SHADER_SAMPLED_READ_BIT);
			vr_barrier(cb, eye_img, VK_IMAGE_LAYOUT_UNDEFINED,
				   VR_IMG_COLOR_ATT, 2);
			vkCmdSetViewport(cb, 0, 1, &vp);
			vkCmdSetScissor(cb, 0, 1, &sc);
			vkCmdBindPipeline(cb, VK_PIPELINE_BIND_POINT_GRAPHICS,
					  g_vr_vk.pipe_stereo);
			for (int e = 0; e < 2; ++e) {
				VkRenderingAttachmentInfo ca = {
					VR_ST_RENDER_ATT
				};
				VkRenderingInfo ri = {
					VK_STRUCTURE_TYPE_RENDERING_INFO
				};
				VkDescriptorImageInfo ii[2] = {
					{ g_lin_samp, g_vr_vk.eye_rt[e]->view,
					  VR_IMG_SHADER_RO },
					{ g_near_samp, g_dummy2d->view,
					  VR_IMG_SHADER_RO },
				};
				VkWriteDescriptorSet w[2] = {
					{ VR_ST_WRITE_DS },
					{ VR_ST_WRITE_DS },
				};
				float spc[12] = {
					1.0f / (float)eye_w,
					1.0f / (float)eye_h,
					0.0f,
					(float)(eye_is_srgb ? 1 : 0),
					0.0f,
					0.0f,
					0.0f,
					0.0f,
					0.0f,
					0.0f,
					0.0f,
					zone_out_a,
				};

				ca.imageView = eye_views->layer_view[e];
				ca.imageLayout = VR_IMG_COLOR_ATT;
				ca.loadOp = VK_ATTACHMENT_LOAD_OP_DONT_CARE;
				ca.storeOp = VK_ATTACHMENT_STORE_OP_STORE;
				ri.renderArea.extent.width = eye_w;
				ri.renderArea.extent.height = eye_h;
				ri.layerCount = 1;
				ri.colorAttachmentCount = 1;
				ri.pColorAttachments = &ca;
				vkCmdBeginRendering(cb, &ri);
				vkCmdPushConstants(cb, g_vr_vk.pl_stereo,
						   VK_SHADER_STAGE_FRAGMENT_BIT,
						   0, sizeof spc, spc);
				for (int i = 0; i < 2; ++i) {
					w[i].dstBinding = (uint32_t)i;
					w[i].descriptorCount = 1;
					w[i].descriptorType = VR_DT_SAMPLED_IMG;
					w[i].pImageInfo = &ii[i];
				}
				p_push(cb, VK_PIPELINE_BIND_POINT_GRAPHICS,
				       g_vr_vk.pl_stereo, 0, 2, w);
				vkCmdDraw(cb, 3, 1, 0, 0);
				vkCmdEndRendering(cb);
			}
			vr_barrier(cb, eye_img, VR_IMG_COLOR_ATT,
				   VR_IMG_SHADER_RO, 2);
		} else {
			/* Lobby: dark blue void; post-world: black void. */
			VkClearColorValue bg =
				g_vr_vk.ever_in_world ?
					(VkClearColorValue){ { 0.0f, 0.0f, 0.0f,
							       1.0f } } :
					(VkClearColorValue){ { 0.02f, 0.025f,
							       0.04f, 1.0f } };
			VkImageSubresourceRange sr = {
				VK_IMAGE_ASPECT_COLOR_BIT, 0, 1, 0, 2
			};
			vr_barrier(cb, eye_img, VK_IMAGE_LAYOUT_UNDEFINED,
				   VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, 2);
			vkCmdClearColorImage(
				cb, eye_img,
				VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, &bg, 1,
				&sr);
			vr_barrier(cb, eye_img,
				   VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL,
				   VR_IMG_SHADER_RO, 2);
		}
		if (g_vr_vk.vr_ts_started_serial == g_serial &&
		    g_vr_vk.vr_ts_pool[g_frame]) {
			vkCmdWriteTimestamp(
				cb, VK_PIPELINE_STAGE_BOTTOM_OF_PIPE_BIT,
				g_vr_vk.vr_ts_pool[g_frame], 5);
		}
	} else {
		tex_transition(cb, g_vr_vk.eye_rt[0], VR_IMG_SHADER_RO,
			       VK_PIPELINE_STAGE_2_FRAGMENT_SHADER_BIT,
			       VK_ACCESS_2_SHADER_SAMPLED_READ_BIT);
		tex_transition(cb, g_vr_vk.eye_rt[1], VR_IMG_SHADER_RO,
			       VK_PIPELINE_STAGE_2_FRAGMENT_SHADER_BIT,
			       VK_ACCESS_2_SHADER_SAMPLED_READ_BIT);

		int has_overlay = (g_vr_vk.overlay_drawn_serial == g_serial);
		int eye_is_srgb = (eye_fmt == VK_FORMAT_R8G8B8A8_SRGB ||
				   eye_fmt == VK_FORMAT_B8G8R8A8_SRGB);
		float sharp = (float)st->cfg.vr_taa_sharp_pct * 0.01f;
		float ov_rect[2][4];
		int eye_has_ov[2] = { 0, 0 };
		if (has_overlay) {
			tex_transition(cb, g_vr_vk.eye_overlay_rt[0],
				       VR_IMG_SHADER_RO,
				       VK_PIPELINE_STAGE_2_FRAGMENT_SHADER_BIT,
				       VK_ACCESS_2_SHADER_SAMPLED_READ_BIT);
			tex_transition(cb, g_vr_vk.eye_overlay_rt[1],
				       VR_IMG_SHADER_RO,
				       VK_PIPELINE_STAGE_2_FRAGMENT_SHADER_BIT,
				       VK_ACCESS_2_SHADER_SAMPLED_READ_BIT);
		}
		for (int e = 0; e < 2; ++e) {
			if (has_overlay &&
			    g_vr_vk.ov_max_x[e] >= g_vr_vk.ov_min_x[e] &&
			    g_vr_vk.ov_max_y[e] >= g_vr_vk.ov_min_y[e]) {
				float x0 = g_vr_vk.ov_min_x[e] - 2.0f;
				float y0 = g_vr_vk.ov_min_y[e] - 2.0f;
				float x1 = g_vr_vk.ov_max_x[e] + 2.0f;
				float y1 = g_vr_vk.ov_max_y[e] + 2.0f;
				if (x0 < 0.0f)
					x0 = 0.0f;
				if (y0 < 0.0f)
					y0 = 0.0f;
				if (x1 > (float)eye_w)
					x1 = (float)eye_w;
				if (y1 > (float)eye_h)
					y1 = (float)eye_h;
				ov_rect[e][0] = x0;
				ov_rect[e][1] = y0;
				ov_rect[e][2] = x1;
				ov_rect[e][3] = y1;
				eye_has_ov[e] = 1;
			} else {
				ov_rect[e][0] = 0.0f;
				ov_rect[e][1] = 0.0f;
				ov_rect[e][2] = -1.0f;
				ov_rect[e][3] = -1.0f;
			}
		}
		if (!use_taa) {
			/* AA off / FXAA: direct per-eye write to swapchain. */
			g_vr_vk.hist_valid = 0;
			g_vr_vk.has_prev_vp = 0;
			vr_barrier(cb, eye_img, VK_IMAGE_LAYOUT_UNDEFINED,
				   VR_IMG_COLOR_ATT, 2);
			{
				VkViewport vp = {
					0, 0, (float)eye_w, (float)eye_h, 0, 1
				};
				VkRect2D sc = { { 0, 0 }, { eye_w, eye_h } };
				vkCmdSetViewport(cb, 0, 1, &vp);
				vkCmdSetScissor(cb, 0, 1, &sc);
				vkCmdBindPipeline(
					cb, VK_PIPELINE_BIND_POINT_GRAPHICS,
					g_vr_vk.pipe_stereo);
				for (int e = 0; e < 2; ++e) {
					VkRenderingAttachmentInfo ca = {
						VR_ST_RENDER_ATT
					};
					VkRenderingInfo ri = {
						VK_STRUCTURE_TYPE_RENDERING_INFO
					};
					int s_flags = (eye_is_srgb ? 1 : 0) |
						      (eye_has_ov[e] ? 2 : 0);
					GfxTex *ovt = g_vr_vk.eye_overlay_rt[e];
					VkImageView ov_view =
						eye_has_ov[e] ? ovt->view :
								g_dummy2d->view;
					VkDescriptorImageInfo ii[2] = {
						{ g_lin_samp,
						  g_vr_vk.eye_rt[e]->view,
						  VR_IMG_SHADER_RO },
						{ g_near_samp, ov_view,
						  VR_IMG_SHADER_RO },
					};
					VkWriteDescriptorSet w[2] = {
						{ VR_ST_WRITE_DS },
						{ VR_ST_WRITE_DS },
					};
					float spc[12] = {
						1.0f / (float)eye_w,
						1.0f / (float)eye_h,
						use_fxaa ? 1.0f : 0.0f,
						(float)s_flags,
						ov_rect[e][0],
						ov_rect[e][1],
						ov_rect[e][2],
						ov_rect[e][3],
						fade_pc[0],
						fade_pc[1],
						fade_pc[2],
						fade_pc[3],
					};

					ca.imageView = eye_views->layer_view[e];
					ca.imageLayout = VR_IMG_COLOR_ATT;
					ca.loadOp =
						VK_ATTACHMENT_LOAD_OP_DONT_CARE;
					ca.storeOp =
						VK_ATTACHMENT_STORE_OP_STORE;
					ri.renderArea.extent.width = eye_w;
					ri.renderArea.extent.height = eye_h;
					ri.layerCount = 1;
					ri.colorAttachmentCount = 1;
					ri.pColorAttachments = &ca;
					vkCmdBeginRendering(cb, &ri);
					vkCmdPushConstants(
						cb, g_vr_vk.pl_stereo,
						VK_SHADER_STAGE_FRAGMENT_BIT, 0,
						sizeof spc, spc);
					for (int i = 0; i < 2; ++i) {
						w[i].dstBinding = (uint32_t)i;
						w[i].descriptorCount = 1;
						w[i].descriptorType =
							VR_DT_SAMPLED_IMG;
						w[i].pImageInfo = &ii[i];
					}
					p_push(cb,
					       VK_PIPELINE_BIND_POINT_GRAPHICS,
					       g_vr_vk.pl_stereo, 0, 2, w);
					vkCmdDraw(cb, 3, 1, 0, 0);
					vkCmdEndRendering(cb);
				}
			}
			if (g_vr_vk.vr_ts_started_serial == g_serial &&
			    g_vr_vk.vr_ts_pool[g_frame]) {
				vkCmdWriteTimestamp(
					cb,
					VK_PIPELINE_STAGE_BOTTOM_OF_PIPE_BIT,
					g_vr_vk.vr_ts_pool[g_frame], 5);
			}
		} else {
			vr_vk_present_taa(cb, st, eye_img, eye_views, eye_w,
					  eye_h, hist_prev, hist_curr,
					  eye_is_srgb, sharp, ov_rect,
					  eye_has_ov, has_fade, fade_pc);
		}
		vr_barrier(cb, eye_img, VR_IMG_COLOR_ATT, VR_IMG_SHADER_RO, 2);
	}

	/* 5. Curved UI blit (opaque lobby, alpha-key HUD in world). */
	vr_barrier(cb, ui_img, VK_IMAGE_LAYOUT_UNDEFINED, VR_IMG_COLOR_ATT, 1);
	{
		VkRenderingAttachmentInfo ca = { VR_ST_RENDER_ATT };
		VkRenderingInfo ri = { VK_STRUCTURE_TYPE_RENDERING_INFO };
		VkViewport vp = { 0, 0, (float)ui_w, (float)ui_h, 0, 1 };
		VkRect2D sc = { { 0, 0 }, { ui_w, ui_h } };
		int ui_is_srgb = (ui_fmt == VK_FORMAT_R8G8B8A8_SRGB ||
				  ui_fmt == VK_FORMAT_B8G8R8A8_SRGB);
		float ui_pc[8] = { (in_world || zone_out_fading) ? 0.0f : 1.0f,
				   (g_vr_vk.ui_cleared_serial == g_serial) ?
					   1.0f :
					   0.0f,
				   ui_is_srgb ? 1.0f : 0.0f,
				   0.0f,
				   zone_out_fading ? 0.0f : fade_pc[0],
				   zone_out_fading ? 0.0f : fade_pc[1],
				   zone_out_fading ? 0.0f : fade_pc[2],
				   zone_out_fading ? zone_out_a : fade_pc[3] };
		VkDescriptorImageInfo ii = { g_lin_samp, ui_src,
					     VR_IMG_SHADER_RO };
		VkWriteDescriptorSet w = { VR_ST_WRITE_DS };

		ca.imageView = ui_view;
		ca.imageLayout = VR_IMG_COLOR_ATT;
		ca.loadOp = VK_ATTACHMENT_LOAD_OP_DONT_CARE;
		ca.storeOp = VK_ATTACHMENT_STORE_OP_STORE;
		ri.renderArea.extent.width = ui_w;
		ri.renderArea.extent.height = ui_h;
		ri.layerCount = 1;
		ri.colorAttachmentCount = 1;
		ri.pColorAttachments = &ca;
		vkCmdBeginRendering(cb, &ri);
		vkCmdSetViewport(cb, 0, 1, &vp);
		vkCmdSetScissor(cb, 0, 1, &sc);
		vkCmdBindPipeline(cb, VK_PIPELINE_BIND_POINT_GRAPHICS,
				  g_vr_vk.pipe_ui);
		vkCmdPushConstants(cb, g_vr_vk.pl_ui,
				   VK_SHADER_STAGE_FRAGMENT_BIT, 0,
				   sizeof ui_pc, ui_pc);
		w.dstBinding = 0;
		w.descriptorCount = 1;
		w.descriptorType = VR_DT_SAMPLED_IMG;
		w.pImageInfo = &ii;
		p_push(cb, VK_PIPELINE_BIND_POINT_GRAPHICS, g_vr_vk.pl_ui, 0, 1,
		       &w);
		vkCmdDraw(cb, 3, 1, 0, 0);
		vkCmdEndRendering(cb);
	}
	vr_barrier(cb, ui_img, VR_IMG_COLOR_ATT, VR_IMG_SHADER_RO, 1);

	/* Submit GPU work strictly before releasing OpenXR swapchains */
	{
		uint64_t t_pre_sub = gfx_now_ns();
		uint64_t t_end;
		double cpu_ms, sub_ms, gpu_wait_ms;
		uint32_t passes_now, frame_passes;

		if (g_vr_vk.depth_sc_active) {
			if (in_world) {
				tex_transition(
					cb, g_vr_vk.eye_ds[0], VR_IMG_DS_ATT,
					VR_STAGE_EARLY_FT | VR_STAGE_LATE_FT,
					VR_ACC_DS_R | VR_ACC_DS_W);
				tex_transition(
					cb, g_vr_vk.eye_ds[1], VR_IMG_DS_ATT,
					VR_STAGE_EARLY_FT | VR_STAGE_LATE_FT,
					VR_ACC_DS_R | VR_ACC_DS_W);
				st->depth_layer_valid = 1;
			} else {
				st->depth_layer_valid = 0;
			}
		}
		if (g_vr_vk.vr_ts_started_serial == g_serial &&
		    g_vr_vk.vr_ts_pool[g_frame]) {
			vkCmdWriteTimestamp(
				cb, VK_PIPELINE_STAGE_BOTTOM_OF_PIPE_BIT,
				g_vr_vk.vr_ts_pool[g_frame], 6);
			g_vr_vk.vr_ts_written[g_frame] = 1;
		}
		submit(0);
		xi_vr_xr_release_eye_image();
		xi_vr_xr_release_ui_image();
		xi_vr_xr_release_depth_images();
		xi_vr_xr_end_frame();
		g_vr_vk.depth_sc_active = 0;
		g_vr_vk.eye_ds[0] = g_vr_vk.eye_ds_internal[0];
		g_vr_vk.eye_ds[1] = g_vr_vk.eye_ds_internal[1];
		t_end = gfx_now_ns();
		g_vr_vk.xr_frame_active = 0;
		g_vr_vk.vr_frames_submitted++;
		/* Advance actor pose cache for next frame's MVs. */
		for (int s = 0; s < 256; ++s) {
			if (g_vr_vk.actor_cache[s].curr_serial == g_serial &&
			    g_vr_vk.actor_cache[s].nbones > 0 &&
			    g_vr_vk.actor_cache[s].curr_bones &&
			    g_vr_vk.actor_cache[s].prev_bones) {
				memcpy(g_vr_vk.actor_cache[s].prev_bones,
				       g_vr_vk.actor_cache[s].curr_bones,
				       (size_t)g_vr_vk.actor_cache[s].nbones *
					       64u);
				memcpy(g_vr_vk.actor_cache[s].prev_world_pos,
				       g_vr_vk.actor_cache[s].curr_world_pos,
				       12u);
				g_vr_vk.actor_cache[s].prev_serial = g_serial;
			}
		}
		g_vr_vk.mv_item_count = 0;
		g_vr_vk.mv_pal_n = 0;

		cpu_ms = g_vr_vk.xr_after_begin_ns ?
				 (double)(t_pre_sub -
					  g_vr_vk.xr_after_begin_ns) *
					 1e-6 :
				 0.0;
		sub_ms = (double)(t_end - t_pre_sub) * 1e-6;
		gpu_wait_ms = (double)g_vr_vk.frame_gpu_wait_ns * 1e-6;
		g_vr_vk.frame_gpu_wait_ns = 0;
		passes_now = GFX_TRACE_LOAD32(&gfx_trace.passes);
		frame_passes = passes_now - g_vr_vk.frame_passes_start;
		st->vr_cpu_ms = (float)cpu_ms;
		st->vr_sub_ms = (float)sub_ms;
		st->vr_gpu_wait_ms = (float)gpu_wait_ms;
		st->vr_passes = frame_passes;

		{
			double dt_ms =
				g_vr_vk.last_present_ns ?
					(double)(t_end -
						 g_vr_vk.last_present_ns) *
						1e-6 :
					0.0;
			g_vr_vk.last_present_ns = t_end;
			if (dt_ms > 0.5 && dt_ms < 250.0) {
				if (g_vr_vk.ema_frame_ms <= 0.0)
					g_vr_vk.ema_frame_ms = dt_ms;
				else
					g_vr_vk.ema_frame_ms =
						g_vr_vk.ema_frame_ms * 0.90 +
						dt_ms * 0.10;
				st->vr_frame_ms = (float)g_vr_vk.ema_frame_ms;
				st->vr_fps =
					(float)(1000.0 / g_vr_vk.ema_frame_ms);
			}
			if (in_world) {
				uint64_t wf = ++g_vr_vk.world_frames_submitted;
				double xr_ms =
					(double)(t_end - g_vr_vk.xr_begin_ns) *
					1e-6;
				if (st->cfg.vr_taa != g_vr_vk.last_pace_taa ||
				    st->cfg.vr_shadow_mode !=
					    g_vr_vk.last_pace_shd_m) {
					g_vr_vk.last_pace_taa = st->cfg.vr_taa;
					g_vr_vk.last_pace_shd_m =
						st->cfg.vr_shadow_mode;
					g_vr_vk.pace_aa_countdown = 60;
				}
				int log_pace = (wf == 1 || wf == 60 ||
						wf == 180 || wf == 360 ||
						wf == 720);
				if (g_vr_vk.pace_aa_countdown > 0) {
					g_vr_vk.pace_aa_countdown--;
					if (g_vr_vk.pace_aa_countdown == 0)
						log_pace = 1;
				}
				if (log_pace) {
					uint32_t wc =
						g_vr_vk.frame_world_culled;
					uint32_t wt = g_vr_vk.frame_world_total;
					uint32_t wcull_pct =
						wt ? (100u * wc / wt) : 0u;
					fprintf(stderr,
						"[recomp] vr: pace wf=%llu xr_ms=%.2f dt_ms=%.2f wait_ms=%.2f cpu_ms=%.2f sub_ms=%.2f gpu=%.2f(sc=%.2f(w=%.2f+s=%.2f+c=%.2f+o=%.2f)+ta=%.2f+rc=%.2f) period=%.2f passes=%u(e=%u,o=%u,sm=%u,ot=%u) wcalls=%u d3d=%u e1f=%u(b=%u,w=%u,p=%u) ov=%u ovpct=%.0f%% mv=%u taa=%d shd_m=%d shd_on=%d rst=%d dx=%.1f dy=%.1f vrs=%d(%d) gz=%d vm=%d ftaa=%d wcull=%u%% rmv=%d dsub=%d hz=%.0f\n",
						(unsigned long long)wf, xr_ms,
						dt_ms, (double)st->xr_wait_ms,
						cpu_ms, sub_ms,
						(double)st->vr_gpu_ms,
						(double)st->vr_gpu_scene_ms,
						g_vr_vk.ema_gpu_wld_ms,
						g_vr_vk.ema_gpu_shd_ms,
						g_vr_vk.ema_gpu_ch_ms,
						g_vr_vk.ema_gpu_ov_ms,
						(double)st->vr_gpu_taa_ms,
						(double)st->vr_gpu_rcas_ms,
						(double)st->xr_period_ms,
						frame_passes,
						g_vr_vk.frame_pass_eye,
						g_vr_vk.frame_pass_ov,
						g_vr_vk.frame_pass_small,
						g_vr_vk.frame_pass_other,
						g_vr_vk.frame_world_calls,
						g_vr_vk.frame_3d_draws,
						g_vr_vk.frame_e1_flushes,
						g_vr_vk.frame_e1f_buf,
						g_vr_vk.frame_e1f_wld,
						g_vr_vk.frame_e1f_pre,
						g_vr_vk.frame_ov_draws,
						(double)g_vr_vk.frame_ov_pct,
						g_vr_vk.frame_mv_draws,
						st->cfg.vr_taa,
						st->cfg.vr_shadow_mode,
						g_shd.on,
						g_vr_vk.last_taa_reset,
						(double)g_vr_vk.last_rep_dx_px,
						(double)g_vr_vk.last_rep_dy_px,
						st->has_vrs ?
							st->cfg.vr_foveation :
							0,
						st->vr_foveation_eff,
						st->gaze_valid,
						st->has_vis_mask ?
							st->cfg.vr_vismask :
							0,
						st->cfg.vr_foveated_taa,
						wcull_pct,
						!!g_vr_vk.pipe_rcas_mv,
						(st->has_depth_submit &&
						 st->cfg.vr_depth_submit) ?
							1 :
							0,
						(double)st->cur_refresh_hz);
				}
			}
		}
	}
	if (g_vr_vk.vr_frames_submitted == 1)
		fprintf(stderr,
			"[recomp] vr: first TRUE 3D stereo+TAA+RCAS+UI frame submitted to OpenXR\n");
}

#endif
