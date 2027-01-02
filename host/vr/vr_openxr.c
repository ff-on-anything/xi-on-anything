/*
 * In-process OpenXR + Vulkan (XR_KHR_vulkan_enable2) VR runtime for
 * xi-on-anything on Steam Frame (ARM64 SteamOS).
 *
 * Replaces the separate xiris-vr-host.exe process, Win32 shared-memory rings,
 * and xinput1_3.dll shim. Supports:
 *   - XR_KHR_vulkan_enable2 instance/device creation + requirements query
 *   - Complete XrGraphicsBindingVulkanKHR + xrPollEvent session state machine
 *   - Curved UI panel via XR_KHR_composition_layer_cylinder (quad fallback)
 *   - Lying-down mode via pitch-tilted local reference space
 *   - One-Euro-filtered overlay ray pointer helper
 *   - --vr-fake offline stereo mode for headless CI/lavapipe verification
 *
 * Plain ASCII only.
 */
#include "vr_state.h"

#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#ifndef _WIN32
#include <fcntl.h>
#include <sys/mman.h>
#include <time.h>
#include <unistd.h>
#include "../../runtime/portable/winapi/user32.h"
#endif

#ifdef XI_VR
#define XR_USE_GRAPHICS_API_VULKAN
#include <vulkan/vulkan.h>
#include <openxr/openxr.h>
#include <openxr/openxr_platform.h>

#define VR_XR_VIS_HIDDEN XR_VISIBILITY_MASK_TYPE_HIDDEN_TRIANGLE_MESH_KHR
#define VR_XR_VIEW_STEREO XR_VIEW_CONFIGURATION_TYPE_PRIMARY_STEREO
#define VR_XR_EV_VIS_MASK XR_TYPE_EVENT_DATA_VISIBILITY_MASK_CHANGED_KHR
#define VR_XR_SC_USAGE_DS XR_SWAPCHAIN_USAGE_DEPTH_STENCIL_ATTACHMENT_BIT
#define VR_XR_ST_SC_IMG_VK XR_TYPE_SWAPCHAIN_IMAGE_VULKAN_KHR
#define VR_XR_ST_DEPTH_INFO XR_TYPE_COMPOSITION_LAYER_DEPTH_INFO_KHR
#define VR_XR_ST_SUGGESTED XR_TYPE_INTERACTION_PROFILE_SUGGESTED_BINDING
#define VR_XR_BLEND_TEX_ALPHA \
	XR_COMPOSITION_LAYER_BLEND_TEXTURE_SOURCE_ALPHA_BIT

#ifndef _WIN32
#define XIFO_KB_SHM_PATH "/tmp/xifo-vr-kb.shm"
#define XIFO_KB_SHM_MAGIC 0x58494B42u /* "XIKB" */
#define XIFO_KB_SHM_VERSION 1u
#define XIFO_KB_RING_CAP 256u
#define XIFO_KB_SHM_SIZE 4096u
#define XIFO_KB_KIND_CHAR 1u
#define XIFO_KB_KIND_VKEY 2u

struct xifo_vr_kb_event {
	uint32_t kind;
	uint32_t code;
	uint32_t flags;
};

struct xifo_vr_kb_shm {
	uint32_t magic;
	uint32_t version;
	uint32_t toggle_req;
	uint32_t kb_visible;
	uint32_t head;
	uint32_t tail;
	uint32_t reserved[2];
	struct xifo_vr_kb_event ring[XIFO_KB_RING_CAP];
};

static uint64_t vr_mono_ns(void)
{
	struct timespec ts;

	clock_gettime(CLOCK_MONOTONIC, &ts);
	return (uint64_t)ts.tv_sec * 1000000000ull + (uint64_t)ts.tv_nsec;
}
#endif

struct one_euro_filter {
	float min_cutoff;
	float beta;
	float d_cutoff;
	float x_prev;
	float dx_prev;
	int init;
};

static float one_euro_alpha(float cutoff, float dt)
{
	float tau = 1.0f / (2.0f * 3.14159265f * cutoff);

	return 1.0f / (1.0f + tau / (dt > 1e-4f ? dt : 1e-4f));
}

static float one_euro_step(struct one_euro_filter *f, float x, float dt)
{
	float dx, edx, a_d, a, cutoff;

	if (!f->init) {
		f->x_prev = x;
		f->dx_prev = 0.0f;
		f->init = 1;
		return x;
	}
	dx = (x - f->x_prev) / (dt > 1e-4f ? dt : 1e-4f);
	a_d = one_euro_alpha(f->d_cutoff, dt);
	edx = a_d * dx + (1.0f - a_d) * f->dx_prev;
	cutoff = f->min_cutoff + f->beta * fabsf(edx);
	a = one_euro_alpha(cutoff, dt);
	f->x_prev = a * x + (1.0f - a) * f->x_prev;
	f->dx_prev = edx;
	return f->x_prev;
}

static struct {
	int inited;
	int session_running;
	int has_cylinder;
	int has_frame_controller;
	int has_vismask;
	int has_eye_gaze_ext;
	int supports_eye_gaze;
	int has_refresh_rate;
	int has_depth_ext;
	int refresh_applied_init;
	int64_t depth_fmt;
	XrSwapchain eye_depth_sc[2];
	struct XrSwapchainImageVulkanKHR *eye_depth_imgs[2];
	uint32_t eye_depth_img_count[2];
	uint32_t active_depth_idx[2];
	int depth_acquired[2];
	int frame_controller_bound;
	int frame_grip_click_bound;
	int reqs_queried;
	XrSessionState session_state;
	XrView frozen_views[2];
	int has_frozen_views;
	int use_frozen_views;
	int ever_visible;
	int sync_standby_logged;
#ifndef _WIN32
	uint64_t standby_last_ns;
#endif
	XrInstance instance;
	XrSystemId system_id;
	XrSession session;
	XrSpace base_local_space;
	XrSpace local_space;
	XrSpace view_space;
	XrSpace aim_space[2];
	XrSpace gaze_space;
	int gaze_logged_once;
	int recenter_pending;
	int manual_recenter_prev;
	int grab_prev[2];
	int both_grab_consumed[2];
	int both_grab_prev;
#ifndef _WIN32
	int kb_fd;
	struct xifo_vr_kb_shm *kb_shm;
	uint64_t kb_last_try_ns;
	int kb_logged_once;
#endif
	int ui_ptr_hand;
	int drag_mode; /* 0=None, 1=Move, 2=SizeBar, 4=CornerR, 5=Bumper */
	float drag_start_ray_yaw;
	float drag_start_ray_pitch;
	float drag_start_yaw;
	float drag_start_down;
	float drag_start_width;
	int ptr_lmb_prev;
	int ptr_recenter_prev;
	int ptr_lying_prev;
	int oe_init;
	float oe_u, oe_v, oe_du, oe_dv;
	float ui_ptr_u, ui_ptr_v;
#ifndef _WIN32
	uint64_t ptr_last_ns;
#endif
	float last_dt;
	int settings_dirty;
	XrSwapchain eye_sc;
	XrSwapchain ui_sc;
	int64_t eye_fmt;
	int64_t ui_fmt;
	XrSwapchainImageVulkanKHR *eye_imgs;
	uint32_t eye_img_count;
	XrSwapchainImageVulkanKHR *ui_imgs;
	uint32_t ui_img_count;
	uint32_t active_eye_idx;
	uint32_t active_ui_idx;
	int eye_acquired;
	int ui_acquired;
	XrFrameState frame_state;
	XrView views[2];
	uint32_t view_count;
	XrViewConfigurationView view_cfg[2];
	PFN_xrGetVulkanGraphicsRequirementsKHR pfn_get_req;
	PFN_xrGetVulkanInstanceExtensionsKHR pfn_get_inst_exts;
	PFN_xrGetVulkanDeviceExtensionsKHR pfn_get_dev_exts;
	PFN_xrGetVulkanGraphicsDeviceKHR pfn_get_dev;
	PFN_xrGetVisibilityMaskKHR pfn_get_vismask;
	PFN_xrEnumerateDisplayRefreshRatesFB pfn_enum_rr;
	PFN_xrGetDisplayRefreshRateFB pfn_get_rr;
	PFN_xrRequestDisplayRefreshRateFB pfn_req_rr;
	char inst_exts_buf[4096];
	char dev_exts_buf[4096];
	XrActionSet action_set;
	XrPath hand_paths[2];
	XrAction act_aim;
	XrAction act_grip;
	XrAction act_stick;
	XrAction act_stick_press;
	XrAction act_trigger;
	XrAction act_bumper;
	XrAction act_grab;
	XrAction act_grab_click;
	XrAction act_btn_a, act_btn_b, act_btn_x, act_btn_y;
	XrAction act_dpad_u, act_dpad_d, act_dpad_l, act_dpad_r;
	XrAction act_view, act_menu;
	XrAction act_eye_gaze;
	int actions_ready;
	int actions_attached;
	int pad_logged_once;
	struct one_euro_filter ptr_x;
	struct one_euro_filter ptr_y;
} g_xr;

static void pose_to_row_major_inv(const XrPosef *p, float out[16])
{
	float x = p->orientation.x, y = p->orientation.y;
	float z = p->orientation.z, w = p->orientation.w;
	float xx = x * x, yy = y * y, zz = z * z;
	float xy = x * y, xz = x * z, yz = y * z;
	float wx = w * x, wy = w * y, wz = w * z;
	float r00 = 1.0f - 2.0f * (yy + zz), r01 = 2.0f * (xy - wz),
	      r02 = 2.0f * (xz + wy);
	float r10 = 2.0f * (xy + wz), r11 = 1.0f - 2.0f * (xx + zz),
	      r12 = 2.0f * (yz - wx);
	float r20 = 2.0f * (xz - wy), r21 = 2.0f * (yz + wx),
	      r22 = 1.0f - 2.0f * (xx + yy);
	float px = p->position.x, py = p->position.y, pz = p->position.z;

	out[0] = r00;
	out[1] = r01;
	out[2] = r02;
	out[3] = 0.0f;
	out[4] = r10;
	out[5] = r11;
	out[6] = r12;
	out[7] = 0.0f;
	out[8] = r20;
	out[9] = r21;
	out[10] = r22;
	out[11] = 0.0f;
	out[12] = -(px * r00 + py * r10 + pz * r20);
	out[13] = -(px * r01 + py * r11 + pz * r21);
	out[14] = -(px * r02 + py * r12 + pz * r22);
	out[15] = 1.0f;
}

static void fov_to_proj_d3d(const XrFovf *f, float znear, float zfar,
			    float out[16])
{
	float tl = tanf(f->angleLeft), tr = tanf(f->angleRight);
	float tu = tanf(f->angleUp), td = tanf(f->angleDown);
	float w = tr - tl, h = tu - td;

	memset(out, 0, 16 * sizeof(float));
	out[0] = 2.0f / w;
	out[5] = -2.0f / h;
	out[8] = (tr + tl) / w;
	out[9] = -(tu + td) / h;
	out[10] = -zfar / (zfar - znear);
	out[11] = -1.0f;
	out[14] = -(zfar * znear) / (zfar - znear);
}

static void update_head_ref_basis(struct xi_vr_runtime_state *st);

static void update_fake_stereo(struct xi_vr_runtime_state *st)
{
	XrFovf fov = { -0.85f, 0.85f, 0.85f, -0.85f };
	XrPosef p[2];

	memset(p, 0, sizeof(p));
	p[0].orientation.w = 1.0f;
	p[1].orientation.w = 1.0f;
	p[0].position.x = -0.032f;
	p[1].position.x = 0.032f;
	for (int i = 0; i < 2; ++i) {
		pose_to_row_major_inv(&p[i], st->view[i]);
		fov_to_proj_d3d(&fov, 0.1f, 1000.0f, st->proj[i]);
		st->eye[i].pos[0] = p[i].position.x;
		st->eye[i].pos[1] = p[i].position.y;
		st->eye[i].pos[2] = p[i].position.z;
		st->eye[i].quat[0] = 0.0f;
		st->eye[i].quat[1] = 0.0f;
		st->eye[i].quat[2] = 0.0f;
		st->eye[i].quat[3] = 1.0f;
		st->eye[i].fov[0] = fov.angleLeft;
		st->eye[i].fov[1] = fov.angleRight;
		st->eye[i].fov[2] = fov.angleUp;
		st->eye[i].fov[3] = fov.angleDown;
	}
	st->head.pos[0] = 0.0f;
	st->head.pos[1] = 0.0f;
	st->head.pos[2] = 0.0f;
	st->head.quat[0] = 0.0f;
	st->head.quat[1] = 0.0f;
	st->head.quat[2] = 0.0f;
	st->head.quat[3] = 1.0f;
	update_head_ref_basis(st);
}

static void update_head_ref_basis(struct xi_vr_runtime_state *st)
{
	float q0[4], q1[4], q[4], dot, len2;
	float r00, r01, r02, r10, r11, r12, r20, r21, r22;
	float hp[3], fwd[3], right[3], up[3], back[3];
	float slen2;

	for (int k = 0; k < 4; ++k) {
		q0[k] = st->eye[0].quat[k];
		q1[k] = st->eye[1].quat[k];
	}
	dot = q0[0] * q1[0] + q0[1] * q1[1] + q0[2] * q1[2] + q0[3] * q1[3];
	if (dot < 0.0f) {
		q1[0] = -q1[0];
		q1[1] = -q1[1];
		q1[2] = -q1[2];
		q1[3] = -q1[3];
	}
	for (int k = 0; k < 4; ++k)
		q[k] = q0[k] + q1[k];
	len2 = q[0] * q[0] + q[1] * q[1] + q[2] * q[2] + q[3] * q[3];
	if (len2 < 1e-6f) {
		r00 = r11 = r22 = 1.0f;
		r01 = r02 = r10 = r12 = r20 = r21 = 0.0f;
	} else {
		float s = 1.0f / sqrtf(len2);
		float x = q[0] * s, y = q[1] * s, z = q[2] * s, w = q[3] * s;
		float xx = x * x, yy = y * y, zz = z * z;
		float xy = x * y, xz = x * z, yz = y * z;
		float wx = w * x, wy = w * y, wz = w * z;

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
	for (int k = 0; k < 3; ++k)
		hp[k] = 0.5f * (st->eye[0].pos[k] + st->eye[1].pos[k]);

	/* Row-vector convention: columns of R are local axes in room space. */
	fwd[0] = -r02;
	fwd[1] = -r12;
	fwd[2] = -r22;
	right[0] = fwd[1] * 0.0f - fwd[2] * 1.0f;
	right[1] = fwd[2] * 0.0f - fwd[0] * 0.0f;
	right[2] = fwd[0] * 1.0f - fwd[1] * 0.0f;
	slen2 = right[0] * right[0] + right[1] * right[1] + right[2] * right[2];
	if (slen2 > 0.0025f) {
		float rs = 1.0f / sqrtf(slen2);

		right[0] *= rs;
		right[1] *= rs;
		right[2] *= rs;
		up[0] = right[1] * fwd[2] - right[2] * fwd[1];
		up[1] = right[2] * fwd[0] - right[0] * fwd[2];
		up[2] = right[0] * fwd[1] - right[1] * fwd[0];
		back[0] = -fwd[0];
		back[1] = -fwd[1];
		back[2] = -fwd[2];
	} else {
		right[0] = r00;
		right[1] = r10;
		right[2] = r20;
		up[0] = r01;
		up[1] = r11;
		up[2] = r21;
		back[0] = r02;
		back[1] = r12;
		back[2] = r22;
	}

	uint32_t seq = __atomic_load_n(&st->head_pose_seq, __ATOMIC_RELAXED);

	__atomic_store_n(&st->head_pose_seq, (seq + 1u) | 1u, __ATOMIC_RELEASE);
	__sync_synchronize();
	st->room_to_ref[0] = right[0];
	st->room_to_ref[1] = up[0];
	st->room_to_ref[2] = back[0];
	st->room_to_ref[3] = 0.0f;
	st->room_to_ref[4] = right[1];
	st->room_to_ref[5] = up[1];
	st->room_to_ref[6] = back[1];
	st->room_to_ref[7] = 0.0f;
	st->room_to_ref[8] = right[2];
	st->room_to_ref[9] = up[2];
	st->room_to_ref[10] = back[2];
	st->room_to_ref[11] = 0.0f;
	st->room_to_ref[12] =
		-(hp[0] * right[0] + hp[1] * right[1] + hp[2] * right[2]);
	st->room_to_ref[13] = -(hp[0] * up[0] + hp[1] * up[1] + hp[2] * up[2]);
	st->room_to_ref[14] =
		-(hp[0] * back[0] + hp[1] * back[1] + hp[2] * back[2]);
	st->room_to_ref[15] = 1.0f;

	st->ref_to_room[0] = right[0];
	st->ref_to_room[1] = right[1];
	st->ref_to_room[2] = right[2];
	st->ref_to_room[3] = 0.0f;
	st->ref_to_room[4] = up[0];
	st->ref_to_room[5] = up[1];
	st->ref_to_room[6] = up[2];
	st->ref_to_room[7] = 0.0f;
	st->ref_to_room[8] = back[0];
	st->ref_to_room[9] = back[1];
	st->ref_to_room[10] = back[2];
	st->ref_to_room[11] = 0.0f;
	st->ref_to_room[12] = hp[0];
	st->ref_to_room[13] = hp[1];
	st->ref_to_room[14] = hp[2];
	st->ref_to_room[15] = 1.0f;
	st->head_pose_valid = 1;
	__sync_synchronize();
	__atomic_store_n(&st->head_pose_seq, (seq + 2u) & ~1u,
			 __ATOMIC_RELEASE);
}

static int ext_supported(const XrExtensionProperties *props, uint32_t n,
			 const char *name)
{
	for (uint32_t i = 0; i < n; ++i)
		if (!strcmp(props[i].extensionName, name))
			return 1;
	return 0;
}

static const char *session_state_name(XrSessionState s)
{
	switch (s) {
	case XR_SESSION_STATE_IDLE:
		return "IDLE";
	case XR_SESSION_STATE_READY:
		return "READY";
	case XR_SESSION_STATE_SYNCHRONIZED:
		return "SYNCHRONIZED";
	case XR_SESSION_STATE_VISIBLE:
		return "VISIBLE";
	case XR_SESSION_STATE_FOCUSED:
		return "FOCUSED";
	case XR_SESSION_STATE_STOPPING:
		return "STOPPING";
	case XR_SESSION_STATE_LOSS_PENDING:
		return "LOSS_PENDING";
	case XR_SESSION_STATE_EXITING:
		return "EXITING";
	default:
		return "UNKNOWN";
	}
}

int xi_vr_xr_init(void)
{
	struct xi_vr_runtime_state *st = xi_vr_state();
	XrExtensionProperties *props = NULL;
	uint32_t nprops = 0;
	const char *exts[12];
	uint32_t nexts = 0;
	XrInstanceCreateInfo ici;
	XrSystemGetInfo sgi;
	XrResult r;

	if (g_xr.inited)
		return 1;
	memset(&g_xr, 0, sizeof(g_xr));
	g_xr.ptr_x.min_cutoff = 1.5f;
	g_xr.ptr_x.beta = 0.08f;
	g_xr.ptr_x.d_cutoff = 1.0f;
	g_xr.ptr_y = g_xr.ptr_x;
	g_xr.eye_fmt = VK_FORMAT_R8G8B8A8_SRGB;
	g_xr.ui_fmt = VK_FORMAT_R8G8B8A8_UNORM;

	if (st->fake) {
		st->active = 1;
		st->session_running = 1;
		update_fake_stereo(st);
		g_xr.inited = 1;
		fprintf(stderr,
			"[recomp] vr: fake stereo active (%ux%u per eye, UI %ux%u)\n",
			st->eye_w, st->eye_h, st->ui_w, st->ui_h);
		return 1;
	}

	r = xrEnumerateInstanceExtensionProperties(NULL, 0, &nprops, NULL);
	if (XR_FAILED(r) || nprops == 0) {
		fprintf(stderr,
			"[recomp] vr: no OpenXR runtime available (%d)\n",
			(int)r);
		return 0;
	}
	props = (XrExtensionProperties *)calloc(nprops, sizeof(*props));
	if (!props)
		return 0;
	for (uint32_t i = 0; i < nprops; ++i)
		props[i].type = XR_TYPE_EXTENSION_PROPERTIES;
	xrEnumerateInstanceExtensionProperties(NULL, nprops, &nprops, props);

	if (!ext_supported(props, nprops,
			   XR_KHR_VULKAN_ENABLE_EXTENSION_NAME)) {
		fprintf(stderr, "[recomp] vr: runtime lacks %s\n",
			XR_KHR_VULKAN_ENABLE_EXTENSION_NAME);
		free(props);
		return 0;
	}
	exts[nexts++] = XR_KHR_VULKAN_ENABLE_EXTENSION_NAME;
	if (ext_supported(props, nprops,
			  XR_KHR_COMPOSITION_LAYER_CYLINDER_EXTENSION_NAME)) {
		exts[nexts++] =
			XR_KHR_COMPOSITION_LAYER_CYLINDER_EXTENSION_NAME;
		g_xr.has_cylinder = 1;
	}
	if (ext_supported(props, nprops,
			  "XR_VALVE_frame_controller_interaction")) {
		exts[nexts++] = "XR_VALVE_frame_controller_interaction";
		g_xr.has_frame_controller = 1;
	}
	if (ext_supported(props, nprops,
			  XR_KHR_VISIBILITY_MASK_EXTENSION_NAME)) {
		exts[nexts++] = XR_KHR_VISIBILITY_MASK_EXTENSION_NAME;
		g_xr.has_vismask = 1;
	}
	if (ext_supported(props, nprops,
			  XR_EXT_EYE_GAZE_INTERACTION_EXTENSION_NAME)) {
		exts[nexts++] = XR_EXT_EYE_GAZE_INTERACTION_EXTENSION_NAME;
		g_xr.has_eye_gaze_ext = 1;
	}
	if (ext_supported(props, nprops,
			  XR_FB_DISPLAY_REFRESH_RATE_EXTENSION_NAME)) {
		exts[nexts++] = XR_FB_DISPLAY_REFRESH_RATE_EXTENSION_NAME;
		g_xr.has_refresh_rate = 1;
	}
	if (ext_supported(props, nprops,
			  XR_KHR_COMPOSITION_LAYER_DEPTH_EXTENSION_NAME)) {
		exts[nexts++] = XR_KHR_COMPOSITION_LAYER_DEPTH_EXTENSION_NAME;
		g_xr.has_depth_ext = 1;
	}
	free(props);

	memset(&ici, 0, sizeof(ici));
	ici.type = XR_TYPE_INSTANCE_CREATE_INFO;
	snprintf(ici.applicationInfo.applicationName,
		 sizeof(ici.applicationInfo.applicationName),
		 "XI on Anything VR");
	ici.applicationInfo.applicationVersion = 1;
	snprintf(ici.applicationInfo.engineName,
		 sizeof(ici.applicationInfo.engineName), "xi-on-anything");
	ici.applicationInfo.engineVersion = 1;
	ici.applicationInfo.apiVersion = XR_CURRENT_API_VERSION;
	ici.enabledExtensionCount = nexts;
	ici.enabledExtensionNames = exts;

	r = xrCreateInstance(&ici, &g_xr.instance);
	if (XR_FAILED(r)) {
		fprintf(stderr, "[recomp] vr: xrCreateInstance failed: %d\n",
			(int)r);
		return 0;
	}

	xrGetInstanceProcAddr(g_xr.instance,
			      "xrGetVulkanGraphicsRequirementsKHR",
			      (PFN_xrVoidFunction *)&g_xr.pfn_get_req);
	xrGetInstanceProcAddr(g_xr.instance, "xrGetVulkanInstanceExtensionsKHR",
			      (PFN_xrVoidFunction *)&g_xr.pfn_get_inst_exts);
	xrGetInstanceProcAddr(g_xr.instance, "xrGetVulkanDeviceExtensionsKHR",
			      (PFN_xrVoidFunction *)&g_xr.pfn_get_dev_exts);
	xrGetInstanceProcAddr(g_xr.instance, "xrGetVulkanGraphicsDeviceKHR",
			      (PFN_xrVoidFunction *)&g_xr.pfn_get_dev);
	if (g_xr.has_vismask)
		xrGetInstanceProcAddr(
			g_xr.instance, "xrGetVisibilityMaskKHR",
			(PFN_xrVoidFunction *)&g_xr.pfn_get_vismask);
	if (g_xr.has_refresh_rate) {
		xrGetInstanceProcAddr(g_xr.instance,
				      "xrEnumerateDisplayRefreshRatesFB",
				      (PFN_xrVoidFunction *)&g_xr.pfn_enum_rr);
		xrGetInstanceProcAddr(g_xr.instance,
				      "xrGetDisplayRefreshRateFB",
				      (PFN_xrVoidFunction *)&g_xr.pfn_get_rr);
		xrGetInstanceProcAddr(g_xr.instance,
				      "xrRequestDisplayRefreshRateFB",
				      (PFN_xrVoidFunction *)&g_xr.pfn_req_rr);
	}

	memset(&sgi, 0, sizeof(sgi));
	sgi.type = XR_TYPE_SYSTEM_GET_INFO;
	sgi.formFactor = XR_FORM_FACTOR_HEAD_MOUNTED_DISPLAY;
	r = xrGetSystem(g_xr.instance, &sgi, &g_xr.system_id);
	if (XR_FAILED(r)) {
		fprintf(stderr, "[recomp] vr: xrGetSystem failed: %d\n",
			(int)r);
		xrDestroyInstance(g_xr.instance);
		g_xr.instance = XR_NULL_HANDLE;
		return 0;
	}

	if (g_xr.has_eye_gaze_ext) {
		XrSystemEyeGazeInteractionPropertiesEXT gp;
		XrSystemProperties sp;

		memset(&gp, 0, sizeof(gp));
		gp.type = XR_TYPE_SYSTEM_EYE_GAZE_INTERACTION_PROPERTIES_EXT;
		memset(&sp, 0, sizeof(sp));
		sp.type = XR_TYPE_SYSTEM_PROPERTIES;
		sp.next = &gp;
		if (XR_SUCCEEDED(xrGetSystemProperties(g_xr.instance,
						       g_xr.system_id, &sp)) &&
		    gp.supportsEyeGazeInteraction == XR_TRUE) {
			g_xr.supports_eye_gaze = 1;
			st->has_eye_gaze = 1;
		}
	}

	if (g_xr.pfn_get_req) {
		XrGraphicsRequirementsVulkanKHR req;

		memset(&req, 0, sizeof(req));
		req.type = XR_TYPE_GRAPHICS_REQUIREMENTS_VULKAN_KHR;
		r = g_xr.pfn_get_req(g_xr.instance, g_xr.system_id, &req);
		if (XR_SUCCEEDED(r)) {
			g_xr.reqs_queried = 1;
			fprintf(stderr,
				"[recomp] vr: OpenXR Vulkan reqs min=%u.%u max=%u.%u\n",
				(unsigned int)XR_VERSION_MAJOR(
					req.minApiVersionSupported),
				(unsigned int)XR_VERSION_MINOR(
					req.minApiVersionSupported),
				(unsigned int)XR_VERSION_MAJOR(
					req.maxApiVersionSupported),
				(unsigned int)XR_VERSION_MINOR(
					req.maxApiVersionSupported));
		}
	}

	g_xr.view_count = 2;
	for (uint32_t i = 0; i < 2; ++i) {
		g_xr.view_cfg[i].type = XR_TYPE_VIEW_CONFIGURATION_VIEW;
		g_xr.views[i].type = XR_TYPE_VIEW;
	}
	xrEnumerateViewConfigurationViews(g_xr.instance, g_xr.system_id,
					  VR_XR_VIEW_STEREO, 2,
					  &g_xr.view_count, g_xr.view_cfg);
	if (g_xr.view_cfg[0].recommendedImageRectWidth > 0) {
		st->eye_w = xi_vr_round_eye_dim(
			g_xr.view_cfg[0].recommendedImageRectWidth,
			st->cfg.scale);
		st->eye_h = xi_vr_round_eye_dim(
			g_xr.view_cfg[0].recommendedImageRectHeight,
			st->cfg.scale);
	}
	g_xr.inited = 1;
	fprintf(stderr,
		"[recomp] vr: OpenXR initialized (eye=%ux%u cylinder=%d frame_controller=%d vismask=%d eye_gaze=%d rr=%d depth=%d)\n",
		st->eye_w, st->eye_h, g_xr.has_cylinder,
		g_xr.has_frame_controller, g_xr.has_vismask,
		g_xr.supports_eye_gaze, g_xr.has_refresh_rate,
		g_xr.has_depth_ext);
	return 1;
}

static void append_ext_tokens(char *buf, const char **arr, uint32_t *count,
			      uint32_t max)
{
	char *tok = strtok(buf, " \t\r\n");

	while (tok && *count < max) {
		int dup = 0;

		for (uint32_t i = 0; i < *count; ++i) {
			if (!strcmp(arr[i], tok)) {
				dup = 1;
				break;
			}
		}
		if (!dup)
			arr[(*count)++] = tok;
		tok = strtok(NULL, " \t\r\n");
	}
}

void xi_vr_xr_append_inst_exts(const char **ext, uint32_t *next, uint32_t max)
{
	uint32_t n = 0;

	if (!g_xr.inited || xi_vr_state()->fake || !g_xr.pfn_get_inst_exts)
		return;
	if (XR_FAILED(g_xr.pfn_get_inst_exts(g_xr.instance, g_xr.system_id, 0,
					     &n, NULL)) ||
	    !n)
		return;
	if (n > sizeof(g_xr.inst_exts_buf))
		n = sizeof(g_xr.inst_exts_buf);
	if (XR_SUCCEEDED(g_xr.pfn_get_inst_exts(g_xr.instance, g_xr.system_id,
						n, &n, g_xr.inst_exts_buf))) {
		g_xr.inst_exts_buf[sizeof(g_xr.inst_exts_buf) - 1] = '\0';
		fprintf(stderr, "[recomp] vr: OpenXR inst exts: %s\n",
			g_xr.inst_exts_buf);
		append_ext_tokens(g_xr.inst_exts_buf, ext, next, max);
	}
}

void xi_vr_xr_append_dev_exts(const char **dext, uint32_t *ndext, uint32_t max)
{
	uint32_t n = 0;

	if (!g_xr.inited || xi_vr_state()->fake || !g_xr.pfn_get_dev_exts)
		return;
	if (XR_FAILED(g_xr.pfn_get_dev_exts(g_xr.instance, g_xr.system_id, 0,
					    &n, NULL)) ||
	    !n)
		return;
	if (n > sizeof(g_xr.dev_exts_buf))
		n = sizeof(g_xr.dev_exts_buf);
	if (XR_SUCCEEDED(g_xr.pfn_get_dev_exts(g_xr.instance, g_xr.system_id, n,
					       &n, g_xr.dev_exts_buf))) {
		g_xr.dev_exts_buf[sizeof(g_xr.dev_exts_buf) - 1] = '\0';
		fprintf(stderr, "[recomp] vr: OpenXR dev exts: %s\n",
			g_xr.dev_exts_buf);
		append_ext_tokens(g_xr.dev_exts_buf, dext, ndext, max);
	}
}

int xi_vr_xr_create_vk_instance(const void *vk_ici, void *vk_gipa,
				void **out_vk_inst)
{
	(void)vk_ici;
	(void)vk_gipa;
	(void)out_vk_inst;
	return 0;
}

int xi_vr_xr_select_physical_device(void *vk_instance, void **out_phys_dev)
{
	VkPhysicalDevice phys = VK_NULL_HANDLE;
	XrResult r;

	if (!g_xr.inited || xi_vr_state()->fake || !g_xr.pfn_get_dev)
		return 0;
	r = g_xr.pfn_get_dev(g_xr.instance, g_xr.system_id,
			     (VkInstance)vk_instance, &phys);
	if (XR_FAILED(r) || !phys) {
		fprintf(stderr,
			"[recomp] vr: xrGetVulkanGraphicsDeviceKHR failed: %d\n",
			(int)r);
		return 0;
	}
	if (out_phys_dev)
		*out_phys_dev = (void *)phys;
	return 1;
}

int xi_vr_xr_create_vk_device(void *vk_phys, const void *vk_dci, void *vk_gipa,
			      void **out_vk_dev)
{
	(void)vk_phys;
	(void)vk_dci;
	(void)vk_gipa;
	(void)out_vk_dev;
	return 0;
}

static XrPath xr_path(const char *s)
{
	XrPath p = XR_NULL_PATH;

	xrStringToPath(g_xr.instance, s, &p);
	return p;
}

static uint32_t vr_append_hand_bindings(XrActionSuggestedBinding *b,
					uint32_t nb, const char *grip,
					const char *grip_click,
					const char *bumper)
{
	char pbuf[128];

	for (int s = 0; s < 2; ++s) {
		const char *h = s ? "/user/hand/right/input/" :
				    "/user/hand/left/input/";

		snprintf(pbuf, sizeof(pbuf), "%saim/pose", h);
		b[nb].action = g_xr.act_aim;
		b[nb++].binding = xr_path(pbuf);
		snprintf(pbuf, sizeof(pbuf), "%sgrip/pose", h);
		b[nb].action = g_xr.act_grip;
		b[nb++].binding = xr_path(pbuf);
		snprintf(pbuf, sizeof(pbuf), "%sthumbstick", h);
		b[nb].action = g_xr.act_stick;
		b[nb++].binding = xr_path(pbuf);
		snprintf(pbuf, sizeof(pbuf), "%sthumbstick/click", h);
		b[nb].action = g_xr.act_stick_press;
		b[nb++].binding = xr_path(pbuf);
		snprintf(pbuf, sizeof(pbuf), "%strigger/value", h);
		b[nb].action = g_xr.act_trigger;
		b[nb++].binding = xr_path(pbuf);
		snprintf(pbuf, sizeof(pbuf), "%s%s", h, bumper);
		b[nb].action = g_xr.act_bumper;
		b[nb++].binding = xr_path(pbuf);
		snprintf(pbuf, sizeof(pbuf), "%s%s", h, grip);
		b[nb].action = g_xr.act_grab;
		b[nb++].binding = xr_path(pbuf);
		if (!grip_click)
			continue;
		snprintf(pbuf, sizeof(pbuf), "%s%s", h, grip_click);
		b[nb].action = g_xr.act_grab_click;
		b[nb++].binding = xr_path(pbuf);
	}
	return nb;
}

static int vr_try_bind_frame_controller(void)
{
	static const char *const fc_profiles[] = {
		"/interaction_profiles/valve/frame_controller",
		"/interaction_profiles/valve/frame_controller_valve",
	};
	static const char *const fc_grips[] = { "squeeze/value", "grip/value" };
	static const char *const fc_grip_clicks[] = { "squeeze/click",
						      "grip/click", NULL };
	static const char *const fc_bumpers[] = { "bumper/click",
						  "shoulder/click" };
	XrResult last_fc = XR_ERROR_PATH_UNSUPPORTED;

	for (int pi = 0; pi < 2; ++pi) {
		for (int gi = 0; gi < 2; ++gi) {
			for (int ci = 0; ci < 3; ++ci) {
				for (int bi = 0; bi < 2; ++bi) {
					XrActionSuggestedBinding b[28];
					uint32_t nb = 0;
					XrInteractionProfileSuggestedBinding sg;
					XrResult r;

					memset(&sg, 0, sizeof(sg));
					sg.type = VR_XR_ST_SUGGESTED;
					nb = vr_append_hand_bindings(
						b, nb, fc_grips[gi],
						fc_grip_clicks[ci],
						fc_bumpers[bi]);
					b[nb].action = g_xr.act_dpad_u;
					b[nb++].binding = xr_path(
						"/user/hand/left/input/dpad_up/click");
					b[nb].action = g_xr.act_dpad_d;
					b[nb++].binding = xr_path(
						"/user/hand/left/input/dpad_down/click");
					b[nb].action = g_xr.act_dpad_l;
					b[nb++].binding = xr_path(
						"/user/hand/left/input/dpad_left/click");
					b[nb].action = g_xr.act_dpad_r;
					b[nb++].binding = xr_path(
						"/user/hand/left/input/dpad_right/click");
					b[nb].action = g_xr.act_view;
					b[nb++].binding = xr_path(
						"/user/hand/left/input/view/click");
					b[nb].action = g_xr.act_btn_a;
					b[nb++].binding = xr_path(
						"/user/hand/right/input/a/click");
					b[nb].action = g_xr.act_btn_b;
					b[nb++].binding = xr_path(
						"/user/hand/right/input/b/click");
					b[nb].action = g_xr.act_btn_x;
					b[nb++].binding = xr_path(
						"/user/hand/right/input/x/click");
					b[nb].action = g_xr.act_btn_y;
					b[nb++].binding = xr_path(
						"/user/hand/right/input/y/click");
					b[nb].action = g_xr.act_menu;
					b[nb++].binding = xr_path(
						"/user/hand/right/input/menu/click");

					sg.interactionProfile =
						xr_path(fc_profiles[pi]);
					sg.suggestedBindings = b;
					sg.countSuggestedBindings = nb;
					r = xrSuggestInteractionProfileBindings(
						g_xr.instance, &sg);
					last_fc = r;
					if (XR_FAILED(r))
						continue;
					g_xr.frame_controller_bound = 1;
					g_xr.frame_grip_click_bound =
						(fc_grip_clicks[ci] != NULL);
					fprintf(stderr,
						"[recomp] vr: controller profile %s accepted (grip=%s grip_click=%s bumper=%s)\n",
						fc_profiles[pi], fc_grips[gi],
						fc_grip_clicks[ci] ?
							fc_grip_clicks[ci] :
							"none",
						fc_bumpers[bi]);
					return 1;
				}
			}
		}
	}
	fprintf(stderr,
		"[recomp] vr: Steam Frame controller profile not accepted (OpenXR %d), using Touch/Index fallbacks\n",
		(int)last_fc);
	return 0;
}

static void create_input_actions(void)
{
	XrActionSetCreateInfo asci = { XR_TYPE_ACTION_SET_CREATE_INFO };
	XrActionCreateInfo aci;
	XrResult r;

	if (g_xr.actions_ready || !g_xr.instance)
		return;
	snprintf(asci.actionSetName, sizeof(asci.actionSetName),
		 "xionanything");
	snprintf(asci.localizedActionSetName,
		 sizeof(asci.localizedActionSetName), "XI on Anything VR");
	asci.priority = 0;
	if (XR_FAILED(
		    xrCreateActionSet(g_xr.instance, &asci, &g_xr.action_set)))
		return;

	g_xr.hand_paths[0] = xr_path("/user/hand/left");
	g_xr.hand_paths[1] = xr_path("/user/hand/right");

	/* Helper macro for creating handed/single actions */
#define MK_ACT(dst, kind, name, label, sub_n)                             \
	do {                                                              \
		memset(&aci, 0, sizeof(aci));                             \
		aci.type = XR_TYPE_ACTION_CREATE_INFO;                    \
		aci.actionType = (kind);                                  \
		snprintf(aci.actionName, sizeof(aci.actionName), "%s",    \
			 (name));                                         \
		snprintf(aci.localizedActionName,                         \
			 sizeof(aci.localizedActionName), "%s", (label)); \
		aci.countSubactionPaths = (sub_n);                        \
		aci.subactionPaths = (sub_n) ? g_xr.hand_paths : NULL;    \
		xrCreateAction(g_xr.action_set, &aci, &(dst));            \
	} while (0)

	MK_ACT(g_xr.act_aim, XR_ACTION_TYPE_POSE_INPUT, "aim", "Aim Pose", 2);
	MK_ACT(g_xr.act_grip, XR_ACTION_TYPE_POSE_INPUT, "grip", "Grip Pose",
	       2);
	MK_ACT(g_xr.act_stick, XR_ACTION_TYPE_VECTOR2F_INPUT, "stick",
	       "Thumbstick", 2);
	MK_ACT(g_xr.act_stick_press, XR_ACTION_TYPE_BOOLEAN_INPUT,
	       "stick_press", "Thumbstick Click", 2);
	MK_ACT(g_xr.act_trigger, XR_ACTION_TYPE_FLOAT_INPUT, "trigger",
	       "Trigger", 2);
	MK_ACT(g_xr.act_bumper, XR_ACTION_TYPE_BOOLEAN_INPUT, "bumper",
	       "Bumper", 2);
	MK_ACT(g_xr.act_grab, XR_ACTION_TYPE_FLOAT_INPUT, "grab", "Grip", 2);
	MK_ACT(g_xr.act_grab_click, XR_ACTION_TYPE_BOOLEAN_INPUT, "grab_click",
	       "Grip Click", 2);
	MK_ACT(g_xr.act_btn_a, XR_ACTION_TYPE_BOOLEAN_INPUT, "btn_a", "A", 0);
	MK_ACT(g_xr.act_btn_b, XR_ACTION_TYPE_BOOLEAN_INPUT, "btn_b", "B", 0);
	MK_ACT(g_xr.act_btn_x, XR_ACTION_TYPE_BOOLEAN_INPUT, "btn_x", "X", 0);
	MK_ACT(g_xr.act_btn_y, XR_ACTION_TYPE_BOOLEAN_INPUT, "btn_y", "Y", 0);
	MK_ACT(g_xr.act_dpad_u, XR_ACTION_TYPE_BOOLEAN_INPUT, "dpad_up",
	       "D-Pad Up", 0);
	MK_ACT(g_xr.act_dpad_d, XR_ACTION_TYPE_BOOLEAN_INPUT, "dpad_down",
	       "D-Pad Down", 0);
	MK_ACT(g_xr.act_dpad_l, XR_ACTION_TYPE_BOOLEAN_INPUT, "dpad_left",
	       "D-Pad Left", 0);
	MK_ACT(g_xr.act_dpad_r, XR_ACTION_TYPE_BOOLEAN_INPUT, "dpad_right",
	       "D-Pad Right", 0);
	MK_ACT(g_xr.act_view, XR_ACTION_TYPE_BOOLEAN_INPUT, "btn_view",
	       "View / Back", 0);
	MK_ACT(g_xr.act_menu, XR_ACTION_TYPE_BOOLEAN_INPUT, "btn_menu",
	       "Menu / Start", 0);
	if (g_xr.supports_eye_gaze) {
		XrActionCreateInfo aci;

		memset(&aci, 0, sizeof(aci));
		aci.type = XR_TYPE_ACTION_CREATE_INFO;
		aci.actionType = XR_ACTION_TYPE_POSE_INPUT;
		snprintf(aci.actionName, sizeof(aci.actionName), "eye_gaze");
		snprintf(aci.localizedActionName,
			 sizeof(aci.localizedActionName), "Eye Gaze");
		if (XR_FAILED(xrCreateAction(g_xr.action_set, &aci,
					     &g_xr.act_eye_gaze)))
			g_xr.act_eye_gaze = XR_NULL_HANDLE;
	}
#undef MK_ACT

	/* 1. Native Valve Steam Frame controller profile */
	vr_try_bind_frame_controller();

	/* 2. Oculus Touch fallback */
	{
		XrActionSuggestedBinding b[18];
		uint32_t nb = 0;

		b[nb].action = g_xr.act_aim;
		b[nb++].binding = xr_path("/user/hand/left/input/aim/pose");
		b[nb].action = g_xr.act_aim;
		b[nb++].binding = xr_path("/user/hand/right/input/aim/pose");
		b[nb].action = g_xr.act_stick;
		b[nb++].binding = xr_path("/user/hand/left/input/thumbstick");
		b[nb].action = g_xr.act_stick;
		b[nb++].binding = xr_path("/user/hand/right/input/thumbstick");
		b[nb].action = g_xr.act_stick_press;
		b[nb++].binding =
			xr_path("/user/hand/left/input/thumbstick/click");
		b[nb].action = g_xr.act_stick_press;
		b[nb++].binding =
			xr_path("/user/hand/right/input/thumbstick/click");
		b[nb].action = g_xr.act_trigger;
		b[nb++].binding =
			xr_path("/user/hand/left/input/trigger/value");
		b[nb].action = g_xr.act_trigger;
		b[nb++].binding =
			xr_path("/user/hand/right/input/trigger/value");
		b[nb].action = g_xr.act_grab;
		b[nb++].binding =
			xr_path("/user/hand/left/input/squeeze/value");
		b[nb].action = g_xr.act_grab;
		b[nb++].binding =
			xr_path("/user/hand/right/input/squeeze/value");
		b[nb].action = g_xr.act_btn_a;
		b[nb++].binding = xr_path("/user/hand/right/input/a/click");
		b[nb].action = g_xr.act_btn_b;
		b[nb++].binding = xr_path("/user/hand/right/input/b/click");
		b[nb].action = g_xr.act_btn_x;
		b[nb++].binding = xr_path("/user/hand/left/input/x/click");
		b[nb].action = g_xr.act_btn_y;
		b[nb++].binding = xr_path("/user/hand/left/input/y/click");
		b[nb].action = g_xr.act_menu;
		b[nb++].binding = xr_path("/user/hand/left/input/menu/click");
		XrInteractionProfileSuggestedBinding sg = {
			XR_TYPE_INTERACTION_PROFILE_SUGGESTED_BINDING
		};
		sg.interactionProfile = xr_path(
			"/interaction_profiles/oculus/touch_controller");
		sg.suggestedBindings = b;
		sg.countSuggestedBindings = nb;
		r = xrSuggestInteractionProfileBindings(g_xr.instance, &sg);
		if (XR_FAILED(r))
			fprintf(stderr,
				"[recomp] vr: Oculus Touch fallback profile rejected (OpenXR %d)\n",
				(int)r);
	}

	if (g_xr.supports_eye_gaze && g_xr.act_eye_gaze) {
		XrActionSuggestedBinding gb;
		XrInteractionProfileSuggestedBinding gsg;

		memset(&gb, 0, sizeof(gb));
		gb.action = g_xr.act_eye_gaze;
		gb.binding = xr_path("/user/eyes_ext/input/gaze_ext/pose");
		memset(&gsg, 0, sizeof(gsg));
		gsg.type = XR_TYPE_INTERACTION_PROFILE_SUGGESTED_BINDING;
		gsg.interactionProfile = xr_path(
			"/interaction_profiles/ext/eye_gaze_interaction");
		gsg.suggestedBindings = &gb;
		gsg.countSuggestedBindings = 1;
		if (XR_FAILED(xrSuggestInteractionProfileBindings(g_xr.instance,
								  &gsg))) {
			fprintf(stderr,
				"[recomp] vr: eye gaze interaction profile rejected\n");
			g_xr.supports_eye_gaze = 0;
			xi_vr_state()->has_eye_gaze = 0;
		}
	}

	g_xr.actions_ready = 1;
}

static int16_t clamp_i16_axis(float v)
{
	float s = v * 32767.0f;

	if (s > 32767.0f)
		return 32767;
	if (s < -32767.0f)
		return -32767;
	return (int16_t)s;
}

static int xr_read_bool(XrAction act, XrPath sub)
{
	XrActionStateGetInfo gi = { XR_TYPE_ACTION_STATE_GET_INFO };
	XrActionStateBoolean st = { XR_TYPE_ACTION_STATE_BOOLEAN };

	gi.action = act;
	gi.subactionPath = sub;
	if (XR_SUCCEEDED(xrGetActionStateBoolean(g_xr.session, &gi, &st)) &&
	    st.isActive && st.currentState)
		return 1;
	return 0;
}

static float xr_read_float(XrAction act, XrPath sub)
{
	XrActionStateGetInfo gi = { XR_TYPE_ACTION_STATE_GET_INFO };
	XrActionStateFloat st = { XR_TYPE_ACTION_STATE_FLOAT };

	gi.action = act;
	gi.subactionPath = sub;
	if (XR_SUCCEEDED(xrGetActionStateFloat(g_xr.session, &gi, &st)) &&
	    st.isActive)
		return st.currentState;
	return 0.0f;
}

static int vr_hit_uv_control(float u, float v)
{
	if (v >= 0.922f && v <= 0.980f) {
		if (u >= 0.243f && u <= 0.321f)
			return 1; /* Move */
		if (u >= 0.329f && u <= 0.415f)
			return 2; /* Size */
		if (u >= 0.423f && u <= 0.529f)
			return 3; /* Lying */
		if (u >= 0.537f && u <= 0.607f)
			return 4; /* Center */
		if (u >= 0.615f && u <= 0.677f)
			return 5; /* Reset */
		if (u >= 0.685f && u <= 0.757f)
			return 8; /* Menu */
	}
	if (v >= 0.895f && u >= 0.940f)
		return 7; /* bottom-right curved resize arc */
	return 0;
}

static void vr_quat_rotate_inv(const XrQuaternionf *q, const float v[3],
			       float out[3])
{
	float tx = 2.0f * (-q->y * v[2] + q->z * v[1]);
	float ty = 2.0f * (-q->z * v[0] + q->x * v[2]);
	float tz = 2.0f * (-q->x * v[1] + q->y * v[0]);

	out[0] = v[0] + q->w * tx + (-q->y * tz + q->z * ty);
	out[1] = v[1] + q->w * ty + (-q->z * tx + q->x * tz);
	out[2] = v[2] + q->w * tz + (-q->x * ty + q->y * tx);
}

static void vr_panel_quat(const struct xi_vr_settings *c, XrQuaternionf *out)
{
	float down_rad = c->ui_down * (3.14159265f / 180.0f);
	float yaw_rad = c->ui_yaw * (3.14159265f / 180.0f);
	float hy = -yaw_rad * 0.5f;
	float hp = -down_rad * 0.5f;
	float qy_y = sinf(hy), qy_w = cosf(hy);
	float qp_x = sinf(hp), qp_w = cosf(hp);

	out->x = qy_w * qp_x;
	out->y = qy_y * qp_w;
	out->z = -qy_y * qp_x;
	out->w = qy_w * qp_w;
}

static void vr_ray_angles(const float d[3], float *yaw_deg, float *pitch_deg)
{
	const float rad2deg = 180.0f / 3.14159265f;
	float horiz = sqrtf(d[0] * d[0] + d[2] * d[2]);
	*yaw_deg = atan2f(d[0], -d[2]) * rad2deg;
	*pitch_deg = atan2f(-d[1], horiz) * rad2deg;
}

static int vr_hit_ui_ray(const struct xi_vr_runtime_state *st,
			 const XrPosef *aim, float *out_u, float *out_v)
{
	const float deg2rad = 3.14159265f / 180.0f;
	XrQuaternionf pq;
	float orig_in[3] = { aim->position.x, aim->position.y,
			     aim->position.z };
	float fwd_in[3] = { 0.0f, 0.0f, -1.0f };
	float dw[3], o[3], d[3], dl;
	float aspect = (st->ui_w && st->ui_h) ?
			       (float)st->ui_w / (float)st->ui_h :
			       (16.0f / 9.0f);
	float central = st->cfg.ui_size * deg2rad;
	float half_a = central * 0.5f;
	float R = st->cfg.ui_dist;

	if (R <= 0.05f || central <= 0.01f)
		return 0;
	vr_panel_quat(&st->cfg, &pq);
	/* Transform ray origin and direction into panel-local space */
	vr_quat_rotate_inv(&pq, orig_in, o);
	{
		float tx = 2.0f * (aim->orientation.y * fwd_in[2] -
				   aim->orientation.z * fwd_in[1]);
		float ty = 2.0f * (aim->orientation.z * fwd_in[0] -
				   aim->orientation.x * fwd_in[2]);
		float tz = 2.0f * (aim->orientation.x * fwd_in[1] -
				   aim->orientation.y * fwd_in[0]);
		dw[0] = fwd_in[0] + aim->orientation.w * tx +
			(aim->orientation.y * tz - aim->orientation.z * ty);
		dw[1] = fwd_in[1] + aim->orientation.w * ty +
			(aim->orientation.z * tx - aim->orientation.x * tz);
		dw[2] = fwd_in[2] + aim->orientation.w * tz +
			(aim->orientation.x * ty - aim->orientation.y * tx);
	}
	vr_quat_rotate_inv(&pq, dw, d);
	dl = sqrtf(d[0] * d[0] + d[1] * d[1] + d[2] * d[2]);
	if (dl < 1e-6f)
		return 0;
	d[0] /= dl;
	d[1] /= dl;
	d[2] /= dl;

	if (g_xr.has_cylinder) {
		float a = d[0] * d[0] + d[2] * d[2];
		float b = 2.0f * (o[0] * d[0] + o[2] * d[2]);
		float c = o[0] * o[0] + o[2] * o[2] - R * R;
		float disc, sq, t = -1.0f;
		float px, py, pz, theta, h, u, v;

		if (a <= 1e-6f)
			return 0;
		disc = b * b - 4.0f * a * c;
		if (disc < 0.0f)
			return 0;
		sq = sqrtf(disc);
		if (c < 0.0f) {
			t = (-b + sq) / (2.0f * a);
		} else {
			float t0 = (-b - sq) / (2.0f * a);
			float t1 = (-b + sq) / (2.0f * a);

			if (t0 > 0.05f && (o[2] + t0 * d[2]) < 0.0f)
				t = t0;
			else if (t1 > 0.05f && (o[2] + t1 * d[2]) < 0.0f)
				t = t1;
		}
		if (t <= 0.05f || t >= 6.0f)
			return 0;
		px = o[0] + d[0] * t;
		py = o[1] + d[1] * t;
		pz = o[2] + d[2] * t;
		theta = atan2f(px, -pz);
		h = (R * central) / aspect;
		if (fabsf(theta) > half_a * 1.04f || fabsf(py) > h * 0.52f)
			return 0;
		u = 0.5f + theta / central;
		v = 0.5f - py / h;
		*out_u = u < 0.0f ? 0.0f : u > 1.0f ? 1.0f : u;
		*out_v = v < 0.0f ? 0.0f : v > 1.0f ? 1.0f : v;
		return 1;
	}

	if (fabsf(d[2]) <= 1e-4f)
		return 0;
	{
		float t = (-R - o[2]) / d[2];
		float px, py, pw, ph, u, v;

		if (t <= 0.05f || t >= 6.0f)
			return 0;
		px = o[0] + d[0] * t;
		py = o[1] + d[1] * t;
		pw = 2.0f * R * tanf(half_a);
		ph = pw / aspect;
		if (fabsf(px) > pw * 0.52f || fabsf(py) > ph * 0.52f)
			return 0;
		u = 0.5f + px / pw;
		v = 0.5f - py / ph;
		*out_u = u < 0.0f ? 0.0f : u > 1.0f ? 1.0f : u;
		*out_v = v < 0.0f ? 0.0f : v > 1.0f ? 1.0f : v;
		return 1;
	}
}

static void xr_quat_rotate(const XrQuaternionf *q, const float v[3],
			   float out[3]);

#ifndef _WIN32
static void vr_kb_close(void)
{
	if (g_xr.kb_shm) {
		munmap(g_xr.kb_shm, XIFO_KB_SHM_SIZE);
		g_xr.kb_shm = NULL;
	}
	if (g_xr.kb_fd > 0) {
		close(g_xr.kb_fd);
		g_xr.kb_fd = -1;
	}
	g_xr.kb_logged_once = 0;
}

static int vr_kb_ensure_open(void)
{
	uint64_t now;
	int fd;
	void *p;
	struct xifo_vr_kb_shm *shm;

	if (g_xr.kb_shm)
		return 1;
	now = vr_mono_ns();
	if (g_xr.kb_last_try_ns && (now - g_xr.kb_last_try_ns) < 2000000000ull)
		return 0;
	g_xr.kb_last_try_ns = now;
	fd = open(XIFO_KB_SHM_PATH, O_RDWR);
	if (fd < 0)
		return 0;
	p = mmap(NULL, XIFO_KB_SHM_SIZE, PROT_READ | PROT_WRITE, MAP_SHARED, fd,
		 0);
	if (p == MAP_FAILED) {
		close(fd);
		return 0;
	}
	shm = (struct xifo_vr_kb_shm *)p;
	if (__atomic_load_n(&shm->magic, __ATOMIC_ACQUIRE) !=
		    XIFO_KB_SHM_MAGIC ||
	    __atomic_load_n(&shm->version, __ATOMIC_ACQUIRE) !=
		    XIFO_KB_SHM_VERSION) {
		munmap(p, XIFO_KB_SHM_SIZE);
		close(fd);
		return 0;
	}
	g_xr.kb_fd = fd;
	g_xr.kb_shm = shm;
	if (!g_xr.kb_logged_once) {
		g_xr.kb_logged_once = 1;
		fprintf(stderr,
			"[recomp] vr: connected to %s (SteamVR virtual keyboard ready)\n",
			XIFO_KB_SHM_PATH);
	}
	return 1;
}

static void vr_kb_toggle(void)
{
	uint32_t req;

	if (!vr_kb_ensure_open()) {
		fprintf(stderr,
			"[recomp] vr: cannot toggle SteamVR keyboard (%s unavailable)\n",
			XIFO_KB_SHM_PATH);
		return;
	}
	req = __atomic_fetch_add(&g_xr.kb_shm->toggle_req, 1u,
				 __ATOMIC_SEQ_CST) +
	      1u;
	fprintf(stderr,
		"[recomp] vr: toggled SteamVR virtual keyboard (req=%u)\n",
		req);
}

static void vr_update_panel_drag(struct xi_vr_runtime_state *st, int ph,
				 float ray_yaw, float ray_pitch,
				 const float sx[2], const float sy[2], float dt)
{
	float dyaw = ray_yaw - g_xr.drag_start_ray_yaw;
	float dpitch = ray_pitch - g_xr.drag_start_ray_pitch;

	if (g_xr.drag_mode == 1 || g_xr.drag_mode == 5) {
		float ny = g_xr.drag_start_yaw + dyaw;
		float nd = g_xr.drag_start_down + dpitch;

		st->cfg.ui_yaw = ny < -75.0f ? -75.0f : ny > 75.0f ? 75.0f : ny;
		st->cfg.ui_down = nd < -60.0f ? -60.0f :
				  nd > 60.0f  ? 60.0f :
						nd;
		if (fabsf(sy[ph]) > 0.2f) {
			float ndist = st->cfg.ui_dist + sy[ph] * 1.5f * dt;

			st->cfg.ui_dist = ndist < 0.5f ? 0.5f :
					  ndist > 5.0f ? 5.0f :
							 ndist;
		}
		if (g_xr.drag_mode == 5 && fabsf(sx[ph]) > 0.2f) {
			float nw = st->cfg.ui_size + sx[ph] * 45.0f * dt;

			st->cfg.ui_size = nw < 20.0f  ? 20.0f :
					  nw > 140.0f ? 140.0f :
							nw;
		}
	} else if (g_xr.drag_mode == 2 || g_xr.drag_mode == 4) {
		float nw = g_xr.drag_start_width + dyaw * 2.0f;

		st->cfg.ui_size = nw < 20.0f  ? 20.0f :
				  nw > 140.0f ? 140.0f :
						nw;
	}
}

static void vr_filter_pointer_hit(float raw_u, float raw_v, float dt,
				  int pre_click)
{
	float ptr_dt = dt;
	float da, rdu, rdv, speed, mc, cutoff, a, dx, dy, deadband;
#ifndef _WIN32
	uint64_t pnow = vr_mono_ns();

	if (g_xr.ptr_last_ns) {
		float pd = (float)(pnow - g_xr.ptr_last_ns) * 1e-9f;

		if (pd >= 0.008f && pd <= 0.05f)
			ptr_dt = pd;
	}
	g_xr.ptr_last_ns = pnow;
#endif
	if (!g_xr.oe_init) {
		g_xr.oe_init = 1;
		g_xr.oe_u = raw_u;
		g_xr.oe_v = raw_v;
		g_xr.oe_du = 0.0f;
		g_xr.oe_dv = 0.0f;
		g_xr.ui_ptr_u = raw_u;
		g_xr.ui_ptr_v = raw_v;
		return;
	}
	da = one_euro_alpha(0.8f, ptr_dt);
	rdu = (raw_u - g_xr.oe_u) / ptr_dt;
	rdv = (raw_v - g_xr.oe_v) / ptr_dt;
	g_xr.oe_du += (rdu - g_xr.oe_du) * da;
	g_xr.oe_dv += (rdv - g_xr.oe_dv) * da;
	speed = sqrtf(g_xr.oe_du * g_xr.oe_du + g_xr.oe_dv * g_xr.oe_dv);
	mc = pre_click ? 0.20f : 0.65f;
	cutoff = mc + 8.0f * speed;
	a = one_euro_alpha(cutoff, ptr_dt);
	g_xr.oe_u += (raw_u - g_xr.oe_u) * a;
	g_xr.oe_v += (raw_v - g_xr.oe_v) * a;
	dx = g_xr.oe_u - g_xr.ui_ptr_u;
	dy = g_xr.oe_v - g_xr.ui_ptr_v;
	deadband = pre_click ? 0.0045f : 0.0018f;
	if (sqrtf(dx * dx + dy * dy) >= deadband) {
		g_xr.ui_ptr_u = g_xr.oe_u;
		g_xr.ui_ptr_v = g_xr.oe_v;
	}
}

static void vr_handle_dock_click(struct xi_vr_runtime_state *st, int zone,
				 float ray_yaw, float ray_pitch)
{
	switch (zone) {
	case 1:
		g_xr.drag_mode = 1;
		g_xr.drag_start_ray_yaw = ray_yaw;
		g_xr.drag_start_ray_pitch = ray_pitch;
		g_xr.drag_start_yaw = st->cfg.ui_yaw;
		g_xr.drag_start_down = st->cfg.ui_down;
		break;
	case 2:
		g_xr.drag_mode = 2;
		g_xr.drag_start_ray_yaw = ray_yaw;
		g_xr.drag_start_width = st->cfg.ui_size;
		break;
	case 3:
		st->cfg.lying = !st->cfg.lying;
		g_xr.recenter_pending = 1;
		g_xr.settings_dirty = 1;
		break;
	case 4:
		g_xr.recenter_pending = 1;
		break;
	case 5:
		st->cfg.ui_dist = 1.5f;
		st->cfg.ui_size = 70.0f;
		st->cfg.ui_down = 10.0f;
		st->cfg.ui_yaw = 0.0f;
		g_xr.settings_dirty = 1;
		break;
	case 7:
		g_xr.drag_mode = 4;
		g_xr.drag_start_ray_yaw = ray_yaw;
		g_xr.drag_start_width = st->cfg.ui_size;
		break;
	case 8:
		st->menu_toggle_seq++;
		break;
	}
}

static void vr_apply_pointer_hit(struct xi_vr_runtime_state *st, float raw_u,
				 float raw_v, float dt, int pre_click,
				 float ray_yaw, float ray_pitch, int lmb_now,
				 int lmb_pressed, int rmb_now, float sy_ph)
{
	int zone;

	vr_filter_pointer_hit(raw_u, raw_v, dt, pre_click);
	zone = vr_hit_uv_control(g_xr.ui_ptr_u, g_xr.ui_ptr_v);
	st->hover_zone = zone;
	if (zone != 0) {
		if (lmb_pressed)
			vr_handle_dock_click(st, zone, ray_yaw, ray_pitch);
		st->pointer_lmb = 0;
		st->pointer_rmb = 0;
		return;
	}
	st->pointer_lmb = lmb_now;
	st->pointer_rmb = rmb_now;
	if (fabsf(sy_ph) > 0.25f)
		st->pointer_wheel += sy_ph * 10.0f * dt;
}

static void vr_kb_poll(struct xi_vr_runtime_state *st)
{
	if (st->vr_kb_toggle_req) {
		st->vr_kb_toggle_req = 0;
		vr_kb_toggle();
	}
	if (vr_kb_ensure_open()) {
		struct xifo_vr_kb_shm *shm = g_xr.kb_shm;
		uint32_t head, tail;

		st->kb_visible = (__atomic_load_n(&shm->kb_visible,
						  __ATOMIC_ACQUIRE) != 0);
		head = __atomic_load_n(&shm->head, __ATOMIC_ACQUIRE);
		tail = shm->tail;
		while (tail != head) {
			struct xifo_vr_kb_event ev =
				shm->ring[tail % XIFO_KB_RING_CAP];

			if (ev.kind == XIFO_KB_KIND_CHAR)
				user32_vr_kb_push_char(ev.code);
			else if (ev.kind == XIFO_KB_KIND_VKEY)
				user32_vr_kb_push_vkey(ev.code, ev.flags);
			tail++;
		}
		__atomic_store_n(&shm->tail, tail, __ATOMIC_RELEASE);
	} else {
		st->kb_visible = 0;
	}
	user32_vr_kb_step();
}
#endif

static void sync_input_actions(void)
{
	struct xi_vr_runtime_state *st = xi_vr_state();
	XrActiveActionSet aas = { 0 };
	XrActionsSyncInfo si = { XR_TYPE_ACTIONS_SYNC_INFO };
	XrActionStateGetInfo gi = { XR_TYPE_ACTION_STATE_GET_INFO };
	XrActionStateVector2f v2;
	uint16_t btns = 0;
	float trig[2], grab[2], sx[2], sy[2];
	int bumper[2], stick_press[2];
	int grab_now[2];
	int both_grips;
	float dt = (st->xr_period_ms > 1.0f) ? (st->xr_period_ms * 1e-3f) :
					       (1.0f / 90.0f);

#ifndef _WIN32
	vr_kb_poll(st);
#endif
	if (!g_xr.actions_attached || !g_xr.session_running)
		return;
	aas.actionSet = g_xr.action_set;
	si.countActiveActionSets = 1;
	si.activeActionSets = &aas;
	if (XR_FAILED(xrSyncActions(g_xr.session, &si)))
		return;

	for (int s = 0; s < 2; ++s) {
		trig[s] = xr_read_float(g_xr.act_trigger, g_xr.hand_paths[s]);
		grab[s] = xr_read_float(g_xr.act_grab, g_xr.hand_paths[s]);
		grab_now[s] =
			g_xr.frame_grip_click_bound ?
				xr_read_bool(g_xr.act_grab_click,
					     g_xr.hand_paths[s]) :
				(grab[s] > (g_xr.grab_prev[s] ? 0.65f : 0.85f));
		bumper[s] = xr_read_bool(g_xr.act_bumper, g_xr.hand_paths[s]);
		stick_press[s] =
			xr_read_bool(g_xr.act_stick_press, g_xr.hand_paths[s]);
		memset(&v2, 0, sizeof(v2));
		v2.type = XR_TYPE_ACTION_STATE_VECTOR2F;
		gi.action = g_xr.act_stick;
		gi.subactionPath = g_xr.hand_paths[s];
		if (XR_SUCCEEDED(
			    xrGetActionStateVector2f(g_xr.session, &gi, &v2)) &&
		    v2.isActive) {
			sx[s] = v2.currentState.x;
			sy[s] = v2.currentState.y;
		} else {
			sx[s] = sy[s] = 0.0f;
		}
	}

	/* Double hard grip rising edge toggles SteamVR virtual keyboard */
	both_grips = grab_now[0] && grab_now[1];
	if (both_grips && !g_xr.both_grab_prev) {
#ifndef _WIN32
		vr_kb_toggle();
#endif
		if (g_xr.ui_ptr_hand >= 0) {
			g_xr.ui_ptr_hand = -1;
			if (g_xr.drag_mode != 0) {
				g_xr.drag_mode = 0;
				g_xr.settings_dirty = 1;
			}
		}
	}
	g_xr.both_grab_prev = both_grips;
	/* Both grips held simultaneously: consume without toggling pointer */
	if (both_grips) {
		g_xr.both_grab_consumed[0] = 1;
		g_xr.both_grab_consumed[1] = 1;
	}
	/* Single hard grip click (release edge) toggles pointer mode. */
	for (int s = 0; s < 2; ++s) {
		if (g_xr.grab_prev[s] && !grab_now[s]) {
			if (g_xr.both_grab_consumed[s]) {
				g_xr.both_grab_consumed[s] = 0;
			} else if (st->kb_visible) {
				/* Ignore single grip toggle while typing */
			} else if (g_xr.ui_ptr_hand >= 0) {
				g_xr.ui_ptr_hand = -1;
				if (g_xr.drag_mode != 0) {
					g_xr.drag_mode = 0;
					g_xr.settings_dirty = 1;
				}
			} else {
				g_xr.ui_ptr_hand = s;
			}
		}
		if (!grab_now[s])
			g_xr.both_grab_consumed[s] = 0;
		g_xr.grab_prev[s] = grab_now[s];
	}

	if (st->kb_visible) {
		g_xr.ui_ptr_hand = -1;
		g_xr.ptr_lmb_prev = 0;
		g_xr.ptr_recenter_prev = 0;
		g_xr.ptr_lying_prev = 0;
		g_xr.oe_init = 0;
		st->pointer_mode = 0;
		st->pointer_active = 0;
		st->pointer_lmb = 0;
		st->pointer_rmb = 0;
		st->dock_open = 0;
		st->hover_zone = 0;
		st->drag_mode = 0;
		st->pad.buttons = 0;
		st->pad.lt = 0;
		st->pad.rt = 0;
		st->pad.lx = st->pad.ly = st->pad.rx = st->pad.ry = 0;
		st->pad.active = 1;
		return;
	}

	if (g_xr.ui_ptr_hand >= 0 &&
	    g_xr.aim_space[g_xr.ui_ptr_hand] != XR_NULL_HANDLE) {
		int ph = g_xr.ui_ptr_hand;
		int oh = 1 - ph;
		XrSpaceLocation loc = { XR_TYPE_SPACE_LOCATION };
		const XrSpaceLocationFlags need =
			XR_SPACE_LOCATION_ORIENTATION_VALID_BIT |
			XR_SPACE_LOCATION_POSITION_VALID_BIT;
		int have_pose =
			XR_SUCCEEDED(xrLocateSpace(
				g_xr.aim_space[ph], g_xr.local_space,
				g_xr.frame_state.predictedDisplayTime, &loc)) &&
			((loc.locationFlags & need) == need);
		int lmb_now = trig[ph] > (st->pointer_lmb ? 0.35f : 0.55f);
		int rmb_now = trig[oh] > (st->pointer_rmb ? 0.35f : 0.55f);
		int lmb_pressed = lmb_now && !g_xr.ptr_lmb_prev;
		int stick_click_now = stick_press[0] || stick_press[1];
		int other_bumper_now = bumper[oh];
		int hit = 0;

		g_xr.ptr_lmb_prev = lmb_now;
		/* Suppress game controller input in VR pointer mode. */
		st->pad.buttons = 0;
		st->pad.lt = 0;
		st->pad.rt = 0;
		st->pad.lx = st->pad.ly = st->pad.rx = st->pad.ry = 0;
		st->pad.active = 1;

		/* Stick click: recenter immediately */
		if (stick_click_now && !g_xr.ptr_recenter_prev)
			g_xr.recenter_pending = 1;
		g_xr.ptr_recenter_prev = stick_click_now;

		/* Other-hand bumper: toggle lying mode + recenter + save. */
		if (other_bumper_now && !g_xr.ptr_lying_prev) {
			st->cfg.lying = !st->cfg.lying;
			g_xr.recenter_pending = 1;
			g_xr.settings_dirty = 1;
		}
		g_xr.ptr_lying_prev = other_bumper_now;

		st->pointer_mode = 1;
		st->dock_open = 1;
		st->hover_zone = 0;

		if (have_pose) {
			float fwd_in[3] = { 0.0f, 0.0f, -1.0f };
			float ray_dir[3];
			float ray_yaw = 0.0f, ray_pitch = 0.0f;

			xr_quat_rotate(&loc.pose.orientation, fwd_in, ray_dir);
			vr_ray_angles(ray_dir, &ray_yaw, &ray_pitch);

			/* Same-hand bumper: hold to drag or scale panel. */
			if (bumper[ph]) {
				if (g_xr.drag_mode != 5) {
					g_xr.drag_mode = 5;
					g_xr.drag_start_ray_yaw = ray_yaw;
					g_xr.drag_start_ray_pitch = ray_pitch;
					g_xr.drag_start_yaw = st->cfg.ui_yaw;
					g_xr.drag_start_down = st->cfg.ui_down;
					g_xr.drag_start_width = st->cfg.ui_size;
				}
			} else if (g_xr.drag_mode == 5) {
				g_xr.drag_mode = 0;
				g_xr.settings_dirty = 1;
			}

			if (g_xr.drag_mode != 0) {
				if (g_xr.drag_mode != 5 && !lmb_now) {
					g_xr.drag_mode = 0;
					g_xr.settings_dirty = 1;
				} else {
					vr_update_panel_drag(st, ph, ray_yaw,
							     ray_pitch, sx, sy,
							     dt);
				}
				st->pointer_lmb = 0;
				st->pointer_rmb = 0;
			} else {
				float raw_u = 0.5f, raw_v = 0.5f;

				if (vr_hit_ui_ray(st, &loc.pose, &raw_u,
						  &raw_v)) {
					int pre_click = (trig[ph] > 0.12f) &&
							!lmb_now;

					vr_apply_pointer_hit(
						st, raw_u, raw_v, dt, pre_click,
						ray_yaw, ray_pitch, lmb_now,
						lmb_pressed, rmb_now, sy[ph]);
					hit = 1;
				} else {
					g_xr.oe_init = 0;
#ifndef _WIN32
					g_xr.ptr_last_ns = 0;
#endif
					st->pointer_lmb = 0;
					st->pointer_rmb = 0;
				}
			}
		} else {
			g_xr.oe_init = 0;
			st->pointer_lmb = 0;
			st->pointer_rmb = 0;
		}
		st->pointer_active = (hit || g_xr.drag_mode != 0);
		st->pointer_u = g_xr.ui_ptr_u;
		st->pointer_v = g_xr.ui_ptr_v;
		st->drag_mode = g_xr.drag_mode;
		if (g_xr.settings_dirty && st->settings_path[0]) {
			g_xr.settings_dirty = 0;
			xi_vr_settings_save(st->settings_path);
		}
		return;
	}

	g_xr.ptr_lmb_prev = 0;
	g_xr.ptr_recenter_prev = 0;
	g_xr.ptr_lying_prev = 0;
	g_xr.oe_init = 0;
#ifndef _WIN32
	g_xr.ptr_last_ns = 0;
#endif
	st->pointer_mode = 0;
	st->pointer_active = 0;
	st->pointer_lmb = 0;
	st->pointer_rmb = 0;
	st->dock_open = 0;
	st->hover_zone = 0;
	st->drag_mode = 0;
	if (g_xr.settings_dirty && st->settings_path[0]) {
		g_xr.settings_dirty = 0;
		xi_vr_settings_save(st->settings_path);
	}

	if (xr_read_bool(g_xr.act_dpad_u, XR_NULL_PATH))
		btns |= 0x0001;
	if (xr_read_bool(g_xr.act_dpad_d, XR_NULL_PATH))
		btns |= 0x0002;
	if (xr_read_bool(g_xr.act_dpad_l, XR_NULL_PATH))
		btns |= 0x0004;
	if (xr_read_bool(g_xr.act_dpad_r, XR_NULL_PATH))
		btns |= 0x0008;
	if (xr_read_bool(g_xr.act_menu, XR_NULL_PATH))
		btns |= 0x0010;
	if (xr_read_bool(g_xr.act_view, XR_NULL_PATH))
		btns |= 0x0020;
	if (stick_press[0])
		btns |= 0x0040;
	if (stick_press[1])
		btns |= 0x0080;
	if (bumper[0])
		btns |= 0x0100;
	if (bumper[1])
		btns |= 0x0200;
	if (!g_xr.frame_controller_bound) {
		if (grab[0] > 0.55f)
			btns |= 0x0100;
		if (grab[1] > 0.55f)
			btns |= 0x0200;
	}
	if (xr_read_bool(g_xr.act_btn_a, XR_NULL_PATH))
		btns |= 0x1000;
	if (xr_read_bool(g_xr.act_btn_b, XR_NULL_PATH))
		btns |= 0x2000;
	if (xr_read_bool(g_xr.act_btn_x, XR_NULL_PATH))
		btns |= 0x4000;
	if (xr_read_bool(g_xr.act_btn_y, XR_NULL_PATH))
		btns |= 0x8000;

	st->pad.buttons = btns;
	st->pad.lt = (uint8_t)(trig[0] * 255.0f);
	st->pad.rt = (uint8_t)(trig[1] * 255.0f);
	st->pad.lx = clamp_i16_axis(sx[0]);
	st->pad.ly = clamp_i16_axis(sy[0]);
	st->pad.rx = clamp_i16_axis(sx[1]);
	st->pad.ry = clamp_i16_axis(sy[1]);
	st->pad.active = 1;
	{
		int rec_now = ((btns & 0x00C0u) == 0x00C0u);

		if (rec_now && !g_xr.manual_recenter_prev)
			g_xr.recenter_pending = 1;
		g_xr.manual_recenter_prev = rec_now;
	}
	if (!g_xr.pad_logged_once &&
	    (st->pad.buttons || st->pad.lt > 20 || st->pad.rt > 20 ||
	     abs(st->pad.lx) > 6000 || abs(st->pad.ly) > 6000 ||
	     abs(st->pad.rx) > 6000 || abs(st->pad.ry) > 6000)) {
		g_xr.pad_logged_once = 1;
		fprintf(stderr,
			"[recomp] vr: first OpenXR controller input (btns=%04x lt=%u rt=%u l=%d,%d r=%d,%d frame_ctrl=%d)\n",
			st->pad.buttons, st->pad.lt, st->pad.rt, st->pad.lx,
			st->pad.ly, st->pad.rx, st->pad.ry,
			g_xr.frame_controller_bound);
	}
}

static void create_reference_spaces(void)
{
	struct xi_vr_runtime_state *st = xi_vr_state();
	XrReferenceSpaceCreateInfo sci;
	float pitch = st->cfg.lying ? (3.14159265f * 0.4f) : 0.0f;

	if (g_xr.base_local_space == XR_NULL_HANDLE) {
		memset(&sci, 0, sizeof(sci));
		sci.type = XR_TYPE_REFERENCE_SPACE_CREATE_INFO;
		sci.referenceSpaceType = XR_REFERENCE_SPACE_TYPE_LOCAL;
		sci.poseInReferenceSpace.orientation.w = 1.0f;
		xrCreateReferenceSpace(g_xr.session, &sci,
				       &g_xr.base_local_space);
	}

	if (g_xr.local_space != XR_NULL_HANDLE)
		xrDestroySpace(g_xr.local_space);
	memset(&sci, 0, sizeof(sci));
	sci.type = XR_TYPE_REFERENCE_SPACE_CREATE_INFO;
	sci.referenceSpaceType = XR_REFERENCE_SPACE_TYPE_LOCAL;
	sci.poseInReferenceSpace.orientation.x = sinf(pitch * 0.5f);
	sci.poseInReferenceSpace.orientation.w = cosf(pitch * 0.5f);
	xrCreateReferenceSpace(g_xr.session, &sci, &g_xr.local_space);

	if (g_xr.view_space == XR_NULL_HANDLE) {
		memset(&sci, 0, sizeof(sci));
		sci.type = XR_TYPE_REFERENCE_SPACE_CREATE_INFO;
		sci.referenceSpaceType = XR_REFERENCE_SPACE_TYPE_VIEW;
		sci.poseInReferenceSpace.orientation.w = 1.0f;
		xrCreateReferenceSpace(g_xr.session, &sci, &g_xr.view_space);
	}
	g_xr.recenter_pending = 1;
}

static void xr_quat_rotate(const XrQuaternionf *q, const float v[3],
			   float out[3])
{
	float tx = 2.0f * (q->y * v[2] - q->z * v[1]);
	float ty = 2.0f * (q->z * v[0] - q->x * v[2]);
	float tz = 2.0f * (q->x * v[1] - q->y * v[0]);

	out[0] = v[0] + q->w * tx + (q->y * tz - q->z * ty);
	out[1] = v[1] + q->w * ty + (q->z * tx - q->x * tz);
	out[2] = v[2] + q->w * tz + (q->x * ty - q->y * tx);
}

static void xr_vec_norm(float v[3])
{
	float len = sqrtf(v[0] * v[0] + v[1] * v[1] + v[2] * v[2]);

	if (len > 1e-6f) {
		v[0] /= len;
		v[1] /= len;
		v[2] /= len;
	}
}

static void xr_vec_cross(const float a[3], const float b[3], float out[3])
{
	out[0] = a[1] * b[2] - a[2] * b[1];
	out[1] = a[2] * b[0] - a[0] * b[2];
	out[2] = a[0] * b[1] - a[1] * b[0];
}

static void xr_basis_to_quat(const float x[3], const float y[3],
			     const float z[3], XrQuaternionf *out)
{
	float tr = x[0] + y[1] + z[2];

	if (tr > 0.0f) {
		float s = sqrtf(tr + 1.0f) * 2.0f;

		out->w = 0.25f * s;
		out->x = (y[2] - z[1]) / s;
		out->y = (z[0] - x[2]) / s;
		out->z = (x[1] - y[0]) / s;
	} else if (x[0] > y[1] && x[0] > z[2]) {
		float s = sqrtf(1.0f + x[0] - y[1] - z[2]) * 2.0f;

		out->w = (y[2] - z[1]) / s;
		out->x = 0.25f * s;
		out->y = (y[0] + x[1]) / s;
		out->z = (z[0] + x[2]) / s;
	} else if (y[1] > z[2]) {
		float s = sqrtf(1.0f + y[1] - x[0] - z[2]) * 2.0f;

		out->w = (z[0] - x[2]) / s;
		out->x = (y[0] + x[1]) / s;
		out->y = 0.25f * s;
		out->z = (z[1] + y[2]) / s;
	} else {
		float s = sqrtf(1.0f + z[2] - x[0] - y[1]) * 2.0f;

		out->w = (x[1] - y[0]) / s;
		out->x = (z[0] + x[2]) / s;
		out->y = (z[1] + y[2]) / s;
		out->z = 0.25f * s;
	}
}

static int xr_try_recenter(void)
{
	struct xi_vr_runtime_state *st = xi_vr_state();
	XrSpaceLocation loc;
	XrReferenceSpaceCreateInfo sci;
	XrPosef pose;
	XrSpace next_space = XR_NULL_HANDLE;
	const XrSpaceLocationFlags need =
		XR_SPACE_LOCATION_ORIENTATION_VALID_BIT |
		XR_SPACE_LOCATION_POSITION_VALID_BIT;
	float yaw_deg = 0.0f;

	if (!g_xr.session || g_xr.base_local_space == XR_NULL_HANDLE ||
	    g_xr.view_space == XR_NULL_HANDLE)
		return 0;
	memset(&loc, 0, sizeof(loc));
	loc.type = XR_TYPE_SPACE_LOCATION;
	if (XR_FAILED(xrLocateSpace(g_xr.view_space, g_xr.base_local_space,
				    g_xr.frame_state.predictedDisplayTime,
				    &loc)))
		return 0;
	if ((loc.locationFlags & need) != need)
		return 0;

	pose = loc.pose;
	{
		const XrQuaternionf q = loc.pose.orientation;
		float yaw = atan2f(2.0f * (q.w * q.y + q.x * q.z),
				   1.0f - 2.0f * (q.y * q.y + q.x * q.x));
		yaw_deg = yaw * (180.0f / 3.14159265f);
		if (!st->cfg.lying) {
			pose.orientation.x = 0.0f;
			pose.orientation.y = sinf(yaw * 0.5f);
			pose.orientation.z = 0.0f;
			pose.orientation.w = cosf(yaw * 0.5f);
		} else {
			float f_in[3] = { 0.0f, 0.0f, -1.0f };
			float r_in[3] = { 1.0f, 0.0f, 0.0f };
			float fwd[3], r_head[3], r_proj[3], n;

			xr_quat_rotate(&q, f_in, fwd);
			xr_vec_norm(fwd);
			xr_quat_rotate(&q, r_in, r_head);
			xr_vec_norm(r_head);
			r_proj[0] = r_head[0];
			r_proj[1] = 0.0f;
			r_proj[2] = r_head[2];
			if (sqrtf(r_proj[0] * r_proj[0] +
				  r_proj[2] * r_proj[2]) > 0.15f) {
				float y_app[3], x_app[3], z_app[3];

				xr_vec_norm(r_proj);
				xr_vec_cross(r_proj, fwd, y_app);
				xr_vec_norm(y_app);
				xr_vec_cross(fwd, y_app, x_app);
				xr_vec_norm(x_app);
				z_app[0] = -fwd[0];
				z_app[1] = -fwd[1];
				z_app[2] = -fwd[2];
				xr_basis_to_quat(x_app, y_app, z_app,
						 &pose.orientation);
			}
			n = sqrtf(pose.orientation.x * pose.orientation.x +
				  pose.orientation.y * pose.orientation.y +
				  pose.orientation.z * pose.orientation.z +
				  pose.orientation.w * pose.orientation.w);
			if (isfinite(n) && n > 1e-4f) {
				pose.orientation.x /= n;
				pose.orientation.y /= n;
				pose.orientation.z /= n;
				pose.orientation.w /= n;
			} else {
				pose.orientation.x = 0.0f;
				pose.orientation.y = 0.0f;
				pose.orientation.z = 0.0f;
				pose.orientation.w = 1.0f;
			}
		}
	}

	memset(&sci, 0, sizeof(sci));
	sci.type = XR_TYPE_REFERENCE_SPACE_CREATE_INFO;
	sci.referenceSpaceType = XR_REFERENCE_SPACE_TYPE_LOCAL;
	sci.poseInReferenceSpace = pose;
	if (XR_FAILED(xrCreateReferenceSpace(g_xr.session, &sci, &next_space)))
		return 0;
	if (g_xr.local_space != XR_NULL_HANDLE)
		xrDestroySpace(g_xr.local_space);
	g_xr.local_space = next_space;
	fprintf(stderr,
		"[recomp] vr: recentered local space (pos=%.2f,%.2f,%.2f yaw=%.1f deg lying=%d)\n",
		pose.position.x, pose.position.y, pose.position.z, yaw_deg,
		st->cfg.lying);
	return 1;
}

static int64_t pick_sc_format(XrSession session, const int64_t *prefs,
			      uint32_t nprefs, int64_t fallback)
{
	uint32_t n = 0;
	int64_t *fmts = NULL;
	int64_t chosen = fallback;

	if (XR_FAILED(xrEnumerateSwapchainFormats(session, 0, &n, NULL)) || !n)
		return fallback;
	fmts = (int64_t *)calloc(n, sizeof(*fmts));
	if (!fmts)
		return fallback;
	xrEnumerateSwapchainFormats(session, n, &n, fmts);
	for (uint32_t i = 0; i < nprefs; ++i) {
		for (uint32_t j = 0; j < n; ++j) {
			if (fmts[j] == prefs[i]) {
				chosen = prefs[i];
				free(fmts);
				return chosen;
			}
		}
	}
	chosen = fmts[0];
	free(fmts);
	return chosen;
}

static int64_t pick_sc_format_strict(XrSession session, const int64_t *prefs,
				     uint32_t nprefs)
{
	uint32_t n = 0;
	int64_t *fmts = NULL;

	if (XR_FAILED(xrEnumerateSwapchainFormats(session, 0, &n, NULL)) || !n)
		return 0;
	fmts = (int64_t *)calloc(n, sizeof(*fmts));
	if (!fmts)
		return 0;
	xrEnumerateSwapchainFormats(session, n, &n, fmts);
	for (uint32_t i = 0; i < nprefs; ++i) {
		for (uint32_t j = 0; j < n; ++j) {
			if (fmts[j] == prefs[i]) {
				int64_t chosen = prefs[i];

				free(fmts);
				return chosen;
			}
		}
	}
	free(fmts);
	return 0;
}

int xi_vr_xr_create_swapchains(void *vk_inst, void *vk_phys, void *vk_device,
			       uint32_t queue_family, uint32_t queue_index)
{
	struct xi_vr_runtime_state *st = xi_vr_state();
	XrGraphicsBindingVulkanKHR bind;
	XrSessionCreateInfo sci;
	XrSwapchainCreateInfo swci;
	const int64_t eye_prefs[] = { VK_FORMAT_R8G8B8A8_SRGB,
				      VK_FORMAT_B8G8R8A8_SRGB,
				      VK_FORMAT_R8G8B8A8_UNORM,
				      VK_FORMAT_B8G8R8A8_UNORM };
	const int64_t ui_prefs[] = { VK_FORMAT_R8G8B8A8_UNORM,
				     VK_FORMAT_B8G8R8A8_UNORM,
				     VK_FORMAT_R8G8B8A8_SRGB };
	XrResult r;

	if (!g_xr.inited)
		return 0;
	if (st->fake)
		return 1;

	memset(&bind, 0, sizeof(bind));
	bind.type = XR_TYPE_GRAPHICS_BINDING_VULKAN_KHR;
	bind.instance = (VkInstance)vk_inst;
	bind.physicalDevice = (VkPhysicalDevice)vk_phys;
	bind.device = (VkDevice)vk_device;
	bind.queueFamilyIndex = queue_family;
	bind.queueIndex = queue_index;

	memset(&sci, 0, sizeof(sci));
	sci.type = XR_TYPE_SESSION_CREATE_INFO;
	sci.next = &bind;
	sci.systemId = g_xr.system_id;
	r = xrCreateSession(g_xr.instance, &sci, &g_xr.session);
	if (XR_FAILED(r)) {
		fprintf(stderr, "[recomp] vr: xrCreateSession failed: %d\n",
			(int)r);
		return 0;
	}
	create_reference_spaces();
	create_input_actions();
	if (g_xr.actions_ready && !g_xr.actions_attached) {
		XrSessionActionSetsAttachInfo ai = {
			XR_TYPE_SESSION_ACTION_SETS_ATTACH_INFO
		};
		ai.countActionSets = 1;
		ai.actionSets = &g_xr.action_set;
		if (XR_SUCCEEDED(
			    xrAttachSessionActionSets(g_xr.session, &ai))) {
			g_xr.actions_attached = 1;
			g_xr.ui_ptr_hand = -1;
			for (int s = 0; s < 2; ++s) {
				XrActionSpaceCreateInfo asci = {
					XR_TYPE_ACTION_SPACE_CREATE_INFO
				};
				asci.action = g_xr.act_aim;
				asci.subactionPath = g_xr.hand_paths[s];
				asci.poseInActionSpace.orientation.w = 1.0f;
				xrCreateActionSpace(g_xr.session, &asci,
						    &g_xr.aim_space[s]);
			}
			if (g_xr.supports_eye_gaze && g_xr.act_eye_gaze) {
				XrActionSpaceCreateInfo gaci = {
					XR_TYPE_ACTION_SPACE_CREATE_INFO
				};
				gaci.action = g_xr.act_eye_gaze;
				gaci.poseInActionSpace.orientation.w = 1.0f;
				if (XR_FAILED(xrCreateActionSpace(
					    g_xr.session, &gaci,
					    &g_xr.gaze_space)))
					g_xr.gaze_space = XR_NULL_HANDLE;
			}
			fprintf(stderr,
				"[recomp] vr: OpenXR action set attached (aim spaces %d/%d gaze=%d)\n",
				g_xr.aim_space[0] != XR_NULL_HANDLE,
				g_xr.aim_space[1] != XR_NULL_HANDLE,
				g_xr.gaze_space != XR_NULL_HANDLE);
		}
	}

	if (g_xr.has_vismask && g_xr.pfn_get_vismask) {
		XrVisibilityMaskKHR vm;
		uint32_t loaded = 0;

		for (uint32_t e = 0; e < 2; ++e) {
			XrVector2f tmp_v[512];
			uint32_t tmp_i[1536];

			memset(&vm, 0, sizeof(vm));
			vm.type = XR_TYPE_VISIBILITY_MASK_KHR;
			if (XR_FAILED(g_xr.pfn_get_vismask(
				    g_xr.session, VR_XR_VIEW_STEREO, e,
				    VR_XR_VIS_HIDDEN, &vm)))
				continue;
			if (vm.vertexCountOutput == 0 ||
			    vm.indexCountOutput == 0 ||
			    vm.vertexCountOutput > 512 ||
			    vm.indexCountOutput > 1536)
				continue;
			vm.vertexCapacityInput = vm.vertexCountOutput;
			vm.indexCapacityInput = vm.indexCountOutput;
			vm.vertices = tmp_v;
			vm.indices = tmp_i;
			if (XR_SUCCEEDED(g_xr.pfn_get_vismask(
				    g_xr.session, VR_XR_VIEW_STEREO, e,
				    VR_XR_VIS_HIDDEN, &vm))) {
				for (uint32_t v = 0; v < vm.vertexCountOutput;
				     ++v) {
					st->vis_mask[e].verts[v * 2 + 0] =
						tmp_v[v].x;
					st->vis_mask[e].verts[v * 2 + 1] =
						tmp_v[v].y;
				}
				memcpy(st->vis_mask[e].indices, tmp_i,
				       (size_t)vm.indexCountOutput * 4u);
				st->vis_mask[e].nverts = vm.vertexCountOutput;
				st->vis_mask[e].nindices = vm.indexCountOutput;
				loaded++;
			}
		}
		if (loaded == 2) {
			st->vis_mask_gen++;
			st->has_vis_mask = 1;
			fprintf(stderr,
				"[recomp] vr: visibility mask loaded (e0=%u/%u e1=%u/%u)\n",
				st->vis_mask[0].nverts,
				st->vis_mask[0].nindices,
				st->vis_mask[1].nverts,
				st->vis_mask[1].nindices);
		}
	}

	if (g_xr.has_refresh_rate && g_xr.pfn_enum_rr) {
		uint32_t nr = 0;

		if (XR_SUCCEEDED(
			    g_xr.pfn_enum_rr(g_xr.session, 0, &nr, NULL)) &&
		    nr > 0) {
			if (nr > 8u)
				nr = 8u;
			if (XR_SUCCEEDED(g_xr.pfn_enum_rr(g_xr.session, nr, &nr,
							  st->refresh_rates))) {
				st->num_refresh_rates = nr;
				st->has_refresh_rate = 1;
				if (g_xr.pfn_get_rr)
					g_xr.pfn_get_rr(g_xr.session,
							&st->cur_refresh_hz);
				fprintf(stderr,
					"[recomp] vr: refresh rates supported (%u, cur=%.1f Hz):",
					nr, (double)st->cur_refresh_hz);
				for (uint32_t i = 0; i < nr; ++i)
					fprintf(stderr, " %.0f",
						(double)st->refresh_rates[i]);
				fprintf(stderr, "\n");
			}
		}
	}

	g_xr.eye_fmt = pick_sc_format(g_xr.session, eye_prefs, 4,
				      VK_FORMAT_R8G8B8A8_SRGB);
	g_xr.ui_fmt = pick_sc_format(g_xr.session, ui_prefs, 3,
				     VK_FORMAT_R8G8B8A8_UNORM);

	memset(&swci, 0, sizeof(swci));
	swci.type = XR_TYPE_SWAPCHAIN_CREATE_INFO;
	swci.usageFlags = XR_SWAPCHAIN_USAGE_COLOR_ATTACHMENT_BIT |
			  XR_SWAPCHAIN_USAGE_TRANSFER_DST_BIT |
			  XR_SWAPCHAIN_USAGE_SAMPLED_BIT;
	swci.format = g_xr.eye_fmt;
	swci.sampleCount = 1;
	swci.width = st->eye_w;
	swci.height = st->eye_h;
	swci.faceCount = 1;
	swci.arraySize = 2;
	swci.mipCount = 1;
	r = xrCreateSwapchain(g_xr.session, &swci, &g_xr.eye_sc);
	if (XR_FAILED(r)) {
		fprintf(stderr,
			"[recomp] vr: eye xrCreateSwapchain failed: %d\n",
			(int)r);
		return 0;
	}
	xrEnumerateSwapchainImages(g_xr.eye_sc, 0, &g_xr.eye_img_count, NULL);
	g_xr.eye_imgs = (XrSwapchainImageVulkanKHR *)calloc(
		g_xr.eye_img_count, sizeof(*g_xr.eye_imgs));
	for (uint32_t i = 0; i < g_xr.eye_img_count; ++i)
		g_xr.eye_imgs[i].type = VR_XR_ST_SC_IMG_VK;
	xrEnumerateSwapchainImages(g_xr.eye_sc, g_xr.eye_img_count,
				   &g_xr.eye_img_count,
				   (XrSwapchainImageBaseHeader *)g_xr.eye_imgs);

	swci.width = st->ui_w;
	swci.height = st->ui_h;
	swci.arraySize = 1;
	swci.format = g_xr.ui_fmt;
	r = xrCreateSwapchain(g_xr.session, &swci, &g_xr.ui_sc);
	if (XR_FAILED(r)) {
		fprintf(stderr,
			"[recomp] vr: UI xrCreateSwapchain failed: %d\n",
			(int)r);
		return 0;
	}
	xrEnumerateSwapchainImages(g_xr.ui_sc, 0, &g_xr.ui_img_count, NULL);
	g_xr.ui_imgs = (XrSwapchainImageVulkanKHR *)calloc(
		g_xr.ui_img_count, sizeof(*g_xr.ui_imgs));
	for (uint32_t i = 0; i < g_xr.ui_img_count; ++i)
		g_xr.ui_imgs[i].type = VR_XR_ST_SC_IMG_VK;
	xrEnumerateSwapchainImages(g_xr.ui_sc, g_xr.ui_img_count,
				   &g_xr.ui_img_count,
				   (XrSwapchainImageBaseHeader *)g_xr.ui_imgs);

	st->active = 1;
	if (g_xr.has_depth_ext) {
		const int64_t depth_prefs[] = {
			VK_FORMAT_D24_UNORM_S8_UINT,
			VK_FORMAT_D32_SFLOAT_S8_UINT,
			VK_FORMAT_D32_SFLOAT,
		};
		int64_t dfmt =
			pick_sc_format_strict(g_xr.session, depth_prefs, 3);
		if (dfmt != 0) {
			int ok_d = 1;
			XrSwapchainCreateInfo dci;

			memset(&dci, 0, sizeof(dci));
			dci.type = XR_TYPE_SWAPCHAIN_CREATE_INFO;
			dci.usageFlags = VR_XR_SC_USAGE_DS |
					 XR_SWAPCHAIN_USAGE_SAMPLED_BIT;
			dci.format = dfmt;
			dci.sampleCount = 1;
			dci.width = st->eye_w;
			dci.height = st->eye_h;
			dci.faceCount = 1;
			dci.arraySize = 1;
			dci.mipCount = 1;
			for (int e = 0; e < 2; ++e) {
				if (XR_FAILED(xrCreateSwapchain(
					    g_xr.session, &dci,
					    &g_xr.eye_depth_sc[e]))) {
					ok_d = 0;
					break;
				}
				xrEnumerateSwapchainImages(
					g_xr.eye_depth_sc[e], 0,
					&g_xr.eye_depth_img_count[e], NULL);
				if (!g_xr.eye_depth_img_count[e]) {
					ok_d = 0;
					break;
				}
				size_t dsz = sizeof(*g_xr.eye_depth_imgs[e]);

				g_xr.eye_depth_imgs[e] =
					(XrSwapchainImageVulkanKHR *)calloc(
						g_xr.eye_depth_img_count[e],
						dsz);
				if (!g_xr.eye_depth_imgs[e]) {
					ok_d = 0;
					break;
				}
				for (uint32_t i = 0;
				     i < g_xr.eye_depth_img_count[e]; ++i)
					g_xr.eye_depth_imgs[e][i].type =
						VR_XR_ST_SC_IMG_VK;
				xrEnumerateSwapchainImages(
					g_xr.eye_depth_sc[e],
					g_xr.eye_depth_img_count[e],
					&g_xr.eye_depth_img_count[e],
					(XrSwapchainImageBaseHeader *)
						g_xr.eye_depth_imgs[e]);
			}
			if (ok_d) {
				g_xr.depth_fmt = dfmt;
				st->has_depth_submit = 1;
				fprintf(stderr,
					"[recomp] vr: OpenXR depth swapchains created (eye=%ux%u x%u fmt=%lld)\n",
					st->eye_w, st->eye_h,
					g_xr.eye_depth_img_count[0],
					(long long)g_xr.depth_fmt);
			} else {
				for (int e = 0; e < 2; ++e) {
					if (g_xr.eye_depth_sc[e]) {
						xrDestroySwapchain(
							g_xr.eye_depth_sc[e]);
						g_xr.eye_depth_sc[e] =
							XR_NULL_HANDLE;
					}
					free(g_xr.eye_depth_imgs[e]);
					g_xr.eye_depth_imgs[e] = NULL;
					g_xr.eye_depth_img_count[e] = 0;
				}
				g_xr.depth_fmt = 0;
				fprintf(stderr,
					"[recomp] vr: OpenXR depth swapchain creation failed (internal depth fallback)\n");
			}
		}
	}
	fprintf(stderr,
		"[recomp] vr: OpenXR session + swapchains created (eye=%ux%u x%u fmt=%lld, ui=%ux%u x%u fmt=%lld)\n",
		st->eye_w, st->eye_h, g_xr.eye_img_count,
		(long long)g_xr.eye_fmt, st->ui_w, st->ui_h, g_xr.ui_img_count,
		(long long)g_xr.ui_fmt);
	return 1;
}

int32_t xi_vr_xr_eye_format(void)
{
	return (int32_t)g_xr.eye_fmt;
}

int32_t xi_vr_xr_ui_format(void)
{
	return (int32_t)g_xr.ui_fmt;
}

uint32_t xi_vr_xr_eye_image_count(void)
{
	return g_xr.eye_img_count;
}

uint32_t xi_vr_xr_ui_image_count(void)
{
	return g_xr.ui_img_count;
}

int xi_vr_xr_poll_events(void)
{
	struct xi_vr_runtime_state *st = xi_vr_state();
	XrEventDataBuffer ev;

	if (!g_xr.instance || st->fake)
		return g_xr.session_running;
	for (;;) {
		memset(&ev, 0, sizeof(ev));
		ev.type = XR_TYPE_EVENT_DATA_BUFFER;
		if (xrPollEvent(g_xr.instance, &ev) != XR_SUCCESS)
			break;
		if (ev.type == XR_TYPE_EVENT_DATA_SESSION_STATE_CHANGED) {
			const XrEventDataSessionStateChanged *sc =
				(const XrEventDataSessionStateChanged *)&ev;
			g_xr.session_state = sc->state;
			fprintf(stderr, "[recomp] vr: session state -> %s\n",
				session_state_name(sc->state));
			if (sc->state == XR_SESSION_STATE_VISIBLE ||
			    sc->state == XR_SESSION_STATE_FOCUSED) {
				g_xr.ever_visible = 1;
				if (g_xr.sync_standby_logged) {
					g_xr.sync_standby_logged = 0;
					fprintf(stderr,
						"[recomp] vr: headset resumed (%s)\n",
						session_state_name(sc->state));
				}
			}
			if (sc->state == XR_SESSION_STATE_READY) {
				XrSessionBeginInfo sbi;

				memset(&sbi, 0, sizeof(sbi));
				sbi.type = XR_TYPE_SESSION_BEGIN_INFO;
				sbi.primaryViewConfigurationType =
					VR_XR_VIEW_STEREO;
				if (XR_SUCCEEDED(xrBeginSession(g_xr.session,
								&sbi))) {
					g_xr.session_running = 1;
					st->session_running = 1;
					fprintf(stderr,
						"[recomp] vr: xrBeginSession OK\n");
					if (st->cfg.vr_refresh_hz > 0.0f &&
					    g_xr.pfn_req_rr &&
					    !g_xr.refresh_applied_init) {
						XrResult rr = g_xr.pfn_req_rr(
							g_xr.session,
							st->cfg.vr_refresh_hz);
						g_xr.refresh_applied_init = 1;
						fprintf(stderr,
							"[recomp] vr: requested saved refresh %.0f Hz (rc=%d)\n",
							(double)st->cfg
								.vr_refresh_hz,
							(int)rr);
					}
				}
			} else if (sc->state == XR_SESSION_STATE_STOPPING) {
				if (g_xr.session_running) {
					xrEndSession(g_xr.session);
					g_xr.session_running = 0;
					st->session_running = 0;
				}
			} else if (sc->state == XR_SESSION_STATE_EXITING ||
				   sc->state == XR_SESSION_STATE_LOSS_PENDING) {
				g_xr.session_running = 0;
				st->session_running = 0;
			}
		} else if (ev.type == VR_XR_EV_VIS_MASK &&
			   g_xr.pfn_get_vismask && g_xr.session) {
			uint32_t loaded = 0;

			for (uint32_t e = 0; e < 2; ++e) {
				XrVisibilityMaskKHR vm;
				XrVector2f tmp_v[512];
				uint32_t tmp_i[1536];

				memset(&vm, 0, sizeof(vm));
				vm.type = XR_TYPE_VISIBILITY_MASK_KHR;
				if (XR_FAILED(g_xr.pfn_get_vismask(
					    g_xr.session, VR_XR_VIEW_STEREO, e,
					    VR_XR_VIS_HIDDEN, &vm)))
					continue;
				if (vm.vertexCountOutput == 0 ||
				    vm.indexCountOutput == 0 ||
				    vm.vertexCountOutput > 512 ||
				    vm.indexCountOutput > 1536)
					continue;
				vm.vertexCapacityInput = vm.vertexCountOutput;
				vm.indexCapacityInput = vm.indexCountOutput;
				vm.vertices = tmp_v;
				vm.indices = tmp_i;
				if (XR_SUCCEEDED(g_xr.pfn_get_vismask(
					    g_xr.session, VR_XR_VIEW_STEREO, e,
					    VR_XR_VIS_HIDDEN, &vm))) {
					for (uint32_t v = 0;
					     v < vm.vertexCountOutput; ++v) {
						st->vis_mask[e]
							.verts[v * 2 + 0] =
							tmp_v[v].x;
						st->vis_mask[e]
							.verts[v * 2 + 1] =
							tmp_v[v].y;
					}
					memcpy(st->vis_mask[e].indices, tmp_i,
					       (size_t)vm.indexCountOutput *
						       4u);
					st->vis_mask[e].nverts =
						vm.vertexCountOutput;
					st->vis_mask[e].nindices =
						vm.indexCountOutput;
					loaded++;
				}
			}
			if (loaded == 2) {
				st->vis_mask_gen++;
				st->has_vis_mask = 1;
				fprintf(stderr,
					"[recomp] vr: visibility mask updated (e0=%u/%u e1=%u/%u)\n",
					st->vis_mask[0].nverts,
					st->vis_mask[0].nindices,
					st->vis_mask[1].nverts,
					st->vis_mask[1].nindices);
			}
		} else if (ev.type ==
			   XR_TYPE_EVENT_DATA_DISPLAY_REFRESH_RATE_CHANGED_FB) {
			const XrEventDataDisplayRefreshRateChangedFB *rr =
				(const XrEventDataDisplayRefreshRateChangedFB
					 *)&ev;
			st->cur_refresh_hz = rr->toDisplayRefreshRate;
			fprintf(stderr,
				"[recomp] vr: refresh rate changed %.1f -> %.1f Hz\n",
				(double)rr->fromDisplayRefreshRate,
				(double)rr->toDisplayRefreshRate);
		}
	}
	return g_xr.session_running;
}

int xi_vr_xr_begin_frame(void)
{
	struct xi_vr_runtime_state *st = xi_vr_state();
	XrFrameWaitInfo fwi;
	XrFrameBeginInfo fbi;
	XrViewLocateInfo vli;
	XrViewState vs;
	XrResult r;

	xi_vr_poll_command_file();
	if (st->cfg.vr_recenter_req) {
		st->cfg.vr_recenter_req = 0;
		g_xr.recenter_pending = 1;
	}
	if (st->vr_refresh_req_hz > 0.0f && g_xr.has_refresh_rate &&
	    g_xr.pfn_req_rr && g_xr.session) {
		float req_hz = st->vr_refresh_req_hz;
		XrResult rr;

		st->vr_refresh_req_hz = 0.0f;
		rr = g_xr.pfn_req_rr(g_xr.session, req_hz);
		if (XR_SUCCEEDED(rr) && g_xr.pfn_get_rr)
			g_xr.pfn_get_rr(g_xr.session, &st->cur_refresh_hz);
		fprintf(stderr,
			"[recomp] vr: live refresh request %.0f Hz -> rc=%d (cur=%.1f Hz)\n",
			(double)req_hz, (int)rr, (double)st->cur_refresh_hz);
	}
	if (st->fake) {
		st->frame_index++;
		update_fake_stereo(st);
		return 1;
	}
	if (!g_xr.session)
		return 0;
	if (!xi_vr_xr_poll_events())
		return 0;
	if (g_xr.ever_visible &&
	    g_xr.session_state == XR_SESSION_STATE_SYNCHRONIZED) {
		if (!g_xr.sync_standby_logged) {
			g_xr.sync_standby_logged = 1;
			fprintf(stderr,
				"[recomp] vr: headset off (SYNCHRONIZED) - running background loop at 30 Hz\n");
		}
#ifndef _WIN32
		{
			uint64_t now = vr_mono_ns();
			const uint64_t target_ns = 33333333ull;

			if (g_xr.standby_last_ns &&
			    now > g_xr.standby_last_ns) {
				uint64_t elapsed = now - g_xr.standby_last_ns;

				if (elapsed < target_ns) {
					uint64_t rem = target_ns - elapsed;
					struct timespec ts;

					ts.tv_sec =
						(time_t)(rem / 1000000000ull);
					ts.tv_nsec =
						(long)(rem % 1000000000ull);
					nanosleep(&ts, NULL);
					now = vr_mono_ns();
				}
			}
			g_xr.standby_last_ns = now;
			st->xr_wait_ms = 0.0f;
		}
#endif
		return 0;
	}
#ifndef _WIN32
	g_xr.standby_last_ns = 0;
#endif

	memset(&fwi, 0, sizeof(fwi));
	fwi.type = XR_TYPE_FRAME_WAIT_INFO;
	memset(&g_xr.frame_state, 0, sizeof(g_xr.frame_state));
	g_xr.frame_state.type = XR_TYPE_FRAME_STATE;
	{
#ifndef _WIN32
		uint64_t wt0 = vr_mono_ns();
#endif
		r = xrWaitFrame(g_xr.session, &fwi, &g_xr.frame_state);
#ifndef _WIN32
		st->xr_wait_ms = (float)(vr_mono_ns() - wt0) * 1e-6f;
#endif
	}
	if (XR_FAILED(r))
		return 0;
	if (g_xr.frame_state.predictedDisplayPeriod > 0)
		st->xr_period_ms =
			(float)g_xr.frame_state.predictedDisplayPeriod * 1e-6f;

	memset(&fbi, 0, sizeof(fbi));
	fbi.type = XR_TYPE_FRAME_BEGIN_INFO;
	r = xrBeginFrame(g_xr.session, &fbi);
	if (XR_FAILED(r))
		return 0;

	if (g_xr.recenter_pending && xr_try_recenter())
		g_xr.recenter_pending = 0;

	memset(&vli, 0, sizeof(vli));
	vli.type = XR_TYPE_VIEW_LOCATE_INFO;
	vli.viewConfigurationType = VR_XR_VIEW_STEREO;
	vli.displayTime = g_xr.frame_state.predictedDisplayTime;
	vli.space = g_xr.local_space;
	memset(&vs, 0, sizeof(vs));
	vs.type = XR_TYPE_VIEW_STATE;
	{
		XrView loc_views[2];
		uint32_t loc_count = 2;
		const XrViewStateFlags need =
			XR_VIEW_STATE_ORIENTATION_VALID_BIT |
			XR_VIEW_STATE_POSITION_VALID_BIT;
		memset(loc_views, 0, sizeof(loc_views));
		loc_views[0].type = XR_TYPE_VIEW;
		loc_views[1].type = XR_TYPE_VIEW;
		if (XR_SUCCEEDED(xrLocateViews(g_xr.session, &vli, &vs, 2,
					       &loc_count, loc_views)) &&
		    loc_count == 2 && (vs.viewStateFlags & need) == need) {
			g_xr.view_count = 2;
			g_xr.views[0] = loc_views[0];
			g_xr.views[1] = loc_views[1];
			for (int i = 0; i < 2; ++i) {
				pose_to_row_major_inv(&g_xr.views[i].pose,
						      st->view[i]);
				fov_to_proj_d3d(&g_xr.views[i].fov, 0.1f,
						1000.0f, st->proj[i]);
				st->eye[i].fov[0] = g_xr.views[i].fov.angleLeft;
				st->eye[i].fov[1] =
					g_xr.views[i].fov.angleRight;
				st->eye[i].fov[2] = g_xr.views[i].fov.angleUp;
				st->eye[i].fov[3] = g_xr.views[i].fov.angleDown;
				st->eye[i].pos[0] =
					g_xr.views[i].pose.position.x;
				st->eye[i].pos[1] =
					g_xr.views[i].pose.position.y;
				st->eye[i].pos[2] =
					g_xr.views[i].pose.position.z;
				st->eye[i].quat[0] =
					g_xr.views[i].pose.orientation.x;
				st->eye[i].quat[1] =
					g_xr.views[i].pose.orientation.y;
				st->eye[i].quat[2] =
					g_xr.views[i].pose.orientation.z;
				st->eye[i].quat[3] =
					g_xr.views[i].pose.orientation.w;
			}
			for (int k = 0; k < 3; ++k)
				st->head.pos[k] = 0.5f * (st->eye[0].pos[k] +
							  st->eye[1].pos[k]);
			for (int k = 0; k < 4; ++k)
				st->head.quat[k] = st->eye[0].quat[k];
			update_head_ref_basis(st);
		}
	}
	st->frame_index++;
	if (!g_xr.frame_state.shouldRender) {
		/* Always pair xrBeginFrame/xrEndFrame to avoid 1s stalls. */
		XrFrameEndInfo fei = { XR_TYPE_FRAME_END_INFO };

		fei.displayTime = g_xr.frame_state.predictedDisplayTime;
		fei.environmentBlendMode = XR_ENVIRONMENT_BLEND_MODE_OPAQUE;
		fei.layerCount = 0;
		fei.layers = NULL;
		xrEndFrame(g_xr.session, &fei);
		return 0;
	}
	sync_input_actions();
	st->gaze_valid = 0;
	if (g_xr.gaze_space && st->cfg.vr_eye_track && g_xr.local_space) {
		XrSpaceLocation gloc;

		memset(&gloc, 0, sizeof(gloc));
		gloc.type = XR_TYPE_SPACE_LOCATION;
		if (XR_SUCCEEDED(xrLocateSpace(
			    g_xr.gaze_space, g_xr.local_space,
			    g_xr.frame_state.predictedDisplayTime, &gloc)) &&
		    (gloc.locationFlags &
		     XR_SPACE_LOCATION_ORIENTATION_VALID_BIT)) {
			float gx = gloc.pose.orientation.x;
			float gy = gloc.pose.orientation.y;
			float gz = gloc.pose.orientation.z;
			float gw = gloc.pose.orientation.w;
			/* Rotate local forward (0,0,-1) by gaze quat. */
			float dx = -2.0f * (gx * gz + gw * gy);
			float dy = -2.0f * (gy * gz - gw * gx);
			float dz = -(1.0f - 2.0f * (gx * gx + gy * gy));
			int ok_eyes = 0;

			for (int e = 0; e < 2; ++e) {
				/* Rotate d_gaze by conj(eye[e].quat) */
				float qx = -st->eye[e].quat[0];
				float qy = -st->eye[e].quat[1];
				float qz = -st->eye[e].quat[2];
				float qw = st->eye[e].quat[3];
				float tx = 2.0f * (qy * dz - qz * dy);
				float ty = 2.0f * (qz * dx - qx * dz);
				float tz = 2.0f * (qx * dy - qy * dx);
				float vx = dx + qw * tx + (qy * tz - qz * ty);
				float vy = dy + qw * ty + (qz * tx - qx * tz);
				float vz = dz + qw * tz + (qx * ty - qy * tx);

				if (vz < -0.1f) {
					float rx = vx / (-vz);
					float ry = vy / (-vz);
					float tl = tanf(st->eye[e].fov[0]);
					float tr = tanf(st->eye[e].fov[1]);
					float tu = tanf(st->eye[e].fov[2]);
					float td = tanf(st->eye[e].fov[3]);
					float u = (rx - tl) / (tr - tl);
					float v = (tu - ry) / (tu - td);

					if (u < 0.05f)
						u = 0.05f;
					if (u > 0.95f)
						u = 0.95f;
					if (v < 0.05f)
						v = 0.05f;
					if (v > 0.95f)
						v = 0.95f;
					st->gaze_uv[e][0] = u;
					st->gaze_uv[e][1] = v;
					ok_eyes++;
				}
			}
			if (ok_eyes == 2) {
				st->gaze_valid = 1;
				if (!g_xr.gaze_logged_once) {
					g_xr.gaze_logged_once = 1;
					fprintf(stderr,
						"[recomp] vr: first valid eye gaze (e0=%.2f,%.2f e1=%.2f,%.2f)\n",
						st->gaze_uv[0][0],
						st->gaze_uv[0][1],
						st->gaze_uv[1][0],
						st->gaze_uv[1][1]);
				}
			}
		}
	}
	return 1;
}

void *xi_vr_xr_acquire_eye_image(uint32_t *out_idx, uint32_t *out_w,
				 uint32_t *out_h)
{
	struct xi_vr_runtime_state *st = xi_vr_state();
	XrSwapchainImageAcquireInfo ai;
	XrSwapchainImageWaitInfo wi;

	if (out_w)
		*out_w = st->eye_w;
	if (out_h)
		*out_h = st->eye_h;
	if (st->fake || !g_xr.eye_sc)
		return NULL;
	memset(&ai, 0, sizeof(ai));
	ai.type = XR_TYPE_SWAPCHAIN_IMAGE_ACQUIRE_INFO;
	if (XR_FAILED(xrAcquireSwapchainImage(g_xr.eye_sc, &ai,
					      &g_xr.active_eye_idx)))
		return NULL;
	memset(&wi, 0, sizeof(wi));
	wi.type = XR_TYPE_SWAPCHAIN_IMAGE_WAIT_INFO;
	wi.timeout = XR_INFINITE_DURATION;
	xrWaitSwapchainImage(g_xr.eye_sc, &wi);
	g_xr.eye_acquired = 1;
	if (out_idx)
		*out_idx = g_xr.active_eye_idx;
	return (void *)g_xr.eye_imgs[g_xr.active_eye_idx].image;
}

void xi_vr_xr_release_eye_image(void)
{
	XrSwapchainImageReleaseInfo ri;

	if (!g_xr.eye_acquired || !g_xr.eye_sc)
		return;
	memset(&ri, 0, sizeof(ri));
	ri.type = XR_TYPE_SWAPCHAIN_IMAGE_RELEASE_INFO;
	xrReleaseSwapchainImage(g_xr.eye_sc, &ri);
	g_xr.eye_acquired = 0;
}

void *xi_vr_xr_acquire_ui_image(uint32_t *out_idx, uint32_t *out_w,
				uint32_t *out_h)
{
	struct xi_vr_runtime_state *st = xi_vr_state();
	XrSwapchainImageAcquireInfo ai;
	XrSwapchainImageWaitInfo wi;

	if (out_w)
		*out_w = st->ui_w;
	if (out_h)
		*out_h = st->ui_h;
	if (st->fake || !g_xr.ui_sc)
		return NULL;
	memset(&ai, 0, sizeof(ai));
	ai.type = XR_TYPE_SWAPCHAIN_IMAGE_ACQUIRE_INFO;
	if (XR_FAILED(xrAcquireSwapchainImage(g_xr.ui_sc, &ai,
					      &g_xr.active_ui_idx)))
		return NULL;
	memset(&wi, 0, sizeof(wi));
	wi.type = XR_TYPE_SWAPCHAIN_IMAGE_WAIT_INFO;
	wi.timeout = XR_INFINITE_DURATION;
	xrWaitSwapchainImage(g_xr.ui_sc, &wi);
	g_xr.ui_acquired = 1;
	if (out_idx)
		*out_idx = g_xr.active_ui_idx;
	return (void *)g_xr.ui_imgs[g_xr.active_ui_idx].image;
}

void xi_vr_xr_release_ui_image(void)
{
	XrSwapchainImageReleaseInfo ri;

	if (!g_xr.ui_acquired || !g_xr.ui_sc)
		return;
	memset(&ri, 0, sizeof(ri));
	ri.type = XR_TYPE_SWAPCHAIN_IMAGE_RELEASE_INFO;
	xrReleaseSwapchainImage(g_xr.ui_sc, &ri);
	g_xr.ui_acquired = 0;
}

int32_t xi_vr_xr_depth_format(void)
{
	return (int32_t)g_xr.depth_fmt;
}

void *xi_vr_xr_acquire_depth_image(int eye, uint32_t *out_idx)
{
	struct xi_vr_runtime_state *st = xi_vr_state();
	XrSwapchainImageAcquireInfo ai;
	XrSwapchainImageWaitInfo wi;

	if (eye < 0 || eye > 1 || st->fake || !g_xr.eye_depth_sc[eye])
		return NULL;
	memset(&ai, 0, sizeof(ai));
	ai.type = XR_TYPE_SWAPCHAIN_IMAGE_ACQUIRE_INFO;
	if (XR_FAILED(xrAcquireSwapchainImage(g_xr.eye_depth_sc[eye], &ai,
					      &g_xr.active_depth_idx[eye])))
		return NULL;
	memset(&wi, 0, sizeof(wi));
	wi.type = XR_TYPE_SWAPCHAIN_IMAGE_WAIT_INFO;
	wi.timeout = XR_INFINITE_DURATION;
	xrWaitSwapchainImage(g_xr.eye_depth_sc[eye], &wi);
	g_xr.depth_acquired[eye] = 1;
	if (out_idx)
		*out_idx = g_xr.active_depth_idx[eye];
	return (void *)g_xr.eye_depth_imgs[eye][g_xr.active_depth_idx[eye]]
		.image;
}

void xi_vr_xr_release_depth_images(void)
{
	XrSwapchainImageReleaseInfo ri;

	memset(&ri, 0, sizeof(ri));
	ri.type = XR_TYPE_SWAPCHAIN_IMAGE_RELEASE_INFO;
	for (int e = 0; e < 2; ++e) {
		if (!g_xr.depth_acquired[e] || !g_xr.eye_depth_sc[e])
			continue;
		xrReleaseSwapchainImage(g_xr.eye_depth_sc[e], &ri);
		g_xr.depth_acquired[e] = 0;
	}
}

void xi_vr_xr_set_frozen_pose(int frozen)
{
	if (!frozen) {
		g_xr.use_frozen_views = 0;
		if (g_xr.views[0].type == XR_TYPE_VIEW &&
		    g_xr.views[1].type == XR_TYPE_VIEW) {
			g_xr.frozen_views[0] = g_xr.views[0];
			g_xr.frozen_views[1] = g_xr.views[1];
			g_xr.has_frozen_views = 1;
		}
	} else if (g_xr.has_frozen_views) {
		g_xr.use_frozen_views = 1;
	}
}

void xi_vr_xr_end_frame(void)
{
	struct xi_vr_runtime_state *st = xi_vr_state();
	XrCompositionLayerProjectionView pviews[2];
	XrCompositionLayerDepthInfoKHR depth_info[2];
	XrCompositionLayerProjection proj;
	XrCompositionLayerCylinderKHR cyl;
	XrCompositionLayerQuad quad;
	const struct XrCompositionLayerBaseHeader *layers[2];
	uint32_t nlayers = 0;
	XrFrameEndInfo fei;
	float down_rad = st->cfg.ui_down * (3.14159265f / 180.0f);
	float yaw_rad = st->cfg.ui_yaw * (3.14159265f / 180.0f);
	float dist = st->cfg.ui_dist;
	float width_m = 2.0f * dist *
			tanf((st->cfg.ui_size * 0.5f) * (3.14159265f / 180.0f));
	float aspect = st->ui_h ? (float)st->ui_w / (float)st->ui_h : 2.37f;

	if (st->fake || !g_xr.session || !g_xr.session_running)
		return;
	if (g_xr.eye_acquired)
		xi_vr_xr_release_eye_image();
	if (g_xr.ui_acquired)
		xi_vr_xr_release_ui_image();
	xi_vr_xr_release_depth_images();

	if (g_xr.frame_state.shouldRender) {
		int use_frozen =
			(g_xr.use_frozen_views && g_xr.has_frozen_views);
		int use_depth = (!use_frozen && st->has_depth_submit &&
				 st->depth_layer_valid &&
				 g_xr.eye_depth_sc[0] && g_xr.eye_depth_sc[1]);
		memset(pviews, 0, sizeof(pviews));
		memset(depth_info, 0, sizeof(depth_info));
		for (int i = 0; i < 2; ++i) {
			const XrView *src_v = use_frozen ?
						      &g_xr.frozen_views[i] :
						      &g_xr.views[i];
			pviews[i].type =
				XR_TYPE_COMPOSITION_LAYER_PROJECTION_VIEW;
			pviews[i].pose = src_v->pose;
			pviews[i].fov = src_v->fov;
			pviews[i].subImage.swapchain = g_xr.eye_sc;
			pviews[i].subImage.imageRect.extent.width =
				(int32_t)st->eye_w;
			pviews[i].subImage.imageRect.extent.height =
				(int32_t)st->eye_h;
			pviews[i].subImage.imageArrayIndex = (uint32_t)i;
			if (use_depth) {
				float nz = st->eye_near > 0.001f ?
						   st->eye_near :
						   0.1f;
				float fz = st->eye_far > nz + 1.0f ?
						   st->eye_far :
						   1000.0f;
				depth_info[i].type = VR_XR_ST_DEPTH_INFO;
				depth_info[i].subImage.swapchain =
					g_xr.eye_depth_sc[i];
				depth_info[i].subImage.imageRect =
					pviews[i].subImage.imageRect;
				depth_info[i].subImage.imageArrayIndex = 0;
				depth_info[i].minDepth = 0.0f;
				depth_info[i].maxDepth = 1.0f;
				depth_info[i].nearZ = nz;
				depth_info[i].farZ = fz;
				pviews[i].next = &depth_info[i];
			}
		}
		memset(&proj, 0, sizeof(proj));
		proj.type = XR_TYPE_COMPOSITION_LAYER_PROJECTION;
		proj.space = g_xr.local_space;
		proj.viewCount = 2;
		proj.views = pviews;
		layers[nlayers++] = (const XrCompositionLayerBaseHeader *)&proj;

		if (g_xr.has_cylinder) {
			float hy = -yaw_rad * 0.5f;
			float hp = -down_rad * 0.5f;
			float qy_y = sinf(hy), qy_w = cosf(hy);
			float qp_x = sinf(hp), qp_w = cosf(hp);

			memset(&cyl, 0, sizeof(cyl));
			cyl.type = XR_TYPE_COMPOSITION_LAYER_CYLINDER_KHR;
			cyl.layerFlags = VR_XR_BLEND_TEX_ALPHA;
			cyl.space = g_xr.local_space;
			cyl.eyeVisibility = XR_EYE_VISIBILITY_BOTH;
			cyl.subImage.swapchain = g_xr.ui_sc;
			cyl.subImage.imageRect.extent.width = (int32_t)st->ui_w;
			cyl.subImage.imageRect.extent.height =
				(int32_t)st->ui_h;
			/* q_panel = yaw * pitch */
			cyl.pose.orientation.x = qy_w * qp_x;
			cyl.pose.orientation.y = qy_y * qp_w;
			cyl.pose.orientation.z = -qy_y * qp_x;
			cyl.pose.orientation.w = qy_w * qp_w;
			cyl.pose.position.x = 0.0f;
			cyl.pose.position.y = 0.0f;
			cyl.pose.position.z = 0.0f;
			cyl.radius = dist;
			cyl.centralAngle =
				st->cfg.ui_size * (3.14159265f / 180.0f);
			cyl.aspectRatio = aspect;
			layers[nlayers++] =
				(const XrCompositionLayerBaseHeader *)&cyl;
		} else {
			memset(&quad, 0, sizeof(quad));
			quad.type = XR_TYPE_COMPOSITION_LAYER_QUAD;
			quad.layerFlags = VR_XR_BLEND_TEX_ALPHA;
			quad.space = g_xr.local_space;
			quad.eyeVisibility = XR_EYE_VISIBILITY_BOTH;
			quad.subImage.swapchain = g_xr.ui_sc;
			quad.subImage.imageRect.extent.width =
				(int32_t)st->ui_w;
			quad.subImage.imageRect.extent.height =
				(int32_t)st->ui_h;
			quad.pose.orientation.y = sinf(yaw_rad * 0.5f);
			quad.pose.orientation.w = cosf(yaw_rad * 0.5f);
			quad.pose.position.x = -dist * sinf(yaw_rad);
			quad.pose.position.y = -dist * tanf(down_rad);
			quad.pose.position.z = -dist * cosf(yaw_rad);
			quad.size.width = width_m;
			quad.size.height = width_m / aspect;
			layers[nlayers++] =
				(const XrCompositionLayerBaseHeader *)&quad;
		}
	}

	memset(&fei, 0, sizeof(fei));
	fei.type = XR_TYPE_FRAME_END_INFO;
	fei.displayTime = g_xr.frame_state.predictedDisplayTime;
	fei.environmentBlendMode = XR_ENVIRONMENT_BLEND_MODE_OPAQUE;
	fei.layerCount = nlayers;
	fei.layers = layers;
	xrEndFrame(g_xr.session, &fei);
	g_xr.use_frozen_views = 0;
	st->depth_layer_valid = 0;
}

void xi_vr_xr_shutdown(void)
{
	if (!g_xr.inited)
		return;
#ifndef _WIN32
	vr_kb_close();
#endif
	if (g_xr.eye_acquired)
		xi_vr_xr_release_eye_image();
	if (g_xr.ui_acquired)
		xi_vr_xr_release_ui_image();
	xi_vr_xr_release_depth_images();
	for (int e = 0; e < 2; ++e) {
		if (g_xr.eye_depth_sc[e])
			xrDestroySwapchain(g_xr.eye_depth_sc[e]);
		free(g_xr.eye_depth_imgs[e]);
	}
	if (g_xr.eye_sc)
		xrDestroySwapchain(g_xr.eye_sc);
	if (g_xr.ui_sc)
		xrDestroySwapchain(g_xr.ui_sc);
	free(g_xr.eye_imgs);
	free(g_xr.ui_imgs);
	for (int s = 0; s < 2; ++s) {
		if (g_xr.aim_space[s])
			xrDestroySpace(g_xr.aim_space[s]);
	}
	if (g_xr.base_local_space)
		xrDestroySpace(g_xr.base_local_space);
	if (g_xr.local_space)
		xrDestroySpace(g_xr.local_space);
	if (g_xr.view_space)
		xrDestroySpace(g_xr.view_space);
	if (g_xr.session)
		xrDestroySession(g_xr.session);
	if (g_xr.instance)
		xrDestroyInstance(g_xr.instance);
	memset(&g_xr, 0, sizeof(g_xr));
	xi_vr_state()->active = 0;
	xi_vr_state()->session_running = 0;
}

void xi_vr_xr_filter_pointer(float raw_u, float raw_v, float dt, float *out_u,
			     float *out_v)
{
	if (out_u)
		*out_u = one_euro_step(&g_xr.ptr_x, raw_u, dt);
	if (out_v)
		*out_v = one_euro_step(&g_xr.ptr_y, raw_v, dt);
}
#else
int xi_vr_xr_init(void)
{
	return 0;
}
void xi_vr_xr_shutdown(void)
{
}
int xi_vr_xr_poll_events(void)
{
	return 0;
}
int xi_vr_xr_begin_frame(void)
{
	return 0;
}
void xi_vr_xr_end_frame(void)
{
}
int xi_vr_xr_create_vk_instance(const void *a, void *b, void **c)
{
	(void)a;
	(void)b;
	(void)c;
	return 0;
}
void xi_vr_xr_append_inst_exts(const char **a, uint32_t *b, uint32_t c)
{
	(void)a;
	(void)b;
	(void)c;
}
void xi_vr_xr_append_dev_exts(const char **a, uint32_t *b, uint32_t c)
{
	(void)a;
	(void)b;
	(void)c;
}
int xi_vr_xr_select_physical_device(void *a, void **b)
{
	(void)a;
	(void)b;
	return 0;
}
int xi_vr_xr_create_vk_device(void *a, const void *b, void *c, void **d)
{
	(void)a;
	(void)b;
	(void)c;
	(void)d;
	return 0;
}
int xi_vr_xr_create_swapchains(void *a, void *b, void *c, uint32_t d,
			       uint32_t e)
{
	(void)a;
	(void)b;
	(void)c;
	(void)d;
	(void)e;
	return 0;
}
int32_t xi_vr_xr_eye_format(void)
{
	return 0;
}
int32_t xi_vr_xr_ui_format(void)
{
	return 0;
}
uint32_t xi_vr_xr_eye_image_count(void)
{
	return 0;
}
uint32_t xi_vr_xr_ui_image_count(void)
{
	return 0;
}
void *xi_vr_xr_acquire_eye_image(uint32_t *a, uint32_t *b, uint32_t *c)
{
	(void)a;
	(void)b;
	(void)c;
	return NULL;
}
void xi_vr_xr_release_eye_image(void)
{
}
void *xi_vr_xr_acquire_ui_image(uint32_t *a, uint32_t *b, uint32_t *c)
{
	(void)a;
	(void)b;
	(void)c;
	return NULL;
}
void xi_vr_xr_release_ui_image(void)
{
}
int32_t xi_vr_xr_depth_format(void)
{
	return 0;
}
void *xi_vr_xr_acquire_depth_image(int a, uint32_t *b)
{
	(void)a;
	(void)b;
	return NULL;
}
void xi_vr_xr_release_depth_images(void)
{
}
void xi_vr_xr_set_frozen_pose(int frozen)
{
	(void)frozen;
}
void xi_vr_xr_filter_pointer(float a, float b, float c, float *d, float *e)
{
	(void)c;
	if (d)
		*d = a;
	if (e)
		*e = b;
}
#endif
