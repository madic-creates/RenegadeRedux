// Which points PhysClass::Update_Sun_Status casts sun rays from (sun_test.h).

#include "sun_test.h"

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
	// Without ray traced shadows nothing removes the sun per pixel, so the original centre test decides alone.
	Check(Sun_Test_For(false, false) == SunTest::CENTRE, "no RT shadows: centre test");
	Check(Sun_Test_For(false, true) == SunTest::CENTRE, "no RT shadows, centre only: centre test");

	// With ray traced shadows a world object keeps the sun while any corner of its box sees it; the RT pass removes it per pixel.
	Check(Sun_Test_For(true, false) == SunTest::CENTRE_OR_CORNERS, "RT shadows: centre or corners");

	// The first-person weapon has its own projection and no world position in the RT pass, so nothing would remove the sun
	// again: it must use the centre test even with RT shadows, or it lights up in a building's shade.
	Check(Sun_Test_For(true, true) == SunTest::CENTRE, "RT shadows, centre only (view model): centre test");

	if (Failures == 0) {
		std::cout << "sun test: all checks passed\n";
	}
	return Failures == 0 ? 0 : 1;
}
