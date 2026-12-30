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

// Adaptive rays: a glowing surface that adds less than this to a pixel (luma, after Relit world's gain, before the albedo)
// gets one ray instead of two to four (rt_dynlight.comp surface_visible): most of a room's 24 lamps are far or at a
// grazing angle for any one pixel. OPENW3D_RT_GLOW_WEAK=<luma> overrides it, 0 = all of them adaptive.
constexpr float GLOW_WEAK_LUMA = 0.02f;

// Whether the view ray (eye, unit direction, length) passes through a light's sphere: the fog march looks at these lights
// only (rt_volumetric.comp, the same test there). Never misses a light that reaches a point of the ray.
inline bool Light_Meets_Ray(const float eye[3], const float direction[3], float length, const float light[3], float radius)
{
	const float to[3] = { light[0] - eye[0], light[1] - eye[1], light[2] - eye[2] };
	const float dot = to[0] * direction[0] + to[1] * direction[1] + to[2] * direction[2];
	const float along = dot < 0.0f ? 0.0f : (dot > length ? length : dot);
	float off2 = 0.0f;
	for (int k = 0; k < 3; ++k) {
		const float off = to[k] - direction[k] * along;
		off2 += off * off;
	}
	return off2 <= radius * radius * 1.001f;
}

} // namespace vkrhi
