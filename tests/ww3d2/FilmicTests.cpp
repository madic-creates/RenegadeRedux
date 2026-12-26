// Filmic tone curve and per-level colour grades (vk_filmic.h).

#include "vk_filmic.h"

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

bool Same(const vkrhi::Grade &a, const vkrhi::Grade &b)
{
	return a.exposure == b.exposure && a.contrast == b.contrast && a.saturation == b.saturation && a.white_balance[0] == b.white_balance[0] &&
		a.white_balance[1] == b.white_balance[1] && a.white_balance[2] == b.white_balance[2] && a.black_floor == b.black_floor;
}

// The tone map pass on one pixel, as hdr_tonemap.comp does it with FILMIC on: scene light plus bloom, Filmic_Curve on
// the brightest channel (hue kept), the excess-to-white mix (White_Blend), the "white is white" mix (tested on the scene
// light alone with FILMIC, on scene plus bloom in the old pass: white_test_with_bloom), then the grade.
struct Rgb
{
	float r, g, b;
};

float Smoothstep(float a, float b, float x)
{
	const float t = std::fmin(std::fmax((x - a) / (b - a), 0.0f), 1.0f);
	return t * t * (3.0f - 2.0f * t);
}

Rgb Toward_Grey(Rgb c, float amount)
{
	const float m = std::fmax(c.r, std::fmax(c.g, c.b));
	return { c.r + (m - c.r) * amount, c.g + (m - c.g) * amount, c.b + (m - c.b) * amount };
}

Rgb Tone_Map(Rgb lit, Rgb bloom, float blend, bool white_test_with_bloom, const vkrhi::Grade &grade)
{
	const Rgb hdr = { lit.r + bloom.r, lit.g + bloom.g, lit.b + bloom.b };
	const Rgb white_test = white_test_with_bloom ? hdr : lit;
	const float m = std::fmax(hdr.r, std::fmax(hdr.g, hdr.b));
	const float scale = vkrhi::Filmic_Curve(m) / m;
	Rgb c = { hdr.r * scale, hdr.g * scale, hdr.b * scale };
	c = Toward_Grey(c, vkrhi::White_Blend(m, blend));
	c = Toward_Grey(c, Smoothstep(0.8f, 1.0f, std::fmin(white_test.r, std::fmin(white_test.g, white_test.b))));
	const float luma = 0.2126f * c.r + 0.7152f * c.g + 0.0722f * c.b;
	float out[3] = { c.r, c.g, c.b };
	for (int i = 0; i < 3; ++i) {
		float v = std::fmax(luma + (out[i] - luma) * grade.saturation, 0.0f);
		v = 0.18f * std::pow(v / 0.18f, grade.contrast);
		v = std::fmin(std::fmax(v * grade.white_balance[i], 0.0f), 1.0f);
		out[i] = grade.black_floor + (1.0f - grade.black_floor) * v;
	}
	return { out[0], out[1], out[2] };
}

void Check_Readable(const char *map)
{
	const vkrhi::Grade grade = vkrhi::Level_Grade(map);
	if (grade.black_floor < 0.02f || grade.saturation < 0.75f) {
		std::cerr << "FAIL: grade of " << map << " below the readability floor (black floor " << grade.black_floor << ", saturation "
			<< grade.saturation << ")\n";
		++Failures;
	}
}

} // namespace

int main()
{
	using namespace vkrhi;

	// Curve: starts at black, rises everywhere, keeps mid-grey, approaches white without reaching it.
	Check(Filmic_Curve(0.0f) == 0.0f, "Filmic_Curve(0) == 0");
	float previous = Filmic_Curve(0.0f);
	bool monotonic = true;
	for (int i = 1; i <= 1600; ++i) {
		const float value = Filmic_Curve(float(i) * 0.01f);
		if (!(value > previous)) {
			std::cerr << "not increasing at " << float(i) * 0.01f << ": " << value << " after " << previous << "\n";
			monotonic = false;
		}
		previous = value;
	}
	Check(monotonic, "Filmic_Curve monotonic over 0..16");
	Check(Filmic_Curve(0.18f) >= 0.16f && Filmic_Curve(0.18f) <= 0.20f, "0.16 <= Filmic_Curve(0.18) <= 0.20");
	Check(Filmic_Curve(16.0f) < 1.0f, "Filmic_Curve(16) < 1");
	Check(Filmic_Curve(16.0f) > 0.97f, "Filmic_Curve(16) > 0.97");

	// Only with HDR: the LDR path stays exactly as before.
	Check(!Filmic_Active(false, true), "Filmic_Active(false, true) == false");
	Check(!Filmic_Active(true, false), "Filmic_Active(true, false) == false");
	Check(Filmic_Active(true, true), "Filmic_Active(true, true) == true");

	// Per-level grades, matched case-insensitively on the file name.
	Check(!Same(Level_Grade("c&c_islands.mix"), Level_Grade("unknown.mix")), "Islands has its own grade");
	Check(Same(Level_Grade("C&C_Islands.mix"), Level_Grade("c&c_islands.mix")), "map names match case-insensitively");
	Check(!Same(Level_Grade("C&C_Field.mix"), Level_Grade("unknown.mix")), "Field has its own grade");
	Check(Same(Level_Grade(nullptr), Level_Grade("unknown.mix")), "no map name gives the default grade");
	Check(Same(Level_Grade(""), Level_Grade("unknown.mix")), "an empty map name gives the default grade");
	Check(!Same(Level_Grade("C&C_Islands_Extra.mix"), Level_Grade("C&C_Islands.mix")), "the whole name must match, not a prefix");
	Check(Level_Grade("C&C_Islands.mix").white_balance[0] > Level_Grade("C&C_Islands.mix").white_balance[2], "Islands is warmer");
	Check(Level_Grade("C&C_Field.mix").white_balance[2] >= Level_Grade("C&C_Field.mix").white_balance[0], "Field is not warm");
	Check(Level_Grade("C&C_Field.mix").black_floor > Level_Grade("unknown.mix").black_floor, "Field's blacks are lifted, not crushed");

	// Readability floor for every grade.
	for (const char *map : { "unknown.mix", "C&C_Islands.mix", "C&C_Field.mix", "C&C_City.mix", "C&C_City_Flying.mix", "C&C_Glacier_Flying.mix" }) {
		Check_Readable(map);
	}
	for (const GradeEntry &entry : LevelGrades) {
		Check_Readable(entry.map);
	}

	// White blend: nothing below 1, more the further above, never more than 0.6 (the shader's cap); weaker than before (0.5).
	Check(White_Blend(1.0f, HDR_WHITE_BLEND) == 0.0f, "White_Blend(1) == 0");
	Check(White_Blend(0.5f, HDR_WHITE_BLEND) == 0.0f, "White_Blend(0.5) == 0");
	Check(White_Blend(2.0f, HDR_WHITE_BLEND) > White_Blend(1.5f, HDR_WHITE_BLEND), "White_Blend rises with the excess");
	Check(White_Blend(100.0f, HDR_WHITE_BLEND) <= 0.6f, "White_Blend <= 0.6");
	Check(HDR_WHITE_BLEND > 0.0f && HDR_WHITE_BLEND < 0.5f, "0 < HDR_WHITE_BLEND < 0.5 (the old blend)");

	// Fire core (VU-14): the hottest colour of fire.glsl, also with bloom on top of it (up to 1.8x), keeps its colour
	// through the filmic pass and every grade: red clearly above blue, no white disc.
	Check(FIRE_CORE_MAX > 1.0f && FIRE_CORE_MAX < 1.5f, "1 < FIRE_CORE_MAX < 1.5 (the old core)");
	const Rgb core = { FIRE_CORE_MAX * FIRE_CORE_TINT[0], FIRE_CORE_MAX * FIRE_CORE_TINT[1], FIRE_CORE_MAX * FIRE_CORE_TINT[2] };
	for (float bloom : { 0.0f, 0.4f, 0.8f }) {
		const Rgb glow = { core.r * bloom, core.g * bloom, core.b * bloom };
		for (const Grade &grade : { DEFAULT_GRADE, WARM_GRADE, NIGHT_GRADE, COOL_GRADE }) {
			const Rgb shown = Tone_Map(core, glow, HDR_WHITE_BLEND, false, grade);
			if (!(shown.r - shown.b > 0.15f)) {
				std::cerr << "FAIL: fire core with bloom x" << bloom << " shows as " << shown.r << " " << shown.g << " " << shown.b
					<< ": r - b <= 0.15\n";
				++Failures;
			}
		}
	}
	// The old core (1.50, 1.26, 0.72) with the old pass went white under bloom: the check above would catch it.
	{
		const Rgb old_core = { 1.50f, 1.26f, 0.72f };
		const Rgb glow = { old_core.r * 0.8f, old_core.g * 0.8f, old_core.b * 0.8f };
		const Rgb shown = Tone_Map(old_core, glow, HDR_WHITE_BLEND_OLD, true, WARM_GRADE);
		Check(shown.r - shown.b <= 0.15f, "the old fire core under bloom fails the core check (the test can tell)");
	}

	// The white disc of the captures (finding 14): bright cream smoke around the fireball with its bloom over it. Bloom
	// lifted every channel over 0.8 and the "white is white" mix bleached it; tested on the scene light it stays coloured.
	{
		const Rgb smoke = { 1.0f, 0.92f, 0.7f };
		const Rgb glow = { 0.6f, 0.55f, 0.4f };
		for (const Grade &grade : { DEFAULT_GRADE, WARM_GRADE, NIGHT_GRADE, COOL_GRADE }) {
			const Rgb shown = Tone_Map(smoke, glow, HDR_WHITE_BLEND, false, grade);
			// Cream, not white (the smoke itself is pale; the old pass gave 1, 1, 1).
			Check(shown.r - shown.b > 0.1f, "bright smoke under bloom keeps its colour (no white disc)");
		}
		const Rgb old_shown = Tone_Map(smoke, glow, HDR_WHITE_BLEND_OLD, true, WARM_GRADE);
		Check(old_shown.r - old_shown.b <= 0.15f, "the old pass bleaches bright smoke under bloom (the test can tell)");
	}

	return Failures == 0 ? 0 : 1;
}
