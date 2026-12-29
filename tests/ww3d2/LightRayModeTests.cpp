// Shadow ray mode for glowing surfaces in rt_dynlight.comp (vk_light_rays.h): default and OPENW3D_RT_LIGHT_RAYS.

#include "vk_ceiling_fixture.h"
#include "vk_light_rays.h"

#include <iostream>

namespace {

int Failures = 0;

void Expect(const char *env, bool temporal, vkrhi::LightRayMode expected)
{
	vkrhi::LightRayMode got = vkrhi::Select_Light_Ray_Mode(env, temporal);
	if (got != expected) {
		std::cerr << "OPENW3D_RT_LIGHT_RAYS=" << (env != nullptr ? env : "(unset)") << " temporal=" << temporal
			<< ": got " << int(got) << ", expected " << int(expected) << "\n";
		++Failures;
	}
}

} // namespace

int main()
{
	using vkrhi::LightRayMode;

	// Default: one ray when a temporal upscaler averages the frames, adaptive otherwise (unchanged).
	Expect(nullptr, true, LightRayMode::One);
	Expect(nullptr, false, LightRayMode::Adaptive);
	Expect("", true, LightRayMode::One);
	Expect("", false, LightRayMode::Adaptive);

	// Forced modes for comparison, with or without a temporal upscaler.
	Expect("1", true, LightRayMode::One);
	Expect("1", false, LightRayMode::One);
	Expect("2", true, LightRayMode::Adaptive);
	Expect("2", false, LightRayMode::Adaptive);
	Expect("4", true, LightRayMode::Four);
	Expect("4", false, LightRayMode::Four);
	Expect("8", false, LightRayMode::Four);

	// Anything else falls back to the default.
	Expect("0", true, LightRayMode::One);
	Expect("3", false, LightRayMode::Adaptive);
	Expect("abc", false, LightRayMode::Adaptive);

	// Relit world: its glowing surfaces light rooms at RELIT_EMISSIVE_GAIN, where one ray's speckle shows in the penumbrae,
	// so adaptive also with a temporal upscaler; a forced mode still wins.
	if (vkrhi::Select_Light_Ray_Mode(nullptr, true, true) != LightRayMode::Adaptive) {
		std::cerr << "Relit world with a temporal upscaler: expected adaptive\n";
		++Failures;
	}
	if (vkrhi::Select_Light_Ray_Mode(nullptr, false, true) != LightRayMode::Adaptive) {
		std::cerr << "Relit world without a temporal upscaler: expected adaptive\n";
		++Failures;
	}
	if (vkrhi::Select_Light_Ray_Mode("1", true, true) != LightRayMode::One || vkrhi::Select_Light_Ray_Mode("4", true, true) != LightRayMode::Four) {
		std::cerr << "Relit world: a forced mode should win\n";
		++Failures;
	}

	// Relit world without RT relighting keeps the bake (Relit_Rooms_Lit false): the default modes, One with a temporal upscaler.
	if (vkrhi::Select_Light_Ray_Mode(nullptr, true, vkrhi::Relit_Rooms_Lit(true, 0.0f)) != LightRayMode::One) {
		std::cerr << "Relit world without relighting, temporal upscaler: expected one\n";
		++Failures;
	}
	if (vkrhi::Select_Light_Ray_Mode(nullptr, true, vkrhi::Relit_Rooms_Lit(true, 0.8f)) != LightRayMode::Adaptive) {
		std::cerr << "Relit world with relighting, temporal upscaler: expected adaptive\n";
		++Failures;
	}

	// The values are params.y of rt_dynlight.comp.
	if (int(LightRayMode::Four) != 0 || int(LightRayMode::Adaptive) != 1 || int(LightRayMode::One) != 2) {
		std::cerr << "LightRayMode values no longer match rt_dynlight.comp\n";
		++Failures;
	}
	return Failures == 0 ? 0 : 1;
}
