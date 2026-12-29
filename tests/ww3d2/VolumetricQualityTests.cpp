// March samples and shadow-ray stretches of the volumetric fog per quality level (vk_volumetric_quality.h).

#include "vk_volumetric_quality.h"

#include <iostream>
#include <cmath>

namespace {

int Failures = 0;

void Expect(int quality, int steps, int rays)
{
	vkrhi::VolumetricQuality got = vkrhi::Volumetric_Quality(quality);
	if (got.Steps != steps || got.Rays != rays) {
		std::cerr << "quality " << quality << ": got " << got.Steps << " steps, " << got.Rays << " rays, expected " << steps
			<< " steps, " << rays << " rays\n";
		++Failures;
	}
}

} // namespace

int main()
{
	// Low and medium unchanged.
	Expect(1, 8, 2);
	Expect(2, 12, 3);
	// High: twice the rays of medium (12 stretches cost 1.43 ms of march at DLSS 67 %, 6 cost 0.79 ms, same image).
	Expect(3, 12, 6);
	// Out of range clamps to the nearest level.
	Expect(0, 8, 2);
	Expect(7, 12, 6);

	// Near-player density ramp: no fog right at the player (a unit next to them is never veiled), full at 40 m.
	if (vkrhi::Fog_Density_Near(0.0f) != 0.0f) {
		std::cerr << "Fog_Density_Near(0) = " << vkrhi::Fog_Density_Near(0.0f) << ", expected 0\n";
		++Failures;
	}
	if (vkrhi::Fog_Density_Near(40.0f) != 1.0f) {
		std::cerr << "Fog_Density_Near(40) = " << vkrhi::Fog_Density_Near(40.0f) << ", expected 1\n";
		++Failures;
	}
	if (vkrhi::Fog_Density_Near(-5.0f) != 0.0f || vkrhi::Fog_Density_Near(500.0f) != 1.0f) {
		std::cerr << "Fog_Density_Near does not clamp outside 0..40 m\n";
		++Failures;
	}
	float previous = vkrhi::Fog_Density_Near(0.0f);
	for (float d = 0.5f; d <= 40.0f; d += 0.5f) {
		float here = vkrhi::Fog_Density_Near(d);
		if (here < previous || !std::isfinite(here)) {
			std::cerr << "Fog_Density_Near not monotonic at " << d << " m: " << previous << " then " << here << "\n";
			++Failures;
		}
		previous = here;
	}
	// Haze share: part of the level's fog colour the medium adds over distance; a share, never more than all.
	if (!(vkrhi::FOG_HAZE_SHARE > 0.0f && vkrhi::FOG_HAZE_SHARE <= 1.0f)) {
		std::cerr << "FOG_HAZE_SHARE = " << vkrhi::FOG_HAZE_SHARE << ", expected in (0, 1]\n";
		++Failures;
	}
	// Light medium (in-scatter only, never veils): lamp halos and shafts under cover need far more than the thin veil
	// (0.0013/m at C&C_Field: an 8 m lamp scattered about 0.001, invisible).
	const float veil = 0.0013f;
	// The halo medium is densest at the lamp and fades smoothly to the veil at the halo radius, so the glow gathers around
	// the lamp instead of lying evenly over a view whose eye is inside a lamp's sphere.
	const float radius = 6.0f;
	if (vkrhi::Fog_Lamp_Density(veil, radius, radius) != veil || vkrhi::Fog_Lamp_Density(veil, 9.0f, radius) != veil) {
		std::cerr << "Fog_Lamp_Density at or beyond the halo radius = " << vkrhi::Fog_Lamp_Density(veil, radius, radius) << ", expected the veil\n";
		++Failures;
	}
	if (!(vkrhi::Fog_Lamp_Density(veil, 0.0f, radius) >= veil + 0.05f)) {
		std::cerr << "Fog_Lamp_Density at the lamp = " << vkrhi::Fog_Lamp_Density(veil, 0.0f, radius) << ", expected >= veil + 0.05/m\n";
		++Failures;
	}
	if (!(vkrhi::Fog_Lamp_Density(veil, radius * 0.75f, radius) - veil < (vkrhi::Fog_Lamp_Density(veil, 0.0f, radius) - veil) * 0.25f)) {
		std::cerr << "Fog_Lamp_Density at 3/4 of the halo radius is not below a quarter of the peak\n";
		++Failures;
	}
	previous = vkrhi::Fog_Lamp_Density(veil, 0.0f, radius);
	for (float d = 0.25f; d <= radius + 1.0f; d += 0.25f) {
		float here = vkrhi::Fog_Lamp_Density(veil, d, radius);
		if (here > previous || !std::isfinite(here)) {
			std::cerr << "Fog_Lamp_Density rises away from the lamp at " << d << " m\n";
			++Failures;
			break;
		}
		previous = here;
	}
	// The halo medium only fills a lamp's near surroundings: street lamps (2..8 m range) keep their whole sphere, a
	// building light with a 20 m range does not fill the air around the player with lit medium (a grey veil).
	if (vkrhi::Fog_Lamp_Halo_Radius(2.0f) != 2.0f || vkrhi::Fog_Lamp_Halo_Radius(8.0f) != 8.0f) {
		std::cerr << "Fog_Lamp_Halo_Radius shrinks a street lamp's halo: " << vkrhi::Fog_Lamp_Halo_Radius(8.0f) << "\n";
		++Failures;
	}
	if (vkrhi::Fog_Lamp_Halo_Radius(20.0f) != vkrhi::FOG_LAMP_HALO_RADIUS_M || vkrhi::Fog_Lamp_Halo_Radius(500.0f) != vkrhi::FOG_LAMP_HALO_RADIUS_M) {
		std::cerr << "Fog_Lamp_Halo_Radius(20) = " << vkrhi::Fog_Lamp_Halo_Radius(20.0f) << ", expected the cap\n";
		++Failures;
	}
	// A lamp's halo is seen from outside: none while the eye is inside its sphere, full from twice the radius on. Inside
	// a building the eye stood in many overlapping halos and every view ray gathered the full lamp light: overexposed,
	// speckled walls (C&C_Field weapons factory, refinery).
	if (vkrhi::Fog_Lamp_Eye_Fade(0.0f, radius) != 0.0f || vkrhi::Fog_Lamp_Eye_Fade(radius, radius) != 0.0f) {
		std::cerr << "Fog_Lamp_Eye_Fade with the eye inside the halo = " << vkrhi::Fog_Lamp_Eye_Fade(radius, radius) << ", expected 0\n";
		++Failures;
	}
	if (vkrhi::Fog_Lamp_Eye_Fade(2.0f * radius, radius) != 1.0f || vkrhi::Fog_Lamp_Eye_Fade(50.0f, radius) != 1.0f) {
		std::cerr << "Fog_Lamp_Eye_Fade at twice the halo radius = " << vkrhi::Fog_Lamp_Eye_Fade(2.0f * radius, radius) << ", expected 1\n";
		++Failures;
	}
	previous = 0.0f;
	for (float d = 0.0f; d <= 3.0f * radius; d += 0.25f) {
		float here = vkrhi::Fog_Lamp_Eye_Fade(d, radius);
		if (here < previous || !std::isfinite(here)) {
			std::cerr << "Fog_Lamp_Eye_Fade falls as the eye moves away from the lamp at " << d << " m\n";
			++Failures;
			break;
		}
		previous = here;
	}
	if (!std::isfinite(vkrhi::Fog_Lamp_Eye_Fade(0.0f, 0.0f))) {
		std::cerr << "Fog_Lamp_Eye_Fade with a zero radius is not finite\n";
		++Failures;
	}
	// Shafts need an enclosed space with openings: most (cosine-weighted) rays up from the eye hit level geometry, so an
	// open alley between tall walls (cover 0.5 to 0.7) does not count, and the air around the
	// eye is not mostly sunlit. A roof that does not block the sun (open overhangs, cave roofs missing from the RT scene)
	// boosting the sun would wash the view grey; the eye itself may stand in a shaft (C&C_Glacier_Flying snow_agt,
	// snow_overhang_light: 50 and 62 % of the air sunlit).
	if (vkrhi::Fog_Shaft_Cover(0.0f, 0.0f) || vkrhi::Fog_Shaft_Cover(0.6f, 0.1f) || vkrhi::Fog_Shaft_Cover(0.9f, 1.0f)
		|| vkrhi::Fog_Shaft_Cover(1.0f, 0.95f) || !vkrhi::Fog_Shaft_Cover(0.9f, 0.0f) || !vkrhi::Fog_Shaft_Cover(0.8f, 0.62f)
		|| !vkrhi::Fog_Shaft_Cover(0.9f, 0.5f)) {
		std::cerr << "Fog_Shaft_Cover must be true only with most of the sky covered and the air around the eye not mostly sunlit\n";
		++Failures;
	}
	if (!(vkrhi::FOG_SHAFT_COVER_MIN > 0.7f && vkrhi::FOG_SHAFT_COVER_MIN < 0.8f && vkrhi::FOG_SHAFT_LIT_MAX > 0.62f
			&& vkrhi::FOG_SHAFT_LIT_MAX < 0.95f)) {
		std::cerr << "FOG_SHAFT_COVER_MIN / FOG_SHAFT_LIT_MAX out of range\n";
		++Failures;
	}
	// Sun shafts: in the open the veil alone; under cover boosted near the eye, fading to the veil at FOG_SHAFT_RANGE_M.
	for (float d = 0.0f; d <= 200.0f; d += 5.0f) {
		if (vkrhi::Fog_Sun_Density(veil, d, false, false) != veil) {
			std::cerr << "Fog_Sun_Density in the open at " << d << " m = " << vkrhi::Fog_Sun_Density(veil, d, false, false) << ", expected the veil\n";
			++Failures;
			break;
		}
	}
	if (!(vkrhi::Fog_Sun_Density(veil, 10.0f, true, false) >= veil * 10.0f)) {
		std::cerr << "Fog_Sun_Density under cover at 10 m = " << vkrhi::Fog_Sun_Density(veil, 10.0f, true, false) << ", expected >= 10 x the veil\n";
		++Failures;
	}
	if (vkrhi::Fog_Sun_Density(veil, vkrhi::FOG_SHAFT_RANGE_M, true, false) != veil || vkrhi::Fog_Sun_Density(veil, 500.0f, true, false) != veil) {
		std::cerr << "Fog_Sun_Density under cover beyond the shaft range is not the veil\n";
		++Failures;
	}
	previous = vkrhi::Fog_Sun_Density(veil, 0.0f, true, false);
	for (float d = 1.0f; d <= vkrhi::FOG_SHAFT_RANGE_M + 10.0f; d += 1.0f) {
		float here = vkrhi::Fog_Sun_Density(veil, d, true, false);
		if (here > previous || !std::isfinite(here)) {
			std::cerr << "Fog_Sun_Density under cover rises at " << d << " m: " << previous << " then " << here << "\n";
			++Failures;
			break;
		}
		previous = here;
	}
	// The eye standing in a shaft (sunlit): no boost right at the eye (every view ray starts there, a boosted sunlit
	// column around the eye veils the whole view), rising to the full boost at FOG_SHAFT_EYE_CLEAR_M, then as above.
	if (vkrhi::Fog_Sun_Density(veil, 0.0f, true, true) != veil) {
		std::cerr << "Fog_Sun_Density at a sunlit eye = " << vkrhi::Fog_Sun_Density(veil, 0.0f, true, true) << ", expected the veil\n";
		++Failures;
	}
	if (!(vkrhi::FOG_SHAFT_EYE_CLEAR_M > 2.0f && vkrhi::FOG_SHAFT_EYE_CLEAR_M < vkrhi::FOG_SHAFT_RANGE_M * 0.5f)) {
		std::cerr << "FOG_SHAFT_EYE_CLEAR_M out of range\n";
		++Failures;
	}
	for (float d = vkrhi::FOG_SHAFT_EYE_CLEAR_M; d <= vkrhi::FOG_SHAFT_RANGE_M + 10.0f; d += 1.0f) {
		if (std::fabs(vkrhi::Fog_Sun_Density(veil, d, true, true) - vkrhi::Fog_Sun_Density(veil, d, true, false)) > 1e-9f) {
			std::cerr << "Fog_Sun_Density with a sunlit eye at " << d << " m differs from a shaded eye beyond the clear distance\n";
			++Failures;
			break;
		}
	}
	previous = vkrhi::Fog_Sun_Density(veil, 0.0f, true, true);
	for (float d = 0.5f; d <= vkrhi::FOG_SHAFT_EYE_CLEAR_M; d += 0.5f) {
		float here = vkrhi::Fog_Sun_Density(veil, d, true, true);
		if (here < previous || !std::isfinite(here)) {
			std::cerr << "Fog_Sun_Density with a sunlit eye falls at " << d << " m: " << previous << " then " << here << "\n";
			++Failures;
			break;
		}
		previous = here;
	}
	if (vkrhi::Fog_Sun_Density(veil, 5.0f, false, true) != veil) {
		std::cerr << "Fog_Sun_Density in the open with a sunlit eye is not the veil\n";
		++Failures;
	}
	// The boost stays in the enclosure (Fog_Shaft_Span: FOG_SHAFT_ENCLOSURE x the mean distance of the cover rays' hits, at most
	// half the shaft range): under the Field bridge (roof about 2.7 m away) the open, moonlit land outside got the cave medium
	// (a grey veil over the night sky, field_wf_exterior); the snow caves (11 to 48 m) keep the full span.
	if (vkrhi::Fog_Shaft_Span(40.0f) != vkrhi::FOG_SHAFT_RANGE_M * 0.5f || vkrhi::Fog_Shaft_Span(11.0f) != vkrhi::FOG_SHAFT_RANGE_M * 0.5f) {
		std::cerr << "Fog_Shaft_Span of the snow caves (11, 40 m) = " << vkrhi::Fog_Shaft_Span(11.0f) << ", " << vkrhi::Fog_Shaft_Span(40.0f)
			<< ", expected half the shaft range\n";
		++Failures;
	}
	if (!(vkrhi::Fog_Shaft_Span(2.7f) <= 10.0f && vkrhi::Fog_Shaft_Span(2.7f) >= 5.0f)) {
		std::cerr << "Fog_Shaft_Span under a bridge (2.7 m) = " << vkrhi::Fog_Shaft_Span(2.7f) << ", expected 5 .. 10 m\n";
		++Failures;
	}
	for (float d = 0.0f; d <= 100.0f; d += 1.0f) {
		if (vkrhi::Fog_Sun_Density(veil, d, true, false, 40.0f) != vkrhi::Fog_Sun_Density(veil, d, true, false)) {
			std::cerr << "Fog_Sun_Density in a big enclosure differs at " << d << " m from the full span\n";
			++Failures;
			break;
		}
	}
	{
		const float span = vkrhi::Fog_Shaft_Span(2.7f);
		if (!(vkrhi::Fog_Sun_Density(veil, span * 0.5f, true, false, 2.7f) >= veil * 10.0f)) {
			std::cerr << "Fog_Sun_Density under a bridge within the span is not boosted\n";
			++Failures;
		}
		if (vkrhi::Fog_Sun_Density(veil, span * 2.0f, true, false, 2.7f) != veil || vkrhi::Fog_Sun_Density(veil, 50.0f, true, false, 2.7f) != veil) {
			std::cerr << "Fog_Sun_Density under a bridge beyond twice the span is not the veil\n";
			++Failures;
		}
	}
	// The sun's phase per unit of light medium (Fog_Sun_Phase): the thin medium alone keeps the forward peaked phase of the
	// sun; the shaft medium (the boost above the veil) scatters FOG_SHAFT_GAIN x a flatter phase, so a shaft seen from the
	// side (sun overhead, view level: snow cave hall of C&C_Glacier_Flying) is several times brighter, one looked along
	// towards the sun at most twice as bright as before (snow_overhang_light).
	{
		const float g = 0.4f;
		for (float c = -1.0f; c <= 1.0f; c += 0.25f) {
			if (std::fabs(vkrhi::Fog_Sun_Phase(veil, veil, c, g) - vkrhi::Fog_Phase_HG(c, g)) > 1e-7f) {
				std::cerr << "Fog_Sun_Phase without a shaft medium at cos " << c << " is not the sun's phase\n";
				++Failures;
				break;
			}
		}
		const float shaft = vkrhi::Fog_Sun_Density(veil, 10.0f, true, false);
		const float side_old = vkrhi::Fog_Phase_HG(-0.1f, g), side_new = vkrhi::Fog_Sun_Phase(veil, shaft, -0.1f, g);
		if (!(side_new >= 3.0f * side_old)) {
			std::cerr << "Fog_Sun_Phase of a shaft seen from the side = " << side_new << ", expected >= 3 x the sun's phase " << side_old << "\n";
			++Failures;
		}
		const float along_old = vkrhi::Fog_Phase_HG(0.85f, g), along_new = vkrhi::Fog_Sun_Phase(veil, shaft, 0.85f, g);
		if (!(along_new >= 0.8f * along_old && along_new <= 2.0f * along_old)) {
			std::cerr << "Fog_Sun_Phase of a shaft looked along towards the sun = " << along_new << ", expected within 0.8 .. 2 x "
				<< along_old << "\n";
			++Failures;
		}
		// HG integrates to 1 over the sphere (midpoint rule over cos theta: 2 pi sum p dcos).
		float integral = 0.0f;
		for (int i = 0; i < 2000; ++i) {
			integral += vkrhi::Fog_Phase_HG(-1.0f + (float(i) + 0.5f) / 1000.0f, g) * 6.2831853f / 1000.0f;
		}
		if (std::fabs(integral - 1.0f) > 0.01f) {
			std::cerr << "Fog_Phase_HG integrates to " << integral << ", expected 1\n";
			++Failures;
		}
	}
	// Temporal accumulation of the half-resolution fog: a fresh history takes this frame whole, then the average of all
	// frames so far, down to FOG_HISTORY_ALPHA once full (an exponential average of about 1 / alpha frames).
	if (vkrhi::Fog_History_Weight(0.0f) != 1.0f) {
		std::cerr << "Fog_History_Weight(0) = " << vkrhi::Fog_History_Weight(0.0f) << ", expected 1 (no history)\n";
		++Failures;
	}
	if (std::fabs(vkrhi::Fog_History_Weight(1.0f) - 0.5f) > 1e-6f || std::fabs(vkrhi::Fog_History_Weight(3.0f) - 0.25f) > 1e-6f) {
		std::cerr << "Fog_History_Weight(1), (3) = " << vkrhi::Fog_History_Weight(1.0f) << ", " << vkrhi::Fog_History_Weight(3.0f)
			<< ", expected 1/2, 1/4 (the plain average while it fills)\n";
		++Failures;
	}
	if (vkrhi::Fog_History_Weight(1000.0f) != vkrhi::FOG_HISTORY_ALPHA) {
		std::cerr << "Fog_History_Weight(1000) = " << vkrhi::Fog_History_Weight(1000.0f) << ", expected FOG_HISTORY_ALPHA\n";
		++Failures;
	}
	// Enough frames to average the one-lamp-per-sample pick (fireflies), few enough that a flash fades in about half a second.
	if (!(vkrhi::FOG_HISTORY_ALPHA >= 0.04f && vkrhi::FOG_HISTORY_ALPHA <= 0.2f)) {
		std::cerr << "FOG_HISTORY_ALPHA = " << vkrhi::FOG_HISTORY_ALPHA << ", expected 0.04 .. 0.2\n";
		++Failures;
	}
	// A young history (just after a camera cut or a disocclusion) averages a few frames of the noisy march: capture stills
	// 3 frames after the jump and the first frames after every cut in play were grainy (snow_overhang_light, the
	// field_obelisk lamp halos), while a held view settled smooth. While the history is young each frame's march is blended
	// towards a depth-aware spatial mean of its neighbourhood, fully at first, none from FOG_YOUNG_FRAMES on.
	if (vkrhi::Fog_Young_Share(0.0f) != 1.0f || vkrhi::Fog_Young_Share(vkrhi::FOG_YOUNG_FRAMES) != 0.0f
		|| vkrhi::Fog_Young_Share(1000.0f) != 0.0f) {
		std::cerr << "Fog_Young_Share: expected 1 with no history and 0 from FOG_YOUNG_FRAMES on\n";
		++Failures;
	}
	for (float f = 0.0f; f < vkrhi::FOG_YOUNG_FRAMES + 2.0f; f += 0.5f) {
		if (vkrhi::Fog_Young_Share(f + 0.5f) > vkrhi::Fog_Young_Share(f)) {
			std::cerr << "Fog_Young_Share must not rise with the frames in the history (at " << f << ")\n";
			++Failures;
			break;
		}
	}
	if (vkrhi::Fog_Young_Tap_Weight(0, 0) != 1.0f || !(vkrhi::Fog_Young_Tap_Weight(1, 0) < 1.0f)
		|| !(vkrhi::Fog_Young_Tap_Weight(2, 2) < vkrhi::Fog_Young_Tap_Weight(1, 1)) || !(vkrhi::Fog_Young_Tap_Weight(2, 2) > 0.0f)) {
		std::cerr << "Fog_Young_Tap_Weight: expected 1 at the centre, falling off with the distance, above 0 at the corner\n";
		++Failures;
	}
	// Noise left in the history after n frames of an uncorrelated march of unit variance (each frame's input the young
	// blend of the cell and its neighbours, the history blended with Fog_History_Weight). A full history holds
	// alpha / (2 - alpha) of it; no frame after a cut may be more than 1.5 x as noisy (standard deviation), and the capture
	// still (3 frames in) must be no noisier than the full history. Without the young blend it is 2.5 x at frame 3.
	{
		float sum = 0.0f, sum2 = 0.0f;
		for (int dy = -vkrhi::FOG_YOUNG_RADIUS; dy <= vkrhi::FOG_YOUNG_RADIUS; ++dy) {
			for (int dx = -vkrhi::FOG_YOUNG_RADIUS; dx <= vkrhi::FOG_YOUNG_RADIUS; ++dx) {
				const float w = vkrhi::Fog_Young_Tap_Weight(dx, dy);
				sum += w;
				sum2 += w * w;
			}
		}
		const float spatial = sum2 / (sum * sum);	// variance of the weighted mean
		const float settled = std::sqrt(vkrhi::FOG_HISTORY_ALPHA / (2.0f - vkrhi::FOG_HISTORY_ALPHA));
		float variance = 0.0f, worst = 0.0f, at_three = 0.0f;
		for (int n = 0; n < 200; ++n) {
			const float s = vkrhi::Fog_Young_Share(float(n));
			const float input = (1.0f - s) * (1.0f - s) + s * s * spatial + 2.0f * s * (1.0f - s) * (1.0f / sum);
			const float w = vkrhi::Fog_History_Weight(float(n));
			variance = (1.0f - w) * (1.0f - w) * variance + w * w * input;
			worst = std::fmax(worst, std::sqrt(variance) / settled);
			if (n == 2) {
				at_three = std::sqrt(variance) / settled;
			}
		}
		if (worst > 1.5f || at_three > 1.0f) {
			std::cerr << "young fog history: noise up to " << worst << " x the full history's, " << at_three
				<< " x at frame 3; expected at most 1.5 x and 1 x\n";
			++Failures;
		}
	}
	// Reprojection: a history texel is reused only if it saw the same surface (view depth within a few percent), sky with sky.
	if (!vkrhi::Fog_History_Match(100.0f, 102.0f) || vkrhi::Fog_History_Match(100.0f, 130.0f) || vkrhi::Fog_History_Match(10.0f, 100.0f)) {
		std::cerr << "Fog_History_Match does not accept 100 vs 102 m and reject 100 vs 130 m and 10 vs 100 m\n";
		++Failures;
	}
	if (!vkrhi::Fog_History_Match(-1.0f, -1.0f) || vkrhi::Fog_History_Match(-1.0f, 400.0f) || vkrhi::Fog_History_Match(400.0f, -1.0f)) {
		std::cerr << "Fog_History_Match: sky (negative depth) must match sky only\n";
		++Failures;
	}
	// The history is reused only from the frame just before, with no camera cut since: sky texels match sky texels of any
	// view, so after a cut the last view's fog (its lamp halos, its frustum edges as straight lines) came back.
	if (!vkrhi::Fog_History_Reusable(true, 41u, 42u, 3u, 3u)) {
		std::cerr << "Fog_History_Reusable: last frame's history, no cut since, must be reused\n";
		++Failures;
	}
	if (vkrhi::Fog_History_Reusable(true, 41u, 42u, 3u, 4u)) {
		std::cerr << "Fog_History_Reusable: a camera cut since the history must drop it\n";
		++Failures;
	}
	if (vkrhi::Fog_History_Reusable(true, 40u, 42u, 3u, 3u) || vkrhi::Fog_History_Reusable(false, 41u, 42u, 3u, 3u)) {
		std::cerr << "Fog_History_Reusable: an older or invalid history must be dropped\n";
		++Failures;
	}
	// Upsample taps: the view distance from the tap's view depth (1 / inv_w, one dot product) times the centre pixel's distance
	// per unit view depth, instead of a full inverse view-projection per tap. A D3D perspective (eye at the origin, looking down
	// +z, 90 degree horizontal fov, 3440 x 1440): inverse gives h = (ndc_x / sx, ndc_y / sy, 1, (depth - a) / b), h.w = 1 / view z.
	{
		const float width = 3440.0f, height = 1440.0f, sx = 1.0f, sy = sx * width / height, zn = 0.5f, zf = 1000.0f;
		const float a = zf / (zf - zn), b = -zn * zf / (zf - zn);
		auto exact = [&](float px, float py, float depth, float &inv_w) {
			const float nx = 2.0f * px / width - 1.0f, ny = 1.0f - 2.0f * py / height;
			inv_w = (depth - a) / b;
			const float x = nx / sx / inv_w, y = ny / sy / inv_w, z = 1.0f / inv_w;
			return std::sqrt(x * x + y * y + z * z);
		};
		const float max_distance = 500.0f;
		float worst = 0.0f;
		for (float px : { 0.0f, 1000.0f, 3438.0f }) {
			for (float py : { 0.0f, 720.0f, 1438.0f }) {
				float centre_w;
				const float centre = exact(px, py, 0.99f, centre_w);
				const float scale = vkrhi::Fog_Ray_Scale(centre, centre_w);
				for (float depth : { 0.9f, 0.99f, 0.999f }) {
					float tap_w;
					const float want = std::fmin(exact(px + 2.0f, py + 2.0f, depth, tap_w), max_distance);
					const float got = vkrhi::Fog_Tap_Distance(depth, tap_w, scale, max_distance);
					worst = std::fmax(worst, std::fabs(got - want) / want);
				}
			}
		}
		// 2 pixels away the ray length differs by well under the 5 % depth tolerance of the bilateral weight.
		if (worst > 0.002f) {
			std::cerr << "Fog_Tap_Distance: relative error " << worst << " 2 px from the centre, expected under 0.2 %\n";
			++Failures;
		}
		if (vkrhi::Fog_Tap_Distance(1.0f, 0.0f, 1.0f, max_distance) != max_distance) {
			std::cerr << "Fog_Tap_Distance: sky (depth 1) must be the max distance\n";
			++Failures;
		}
	}
	return Failures == 0 ? 0 : 1;
}
