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
	return Failures == 0 ? 0 : 1;
}
