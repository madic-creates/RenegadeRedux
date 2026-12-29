// Motion blur (vk_post.h): the per-object motion blur decisions and reconstruction weights of post_mblur.comp.

#include "vk_post.h"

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

bool Near(float a, float b, float eps = 1e-4f)
{
	return std::fabs(a - b) <= eps;
}

} // namespace

int main()
{
	using namespace vkrhi;

	// Motion blur: per object. Camera share default 0, env clamps to 0..1.
	Check(Mblur_Camera_Share(nullptr) == 0.0f, "camera share default 0");
	Check(Near(Mblur_Camera_Share("0.3"), 0.3f) && Mblur_Camera_Share("5") == 1.0f && Mblur_Camera_Share("-1") == 0.0f, "share clamped");

	// Still world, camera turning: no blur at share 0, scaled at a share.
	const PostVec2 turn = { 30.0f, 0.0f };
	PostVec2 v = Mblur_Pixel_Motion(turn, turn, 0.0f);
	Check(v.x == 0.0f && v.y == 0.0f, "still world does not smear on a turn");
	v = Mblur_Pixel_Motion({ 30.5f, 0.4f }, turn, 0.5f);
	Check(Near(v.x, 15.0f) && Near(v.y, 0.0f), "camera share; sub-threshold difference is the still world");
	// A moving object: its full screen motion. Tracked by the camera (still on screen): stays sharp.
	v = Mblur_Pixel_Motion({ 0.0f, 12.0f }, { 0.0f, 0.0f }, 0.0f);
	Check(Near(v.y, 12.0f), "moving object blurs by its own motion");
	v = Mblur_Pixel_Motion({ 0.0f, 0.0f }, turn, 0.0f);
	Check(v.x == 0.0f && v.y == 0.0f, "object the camera follows stays sharp");

	// Exposure: 1/60 s shutter, half a frame at 30 fps and below, up to 3 frames.
	Check(Near(Mblur_Exposure(1.0 / 30.0), 0.5f) && Near(Mblur_Exposure(0.5), 0.5f), "half a frame at 30 fps and slower");
	Check(Near(Mblur_Exposure(1.0 / 60.0), 1.0f) && Near(Mblur_Exposure(1.0 / 144.0), 2.4f), "1/60 s shutter");
	Check(Near(Mblur_Exposure(1.0 / 1000.0), 3.0f) && Near(Mblur_Exposure(0.0), 0.5f), "capped; no time yet");

	// Reconstruction weights.
	Check(Near(Mblur_Cone(0.0f, 10.0f), 1.0f) && Near(Mblur_Cone(5.0f, 10.0f), 0.5f) && Mblur_Cone(12.0f, 10.0f) == 0.0f, "cone");
	Check(Near(Mblur_Cylinder(5.0f, 10.0f), 1.0f) && Mblur_Cylinder(11.0f, 10.0f) == 0.0f, "cylinder");
	Check(Mblur_Cylinder(3.0f, 0.0f) == 0.0f, "a still pixel has no cylinder");
	// A moving object in front smears onto the still background next to it.
	const float onto_background = Mblur_Sample_Weight(4.0f, 50.0f, 0.0f, 20.0f, 10.0f);
	Check(Near(onto_background, 0.6f), "object in front reaches the background pixel");
	// The background behind does not smear onto a still object in front of it.
	Check(Mblur_Sample_Weight(4.0f, 20.0f, 0.0f, 50.0f, 10.0f) == 0.0f, "background stays behind a still object");
	// Inside one moving object: full weight.
	Check(Mblur_Sample_Weight(4.0f, 20.0f, 10.0f, 20.0f, 10.0f) > 2.0f, "moving object blurs with itself");

	if (Failures != 0) {
		std::cerr << Failures << " failure(s)\n";
		return 1;
	}
	std::cout << "post effects tests passed\n";
	return 0;
}
