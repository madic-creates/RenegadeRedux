// Lit particles without ray tracing (vk_particle_light.h): the sun term of a smoke sprite, its approximate normal, the
// light it gives relative to the authored look, the sun colour it adds, and which lighting a soft particle gets.

#include "vk_particle_light.h"

#include <cmath>
#include <iostream>

using namespace vkrhi;

namespace {

int Failures = 0;

void Expect(bool ok, const char *what)
{
	if (!ok) {
		std::cerr << what << "\n";
		++Failures;
	}
}

void Near(float got, float expected, const char *what)
{
	if (std::fabs(got - expected) > 0.01f) {
		std::cerr << what << ": got " << got << ", expected " << expected << "\n";
		++Failures;
	}
}

} // namespace

int main()
{
	// The term stays in 0..1.5 over every angle and density.
	for (int a = 0; a <= 20; ++a) {
		const float c = -1.0f + 0.1f * float(a);		// -1 facing away from the sun, 1 facing it
		for (int d = 0; d <= 10; ++d) {
			const float t = Particle_Sun_Term(c, 0.1f * float(d));
			Expect(t >= 0.0f && t <= PARTICLE_SUN_TERM_MAX, "term in 0..1.5");
		}
		// Thin particles are lighter than dense ones at the same angle (light comes through them).
		Expect(Particle_Sun_Term(c, 0.15f) > Particle_Sun_Term(c, 0.9f), "thin above dense at every angle");
	}
	// A thin particle gets brighter the further its side faces away from the sun (the rim).
	for (int a = 1; a <= 10; ++a) {
		Expect(Particle_Sun_Term(-0.1f * float(a), 0.1f) >= Particle_Sun_Term(-0.1f * float(a - 1), 0.1f), "thin brighter towards back-lit");
	}
	// Back-lit: the thin rim glows above the authored look, the dense body darkens (it shades itself).
	Expect(Particle_Sun_Term(-1.0f, 0.1f) > 1.2f, "back-lit thin rim glows");
	Expect(Particle_Sun_Term(-1.0f, 0.95f) < 0.8f, "back-lit dense body darker");
	Expect(Particle_Sun_Term(-1.0f, 0.1f) > Particle_Sun_Term(-1.0f, 0.95f) + 0.5f, "rim clearly brighter than the body");
	// The side facing the sun is brighter than authored, side-lit is about authored.
	Expect(Particle_Sun_Term(1.0f, 0.5f) > 1.15f, "sunny side brighter");
	Expect(Particle_Sun_Term(0.0f, 0.5f) > 0.85f && Particle_Sun_Term(0.0f, 0.5f) <= 1.0f, "side-lit about authored");
	Expect(Particle_Sun_Term(1.0f, 0.8f) > Particle_Sun_Term(-1.0f, 0.8f) + 0.4f, "dense puff: sunny side clearly above the far side");
	// Out-of-range inputs are clamped, never NaN or above the cap.
	Expect(Particle_Sun_Term(3.0f, -1.0f) <= PARTICLE_SUN_TERM_MAX, "clamped input");
	Expect(Particle_Sun_Term(-3.0f, 2.0f) >= 0.0f, "clamped input low");
	Expect(!std::isnan(Particle_Sun_Term(NAN, 0.5f)), "NaN angle");

	// The normal: flat alpha faces the camera; a gradient tilts it outwards (against the gradient), unit length.
	float n[3];
	Particle_Normal(0.0f, 0.0f, n);
	Near(n[2], 1.0f, "flat: towards the camera");
	Particle_Normal(0.1f, 0.0f, n);		// alpha grows to the right: the edge is on the left, facing left
	Expect(n[0] < -0.5f && std::fabs(n[1]) < 1e-4f, "gradient right: normal left");
	Near(n[0] * n[0] + n[1] * n[1] + n[2] * n[2], 1.0f, "unit length");
	Particle_Normal(0.0f, 0.1f, n);		// alpha grows downwards on screen: the edge is above, facing up
	Expect(n[1] > 0.5f, "gradient down: normal up");
	Particle_Normal(0.001f, 0.0f, n);	// a faint gradient tilts it a little
	Expect(n[0] < 0.0f && n[0] > -0.1f, "faint gradient: small tilt");
	Particle_Normal(NAN, NAN, n);
	Near(n[2], 1.0f, "NaN derivatives: towards the camera");

	// The factor on the authored colour: term 1 keeps the authored look, the sun's share scales the term.
	Near(Particle_Raster_Light(0.6f, 1.0f), 1.0f, "term 1 = authored");
	Expect(Particle_Raster_Light(0.6f, 1.5f) > 1.3f, "rim brighter");
	Expect(Particle_Raster_Light(0.6f, 0.5f) < 0.7f, "body darker");
	Near(Particle_Raster_Light(0.0f, 1.5f), 1.0f, "no sun: unchanged");
	Near(Particle_Raster_Light(0.6f, NAN), 1.0f, "NaN term: unchanged");
	Expect(Particle_Raster_Light(0.1f, 1.5f) < Particle_Raster_Light(0.6f, 1.5f), "dim sun: smaller share");
	Expect(Particle_Raster_Light(5.0f, 0.0f) >= PARTICLE_LIGHT_MIN, "floor");
	Expect(Particle_Raster_Light(5.0f, 1.5f) <= PARTICLE_SUN_TERM_MAX, "cap");

	// Glow: sun colour added for the part of the term above 1, capped; nothing at or below 1 or with no sun.
	Near(Particle_Raster_Glow(0.6f, 1.0f), 0.0f, "term 1: no glow");
	Near(Particle_Raster_Glow(0.6f, 0.5f), 0.0f, "darker: no glow");
	Near(Particle_Raster_Glow(0.0f, 1.5f), 0.0f, "no sun: no glow");
	Expect(Particle_Raster_Glow(0.6f, 1.5f) > 0.15f, "rim glows visibly");
	Expect(Particle_Raster_Glow(0.6f, 1.5f) <= PARTICLE_GLOW_MAX && Particle_Raster_Glow(9.0f, 9.0f) <= PARTICLE_GLOW_MAX, "glow cap");
	Expect(Particle_Raster_Glow(0.6f, 1.2f) < Particle_Raster_Glow(0.6f, 1.4f), "glow grows with the term");
	Near(Particle_Raster_Glow(0.6f, NAN), 0.0f, "NaN term: no glow");

	// Which lighting: the RT one with ray queries, the raster one without, none with soft particles off or the light off.
	Expect(Particle_Light_Mode(true, true, true) == PARTICLE_LIGHT_RT, "RT with ray queries");
	Expect(Particle_Light_Mode(true, false, true) == PARTICLE_LIGHT_RASTER, "raster without ray queries");
	Expect(Particle_Light_Mode(false, false, true) == PARTICLE_LIGHT_NONE, "soft particles off");
	Expect(Particle_Light_Mode(false, true, true) == PARTICLE_LIGHT_NONE, "soft particles off, RT");
	Expect(Particle_Light_Mode(true, false, false) == PARTICLE_LIGHT_NONE, "OPENW3D_PARTICLE_LIGHT=0");
	Expect(Particle_Light_Mode(true, true, false) == PARTICLE_LIGHT_NONE, "OPENW3D_PARTICLE_LIGHT=0, RT");

	// RT particle light (ffp_particle.vert): a fixed sun share instead of the white global ambient as sky.
	Near(Particle_Rt_Base(0.6f, 1.0f, 0.0f), 1.0f, "RT: unshadowed in full sun is the authored look");
	Expect(Particle_Rt_Base(0.6f, 0.0f, 0.0f) < 0.45f, "RT: sun shadow darkens clearly (white ambient gave 0.66)");
	Near(Particle_Rt_Base(0.6f, 0.0f, 0.0f), 1.0f - PARTICLE_SUN_SHARE, "RT: shadowed keeps the sky share");
	Expect(Particle_Rt_Base(0.2f, 0.0f, 0.0f) > Particle_Rt_Base(0.6f, 0.0f, 0.0f), "RT: a dim sun shades less");
	Near(Particle_Rt_Base(0.0f, 0.0f, 0.0f), 1.0f, "RT: no sun, no lights: unchanged");
	Expect(Particle_Rt_Base(0.0f, 0.0f, 0.3f) > 1.2f, "RT: no sun, a lamp brightens");
	Expect(Particle_Rt_Base(0.6f, 0.0f, 0.3f) > Particle_Rt_Base(0.6f, 0.0f, 0.0f), "RT: a lamp lights shadowed smoke");
	Near(Particle_Rt_Base(0.6f, 1.0f, 9.0f), PARTICLE_SUN_TERM_MAX, "RT: cap");
	Expect(Particle_Rt_Base(9.0f, 0.0f, 0.0f) >= PARTICLE_LIGHT_MIN, "RT: floor");
	Near(Particle_Rt_Base(NAN, NAN, NAN), 1.0f, "RT: NaN: unchanged");
	Near(Particle_Rt_Reference_Luma(0.2f), PARTICLE_FULL_SUN_LUMA / PARTICLE_SUN_SHARE, "RT: dim sun: fixed reference");
	Near(Particle_Rt_Reference_Luma(0.0f), PARTICLE_FULL_SUN_LUMA / PARTICLE_SUN_SHARE, "RT: no sun: fixed reference");
	Near(Particle_Rt_Reference_Luma(0.7f), 1.0f, "RT: bright sun: sun is its share of the reference");

	// RT per-pixel sun light (ffp.frag, particle_params.z = 1): the raster path's term and glow, with the sun's share
	// scaled by the vertex's shadow ray and the glow strength (OPENW3D_PARTICLE_GLOW).
	Near(Particle_Sun_Share(0.6f), PARTICLE_SUN_SHARE, "share: full sun");
	Near(Particle_Sun_Share(0.0f), 0.0f, "share: no sun");
	Near(Particle_Sun_Share(NAN), 0.0f, "share: NaN sun");
	Near(Particle_Rt_Pixel_Share(0.6f, 1.0f, 1.0f), Particle_Sun_Share(0.6f), "RT pixel: sunlit, strength 1 = raster share");
	Near(Particle_Rt_Pixel_Share(0.6f, 0.0f, 1.0f), 0.0f, "RT pixel: in the sun's shadow: no sun term");
	Near(Particle_Rt_Pixel_Share(0.6f, 0.5f, 1.0f), 0.5f * PARTICLE_SUN_SHARE, "RT pixel: half shadowed");
	Near(Particle_Rt_Pixel_Share(0.6f, 1.0f, 0.0f), 0.0f, "RT pixel: strength 0 = off");
	Near(Particle_Rt_Pixel_Share(0.6f, 1.0f, 9.0f), 1.0f, "RT pixel: share capped at 1");
	Near(Particle_Rt_Pixel_Share(NAN, NAN, NAN), 0.0f, "RT pixel: NaN: off");
	// The raster functions are the shared functions at the raster share (no shadow, strength 1).
	for (int t = 0; t <= 15; ++t) {
		const float term = 0.1f * float(t);
		Near(Particle_Shared_Light(Particle_Sun_Share(0.6f), term), Particle_Raster_Light(0.6f, term), "shared light = raster light");
		Near(Particle_Shared_Glow(Particle_Sun_Share(0.6f), term), Particle_Raster_Glow(0.6f, term), "shared glow = raster glow");
		Near(Particle_Shared_Light(0.0f, term), 1.0f, "share 0: authored look");
		Near(Particle_Shared_Glow(0.0f, term), 0.0f, "share 0: no glow");
	}
	// The C&C_Field night (sun luma 0.52), a sunlit thin back-lit edge of the soot: visibly lit in the sun's colour.
	Expect(Particle_Shared_Glow(Particle_Rt_Pixel_Share(0.52f, 1.0f, 1.0f), Particle_Sun_Term(-1.0f, 0.2f)) > 0.25f, "RT pixel: soot rim glows");
	Expect(Particle_Shared_Glow(Particle_Rt_Pixel_Share(0.52f, 0.0f, 1.0f), Particle_Sun_Term(-1.0f, 0.2f)) == 0.0f, "RT pixel: shadowed soot: no glow");

	// The camera a particle draw's vertices are in: W3D's point groups (pointgr.cpp) move their points to camera space
	// and draw with an identity view, so their camera is the frame's world camera, not the draw's view.
	{
		const float identity[16] = { 1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1 };
		const float world[16] = { 0, 0, 1, 0, 1, 0, 0, 0, 0, 1, 0, 0, 81.5f, -59.5f, -1.7f, 1 };		// a C&C_Islands camera
		const float other[16] = { 1, 0, 0, 0, 0, 0, 1, 0, 0, 1, 0, 0, 5, 6, 7, 1 };		// another camera (a scope's)
		Expect(Particle_Camera_View(identity, world, true) == world, "identity view (point group): the world camera");
		Expect(Particle_Camera_View(world, world, true) == world, "world view: itself");
		Expect(Particle_Camera_View(other, world, true) == other, "another camera keeps its own view");
		Expect(Particle_Camera_View(identity, world, false) == identity, "no world camera: the draw's view");
		float near_identity[16];
		for (int i = 0; i < 16; ++i) {
			near_identity[i] = identity[i];
		}
		near_identity[12] = 0.5f;		// a translated view is a real camera
		Expect(Particle_Camera_View(near_identity, world, true) == near_identity, "translated view is no identity");
	}

	if (Failures == 0) {
		std::cout << "particle light tests passed\n";
	}
	return Failures == 0 ? 0 : 1;
}
