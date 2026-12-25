#pragma once

// Ray tracing defaults (docs/RHI_DESIGN.md "RT ambient occlusion by default", "RT sun shadows by default"). The CPU reference of
// what rt_lighting.comp does with the AO and sun shadow terms. Portable, no Vulkan: the tests use it.

#include <algorithm>

namespace vkrhi {

// RT ambient occlusion (RayTracedAO, on by default; OPENW3D_RT_AO / OPENW3D_RT_AO_RADIUS override).
// Strength: how much a fully occluded pixel darkens before the floor. Radius: how far an AO ray looks (metres); 2 m reaches
// the walls and ceiling of a Renegade corridor without darkening open courtyards.
constexpr float RT_AO_STRENGTH = 0.6f;
constexpr float RT_AO_RADIUS = 2.0f;
// Readability floor: a fully occluded pixel keeps 35 % of its light, whatever the strength (a soldier in a doorway or under
// an overhang stays visible). rt_lighting.comp gets it as specialization constant AO_FLOOR.
constexpr float RT_AO_FLOOR = 0.35f;

// AO rays per pixel. Each ray costs the same whatever the radius (about 0.33 ms at Field, 2293 x 960 render pixels, RTX
// 5060 Ti), so the count is the cost. With a temporal upscaler (TAAU, DLSS, FSR) the noise pattern changes every frame
// and its accumulation averages it: one ray looks the same as four in a still frame (PSNR 54-61 dB between them).
// Without one the pattern is fixed and nothing averages it, so four rays stay.
constexpr int RT_AO_SAMPLES = 4;
constexpr int RT_AO_SAMPLES_TEMPORAL = 1;

// override_samples: OPENW3D_RT_AO_SAMPLES (0 = not set).
inline int Rt_Ao_Samples(bool temporal, int override_samples)
{
	if (override_samples > 0) {
		return override_samples;
	}
	return temporal ? RT_AO_SAMPLES_TEMPORAL : RT_AO_SAMPLES;
}

// occlusion: 0 = open, 1 = every AO ray hit right at the surface. Result multiplies the pixel's light.
inline float Ao_Apply(float occlusion, float strength)
{
	return std::max(1.0f - strength * occlusion, RT_AO_FLOOR);
}

// RT sun shadows (RayTracedShadows, on by default; OPENW3D_RT_SHADOW_STRENGTH overrides the strength).
// Strength: how much of a prelit surface's colour a fully blocked sun removes (the engine's baked lighting does not say how much
// of it came from the sun, so this is a guess; 0.5 before VU-02 left dynamic shadows on sunlit ground washed out).
// Dynamically lit surfaces with known lights ignore it: they lose the sun's exact share (rt_lighting.comp).
constexpr float RT_SHADOW_STRENGTH = 0.7f;
// Readability floor: deep shade keeps 30 % of the colour, whatever the strength, sun and local light shadows together (an enemy
// in a building's shadow stays visible). rt_lighting.comp gets it as specialization constant SHADOW_FLOOR.
constexpr float RT_SHADOW_FLOOR = 0.3f;

// The shader stores the darkening (mask r, composite multiplies by 1 - r); its cap is 1 - floor.
constexpr float Rt_Shadow_Max()
{
	return 1.0f - RT_SHADOW_FLOOR;
}

// lit_fraction: 0 = every sun ray blocked, 1 = full sun. Result multiplies the pixel's colour.
inline float Shadow_Apply(float lit_fraction, float strength)
{
	return std::max(1.0f - strength * (1.0f - lit_fraction), RT_SHADOW_FLOOR);
}

} // namespace vkrhi
