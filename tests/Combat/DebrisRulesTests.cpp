// How many debris chunks an explosion throws (debris_rules.h): vehicle deaths as before, heavy other explosions a few,
// small ones none; the live cap stays.

#include "debris_rules.h"

#include <cmath>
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
	// Small explosions (bullets, grenades below the threshold): nothing.
	Check(Debris_Count(false, 0.0f) == 0, "Debris_Count(false, 0) == 0");
	Check(Debris_Count(false, 2.0f) == 0, "Debris_Count(false, 2) == 0");
	Check(Debris_Count(false, 3.99f) == 0, "Debris_Count(false, 3.99) == 0");

	// Heavy explosions: 4 to 8 chunks (enough to read in a still), growing with the radius, capped.
	Check(DEBRIS_HEAVY_MIN == 4 && DEBRIS_HEAVY_MAX == 8, "heavy explosions throw 4 - 8");
	Check(Debris_Count(false, DEBRIS_HEAVY_RADIUS) == 4, "Debris_Count(false, threshold) == 4");
	Check(Debris_Count(false, 8.0f) >= 4 && Debris_Count(false, 8.0f) <= 8, "4 <= Debris_Count(false, 8) <= 8");
	Check(Debris_Count(false, 10.0f) == 8, "Debris_Count(false, 10) == 8");
	Check(Debris_Count(false, 1000.0f) == 8, "Debris_Count(false, 1000) == 8");
	Check(DEBRIS_HEAVY_MAX * 4 <= DEBRIS_MAX_LIVE, "four heavy bursts fit under the live cap");
	int last = 0;
	for (float r = 0.0f; r <= 50.0f; r += 0.25f) {
		int count = Debris_Count(false, r);
		Check(count >= last, "Debris_Count(false, r) monotonic");
		Check(count == 0 || (count >= 4 && count <= 8), "Debris_Count(false, r) is 0 or 4 - 8");
		last = count;
	}
	Check(Debris_Count(false, -1.0f) == 0, "Debris_Count(false, -1) == 0");

	// Heavy explosions: chunks scaled up and launched hard enough to leave the fireball and read in a still.
	Check(DEBRIS_HEAVY_CHUNK_SCALE >= 1.5f && DEBRIS_HEAVY_CHUNK_SCALE <= 3.0f, "1.5 <= DEBRIS_HEAVY_CHUNK_SCALE <= 3");
	Check(Debris_Heavy_Launch(DEBRIS_HEAVY_RADIUS) == DEBRIS_HEAVY_LAUNCH_MIN, "Debris_Heavy_Launch(threshold) == min");
	Check(Debris_Heavy_Launch(1000.0f) == DEBRIS_HEAVY_LAUNCH_MAX, "Debris_Heavy_Launch(1000) == max");
	Check(DEBRIS_HEAVY_LAUNCH_MIN >= 1.2f, "heavy launch at least 1.2 (clears the fireball)");
	Check(DEBRIS_HEAVY_LAUNCH_MAX <= 2.2f, "heavy launch at most 2.2 (stays near the blast)");
	Check(Debris_Heavy_Launch(std::nanf("")) == DEBRIS_HEAVY_LAUNCH_MIN, "Debris_Heavy_Launch(NaN) == min");
	float last_launch = 0.0f;
	for (float r = 0.0f; r <= 50.0f; r += 0.25f) {
		float launch = Debris_Heavy_Launch(r);
		Check(launch >= last_launch, "Debris_Heavy_Launch(r) monotonic");
		Check(launch >= DEBRIS_HEAVY_LAUNCH_MIN && launch <= DEBRIS_HEAVY_LAUNCH_MAX, "Debris_Heavy_Launch(r) in range");
		last_launch = launch;
	}

	// Vehicle deaths: today's base of 4, plus a random 0 - 4 the caller adds, at most 8.
	Check(Debris_Count(true, 0.0f) == 4, "Debris_Count(true, 0) == 4 (today's base)");
	Check(Debris_Count(true, 8.0f) == 4, "Debris_Count(true, 8) == 4 (radius does not matter)");
	Check(DEBRIS_VEHICLE_EXTRA == 4, "DEBRIS_VEHICLE_EXTRA is 4 (4 - 8 as before)");
	Check(DEBRIS_VEHICLE_MAX == 8, "DEBRIS_VEHICLE_MAX is 8");

	// Live cap: positive and unchanged.
	Check(DEBRIS_MAX_LIVE > 0, "DEBRIS_MAX_LIVE > 0");
	Check(DEBRIS_MAX_LIVE == 32, "DEBRIS_MAX_LIVE is 32 (as before)");

	if (Failures == 0) {
		std::cout << "DebrisRulesTests: all passed\n";
	}
	return Failures == 0 ? 0 : 1;
}
