#pragma once

// Rock displaced by its relief (RhiEnhancement::ROCK_DISPLACEMENT, visual upgrade phase 3 GEO-03;
// docs/plans/2026-12-27-visual-geometry-improvements.md, Task 3): prelit rock draws (vk_rocks.cpp Rock_Draw) are
// tessellated by on-screen edge length and displaced along their smooth normal by the same relief the rock shader's
// parallax uses (ffp_disp.tesc / ffp_disp.tese). On by default; effective only with Bump maps (the relief) and GPU
// tessellation (vk_tessellation.h), else the draw is today's. RockDisplacementHeight (cm, 35..100, default 70) reaches
// the evaluation shader per draw (ffp_common.glsl fall[2].x), so changing it needs no pipeline; the segment size, the
// maximum level and the far cut-off are specialization constants. The shaders mirror Displace_Edge_Level and
// Displace_Fade. Portable, no Vulkan: the tests use it.

#include <algorithm>

namespace vkrhi {

// RockDisplacementHeight in cm: the range and default the user approved (2026-12-27, docs/specs/visual-geometry.md);
// 35 cm was hardly visible in the probe, 70 cm its tuned height.
constexpr int DISPLACE_HEIGHT_MIN_CM = 35;
constexpr int DISPLACE_HEIGHT_MAX_CM = 100;
constexpr int DISPLACE_HEIGHT_DEFAULT_CM = 70;
// Pixels per tessellated segment: the probe's tuned value (OPENW3D_GEO_DISPLACE_PX is gone).
constexpr float DISPLACE_PIXELS_PER_SEGMENT = 6.0f;

constexpr int Displace_Height_Cm(int height_cm)
{
	return height_cm < DISPLACE_HEIGHT_MIN_CM ? DISPLACE_HEIGHT_MIN_CM : height_cm > DISPLACE_HEIGHT_MAX_CM ? DISPLACE_HEIGHT_MAX_CM : height_cm;
}

struct DisplaceSettings
{
	bool On = false;				// the option (RockDisplacement); see Displace_Effective for when it acts
	float HeightMetres = DISPLACE_HEIGHT_DEFAULT_CM * 0.01f;	// full relief height (0..1 of the relief map over this)
	float PixelsPerSegment = DISPLACE_PIXELS_PER_SEGMENT;	// target on-screen length of a tessellated segment
	float MaxLevel = 32.0f;			// most segments per edge
	float FarMetres = 40.0f;		// from here on rock stays one triangle and undisplaced
};

// Segments of one patch edge: its length over its distance in pixels (the projection's scale: cot(fov_y / 2) / 2 x
// viewport height), at least 1, at most MaxLevel, and 1 from FarMetres on. Depends only on the edge's two end points
// (length and mean distance), so the patches at both sides of it agree: no cracks.
inline float Displace_Edge_Level(float edge_metres, float distance_metres, float pixels_per_metre_at_1m, const DisplaceSettings &s)
{
	if (distance_metres >= s.FarMetres) {
		return 1.0f;
	}
	const float pixels = edge_metres / std::max(distance_metres, 0.1f) * pixels_per_metre_at_1m;
	return std::min(std::max(pixels / s.PixelsPerSegment, 1.0f), s.MaxLevel);
}

// Share of the displacement at a distance: all of it up to 55 % of FarMetres, none from 90 % on (smoothstep between), so
// it is gone before the tessellation stops and nothing pops there.
inline float Displace_Fade(float distance_metres, const DisplaceSettings &s)
{
	const float start = s.FarMetres * 0.55f, end = s.FarMetres * 0.9f;
	float t = (distance_metres - start) / (end - start);
	t = std::min(std::max(t, 0.0f), 1.0f);
	return 1.0f - t * t * (3.0f - 2.0f * t);
}

// The settings from the option and its height (cm, clamped to 35..100).
inline DisplaceSettings Displace_From_Options(bool on, int height_cm)
{
	DisplaceSettings s;
	s.On = on;
	s.HeightMetres = float(Displace_Height_Cm(height_cm)) * 0.01f;
	return s;
}

// Is rock displaced? Only with the option, Bump maps (rock gets its relief only with them, vk_rocks.cpp) and
// tessellation. Bump maps off: inactive, not failed (the options screen greys the controls, "Needs Bump maps").
constexpr bool Displace_Effective(bool on, bool bump_maps_on, bool tessellation_usable)
{
	return on && bump_maps_on && tessellation_usable;
}

// Wanted without tessellation: a failed enhancement ("Could not turn on"), like Smooth silhouettes.
constexpr bool Displace_Failed(bool wanted, bool tessellation_usable)
{
	return wanted && !tessellation_usable;
}

} // namespace vkrhi
