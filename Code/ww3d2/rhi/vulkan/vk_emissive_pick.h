/*
** Command & Conquer Renegade(tm)
** Copyright 2026 OpenW3D Contributors.
**
** This program is free software: you can redistribute it and/or modify
** it under the terms of the GNU General Public License as published by
** the Free Software Foundation, either version 3 of the License, or
** (at your option) any later version.
**
** This program is distributed in the hope that it will be useful,
** but WITHOUT ANY WARRANTY; without even the implied warranty of
** MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the
** GNU General Public License for more details.
**
** You should have received a copy of the GNU General Public License
** along with this program.  If not, see <http://www.gnu.org/licenses/>.
*/

/*
** Glowing surfaces (lamps, light panels, screens) as RT lights (--emissive-lights, Relit world): the light one gives, and which
** of them near the eye become lights (vk_raytrace.cpp, rt_dynlight.comp). Two sources: the level's glowing surfaces, handed
** over once at level load (RhiDevice::SetLevelGlows, lightprobebake.cpp collects them like the probe bake), whatever the camera
** looks at; and this frame's draws (Rt_Add_Emissive: units, dynamic objects, and everything when there is no level list).
** Before the level list a room's light changed with where the camera looked: a ceiling lamp overhead, out of the frustum, was
** not drawn and lit nothing. Header-only so it is testable without the renderer (tests/ww3d2/EmissivePickTests.cpp).
*/

#pragma once

#include <algorithm>
#include <cmath>
#include <vector>

namespace vkrhi {

struct RtEmissiveCandidate
{
	float Position[3];
	float Color[3];
	float Radius;
	float Axes[3];		// the surface's two longest half axes, packed (rt_dynlight.comp)
	float Normal[3];	// its shortest axis in the world, unit length
	bool Flat;			// a panel: the shortest axis well under the other two (Rt_Ceiling_Fixture)
	float Reach;		// half its diagonal (m): a draw whose bounds hold a level surface's centre is that surface
	bool Level;			// from the level's list (SetLevelGlows), not this frame's draws
};

// glow: the texture's glow colour x the draw's tint; centre: the surface's world centre; axis: its three axes in the world (any
// length, a world matrix's rows); half: its half extents along them in metres. The light: intensity by size (strength x
// 0.4..1.5 x 0.2), range 2.5..8 m, the two longest half axes packed for the shader's area sampling. nullptr when it is a light,
// else why not (too dark, degenerate, or a whole level chunk whose glow is the texture's, not a lamp's).
inline const char *Rt_Emissive_From_Box(const float glow[3], const float centre[3], const float axis[3][3], const float half[3], float strength,
	RtEmissiveCandidate &out)
{
	if (0.299f * glow[0] + 0.587f * glow[1] + 0.114f * glow[2] < 0.2f) {
		return "too dark";
	}
	const float h[3] = { std::fabs(half[0]), std::fabs(half[1]), std::fabs(half[2]) };
	const float size = 2.0f * std::sqrt(h[0] * h[0] + h[1] * h[1] + h[2] * h[2]);
	if (!(size > 0.05f) || size > 30.0f) {
		return "degenerate or over 30 m";
	}
	out = RtEmissiveCandidate{};
	for (int k = 0; k < 3; ++k) {
		out.Position[k] = centre[k];
	}
	out.Radius = std::min(std::max(2.5f + 1.5f * size, 2.5f), 8.0f);
	out.Reach = 0.5f * size;
	const float intensity = strength * std::min(std::max(size, 0.4f), 1.5f) * 0.2f;
	for (int k = 0; k < 3; ++k) {
		out.Color[k] = glow[k] * intensity;
	}
	float unit[3][3];
	for (int a = 0; a < 3; ++a) {
		const float length = std::sqrt(axis[a][0] * axis[a][0] + axis[a][1] * axis[a][1] + axis[a][2] * axis[a][2]);
		for (int k = 0; k < 3; ++k) {
			unit[a][k] = length > 1e-6f ? axis[a][k] / length : (a == k ? 1.0f : 0.0f);
		}
	}
	// Two longest half axes in the world, 12 bits per component (+-15 m): a * 4096 + b is exact in a float.
	const int thin = h[0] <= h[1] && h[0] <= h[2] ? 0 : (h[1] <= h[2] ? 1 : 2);
	const int first = (thin + 1) % 3, second = (thin + 2) % 3;
	auto pack = [](float v) { return std::floor(std::min(std::max(v / 15.0f, -1.0f), 1.0f) * 2047.0f + 0.5f) + 2048.0f; };
	for (int k = 0; k < 3; ++k) {
		out.Axes[k] = pack(h[first] * unit[first][k]) * 4096.0f + pack(h[second] * unit[second][k]);
		out.Normal[k] = unit[thin][k];
	}
	out.Flat = h[thin] <= 0.25f * std::min(h[first], h[second]);
	return nullptr;
}

struct RtEmissiveOrder
{
	float Score;							// luma x range^2 / distance^2: the light it sends towards the eye
	const RtEmissiveCandidate *Candidate;
};

// The glowing surfaces within their range + 40 m of the eye, the brightest towards the eye first: the level's, and this frame's
// draws that are not one of them (a draw whose bounds, Reach but at least 0.5 m round its centre, hold a level surface's centre;
// the draw's bounds are its vertex range's, so its centre need not be the level surface's). The caller takes the first ones as
// lights. Independent of where the camera looks once the level list is there.
inline void Rt_Order_Emissive(const std::vector<RtEmissiveCandidate> &level, const std::vector<RtEmissiveCandidate> &frame, const float eye[3],
	std::vector<RtEmissiveOrder> &order)
{
	order.clear();
	auto distance2 = [](const float *a, const float *b) {
		const float dx = a[0] - b[0], dy = a[1] - b[1], dz = a[2] - b[2];
		return dx * dx + dy * dy + dz * dz;
	};
	auto add = [&](const RtEmissiveCandidate &c, float d2) {
		const float luma = 0.299f * c.Color[0] + 0.587f * c.Color[1] + 0.114f * c.Color[2];
		order.push_back(RtEmissiveOrder{ luma * c.Radius * c.Radius / std::max(d2, 1.0f), &c });
	};
	// Level surfaces near enough to be a frame draw's (a draw within its range + 40 m, the surface within 15 m of its centre).
	static thread_local std::vector<const RtEmissiveCandidate *> nearby;
	nearby.clear();
	for (const RtEmissiveCandidate &c : level) {
		const float d2 = distance2(c.Position, eye);
		if (d2 < (c.Radius + 60.0f) * (c.Radius + 60.0f)) {
			nearby.push_back(&c);
		}
		if (d2 <= (c.Radius + 40.0f) * (c.Radius + 40.0f)) {
			add(c, d2);
		}
	}
	for (const RtEmissiveCandidate &c : frame) {
		const float d2 = distance2(c.Position, eye);
		if (d2 > (c.Radius + 40.0f) * (c.Radius + 40.0f)) {
			continue;		// too far to matter
		}
		const float reach = std::max(c.Reach, 0.5f);
		bool covered = false;
		for (size_t i = 0; i < nearby.size() && !covered; ++i) {
			covered = distance2(nearby[i]->Position, c.Position) <= reach * reach;
		}
		if (!covered) {
			add(c, d2);
		}
	}
	std::sort(order.begin(), order.end(), [](const RtEmissiveOrder &a, const RtEmissiveOrder &b) { return a.Score > b.Score; });
}

} // namespace vkrhi
