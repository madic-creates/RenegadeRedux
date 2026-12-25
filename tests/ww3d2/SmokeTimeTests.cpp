// Time of the volumetric smoke's noise drift (vk_smoke_time.h): game time, so the same game time gives the same
// smoke in every run (repeatable captures) and the smoke stands still in a pause, like the fire.

#include "vk_smoke_time.h"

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

	// Follows the game clock (the capture harness starts it at 600 s).
	Check(Smoke_Noise_Time(0.0f) == 0.0f, "game start is time 0");
	Check(Smoke_Noise_Time(600.0f) == 600.0f, "follows the game time");
	Check(Smoke_Noise_Time(600.5f) == 600.5f, "follows the game time between seconds");
	// Same game time, same smoke: no wall clock in it.
	Check(Smoke_Noise_Time(1234.25f) == Smoke_Noise_Time(1234.25f), "same game time, same noise time");
	// Wraps every hour, so the noise coordinates keep their float precision in long matches.
	Check(Smoke_Noise_Time(3600.0f + 12.0f) == 12.0f, "wraps after an hour");
	Check(Smoke_Noise_Time(7.0f * 3600.0f + 30.0f) < 3600.0f, "stays below an hour");
	// A clock that has not been set yet (or runs backwards) gives time 0, not a negative drift.
	Check(Smoke_Noise_Time(-5.0f) == 0.0f, "negative time clamps to 0");

	if (Failures == 0) {
		std::cout << "smoke time tests passed\n";
	}
	return Failures == 0 ? 0 : 1;
}
