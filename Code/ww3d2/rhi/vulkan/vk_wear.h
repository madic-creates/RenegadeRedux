#pragma once

// Surface wear (RhiEnhancement::SURFACE_WEAR, docs/specs/surface-detail.md, docs/RHI_DESIGN.md "Surface wear"): dark grime
// in the cavities of static prelit world surfaces (ffp.frag WEAR, wear.glsl, which implements these formulas line by line;
// the tests pin the CPU copies here, tests/ww3d2/WearTests.cpp). Portable, no Vulkan.
//
// Grime: where the setup's height (the alpha of the generated normal map, hd_height.py) lies below its local mean, and
// where the material map's AO lies below its local mean (both means a coarser mip level). Relative, not absolute: flat
// paint already reads 0.5 to 0.7 AO in the material maps, so an absolute AO darkened whole walls; only grooves, seams and
// pits darker than their surroundings collect grime.
//
// No edge wear (user decision 2026-12-29): the 2002 building shells are smooth-shaded almost everywhere, so neither the
// vertex normal's deviation from the face nor its turn per metre separates the SmoothBuildings bevels from walls and towers.

#include <algorithm>
#include <cmath>

namespace vkrhi {

// Grime: the height's depth below its mean (the height runs 0..1 over the setup's relief) times this is the cavity; the
// AO's shortfall from its mean times WEAR_GRIME_AO_GAIN adds to it (1 - (1 - a)(1 - b)).
constexpr float WEAR_GRIME_DEPTH_GAIN = 6.0f;
constexpr float WEAR_GRIME_AO_GAIN = 4.0f;
// The means: the height and the AO read with the UV gradients times this (a mip level about log2 of it coarser).
constexpr float WEAR_GRIME_MEAN_SCALE = 8.0f;
// Albedo at strength 1: grime darkens the picture by this share; material lobe: grime roughens by this.
constexpr float WEAR_GRIME_DARKEN = 0.45f;
constexpr float WEAR_GRIME_ROUGHEN = 0.4f;

// Shaded walls (Wear_Lift, Wear_Signed): on a dark bake the raised parts brighten by the same measure as the cavities darken,
// so the grime reads against its surroundings and the wall keeps its mean; grime alone took 5 to 10 % of the light from
// shaded walls and a third of the contrast from dark units before them. By the luma of the baked light: the whole lift at
// WEAR_LIGHT_DARK and below, none from WEAR_LIGHT_LIT. The shaded walls behind the units of the readability views have
// bakes of 0.1 to 0.6, sunlit walls more than 0.75.
constexpr float WEAR_LIGHT_DARK = 0.65f;
constexpr float WEAR_LIGHT_LIT = 0.9f;

// SurfaceWearStrength (INI, percent; OPENW3D_SURFACE_WEAR_STRENGTH): 0..200, default 100.
constexpr int WEAR_STRENGTH_MIN = 0;
constexpr int WEAR_STRENGTH_MAX = 200;
constexpr int WEAR_STRENGTH_DEFAULT = 100;

inline int Wear_Strength_Percent(int percent)
{
	return std::min(std::max(percent, WEAR_STRENGTH_MIN), WEAR_STRENGTH_MAX);
}

inline float Wear_Strength(int percent)
{
	return float(Wear_Strength_Percent(percent)) * 0.01f;
}

// Cavity weight: depth_below_mean = the local mean of the height minus the height (0..1 units); ao the material map's AO
// and ao_mean its local mean (1 and 1 without a material map).
inline float Wear_Grime(float depth_below_mean, float ao, float ao_mean)
{
	if (std::isnan(depth_below_mean) || std::isnan(ao) || std::isnan(ao_mean)) {
		return 0.0f;
	}
	const float cavity = std::min(std::max(depth_below_mean * WEAR_GRIME_DEPTH_GAIN, 0.0f), 1.0f);
	const float occluded = std::min(std::max((ao_mean - ao) * WEAR_GRIME_AO_GAIN, 0.0f), 1.0f);
	return 1.0f - (1.0f - cavity) * (1.0f - occluded);
}

// The share of the lift: light the luma of the baked light (vertex colour, times the lightmap).
inline float Wear_Lift(float light)
{
	if (std::isnan(light)) {
		return 0.0f;
	}
	const float t = std::min(std::max((light - WEAR_LIGHT_DARK) / (WEAR_LIGHT_LIT - WEAR_LIGHT_DARK), 0.0f), 1.0f);
	return 1.0f - t * t * (3.0f - 2.0f * t);
}

// Wear_Grime less the lift of what lies above its local mean by the same measure: -1..1, below 0 brightens (Wear_Albedo).
inline float Wear_Signed(float depth_below_mean, float ao, float ao_mean, float lift)
{
	return Wear_Grime(depth_below_mean, ao, ao_mean) - lift * Wear_Grime(-depth_below_mean, ao_mean, ao);
}

// The picture's colour with grime (Wear_Signed), strength the setting's factor (0..2).
inline void Wear_Albedo(const float rgb[3], float grime, float strength, float out[3])
{
	const float darken = std::min(std::max(WEAR_GRIME_DARKEN * grime * strength, -1.0f), 1.0f);
	for (int i = 0; i < 3; ++i) {
		out[i] = std::min(std::max(rgb[i] * (1.0f - darken), 0.0f), 1.0f);
	}
}

} // namespace vkrhi
