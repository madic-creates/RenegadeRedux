#pragma once

// Screen-space contact shadows for GPUs or settings without RT sun shadows (RhiEnhancement::CONTACT_SHADOWS,
// docs/RHI_DESIGN.md "Screen-space contact shadows"). The portable math of vk_contact_shadows.cpp and the CPU reference of
// what contact_shadows.comp and contact_shadows_apply.comp do. No Vulkan: the tests use it.

#include "vk_rt_defaults.h"
#include "vk_ssao.h"

#include <algorithm>
#include <cmath>

namespace vkrhi {

// How far each pixel marches toward the sun (metres). Long enough for the gap between a soldier's boots or a vehicle's
// wheels and the ground and for the short shadow of a crate or a rock chip, short enough that a screen-space ray (which
// only sees what is on screen) rarely meets something unrelated.
constexpr float CONTACT_LENGTH = 1.0f;
// Depth taps per ray (contact_shadows.comp specialization constant). The start is dithered per pixel and smoothed by the
// depth-aware 3 x 3 filter of the apply pass; under a temporal upscaler the dither also moves every frame.
constexpr int CONTACT_STEPS = 16;
// Thickness an occluder is assumed to have behind its visible surface (metres): a soldier in front of a far wall does not
// throw a shadow onto it. Grows a little with distance (Contact_Thickness): the depth buffer is coarser far away.
constexpr float CONTACT_THICKNESS = 0.3f;
constexpr float CONTACT_THICKNESS_PER_METRE = 0.01f;
// The scene must lie this much in front of the ray point to count (metres, plus a share of the distance), so a surface does
// not shadow itself through depth quantisation.
constexpr float CONTACT_BIAS = 0.02f;
constexpr float CONTACT_BIAS_PER_METRE = 0.002f;
// Darkening as the sun shadows (the RT shadows and the shadow maps): what a fully blocked sun removes from a prelit surface,
// down to the readability floor RT_SHADOW_FLOOR.
constexpr float CONTACT_STRENGTH = RT_SHADOW_STRENGTH;
// Distance fade: full up to CONTACT_FADE_START, none from CONTACT_FADE_END (the 0.6 m ray is a few pixels there). In front of
// the SSAO near fade nothing (the first-person weapon has its own projection, the player's body is at the camera).
constexpr float CONTACT_FADE_START = 60.0f;
constexpr float CONTACT_FADE_END = 90.0f;
// Sun height (world z of the normalised direction toward it): none at or below CONTACT_SUN_LOW (sunset, the march would
// run along the ground), full from CONTACT_SUN_HIGH.
constexpr float CONTACT_SUN_LOW = 0.03f;
constexpr float CONTACT_SUN_HIGH = 0.12f;
// Facing (N.L of the depth normal): surfaces turned away from the sun are in their own shade already.
constexpr float CONTACT_FACING_LOW = 0.0f;
constexpr float CONTACT_FACING_HIGH = 0.2f;
// The apply pass's 3 x 3 filter: a neighbour more than this fraction of the centre's distance nearer or farther does not count.
constexpr float CONTACT_BLUR_DEPTH_TOLERANCE = 0.03f;

// RT sun shadows give contact shadows themselves; the pass works on the HDR float image in place (as SSAO).
constexpr bool Contact_Shadows_Active(bool option_on, bool rt_shadows_running, bool hdr_on)
{
	return option_on && !rt_shadows_running && hdr_on;
}

inline float Contact_Smoothstep(float low, float high, float x)
{
	const float t = std::min(std::max((x - low) / (high - low), 0.0f), 1.0f);
	return t * t * (3.0f - 2.0f * t);
}

// sun_z: world z of the normalised direction toward the sun.
inline float Contact_Sun_Weight(float sun_z)
{
	return Contact_Smoothstep(CONTACT_SUN_LOW, CONTACT_SUN_HIGH, sun_z);
}

// A world direction in view space (D3D row vectors: v_view = v_world x view, upper 3 x 3; view is row-major [16]),
// normalised. False for a zero direction.
inline bool Contact_View_Direction(const float view[16], const float world[3], float out[3])
{
	for (int j = 0; j < 3; ++j) {
		out[j] = world[0] * view[0 * 4 + j] + world[1] * view[1 * 4 + j] + world[2] * view[2 * 4 + j];
	}
	const float len = std::sqrt(out[0] * out[0] + out[1] * out[1] + out[2] * out[2]);
	if (!(len > 1e-6f)) {
		return false;
	}
	for (int j = 0; j < 3; ++j) {
		out[j] /= len;
	}
	return true;
}

// Fraction of the ray length at step i (0 .. steps - 1) with the pixel's dither jitter (0..1): (i + 1 - jitter) / steps.
inline float Contact_Step_Fraction(int i, int steps, float jitter)
{
	return (float(i) + 1.0f - jitter) / float(std::max(steps, 1));
}

inline float Contact_Thickness(float distance_m)
{
	return CONTACT_THICKNESS + CONTACT_THICKNESS_PER_METRE * distance_m;
}

inline float Contact_Bias(float distance_m)
{
	return CONTACT_BIAS + CONTACT_BIAS_PER_METRE * distance_m;
}

// ray_m: view depth of the ray point; scene_m: view depth of the surface the depth buffer holds at its pixel. 1 when the
// scene lies in front of the ray point by more than the bias and up to the thickness, fading to 0 over the next half
// thickness (no hard cut where the assumed thickness ends).
inline float Contact_Hit(float ray_m, float scene_m, float thickness)
{
	const float in_front = ray_m - scene_m;
	if (!(in_front > Contact_Bias(scene_m))) {
		return 0.0f;
	}
	return 1.0f - Contact_Smoothstep(thickness, thickness * 1.5f, in_front);
}

// A hit at fraction t of the ray counts 1 - 0.6 t^2: the shadow fades toward the ray's end instead of stopping in a line.
inline float Contact_Hit_Weight(float t)
{
	const float c = std::min(std::max(t, 0.0f), 1.0f);
	return 1.0f - 0.6f * c * c;
}

// Distance to the camera: the SSAO near fade (weapon, own body), full in the middle, out between the fade distances.
inline float Contact_Distance_Fade(float distance_m)
{
	return Ssao_Near_Fade(distance_m) * (1.0f - Contact_Smoothstep(CONTACT_FADE_START, CONTACT_FADE_END, distance_m));
}

inline float Contact_Facing(float n_dot_l)
{
	return Contact_Smoothstep(CONTACT_FACING_LOW, CONTACT_FACING_HIGH, n_dot_l);
}

// The colour's factor. occlusion: the march's result with the sun, facing and distance weights (0..1); visible: the shadow
// map's lit fraction at the pixel (1 without shadow maps), so a pixel already in a cast shadow is not darkened twice;
// outdoor: the shadow map's roof layer (1 without shadow maps), so no sun contact shadow under a roof.
inline float Contact_Factor(float occlusion, float visible, float outdoor, float strength)
{
	const float o = std::min(std::max(occlusion, 0.0f), 1.0f) * std::min(std::max(visible, 0.0f), 1.0f) * std::min(std::max(outdoor, 0.0f), 1.0f);
	return std::max(1.0f - strength * o, RT_SHADOW_FLOOR);
}

} // namespace vkrhi
