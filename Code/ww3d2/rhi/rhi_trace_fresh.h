#pragma once

// New marks (RhiTrace: bullet holes, scorch marks, tracks) and the temporal upscalers. A mark changes the picture of a
// surface that does not move, so nothing tells TAAU, DLSS or FSR that their history is out of date there: DLSS let a
// bullet hole in over about 17 frames. In its first drawn frames a mark therefore raises the upscalers' reactive mask
// where it changes the picture (for DLSS: New_Mark). Portable, no Vulkan; trace.frag and reactive_mask.glsl mirror these rules.

#include <algorithm>
#include <cmath>

// Frames a mark asks for (OPENW3D_TRACE_FRESH overrides it, 0 = off).
constexpr float TRACE_FRESH_FRAMES = 2.0f;

// now, first: numbers of the trace pass's drawn frames.
inline bool Trace_Is_Fresh(float now, float first, float frames)
{
	return now - first < frames;
}

// factor: what the mark multiplies a channel of the picture with (1 = unchanged).
inline float Trace_Fresh_Mask(float factor)
{
	const float t = std::min(std::max((std::fabs(factor - 1.0f) - 0.02f) / 0.13f, 0.0f), 1.0f);
	return t * t * (3.0f - 2.0f * t);
}

// The reactive mask as the passes read it that spare blended effects in front of a surface (AO, contact shadows, wet
// ground). A new mark lies on the surface and is not spared: it writes r and g alone. World draws write r alone, the
// other effects all channels.
inline float Blended_Mask(float r, float g, float b)
{
	return g > 0.0f && b <= 0.0f && r <= g ? 0.0f : r;
}

// Where a new mark clearly changes the pixel and nothing blended covers it. DLSS ignores the reactive mask (its picture is
// bit-identical with and without), so motion.comp sends these pixels' history off the screen, which DLSS does honour.
inline bool New_Mark(float r, float g, float b)
{
	return g > 0.25f && b <= 0.0f && r <= g;
}
