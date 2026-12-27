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
#include <unordered_map>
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

// Which vertices share a position, kept between welds of the same buffer range. A skin's coincident vertices stay
// coincident when it moves (they are deformed alike), so the next frame's weld of the same meshes only checks that every
// vertex still sits exactly on its group's first vertex instead of hashing all positions again. Two groups that came
// to coincide are not merged then; on a skin those are different parts of the mesh that only touch for a moment.
struct WeldGroups
{
	std::vector<uint32_t> GroupOf;	// per vertex
	std::vector<uint32_t> First;	// per group: first vertex
	size_t Count = 0;				// vertices the grouping was made for (0: none)
};

// Welds count vertices (XYZ at offset 0, normal at offset 12, stride bytes apart) into out: 4 floats per vertex,
// welded normal xyz and smoothness weight. With groups, reuses the grouping kept there when it still holds (returns
// true) and otherwise builds and keeps a new one; the result is the same either way.
inline bool Weld_Normals(const uint8_t *data, size_t count, unsigned stride, float *out, WeldScratch &scratch, WeldGroups *groups = nullptr)
{
	if (count == 0) {
		if (groups != nullptr) {
			groups->Count = 0;
		}
		return false;
	}
	auto position = [&](size_t v) { return reinterpret_cast<const uint32_t *>(data + v * stride); };
	auto normal = [&](size_t v) { return reinterpret_cast<const float *>(data + v * stride + 12); };
	std::vector<uint32_t> &group_of = groups != nullptr ? groups->GroupOf : scratch.GroupOf;
	std::vector<uint32_t> &first = groups != nullptr ? groups->First : scratch.First;
	std::vector<float> &sums = scratch.Sums;
	auto add_normal = [&](size_t v, uint32_t group) {
		const float *n = normal(v);
		const float len = std::sqrt(n[0] * n[0] + n[1] * n[1] + n[2] * n[2]);
		if (len > 1e-6f) {
			sums[group * 4 + 0] += n[0] / len;
			sums[group * 4 + 1] += n[1] / len;
			sums[group * 4 + 2] += n[2] / len;
		}
		sums[group * 4 + 3] += 1.0f;
	};
	bool reused = groups != nullptr && groups->Count == count;
	for (size_t v = 0; reused && v < count; ++v) {
		const uint32_t *p = position(v);
		const uint32_t *q = position(first[group_of[v]]);
		reused = q[0] == p[0] && q[1] == p[1] && q[2] == p[2];
	}
	if (reused) {
		sums.assign(first.size() * 4, 0.0f);
		for (size_t v = 0; v < count; ++v) {
			add_normal(v, group_of[v]);
		}
	} else {
		if (groups != nullptr) {
			groups->Count = count;
		}
		size_t table_size = 1;
		while (table_size < count * 2) {
			table_size <<= 1;
		}
		std::vector<uint32_t> &table = scratch.Table;
		table.assign(table_size, UINT32_MAX);
		group_of.resize(count);
		sums.clear();
		first.clear();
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
			add_normal(v, group);
		}
	}
	// Average directions, then the smallest agreement of any member with it.
	const size_t group_count = first.size();
	std::vector<float> &agreement = scratch.Agreement;
	agreement.assign(group_count, 1.0f);
	for (size_t g = 0; g < group_count; ++g) {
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
	return reused;
}

// The groupings kept for one buffer, by welded vertex count (the skins' locks move around the shared buffer, their
// counts repeat each frame while the same skins are visible). The count changes with every set of characters in view
// and every skin LOD switch, so the map is bounded: an entry not used for WELD_GROUPS_KEPT_FRAMES frames is dropped by
// Prune_Weld_Groups, and a new entry beyond WELD_GROUPS_KEPT_MAX first drops all not used this frame or the last.
struct KeptWeldGroups
{
	WeldGroups Groups;
	uint32_t LastFrame = 0;
};
using KeptWeldGroupsByCount = std::unordered_map<size_t, KeptWeldGroups>;
constexpr size_t WELD_GROUPS_KEPT_MAX = 16;
constexpr uint32_t WELD_GROUPS_KEPT_FRAMES = 256;

// Drops the groupings last used more than max_age frames before frame.
inline void Prune_Weld_Groups(KeptWeldGroupsByCount &kept, uint32_t frame, uint32_t max_age)
{
	for (auto it = kept.begin(); it != kept.end();) {
		it = (frame - it->second.LastFrame > max_age) ? kept.erase(it) : std::next(it);
	}
}

// The grouping kept for count vertices (a new, empty one if none), marked used in frame.
inline WeldGroups &Use_Weld_Groups(KeptWeldGroupsByCount &kept, size_t count, uint32_t frame)
{
	if (kept.size() >= WELD_GROUPS_KEPT_MAX && kept.find(count) == kept.end()) {
		Prune_Weld_Groups(kept, frame, 1);
		if (kept.size() >= WELD_GROUPS_KEPT_MAX) {
			kept.clear();	// that many counts in two frames: not skins repeating, nothing worth keeping
		}
	}
	KeptWeldGroups &entry = kept[count];
	entry.LastFrame = frame;
	return entry.Groups;
}

} // namespace vkrhi
