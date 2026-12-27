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
	float out[3] = { c.r, c.g, c.b };
	vkrhi::Apply_Grade(out, grade);
	return { out[0], out[1], out[2] };
}

// Grey through a grade (white balance: the darkest channel, so a cool or warm grade can't pass by one gain).
float Grade_Grey(float v, const vkrhi::Grade &grade)
{
	float c[3] = { v, v, v };
	vkrhi::Apply_Grade(c, grade);
	return std::fmin(c[0], std::fmin(c[1], c[2]));
}

float Grade_Grey_Luma(float v, const vkrhi::Grade &grade)
{
	float c[3] = { v, v, v };
	vkrhi::Apply_Grade(c, grade);
	return 0.2126f * c[0] + 0.7152f * c[1] + 0.0722f * c[2];
}

float Grade_Grey_Max(float v, const vkrhi::Grade &grade)
{
	float c[3] = { v, v, v };
	vkrhi::Apply_Grade(c, grade);
	return std::fmax(c[0], std::fmax(c[1], c[2]));
}

// Clearly visible against the 2002 look (user decision 2026-12-25), but readable: shadows deeper and highlights
// brighter by a visible step (luma: a tint is no brightness), a soldier in shade (display 0.15) keeps at least 70 % of his brightness, black stays at
// the floor, white is not clipped from the upper midtones on.
void Check_Strong(const char *map)
{
	const vkrhi::Grade grade = vkrhi::Level_Grade(map);
	const float shade = Grade_Grey(0.15f, grade);
	const float dark = Grade_Grey_Luma(0.25f, grade);
	const float bright = Grade_Grey_Luma(0.75f, grade);
	const float upper = Grade_Grey_Max(0.70f, grade);
	if (!(grade.contrast >= 1.2f) || !(grade.saturation <= 0.82f) || !(dark <= 0.24f) || !(bright >= 0.78f)) {
		std::cerr << "FAIL: grade of " << map << " too weak to see (contrast " << grade.contrast << ", saturation " << grade.saturation
			<< ", 0.25 -> " << dark << ", 0.75 -> " << bright << ")\n";
		++Failures;
	}
	if (!(shade >= 0.105f) || !(upper < 0.98f)) {
		std::cerr << "FAIL: grade of " << map << " hurts readability (0.15 -> " << shade << ", 0.70 -> " << upper << ")\n";
		++Failures;
	}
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
	Check(Level_Grade("C&C_Islands.mix").white_balance[0] <= Level_Grade("C&C_Islands.mix").white_balance[2],
		"Islands is not warm (the sunset sky is orange already)");
	Check(Level_Grade("C&C_Field.mix").white_balance[2] >= Level_Grade("C&C_Field.mix").white_balance[0], "Field is not warm");
	Check(Level_Grade("C&C_Field.mix").black_floor > Level_Grade("unknown.mix").black_floor, "Field's blacks are lifted, not crushed");

	// Readability floor for every grade.
	for (const char *map : { "unknown.mix", "C&C_Islands.mix", "C&C_Field.mix", "C&C_City.mix", "C&C_City_Flying.mix", "C&C_Glacier_Flying.mix", "M02.mix" }) {
		Check_Readable(map);
	}
	for (const GradeEntry &entry : LevelGrades) {
		Check_Readable(entry.map);
	}

	// Grade strength (VU-18b): the tone map output is display-referred (the 2002 content's values), so contrast pivots
	// on display mid-grey, not on linear 0.18; around 0.18 a contrast above 1 lifted and flattened everything brighter
	// (most of the picture) instead of adding depth.
	Check(GRADE_PIVOT >= 0.40f && GRADE_PIVOT <= 0.50f, "GRADE_PIVOT is display mid-grey (0.40..0.50)");
	for (const GradeEntry &entry : LevelGrades) {
		Check_Strong(entry.map);
	}
	Check_Strong("unknown.mix");
	// Tame the orange sunset sky and the lime grass (finding 19): less chroma on Islands than in the 2002 picture.
	{
		const Grade islands = Level_Grade("C&C_Islands.mix");
		float sky[3] = { 0.66f, 0.48f, 0.36f };	// as captured (td-2da37f before)
		float grass[3] = { 0.50f, 0.56f, 0.20f };
		Apply_Grade(sky, islands);
		Apply_Grade(grass, islands);
		Check(sky[0] - sky[2] < 0.66f - 0.36f, "Islands: the orange sky loses chroma");
		Check(grass[1] - grass[2] < 0.56f - 0.20f, "Islands: the lime grass loses chroma");
	}

	// Snow missions (M02): the content lights the snow with a peach sun and a lilac sky, so sunlit snow came out pink and
	// shaded snow magenta, and the default contrast pushed the bright snow towards white. Captured values (td-ccdffb,
	// all enhancements off): sunlit snow (0.78, 0.64, 0.56), snow in shade (0.57, 0.52, 0.60).
	{
		const Grade snow = Level_Grade("M02.mix");
		Check(!Same(snow, Level_Grade("unknown.mix")), "M02 has its own grade");
		Check(Same(snow, SNOW_GRADE), "M02 gets the snow grade");
		Check(snow.exposure < 1.0f, "snow grade: exposure below 1 (the snow is not blown out)");
		float sunlit[3] = { 0.78f, 0.64f, 0.56f };
		float shade[3] = { 0.57f, 0.52f, 0.60f };
		Apply_Grade(sunlit, snow);
		Apply_Grade(shade, snow);
		Check(sunlit[0] - sunlit[2] < 0.08f, "snow grade: sunlit snow is near white, not pink (r - b < 0.08)");
		Check(sunlit[1] >= 0.92f * sunlit[0], "snow grade: sunlit snow keeps green with red (no pink)");
		Check(shade[0] <= shade[1] && shade[1] <= shade[2], "snow grade: shaded snow is cool blue, not magenta (r <= g <= b)");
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
		for (const Grade &grade : { DEFAULT_GRADE, SUNSET_GRADE, NIGHT_GRADE, COOL_GRADE, SNOW_GRADE }) {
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
		const Rgb shown = Tone_Map(old_core, glow, HDR_WHITE_BLEND_OLD, true, SUNSET_GRADE);
		Check(shown.r - shown.b <= 0.15f, "the old fire core under bloom fails the core check (the test can tell)");
	}

	// The white disc of the captures (finding 14): bright cream smoke around the fireball with its bloom over it. Bloom
	// lifted every channel over 0.8 and the "white is white" mix bleached it; tested on the scene light it stays coloured.
	{
		const Rgb smoke = { 1.0f, 0.92f, 0.7f };
		const Rgb glow = { 0.6f, 0.55f, 0.4f };
		for (const Grade &grade : { DEFAULT_GRADE, SUNSET_GRADE, NIGHT_GRADE, COOL_GRADE }) {
			const Rgb shown = Tone_Map(smoke, glow, HDR_WHITE_BLEND, false, grade);
			// Cream, not white (the smoke itself is pale; the old pass gave 1, 1, 1).
			Check(shown.r - shown.b > 0.1f, "bright smoke under bloom keeps its colour (no white disc)");
		}
		// The snow grade's cool balance takes warmth out of everything on purpose (the content's light is peach), so the
		// smoke is measured against what the grade alone leaves of it: the white mixes must not bleach that away.
		const Rgb snow_shown = Tone_Map(smoke, glow, HDR_WHITE_BLEND, false, SNOW_GRADE);
		const Rgb snow_graded = Tone_Map(smoke, glow, 0.0f, false, SNOW_GRADE);
		Check(snow_shown.r - snow_shown.b > 0.05f, "bright smoke under bloom keeps its colour with the snow grade");
		Check(snow_shown.r - snow_shown.b >= 0.7f * (snow_graded.r - snow_graded.b),
			"bright smoke under bloom keeps most of the colour the snow grade leaves it");
		const Rgb old_shown = Tone_Map(smoke, glow, HDR_WHITE_BLEND_OLD, true, SUNSET_GRADE);
		Check(old_shown.r - old_shown.b <= 0.15f, "the old pass bleaches bright smoke under bloom (the test can tell)");
	}

	// Bloom (VU-19): unlit 2002 content (every channel at most 1) never blooms; lamps, screens and fire above 1 do, and
	// more the brighter they are. The strength stays low enough that a fireball does not bloom into a disc.
	Check(BLOOM_THRESHOLD >= 1.0f, "BLOOM_THRESHOLD >= 1 (unlit content below 1 never blooms)");
	Check(BLOOM_STRENGTH >= 0.05f && BLOOM_STRENGTH <= 0.5f, "0.05 <= BLOOM_STRENGTH <= 0.5");
	Check(BLOOM_KNEE > 0.0f, "BLOOM_KNEE > 0 (soft start, no hard edge)");
	const float CENTRE = Bloom_Knee_Centre(BLOOM_THRESHOLD, BLOOM_KNEE);
	for (float m = 0.0f; m <= BLOOM_THRESHOLD; m += 0.01f) {
		if (Bloom_Contribution(m, CENTRE, BLOOM_KNEE) != 0.0f) {
			std::cerr << "FAIL: light " << m << " at or below the threshold blooms\n";
			++Failures;
			break;
		}
	}
	Check(Bloom_Contribution(BLOOM_THRESHOLD + 0.5f, CENTRE, BLOOM_KNEE) > 0.0f, "light above the threshold blooms");
	{
		float last = 0.0f;
		bool rising = true;
		for (float m = BLOOM_THRESHOLD; m <= 8.0f; m += 0.01f) {
			const float part = Bloom_Contribution(m, CENTRE, BLOOM_KNEE) * m;	// light that blooms
			rising = rising && part >= last - 1e-6f;
			last = part;
		}
		Check(rising, "blooming light rises with the brightness (soft knee, no step)");
		Check(Bloom_Contribution(100.0f, CENTRE, BLOOM_KNEE) <= 1.0f, "never more than the light itself blooms");
	}
	// The shader's soft knee is centred on its threshold parameter: vk_hdr.cpp passes the centre so the knee starts at
	// BLOOM_THRESHOLD (with the old pass, centre = threshold and knee = threshold / 2, light from 0.4 up bloomed).
	Check(Bloom_Knee_Centre(BLOOM_THRESHOLD, BLOOM_KNEE) - BLOOM_KNEE == BLOOM_THRESHOLD, "the knee starts at the threshold");
	Check(Bloom_Contribution(0.9f, 0.8f, 0.4f) > 0.0f, "the old defaults bloomed unlit content (the test can tell)");

	// Self-lit surfaces (lamps, strip lights, screens: the emissive share in the world image's alpha, 1 - share) glow
	// although they stop at 1; the sky (alpha 0 from the clear, depth at the far plane) does not, nor does anything drawn
	// in front of it without depth (an explosion against the sky).
	Check(Bloom_Glow_Weight(0.0f, 0.5f) == 1.0f, "a fully self-lit surface is all glow");
	Check(Bloom_Glow_Weight(1.0f, 0.5f) == 0.0f, "a surface without emissive share is no glow");
	Check(Bloom_Glow_Weight(0.75f, 0.5f) == 0.25f, "a partly self-lit surface (or a lamp's filtered edge) counts in part");
	Check(Bloom_Glow_Weight(0.0f, 1.0f) == 0.0f, "the sky (alpha 0, far depth) is no glow");
	Check(Bloom_Glow_Weight(-0.5f, 0.5f) == 1.0f && Bloom_Glow_Weight(1.5f, 0.5f) == 0.0f, "the weight stays in 0..1");
	Check(BLOOM_GLOW_THRESHOLD < 1.0f, "self-lit surfaces at 1 glow");
	Check(BLOOM_GLOW_GAIN >= 1.0f && BLOOM_GLOW_GAIN <= 8.0f, "1 <= BLOOM_GLOW_GAIN <= 8");
	{
		const float glow_centre = Bloom_Knee_Centre(BLOOM_GLOW_THRESHOLD, BLOOM_KNEE);
		const float lamp = Bloom_Share(1.0f, 1.0f, CENTRE, glow_centre, BLOOM_KNEE, BLOOM_GLOW_GAIN);
		Check(lamp * BLOOM_STRENGTH >= 0.25f, "a white lamp puts at least a quarter of its light into the glow");
		// Gain 6 put 73 % of a white lamp's light into the glow: the M02 tunnel lamps blew out into a large white-cyan
		// halo over the ice behind them (user report 2026-12-27). Bright but natural: under 40 %.
		Check(lamp * BLOOM_STRENGTH < 0.4f, "a white lamp puts under 40 % of its light into the glow (no blown-out halo)");
		Check(Bloom_Share(1.0f, 0.0f, CENTRE, glow_centre, BLOOM_KNEE, BLOOM_GLOW_GAIN) == 0.0f, "a white wall (no mark) does not bloom");
		Check(Bloom_Share(BLOOM_GLOW_THRESHOLD, 1.0f, CENTRE, glow_centre, BLOOM_KNEE, BLOOM_GLOW_GAIN) < 1e-6f,
			"the dark parts of a screen (at or below the glow threshold) do not glow");
		Check(Bloom_Share(1.0f, 0.5f, CENTRE, glow_centre, BLOOM_KNEE, BLOOM_GLOW_GAIN) < lamp, "a lamp's edge glows less than its middle");
		// A fire core (VU-14) is no lamp: it blooms by the normal threshold, far below a lamp's share (no disc).
		const float core = Bloom_Share(FIRE_CORE_MAX, 0.0f, CENTRE, glow_centre, BLOOM_KNEE, BLOOM_GLOW_GAIN) * BLOOM_STRENGTH;
		Check(core < 0.05f, "the fire core puts under 5 % of its light into the bloom");
	}
	// The sun's disc (td-da3638): drawn in the sky at 1 at most, it lost its halo with the threshold at 1 and the sky
	// left out of the glow. With HDR its light gets SUN_DISC_HDR_GAIN, so it blooms by the normal threshold, at least as
	// much as with the old bloom (strength 2, knee centred on 0.8 with 0.4); the sunset sky around it (no gain) does not.
	{
		const float old_halo = Bloom_Contribution(1.0f, 0.8f, 0.4f) * 1.0f * 2.0f;
		const float sun = Sun_Disc_Gain(true);
		Check(sun > BLOOM_THRESHOLD + BLOOM_KNEE, "with HDR the white sun disc lies above the knee");
		Check(Bloom_Contribution(sun, CENTRE, BLOOM_KNEE) * sun * BLOOM_STRENGTH >= old_halo, "the sun disc's halo is at least the old one");
		Check(Bloom_Contribution(sun * 0.25f, CENTRE, BLOOM_KNEE) == 0.0f, "the disc's faint rim (a quarter of its light) does not bloom");
		Check(Sun_Disc_Gain(false) == 1.0f, "without HDR the sun is drawn as before");
		Check(SUN_DISC_HDR_GAIN <= 4.0f, "the gain stays moderate (the tone map takes the disc to white, no huge flare)");
	}

	// Lens (VU-20, option, default off): a vignette that darkens the corners a little and a fine film grain.
	Check(Vignette(0.0f) == 1.0f, "Vignette(0) == 1 (the centre keeps its brightness)");
	Check(Vignette(1.0f) >= 0.85f, "Vignette(1) >= 0.85 (corners not darker than 85 %)");
	Check(Vignette(1.0f) < 0.95f, "Vignette(1) < 0.95 (the corners visibly darker)");
	{
		float last = 1.0f;
		bool falling = true;
		for (float r = 0.0f; r <= 1.0f; r += 0.01f) {
			const float v = Vignette(r);
			falling = falling && v <= last + 1e-6f;
			last = v;
		}
		Check(falling, "Vignette falls monotonically towards the corners");
		Check(Vignette(1.5f) == Vignette(1.0f) && Vignette(-0.5f) == 1.0f, "Vignette clamps its radius to 0..1");
		Check(Vignette(0.70710678f) < 0.93f, "the middle of each edge (screen-shaped distance 0.71) is visibly darker");
		Check(Vignette(0.4f) >= 0.98f, "the middle of the screen (where the target is) stays almost unchanged");
	}
	Check(GRAIN_AMPLITUDE <= 0.015f && GRAIN_AMPLITUDE > 0.0f, "0 < GRAIN_AMPLITUDE <= 0.015");
	Check(Lens_Active(true, true), "lens on with HDR");
	Check(!Lens_Active(false, true), "without HDR the LDR path stays exactly as before");
	Check(!Lens_Active(true, false), "lens off (the default) changes nothing");
	{
		bool bounded = true;
		for (float l = 0.0f; l <= 1.0f; l += 0.01f) {
			const float w = Grain_Weight(l);
			bounded = bounded && w >= 0.0f && w <= 1.0f;
		}
		Check(bounded, "Grain_Weight within 0..1 (grain never above GRAIN_AMPLITUDE)");
		Check(Grain_Weight(0.5f) == 1.0f, "midtones get the full grain");
		Check(Grain_Weight(0.0f) < 0.5f, "deep shadows get less grain (black floor stays readable)");
	}

	return Failures == 0 ? 0 : 1;
}
