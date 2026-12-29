#ifndef PARALLAX_GLSL
#define PARALLAX_GLSL
// Parallax occlusion mapping (RhiEnhancement::PARALLAX_MAPPING): the march over the setup's height map (the alpha of
// Data\HD\normals\<stem>_nrm.png). vk_parallax.h holds the same constants and formulas line by line; its tests
// (tests/ww3d2/ParallaxTests.cpp) pin them. A change here goes there too.
//
// The includer defines PARALLAX_HEIGHT(uv) (0..1, 1 the top of the relief): ffp.frag reads normal_map with the
// triangle's UV derivatives, rt_relight.comp the RT texture at the relight's mip level.
//
// The relief: height 1 is the top, 0 the bottom, depth apart; the triangle lies at height 0.5, so a flat map moves nothing.

const float PARALLAX_FADE_START = 4.0;		// vk_parallax.h PARALLAX_FADE_START (m)
const float PARALLAX_FADE_END = 12.0;		// PARALLAX_FADE_END (m)
const float PARALLAX_GRAZING_LOW = 0.15;	// PARALLAX_GRAZING_LOW (cosine)
const float PARALLAX_GRAZING_HIGH = 0.35;	// PARALLAX_GRAZING_HIGH
const int PARALLAX_MIN_STEPS = 8;			// PARALLAX_MIN_STEPS
const int PARALLAX_MAX_STEPS = 32;			// PARALLAX_MAX_STEPS
const float PARALLAX_SHADOW = 0.35;			// PARALLAX_SHADOW
const int PARALLAX_SHADOW_STEPS = 8;		// PARALLAX_SHADOW_STEPS

// vk_parallax.h Parallax_Fade: distance from the eye (m), cos_view = |dot(view ray, normal)|.
float Parallax_Fade(float distance_m, float cos_view)
{
	if (!(distance_m >= 0.0) || !(cos_view >= 0.0)) {
		return 0.0;
	}
	return (1.0 - smoothstep(PARALLAX_FADE_START, PARALLAX_FADE_END, distance_m)) *
		smoothstep(PARALLAX_GRAZING_LOW, PARALLAX_GRAZING_HIGH, cos_view);
}

// vk_parallax.h Parallax_Steps
int Parallax_Steps(float cos_view)
{
	float c = clamp(cos_view, 0.0, 1.0);
	float steps = float(PARALLAX_MAX_STEPS) + (float(PARALLAX_MIN_STEPS) - float(PARALLAX_MAX_STEPS)) * c;
	return clamp(int(steps + 0.5), PARALLAX_MIN_STEPS, PARALLAX_MAX_STEPS);
}

// vk_parallax.h Parallax_Span: the UV the ray crosses over the whole depth. rate: UV per metre along the ray; normal_rate:
// dot(normal, ray) (< 0 toward the surface).
vec2 Parallax_Span(vec2 rate, float normal_rate, float depth_m, float fade)
{
	return rate * (depth_m * fade / max(-normal_rate, 1e-3));
}

// vk_parallax.h Parallax_March: from height 1 at uv - span / 2 down to height 0 at uv + span / 2; the first sample whose
// relief reaches the ray, refined linearly with the step before. Returns where the picture is read.
vec2 Parallax_Uv(vec2 uv, vec2 span, int steps)
{
	steps = max(steps, 1);
	float prev_s = 0.0, prev_gap = 0.0;
	for (int i = 0; i <= steps; ++i) {
		float s = float(i) / float(steps);
		vec2 at = uv + span * (s - 0.5);
		float gap = PARALLAX_HEIGHT(at) - (1.0 - s);
		if (gap >= 0.0) {
			float hit = s;
			if (i > 0) {
				hit = prev_s + (s - prev_s) * (prev_gap / (prev_gap - gap));
			}
			return uv + span * (hit - 0.5);
		}
		prev_s = s;
		prev_gap = gap;
	}
	return uv + span * 0.5;
}

// vk_parallax.h Parallax_Shadow: from the point read (height h0) toward the sun, sun_span UV per unit of height; 0 lit,
// 1 in the relief's own shadow.
float Parallax_Shadow(vec2 uv, float h0, vec2 sun_span)
{
	float occluded = 0.0;
	for (int i = 1; i <= PARALLAX_SHADOW_STEPS; ++i) {
		float rise = (1.0 - h0) * float(i) / float(PARALLAX_SHADOW_STEPS);
		occluded = max(occluded, PARALLAX_HEIGHT(uv + sun_span * rise) - (h0 + rise));
	}
	return smoothstep(0.0, 0.15, occluded);
}

#endif
