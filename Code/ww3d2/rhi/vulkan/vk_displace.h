#pragma once

// Geometry probe 1 (experimental, phase 3; docs/plans/2026-12-27-visual-geometry-audit.md, Task 4): prelit rock draws
// (vk_rocks.cpp Rock_Draw) are tessellated by on-screen edge length and displaced along their smooth normal by the same
// relief the rock shader's parallax uses (ffp_disp.tesc / ffp_disp.tese). Off by default: OPENW3D_GEO_DISPLACE=1 turns it
// on for rock, OPENW3D_GEO_DISPLACE_CM sets the height, OPENW3D_GEO_DISPLACE_PX the pixels per tessellated segment. Without
// tessellation (vk_tessellation.h) the draw is today's. The shaders mirror Displace_Edge_Level and Displace_Fade; the
// values reach them as specialization constants. Portable, no Vulkan: the tests use it.

#include <algorithm>
#include <cstdlib>

namespace vkrhi {

struct DisplaceSettings
{
	int Mode = 0;					// 0 off, 1 rock, 2 rock plus terrain and walls (not built in this probe)
	float HeightMetres = 0.70f;		// full relief height (0..1 of the relief map over this); 35 cm was hardly visible
	float PixelsPerSegment = 6.0f;	// target on-screen length of a tessellated segment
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

// The probe's environment variables (read once by the caller): mode, height in cm, pixels per segment.
inline DisplaceSettings Displace_Read(const char *mode, const char *height_cm, const char *pixels)
{
	DisplaceSettings s;
	if (mode != nullptr) {
		s.Mode = std::min(std::max(std::atoi(mode), 0), 2);
	}
	if (height_cm != nullptr) {
		s.HeightMetres = std::min(std::max(float(std::atof(height_cm)) * 0.01f, 0.0f), 1.0f);
	}
	if (pixels != nullptr) {
		s.PixelsPerSegment = std::min(std::max(float(std::atof(pixels)), 2.0f), 64.0f);
	}
	return s;
}

// Is a draw displaced? Only with tessellation, and in this probe only rock (and the soil blended over it, which must
// move with it).
constexpr bool Displace_Draw(int mode, bool tessellation_usable, bool rock_draw)
{
	return mode > 0 && tessellation_usable && rock_draw;
}

} // namespace vkrhi
