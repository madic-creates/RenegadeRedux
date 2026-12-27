#pragma once

// Raster water for GPUs without ray tracing (RhiEnhancement::WATER, docs/RHI_DESIGN.md "Raster water without ray tracing").
// Where rt_water.comp cannot run (no ray queries, or its pipeline failed), ffp.frag shades the level's water planes itself
// (special material 9, vk_draw.cpp): procedural waves, the sky reflected by Fresnel, the ground showing through shallow
// water and fading into a deep colour, foam along the shore from the depth behind the surface, and the sun's glint. This
// is the CPU side: the formulas and constants ffp.frag uses (keep in step) and the choices of vk_draw.cpp. No Vulkan: the
// tests use it (tests/ww3d2/WaterRasterTests.cpp).

#include <algorithm>
#include <cmath>

namespace vkrhi {

// Reflectance of water seen straight down (index of refraction 1.33: ((1.33 - 1) / (1.33 + 1))^2 = 0.02).
constexpr float WATER_F0 = 0.02f;
// Depth (metres, the game's units) below which the shore foam shows; full at the waterline.
constexpr float SHORE_FOAM_DEPTH = 1.5f;
// How deep one sees into the water (metres): the ground fades with exp(-depth / clarity). The ray traced pass's default
// (OPENW3D_WATER_CLARITY, vk_device.h WaterClarity) so both paths look alike; the same variable tunes this one.
constexpr float WATER_RASTER_CLARITY = 4.0f;
// A water plane, as vk_raytrace.cpp picks them for the ray traced pass: wider than this (metres) ...
constexpr float WATER_MIN_EXTENT = 20.0f;
// ... and rising no more than this share of its width (plus 5 cm) over it: a river that runs downhill (M02's creek drops
// up to 5 % over a stretch) is one water surface, not shaded stretches between plain ones.
constexpr float WATER_MAX_RISE = 0.06f;
// Of such a surface only the triangles whose normal is within about 30 degrees of the vertical are water; steeper ones
// (a creek's falls, vk_water.cpp Fall_Find) keep their own look. Normal z over its length.
constexpr float WATER_FLAT_NZ = 0.87f;
// The ray traced refraction (rt_water.comp, keep in step): the bottom loses red first with depth (per metre at clarity
// 3 m; scaled by 3 / clarity) and is seen through this tint.
constexpr float WATER_ABSORB[3] = { 0.45f, 0.12f, 0.09f };
constexpr float WATER_BOTTOM_TINT[3] = { 0.85f, 0.97f, 1.0f };

// Schlick's Fresnel term with WATER_F0, n_dot_v clamped to 0..1 (NaN as 0: all reflected).
inline float Water_Fresnel(float n_dot_v)
{
	const float c = n_dot_v > 0.0f ? std::min(n_dot_v, 1.0f) : 0.0f;
	const float m = 1.0f - c;
	const float m2 = m * m;
	return WATER_F0 + (1.0f - WATER_F0) * m2 * m2 * m;
}

// Shore foam by the water's depth over the ground behind it: 1 at the waterline (and where the ground is in front of
// the surface), 0 from SHORE_FOAM_DEPTH on, smooth in between. NaN (no depth known) gives none.
inline float Shore_Foam(float water_depth_m)
{
	if (!(water_depth_m == water_depth_m)) {
		return 0.0f;
	}
	const float t = std::min(std::max(water_depth_m / SHORE_FOAM_DEPTH, 0.0f), 1.0f);
	return 1.0f - t * t * (3.0f - 2.0f * t);
}

// How much of the ground behind the surface shows through water_depth_m metres of water of the given clarity (m).
inline float Water_Transmittance(float water_depth_m, float clarity_m)
{
	if (!(water_depth_m == water_depth_m) || water_depth_m <= 0.0f) {
		return water_depth_m == water_depth_m ? 1.0f : 0.0f;
	}
	if (!(clarity_m > 0.0f)) {
		return 0.0f;
	}
	return std::exp(-water_depth_m / clarity_m);
}

// A surface of this horizontal extent and height range (metres, world space) is a water plane.
inline bool Water_Raster_Surface(float extent_m, float rise_m)
{
	return extent_m > WATER_MIN_EXTENT && rise_m < WATER_MAX_RISE * extent_m + 0.05f;
}

// A triangle with this (unnormalised, either winding) normal belongs to the water surface: flat enough (WATER_FLAT_NZ).
inline bool Water_Flat_Triangle(float nx, float ny, float nz)
{
	const float length = std::sqrt(nx * nx + ny * ny + nz * nz);
	return length > 0.0f && std::fabs(nz) > WATER_FLAT_NZ * length;
}

// The bottom seen through 'distance_m' metres of water (along the refracted ray) of the given clarity: the bottom, tinted
// and losing red first, plus the water's own colour 'deep' by the share the bottom lost on average. One share for the
// fade, not one per channel: per channel, red took the water's colour while green and blue took a dark bed's, and grey
// water over dark ground turned dark red (td-83e542).
inline void Water_Refraction(const float deep[3], const float bottom[3], float distance_m, float clarity_m, float out[3])
{
	if (!(clarity_m > 0.0f) || !(distance_m == distance_m)) {
		for (int c = 0; c < 3; ++c) {
			out[c] = deep[c];
		}
		return;
	}
	const float t = std::max(distance_m, 0.0f);
	const float scale = 3.0f / clarity_m;
	const float mean = (WATER_ABSORB[0] + WATER_ABSORB[1] + WATER_ABSORB[2]) / 3.0f;
	const float fade = std::exp(-mean * scale * t);
	for (int c = 0; c < 3; ++c) {
		out[c] = bottom[c] * WATER_BOTTOM_TINT[c] * std::exp(-WATER_ABSORB[c] * scale * t) + deep[c] * (1.0f - fade);
	}
}

// The raster water runs when the option is on and the ray traced water does not (no ray queries, or it failed).
constexpr bool Water_Raster_Active(bool water_option, bool rt_water_running)
{
	return water_option && !rt_water_running;
}

} // namespace vkrhi
