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
** Shadow rays per glowing surface in rt_dynlight.comp (surface_visible). Header-only so the choice is testable
** without the renderer (tests/ww3d2/LightRayModeTests.cpp).
*/

#pragma once

#include <cstdlib>

namespace vkrhi {

// The values are params.y of rt_dynlight.comp.
enum class LightRayMode
{
	Four = 0,		// four jittered points, one per quarter (the 0.2.0 behaviour)
	Adaptive = 1,	// two diagonal quarters, the other two only in the penumbra
	One = 2,		// one random point over the whole surface, averaged over frames by the temporal upscaler
};

// Default: One when a temporal upscaler (TAAU, DLSS, FSR) is active, Adaptive otherwise.
// OPENW3D_RT_LIGHT_RAYS=1|2|4 forces One, Adaptive or Four (values above 4 mean Four); anything else is the default.
// One without a temporal upscaler keeps the same random points every frame: a fixed noise pattern, for comparison only.
// relit_world: Adaptive also with a temporal upscaler. Relit world lights rooms with the glowing surfaces at
// RELIT_EMISSIVE_GAIN, and one ray's speckle then shows in their penumbrae while the camera moves (docs/RHI_DESIGN.md
// "Relit world: interior light": penumbra grain 9.9 one, 6.7 adaptive, 6.3 four).
inline LightRayMode Select_Light_Ray_Mode(const char *env, bool temporal, bool relit_world = false)
{
	int forced = env != nullptr ? std::atoi(env) : 0;
	if (forced >= 4) {
		return LightRayMode::Four;
	}
	if (forced == 2) {
		return LightRayMode::Adaptive;
	}
	if (forced == 1) {
		return LightRayMode::One;
	}
	return temporal && !relit_world ? LightRayMode::One : LightRayMode::Adaptive;
}

} // namespace vkrhi
