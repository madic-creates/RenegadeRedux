#pragma once

// Relighting exposure (vk_raytrace.cpp, rt_relight_apply.comp) and the camera cut rule it shares with the temporal upscaler
// (vk_upscale.cpp). Portable, no Vulkan: the tests use it (tests/ww3d2/RtRelightExposureTests.cpp).
//
// The exposure is the screen's log-average baked / new light, measured by rt_relight_apply.comp and read back FRAME_COUNT
// frames later. It eases towards that target so a moving camera does not flicker. After a camera cut (capture views,
// respawn, cinematic cut) the old place's exposure is wrong for the new one: easing at 15% a frame takes about 20 frames, and
// a render capture shows each later view after about 5. With an exposure too high for the place, lit and shadowed prelit
// ground both reach the ratio limit and the sun shadow is gone (Islands: the Nod refinery and the tower by the GDI wall). So
// the first sums measured after a cut set the exposure at once.

#include <algorithm>
#include <cmath>

namespace vkrhi {

// Easing per frame towards the measured target.
constexpr float RT_RELIGHT_EXPOSURE_RATE = 0.15f;

// Camera cut: more than 10 m or 60 degrees in one frame. eye: camera position, forward: unit view direction (world).
inline bool Camera_Cut(const float eye[3], const float forward[3], const float previous_eye[3], const float previous_forward[3])
{
	const float dx = eye[0] - previous_eye[0], dy = eye[1] - previous_eye[1], dz = eye[2] - previous_eye[2];
	const float facing = forward[0] * previous_forward[0] + forward[1] * previous_forward[1] + forward[2] * previous_forward[2];
	return dx * dx + dy * dy + dz * dz > 100.0f || facing < 0.5f;
}

// The exposure the sums ask for: 2^(baked - new) of the log2 means, limited to 0.25..4.
inline float Rt_Relight_Exposure_Target(float new_log, float baked_log)
{
	return std::min(std::max(std::exp2(baked_log - new_log), 0.25f), 4.0f);
}

// The next exposure from the target of one frame's sums. sums_cut: the device's cut count when those sums were measured;
// applied_cut: the cut the exposure already follows (updated). Sums from after a newer cut set it at once.
inline float Rt_Relight_Exposure_Next(float exposure, float target, unsigned sums_cut, unsigned &applied_cut)
{
	if (sums_cut != applied_cut) {
		applied_cut = sums_cut;
		return target;
	}
	return exposure + (target - exposure) * RT_RELIGHT_EXPOSURE_RATE;
}

} // namespace vkrhi
