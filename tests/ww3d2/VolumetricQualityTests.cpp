// March samples and shadow-ray stretches of the volumetric fog per quality level (vk_volumetric_quality.h).

#include "vk_volumetric_quality.h"

#include <iostream>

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
	return Failures == 0 ? 0 : 1;
}
