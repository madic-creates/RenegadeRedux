#pragma once

// The time the grass, trees, water, rain, waterfalls and traces animate with (Device::Rt_Wave_Time). Game time
// (Device::SetEffectTime, the same clock as the fire and the smoke) once the game has set it, not the wall clock: the
// same game time gives the same waves and grass sway in every run, so two capture runs of one build do not differ by
// their load time, and everything stands still in a pause like the fire. Before any game time exists (menus before
// the first level) the wall clock keeps it moving. Wrapped every hour so the wave phases keep their float precision in
// long matches. Portable, no Vulkan: the tests use it.

#include <cmath>

namespace vkrhi {

constexpr double WAVE_TIME_PERIOD = 3600.0;

inline float Wave_Time(float game_seconds, double wall_seconds)
{
	const double seconds = game_seconds > 0.0f ? double(game_seconds) : wall_seconds;
	if (!(seconds > 0.0)) {
		return 0.0f;
	}
	return float(std::fmod(seconds, WAVE_TIME_PERIOD));
}

} // namespace vkrhi
