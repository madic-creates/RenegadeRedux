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
	Check(Crater_Wanted(true, CRATER_MIN_RADIUS, 1.0f), "a heavy blast on flat ground leaves a crater");
	Check(Crater_Wanted(true, 6.0f, 0.7f), "on a slope too");
	Check(!Crater_Wanted(false, 6.0f, 1.0f), "none with the option off");
	Check(!Crater_Wanted(true, CRATER_MIN_RADIUS * 0.9f, 1.0f), "none from a light blast (grenades: radius 0)");
	Check(!Crater_Wanted(true, 6.0f, 0.5f), "none on a wall");
	Check(!Crater_Wanted(true, 6.0f, -1.0f), "none on a ceiling");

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

	if (Failures != 0) {
		std::cerr << Failures << " failure(s)\n";
		return 1;
	}
	std::cout << "impact crater tests passed\n";
	return 0;
}
