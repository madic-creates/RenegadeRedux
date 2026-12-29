#pragma once

// Wet sand along shorelines (under RhiEnhancement::WATER, docs/RHI_DESIGN.md "Shoreline: wet sand band from the distance to
// the water"). Level ground within a few metres of the water, measured across the ground, is darker and glossier, in a band
// whose inner edge advances and recedes with the swash of the shore foam. The distance comes from a map over the water
// bodies (vk_water.cpp Shore_Note_Ground, Shore_Update_Map): the cells where a prelit draw's ground lies under a body's level
// are water, a chamfer transform gives the rest their distance. The bodies (box and level) come from the water planes the
// frame draws (vk_water.cpp Water_Raster_Plane: the same surfaces both water paths pick). ffp.frag (Shore_Wet) shades it on
// the ground draws on both paths; the ray traced passes after it scale that colour. A band by the height above the water
// alone was tried and dropped: on C&C_Islands the beach is a tilted shelf behind a steep lip, so it followed the contours
// diagonally. This is the CPU side: the formulas and constants ffp.frag uses (keep in step), the map and the list of water
// bodies. No Vulkan: the tests use it (tests/ww3d2/ShoreWetTests.cpp). OPENW3D_SHORE_WET=0 turns it off, a value 0..2
// scales its strength; OPENW3D_SHORE_WET_DISTANCE sets the band's reach (metres), OPENW3D_SHORE_WET_DEBUG=1 shows the
// wetness in red, 3 the map; OPENW3D_SHORE_MAP_DUMP=<file.pgm> writes the map.

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <vector>

namespace vkrhi {

// Period of the swash (seconds); the phase drifts along the shore (ffp.frag Shore_Swash, rt_water.comp shore_swash).
constexpr float SHORE_SWASH_PERIOD = 8.0f;
// Colour of fully wet ground relative to dry (rain's wet ground in rt_weather.comp takes about 0.65).
constexpr float SHORE_DARKEN = 0.62f;
// A water body's box is widened by this (metres) for the ground around it.
constexpr float SHORE_MARGIN = 4.0f;
// Pieces of a water surface within this height (metres) of each other whose boxes touch are one body.
constexpr float SHORE_LEVEL_MERGE = 0.1f;
// The ground draws get the nearest this many bodies (ffp_common.glsl shore_level / shore_box).
constexpr int SHORE_MAX_BODIES = 4;
// Level of an unused slot: far below anything.
constexpr float SHORE_NO_LEVEL = -1e9f;

// Phase of the swash, 0 (lowest) .. 1 (highest), at 'time' seconds; 'phase' (radians) shifts it along the shore.
inline float Shore_Swash(float time, float phase)
{
	return 0.5f + 0.5f * std::cos(6.2831853f * time / SHORE_SWASH_PERIOD + phase);
}

// Factor on the ground's colour at this wetness and strength (0: off, 1: the default).
inline float Shore_Darken(float wetness, float strength)
{
	const float amount = std::min(std::max(wetness * strength, 0.0f), 1.0f);
	return 1.0f + (SHORE_DARKEN - 1.0f) * amount;
}

// Wet by the distance to the water (metres, across the ground): the band reaches this far from the waterline at the middle of
// the swash, plus or minus SHORE_SWASH_DISTANCE, fading over SHORE_DISTANCE_FADE. Beaches that rise little or step up at the
// water's edge (C&C_Islands: a shelf behind a lip) get a band along the shore, not along the contours.
constexpr float SHORE_WET_DISTANCE = 4.0f;
constexpr float SHORE_SWASH_DISTANCE = 1.0f;
// Within this distance (metres) of the water the ground is wet whatever the swash, fading out over SHORE_DISTANCE_FADE: at the
// swash's lowest the band narrows, it does not vanish.
constexpr float SHORE_ALWAYS_WET = 1.5f;
constexpr float SHORE_DISTANCE_FADE = 1.0f;
// ... only up to this height above the water (metres): not up a cliff next to it.
constexpr float SHORE_DISTANCE_MAX_HEIGHT = 1.2f;
// The distance map: one cell per metre (coarser for very large water, at most SHORE_MAP_CELLS a side), distances up to this
// range (metres) in 8 bits.
constexpr float SHORE_MAP_RANGE = 16.0f;
constexpr int SHORE_MAP_CELLS = 1024;
// A new map is made at most every this many frames while new seabed turns up (on a worker thread, vk_water.cpp).
constexpr unsigned SHORE_MAP_FRAMES = 6;

inline float Shore_Distance_Wetness(float distance, float swash)
{
	if (!(distance == distance)) {
		return 0.0f;
	}
	const float top = SHORE_WET_DISTANCE + SHORE_SWASH_DISTANCE * (2.0f * std::min(std::max(swash, 0.0f), 1.0f) - 1.0f);
	float t = std::min(std::max((top - distance) / SHORE_DISTANCE_FADE, 0.0f), 1.0f);
	const float swashed = t * t * (3.0f - 2.0f * t);
	t = std::min(std::max((SHORE_ALWAYS_WET + SHORE_DISTANCE_FADE - distance) / SHORE_DISTANCE_FADE, 0.0f), 1.0f);
	return std::max(swashed, t * t * (3.0f - 2.0f * t));
}

// Distance (metres) of each cell of a w x h grid of 'cell' metres to the nearest seed cell (ground under water): a two-pass
// chamfer transform (weights 1 and 1.4142 cells). Without any seed every cell is beyond SHORE_MAP_RANGE.
inline void Shore_Distance_Field(const std::vector<uint8_t> &seeds, int w, int h, float cell, std::vector<float> &distance)
{
	const float beyond = SHORE_MAP_RANGE * 4.0f;
	distance.assign(size_t(w) * size_t(h), beyond);
	for (size_t i = 0; i < distance.size() && i < seeds.size(); ++i) {
		if (seeds[i] != 0) {
			distance[i] = 0.0f;
		}
	}
	const float straight = cell, diagonal = cell * 1.4142136f;
	if (w <= 0 || h <= 0) {
		return;
	}
	// Per row: first from the row before (independent per cell, so the compiler vectorizes it), then along the row (a serial
	// scan). The same result as the usual one-cell-at-a-time mask, about 3x faster: C&C_Islands' 656 x 656 map in ~1 ms.
	float *const base = distance.data();
	for (int pass = 0; pass < 2; ++pass) {
		for (int i = 0; i < h; ++i) {
			const int y = pass == 0 ? i : h - 1 - i;
			float *row = base + size_t(y) * size_t(w);
			const int previous = pass == 0 ? y - 1 : y + 1;
			if (previous >= 0 && previous < h) {
				const float *adjacent = base + size_t(previous) * size_t(w);
				row[0] = std::min(row[0], adjacent[0] + straight);
				if (w > 1) {
					row[0] = std::min(row[0], adjacent[1] + diagonal);
					row[w - 1] = std::min(std::min(row[w - 1], adjacent[w - 1] + straight), adjacent[w - 2] + diagonal);
				}
				for (int x = 1; x + 1 < w; ++x) {
					row[x] = std::min(std::min(row[x], adjacent[x] + straight), std::min(adjacent[x - 1], adjacent[x + 1]) + diagonal);
				}
			}
			if (pass == 0) {
				for (int x = 1; x < w; ++x) {
					row[x] = std::min(row[x], row[x - 1] + straight);
				}
			} else {
				for (int x = w - 2; x >= 0; --x) {
					row[x] = std::min(row[x], row[x + 1] + straight);
				}
			}
		}
	}
}

// Marks the cells of a w x h grid (origin x, y, 'cell' metres) whose centres lie in the triangle a b c (world x, y, z) where
// it is more than 2 cm below 'level': ground under the water. Returns the number of cells newly marked.
inline int Shore_Mark_Triangle(std::vector<uint8_t> &seeds, int w, int h, float origin_x, float origin_y, float cell, const float a[3],
	const float b[3], const float c[3], float level)
{
	if (a[2] >= level - 0.02f && b[2] >= level - 0.02f && c[2] >= level - 0.02f) {
		return 0;
	}
	const float area = (b[0] - a[0]) * (c[1] - a[1]) - (c[0] - a[0]) * (b[1] - a[1]);
	if (!(std::fabs(area) > 1e-6f)) {
		return 0;
	}
	const int x0 = std::max(int(std::floor((std::min(a[0], std::min(b[0], c[0])) - origin_x) / cell)), 0);
	const int x1 = std::min(int(std::ceil((std::max(a[0], std::max(b[0], c[0])) - origin_x) / cell)), w - 1);
	const int y0 = std::max(int(std::floor((std::min(a[1], std::min(b[1], c[1])) - origin_y) / cell)), 0);
	const int y1 = std::min(int(std::ceil((std::max(a[1], std::max(b[1], c[1])) - origin_y) / cell)), h - 1);
	int marked = 0;
	for (int y = y0; y <= y1; ++y) {
		for (int x = x0; x <= x1; ++x) {
			const float px = origin_x + (float(x) + 0.5f) * cell, py = origin_y + (float(y) + 0.5f) * cell;
			const float wb = ((px - a[0]) * (c[1] - a[1]) - (c[0] - a[0]) * (py - a[1])) / area;
			const float wc = ((b[0] - a[0]) * (py - a[1]) - (px - a[0]) * (b[1] - a[1])) / area;
			const float wa = 1.0f - wb - wc;
			if (wa < -1e-4f || wb < -1e-4f || wc < -1e-4f) {
				continue;
			}
			if (wa * a[2] + wb * b[2] + wc * c[2] < level - 0.02f) {
				uint8_t &seed = seeds[size_t(y) * size_t(w) + size_t(x)];
				marked += seed == 0 ? 1 : 0;
				seed = 1;
			}
		}
	}
	return marked;
}

// A distance (metres) as a texel of the map: 0..SHORE_MAP_RANGE in 0..255 (ffp.frag: texel x SHORE_MAP_RANGE).
inline uint8_t Shore_Map_Texel(float distance)
{
	const float t = std::min(std::max(distance / SHORE_MAP_RANGE, 0.0f), 1.0f);
	return uint8_t(t * 255.0f + 0.5f);
}

// A water body: its box in x, y (world, metres) and its level (world z).
struct ShoreBody
{
	float Lo[2];
	float Hi[2];
	float Level;
};

// Adds a piece of water surface: merged into a body at its level whose box (widened by SHORE_MARGIN) it touches, else a
// new body. Non-finite bounds are ignored.
inline void Shore_Add_Body(std::vector<ShoreBody> &bodies, float lo_x, float lo_y, float hi_x, float hi_y, float level)
{
	if (!std::isfinite(lo_x) || !std::isfinite(lo_y) || !std::isfinite(hi_x) || !std::isfinite(hi_y) || !std::isfinite(level)) {
		return;
	}
	for (ShoreBody &body : bodies) {
		if (std::fabs(body.Level - level) < SHORE_LEVEL_MERGE && lo_x <= body.Hi[0] + SHORE_MARGIN && hi_x >= body.Lo[0] - SHORE_MARGIN &&
			lo_y <= body.Hi[1] + SHORE_MARGIN && hi_y >= body.Lo[1] - SHORE_MARGIN) {
			body.Lo[0] = std::min(body.Lo[0], lo_x);
			body.Lo[1] = std::min(body.Lo[1], lo_y);
			body.Hi[0] = std::max(body.Hi[0], hi_x);
			body.Hi[1] = std::max(body.Hi[1], hi_y);
			return;
		}
	}
	bodies.push_back({ { lo_x, lo_y }, { hi_x, hi_y }, level });
}

// The (up to SHORE_MAX_BODIES) bodies nearest to the camera at (x, y), by the distance to their boxes; returns the count.
inline int Shore_Pick(const std::vector<ShoreBody> &bodies, float x, float y, ShoreBody out[SHORE_MAX_BODIES])
{
	std::vector<std::pair<float, size_t>> order;
	order.reserve(bodies.size());
	for (size_t i = 0; i < bodies.size(); ++i) {
		const ShoreBody &b = bodies[i];
		const float dx = std::max(std::max(b.Lo[0] - x, x - b.Hi[0]), 0.0f);
		const float dy = std::max(std::max(b.Lo[1] - y, y - b.Hi[1]), 0.0f);
		order.emplace_back(dx * dx + dy * dy, i);
	}
	std::sort(order.begin(), order.end());
	const int count = int(std::min(order.size(), size_t(SHORE_MAX_BODIES)));
	for (int i = 0; i < count; ++i) {
		out[i] = bodies[order[size_t(i)].second];
	}
	return count;
}

} // namespace vkrhi
