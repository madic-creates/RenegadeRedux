// Per-map colour looks after the filmic grade (vk_level_look.h).

#include "vk_level_look.h"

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

bool Same(const vkrhi::Look &a, const vkrhi::Look &b)
{
	for (int i = 0; i < vkrhi::LOOK_HUES; ++i) {
		if (a.hue_saturation[i] != b.hue_saturation[i]) {
			return false;
		}
	}
	for (int i = 0; i < 3; ++i) {
		if (a.shadow_tint[i] != b.shadow_tint[i] || a.highlight_tint[i] != b.highlight_tint[i]) {
			return false;
		}
	}
	return true;
}

struct Rgb
{
	float c[3];
};

Rgb Shaped(Rgb in, const vkrhi::Look &look)
{
	vkrhi::Apply_Look(in.c, look);
	return in;
}

float Luma(const Rgb &v)
{
	return vkrhi::LOOK_LUMA[0] * v.c[0] + vkrhi::LOOK_LUMA[1] * v.c[1] + vkrhi::LOOK_LUMA[2] * v.c[2];
}

float Chroma(const Rgb &v)
{
	return std::fmax(v.c[0], std::fmax(v.c[1], v.c[2])) - std::fmin(v.c[0], std::fmin(v.c[1], v.c[2]));
}

// Hue difference in degrees (circular).
float Hue_Delta(const Rgb &a, const Rgb &b)
{
	float d = std::fabs(vkrhi::Look_Hue(a.c) - vkrhi::Look_Hue(b.c)) * 60.0f;
	return d > 180.0f ? 360.0f - d : d;
}

// Readability colours (display values after the grade): team markings, tiberium glow, a lit console screen.
constexpr Rgb NOD_RED = { { 0.78f, 0.12f, 0.10f } };
constexpr Rgb GDI_GOLD = { { 0.90f, 0.72f, 0.16f } };
constexpr Rgb TIBERIUM = { { 0.30f, 0.95f, 0.22f } };
constexpr Rgb SCREEN = { { 0.25f, 0.90f, 0.30f } };
constexpr Rgb TEAM_COLOURS[] = { NOD_RED, GDI_GOLD, TIBERIUM, SCREEN };

const vkrhi::Look ALL_LOOKS[] = { vkrhi::DEFAULT_LOOK, vkrhi::SUNSET_LOOK, vkrhi::NIGHT_LOOK, vkrhi::SNOW_LOOK, vkrhi::OVERCAST_LOOK };

} // namespace

int main()
{
	using namespace vkrhi;

	// Map selection: like LevelGrades (case-insensitive, directory ignored), unknown maps get the default look.
	Check(Same(Level_Look("C&C_Islands.mix"), SUNSET_LOOK), "Islands gets the sunset look");
	Check(Same(Level_Look("c&c_field.MIX"), NIGHT_LOOK), "Field gets the night look (any case)");
	Check(Same(Level_Look("data\\C&C_City_Flying.mix"), NIGHT_LOOK), "City Flying gets the night look (directory ignored)");
	Check(Same(Level_Look("C&C_Glacier_Flying.mix"), SNOW_LOOK), "Glacier gets the snow look");
	Check(Same(Level_Look("M02.mix"), SNOW_LOOK), "the snow mission gets the snow look");
	Check(Same(Level_Look("C&C_Hourglass.mix"), DEFAULT_LOOK), "other maps get the default look");
	Check(Same(Level_Look(nullptr), DEFAULT_LOOK), "no level: the default look");
	for (const GradeEntry &grade : LevelGrades) {
		bool found = false;
		for (const LookEntry &look : LevelLooks) {
			found = found || filmic_detail::Same_Name(grade.map, look.map);
		}
		Check(found, "every map with its own grade has its own look");
	}

	// Hue bands.
	Check(std::fabs(Look_Hue(NOD_RED.c) - 0.03f) < 0.05f, "red is hue 0");
	{
		const float yellow[3] = { 0.8f, 0.8f, 0.1f }, green[3] = { 0.1f, 0.8f, 0.1f }, cyan[3] = { 0.1f, 0.8f, 0.8f };
		const float blue[3] = { 0.1f, 0.1f, 0.8f }, magenta[3] = { 0.8f, 0.1f, 0.8f }, pinkred[3] = { 0.8f, 0.1f, 0.2f };
		Check(std::fabs(Look_Hue(yellow) - 1.0f) < 1e-4f && std::fabs(Look_Hue(green) - 2.0f) < 1e-4f && std::fabs(Look_Hue(cyan) - 3.0f) < 1e-4f &&
				std::fabs(Look_Hue(blue) - 4.0f) < 1e-4f && std::fabs(Look_Hue(magenta) - 5.0f) < 1e-4f,
			"hue bands: yellow 1, green 2, cyan 3, blue 4, magenta 5");
		Check(Look_Hue(pinkred) > 5.8f && Look_Hue(pinkred) < 6.0f, "a red leaning to magenta wraps just below 6");
	}

	// Neutral does nothing; greys keep their brightness through every look (tints normalized to luma 1).
	{
		const Rgb samples[] = { { { 0.66f, 0.48f, 0.36f } }, { { 0.2f, 0.3f, 0.25f } }, NOD_RED, { { 0.5f, 0.5f, 0.5f } } };
		bool same = true;
		for (const Rgb &s : samples) {
			const Rgb out = Shaped(s, NEUTRAL_LOOK);
			for (int i = 0; i < 3; ++i) {
				same = same && std::fabs(out.c[i] - s.c[i]) < 1e-5f;
			}
		}
		Check(same, "the neutral look leaves colours unchanged");
		bool grey_kept = true;
		for (const vkrhi::Look &look : ALL_LOOKS) {
			for (float v = 0.05f; v <= 0.95f; v += 0.05f) {
				const Rgb grey = { { v, v, v } };
				grey_kept = grey_kept && std::fabs(Luma(Shaped(grey, look)) - v) < 0.01f * v + 1e-3f;
			}
		}
		Check(grey_kept, "greys keep their brightness through every look (within 1 %)");
	}

	// Strength bounds: no band drops below 0.6 (colour stays colour), no tint moves a channel more than 20 %.
	for (const vkrhi::Look &look : ALL_LOOKS) {
		bool ok = true;
		for (float s : look.hue_saturation) {
			ok = ok && s >= 0.6f && s <= 1.1f;
		}
		for (int i = 0; i < 3; ++i) {
			ok = ok && std::fabs(look.shadow_tint[i] - 1.0f) <= 0.2f && std::fabs(look.highlight_tint[i] - 1.0f) <= 0.2f;
		}
		Check(ok, "look bands within 0.6..1.1, tints within 20 %");
	}

	// Readability: team colours, tiberium and screens keep hue, chroma and brightness through every look, also blended
	// towards the overcast look.
	for (const vkrhi::Look &base : ALL_LOOKS) {
		for (float w = 0.0f; w <= 1.0f; w += 0.5f) {
			const vkrhi::Look look = Look_Mix(base, OVERCAST_LOOK, w);
			for (const Rgb &team : TEAM_COLOURS) {
				const Rgb out = Shaped(team, look);
				Check(Hue_Delta(team, out) < 4.0f, "team colour hue within 4 degrees");
				Check(std::fabs(Chroma(out) / Chroma(team) - 1.0f) < 0.08f, "team colour chroma within 8 %");
				Check(std::fabs(Luma(out) / Luma(team) - 1.0f) < 0.05f, "team colour brightness within 5 %");
			}
		}
	}

	// Readability: a soldier in shade against the ground keeps its luma contrast within 5 % in every look.
	{
		const Rgb soldier = { { 0.15f, 0.14f, 0.13f } }, ground[] = { { { 0.40f, 0.42f, 0.22f } }, { { 0.35f, 0.30f, 0.25f } }, { { 0.32f, 0.32f, 0.40f } } };
		for (const vkrhi::Look &look : ALL_LOOKS) {
			for (const Rgb &g : ground) {
				const float before = Luma(g) / Luma(soldier);
				const float after = Luma(Shaped(g, look)) / Luma(Shaped(soldier, look));
				Check(std::fabs(after / before - 1.0f) < 0.05f, "unit against ground: luma contrast within 5 %");
			}
		}
	}

	// Visible: the looks shape the 2002 casts the scout found (td-0cb273 sheets).
	{
		const Rgb sky = { { 0.66f, 0.48f, 0.36f } }, grass = { { 0.45f, 0.58f, 0.22f } };
		Check(Chroma(Shaped(sky, SUNSET_LOOK)) < 0.75f * Chroma(sky), "Islands: the orange sky loses at least a quarter of its chroma");
		Check(Chroma(Shaped(grass, SUNSET_LOOK)) < 0.85f * Chroma(grass), "Islands: the lime grass loses chroma");
		const Rgb shade = { { 0.22f, 0.21f, 0.20f } };
		const Rgb shade_out = Shaped(shade, SUNSET_LOOK);
		Check(shade_out.c[2] > shade_out.c[0] + 0.02f, "Islands: shade turns cool");
		const Rgb wall = { { 0.20f, 0.32f, 0.26f } };
		const Rgb wall_out = Shaped(wall, NIGHT_LOOK);
		Check(wall_out.c[1] - std::fmax(wall_out.c[0], wall_out.c[2]) < 0.6f * (wall.c[1] - std::fmax(wall.c[0], wall.c[2])),
			"interiors: the green wall loses most of its green dominance");
		const Rgb lilac = { { 0.45f, 0.42f, 0.55f } };
		const Rgb lilac_out = Shaped(lilac, NIGHT_LOOK);
		Check(Look_Hue(lilac_out.c) < Look_Hue(lilac.c) - 8.0f / 60.0f && Look_Hue(lilac_out.c) > 3.9f, "Field: lilac moonlit rock turns at least 8 degrees towards blue");
		const Rgb lamp = { { 0.85f, 0.85f, 0.84f } };
		const Rgb lamp_out = Shaped(lamp, NIGHT_LOOK);
		Check(lamp_out.c[0] > lamp_out.c[2] + 0.05f, "Field: lamp light turns warm");
		const Rgb snow_shade = { { 0.43f, 0.40f, 0.52f } };
		const Rgb snow_out = Shaped(snow_shade, SNOW_LOOK);
		Check(snow_out.c[0] - snow_out.c[1] < 0.5f * (snow_shade.c[0] - snow_shade.c[1]), "snow: magenta shade turns blue");
	}

	// Weather: dry levels keep the map's look (whatever their cloud cover), rain gives the overcast look.
	Check(Look_Weather_Blend(0.0f) == 0.0f, "no rain: the map's look");
	Check(Look_Weather_Blend(1.0f) == 1.0f && Look_Weather_Blend(2.0f) == 1.0f, "full rain (or more): the overcast look");
	Check(Look_Weather_Blend(0.4f) == 0.4f && Look_Weather_Blend(-1.0f) == 0.0f, "light rain blends part way, clamped below");
	{
		const vkrhi::Look mid = Look_Mix(SUNSET_LOOK, OVERCAST_LOOK, 0.5f);
		Check(std::fabs(mid.hue_saturation[LOOK_YELLOW] - 0.5f * (SUNSET_LOOK.hue_saturation[LOOK_YELLOW] + OVERCAST_LOOK.hue_saturation[LOOK_YELLOW])) < 1e-6f,
			"Look_Mix blends linearly");
		const Rgb sky = { { 0.60f, 0.55f, 0.52f } };
		const Rgb clear_out = Shaped(sky, SUNSET_LOOK), rain_out = Shaped(sky, OVERCAST_LOOK);
		Check(Chroma(rain_out) < Chroma(sky) && rain_out.c[2] - rain_out.c[0] > clear_out.c[2] - clear_out.c[0] - 0.05f, "overcast is flatter and not warmer");
	}

	// Strength (INI LevelGradesStrength, percent 0..200, default 100; OPENW3D_LEVEL_GRADES_STRENGTH 0..2 overrides it).
	Check(LOOK_STRENGTH_MIN == 0 && LOOK_STRENGTH_MAX == 200 && LOOK_STRENGTH_DEFAULT == 100, "strength: 0..200 %, default 100");
	Check(Look_Strength_Percent(-5) == 0 && Look_Strength_Percent(250) == 200 && Look_Strength_Percent(60) == 60, "strength: percent clamped");
	Check(Look_Effective_Strength(100, nullptr) == 1.0f, "strength: default is the authored look");
	Check(Look_Effective_Strength(50, nullptr) == 0.5f && Look_Effective_Strength(300, nullptr) == 2.0f, "strength: the setting, clamped");
	Check(Look_Effective_Strength(0, nullptr) == 0.0f, "strength: 0 turns the stage off");
	Check(Look_Effective_Strength(100, "0.25") == 0.25f && Look_Effective_Strength(100, "5") == 2.0f && Look_Effective_Strength(100, "-1") == 0.0f,
		"strength: the environment variable (0..2) wins, clamped");
	Check(Look_Effective_Strength(40, "") == 0.4f, "strength: an empty environment variable is not set");
	Check(Look_Effective_Percent(100, "0.75") == 75 && Look_Effective_Percent(130, nullptr) == 130, "strength: percent shown by the options slider");

	return Failures == 0 ? 0 : 1;
}
