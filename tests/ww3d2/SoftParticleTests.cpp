// Soft particles (vk_soft_particles.h): which blend modes get the depth fade, how, and when the depth is copied.

#include "vk_soft_particles.h"

#include <cmath>
#include <iostream>

using namespace vkrhi;

namespace {

int Failures = 0;

void Check(int got, int expected, const char *what)
{
	if (got != expected) {
		std::cerr << what << ": got " << got << ", expected " << expected << "\n";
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

// Depth buffer value of view depth z under a perspective projection (p33, p34, p43; p44 = 0): d = (z p33 + p43) / (z p34).
float Depth_Of(float z, float p33, float p34, float p43)
{
	return (z * p33 + p43) / (z * p34);
}

// D3DBLEND values
const unsigned ZERO = 1, ONE = 2, SRCCOLOR = 3, INVSRCCOLOR = 4, SRCALPHA = 5, INVSRCALPHA = 6;

} // namespace

int main()
{
	// Additive (dest ONE): the colour fades, whatever scales the source.
	Check(Soft_Particle_Kind(ONE, ONE), SOFT_PARTICLE_FADE_COLOR, "additive");
	Check(Soft_Particle_Kind(SRCALPHA, ONE), SOFT_PARTICLE_FADE_COLOR, "additive, source alpha");

	// Alpha blend: the alpha fades.
	Check(Soft_Particle_Kind(SRCALPHA, INVSRCALPHA), SOFT_PARTICLE_FADE_ALPHA, "alpha blend");

	// Screen (ONE, INVSRCCOLOR): src + dst * (1 - src). The fireballs of the C&C_Field blasts (e_master01.tga) use it;
	// a faded source gives dst where the sprite meets the ground.
	Check(Soft_Particle_Kind(ONE, INVSRCCOLOR), SOFT_PARTICLE_FADE_COLOR, "screen");

	// Others are left alone: a faded source would not give dst.
	Check(Soft_Particle_Kind(SRCALPHA, INVSRCCOLOR), SOFT_PARTICLE_NONE, "screen with source alpha");
	Check(Soft_Particle_Kind(ZERO, SRCCOLOR), SOFT_PARTICLE_NONE, "multiply");
	Check(Soft_Particle_Kind(ONE, ZERO), SOFT_PARTICLE_NONE, "opaque");

	// How far behind a fragment the opaque world is. The game's camera is right-handed (C&C_Field: p33 -1.00058,
	// p34 -1, p43 -0.26015; view z negative in front of the eye): the old D3D-only formula gave a scene depth of about
	// -0.13 m there, so the fade went by the distance to the eye and never by the geometry behind.
	const float rh33 = -1.00058f, rh43 = -0.26015f;
	Near(Soft_Particle_Behind(Depth_Of(-30.5f, rh33, -1.0f, rh43), rh33, -1.0f, rh43, -30.0f), 0.5f, "right-handed: ground 0.5 m behind");
	Near(Soft_Particle_Behind(Depth_Of(-30.0f, rh33, -1.0f, rh43), rh33, -1.0f, rh43, -30.0f), 0.0f, "right-handed: touching");
	Near(Soft_Particle_Behind(Depth_Of(-80.0f, rh33, -1.0f, rh43), rh33, -1.0f, rh43, -30.0f), 50.0f, "right-handed: 50 m behind");
	// Left-handed D3D projection (near 0.26, far 448): view z positive in front.
	const float lh33 = 1.00058f, lh43 = -0.26015f;
	Near(Soft_Particle_Behind(Depth_Of(30.5f, lh33, 1.0f, lh43), lh33, 1.0f, lh43, 30.0f), 0.5f, "left-handed: ground 0.5 m behind");
	Near(Soft_Particle_Behind(Depth_Of(80.0f, lh33, 1.0f, lh43), lh33, 1.0f, lh43, 30.0f), 50.0f, "left-handed: 50 m behind");
	// The cleared depth (1.0, nothing drawn): far behind, both ways.
	Check(Soft_Particle_Behind(1.0f, rh33, -1.0f, rh43, -30.0f) > 100.0f, true, "right-handed: cleared depth is far");
	Check(Soft_Particle_Behind(1.0f, lh33, 1.0f, lh43, 30.0f) > 100.0f, true, "left-handed: cleared depth is far");

	// A frame's first soft particle (or waterfall) always copies.
	ParticleDepthState state;
	Check(Particle_Depth_Copy_Needed(state, 7), true, "first use in a frame");
	Particle_Depth_Copied(state, 7);
	Check(Particle_Depth_Copy_Needed(state, 7), false, "copied, nothing written since");

	// Particles drawn before the world (C&C_Field, blasts: right after the sky) copied a nearly empty depth; the
	// world's opaque draws afterwards make that copy stale, so the next particle copies again.
	Particle_Depth_Note_Write(state, 7);
	Check(Particle_Depth_Copy_Needed(state, 7), true, "depth written after the copy");
	Particle_Depth_Copied(state, 7);
	Check(Particle_Depth_Copy_Needed(state, 7), false, "copied again");

	// Writes before any copy in this frame, or after last frame's copy, change nothing: the first use copies anyway.
	ParticleDepthState fresh;
	Particle_Depth_Note_Write(fresh, 3);
	Check(Particle_Depth_Copy_Needed(fresh, 3), true, "write before the first copy");
	Particle_Depth_Copied(fresh, 3);
	Check(Particle_Depth_Copy_Needed(fresh, 3), false, "the write came before the copy");
	Particle_Depth_Note_Write(fresh, 4);
	Check(Particle_Depth_Copy_Needed(fresh, 4), true, "next frame: first use");
	Particle_Depth_Copied(fresh, 4);
	Check(Particle_Depth_Copy_Needed(fresh, 4), false, "next frame: copied");

	// Particles and opaque draws taking turns: at most PARTICLE_DEPTH_MAX_COPIES copies a frame, then the last copy stays.
	ParticleDepthState busy;
	unsigned copies = 0;
	for (int i = 0; i < 20; ++i) {
		if (Particle_Depth_Copy_Needed(busy, 9)) {
			Particle_Depth_Copied(busy, 9);
			++copies;
		}
		Particle_Depth_Note_Write(busy, 9);
	}
	Check(copies == PARTICLE_DEPTH_MAX_COPIES, true, "copies capped per frame");
	Check(Particle_Depth_Copy_Needed(busy, 10), true, "the cap is per frame");

	// Copied this frame (the waterfall spray needs a copy, stale or not).
	Check(Particle_Depth_Copied_This_Frame(busy, 9), true, "copied in frame 9");
	Check(Particle_Depth_Copied_This_Frame(busy, 10), false, "not yet in frame 10");

	// Which draws write the depth the particles read: world pass, scene depth, depth test on, writes on.
	Check(Writes_Particle_Depth(true, true, true, true, false), true, "opaque world draw");
	Check(Writes_Particle_Depth(true, true, true, false, false), false, "no depth writes");
	Check(Writes_Particle_Depth(true, true, false, true, false), false, "depth off");
	Check(Writes_Particle_Depth(false, true, true, true, false), false, "not the world pass");
	Check(Writes_Particle_Depth(true, false, true, true, false), false, "another depth target");
	Check(Writes_Particle_Depth(true, true, true, true, true), false, "blended draw that writes depth (alpha sprite)");

	// The fade over the soft distance (OPENW3D_SOFT_FADE, 0.75 m).
	Near(Soft_Particle_Fade(0.375f, 0.75f), 0.5f, "half way");
	Near(Soft_Particle_Fade(-1.0f, 0.75f), 0.0f, "in front of the fragment");
	Near(Soft_Particle_Fade(5.0f, 0.75f), 1.0f, "far behind");
	return Failures == 0 ? 0 : 1;
}
