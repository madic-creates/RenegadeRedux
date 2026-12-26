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

	// A fully occluded pixel keeps at least the floor at every strength (a soldier in a doorway stays visible). VU-01b lowered
	// it from 0.35 so corners read clearly darker; a quarter of the light is the readability limit.
	Check(RT_AO_FLOOR >= 0.25f && RT_AO_FLOOR < 0.35f, "0.25 <= RT_AO_FLOOR < 0.35");
	Check(Ao_Apply(1.0f, RT_AO_STRENGTH) >= RT_AO_FLOOR, "Ao_Apply(1, RT_AO_STRENGTH) >= floor");
	for (int i = 0; i <= 20; ++i) {
		const float s = RT_AO_STRENGTH_MAX * float(i) / 20.0f;
		Check(Ao_Apply(1.0f, s) >= RT_AO_FLOOR, "Ao_Apply(1, s) >= floor for s in 0..1");
		Check(Ao_Apply(0.0f, s) == 1.0f, "Ao_Apply(0, s) == 1 (open sky is untouched)");
	}

	// Below the floor the strength still works linearly; more occlusion never brightens.
	Check(Ao_Apply(0.5f, 0.6f) == 1.0f - 0.6f * 0.5f, "Ao_Apply(0.5, 0.6) == 0.7");
	Check(Ao_Apply(0.8f, 0.6f) <= Ao_Apply(0.4f, 0.6f), "more occlusion is never brighter");

	// Sensible tuning ranges. VU-01b: the strength amplifies the occlusion (above 1) so corners and wall bases read clearly;
	// the floor, not the strength, bounds the darkening.
	Check(RT_AO_STRENGTH > 1.0f && RT_AO_STRENGTH <= RT_AO_STRENGTH_MAX, "RT_AO_STRENGTH in (1, RT_AO_STRENGTH_MAX]");
	Check(RT_AO_RADIUS > 2.0f && RT_AO_RADIUS <= 20.0f, "RT_AO_RADIUS in (2, 20] metres");
	Check(RT_AO_FALLOFF >= 1.0f && RT_AO_FALLOFF <= 8.0f, "RT_AO_FALLOFF in [1, 8]");

	// Falloff of one hit: a hit at the surface occludes fully, one at the radius not at all; above 1 the far hits still count
	// (a wall 2 m away darkens a floor pixel), monotonic in the distance.
	Check(Ao_Hit(0.0f, RT_AO_RADIUS, RT_AO_FALLOFF) == 1.0f, "Ao_Hit at the surface == 1");
	Check(Ao_Hit(RT_AO_RADIUS, RT_AO_RADIUS, RT_AO_FALLOFF) == 0.0f, "Ao_Hit at the radius == 0");
	Check(Ao_Hit(0.5f * RT_AO_RADIUS, RT_AO_RADIUS, RT_AO_FALLOFF) > 0.5f, "Ao_Hit halfway > 0.5 (falloff above linear)");
	Check(Ao_Hit(0.5f, 2.0f, 1.0f) == 0.75f, "Ao_Hit linear falloff: 1 - t / radius");
	Check(Ao_Hit(1.0f, 4.0f, 3.0f) >= Ao_Hit(2.0f, 4.0f, 3.0f), "nearer hits never occlude less");

	// Player setting RayTracedAOStrength: percent of the default strength, 0..100 (lighter AO for readability, never stronger).
	Check(Rt_Ao_Strength(100) == RT_AO_STRENGTH, "Rt_Ao_Strength(100) == RT_AO_STRENGTH");
	Check(Rt_Ao_Strength(50) == 0.5f * RT_AO_STRENGTH, "Rt_Ao_Strength(50) == half");
	Check(Rt_Ao_Strength(0) == 0.0f, "Rt_Ao_Strength(0) == 0 (AO off)");
	Check(Rt_Ao_Strength(250) == RT_AO_STRENGTH, "Rt_Ao_Strength clamps above 100");
	Check(Rt_Ao_Strength(-20) == 0.0f, "Rt_Ao_Strength clamps below 0");
	Check(RT_AO_STRENGTH_PERCENT_DEFAULT == 100, "default setting 100 %");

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

	// RT indirect light (VU-06): on by default for dynamically lit surfaces (characters, vehicles, doors). The strength scales the
	// change of the ambient term (0 = off, 1 = the gathered light fully replaces it); the range reaches across a Renegade room.
	Check(RT_GI_STRENGTH > 0.0f && RT_GI_STRENGTH <= 1.0f, "RT_GI_STRENGTH in (0, 1]");
	Check(RT_GI_RANGE >= 10.0f, "RT_GI_RANGE >= 10 metres");
	Check(RT_GI_RANGE <= 200.0f, "RT_GI_RANGE <= 200 metres (OPENW3D_RT_GI_RANGE clamp)");

	// GI rays: one under a temporal upscaler (its accumulation averages the noise), four without; the env override wins.
	Check(Rt_Gi_Samples(true, 0) == 1, "Rt_Gi_Samples(temporal) == 1");
	Check(Rt_Gi_Samples(false, 0) == 4, "Rt_Gi_Samples(no upscaler) == 4");
	Check(Rt_Gi_Samples(true, 3) == 3, "Rt_Gi_Samples override wins");

	// RT level relighting (VU-06, user decision 2026-12-26): on by default with GI so prelit walls and floors take the light of
	// doorways and lamps. Strength 0..1 (1 = the bake fully replaced); two bounce rays under an upscaler, four without.
	Check(RT_RELIGHT_STRENGTH > 0.0f && RT_RELIGHT_STRENGTH <= 1.0f, "RT_RELIGHT_STRENGTH in (0, 1]");
	Check(Rt_Relight_Samples(true, 0) == 2, "Rt_Relight_Samples(temporal) == 2");
	Check(Rt_Relight_Samples(false, 0) == 4, "Rt_Relight_Samples(no upscaler) == 4");
	Check(Rt_Relight_Samples(false, 1) == 1, "Rt_Relight_Samples override wins");

	if (Failures == 0) {
		std::cout << "RtDefaultsTests: all passed\n";
	}
	return Failures == 0 ? 0 : 1;
}
