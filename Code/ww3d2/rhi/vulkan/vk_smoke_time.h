#pragma once

// The time the volumetric smoke's noise field drifts with (rt_smoke.comp smoke_noise, header info.x). Game time
// (Device::SetEffectTime, the same clock as the fire), not the wall clock: the same game time gives the same smoke in
// every run, so the capture harness's effects frames are repeatable, and the smoke stands still in a pause like the
// fire. Wrapped every hour so the noise coordinates keep their float precision in long matches. Portable, no
// Vulkan: the tests use it.

#include <cmath>

namespace vkrhi {

constexpr float SMOKE_NOISE_PERIOD = 3600.0f;

inline float Smoke_Noise_Time(float game_seconds)
{
	if (!(game_seconds > 0.0f)) {
		return 0.0f;
	}
	return std::fmod(game_seconds, SMOKE_NOISE_PERIOD);
}

} // namespace vkrhi
