// Sun light through the volumetric smoke (vk_smoke_sun.h, rt_smoke.comp prepass): thin smoke and a cloud's rim keep the
// sun they had, the core of a deep blast cloud goes dark instead of stopping at 45 %.

#include "vk_smoke_sun.h"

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

float Old(float tau)
{
	return 0.45f + 0.55f * std::exp(-0.25f * tau);
}

} // namespace

int main()
{
	using namespace vkrhi;

	Check(Smoke_Sun_Depth(nullptr) == SMOKE_SUN_DEPTH_DEFAULT, "default without the env");
	Check(Smoke_Sun_Depth("0") == 0.0f, "0 turns it off");
	Check(Smoke_Sun_Depth("1") == SMOKE_SUN_DEPTH_DEFAULT, "1 is the default");
	Check(Smoke_Sun_Depth("-1") == 0.0f, "negative is off");
	Check(Smoke_Sun_Depth("100") == SMOKE_SUN_DEPTH_MAX * SMOKE_SUN_DEPTH_DEFAULT, "clamped high");

	const float k = SMOKE_SUN_DEPTH_DEFAULT;
	Check(Smoke_Sun_Through(0.0f, k) == 1.0f, "nothing in between: full sun");
	float last = 1.0f;
	for (float tau = 0.0f; tau <= 200.0f; tau += 0.5f) {
		const float through = Smoke_Sun_Through(tau, k);
		Check(std::fabs(Smoke_Sun_Through(tau, 0.0f) - Old(tau)) < 1e-6f, "off is the old curve");
		Check(through <= Old(tau) + 1e-6f, "never brighter than before");
		Check(through <= last, "deeper is never brighter");
		last = through;
		if (tau <= 10.0f) {
			Check(std::fabs(through - Old(tau)) < 0.02f, "thin smoke and the rim keep their sun");
		}
	}
	// Depths of the blast cloud on Hourglass: sun side ~15, core 50 to 90.
	Check(Smoke_Sun_Through(15.0f, k) > 0.4f, "the sun side stays sunlit");
	Check(Smoke_Sun_Through(15.0f, k) > 2.0f * Smoke_Sun_Through(70.0f, k), "the core is much darker than the sun side");
	Check(Smoke_Sun_Through(100.0f, k) > 0.0f, "but not black");

	// The dust's chord constant against the profile of fire.glsl dust(): a ray 40 degrees up through the centre, times the
	// mean of its noise term (smoothstep(0.25, 1, n), n around 0.5: ~0.25).
	float sum = 0.0f;
	const int steps = 2000;
	for (int i = 0; i < steps; ++i) {
		const float t = -1.0f + 2.0f * (float(i) + 0.5f) / float(steps);
		const float x = t * 0.766f, z = t * 0.643f * 2.1f;
		const float body = std::max(1.0f - x * x - z * z, 0.0f);
		sum += body * body * body / float(steps);
	}
	Check(SMOKE_DUST_CHORD > 0.2f * sum && SMOKE_DUST_CHORD < 0.6f * sum, "dust as thick as it is drawn");

	// The sunlit side of the billows (Smoke_Sun_Side).
	Check(Smoke_Sun_Side_Strength(nullptr) == 1.0f, "side: on by default");
	Check(Smoke_Sun_Side_Strength("0") == 0.0f, "side: 0 turns it off");
	Check(Smoke_Sun_Side_Strength("-1") == 0.0f, "side: negative is off");
	Check(Smoke_Sun_Side_Strength("9") == SMOKE_SIDE_MAX, "side: clamped high");
	Check(Smoke_Side_Day(0.8f) == 0.0f && Smoke_Side_Day(0.9f) == 0.0f, "side: none at night");
	Check(Smoke_Side_Day(1.2f) == 1.0f && Smoke_Side_Day(1.44f) == 1.0f, "side: full by day");
	Check(Smoke_Sun_Side(-1.0f, -0.5f, 0.0f) == 1.0f, "side: off is the even floor from before");
	Check(std::fabs(Smoke_Sun_Side(0.0f, SMOKE_SIDE_BIAS / SMOKE_SIDE_RELIEF, 1.0f) - 1.0f) < 1e-6f, "side: a visible billow's mean relief keeps its light");
	Check(Smoke_Sun_Side(0.3f, 0.0f, 1.0f) > 1.5f * Smoke_Sun_Side(-0.3f, 0.0f, 1.0f), "side: sun side much lighter than the far side");
	Check(Smoke_Sun_Side(0.0f, 0.1f, 1.0f) > Smoke_Sun_Side(0.0f, -0.1f, 1.0f), "side: a billow's sun side is lighter");
	for (float facing = -1.0f; facing <= 1.0f; facing += 0.25f) {
		for (float relief = -1.0f; relief <= 1.0f; relief += 0.25f) {
			const float side = Smoke_Sun_Side(facing, relief, SMOKE_SIDE_MAX);
			Check(side >= SMOKE_SIDE_DARK && side <= SMOKE_SIDE_LIGHT, "side: neither black nor a glowing wall");
		}
	}

	if (Failures == 0) {
		std::cout << "smoke sun: all checks passed\n";
	}
	return Failures == 0 ? 0 : 1;
}
