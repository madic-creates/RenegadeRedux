#pragma once

// Depth of field and motion blur (vk_post.cpp): the CPU reference of the decisions and formulas of post_dof.comp and
// post_mblur.comp. Portable, no Vulkan: the tests use it. The shaders have the same numbers.
//
// Depth of field (RhiEnhancement::DEPTH_OF_FIELD) is a look for the moments it belongs to, not for play: it runs while
// the player looks through a scope (a tight focus band, in front and behind blur) and in in-engine cutscenes (a wider
// band). In normal play nothing blurs, so targets far away stay readable. OPENW3D_DOF_CONTEXT forces a mode
// (play | scoped | cinematic) or "always": far-field blur in play as well (the earlier behaviour).
//
// Motion blur (RhiEnhancement::MOTION_BLUR) is per object: what moves in the world (vehicles, soldiers, projectiles,
// debris) blurs along its own screen motion, from the motion vectors of the temporal upscalers (TAAU, DLSS, FSR). The
// still world does not smear when the camera turns, unless OPENW3D_MOTION_BLUR_CAMERA (0..1) gives camera motion a
// share. Moving objects also smear over what is behind them (McGuire et al. 2012, "A reconstruction filter for
// plausible motion blur": neighbourhood maximum velocity, then a depth-aware gather).

#include "../rhi_view_mode.h"

#include <algorithm>
#include <cmath>
#include <cstdlib>
#include <cstring>

namespace vkrhi {

// ---- Depth of field ----

// Shader modes (push constant extra.w of post_dof.comp).
enum class DofMode {
	OFF = -1,
	FAR_ONLY = 0,	// play with OPENW3D_DOF_CONTEXT=always: behind the focus only, the weapon kept sharp
	SCOPED = 1,
	CINEMATIC = 2,
};

// OPENW3D_DOF_CONTEXT: nullptr / "" / unknown = follow the game.
struct DofContextOverride {
	bool force_mode = false;
	RhiViewMode mode = RhiViewMode::PLAY;
	bool always = false;
};

inline DofContextOverride Dof_Parse_Context(const char *text)
{
	DofContextOverride result;
	if (text == nullptr) {
		return result;
	}
	if (std::strcmp(text, "always") == 0) {
		result.always = true;
	} else if (std::strcmp(text, "play") == 0) {
		result.force_mode = true;
		result.mode = RhiViewMode::PLAY;
	} else if (std::strcmp(text, "scoped") == 0) {
		result.force_mode = true;
		result.mode = RhiViewMode::SCOPED;
	} else if (std::strcmp(text, "cinematic") == 0) {
		result.force_mode = true;
		result.mode = RhiViewMode::CINEMATIC;
	}
	return result;
}

// The shader mode for this frame: the game's view mode, unless the override forces one.
inline DofMode Dof_Mode_For(RhiViewMode game, const DofContextOverride &over)
{
	const RhiViewMode mode = over.force_mode ? over.mode : game;
	switch (mode) {
	case RhiViewMode::SCOPED: return DofMode::SCOPED;
	case RhiViewMode::CINEMATIC: return DofMode::CINEMATIC;
	default: return over.always ? DofMode::FAR_ONLY : DofMode::OFF;
	}
}

// Closer than this (metres) is the first-person weapon or the player's own model (post_common.glsl NEAR_KEEP).
constexpr float POST_NEAR_KEEP = 1.5f;

// Closest distance the autofocus (post_focus.comp) takes as a target: in play the weapon is skipped; through a scope
// and in cutscenes nothing is drawn that close but the world, so a wall right in front is a target.
inline float Dof_Focus_Min_Distance(DofMode mode)
{
	return mode == DofMode::FAR_ONLY ? POST_NEAR_KEEP : 0.05f;
}

// Blur shape per mode, distances as a factor of the focus distance f (plus metres):
//   behind:   no blur up to f * far_start + 1 m, full blur f * far_range + far_add metres further (smoothstep)
//   in front: no blur down to f * near_start, full blur at f * near_full (0 = never blurs in front)
//   radius:   the full blur radius as a fraction of the output height
struct DofShape {
	float far_start, far_range, far_add;
	float near_start, near_full;
	float radius;
	bool keep_weapon;	// closer than POST_NEAR_KEEP stays sharp
};

inline DofShape Dof_Shape(DofMode mode)
{
	switch (mode) {
	case DofMode::SCOPED: return { 1.1f, 0.5f, 5.0f, 0.75f, 0.35f, 0.014f, false };
	case DofMode::CINEMATIC: return { 1.25f, 1.0f, 10.0f, 0.6f, 0.25f, 0.011f, false };
	default: return { 1.2f, 1.5f, 10.0f, 0.0f, 0.0f, 0.008f, true };
	}
}

inline float Dof_Smoothstep01(float t)
{
	t = std::min(std::max(t, 0.0f), 1.0f);
	return t * t * (3.0f - 2.0f * t);
}

// Blur radius in output pixels of a pixel z metres away, focus f metres, the full radius max_px (shape radius *
// output height), strength 0..2 (post_dof.comp blur_radius).
inline float Dof_Blur_Radius(DofMode mode, float z, float f, float max_px, float strength)
{
	const DofShape s = Dof_Shape(mode);
	if (s.keep_weapon && z < POST_NEAR_KEEP) {
		return 0.0f;
	}
	const float start = f * s.far_start + 1.0f;
	float t = Dof_Smoothstep01((z - start) / (f * s.far_range + s.far_add));
	if (s.near_start > 0.0f && z < f * s.near_start) {
		t = Dof_Smoothstep01((f * s.near_start - z) / (f * (s.near_start - s.near_full)));
	}
	return t * max_px * strength;
}

// ---- Motion blur ----

struct PostVec2 {
	float x, y;
};

inline float Post_Length(PostVec2 v)
{
	return std::sqrt(v.x * v.x + v.y * v.y);
}

// Full and camera-only motion differ by more than this (render pixels per frame): the pixel belongs to a moving object.
constexpr float MBLUR_OBJECT_PIXELS = 2.0f;
// Longest blur, as a fraction of the screen per frame (after the half-frame exposure): fast motion stays readable.
constexpr float MBLUR_LIMIT = 0.05f;
// Exposure: a 1/60 s shutter, as a share of the frame's motion (motion vectors are per frame), between half a frame
// (30 fps and slower: a 180 degree shutter; also every capture, whose frames take long) and 3 frames (high frame rates
// would otherwise shrink the blur until it vanishes).
constexpr float MBLUR_SHUTTER_SECONDS = 1.0f / 60.0f;

inline float Mblur_Exposure(double frame_seconds)
{
	if (!(frame_seconds > 0.0)) {
		return 0.5f;
	}
	return std::min(std::max(float(MBLUR_SHUTTER_SECONDS / frame_seconds), 0.5f), 3.0f);
}

// Gather taps along the neighbourhood velocity.
constexpr int MBLUR_SAMPLES = 15;

// OPENW3D_MOTION_BLUR_CAMERA: share of camera motion the still world blurs with (0..1, default 0: per object only).
inline float Mblur_Camera_Share(const char *env)
{
	return env != nullptr ? std::min(std::max(float(atof(env)), 0.0f), 1.0f) : 0.0f;
}

// The motion a pixel blurs along (render pixels, current -> previous): full motion (motion vectors) for a moving object,
// the camera motion times camera_share for the still world.
inline PostVec2 Mblur_Pixel_Motion(PostVec2 full, PostVec2 camera, float camera_share)
{
	const PostVec2 object = { full.x - camera.x, full.y - camera.y };
	if (Post_Length(object) > MBLUR_OBJECT_PIXELS) {
		return full;
	}
	return { camera.x * camera_share, camera.y * camera_share };
}

// Reconstruction filter weights (distances and spans in output pixels; a span is the reach of a pixel's blur, half its
// velocity length since the blur runs from -v/2 to +v/2).
inline float Mblur_Cone(float distance, float span)
{
	return std::min(std::max(1.0f - distance / std::max(span, 1e-3f), 0.0f), 1.0f);
}

inline float Mblur_Cylinder(float distance, float span)
{
	return 1.0f - Dof_Smoothstep01((distance - 0.95f * span) / std::max(0.1f * span, 1e-3f));
}

// 1 when a is in front of b (by more than the soft range, metres), 0 when behind, linear in between.
inline float Mblur_Soft_Depth(float a, float b, float soft)
{
	return std::min(std::max(1.0f - (a - b) / soft, 0.0f), 1.0f);
}

// Weight of sample Y (depth zy, span sy) for pixel X (depth zx, span sx), distance apart.
inline float Mblur_Sample_Weight(float distance, float zx, float sx, float zy, float sy)
{
	const float soft = std::max(0.05f * std::min(zx, zy), 0.25f);
	const float front = Mblur_Soft_Depth(zy, zx, soft);	// Y in front of X: Y's blur reaching X covers it
	const float back = Mblur_Soft_Depth(zx, zy, soft);	// Y behind X: seen through X's own blur
	return front * Mblur_Cone(distance, sy) + back * Mblur_Cone(distance, sx) +
		Mblur_Cylinder(distance, sy) * Mblur_Cylinder(distance, sx) * 2.0f;
}

} // namespace vkrhi
