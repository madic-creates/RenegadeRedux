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

// option: the switch; blast_radius: the explosion's decal radius (m); ground_up: z of the hit surface's normal.
inline bool Crater_Wanted(bool option, float blast_radius, float ground_up)
{
	return option && blast_radius >= CRATER_MIN_RADIUS && ground_up >= 0.6f;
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
