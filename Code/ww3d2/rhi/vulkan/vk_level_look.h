#pragma once

// Per-map colour looks (RhiEnhancement::LEVEL_GRADES, docs/RHI_DESIGN.md "Per-map colour looks"). A stage after the filmic
// grade (vk_filmic.h) in hdr_tonemap.comp, on the display colour (0..1): hue-selective saturation (six bands, red, yellow,
// green, cyan, blue, magenta, linear in between), then split toning (a tint for the shade, one for the light, blended by
// luma). Vivid colours keep their look: both steps fade out as a colour's chroma (max - min) rises from LOOK_PROTECT_LOW
// to LOOK_PROTECT_HIGH, so team colours (Nod red, GDI gold), tiberium glow and lit screens stay as they were. Rain blends
// each map's look towards OVERCAST_LOOK (Look_Weather_Blend). The HUD is drawn after the tone map and is not
// touched. Generated parameters only: nothing comes from game data. Portable, no Vulkan: the tests use it.

#include "vk_filmic.h"

#include <cmath>
#include <cstdlib>

namespace vkrhi {

enum LookHue { LOOK_RED, LOOK_YELLOW, LOOK_GREEN, LOOK_CYAN, LOOK_BLUE, LOOK_MAGENTA, LOOK_HUES };

struct Look
{
	float hue_saturation[LOOK_HUES];	// saturation factor at the centre of each hue band (1 = unchanged)
	float shadow_tint[3];				// rgb gains at luma 0 (Look_Tint normalizes them to luma 1)
	float highlight_tint[3];			// rgb gains at luma 1
};

// Chroma (max - min of the display colour) where the look starts to fade and where it is gone. The 2002 content's tinted
// surfaces (orange sky 0.66/0.48/0.36: chroma 0.3, lime grass about 0.35, the green interior walls under 0.2) are
// shaped; team markings, tiberium, screens and lamps sit above 0.6 and are kept. hdr_tonemap.comp has the same numbers.
constexpr float LOOK_PROTECT_LOW = 0.45f;
constexpr float LOOK_PROTECT_HIGH = 0.70f;

// Split toning: the shade tint holds up to luma LOOK_SPLIT_LOW, the light tint from LOOK_SPLIT_HIGH, smoothstep between,
// so moonlit and sunlit mid-tones (display luma 0.3 to 0.5) still get mostly the shade tint and only lamps and lit
// highlights the light tint. hdr_tonemap.comp has the same numbers.
constexpr float LOOK_SPLIT_LOW = 0.2f;
constexpr float LOOK_SPLIT_HIGH = 0.9f;

constexpr float LOOK_LUMA[3] = { 0.2126f, 0.7152f, 0.0722f };

// Neutral: the stage does nothing (a reference for the tests; with LEVEL_GRADES off the shader skips the stage).
constexpr Look NEUTRAL_LOOK = { { 1.0f, 1.0f, 1.0f, 1.0f, 1.0f, 1.0f }, { 1.0f, 1.0f, 1.0f }, { 1.0f, 1.0f, 1.0f } };
// Every other map (Hourglass, Under, Walls, Mesa, Canyon, Volcano, Complex, single player): the uniform 2002 green and
// yellow tamed, cool shade, slightly warm light.
constexpr Look DEFAULT_LOOK = { { 1.0f, 0.85f, 0.74f, 0.85f, 1.0f, 0.90f }, { 0.94f, 1.0f, 1.10f }, { 1.05f, 1.0f, 0.93f } };
// Islands sunset: the orange sky and the lime grass lose most of their cast, shade turns teal, the light stays warm.
constexpr Look SUNSET_LOOK = { { 0.95f, 0.62f, 0.76f, 0.85f, 1.0f, 0.85f }, { 0.90f, 1.0f, 1.14f }, { 1.05f, 1.0f, 0.93f } };
// Night (Field, City): moonlit shade blue instead of lilac, lamps a warm sodium, the green interiors teal-grey.
constexpr Look NIGHT_LOOK = { { 1.0f, 0.85f, 0.70f, 0.85f, 0.85f, 0.65f }, { 0.92f, 0.99f, 1.16f }, { 1.07f, 1.0f, 0.90f } };
// Snow (Glacier, M02): the pink and magenta of the content's peach sun and lilac sky go, shade a clean cold blue.
constexpr Look SNOW_LOOK = { { 0.90f, 0.85f, 0.80f, 0.95f, 1.0f, 0.65f }, { 0.92f, 1.0f, 1.12f }, { 1.02f, 1.0f, 0.98f } };
// Rain (and its closed grey sky): flatter colour, cool in shade and light alike.
constexpr Look OVERCAST_LOOK = { { 0.85f, 0.85f, 0.85f, 0.85f, 0.85f, 0.85f }, { 0.96f, 1.0f, 1.06f }, { 0.98f, 1.0f, 1.03f } };

struct LookEntry
{
	const char *map;	// map file name, matched like LevelGrades (case-insensitive, directory ignored)
	Look look;
};

inline constexpr LookEntry LevelLooks[] = {
	{ "C&C_Islands.mix", SUNSET_LOOK },
	{ "C&C_Field.mix", NIGHT_LOOK },
	{ "C&C_City.mix", NIGHT_LOOK },
	{ "C&C_City_Flying.mix", NIGHT_LOOK },
	{ "C&C_Glacier_Flying.mix", SNOW_LOOK },
	{ "M02.mix", SNOW_LOOK },
};

// The look of a level by its map file name; unknown maps and nullptr get DEFAULT_LOOK.
constexpr Look Level_Look(const char *map_name)
{
	if (map_name == nullptr) {
		return DEFAULT_LOOK;
	}
	const char *name = map_name;
	for (const char *p = map_name; *p != '\0'; ++p) {
		if (*p == '/' || *p == '\\') {
			name = p + 1;
		}
	}
	for (const LookEntry &entry : LevelLooks) {
		if (filmic_detail::Same_Name(name, entry.map)) {
			return entry.look;
		}
	}
	return DEFAULT_LOOK;
}

// How far the weather moves the look towards OVERCAST_LOOK: the rain (0..1, more is clamped). Cloud cover and gloom are no
// sign of an overcast day in the level data: Islands' clear sunset has cover 0.78, the sunny snow mission M02 gloom 1.0
// (OPENW3D_WEATHER_LOG), so a cover-based blend greyed clear maps. Rain always comes with the closed grey sky.
constexpr float Look_Weather_Blend(float rain)
{
	return rain < 0.0f ? 0.0f : rain > 1.0f ? 1.0f : rain;
}

// Strength of the look: INI LevelGradesStrength (percent, slider on the Visual upgrade tab), 0 = neutral (the stage is
// skipped), 100 = the authored look, up to 200. OPENW3D_LEVEL_GRADES_STRENGTH (0..2, a factor) overrides it.
constexpr int LOOK_STRENGTH_MIN = 0;
constexpr int LOOK_STRENGTH_MAX = 200;
constexpr int LOOK_STRENGTH_DEFAULT = 100;

constexpr int Look_Strength_Percent(int percent)
{
	return percent < LOOK_STRENGTH_MIN ? LOOK_STRENGTH_MIN : percent > LOOK_STRENGTH_MAX ? LOOK_STRENGTH_MAX : percent;
}

// The factor this run uses (0..2): env_value (nullptr or empty = not set) when set, else the setting. The device
// (Update_Level_Look) and the greyed-out options slider both read it.
inline float Look_Effective_Strength(int option_percent, const char *env_value)
{
	if (env_value != nullptr && env_value[0] != '\0') {
		const float value = float(atof(env_value));
		return value < 0.0f ? 0.0f : value > 2.0f ? 2.0f : value;
	}
	return float(Look_Strength_Percent(option_percent)) / 100.0f;
}

inline int Look_Effective_Percent(int option_percent, const char *env_value)
{
	return int(std::lround(Look_Effective_Strength(option_percent, env_value) * 100.0f));
}

constexpr Look Look_Mix(const Look &a, const Look &b, float t)
{
	Look out = a;
	for (int i = 0; i < LOOK_HUES; ++i) {
		out.hue_saturation[i] = a.hue_saturation[i] + (b.hue_saturation[i] - a.hue_saturation[i]) * t;
	}
	for (int i = 0; i < 3; ++i) {
		out.shadow_tint[i] = a.shadow_tint[i] + (b.shadow_tint[i] - a.shadow_tint[i]) * t;
		out.highlight_tint[i] = a.highlight_tint[i] + (b.highlight_tint[i] - a.highlight_tint[i]) * t;
	}
	return out;
}

// A tint scaled to luma 1, so split toning moves the hue of grey, not its brightness.
inline void Look_Tint(const float tint[3], float out[3])
{
	const float luma = LOOK_LUMA[0] * tint[0] + LOOK_LUMA[1] * tint[1] + LOOK_LUMA[2] * tint[2];
	for (int i = 0; i < 3; ++i) {
		out[i] = luma > 1e-4f ? tint[i] / luma : 1.0f;
	}
}

// Hue of a colour in band units, 0..6 (0 red, 1 yellow, 2 green, 3 cyan, 4 blue, 5 magenta), as hdr_tonemap.comp.
inline float Look_Hue(const float rgb[3])
{
	const float mx = std::fmax(rgb[0], std::fmax(rgb[1], rgb[2]));
	const float mn = std::fmin(rgb[0], std::fmin(rgb[1], rgb[2]));
	const float d = std::fmax(mx - mn, 1e-6f);
	float h;
	if (mx == rgb[0]) {
		h = (rgb[1] - rgb[2]) / d;
		if (h < 0.0f) {
			h += 6.0f;
		}
	} else if (mx == rgb[1]) {
		h = (rgb[2] - rgb[0]) / d + 2.0f;
	} else {
		h = (rgb[0] - rgb[1]) / d + 4.0f;
	}
	return h;
}

// The look on one display colour (0..1), as hdr_tonemap.comp applies it. shadow / highlight: the tints from Look_Tint.
inline void Apply_Look(float rgb[3], const Look &look, const float shadow[3], const float highlight[3])
{
	const float mx = std::fmax(rgb[0], std::fmax(rgb[1], rgb[2]));
	const float mn = std::fmin(rgb[0], std::fmin(rgb[1], rgb[2]));
	float p = (mx - mn - LOOK_PROTECT_LOW) / (LOOK_PROTECT_HIGH - LOOK_PROTECT_LOW);
	p = p < 0.0f ? 0.0f : p > 1.0f ? 1.0f : p;
	const float keep = 1.0f - p * p * (3.0f - 2.0f * p);
	const float h = Look_Hue(rgb);
	const int band = int(h) % LOOK_HUES;
	const float f = h - float(int(h));
	const float sat = look.hue_saturation[band] * (1.0f - f) + look.hue_saturation[(band + 1) % LOOK_HUES] * f;
	const float s = 1.0f + (sat - 1.0f) * keep;
	const float luma = LOOK_LUMA[0] * rgb[0] + LOOK_LUMA[1] * rgb[1] + LOOK_LUMA[2] * rgb[2];
	float t = (luma - LOOK_SPLIT_LOW) / (LOOK_SPLIT_HIGH - LOOK_SPLIT_LOW);
	t = t < 0.0f ? 0.0f : t > 1.0f ? 1.0f : t;
	t = t * t * (3.0f - 2.0f * t);
	for (int i = 0; i < 3; ++i) {
		const float tint = shadow[i] + (highlight[i] - shadow[i]) * t;
		const float v = (luma + (rgb[i] - luma) * s) * (1.0f + (tint - 1.0f) * keep);
		rgb[i] = v < 0.0f ? 0.0f : v > 1.0f ? 1.0f : v;
	}
}

inline void Apply_Look(float rgb[3], const Look &look)
{
	float shadow[3], highlight[3];
	Look_Tint(look.shadow_tint, shadow);
	Look_Tint(look.highlight_tint, highlight);
	Apply_Look(rgb, look, shadow, highlight);
}

} // namespace vkrhi
