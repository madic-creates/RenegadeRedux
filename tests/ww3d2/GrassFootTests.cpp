// Grass on the foot of green rock walls (vk_grass_foot.h, Device::Grass_Plant_Foot): blades go on from the grassy ground
// onto the steep face and thin out, so the grass does not end in a straight line where the wall starts.

#include "vk_grass_foot.h"

#include <cmath>
#include <iostream>

namespace {

int Failures = 0;

void Check(bool ok, const char *what)
{
	if (!ok) {
		std::cerr << "FAIL: " << what << "\n";
		++Failures;
	}
}

} // namespace

int main()
{
	using namespace vkrhi;

	// What grows by slope alone, as before: full from 0.72, none below 0.50.
	Check(Grass_Slope_Share(1.0f) == 1.0f && Grass_Slope_Share(0.72f) > 0.999f, "gentle ground: full");
	Check(Grass_Slope_Share(0.50f) == 0.0f && Grass_Slope_Share(-1.0f) == 0.0f, "steep ground and ceilings: none by slope alone");

	// The walls of the M01 gorge: normal.z 0.15 to 0.48, painted weight 1 at the foot.
	for (float up : { 0.15f, 0.26f, 0.40f, 0.48f }) {
		Check(Grass_Foot_Share(up, 0.0f, 1.0f) >= 0.5f, "blades go on at the foot of a green wall");
		Check(Grass_Foot_Share(up, GRASS_FOOT_REACH, 1.0f) == 0.0f, "none beyond the reach: steep upper parts stay free");
		Check(Grass_Foot_Share(up, 0.0f, 0.35f) == 0.0f, "rock that shows through the faded paint: none");
		bool falling = true, soft = true;
		for (int i = 1; i <= 300; ++i) {
			const float here = Grass_Foot_Share(up, float(i) * 0.01f, 1.0f), before = Grass_Foot_Share(up, float(i - 1) * 0.01f, 1.0f);
			falling &= here <= before;
			soft &= before - here < 0.03f;
		}
		Check(falling && soft, "thins out gradually with the distance from the foot");
		Check(Grass_Foot_Share(up, 0.5f, 0.55f) < Grass_Foot_Share(up, 0.5f, 0.8f), "thins out with the painted weight");
	}
	Check(Grass_Foot_Share(0.15f, 1.0f, 1.0f) < Grass_Foot_Share(0.45f, 1.0f, 1.0f), "steeper walls: fewer");
	Check(Grass_Foot_Share(0.0f, 0.0f, 1.0f) == 0.0f && Grass_Foot_Share(-0.5f, 0.0f, 1.0f) == 0.0f, "vertical faces and overhangs: none");

	// The foot patch only adds what the slope rule leaves out.
	Check(Grass_Foot_Extra(0.9f, 0.0f, 1.0f) == 0.0f, "gentle ground: nothing extra");
	Check(std::fabs(Grass_Foot_Extra(0.55f, 0.2f, 1.0f) + Grass_Slope_Share(0.55f) - Grass_Foot_Share(0.55f, 0.2f, 1.0f)) < 1e-5f, "between: filled up to the foot's share");
	Check(Grass_Foot_Extra(0.70f, 2.5f, 1.0f) == 0.0f, "never negative");

	// Steepness that carries a fringe, and the ground it starts from.
	Check(Grass_Is_Foot_Ground(0.9f) && !Grass_Is_Foot_Ground(0.48f), "ground a fringe starts from");

	// The nearest grassy ground at or below the point, 3D.
	const float ground[9] = { 0, 0, 0, 4, 0, 0, 0, -4, 0 };
	const float above[3] = { 1.0f, 0.5f, 1.2f }, below[3] = { 1.0f, 0.5f, -1.0f };
	Check(std::fabs(Grass_Foot_Distance(above, ground) - 1.3f) < 1e-4f, "distance to the ground at the foot");
	Check(Grass_Foot_Distance(below, ground) >= GRASS_FOOT_REACH, "a wall that drops away below grass has no fringe");

	// The cut for the ground clutter (vk_scatter_place.h) is lifted at green walls only.
	const float wall[9] = { 0, 0, 0, 2, 0, 0, 0, 0, 2 }, green[3] = { 1.0f, 1.0f, 0.0f }, bare[3] = {};
	const float foot[3] = { 0.5f, 0.0f, 0.0f }, top[3] = { 0.0f, 0.0f, 2.0f }, middle[3] = { 0.0f, 0.0f, 1.0f };
	Check(Grass_Wall_Bare(foot, wall, green) < 1e-5f, "green foot: grass keeps its height");
	Check(std::fabs(Grass_Wall_Bare(top, wall, green) - 1.0f) < 1e-5f, "bare top: cut as before");
	Check(Grass_Wall_Bare(middle, wall, green) > 0.0f && Grass_Wall_Bare(middle, wall, green) < 1.0f, "between: in part");
	Check(Grass_Wall_Bare(foot, wall, bare) == 1.0f, "bare wall or masonry: cut as before");

	if (Failures == 0) {
		std::cout << "grass foot tests passed\n";
	}
	return Failures == 0 ? 0 : 1;
}
