// Which rock draws the rock shader (rock.glsl, vk_rocks.cpp Rock_Draw) takes: rock pictures and soil over rock, but not a
// rock picture blended over ground of another kind (vk_rock_layer.h, td-2e4965).

#include "vk_rock_layer.h"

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
	using vkrhi::Rock_Layer_Shaded;
	Check(Rock_Layer_Shaded(false, false), "opaque rock: rock shader");
	Check(Rock_Layer_Shaded(false, true), "opaque rock, other layers seen at the place before: rock shader");
	Check(Rock_Layer_Shaded(true, false), "rock blended over rock alone: rock shader, fits the rock under it");
	Check(!Rock_Layer_Shaded(true, true), "rock picture painted over sand (M01 intro canyon rim): the ground's own bump map");

	// The stage whose picture the rock and terrain shaders take (td-c73cb8): stage 0 on unlit prelit draws, stage 1 on
	// lightmapped ones (PrelitMode 2: stage 0 the lightmap, lit by the material), none on other lit draws.
	using vkrhi::Rock_Picture_Stage;
	Check(Rock_Picture_Stage(false, false, false) == 0 && Rock_Picture_Stage(false, false, true) == 0, "vertex prelit: stage 0, opaque or layer");
	Check(Rock_Picture_Stage(true, false, false) == -1 && Rock_Picture_Stage(true, false, true) == -1, "lit, not lightmapped: none");
	Check(Rock_Picture_Stage(true, true, false) == 1, "lightmapped opaque: stage 1's picture");
	Check(Rock_Picture_Stage(true, true, true) == -1, "lightmapped layer: none (its alpha is not the vertices')");

	if (Failures == 0) {
		std::cout << "RockLayerTests: all passed\n";
	}
	return Failures == 0 ? 0 : 1;
}
