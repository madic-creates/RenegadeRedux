// Relighting exposure after a camera cut (vk_rt_exposure.h): the first sums measured after a cut set the exposure at once,
// otherwise it eases towards the measured target. Camera cut: more than 10 m or 60 degrees in one frame.

#include "vk_rt_exposure.h"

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

bool Near(float a, float b)
{
	return std::fabs(a - b) < 1e-5f;
}

} // namespace

int main()
{
	using namespace vkrhi;

	// Camera cuts: the same rule as the temporal upscaler's history reset.
	const float eye[3] = { 0.0f, 0.0f, 0.0f };
	const float ahead[3] = { 1.0f, 0.0f, 0.0f };
	const float near_eye[3] = { 3.0f, 4.0f, 0.0f };		// 5 m
	const float far_eye[3] = { 8.0f, 6.0f, 1.0f };		// just over 10 m
	const float turned[3] = { 0.0f, 1.0f, 0.0f };		// 90 degrees
	const float slightly[3] = { 0.9f, 0.43589f, 0.0f };	// about 26 degrees
	Check(!Camera_Cut(eye, ahead, eye, ahead), "a still camera is no cut");
	Check(!Camera_Cut(near_eye, ahead, eye, ahead), "5 m in a frame is no cut");
	Check(Camera_Cut(far_eye, ahead, eye, ahead), "more than 10 m in a frame is a cut");
	Check(Camera_Cut(eye, turned, eye, ahead), "a 90 degree turn in a frame is a cut");
	Check(!Camera_Cut(eye, slightly, eye, ahead), "a 26 degree turn in a frame is no cut");

	// Without a cut the exposure eases towards the target by RT_RELIGHT_EXPOSURE_RATE per frame.
	unsigned applied = 0;
	float exposure = Rt_Relight_Exposure_Next(0.8f, 0.5f, 0u, applied);
	Check(Near(exposure, 0.8f + (0.5f - 0.8f) * RT_RELIGHT_EXPOSURE_RATE), "eases towards the target without a cut");
	Check(applied == 0u, "no cut: the followed cut stays");

	// The first sums measured after a cut set it at once (capture views and respawns show the new place correctly lit in
	// their first frames, not with the last place's exposure: td issue Islands tower shadow).
	exposure = Rt_Relight_Exposure_Next(0.8f, 0.5f, 1u, applied);
	Check(Near(exposure, 0.5f), "first sums after a cut: exposure = target");
	Check(applied == 1u, "the cut is now followed");

	// Later sums of the same cut ease again.
	exposure = Rt_Relight_Exposure_Next(0.5f, 0.6f, 1u, applied);
	Check(Near(exposure, 0.5f + 0.1f * RT_RELIGHT_EXPOSURE_RATE), "later sums of the same cut ease");

	// Several cuts before the sums come back: one snap to the newest.
	exposure = Rt_Relight_Exposure_Next(0.5f, 0.7f, 3u, applied);
	Check(Near(exposure, 0.7f) && applied == 3u, "sums after several cuts snap once");

	// The target (log2 means of the new and the baked light) is limited as before (0.25..4).
	Check(Near(Rt_Relight_Exposure_Target(10.0f, 0.0f), 0.25f), "target floor 0.25");
	Check(Near(Rt_Relight_Exposure_Target(0.0f, 10.0f), 4.0f), "target ceiling 4");
	Check(Near(Rt_Relight_Exposure_Target(1.0f, 0.0f), 0.5f), "target = 2^(baked - new)");

	if (Failures == 0) {
		std::cout << "RtRelightExposureTests: all passed\n";
	}
	return Failures == 0 ? 0 : 1;
}
