#pragma once

// Sun (moon) light through the volumetric smoke (vk_smoke.cpp, rt_smoke.comp prepass): how much of it reaches a particle
// behind the optical depth tau of the others. The old curve mix(0.45, 1, exp(-0.25 tau)) is flat from tau ~15 on. A wreck
// plume stays below that, but a blast cloud is deeper nearly everywhere, so all of it got the same 45 % and the sunlit
// dust was an even veil over the fireball. Light that diffuses through a deep cloud falls off as 1 / (1 + k tau); the
// lower of the two is taken, so thin smoke and the rim keep the old value and only the depth of a cloud goes dark.
// The blown dust counts as thin as it is drawn (SMOKE_DUST_CHORD): the cloud is then ~15 deep on its sun side and 50 to
// 90 in the core. As dense smoke it added up to 200 on either side.
// Portable, no Vulkan: the tests use it.

#include <algorithm>
#include <cmath>
#include <cstdlib>

namespace vkrhi {

constexpr float SMOKE_SUN_DEPTH_DEFAULT = 0.05f;	// k above (header[18])
constexpr float SMOKE_SUN_DEPTH_MAX = 8.0f;		// highest multiple of the default the option accepts

// The mean extinction of a dust particle (fire.glsl dust: (1 - r^2)^3, flattened, times its noise) along a chord, as a
// share of opacity / radius (rt_smoke.comp DUST_CHORD).
constexpr float SMOKE_DUST_CHORD = 0.13f;

// OPENW3D_SMOKE_SUN_DEPTH: 0 = off (the old floor of 0.45, dust as dense as smoke), 1 = the default, other values scale it.
inline float Smoke_Sun_Depth(const char *env)
{
	if (env == nullptr) {
		return SMOKE_SUN_DEPTH_DEFAULT;
	}
	return std::min(std::max(float(atof(env)), 0.0f), SMOKE_SUN_DEPTH_MAX) * SMOKE_SUN_DEPTH_DEFAULT;
}

// The share of the sun behind optical depth tau (rt_smoke.comp sun_through).
inline float Smoke_Sun_Through(float tau, float depth)
{
	const float thin = 0.45f + 0.55f * std::exp(-0.25f * tau);
	return std::min(thin, 1.0f / (1.0f + depth * tau));
}

// The sunlit side of the billows by day (rt_smoke.comp march). Smoke drawn with the "screen" blend, which is nearly all of a
// blast's dust cloud, never went below its own unlit colour, and that floor is above its shaded light over most of the
// cloud: it had no light and no dark side. The light of a sample, floor included, now follows its place: 'facing' = its
// mean place in the puffs along the sun's direction (-1 far side .. 1 sun side), 'relief' = the billow noise there less the
// noise a step towards the sun (each billow gets a light and a dark side).
constexpr float SMOKE_SIDE_MAX = 2.0f;
constexpr float SMOKE_SIDE_FACING = 0.9f;		// rt_smoke.comp SIDE_FACING
constexpr float SMOKE_SIDE_RELIEF = 2.5f;		// rt_smoke.comp SIDE_RELIEF
constexpr float SMOKE_SIDE_DARK = 0.45f, SMOKE_SIDE_LIGHT = 1.12f;	// (the light side not much over 1: no cream wall)
// The samples that show are those where the noise is dense, so their relief is above 0 on average: without this the whole
// cloud got lighter instead of its far sides darker.
constexpr float SMOKE_SIDE_BIAS = 0.3f;		// rt_smoke.comp SIDE_BIAS

// OPENW3D_SMOKE_SUN_SIDE: 0 = off (the same floor on every side), 1 = the default, up to 2.
inline float Smoke_Sun_Side_Strength(const char *env)
{
	return env == nullptr ? 1.0f : std::min(std::max(float(atof(env)), 0.0f), SMOKE_SIDE_MAX);
}

// Only by day: 'ref' = the brightness of sky + sun (the fade of vk_smoke_flash.h's daylight).
inline float Smoke_Side_Day(float ref)
{
	const float t = std::min(std::max((ref - 0.9f) / 0.3f, 0.0f), 1.0f);
	return t * t * (3.0f - 2.0f * t);
}

// The factor on the light of a smoke sample, after the floor (so the hue stays); weight = strength x Smoke_Side_Day.
inline float Smoke_Sun_Side(float facing, float relief, float weight)
{
	return std::min(std::max(1.0f + weight * (SMOKE_SIDE_FACING * facing + SMOKE_SIDE_RELIEF * relief - SMOKE_SIDE_BIAS), SMOKE_SIDE_DARK), SMOKE_SIDE_LIGHT);
}

} // namespace vkrhi
