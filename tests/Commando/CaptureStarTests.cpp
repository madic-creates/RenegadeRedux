// Where capture runs put the player and when they count it as fallen out of the map (capturestar.h).

#include "capturestar.h"

#include <iostream>
#include <vector>

namespace {

int Failures = 0;

void Expect_Spawn(bool star_ground, const std::vector<bool> &candidates, int expected, const char *what)
{
	const int got = Choose_Capture_Star_Spawn(star_ground, candidates);
	if (got != expected) {
		std::cerr << what << ": got " << got << ", expected " << expected << "\n";
		++Failures;
	}
}

void Expect_Out(float star_z, float floor_z, bool expected, const char *what)
{
	if (Is_Capture_Star_Out_Of_Map(star_z, floor_z) != expected) {
		std::cerr << what << ": star z " << star_z << " floor " << floor_z << ": expected " << expected << "\n";
		++Failures;
	}
}

} // namespace

int main()
{
	// Ground under the spawn: the player stays where the game put it, even when spawners exist.
	Expect_Spawn(true, {}, CAPTURE_STAR_KEEP, "ground, no spawners");
	Expect_Spawn(true, {true, true}, CAPTURE_STAR_KEEP, "ground, spawners");
	// No ground (a mission map loaded as a practice map has no multiplayer spawner: the game puts the player at the
	// origin, under M05 and M07): the first candidate spawner with ground under it.
	Expect_Spawn(false, {true, true}, 0, "no ground, primary has ground");
	Expect_Spawn(false, {false, true}, 1, "no ground, primary has none");
	// Nowhere safe: the run is flagged instead.
	Expect_Spawn(false, {}, CAPTURE_STAR_NOWHERE, "no ground, no spawners");
	Expect_Spawn(false, {false, false}, CAPTURE_STAR_NOWHERE, "no ground anywhere");

	// Out of the map: below the lowest point of the level's geometry (with a margin), not merely low.
	Expect_Out(-22.6f, -8.83f, true, "M05 origin fall");
	Expect_Out(-3.4f, -15.57f, false, "City basement spawn");
	Expect_Out(-9.5f, -8.83f, false, "within the margin");
	Expect_Out(-500.0f, -193.05f, true, "far below");
	return Failures == 0 ? 0 : 1;
}
