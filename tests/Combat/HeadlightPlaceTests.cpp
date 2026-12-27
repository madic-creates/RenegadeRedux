// Headlight lamp out of its own vehicle (headlight_place.h): a point inside a box moves along a direction to the box's
// face, a point outside stays.

#include "headlight_place.h"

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

bool Near(float a, float b, float tolerance) { return std::fabs(a - b) <= tolerance; }

} // namespace

int main()
{
	const float centre[3] = { 0.0f, 0.0f, 0.0f };
	const float extent[3] = { 2.0f, 1.0f, 1.5f };
	const float forward[3] = { 1.0f, 0.0f, 0.0f };
	const float back[3] = { -1.0f, 0.0f, 0.0f };

	// Inside: the distance to the face the direction points at.
	const float inside[3] = { 0.5f, 0.2f, 1.0f };
	Check(Near(Box_Exit_Distance(inside, forward, centre, extent), 1.5f, 1e-5f), "inside, forward: 1.5 m to the front face");
	Check(Near(Box_Exit_Distance(inside, back, centre, extent), 2.5f, 1e-5f), "inside, backward: 2.5 m to the back face");

	// Outside, or on the face: nothing to move.
	const float ahead[3] = { 2.5f, 0.0f, 0.0f };
	Check(Box_Exit_Distance(ahead, forward, centre, extent) == 0.0f, "ahead of the box: 0");
	const float above[3] = { 0.0f, 0.0f, 1.6f };
	Check(Box_Exit_Distance(above, forward, centre, extent) == 0.0f, "above the box: 0");
	const float on_face[3] = { 2.0f, 0.0f, 0.0f };
	Check(Box_Exit_Distance(on_face, forward, centre, extent) == 0.0f, "on the front face: 0");

	// A slanted direction leaves through the nearest face it reaches (here the top one).
	const float up_forward[3] = { 0.6f, 0.0f, 0.8f };
	Check(Near(Box_Exit_Distance(inside, up_forward, centre, extent), 0.625f, 1e-5f), "slanted: leaves through the top after 0.625 m");

	// An offset box.
	const float moved[3] = { 10.0f, -5.0f, 2.0f };
	const float in_moved[3] = { 9.0f, -5.0f, 2.0f };
	Check(Near(Box_Exit_Distance(in_moved, forward, moved, extent), 3.0f, 1e-5f), "offset box: 3 m to its front face");

	// A degenerate direction never moves the lamp.
	const float none[3] = { 0.0f, 0.0f, 0.0f };
	Check(Box_Exit_Distance(inside, none, centre, extent) == 0.0f, "zero direction: 0");

	// The GDI harvester on C&C_Field, facing -x: its HEADLIGHT bones sit at the back of the cab roof, inside V_CAB3;
	// the lamp moves 3.77 m forward to the cab's front face.
	const float cab_centre[3] = { 73.07f, -57.53f, 1.74f };
	const float cab_extent[3] = { 2.09f, 2.37f, 1.33f };
	const float lamp[3] = { 74.75f, -57.53f, 2.77f };
	Check(Near(Box_Exit_Distance(lamp, back, cab_centre, cab_extent), 3.77f, 1e-4f), "harvester lamp leaves the cab after 3.77 m");

	if (Failures == 0) {
		std::cout << "HeadlightPlaceTests: all passed\n";
	}
	return Failures == 0 ? 0 : 1;
}
