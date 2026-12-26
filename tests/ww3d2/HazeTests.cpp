// Aerial perspective (vk_haze.h): when the haze pass runs, how much haze a distance gets, and its colour.

#include "vk_haze.h"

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

float Luma(const float c[3])
{
	return 0.299f * c[0] + 0.587f * c[1] + 0.114f * c[2];
}

} // namespace

int main()
{
	using namespace vkrhi;

	// Volumetric fog already has a haze share: never both.
	Check(Aerial_Haze_Active(true, true) == false, "no aerial haze while volumetric fog runs");
	Check(Aerial_Haze_Active(true, false) == true, "aerial haze on without fog");
	Check(Aerial_Haze_Active(false, false) == false, "aerial haze off by the option");
	Check(Aerial_Haze_Active(false, true) == false, "aerial haze off by the option, fog on");

	const float d = HAZE_DENSITY;
	Check(Haze_Amount(0.0f, 0.0f, d) == 0.0f, "no haze at 0 m");
	Check(Haze_Amount(0.0f, 50.0f, d) == 0.0f, "no haze at 0 m, high up");
	float previous = 0.0f;
	bool monotonic = true;
	for (float distance = 10.0f; distance <= 5000.0f; distance += 10.0f) {
		const float amount = Haze_Amount(distance, 0.0f, d);
		monotonic = monotonic && amount >= previous && amount < 1.0f;
		previous = amount;
	}
	Check(monotonic, "haze rises with distance, stays below 1");
	Check(Haze_Amount(100.0f, 0.0f, d) <= HAZE_MAX_AT_100M, "units at 100 m stay visible");
	Check(Haze_Amount(100.0f, 0.0f, d) > 0.05f, "haze at 100 m is there at all");
	Check(Haze_Amount(2000.0f, 0.0f, d) > 0.5f, "far distance clearly hazed");
	// Thinner higher up (mountain tops, the sky above the haze layer).
	Check(Haze_Amount(500.0f, 200.0f, d) < Haze_Amount(500.0f, 0.0f, d), "haze thins with height");
	Check(Haze_Amount(500.0f, -50.0f, d) == Haze_Amount(500.0f, 0.0f, d), "below the ground reference: no extra haze");
	Check(Haze_Amount(500.0f, 0.0f, 0.0f) == 0.0f, "density 0: no haze");

	// Colour: the horizon, warmed toward a low sun.
	const float horizon[3] = { 0.55f, 0.60f, 0.70f };
	const float orange_sun[3] = { 1.0f, 0.60f, 0.30f };
	float toward[3], away[3];
	Haze_Color(horizon, orange_sun, 0.05f, 1.0f, false, toward);
	Haze_Color(horizon, orange_sun, 0.05f, -1.0f, false, away);
	Check(toward[0] - toward[2] > away[0] - away[2], "low sun: warmer looking toward the sun");
	Check(Luma(toward) > Luma(away), "low sun: brighter looking toward the sun");
	Check(away[0] >= horizon[0] * 0.99f && away[2] <= horizon[2] * 1.01f, "away from the sun: about the horizon colour");
	float high[3];
	Haze_Color(horizon, orange_sun, 0.9f, 1.0f, false, high);
	Check(toward[0] - toward[2] > high[0] - high[2], "low sun warmer than high sun");
	// Night: the moon adds little, the haze stays dim.
	float night[3];
	Haze_Color(horizon, orange_sun, 0.05f, 1.0f, true, night);
	Check(Luma(night) < Luma(toward), "night: less forward scattering");
	Check(Luma(night) <= Luma(horizon) * 1.1f, "night: about the horizon's brightness");
	for (float c : toward) {
		Check(c >= 0.0f && c <= 4.0f, "colour in range");
	}

	if (Failures == 0) {
		std::cout << "All haze tests passed\n";
	}
	return Failures == 0 ? 0 : 1;
}
