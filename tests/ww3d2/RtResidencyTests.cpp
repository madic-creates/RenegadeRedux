// How long the RT scene keeps geometry the camera stopped drawing (vk_rt_residency.h): seconds, not frames, so the window
// is the same at 30 and 240 fps; the short window while the BLAS heap is near its budget; the frame windows on request.

#include "vk_rt_residency.h"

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

// Frames until something last drawn at frame 0 expires, at this frame rate.
uint32_t Frames_Kept(const vkrhi::RtKeepPolicy &policy, bool pressure, double fps)
{
	for (uint32_t frame = 1; frame < 1000000; ++frame) {
		if (vkrhi::Rt_Keep_Expired(policy, pressure, frame, 0, frame / fps, 0.0)) {
			return frame;
		}
	}
	return 0;
}

} // namespace

int main()
{
	using namespace vkrhi;

	// Policy from OPENW3D_RT_KEEP_SECONDS.
	Check(!Rt_Keep_Policy(nullptr).Frames && Rt_Keep_Policy(nullptr).Seconds == RT_KEEP_SECONDS, "default: seconds");
	Check(!Rt_Keep_Policy("").Frames, "empty: default");
	Check(Rt_Keep_Policy("0").Frames, "0: frame windows");
	Check(Rt_Keep_Policy("-3").Frames, "negative: frame windows");
	Check(Rt_Keep_Policy("40").Seconds == 40.0, "explicit seconds");

	// The same wall-clock window at any frame rate, longer than the 2.5 s 600 frames gave at 240 fps.
	const RtKeepPolicy policy;
	const double kept_240 = Frames_Kept(policy, false, 240.0) / 240.0;
	const double kept_30 = Frames_Kept(policy, false, 30.0) / 30.0;
	Check(kept_240 > RT_KEEP_SECONDS && kept_240 < RT_KEEP_SECONDS + 0.01, "240 fps keeps the window");
	Check(kept_30 > RT_KEEP_SECONDS && kept_30 < RT_KEEP_SECONDS + 0.04, "30 fps keeps the window");
	Check(RT_KEEP_SECONDS >= 5.0, "a 5 s look away keeps the caster behind the camera");
	Check(!Rt_Keep_Expired(policy, false, 1200, 0, 5.0, 0.0), "5 s at 240 fps: still kept");

	// Memory pressure: the short window, never longer than a shorter chosen one.
	Check(!Rt_Keep_Pressure(0, 0), "no budget known: no pressure");
	Check(!Rt_Keep_Pressure(800, 1000), "80 %: no pressure");
	Check(Rt_Keep_Pressure(900, 1000), "90 %: pressure");
	Check(Rt_Keep_Pressure(1200, 1000), "over budget: pressure");
	Check(Rt_Keep_Window(policy, true) == RT_KEEP_PRESSURE_SECONDS, "pressure: short window");
	Check(Rt_Keep_Expired(policy, true, 1000, 0, 3.0, 0.0), "pressure: 3 s expires");
	RtKeepPolicy short_policy;
	short_policy.Seconds = 1.0;
	Check(Rt_Keep_Window(short_policy, true) == 1.0, "pressure never lengthens a shorter window");

	// The frame windows from before ignore time and pressure.
	RtKeepPolicy frames;
	frames.Frames = true;
	Check(Frames_Kept(frames, false, 240.0) == RT_KEEP_FRAMES + 1, "frame windows: 600 frames at 240 fps");
	Check(Frames_Kept(frames, true, 30.0) == RT_KEEP_FRAMES + 1, "frame windows: 600 frames at 30 fps, pressure ignored");
	Check(!Rt_Keep_Expired(frames, false, 5, 0xFFFFFFFEu, 0.0, 0.0), "frame counter wrap");

	if (Failures == 0) {
		std::cout << "RtResidencyTests: all passed\n";
	}
	return Failures == 0 ? 0 : 1;
}
