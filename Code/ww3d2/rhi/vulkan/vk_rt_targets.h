#pragma once

// Sizes and lifetimes of the RT render targets (vk_raytrace.cpp Rt_Ensure_Image, Rt_Free_Unused_Targets).
// Portable, no Vulkan: the tests use it.

#include <cstdint>

namespace vkrhi {

// One cell per 2 x 2 pixels, rounded up: the half resolution fog / smoke image (RtFogHalf). rt_volumetric.comp marches
// the cells with cell * 2 < render size and its upsample reads up to (render - 1) / 2; rt_smoke.comp's half march
// writes below render / 2. All of them fit.
inline unsigned Rt_Half_Extent(unsigned full)
{
	return full > 1 ? (full + 1) / 2 : 1;
}

// Bytes of one image without the driver's padding (the estimate; the log uses the real allocation sizes).
inline uint64_t Rt_Image_Bytes(unsigned width, unsigned height, unsigned bytes_per_pixel)
{
	return uint64_t(width) * height * bytes_per_pixel;
}

// Whether relighting needs its light images (RtRelight[2], RtRelightBaked, its history). Relighting off with the surface
// detail on (bump maps) runs rt_relight.comp DETAIL_ONLY in place: no rays, no light images (vk_raytrace.cpp
// Rt_Relight_Passes, the same test).
inline bool Rt_Relight_Light_Images(float relight_strength, float relight_bump, bool detail_only, int debug, bool in_place)
{
	if (relight_strength <= 0.0f && relight_bump <= 0.0f) {
		return false;		// Rt_Relight_On() is false: the passes do not run
	}
	return !(relight_strength <= 0.0f && detail_only && debug == 0 && in_place);
}

} // namespace vkrhi
