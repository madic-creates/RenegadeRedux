// Wet sand along shorelines (vk_shore.h): the band by the distance to the water, its swash, the distance map, and which water
// bodies the ground draws are given.

#include "vk_shore.h"

#include <cmath>
#include <cstdint>
#include <iostream>
#include <vector>

namespace {

int Failures = 0;

void Check(bool ok, const char *what)
{
	if (!ok) {
		std::cerr << "FAIL: " << what << "\n";
		++Failures;
	}
}

bool Near(float a, float b, float tolerance) { return std::fabs(a - b) <= tolerance; }

} // namespace

int main()
{
	using namespace vkrhi;

	// Swash: 0..1, periodic with SHORE_SWASH_PERIOD, and it moves.
	bool in_range = true;
	for (float t = 0.0f; t < 20.0f; t += 0.37f) {
		const float s = Shore_Swash(t, 1.3f);
		in_range = in_range && s >= 0.0f && s <= 1.0f;
	}
	Check(in_range, "swash stays within 0..1");
	Check(Near(Shore_Swash(2.0f, 0.4f), Shore_Swash(2.0f + SHORE_SWASH_PERIOD, 0.4f), 1e-4f), "swash repeats every period");
	Check(std::fabs(Shore_Swash(0.0f, 0.0f) - Shore_Swash(SHORE_SWASH_PERIOD * 0.5f, 0.0f)) > 0.9f, "swash advances and recedes");

	// Albedo darkening: none dry, SHORE_DARKEN fully wet at strength 1.
	Check(Near(Shore_Darken(0.0f, 1.0f), 1.0f, 1e-6f), "dry ground keeps its colour");
	Check(Near(Shore_Darken(1.0f, 1.0f), SHORE_DARKEN, 1e-6f), "wet ground takes SHORE_DARKEN");
	Check(Near(Shore_Darken(1.0f, 0.0f), 1.0f, 1e-6f), "strength 0 is off");
	Check(SHORE_DARKEN > 0.5f && SHORE_DARKEN < 0.8f, "darkening in the 0.6-0.7 range of the issue");

	// Water bodies: pieces of one sea (same level, touching) merge, a pond at another level stays apart.
	std::vector<ShoreBody> bodies;
	Shore_Add_Body(bodies, -100.0f, -100.0f, 0.0f, 0.0f, 1.0f);
	Shore_Add_Body(bodies, -10.0f, -50.0f, 50.0f, 20.0f, 1.02f);
	Check(bodies.size() == 1, "two pieces of one sea merge");
	Check(bodies.size() == 1 && bodies[0].Hi[0] == 50.0f && bodies[0].Lo[1] == -100.0f, "the merged box covers both");
	Shore_Add_Body(bodies, -20.0f, -20.0f, 20.0f, 20.0f, 6.0f);
	Check(bodies.size() == 2, "a pond at another level stays apart");
	Shore_Add_Body(bodies, 500.0f, 500.0f, 600.0f, 600.0f, 1.0f);
	Check(bodies.size() == 3, "a far lake at the sea's level stays apart");
	Shore_Add_Body(bodies, NAN, 0.0f, 1.0f, 1.0f, 0.0f);
	Check(bodies.size() == 3, "a body with NaN bounds is ignored");

	// The bodies a frame gives the ground draws: at most SHORE_MAX_BODIES, the nearest first; unused slots far below.
	for (int i = 0; i < 6; ++i) {
		Shore_Add_Body(bodies, 1000.0f + i * 200.0f, 0.0f, 1050.0f + i * 200.0f, 50.0f, 20.0f + i * 5.0f);
	}
	ShoreBody picked[SHORE_MAX_BODIES];
	const int count = Shore_Pick(bodies, 0.0f, 0.0f, picked);
	Check(count == SHORE_MAX_BODIES, "at most SHORE_MAX_BODIES bodies");
	bool has_pond = false, has_sea = false;
	for (int i = 0; i < count; ++i) {
		has_pond = has_pond || picked[i].Level == 6.0f;
		has_sea = has_sea || Near(picked[i].Level, 1.0f, 0.03f);
	}
	Check(has_pond && has_sea, "the bodies around the camera are kept");
	std::vector<ShoreBody> none;
	Check(Shore_Pick(none, 0.0f, 0.0f, picked) == 0, "no water, no bodies");

	// Distance to the water: 0 on cells with ground under water, growing by the cell size away from them; no water at all: far.
	{
		const int w = 8, h = 4;
		std::vector<uint8_t> seeds(size_t(w * h), 0);
		seeds[size_t(1 * w + 0)] = 1;		// (x 0, y 1)
		std::vector<float> distance;
		Shore_Distance_Field(seeds, w, h, 2.0f, distance);
		Check(distance.size() == size_t(w * h), "one distance per cell");
		Check(distance[size_t(1 * w + 0)] == 0.0f, "0 on the water");
		Check(Near(distance[size_t(1 * w + 3)], 6.0f, 1e-4f), "three cells along: 3 x the cell size");
		Check(Near(distance[size_t(2 * w + 1)], 2.0f * 1.4142f, 0.2f), "one cell diagonally: about 1.41 cells");
		bool rising = true;
		for (int x = 1; x < w; ++x) {
			rising = rising && distance[size_t(1 * w + x)] > distance[size_t(1 * w + x - 1)];
		}
		Check(rising, "the distance grows away from the water");
		std::vector<uint8_t> dry(size_t(w * h), 0);
		Shore_Distance_Field(dry, w, h, 2.0f, distance);
		Check(distance[0] >= SHORE_MAP_RANGE, "no water: beyond the map's range");
	}
	// A large sea-floor triangle marks the cells under it where it lies below the level, not where it rises above.
	{
		const int w = 20, h = 20;
		std::vector<uint8_t> seeds(size_t(w * h), 0);
		const float a[3] = { 0.0f, 0.0f, -2.0f }, b[3] = { 20.0f, 0.0f, 2.0f }, c[3] = { 0.0f, 20.0f, -2.0f };
		const int marked = Shore_Mark_Triangle(seeds, w, h, 0.0f, 0.0f, 1.0f, a, b, c, 0.0f);
		Check(marked > 50, "the triangle marks many cells");
		Check(seeds[size_t(5 * w + 2)] == 1, "low corner under water");
		Check(seeds[size_t(1 * w + 17)] == 0, "high corner above water");
		Check(seeds[size_t(18 * w + 18)] == 0, "outside the triangle not marked");
	}
	// Map texel encoding: 0..SHORE_MAP_RANGE metres in 0..255.
	Check(Shore_Map_Texel(0.0f) == 0 && Shore_Map_Texel(SHORE_MAP_RANGE * 2.0f) == 255, "texel range");
	Check(Shore_Map_Texel(SHORE_MAP_RANGE * 0.5f) == 128, "texel middle");
	// Wet by distance: wet next to the water, dry beyond the band.
	Check(Near(Shore_Distance_Wetness(0.5f, 0.5f), 1.0f, 1e-6f), "wet half a metre from the water");
	Check(Shore_Distance_Wetness(SHORE_WET_DISTANCE + SHORE_SWASH_DISTANCE + 0.01f, 1.0f) == 0.0f, "dry beyond the band");
	Check(Shore_Distance_Wetness(SHORE_WET_DISTANCE + SHORE_SWASH_DISTANCE + SHORE_DISTANCE_FADE + 0.01f, 1.0f) == 0.0f, "dry beyond the band's fade");
	const float probe = SHORE_WET_DISTANCE + 0.3f;
	Check(Shore_Distance_Wetness(probe, 1.0f) > Shore_Distance_Wetness(probe, 0.0f) + 0.3f, "the swash moves the band up the beach");
	Check(Shore_Distance_Wetness(NAN, 0.5f) == 0.0f, "NaN distance gives dry");
	// At the lowest swash the strip next to the water stays wet: the band's top moves, the band does not vanish.
	Check(Near(Shore_Distance_Wetness(SHORE_ALWAYS_WET, 0.0f), 1.0f, 1e-6f), "next to the water wet at the lowest swash");
	Check(Shore_Distance_Wetness(SHORE_ALWAYS_WET + 0.5f, 0.0f) > 0.5f, "a band left at the lowest swash");
	// The band reaches well up a beach (the issue: a band, not a hairline) but stays within the map's range.
	Check(SHORE_WET_DISTANCE - SHORE_SWASH_DISTANCE >= 1.5f && SHORE_WET_DISTANCE + SHORE_SWASH_DISTANCE + SHORE_DISTANCE_FADE < SHORE_MAP_RANGE * 0.5f, "band width");

	if (Failures == 0) {
		std::cout << "ShoreWetTests: all passed\n";
	}
	return Failures == 0 ? 0 : 1;
}
