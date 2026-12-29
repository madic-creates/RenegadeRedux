#pragma once

// Ray tracing defaults (docs/RHI_DESIGN.md "RT ambient occlusion by default", "RT sun shadows by default", "RT indirect light by default"). The CPU reference of
// what rt_lighting.comp does with the AO and sun shadow terms. Portable, no Vulkan: the tests use it.

#include <algorithm>
#include <cmath>
#include <cstdlib>

namespace vkrhi {

// RT ambient occlusion (RayTracedAO, on by default; RayTracedAOStrength scales it; OPENW3D_RT_AO, OPENW3D_RT_AO_STRENGTH,
// OPENW3D_RT_AO_RADIUS, OPENW3D_RT_AO_FALLOFF and OPENW3D_RT_AO_FLOOR override for tuning).
// VU-01b (docs/RHI_DESIGN.md "RT ambient occlusion clearly visible"): with 0.6 / 2 m / linear falloff / 0.35 floor the mean
// occlusion of a corner pixel was about 0.1, so AO changed the image by a few percent and nobody saw it. Now:
// Strength: amplifies the mean occlusion of the rays (above 1 on purpose); the floor, not the strength, bounds the darkening.
// Radius: how far an AO ray looks (metres). 4 m reaches the ceiling and the opposite wall of a Renegade corridor and the
// wall bases of the barracks hall; open ground stays untouched because nothing is within reach.
// Falloff: a hit at distance t occludes by 1 - (t / radius)^falloff. Cubic keeps far hits counting (a wall 2 m away still
// darkens a floor pixel by 7/8 of a near hit) and still fades to nothing at the radius.
constexpr float RT_AO_STRENGTH = 2.5f;
constexpr float RT_AO_RADIUS = 4.0f;
constexpr float RT_AO_FALLOFF = 3.0f;
// Upper end of OPENW3D_RT_AO_STRENGTH (tuning; the floor still holds).
constexpr float RT_AO_STRENGTH_MAX = 4.0f;
// Readability floor: a fully occluded pixel keeps a quarter of its light, whatever the strength (a soldier in a doorway or
// under an overhang stays visible). rt_lighting.comp gets it as specialization constant AO_FLOOR.
constexpr float RT_AO_FLOOR = 0.25f;

// Player setting RayTracedAOStrength: percent of RT_AO_STRENGTH, 0..100. Lowers AO for readability; never stronger than the
// default.
constexpr int RT_AO_STRENGTH_PERCENT_DEFAULT = 100;

inline float Rt_Ao_Strength(int percent)
{
	return RT_AO_STRENGTH * float(std::min(std::max(percent, 0), 100)) / 100.0f;
}

// The AO strength this run uses: the switch and the setting (percent), overridden by OPENW3D_RT_AO (1 = on at the default
// strength, else the strength itself, 0..1; 0 = off) and, while AO is on, OPENW3D_RT_AO_STRENGTH (any strength up to
// RT_AO_STRENGTH_MAX). nullptr = variable not set. The device and the options slider (forced value) both read it.
inline float Rt_Ao_Effective_Strength(bool ao_on, int percent, const char *env_ao, const char *env_strength)
{
	float strength = ao_on ? Rt_Ao_Strength(percent) : 0.0f;
	if (env_ao != nullptr) {
		const float value = float(atof(env_ao));
		strength = value >= 1.0f ? RT_AO_STRENGTH : std::max(value, 0.0f);
	}
	if (strength > 0.0f && env_strength != nullptr) {
		strength = std::min(std::max(float(atof(env_strength)), 0.0f), RT_AO_STRENGTH_MAX);
	}
	return strength;
}

// A strength as percent of RT_AO_STRENGTH (the slider's unit), rounded; above 100 for an environment strength above the default.
inline int Rt_Ao_Strength_Percent(float strength)
{
	return int(std::lround(strength / RT_AO_STRENGTH * 100.0f));
}

// Occlusion of one AO ray that hit at distance t (rt_lighting.comp).
inline float Ao_Hit(float t, float radius, float falloff)
{
	const float x = std::min(std::max(t / radius, 0.0f), 1.0f);
	return 1.0f - std::pow(x, falloff);
}

// AO rays per pixel. Each ray costs the same whatever the radius (about 0.33 ms at Field, 2293 x 960 render pixels, RTX
// 5060 Ti), so the count is the cost. With a temporal upscaler (TAAU, DLSS, FSR) the noise pattern changes every frame
// and its accumulation averages it: one ray looks the same as four in a still frame (PSNR 54-61 dB between them).
// Without one the pattern is fixed and nothing averages it, so four rays stay.
constexpr int RT_AO_SAMPLES = 4;
constexpr int RT_AO_SAMPLES_TEMPORAL = 1;

// override_samples: OPENW3D_RT_AO_SAMPLES (0 = not set).
inline int Rt_Ao_Samples(bool temporal, int override_samples)
{
	if (override_samples > 0) {
		return override_samples;
	}
	return temporal ? RT_AO_SAMPLES_TEMPORAL : RT_AO_SAMPLES;
}

// occlusion: 0 = open, 1 = every AO ray hit right at the surface (mean of Ao_Hit). Result multiplies the pixel's light.
inline float Ao_Apply(float occlusion, float strength)
{
	return std::max(1.0f - strength * occlusion, RT_AO_FLOOR);
}

// AO reaches ambient light only, not emissive light (SSAO and RT AO; docs/RHI_DESIGN.md "AO spares emissive light").
// Opaque world draws write the emissive share of their light into the HDR scene's alpha (ffp.frag); the AO passes read it
// back and leave that share of the colour as it is.
// Share of a lit vertex's light that is emissive: luma(emissive) / luma(emissive + ambient + diffuse), before the clamp
// (ffp_vert_body.glsl). 0 for a black vertex.
inline float Ao_Emissive_Share(const float emissive[3], const float lit[3])
{
	auto luma = [](const float c[3]) { return 0.299f * c[0] + 0.587f * c[1] + 0.114f * c[2]; };
	const float e = luma(emissive);
	if (!(e > 0.0f)) {
		return 0.0f;
	}
	return std::min(e / std::max(luma(lit), 1e-4f), 1.0f);
}

// The scene alpha an opaque draw writes for its share, and the share read back (the clear, alpha 0, reads as 1: sky).
inline float Ao_Share_Alpha(float share)
{
	return 1.0f - share;
}

// Above 1 the alpha folds back: other additive effects raise it (Ao_Effect_Alpha), and
// the share is then alpha - 1. The bloom reads 1 - alpha clamped (vk_filmic.h Bloom_Glow_Weight), so for it they are no glow.
inline float Ao_Share_From_Alpha(float alpha)
{
	return std::min(std::fabs(1.0f - alpha), 1.0f);
}

// AO factor (Ao_Apply) for a pixel whose light is 'share' emissive: colour x (factor x (1 - share) + share).
inline float Ao_Spare(float factor, float share)
{
	return factor + (1.0f - factor) * share;
}

// Additive glow overlays (lamp halos, screen and panel glows blended with DESTBLEND ONE over a surface): their light is their
// own, so they raise the share of the pixel under them, with or without a temporal upscaler's reactive mask. The weight is
// the reactive mask's (brightest channel of what the overlay adds x OPENW3D_REACTIVE_SCALE's default); the overlay's pipeline
// blends the alpha with ZERO, ONE_MINUS_SRC_ALPHA, so the share's complement shrinks by it: Ao_Spare then gives exactly
// mix(factor, 1, weight) on top of the surface's own share, as the AO passes do with the mask (ffp.frag ADD_SHARE).
constexpr float AO_OVERLAY_SCALE = 0.9f;

inline float Ao_Overlay_Weight(float added_max)
{
	return std::min(std::max(added_max * AO_OVERLAY_SCALE, 0.0f), 1.0f);
}

inline float Ao_Overlay_Alpha(float alpha_under, float weight)
{
	return alpha_under * (1.0f - weight);
}

// The world pass's motion and reactive images (vk_scene.cpp, Device::World_Masks_Attached): the upscalers need both; ray
// tracing needs the reactive alpha (the coverage below) also without an upscaler, or the relight, RT shadows/AO and RT
// indirect light take blended smoke for the wall behind it (--upscaler none: a bright slab over a prelit building).
inline bool World_Masks_Wanted(bool upscaler, bool rt_enabled)
{
	return upscaler || rt_enabled;
}

// RT relighting, shadows and AO and blended things in front (glass, smoke, glows; rt_relight_finish.glsl, rt_composite.comp):
// the reactive image's alpha holds
// their coverage, each blended draw adding its alpha over what is there (ONE, ONE_MINUS_SRC_ALPHA, vk_draw.cpp), opaque draws
// resetting it to 0. The upscalers' mask in r keeps the largest value (MAX), far below the coverage of many thin smoke
// layers, and the 4x boost of soft smoke there (ffp.frag) saturates it over thin smoke, so a wall behind thin smoke was
// spared entirely instead of by the smoke's share.
inline float Blended_Coverage(float under, float alpha)
{
	return alpha + under * (1.0f - alpha);
}

// The colour of a pixel after a pass that changes the light of the surface behind: 'lit' is its colour x the pass's factor
// (relighting ratio, rt_relight_finish.glsl; RT shadow x AO, rt_composite.comp); the covered share keeps 'color'.
inline float Blended_Spare(float color, float lit, float coverage)
{
	const float c = std::min(std::max(coverage, 0.0f), 1.0f);
	return lit + (color - lit) * c;
}

// RT indirect light of a dynamic object (rt_gi_apply.comp, keep in step): colour + texture x (bounce - ambient term) x
// strength ('delta'), dimmed at most to 'floor' x colour. Smoke and glass in front do not take the object's bounce: their
// coverage keeps the colour (Blended_Spare). Without this, the negative night bounce of the C&C_Field refinery silo dimmed
// the blast smoke in front of it into a dark silo shape.
inline float Rt_Gi_Applied(float color, float delta, float floor, float coverage)
{
	return Blended_Spare(color, std::max(color + delta, color * floor), coverage);
}

// Other additive effects (explosions, muzzle flashes, tracers: every other additive draw, marked only without a reactive
// mask and with an AO pass on; particle_params.w = 2) write the weight negated, so the same blend raises the alpha by it.
// Over a surface without emissive light (alpha 1) the folded share (Ao_Share_From_Alpha) is then exactly the weight, as with
// the reactive mask; a self-lit surface (alpha 0: a console screen under its animated overlay) stays fully spared. 1 - alpha,
// the bloom's glow weight, only falls: an explosion over a wall does not bloom with the glow gain. A partly self-lit pixel
// whose alpha passes 1 is spared a little less under the effect.
inline float Ao_Effect_Alpha(float alpha_under, float weight)
{
	return Ao_Overlay_Alpha(alpha_under, -weight);
}

// RT sun shadows (RayTracedShadows, on by default; OPENW3D_RT_SHADOW_STRENGTH overrides the strength).
// Strength: how much of a prelit surface's colour a fully blocked sun removes (the engine's baked lighting does not say how much
// of it came from the sun, so this is a guess; 0.5 before VU-02 left dynamic shadows on sunlit ground washed out).
// Dynamically lit surfaces with known lights ignore it: they lose the sun's exact share (rt_lighting.comp).
constexpr float RT_SHADOW_STRENGTH = 0.7f;
// Readability floor: deep shade keeps 30 % of the colour, whatever the strength, sun and local light shadows together (an enemy
// in a building's shadow stays visible). rt_lighting.comp gets it as specialization constant SHADOW_FLOOR.
constexpr float RT_SHADOW_FLOOR = 0.3f;

// The shader stores the darkening (mask r, composite multiplies by 1 - r); its cap is 1 - floor.
constexpr float Rt_Shadow_Max()
{
	return 1.0f - RT_SHADOW_FLOOR;
}

// lit_fraction: 0 = every sun ray blocked, 1 = full sun. Result multiplies the pixel's colour.
inline float Shadow_Apply(float lit_fraction, float strength)
{
	return std::max(1.0f - strength * (1.0f - lit_fraction), RT_SHADOW_FLOOR);
}

// RT indirect light (RayTracedGI, on by default; OPENW3D_RT_GI overrides the strength, OPENW3D_RT_GI_RANGE the range). Acts on
// dynamically lit surfaces only (characters, vehicles, doors, the held weapon): rt_gi.comp replaces their constant ambient term
// with the light gathered from the scene, rt_gi_apply.comp adds the change x strength. Prelit level geometry keeps its bake.
// Strength: 0 = off, 1 = the gathered light fully replaces the ambient term (the shader's floors keep at least 60 % of it).
constexpr float RT_GI_STRENGTH = 1.0f;
// Range: how far a gather ray looks (metres). 30 m crosses the largest Renegade interior (barracks hall, refinery) so a soldier
// in a room takes the colour of its lit walls and doorway; beyond that the sky term (global ambient) stands in.
constexpr float RT_GI_RANGE = 30.0f;
// GI rays per pixel. With a temporal upscaler its accumulation averages the noise of one ray (as RT_AO_SAMPLES_TEMPORAL);
// without one four stay. At Field four rays cost 0.44 ms, one 0.12 ms (RTX 5060 Ti, DLSS 67 %).
constexpr int RT_GI_SAMPLES = 4;
constexpr int RT_GI_SAMPLES_TEMPORAL = 1;

// temporal: a temporal upscaler is selected; override_samples: OPENW3D_RT_GI_SAMPLES (0 = not set).
inline int Rt_Gi_Samples(bool temporal, int override_samples)
{
	if (override_samples > 0) {
		return override_samples;
	}
	return temporal ? RT_GI_SAMPLES_TEMPORAL : RT_GI_SAMPLES;
}

// RT level relighting (RayTracedRelight, on by default with GI since VU-06, user decision 2026-12-26; OPENW3D_RT_RELIGHT
// overrides the strength). rt_relight.comp traces the light on prelit level geometry (sun, light grid, one bounce) and
// replaces the baked vertex light by it, so doorway light lands on the floor and lamps light the walls of a room. GI alone
// only touches dynamically lit surfaces (characters, vehicles, the held weapon) and was not visible.
// Strength: 0 = the bake, 1 = the bake fully replaced (exposure-matched to the bake, rt_relight_apply.comp).
constexpr float RT_RELIGHT_STRENGTH = 1.0f;
// Bounce rays per pixel: one under a temporal upscaler, four without. One ray against two under DLSS 67 % measured 52-60 dB
// PSNR on the interior views (mean error below 0.3 / 255, invisible) and saves 0.30 ms of relight rays at Field.
constexpr int RT_RELIGHT_SAMPLES = 4;
constexpr int RT_RELIGHT_SAMPLES_TEMPORAL = 1;

// temporal: a temporal upscaler is selected; override_samples: OPENW3D_RT_RELIGHT_SAMPLES (0 = not set).
inline int Rt_Relight_Samples(bool temporal, int override_samples)
{
	if (override_samples > 0) {
		return override_samples;
	}
	return temporal ? RT_RELIGHT_SAMPLES_TEMPORAL : RT_RELIGHT_SAMPLES;
}

// Sun-averted contrast of relighting (user decision 2026-12-28, docs/RHI_DESIGN.md "Sun-averted faces read darker"). Outdoors a
// face turned away from the sun gets only sky and bounce; the bounce off the sunlit ground in front of it made it about as
// bright as the faces in the sun once the exposure had evened the screen out. rt_relight.comp scales such
// a face's indirect light by Rt_Averted_Scale (specialization constant AVERTED, the same formula). Part of relighting, so
// turning that off turns this off too; its own switch is the INI key RayTracedSunContrast (on by default) and
// OPENW3D_RT_RELIGHT_AVERTED sets the strength (0 off).
constexpr float RT_RELIGHT_AVERTED = 1.0f;
constexpr float RT_RELIGHT_AVERTED_MAX = 1.5f;
// Readability: an averted face keeps at least this share of its indirect light at any strength. OPENW3D_RT_RELIGHT_AVERTED_FLOOR
// overrides it (0..1). 0.25 until 2026-12-29: backlit fronts on Islands went near-black (docs/RHI_DESIGN.md "Backlit faces keep
// some sky").
constexpr float RT_RELIGHT_AVERTED_FLOOR = 0.4f;
// Sky fill of averted faces: the share of the sky term (bounce rays that reached the sky) the averted rule leaves alone. 0 = the
// sky is scaled like the bounce (the 2026-12-28 rule); 1 = only the bounce off lit surfaces is scaled. On Islands the sky is most
// of an averted face's light, so 1 undoes nearly all of the contrast; 0.5 keeps it clearly darker while it shows its texture.
// OPENW3D_RT_RELIGHT_AVERTED_SKY overrides it (0..1).
constexpr float RT_RELIGHT_AVERTED_SKY = 0.5f;

// strength: AVERTED; facing: dot(normal, towards the sun) (1 when there is no sun); open: share of the bounce rays that
// reached the sky (0 indoors); floor: AVERTED_FLOOR. Turned away by 0.2 or more counts fully; half the hemisphere open (a wall
// on open ground) counts fully.
inline float Rt_Averted_Scale(float strength, float facing, float open, float floor = RT_RELIGHT_AVERTED_FLOOR)
{
	const float t = std::min(std::max(-facing / 0.2f, 0.0f), 1.0f);
	const float averted = t * t * (3.0f - 2.0f * t);
	const float sky = std::min(std::max(open * 2.0f, 0.0f), 1.0f);
	return std::max(1.0f - strength * averted * sky, floor);
}

// The indirect light of a face after the averted rule: sky = the sum of the bounce rays that reached the sky, bounce = the
// sum of the others, scale = Rt_Averted_Scale, sky_keep = AVERTED_SKY (rt_relight.comp, the same formula).
inline float Rt_Averted_Indirect(float sky, float bounce, float scale, float sky_keep)
{
	return sky * (scale + (1.0f - scale) * sky_keep) + bounce * scale;
}

// A 0..1 tuning override (OPENW3D_RT_RELIGHT_AVERTED_FLOOR, OPENW3D_RT_RELIGHT_AVERTED_SKY): nullptr = not set, the default.
inline float Rt_Relight_Averted_Share(const char *env, float fallback)
{
	if (env == nullptr) {
		return fallback;
	}
	return std::min(std::max(float(atof(env)), 0.0f), 1.0f);
}

// The strength this run uses: the switch (RayTracedSunContrast), overridden by OPENW3D_RT_RELIGHT_AVERTED (nullptr = not set),
// clamped to 0..RT_RELIGHT_AVERTED_MAX.
inline float Rt_Relight_Averted(bool on, const char *env)
{
	if (env == nullptr) {
		return on ? RT_RELIGHT_AVERTED : 0.0f;
	}
	return std::min(std::max(float(atof(env)), 0.0f), RT_RELIGHT_AVERTED_MAX);
}

} // namespace vkrhi
