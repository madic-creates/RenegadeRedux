#pragma once

// Filmic tone mapping and per-level colour grading (RhiEnhancement::FILMIC, docs/RHI_DESIGN.md "Filmic tone mapping and
// colour grading"). The CPU reference of what hdr_tonemap.comp does with FILMIC on: exposure, Filmic_Curve on the brightest
// channel (hue kept), saturation, contrast around mid-grey, white balance, black floor. Portable, no Vulkan: the tests use it.

#include <cmath>
#include <cstddef>

namespace vkrhi {

// The curve f(x) = u / (u + E) with u = x (x + D): an ACES-style rational fit, f(0) = 0, rising everywhere, asymptote 1.
// D and E are solved so mid-grey keeps its brightness (f(0.18) = 0.18: the 2002 content is not darkened) and 1.0 maps to
// 0.8 (the old picture's white keeps head room for light above 1; contrast and white balance bring most of it back).
// hdr_tonemap.comp has the same two numbers.
constexpr float FILMIC_D = 0.179649f;
constexpr float FILMIC_E = 0.294912f;

constexpr float Filmic_Curve(float x)
{
	if (x <= 0.0f) {
		return 0.0f;
	}
	const float u = x * (x + FILMIC_D);
	return u / (u + FILMIC_E);
}

// The filmic pass is part of the HDR resolve: without HDR the LDR path stays exactly as before.
constexpr bool Filmic_Active(bool hdr_on, bool filmic_on)
{
	return hdr_on && filmic_on;
}

// Overexposure: the tone map pass mixes a colour towards grey (its brightest channel) by the excess of its brightest HDR
// channel over 1, times the blend, at most 0.6. The old blend 0.5 turned a fireball's core plus its bloom into a flat
// white disc (docs/visual-audit.md finding 14); 0.25 keeps the core coloured. hdr_tonemap.comp gets it in params.w
// (with FILMIC on; with it off the old 0.5 stays, so that path is unchanged). The bigger part of the white disc was the
// pass's "white is white" mix (any pixel with every channel over 0.8 goes to grey-white): it tested scene plus bloom,
// so bloom over bright smoke bleached the whole explosion. With FILMIC it tests the scene's light alone.
constexpr float HDR_WHITE_BLEND = 0.25f;
constexpr float HDR_WHITE_BLEND_OLD = 0.5f;

constexpr float White_Blend(float max_channel, float blend)
{
	const float excess = (max_channel - 1.0f) * blend;
	return 0.6f * (excess <= 0.0f ? 0.0f : excess >= 1.0f ? 1.0f : excess);
}

// The hottest colour of fire_color (shaders/fire.glsl, temperature 1.65 and above): brightness times tint. Above 1 so
// the core still blooms, but low and orange enough that, with its bloom and through the filmic curve, it shows as a
// yellow-orange with structure, not white (FilmicTests: r - b > 0.15 with up to 1.8x bloom). fire.glsl has the same
// numbers; the old core was (1.50, 1.26, 0.72).
constexpr float FIRE_CORE_MAX = 1.25f;
constexpr float FIRE_CORE_TINT[3] = { 1.0f, 0.72f, 0.36f };

// Bloom (VU-19, docs/RHI_DESIGN.md "Bloom tuning"). The defaults of HdrBloomStrength / HdrBloomThreshold (env overrides
// OPENW3D_BLOOM / OPENW3D_BLOOM_THRESHOLD stay). The old defaults (strength 2, threshold 0.8 with a knee of half of it)
// bloomed everything from 0.4 up: pale smoke, sunlit walls and sky glowed and a fireball's smoke turned into a flat cream
// ball. Now only light above 1 blooms, which the unlit 2002 content never reaches: lamps, screens, fire and lit
// highlights. The soft knee starts at the threshold and is fully linear BLOOM_KNEE above it.
constexpr float BLOOM_STRENGTH = 0.5f;
constexpr float BLOOM_THRESHOLD = 1.0f;
constexpr float BLOOM_KNEE = 0.5f;

// The share of a colour (brightest channel m) that blooms, as bright() in hdr_bloom_down.comp: a soft knee of width
// 2 knee centred on `centre`, linear above.
constexpr float Bloom_Contribution(float m, float centre, float knee)
{
	const float k = knee > 1e-4f ? knee : 1e-4f;
	float soft = m - centre + k;
	soft = soft < 0.0f ? 0.0f : soft > 2.0f * k ? 2.0f * k : soft;
	soft = soft * soft / (4.0f * k);
	const float linear = m - centre;
	return (soft > linear ? soft : linear) / (m > 1e-4f ? m : 1e-4f);
}

// The centre vk_hdr.cpp passes to the shader so its soft knee starts at the threshold.
constexpr float Bloom_Knee_Centre(float threshold, float knee)
{
	return threshold + knee;
}

// Lamps, strip lights and screens are drawn as lit meshes with an emissive material: their own light, but they stop at
// 1 like everything else in the 2002 content, so with the threshold above they would never glow. The HDR world image's
// alpha already carries 1 - the emissive share of every opaque draw (ffp.frag AO_SHARE, vk_rt_defaults.h). The bloom's
// first step reads it back as the glow weight, lowers the threshold for it towards BLOOM_GLOW_THRESHOLD and multiplies
// its light by up to BLOOM_GLOW_GAIN. The sky keeps the clear's alpha 0 (it would read as share 1), so pixels with depth
// at the far plane (the sky, and particles drawn in front of it, which write no depth) count as no glow: an explosion
// against the sky blooms by the normal threshold. The gain was 6 (tuned on Field's small lamps and thin screens): that
// put 73 % of a white lamp's light into the glow, and larger self-lit areas (the lit tunnel mouth of M02) blew out into
// a white-cyan halo. 3 keeps a visible glow around lamps and screens at 37 % (OPENW3D_BLOOM_GLOW_GAIN=6 is the old look).
constexpr float BLOOM_GLOW_THRESHOLD = 0.3f;
constexpr float BLOOM_GLOW_GAIN = 3.0f;
constexpr float BLOOM_SKY_DEPTH = 0.999999f;	// as aerial_haze.comp

// Glow weight of a (filtered) world-image alpha and depth: the emissive share, none for the sky.
constexpr float Bloom_Glow_Weight(float alpha, float depth)
{
	if (depth >= BLOOM_SKY_DEPTH) {
		return 0.0f;
	}
	const float share = 1.0f - alpha;
	return share < 0.0f ? 0.0f : share > 1.0f ? 1.0f : share;
}

// The light of a colour (brightest channel m, glow weight g) that goes into the bloom, as a share of the colour: the
// bright() of hdr_bloom_down.comp with the shader's parameters (centres from Bloom_Knee_Centre).
constexpr float Bloom_Share(float m, float glow, float centre, float glow_centre, float knee, float glow_gain)
{
	const float c = centre + (glow_centre - centre) * glow;
	return Bloom_Contribution(m, c, knee) * (1.0f + (glow_gain - 1.0f) * glow);
}

// Lens (VU-20, RhiEnhancement::LENS, option, default off; docs/RHI_DESIGN.md "Vignette and film grain"). lens.comp has
// the same numbers. It runs on the finished world image at the output size, after the upscaler and the sharpening and
// before the HUD: grain that changes every frame would be averaged away by a temporal upscaler (DLSS, FSR) and boosted
// by CAS. Part of the HDR path like the filmic pass: without HDR the LDR picture stays exactly as before.
constexpr bool Lens_Active(bool hdr_on, bool lens_on)
{
	return hdr_on && lens_on;
}

// Vignette: brightness factor over the screen-shaped distance from the centre (lens.comp: length of the offset over the
// half size, divided by sqrt 2; 1 at the corners, 0.71 in the middle of each edge, so on a wide screen top and bottom
// darken too). The middle of
// the screen (inside VIGNETTE_START, where the crosshair and the target are) keeps its brightness; from there it falls
// smoothly to VIGNETTE_CORNER at the corners. Readability: corners at most 15 % darker (FilmicTests).
constexpr float VIGNETTE_START = 0.3f;
constexpr float VIGNETTE_CORNER = 0.85f;

constexpr float Vignette(float r_norm)
{
	float s = (r_norm - VIGNETTE_START) / (1.0f - VIGNETTE_START);
	s = s < 0.0f ? 0.0f : s > 1.0f ? 1.0f : s;
	return 1.0f - (1.0f - VIGNETTE_CORNER) * (s * s * (3.0f - 2.0f * s));
}

// Film grain: a monochrome offset of up to +-GRAIN_AMPLITUDE on the display value (after the tone map, 0..1), new every
// frame from a hash of pixel and frame index, triangular distribution (soft, like film, not salt and pepper), weighted
// by Grain_Weight of the pixel's luma: full in the midtones, less in deep shadows and highlights, so the black floor
// stays readable and white stays white.
constexpr float GRAIN_AMPLITUDE = 0.015f;

constexpr float Grain_Weight(float luma)
{
	const float l = luma < 0.0f ? 0.0f : luma > 1.0f ? 1.0f : luma;
	return 0.4f + 0.6f * (4.0f * l * (1.0f - l));
}

// The sun's disc (Combat/backgroundmgr.cpp SkyClass, texture "Sun.tga", Texture::Sky 2) is drawn in the sky at 1 at
// most, so with the threshold above and the sky left out of the glow it lost the halo the old bloom gave it. With HDR
// its light gets this gain (ffp.frag special material 8, vk_weather.cpp Weather_Sky_Constants, with or without the
// clouds): the disc rises above the threshold and blooms by the normal path, the tone map takes it back to white. Only
// the disc: the sunset sky around it, the sun's halo picture and the moon keep their light and do not bloom.
constexpr float SUN_DISC_HDR_GAIN = 4.0f;

// gain: SUN_DISC_HDR_GAIN, or the override OPENW3D_SUN_DISC_GAIN (1 = the disc as before, without its halo).
constexpr float Sun_Disc_Gain(bool hdr, float gain = SUN_DISC_HDR_GAIN)
{
	return hdr ? gain : 1.0f;
}

struct Grade
{
	float exposure;			// multiplies the HDR exposure
	float contrast;			// power around display mid-grey: GRADE_PIVOT * (c / GRADE_PIVOT)^contrast
	float saturation;		// 1 = unchanged, towards luma below
	float white_balance[3];	// rgb gains
	float black_floor;		// output = floor + (1 - floor) * c: deep, not crushed shadows (readability floor 0.02)
};

// The pivot of the contrast: display mid-grey (sRGB of 18 % grey). The tone map output is display-referred (the 2002
// content's own values), so linear 0.18 is a dark shadow there: a contrast above 1 around it lifted and flattened
// everything brighter, most of the picture (VU-18b). Around 0.46 it deepens the shadows and brightens the highlights.
// hdr_tonemap.comp has the same number.
constexpr float GRADE_PIVOT = 0.46f;

// Brief (docs/visual-audit.md finding 19): tame the lime grass and the orange sky, give the night real blacks without
// crushing them. Strength (VU-18b, user decision 2026-12-25): judged with RT shadows, AO and GI on, the change against
// the 2002 look must be clearly visible; a soldier in shade stays readable (FilmicTests Check_Strong: contrast >= 1.2,
// saturation <= 0.82, display 0.15 keeps >= 0.105). Readability floor: black_floor >= 0.02 and saturation >= 0.75.
constexpr Grade DEFAULT_GRADE = { 1.0f, 1.25f, 0.80f, { 1.0f, 1.0f, 1.0f }, 0.025f };
// Islands: the sunset sky already tints everything orange; a warm balance doubled it (the orange the brief wants tamed).
// A slight cool balance plus the low saturation takes the orange out of the sky and the lime out of the grass.
constexpr Grade SUNSET_GRADE = { 1.0f, 1.35f, 0.75f, { 0.98f, 1.0f, 1.02f }, 0.025f };
constexpr Grade NIGHT_GRADE = { 1.0f, 1.30f, 0.76f, { 0.94f, 1.0f, 1.07f }, 0.035f };	// cooler, deep-not-crushed
// Snow: more contrast than this clips the bright snow ground and loses its detail.
constexpr Grade COOL_GRADE = { 1.0f, 1.25f, 0.78f, { 0.96f, 1.0f, 1.04f }, 0.025f };
// Snow missions (M02): the content lights the snow with a peach sun (0.93 0.81 0.54) under a lilac sky, so sunlit snow
// showed pink and snow in shade magenta (both already in the 2002 picture), and the default grade's contrast pushed the
// bright snow towards white. Less exposure and the lowest contrast Check_Strong allows keep the snow's detail; a clearly
// cool balance (less red, more blue) turns the sunlit snow near white and the shade a cool blue instead of magenta.
constexpr Grade SNOW_GRADE = { 0.92f, 1.20f, 0.75f, { 0.86f, 1.0f, 1.06f }, 0.025f };

// The grade on one display colour (0..1 after the curve), as hdr_tonemap.comp applies it: saturation towards luma,
// contrast around GRADE_PIVOT, white balance, black floor.
inline void Apply_Grade(float rgb[3], const Grade &grade)
{
	const float luma = 0.2126f * rgb[0] + 0.7152f * rgb[1] + 0.0722f * rgb[2];
	for (int i = 0; i < 3; ++i) {
		float v = luma + (rgb[i] - luma) * grade.saturation;
		v = v < 0.0f ? 0.0f : v;
		v = GRADE_PIVOT * std::pow(v / GRADE_PIVOT, grade.contrast);
		v *= grade.white_balance[i];
		v = v < 0.0f ? 0.0f : v > 1.0f ? 1.0f : v;
		rgb[i] = grade.black_floor + (1.0f - grade.black_floor) * v;
	}
}

struct GradeEntry
{
	const char *map;	// map file name, matched case-insensitively (directory ignored)
	Grade grade;
};

inline constexpr GradeEntry LevelGrades[] = {
	{ "C&C_Islands.mix", SUNSET_GRADE },
	{ "C&C_Field.mix", NIGHT_GRADE },
	{ "C&C_City.mix", NIGHT_GRADE },
	{ "C&C_City_Flying.mix", NIGHT_GRADE },
	{ "C&C_Glacier_Flying.mix", COOL_GRADE },
	{ "M02.mix", SNOW_GRADE },
};

namespace filmic_detail {

constexpr char Lower(char c)
{
	return c >= 'A' && c <= 'Z' ? char(c - 'A' + 'a') : c;
}

constexpr bool Same_Name(const char *a, const char *b)
{
	for (; *a != '\0' && *b != '\0'; ++a, ++b) {
		if (Lower(*a) != Lower(*b)) {
			return false;
		}
	}
	return *a == '\0' && *b == '\0';
}

} // namespace filmic_detail

// The grade of a level by its map file name ("C&C_Islands.mix", any case, any directory); unknown maps and nullptr get
// the default grade.
constexpr Grade Level_Grade(const char *map_name)
{
	if (map_name == nullptr) {
		return DEFAULT_GRADE;
	}
	const char *name = map_name;
	for (const char *p = map_name; *p != '\0'; ++p) {
		if (*p == '/' || *p == '\\') {
			name = p + 1;
		}
	}
	for (const GradeEntry &entry : LevelGrades) {
		if (filmic_detail::Same_Name(name, entry.map)) {
			return entry.grade;
		}
	}
	return DEFAULT_GRADE;
}

} // namespace vkrhi
