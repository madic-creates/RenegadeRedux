#pragma once

// Motion blur (vk_post.cpp): the CPU reference of the decisions and formulas of post_mblur.comp. Portable, no Vulkan:
// the tests use it. The shader has the same numbers. (Depth of field was removed on 2026-12-29, RHI_DESIGN.md.)
//
// Motion blur (RhiEnhancement::MOTION_BLUR) is per object: what moves in the world (vehicles, soldiers, projectiles,
// debris) blurs along its own screen motion, from the motion vectors of the temporal upscalers (TAAU, DLSS, FSR). The
// still world does not smear when the camera turns, unless OPENW3D_MOTION_BLUR_CAMERA (0..1) gives camera motion a
// share. Moving objects also smear over what is behind them (McGuire et al. 2012, "A reconstruction filter for
// plausible motion blur": neighbourhood maximum velocity, then a depth-aware gather).

#include <algorithm>
#include <cmath>
#include <cstdlib>

namespace vkrhi {

inline float Post_Smoothstep01(float t)
{
	t = std::min(std::max(t, 0.0f), 1.0f);
	return t * t * (3.0f - 2.0f * t);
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
	return 1.0f - Post_Smoothstep01((distance - 0.95f * span) / std::max(0.1f * span, 1e-3f));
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
