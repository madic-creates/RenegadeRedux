#pragma once

// Whether the volumetric smoke marches at half resolution this frame (rt_smoke.comp modes 1/2, vk_smoke.cpp).
// The march (32 samples with per-sample lighting) costs where the view rays meet particles, so it is halved when
// fire fills the view (an explosion close by, the old trigger) or when smoke covers much of the screen (a plume
// drifting over the camera). The smoke trigger has a hysteresis: on above smoke_on, off below smoke_off, so a
// coverage that hovers around the threshold does not switch the mode (and its slight softening) every frame.
// Portable, no Vulkan: the tests use it.

#include <algorithm>
#include <cmath>

namespace vkrhi {

struct SmokeHalfParams {
	float fire = 0.30f;			// summed screen share of the fire particles (Smoke_Screen_Share)
	float smoke_on = 0.35f;		// OPENW3D_SMOKE_HALF_COVERAGE: share of the view the particles cover (Smoke_Union of
								// Smoke_View_Share); 0 = no smoke trigger
	float smoke_off = 0.25f;	// 0.7 x smoke_on
};

// The share of the picture a sphere of this radius covers at this squared distance from the eye, at most 1 (the eye
// inside it), wherever it lies (the fire trigger's measure, summed over the fire particles). scale = 0.785 x
// |m00 x m11| of the projection (pi/4 of the picture's area in clip units).
inline float Smoke_Screen_Share(float radius, float distance2, float scale)
{
	if (distance2 <= radius * radius) {
		return 1.0f;
	}
	return std::min(radius * radius * scale / std::max(distance2, 0.01f), 1.0f);
}

// The bounds of a sphere's picture along one screen axis, in normalized device units clipped to [-1, 1]: the two
// rays from the eye that touch the sphere in the plane of that axis and the view direction (exact also for a sphere
// close to the camera or at the side of the view, where projecting its centre is far off). side: its centre along
// the axis, ahead: along the view direction (both in view space), scale: the projection's m00 or m11. false: none
// of it on that axis (behind or beside the camera).
inline bool Smoke_View_Span(float side, float ahead, float radius, float scale, float &low, float &high)
{
	const float distance = std::sqrt(side * side + ahead * ahead);
	if (distance <= radius) {
		low = -1.0f;
		high = 1.0f;
		return true;
	}
	const float half_pi = 1.5707963f;
	const float centre = std::atan2(side, ahead);
	const float spread = std::asin(radius / distance);
	const float from = centre - spread, to = centre + spread;
	if (from >= half_pi || to <= -half_pi) {
		return false;
	}
	const float s = std::fabs(scale);
	low = from <= -half_pi ? -1.0f : std::max(std::tan(from) * s, -1.0f);
	high = to >= half_pi ? 1.0f : std::min(std::tan(to) * s, 1.0f);
	return high > low;
}

// The part of the view a sphere covers, for the smoke trigger: its screen rectangle clipped to the view, times pi/4
// for the disc in it. view_x, view_y: its centre across the view (view space), ahead: along the view direction;
// p00, p11: the projection's scales. A sphere around the eye fills the view; behind or beside the camera it covers
// nothing.
inline float Smoke_View_Share(float view_x, float view_y, float ahead, float radius, float p00, float p11)
{
	if (view_x * view_x + view_y * view_y + ahead * ahead <= radius * radius) {
		return 1.0f;
	}
	float x0, x1, y0, y1;
	if (!Smoke_View_Span(view_x, ahead, radius, p00, x0, x1) || !Smoke_View_Span(view_y, ahead, radius, p11, y0, y1)) {
		return 0.0f;
	}
	return std::min(0.785398f * (x1 - x0) * (y1 - y0) * 0.25f, 1.0f);
}

// Shares of overlapping particles (one plume is many) combined as if independent: never more than the whole view.
inline float Smoke_Union(float covered, float share)
{
	return 1.0f - (1.0f - covered) * (1.0f - share);
}

inline bool Smoke_Half_Decide(bool was_half, float fire_share, float smoke_share, const SmokeHalfParams &params)
{
	if (fire_share > params.fire) {
		return true;
	}
	if (!(params.smoke_on > 0.0f)) {
		return false;
	}
	return smoke_share > (was_half ? params.smoke_off : params.smoke_on);
}

} // namespace vkrhi
