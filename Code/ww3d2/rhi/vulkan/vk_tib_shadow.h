#pragma once

// Sun shadows of the tiberium crystals on their cracked soil (shaders/cracks.glsl Tib_Shadow, ffp.frag Cracked_Soil).
// The crystal clusters are made by the renderer (vk_grass.cpp, tiberium.vert) and are neither shadow-map casters nor in
// the RT scene, so the ground shader shades itself: each cluster in TibMap stands for a half ellipsoid on the ground
// (TIB_SHADOW_HEIGHT and TIB_SHADOW_RADIUS times its size), and a ray from the ground pixel towards the sun that passes
// through one is blocked. The same code runs with and without ray tracing. Only the soil's lit colour darkens; the glow
// of the cracks and the light pools at the feet is added after it and stays.
// The shader looks at the 3 x 3 cells of TibMap around a point TIB_SHADOW_AHEAD metres towards the sun, which holds every
// cluster whose centre is up to TIB_SHADOW_REACH metres towards the sun (cells of 1.9 m, centres jittered 0.2 .. 0.8 of a
// cell); shadows of clusters further away fade out before (a very low sun).
// Strength: TIB_SHADOW_STRENGTH by day (OPENW3D_TIB_SHADOW overrides it: 0 = off, else 0..1); at night the moon takes
// SHADOW_NIGHT_PRELIT_SHARE of it, as on the shadow maps. Portable, no Vulkan: the tests use it. Keep in step with cracks.glsl.

#include <algorithm>
#include <cmath>
#include <cstdlib>

namespace vkrhi {

constexpr float TIB_SHADOW_STRENGTH = 0.75f;	// share of the soil's light a fully blocked pixel loses by day
constexpr float TIB_SHADOW_NIGHT_SHARE = 0.4f;	// SHADOW_NIGHT_PRELIT_SHARE (vk_shadowmap.h)
constexpr float TIB_SHADOW_HEIGHT = 0.95f;		// of a cluster's size (tiberium.vert: the middle shards are 0.78 .. 1 of it tall)
constexpr float TIB_SHADOW_RADIUS = 0.45f;		// of its size (the outer shards lean out)
constexpr float TIB_SHADOW_AHEAD = 1.4f;		// metres towards the sun: the middle of the cells looked at
constexpr float TIB_SHADOW_REACH = 3.2f;		// metres: clusters up to this far towards the sun still shade
constexpr float TIB_SHADOW_FADE = 0.6f;			// metres before the reach where their shadows begin to fade
constexpr float TIB_SHADOW_CORE = 0.85f;		// the most a cluster blocks (light passes between the crystals)

// The strength sent to the ground shader (fall[2].z): 'base' the day strength, clamped to 0..1.
inline float Tib_Shadow_Strength(float base, bool night)
{
	const float s = std::min(std::max(base, 0.0f), 1.0f);
	return night ? s * TIB_SHADOW_NIGHT_SHARE : s;
}

// The day strength from OPENW3D_TIB_SHADOW (nullptr: the default).
inline float Tib_Shadow_Base(const char *env)
{
	if (env == nullptr || *env == '\0') {
		return TIB_SHADOW_STRENGTH;
	}
	return std::min(std::max(float(std::atof(env)), 0.0f), 1.0f);
}

// How much of the sun one cluster blocks at a ground point, 0..1. dx, dy: the cluster's centre minus the point (m, on the
// ground); size: the cluster's size (m); sx, sy, sz: the direction towards the sun (world, z up). Mirrors cracks.glsl
// Tib_Shadow_Cluster.
inline float Tib_Shadow_Cluster(float dx, float dy, float size, float sx, float sy, float sz)
{
	const float flat = std::sqrt(sx * sx + sy * sy);
	if (sz < 0.03f || flat < 1e-4f || size <= 0.0f) {
		return 0.0f;
	}
	const float ux = sx / flat, uy = sy / flat, rise = sz / flat;		// rise per metre towards the sun
	const float h = TIB_SHADOW_HEIGHT * size, r = TIB_SHADOW_RADIUS * size;
	const float a = dx * ux + dy * uy;						// how far towards the sun
	const float bx = dx - ux * a, by = dy - uy * a, b2 = bx * bx + by * by;
	// Closest the ray from the point comes to the ellipsoid's middle, in its own units (1 = its surface).
	const float k = r * rise / h;
	const float t = std::max(a / (1.0f + k * k), 0.0f);
	const float along = t - a, up = t * rise;
	const float inside = std::sqrt((along * along + b2) / (r * r) + (up * up) / (h * h));
	// A soft edge, wider the further the shadow is from its cluster.
	const float soft = 0.12f + 0.25f * std::min(t / std::max(h / rise, 1e-3f), 1.0f);
	const float e = std::min(std::max((inside - (1.0f - soft)) / (2.0f * soft), 0.0f), 1.0f);
	float blocked = (1.0f - e * e * (3.0f - 2.0f * e)) * TIB_SHADOW_CORE;
	const float f = std::min(std::max((a - (TIB_SHADOW_REACH - TIB_SHADOW_FADE)) / TIB_SHADOW_FADE, 0.0f), 1.0f);
	blocked *= 1.0f - f * f * (3.0f - 2.0f * f);
	return blocked;
}

// The factor on the soil's lit colour.
inline float Tib_Shadow_Factor(float blocked, float strength)
{
	return 1.0f - std::min(std::max(strength, 0.0f), 1.0f) * std::min(std::max(blocked, 0.0f), 1.0f);
}

} // namespace vkrhi
