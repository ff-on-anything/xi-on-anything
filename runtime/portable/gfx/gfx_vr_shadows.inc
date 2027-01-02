/*
 * Dual in-process VR shadow maps for xi-on-anything's Vulkan 1.3 backend.
 * Ported from xi-forever-offline Steam Frame XIris-VR patches.
 *
 * Modes (vr_shadow_mode):
 *   0 = off
 *   1 = GPU-instanced soft directional contact shadow ovals
 *   2 = 512x512 per-frame actor shadow map (zero 1-frame lag)
 *   3 = 512x512 actor SM + double-buffered 1024x1024 75m static scenery SM
 *       (refreshes when sun dir_dot < 0.9995f, smooth crossfade tween,
 *       dusk/dawn horizon fade, 1-tap hardware PCF)
 *
 * Rendered once per frame in light space (cyclopean head center), sampled
 * by both eyes inside single-pass VK_KHR_multiview rendering.
 *
 * Plain ASCII only.
 */
#ifndef GFX_VR_SHADOWS_INC
#define GFX_VR_SHADOWS_INC

#include <math.h>
#include <stdint.h>
#include <string.h>

#define VR_SM_STATIC_DIR_DOT_THRESHOLD 0.9995f
#define VR_SM_STATIC_REACH_M 75.0f

typedef struct VrShadowState {
	int mode;
	uint32_t actor_size;
	uint32_t static_size;
	float actor_vp[16];
	float static_vp[2][16];
	float last_sun_dir[3];
	float last_cam_pos[3];
	int static_curr;
	int static_valid;
	int static_prev_valid;
	float static_blend; /* 0..1 crossfade prev -> curr */
	float alpha; /* 0..1 from vr_shadow_alpha_pct */
	float radius_scale; /* from vr_shadow_radius_pct */
	float horizon_fade; /* dusk/dawn fade 0..1 */
} VrShadowState;

static inline void vr_sm_init(VrShadowState *st, int mode, uint32_t actor_sz,
			      uint32_t static_sz)
{
	memset(st, 0, sizeof *st);
	st->mode = mode;
	st->actor_size = actor_sz ? actor_sz : 512u;
	st->static_size = static_sz ? static_sz : 1024u;
	st->static_blend = 1.0f;
	st->alpha = 0.55f;
	st->radius_scale = 0.85f;
	st->horizon_fade = 1.0f;
}

static inline int vr_sm_needs_static_refresh(const VrShadowState *st,
					     const float sun_dir[3],
					     const float cam_pos[3])
{
	float dot, dx, dy, dz, dist2;

	if (st->mode < 3)
		return 0;
	if (!st->static_valid)
		return 1;
	dot = sun_dir[0] * st->last_sun_dir[0] +
	      sun_dir[1] * st->last_sun_dir[1] +
	      sun_dir[2] * st->last_sun_dir[2];
	if (dot < VR_SM_STATIC_DIR_DOT_THRESHOLD)
		return 1;
	dx = cam_pos[0] - st->last_cam_pos[0];
	dy = cam_pos[1] - st->last_cam_pos[1];
	dz = cam_pos[2] - st->last_cam_pos[2];
	dist2 = dx * dx + dy * dy + dz * dz;
	return dist2 > (15.0f * 15.0f);
}

static inline void vr_sm_advance_static(VrShadowState *st,
					const float sun_dir[3],
					const float cam_pos[3], float dt_sec)
{
	float elev;

	/* Smooth dusk/dawn horizon fade so shadows don't pop near horizon. */
	elev = fabsf(sun_dir[1]);
	st->horizon_fade = elev < 0.08f ? 0.0f :
			   elev > 0.25f ? 1.0f :
					  (elev - 0.08f) / 0.17f;

	if (vr_sm_needs_static_refresh(st, sun_dir, cam_pos)) {
		st->static_prev_valid = st->static_valid;
		st->static_curr = (st->static_curr + 1) & 1;
		st->static_valid = 1;
		st->static_blend = st->static_prev_valid ? 0.0f : 1.0f;
		memcpy(st->last_sun_dir, sun_dir, sizeof st->last_sun_dir);
		memcpy(st->last_cam_pos, cam_pos, sizeof st->last_cam_pos);
	} else if (st->static_blend < 1.0f) {
		st->static_blend += dt_sec * 2.5f;
		if (st->static_blend > 1.0f)
			st->static_blend = 1.0f;
	}
}

/* Depth-only shadow caster shaders (shared by actor and static). */
static const char VR_SHADOW_CAST_VS_GLSL[] =
	"#version 450\n"
	"layout(location = 0) in vec3 in_pos;\n"
	"layout(push_constant) uniform ShadowPC {\n"
	"  mat4 light_mvp;\n"
	"} pc;\n"
	"void main() {\n"
	"  gl_Position = pc.light_mvp * vec4(in_pos, 1.0);\n"
	"}\n";

static const char VR_SHADOW_CAST_FS_GLSL[] = "#version 450\n"
					     "void main() {}\n";

#endif
