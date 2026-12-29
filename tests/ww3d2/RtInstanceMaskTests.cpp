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
	// The camera inside a dynamic instance's box marks the player's own body: the RT lighting pass leaves its pixels alone. The
	// first-person weapon and its hands reach back to the eye too; with view model shadows on (ViewModelShadows) they are shaded.
	struct { const char *what; bool inside, view_model, view_model_shadows, contains; } eye[] = {
		{ "own body", true, false, true, true },
		{ "own body, option off", true, false, false, true },
		{ "view model around the eye, option on", true, true, true, false },
		{ "view model around the eye, option off", true, true, false, true },
		{ "view model in front", false, true, true, false },
		{ "unit away from the eye", false, false, false, false },
	};
	for (const auto &c : eye) {
		if (Rt_Contains_Eye(c.inside, c.view_model, c.view_model_shadows) != c.contains) {
			std::cerr << c.what << ": contains eye " << !c.contains << ", expected " << c.contains << "\n";
			++Failures;
		}
	}
	// Shadow map casters: the weapon casts nothing with the option on (as in the RT scene), as before with it off.
	if (!Shadow_Map_Casts(false, false) || !Shadow_Map_Casts(false, true) || !Shadow_Map_Casts(true, false) || Shadow_Map_Casts(true, true)) {
		std::cerr << "Shadow_Map_Casts: the view model must cast only with view model shadows off\n";
		++Failures;
	}
	if (Failures == 0) {
		std::cout << "RtInstanceMaskTests: all passed\n";
	}
	return Failures == 0 ? 0 : 1;
}
