#pragma once

// Procedural scatter (geometry probe, vk_scatter.cpp, OPENW3D_GEO_SCATTER): where small rocks and rubble go. Pure
// placement helpers on world-space triangles (9 floats: three corners x, y, z; z is up), deterministic for one seed.
// Portable, no Vulkan: the tests use it.

#include <algorithm>
#include <cmath>
#include <cstdint>

namespace vkrhi {

constexpr float SCATTER_MIN_UP = 0.72f;			// ground: normal.z at least this (about 44 degrees); steeper carries nothing
constexpr float SCATTER_WALL_UP = 0.6f;		// walls: |normal.z| below this (leaning walls of Nod buildings too)
constexpr float SCATTER_WALL_BAND = 1.5f;		// metres from a wall in which rubble lies

inline uint32_t Scatter_Next(uint32_t &state)
{
	state ^= state << 13;
	state ^= state >> 17;
	state ^= state << 5;
	return state;
}

inline float Scatter_Unit(uint32_t &state)
{
	return float(Scatter_Next(state) >> 8) / 16777216.0f;
}

// The triangle's unit normal and area; false for a degenerate one.
inline bool Scatter_Normal(const float *t, float n[3], float &area)
{
	const float e[3] = { t[3] - t[0], t[4] - t[1], t[5] - t[2] }, f[3] = { t[6] - t[0], t[7] - t[1], t[8] - t[2] };
	n[0] = e[1] * f[2] - e[2] * f[1];
	n[1] = e[2] * f[0] - e[0] * f[2];
	n[2] = e[0] * f[1] - e[1] * f[0];
	const float length = std::sqrt(n[0] * n[0] + n[1] * n[1] + n[2] * n[2]);
	if (!(length > 1e-6f) || !std::isfinite(length)) {
		return false;
	}
	for (int c = 0; c < 3; ++c) {
		n[c] /= length;
	}
	area = length * 0.5f;
	return true;
}

// Ground that can carry scatter (either winding: level meshes face up or down depending on how they were built).
inline bool Scatter_Is_Ground(const float n[3], float min_up = SCATTER_MIN_UP)
{
	return std::fabs(n[2]) >= min_up;
}

// A wall: steep, rubble lies at its foot.
inline bool Scatter_Is_Wall(const float n[3])
{
	return std::fabs(n[2]) < SCATTER_WALL_UP;
}

// How many instances a triangle of 'area' square metres gets at 'density' per square metre: the whole part, plus one
// more with the chance of the rest, so the expected count is exact.
inline uint32_t Scatter_Count(float area, float density, uint32_t &random)
{
	const float wanted = std::max(area * density, 0.0f);
	return uint32_t(wanted) + (Scatter_Unit(random) < wanted - std::floor(wanted) ? 1u : 0u);
}

// A uniformly random point on the triangle; 'b' gets its barycentric weights (of corners 0, 1, 2).
inline void Scatter_Point(const float *t, uint32_t &random, float out[3], float b[3])
{
	float u = Scatter_Unit(random), v = Scatter_Unit(random);
	if (u + v > 1.0f) {
		u = 1.0f - u;
		v = 1.0f - v;
	}
	b[0] = 1.0f - u - v;
	b[1] = u;
	b[2] = v;
	for (int c = 0; c < 3; ++c) {
		out[c] = b[0] * t[c] + b[1] * t[3 + c] + b[2] * t[6 + c];
	}
}

// Distance from a point to a triangle in 3D (Ericson, Real-Time Collision Detection 5.1.5).
inline float Scatter_Point_Triangle_Distance(const float *p, const float *t)
{
	auto sub = [](const float *a, const float *b, float *o) { o[0] = a[0] - b[0]; o[1] = a[1] - b[1]; o[2] = a[2] - b[2]; };
	auto dot = [](const float *a, const float *b) { return a[0] * b[0] + a[1] * b[1] + a[2] * b[2]; };
	const float *a = t, *b = t + 3, *c = t + 6;
	float ab[3], ac[3], ap[3], bp[3], cp[3], q[3];
	sub(b, a, ab);
	sub(c, a, ac);
	sub(p, a, ap);
	auto at = [&](float v, float w) {
		for (int k = 0; k < 3; ++k) q[k] = a[k] + ab[k] * v + ac[k] * w;
		float d[3];
		sub(p, q, d);
		return std::sqrt(dot(d, d));
	};
	const float d1 = dot(ab, ap), d2 = dot(ac, ap);
	if (d1 <= 0.0f && d2 <= 0.0f) return at(0.0f, 0.0f);
	sub(p, b, bp);
	const float d3 = dot(ab, bp), d4 = dot(ac, bp);
	if (d3 >= 0.0f && d4 <= d3) return at(1.0f, 0.0f);
	const float vc = d1 * d4 - d3 * d2;
	if (vc <= 0.0f && d1 >= 0.0f && d3 <= 0.0f) return at(d1 / (d1 - d3), 0.0f);
	sub(p, c, cp);
	const float d5 = dot(ab, cp), d6 = dot(ac, cp);
	if (d6 >= 0.0f && d5 <= d6) return at(0.0f, 1.0f);
	const float vb = d5 * d2 - d1 * d6;
	if (vb <= 0.0f && d2 >= 0.0f && d6 <= 0.0f) return at(0.0f, d2 / (d2 - d6));
	const float va = d3 * d6 - d5 * d4;
	if (va <= 0.0f && (d4 - d3) >= 0.0f && (d5 - d6) >= 0.0f) {
		const float w = (d4 - d3) / ((d4 - d3) + (d5 - d6));
		return at(1.0f - w, w);
	}
	const float denom = 1.0f / (va + vb + vc);
	return at(vb * denom, vc * denom);
}

// Is a ground point in the band at the foot of a wall triangle? A wall that hangs above the point (its lowest corner
// more than the band higher) does not count: nothing falls from an overhang onto ground far below in this probe.
inline bool Scatter_Near_Wall(const float *point, const float *wall, float band = SCATTER_WALL_BAND)
{
	const float low = std::min(wall[2], std::min(wall[5], wall[8]));
	if (low > point[2] + band) {
		return false;
	}
	return Scatter_Point_Triangle_Distance(point, wall) <= band;
}

// Scatters one triangle: calls emit(point, barycentric) for each instance. Nothing on steep triangles.
template <typename Emit>
inline uint32_t Scatter_Triangle(const float *t, float density, uint32_t &random, Emit emit, float min_up = SCATTER_MIN_UP)
{
	float n[3], area;
	if (!Scatter_Normal(t, n, area) || !Scatter_Is_Ground(n, min_up)) {
		return 0;
	}
	const uint32_t count = Scatter_Count(area, density, random);
	for (uint32_t i = 0; i < count; ++i) {
		float p[3], b[3];
		Scatter_Point(t, random, p, b);
		emit(p, b);
	}
	return count;
}

} // namespace vkrhi
