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

// The share of a light reaching a particle through optical depth tau (rt_smoke.comp flash_transmittance).
inline float Smoke_Flash_Transmittance(float tau, float strength)
{
	return std::exp(-strength * tau);
}

} // namespace vkrhi
