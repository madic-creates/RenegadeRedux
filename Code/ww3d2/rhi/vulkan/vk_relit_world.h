#pragma once

// Relit world (RhiEnhancement::RELIT_WORLD, docs/specs/relit-world.md, docs/RHI_DESIGN.md "Relit world"): prelit world geometry
// lit by the renderer's own sun, sky, bounce and local lights instead of the baked vertex colours and lightmaps. This header
// holds the portable part: the spec's clamp constants, the per-level blend and gain with their overrides, and the relight
// constants each mode uses. Portable, no Vulkan: the tests use it (tests/ww3d2/RelitWorldTests.cpp).

#include "vk_rt_defaults.h"
#include "vk_rt_exposure.h"

#include <algorithm>
#include <cmath>
#include <cstdlib>

namespace vkrhi {

// Albedo recovery (spec decision 1): albedo = scene colour / bake, per channel. Each channel's ratio is limited to
// 0..RELIT_RATIO_MAX, the bake floored at RELIT_BAKE_FLOOR so near-black bakes do not explode into noise, and the recovered
// albedo's saturation change limited to RELIT_CHROMA_MAX times the texture's own saturation.
constexpr float RELIT_RATIO_MAX = 8.0f;
constexpr float RELIT_BAKE_FLOOR = 0.04f;
constexpr float RELIT_CHROMA_MAX = 2.0f;
// Gain of the glowing-surface and ceiling-fixture lights in Relit world (spec decision 2). 1 until the plan's interior task
// sets it by measurement.
constexpr float RELIT_EMISSIVE_GAIN = 1.0f;

// Per-level gain (spec decision 3): the new light in absolute engine units times this. OPENW3D_RELIT_WORLD_GAIN overrides it
// for every level, clamped to this range.
constexpr float RELIT_GAIN_MIN = 0.125f;
constexpr float RELIT_GAIN_MAX = 8.0f;

// A level's own blend (0 = the bake as today, 1 = full relight; spec decision 5) and gain.
struct RelitWorldLevel
{
	const char *map;	// map file name; nullptr ends a table. Matched by Relit_Same_Level.
	float blend;
	float gain;
};

// Levels whose art depends on the bake or that come out too dark or too bright overall get their entry here once the
// captures show it, each with the reason (and the measurement) in a comment. Every level not listed gets 1 and 1.
inline constexpr RelitWorldLevel RelitWorldLevels[] = {
	{ nullptr, 1.0f, 1.0f },
};

namespace relit_detail {

constexpr char Lower(char c)
{
	return c >= 'A' && c <= 'Z' ? char(c - 'A' + 'a') : c;
}

// The file name of a path without its directory.
constexpr const char *Base_Name(const char *path)
{
	const char *name = path;
	for (const char *p = path; *p != '\0'; ++p) {
		if (*p == '/' || *p == '\\') {
			name = p + 1;
		}
	}
	return name;
}

// The length of a file name without its extension (the part from its last '.').
constexpr int Stem_Length(const char *name)
{
	int length = 0, stem = -1;
	for (; name[length] != '\0'; ++length) {
		if (name[length] == '.') {
			stem = length;
		}
	}
	return stem >= 0 ? stem : length;
}

// A number from an environment variable: false for nullptr, an empty string, trailing garbage, NaN or infinity.
inline bool Env_Number(const char *env, float &value)
{
	if (env == nullptr) {
		return false;
	}
	char *end = nullptr;
	const double parsed = std::strtod(env, &end);
	if (end == env) {
		return false;
	}
	while (*end == ' ' || *end == '\t') {
		++end;
	}
	if (*end != '\0' || !std::isfinite(parsed)) {
		return false;
	}
	value = float(parsed);
	return true;
}

} // namespace relit_detail

// Whether two level names name the same level: compared on the file name, any case, any directory, with or without the
// extension ("C&C_Field.mix" and "c&c_field" are the same level).
constexpr bool Relit_Same_Level(const char *a, const char *b)
{
	a = relit_detail::Base_Name(a);
	b = relit_detail::Base_Name(b);
	const int length_a = relit_detail::Stem_Length(a), length_b = relit_detail::Stem_Length(b);
	if (length_a != length_b) {
		return false;
	}
	for (int i = 0; i < length_a; ++i) {
		if (relit_detail::Lower(a[i]) != relit_detail::Lower(b[i])) {
			return false;
		}
	}
	return true;
}

// A level's entry in a table ending with a nullptr map; nullptr when the level (or the name) is not listed.
constexpr const RelitWorldLevel *Relit_World_Find(const char *level, const RelitWorldLevel *table)
{
	if (level == nullptr || level[0] == '\0') {
		return nullptr;
	}
	for (const RelitWorldLevel *entry = table; entry->map != nullptr; ++entry) {
		if (Relit_Same_Level(level, entry->map)) {
			return entry;
		}
	}
	return nullptr;
}

// The level's blend: env (OPENW3D_RELIT_WORLD_BLEND, nullptr = not set) for every level, clamped to 0..1, else the table's
// entry, else 1. Garbage in env is ignored.
inline float Relit_World_Blend(const char *level, const char *env, const RelitWorldLevel *table = RelitWorldLevels)
{
	float value = 1.0f;
	if (relit_detail::Env_Number(env, value)) {
		return std::min(std::max(value, 0.0f), 1.0f);
	}
	const RelitWorldLevel *entry = Relit_World_Find(level, table);
	return entry != nullptr ? entry->blend : 1.0f;
}

// The level's gain: env (OPENW3D_RELIT_WORLD_GAIN, nullptr = not set) for every level, clamped to RELIT_GAIN_MIN..MAX, else
// the table's entry, else 1. Garbage in env is ignored.
inline float Relit_World_Gain(const char *level, const char *env, const RelitWorldLevel *table = RelitWorldLevels)
{
	float value = 1.0f;
	if (relit_detail::Env_Number(env, value)) {
		return std::min(std::max(value, RELIT_GAIN_MIN), RELIT_GAIN_MAX);
	}
	const RelitWorldLevel *entry = Relit_World_Find(level, table);
	return entry != nullptr ? entry->gain : 1.0f;
}

// What the relight does in each mode (vk_raytrace.cpp, rt_relight_apply.comp). With Relit world off these are today's
// values (vk_rt_defaults.h, vk_rt_exposure.h), so off renders as the parent build.
struct RelitRelightConstants
{
	bool full_colour;		// false: the apply keeps the bake's colour and rescales luminance only
	bool screen_exposure;	// true: the new light is exposure-matched to the bake per screen (vk_rt_exposure.h)
	float exposure_rate;	// easing per frame of the per-screen exposure
	float strength;			// RT_RELIGHT_STRENGTH
	float averted_floor;	// RT_RELIGHT_AVERTED_FLOOR
	float averted_sky;		// RT_RELIGHT_AVERTED_SKY
	float gain;				// absolute exposure of the new light (Relit world only; 1 off)
	float blend;			// share of the Relit world result against today's (0 off)
};

// relit_world: the option as the device runs it; gain and blend: Relit_World_Gain / Relit_World_Blend of the level (clamped
// again here; NaN gives 1).
inline RelitRelightConstants Relit_Relight_Constants(bool relit_world, float gain, float blend)
{
	RelitRelightConstants constants = { false, true, RT_RELIGHT_EXPOSURE_RATE, RT_RELIGHT_STRENGTH,
		RT_RELIGHT_AVERTED_FLOOR, RT_RELIGHT_AVERTED_SKY, 1.0f, 0.0f };
	if (relit_world) {
		constants.full_colour = true;
		constants.screen_exposure = false;
		constants.gain = std::isfinite(gain) ? std::min(std::max(gain, RELIT_GAIN_MIN), RELIT_GAIN_MAX) : 1.0f;
		constants.blend = std::isfinite(blend) ? std::min(std::max(blend, 0.0f), 1.0f) : 1.0f;
	}
	return constants;
}

} // namespace vkrhi
