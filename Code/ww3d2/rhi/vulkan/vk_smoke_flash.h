#pragma once

// Blast light through the volumetric smoke (vk_smoke.cpp, rt_smoke.comp prepass). Dynamic lights (explosions, muzzle
// flashes) were summed per particle with a distance falloff only; at night the relative light hit its clamp for every
// particle in reach, so a heavy explosion was an evenly lit cream cloud. Now each light is attenuated by the optical
// depth of the plume between it and the particle (the other smoke particles, not the fire), so a dense cloud glows on its
// fire side and stays dark at the rim and the far side. Portable, no Vulkan: the tests use it.

#include <algorithm>
#include <cmath>
#include <cstdlib>

namespace vkrhi {

constexpr float SMOKE_FLASH_SHADOW_DEFAULT = 1.0f;	// scale of the optical depth towards a light (header[7])
constexpr float SMOKE_FLASH_SHADOW_MAX = 8.0f;		// highest multiple of the default the option accepts

// OPENW3D_SMOKE_FLASH_SHADOW: 0 = off (the old even light), 1 = the default, other values scale it.
inline float Smoke_Flash_Shadow(const char *env)
{
	if (env == nullptr) {
		return SMOKE_FLASH_SHADOW_DEFAULT;
	}
	return std::min(std::max(float(atof(env)), 0.0f), SMOKE_FLASH_SHADOW_MAX) * SMOKE_FLASH_SHADOW_DEFAULT;
}

// OPENW3D_SMOKE_FLASH_SHADOW_DAY: how much of the occlusion runs in full daylight (rt_smoke.comp 'sunny', ref 1.2 to 1.4,
// Hourglass ~1.4). 0 = the old daytime look (the blast light reaches every particle in reach unshaded, the marches are
// skipped), 1 = as at night. Clamped to [0, 1]. Places darker than ref 1.2 (Field at dusk) are not touched by it.
constexpr float SMOKE_FLASH_SHADOW_DAY_DEFAULT = 1.0f;
// The light a cloud's rim keeps where none of the blast's light gets through (rt_smoke.comp shade = mix(rim, 1, lit)):
// 0.3 in a dark place, by day 0.6, as the sky still lights the dust from all round (at 0.3 the dust body went a thin
// dark haze on Hourglass, at 0.8 the cream glow came back over the fire core). The sun's own share is not shaded by day.
constexpr float SMOKE_FLASH_NIGHT_RIM = 0.3f;
constexpr float SMOKE_FLASH_DAY_RIM = 0.6f;

inline float Smoke_Flash_Shadow_Day(const char *env)
{
	if (env == nullptr) {
		return SMOKE_FLASH_SHADOW_DAY_DEFAULT;
	}
	return std::min(std::max(float(atof(env)), 0.0f), 1.0f);
}

// Smoothstep as in GLSL.
inline float Smoke_Smoothstep(float edge0, float edge1, float x)
{
	const float t = std::min(std::max((x - edge0) / (edge1 - edge0), 0.0f), 1.0f);
	return t * t * (3.0f - 2.0f * t);
}

// The weight of the occlusion at a place's light level ref (rt_smoke.comp flash_weight; 'lit' becomes
// mix(1, through, weight)). The old fade 1 - smoothstep(0.9, 1.2, ref) stays as it was (dark places, dusk); above ref 1.2
// the day factor phases in up to ref 1.4 (full daylight). With day 0 it is exactly the old fade.
inline float Smoke_Flash_Weight(float ref, float day)
{
	const float daylight = Smoke_Smoothstep(0.9f, 1.2f, ref);
	const float sunny = Smoke_Smoothstep(1.2f, 1.4f, ref);
	return std::max(1.0f - daylight, day * sunny);
}

// The share of a light reaching a particle through optical depth tau (rt_smoke.comp flash_transmittance).
inline float Smoke_Flash_Transmittance(float tau, float strength)
{
	return std::exp(-strength * tau);
}

} // namespace vkrhi
