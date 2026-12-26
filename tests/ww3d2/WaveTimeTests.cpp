// Time the grass, trees, water, rain, waterfalls and traces animate with (vk_wave_time.h, Device::Rt_Wave_Time): game
// time once the game has set it (SetEffectTime), so the same game time gives the same picture in every run (repeatable
// captures, no dependence on load time); the wall clock only before any game time exists (menus before the first level).

#include "vk_wave_time.h"

#include <iostream>

namespace {

int Failures = 0;

void Check(bool ok, const char *what)
{
	if (!ok) {
		std::cerr << "FAIL: " << what << "\n";
		++Failures;
	}
}

} // namespace

int main()
{
	using namespace vkrhi;

	// In a game the game clock decides; the wall clock (load time) has no say.
	Check(Wave_Time(600.0f, 3.0) == 600.0f, "follows the game time (capture harness starts at 600 s)");
	Check(Wave_Time(600.0f, 3.0) == Wave_Time(600.0f, 41.7), "same game time, same waves, whatever the load time");
	Check(Wave_Time(600.5f, 99.0) == 600.5f, "follows the game time between seconds");
	// Wraps every hour, so the wave phases keep their float precision in long matches.
	Check(Wave_Time(3600.0f + 12.0f, 0.0) == 12.0f, "game time wraps after an hour");
	Check(Wave_Time(7.0f * 3600.0f + 30.0f, 0.0) < 3600.0f, "game time stays below an hour");
	// No game time yet (menus before the first level): the wall clock keeps things moving.
	Check(Wave_Time(0.0f, 12.5) == 12.5f, "no game time: wall clock");
	Check(Wave_Time(-1.0f, 12.5) == 12.5f, "negative game time: wall clock");
	Check(Wave_Time(0.0f, 3600.0 + 4.0) == 4.0f, "wall clock wraps after an hour");
	Check(Wave_Time(0.0f, -3.0) == 0.0f, "negative wall clock clamps to 0");

	if (Failures == 0) {
		std::cout << "wave time tests passed\n";
	}
	return Failures == 0 ? 0 : 1;
}
