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

} // namespace vkrhi
