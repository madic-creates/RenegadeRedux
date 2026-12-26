#pragma once

// Screen-space ambient occlusion for GPUs without ray tracing (RhiEnhancement::SCREEN_SPACE_AO, docs/RHI_DESIGN.md
// "Screen-space AO without ray tracing"). The portable math of vk_ssao.cpp and the CPU reference of what ssao.comp and
// ssao_blur.comp do with the occlusion. No Vulkan: the tests use it.

#include "vk_rt_defaults.h"

#include <algorithm>

namespace vkrhi {

// How far the horizon search looks around a pixel (metres). Shorter than the RT AO's 4 m: a screen-space search only sees
// what is on screen, and long reaches draw dark halos around soldiers in front of far walls. 2 m still darkens the
// corners and wall bases of a Renegade corridor and the ground under an overhang.
constexpr float SSAO_RADIUS = 2.0f;
// Upper bound of the search radius in AO pixels (half resolution): a wall right in front of the camera would otherwise ask
// for hundreds of texels per step (cache misses, and the steps get too coarse to see the corner).
constexpr float SSAO_MAX_RADIUS_PIXELS = 64.0f;
// Strength: amplifies the horizon occlusion (0 open, 1 closed) as RT_AO_STRENGTH amplifies the RT rays' occlusion; the
// readability floor RT_AO_FLOOR, not the strength, bounds the darkening. The horizon occlusion of a 90 degree corner is
// about 0.3 to 0.5, so 2.0 takes such a corner to between 0.4 and the floor: clearly visible, the floor keeps a soldier
// in the corner readable.
constexpr float SSAO_STRENGTH = 2.0f;
// Slice directions and steps per side of the horizon search (ssao.comp specialization constants). 2 x 2 x 6 depth taps
// per AO pixel; the 4 x 4 interleaved rotation and the blur hide the low direction count.
constexpr int SSAO_DIRECTIONS = 2;
constexpr int SSAO_STEPS = 6;
// The first-person weapon is drawn with its own projection (its depth does not give a world position) and the player's
// own body is right at the camera: no AO in front of SSAO_NEAR_FADE_START metres, full AO from SSAO_NEAR_FADE_END on.
constexpr float SSAO_NEAR_FADE_START = 0.6f;
constexpr float SSAO_NEAR_FADE_END = 1.2f;
// Occlusion below this is taken as open: a heightfield's gentle bends and the depth noise of grazing views give a few
// percent of horizon occlusion everywhere, which SSAO_STRENGTH would turn into a global dimming of open ground (islands
// beach, sRGB 218 -> 208 without it). Above it the occlusion is rescaled to keep its full range (Ssao_Occlusion).
constexpr float SSAO_OCCLUSION_DEAD_ZONE = 0.1f;
// Depth-aware blur and upsample: a neighbour whose view depth differs by more than this fraction of the centre's does not
// count (no AO bleeding across silhouettes).
constexpr float SSAO_BLUR_DEPTH_TOLERANCE = 0.05f;

// Half the render size, rounded up, never 0 (DLSS 67 % of 3440 x 1440 renders 2293 x 960 and gets 1147 x 480).
inline void Ssao_Size(int render_w, int render_h, int *w, int *h)
{
	*w = std::max((render_w + 1) / 2, 1);
	*h = std::max((render_h + 1) / 2, 1);
}

// Search radius in AO pixels of radius_m metres at view depth depth_m; proj_scale = AO height / 2 / tan(half vertical fov)
// (= projection _22 x AO height / 2). Capped at SSAO_MAX_RADIUS_PIXELS; 0 below one pixel (nothing to search).
inline float Ssao_Radius_Pixels(float radius_m, float depth_m, float proj_scale)
{
	if (!(depth_m > 1e-4f)) {
		return SSAO_MAX_RADIUS_PIXELS;
	}
	const float pixels = radius_m * proj_scale / depth_m;
	if (pixels < 1.0f) {
		return 0.0f;
	}
	return std::min(pixels, SSAO_MAX_RADIUS_PIXELS);
}

// RT AO wins where it runs. SSAO works on the HDR float image in place (the LDR path keeps its look).
constexpr bool Ssao_Active(bool option_on, bool rt_ao_running, bool hdr_on)
{
	return option_on && !rt_ao_running && hdr_on;
}

// occlusion: 0 = open, 1 = closed horizon. Result multiplies the pixel's colour; the RT AO's floor holds.
inline float Ssao_Apply(float occlusion, float strength)
{
	return Ao_Apply(occlusion, strength);
}

// The dead zone: 0 up to SSAO_OCCLUSION_DEAD_ZONE, then linear to 1 (ssao_apply.comp, before Ssao_Apply).
inline float Ssao_Occlusion(float occlusion)
{
	return std::min(std::max((occlusion - SSAO_OCCLUSION_DEAD_ZONE) / (1.0f - SSAO_OCCLUSION_DEAD_ZONE), 0.0f), 1.0f);
}

// 0 in front of SSAO_NEAR_FADE_START (weapon, own body), 1 from SSAO_NEAR_FADE_END on, linear in between.
inline float Ssao_Near_Fade(float depth_m)
{
	const float t = (depth_m - SSAO_NEAR_FADE_START) / (SSAO_NEAR_FADE_END - SSAO_NEAR_FADE_START);
	return std::min(std::max(t, 0.0f), 1.0f);
}

} // namespace vkrhi
