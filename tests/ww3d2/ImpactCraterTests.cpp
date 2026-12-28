// Lasting impact craters (rhi_crater.h): which blasts leave one, how large, and the shape of the ground in it (bowl,
// raised rim, flat beyond the mark), which trace.frag mirrors.

#include "rhi_crater.h"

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
	// Only heavy blasts on ground that faces up, and only with the option on.
	Check(Crater_Wanted(true, CRATER_MIN_RADIUS, 1.0f, true), "a heavy blast on flat ground leaves a crater");
	Check(Crater_Wanted(true, 6.0f, 0.7f, true), "on a slope too");
	Check(!Crater_Wanted(false, 6.0f, 1.0f, true), "none with the option off");
	Check(!Crater_Wanted(true, CRATER_MIN_RADIUS * 0.9f, 1.0f, true), "none from a light blast (grenades: radius 0)");
	Check(!Crater_Wanted(true, 6.0f, 0.5f, true), "none on a wall");
	Check(!Crater_Wanted(true, 6.0f, -1.0f, true), "none on a ceiling");
	Check(!Crater_Wanted(true, 6.0f, 1.0f, false), "none in concrete or metal (a building's ramp or base)");

	// Size follows the blast and stays bounded.
	// Tank shells, rockets and barrels have a decal radius of 2 m (seen in the effects capture set): a crater of over 4 m
	// across that reads from a distance.
	Check(Crater_Half_Size(2.0f) > 2.0f && Crater_Half_Size(2.0f) < 2.6f, "a 2 m blast: a crater of over 4 m across");
	Check(Crater_Half_Size(4.0f) > Crater_Half_Size(2.0f), "larger blast, larger crater");
	Check(Crater_Half_Size(50.0f) == CRATER_MAX_HALF, "bounded");

	// Profile (r = 1 is the edge of the mark): a bowl below the ground, a rim above it, nothing at the edge.
	Check(Crater_Height(0.0f) < -0.10f, "the middle lies clearly below the ground");
	Check(Crater_Height(0.0f) < Crater_Height(0.3f) && Crater_Height(0.3f) < Crater_Height(0.5f), "the bowl rises toward its rim");
	Check(Crater_Height(CRATER_RIM) > 0.02f, "the rim stands above the ground");
	Check(Crater_Height(CRATER_RIM) > Crater_Height(0.85f), "the ground falls off outside the rim");
	Check(std::fabs(Crater_Height(1.0f)) < 1e-6f && std::fabs(Crater_Height(1.5f)) < 1e-6f, "flat at and beyond the edge of the mark");
	float lowest = 0.0f, highest = 0.0f;
	for (int i = 0; i <= 200; ++i) {
		const float h = Crater_Height(float(i) / 100.0f);
		lowest = std::fmin(lowest, h);
		highest = std::fmax(highest, h);
	}
	Check(lowest >= -0.2f && highest <= 0.1f, "shallow: depth and rim within a fifth of the size");

	// Only the ground the crater was made on: a ramp or the foot of a building that rises above the mark's plane keeps
	// its look (a dark half-disc on the refinery's sloped base in the first captures), the bowl and dips below stay.
	for (float half : {Crater_Half_Size(2.0f), CRATER_MAX_HALF}) {
		Check(Crater_Plane_Fade(0.0f, half) == 1.0f, "full on the plane");
		Check(Crater_Plane_Fade(-CRATER_DEPTH * half - 0.3f, half) == 1.0f, "full in a dip below the plane");
		Check(Crater_Plane_Fade(CRATER_RIM_HEIGHT * half, half) == 1.0f, "full on the rim's height");
		Check(Crater_Plane_Fade(0.45f, half) == 0.0f, "nothing 45 cm above the plane (a ramp, a step, a building base)");
		Check(Crater_Plane_Fade(0.3f, half) < Crater_Plane_Fade(0.2f, half), "fades with the height");
	}
	// Facing: only what lies like the ground under it, a few degrees off at most for the full mark.
	Check(Crater_Facing_Fade(0.99f) == 1.0f, "full on ground lying as the mark");
	Check(Crater_Facing_Fade(std::cos(20.0f * 3.14159265f / 180.0f)) < 0.5f, "weak on a 20 degree tilt");
	Check(Crater_Facing_Fade(std::cos(30.0f * 3.14159265f / 180.0f)) == 0.0f, "nothing on a 30 degree ramp");

	if (Failures != 0) {
		std::cerr << Failures << " failure(s)\n";
		return 1;
	}
	std::cout << "impact crater tests passed\n";
	return 0;
}
