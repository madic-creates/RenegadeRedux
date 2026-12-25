/*
** Command & Conquer Renegade(tm)
** Copyright 2026 OpenW3D Contributors.
**
** This program is free software: you can redistribute it and/or modify
** it under the terms of the GNU General Public License as published by
** the Free Software Foundation, either version 3 of the License, or
** (at your option) any later version.
**
** This program is distributed in the hope that it will be useful,
** but WITHOUT ANY WARRANTY; without even the implied warranty of
** MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the
** GNU General Public License for more details.
**
** You should have received a copy of the GNU General Public License
** along with this program.  If not, see <http://www.gnu.org/licenses/>.
*/

/*
** March samples and shadow-ray stretches of the volumetric fog (rt_volumetric.comp STEPS and RAYS) per quality
** level. Header-only so the table is testable without the renderer (tests/ww3d2/VolumetricQualityTests.cpp).
*/

#pragma once

namespace vkrhi {

struct VolumetricQuality
{
	int Steps;		// march samples per half-resolution pixel
	int Rays;		// stretches of the march, each with one sun and one lamp shadow ray
};

// 1 low, 2 medium, 3 high; out of range clamps. Shadow rays are nearly all of the cost (sun about 60 %, lamps 40 %
// at the C&C_Field spawn), the light grid loop next to nothing. High had 12 stretches (one per sample) and cost
// 1.43 ms of march at DLSS 67 %; 6 cost 0.79 ms with the same picture (docs/BENCHMARK.md, "Volumetric fog").
inline VolumetricQuality Volumetric_Quality(int quality)
{
	if (quality <= 1) {
		return { 8, 2 };
	}
	if (quality == 2) {
		return { 12, 3 };
	}
	return { 12, 6 };
}

} // namespace vkrhi
