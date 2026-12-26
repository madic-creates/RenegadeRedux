// TLAS instance mask and custom index of a draw (vk_rt_instance.h): which rays see it as a static occluder.

#include "vk_rt_instance.h"

#include <iostream>

namespace {

int Failures = 0;

void Expect(const char *what, bool shadow_only, bool view_model, bool dynamic_lit, bool level, uint32_t mask, uint32_t custom)
{
	const vkrhi::RtInstanceClass got = vkrhi::Rt_Instance_Class(shadow_only, view_model, dynamic_lit, level);
	if (got.Mask != mask || got.Custom != custom) {
		std::cerr << what << ": got mask " << got.Mask << " custom " << got.Custom << ", expected mask " << mask << " custom " << custom << "\n";
		++Failures;
	}
}

} // namespace

int main()
{
	using namespace vkrhi;
	// Prelit level geometry: a static occluder, shaded as prelit.
	Expect("prelit", false, false, false, false, RT_MASK_STATIC, 0);
	Expect("prelit level", false, false, false, true, RT_MASK_STATIC, 0);
	// Units (vehicles, characters): dynamic casters, dynamically shaded.
	Expect("unit", false, false, true, false, RT_MASK_DYNAMIC, RT_CUSTOM_DYNAMIC);
	// Level geometry lit at run time (Glacier's mountain and ice cave): static occluder, dynamically shaded.
	Expect("runtime-lit level", false, false, true, true, RT_MASK_STATIC, RT_CUSTOM_DYNAMIC);
	// Shadow-only stand-ins and the first-person weapon keep their own masks.
	Expect("shadow only", true, false, true, false, RT_MASK_SHADOW_ONLY, RT_CUSTOM_DYNAMIC);
	Expect("view model", false, true, true, false, RT_MASK_VIEW_MODEL, RT_CUSTOM_DYNAMIC);
	// Kept in the TLAS after leaving the view (so a roof overhead still blocks the sun): level geometry and prelit
	// draws; never units, skins or alpha-tested draws.
	struct { const char *what; bool transient, alpha, baked, level, keep; } persist[] = {
		{ "prelit", false, false, true, false, true },
		{ "runtime-lit level", false, false, false, true, true },
		{ "unit", false, false, false, false, false },
		{ "skin", true, false, false, false, false },
		{ "alpha-tested level", false, true, false, true, false },
		{ "alpha-tested prelit", false, true, true, false, false },
	};
	for (const auto &c : persist) {
		if (Rt_Instance_Persists(c.transient, c.alpha, c.baked, c.level) != c.keep) {
			std::cerr << c.what << ": persists " << !c.keep << ", expected " << c.keep << "\n";
			++Failures;
		}
	}
	if (Failures == 0) {
		std::cout << "RtInstanceMaskTests: all passed\n";
	}
	return Failures == 0 ? 0 : 1;
}
