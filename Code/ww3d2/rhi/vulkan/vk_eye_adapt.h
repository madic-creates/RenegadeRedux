#pragma once

// Eye adaptation (RhiEnhancement::EYE_ADAPTATION, vk_hdr.cpp, hdr_eye_histogram.comp + hdr_eye_adapt.comp; spec
// docs/specs/eye-adaptation.md). The camera adapts like an eye: stepping from a sunlit exterior into a barracks the room
// first looks dark and opens up over about a second; looking out of it, the doorway is bright for a moment.
//
// Each frame, before bloom and tone map, a compute pass bins the scene's log2 luminance (times the grade's exposure) on a
// quarter-resolution grid into EYE_BINS bins, centre weighted. A one-group pass then takes the mean log luminance between
// the 50th and 95th percentile (the darkest half and small flashes do not count), turns key / mean into a target in EV,
// clamps it to the range around the grade's exposure and eases the GPU-side exposure towards it: slower into the dark than
// into the light. The tone map multiplies scene and bloom by 2^EV. No CPU readback, so no frame latency and no hitch.
// This header is the reference the shaders follow; portable, no Vulkan: tests/ww3d2/EyeAdaptTests.cpp.

#include <algorithm>
#include <cmath>
#include <cstdint>

namespace vkrhi {

constexpr int EYE_BINS = 64;
// log2 luminance range of the bins: 1/256 .. 4. A flash brighter than 4 counts as 4.
constexpr float EYE_LOG_MIN = -8.0f;
constexpr float EYE_LOG_MAX = 2.0f;
// The averaged window of the histogram.
constexpr float EYE_LOW_PERCENTILE = 0.5f;
constexpr float EYE_HIGH_PERCENTILE = 0.95f;
// log2 of the luminance (after the grade's exposure) the adaptation leaves alone: views brighter than it are darkened, darker
// ones lifted, within the range. Set so that sunlit exteriors (Islands, Field by day) stay at about the grade's exposure.
constexpr float EYE_KEY_LOG = -1.9f;
// Default range: 0.95x .. 1.8x the grade's exposure (-0.07 .. +0.85 EV): sunlit exteriors and explosions darken by at most 5 %
// (0.9 took 10 % off every Islands view and let a blast sequence drift by 5 %). OPENW3D_EYE_ADAPTATION_RANGE sets the upper
// factor (the lower one stays); 1 turns the lift off.
constexpr float EYE_MIN_FACTOR = 0.95f;
constexpr float EYE_MAX_FACTOR = 1.8f;
// Night levels (the level's light is the moon's, RhiWeather::night: Field, City) keep more of their darkness: the upper factor is
// at most 1.2 (+0.26 EV) there (user decision 2026-12-29). Interiors still open up a little; the moonlit exterior stays dark.
// OPENW3D_EYE_ADAPTATION_NIGHT_RANGE overrides it (1..4); the day range still caps it, so range 1 keeps the lift off at night too.
constexpr float EYE_NIGHT_MAX_FACTOR = 1.2f;
// Time constants (s): into the dark (exposure rising) slowly, into the light faster. OPENW3D_EYE_ADAPTATION_SPEED multiplies.
constexpr float EYE_BRIGHTEN_SECONDS = 1.5f;
constexpr float EYE_DARKEN_SECONDS = 0.7f;
// Longest time step one frame eases by (a hitch does not snap the exposure); longer gaps count as a cut.
constexpr float EYE_MAX_STEP = 0.1f;
constexpr float EYE_CUT_STEP = 1.0f;
// Histogram sample grid: one sample per EYE_SAMPLE_STEP x EYE_SAMPLE_STEP pixels.
constexpr int EYE_SAMPLE_STEP = 4;
// Weight of the screen centre against the corners (integer: the histogram counts with atomics).
constexpr uint32_t EYE_CENTRE_WEIGHT = 4;

constexpr bool Eye_Adaptation_Active(bool option_on, bool hdr_on, bool world_camera)
{
	return option_on && hdr_on && world_camera;
}

inline float Eye_Luminance(float r, float g, float b)
{
	return 0.2126f * r + 0.7152f * g + 0.0722f * b;
}

inline int Eye_Bin(float luminance)
{
	const float l = std::log2(std::max(luminance, 1e-12f));
	const float t = (l - EYE_LOG_MIN) / (EYE_LOG_MAX - EYE_LOG_MIN);
	return std::min(std::max(int(std::floor(t * float(EYE_BINS))), 0), EYE_BINS - 1);
}

// log2 luminance at the centre of a bin.
inline float Eye_Bin_Log(int bin)
{
	return EYE_LOG_MIN + (float(bin) + 0.5f) * (EYE_LOG_MAX - EYE_LOG_MIN) / float(EYE_BINS);
}

// u, v in 0..1 over the screen: EYE_CENTRE_WEIGHT at the centre, 1 at the edges' middles and beyond.
inline uint32_t Eye_Centre_Weight(float u, float v)
{
	const float dx = 2.0f * u - 1.0f, dy = 2.0f * v - 1.0f;
	const float d = std::min(std::sqrt(dx * dx + dy * dy), 1.0f);
	return 1u + uint32_t((1.0f - d) * float(EYE_CENTRE_WEIGHT - 1) + 0.5f);
}

// Mean log2 luminance of the samples between the low and high percentile; NaN if the histogram is empty.
inline float Eye_Window_Log_Mean(const uint32_t hist[EYE_BINS], float low, float high)
{
	double total = 0.0;
	for (int i = 0; i < EYE_BINS; ++i) {
		total += hist[i];
	}
	if (total <= 0.0) {
		return std::nanf("");
	}
	const double from = total * low, to = total * high;
	double below = 0.0, sum = 0.0, weight = 0.0;
	for (int i = 0; i < EYE_BINS; ++i) {
		const double lo = std::max(below, from), hi = std::min(below + hist[i], to);
		if (hi > lo) {
			sum += (hi - lo) * Eye_Bin_Log(i);
			weight += hi - lo;
		}
		below += hist[i];
	}
	return weight > 0.0 ? float(sum / weight) : std::nanf("");
}

inline float Eye_Factor_EV(float factor)
{
	return std::log2(std::max(factor, 1e-3f));
}

// The upper factor of this frame: the day range, at night no more than the night range.
inline float Eye_Max_Factor(float day_factor, bool night, float night_factor = EYE_NIGHT_MAX_FACTOR)
{
	return night ? std::min(day_factor, night_factor) : day_factor;
}

// Target exposure (EV around the grade's) for a measured mean; no measurement keeps the grade's exposure.
inline float Eye_Target_EV(float log_mean, float min_ev, float max_ev)
{
	if (std::isnan(log_mean)) {
		return 0.0f;
	}
	return std::min(std::max(EYE_KEY_LOG - log_mean, min_ev), max_ev);
}

// The next exposure after dt seconds; a camera cut takes the target at once.
inline float Eye_Next_EV(float ev, float target, float dt, float speed, bool cut)
{
	if (cut) {
		return target;
	}
	const float tau = (target > ev ? EYE_BRIGHTEN_SECONDS : EYE_DARKEN_SECONDS) / std::max(speed, 0.01f);
	return ev + (target - ev) * (1.0f - std::exp(-std::max(dt, 0.0f) / tau));
}

// Did the camera move at all between two frames (more than a centimetre or about a quarter degree)?
inline bool Eye_Camera_Moved(const float eye[3], const float forward[3], const float previous_eye[3], const float previous_forward[3])
{
	const float dx = eye[0] - previous_eye[0], dy = eye[1] - previous_eye[1], dz = eye[2] - previous_eye[2];
	const float facing = forward[0] * previous_forward[0] + forward[1] * previous_forward[1] + forward[2] * previous_forward[2];
	return dx * dx + dy * dy + dz * dz > 1e-4f || facing < 0.99999f;
}

// Take the target at once instead of easing: after a camera cut, and when game time stands still while the camera moves (the
// render capture harness freezes time after its settle and then jumps from view to view; without this a view that is no cut
// from the one before would keep that view's exposure). A still camera in a pause keeps its exposure, except in capture stills
// (SetSpreadWorkAtOnce): the first frame after a jump can be brighter than the settled view, and with time frozen nothing
// would ease that away, so every frame up to the still takes its own target.
constexpr bool Eye_Take_Target(bool cut, float dt, bool camera_moved, bool capture_stills)
{
	return cut || (dt <= 0.0f && (camera_moved || capture_stills));
}

// Time step between two frames' game times; going back or skipping more than EYE_CUT_STEP is a cut (level change, load).
inline float Eye_Time_Step(float previous_seconds, float seconds, bool &cut)
{
	const float dt = seconds - previous_seconds;
	if (dt < 0.0f || dt > EYE_CUT_STEP) {
		cut = true;
		return 0.0f;
	}
	return std::min(dt, EYE_MAX_STEP);
}

} // namespace vkrhi
