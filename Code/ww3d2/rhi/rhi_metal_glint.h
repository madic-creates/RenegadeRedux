#pragma once

// Glinting bare metal at fresh bullet holes (RhiEnhancement::METAL_GLINT, MetalGlint, --metal-glint, OPENW3D_METAL_GLINT):
// a bullet in metal tears the paint off around the hole, and the bare metal there catches the light until it dulls. The
// renderer has no per-pixel roughness target, so this is a fake inside the trace pass (trace.frag, vk_traces.cpp): the
// mark's multiply factor is raised on the bare ring of the metal hole pictures (RhiTraceKind::METAL, METAL_2) by a
// broad sheen and a sun highlight on the picture's bent surface. Being a multiply, it keeps the light, shadow and colour
// of what is under it: no glint in a shadow. Only for the eye. Portable, no Vulkan; trace.frag mirrors these rules.

#include <algorithm>
#include <cmath>

constexpr float METAL_GLINT_FRESH = 40.0f;			// seconds a hole keeps its full shine
constexpr float METAL_GLINT_DULL = 150.0f;			// seconds after which it is gone (holes last 300 s)
constexpr float METAL_GLINT_SHEEN = 0.55f;			// brighter from every side
constexpr float METAL_GLINT_PEAK = 3.0f;			// the highlight's top, on top of the sheen
constexpr float METAL_GLINT_SHININESS = 28.0f;		// Blinn exponent: a broad lobe, scratched metal
constexpr float METAL_GLINT_MAX_GAIN = 4.0f;		// the multiply factor's top for metal holes (2 for every other mark)
constexpr float METAL_GLINT_MAX_STRENGTH = 3.0f;	// OPENW3D_METAL_GLINT_STRENGTH is clamped to 0..this

inline float Metal_Glint_Smoothstep(float a, float b, float x)
{
	const float t = std::min(std::max((x - a) / (b - a), 0.0f), 1.0f);
	return t * t * (3.0f - 2.0f * t);
}

// How fresh a hole is, 1 .. 0, by its age in seconds.
inline float Metal_Glint_Freshness(float age)
{
	return 1.0f - Metal_Glint_Smoothstep(METAL_GLINT_FRESH, METAL_GLINT_DULL, age);
}

// Where the picture shows bare metal: its colour factor (stored halved in the atlas: factor_half = factor / 2) is above
// the paint's (0.78) and far above the hole's (0.10); bare metal is about 1.42 (vk_tracetextures.cpp Metal).
inline float Metal_Glint_Bare(float factor_half, float cover)
{
	return Metal_Glint_Smoothstep(0.50f, 0.64f, factor_half) * std::min(std::max(cover, 0.0f), 1.0f);
}

// The light on bare metal on top of the mark's own factor: a sheen from every side and a highlight where the bent
// surface mirrors the light into the eye. n_dot_h: bent normal with the half vector; n_dot_l: flat normal with the light.
inline float Metal_Glint_Light(float n_dot_h, float n_dot_l)
{
	const float lit = Metal_Glint_Smoothstep(0.0f, 0.2f, n_dot_l);
	return METAL_GLINT_SHEEN * (0.4f + 0.6f * lit) + METAL_GLINT_PEAK * lit * std::pow(std::max(n_dot_h, 0.0f), METAL_GLINT_SHININESS);
}

// The factor the mark's result is multiplied with. strength: the switch times the strength setting (0 = off).
inline float Metal_Glint_Gain(float strength, float bare, float freshness, float light)
{
	return 1.0f + std::max(strength, 0.0f) * bare * freshness * light;
}

// The strength the device sends (extra.y): 0 with the option off, else the setting (default 1), clamped.
inline float Metal_Glint_Strength(bool on, float setting)
{
	if (!on || !(setting > 0.0f)) {
		return 0.0f;
	}
	return std::min(setting, METAL_GLINT_MAX_STRENGTH);
}
