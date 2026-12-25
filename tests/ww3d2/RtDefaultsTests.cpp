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

	// AO rays per pixel: one with a temporal upscaler (its accumulation averages the per-frame noise), four without
	// (fixed noise pattern, nothing averages it); OPENW3D_RT_AO_SAMPLES (> 0) wins in both cases.
	Check(Rt_Ao_Samples(true, 0) == RT_AO_SAMPLES_TEMPORAL, "temporal upscaler: RT_AO_SAMPLES_TEMPORAL rays");
	Check(Rt_Ao_Samples(false, 0) == RT_AO_SAMPLES, "no temporal upscaler: RT_AO_SAMPLES rays");
	Check(RT_AO_SAMPLES_TEMPORAL == 1 && RT_AO_SAMPLES == 4, "1 ray with a temporal upscaler, 4 without");
	Check(Rt_Ao_Samples(true, 3) == 3 && Rt_Ao_Samples(false, 2) == 2, "override wins");
	Check(Rt_Ao_Samples(true, -1) >= 1 && Rt_Ao_Samples(false, -5) >= 1, "never fewer than one ray");

	// RT sun shadows (VU-02): stronger than the old 0.5 on prelit geometry, but deep shade keeps at least the floor of the
	// colour at every strength (an enemy in a building's shadow stays visible).
	Check(RT_SHADOW_STRENGTH > 0.5f && RT_SHADOW_STRENGTH <= 1.0f, "RT_SHADOW_STRENGTH in (0.5, 1]");
	Check(RT_SHADOW_FLOOR >= 0.3f, "RT_SHADOW_FLOOR >= 0.3");
	Check(Shadow_Apply(0.0f, RT_SHADOW_STRENGTH) >= RT_SHADOW_FLOOR, "Shadow_Apply(0, RT_SHADOW_STRENGTH) >= floor");
	for (int i = 0; i <= 20; ++i) {
		const float s = float(i) / 20.0f;
		Check(Shadow_Apply(0.0f, s) >= RT_SHADOW_FLOOR, "Shadow_Apply(0, s) >= floor for s in 0..1");
		Check(Shadow_Apply(1.0f, s) == 1.0f, "Shadow_Apply(1, s) == 1 (full sun is untouched)");
		Check(Shadow_Apply(0.25f, s) <= Shadow_Apply(0.75f, s), "less sun is never brighter");
	}
	Check(Shadow_Apply(0.5f, 0.5f) == 0.75f, "Shadow_Apply(0.5, 0.5) == 0.75 (linear above the floor)");
	// The shader keeps the darkening, not the factor: the cap on the mask's shadow term is 1 - floor.
	Check(Rt_Shadow_Max() == 1.0f - RT_SHADOW_FLOOR, "Rt_Shadow_Max == 1 - RT_SHADOW_FLOOR");

	if (Failures == 0) {
		std::cout << "RtDefaultsTests: all passed\n";
	}
	return Failures == 0 ? 0 : 1;
}
