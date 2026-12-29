// Relit world (vk_relit_world.h, docs/specs/relit-world.md): per-level blend and gain, their overrides, and the relight
// constants with Relit world off.

#include "vk_relit_world.h"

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

bool Near(float a, float b)
{
	return std::fabs(a - b) < 1e-6f;
}

} // namespace

int main()
{
	using namespace vkrhi;

	// The spec's clamp constants.
	Check(RELIT_RATIO_MAX == 8.0f, "ratio max 8");
	Check(RELIT_BAKE_FLOOR == 0.04f, "bake floor 0.04");
	Check(RELIT_CHROMA_MAX == 2.0f, "chroma max 2");
	Check(RELIT_EMISSIVE_GAIN == 1.0f, "emissive gain 1 for now");

	// Unknown levels (and no level) get blend 1 and gain 1.
	Check(Near(Relit_World_Blend("C&C_Unknown.mix", nullptr), 1.0f), "unknown level blend 1");
	Check(Near(Relit_World_Gain("C&C_Unknown.mix", nullptr), 1.0f), "unknown level gain 1");
	Check(Near(Relit_World_Blend(nullptr, nullptr), 1.0f), "no level blend 1");
	Check(Near(Relit_World_Gain(nullptr, nullptr), 1.0f), "no level gain 1");
	Check(Near(Relit_World_Blend("", nullptr), 1.0f), "empty level blend 1");

	// OPENW3D_RELIT_WORLD_BLEND overrides every level; out of range clamps to 0..1; garbage is ignored.
	Check(Near(Relit_World_Blend("C&C_Field.mix", "0.3"), 0.3f), "blend override 0.3");
	Check(Near(Relit_World_Blend("M01.mix", "0.3"), 0.3f), "blend override any level");
	Check(Near(Relit_World_Blend("C&C_Field.mix", "1.7"), 1.0f), "blend override clamps high");
	Check(Near(Relit_World_Blend("C&C_Field.mix", "-2"), 0.0f), "blend override clamps low");
	Check(Near(Relit_World_Blend("C&C_Field.mix", "0"), 0.0f), "blend override 0 is the bake");
	Check(Near(Relit_World_Blend("C&C_Field.mix", "abc"), 1.0f), "blend garbage ignored");
	Check(Near(Relit_World_Blend("C&C_Field.mix", "0.3x"), 1.0f), "blend trailing garbage ignored");
	Check(Near(Relit_World_Blend("C&C_Field.mix", ""), 1.0f), "blend empty ignored");
	Check(Near(Relit_World_Blend("C&C_Field.mix", "nan"), 1.0f), "blend nan ignored");
	Check(Near(Relit_World_Blend("C&C_Field.mix", " 0.5 "), 0.5f), "blend with spaces");

	// OPENW3D_RELIT_WORLD_GAIN the same way, clamped to RELIT_GAIN_MIN..RELIT_GAIN_MAX.
	Check(Near(Relit_World_Gain("C&C_Field.mix", "1.5"), 1.5f), "gain override 1.5");
	Check(Near(Relit_World_Gain("C&C_Field.mix", "100"), RELIT_GAIN_MAX), "gain override clamps high");
	Check(Near(Relit_World_Gain("C&C_Field.mix", "0"), RELIT_GAIN_MIN), "gain override clamps low");
	Check(Near(Relit_World_Gain("C&C_Field.mix", "inf"), 1.0f), "gain inf ignored");
	Check(Near(Relit_World_Gain("C&C_Field.mix", "x"), 1.0f), "gain garbage ignored");

	// Table entries match on the level's file name: any case, any directory, with or without the extension.
	const RelitWorldLevel table[] = {
		{ "C&C_Field.mix", 0.5f, 1.25f },
		{ "M01.mix", 0.0f, 0.8f },
		{ nullptr, 1.0f, 1.0f },
	};
	Check(Near(Relit_World_Blend("C&C_Field.mix", nullptr, table), 0.5f), "table blend exact");
	Check(Near(Relit_World_Blend("c&c_field", nullptr, table), 0.5f), "table blend lower case, no extension");
	Check(Near(Relit_World_Blend("C&C_FIELD.MIX", nullptr, table), 0.5f), "table blend upper case");
	Check(Near(Relit_World_Blend("data/maps\\C&C_Field.mix", nullptr, table), 0.5f), "table blend with directory");
	Check(Near(Relit_World_Gain("c&c_field", nullptr, table), 1.25f), "table gain case-insensitive");
	Check(Near(Relit_World_Gain("m01", nullptr, table), 0.8f), "table second entry");
	Check(Near(Relit_World_Blend("C&C_Field_Flying.mix", nullptr, table), 1.0f), "prefix is no match");
	Check(Near(Relit_World_Blend("C&C_Fiel.mix", nullptr, table), 1.0f), "shorter name is no match");
	Check(Near(Relit_World_Blend("C&C_Field.lsd", nullptr, table), 0.5f), "other extension still the level");
	// The override wins over the table.
	Check(Near(Relit_World_Blend("c&c_field", "0.25", table), 0.25f), "override wins over table blend");
	Check(Near(Relit_World_Gain("c&c_field", "2", table), 2.0f), "override wins over table gain");

	// The built-in table starts empty: every level gets 1 and 1.
	for (const char *level : { "C&C_Field.mix", "C&C_Islands.mix", "M01.mix", "M13.mix", "C&C_Hourglass.mix" }) {
		Check(Near(Relit_World_Blend(level, nullptr), 1.0f), "built-in table blend 1");
		Check(Near(Relit_World_Gain(level, nullptr), 1.0f), "built-in table gain 1");
	}

	// Off keeps today's constants: luminance-only apply, per-screen exposure to the bake at today's easing rate, today's
	// relight strength and sun-averted shares, no gain and no blend.
	{
		const RelitRelightConstants off = Relit_Relight_Constants(false, 1.7f, 0.4f);
		Check(!off.full_colour, "off: luminance only");
		Check(off.screen_exposure, "off: per-screen exposure to the bake");
		Check(off.exposure_rate == RT_RELIGHT_EXPOSURE_RATE, "off: today's exposure rate");
		Check(off.strength == RT_RELIGHT_STRENGTH, "off: today's relight strength");
		Check(off.averted_floor == RT_RELIGHT_AVERTED_FLOOR, "off: today's averted floor");
		Check(off.averted_sky == RT_RELIGHT_AVERTED_SKY, "off: today's averted sky share");
		Check(off.gain == 1.0f, "off: no gain");
		Check(off.blend == 0.0f, "off: no relit world share");
	}
	{
		const RelitRelightConstants on = Relit_Relight_Constants(true, 1.7f, 0.4f);
		Check(on.full_colour, "on: full colour");
		Check(!on.screen_exposure, "on: absolute exposure");
		Check(Near(on.gain, 1.7f), "on: level gain");
		Check(Near(on.blend, 0.4f), "on: level blend");
		Check(on.strength == RT_RELIGHT_STRENGTH, "on: same relight strength");
		const RelitRelightConstants wild = Relit_Relight_Constants(true, 100.0f, 3.0f);
		Check(Near(wild.gain, RELIT_GAIN_MAX) && Near(wild.blend, 1.0f), "on: gain and blend clamped");
		const RelitRelightConstants bad = Relit_Relight_Constants(true, NAN, NAN);
		Check(Near(bad.gain, 1.0f) && Near(bad.blend, 1.0f), "on: NaN gain and blend fall back to 1");
	}

	if (Failures == 0) {
		std::cout << "RelitWorldTests: all passed\n";
	}
	return Failures == 0 ? 0 : 1;
}
