#pragma once

// Parallax occlusion mapping (RhiEnhancement::PARALLAX_MAPPING, docs/specs/surface-detail.md, docs/RHI_DESIGN.md
// "Parallax mapping"): the picture is looked up where the eye ray meets the relief of the setup's height map
// (the alpha of Data\HD\normals\<stem>_nrm.png, hd_height.py) instead of on the flat triangle. Raster (ffp.frag) and the
// RT relight (rt_relight.comp) march the same relief with parallax.glsl, which implements these formulas line by line;
// the tests pin the CPU copies here (tests/ww3d2/ParallaxTests.cpp). Portable, no Vulkan.
//
// The relief: height 1 is the top, 0 the bottom, depth (metres) apart; the triangle lies at height 0.5 (hd_height.py
// centres a flat picture at 0.5), so a flat map shifts nothing and the relief stands as much out of the wall as into it.

#include <algorithm>
#include <cmath>

namespace vkrhi {

// Distance fade (metres): full relief up to the start, none from the end on (smoothstep between). Past a few metres
// the relief is under a pixel; the fade keeps it from popping at a fixed distance.
constexpr float PARALLAX_FADE_START = 4.0f;
constexpr float PARALLAX_FADE_END = 12.0f;
// Grazing fade: cosine of the angle between the view ray and the surface normal. Below the low end the march would need
// far more steps than it has (swimming, stair steps): flat there, full relief from the high end on.
constexpr float PARALLAX_GRAZING_LOW = 0.15f;
constexpr float PARALLAX_GRAZING_HIGH = 0.35f;
// Steps of the march: few head-on (the ray crosses little of the picture), more at grazing angles.
constexpr int PARALLAX_MIN_STEPS = 8;
constexpr int PARALLAX_MAX_STEPS = 32;
// Self-shadow of the relief toward the sun: the largest darkening (shading without RT relight bump).
constexpr float PARALLAX_SHADOW = 0.35f;
// Steps of the shadow march toward the sun.
constexpr int PARALLAX_SHADOW_STEPS = 8;

// The setup's relief depths (normals.txt, hd_height.py DEPTH_CM: 0.4 cm metal, 0.8 cm concrete) are what the paint suggests
// physically, but marched as they are they shift the picture by about a texel at 1 to 3 m: nothing to see (td-4186ef
// captures; gain 6 still only hinted at the grooves, 15 shows them clearly at 1 to 3 m). The march scales them by this gain (OPENW3D_PARALLAX_GAIN overrides it for tuning); the bump keeps the setup's
// slopes. The depths stay as they are for that reason: hd_height.py tunes the relief's shape instead
// (CATEGORY_BANDS, NORMAL_BANDS, LIFT_RELIEF).
constexpr float PARALLAX_RELIEF_GAIN = 15.0f;

// ParallaxDepth (INI, percent of the relief depth above; OPENW3D_PARALLAX_DEPTH): 50..200, default 100.
constexpr int PARALLAX_DEPTH_MIN = 50;
constexpr int PARALLAX_DEPTH_MAX = 200;
constexpr int PARALLAX_DEPTH_DEFAULT = 100;

inline int Parallax_Depth_Percent(int percent)
{
	return std::min(std::max(percent, PARALLAX_DEPTH_MIN), PARALLAX_DEPTH_MAX);
}

// Relief depth in metres the march uses: the setup's depth (cm) times the gain and the ParallaxDepth percent.
inline float Parallax_Depth_Metres(float setup_depth_cm, float gain, int percent)
{
	if (!(setup_depth_cm > 0.0f) || !(gain > 0.0f)) {
		return 0.0f;
	}
	return setup_depth_cm * 0.01f * gain * float(Parallax_Depth_Percent(percent)) * 0.01f;
}

// Which stage's picture the march moves: stage 0, or stage 1 of a lightmapped draw (stage 0 is the lightmap there; its UV
// stays).
inline int Parallax_Stage(bool lightmap_bake)
{
	return lightmap_bake ? 1 : 0;
}

// Whether a draw takes stage 0's raster bump map (Bump maps; ffp.frag Bump_Factor scales the colour by the draw's lights on the
// bumped over the smooth normal). Not a lightmapped draw, though D3DRS_LIGHTING is on there: its material only glows (emissive
// 1, diffuse 0, no lights), so there is nothing to bend, and stage 0 is the lightmap. The map would only keep the normal slot
// from the parallax, which marches and shades the relief of the picture in stage 1. (Most have detail-only normals and never
// took it: meshvertexnormals.h. This is for those with lighting normals: an environment mapper, or sorted.)
inline bool Raster_Bumped(bool lighting, bool lightmap_bake)
{
	return lighting && !lightmap_bake;
}

// Whether the RT relight's surface detail (rt_detail: RT and its bump on) shades the relief of the draw's picture, so the
// raster does not. It takes lightmapped draws as receivers in Relit world only (vk_relit_world.h Relit_Lightmap_Relights).
inline bool Relight_Shades_Relief(bool rt_detail, bool lightmap_bake, bool relit_world)
{
	return rt_detail && (!lightmap_bake || relit_world);
}

// Whether the march moves the picture of 'stage' (Parallax_Stage). Ground pictures (rock, terrain: Texture::Rock,
// Texture::Terrain) get their relief from the rock and terrain shaders on stage 0, never from this march; a lightmapped
// draw's ground (stage 1) stays flat too, since the generic march at the ground's relief (dirt 1.2 cm, rock 3 cm, raised by
// PARALLAX_RELIEF_GAIN) smears its fine grain into long streaks at grazing angles (td-8a089c captures).
inline bool Parallax_Picture_Marched(int stage, bool ground_picture)
{
	return stage == 0 || !ground_picture;
}

// Surface wear reads its picture's height from the normal slot: free without parallax, or the same picture's map when the
// parallax marches the wear's own stage; another stage's map there would be the wrong picture's height.
inline bool Parallax_Shares_Height(bool parallax_active, int parallax_stage, int wear_stage)
{
	return !parallax_active || parallax_stage == wear_stage;
}

inline float Parallax_Smoothstep(float edge0, float edge1, float x)
{
	const float t = std::min(std::max((x - edge0) / (edge1 - edge0), 0.0f), 1.0f);
	return t * t * (3.0f - 2.0f * t);
}

// How much of the relief a pixel gets: distance from the eye (m) and cos_view = |dot(view ray, normal)|.
inline float Parallax_Fade(float distance_m, float cos_view)
{
	if (!(distance_m >= 0.0f) || !(cos_view >= 0.0f)) {
		return 0.0f;		// (NaN)
	}
	return (1.0f - Parallax_Smoothstep(PARALLAX_FADE_START, PARALLAX_FADE_END, distance_m)) *
		Parallax_Smoothstep(PARALLAX_GRAZING_LOW, PARALLAX_GRAZING_HIGH, cos_view);
}

// Steps of the march: PARALLAX_MIN_STEPS head-on (cos_view 1) up to PARALLAX_MAX_STEPS at grazing (0).
inline int Parallax_Steps(float cos_view)
{
	const float c = std::min(std::max(cos_view, 0.0f), 1.0f);		// (NaN: max(NaN, 0) is 0 in this order)
	const float steps = float(PARALLAX_MAX_STEPS) + (float(PARALLAX_MIN_STEPS) - float(PARALLAX_MAX_STEPS)) * c;
	return std::min(std::max(int(steps + 0.5f), PARALLAX_MIN_STEPS), PARALLAX_MAX_STEPS);
}

// The UV the eye ray crosses from the top of the relief to its bottom ('span'), from the ray's rate in UV per metre
// along it (grad_u . d, grad_v . d: the UV gradients of the surface in world units) and its normal component
// (dot(n, d) < 0 toward the surface), scaled by the depth (m) and the fade.
inline void Parallax_Span(float rate_u, float rate_v, float normal_rate, float depth_m, float fade, float *span_u, float *span_v)
{
	const float k = depth_m * fade / std::max(-normal_rate, 1e-3f);
	*span_u = rate_u * k;
	*span_v = rate_v * k;
}

// The march (parallax.glsl Parallax_Uv): the ray goes from height 1 at uv - span / 2 down to height 0 at uv + span / 2
// in 'steps' steps; the first sample whose relief reaches the ray, refined linearly between it and the step before.
// 'height(u, v)' returns 0..1. Returns where the picture is read.
template <class Height>
inline void Parallax_March(const Height &height, float u, float v, float span_u, float span_v, int steps, float *out_u, float *out_v)
{
	steps = std::max(steps, 1);
	float prev_s = 0.0f, prev_gap = 0.0f;
	for (int i = 0; i <= steps; ++i) {
		const float s = float(i) / float(steps);
		const float su = u + span_u * (s - 0.5f), sv = v + span_v * (s - 0.5f);
		const float gap = height(su, sv) - (1.0f - s);		// >= 0: the relief reaches the ray
		if (gap >= 0.0f) {
			float hit = s;
			if (i > 0) {
				hit = prev_s + (s - prev_s) * (prev_gap / (prev_gap - gap));
			}
			*out_u = u + span_u * (hit - 0.5f);
			*out_v = v + span_v * (hit - 0.5f);
			return;
		}
		prev_s = s;
		prev_gap = gap;
	}
	*out_u = u + span_u * 0.5f;		// (not reached: the last sample's ray height is 0)
	*out_v = v + span_v * 0.5f;
}

// Self-shadow (parallax.glsl Parallax_Shadow): from the point read (height h0) toward the sun, 'sun_span' UV per unit
// of height risen; how far the relief rises above the ray, as 0 (lit) .. 1 (fully in its shadow).
template <class Height>
inline float Parallax_Shadow(const Height &height, float u, float v, float h0, float sun_span_u, float sun_span_v)
{
	float occluded = 0.0f;
	for (int i = 1; i <= PARALLAX_SHADOW_STEPS; ++i) {
		const float rise = (1.0f - h0) * float(i) / float(PARALLAX_SHADOW_STEPS);
		const float above = height(u + sun_span_u * rise, v + sun_span_v * rise) - (h0 + rise);
		occluded = std::max(occluded, above);
	}
	return Parallax_Smoothstep(0.0f, 0.15f, occluded);
}

} // namespace vkrhi
