// Ray tracing defaults (vk_rt_defaults.h): AO strength, radius and the readability floor.

#include "vk_rt_defaults.h"
#include "vk_filmic.h"

#include <iostream>

namespace {

int Failures = 0;

void Check(bool ok, const char *what)
{
	if (!ok) {
		std::cerr << "FAIL: " << what << "\n";
		++Failures;
	}
}

} // namespace

int main()
{
	using namespace vkrhi;

	// A fully occluded pixel keeps at least the floor at every strength (a soldier in a doorway stays visible). VU-01b lowered
	// it from 0.35 so corners read clearly darker; a quarter of the light is the readability limit.
	Check(RT_AO_FLOOR >= 0.25f && RT_AO_FLOOR < 0.35f, "0.25 <= RT_AO_FLOOR < 0.35");
	Check(Ao_Apply(1.0f, RT_AO_STRENGTH) >= RT_AO_FLOOR, "Ao_Apply(1, RT_AO_STRENGTH) >= floor");
	for (int i = 0; i <= 20; ++i) {
		const float s = RT_AO_STRENGTH_MAX * float(i) / 20.0f;
		Check(Ao_Apply(1.0f, s) >= RT_AO_FLOOR, "Ao_Apply(1, s) >= floor for s in 0..1");
		Check(Ao_Apply(0.0f, s) == 1.0f, "Ao_Apply(0, s) == 1 (open sky is untouched)");
	}

	// Below the floor the strength still works linearly; more occlusion never brightens.
	Check(Ao_Apply(0.5f, 0.6f) == 1.0f - 0.6f * 0.5f, "Ao_Apply(0.5, 0.6) == 0.7");
	Check(Ao_Apply(0.8f, 0.6f) <= Ao_Apply(0.4f, 0.6f), "more occlusion is never brighter");

	// Sensible tuning ranges. VU-01b: the strength amplifies the occlusion (above 1) so corners and wall bases read clearly;
	// the floor, not the strength, bounds the darkening.
	Check(RT_AO_STRENGTH > 1.0f && RT_AO_STRENGTH <= RT_AO_STRENGTH_MAX, "RT_AO_STRENGTH in (1, RT_AO_STRENGTH_MAX]");
	Check(RT_AO_RADIUS > 2.0f && RT_AO_RADIUS <= 20.0f, "RT_AO_RADIUS in (2, 20] metres");
	Check(RT_AO_FALLOFF >= 1.0f && RT_AO_FALLOFF <= 8.0f, "RT_AO_FALLOFF in [1, 8]");

	// Falloff of one hit: a hit at the surface occludes fully, one at the radius not at all; above 1 the far hits still count
	// (a wall 2 m away darkens a floor pixel), monotonic in the distance.
	Check(Ao_Hit(0.0f, RT_AO_RADIUS, RT_AO_FALLOFF) == 1.0f, "Ao_Hit at the surface == 1");
	Check(Ao_Hit(RT_AO_RADIUS, RT_AO_RADIUS, RT_AO_FALLOFF) == 0.0f, "Ao_Hit at the radius == 0");
	Check(Ao_Hit(0.5f * RT_AO_RADIUS, RT_AO_RADIUS, RT_AO_FALLOFF) > 0.5f, "Ao_Hit halfway > 0.5 (falloff above linear)");
	Check(Ao_Hit(0.5f, 2.0f, 1.0f) == 0.75f, "Ao_Hit linear falloff: 1 - t / radius");
	Check(Ao_Hit(1.0f, 4.0f, 3.0f) >= Ao_Hit(2.0f, 4.0f, 3.0f), "nearer hits never occlude less");

	// Player setting RayTracedAOStrength: percent of the default strength, 0..100 (lighter AO for readability, never stronger).
	Check(Rt_Ao_Strength(100) == RT_AO_STRENGTH, "Rt_Ao_Strength(100) == RT_AO_STRENGTH");
	Check(Rt_Ao_Strength(50) == 0.5f * RT_AO_STRENGTH, "Rt_Ao_Strength(50) == half");
	Check(Rt_Ao_Strength(0) == 0.0f, "Rt_Ao_Strength(0) == 0 (AO off)");
	Check(Rt_Ao_Strength(250) == RT_AO_STRENGTH, "Rt_Ao_Strength clamps above 100");
	Check(Rt_Ao_Strength(-20) == 0.0f, "Rt_Ao_Strength clamps below 0");
	Check(RT_AO_STRENGTH_PERCENT_DEFAULT == 100, "default setting 100 %");

	// The strength this run uses (the device's Read_Rt_Option_Flags and the greyed-out options slider): the setting, unless
	// OPENW3D_RT_AO (1 = default strength, else 0..1) or OPENW3D_RT_AO_STRENGTH (0..RT_AO_STRENGTH_MAX) overrides it.
	Check(Rt_Ao_Effective_Strength(true, 60, nullptr, nullptr) == Rt_Ao_Strength(60), "no override: the setting");
	Check(Rt_Ao_Effective_Strength(false, 60, nullptr, nullptr) == 0.0f, "AO off: 0");
	Check(Rt_Ao_Effective_Strength(false, 60, "1", nullptr) == RT_AO_STRENGTH, "OPENW3D_RT_AO=1: default strength");
	Check(Rt_Ao_Effective_Strength(true, 60, "0", nullptr) == 0.0f, "OPENW3D_RT_AO=0: off");
	Check(Rt_Ao_Effective_Strength(true, 60, "0.5", nullptr) == 0.5f, "OPENW3D_RT_AO=0.5: that strength");
	Check(Rt_Ao_Effective_Strength(true, 60, nullptr, "3") == 3.0f, "OPENW3D_RT_AO_STRENGTH sets any strength");
	Check(Rt_Ao_Effective_Strength(true, 60, nullptr, "9") == RT_AO_STRENGTH_MAX, "OPENW3D_RT_AO_STRENGTH clamps");
	Check(Rt_Ao_Effective_Strength(false, 60, nullptr, "3") == 0.0f, "OPENW3D_RT_AO_STRENGTH does not switch AO on");
	// Shown as percent of the default strength (the slider's unit); env strengths above the default read above 100.
	Check(Rt_Ao_Strength_Percent(Rt_Ao_Strength(37)) == 37, "Rt_Ao_Strength_Percent inverts Rt_Ao_Strength");
	Check(Rt_Ao_Strength_Percent(RT_AO_STRENGTH) == 100 && Rt_Ao_Strength_Percent(0.0f) == 0, "100 % and 0 %");
	Check(Rt_Ao_Strength_Percent(RT_AO_STRENGTH_MAX) == int(RT_AO_STRENGTH_MAX / RT_AO_STRENGTH * 100.0f + 0.5f), "above 100 %");

	// AO rays per pixel: one with a temporal upscaler (its accumulation averages the per-frame noise), four without
	// (fixed noise pattern, nothing averages it); OPENW3D_RT_AO_SAMPLES (> 0) wins in both cases.
	Check(Rt_Ao_Samples(true, 0) == RT_AO_SAMPLES_TEMPORAL, "temporal upscaler: RT_AO_SAMPLES_TEMPORAL rays");
	Check(Rt_Ao_Samples(false, 0) == RT_AO_SAMPLES, "no temporal upscaler: RT_AO_SAMPLES rays");
	Check(RT_AO_SAMPLES_TEMPORAL == 1 && RT_AO_SAMPLES == 4, "1 ray with a temporal upscaler, 4 without");
	Check(Rt_Ao_Samples(true, 3) == 3 && Rt_Ao_Samples(false, 2) == 2, "override wins");
	Check(Rt_Ao_Samples(true, -1) >= 1 && Rt_Ao_Samples(false, -5) >= 1, "never fewer than one ray");

	// RT sun shadows (VU-02): stronger than the old 0.5 on prelit geometry, but deep shade keeps at least the floor of the
	// colour at every strength (an enemy in a building's shadow stays visible).
	Check(RT_SHADOW_STRENGTH > 0.5f && RT_SHADOW_STRENGTH <= 1.0f, "RT_SHADOW_STRENGTH in (0.5, 1]");
	Check(RT_SHADOW_FLOOR >= 0.3f, "RT_SHADOW_FLOOR >= 0.3");
	Check(Shadow_Apply(0.0f, RT_SHADOW_STRENGTH) >= RT_SHADOW_FLOOR, "Shadow_Apply(0, RT_SHADOW_STRENGTH) >= floor");
	for (int i = 0; i <= 20; ++i) {
		const float s = float(i) / 20.0f;
		Check(Shadow_Apply(0.0f, s) >= RT_SHADOW_FLOOR, "Shadow_Apply(0, s) >= floor for s in 0..1");
		Check(Shadow_Apply(1.0f, s) == 1.0f, "Shadow_Apply(1, s) == 1 (full sun is untouched)");
		Check(Shadow_Apply(0.25f, s) <= Shadow_Apply(0.75f, s), "less sun is never brighter");
	}
	Check(Shadow_Apply(0.5f, 0.5f) == 0.75f, "Shadow_Apply(0.5, 0.5) == 0.75 (linear above the floor)");
	// The shader keeps the darkening, not the factor: the cap on the mask's shadow term is 1 - floor.
	Check(Rt_Shadow_Max() == 1.0f - RT_SHADOW_FLOOR, "Rt_Shadow_Max == 1 - RT_SHADOW_FLOOR");

	// RT indirect light (VU-06): on by default for dynamically lit surfaces (characters, vehicles, doors). The strength scales the
	// change of the ambient term (0 = off, 1 = the gathered light fully replaces it); the range reaches across a Renegade room.
	Check(RT_GI_STRENGTH > 0.0f && RT_GI_STRENGTH <= 1.0f, "RT_GI_STRENGTH in (0, 1]");
	Check(RT_GI_RANGE >= 10.0f, "RT_GI_RANGE >= 10 metres");
	Check(RT_GI_RANGE <= 200.0f, "RT_GI_RANGE <= 200 metres (OPENW3D_RT_GI_RANGE clamp)");

	// GI rays: one under a temporal upscaler (its accumulation averages the noise), four without; the env override wins.
	Check(Rt_Gi_Samples(true, 0) == 1, "Rt_Gi_Samples(temporal) == 1");
	Check(Rt_Gi_Samples(false, 0) == 4, "Rt_Gi_Samples(no upscaler) == 4");
	Check(Rt_Gi_Samples(true, 3) == 3, "Rt_Gi_Samples override wins");

	// RT level relighting (VU-06, user decision 2026-12-26): on by default with GI so prelit walls and floors take the light of
	// doorways and lamps. Strength 0..1 (1 = the bake fully replaced); one bounce ray under an upscaler, four without.
	Check(RT_RELIGHT_STRENGTH > 0.0f && RT_RELIGHT_STRENGTH <= 1.0f, "RT_RELIGHT_STRENGTH in (0, 1]");
	Check(Rt_Relight_Samples(true, 0) == 1, "Rt_Relight_Samples(temporal) == 1");
	Check(Rt_Relight_Samples(false, 0) == 4, "Rt_Relight_Samples(no upscaler) == 4");
	Check(Rt_Relight_Samples(false, 1) == 1, "Rt_Relight_Samples override wins");

	// Sun-averted contrast (user decision 2026-12-28): outdoor faces turned away from the sun lose indirect light, so they read
	// darker than the faces in the sun; faces towards the sun, interiors (no sky) and strength 0 keep theirs.
	Check(RT_RELIGHT_AVERTED > 0.0f, "sun-averted contrast on by default");
	Check(Rt_Averted_Scale(RT_RELIGHT_AVERTED, 0.5f, 1.0f) == 1.0f, "face towards the sun: unchanged");
	Check(Rt_Averted_Scale(RT_RELIGHT_AVERTED, 0.0f, 1.0f) == 1.0f, "face along the sun: unchanged");
	Check(Rt_Averted_Scale(RT_RELIGHT_AVERTED, -0.5f, 0.0f) == 1.0f, "averted but no sky (interior): unchanged");
	Check(Rt_Averted_Scale(0.0f, -1.0f, 1.0f) == 1.0f, "strength 0: off");
	Check(Rt_Averted_Scale(RT_RELIGHT_AVERTED, -0.15f, 0.5f) <= 0.6f,
		"wall turned slightly away (facing -0.15, half sky): indirect at most 60 %, clearly darker");
	Check(Rt_Averted_Scale(RT_RELIGHT_AVERTED, -1.0f, 1.0f) >= RT_RELIGHT_AVERTED_FLOOR, "never below the floor");
	Check(Rt_Averted_Scale(RT_RELIGHT_AVERTED_MAX, -1.0f, 1.0f) >= RT_RELIGHT_AVERTED_FLOOR, "max strength: floor holds");
	Check(RT_RELIGHT_AVERTED_FLOOR >= 0.2f, "averted faces keep at least a fifth of their indirect light (readability)");
	Check(Rt_Averted_Scale(RT_RELIGHT_AVERTED, -0.3f, 0.5f) < Rt_Averted_Scale(RT_RELIGHT_AVERTED, -0.05f, 0.5f),
		"turned further away: darker");
	Check(Rt_Averted_Scale(RT_RELIGHT_AVERTED, -0.3f, 1.0f) < Rt_Averted_Scale(RT_RELIGHT_AVERTED, -0.3f, 0.25f),
		"more sky: darker");
	Check(Rt_Relight_Averted(true, nullptr) == RT_RELIGHT_AVERTED, "switch on, no override: default");
	Check(Rt_Relight_Averted(false, nullptr) == 0.0f, "RayTracedSunContrast=0: off");
	Check(Rt_Relight_Averted(true, "0") == 0.0f, "OPENW3D_RT_RELIGHT_AVERTED=0: off");
	Check(Rt_Relight_Averted(false, "0.5") == 0.5f, "override wins over the switch");
	Check(Rt_Relight_Averted(true, "99") == RT_RELIGHT_AVERTED_MAX, "override clamped to max");
	Check(Rt_Relight_Averted(true, "-1") == 0.0f, "override clamped to 0");
	// Sky fill and floor (2026-12-29): backlit faces keep part of the sky dome they see, so they read as deep shade with their
	// texture, not as black cut-outs.
	Check(Rt_Averted_Scale(RT_RELIGHT_AVERTED, -1.0f, 1.0f, 0.4f) == 0.4f, "floor parameter used");
	Check(Rt_Averted_Indirect(0.3f, 0.7f, 1.0f, RT_RELIGHT_AVERTED_SKY) == 1.0f, "not averted: indirect unchanged");
	Check(Rt_Averted_Indirect(0.3f, 0.7f, 0.25f, 0.0f) == 0.25f, "sky fill 0: sky scaled like the bounce (2026-12-28 rule)");
	Check(Rt_Averted_Indirect(0.3f, 0.7f, 0.25f, 1.0f) == 0.3f + 0.7f * 0.25f, "sky fill 1: the sky stays, the bounce goes");
	{
		// A backlit wall on open ground: half its rays see the sky, the other half the sunlit ground, which bounces about three
		// times the sky's light. It keeps clearly more than under the 2026-12-28 rule (floor 0.25, no sky fill: a quarter) but
		// at most half of the unscaled light, so it stays clearly darker (the user's 2026-12-28 decision).
		const float scale = Rt_Averted_Scale(RT_RELIGHT_AVERTED, -1.0f, 0.5f);
		const float sky = 0.25f, bounce = 0.75f;
		const float kept = Rt_Averted_Indirect(sky, bounce, scale, RT_RELIGHT_AVERTED_SKY);
		const float old_rule = Rt_Averted_Indirect(sky, bounce, Rt_Averted_Scale(RT_RELIGHT_AVERTED, -1.0f, 0.5f, 0.25f), 0.0f);
		Check(kept >= 1.5f * old_rule, "backlit wall keeps clearly more than under the old rule (texture readable)");
		Check(kept <= 0.5f * (sky + bounce), "backlit wall keeps at most half of its unscaled indirect light (clearly darker)");
	}
	Check(RT_RELIGHT_AVERTED_SKY >= 0.0f && RT_RELIGHT_AVERTED_SKY <= 1.0f, "sky fill default in 0..1");
	Check(Rt_Relight_Averted_Share(nullptr, 0.25f) == 0.25f, "no override: default");
	Check(Rt_Relight_Averted_Share("0.4", 0.25f) == 0.4f, "override");
	Check(Rt_Relight_Averted_Share("7", 0.25f) == 1.0f && Rt_Relight_Averted_Share("-1", 0.25f) == 0.0f, "override clamped to 0..1");

	// AO spares emissive light (SSAO and RT AO): the emissive share of a lit vertex, carried in the HDR scene's alpha.
	const float none[3] = { 0.0f, 0.0f, 0.0f };
	const float half_grey[3] = { 0.5f, 0.5f, 0.5f };
	const float white[3] = { 1.0f, 1.0f, 1.0f };
	const float quarter[3] = { 0.25f, 0.25f, 0.25f };
	Check(Ao_Emissive_Share(none, half_grey) == 0.0f, "no emissive: share 0");
	Check(Ao_Emissive_Share(half_grey, half_grey) == 1.0f, "only emissive: share 1");
	Check(std::fabs(Ao_Emissive_Share(quarter, half_grey) - 0.5f) < 1e-5f, "half of the light emissive: share 0.5");
	Check(Ao_Emissive_Share(white, quarter) == 1.0f, "share never above 1");
	Check(Ao_Emissive_Share(none, none) == 0.0f, "black vertex: share 0");
	Check(Ao_Emissive_Share(quarter, none) == 1.0f, "emissive over black light sum: share 1");
	// Encoding: opaque draws write 1 - share; the clear (alpha 0) and anything out of range read as fully spared or clamped.
	Check(Ao_Share_Alpha(0.0f) == 1.0f && Ao_Share_Alpha(1.0f) == 0.0f, "alpha = 1 - share");
	Check(Ao_Share_From_Alpha(1.0f) == 0.0f && Ao_Share_From_Alpha(0.25f) == 0.75f, "share = 1 - alpha");
	Check(Ao_Share_From_Alpha(-0.5f) == 1.0f && Ao_Share_From_Alpha(3.0f) == 1.0f, "share clamped to 0..1");
	// Above 1 the alpha folds back (other additive effects raise it, Ao_Effect_Alpha): share = alpha - 1.
	Check(Ao_Share_From_Alpha(1.5f) == 0.5f && Ao_Share_From_Alpha(2.0f) == 1.0f, "share = alpha - 1 above 1");
	// The AO factor only reaches the non-emissive part: colour x (factor x (1 - share) + share).
	Check(Ao_Spare(0.4f, 0.0f) == 0.4f, "share 0: factor unchanged");
	Check(Ao_Spare(0.4f, 1.0f) == 1.0f, "share 1: no darkening");
	Check(std::fabs(Ao_Spare(0.4f, 0.5f) - 0.7f) < 1e-5f, "share 0.5: half the darkening");
	Check(Ao_Spare(Ao_Apply(1.0f, RT_AO_STRENGTH), 0.0f) == RT_AO_FLOOR, "the floor holds without emissive light");
	// Additive glow overlays raise the share of the pixel under them by their own weight (as the reactive mask would).
	Check(Ao_Overlay_Weight(0.0f) == 0.0f, "black overlay: no weight");
	Check(std::fabs(Ao_Overlay_Weight(0.5f) - 0.5f * AO_OVERLAY_SCALE) < 1e-6f, "weight = brightest channel x scale");
	Check(Ao_Overlay_Weight(3.0f) == 1.0f && Ao_Overlay_Weight(-1.0f) == 0.0f, "weight clamped to 0..1");
	Check(Ao_Overlay_Alpha(0.8f, 0.0f) == 0.8f, "weight 0: alpha kept");
	Check(Ao_Overlay_Alpha(0.8f, 1.0f) == 0.0f, "weight 1: all emissive");
	Check(Ao_Overlay_Alpha(0.0f, 0.5f) == 0.0f, "the clear stays 0 (sky)");
	{
		const float factor = 0.4f, share = 0.25f, weight = 0.6f;
		const float masked = factor + (1.0f - factor) * weight;		// ssao_apply.comp: mix(factor, 1, reactive), before the share
		const float via_mask = Ao_Spare(masked, share);
		const float via_alpha = Ao_Spare(factor, Ao_Share_From_Alpha(Ao_Overlay_Alpha(Ao_Share_Alpha(share), weight)));
		Check(std::fabs(via_mask - via_alpha) < 1e-5f, "overlay weight in the alpha spares as the reactive mask does");
	}
	// RT relighting spares blended things in front by their coverage, accumulated in the reactive image's alpha
	// (ONE, ONE_MINUS_SRC_ALPHA): thin smoke layers add up to what the eye sees, unlike the mask's MAX.
	Check(Blended_Coverage(0.0f, 0.0f) == 0.0f, "nothing in front: no coverage");
	Check(Blended_Coverage(0.3f, 1.0f) == 1.0f, "an opaque layer covers");
	{
		float coverage = 0.0f;
		for (int layer = 0; layer < 8; ++layer) {
			coverage = Blended_Coverage(coverage, 0.15f);
		}
		Check(std::fabs(coverage - (1.0f - std::pow(0.85f, 8.0f))) < 1e-5f, "8 thin layers: 1 - (1 - a)^8");
		Check(coverage > 0.7f, "thin layers add up (MAX kept 0.15)");
	}
	// A wall behind smoke that the new light darkens (ratio < 1, the Hand of Nod tower at night): the smoke's own share
	// stays, the wall's share is relit. Sparing the pixel fully (the old saturated mask) left the wall at its baked
	// brightness behind the smoke.
	{
		const float smoke = 0.12f, wall = 0.4f, alpha = 0.7f, ratio = 0.25f;
		const float seen = smoke * alpha + wall * (1.0f - alpha);
		const float truth = smoke * alpha + wall * ratio * (1.0f - alpha);
		const float kept = Blended_Spare(seen, seen * ratio, alpha);
		Check(std::fabs(kept - truth) < std::fabs(seen - truth), "partly covered: closer to the truth than full sparing");
		Check(kept < seen, "the darkened wall shows through darker");
		Check(Blended_Spare(seen, seen * ratio, 1.0f) == seen, "fully covered: kept");
		Check(Blended_Spare(seen, seen * ratio, 0.0f) == seen * ratio, "uncovered: relit");
	}
	// RT shadow x AO (rt_composite.comp) over a dynamic object behind smoke, the relit wall around it skipping the pass:
	// spared by the coverage, smoke over the object stays close to smoke over the wall.
	{
		const float smoke = 0.2f, under = 0.25f, alpha = 0.9f, shadow = 0.69f;
		const float seen = smoke * alpha + under * (1.0f - alpha);
		Check(Blended_Spare(seen, seen * shadow, alpha) > 0.95f * seen, "dense smoke over a shadowed object: barely darkened");
		Check(Blended_Spare(seen, seen * shadow, 0.0f) == seen * shadow, "nothing in front: shadowed as before");
	}
	// RT indirect light (rt_gi_apply.comp) of a dynamic object behind smoke: the bounce minus the ambient term is negative at
	// night and dimmed the smoke in front of it into a dark shape (C&C_Field blasts, the refinery's silo: 39 of 255 against 53
	// for the smoke around it). The covered share keeps its colour.
	{
		const float smoke = 0.2f, under = 0.47f, alpha = 0.9f, texture = 0.8f, gi = -0.3f;
		const float seen = smoke * alpha + under * (1.0f - alpha);
		Check(Rt_Gi_Applied(seen, texture * gi, 0.65f, 0.0f) == std::max(seen + texture * gi, seen * 0.65f), "nothing in front: the bounce as before");
		Check(Rt_Gi_Applied(seen, texture * gi, 0.65f, 1.0f) == seen, "fully covered: kept");
		Check(Rt_Gi_Applied(seen, texture * gi, 0.65f, alpha) > 0.95f * seen, "dense smoke over a dynamic object: barely dimmed");
		Check(Rt_Gi_Applied(0.1f, -1.0f, 0.1f, 0.0f) == 0.1f * 0.1f, "the bounce dims to the floor, not to black");
		Check(Rt_Gi_Applied(0.2f, 0.3f, 0.65f, 0.5f) > 0.2f && Rt_Gi_Applied(0.2f, 0.3f, 0.65f, 0.5f) < 0.5f, "a brightening bounce: half of it under half cover");
	}
	// The world pass carries the motion and reactive images with a temporal upscaler and, without one, whenever ray tracing
	// runs: the relight, RT shadows/AO and RT indirect light spare blended smoke by the reactive alpha. With --upscaler none
	// they had no coverage and the relight brightened blast smoke over a prelit wall into a bright slab (C&C_Field: 130 of 255
	// against 50 with DLSS). Without an upscaler and without ray tracing nobody reads them.
	Check(World_Masks_Wanted(true, false), "temporal upscaler: masks");
	Check(World_Masks_Wanted(true, true), "temporal upscaler and RT: masks");
	Check(World_Masks_Wanted(false, true), "no upscaler, RT on: masks for the blended coverage");
	Check(!World_Masks_Wanted(false, false), "no upscaler, no RT: no masks");
	// Other additive effects (explosions, muzzle flashes): the alpha is raised by the weight instead of lowered. Over a
	// surface without emissive light (alpha 1) AO spares them exactly as the reactive mask does, a self-lit screen keeps its
	// share, and the bloom's glow weight (1 - alpha, clamped) never rises.
	Check(Ao_Effect_Alpha(0.8f, 0.0f) == 0.8f, "weight 0: alpha kept");
	Check(Ao_Effect_Alpha(1.0f, 1.0f) == 2.0f, "weight 1 over a wall: all spared");
	Check(Ao_Effect_Alpha(0.0f, 0.7f) == 0.0f, "a fully self-lit surface (or the sky) stays at 0");
	for (float weight = 0.0f; weight <= 1.0f; weight += 0.125f) {
		const float factor = 0.4f;
		const float via_mask = factor + (1.0f - factor) * weight;
		const float via_alpha = Ao_Spare(factor, Ao_Share_From_Alpha(Ao_Effect_Alpha(Ao_Share_Alpha(0.0f), weight)));
		Check(std::fabs(via_mask - via_alpha) < 1e-5f, "additive effect over a plain wall: spared as by the reactive mask");
		Check(Ao_Share_From_Alpha(Ao_Effect_Alpha(Ao_Share_Alpha(1.0f), weight)) == 1.0f, "a self-lit screen under an effect stays spared");
	}
	{
		const float w1 = 0.5f, w2 = 0.25f;
		const float share = Ao_Share_From_Alpha(Ao_Effect_Alpha(Ao_Effect_Alpha(1.0f, w1), w2));
		Check(share >= w1 && share >= 1.0f - (1.0f - w1) * (1.0f - w2), "two layers spare at least as much as two masks in a row");
	}
	for (float under = 0.0f; under <= 1.0f; under += 0.125f) {
		for (float weight = 0.0f; weight <= 1.0f; weight += 0.125f) {
			const float alpha = Ao_Effect_Alpha(under, weight);
			Check(Bloom_Glow_Weight(alpha, 0.5f) <= Bloom_Glow_Weight(under, 0.5f) + 1e-6f, "an additive effect never raises the glow weight");
		}
	}

	if (Failures == 0) {
		std::cout << "RtDefaultsTests: all passed\n";
	}
	return Failures == 0 ? 0 : 1;
}
