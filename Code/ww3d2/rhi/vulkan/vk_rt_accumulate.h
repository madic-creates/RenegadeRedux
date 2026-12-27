#pragma once

// Temporal accumulation of the ray traced lighting signals (rt_accumulate.comp; vk_raytrace.cpp Rt_Accumulate): the AO and
// shadow mask (rt_lighting), the indirect light of dynamically lit surfaces (rt_gi) and the level relighting (rt_relight) trace
// one ray per pixel and frame with a temporal upscaler. The a-trous filter alone leaves blotches that change every frame, which
// DLSS, FSR and TAAU let through as flicker (sharpening makes it worse). So before the filter, each frame's rays are blended into
// a history of that signal, reprojected with the camera and, for moving objects, their object motion. The same numbers are in rt_accumulate.comp.
// Portable (no Vulkan), for the tests.

namespace vkrhi {

// Weight of this frame's rays in a history that saw the same surface: about 1 / ALPHA frames are averaged (noise std / 2.3 at 0.15
// on top of the upscaler's own), and a light that changes is followed within a few frames even where the clip below lets it in.
constexpr float RT_ACCUM_ALPHA = 0.15f;

// The history is clipped to this frame's 3 x 3 neighbourhood mean +- RT_ACCUM_CLIP standard deviations: where the rays agree (a
// shadow that moved in or out, a lamp switched on) it follows at once; where they are noisy (penumbra, AO) the box is wide and
// the history is kept.
constexpr float RT_ACCUM_CLIP = 1.5f;

// A history texel is reused only where it saw the same surface: its stored view distance and the distance this frame's pixel
// had from last frame's eye agree within RT_ACCUM_DISTANCE_TOLERANCE (relative) + 0.1 m. A negative stored distance: nothing.
constexpr float RT_ACCUM_DISTANCE_TOLERANCE = 0.03f;

inline bool Rt_Accum_Match(float stored_distance, float expected_distance)
{
	if (stored_distance < 0.0f || expected_distance < 0.0f) {
		return false;
	}
	const float difference = stored_distance > expected_distance ? stored_distance - expected_distance : expected_distance - stored_distance;
	return difference <= expected_distance * RT_ACCUM_DISTANCE_TOLERANCE + 0.1f;
}

// Last frame's texel of a surface point: 'screen' is where last frame's (unjittered) view-projection puts it, in the pixel units
// of rt_lighting.comp world_at (pixel p sees screen p - jitter). Last frame's pixel q saw screen q - previous_jitter, so the
// nearest is round(screen + previous_jitter).
inline int Rt_Accum_Texel(float screen, float previous_jitter)
{
	const float at = screen + previous_jitter + 0.5f;
	const int truncated = int(at);
	return float(truncated) > at ? truncated - 1 : truncated;	// floor
}

// Moving objects (vehicles, characters, doors): the world pass writes each opaque pixel's object motion to ObjectMotion (rgb =
// last frame's world position - this frame's, a = 1, or 0.75 for things without traces; static geometry writes 0 motion).
// Rocks put their relief's normal there instead (a = 2 + sun), and pixels nothing wrote (sky, water) keep a = 0. Same test as
// motion.comp.
inline bool Rt_Accum_Object_Motion(float written)
{
	return written > 0.5f && written < 1.5f;
}

// Where this pixel's surface point was last frame: moved back by its object motion before it goes into last frame's view, so
// the history of a moving object is found where it was and its stored distance (from last frame's eye) matches. Grass pixels
// carry the ground under them (rt_grass_to_ground), which stands still: the blades' sway is not applied.
inline void Rt_Accum_Previous_Point(const float world[3], const float motion[4], bool grass, float previous[3])
{
	const bool moves = !grass && Rt_Accum_Object_Motion(motion[3]);
	for (int i = 0; i < 3; ++i) {
		previous[i] = world[i] + (moves ? motion[i] : 0.0f);
	}
}

// One channel: the history clipped to the neighbourhood, then this frame's value blended in.
inline float Rt_Accum_Blend(float history, float current, float mean, float sigma)
{
	const float low = mean - RT_ACCUM_CLIP * sigma, high = mean + RT_ACCUM_CLIP * sigma;
	const float clipped = history < low ? low : history > high ? high : history;
	return clipped + (current - clipped) * RT_ACCUM_ALPHA;
}

} // namespace vkrhi
