// Parallax occlusion mapping (vk_parallax.h, docs/plans/2026-12-29-surface-detail.md Task 4): the distance and grazing
// fade, the steps of the march, the UV the march lands on (a CPU reference of parallax.glsl over step height fields),
// the self-shadow and the ParallaxDepth setting.

#include "vk_parallax.h"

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

bool Near(float a, float b, float tolerance = 1e-4f)
{
	return std::fabs(a - b) <= tolerance;
}

} // namespace

int main()
{
	using namespace vkrhi;

	// Fade: full relief from 0 to 4 m head-on, none from 12 m on and at grazing cosines up to 0.15; monotonic.
	Check(Near(Parallax_Fade(0.0f, 1.0f), 1.0f), "fade: 1 at 0 m head-on");
	Check(Near(Parallax_Fade(4.0f, 1.0f), 1.0f), "fade: 1 at 4 m head-on");
	Check(Near(Parallax_Fade(12.0f, 1.0f), 0.0f), "fade: 0 at 12 m");
	Check(Near(Parallax_Fade(30.0f, 1.0f), 0.0f), "fade: 0 beyond 12 m");
	Check(Near(Parallax_Fade(1.0f, 0.15f), 0.0f), "fade: 0 at cosine 0.15");
	Check(Near(Parallax_Fade(1.0f, 0.05f), 0.0f), "fade: 0 below cosine 0.15");
	Check(Near(Parallax_Fade(1.0f, 0.35f), 1.0f), "fade: full from cosine 0.35");
	{
		bool falls = true, rises = true;
		for (int i = 1; i <= 200; ++i) {
			const float d0 = 0.1f * float(i - 1), d1 = 0.1f * float(i);
			falls = falls && Parallax_Fade(d1, 1.0f) <= Parallax_Fade(d0, 1.0f);
			const float c0 = 0.005f * float(i - 1), c1 = 0.005f * float(i);
			rises = rises && Parallax_Fade(2.0f, c1) >= Parallax_Fade(2.0f, c0);
		}
		Check(falls, "fade falls with distance");
		Check(rises, "fade rises toward head-on");
	}
	Check(Parallax_Fade(8.0f, 1.0f) > 0.0f && Parallax_Fade(8.0f, 1.0f) < 1.0f, "fade: partly between 4 and 12 m");
	Check(Near(Parallax_Fade(NAN, 1.0f), 0.0f) && Near(Parallax_Fade(1.0f, NAN), 0.0f), "fade: NaN gives no relief");

	// Steps: 8 head-on, 32 at grazing, never outside.
	Check(Parallax_Steps(1.0f) == 8, "steps: 8 head-on");
	Check(Parallax_Steps(0.0f) == 32, "steps: 32 at grazing");
	Check(Parallax_Steps(-1.0f) == 32 && Parallax_Steps(2.0f) == 8, "steps: clamped");
	{
		bool inside = true, falls = true;
		int previous = Parallax_Steps(0.0f);
		for (int i = 0; i <= 100; ++i) {
			const int steps = Parallax_Steps(0.01f * float(i));
			inside = inside && steps >= PARALLAX_MIN_STEPS && steps <= PARALLAX_MAX_STEPS;
			falls = falls && steps <= previous;
			previous = steps;
		}
		Check(inside, "steps: between 8 and 32");
		Check(falls, "steps: fewer toward head-on");
	}

	// Span: a ray at 45 degrees onto a wall with 1 UV per metre crosses as much UV as the depth (1 cm -> 0.01).
	const float diagonal = std::sqrt(0.5f);
	float span_u = 0.0f, span_v = 0.0f;
	Parallax_Span(diagonal, 0.0f, -diagonal, 0.01f, 1.0f, &span_u, &span_v);
	Check(Near(span_u, 0.01f, 1e-6f) && Near(span_v, 0.0f), "span: 45 degrees, 1 cm deep, 1 UV per metre: 0.01 UV");
	{
		float half_u = 0.0f, half_v = 0.0f;
		Parallax_Span(diagonal, 0.0f, -diagonal, 0.01f, 0.5f, &half_u, &half_v);
		Check(Near(half_u, 0.005f, 1e-6f), "span: the fade scales the relief");
		float head_u = 1.0f, head_v = 1.0f;
		Parallax_Span(0.0f, 0.0f, -1.0f, 0.01f, 1.0f, &head_u, &head_v);
		Check(Near(head_u, 0.0f) && Near(head_v, 0.0f), "span: head-on, no shift");
	}

	// UV shift over a 1 cm step: the relief is at height 0.5 (the triangle) left of u = 0.5 and a pit to the bottom (0)
	// right of it. Step size: span / steps.
	const auto pit = [](float u, float) { return u < 0.5f ? 0.5f : 0.0f; };
	const int steps = Parallax_Steps(diagonal);
	const float step_uv = span_u / float(steps);
	float u = 0.0f, v = 0.0f;
	// A ray entering the pit just past its edge goes on to its floor: half the span further.
	Parallax_March(pit, 0.502f, 0.25f, span_u, span_v, steps, &u, &v);
	Check(Near(u, 0.502f + 0.5f * span_u, step_uv), "UV shift: a ray into a 1 cm step reaches the floor, half a span on");
	Check(Near(v, 0.25f), "UV shift: v unchanged for a ray along u");
	// On the flat part before the step: the triangle's own point (no shift).
	Parallax_March(pit, 0.495f, 0.25f, span_u, span_v, steps, &u, &v);
	Check(Near(u, 0.495f, step_uv), "UV shift: flat part at the triangle's height stays put");
	// Flat map: nothing moves, whatever the angle.
	const auto flat = [](float, float) { return 0.5f; };
	Parallax_March(flat, 0.3f, 0.7f, 0.02f, -0.01f, PARALLAX_MAX_STEPS, &u, &v);
	Check(Near(u, 0.3f, 1e-5f) && Near(v, 0.7f, 1e-5f), "UV shift: a flat map moves nothing");
	// A ridge (height 1) right of u = 0.5, the ray coming down from the left: a pixel just past the ridge's edge on the
	// triangle sees the ridge's face (u = 0.5), not the top behind it; one before the edge sees the ground before it.
	const auto ridge = [](float u, float) { return u >= 0.5f ? 1.0f : 0.5f; };
	Parallax_March(ridge, 0.497f, 0.0f, span_u, span_v, steps, &u, &v);
	Check(Near(u, 0.497f, step_uv), "UV shift: ground before a ridge stays put");
	Parallax_March(ridge, 0.502f, 0.0f, span_u, span_v, steps, &u, &v);
	Check(u >= 0.5f - step_uv && u <= 0.5f + step_uv, "UV shift: a ray toward a raised ridge stops at its face");
	// Zero span: no shift.
	Parallax_March(pit, 0.7f, 0.1f, 0.0f, 0.0f, 8, &u, &v);
	Check(Near(u, 0.7f) && Near(v, 0.1f), "UV shift: no span, no shift");

	// Self-shadow: a ridge toward the sun shades the floor before it; open ground and the ridge's top are lit.
	{
		const float sun_u = 0.02f;		// UV per unit of height toward the sun (+u)
		Check(Parallax_Shadow(ridge, 0.495f, 0.0f, 0.5f, sun_u, 0.0f) > 0.9f, "shadow: in front of a ridge toward the sun");
		Check(Near(Parallax_Shadow(flat, 0.3f, 0.0f, 0.5f, sun_u, 0.0f), 0.0f), "shadow: flat ground is lit");
		Check(Near(Parallax_Shadow(ridge, 0.6f, 0.0f, 1.0f, sun_u, 0.0f), 0.0f), "shadow: the ridge's top is lit");
		Check(Near(Parallax_Shadow(ridge, 0.495f, 0.0f, 0.5f, -sun_u, 0.0f), 0.0f), "shadow: sun from the other side, lit");
	}

	// ParallaxDepth: percent of the setup's relief, 50..200, default 100.
	Check(PARALLAX_DEPTH_DEFAULT == 100, "depth: default 100 %");
	Check(Parallax_Depth_Percent(20) == 50 && Parallax_Depth_Percent(500) == 200 && Parallax_Depth_Percent(150) == 150,
		"depth: clamped to 50..200");
	Check(Near(PARALLAX_SHADOW, 0.35f), "shadow strength 0.35");
	// Depth used by the march: the setup's cm x gain x percent; nothing for a flat picture or no gain.
	Check(Near(Parallax_Depth_Metres(0.8f, PARALLAX_RELIEF_GAIN, 100), 0.008f * PARALLAX_RELIEF_GAIN, 1e-6f), "depth: 0.8 cm x gain");
	Check(Near(Parallax_Depth_Metres(0.8f, 6.0f, 200), 0.096f, 1e-6f), "depth: 200 % doubles it");
	Check(Near(Parallax_Depth_Metres(0.8f, 6.0f, 10), 0.024f, 1e-6f), "depth: the percent is clamped to 50");
	Check(Near(Parallax_Depth_Metres(0.0f, 6.0f, 100), 0.0f) && Near(Parallax_Depth_Metres(0.8f, 0.0f, 100), 0.0f), "depth: flat or no gain, none");
	Check(PARALLAX_RELIEF_GAIN > 1.0f, "gain: the setup's millimetre reliefs are raised");

	// The picture's stage: stage 0 normally; a lightmapped draw's picture is stage 1 (stage 0 the lightmap), Bump maps on or off.
	Check(Parallax_Stage(false) == 0, "stage: plain draws march stage 0");
	Check(Parallax_Stage(true) == 1, "stage: lightmapped draws march stage 1");
	// The raster bump map (stage 0's) bends the draw's lights. A lightmapped draw has none (emissive 1, the lightmap is its
	// light) and stage 0 is no picture there: it leaves the normal slot to the parallax, as the unlit prelit draws do.
	Check(Raster_Bumped(true, false), "bump: lit draws");
	Check(!Raster_Bumped(false, false), "bump: unlit (prelit) draws, none");
	Check(!Raster_Bumped(true, true), "bump: lightmapped draws, none");
	// The RT relight's surface detail shades prelit receivers; lightmapped ones only in Relit world.
	Check(Relight_Shades_Relief(true, false, false) && Relight_Shades_Relief(true, false, true), "relight detail: plain draws as before");
	Check(Relight_Shades_Relief(true, true, true) && !Relight_Shades_Relief(true, true, false), "relight detail: lightmapped in Relit world only");
	Check(!Relight_Shades_Relief(false, true, true) && !Relight_Shades_Relief(false, false, true), "relight detail: off, none");
	// A lightmapped draw's ground picture (rock, terrain: on stage 0 the rock and terrain shaders have it, never this march)
	// stays flat; the generic march at its relief smears dirt and rock into streaks at grazing angles (td-8a089c captures).
	Check(Parallax_Picture_Marched(0, false) && Parallax_Picture_Marched(0, true), "marched: stage 0 as before");
	Check(Parallax_Picture_Marched(1, false), "marched: lightmapped walls and floors");
	Check(!Parallax_Picture_Marched(1, true), "marched: lightmapped ground stays flat");
	// Surface wear reads the height from the normal slot only where parallax left it free or holds the same picture's map.
	Check(Parallax_Shares_Height(false, 0, 1) && Parallax_Shares_Height(false, 1, 0), "wear height: no parallax, free slot");
	Check(Parallax_Shares_Height(true, 0, 0) && Parallax_Shares_Height(true, 1, 1), "wear height: same picture's map");
	Check(!Parallax_Shares_Height(true, 0, 1) && !Parallax_Shares_Height(true, 1, 0), "wear height: another picture's map, none");

	if (Failures == 0) {
		std::cout << "parallax tests passed\n";
	}
	return Failures == 0 ? 0 : 1;
}
