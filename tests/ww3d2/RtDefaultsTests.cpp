// Ray tracing defaults (vk_rt_defaults.h): AO strength, radius and the readability floor.

#include "vk_rt_defaults.h"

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

	// A fully occluded pixel keeps at least the floor at every strength (a soldier in a doorway stays visible).
	Check(RT_AO_FLOOR >= 0.35f, "RT_AO_FLOOR >= 0.35");
	Check(Ao_Apply(1.0f, RT_AO_STRENGTH) >= RT_AO_FLOOR, "Ao_Apply(1, RT_AO_STRENGTH) >= floor");
	for (int i = 0; i <= 20; ++i) {
		const float s = float(i) / 20.0f;
		Check(Ao_Apply(1.0f, s) >= RT_AO_FLOOR, "Ao_Apply(1, s) >= floor for s in 0..1");
		Check(Ao_Apply(0.0f, s) == 1.0f, "Ao_Apply(0, s) == 1 (open sky is untouched)");
	}

	// Below the floor the strength still works linearly; more occlusion never brightens.
	Check(Ao_Apply(0.5f, 0.6f) == 1.0f - 0.6f * 0.5f, "Ao_Apply(0.5, 0.6) == 0.7");
	Check(Ao_Apply(0.8f, 0.6f) <= Ao_Apply(0.4f, 0.6f), "more occlusion is never brighter");

	// Sensible tuning ranges.
	Check(RT_AO_STRENGTH > 0.0f && RT_AO_STRENGTH <= 1.0f, "RT_AO_STRENGTH in (0, 1]");
	Check(RT_AO_RADIUS > 0.0f && RT_AO_RADIUS <= 20.0f, "RT_AO_RADIUS in (0, 20] metres");

	if (Failures == 0) {
		std::cout << "RtDefaultsTests: all passed\n";
	}
	return Failures == 0 ? 0 : 1;
}
