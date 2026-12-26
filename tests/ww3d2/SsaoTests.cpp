// Screen-space ambient occlusion for GPUs without ray tracing (vk_ssao.h): the half-resolution size, the radius in pixels,
// when the pass runs and the readability floor shared with the RT AO.

#include "vk_ssao.h"
#include "vk_rt_defaults.h"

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

	// Half resolution, rounded up (DLSS 67 % of 3440 x 1440 renders 2293 x 960).
	int w = 0, h = 0;
	Ssao_Size(2293, 960, &w, &h);
	Check(w == 1147 && h == 480, "Ssao_Size(2293, 960) == 1147 x 480");
	Ssao_Size(1, 1, &w, &h);
	Check(w == 1 && h == 1, "Ssao_Size(1, 1) == 1 x 1");
	Ssao_Size(3440, 1440, &w, &h);
	Check(w == 1720 && h == 720, "Ssao_Size(3440, 1440) == 1720 x 720");
	Ssao_Size(0, 0, &w, &h);
	Check(w == 1 && h == 1, "Ssao_Size never 0");

	// The radius in pixels shrinks with depth and never leaves its bounds.
	const float scale = 480.0f;		// half height / tan(half fov) of a 90 degree view at 960 render rows, half resolution
	const float r16 = Ssao_Radius_Pixels(SSAO_RADIUS, 16.0f, scale);
	const float r32 = Ssao_Radius_Pixels(SSAO_RADIUS, 32.0f, scale);
	const float r64 = Ssao_Radius_Pixels(SSAO_RADIUS, 64.0f, scale);
	Check(r16 > r32 && r32 > r64, "Ssao_Radius_Pixels shrinks with depth");
	Check(Ssao_Radius_Pixels(SSAO_RADIUS, 0.01f, scale) <= SSAO_MAX_RADIUS_PIXELS, "radius capped near the camera");
	Check(Ssao_Radius_Pixels(SSAO_RADIUS, 0.0f, scale) <= SSAO_MAX_RADIUS_PIXELS, "depth 0 does not divide by zero");
	Check(Ssao_Radius_Pixels(SSAO_RADIUS, 1e6f, scale) == 0.0f, "far away: below one pixel, no search");

	// RT AO wins where it runs; SSAO needs the HDR scene image (it works on the float image in place).
	Check(Ssao_Active(true, false, true), "option on, no RT AO, HDR: runs");
	Check(!Ssao_Active(true, true, true), "RT AO running: off");
	Check(!Ssao_Active(false, false, true), "option off: off");
	Check(!Ssao_Active(true, false, false), "no HDR: off");

	// Readability: a fully occluded pixel keeps the RT AO floor at any strength.
	Check(Ssao_Apply(1.0f, SSAO_STRENGTH) >= RT_AO_FLOOR, "Ssao_Apply(1, SSAO_STRENGTH) >= RT_AO_FLOOR");
	Check(Ssao_Apply(0.0f, SSAO_STRENGTH) == 1.0f, "open: untouched");
	Check(SSAO_STRENGTH > 1.0f, "strength amplifies (as RT_AO_STRENGTH): the floor bounds the darkening");

	// Dead zone: the faint occlusion of gently curved terrain (a few percent) stays untouched, a corner keeps its range.
	Check(Ssao_Occlusion(SSAO_OCCLUSION_DEAD_ZONE) == 0.0f, "dead zone: open terrain untouched");
	Check(Ssao_Occlusion(0.0f) == 0.0f, "open: 0");
	Check(Ssao_Occlusion(1.0f) == 1.0f, "closed: 1");
	Check(Ssao_Occlusion(0.5f) > 0.4f && Ssao_Occlusion(0.5f) < 0.5f, "corner: slightly less, still strong");
	Check(SSAO_OCCLUSION_DEAD_ZONE > 0.0f && SSAO_OCCLUSION_DEAD_ZONE <= 0.15f, "dead zone small");

	// The first-person weapon and the player's body (nearer than SSAO_NEAR_FADE_END) get no AO; the fade is a ramp.
	Check(Ssao_Near_Fade(0.1f) == 0.0f, "weapon depth: no AO");
	Check(Ssao_Near_Fade(SSAO_NEAR_FADE_END) == 1.0f, "past the fade: full AO");
	const float mid = Ssao_Near_Fade(0.5f * (SSAO_NEAR_FADE_START + SSAO_NEAR_FADE_END));
	Check(mid > 0.0f && mid < 1.0f, "fade in between");

	if (Failures == 0) {
		std::cout << "ssao tests passed\n";
	}
	return Failures == 0 ? 0 : 1;
}
