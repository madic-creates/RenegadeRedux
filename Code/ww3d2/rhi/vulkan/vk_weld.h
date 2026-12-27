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
** Smooth silhouettes: per vertex, the normals of all vertices at the same position averaged (the "welded" normal), and
** a weight that fades from 1 (all normals within ~20 degrees: a smooth surface) to 0 (spread beyond ~50 degrees: a hard
** corner, whose edges stay straight). Both sides of any edge see the same welded normals and weights, so the PN patches
** meet without cracks.
**
** Weld_Range picks the vertices to weld for a draw: the buffer's last lock when the draw lies inside it, else the whole
** buffer. Skins (dx8renderer.cpp, DX8SkinFVFCategoryContainer::Render) write all visible skins of a category in one
** lock of the shared dynamic vertex buffer and then draw them, so each lock is welded once and only over what it wrote,
** not over the whole buffer (5000 vertices and more) once per lock. Header-only and free of Vulkan headers, so it is
** testable without the renderer (tests/ww3d2/WeldNormalsTests.cpp).
*/

#pragma once

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <vector>

namespace vkrhi {

struct WeldRange
{
	size_t First;	// first vertex
	size_t Count;	// vertices
};

// lock_begin, lock_end: byte range of the buffer's last lock; buffer_bytes its size; the draw covers draw_count
// vertices from draw_first.
inline WeldRange Weld_Range(size_t lock_begin, size_t lock_end, size_t buffer_bytes, unsigned stride, size_t draw_first, size_t draw_count)
{
	const size_t count = buffer_bytes / stride;
	const size_t first = lock_begin / stride;
	const size_t end = std::min((lock_end + stride - 1) / stride, count);
	if (first < end && draw_first >= first && draw_first + draw_count <= end) {
		return { first, end - first };
	}
	return { 0, count };
}

// Working memory of Weld_Normals, kept between calls so a weld allocates nothing once it has grown.
struct WeldScratch
{
	std::vector<uint32_t> Table;	// open addressing: position bits -> group
	std::vector<uint32_t> GroupOf;	// per vertex
	std::vector<float> Sums;		// per group: normal sum xyz, member count
	std::vector<uint32_t> First;	// per group: first vertex (position key)
	std::vector<float> Agreement;	// per group
};

// Welds count vertices (XYZ at offset 0, normal at offset 12, stride bytes apart) into out: 4 floats per vertex,
// welded normal xyz and smoothness weight.
inline void Weld_Normals(const uint8_t *data, size_t count, unsigned stride, float *out, WeldScratch &scratch)
{
	if (count == 0) {
		return;
	}
	size_t table_size = 1;
	while (table_size < count * 2) {
		table_size <<= 1;
	}
	std::vector<uint32_t> &table = scratch.Table;
	std::vector<uint32_t> &group_of = scratch.GroupOf;
	std::vector<float> &sums = scratch.Sums;
	std::vector<uint32_t> &first = scratch.First;
	table.assign(table_size, UINT32_MAX);
	group_of.resize(count);
	sums.clear();
	first.clear();
	auto position = [&](size_t v) { return reinterpret_cast<const uint32_t *>(data + v * stride); };
	auto normal = [&](size_t v) { return reinterpret_cast<const float *>(data + v * stride + 12); };
	for (size_t v = 0; v < count; ++v) {
		const uint32_t *p = position(v);
		uint64_t h = (uint64_t(p[0]) * 0x9E3779B97F4A7C15ull) ^ (uint64_t(p[1]) * 0xC2B2AE3D27D4EB4Full) ^ (uint64_t(p[2]) * 0x165667B19E3779F9ull);
		h ^= h >> 29;
		size_t slot = size_t(h) & (table_size - 1);
		uint32_t group;
		for (;;) {
			const uint32_t g = table[slot];
			if (g == UINT32_MAX) {
				group = uint32_t(first.size());
				table[slot] = group;
				first.push_back(uint32_t(v));
				sums.insert(sums.end(), { 0.0f, 0.0f, 0.0f, 0.0f });
				break;
			}
			const uint32_t *q = position(first[g]);
			if (q[0] == p[0] && q[1] == p[1] && q[2] == p[2]) {
				group = g;
				break;
			}
			slot = (slot + 1) & (table_size - 1);
		}
		group_of[v] = group;
		const float *n = normal(v);
		const float len = std::sqrt(n[0] * n[0] + n[1] * n[1] + n[2] * n[2]);
		if (len > 1e-6f) {
			sums[group * 4 + 0] += n[0] / len;
			sums[group * 4 + 1] += n[1] / len;
			sums[group * 4 + 2] += n[2] / len;
		}
		sums[group * 4 + 3] += 1.0f;
	}
	// Average directions, then the smallest agreement of any member with it.
	const size_t groups = first.size();
	std::vector<float> &agreement = scratch.Agreement;
	agreement.assign(groups, 1.0f);
	for (size_t g = 0; g < groups; ++g) {
		float *s = &sums[g * 4];
		const float len = std::sqrt(s[0] * s[0] + s[1] * s[1] + s[2] * s[2]);
		if (len > 1e-6f) {
			s[0] /= len; s[1] /= len; s[2] /= len;
		} else {
			s[0] = s[1] = s[2] = 0.0f;
			agreement[g] = 0.0f;
		}
	}
	for (size_t v = 0; v < count; ++v) {
		const float *s = &sums[group_of[v] * 4];
		const float *n = normal(v);
		const float len = std::sqrt(n[0] * n[0] + n[1] * n[1] + n[2] * n[2]);
		const float d = len > 1e-6f ? (n[0] * s[0] + n[1] * s[1] + n[2] * s[2]) / len : 0.0f;
		agreement[group_of[v]] = std::min(agreement[group_of[v]], d);
	}
	const float hard = 0.643f, soft = 0.940f;		// cos 50, cos 20 degrees
	for (size_t v = 0; v < count; ++v) {
		const uint32_t g = group_of[v];
		const float t = std::min(std::max((agreement[g] - hard) / (soft - hard), 0.0f), 1.0f);
		float *o = &out[v * 4];
		o[0] = sums[g * 4 + 0];
		o[1] = sums[g * 4 + 1];
		o[2] = sums[g * 4 + 2];
		o[3] = t * t * (3.0f - 2.0f * t);
	}
}

} // namespace vkrhi
