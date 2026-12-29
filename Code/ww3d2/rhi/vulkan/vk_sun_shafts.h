#pragma once

// Screen-space sun shafts (RhiEnhancement::SUN_SHAFTS, docs/RHI_DESIGN.md "Screen-space sun shafts"). The CPU side of
// sun_shafts.comp: when the pass runs, where the sun sits on the screen, how strongly the rays show for a sun at that
// place and height, and their tint. vk_sun_shafts.cpp feeds the per-frame values to the shader; the radial blur itself
// lives only in the shader. Portable, no Vulkan: the tests use it.

#include <algorithm>
#include <cmath>

namespace vkrhi {

// Strength of the rays at full weight (shader: shaft = sum of the masked sky along the line to the sun / samples x
// strength). Chosen by eye on islands_sky_sun / islands_nod_ref (2026-12-29, variants 0.35 to 1.5): 1.0 washed the
// grass and sky out, 0.45 shows light spilling past the cliff edge and the tower's shadow column clearly while a soldier
// against the sun stays readable. OPENW3D_SUN_SHAFT_STRENGTH overrides it (0..4).
constexpr float SUN_SHAFT_STRENGTH = 0.45f;
// Samples along the line from a pixel toward the sun (half render resolution), with a per-pixel noise offset.
constexpr int SUN_SHAFT_SAMPLES = 32;
// Share of the way to the sun the samples cover (1: all the way).
constexpr float SUN_SHAFT_LENGTH = 1.0f;
// Weight of each further sample (toward the sun): the rays fade with distance from their source.
constexpr float SUN_SHAFT_DECAY = 0.985f;
// The mask is the sky's brightness, capped so the disc alone does not decide the rays, times a glow around the sun:
// exp(-(r / SUN_SHAFT_GLOW_RADIUS)^2), r in screen heights from the sun.
constexpr float SUN_SHAFT_SKY_CAP = 3.0f;
constexpr float SUN_SHAFT_GLOW_RADIUS = 0.7f;
// Sky darker than this (linear HDR luminance) adds nothing: cloud gaps and dark cloud bands make the rays' structure.
constexpr float SUN_SHAFT_SKY_THRESHOLD = 0.2f;
// Readability: the pass adds at most this much (linear HDR, before tone mapping) to any pixel.
constexpr float SUN_SHAFT_MAX_ADD = 0.8f;
// The rays fade out as the sun leaves the screen: full weight on screen, none this far (in screen widths/heights) past
// the edge.
constexpr float SUN_SHAFT_OFFSCREEN_FADE = 0.35f;

// Volumetric fog draws real shafts: never both in one frame.
constexpr bool Sun_Shafts_Active(bool option, bool fog_running)
{
	return option && !fog_running;
}

// Projects the direction toward the sun (unit, world) with a view-projection matrix in D3D row-vector layout
// (clip = (x, y, z, w) * m) as a point at infinity (w = 0). uv: screen position, 0..1 from the top left, may lie
// outside the screen. Returns false when the sun is behind the camera (or at the side, clip w <= 0).
inline bool Sun_Shaft_Screen(const float m[4][4], const float toward_sun[3], float uv[2])
{
	float clip[4];
	for (int j = 0; j < 4; ++j) {
		clip[j] = toward_sun[0] * m[0][j] + toward_sun[1] * m[1][j] + toward_sun[2] * m[2][j];
	}
	if (!(clip[3] > 1e-4f)) {
		return false;
	}
	uv[0] = 0.5f + 0.5f * clip[0] / clip[3];
	uv[1] = 0.5f - 0.5f * clip[1] / clip[3];
	return std::isfinite(uv[0]) && std::isfinite(uv[1]);
}

// 1 with the sun on screen, falling to 0 at SUN_SHAFT_OFFSCREEN_FADE past the edge (smooth).
inline float Sun_Shaft_Screen_Fade(const float uv[2])
{
	const float out_x = std::max(std::max(-uv[0], uv[0] - 1.0f), 0.0f);
	const float out_y = std::max(std::max(-uv[1], uv[1] - 1.0f), 0.0f);
	const float t = std::min(std::max(out_x, out_y) / SUN_SHAFT_OFFSCREEN_FADE, 1.0f);
	const float s = 1.0f - t;
	return s * s * (3.0f - 2.0f * s);
}

// By the sun's height (sine of its elevation): none below the horizon, fading in just above it; none at night (the
// moon's light gives no visible rays here).
inline float Sun_Shaft_Height_Fade(float sun_elevation, bool night)
{
	if (night) {
		return 0.0f;
	}
	const float t = std::min(std::max((sun_elevation + 0.02f) / 0.08f, 0.0f), 1.0f);
	return t * t * (3.0f - 2.0f * t);
}

// Weight of the pass this frame (0: skip it): the sun on or near the screen, above the horizon, by day.
inline float Sun_Shaft_Weight(const float m[4][4], const float toward_sun[3], bool night, float uv[2])
{
	uv[0] = uv[1] = 0.5f;
	if (!Sun_Shaft_Screen(m, toward_sun, uv)) {
		return 0.0f;
	}
	return Sun_Shaft_Screen_Fade(uv) * Sun_Shaft_Height_Fade(toward_sun[2], night);
}

// Tint of the rays: the sun's colour at unit brightness (its hue only; the sky mask carries the brightness), warmer for
// a low sun as its light crosses more air. A black or missing sun colour gives a warm white.
inline void Sun_Shaft_Tint(const float sun_color[3], float sun_elevation, float out[3])
{
	float c[3];
	float peak = 0.0f;
	for (int k = 0; k < 3; ++k) {
		c[k] = std::max(sun_color[k], 0.0f);
		peak = std::max(peak, c[k]);
	}
	if (peak < 1e-3f) {
		c[0] = c[1] = c[2] = peak = 1.0f;
	}
	const float low = 1.0f - std::min(std::max(sun_elevation / 0.5f, 0.0f), 1.0f);
	const float warm[3] = { 1.0f, 1.0f - 0.12f * low, 1.0f - 0.35f * low };
	for (int k = 0; k < 3; ++k) {
		out[k] = c[k] / peak * warm[k];
	}
}

} // namespace vkrhi
