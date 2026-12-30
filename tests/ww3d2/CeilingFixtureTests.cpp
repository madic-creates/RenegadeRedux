// Glowing surfaces that are lamp panels in a ceiling (vk_ceiling_fixture.h): which ones get the downward light.

#include "vk_ceiling_fixture.h"

#include <cmath>
#include <iostream>

namespace {

int Failures = 0;

void Expect(const char *what, bool got, bool expected)
{
	if (got != expected) {
		std::cerr << what << ": got " << got << ", expected " << expected << "\n";
		++Failures;
	}
}

} // namespace

int main()
{
	using vkrhi::Rt_Ceiling_Fixture;
	const float up[3] = { 0.0f, 0.0f, 1.0f };
	const float down[3] = { 0.0f, 0.0f, -1.0f };
	const float tilted[3] = { 0.0f, 0.5f, 0.866f };		// 30 degrees off vertical
	const float wall[3] = { 1.0f, 0.0f, 0.0f };
	const float eye[3] = { 83.3f, -25.6f, 1.7f };
	const float lamp[3] = { 90.6f, -22.5f, 4.0f };		// the barracks strip light (C&C_Field)
	const float floor_marker[3] = { 90.0f, -22.5f, 0.05f };

	// A flat horizontal panel above the eye: a ceiling lamp, whichever way its axis was modelled.
	Expect("flat panel above, axis up", Rt_Ceiling_Fixture(true, up, lamp, eye), true);
	Expect("flat panel above, axis down", Rt_Ceiling_Fixture(true, down, lamp, eye), true);
	Expect("flat panel above, tilted 30 degrees", Rt_Ceiling_Fixture(true, tilted, lamp, eye), true);
	// Screens on walls keep their light as it is.
	Expect("wall screen", Rt_Ceiling_Fixture(true, wall, lamp, eye), false);
	// A boxy glowing object (not a panel) and glowing floor markers are no ceiling lamps.
	Expect("not flat", Rt_Ceiling_Fixture(false, up, lamp, eye), false);
	Expect("below the eye", Rt_Ceiling_Fixture(true, up, floor_marker, eye), false);
	// At eye height there is no telling which side it lights.
	const float level[3] = { 90.6f, -22.5f, 1.8f };
	Expect("at eye height", Rt_Ceiling_Fixture(true, up, level, eye), false);

	// Relit world: the glowing-surface and ceiling-fixture lights take the Relit world gain; off they keep today's light.
	using vkrhi::Rt_Emissive_Gain;
	auto near = [](float a, float b) { return std::fabs(a - b) < 1e-6f; };
	Expect("off: gain 1 whatever the Relit world gain", near(Rt_Emissive_Gain(false, 3.0f), 1.0f), true);
	Expect("off: gain 1 with a zero Relit world gain", near(Rt_Emissive_Gain(false, 0.0f), 1.0f), true);
	Expect("on: the Relit world gain", near(Rt_Emissive_Gain(true, 3.0f), 3.0f), true);
	Expect("on: gain 1 stays 1", near(Rt_Emissive_Gain(true, 1.0f), 1.0f), true);
	Expect("on: NaN gives 1", near(Rt_Emissive_Gain(true, std::nanf("")), 1.0f), true);
	Expect("on: infinity gives 1", near(Rt_Emissive_Gain(true, INFINITY), 1.0f), true);
	Expect("on: negative clamps to 0", near(Rt_Emissive_Gain(true, -2.0f), 0.0f), true);
	Expect("on: clamps high", near(Rt_Emissive_Gain(true, 1000.0f), vkrhi::RT_EMISSIVE_GAIN_MAX), true);

	// The glowing-surface lights run with their own option, or with Relit world (with RT relighting), whose rooms they light.
	using vkrhi::Rt_Glowing_Lights_Wanted;
	Expect("option on", Rt_Glowing_Lights_Wanted(true, false, false), true);
	Expect("option on, Relit world on", Rt_Glowing_Lights_Wanted(true, true, true), true);
	Expect("option off, Relit world off", Rt_Glowing_Lights_Wanted(false, false, true), false);
	Expect("option off, Relit world on with relighting", Rt_Glowing_Lights_Wanted(false, true, true), true);
	Expect("option off, Relit world on without relighting", Rt_Glowing_Lights_Wanted(false, true, false), false);

	// Relit world lights the rooms only while RT relighting runs (Relit_Rooms_Lit); without it the world keeps the bake, and
	// glowing lights turned on with their own option keep today's gain instead of RELIT_EMISSIVE_GAIN over the bake.
	using vkrhi::Relit_Rooms_Lit;
	Expect("rooms lit: Relit world and relighting", Relit_Rooms_Lit(true, 0.8f), true);
	Expect("rooms lit: Relit world without relighting", Relit_Rooms_Lit(true, 0.0f), false);
	Expect("rooms lit: relighting without Relit world", Relit_Rooms_Lit(false, 0.8f), false);
	Expect("rooms lit: NaN relight strength", Relit_Rooms_Lit(true, std::nanf("")), false);
	Expect("option on, Relit world on, relighting off: gain 1", near(Rt_Emissive_Gain(Relit_Rooms_Lit(true, 0.0f), 4.0f), 1.0f), true);
	Expect("option on, Relit world on, relighting on: Relit gain", near(Rt_Emissive_Gain(Relit_Rooms_Lit(true, 0.8f), 4.0f), 4.0f), true);

	// Relit world: a pixel's summed glowing-surface light (gain applied) rolls off above the cap, never below today's light
	// (the sum over the gain). Dim pools keep the full gain; a wall next to a console of stacked panels no longer floods.
	using vkrhi::Relit_Glow_Roll_Off;
	const float cap = 0.6f, gain = 4.0f;
	Expect("roll-off: no cap keeps the light", near(Relit_Glow_Roll_Off(2.0f, gain, 0.0f), 2.0f), true);
	Expect("roll-off: dim light (half the cap) unchanged", near(Relit_Glow_Roll_Off(0.3f, gain, cap), 0.3f), true);
	Expect("roll-off: zero stays zero", near(Relit_Glow_Roll_Off(0.0f, gain, cap), 0.0f), true);
	Expect("roll-off: above the knee lower", Relit_Glow_Roll_Off(0.5f, gain, cap) < 0.5f, true);
	Expect("roll-off: bright light stays under the cap", Relit_Glow_Roll_Off(2.0f, gain, cap) < cap, true);
	Expect("roll-off: rises with the light", Relit_Glow_Roll_Off(1.0f, gain, cap) < Relit_Glow_Roll_Off(1.5f, gain, cap), true);
	Expect("roll-off: never below today's light", near(Relit_Glow_Roll_Off(8.0f, gain, cap), 2.0f), true);
	Expect("roll-off: continuous at the knee", std::fabs(Relit_Glow_Roll_Off(0.3001f, gain, cap) - 0.3001f) < 1e-4f, true);
	Expect("roll-off: gain 1 is today's light", near(Relit_Glow_Roll_Off(2.0f, 1.0f, cap), 2.0f), true);
	Expect("roll-off: NaN light gives 0", near(Relit_Glow_Roll_Off(std::nanf(""), gain, cap), 0.0f), true);

	// Relit world: on a relit pixel that light is held to a share of the pixel's own bake too, so a room the level lights already
	// light (C&C_Field refinery) is not lit twice. A dark bake counts as RELIT_GLOW_BAKE_MIN: screens still light dark corners.
	using vkrhi::Relit_Glow_Bake_Bound;
	const float low = vkrhi::RELIT_GLOW_BAKE_MIN;
	Expect("bake bound: 0 keeps the light", near(Relit_Glow_Bake_Bound(2.0f, 0.5f, 0.0f), 2.0f), true);
	Expect("bake bound: dim light unchanged", near(Relit_Glow_Bake_Bound(0.1f, 0.5f, 0.4f), 0.1f), true);
	Expect("bake bound: bright light stays under share x bake", Relit_Glow_Bake_Bound(3.0f, 0.5f, 0.4f) <= 0.2f && Relit_Glow_Bake_Bound(3.0f, 0.5f, 0.4f) > 0.19f, true);
	Expect("bake bound: rises with the light", Relit_Glow_Bake_Bound(0.12f, 0.5f, 0.4f) < Relit_Glow_Bake_Bound(0.2f, 0.5f, 0.4f), true);
	Expect("bake bound: a brighter bake keeps more", Relit_Glow_Bake_Bound(1.0f, 0.4f, 0.4f) < Relit_Glow_Bake_Bound(1.0f, 0.8f, 0.4f), true);
	Expect("bake bound: a black bake counts as the minimum", near(Relit_Glow_Bake_Bound(1.0f, 0.0f, 0.4f), Relit_Glow_Bake_Bound(1.0f, low, 0.4f)) && Relit_Glow_Bake_Bound(1.0f, 0.0f, 0.4f) > 0.0f, true);
	Expect("bake bound: a lightmap gets its share", near(Relit_Glow_Bake_Bound(1.0f, 0.1f, 0.4f, true), 0.04f * vkrhi::RELIT_GLOW_LIGHTMAP_SHARE), true);
	Expect("bake bound: a black lightmap counts as the bake floor", near(Relit_Glow_Bake_Bound(1.0f, 0.0f, 0.4f, true), Relit_Glow_Bake_Bound(1.0f, vkrhi::RELIT_BAKE_FLOOR, 0.4f, true)), true);
	Expect("bake bound: dim light on a lightmap unchanged", near(Relit_Glow_Bake_Bound(0.02f, 0.5f, 0.4f, true), 0.02f), true);
	Expect("bake bound: NaN bake keeps the light", near(Relit_Glow_Bake_Bound(1.0f, std::nanf(""), 0.4f), 1.0f), true);
	Expect("bake bound: NaN light gives 0", near(Relit_Glow_Bake_Bound(std::nanf(""), 0.5f, 0.4f), 0.0f), true);

	if (Failures != 0) {
		std::cerr << Failures << " failure(s)\n";
		return 1;
	}
	std::cout << "ceiling fixture tests passed\n";
	return 0;
}
