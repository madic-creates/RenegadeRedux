#pragma once

// Ray tracing defaults (docs/RHI_DESIGN.md "RT ambient occlusion by default"). The CPU reference of what rt_lighting.comp does
// with the AO term. Portable, no Vulkan: the tests use it.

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

// occlusion: 0 = open, 1 = every AO ray hit right at the surface. Result multiplies the pixel's light.
inline float Ao_Apply(float occlusion, float strength)
{
	return std::max(1.0f - strength * occlusion, RT_AO_FLOOR);
}

} // namespace vkrhi
