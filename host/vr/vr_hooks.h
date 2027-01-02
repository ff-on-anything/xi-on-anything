/*
 * Original guest function trampolines used by the VR hooks in host64.c.
 */
#ifndef XI_HOST_VR_HOOKS_H
#define XI_HOST_VR_HOOKS_H

#include "guest.h"

extern const GuestFn rt_orig_vr_cam_view;
extern const GuestFn rt_orig_vr_cam_proj;
extern const GuestFn rt_orig_vr_cursor_project;
extern const GuestFn rt_orig_vr_cursor_object;
extern const GuestFn rt_orig_vr_names_pass;
extern const GuestFn rt_orig_vr_labels_project;
extern const GuestFn rt_orig_vr_labels_damage;

#endif
