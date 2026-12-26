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
	// Shafts need an enclosed space with openings: a roof above the eye and the eye in the sun's shadow. A roof that does
	// not block the sun (open overhangs, cave roofs missing from the RT scene) boosting the sun would wash the view grey.
	if (vkrhi::Fog_Shaft_Cover(false, false) || vkrhi::Fog_Shaft_Cover(false, true) || vkrhi::Fog_Shaft_Cover(true, false)
		|| !vkrhi::Fog_Shaft_Cover(true, true)) {
		std::cerr << "Fog_Shaft_Cover must be true only with a roof above the eye and the eye in the sun's shadow\n";
		++Failures;
	}
	// Sun shafts: in the open the veil alone; under cover boosted near the eye, fading to the veil at FOG_SHAFT_RANGE_M.
	for (float d = 0.0f; d <= 200.0f; d += 5.0f) {
		if (vkrhi::Fog_Sun_Density(veil, d, false) != veil) {
			std::cerr << "Fog_Sun_Density in the open at " << d << " m = " << vkrhi::Fog_Sun_Density(veil, d, false) << ", expected the veil\n";
			++Failures;
			break;
		}
	}
	if (!(vkrhi::Fog_Sun_Density(veil, 10.0f, true) >= veil * 10.0f)) {
		std::cerr << "Fog_Sun_Density under cover at 10 m = " << vkrhi::Fog_Sun_Density(veil, 10.0f, true) << ", expected >= 10 x the veil\n";
		++Failures;
	}
	if (vkrhi::Fog_Sun_Density(veil, vkrhi::FOG_SHAFT_RANGE_M, true) != veil || vkrhi::Fog_Sun_Density(veil, 500.0f, true) != veil) {
		std::cerr << "Fog_Sun_Density under cover beyond the shaft range is not the veil\n";
		++Failures;
	}
	previous = vkrhi::Fog_Sun_Density(veil, 0.0f, true);
	for (float d = 1.0f; d <= vkrhi::FOG_SHAFT_RANGE_M + 10.0f; d += 1.0f) {
		float here = vkrhi::Fog_Sun_Density(veil, d, true);
		if (here > previous || !std::isfinite(here)) {
			std::cerr << "Fog_Sun_Density under cover rises at " << d << " m: " << previous << " then " << here << "\n";
			++Failures;
			break;
		}
		previous = here;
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
	// Reprojection: a history texel is reused only if it saw the same surface (view depth within a few percent), sky with sky.
	if (!vkrhi::Fog_History_Match(100.0f, 102.0f) || vkrhi::Fog_History_Match(100.0f, 130.0f) || vkrhi::Fog_History_Match(10.0f, 100.0f)) {
		std::cerr << "Fog_History_Match does not accept 100 vs 102 m and reject 100 vs 130 m and 10 vs 100 m\n";
		++Failures;
	}
	if (!vkrhi::Fog_History_Match(-1.0f, -1.0f) || vkrhi::Fog_History_Match(-1.0f, 400.0f) || vkrhi::Fog_History_Match(400.0f, -1.0f)) {
		std::cerr << "Fog_History_Match: sky (negative depth) must match sky only\n";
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
