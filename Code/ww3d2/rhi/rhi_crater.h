#pragma once

// Lasting impact craters (RhiEnhancement::IMPACT_CRATERS, ImpactCraters, --impact-craters, OPENW3D_IMPACT_CRATERS): a
// heavy blast on the ground leaves a shallow crater under its scorch mark, a trace of kind RhiTraceKind::CRATER
// (Combat/traces.cpp, vk_traces.cpp). It is not geometry: trace.frag shades the ground in the mark as if it had this
// profile (relief light, the rim's shadow in the bowl, churned earth), so it works on any surface the depth buffer has,
// with or without ray tracing. Only for the eye: nothing is saved or sent. Portable, no Vulkan; trace.frag mirrors
// Crater_Height.

#include <algorithm>

constexpr float CRATER_MIN_RADIUS = 2.0f;		// blast decal radius (m) from which a crater is left (shells, rockets, barrels: 2)
constexpr float CRATER_MAX_HALF = 4.5f;			// half its size at most (m)
constexpr float CRATER_LIFE = 300.0f;			// seconds before it has faded (as bullet holes)
constexpr float CRATER_RIM = 0.55f;				// radius of the rim's crest, 1 = edge of the mark
constexpr float CRATER_DEPTH = 0.15f;			// depth of the middle below the ground, in half sizes
constexpr float CRATER_RIM_HEIGHT = 0.055f;		// height of the rim above the ground
constexpr float CRATER_RIM_WIDTH = 0.13f;

inline float Crater_Smoothstep(float a, float b, float x)
{
	const float t = std::min(std::max((x - a) / (b - a), 0.0f), 1.0f);
	return t * t * (3.0f - 2.0f * t);
}

// Only the ground the crater was made on. above: how far a pixel lies above the mark's plane (m); half: its half size.
// Up to the rim's height and a little more it is full; a ramp, a step or a building base that rises beyond that keeps
// its look. Dips below the plane keep the crater. trace.frag mirrors it.
inline float Crater_Plane_Fade(float above, float half)
{
	const float full = CRATER_RIM_HEIGHT * half + 0.04f;
	return 1.0f - Crater_Smoothstep(full, full + 0.12f, above);
}

// facing: cosine between the pixel's surface and the mark's normal. Full within about 10 degrees, nothing past about
// 26 (the old test let a 35 degree ramp through). trace.frag mirrors it.
inline float Crater_Facing_Fade(float facing)
{
	return Crater_Smoothstep(0.9f, 0.985f, facing);
}

// option: the switch; blast_radius: the explosion's decal radius (m); ground_up: z of the hit surface's normal; soft:
// the surface can be dug (earth, sand, gravel, snow; not concrete, metal or wood: a ramp or the base of a building keeps
// its look).
inline bool Crater_Wanted(bool option, float blast_radius, float ground_up, bool soft)
{
	return option && soft && blast_radius >= CRATER_MIN_RADIUS && ground_up >= 0.6f;
}

inline float Crater_Half_Size(float blast_radius)
{
	return std::min(blast_radius * 1.15f, CRATER_MAX_HALF);
}

// Height of the ground in the crater at r (1 = edge of the mark), in half sizes: a bowl down to -CRATER_DEPTH, a rim
// crest at CRATER_RIM, falling off to 0 at the edge.
inline float Crater_Height(float r)
{
	if (r >= 1.0f) {
		return 0.0f;
	}
	const float x = std::min(r / CRATER_RIM, 1.0f);
	const float bowl = -CRATER_DEPTH * (1.0f - x * x) * (1.0f - x * x);
	const float d = (r - CRATER_RIM) / CRATER_RIM_WIDTH;
	const float rim = CRATER_RIM_HEIGHT / (1.0f + d * d);
	const float t = std::min(std::max((r - 0.7f) / 0.3f, 0.0f), 1.0f);
	return (bowl + rim) * (1.0f - t * t * (3.0f - 2.0f * t));
}
