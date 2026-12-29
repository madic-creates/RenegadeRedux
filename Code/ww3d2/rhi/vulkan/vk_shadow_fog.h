#pragma once

// Volumetric fog without ray queries (RhiEnhancement::VOLUMETRIC_FOG on a GPU or setting without the RT fog;
// docs/RHI_DESIGN.md "Volumetric fog without ray tracing"). The portable rules of vk_shadow_fog.cpp and the CPU reference of
// what shadow_fog.comp does where it differs from rt_volumetric.comp: the sun is shadowed by the sun shadow-map cascades
// instead of shadow rays, the local lights are unshadowed, and the shaft cover comes from the shadow map's roof layer.
// The medium, the phases, the near ramp, the haze share, the lamp halos and the history are the RT fog's
// (vk_volumetric_quality.h). No Vulkan: the tests use it.

#include "vk_volumetric_quality.h"

#include <cmath>
#include <cstddef>

namespace vkrhi {

// Runs where the RT fog does not (no ray queries, RT off, or its pipeline failed), on the HDR float image in place.
constexpr bool Shadow_Fog_Active(bool option_on, bool rt_fog_running, bool hdr_on, bool scene_storage)
{
	return option_on && !rt_fog_running && hdr_on && scene_storage;
}

// March samples per half-resolution pixel by quality (1 low, 2 medium, 3 high; out of range clamps). Every sample takes
// two shadow-map taps (static and dynamic casters) instead of sharing a few shadow rays, so the march can afford more
// samples than the RT fog's 8 / 12 / 12; the temporal history averages the per-frame offset.
inline int Shadow_Fog_Steps(int quality)
{
	if (quality <= 1) {
		return 12;
	}
	if (quality == 2) {
		return 16;
	}
	return 24;
}

// Without a shadow ray the sun's visibility in the air comes from the cascades: inside them the lit fraction of the static
// and the dynamic casters (the smaller), beyond them the roof layer (static casters seen from straight above: 0 under a
// roof, 1 under open sky; 1 outside the roof layer too). No surface, so no normal offset.
inline float Shadow_Fog_Sun_Lit(bool in_cascades, float lit_static, float lit_dynamic, float outdoor)
{
	if (in_cascades) {
		return lit_static < lit_dynamic ? lit_static : lit_dynamic;
	}
	return outdoor;
}

// The shaft cover (Fog_Shaft_Cover) from the roof layer: 64 points on a disk of this radius round the eye (Fibonacci
// spiral); cover = the share under a roof. The RT fog's sky rays see walls too; the roof layer sees what lies overhead,
// which is what a cave or hall roof is.
constexpr float SHADOW_FOG_COVER_RADIUS_M = 6.0f;
// The lit share of the air round the eye: 64 points up to this distance (Fibonacci sphere). No rays, so not clipped at
// walls: a little more of the air counts as sunlit than in the RT fog.
constexpr float SHADOW_FOG_LIT_REACH_M = 12.0f;
// Without the sky rays' hit distances there is no enclosure size: a fixed span for the shaft boost (Fog_Shaft_Span; the
// RT fog's snow caves come out at 15 to 30 m, interiors 5 to 14 m).
constexpr float SHADOW_FOG_SHAFT_SPAN_M = 15.0f;

inline float Shadow_Fog_Cover(int roofed, int samples)
{
	return samples > 0 ? float(roofed) / float(samples) : 0.0f;
}

// Local lights: no light grid without RT, so each frame the SHADOW_FOG_MAX_LIGHTS lights that matter most near the eye
// go to the march in a uniform block, unshadowed (the level's lamps with their halo medium, the dynamic lights such as
// muzzle flashes and blasts without). Short range: a light whose halo or range ends more than SHADOW_FOG_LIGHT_REACH_M
// from the eye is left out.
constexpr int SHADOW_FOG_MAX_LIGHTS = 8;
constexpr float SHADOW_FOG_LIGHT_REACH_M = 60.0f;

// Score of a light (bigger first; 0: never picked). intensity: the light's brightest colour channel; reach: its range
// (atten_end); eye_distance_m: from the eye to the light.
inline float Shadow_Fog_Light_Score(float intensity, float reach, float eye_distance_m)
{
	if (!(intensity > 0.0f) || !(reach > 0.0f) || eye_distance_m - reach > SHADOW_FOG_LIGHT_REACH_M) {
		return 0.0f;
	}
	return intensity * reach * reach / (reach * reach + eye_distance_m * eye_distance_m);
}

// Indices of up to max_out lights (any type with position[3], color[3], atten_end) by falling score, ties by index;
// returns how many.
template <class Light>
int Shadow_Fog_Select_Lights(const Light *lights, size_t count, const float eye[3], int max_out, int *out)
{
	float scores[SHADOW_FOG_MAX_LIGHTS * 8];
	const int cap = max_out < int(sizeof(scores) / sizeof(scores[0])) ? max_out : int(sizeof(scores) / sizeof(scores[0]));
	int n = 0;
	for (size_t i = 0; i < count && cap > 0; ++i) {
		const Light &light = lights[i];
		const float dx = light.position[0] - eye[0], dy = light.position[1] - eye[1], dz = light.position[2] - eye[2];
		float intensity = light.color[0] > light.color[1] ? light.color[0] : light.color[1];
		intensity = intensity > light.color[2] ? intensity : light.color[2];
		const float score = Shadow_Fog_Light_Score(intensity, light.atten_end, std::sqrt(dx * dx + dy * dy + dz * dz));
		if (!(score > 0.0f) || (n == cap && score <= scores[n - 1])) {
			continue;
		}
		int k = n < cap ? n++ : n - 1;
		while (k > 0 && scores[k - 1] < score) {
			scores[k] = scores[k - 1];
			out[k] = out[k - 1];
			--k;
		}
		scores[k] = score;
		out[k] = int(i);
	}
	return n;
}

} // namespace vkrhi
