// Eye adaptation (vk_eye_adapt.h, hdr_eye_histogram / hdr_eye_adapt.comp): a log-luminance histogram of the scene, the mean
// of its 50th..95th percentile, a target exposure clamped around the grade's, eased slower into the dark than into the light.

#include "vk_eye_adapt.h"
#include "rhi_enhancements.h"

#include <cmath>
#include <cstring>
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
	return std::fabs(a - b) < eps;
}

} // namespace

int main()
{
	using namespace vkrhi;

	// Option row: on by default, RT and non-RT, applies live.
	const RhiEnhancementInfo &row = Rhi_Enhancement_Info(RhiEnhancement::EYE_ADAPTATION);
	Check(std::strcmp(row.ini_key, "EyeAdaptation") == 0, "INI name");
	Check(std::strcmp(row.flag, "--eye-adaptation") == 0, "flag");
	Check(row.env != nullptr && std::strcmp(row.env, "OPENW3D_EYE_ADAPTATION") == 0, "env");
	Check(row.default_on, "on by default");
	Check(!row.needs_ray_query, "no ray queries needed");
	Check(!row.restart, "applies live");

	// Active only with HDR (it works on the HDR scene image) and with a world camera (menus and movies keep the fixed exposure).
	Check(Eye_Adaptation_Active(true, true, true), "on");
	Check(!Eye_Adaptation_Active(false, true, true), "option off");
	Check(!Eye_Adaptation_Active(true, false, true), "no HDR");
	Check(!Eye_Adaptation_Active(true, true, false), "no world camera");

	// Bins: log2 luminance from EYE_LOG_MIN to EYE_LOG_MAX in EYE_BINS steps; out of range clamps to the end bins.
	Check(Eye_Bin(0.0f) == 0, "black: first bin");
	Check(Eye_Bin(1e-9f) == 0, "below range: first bin");
	Check(Eye_Bin(1e6f) == EYE_BINS - 1, "flash: last bin, it counts no brighter than the range");
	Check(Eye_Bin(std::exp2(Eye_Bin_Log(20))) == 20, "bin centre round trip");
	Check(Eye_Bin_Log(1) - Eye_Bin_Log(0) > 0.0f, "bins ascend");

	// Window mean: a uniform image gives its own luminance.
	{
		uint32_t hist[EYE_BINS] = {};
		hist[30] = 1000;
		Check(Near(Eye_Window_Log_Mean(hist, 0.5f, 0.95f), Eye_Bin_Log(30)), "one bin: its log");
	}
	// The darkest half is ignored: a dark room with a bright doorway (20 % of the frame) measures between them, nearer the door.
	{
		uint32_t hist[EYE_BINS] = {};
		hist[20] = 800;
		hist[50] = 200;
		const float mean = Eye_Window_Log_Mean(hist, 0.5f, 0.95f);
		// 50..80 %: room (30 of 45 parts), 80..95 %: door (15 of 45 parts).
		Check(Near(mean, (30.0f * Eye_Bin_Log(20) + 15.0f * Eye_Bin_Log(50)) / 45.0f), "window weights");
	}
	// A small bright flash above the 95th percentile does not count at all.
	{
		uint32_t hist[EYE_BINS] = {};
		hist[25] = 970;
		hist[63] = 30;
		Check(Near(Eye_Window_Log_Mean(hist, 0.5f, 0.95f), Eye_Bin_Log(25)), "flash under 5 % ignored");
	}
	{
		uint32_t hist[EYE_BINS] = {};
		Check(std::isnan(Eye_Window_Log_Mean(hist, 0.5f, 0.95f)), "empty histogram: no measurement");
	}

	// Target: the key over the measured mean, as EV, clamped to the range.
	Check(Near(Eye_Target_EV(EYE_KEY_LOG, -0.15f, 0.85f), 0.0f), "at the key: no change");
	Check(Near(Eye_Target_EV(EYE_KEY_LOG - 0.5f, -0.15f, 0.85f), 0.5f), "half an EV darker: +0.5 EV");
	Check(Near(Eye_Target_EV(EYE_KEY_LOG - 4.0f, -0.15f, 0.85f), 0.85f), "very dark: clamped up");
	Check(Near(Eye_Target_EV(EYE_KEY_LOG + 4.0f, -0.15f, 0.85f), -0.15f), "very bright: clamped down");
	Check(Near(Eye_Target_EV(std::nanf(""), -0.15f, 0.85f), 0.0f), "no measurement: no change");
	// The range from the factors: 0.95x .. 1.8x.
	Check(Near(Eye_Factor_EV(1.8f), std::log2(1.8f)), "factor as EV");
	Check(Eye_Factor_EV(EYE_MIN_FACTOR) < 0.0f && Eye_Factor_EV(EYE_MAX_FACTOR) > 0.0f, "range around the grade");
	// Night levels (the level's light is the moon's) keep more of their darkness: a smaller upper factor.
	Check(Near(Eye_Max_Factor(EYE_MAX_FACTOR, false), EYE_MAX_FACTOR), "day: the full range");
	Check(Near(Eye_Max_Factor(EYE_MAX_FACTOR, true), EYE_NIGHT_MAX_FACTOR), "night: the night range");
	Check(EYE_NIGHT_MAX_FACTOR > 1.0f && EYE_NIGHT_MAX_FACTOR < EYE_MAX_FACTOR, "night lifts, but less");
	Check(Near(Eye_Max_Factor(1.0f, true), 1.0f), "lift off stays off at night");
	Check(Near(Eye_Max_Factor(1.1f, true), 1.1f), "night never lifts more than the day range");
	Check(Near(Eye_Max_Factor(EYE_MAX_FACTOR, true, 1.4f), 1.4f), "night range override");

	// Easing: into the dark (exposure rising) slower than into the light.
	{
		const float up = Eye_Next_EV(0.0f, 1.0f, 0.1f, 1.0f, false);
		const float down = Eye_Next_EV(1.0f, 0.0f, 0.1f, 1.0f, false);
		Check(up > 0.0f && up < 1.0f, "brightening moves part of the way");
		Check(1.0f - down > up, "darkening is faster");
		Check(Near(Eye_Next_EV(0.0f, 1.0f, EYE_BRIGHTEN_SECONDS, 1.0f, false), 1.0f - std::exp(-1.0f)), "one time constant: 63 %");
		Check(Near(Eye_Next_EV(1.0f, 0.0f, EYE_DARKEN_SECONDS, 1.0f, false), std::exp(-1.0f)), "darkening time constant");
		Check(Eye_Next_EV(0.0f, 1.0f, 0.1f, 2.0f, false) > up, "speed multiplier");
		// Time steps add up the same however they are split (frame rate independent).
		float split = 0.0f;
		for (int i = 0; i < 10; ++i) {
			split = Eye_Next_EV(split, 1.0f, 0.01f, 1.0f, false);
		}
		Check(Near(split, up), "frame rate independent");
		Check(Near(Eye_Next_EV(0.3f, 1.0f, 0.0f, 1.0f, false), 0.3f), "paused: no change");
		Check(Near(Eye_Next_EV(0.0f, 0.8f, 0.016f, 1.0f, true), 0.8f), "camera cut: at once");
	}
	// Time step from game time: negative or long jumps (level change, load) count as a cut; long frames are capped.
	{
		bool cut = false;
		Check(Near(Eye_Time_Step(10.0f, 10.016f, cut), 0.016f) && !cut, "normal frame");
		Check(Near(Eye_Time_Step(10.0f, 10.2f, cut), EYE_MAX_STEP) && !cut, "a hitch is capped");
		Eye_Time_Step(10.0f, 5.0f, cut);
		Check(cut, "time went back: another level");
		cut = false;
		Eye_Time_Step(10.0f, 14.0f, cut);
		Check(cut, "seconds skipped: a cut");
	}

	// Frozen game time (render captures after their settle, which still move the camera from view to view): a camera that moved
	// takes its target at once, so each view shows its own converged exposure whatever view came before it.
	Check(Eye_Take_Target(false, 0.0f, true, false), "frozen time, camera moved: at once");
	Check(!Eye_Take_Target(false, 0.0f, false, false), "frozen time, still camera (pause): keep");
	Check(!Eye_Take_Target(false, 0.016f, true, false), "running time: ease");
	Check(Eye_Take_Target(true, 0.016f, false, false), "cut: at once");
	// Capture stills: the first frame after the jump may be brighter than the settled view, so every frozen frame counts.
	Check(Eye_Take_Target(false, 0.0f, false, true), "capture still, frozen time, still camera: at once");
	Check(!Eye_Take_Target(false, 0.016f, false, true), "capture sequence, running time: ease");
	{
		const float eye[3] = { 1.0f, 2.0f, 3.0f }, forward[3] = { 1.0f, 0.0f, 0.0f };
		const float step[3] = { 1.0f, 2.5f, 3.0f }, turned[3] = { 0.9998f, 0.02f, 0.0f };
		Check(!Eye_Camera_Moved(eye, forward, eye, forward), "same camera");
		Check(Eye_Camera_Moved(step, forward, eye, forward), "half a metre");
		Check(Eye_Camera_Moved(eye, turned, eye, forward), "a degree");
	}

	// Centre weighting: the centre counts more than the corners, all positive.
	Check(Eye_Centre_Weight(0.5f, 0.5f) == EYE_CENTRE_WEIGHT, "centre");
	Check(Eye_Centre_Weight(0.0f, 0.0f) == 1u, "corner");
	Check(Eye_Centre_Weight(0.5f, 0.1f) >= 1u && Eye_Centre_Weight(0.5f, 0.1f) < EYE_CENTRE_WEIGHT, "between");

	// Luminance (Rec. 709).
	Check(Near(Eye_Luminance(1.0f, 1.0f, 1.0f), 1.0f), "white");
	Check(Eye_Luminance(0.0f, 1.0f, 0.0f) > Eye_Luminance(1.0f, 0.0f, 0.0f), "green brighter than red");

	if (Failures == 0) {
		std::cout << "eye adapt tests passed\n";
	}
	return Failures == 0 ? 0 : 1;
}
