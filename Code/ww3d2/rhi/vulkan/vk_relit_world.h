#pragma once

// Relit world (RhiEnhancement::RELIT_WORLD, docs/specs/relit-world.md, docs/RHI_DESIGN.md "Relit world"): prelit world geometry
// lit by the renderer's own sun, sky, bounce and local lights instead of the baked vertex colours and lightmaps. This header
// holds the portable part: the spec's clamp constants, the per-level blend and gain with their overrides, and the relight
// constants each mode uses. Portable, no Vulkan: the tests use it (tests/ww3d2/RelitWorldTests.cpp).

#include "vk_rt_defaults.h"
#include "vk_rt_exposure.h"

#include <algorithm>
#include <cstdint>
#include <cmath>
#include <cstdlib>
#include <map>
#include <set>
#include <utility>
#include <vector>

namespace vkrhi {

// Albedo recovery (spec decision 1): albedo = scene colour / bake, per channel. Each channel's ratio is limited to
// 0..RELIT_RATIO_MAX, the bake floored at RELIT_BAKE_FLOOR so near-black bakes do not explode into noise, and the recovered
// albedo's saturation change limited to RELIT_CHROMA_MAX times the texture's own saturation.
constexpr float RELIT_RATIO_MAX = 8.0f;
constexpr float RELIT_BAKE_FLOOR = 0.04f;
constexpr float RELIT_CHROMA_MAX = 2.0f;
// The relight's roll-off of brightened pixels (rt_relight_finish.glsl) starts at max(the old brightness, this) in Relit world
// (0.5 off): measured on islands_nod_ref (docs/RHI_DESIGN.md "Relit world: RT colour and absolute exposure").
constexpr float RELIT_KNEE = 0.8f;
// Gain of the glowing-surface and ceiling-fixture lights in Relit world (spec decision 2; vk_ceiling_fixture.h
// Rt_Emissive_Gain). Measured on the interior views of the visual set against Relit world off (docs/RHI_DESIGN.md "Relit
// world: interior light"): 1 leaves the Nod power plant at 0.60 of today's mean, 4 brings every interior view but one to
// 0.80..1.56 with screens and strip lights casting visible pools, 8 overshoots the C&C_Field rooms (up to 1.53).
constexpr float RELIT_EMISSIVE_GAIN = 4.0f;
// The light a pixel gets from all glowing surfaces together eases towards this cap (light units, gain applied; half of it
// is kept as is) and never falls below today's: vk_ceiling_fixture.h Relit_Glow_Roll_Off. OPENW3D_RELIT_EMISSIVE_CAP
// overrides (0 none, up to 16). Measured on the C&C_Field rooms and the Hourglass power plants (docs/RHI_DESIGN.md
// "Relit world: glowing-surface roll-off"): 1 and 0.5 barely tame the refinery (2.07, 1.81 of today), 0.25 brings it to
// 1.57 with every power plant view kept, 0.12 adds little on Field and drops int_npwr_mct to 0.83.
constexpr float RELIT_EMISSIVE_CAP = 0.25f;
// On a relit pixel that light also eases towards this x the pixel's bake (luminance, at least RELIT_GLOW_BAKE_MIN):
// vk_ceiling_fixture.h Relit_Glow_Bake_Bound. OPENW3D_RELIT_GLOW_BAKE overrides (0 none, up to 16).
// Level lights and glowing surfaces together lit the C&C_Field refinery at 1.26..1.37x today; 0.3 gives 1.01..1.04 with the
// other measured rooms at 0.9 or more, 0.12 takes the weapons factory to 0.82 (docs/RHI_DESIGN.md "Relit world: glowing-surface bake bound").
constexpr float RELIT_GLOW_BAKE = 0.3f;
constexpr float RELIT_GLOW_BAKE_MIN = 0.25f;
// The bound of a lightmapped pixel, as a share of the bound above (0.3 x 0.35 = about 0.1 x its bake), and with RELIT_BAKE_FLOOR
// as the least bake: a lightmap holds the painted light of its lamps and the lightmap fill (Relit_Lightmap_Fill) keeps it, so the
// whole bound came on top of it, 1.4x today on every surface of the Hourglass power plants (td-638911).
constexpr float RELIT_GLOW_LIGHTMAP_SHARE = 0.35f;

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
	// The first mission (the campaign's intro cinematic runs in it): its desert cliffs are sculpted by the bake, purple-brown
	// in shade against warm sand. Full relight under the overcast sky turns them flat and pale; half the bake keeps the
	// painted shading and colour while the traced sun shadows still read (plan Task 6, ~/renegade-captures/td-1f7901/).
	{ "M13.mix", 0.5f, 1.0f },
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

// Whether the RT relight lights the world: ray queries present and relighting on (strength, the device's RtRelightStrength).
// Then the probes are neither baked nor read. Not Device::Rt_Relight_On: that also holds while the relight pass only adds the
// surface detail (Bump maps, strength 0), and Relit world then did nothing on an RT GPU. A NaN strength counts as off.
inline bool Rt_Relight_Lights_World(bool ray_queries, float relight_strength)
{
	return ray_queries && relight_strength > 0.0f;
}

// The full-colour relight of Relit world (plan Task 3). rt_relight_apply.comp and rt_relight.comp mirror these functions
// line by line (their comments point here); a change here goes there too.
struct RelitRgb
{
	float r, g, b;
};

inline float Relit_Luma(RelitRgb c)
{
	return c.r * 0.299f + c.g * 0.587f + c.b * 0.114f;
}

// (max - min) / max of a colour; 0 for grey and black.
inline float Relit_Saturation(RelitRgb c)
{
	const float high = std::max(std::max(c.r, c.g), c.b), low = std::min(std::min(c.r, c.g), c.b);
	return high > 1e-6f ? (high - low) / high : 0.0f;
}

namespace relit_detail {

inline float Finite_Or(float value, float fallback)
{
	return std::isfinite(value) ? value : fallback;
}

inline float Channel_Ratio(float light, float bake)
{
	if (!std::isfinite(light) || !std::isfinite(bake)) {
		return 1.0f;
	}
	return std::min(std::max(light / std::max(bake, RELIT_BAKE_FLOOR), 0.0f), RELIT_RATIO_MAX);
}

} // namespace relit_detail

// Per channel: new light / bake, the bake floored at RELIT_BAKE_FLOOR, limited to 0..RELIT_RATIO_MAX. A channel with a NaN
// or infinite input gets 1 (unchanged).
inline RelitRgb Relit_Ratio(RelitRgb light, RelitRgb bake)
{
	return { relit_detail::Channel_Ratio(light.r, bake.r), relit_detail::Channel_Ratio(light.g, bake.g),
		relit_detail::Channel_Ratio(light.b, bake.b) };
}

// The recovered albedo's saturation limited to RELIT_CHROMA_MAX x the texture's own (texture_saturation, 0..1; 1 when
// unknown: no limit), by moving it towards its own luminance, which it keeps (and its hue). A strongly tinted bake, or
// something in the scene colour that was not texture x bake (fog, a decal), then does not turn the albedo into the bake's
// complementary colour. Non-finite or negative channels count as 0.
inline RelitRgb Relit_Chroma_Clamp(RelitRgb albedo, float texture_saturation)
{
	albedo = { std::max(relit_detail::Finite_Or(albedo.r, 0.0f), 0.0f), std::max(relit_detail::Finite_Or(albedo.g, 0.0f), 0.0f),
		std::max(relit_detail::Finite_Or(albedo.b, 0.0f), 0.0f) };
	const float limit = std::min(std::max(RELIT_CHROMA_MAX * relit_detail::Finite_Or(texture_saturation, 1.0f), 0.0f), 1.0f);
	const float high = std::max(std::max(albedo.r, albedo.g), albedo.b), low = std::min(std::min(albedo.r, albedo.g), albedo.b);
	if (high <= 1e-6f || high - low <= limit * high) {
		return albedo;
	}
	// l + (c - l) k has saturation 'limit' for this k (the denominator is positive whenever the saturation is above it).
	const float luma = Relit_Luma(albedo);
	const float k = limit * luma / ((high - low) - limit * (high - luma));
	return { luma + (albedo.r - luma) * k, luma + (albedo.g - luma) * k, luma + (albedo.b - luma) * k };
}

// The Relit world colour of a relit pixel: albedo = scene / bake (bake floored, chroma-clamped against the texture's
// saturation) times the new light (already times the level's gain), at most RELIT_RATIO_MAX x the scene colour's share
// of each channel (lit = albedo x floored bake x Relit_Ratio).
inline RelitRgb Relit_World_Light(RelitRgb scene, RelitRgb bake, RelitRgb light, float texture_saturation)
{
	const RelitRgb ratio = Relit_Ratio(light, bake);
	const RelitRgb floored = { std::max(relit_detail::Finite_Or(bake.r, 0.0f), RELIT_BAKE_FLOOR),
		std::max(relit_detail::Finite_Or(bake.g, 0.0f), RELIT_BAKE_FLOOR), std::max(relit_detail::Finite_Or(bake.b, 0.0f), RELIT_BAKE_FLOOR) };
	const RelitRgb albedo = Relit_Chroma_Clamp({ relit_detail::Finite_Or(scene.r, 0.0f) / floored.r,
		relit_detail::Finite_Or(scene.g, 0.0f) / floored.g, relit_detail::Finite_Or(scene.b, 0.0f) / floored.b }, texture_saturation);
	return { albedo.r * floored.r * ratio.r, albedo.g * floored.g * ratio.g, albedo.b * floored.b * ratio.b };
}

// Night tint (docs/RHI_DESIGN.md "Relit world: the night's moonlight tint"): night levels keep their blue in the bake's
// chroma, which the full-colour albedo recovery divides out, while the moon (rt_sun_color) and the sky (global ambient) of
// the new light are nearly neutral, so a night level came out warm and day-lit. In Relit world at night (Weather.night) the
// relight multiplies its moon and sky terms (direct and as seen by bounce rays) by this colour; the level lights keep theirs
// (warm lamps against blue moonlight) and dynamic objects keep the engine's moon colour (as with the bake, where the world was
// blue and the units neutral). Measured on C&C_Field at night: bake over new light per channel (ground regions, through the
// tone map) R 0.21, G 0.234, B 0.353, blue 1.68x red; that tint overshot the bake's blue by about 20 % (ground blue/red 1.4
// against 1.15 with Relit world off), the bounce carrying the bake's blue as well. 1 : 1.07 : 1.4 lands within about 5 % of
// the bake's blue/red on the Field and readability_night views (docs/RHI_DESIGN.md table). Normalised to luminance 1
// (Relit_Luma), so the tint moves the colour and leaves the brightness to the level gain. OPENW3D_RELIT_NIGHT_TINT=r,g,b
// overrides it (normalised the same way).
constexpr RelitRgb RELIT_NIGHT_TINT = { 1.0f, 1.07f, 1.4f };

// Sun-averted contrast at night (docs/RHI_DESIGN.md "Relit world: averted contrast at night"): the relight darkens the indirect
// light of faces turned away from the sun (vk_rt_defaults.h Rt_Averted_Scale), made against sunlit bounce that the per-screen
// exposure had evened out. At night the moon is not the key light (the bake was lamps and ambient), and in Relit world the
// moon-averted walls of C&C_Field's Nod base came out darker than the bake behind the units in their shade
// (rd_night_soldier_shade: unit contrast 0.30 -> 0.22; without the averted term 0.29). In Relit world at night the averted
// contrast keeps this share of its effect (0 = none); by day and with Relit world off it is unchanged. OPENW3D_RELIT_NIGHT_AVERTED
// (0..1) overrides it. The soldier is darker than his wall and the tank brighter than the wall behind its hull, so the share
// moves them in opposite directions (td-6760c0, unit contrast against off with the night sky bound: share 0 soldier 1.06 /
// tank 0.89, 0.5 0.95 / 1.23, 1 0.83 / 1.59); 0.2 lies in the window where both read at least as today.
constexpr float RELIT_NIGHT_AVERTED = 0.2f;

namespace relit_detail {

// "r,g,b" (spaces allowed): three finite numbers >= 0 with a positive luminance; false otherwise.
inline bool Env_Rgb(const char *env, RelitRgb &rgb)
{
	if (env == nullptr) {
		return false;
	}
	float c[3];
	const char *p = env;
	for (int i = 0; i < 3; ++i) {
		char *end = nullptr;
		const double parsed = std::strtod(p, &end);
		if (end == p || !std::isfinite(parsed) || parsed < 0.0) {
			return false;
		}
		c[i] = float(parsed);
		while (*end == ' ' || *end == '\t') {
			++end;
		}
		if (i < 2) {
			if (*end != ',') {
				return false;
			}
			++end;
		} else if (*end != '\0') {
			return false;
		}
		p = end;
	}
	if (Relit_Luma({ c[0], c[1], c[2] }) <= 1e-6f) {
		return false;
	}
	rgb = { c[0], c[1], c[2] };
	return true;
}

} // namespace relit_detail

// The tint of the moon and sky terms: 1 unless Relit world is on and the level is at night; then RELIT_NIGHT_TINT or env
// (OPENW3D_RELIT_NIGHT_TINT, nullptr = not set; garbage ignored), normalised to luminance 1.
inline RelitRgb Relit_Night_Tint(bool relit_world, bool night, const char *env)
{
	if (!relit_world || !night) {
		return { 1.0f, 1.0f, 1.0f };
	}
	RelitRgb tint = RELIT_NIGHT_TINT;
	relit_detail::Env_Rgb(env, tint);
	const float luma = Relit_Luma(tint);
	return { tint.r / luma, tint.g / luma, tint.b / luma };
}

// The sky the non-RT probe bake sees (Combat/lightprobebake.cpp, rhi_light_probe_bake.h RhiProbeBakeScene::Sky): the level's
// ambient, at night times Relit_Night_Tint (env = OPENW3D_RELIT_NIGHT_TINT). The probes hold sky, level lights and glowing
// surfaces together, so the tint goes into the sky there and the shader (Relit_Probe_Light) tints only the moon: the lamps
// keep their warm colour, as on the RT relight, which tints moon and sky only.
inline RelitRgb Relit_Probe_Bake_Sky(RelitRgb ambient, bool night, const char *env)
{
	const RelitRgb tint = Relit_Night_Tint(true, night, env);
	return { ambient.r * tint.r, ambient.g * tint.g, ambient.b * tint.b };
}

// The share of the sun-averted contrast the relight keeps: 1 unless Relit world is on and the level is at night; then
// RELIT_NIGHT_AVERTED or env (OPENW3D_RELIT_NIGHT_AVERTED, nullptr = not set; garbage ignored), clamped to 0..1.
inline float Relit_Night_Averted(bool relit_world, bool night, const char *env)
{
	if (!relit_world || !night) {
		return 1.0f;
	}
	float value = RELIT_NIGHT_AVERTED;
	if (relit_detail::Env_Number(env, value)) {
		value = std::min(std::max(value, 0.0f), 1.0f);
	}
	return value;
}

// The averted scale (Rt_Averted_Scale) weakened by the night share: mix(1, scale, share). rt_relight.comp mirrors it.
inline float Relit_Night_Averted_Scale(float scale, float share)
{
	return 1.0f + (scale - 1.0f) * share;
}

// The tint and the averted share for the relight's push constant (rt_relight.comp unpackUnorm4x8): bytes r, g, b = tint / 2
// (0..2), a = 128 + share x 127 when it applies (so a >= 0.5 as unorm is the flag, and share 1 gives 255); 0 for a neutral
// tint with share 1, which the shader leaves untouched (the light then is bit-identical to no tint, the averted contrast full).
inline uint32_t Relit_Pack_Night_Tint(RelitRgb tint, float averted = 1.0f)
{
	const float share = std::min(std::max(relit_detail::Finite_Or(averted, 1.0f), 0.0f), 1.0f);
	if (tint.r == 1.0f && tint.g == 1.0f && tint.b == 1.0f && share == 1.0f) {
		return 0u;
	}
	const auto byte = [](float c) {
		return uint32_t(std::lround(std::min(std::max(relit_detail::Finite_Or(c, 1.0f) * 0.5f, 0.0f), 1.0f) * 255.0f));
	};
	return byte(tint.r) | byte(tint.g) << 8 | byte(tint.b) << 16 | uint32_t(128 + std::lround(share * 127.0f)) << 24;
}

// The averted share back from the packed value (rt_relight.comp: (a x 255 - 128) / 127 when the flag is set): 1 when nothing
// is packed.
inline float Relit_Unpack_Night_Averted(uint32_t packed)
{
	const uint32_t a = packed >> 24;
	return a >= 128u ? float(a - 128u) / 127.0f : 1.0f;
}

// Night outdoor light (RT relight only; docs/RHI_DESIGN.md "Relit world: the night's outdoor light"). On C&C_Field at night
// Relit world lit the outdoors at 1.0..2.6x today's frame mean (the waterfall canyon's rocks looked lit by day, the Obelisk
// 1.6x) while its Hand of Nod interior sat at 0.84. A level gain cannot fix both (0.8 would put that room at 0.67), and
// neither can moon and sky strengths: the outdoors is lit mostly by the sky, and the canyon's bake is simply far darker than
// the sky it sees (moon 0.2 and sky 1.2: canyon still 1.8..2.3x, open ground 0.96). Two terms, applied by the relight in
// Relit world at night only (where the night tint applies), the level lights, units and Relit world off untouched:
//   RELIT_NIGHT_SKY_BAKE  the sky light a relit pixel gets is at most this x its own bake (luminance): the night bake's
//                         dark canyons and corners stay dark, pixels whose bake is above the sky light they see keep it all.
//   RELIT_NIGHT_MOON      the direct moon (and the moon on surfaces seen by bounce rays) times this; the moon in
//                         rt_sun_color is the units' light, this scales only the relight's copy, like the tint.
// Measured on Field (captures ~/renegade-captures/td-adb613/, frame means against Relit world off): the bound at 0.5 brings
// the canyon to 0.89..1.23 but leaves a rock close-up at 0.72, at 1.0 the rock at 1.03 but the canyon at 1.11..1.70; 0.7
// with the moon at 0.5 gives the canyon 1.08..1.46 (was 2.13..2.57), the Obelisk 1.26 (1.71), open ground 0.85..1.08,
// interiors unchanged, the night units' contrast against off: soldier 1.27 (was 1.16), tank 2.19 (0.77).
// OPENW3D_RELIT_NIGHT_SKY_BAKE (0 = no bound) and OPENW3D_RELIT_NIGHT_MOON override them (clamped), read when the relight
// pipelines are made (specialization constants).
constexpr float RELIT_NIGHT_SKY_BAKE = 0.7f;
constexpr float RELIT_NIGHT_SKY_BAKE_MAX = 16.0f;
constexpr float RELIT_NIGHT_MOON = 0.5f;
constexpr float RELIT_NIGHT_MOON_MIN = 0.05f;
constexpr float RELIT_NIGHT_MOON_MAX = 4.0f;

// The sky bound: env (nullptr = not set; garbage ignored) clamped to 0..RELIT_NIGHT_SKY_BAKE_MAX, else the constant.
inline float Relit_Night_Sky_Bake(const char *env)
{
	float value = RELIT_NIGHT_SKY_BAKE;
	return relit_detail::Env_Number(env, value) ? std::min(std::max(value, 0.0f), RELIT_NIGHT_SKY_BAKE_MAX) : RELIT_NIGHT_SKY_BAKE;
}

// The moon strength: env clamped to RELIT_NIGHT_MOON_MIN..MAX, else the constant.
inline float Relit_Night_Moon(const char *env)
{
	float value = RELIT_NIGHT_MOON;
	return relit_detail::Env_Number(env, value) ? std::min(std::max(value, RELIT_NIGHT_MOON_MIN), RELIT_NIGHT_MOON_MAX) : RELIT_NIGHT_MOON;
}

// Night light on the probe path (non-RT; docs/RHI_DESIGN.md "Relit world: night readability on the probe path"). The probes
// hold sky, level lights and bounce in one term, so the sky bound above cannot be applied to the sky alone: on C&C_Field at
// night the probes' sky lit the shaded walls behind the night units brighter than the bake (rd_night_tank_shade unit contrast
// 0.64 -> 0.15, the wall 31 -> 45) and filled the moonlit shade around the lamp pools. At night the whole probe term is at
// most RELIT_NIGHT_PROBE_BAKE x the pixel's own bake (luminance, Relit_Night_Sky_Factor): the bake holds the lamp pools and
// the dark shade, so neither is lit past it; the direct moon takes RELIT_NIGHT_PROBE_MOON. The bound brought the Field
// night rooms from 1.26..1.95x today's frame mean to 0.97..1.15x (td-24bfe5). OPENW3D_RELIT_NIGHT_PROBE_BAKE
// (0 = no bound) overrides it, read once.
constexpr float RELIT_NIGHT_PROBE_BAKE = 1.0f;
// The floor: at night the probe light is at least this x the bake (luminance); the gap is filled with the bake's colour.
// The probes' 4 m grid misses the street lamps' small pools that the bake paints on the walls (rd_night_tank_shade: the
// wall behind the hull lost the pool of the lamp beside it), so the shade behind the night units came out darker than
// today. With floor and bound both 1 the night probe term keeps the bake's brightness and takes the probes' colour; the
// moon's direction comes from the direct term and the shadow maps. Measured (td-24bfe5, unit contrast against off):
// floor 0 soldier 0.75 / tank 0.90, 0.8 0.78 / 0.63 (the wall rises towards the hull), 1.0 1.13 / 1.10.
// OPENW3D_RELIT_NIGHT_PROBE_FLOOR (0..1, 0 = none) overrides it, read once.
constexpr float RELIT_NIGHT_PROBE_FLOOR = 1.0f;

// The direct moon on the probe path. The night bake already holds the moonlight and floor and bound keep it all, so the
// direct moon came on top of it: the moonlit Field outdoors was 1.1..1.25x of Relit world off (td-6904f0). A weaker moon
// alone loses the moon's shadows with the brightness, so the moon that the bake holds is taken off the probe term, which
// keeps at least RELIT_NIGHT_PROBE_KEEP of its light (parts of the bake that never held moonlight, in the bake's own shadows,
// do not go black): a moonlit face stays near the bake, a moon shadow on the ground is darker than it. Not under a roof
// (Shadow_Prelit_Blocked): the lamp-lit floors of the Field rooms fell to 0.52x without that limit.
// OPENW3D_RELIT_NIGHT_PROBE_MOON (0 = none) and OPENW3D_RELIT_NIGHT_PROBE_KEEP (0..1, 1 = nothing taken off) override them,
// read once; OPENW3D_RELIT_NIGHT_MOON is the RT relight's alone.
constexpr float RELIT_NIGHT_PROBE_MOON = 0.5f;
constexpr float RELIT_NIGHT_PROBE_KEEP = 0.6f;

inline float Relit_Night_Probe_Keep(const char *env)
{
	float value = RELIT_NIGHT_PROBE_KEEP;
	return relit_detail::Env_Number(env, value) ? std::min(std::max(value, 0.0f), 1.0f) : RELIT_NIGHT_PROBE_KEEP;
}

// The probe path's moon strength: env (nullptr = not set; garbage ignored) clamped to 0..RELIT_NIGHT_MOON_MAX, else the constant.
inline float Relit_Night_Probe_Moon(const char *env)
{
	float value = RELIT_NIGHT_PROBE_MOON;
	return relit_detail::Env_Number(env, value) ? std::min(std::max(value, 0.0f), RELIT_NIGHT_MOON_MAX) : RELIT_NIGHT_PROBE_MOON;
}

inline float Relit_Night_Probe_Floor(const char *env)
{
	float value = RELIT_NIGHT_PROBE_FLOOR;
	return relit_detail::Env_Number(env, value) ? std::min(std::max(value, 0.0f), 1.0f) : RELIT_NIGHT_PROBE_FLOOR;
}

// The probe bound: env (nullptr = not set; garbage ignored) clamped to 0..RELIT_NIGHT_SKY_BAKE_MAX, else the constant.
inline float Relit_Night_Probe_Bake(const char *env)
{
	float value = RELIT_NIGHT_PROBE_BAKE;
	return relit_detail::Env_Number(env, value) ? std::min(std::max(value, 0.0f), RELIT_NIGHT_SKY_BAKE_MAX) : RELIT_NIGHT_PROBE_BAKE;
}

// The factor on a pixel's sky term at night (rt_relight.comp mirrors it): min(1, bound x bake / sky) in luminance, sky being
// the sky light the pixel gets (the sky colour x the share of its block's rays that reach the sky x the averted weight), so a
// wall that sees half the sky is not cut twice; 1 with the bound off (0 or less) and for non-finite inputs; no sky light
// gives 1.
inline float Relit_Night_Sky_Factor(float bake_luma, float sky_luma, float bound)
{
	if (!(bound > 0.0f) || !std::isfinite(bake_luma) || !std::isfinite(sky_luma) || !std::isfinite(bound)) {
		return 1.0f;
	}
	return std::min(bound * std::max(bake_luma, 0.0f) / std::max(sky_luma, 1e-4f), 1.0f);
}

// Cast shadows by day (RT relight only; docs/RHI_DESIGN.md "Relit world: cast shadows by day"). In Relit world the sky is the
// only ambient term and it is used in absolute units: on C&C_Islands at sunset the low sun puts little light on flat ground
// (sun x N.L with N.L ~ the sun's elevation) while the open ground under a building's shadow still sees the whole sky, so the
// Nod refinery's shadow on the grass read weaker than with the bake (islands_nod_ref shade/sun 0.62 -> 0.73). The averted
// rule (Rt_Averted_Scale) darkens faces turned away from the sun, not ground that faces the sun and is shadowed by a caster.
// In Relit world by day such a pixel keeps RELIT_CAST_SHADE of its indirect light (sky and bounce): scaled in by how far it
// faces the sun (smoothstep over N.L 0..0.2, the averted rule's ramp mirrored, so no step at the terminator) and by how open
// its sky is (smoothstep over the share of bounce rays reaching the sky, RELIT_CAST_OPEN_LOW..HIGH): open ground sees nearly
// all of it, a wall at most half (the ground takes the rest), ground hard by a cliff or in a corner less, interiors none.
// So walls (the shaded wall behind rd_day_soldier_shade, which faces the sun and lies in the refinery's shadow) are untouched, which is why a level gain was not the fix (Islands 0.7 cut that soldier's contrast
// 0.31 -> 0.09, td-12f591). Night (where the night tint applies) and Relit world off are untouched.
// OPENW3D_RELIT_CAST_SHADE (0..1, 1 = off) overrides it, read when the relight pipelines are made (specialization constant).
// Sweep on Islands (captures ~/renegade-captures/td-68a1c3/, shade/sun through the tone map; today = Relit world off):
// islands_nod_ref keep 1 0.72, 0.75 0.56, 0.6 0.44 (today 0.61); islands_wf_exterior 0.63 / 0.49 / 0.41 (today 0.64);
// rd_day_soldier_shade and rd_day_tank_shade unchanged at every value (their wall sees at most half the sky). 0.8 brings
// nod_ref's shadow back to today's strength; wf_exterior's cliff shadow comes out a little deeper than today.
constexpr float RELIT_CAST_SHADE = 0.8f;
constexpr float RELIT_CAST_OPEN_LOW = 0.5f;
constexpr float RELIT_CAST_OPEN_HIGH = 0.9f;

// The share of indirect light a cast-shadowed, sun-facing pixel keeps: 1 unless Relit world is on by day; then RELIT_CAST_SHADE
// or env (nullptr = not set; garbage ignored), clamped to 0..1.
inline float Relit_Cast_Shade(bool relit_world, bool night, const char *env)
{
	if (!relit_world || night) {
		return 1.0f;
	}
	float value = RELIT_CAST_SHADE;
	if (relit_detail::Env_Number(env, value)) {
		value = std::min(std::max(value, 0.0f), 1.0f);
	}
	return value;
}

// The factor on a pixel's indirect light (rt_relight.comp mirrors it): facing = N.L towards the sun, open = share of its
// block's bounce rays that reached the sky, sun_visible = 1 if its sun ray got through (0 in a cast shadow), keep =
// Relit_Cast_Shade. 1 - (1 - keep) x smoothstep(N.L / 0.2) x smoothstep(open over RELIT_CAST_OPEN_LOW..HIGH) x (1 - sun_visible);
// 1 for non-finite inputs.
inline float Relit_Cast_Shade_Scale(float facing, float open, float sun_visible, float keep)
{
	if (!std::isfinite(facing) || !std::isfinite(open) || !std::isfinite(sun_visible) || !std::isfinite(keep)) {
		return 1.0f;
	}
	const float t = std::min(std::max(facing / 0.2f, 0.0f), 1.0f);
	const float toward = t * t * (3.0f - 2.0f * t);
	const float u = std::min(std::max((open - RELIT_CAST_OPEN_LOW) / (RELIT_CAST_OPEN_HIGH - RELIT_CAST_OPEN_LOW), 0.0f), 1.0f);
	const float sky = u * u * (3.0f - 2.0f * u);
	const float shadowed = 1.0f - std::min(std::max(sun_visible, 0.0f), 1.0f);
	return 1.0f - (1.0f - std::min(std::max(keep, 0.0f), 1.0f)) * toward * sky * shadowed;
}

// Bounce ray length (RT relight only; docs/RHI_DESIGN.md "Relit world: bounce rays cross the hall"). A bounce ray that hits
// nothing within its length brings the sky (the level's global ambient, white on C&C_Glacier_Flying). The indirect light's 30 m
// (RT_GI_RANGE) are shorter than that level's cave (roof 33..40 m up, walls over 100 m apart): 91..99 % of the roof's rays
// "reached the sky" and the shaded roof looked sunlit; at 200 m at most 1 % do, as many as without a limit (td-c4d18b).
// OPENW3D_RELIT_BOUNCE_RANGE (1..10000 m) overrides it, read when the relight pipelines are made (specialization constant).
// Relit world off: the indirect light's range ('gi_range').
constexpr float RELIT_BOUNCE_RANGE = 300.0f;

inline float Relit_Bounce_Range(bool relit_world, float gi_range, const char *env)
{
	if (!relit_world) {
		return gi_range;
	}
	float value = RELIT_BOUNCE_RANGE;
	if (relit_detail::Env_Number(env, value)) {
		value = std::min(std::max(value, 1.0f), 10000.0f);
	}
	return value;
}

// Level-light bake bound (RT relight only; docs/RHI_DESIGN.md "Relit world: level-light bake bound"). The W3D level lights are
// used in absolute units, and in most rooms they send a fraction of what the bake shows (C&C_Field barracks under 0.1x the
// bake, Hand of Nod 0.24x, refinery 0.46x; the rest is bounce, sky and the glowing surfaces). The weapons factory's bake is
// dark against its lamps (eight near-white lamps of 0.9 at 2..8 m): they alone sent 0.86x its bake, with Relit world on the
// room's new light was 1.55x its bake and nearly every pixel of its pale walls hit the apply's roll-off (rt_relight_finish
// .glsl), so it read flat and pale at 1.76x today's frame mean at any glowing-surface gain (td-5d798a, td-770ed1). The light
// the level lights send to a pixel (its unshadowed luminance) is at most RELIT_LEVEL_BAKE x the pixel's bake (luminance,
// floored at RELIT_BAKE_FLOOR): the bake holds where the lamps were meant to light and how much, the traced shadows and pools
// stay below it. OPENW3D_RELIT_LEVEL_BAKE (0 = no bound, up to 16) overrides it, read when the relight pipelines are made
// (specialization constant). Relit world off: no bound.
constexpr float RELIT_LEVEL_BAKE = 0.5f;

inline float Relit_Level_Bake(bool relit_world, const char *env)
{
	if (!relit_world) {
		return 0.0f;
	}
	float value = RELIT_LEVEL_BAKE;
	if (relit_detail::Env_Number(env, value)) {
		value = std::min(std::max(value, 0.0f), 16.0f);
	}
	return value;
}

// The factor on a pixel's level light (rt_relight.comp mirrors it): 'total' is the cell's lights' unshadowed luminance at the
// pixel, 'bake_luma' the pixel's bake luminance, 'bound' Relit_Level_Bake. min(bound x max(bake, RELIT_BAKE_FLOOR) / total, 1);
// 1 for bound <= 0, no light and non-finite inputs.
inline float Relit_Level_Light_Factor(float total, float bake_luma, float bound)
{
	if (!std::isfinite(total) || !std::isfinite(bake_luma) || !std::isfinite(bound) || !(bound > 0.0f) || !(total > 0.0f)) {
		return 1.0f;
	}
	return std::min(bound * std::max(bake_luma, RELIT_BAKE_FLOOR) / total, 1.0f);
}

// Lightmap fill (RT relight only; docs/RHI_DESIGN.md "Relit world: lightmap fill"). Lightmaps paint light the relight does not
// make again: the pools and corners of the Nod power plant, the lit shade at the foot of the Islands wall. On a lightmapped
// pixel the new light (gain applied, after the denoiser) is raised to RELIT_LIGHTMAP_FILL_SHARE x the pixel's bake where it is darker, but to no more than
// this luminance: dim pools and deep shade come back, while a traced shadow on a brightly baked wall stays far below the
// sunlit part. Vertex-baked pixels (PrelitMode 0) get none. OPENW3D_RELIT_LIGHTMAP_FILL (0 = none, up to 4) overrides it.
// Measured on rd_day_soldier_shade (unit contrast 0.62 with Relit world off): cap 0 gives 0.27, 0.25 0.33, 0.4 0.56, 0.5 and 0.6
// 0.61 (the wall there is at its bake); the share's 5 % bring it to today's.
constexpr float RELIT_LIGHTMAP_FILL = 0.5f;
constexpr float RELIT_LIGHTMAP_FILL_SHARE = 1.05f;
// At night the walls are lit by lamps, and units read dark against them (rd_night_tank_shade: unit contrast 0.25 with Relit world
// off; cap 0.32 leaves the walls at the tank's own brightness, 0.03, 0.5 gives 0.24, 0.7 0.31), so more of the lightmap is kept.
constexpr float RELIT_LIGHTMAP_FILL_NIGHT = 0.7f;

inline float Relit_Lightmap_Fill_Cap(bool relit_world, bool night, const char *env)
{
	if (!relit_world) {
		return 0.0f;
	}
	float value = night ? RELIT_LIGHTMAP_FILL_NIGHT : RELIT_LIGHTMAP_FILL;
	if (relit_detail::Env_Number(env, value)) {
		value = std::min(std::max(value, 0.0f), 4.0f);
	}
	return value;
}

// The new light with the fill (rt_relight_apply.comp mirrors it): what is missing to min(share x bake, cap) in luminance is added in the
// bake's colour. Unchanged for cap <= 0, light that is bright enough and non-finite inputs.
inline RelitRgb Relit_Lightmap_Fill(RelitRgb light, RelitRgb bake, float cap)
{
	const float bake_luma = Relit_Luma(bake), missing = std::min(bake_luma * RELIT_LIGHTMAP_FILL_SHARE, cap) - Relit_Luma(light);
	if (!std::isfinite(bake_luma) || !(cap > 0.0f) || !(bake_luma > 0.0f) || !(missing > 0.0f) || !std::isfinite(missing)) {
		return light;
	}
	const float k = missing / bake_luma;
	return { light.r + bake.r * k, light.g + bake.g * k, light.b + bake.b * k };
}

// In Relit world the baked light image's alpha carries the surface detail factor (0..2 in steps of 1/127, so 1 is exact) and the texture's
// saturation (0..1, 7 steps of its square root, finer near grey where the limit is tight) as one integer up to 2047, exact in a half float (rt_relight.comp writes it,
// rt_relight_apply.comp reads it). NaN detail packs as 1, NaN saturation as 1 (unknown: no chroma limit).
// A lightmapped pixel's (Relit_Lightmap_Fill) is stored as -1 - the integer, exact as well.
inline float Relit_Pack_Detail(float detail, float saturation, bool lightmapped = false)
{
	const float d = std::min(std::max(relit_detail::Finite_Or(detail, 1.0f), 0.0f), 2.0f);
	const float s = std::min(std::max(relit_detail::Finite_Or(saturation, 1.0f), 0.0f), 1.0f);
	const float packed = std::round(d * 127.0f) * 8.0f + std::round(std::sqrt(s) * 7.0f);
	return lightmapped ? -1.0f - packed : packed;
}

inline void Relit_Unpack_Detail(float packed, float &detail, float &saturation, bool &lightmapped)
{
	lightmapped = packed < 0.0f;
	packed = lightmapped ? -1.0f - packed : packed;
	const float q = std::floor(packed / 8.0f);
	detail = q / 127.0f;
	const float root = (packed - q * 8.0f) / 7.0f;
	saturation = root * root;
}

// Which bake a prelit draw multiplies (plan Task 4, docs/RHI_DESIGN.md "Relit world: lightmapped draws as relight receivers"):
//   VERTEX    lighting off, stage 0 = texture x vertex colour (or the vertex colour alone): the bake is the interpolated
//             vertex colour (today's relight receivers, PrelitMode 0).
//   LIGHTMAP  lighting on (prelit, not dynamic), stage 0 = texture x lit diffuse, stage 1 = texture x current: stage 0's
//             texture is the lightmap (times the lit material's colour, Relit_Lit_Bake_Scale) and stage 1's the albedo, on
//             UV set albedo_uv (PrelitMode 2 as the game draws it: e.g. mgref_int_n+\0.tga x wp_wall01.tga on UV set 1).
//             Also level meshes drawn lit whose lit colour is the vertex colour alone (Relit_Lit_Vertex_Is_Bake, Relit world
//             only): C&C_Glacier_Flying's meshes are not prelit but carry their light in the vertex colours that way.
//   NONE      anything else: dynamically lit, self-lit (lamps, screens), lit with one texture, generated coordinates.
//   LIGHTMAP_PASS  the multi-pass lightmap mode (PrelitMode 1): a base pass of the albedo x lit material (Relit_Multi_Pass_Base)
//             whose lightmap a later blended pass multiplies in (Relit_Lightmap_Pass). That pass is not in the RT scene; the
//             device matches it to the base draw by geometry and transform and records the lightmap on the base instance.
enum class RelitBake
{
	NONE,
	VERTEX,
	LIGHTMAP,
	LIGHTMAP_PASS,
};

// A draw's texture stages as the device has them (D3D8 values; no D3D headers here).
struct RelitDrawStages
{
	uint32_t op[2];			// D3DTSS_COLOROP
	uint32_t arg1[2], arg2[2];	// D3DTSS_COLORARG1/2 (modifier bits are masked off)
	bool texture[2];		// a texture is bound
	uint32_t texcoord[2];	// D3DTSS_TEXCOORDINDEX (bits 16+: generated coordinates)
	bool lighting;			// D3DRS_LIGHTING
	bool vertex_color;		// the vertices have diffuse colours
	bool dynamic;			// lit at run time (RhiDrawLighting::DYNAMIC or a skin), not prelit
	bool self_lit;			// a self-lit picture on either stage (lamps, screens, lit windows)
	bool material_from_vertex;	// lighting on and a material colour taken from the vertex colours (COLORVERTEX + *SOURCE COLOR1)
	bool lit_vertex_bake;	// lighting on, but the lit colour is the vertex colour alone (Relit_Lit_Vertex_Is_Bake): a vertex bake
};

struct RelitBakeSource
{
	RelitBake kind;
	uint32_t albedo_uv;		// LIGHTMAP: the albedo's (stage 1's) UV set
};

namespace relit_detail {

constexpr uint32_t D3D_TOP_DISABLE = 1, D3D_TOP_SELECTARG1 = 2, D3D_TOP_SELECTARG2 = 3, D3D_TOP_MODULATE = 4;
constexpr uint32_t D3D_TA_DIFFUSE = 0, D3D_TA_CURRENT = 1, D3D_TA_TEXTURE = 2, D3D_TA_SELECTMASK = 0xF;

constexpr bool Modulates(uint32_t op, uint32_t arg1, uint32_t arg2, uint32_t a, uint32_t b)
{
	arg1 &= D3D_TA_SELECTMASK;
	arg2 &= D3D_TA_SELECTMASK;
	return op == D3D_TOP_MODULATE && ((arg1 == a && arg2 == b) || (arg1 == b && arg2 == a));
}

} // namespace relit_detail

// OPENW3D_RELIT_DEBUG (nullptr = not set): what relit pixels show, 0 the picture, 1 the albedo, 2 the new light x gain and
// 3 the bake (both half scale). Read apart from the RT setup, which does not run without ray tracing: the probe path
// (ffp.frag Relit_Probe_Pixel) has the views too.
inline int Relit_Debug_View(const char *env)
{
	float value = 0.0f;
	return relit_detail::Env_Number(env, value) ? int(std::min(std::max(value, 0.0f), 3.0f)) : 0;
}

// The light pass after the relight (rt_dynlight.comp: glowing surfaces, flashes) adds albedo x light to every pixel. Over a
// debug view of the relight that paints a lamp-lit room back in as in the normal picture: the Hourglass power plants, whose
// only light is a glowing lamp, looked not relit at all (docs/RHI_DESIGN.md "Relit world: the debug views and the
// glowing-surface light"). On relit pixels the pass does this instead; the values are its push constant sun.z.
enum class RelitDebugGlow { NORMAL = 0, NONE = 1, LIGHT = 2 };	// as always; nothing; its light alone (half scale, no albedo)

// relit_debug: OPENW3D_RELIT_DEBUG (counts while Relit world lights the world, relit_world); relight_debug:
// OPENW3D_RT_RELIGHT_DEBUG. The first wins, as in rt_relight_apply.comp. The new-light views show the pass's light too.
constexpr RelitDebugGlow Relit_Debug_Glow(bool relit_world, int relit_debug, int relight_debug)
{
	if (relit_world && relit_debug > 0) {
		return relit_debug == 2 ? RelitDebugGlow::LIGHT : RelitDebugGlow::NONE;
	}
	if (relight_debug > 0) {
		return relight_debug == 1 ? RelitDebugGlow::LIGHT : RelitDebugGlow::NONE;
	}
	return RelitDebugGlow::NORMAL;
}

// Stage 0 of a prelit draw that the level relight rescales in vertex mode: texture x vertex colour, or the vertex colour
// alone (vk_raytrace.cpp record.Relight; also what OPENW3D_RELIT_LOG reports).
constexpr bool Relit_Stage0_Is_Bake(uint32_t op, uint32_t arg1, uint32_t arg2)
{
	using namespace relit_detail;
	return Modulates(op, arg1, arg2, D3D_TA_TEXTURE, D3D_TA_DIFFUSE) ||
		(op == D3D_TOP_SELECTARG2 && (arg2 & D3D_TA_SELECTMASK) == D3D_TA_DIFFUSE) ||
		(op == D3D_TOP_SELECTARG1 && (arg1 & D3D_TA_SELECTMASK) == D3D_TA_DIFFUSE);
}

constexpr RelitBakeSource Relit_Bake_Source(const RelitDrawStages &s)
{
	using namespace relit_detail;
	if (s.self_lit || (s.dynamic && !s.lit_vertex_bake)) {
		return { RelitBake::NONE, 0 };
	}
	if (!s.lighting || s.lit_vertex_bake) {
		const bool vertex = s.vertex_color && Relit_Stage0_Is_Bake(s.op[0], s.arg1[0], s.arg2[0]);
		return { vertex ? RelitBake::VERTEX : RelitBake::NONE, 0 };
	}
	if (s.material_from_vertex || !s.texture[0] || !s.texture[1] || (s.texcoord[1] >> 16) != 0 ||
		!Modulates(s.op[0], s.arg1[0], s.arg2[0], D3D_TA_TEXTURE, D3D_TA_DIFFUSE) ||
		!Modulates(s.op[1], s.arg1[1], s.arg2[1], D3D_TA_TEXTURE, D3D_TA_CURRENT)) {
		return { RelitBake::NONE, 0 };
	}
	return { RelitBake::LIGHTMAP, s.texcoord[1] & 0xFFFF };
}

// Is a draw with lighting on (D3DRS_LIGHTING) a prelit receiver of the sun shadow maps (vk_shadowmap.cpp Shadow_Receiver_Flags),
// which the probe path without RT relights in the draw itself? A lit vertex bake (RelitDrawStages lit_vertex_bake), and a lightmapped draw
// (PrelitMode 2) while the probe path runs: its light is the lightmap, not the FFP's lights. Off the probe path lightmapped
// draws stay as they are without Relit world. The multi-pass mode's (PrelitMode 1) base pass is none: its lightmap pass is
// relit instead (Relit_Probe_Pass_Factor).
constexpr bool Relit_Lit_Draw_Is_Prelit_Receiver(bool lit_vertex_bake, RelitBake bake, bool probe_path)
{
	return lit_vertex_bake || (bake == RelitBake::LIGHTMAP && probe_path);
}

// The picture (stage 1) of a lightmapped draw, a self-lit one's too: those are no receivers (Relit_Bake_Source says NONE), but
// the RT passes that meet them (rt_dynlight.comp's lamps and flashes, reflections, bounces) still need their picture instead of
// the lightmap in stage 0. The MCT housings (mct_*) are such draws. NONE if the draw is not lightmapped that way.
constexpr RelitBakeSource Relit_Lightmap_Picture(RelitDrawStages s)
{
	s.self_lit = false;
	const RelitBakeSource source = Relit_Bake_Source(s);
	return source.kind == RelitBake::LIGHTMAP ? source : RelitBakeSource{ RelitBake::NONE, 0 };
}

// The stage that holds a prelit draw's picture, whose name says whether the surface is a lamp (rhi_glow.h Rhi_Surface_Glows): 1
// when stage 1 multiplies a second texture in (PrelitMode 2: stage 0 the lightmap), else 0. Unlike Relit_Bake_Source also for
// self-lit pictures: a lightmapped lamp is no receiver, but it is a lamp.
constexpr int Relit_Glow_Picture_Stage(const RelitDrawStages &s)
{
	using namespace relit_detail;
	return !s.dynamic && s.texture[0] && s.texture[1] && Modulates(s.op[1], s.arg1[1], s.arg2[1], D3D_TA_TEXTURE, D3D_TA_CURRENT) ? 1 : 0;
}

// Does the relight take a lightmapped draw as a receiver? In Relit world only, and no self-lit draws. The others keep their
// picture in the RT scene all the same (RT_MATERIAL_LIGHTMAP without RT_MATERIAL_RELIGHT).
constexpr bool Relit_Lightmap_Relights(bool relit_world, bool self_lit)
{
	return relit_world && !self_lit;
}

// Does a draw keep its painted light because it is a console's casing (desk, MCT: a small mesh, not a room's walls, that
// also has a self-lit panel)? Only without Relit world: there the walls and floor next to it get the new light alone, and
// a casing with its bake plus the glowing-surface light on top stands out (only the panels are self-lit).
constexpr float RELIT_CASING_SIZE = 10.0f;	// m, diagonal of the mesh's box
constexpr bool Relit_Casing_Keeps_Bake(bool relit_world, bool has_panel, float size_squared)
{
	return !relit_world && has_panel && size_squared < RELIT_CASING_SIZE * RELIT_CASING_SIZE;
}

// What decides whether a lit draw's colour is its vertex colour alone (D3D8 values; no D3D headers here).
struct RelitLitVertexState
{
	bool lighting;				// D3DRS_LIGHTING
	bool level;					// static level geometry (SetDrawLevel, not a skin's or dynamic vertex buffer)
	bool vertex_color;			// the vertices have diffuse colours
	bool color_vertex;			// D3DRS_COLORVERTEX
	uint32_t ambient_source;	// D3DRS_AMBIENTMATERIALSOURCE (D3DMCS_COLOR1 = 1)
	uint32_t emissive_source;	// D3DRS_EMISSIVEMATERIALSOURCE
	RelitRgb emissive;			// the material's emissive colour
	RelitRgb global_ambient;	// D3DRS_AMBIENT
	int lights;					// lights enabled
};

// A level mesh drawn lit whose FFP colour is its vertex colour and nothing else: emissive + ambient source x (global ambient +
// the lights' ambient) + diffuse source x the lights' diffuse, with no light enabled, no emissive and the ambient taken from
// the vertex colour under a white (or brighter: clamped) global ambient. C&C_Glacier_Flying draws its level that way (not
// prelit, COLORVERTEX, ambient and diffuse from COLOR1, global ambient 00ffffff, no lights): the vertex colour is its bake,
// as for an unlit prelit draw, so Relit world takes it as a vertex bake. Non-finite colours say no.
inline bool Relit_Lit_Vertex_Is_Bake(const RelitLitVertexState &s)
{
	constexpr uint32_t D3D_MCS_COLOR1 = 1;
	const auto black = [](const RelitRgb &c) {
		return std::isfinite(c.r) && std::isfinite(c.g) && std::isfinite(c.b) && std::max(std::max(c.r, c.g), c.b) < 1e-3f;
	};
	const auto white = [](const RelitRgb &c) {
		return std::isfinite(c.r) && std::isfinite(c.g) && std::isfinite(c.b) && std::min(std::min(c.r, c.g), c.b) > 1.0f - 1e-3f;
	};
	return s.lighting && s.level && s.vertex_color && s.color_vertex && s.ambient_source == D3D_MCS_COLOR1 &&
		s.emissive_source != D3D_MCS_COLOR1 && s.lights == 0 && black(s.emissive) && white(s.global_ambient);
}

// The base pass of PrelitMode 1 (multi-pass lightmaps) as the game draws it: lighting on (prelit, not dynamic, no material
// colour from the vertex colours), stage 0 = albedo texture x lit diffuse on plain coordinates, stage 1 off, the vertices with
// two UV sets (texcoord_count), of which the albedo takes one and the lightmap pass the other (lightmap_uv), or three: terrain
// with a second picture blended over the first (its own set), the lightmap on the last. With one set there is nothing for the
// lightmap. Not relit unless lightmap passes on that set cover the draw (Relit_Split_Lightmaps).
struct RelitMultiPassBase
{
	bool ok;
	uint32_t lightmap_uv;	// the UV set the lightmap pass is expected on
};

constexpr RelitMultiPassBase Relit_Multi_Pass_Base(const RelitDrawStages &s, uint32_t texcoord_count)
{
	using namespace relit_detail;
	const uint32_t set = s.texcoord[0] & 0xFFFF;
	if (s.dynamic || s.self_lit || !s.lighting || s.material_from_vertex || !s.texture[0] || texcoord_count < 2 || texcoord_count > 3 ||
		(s.texcoord[0] >> 16) != 0 || set > 1 || (s.texture[1] && s.op[1] != D3D_TOP_DISABLE) ||
		!Modulates(s.op[0], s.arg1[0], s.arg2[0], D3D_TA_TEXTURE, D3D_TA_DIFFUSE)) {
		return { false, 0 };
	}
	return { true, texcoord_count == 3 ? 2 : 1 - set };
}

// A later pass of a multi-pass material as the device sees it (D3D8 values).
struct RelitPassStates
{
	bool blend;					// D3DRS_ALPHABLENDENABLE
	uint32_t src_blend, dst_blend;	// D3DRS_SRCBLEND / DESTBLEND
	bool zwrite;				// D3DRS_ZWRITEENABLE
	uint32_t op, arg1, arg2;	// stage 0 D3DTSS_COLOROP / COLORARG1 / COLORARG2
	bool texture;				// a texture on stage 0
	uint32_t texcoord;			// stage 0 D3DTSS_TEXCOORDINDEX (bits 16+: generated coordinates)
	bool transformed;			// stage 0 D3DTSS_TEXTURETRANSFORMFLAGS set
	uint32_t op1;				// stage 1 D3DTSS_COLOROP
	bool lighting;				// D3DRS_LIGHTING
	bool material_from_vertex;	// lighting on and a material colour taken from the vertex colours
	bool self_lit;				// stage 0's picture is self-lit
};

struct RelitLightmapPass
{
	bool ok;
	uint32_t uv;		// the lightmap's UV set
	float scale;		// 2 for DESTCOLOR x SRCCOLOR (2x modulate), else 1
	bool lit_modulate;	// the pass draws texture x lit diffuse: the bake is also x its own lit colour (Relit_Lit_Bake_Scale)
};

// A multiplicative later pass that draws a lightmap over the base pass (PrelitMode 1, e.g. mgref_int_n+\0.tga with ZERO /
// SRCCOLOR, no depth write, stage 0 SELECTARG1 TEXTURE on UV set 1): the framebuffer is multiplied by the texture (x its lit
// colour for texture x diffuse, x 2 for 2x modulate). Additive and alpha blends (glows, decals), depth-writing passes,
// generated or transformed coordinates, a second stage and self-lit pictures are not lightmaps.
constexpr RelitLightmapPass Relit_Lightmap_Pass(const RelitPassStates &p)
{
	using namespace relit_detail;
	constexpr uint32_t ZERO = 1, SRCCOLOR = 3, DESTCOLOR = 9;
	float scale = 0.0f;
	if (p.src_blend == ZERO && p.dst_blend == SRCCOLOR) {
		scale = 1.0f;
	} else if (p.src_blend == DESTCOLOR && p.dst_blend == ZERO) {
		scale = 1.0f;
	} else if (p.src_blend == DESTCOLOR && p.dst_blend == SRCCOLOR) {
		scale = 2.0f;
	}
	const uint32_t arg1 = p.arg1 & D3D_TA_SELECTMASK, arg2 = p.arg2 & D3D_TA_SELECTMASK;
	const bool select = (p.op == D3D_TOP_SELECTARG1 && arg1 == D3D_TA_TEXTURE) || (p.op == D3D_TOP_SELECTARG2 && arg2 == D3D_TA_TEXTURE);
	const bool lit_modulate = p.lighting && !p.material_from_vertex && Modulates(p.op, p.arg1, p.arg2, D3D_TA_TEXTURE, D3D_TA_DIFFUSE);
	if (!p.blend || p.zwrite || scale == 0.0f || !p.texture || p.self_lit || (p.texcoord >> 16) != 0 || p.transformed ||
		p.op1 != D3D_TOP_DISABLE || !(select || lit_modulate)) {
		return { false, 0, 1.0f, false };
	}
	return { true, p.texcoord & 0xFFFF, scale, lit_modulate };
}

// A triangle by its vertices' places in the vertex buffer, sorted: the passes of a mesh draw the same polygons from their own
// index ranges.
struct RelitTriangle
{
	uint32_t v[3];
	constexpr bool operator==(const RelitTriangle &o) const { return v[0] == o.v[0] && v[1] == o.v[1] && v[2] == o.v[2]; }
	constexpr bool operator<(const RelitTriangle &o) const
	{
		return v[0] != o.v[0] ? v[0] < o.v[0] : v[1] != o.v[1] ? v[1] < o.v[1] : v[2] < o.v[2];
	}
	constexpr bool Degenerate() const { return v[0] == v[1] || v[1] == v[2]; }
};

constexpr RelitTriangle Relit_Triangle(uint32_t a, uint32_t b, uint32_t c)
{
	const uint32_t low = std::min(std::min(a, b), c), high = std::max(std::max(a, b), c);
	return { { low, std::max(std::min(a, b), std::min(std::max(a, b), c)), high } };
}

// Whether two draws' vertex ranges in the same buffer share a vertex. Every mesh has its own range there, so with the same
// transform they are passes of one mesh.
constexpr bool Relit_Ranges_Meet(uint32_t first_a, uint32_t count_a, uint32_t first_b, uint32_t count_b)
{
	return first_a < uint64_t(first_b) + count_b && first_b < uint64_t(first_a) + count_a;
}

// Which of a mesh's lightmap passes multiplies each triangle of a base pass. The renderer sorts a mesh's polygons by texture in
// every pass, so a ground texture's draw takes several lightmaps (C&C_Field's terrain: l03_wetdrt.tga under mp_field+\14, 15 and
// 16) and a lightmap lies over several pictures. False (pass_of then holds nothing useful) unless exactly one pass covers every
// triangle: elsewhere the bake is unknown. Degenerate triangles show nothing and take pass 0.
inline bool Relit_Split_Lightmaps(const std::vector<RelitTriangle> &base, const std::vector<const std::vector<RelitTriangle> *> &passes,
	std::vector<uint16_t> &pass_of)
{
	constexpr uint16_t NONE = 0xFFFF;
	pass_of.assign(base.size(), NONE);
	if (base.empty() || passes.empty() || passes.size() >= NONE) {
		return false;
	}
	std::map<RelitTriangle, uint16_t> cover;		// the base's triangles and the pass over each
	for (const RelitTriangle &t : base) {
		cover.emplace(t, NONE);
	}
	for (size_t p = 0; p < passes.size(); ++p) {
		for (const RelitTriangle &t : *passes[p]) {
			auto found = t.Degenerate() ? cover.end() : cover.find(t);
			if (found == cover.end()) {
				continue;
			}
			if (found->second != NONE && found->second != uint16_t(p)) {
				return false;
			}
			found->second = uint16_t(p);
		}
	}
	for (size_t i = 0; i < base.size(); ++i) {
		pass_of[i] = base[i].Degenerate() ? uint16_t(0) : cover.find(base[i])->second;
		if (pass_of[i] == NONE) {
			return false;
		}
	}
	return true;
}

// Whether a draw blended over a mesh lies on its base passes alone: every triangle is one of theirs. Then it is a further picture
// of the same surface (Islands' sand over grass) and takes the surface's new light. Glass in the same mesh has its own triangles.
inline bool Relit_Layer_On_Bases(const std::vector<RelitTriangle> &layer, const std::vector<const std::vector<RelitTriangle> *> &bases)
{
	std::set<RelitTriangle> ground;
	for (const std::vector<RelitTriangle> *base : bases) {
		ground.insert(base->begin(), base->end());
	}
	return !layer.empty() && !ground.empty() &&
		std::all_of(layer.begin(), layer.end(), [&](const RelitTriangle &t) { return t.Degenerate() || ground.count(t) != 0; });
}

// The colour the FFP gives a lit draw without vertex colours apart from its lights' diffuse: emissive + material ambient x
// (global ambient + the enabled lights' ambient), clamped to 0..1 per channel as the FFP clamps it. A lightmapped draw's
// bake is its lightmap texel times this. Non-finite channels count as 0; an all-black result (the light would then have
// to come from the lights' diffuse, which this cannot know) gives 1: the lightmap alone.
inline RelitRgb Relit_Lit_Bake_Scale(RelitRgb emissive, RelitRgb global_ambient, RelitRgb material_ambient, RelitRgb lights_ambient)
{
	const auto channel = [](float e, float g, float m, float l) {
		const float value = relit_detail::Finite_Or(e, 0.0f) + relit_detail::Finite_Or(m, 0.0f) * (relit_detail::Finite_Or(g, 0.0f) + relit_detail::Finite_Or(l, 0.0f));
		return std::min(std::max(relit_detail::Finite_Or(value, 0.0f), 0.0f), 1.0f);
	};
	const RelitRgb scale = { channel(emissive.r, global_ambient.r, material_ambient.r, lights_ambient.r),
		channel(emissive.g, global_ambient.g, material_ambient.g, lights_ambient.g),
		channel(emissive.b, global_ambient.b, material_ambient.b, lights_ambient.b) };
	if (std::max(std::max(scale.r, scale.g), scale.b) < 1e-3f) {
		return { 1.0f, 1.0f, 1.0f };
	}
	return scale;
}

// Rooms by day on the probe path (non-RT; docs/RHI_DESIGN.md "Relit world: rooms by day"). The night rule above kept the rooms of
// the night maps at today's brightness; by day nothing did, and the same buildings came out 1.5..2.2x on C&C_Mesa, Canyon,
// Volcano, Walls_Flying and Complex: W3D level lights plus ceiling lamps bring 0.35..0.95 there, and how much of a lamp a wall gets
// depends on where the probe grid falls (the same power plant wall: 0.34 on Volcano, 0.52 on Walls_Flying), so no gain fits.
// By day the probe light of a pixel in a room is therefore at most RELIT_ROOM_PROBE_BAKE x and at least
// RELIT_ROOM_PROBE_FLOOR x its bake (luminance; the gap in the bake's colour), the rule of Relit_Night_Probe_Bake and Floor.
// A room is where the probes see no sky (RhiLightProbe::Open, share of all rays): measured 0..0.05 in rooms, about 0.1 at the
// airstrip's windows, 0.2..0.5 outdoors. Outdoors by day stays unbounded: sun shade there is the sky's.
// OPENW3D_RELIT_ROOM_BAKE (0 = no rule by day) and OPENW3D_RELIT_ROOM_FLOOR (0..1) override them, read once.
constexpr float RELIT_ROOM_PROBE_BAKE = 1.15f;
constexpr float RELIT_ROOM_PROBE_FLOOR = 0.85f;
constexpr float RELIT_ROOM_OPEN_LOW = 0.08f;
constexpr float RELIT_ROOM_OPEN_HIGH = 0.2f;

inline float Relit_Room_Probe_Bake(const char *env)
{
	float value = RELIT_ROOM_PROBE_BAKE;
	return relit_detail::Env_Number(env, value) ? std::min(std::max(value, 0.0f), RELIT_NIGHT_SKY_BAKE_MAX) : RELIT_ROOM_PROBE_BAKE;
}

inline float Relit_Room_Probe_Floor(const char *env)
{
	float value = RELIT_ROOM_PROBE_FLOOR;
	return relit_detail::Env_Number(env, value) ? std::min(std::max(value, 0.0f), 1.0f) : RELIT_ROOM_PROBE_FLOOR;
}

// How much of a room a place with this open share is: 1 up to RELIT_ROOM_OPEN_LOW, 0 from RELIT_ROOM_OPEN_HIGH, smooth between;
// not finite counts as outdoors.
inline float Relit_Room_Share(float open)
{
	if (!std::isfinite(open)) {
		return 0.0f;
	}
	const float t = std::min(std::max((open - RELIT_ROOM_OPEN_LOW) / (RELIT_ROOM_OPEN_HIGH - RELIT_ROOM_OPEN_LOW), 0.0f), 1.0f);
	return 1.0f - t * t * (3.0f - 2.0f * t);
}

// Non-RT Relit world (plan Task 9, docs/RHI_DESIGN.md "Relit world: non-RT shading from probes"): a prelit pixel lit by the
// sun through the shadow maps and by the level's irradiance probes (rhi_light_probes.h). ffp.frag (Relit_Probe_Shade there)
// mirrors this line by line; a change here goes there too.
struct RelitProbePixel
{
	RelitRgb scene;				// the pixel as the texture stages made it (texture x bake)
	RelitRgb bake;				// what they multiplied in: the vertex colour, or the lightmap stage's result
	float texture_saturation;	// the albedo texture's own saturation (Relit_Chroma_Clamp)
	RelitRgb sun;				// sun or moon colour in engine light units (SetSunColor)
	float n_dot_l;				// surface normal . direction towards the sun
	float sun_visible;			// the shadow maps' lit fraction: 0 shadowed .. 1 in the sun
	RelitRgb probe;				// probe irradiance at the pixel (engine units, no sun)
	RelitRgb tint;				// Relit_Night_Tint (1 by day)
	float gain;					// Relit_World_Gain of the level
	float blend;				// Relit_World_Blend of the level
	float prelit_shadow;		// today's shadow factor of the pixel (Shadow_Prelit_Factor, faded): the blend's bake side only
	float moon = 1.0f;			// the direct sun term's strength (Relit_Night_Probe_Moon at night, 1 by day)
	float probe_bound = 0.0f;	// the probe light at most this x the bake (Relit_Night_Probe_Bake at night, 0 = no bound)
	float probe_floor = 0.0f;	// the probe light at least this x the bake, the gap in the bake's colour (Relit_Night_Probe_Floor at night)
	bool rooms_only = false;	// by day: bound and floor count by Relit_Room_Share(open) (Relit_Room_Probe_Bake / Floor), else everywhere
	float open = 1.0f;			// the probes' open share at the pixel (Light_Probes_Irradiance)
	float probe_keep = 1.0f;	// the least share of the probe light left when the moon the bake holds is taken off it (Relit_Night_Probe_Keep at night, 1 = nothing taken off)
	float sun_blocked = 0.0f;	// how much of the sun the shadow maps take off the bake here (Shadow_Prelit_Blocked): 0 under a roof, whose bake never held it
};

// The new light of a probe-shaded pixel: (sun x N.L x visibility x moon x tint + (probe x bound factor + bake x fill) x rest) x gain,
// rest what is left of the probe light without the moon its bake holds (luminance), at least probe_keep. The bake holds the
// moon where the pixel sees it or an outdoor shadow blocks it (sun_visible + sun_blocked), not in rooms;
// the bound factor Relit_Night_Sky_Factor(bake, probe, probe_bound) in luminance (1 with no bound), the fill what lifts the
// bounded probe light to probe_floor x the bake (luminance, 0 with no floor). Only the moon takes the night tint: the probes'
// sky was tinted in the bake (Relit_Probe_Bake_Sky), their level lights and glowing surfaces keep their colour; the fill is
// the bake's lamp light the probes missed, so it keeps the bake's colour too (lamps stay warm, as on RT). By day (rooms_only)
// bound and floor fade out by Relit_Room_Share where the probes see the sky. Non-finite inputs count as 0 (gain, moon and
// visibility as 1).
inline RelitRgb Relit_Probe_Light(const RelitProbePixel &p)
{
	using relit_detail::Finite_Or;
	const float facing = std::max(Finite_Or(p.n_dot_l, 0.0f), 0.0f) * std::max(Finite_Or(p.moon, 1.0f), 0.0f);
	const float visible = std::min(std::max(Finite_Or(p.sun_visible, 1.0f), 0.0f), 1.0f);
	const float gain = std::min(std::max(Finite_Or(p.gain, 1.0f), RELIT_GAIN_MIN), RELIT_GAIN_MAX);
	const RelitRgb probe = { std::max(Finite_Or(p.probe.r, 0.0f), 0.0f), std::max(Finite_Or(p.probe.g, 0.0f), 0.0f),
		std::max(Finite_Or(p.probe.b, 0.0f), 0.0f) };
	const RelitRgb bake = { Finite_Or(p.bake.r, 0.0f), Finite_Or(p.bake.g, 0.0f), Finite_Or(p.bake.b, 0.0f) };
	const float bake_luma = std::max(Relit_Luma(bake), 0.0f);
	const float share = p.rooms_only ? Relit_Room_Share(p.open) : 1.0f;
	const float bound = 1.0f + (Relit_Night_Sky_Factor(bake_luma, Relit_Luma(probe), Finite_Or(p.probe_bound, 0.0f)) - 1.0f) * share;
	const float gap = std::max(std::min(std::max(Finite_Or(p.probe_floor, 0.0f), 0.0f), 1.0f) * share * bake_luma - Relit_Luma(probe) * bound, 0.0f);
	const float fill = bake_luma > 1e-6f ? gap / bake_luma : 0.0f;
	const auto direct = [&](float sun, float tint) { return std::max(Finite_Or(sun, 0.0f), 0.0f) * std::max(Finite_Or(tint, 1.0f), 0.0f) * facing; };
	const RelitRgb sun = { direct(p.sun.r, p.tint.r), direct(p.sun.g, p.tint.g), direct(p.sun.b, p.tint.b) };
	const auto filled = [&](float probe_c, float bake_c) { return probe_c * bound + std::max(bake_c, 0.0f) * fill; };
	const RelitRgb rest_light = { filled(probe.r, bake.r), filled(probe.g, bake.g), filled(probe.b, bake.b) };
	const float held = std::min(visible + std::max(Finite_Or(p.sun_blocked, 0.0f), 0.0f), 1.0f);
	const float keep = std::min(std::max(Finite_Or(p.probe_keep, 1.0f), 0.0f), 1.0f);
	const float rest = std::max(1.0f - Relit_Luma(sun) * held / std::max(Relit_Luma(rest_light), 1e-4f), keep);
	return { (sun.r * visible + rest_light.r * rest) * gain, (sun.g * visible + rest_light.g * rest) * gain,
		(sun.b * visible + rest_light.b * rest) * gain };
}

// The roll-off of brightened pixels (rt_relight_finish.glsl rt_relight_finish_knee, without the reactive mask): above
// knee = max(today's brightness, knee_floor) the brightness the new light adds approaches knee + 0.35; all channels scale
// alike, so the hue stays. Non-finite inputs count as 0.
inline RelitRgb Relit_Knee_Rolloff(RelitRgb today, RelitRgb lit, float knee_floor)
{
	using relit_detail::Finite_Or;
	lit = { Finite_Or(lit.r, 0.0f), Finite_Or(lit.g, 0.0f), Finite_Or(lit.b, 0.0f) };
	const float before = Finite_Or(Relit_Luma({ Finite_Or(today.r, 0.0f), Finite_Or(today.g, 0.0f), Finite_Or(today.b, 0.0f) }), 0.0f);
	const float after = Relit_Luma(lit), knee = std::max(before, Finite_Or(knee_floor, 0.5f));
	if (after > knee) {
		const float scale = (knee + 0.35f * (1.0f - std::exp(-(after - knee) / 0.35f))) / after;
		lit = { lit.r * scale, lit.g * scale, lit.b * scale };
	}
	return lit;
}

// The pixel's colour: the Relit world colour (Relit_World_Light with Relit_Probe_Light) mixed with today's (scene x the prelit
// shadow factor) by the blend, then rolled off above the knee like the RT relight (rt_relight_apply.comp: knee floor 0.5 ..
// RELIT_KNEE by the blend; without it the L1 probes spread the many overhead lamps of the C&C_Field rooms onto the walls
// and wash them out, td-a4e495). The shadow maps shade only the sun term of the relit colour; the prelit share
// (Shadow_Prelit_Strength) is applied to today's side alone.
inline RelitRgb Relit_Probe_Shade(const RelitProbePixel &p)
{
	using relit_detail::Finite_Or;
	const RelitRgb relit = Relit_World_Light(p.scene, p.bake, Relit_Probe_Light(p), p.texture_saturation);
	const float shadow = Finite_Or(p.prelit_shadow, 1.0f);
	const float blend = std::min(std::max(Finite_Or(p.blend, 1.0f), 0.0f), 1.0f);
	const auto today = [&](float scene) { return Finite_Or(scene, 0.0f) * shadow; };
	const auto mix = [&](float scene, float relit_c) {
		const float t = today(scene);
		return t + (Finite_Or(relit_c, t) - t) * blend;
	};
	const RelitRgb mixed = { mix(p.scene.r, relit.r), mix(p.scene.g, relit.g), mix(p.scene.b, relit.b) };
	return Relit_Knee_Rolloff({ today(p.scene.r), today(p.scene.g), today(p.scene.b) }, mixed, 0.5f + (RELIT_KNEE - 0.5f) * blend);
}

// PrelitMode 1 on the probe path: the base pass (and a layer blended over it) is in the framebuffer without light, and a later
// pass multiplies the lightmap in. That pass is where the bake is known, so it is the one relit: it multiplies by the new light
// instead of the lightmap. Its colour is Relit_Probe_Shade's for a white picture, whose saturation needs no limit (nothing is
// divided: the framebuffer is the albedo). The roll-off above the knee needs the pixel's brightness, which the pass cannot read: it
// takes a wall of this albedo.
constexpr float RELIT_PASS_ALBEDO = 0.5f;

inline RelitRgb Relit_Probe_Pass_Factor(RelitProbePixel p)
{
	const RelitRgb bake = p.bake;
	p.scene = { bake.r * RELIT_PASS_ALBEDO, bake.g * RELIT_PASS_ALBEDO, bake.b * RELIT_PASS_ALBEDO };
	p.texture_saturation = 1.0f;
	const RelitRgb shaded = Relit_Probe_Shade(p);
	return { shaded.r / RELIT_PASS_ALBEDO, shaded.g / RELIT_PASS_ALBEDO, shaded.b / RELIT_PASS_ALBEDO };
}

} // namespace vkrhi
