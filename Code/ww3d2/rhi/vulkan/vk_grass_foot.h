#pragma once

// Grass at the foot of rock walls (Device::Grass_Plant, Grass_Plant_Foot). Grass grows by slope (Grass_Slope_Share):
// nothing on faces steeper than normal.z 0.50. Where a level paints grass up the foot of a cliff (the M01 gorge: normal.z
// 0.15 to 0.48, the paint fading out 3 to 5 m up) the blades ended in a straight line at the wall. So steep faces with
// grass get a fringe: blades within GRASS_FOOT_REACH of grassy ground at their foot, fewer with the distance from it, the
// steepness and the painted weight. Not simply a lower slope limit: C&C_Field's cliffs are green from foot to top (30000
// square metres steeper than 0.50). Portable, no Vulkan: the tests use it.

#include "vk_scatter_place.h"

#include <algorithm>
#include <cmath>

namespace vkrhi {

constexpr float GRASS_SLOPE_NONE = 0.50f;		// normal.z: no grass by slope alone from here down,
constexpr float GRASS_SLOPE_FULL = 0.72f;		// all of it from here up
constexpr float GRASS_FOOT_REACH = 2.6f;		// metres from the grassy ground a fringe goes up at most
constexpr float GRASS_FOOT_REACH_STEEP = 1.7f;	// the same on nearly vertical walls
constexpr float GRASS_FOOT_GROUND = 0.61f;		// normal.z: ground a fringe starts from (half the grass by slope)

inline float Grass_Smooth(float low, float high, float value)
{
	const float t = std::min(std::max((value - low) / (high - low), 0.0f), 1.0f);
	return t * t * (3.0f - 2.0f * t);
}

// Share of the grass on a face whose unit normal has this z (the visible side of the ground faces up).
inline float Grass_Slope_Share(float up)
{
	return std::min(std::max((up - GRASS_SLOPE_NONE) / (GRASS_SLOPE_FULL - GRASS_SLOPE_NONE), 0.0f), 1.0f);
}

inline bool Grass_Is_Foot_Ground(float up)
{
	return up >= GRASS_FOOT_GROUND;
}

// Share of the grass on a steep face 'distance' metres from the grassy ground at its foot, with the painted weight of
// the grass there (0 bare rock .. 1; where it is half faded the rock already shows through). None on vertical faces and overhangs.
inline float Grass_Foot_Share(float up, float distance, float weight)
{
	const float gentle = std::min(std::max((up - 0.10f) / 0.40f, 0.0f), 1.0f);
	const float reach = GRASS_FOOT_REACH_STEEP + (GRASS_FOOT_REACH - GRASS_FOOT_REACH_STEEP) * gentle;
	return Grass_Smooth(0.03f, 0.12f, up) * (0.65f + 0.35f * gentle) * (1.0f - Grass_Smooth(0.1f * reach, reach, distance)) *
		Grass_Smooth(0.35f, 0.85f, weight);
}

// What the fringe adds to the grass that grows there by slope.
inline float Grass_Foot_Extra(float up, float distance, float weight)
{
	return std::max(Grass_Foot_Share(up, distance, weight) - Grass_Slope_Share(up), 0.0f);
}

// Distance from a point on a steep face to a triangle of grassy ground at its foot; GRASS_FOOT_REACH or more: not its foot
// (too far, or the ground lies above it: the edge a wall drops away from).
inline float Grass_Foot_Distance(const float *point, const float *ground)
{
	float q[3];
	Scatter_Closest_Point_Triangle(point, ground, q);
	if (q[2] > point[2] + 0.1f) {
		return GRASS_FOOT_REACH;
	}
	const float d[3] = { point[0] - q[0], point[1] - q[1], point[2] - q[2] };
	return std::min(std::sqrt(d[0] * d[0] + d[1] * d[1] + d[2] * d[2]), GRASS_FOOT_REACH);
}

// How bare a wall is where it is closest to 'point' (1 bare rock or masonry, 0 grass painted on it), 'green' the painted
// weight at its corners. The cut of the grass for the ground clutter at a wall's foot (Scatter_Grass_Shorten) counts by
// this share: a wall whose own foot is green has no bald strip before it.
inline float Grass_Wall_Bare(const float *point, const float *wall, const float green[3])
{
	if (green[0] <= 0.0f && green[1] <= 0.0f && green[2] <= 0.0f) {
		return 1.0f;
	}
	float q[3];
	Scatter_Closest_Point_Triangle(point, wall, q);
	float e[3], f[3], r[3];
	for (int c = 0; c < 3; ++c) {
		e[c] = wall[3 + c] - wall[c];
		f[c] = wall[6 + c] - wall[c];
		r[c] = q[c] - wall[c];
	}
	auto dot = [](const float *a, const float *b) { return a[0] * b[0] + a[1] * b[1] + a[2] * b[2]; };
	const float ee = dot(e, e), ef = dot(e, f), ff = dot(f, f), re = dot(r, e), rf = dot(r, f);
	const float det = ee * ff - ef * ef;
	if (!(det > 1e-12f)) {
		return 1.0f;
	}
	const float u = (re * ff - rf * ef) / det, v = (rf * ee - re * ef) / det;
	return 1.0f - std::min(std::max((1.0f - u - v) * green[0] + u * green[1] + v * green[2], 0.0f), 1.0f);
}

} // namespace vkrhi
