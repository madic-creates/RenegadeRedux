// When the volumetric smoke marches at half resolution (vk_smoke_half.h): fire that fills the view (as before), and now
// also smoke that covers much of the screen (a plume drifting over the camera), with a hysteresis so the mode does not
// flip every frame while the coverage hovers around the threshold.

#include "vk_smoke_half.h"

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

	// Projected area of a sphere as a fraction of the picture (scale = 0.785 x |m00 x m11| of the projection): the
	// fire trigger's measure, as before.
	const float scale = 0.785f * 1.0f;
	Check(Smoke_Screen_Share(1.0f, 100.0f, scale) > 0.0f, "a far sphere covers a little");
	Check(Smoke_Screen_Share(1.0f, 100.0f, scale) < 0.01f, "a far sphere covers little");
	Check(Smoke_Screen_Share(2.0f, 100.0f, scale) > Smoke_Screen_Share(1.0f, 100.0f, scale), "a bigger sphere covers more");
	Check(Smoke_Screen_Share(1.0f, 0.0f, scale) == 1.0f, "the eye inside a sphere: the whole picture");
	Check(Smoke_Screen_Share(5.0f, 1.0f, scale) == 1.0f, "capped at the whole picture");

	// The smoke trigger's measure: the part of the picture the sphere's screen rectangle covers, clipped to the view
	// (view space x, y and the distance ahead of its centre; p00, p11 of the projection). Spheres behind or beside the
	// camera count nothing.
	const float ahead = Smoke_View_Share(0.0f, 0.0f, 10.0f, 1.0f, 1.0f, 1.0f);
	Check(ahead > 0.0f && ahead < 0.02f, "a sphere ahead covers a little of the view");
	Check(Smoke_View_Share(0.0f, 0.0f, 2.0f, 1.0f, 1.0f, 1.0f) > ahead, "nearer covers more");
	Check(Smoke_View_Share(0.0f, 0.0f, -10.0f, 1.0f, 1.0f, 1.0f) == 0.0f, "behind the camera: nothing");
	Check(Smoke_View_Share(30.0f, 0.0f, 10.0f, 1.0f, 1.0f, 1.0f) == 0.0f, "off to the side: nothing");
	Check(Smoke_View_Share(5.0f, 0.0f, 0.2f, 1.0f, 1.0f, 1.0f) == 0.0f, "beside the camera, small: nothing");
	const float edge = Smoke_View_Share(10.0f, 0.0f, 10.0f, 1.0f, 1.0f, 1.0f);
	Check(edge > 0.0f && edge < ahead, "on the edge of the view: only the part inside");
	Check(Smoke_View_Share(0.0f, 0.0f, 0.5f, 1.0f, 1.0f, 1.0f) == 1.0f, "the eye inside it: the whole view");
	Check(Smoke_View_Share(0.0f, 0.0f, 1.5f, 1.0f, 1.0f, 1.0f) <= 1.0f, "never more than the view");
	// A big sphere close beside the camera reaches into the view (a plume drifting past it, measured in the game:
	// 5 m to the side, radius 3.1 m, 90 degree wide view): its centre projects far off the screen, its edge does not.
	const float beside = Smoke_View_Share(5.0f, 0.0f, 0.3f, 3.14f, 0.8f, 1.9f);
	Check(beside > 0.02f && beside < 0.2f, "a big sphere close beside the camera: the part at the edge");
	Check(Smoke_View_Share(5.0f, 0.0f, 2.5f, 4.5f, 0.8f, 1.9f) > 0.3f, "a big sphere close ahead and to the side: much");

	// Overlapping particles of one plume do not add up past the view: the union, as if independent.
	Check(Smoke_Union(0.0f, 0.5f) == 0.5f, "union with nothing");
	Check(Smoke_Union(0.5f, 0.5f) == 0.75f, "two halves overlap");
	Check(Smoke_Union(1.0f, 0.3f) == 1.0f, "full stays full");

	// Fire keeps its old trigger.
	SmokeHalfParams params;
	Check(!Smoke_Half_Decide(false, 0.0f, 0.0f, params), "nothing on screen: full resolution");
	Check(Smoke_Half_Decide(false, 0.31f, 0.0f, params), "fire over 0.30: half resolution");
	Check(!Smoke_Half_Decide(false, 0.29f, 0.0f, params), "fire under 0.30: full resolution");

	// Smoke coverage triggers it too, with a hysteresis.
	Check(Smoke_Half_Decide(false, 0.0f, params.smoke_on + 0.01f, params), "smoke over the threshold: half resolution");
	Check(!Smoke_Half_Decide(false, 0.0f, params.smoke_on - 0.01f, params), "smoke under the threshold stays full");
	const float between = 0.5f * (params.smoke_on + params.smoke_off);
	Check(Smoke_Half_Decide(true, 0.0f, between, params), "between off and on: stays half once half");
	Check(!Smoke_Half_Decide(false, 0.0f, between, params), "between off and on: stays full once full");
	Check(!Smoke_Half_Decide(true, 0.0f, params.smoke_off - 0.01f, params), "under the off threshold: back to full");
	Check(params.smoke_off < params.smoke_on, "the off threshold lies under the on threshold");

	// A threshold of 0 (OPENW3D_SMOKE_HALF_COVERAGE=0) disables the smoke trigger; fire still works.
	SmokeHalfParams no_smoke;
	no_smoke.smoke_on = no_smoke.smoke_off = 0.0f;
	Check(!Smoke_Half_Decide(false, 0.0f, 100.0f, no_smoke), "smoke trigger off: full resolution");
	Check(!Smoke_Half_Decide(true, 0.0f, 100.0f, no_smoke), "smoke trigger off: back to full");
	Check(Smoke_Half_Decide(false, 0.5f, 0.0f, no_smoke), "smoke trigger off: fire still halves");

	if (Failures == 0) {
		std::cout << "smoke half tests passed\n";
	}
	return Failures == 0 ? 0 : 1;
}
