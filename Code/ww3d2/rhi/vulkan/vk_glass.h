#pragma once

// Glass reflection (docs/RHI_DESIGN.md "Glass reflection", part of RhiEnhancement::MATERIALS). The generated material maps
// (setup/hd/hd_materials.py, HD version 22) flag glass texels in their alpha: every texel of a glass picture and the windows
// painted into vehicle atlases (GLASS_REGIONS); materials.txt carries each picture's glass share (seventh column). In
// ffp.frag those texels reflect the sky (horizon to zenith colour of the weather by the reflected direction's elevation,
// the ground below the horizon) with a Schlick Fresnel rise, show less of their picture where they reflect, and catch the
// sun in a sharp glint. Without RT and with it (the RT reflection pass knows only whole textures). This is the CPU reference
// of those terms and their constants. No Vulkan: the tests use it. Keep in step with the glass block in shaders/ffp.frag.
//
// Switch: OPENW3D_GLASS=0 off, another number scales the strength (1 = GLASS_STRENGTH); otherwise on with Materials.

#include "vk_materials.h"

#include <algorithm>
#include <cmath>
#include <cstdlib>

namespace vkrhi {

// Reflectance of glass at normal incidence (dielectric, n = 1.5).
constexpr float GLASS_F0 = 0.04f;
// The sky is far brighter than the lit surfaces its LDR colour stands beside (the weather's horizon and zenith colours are
// what the sky dome shows, about 0.3 to 0.7; a real daylight sky is 5 to 10 times a sunlit wall): this factor makes the 4 %
// head on read as a grey sheen of the sky over a dark window, as a windscreen looks in daylight. At 2.5 the GDI transport's
// cockpit windows in the Hourglass captures hardly changed (about 0.08 added); 6 adds about 0.15 head on and the cap at
// grazing view.
constexpr float GLASS_SKY_BRIGHTNESS = 6.0f;
// Below the horizon the glass reflects the ground: the horizon colour darkened, fading in over GLASS_GROUND_FADE of the
// reflected direction's downward component.
constexpr float GLASS_GROUND = 0.35f;
constexpr float GLASS_GROUND_FADE = 4.0f;
// Upper bound of what the sky adds per channel (a grazing windscreen against a bright sky turns into a bright sheet, not
// white).
constexpr float GLASS_MAX_ADDED = 0.85f;
// The sun's glint: GGX with this roughness floor (the glass panes are flat; below it the spot shrinks to sub-pixel
// sparkles at render resolution), capped at GLASS_MAX_GLINT times the sun colour (bright enough for the bloom).
constexpr float GLASS_MIN_ROUGHNESS = 0.08f;
constexpr float GLASS_MAX_GLINT = 2.0f;
// Default strength (scales reflection and glint).
constexpr float GLASS_STRENGTH = 1.0f;
// Pictures with less glass than this (materials.txt share) take no glass draw.
constexpr float GLASS_MIN_SHARE = 0.0005f;

// Whether a draw gets the glass reflection: Materials on, the glass switch on, and glass in its picture. Without the maps
// (no HD set, or one older than version 22, whose materials.txt has no glass column) the share is 0 and nothing changes.
inline bool Glass_Active(bool materials_on, bool glass_on, float glass_share)
{
	return materials_on && glass_on && glass_share >= GLASS_MIN_SHARE;
}

// The strength from OPENW3D_GLASS (0 off, a number the strength in units of GLASS_STRENGTH), else GLASS_STRENGTH.
inline float Glass_Strength(const char *env)
{
	if (env == nullptr || *env == 0) {
		return GLASS_STRENGTH;
	}
	return std::max(float(atof(env)), 0.0f) * GLASS_STRENGTH;
}

// Schlick Fresnel of glass at the angle with the view (n_dot_v 1 head on, 0 grazing).
inline float Glass_Fresnel(float n_dot_v)
{
	const float m = 1.0f - std::min(std::max(n_dot_v, 0.0f), 1.0f);
	return GLASS_F0 + (1.0f - GLASS_F0) * m * m * m * m * m;
}

// The colour (one channel) seen in the reflected direction of elevation up (its world z, -1..1): the horizon colour level,
// the zenith colour straight up (by the square root: most of the dome is near the zenith colour), the darker ground below.
inline float Glass_Sky(float up, float horizon, float zenith)
{
	if (up >= 0.0f) {
		const float t = std::sqrt(std::min(up, 1.0f));
		return horizon + (zenith - horizon) * t;
	}
	const float t = std::min(-up * GLASS_GROUND_FADE, 1.0f);
	return horizon + (horizon * GLASS_GROUND - horizon) * t;
}

// What the reflection adds (one channel): the sky colour seen, brightened, times Fresnel, times the gloss (1 - roughness)^2,
// times the glass flag, times how much of the sky the place sees (place: 1 outdoors, less where the baked or vertex light
// is dim), times the strength; capped.
inline float Glass_Reflection(float n_dot_v, float roughness, float glass, float sky, float place, float strength)
{
	const float r = std::min(std::max(roughness, 0.0f), 1.0f);
	const float gloss = (1.0f - r) * (1.0f - r);
	const float added = sky * GLASS_SKY_BRIGHTNESS * Glass_Fresnel(n_dot_v) * gloss * std::max(glass, 0.0f) *
		std::min(std::max(place, 0.0f), 1.0f) * std::max(strength, 0.0f);
	return std::min(std::max(added, 0.0f), GLASS_MAX_ADDED);
}

// The share of the picture that still shows (what the glass does not reflect).
inline float Glass_Transmit(float n_dot_v, float glass)
{
	return 1.0f - Glass_Fresnel(n_dot_v) * std::min(std::max(glass, 0.0f), 1.0f);
}

// The sun's glint (multiplies the sun colour): GGX of glass with the roughness floored, Fresnel at the view, times N.L,
// capped.
inline float Glass_Glint(float n_dot_h, float n_dot_l, float n_dot_v, float roughness)
{
	if (n_dot_l <= 0.0f || n_dot_v <= 0.0f) {
		return 0.0f;
	}
	const float s = Specular_Ggx(n_dot_h, n_dot_l, n_dot_v, std::max(roughness, GLASS_MIN_ROUGHNESS), Glass_Fresnel(n_dot_v)) * n_dot_l;
	return std::min(std::max(s, 0.0f), GLASS_MAX_GLINT);
}

} // namespace vkrhi
