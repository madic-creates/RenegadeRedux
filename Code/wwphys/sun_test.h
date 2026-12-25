#pragma once

// Which points PhysClass::Update_Sun_Status casts sun rays from to decide whether an object keeps the engine sun. Portable, no
// engine types: the tests use it.

enum class SunTest {
	CENTRE,				// one ray from the centre of the bounding sphere (the original test)
	CENTRE_OR_CORNERS,	// the centre, then the corners of the bounding box until one sees the sun
};

// With ray traced shadows a world object keeps the sun while any corner of its box sees it, because the RT pass removes the sun
// per pixel; one ray from the centre would switch a vehicle half in a building's shadow between sunlit and unlit while it moves.
// centre_only marks objects the RT pass cannot shade (the first-person weapon: own projection, no world position), which would
// otherwise keep the sun in a building's shade with nothing removing it again.
inline SunTest Sun_Test_For(bool ray_traced_shadows, bool centre_only)
{
	return (ray_traced_shadows && !centre_only) ? SunTest::CENTRE_OR_CORNERS : SunTest::CENTRE;
}
